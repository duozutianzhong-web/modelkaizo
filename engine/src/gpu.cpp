#include "gpu.h"

#include <algorithm>
#include <utility>
#include <cstring>

#ifdef _WIN32
#include <windows.h>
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
constexpr int kLocal = 64;  // rows of a work group, as in product.comp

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
std::unique_ptr<Gpu> Gpu::open(int which, uint64_t limit, std::string& why, bool plain) {
    std::unique_ptr<Gpu> g(new Gpu); g->instance_ = begin_vulkan(g->library_, g->f_, why); if (!g->instance_) return nullptr;
    const auto p = cards(g->f_, g->instance_); std::vector<Info> all; for (Physical x : p) all.push_back(describe(g->f_, x));
    // Only a card with memory of its own is chosen without being asked for: the others share the RAM, which has its own limit.
    if (which < 0) for (size_t i = 0; i < all.size(); i++) if (all[i].kind == 2 && (which < 0 || all[i].free > all[which].free)) which = int(i);
    if (which < 0 || which >= (int)p.size()) { why = "no graphics card with memory of its own"; return nullptr; }
    g->card_ = p[which]; g->info_ = all[which]; if (plain) g->info_.dot = false;
    try { g->start(limit); } catch (const GpuError& e) { why = g->info_.name + ": " + e.what(); return nullptr; }
    return g;
}
void Gpu::check(int32_t r, const char* what) const { if (r != SUCCESS) throw GpuError(std::string("the graphics card failed: ") + what + " (" + std::to_string(r) + ")"); }

void Gpu::start(uint64_t limit) {
    f_.GetPhysicalDeviceProperties(card_, &properties_); Memory2 m; f_.GetPhysicalDeviceMemoryProperties2(card_, &m); memory_ = m.memory;
    limit_ = limit ? limit : info_.free / 10 * 8; range_ = std::min<uint64_t>(properties_.max_range, uint64_t(1) << 32) / 4096 * 4096;
    uint32_t n = 0; f_.GetPhysicalDeviceQueueFamilyProperties(card_, &n, nullptr); std::vector<QueueFamily> q(n); f_.GetPhysicalDeviceQueueFamilyProperties(card_, &n, q.data());
    int best = -1; for (uint32_t i = 0; i < n; i++) if ((q[i].flags & 2) && q[i].count && (best < 0 || ((q[best].flags & 1) && !(q[i].flags & 1)))) best = int(i);  // rather one that does not draw the screen
    if (best < 0) throw GpuError("it cannot compute");
    family_ = uint32_t(best);
    const float priority = 1; QueueCreate qc{.family = family_, .count = 1, .priority = &priority}; const char* ext[] = {"VK_KHR_shader_integer_dot_product"}; DotFeatures dot; dot.dot = 1;
    DeviceCreate dc{.next = info_.dot ? &dot : nullptr, .queues = 1, .queue = &qc, .extensions = info_.dot, .extension = ext}; check(f_.CreateDevice(card_, &dc, nullptr, &device_), "start");
    bool all = true;
#define MK_X(name, result, args) f_.name = reinterpret_cast<decltype(f_.name)>(f_.GetDeviceProcAddr(device_, "vk" #name)); all = all && f_.name;
    MK_VK_DEVICE(MK_X)
#undef MK_X
    if (!all) throw GpuError("its driver is incomplete");
    f_.GetDeviceQueue(device_, family_, 0, &queue_);
    CommandPoolCreate cp{.family = family_}; check(f_.CreateCommandPool(device_, &cp, nullptr, &pool_), "command pool"); CommandsAllocate ca{.pool = pool_}; check(f_.AllocateCommandBuffers(device_, &ca, &commands_), "command list");
    FenceCreate fc; check(f_.CreateFence(device_, &fc, nullptr, &fence_), "fence");
    const Binding b[2] = {{0, 7, 1, 0x20, nullptr}, {1, 7, 1, 0x20, nullptr}}; SetLayoutCreate sl{.bindings = 2, .binding = b}; check(f_.CreateDescriptorSetLayout(device_, &sl, nullptr, &set_layout_), "layout");
    SetLayoutCreate sl2{.bindings = 1, .binding = b}; check(f_.CreateDescriptorSetLayout(device_, &sl2, nullptr, &state_layout_), "layout");
    const PoolSize size{7, kStates}; PoolCreate pc{.sets = kStates, .sizes = 1, .size = &size}; check(f_.CreateDescriptorPool(device_, &pc, nullptr, &state_sets_), "sets");
    const Handle both[2] = {set_layout_, state_layout_}; const PushRange range{0x20, 0, 128}; LayoutCreate lc{.sets = 2, .set = both, .pushes = 1, .push = &range}; check(f_.CreatePipelineLayout(device_, &lc, nullptr, &layout_), "layout");
    ShaderCreate sc{.bytes = info_.dot ? sizeof k_product_dot : sizeof k_product, .words = info_.dot ? k_product_dot : k_product}; check(f_.CreateShaderModule(device_, &sc, nullptr, &shader_), "program");
    ShaderCreate sc2{.bytes = sizeof k_layer, .words = k_layer}; check(f_.CreateShaderModule(device_, &sc2, nullptr, &steps_), "program");
    up_ = take(kStage, kSource, kSeen | kInStep, 0);
}
Gpu::~Gpu() {
    if (device_ && f_.DestroyDevice) {
        if (f_.DeviceWaitIdle) f_.DeviceWaitIdle(device_);
        for (auto& a : arenas_) drop(a.room);
        for (auto& k : kept_) drop(k.room);
        drop(feed_); drop(up_); drop(down_); drop(work_);
        for (auto& p : programs_) f_.DestroyPipeline(device_, p.second, nullptr);
        if (sets_) f_.DestroyDescriptorPool(device_, sets_, nullptr);
        if (state_sets_) f_.DestroyDescriptorPool(device_, state_sets_, nullptr);
        if (steps_) f_.DestroyShaderModule(device_, steps_, nullptr);
        if (state_layout_) f_.DestroyDescriptorSetLayout(device_, state_layout_, nullptr);
        if (shader_) f_.DestroyShaderModule(device_, shader_, nullptr);
        if (layout_) f_.DestroyPipelineLayout(device_, layout_, nullptr);
        if (set_layout_) f_.DestroyDescriptorSetLayout(device_, set_layout_, nullptr);
        if (fence_) f_.DestroyFence(device_, fence_, nullptr);
        if (pool_) f_.DestroyCommandPool(device_, pool_, nullptr);
        f_.DestroyDevice(device_, nullptr);
    }
    if (instance_) f_.DestroyInstance(instance_, nullptr);
}

Gpu::Room Gpu::take(uint64_t bytes, Flags usage, Flags must, Flags should) {
    const bool own = must & kOnCard; bytes = align_up(bytes, 4096); if (own && used_ + bytes > limit_) throw GpuError("its memory is full");
    Room r; r.bytes = bytes | !own; if (own) used_ += bytes;  // odd: not the card's, see drop()
    BufferCreate c{.size = bytes, .usage = usage}; if (const int32_t e = f_.CreateBuffer(device_, &c, nullptr, &r.buffer); e != SUCCESS) { r.buffer = 0; drop(r); check(e, "buffer"); }
    Needs n; f_.GetBufferMemoryRequirements(device_, r.buffer, &n);
    int kind = -1; for (const Flags want : {must | should, must}) for (uint32_t i = 0; kind < 0 && i < memory_.types; i++) if ((n.types >> i & 1) && (memory_.type[i].flags & want) == want) kind = int(i);
    Allocate a{.size = n.size, .kind = uint32_t(kind)}; int32_t e = kind < 0 ? -1 : f_.AllocateMemory(device_, &a, nullptr, &r.memory);
    if (e == SUCCESS) e = f_.BindBufferMemory(device_, r.buffer, r.memory, 0);
    if (e == SUCCESS && (must & kSeen)) e = f_.MapMemory(device_, r.memory, 0, ~uint64_t(0), 0, &r.host);
    if (e != SUCCESS) { drop(r); check(e, "memory"); }
    return r;
}
void Gpu::drop(Room& r) {
    if (r.buffer) f_.DestroyBuffer(device_, r.buffer, nullptr);
    if (r.memory) f_.FreeMemory(device_, r.memory, nullptr);
    if (r.bytes && !(r.bytes & 1)) used_ -= r.bytes;
    r = {};
}
void Gpu::work(size_t bytes) {
    if (work_.bytes >= bytes && work_.buffer) return;
    if (bytes > range_) throw GpuError("too much at once");
    f_.DeviceWaitIdle(device_); drop(work_); drop(down_); work_ = take(bytes, kStorage | kSource | kTarget, kOnCard, 0); down_ = take(bytes, kTarget, kSeen | kInStep, kCached);
    if (up_.bytes < bytes) { drop(up_); up_ = take(bytes, kSource, kSeen | kInStep, 0); }
    if (sets_) f_.DestroyDescriptorPool(device_, sets_, nullptr);
    sets_ = 0;
}
// One set for each arena: its weights and the working memory.
void Gpu::bind_sets() {
    if (sets_ || arenas_.empty()) return;
    if (!work_.buffer) work(1 << 20);
    const uint32_t n = uint32_t(arenas_.size()); const PoolSize size{7, 2 * n}; PoolCreate c{.sets = n, .sizes = 1, .size = &size}; check(f_.CreateDescriptorPool(device_, &c, nullptr, &sets_), "sets");
    for (auto& a : arenas_) {
        SetAllocate sa{.pool = sets_, .count = 1, .layout = &set_layout_}; check(f_.AllocateDescriptorSets(device_, &sa, &a.set), "set");
        const BufferPart b[2] = {{a.room.buffer, 0, a.room.bytes}, {work_.buffer, 0, work_.bytes}}; const WriteSet w[2] = {{.set = a.set, .binding = 0, .buffer = &b[0]}, {.set = a.set, .binding = 1, .buffer = &b[1]}}; f_.UpdateDescriptorSets(device_, 2, w, 0, nullptr);
    }
}
Handle Gpu::program(uint32_t id, Handle shader, uint32_t x, uint32_t y, uint32_t z) {
    for (auto& p : programs_) if (p.first == id) return p.second;
    const uint32_t v[3] = {x, y, z}; const Constant at[3] = {{0, 0, 4}, {1, 4, 4}, {2, 8, 4}}; const Constants cs{3, at, sizeof v, v}; Handle h = 0;
    ComputeCreate c{.stage = {.shader = shader, .constants = &cs}, .layout = layout_}; check(f_.CreateComputePipelines(device_, 0, 1, &c, nullptr, &h), "program"); programs_.push_back({id, h}); return h;
}

void Gpu::send(const Room& to, uint64_t at, const uint8_t* from, uint64_t bytes) {
    for (uint64_t done = 0; done < bytes;) {
        const uint64_t k = std::min(bytes - done, kStage); std::memcpy(up_.host, from + done, k); begin(); const Copy c{0, at + done, k}; f_.CmdCopyBuffer(commands_, up_.buffer, to.buffer, 1, &c);
        barrier(kTransfer, kCompute, kTransferWrite, kShaderRead); run(); done += k;
    }
}
Gpu::Arena& Gpu::arena(uint64_t least, uint64_t wanted) {
    if (arenas_.empty() || arenas_.back().room.bytes - arenas_.back().used < least) {
        const uint64_t want = std::min({range_, kArena, align_up(std::max(expected_, wanted), 4096), left() / 4096 * 4096}); if (want < least) throw GpuError("its memory is full");
        Arena a; a.room = take(want, kStorage | kTarget | kSource, kOnCard, 0); arenas_.push_back(a); if (sets_) { f_.DeviceWaitIdle(device_); f_.DestroyDescriptorPool(device_, sets_, nullptr); sets_ = 0; }
    }
    return arenas_.back();
}
int Gpu::reserve(uint64_t bytes) {
    bytes = align_up(bytes, 64); Arena& a = arena(bytes, bytes); places_.push_back({int(arenas_.size()) - 1, a.used, bytes}); a.used += bytes; expected_ -= std::min(expected_, bytes);
    if (bytes > feed_step_) { if (fed_) throw GpuError("a place that is too large"); drop(feed_); feed_ = take(bytes * kFeeds, kSource, kSeen | kInStep, 0); feed_step_ = bytes; }
    return int(places_.size()) - 1;
}
void Gpu::feed(int place, const uint8_t* from, uint64_t bytes) { std::memcpy(static_cast<uint8_t*>(feed_.host) + fed_ * feed_step_, from, bytes); feeds_[fed_++] = {place, bytes}; }
void Gpu::swap(const std::vector<Swap>& all) {
    if (fed_) { begin(); run(); }
    work(feed_step_ * kFeeds); for (auto& s : all) feed(s.place, s.ram, s.bytes);
    const int n = std::exchange(fed_, 0); begin();
    for (int i = 0; i < n; i++) { const Place& p = places_[feeds_[i].place]; const Copy c{p.at, i * feed_step_, feeds_[i].bytes}; f_.CmdCopyBuffer(commands_, arenas_[p.arena].room.buffer, down_.buffer, 1, &c); }
    then(); fed_ = n; feeds(); run(); for (int i = 0; i < n; i++) std::memcpy(all[i].ram, back() + i * feed_step_, all[i].bytes);
}
int Gpu::put(const QMat& m) {
    if (!takes(m.fmt)) throw GpuError("a layout the card does not know");
    const size_t stride = group_layout(m.fmt, m.nc).stride; Matrix r; r.fmt = m.fmt; r.nc = m.nc; r.lut = m.lut; const uint8_t* from = m.data;
    for (int left = m.groups(); left > 0;) {
        Arena& a = arena(stride, uint64_t(left) * stride); const int g = (int)std::min<uint64_t>(left, (a.room.bytes - a.used) / stride); const uint64_t bytes = uint64_t(g) * stride;
        r.part.push_back({int(arenas_.size()) - 1, uint32_t(a.used / 4), g});
        send(a.room, a.used, from, bytes); a.used += bytes; from += bytes; left -= g; expected_ -= std::min(expected_, bytes);
    }
    matrices_.push_back(std::move(r)); return int(matrices_.size()) - 1;
}
void Gpu::put_input(Fmt f, int nc, const QInput& in, uint8_t* to) {
    if (floats(f)) { std::memcpy(to, in.x, size_t(nc) * 4); return; }
    std::memcpy(to, in.q, nc); std::memcpy(to + nc, in.scale, nc / 32 * 4); std::memcpy(to + nc + nc / 32 * 4, in.sum16, nc / 16 * 4);
}

void Gpu::begin() {
    if (sent_) finish();
    CommandsBegin b; check(f_.BeginCommandBuffer(commands_, &b), "begin"); open_ = true; if (fed_) feeds();
}
void Gpu::feeds() {
    for (int i = 0; i < fed_; i++) { const Place& p = places_[feeds_[i].place]; const Copy c{i * feed_step_, p.at, feeds_[i].bytes}; f_.CmdCopyBuffer(commands_, feed_.buffer, arenas_[p.arena].room.buffer, 1, &c); }
    then(); fed_ = 0;  // the next feed() comes after finish()
}
void Gpu::barrier(Flags from_stage, Flags to_stage, Flags from, Flags to) { const Barrier b{.from = from, .to = to}; f_.CmdPipelineBarrier(commands_, from_stage, to_stage, 0, 1, &b, 0, nullptr, 0, nullptr); }
void Gpu::up(size_t at, size_t bytes) { const Copy c{at, at, bytes}; f_.CmdCopyBuffer(commands_, up_.buffer, work_.buffer, 1, &c); }
void Gpu::down(size_t at, size_t bytes) { const Copy c{at, at, bytes}; f_.CmdCopyBuffer(commands_, work_.buffer, down_.buffer, 1, &c); }
void Gpu::then() { barrier(kCompute | kTransfer, kCompute | kTransfer, kShaderWrite | kTransferWrite, kShaderRead | kShaderWrite | kTransferRead | kTransferWrite); }
void Gpu::product(int matrix, size_t from, size_t step_in, int n, size_t to, size_t step_out, int first, int end) { product(matrices_[matrix], from, step_in, n, to, step_out, first, end); }
void Gpu::product(int place, uint64_t offset, const QMat& m, size_t from, size_t step_in, int n, size_t to, size_t step_out) {
    Matrix x; x.fmt = m.fmt; x.nc = m.nc; x.lut = m.lut; x.part.push_back({places_[place].arena, uint32_t((places_[place].at + offset) / 4), m.groups()}); product(x, from, step_in, n, to, step_out, 0, m.groups());
}
void Gpu::product(const Matrix& m, size_t from, size_t step_in, int n, size_t to, size_t step_out, int first, int end) {
    bind_sets(); const auto L = group_layout(m.fmt, m.nc); auto w = [](size_t bytes) { return uint32_t(bytes / 4); };
    for (int i = 0; i < n;) {
        int k = kAtOnce; while (k > n - i) k /= 2;
        f_.CmdBindPipeline(commands_, 1, program(uint32_t(m.fmt) * 256 + m.lut * 16 + uint32_t(k), shader_, uint32_t(m.fmt), uint32_t(k), m.lut)); int g = 0;  // of the part
        for (auto& p : m.part) {
            const int a = std::max(first, g), e = std::min(end, g + p.groups);
            if (a < e) {
                f_.CmdBindDescriptorSets(commands_, 1, layout_, 0, 1, &arenas_[p.arena].set, 0, nullptr);
                const Push u{uint32_t(p.at + w(L.stride) * size_t(a - g)), w(L.stride), w(L.extra), w(L.scales), w(L.mins), w(L.d), w(L.dmin), uint32_t(e - a) * kRows, uint32_t(m.nc),
                    w(from + i * step_in), w(step_in), w(to + i * step_out + size_t(a - first) * kRows * 4), w(step_out)};
                f_.CmdPushConstants(commands_, layout_, 0x20, 0, sizeof u, &u); f_.CmdDispatch(commands_, uint32_t(((e - a) * kRows + kLocal - 1) / kLocal), 1, 1);
            }
            g += p.groups;
        }
        i += k;
    }
}
void Gpu::step(Step s, const std::vector<uint32_t>& places, int state, uint32_t x, uint32_t y) {
    bind_sets(); if (!x || !y) return;
    f_.CmdBindPipeline(commands_, 1, program(0x10000 + s, steps_, s, 0, 0)); f_.CmdBindDescriptorSets(commands_, 1, layout_, 0, 1, &arenas_[vectors_ < 0 ? 0 : vectors_].set, 0, nullptr);
    f_.CmdBindDescriptorSets(commands_, 1, layout_, 1, 1, &kept_[state < 0 ? 0 : state].set, 0, nullptr);
    uint32_t p[32] = {}; std::copy(places.begin(), places.end(), p); f_.CmdPushConstants(commands_, layout_, 0x20, 0, sizeof p, p); f_.CmdDispatch(commands_, x, y, 1);
}
void Gpu::vectors(const std::vector<float>& all) {
    const uint64_t bytes = all.size() * 4; if (bytes > range_) throw GpuError("too much at once");
    if (kept_.empty()) room(4096);  // the first one stays: the program of the steps names one, so there has to be one, even for steps that need none
    Arena a; a.room = take(bytes, kStorage | kTarget, kOnCard, 0); a.used = a.room.bytes; arenas_.push_back(a); vectors_ = int(arenas_.size()) - 1; if (sets_) { f_.DeviceWaitIdle(device_); f_.DestroyDescriptorPool(device_, sets_, nullptr); sets_ = 0; }
    send(arenas_.back().room, 0, reinterpret_cast<const uint8_t*>(all.data()), bytes);
}
void Gpu::wipe(const Room& r) {  // on its own list, as another may be open
    CommandsAllocate ca{.pool = pool_}; Commands c = nullptr; check(f_.AllocateCommandBuffers(device_, &ca, &c), "command list"); CommandsBegin b; check(f_.BeginCommandBuffer(c, &b), "begin"); f_.CmdFillBuffer(c, r.buffer, 0, ~uint64_t(0), 0);
    check(f_.EndCommandBuffer(c), "end"); Submit s{.commands = &c}; check(f_.QueueSubmit(queue_, 1, &s, 0), "send"); check(f_.DeviceWaitIdle(device_), "wait"); f_.FreeCommandBuffers(device_, pool_, 1, &c);
}
int Gpu::room(uint64_t bytes) {
    if (bytes > range_) throw GpuError("too much at once");
    size_t i = 0; while (i < kept_.size() && kept_[i].room.buffer) i++;
    if (i == kStates) throw GpuError("too many conversations at once");
    if (i == kept_.size()) kept_.push_back({});
    Kept& k = kept_[i]; k.room = take(bytes, kStorage | kSource | kTarget, kOnCard, 0); if (!k.set) { SetAllocate sa{.pool = state_sets_, .count = 1, .layout = &state_layout_}; check(f_.AllocateDescriptorSets(device_, &sa, &k.set), "set"); }
    const BufferPart b{k.room.buffer, 0, k.room.bytes}; const WriteSet w{.set = k.set, .binding = 0, .buffer = &b}; f_.UpdateDescriptorSets(device_, 1, &w, 0, nullptr); wipe(k.room); return int(i);
}
void Gpu::leave(int room) { f_.DeviceWaitIdle(device_); drop(kept_[room].room); }
void Gpu::up_to(int room, size_t from, size_t to, size_t bytes) { const Copy c{from, to, bytes}; f_.CmdCopyBuffer(commands_, up_.buffer, kept_[room].room.buffer, 1, &c); }
void Gpu::down_from(int room, size_t from, size_t to, size_t bytes) { const Copy c{from, to, bytes}; f_.CmdCopyBuffer(commands_, kept_[room].room.buffer, down_.buffer, 1, &c); }
void Gpu::go() {
    barrier(kTransfer, kHost, kTransferWrite, kHostRead); check(f_.EndCommandBuffer(commands_), "end"); open_ = false; Submit s{.commands = &commands_};
    check(f_.QueueSubmit(queue_, 1, &s, fence_), "send"); sent_ = true;
}
void Gpu::finish() {
    sent_ = false; check(f_.WaitForFences(device_, 1, &fence_, 1, uint64_t(20) * 1000000000), "wait"); check(f_.ResetFences(device_, 1, &fence_), "fence");
}

}  // namespace mk
