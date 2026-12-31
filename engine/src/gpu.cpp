#include "gpu.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <utility>

#ifdef _WIN32
#include <windows.h>
#undef CreateSemaphore  // a function of the card's driver has that name, too
#else
#include <dlfcn.h>
#endif

namespace mk {
using namespace vk;

#include "gpu/words.inl"

namespace {
constexpr Flags kCompute = 0x800, kTransfer = 0x1000, kHost = 0x4000, kShaderRead = 0x20, kShaderWrite = 0x40, kTransferRead = 0x800, kTransferWrite = 0x1000, kHostRead = 0x2000, kHostWrite = 0x4000;
constexpr Flags kSource = 1, kTarget = 2, kStorage = 0x20;            // what buffers are for
constexpr Flags kOnCard = 1, kSeen = 2, kInStep = 4, kCached = 8;     // kinds of memory
constexpr uint32_t kApi = 1u << 22 | 1u << 12;                        // 1.1
constexpr uint64_t kArena = uint64_t(256) << 20, kStage = uint64_t(32) << 20;
constexpr int kLocal = 64;  // invocations of a work group, as in product.comp

std::shared_ptr<void> load_library(GetInstanceProc& get) {
#ifdef _WIN32
    HMODULE h = LoadLibraryExW(L"vulkan-1.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32); if (!h) return nullptr;
    get = reinterpret_cast<GetInstanceProc>(reinterpret_cast<void*>(GetProcAddress(h, "vkGetInstanceProcAddr"))); return {h, [](void* p) { FreeLibrary(static_cast<HMODULE>(p)); }};
#else
    void* h = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL); if (!h) return nullptr;
    get = reinterpret_cast<GetInstanceProc>(dlsym(h, "vkGetInstanceProcAddr")); return {h, [](void* p) { dlclose(p); }};
#endif
}
// The library and an instance; null with the reason in `why`.
Instance begin_vulkan(std::shared_ptr<void>& library, Functions& f, std::string& why) {
    GetInstanceProc get = nullptr; library = load_library(get); if (!library || !get) { why = "no Vulkan driver is installed"; return nullptr; }
    auto fetch = [&](Instance i, auto& to, const char* name) { to = reinterpret_cast<std::decay_t<decltype(to)>>(get(i, name)); return to != nullptr; };
    if (!fetch(nullptr, f.CreateInstance, "vkCreateInstance")) { why = "the Vulkan driver is incomplete"; return nullptr; }
    Application app{.name = "modelkaizo", .version = 1, .engine = "modelkaizo", .engine_version = 1, .api = kApi}; InstanceCreate c{.app = &app}; Instance i = nullptr;
    if (const int r = f.CreateInstance(&c, nullptr, &i); r != SUCCESS || !i) { why = r == -9 ? "no graphics card has a Vulkan driver" : "Vulkan does not start (" + std::to_string(r) + ")"; return nullptr; }
    bool all = true;
#define MK_X(name, result, args) all = fetch(i, f.name, "vk" #name) && all;
    MK_VK_INSTANCE(MK_X)
#undef MK_X
    if (all) return i;
    if (f.DestroyInstance) f.DestroyInstance(i, nullptr);
    why = "the Vulkan driver is older than 1.1"; return nullptr;
}
std::vector<Physical> cards(const Functions& f, Instance i) {
    uint32_t n = 0; f.EnumeratePhysicalDevices(i, &n, nullptr); std::vector<Physical> p(n); if (n) f.EnumeratePhysicalDevices(i, &n, p.data()); p.resize(n);
    std::erase_if(p, [&](Physical x) { Properties q; f.GetPhysicalDeviceProperties(x, &q); return q.api < kApi; }); return p;
}
bool has(const Functions& f, Physical p, const char* name) {
    uint32_t n = 0; f.EnumerateDeviceExtensionProperties(p, nullptr, &n, nullptr); std::vector<Extension> e(n); if (n) f.EnumerateDeviceExtensionProperties(p, nullptr, &n, e.data());
    return std::any_of(e.begin(), e.end(), [&](const Extension& x) { return !std::strcmp(x.name, name); });
}
Gpu::Info describe(const Functions& f, Physical p) {
    Properties q; f.GetPhysicalDeviceProperties(p, &q); Gpu::Info r; r.name = std::string(q.name, strnlen(q.name, sizeof q.name)); r.kind = q.kind;
    const bool budget = has(f, p, "VK_EXT_memory_budget"); Budget b; Memory2 m; if (budget) m.next = &b;
    f.GetPhysicalDeviceMemoryProperties2(p, &m);
    for (uint32_t h = 0; h < m.memory.heaps; h++) if ((m.memory.heap[h].flags & 1) && m.memory.heap[h].size > r.memory) {
        r.memory = r.free = m.memory.heap[h].size; if (budget && b.budget[h]) r.free = b.budget[h] - std::min(b.usage[h], b.budget[h]);
    }
    DotFeatures d; if (has(f, p, "VK_KHR_shader_integer_dot_product")) { Features2 x; x.next = &d; f.GetPhysicalDeviceFeatures2(p, &x); } r.dot = d.dot != 0; return r;
}
}  // namespace

std::vector<Gpu::Info> Gpu::list(std::string& why) {
    std::shared_ptr<void> library; Functions f; const Instance i = begin_vulkan(library, f, why); std::vector<Info> r; if (!i) return r;
    for (Physical p : cards(f, i)) r.push_back(describe(f, p));
    f.DestroyInstance(i, nullptr); if (r.empty()) why = "no graphics card with Vulkan 1.1"; return r;
}
std::unique_ptr<Gpu> Gpu::open(int which, uint64_t limit, std::string& why, bool plain, bool direct) {
    std::unique_ptr<Gpu> g(new Gpu); g->instance_ = begin_vulkan(g->library_, g->f_, why); if (!g->instance_) return nullptr;
    const auto p = cards(g->f_, g->instance_); std::vector<Info> all; for (Physical x : p) all.push_back(describe(g->f_, x));
    // Only a card with memory of its own is chosen without being asked for: the others share the RAM, which has its own limit.
    if (which < 0) for (size_t i = 0; i < all.size(); i++) if (all[i].kind == 2 && (which < 0 || all[i].free > all[which].free)) which = int(i);
    if (which < 0 || which >= (int)p.size()) { why = "no graphics card with memory of its own"; return nullptr; }
    g->card_ = p[which]; g->info_ = all[which]; if (plain) g->info_.dot = false;
    try { g->start(limit, direct && !plain); } catch (const GpuError& e) { why = g->info_.name + ": " + e.what(); return nullptr; }
    try { g->try_direct(); } catch (const GpuError& e) { std::fprintf(stderr, "RAM is copied for the graphics card: %s\n", e.what()); g.reset(); return open(which, limit, why, plain, false); }  // it may be lost, so anew
    return g;
}
void Gpu::check(int32_t r, const char* what) const { if (r != SUCCESS) throw GpuError(std::string("the graphics card failed: ") + what + " (" + std::to_string(r) + ")"); }

void Gpu::start(uint64_t limit, bool direct) {
    AllocationLimits most; Properties2 p; p.next = &most; f_.GetPhysicalDeviceProperties2(card_, &p); properties_ = p.properties; Memory2 m; f_.GetPhysicalDeviceMemoryProperties2(card_, &m); memory_ = m.memory;
    limit_ = limit ? limit : info_.free / 10 * 8; range_ = std::min({uint64_t(properties_.max_range), most.max_bytes, uint64_t(1) << 32}) / 4096 * 4096;
    uint32_t n = 0; f_.GetPhysicalDeviceQueueFamilyProperties(card_, &n, nullptr); std::vector<QueueFamily> q(n); f_.GetPhysicalDeviceQueueFamilyProperties(card_, &n, q.data());
    int best = -1; for (uint32_t i = 0; i < n; i++) if ((q[i].flags & 2) && q[i].count && (best < 0 || ((q[best].flags & 1) && !(q[i].flags & 1)))) best = int(i);  // rather one that does not draw the screen
    if (best < 0) throw GpuError("it cannot compute");
    family_ = uint32_t(best); clock_bits_ = q[best].tick_bits > 63 ? ~uint64_t(0) : (uint64_t(1) << q[best].tick_bits) - 1;
    int other = -1; for (uint32_t i = 0; i < n; i++) if ((q[i].flags & 4) && !(q[i].flags & 3) && q[i].count) other = int(i);  // one that only copies, else a second one like the first
    const bool twin = other < 0 && q[best].count > 1; families_[0] = family_; families_[1] = other < 0 ? family_ : uint32_t(other);
    const float priority[2] = {1, 1}; const QueueCreate qc[2] = {{.family = family_, .count = twin ? 2u : 1u, .priority = priority}, {.family = families_[1], .count = 1, .priority = priority}}; std::vector<const char*> ext; if (info_.dot) ext.push_back("VK_KHR_shader_integer_dot_product"); const ForeignAsk ask{.usage = kSource | kTarget}; ForeignAnswer answer;
    bool foreign = direct && has(f_, card_, "VK_EXT_external_memory_host"); if (foreign) f_.GetPhysicalDeviceExternalBufferProperties(card_, &ask, &answer), foreign = answer.can & 4 || info_.kind == 4;  // a program that acts as a card may leave out that it can: try_direct() finds out
    if (foreign) ext.push_back("VK_EXT_external_memory_host");
    DotFeatures dot; dot.dot = 1;
    DeviceCreate dc{.next = info_.dot ? &dot : nullptr, .queues = other < 0 ? 1u : 2u, .queue = qc, .extensions = uint32_t(ext.size()), .extension = ext.data()}; check(f_.CreateDevice(card_, &dc, nullptr, &device_), "start");
    bool all = true;
#define MK_X(name, result, args) f_.name = reinterpret_cast<decltype(f_.name)>(f_.GetDeviceProcAddr(device_, "vk" #name)); all = all && f_.name;
    MK_VK_DEVICE(MK_X)
#undef MK_X
    if (!all) throw GpuError("its driver is incomplete");
    if (foreign) foreign_ = reinterpret_cast<GetForeignNeeds>(f_.GetDeviceProcAddr(device_, "vkGetMemoryHostPointerPropertiesEXT"));
    f_.GetDeviceQueue(device_, family_, 0, &queue_); f_.GetDeviceQueue(device_, families_[1], twin, &aside_);
    CommandPoolCreate ap{.family = families_[1]}; check(f_.CreateCommandPool(device_, &ap, nullptr, &aside_pool_), "command pool"); for (Way& w : ways_) { CommandsAllocate a{.pool = aside_pool_}; check(f_.AllocateCommandBuffers(device_, &a, &w.list), "command list"); }
    CommandPoolCreate cp{.family = family_}; check(f_.CreateCommandPool(device_, &cp, nullptr, &pool_), "command pool"); CommandsAllocate ca{.pool = pool_}; check(f_.AllocateCommandBuffers(device_, &ca, &commands_), "command list");
    FenceCreate fc; check(f_.CreateFence(device_, &fc, nullptr, &fence_), "fence");
    if (QueryPoolCreate qp{.count = 2}; clock_bits_ && f_.CreateQueryPool(device_, &qp, nullptr, &clock_) != SUCCESS) clock_ = 0;
    const Binding b[2] = {{0, 7, 1, 0x20, nullptr}, {1, 7, 1, 0x20, nullptr}}; SetLayoutCreate sl{.bindings = 2, .binding = b}; check(f_.CreateDescriptorSetLayout(device_, &sl, nullptr, &set_layout_), "layout");
    const PushRange range{0x20, 0, 128}; LayoutCreate lc{.sets = 1, .set = &set_layout_, .pushes = 1, .push = &range}; check(f_.CreatePipelineLayout(device_, &lc, nullptr, &layout_), "layout");
    if (info_.dot) shader(k_product_dot, sizeof k_product_dot); else shader(k_product, sizeof k_product);
    if (info_.dot) shader(k_coded_dot, sizeof k_coded_dot); else shader(k_coded, sizeof k_coded);
    up_ = take(kStage, kSource, kSeen | kInStep, 0);
}
Gpu::~Gpu() {
    if (device_ && f_.DestroyDevice) {
        if (f_.DeviceWaitIdle) f_.DeviceWaitIdle(device_);
        for (auto& a : arenas_) drop(a.room);
        for (auto& r : seen_) drop(r);
        drop(up_); drop(down_); drop(work_); drop(stage_);
        for (auto& p : programs_) f_.DestroyPipeline(device_, p.handle, nullptr);
        if (sets_) f_.DestroyDescriptorPool(device_, sets_, nullptr);
        for (Handle s : shaders_) f_.DestroyShaderModule(device_, s, nullptr);
        if (layout_) f_.DestroyPipelineLayout(device_, layout_, nullptr);
        if (set_layout_) f_.DestroyDescriptorSetLayout(device_, set_layout_, nullptr);
        if (clock_) f_.DestroyQueryPool(device_, clock_, nullptr);
        if (fence_) f_.DestroyFence(device_, fence_, nullptr);
        for (Way& w : ways_) if (w.done) f_.DestroySemaphore(device_, w.done, nullptr);
        for (Handle p : {pool_, aside_pool_}) if (p) f_.DestroyCommandPool(device_, p, nullptr);
        f_.DestroyDevice(device_, nullptr);
    }
    if (instance_) f_.DestroyInstance(instance_, nullptr);
}

std::unique_ptr<Gpu> Gpu::plan() { std::unique_ptr<Gpu> g(new Gpu); g->plan_ = true; g->limit_ = uint64_t(1) << 62; g->range_ = uint64_t(1) << 32; return g; }
Gpu::Room Gpu::take(uint64_t bytes, Flags usage, Flags must, Flags should) {
    const bool own = must & kOnCard; bytes = align_up(bytes, 4096); if (own && used_ + bytes > limit_) throw GpuError("its memory is full");
    Room r; r.bytes = bytes | !own; (own ? used_ : ram_) += bytes;  // odd: not the card's, see drop()
    if (plan_) return r;
    BufferCreate c{.size = bytes, .usage = usage}; if (own && families_[0] != families_[1]) c.sharing = 1, c.families = 2, c.family = families_; if (const int32_t e = f_.CreateBuffer(device_, &c, nullptr, &r.buffer); e != SUCCESS) { r.buffer = 0; drop(r); check(e, "buffer"); }
    Needs n; f_.GetBufferMemoryRequirements(device_, r.buffer, &n);
    int kind = -1; for (const Flags want : {must | should, must}) for (uint32_t i = 0; kind < 0 && i < memory_.types; i++) if ((n.types >> i & 1) && usual(i, want)) kind = int(i);
    Allocate a{.size = n.size, .kind = uint32_t(kind)}; int32_t e = kind < 0 ? -1 : f_.AllocateMemory(device_, &a, nullptr, &r.memory);
    if (e == SUCCESS) e = f_.BindBufferMemory(device_, r.buffer, r.memory, 0), r.cached = memory_.type[kind].flags & kCached;
    if (e == SUCCESS && (must & kSeen)) e = f_.MapMemory(device_, r.memory, 0, ~uint64_t(0), 0, &r.host);
    if (e != SUCCESS) { drop(r); check(e, "memory"); }
    return r;
}
void Gpu::drop(Room& r) {
    if (r.part) { r = {}; return; }
    if (r.buffer) f_.DestroyBuffer(device_, r.buffer, nullptr);
    if (r.memory) f_.FreeMemory(device_, r.memory, nullptr);
    (r.bytes & 1 ? ram_ : used_) -= r.bytes & ~uint64_t(1);
    r = {};
}
void Gpu::work(size_t bytes) {
    if (work_.bytes >= bytes && work_.buffer) return;
    if (bytes > range_) throw GpuError("too much at once");
    if (!plan_) f_.DeviceWaitIdle(device_);
    drop(work_); drop(down_); work_ = take(bytes, kStorage | kSource | kTarget, kOnCard, 0); down_ = take(bytes, kTarget, kSeen | kInStep, kCached);
    if (up_.bytes < bytes) { drop(up_); up_ = take(bytes, kSource, kSeen | kInStep, 0); }
    free_sets(); works_++;
}
void Gpu::free_sets() { if (sets_) { f_.DeviceWaitIdle(device_); f_.DestroyDescriptorPool(device_, sets_, nullptr); sets_ = 0; } }
struct Gpu::Aside::Kept { Room up, down, work; bool lent = false; };
Gpu::Aside::Aside(Gpu& g, size_t bytes, size_t there, size_t back, const std::vector<size_t>& more) : g_(g), kept_(new Kept) {
    for (size_t x : more) if (x > g.range_) throw GpuError("too much at once");
    if (bytes > g.range_) throw GpuError("too much at once");
    if (g.arenas_.empty()) g.room(4);  // the programs want one
    first_ = int(g.arenas_.size()); *kept_ = {g.up_, g.down_, g.work_}; g.up_ = g.down_ = g.work_ = {};
    uint64_t all = align_up(bytes, 4096) + 4096, from = 0; for (size_t x : more) all += align_up(x, 4096);  // 4096: programs see a part from such a place on
    std::optional<Block> at; if (g.lends) at = g.lends(all); if (at) from = align_up(g.at(*at), 4096), kept_->lent = true;
    const auto take = [&](size_t x) { if (!at) return g.take(x, kStorage | kSource | kTarget, kOnCard, 0); Room r; r.buffer = g.arenas_[at->arena].room.buffer; r.from = from; r.bytes = align_up(x, 4096); r.part = true; from += r.bytes; return r; };
    try {
        g.work_ = take(bytes); g.up_ = g.take(there, kSource, kSeen | kInStep, 0); g.down_ = g.take(back, kTarget, kSeen | kInStep, kCached);
        for (size_t x : more) { Arena a; a.room = take(x); a.used = a.room.bytes; g.arenas_.push_back(a); }
    } catch (...) { end(); throw; }
    g.free_sets();
}
void Gpu::Aside::end() {
    if (g_.open_) { g_.f_.EndCommandBuffer(g_.commands_); g_.open_ = false; }
    g_.free_sets(); g_.f_.DeviceWaitIdle(g_.device_); g_.f_.ResetFences(g_.device_, 1, &g_.fence_); for (Room* r : {&g_.up_, &g_.down_, &g_.work_}) g_.drop(*r);
    while (int(g_.arenas_.size()) > first_) { g_.drop(g_.arenas_.back().room); g_.arenas_.pop_back(); }
    g_.up_ = kept_->up; g_.down_ = kept_->down; g_.work_ = kept_->work; if (kept_->lent) g_.lends(0);
}
Gpu::Aside::~Aside() { end(); }
uint8_t* Gpu::stage(size_t bytes) { if (!plan_) f_.DeviceWaitIdle(device_); drop(stage_); stage_ = take(bytes, kSource | kTarget, kSeen | kInStep, kCached); return static_cast<uint8_t*>(stage_.host); }
void Gpu::see(uint8_t* p, uint64_t bytes) {
    constexpr uintptr_t kStep = 65536;  // no driver asks for more than that
    if (!seen_.empty()) f_.DeviceWaitIdle(device_);  // it may still be fetching
    for (auto& r : seen_) drop(r);
    seen_from_ = align_up(reinterpret_cast<uintptr_t>(p), kStep); seen_end_ = std::max(seen_from_, (reinterpret_cast<uintptr_t>(p) + bytes) / kStep * kStep); refused_ = !foreign_ || seen_end_ == seen_from_;
    seen_.assign(refused_ ? 0 : (seen_end_ - 1) / kPiece - seen_from_ / kPiece + 1, {});
}
bool Gpu::refuse(const char* why) { refused_ = true; std::fprintf(stderr, "RAM is copied for the graphics card: %s\n", why); return false; }
bool Gpu::look_at(size_t i) {
    Room& r = seen_[i]; if (r.buffer) return true;
    if (refused_ || !foreign_) return false;
    const uintptr_t first = (seen_from_ / kPiece + i) * kPiece, from = std::max(first, seen_from_), end = std::min(first + kPiece, seen_end_); ForeignNeeds can; ForeignBuffer as;
    if (foreign_(device_, 0x80, reinterpret_cast<void*>(from), &can) != SUCCESS) return refuse("the driver does not take it");
    BufferCreate c{.next = &as, .size = end - from, .usage = kSource | (returns_ ? kTarget : 0)}; if (families_[0] != families_[1]) c.sharing = 1, c.families = 2, c.family = families_; if (f_.CreateBuffer(device_, &c, nullptr, &r.buffer) != SUCCESS) { r.buffer = 0; return refuse("no buffer"); }
    Needs n; f_.GetBufferMemoryRequirements(device_, r.buffer, &n); int kind = -1; for (uint32_t k = memory_.types; k-- > 0;) if ((n.types & can.types) >> k & 1 && usual(k, kSeen | kInStep)) kind = int(k);
    Foreign in{.at = reinterpret_cast<void*>(from)}; Allocate a{.next = &in, .size = end - from, .kind = uint32_t(kind)};
    if (kind >= 0 && n.size <= end - from && f_.AllocateMemory(device_, &a, nullptr, &r.memory) != SUCCESS) r.memory = 0;
    if (!r.memory || f_.BindBufferMemory(device_, r.buffer, r.memory, 0) != SUCCESS) { drop(r); return refuse("the driver takes no more"); }
    return true;
}
bool Gpu::sees(const uint8_t* p, size_t bytes) {
    const auto at = reinterpret_cast<uintptr_t>(p); if (seen_.empty() || !foreign_ || !bytes || at < seen_from_ || at + bytes > seen_end_) return false;
    for (size_t i = at / kPiece; i <= (at + bytes - 1) / kPiece; i++) if (!look_at(i - seen_from_ / kPiece)) return false;
    return true;
}
void Gpu::unsee(const uint8_t* p, size_t bytes) {
    const auto at = reinterpret_cast<uintptr_t>(p); for (size_t i = 0; i < seen_.size(); i++) if (const uintptr_t first = (seen_from_ / kPiece + i) * kPiece; seen_[i].buffer && at < first + kPiece && at + bytes > first) drop(seen_[i]);
}
bool Gpu::proves(Block b, const uint8_t* p, size_t bytes) {
    Room back = take(bytes, kTarget, kSeen | kInStep, kCached); struct Drop { Gpu& g; Room& r; ~Drop() { g.drop(r); } } end{*this, back};  // not the usual one, in which a report may lie
    const Copy c{at(b), 0, bytes}; begin(); up_from(b, p, bytes); then(); f_.CmdCopyBuffer(commands_, arenas_[b.arena].room.buffer, back.buffer, 1, &c); run();
    if (!std::memcmp(back.host, p, bytes)) return true;
    foreign_ = nullptr; return refuse("something else came");
}
// Before anything depends on it: what is written later has to come, too.
void Gpu::try_direct() {
    if (const auto f = foreign_; f && !tries(true)) { foreign_ = f; if (!tries(false)) foreign_ = nullptr; }
}
bool Gpu::tries(bool back) {
    constexpr size_t kBytes = 65536; returns_ = back; Buffer b(3 * kBytes); struct End { Gpu& g; ~End() { g.see(nullptr, 0); for (auto& a : g.arenas_) g.drop(a.room); g.arenas_.clear(); } } end{*this};
    arenas_.push_back({take(kBytes, kSource | kTarget, kOnCard, 0)}); see(b.p, b.n); uint8_t* p = reinterpret_cast<uint8_t*>(align_up(reinterpret_cast<uintptr_t>(b.p), kBytes));
    for (uint32_t k = 1; k < 4; k++) { for (size_t i = 0; i < kBytes; i++) p[i] = uint8_t((i * 2654435761u + k * 97) >> 16); if (!sees(p, kBytes) || !proves({0, 0}, p, kBytes)) return false; if (!back) continue; const std::vector<uint8_t> was(p, p + kBytes); std::memset(p, 0, kBytes); begin(); down_into({0, 0}, p, kBytes); run(); if (std::memcmp(p, was.data(), kBytes)) return false; }
    return true;
}
void Gpu::up_from(Block b, const uint8_t* p, size_t bytes) { copy(commands_, b, p, bytes); }
void Gpu::down_into(Block b, uint8_t* p, size_t bytes) { copy(commands_, b, p, bytes, true); }
void Gpu::alone(const std::string& why) { if (!alone_.exchange(true)) std::fprintf(stderr, "the graphics card does not copy and compute at once: %s\n", why.c_str()); }
void Gpu::fetch(int way, const std::vector<Piece>& pieces) {
    Way& w = ways_[way]; if (lost_) throw GpuError("it has failed before");
    if (w.sent) { f_.DeviceWaitIdle(device_); f_.DestroySemaphore(device_, w.done, nullptr); w.done = 0; w.sent = false; }  // a pass was broken off before anybody waited for it
    if (const SemaphoreCreate c; !w.done) check(f_.CreateSemaphore(device_, &c, nullptr, &w.done), "semaphore");
    CommandsBegin b; check(f_.BeginCommandBuffer(w.list, &b), "begin"); for (auto& p : pieces) copy(w.list, p.to, p.from, p.bytes);
    check(f_.EndCommandBuffer(w.list), "end"); const Submit s{.commands = &w.list, .signals = 1, .signal = &w.done}; check(f_.QueueSubmit(aside_, 1, &s, 0), "send"); w.sent = true;
}
void Gpu::copy(Commands list, Block b, const uint8_t* p, size_t bytes, bool back) {
    for (uintptr_t at = reinterpret_cast<uintptr_t>(p), to = this->at(b); bytes;) {
        const uintptr_t first = at / kPiece * kPiece; const size_t n = std::min<size_t>(bytes, first + kPiece - at); const uint64_t here = at - std::max(first, seen_from_); const Copy c = back ? Copy{to, here, n} : Copy{here, to, n};
        const Handle ram = seen_[at / kPiece - seen_from_ / kPiece].buffer, card = arenas_[b.arena].room.buffer; f_.CmdCopyBuffer(list, back ? card : ram, back ? ram : card, 1, &c); at += n; to += n; bytes -= n;
    }
}
// One set for each arena: its weights and the working memory.
void Gpu::bind_sets() {
    if (sets_ || arenas_.empty()) return;
    if (!work_.buffer) work(1 << 20);
    const uint32_t n = uint32_t(arenas_.size()); const PoolSize size{7, 2 * n}; PoolCreate c{.sets = n, .sizes = 1, .size = &size}; check(f_.CreateDescriptorPool(device_, &c, nullptr, &sets_), "sets");
    for (auto& a : arenas_) {
        SetAllocate sa{.pool = sets_, .count = 1, .layout = &set_layout_}; check(f_.AllocateDescriptorSets(device_, &sa, &a.set), "set");
        const BufferPart b[2] = {{a.room.buffer, a.room.from, a.room.bytes}, {work_.buffer, work_.from, work_.bytes}}; const WriteSet w[2] = {{.set = a.set, .binding = 0, .buffer = &b[0]}, {.set = a.set, .binding = 1, .buffer = &b[1]}}; f_.UpdateDescriptorSets(device_, 2, w, 0, nullptr);
    }
}
int Gpu::shader(const uint32_t* words, size_t bytes) {
    if (plan_) return 0;
    ShaderCreate c{.bytes = bytes, .words = words}; Handle h = 0; check(f_.CreateShaderModule(device_, &c, nullptr, &h), "program"); shaders_.push_back(h); return int(shaders_.size()) - 1;
}
Handle Gpu::program(int shader, const uint32_t* v, uint32_t n) {
    for (auto& p : programs_) if (p.shader == shader && std::equal(p.constants.begin(), p.constants.end(), v, v + n)) return p.handle;
    std::vector<Constant> at(n); for (uint32_t i = 0; i < n; i++) at[i] = {i, i * 4, 4};
    const Constants cs{n, at.data(), n * size_t(4), v}; Handle h = 0;
    ComputeCreate c{.stage = {.shader = shaders_[shader], .constants = &cs}, .layout = layout_}; check(f_.CreateComputePipelines(device_, 0, 1, &c, nullptr, &h), "program"); programs_.push_back({shader, {v, v + n}, h}); return h;
}

Gpu::Arena& Gpu::space(uint64_t least, uint64_t all) {
    if (arenas_.empty() || arenas_.back().room.bytes - arenas_.back().used < least) {
        const uint64_t want = std::min({range_, std::max(kArena, least), align_up(std::max(all, least), 4096), left() / 4096 * 4096}); if (want < least) throw GpuError("its memory is full");
        Arena a; a.room = take(want, kStorage | kSource | kTarget, kOnCard, 0); arenas_.push_back(a); free_sets();
    }
    return arenas_.back();
}
Gpu::Block Gpu::room(size_t bytes, bool zeros) {
    bytes = align_up(bytes, 4); Arena& a = space(bytes, expected_ + bytes); const Block b{int(arenas_.size()) - 1, uint32_t(a.used / 4)}; a.used += bytes; if (zeros) transfer(b, nullptr, bytes, true); return b;
}
void Gpu::write(Block b, const void* from, size_t bytes) { transfer(b, static_cast<uint8_t*>(const_cast<void*>(from)), bytes, true); }
void Gpu::read(Block b, void* to, size_t bytes) { transfer(b, static_cast<uint8_t*>(to), bytes, false); }
void Gpu::transfer(Block b, uint8_t* host, size_t bytes, bool there) {
    if (plan_) return;
    if (!there && !down_.buffer) work(1 << 20);
    for (size_t done = 0; done < bytes;) {
        const size_t k = std::min<size_t>(bytes - done, there ? kStage : down_.bytes & ~uint64_t(1)); const Handle card = arenas_[b.arena].room.buffer; const uint64_t at = this->at(b) + done;
        if (there) { if (host) std::memcpy(up_.host, host + done, k); else std::memset(up_.host, 0, k); }
        begin(); const Copy c = there ? Copy{0, at, k} : Copy{at, 0, k};
        if (there) { f_.CmdCopyBuffer(commands_, up_.buffer, card, 1, &c); then(); } else f_.CmdCopyBuffer(commands_, card, down_.buffer, 1, &c);
        run(); if (!there) std::memcpy(host + done, down_.host, k);
        done += k;
    }
}
int Gpu::put(const QMat& m) {
    if (m.card >= 0) return m.card;
    if (!takes(m.fmt)) throw GpuError("a layout the card does not know");
    const size_t stride = group_layout(m.fmt, m.nc).stride; Matrix r; r.fmt = m.fmt; r.nc = m.nc; r.lut = m.lut; const uint8_t* from = m.data;
    for (int left = m.groups(); left > 0;) {
        Arena& a = space(stride, std::max<uint64_t>(expected_, uint64_t(left) * stride)); const int g = (int)std::min<uint64_t>(left, (a.room.bytes - a.used) / stride); const uint64_t bytes = uint64_t(g) * stride;
        r.part.push_back({int(arenas_.size()) - 1, uint32_t(a.used / 4), g}); write({r.part.back().arena, r.part.back().at}, from, bytes);
        a.used += bytes; from += bytes; left -= g; expected_ -= std::min(expected_, bytes);
    }
    matrices_.push_back(std::move(r)); return int(matrices_.size()) - 1;
}
int Gpu::lend(const QMat& m, Block at) {
    if (!takes(m.fmt)) throw GpuError("a layout the card does not know");
    Matrix r; r.fmt = m.fmt; r.nc = m.nc; r.lut = m.lut; r.part.push_back({at.arena, at.at, m.groups()}); matrices_.push_back(std::move(r)); return int(matrices_.size()) - 1;
}
void Gpu::put_input(Fmt f, int nc, const QInput& in, uint8_t* to) {
    if (floats(f)) { std::memcpy(to, in.x, size_t(nc) * 4); return; }
    std::memcpy(to, in.q, nc); std::memcpy(to + nc, in.scale, nc / 32 * 4); std::memcpy(to + nc + nc / 32 * 4, in.sum16, nc / 16 * 4);
}

void Gpu::begin(bool stops) { stops_ = stops; CommandsBegin b; check(f_.BeginCommandBuffer(commands_, &b), "begin"); open_ = true; if (clock_) f_.CmdResetQueryPool(commands_, clock_, 0, 2), f_.CmdWriteTimestamp(commands_, 1, clock_, 0); then(); }  // what the list before wrote is there after its fence, but not yet to be seen by this one
void Gpu::barrier(Flags from_stage, Flags to_stage, Flags from, Flags to) { const Barrier b{.from = from, .to = to}; f_.CmdPipelineBarrier(commands_, from_stage, to_stage, 0, 1, &b, 0, nullptr, 0, nullptr); }
void Gpu::up(size_t at, size_t bytes, size_t from) { const Copy c{from, work_.from + at, bytes}; f_.CmdCopyBuffer(commands_, up_.buffer, work_.buffer, 1, &c); }
void Gpu::down(size_t at, size_t bytes, size_t to) { const Copy c{work_.from + at, to, bytes}; f_.CmdCopyBuffer(commands_, work_.buffer, down_.buffer, 1, &c); }
void Gpu::up_to(Block b, size_t from, size_t bytes) { const Copy c{from, at(b), bytes}; f_.CmdCopyBuffer(commands_, up_.buffer, arenas_[b.arena].room.buffer, 1, &c); }
void Gpu::up_stage(Block b, size_t from, size_t bytes) { const Copy c{from, at(b), bytes}; f_.CmdCopyBuffer(commands_, stage_.buffer, arenas_[b.arena].room.buffer, 1, &c); }
void Gpu::down_stage(Block b, size_t to, size_t bytes) { const Copy c{at(b), to, bytes}; f_.CmdCopyBuffer(commands_, arenas_[b.arena].room.buffer, stage_.buffer, 1, &c); }
void Gpu::down_from(Block b, size_t to, size_t bytes) { const Copy c{at(b), to, bytes}; f_.CmdCopyBuffer(commands_, arenas_[b.arena].room.buffer, down_.buffer, 1, &c); }
void Gpu::move(Block b, size_t at, size_t bytes, bool out) {
    const Handle own = arenas_[b.arena].room.buffer; const uint64_t o = this->at(b), in = work_.from + at; const Copy c = out ? Copy{in, o, bytes} : Copy{o, in, bytes}; f_.CmdCopyBuffer(commands_, out ? work_.buffer : own, out ? own : work_.buffer, 1, &c);
}
void Gpu::then() { barrier(kCompute | kTransfer, kCompute | kTransfer, kShaderWrite | kTransferWrite, kShaderRead | kShaderWrite | kTransferRead | kTransferWrite); }
void Gpu::product(int matrix, size_t from, size_t step_in, int n, size_t to, size_t step_out, int first, int end) {
    bind_sets(); const Matrix& m = matrices_[matrix]; const auto L = group_layout(m.fmt, m.nc); auto w = [](size_t bytes) { return uint32_t(bytes / 4); };
    uint32_t table[5]; const float unit = coded(m.fmt) && m.fmt != Fmt::K2 && m.fmt != Fmt::K3 ? kLutUnit[m.lut] : 1.0f; std::memcpy(table, &unit, 4); std::memcpy(table + 1, kLut[coded(m.fmt) && m.fmt != Fmt::K2 && m.fmt != Fmt::K3 ? m.lut : 0], 16);
    for (int i = 0; i < n;) {
        const int k = std::min(kAtOnce, n - i);
        const uint32_t rows = k > 4 ? 1 : 4, constants[] = {uint32_t(m.fmt), uint32_t(k), stops_, rows, table[0], table[1], table[2], table[3], table[4]};  // of an invocation: with more vectors the sums of four would not fit into registers
        f_.CmdBindPipeline(commands_, 1, program(coded(m.fmt), constants, coded(m.fmt) ? 9 : 4)); int g = 0;  // of the part
        for (auto& p : m.part) {
            const int a = std::max(first, g), e = std::min(end, g + p.groups);
            if (a < e) {
                f_.CmdBindDescriptorSets(commands_, 1, layout_, 0, 1, &arenas_[p.arena].set, 0, nullptr);
                const Push u{uint32_t(p.at + w(L.stride) * size_t(a - g)), w(L.stride), w(L.extra), w(L.scales), w(L.mins), w(L.d), w(L.dmin), uint32_t(e - a) * kRows, uint32_t(m.nc),
                    w(from + i * step_in), w(step_in), w(to + i * step_out + size_t(a - first) * kRows * 4), w(step_out)};
                f_.CmdPushConstants(commands_, layout_, 0x20, 0, sizeof u, &u); f_.CmdDispatch(commands_, (uint32_t(e - a) * kRows + kLocal * rows - 1) / (kLocal * rows), 1, 1);
            }
            g += p.groups;
        }
        i += k;
    }
}
void Gpu::step(int shader, std::initializer_list<uint32_t> constants, int arena, const void* push, size_t bytes, uint32_t x, uint32_t y, uint32_t z) {
    bind_sets(); f_.CmdBindPipeline(commands_, 1, program(shader, constants.begin(), uint32_t(constants.size()))); f_.CmdBindDescriptorSets(commands_, 1, layout_, 0, 1, &arenas_[arena].set, 0, nullptr);
    f_.CmdPushConstants(commands_, layout_, 0x20, 0, uint32_t(bytes), push); f_.CmdDispatch(commands_, x, y, z);
}
void Gpu::run() {
    barrier(kTransfer, kHost, kTransferWrite, kHostRead); if (clock_) f_.CmdWriteTimestamp(commands_, 0x2000, clock_, 1);
    check(f_.EndCommandBuffer(commands_), "end"); open_ = false; if (lost_) throw GpuError("it has failed before"); std::vector<Handle> first; for (int w : std::exchange(awaited_, {})) if (std::exchange(ways_[w].sent, false)) first.push_back(ways_[w].done);
    const std::vector<Flags> at(first.size(), kCompute | kTransfer); const Submit s{.waits = uint32_t(first.size()), .wait = first.data(), .wait_at = at.data(), .commands = &commands_};
    const double t = now_s(); check(f_.QueueSubmit(queue_, 1, &s, fence_), "send"); check(f_.WaitForFences(device_, 1, &fence_, 1, uint64_t(20) * 1000000000), "wait"); took_ = now_s() - t; check(f_.ResetFences(device_, 1, &fence_), "fence");
    uint64_t ticks[2]; did.lists++; did.lists_s += took_; if (clock_ && f_.GetQueryPoolResults(device_, clock_, 0, 2, sizeof ticks, ticks, 8, 1) == SUCCESS) did.card_s += std::min(took_, double((ticks[1] - ticks[0]) & clock_bits_) * properties_.tick * 1e-9);
}
std::string Gpu::Work::line(double seconds) const {
    if (passes < 1) return "";
    const double ms = 1000 / passes; char c[80], b[400];
    if (card_s > 0) std::snprintf(c, sizeof c, "%.1f ms it computed, %.1f around its lists", card_s * ms, (lists_s - card_s) * ms); else std::snprintf(c, sizeof c, "%.1f ms in its lists", lists_s * ms);
    std::snprintf(b, sizeof b, "graphics card, each of %.0f passes: %.1f ms, %.1f lists, %.1f stops; %s, %.1f waiting for the SSD, %.1f the rest; %.1f experts from RAM, %.1f from the SSD, %.1f back to RAM, for which at most %.1f ms were waited", passes, seconds * ms, lists / passes, stops / passes, c, ssd_s * ms, (seconds - lists_s - ssd_s) * ms, ram / passes, disk / passes, back / passes, back_s * ms); return b;
}

}  // namespace mk
