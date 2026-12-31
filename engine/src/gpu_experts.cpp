#include "gpu_experts.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <tuple>
#include <utility>

namespace mk {

#include "gpu/words.inl"

static constexpr int kPass = 16 * 8;           // experts that a layer may need at once
static constexpr size_t kPiece = 1 << 20;      // for one thread to copy

CardExperts::CardExperts(Gpu& g, WeightStore& ws, int layers, uint64_t bytes, ThreadPool* pool, uint64_t ground, uint64_t besides, uint64_t instead) : g_(g), ws_(ws), pool_(pool), layers_(layers), besides_(align_up(besides, kPage)) {
    if (ws.experts() > int(kEach)) throw GpuError("too many experts in a layer for the graphics card");
    for (int l = 0; l < layers; l++) {
        if (l >= (int)ws.dir.experts.size() || !ws.dir.experts[l].part[0].nc) { size_of_.push_back(-1); continue; }
        const uint64_t b = ws.dir.expert_size(l); size_t i = 0; while (i < sizes_.size() && sizes_[i].bytes != b) i++;
        if (i == sizes_.size()) sizes_.push_back({b});
        sizes_[i].users++; size_of_.push_back(int(i));
    }
    if (kTable < 2 + kEach + uint32_t(layers) * kBits) throw GpuError("too many layers with experts for the graphics card");
    if (sizes_.empty()) throw GpuError("a model without experts");
    table_.assign(size_t(layers) * kEach, 0); changed_.assign(layers, 1);
    g_.work(size_t(end()) * 4); ground += besides_; make_places(std::min(bytes, g_.left() - std::min(g_.left(), ground)), ground, instead); shader_ = g_.shader(k_look, sizeof k_look);
    uint64_t most = 0; for (auto& s : sizes_) most = std::max(most, s.bytes);
    stage_bytes_ = std::max(most, std::min(kStage, most * std::min(kPass, ws.experts()))); uint8_t* p = g_.stage(stage_bytes_ + kPage);
    std::memset(p, 0, stage_bytes_ + kPage); stage_at_ = align_up(reinterpret_cast<uintptr_t>(p), kPage) - reinterpret_cast<uintptr_t>(p); stage_ = p + stage_at_; if (!ws_.reads_to(stage_)) { detour_.reset(stage_bytes_); std::memset(detour_.p, 0, stage_bytes_); }  // written once now, as getting memory from the system would hold up the passes
    g_.see(ws_.cache(), ws_.cache_bytes()); ws_.leaves = [this](const uint8_t* p, size_t n) { g_.unsee(p, n); };
    if (ground_ && besides_) g_.lends = [this](uint64_t n) { return aside(n); };
}
CardExperts::~CardExperts() { g_.lends = nullptr; ws_.leaves = nullptr; g_.see(nullptr, 0); }

// As few arenas as the card allows, since each costs every layer more steps. Every size gets what a pass needs, and of the rest the same share of its experts.
void CardExperts::make_places(uint64_t bytes, uint64_t ground, uint64_t instead) {
    uint64_t least = 0, all = 0, largest = 0, total = 0; const int each = ws_.experts(), few = std::min(each, kPass);
    for (auto& s : sizes_) { least += s.bytes * few; all += s.bytes * s.users * each; largest = std::max(largest, s.bytes); }
    const auto small = [&] { throw GpuError("too little memory for experts on the graphics card: a pass needs at least " + std::to_string(least / 1000000 + 1) + " MB"); };
    struct Room { Gpu::Block at; uint64_t left; }; std::vector<Room> rooms; const auto lost = [&](uint64_t n) { return n > 1 ? n * largest : 0; };  // at the ends, as no expert lies in two arenas
    if (bytes < least) small();
    uint64_t parts = 0, wanted = 0; do wanted = align_up(all, kPage) + lost(++parts); while (wanted > parts * g_.widest());  // for all of them
    const bool whole = bytes >= wanted + instead; const auto alone = [&] { bytes -= std::min(bytes, std::exchange(instead, 0)); }; if (besides_ && ground + least + largest > g_.widest()) ground -= std::exchange(besides_, 0);
    if (whole || bytes < least + largest || ground + least + largest > g_.widest()) ground = 0; if (!ground || !besides_) alone(); bytes = std::min(bytes, wanted);
    for (uint64_t limit = g_.widest(); total < bytes;) {
        const uint64_t more = rooms.empty() ? ground : 0, n = (std::min({limit, bytes - total + more, g_.left()}) - more) / kPage * kPage; if ((n < largest && !whole) || !n || (n < total / 16 && !whole && total >= least + lost(rooms.size()))) break;  // not one more for a few places
        try { rooms.push_back({g_.room(n + more, false), n + more}); total += n; if (more) ground_ = rooms[0].at, ground_bytes_ = more; } catch (const GpuError&) { limit = (n + more) / 2; if (more && limit < more + largest) { ground = 0; alone(); limit = n; continue; } if (limit < uint64_t(64) << 20) break; }  // many drivers give less at once than the card can look at
    }
    total -= std::min(total, lost(rooms.size())); if (total < least) small();
    const double share = all > least ? std::min(1.0, double(total - least) / double(all - least)) : 1; std::vector<std::pair<uint64_t, size_t>> order;
    for (size_t i = 0; i < sizes_.size(); i++) { auto& s = sizes_[i]; s.places = few + int(share * (s.users * each - few)); order.push_back({s.bytes * s.places, i}); }
    std::sort(order.rbegin(), order.rend());
    // The ground lies between the two largest pools, so that each has it at an end and still lies in one piece: a part for each, as large as their shares.
    struct Edge { Gpu::Block at; int own = 0, lent = 0; } edge[2];
    if (ground_) {
        auto& r = rooms[0]; uint64_t left = r.left - ground_bytes_; const bool two = order.size() > 1; const auto size = [&](int k) { return sizes_[order[k].second].bytes; };
        for (int k = 0; k < 1 + two; k++) { edge[k].own = int(std::min<uint64_t>(sizes_[order[k].second].places, left / size(k))); left -= edge[k].own * size(k); }
        if (edge[1].own) edge[1].lent = int(double(ground_bytes_) * double(order[1].first) / double(order[0].first + order[1].first) / double(size(1)));
        const uint64_t before = two ? edge[1].own * size(1) : 0, second = two ? edge[1].lent * size(1) : 0; edge[0].lent = int((ground_bytes_ - second) / size(0)); edge[1].at = r.at; ground_->at += uint32_t(before / 4); edge[0].at = {r.at.arena, ground_->at + uint32_t(second / 4)};
        const uint64_t end = before + second + (edge[0].own + edge[0].lent) * size(0); r.at.at += uint32_t(end / 4); r.left -= end;
    }
    for (size_t k = 0; k < order.size(); k++) { const size_t i = order[k].second; sizes_[i].from = uint32_t(lies_.size()); int want = sizes_[i].places;
      if (k < 2) if (const int n = edge[k].own + edge[k].lent) { sizes_[i].shelves.push_back({edge[k].at, 0, uint32_t(n)}); lies_.resize(lies_.size() + n, -1); sizes_[i].places += edge[k].lent; want -= edge[k].own; }
      while (want) {  // where it fits as a whole, the tightest one, else as much as the emptiest one takes
        auto& s = sizes_[i]; const uint64_t need = want * s.bytes; Room* to = nullptr;
        for (auto& r : rooms) if (r.left >= need && (!to || r.left < to->left)) to = &r;
        if (!to) for (auto& r : rooms) if (!to || r.left > to->left) to = &r;
        const int k = (int)std::min<uint64_t>(want, to->left / s.bytes); const uint32_t first = uint32_t(lies_.size()) - s.from; s.shelves.push_back({to->at, first, first + uint32_t(k)}); lies_.resize(lies_.size() + k, -1);
        to->at.at += uint32_t(k * s.bytes / 4); to->left -= k * s.bytes; want -= k;
    } }
    needed_.assign(lies_.size(), 0); closed_.assign(lies_.size(), 0);
}
bool CardExperts::over(int p, uint64_t from, uint64_t to) const {
    if (ground_ && from < to) for (auto& s : sizes_) for (auto& x : s.shelves) if (const uint32_t own = uint32_t(p) - s.from; x.at.arena == ground_->arena && uint32_t(p) >= s.from && own >= x.first && own < x.end) {
        const int64_t at = (int64_t(x.at.at) - ground_->at) * 4 + int64_t((own - x.first) * s.bytes); return at < int64_t(to) && at + int64_t(s.bytes) > int64_t(from);
    }
    return false;
}
void CardExperts::need(const std::vector<std::pair<uint64_t, uint64_t>>& now) {
    used_ = now; auto used = now; used.push_back({ground_bytes_ - besides_, ground_bytes_ - besides_ + aside_});
    if (ground_) for (uint32_t p = 0; p < closed_.size(); p++) if (over(p, 0, ground_bytes_)) { closed_[p] = std::any_of(used.begin(), used.end(), [&](auto& u) { return over(p, u.first, u.second); }); if (closed_[p]) drop(p); }
}
std::optional<Gpu::Block> CardExperts::aside(uint64_t bytes) {
    if (bytes > besides_ || (bytes && aside_)) return {};
    aside_ = bytes; need(std::vector(used_)); return Gpu::Block{ground_->arena, ground_->at + uint32_t((ground_bytes_ - besides_) / 4)};
}
void CardExperts::drop(uint32_t p) {
    const int k = std::exchange(lies_[p], -1); if (k < 0) return;
    table_[k] = 0; changed_[k / kEach] = 1; stats.dropped++; ws_.elsewhere(k / kEach, k % kEach, false);
}

void CardExperts::head() {
    bool any = !sent_.empty(); if (works_ != g_.works()) { works_ = g_.works(); std::fill(changed_.begin(), changed_.end(), 1); }
    for (int l = 0; l < layers_; l++) if (changed_[l]) { const size_t at = size_t(kTable + l * kEach) * 4; std::memcpy(g_.there() + at, &table_[key(l, 0)], kEach * 4); g_.up(at, kEach * 4); changed_[l] = 0; any = true; }
    for (auto& s : sent_) if (s.ram) g_.up_from(s.to, s.ram, s.bytes); else g_.up_stage(s.to, s.from, s.bytes);
    sent_.clear(); if (any) g_.then();
}
void CardExperts::flush() {
    g_.begin(); for (auto& b : back_) if (b.at < 0) g_.down_into(b.from, b.r.to, b.bytes); else g_.down_stage(b.from, stage_at_ + b.at * b.bytes, b.bytes);
    if (!back_.empty()) g_.then();  // before anything comes into their places
    head(); g_.run(); landed(); came_back();
}
// What is dropped and not in RAM goes there if it is worth more than something that is, while the SSD reads: later it would have to read this again.
void CardExperts::call_back(int layer, const int* gone, const uint32_t* places, int n, size_t most, std::vector<int> spots) {
    const bool straight = !way_ && ws_.whole() && g_.returns(); if (way_ > 1 || !g_.reads_stage()) spots.clear();
    std::vector<WeightStore::Return> some; for (int i = 0; i < n; i++) if (gone[i] >= 0) some.push_back({gone[i] / int(kEach), gone[i] % int(kEach)});
    ws_.expect(some, layer, straight ? most : std::min(most, spots.size()));
    for (auto& r : some) {
        const size_t bytes = sizes_[size_of_[layer]].bytes; Back b{r, block(layer, places[std::find(gone, gone + n, key(r.layer, r.id)) - gone]), bytes, -1};
        if (!straight || !g_.sees(r.to, bytes)) { if (spots.empty()) { ws_.arrived(r, false); continue; } b.at = spots.back(); spots.pop_back(); }
        back_.push_back(b);
    }
}
void CardExperts::came_back() {
    if (back_.empty()) return;
    std::vector<std::pair<uint8_t*, const uint8_t*>> round; for (auto& b : back_) if (b.at >= 0) round.push_back({b.r.to, stage_ + b.at * b.bytes});
    copy(round, back_[0].bytes); bool sound = true; std::vector<uint8_t> file;
    for (auto& b : back_) if (sound && proven_back_ < kProven) { proven_back_++; file.resize(b.bytes); ws_.file().read_at(file.data(), b.bytes, ws_.dir.expert_off(b.r.layer, b.r.id)); sound = !std::memcmp(file.data(), b.r.to, b.bytes); }
    if (sound) stats.back += back_.size(), stats.back_copied += round.size(), g_.did.back += double(back_.size()); else way_ = round.size() < back_.size() ? 1 : 2, proven_back_ = 0;
    for (auto& b : back_) ws_.arrived(b.r, sound);
    back_.clear();
}
Gpu::Block CardExperts::block(int layer, uint32_t place) const {
    const auto& s = sizes_[size_of_[layer]]; const uint32_t own = place - s.from; const Shelf* at = nullptr; for (auto& x : s.shelves) if (own >= x.first && own < x.end) at = &x;
    return {at->at.arena, at->at.at + uint32_t((own - at->first) * s.bytes / 4)};
}
void CardExperts::landed() { for (int k : flying_) { const int id = k % int(kEach); ws_.release(k / int(kEach), &id, 1); } flying_.clear(); }
void CardExperts::look(int layer, uint32_t stage, uint32_t picks, int n, uint32_t, uint32_t) {
    head(); const uint32_t push[6] = {stage, kTable + uint32_t(layer) * kEach, picks, uint32_t(n), bits_at(layer), kTable}; g_.step(shader_, {}, shelves(layer)[0].at.arena, push, sizeof push, 1); g_.then();
}
std::vector<int> CardExperts::needs(const uint32_t* report, int layer) const {
    std::vector<int> r; if (size_of_[layer] >= 0) for (int i = 0; i < ws_.experts(); i++) if (report[bits_at(layer) + i / 32] >> (i % 32) & 1) r.push_back(i);
    return r;
}

// n places for experts of `layer`, empty ones first.
std::vector<uint32_t> CardExperts::make_room(int layer, uint32_t n, std::vector<int>& gone) {
    std::vector<std::tuple<int, double, uint32_t>> can; const auto& S = sizes_[size_of_[layer]];
    for (uint32_t p = S.from; p < S.from + S.places; p++) {
        const int k = lies_[p]; if (needed_[p] < 2 && !closed_[p]) can.push_back({k < 0 ? 0 : 1 + needed_[p], k < 0 ? 0 : ws_.worth(k / int(kEach), k % int(kEach), layer), p});
    }
    if (can.size() < n) throw GpuError("the graphics card has room for " + std::to_string(S.places) + " experts of layer " + std::to_string(layer) + ", but a pass needs " + std::to_string(S.places - can.size() + n));
    std::partial_sort(can.begin(), can.begin() + n, can.end()); std::vector<uint32_t> r;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t p = std::get<2>(can[i]); r.push_back(p); gone.push_back(lies_[p]); needed_[p] = 0; drop(p);
    }
    return r;
}
void CardExperts::copy(const std::vector<std::pair<uint8_t*, const uint8_t*>>& what, size_t bytes) {
    const int each = int((bytes + kPiece - 1) / kPiece), n = int(what.size()) * each;
    const auto some = [&](int a, int e) { for (int i = a; i < e; i++) { const size_t at = i % each * kPiece; std::memcpy(what[i / each].first + at, what[i / each].second + at, std::min(kPiece, bytes - at)); } };
    if (pool_ && what.size() * bytes >= 4 * kPiece) pool_->spread(n, 1, some); else some(0, n);
}
void CardExperts::bring(int layer, const uint32_t* ids, const uint32_t* places, const int* gone, int n) {
    const size_t bytes = sizes_[size_of_[layer]].bytes; std::vector<std::atomic<int>> got(n); std::vector<int> held;
    struct End { CardExperts& c; int layer; std::vector<std::atomic<int>>& got; std::vector<int>& held; int asked = 0; ~End() { c.ws_.send(); for (int i = 0; i < asked; i++) c.ws_.io().wait(got[i], 0); for (int id : held) c.ws_.settle(layer, id); c.ws_.release(layer, held.data(), (int)held.size()); } } end{*this, layer, got, held};  // nobody may write into the stage later, and no read that fails now be found by the next one
    std::vector<int> here, rest, later; std::vector<char> cached(n, 0);
    for (int i = 0; i < n; i++) {  // all reads first, so that they run while the rest is copied
        got[i] = 1; end.asked = i + 1; const bool ready = ws_.resident(layer, ids[i]);
        if (ws_.hold(layer, ids[i])) { stats.ram++; g_.did.ram++; cached[i] = 1; held.push_back(ids[i]); (ready ? here : later).push_back(i); } else rest.push_back(i);
    }
    // The others through the cache: they leave it first, but until something needs their place they need no reading once the card has dropped them.
    std::vector<int> want; for (int i : rest) want.push_back(int(ids[i])); const auto taken = ws_.take(layer, std::move(want));
    for (int i : rest) {
        stats.disk++; g_.did.disk++; later.push_back(i); if (std::find(taken.begin(), taken.end(), int(ids[i])) != taken.end()) { cached[i] = 1; held.push_back(ids[i]); continue; }
        got[i] = 0; ws_.fetch(layer, ids[i], detour_.p ? detour_.p + i * bytes : stage_ + i * bytes, &got[i]);
    }
    ws_.send(); const double sent = now_s(); double through = sent; const size_t reads = later.size(), most = pace_.most(reads, here.size());
    const auto place = [&](int i) { return block(layer, places[i]); };
    if (reads) { std::vector<int> spots; for (int i : later) if (cached[i]) spots.push_back(i); for (int i = n; i < int(stage_bytes_ / bytes); i++) spots.push_back(i); call_back(layer, gone, places, n, most, std::move(spots)); }
    const auto send = [&](const std::vector<int>& some) {
        std::vector<const uint8_t*> from(n, nullptr), direct(n, nullptr); double t = now_s(); for (int i : some) if (cached[i]) from[i] = ws_.stored(layer, ids[i]);
        through = now_s(); g_.did.ssd_s += through - t; bool sound = true;
        for (int i : some) if (from[i] && sound && ws_.whole() && g_.sees(from[i], bytes)) { direct[i] = from[i]; if (proven_ < kProven) { if (!back_.empty()) flush(); proven_++; sound = g_.proves(place(i), from[i], bytes); } }  // flush(): what is compared is written to the place already
        if (!sound) std::fill(direct.begin(), direct.end(), nullptr);
        std::vector<std::pair<uint8_t*, const uint8_t*>> ram, round; for (int i : some) if (direct[i]) flying_.push_back(key(layer, ids[i])), std::erase(held, int(ids[i])); else { stats.copied++; if (from[i]) ram.push_back({stage_ + i * bytes, from[i]}); else if (detour_.p) round.push_back({stage_ + i * bytes, detour_.p + i * bytes}); }
        copy(ram, bytes); t = now_s(); for (int i : some) { ws_.io().wait(got[i], 0); if (got[i] != 1) throw std::runtime_error("reading an expert from disk failed"); if (!cached[i]) through = now_s(); }
        g_.did.ssd_s += now_s() - t; copy(round, bytes);
        for (int i : some) {  // only now, so that the table never names what did not come
            const uint32_t p = places[i], own = p - sizes_[size_of_[layer]].from; const int k = key(layer, ids[i]); sent_.push_back({place(i), stage_at_ + i * bytes, bytes, direct[i], k});
            lies_[p] = k; needed_[p] = 2; table_[k] = own + 1; changed_[layer] = 1; ws_.elsewhere(layer, ids[i], true);
        }
    };
    // What is there goes up while the SSD reads the others, and what is to come back goes down. For a single one that goes up a list of its own costs more than it saves.
    bool late = false, full = false;
    if (!back_.empty() || (here.size() > 1 && reads)) {
        send(here); const size_t back = back_.size(), all = back + here.size(); full = back > 1 && back == most; const double clock = g_.did.card_s; flush(); ws_.io().poll();
        const double ran = g_.did.card_s - clock; pace_.moved(ran > 0 ? ran : g_.took(), all);  // by the card's own clock, if it has one: what a list costs besides is not the bus
        late = std::all_of(later.begin(), later.end(), [&](int i) { return cached[i] ? ws_.resident(layer, ids[i]) : got[i] != 0; }); if (late) g_.did.back_s += g_.took() * double(back) / double(all);
    } else later.insert(later.begin(), here.begin(), here.end());
    send(later); if (reads) pace_.read(through - sent, reads, late, full);
}
void CardExperts::supply(int layer, const GpuRun::Report& r) {
    bool sound = r.count && r.count <= kEach;
    for (uint32_t i = 0; sound && i < r.count; i++) { const uint32_t id = r.missing[i]; sound = id < uint32_t(ws_.experts()) && !holds(layer, id); }
    if (!sound) throw GpuError("the graphics card failed: a report that makes no sense");
    // What was needed so far, as the layers before have run in this pass. If a report of others lay there since, only the choice of what goes is a worse one.
    std::fill(needed_.begin(), needed_.end(), 0); for (int l = 0; l <= layer; l++) for (int i : needs(&r.stage, l)) if (const uint32_t p = table_[key(l, i)]) needed_[sizes_[size_of_[l]].from + p - 1] = l == layer ? 2 : 1;
    if (!sent_.empty()) flush();  // no list has come since the last time, and the stage is needed
    landed();
    std::vector<int> gone; const auto places = make_room(layer, r.count, gone); const int most = int(stage_bytes_ / sizes_[size_of_[layer]].bytes);
    for (int i = 0; i < int(r.count); i += most) { if (i) flush(); bring(layer, r.missing + i, &places[i], &gone[i], std::min(most, int(r.count) - i)); }
}

void CardExperts::used(int layer, const uint32_t* picks, int n) {
    std::vector<int> ids; for (int i = 0; i < n * 8; i++) { ids.push_back(int(picks[i / 8 * 16 + i % 8])); }
    std::sort(ids.begin(), ids.end()); ids.erase(std::unique(ids.begin(), ids.end()), ids.end()); ws_.used(layer, ids.data(), (int)ids.size());
}
void CardExperts::used() {
    for (int l = 0; l < layers_; l++) { const auto ids = needs(reinterpret_cast<const uint32_t*>(g_.back()), l); if (!ids.empty()) ws_.used(l, ids.data(), (int)ids.size()); }
}
void CardExperts::done() {
    for (auto& s : sent_) { auto& p = table_[s.key]; lies_[sizes_[size_of_[s.key / kEach]].from + p - 1] = -1; p = 0; changed_[s.key / kEach] = 1; ws_.elsewhere(s.key / kEach, s.key % kEach, false); }  // broken off: they never came
    for (auto& b : back_) ws_.arrived(b.r, false);
    back_.clear(); sent_.clear(); landed();
    std::fill(needed_.begin(), needed_.end(), 0);
}

}  // namespace mk
