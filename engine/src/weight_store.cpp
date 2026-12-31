#include "weight_store.h"
#include "kernels.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <thread>
#include <utility>

namespace mk {

// Both chosen from recorded runs: how many tokens it takes for a use to count 1/e as much, and how much more an expert is worth if its
// layer comes next.
static constexpr double kNear = 1;
static constexpr double kOld = 0.1;  // what a use is still worth when the subject changes

WeightStore::WeightStore(const std::string& path, float compact_below, int io_threads, uint64_t spare) : compact_below_(compact_below), spare_(spare), io_(256, io_threads, spare != 0) {
    buffered_.open(path, kOneWay); direct_.open(path, true); if (spare) kept_.open(path); dir = read_pack_dir(buffered_);
    if (!dir.ngram_file.empty()) ngram_.open(utf8(fs_path(path).parent_path() / fs_path(dir.ngram_file)));
    if (const auto& t = dir.ngram; !dir.ngram_file.empty() && (t.off > ngram_.size() || t.rows > (ngram_.size() - t.off) / t.row_bytes)) throw std::runtime_error("incomplete file: " + dir.ngram_file);
    per_layer_ = dir.ints.count("expert_count") ? (int)dir.i("expert_count") : 0; if (spare) map_ = MappedFile::of(kept_);
}
WeightStore::WeightStore(PackDir d, float compact_below) : dir(std::move(d)), compact_below_(compact_below), hollow_(true), io_(1, 0) { per_layer_ = (int)dir.i("expert_count", 0); }
WeightStore::~WeightStore() { for (auto* all : {place_, fetched_}) for (int i = 0; i < kPlaces; i++) settle(all[i]); }
uint64_t WeightStore::spare_room(uint64_t ram) const { const uint64_t n = map_ ? available_ram_bytes() : 0; return std::min(spare_, for_files(n - std::min(n, ram))); }

static constexpr uint64_t kStep = 4 << 20;  // read at once
static const uint8_t* const kElsewhere = reinterpret_cast<const uint8_t*>(uintptr_t(64));  // not null, as that means that there is no such matrix, and not to be read
static int layer_of(const std::string& name) { return name.rfind("blk.", 0) == 0 ? std::atoi(name.c_str() + 4) : -1; }

// If `n` layers come for their turn, as many as fit stay there, and the three kinds take turns evenly, so that the way there is never idle and two places are enough.
std::vector<WeightStore::Side> WeightStore::shares(const std::vector<uint64_t>& bytes, const std::vector<uint64_t>& beside, uint64_t free, const Carry& carry) {
    const int layers = int(bytes.size()); const uint64_t largest = *std::max_element(bytes.begin(), bytes.end()); struct Shares { std::vector<Side> of; uint64_t bytes[3] = {}; int count[3] = {}; };
    const auto with = [&](int n) {
        for (int stay = layers - n; stay >= 0; stay--) {
            Shares s; const int want[] = {layers - n - stay, stay, n}; uint64_t need = n ? 2 * largest : 0;
            for (int l = 0; l < layers; l++) {
                int k = -1; const auto late = [&](int i) { return int64_t(want[i]) * (l + 1) - int64_t(s.count[i]) * layers; }; for (int i = 0; i < 3; i++) if (s.count[i] < want[i] && (k < 0 || late(i) > late(k))) k = i;
                s.of.push_back(Side(k)); s.count[k]++; s.bytes[k] += bytes[l]; need += k == HERE ? 0 : beside[l] + (k == THERE ? bytes[l] : 0);
            }
            if (need <= free) return s;
        }
        return Shares{};
    };
    if (carry.layers > 0) return with(carry.layers).of;
    const auto takes = [&](const Shares& s) {  // seconds of a pass. What does not fit into RAM is read each time, into places of its own
        const uint64_t ram = s.bytes[HERE] + s.bytes[COMES], room = carry.room(ram), read = ram > room ? ram - room + kPlaces * largest : 0; const Paces& p = carry.paces; if (read > s.bytes[HERE] || s.bytes[COMES] > carry.own) return 1e9;
        return std::max({p.card * double(s.bytes[THERE] + s.bytes[COMES]) + p.here * double(s.bytes[HERE]) + 3e-4 * s.count[HERE], p.bus * double(s.bytes[COMES]), p.disk * double(read)});
    };
    Shares best; const Shares none = with(0); if (none.of.empty() || !none.count[HERE]) return {};
    double least = 0.97 * takes(none); for (int n = 4; n <= layers; n += 2) if (Shares s = with(n); !s.of.empty()) if (const double t = takes(s); t < least) least = t, best = std::move(s);
    return best.of;
}

// Whole layers, so that every step of one is on the same side. Not what has a single group: models may want to read it themselves.
void WeightStore::fill_card(Gpu& card, int layers, const std::vector<uint64_t>& beside, const Carry& carry) {
    if (!card_.empty() || hollow_) return;
    std::map<int, std::vector<const std::string*>> of_layer; std::map<int, uint64_t> bytes; std::set<int> chosen; uint64_t left = card.left() / 100 * 99, most = 0;
    for (auto& [n, m] : dir.mats) if (const int l = layer_of(n); l < layers && Gpu::takes(m.fmt) && m.nr > kRows) { of_layer[l].push_back(&n); bytes[l] += m.bytes; }
    const bool fits = beside.size() == size_t(layers) + 1 && int(bytes.size()) == layers + 1 && bytes.begin()->first < 0 && bytes.begin()->second + beside[0] <= left;  // with the head
    if (carry.layers && fits) {
        std::vector<uint64_t> each; for (auto& [l, b] : bytes) if (l >= 0) each.push_back(b);
        if (const auto of = shares(each, {beside.begin() + 1, beside.end()}, left - bytes.begin()->second - beside[0], carry); !of.empty()) {
            chosen.insert(-1); for (int l = 0; l < layers; l++) if (of[l] == COMES) carried_.push_back(l); else if (of[l] == THERE) chosen.insert(l);
            for (int l : chosen) { card_bytes_ += bytes[l]; for (auto* n : of_layer[l]) most = std::max(most, dir.mats.at(*n).bytes); }
        }
    }
    if (carried_.empty()) for (const bool whole : {true, false}) for (auto& [l, b] : bytes) if (const uint64_t all = b + (whole && size_t(l + 1) < beside.size() ? beside[l + 1] : 0); all <= left && !chosen.count(l)) {  // then those with room for their matrices only
        chosen.insert(l); left -= all; card_bytes_ += b; for (auto* n : of_layer[l]) most = std::max(most, dir.mats.at(*n).bytes); }
    Buffer b(align_up(most, kPage) + kPage); card.expect(card_bytes_);
    for (int l : chosen) for (auto* n : of_layer[l]) {
        const auto& x = dir.mats.at(*n); for (uint64_t o = 0; o < x.bytes; o += 32 << 20) direct_.read_at(b.p + o, align_up(std::min<uint64_t>(x.bytes - o, 32 << 20), kPage), x.off + o);
        QMat m; m.fmt = x.fmt; m.lut = x.lut; m.nr = x.nr; m.nc = x.nc; m.data = b.p; card_[*n] = card.put(m);
    }
}

uint64_t WeightStore::here(int layers) const {
    uint64_t n = 0; for (auto& [name, m] : dir.mats) if (layer_of(name) < layers && !card_.count(name)) n += align_up(m.bytes, kPage);
    for (auto& [name, v] : dir.vecs) if (layer_of(name) < layers) n += align_up(v.n * 4, kPage);
    return n;
}
void WeightStore::load(uint64_t ram, int layers, uint64_t lend, uint64_t cache, Gpu* card, const std::vector<uint64_t>& beside) {
    if (card) fill_card(*card, layers, beside, {});
    constexpr uint64_t kSmall = 1 << 20;  // not worth streaming
    const int main = (int)dir.i("layers"); struct Range { uint64_t from = ~uint64_t(0), to = 0, large = 0; }; std::vector<Range> range(main); uint64_t kept = 0, all = 0;
    for (auto& [n, m] : dir.mats) {
        const int l = layer_of(n); if (l >= layers || card_.count(n)) continue;
        const uint64_t b = align_up(m.bytes, kPage); all += b; if (l < 0 || l >= main || m.bytes < kSmall) { kept += b; continue; }
        auto& r = range[l]; r.from = std::min(r.from, m.off); r.to = std::max(r.to, m.off + b); r.large += b;
    }
    for (auto& [n, v] : dir.vecs) if (layer_of(n) < layers) { kept += align_up(v.n * 4, kPage); all += align_up(v.n * 4, kPage); }

    // Matrices come before experts: each of their bytes is needed on every pass. The streamed layers are spread evenly over the model.
    uint64_t slot = 0, free = 0, again = 0; bool map = false; const auto stream = [&](int count) {  // returns the RAM it takes
        stream_.clear(); slot = 0; uint64_t need = kept;
        for (int l = 0; l < main; l++) {
            if (int64_t(l + 1) * count / main == int64_t(l) * count / main || std::count(carried_.begin(), carried_.end(), l)) { need += range[l].large; continue; }
            if (range[l].large) { stream_.push_back({l, range[l].from, range[l].to - range[l].from, (int)stream_.size() % kPlaces}); slot = std::max(slot, stream_.back().bytes); }
        }
        uint64_t gone = 0; for (auto& s : stream_) gone += s.bytes; return need + (gone <= free ? 0 : slot * kPlaces);
    };
    // Compact experts take longer to compute, expanded ones leave more to be read, which counts the more the smaller the cache is. In
    // sizes that differ they can need more slots at least: then the smallest budgets take them expanded.
    const uint64_t floor = std::min(stream(main), all), room = ram - std::min(ram, all); compact_ = compact_below_ > 0; const uint64_t compact = least_cache(layers, lend);
    compact_ = compact_below_ >= 1; const uint64_t large = least_cache(layers, lend); uint64_t experts = 0; for (int l = 0; l < std::min(layers, (int)dir.experts.size()); l++) for (auto& [b, k] : loaded_sizes(l)) experts += b * k;
    compact_ = compact_ || (compact_below_ > 0 && ram >= floor + compact && (double(room) < compact_below_ * double(experts) || ram < floor + large)); const uint64_t least = compact_ ? compact : large;
    need_ = {floor + (least ? std::min(compact, large) : lend), all + (least ? std::max(experts, large) : lend)}; stream_.clear(); slot = 0; if (!least) ram -= std::min(ram, lend);
    if (map_) map = true, free = spare_room(ram);  // not reckoned with above, so that a limit that is chosen with `spare` does without it, too
    const uint64_t most = ram > least ? ram - least : 0;
    for (int k = 0; all > most; k += kPlaces) {
        const int count = std::min(k + kPlaces, main); const uint64_t need = stream(count);  // as many for each buffer, so that reading ahead never waits at the turn
        if (need <= most) { all = need; break; }
        if (count == main) throw std::runtime_error("the RAM budget is too small: this model needs at least " + std::to_string(need_.least / 1000000) + " MB for its weights besides the conversation");
    }
    if (hollow_) {
        uint64_t n = kPage; for (auto& m : dir.mats) n = std::max(n, m.second.bytes); for (auto& v : dir.vecs) n = std::max(n, v.second.n * 4); hold_.reset(n);
        for (auto& m : dir.mats) mat_[m.first] = hold_.p;
        for (auto& v : dir.vecs) vec_[v.first] = hold_.p;
        resident_bytes_ = all; init_cache(ram > all ? ram - all : 0, layers); return;
    }
    if (map) {  // as many as free memory holds; the rest is read each time as without it, past the cache, whose pages it would drive out
        std::vector<Streamed> rest; for (auto& s : stream_) if (again + s.bytes <= free && s.off + s.bytes + 64 <= map_->size()) again += s.bytes, s.place = (int)mapped_.size() % kPlaces, mapped_.push_back(s); else s.place = (int)rest.size() % kPlaces, s.upto = ~uint64_t(0), rest.push_back(s);  // the kernels look a little beyond the end
        stream_ = std::move(rest); if (!mapped_.empty()) nowhere_.reset(kStep);
    } else for (auto& s : stream_) s.upto = again += s.bytes;
    experts_from_ = again; for (int l = 0; l < std::min(layers, (int)dir.experts.size()); l++) experts_from_ += per_layer_ ? dir.layer_bytes(l) : 0; experts_from_ = std::min(experts_from_, again + kPays);
    std::vector<char> streamed(main), mapped(main); for (auto& s : stream_) streamed[s.layer] = 1; for (auto& s : mapped_) mapped[s.layer] = 1;
    hold_.reset(all + kPage + 2 * kSeen); resident_bytes_ = all; uint8_t* p = reinterpret_cast<uint8_t*>(align_up(reinterpret_cast<uintptr_t>(hold_.p), kSeen)); for (auto& x : place_) if (slot && !stream_.empty()) { x.p = p; p += slot; }
    auto load = [&](uint64_t off, uint64_t bytes) {  // direct reads, so the OS cache is not filled as well
        for (uint64_t o = 0; o < bytes; o += 32 << 20) direct_.read_at(p + o, align_up(std::min<uint64_t>(bytes - o, 32 << 20), kPage), off + o);
        auto* r = p; p += align_up(bytes, kPage); return r;
    };
    homes_.assign(main, {}); out_.assign(main, 0);
    for (auto& [n, m] : dir.mats) {
        const int l = layer_of(n); if (l >= layers || card_.count(n)) continue;
        if (l >= 0 && l < main && m.bytes >= kSmall && mapped[l]) { mat_[n] = map_->at(m.off); continue; }
        if (l < 0 || l >= main || m.bytes < kSmall || !streamed[l]) { mat_[n] = load(m.off, m.bytes); if (l >= 0 && l < main && m.bytes >= kSmall && carried_.empty()) homes_[l].push_back({p - align_up(m.bytes, kPage), m.off, align_up(m.bytes, kPage)}); continue; }
        for (auto& s : stream_) if (s.layer == l) mat_[n] = place_[s.place].p + (m.off - s.off);
    }
    for (auto& [n, v] : dir.vecs) if (layer_of(n) < layers) vec_[n] = load(v.off, v.n * 4);
    if (const auto h = dir.mats.find("output.weight"); h != dir.mats.end() && h->second.fmt == Fmt::B8 && !card_.count(h->first)) {  // so that words() can read half of it
        const PackMat& m = h->second; uint8_t* const at = const_cast<uint8_t*>(mat_.at(h->first)); const size_t one = qmat_bytes(m.fmt, kRows, m.nc); const int G = m.nr / kRows; std::vector<std::thread> all;
        for (int t = 0; t < 4; t++) all.emplace_back([&, t] { for (int g = G * t / 4; g < G * (t + 1) / 4; g++) split_group(at + one * g, m.nc); });
        for (auto& t : all) t.join(); h->second.fmt = Fmt::P8;
    }
    init_cache(std::min(cache, ram > all ? ram - all : 0), layers); read_ahead();
}

double WeightStore::read(uint64_t off, uint8_t* to, uint64_t bytes) {
    const uint64_t step = kStep; std::vector<std::atomic<int>> got((bytes + step - 1) / step); const double t = now_s();
    for (size_t i = 0; i < got.size(); i++) io_.read(direct_, to + i * step, std::min(step, bytes - i * step), off + i * step, &got[i], 1, 2);
    io_.flush(); for (auto& g : got) io_.wait(g, 0); return now_s() - t;
}
const File& WeightStore::from(uint64_t upto) {
    if (!kept_.is_open()) return direct_;
    if (const double t = now_s(); t - looked_.load(std::memory_order_relaxed) > 1) { looked_.store(t, std::memory_order_relaxed); room_.store(std::min(spare_, for_files(available_ram_bytes())), std::memory_order_relaxed); }  // other programs come and go
    return upto <= room_.load(std::memory_order_relaxed) ? kept_ : direct_;
}
void WeightStore::settle(Place& p) { for (auto& g : p.got) io_.wait(g, 0); }
void WeightStore::read_ahead() {
    const int64_t k = (int64_t)stream_.size(); if (!k) return;
    for (; ahead_ < turn_ + kPlaces; ahead_++) {
        const auto& s = stream_[ahead_ % k]; auto& p = place_[s.place]; if (p.turn >= turn_) break;  // still needed
        const uint64_t step = align_up(std::max<uint64_t>(4 << 20, s.bytes / 64), kPage); p.got = std::vector<std::atomic<int>>((s.bytes + step - 1) / step); p.turn = ahead_;
        const File& f = from(s.upto); for (size_t i = 0; i < p.got.size(); i++) io_.read(f, p.p + i * step, std::min(step, s.bytes - i * step), s.off + i * step, &p.got[i], 1, 2);
        stats.bytes_read += s.bytes;
    }
    io_.flush();
}
void WeightStore::restart(int64_t turn) { for (auto& p : place_) { settle(p); p.turn = -1; } ahead_ = turn_ = turn; in_use_ = false; read_ahead(); }
void WeightStore::fetch_mapped(int layer) {
    sound(); const int k = (int)mapped_.size(); int i = 0; while (i < k && mapped_[i].layer != layer) i++;
    if (i == k) return;
    for (auto& p : fetched_) if (p.turn == layer) settle(p), p.turn = -1;  // rather than wait for it page by page
    for (int j = 1; j <= std::min(kPlaces, k - 1); j++) {
        const auto& s = mapped_[(i + j) % k]; auto& p = fetched_[s.place]; if (p.turn == s.layer || std::any_of(p.got.begin(), p.got.end(), [](auto& g) { return !g.load(); })) continue;
        if (map_->there(s.off, s.bytes)) continue;
        p.turn = s.layer; p.got = std::vector<std::atomic<int>>((s.bytes + kStep - 1) / kStep); stats.bytes_read += s.bytes;
        for (size_t x = 0; x < p.got.size(); x++) io_.read(kept_, nowhere_.p, std::min(kStep, s.bytes - x * kStep), s.off + x * kStep, &p.got[x], 1, 2);
    }
    io_.flush();
}
void WeightStore::use(int layer) {
    if (back_ != layer && back_ >= 0) let_go(std::exchange(back_, -1));
    if (back_ != layer && layer < (int)out_.size() && out_[layer]) back_ = layer, bring(layer);
    if (!mapped_.empty()) fetch_mapped(layer);
    const int64_t k = (int64_t)stream_.size(); if (!k) return;
    if (in_use_) { turn_++; in_use_ = false; read_ahead(); }  // the layer before this one is finished
    int64_t i = 0; while (i < k && stream_[i].layer != layer) i++;
    if (i == k) return;
    if (turn_ % k != i) restart((turn_ / k + 1) * k + i);  // a pass was broken off
    auto& p = place_[stream_[i].place]; settle(p); in_use_ = true;
    for (auto& g : p.got) if (g.load() != 1) { restart(turn_); throw std::runtime_error("reading weights from disk failed"); }
}

uint64_t WeightStore::loaded_bytes(int l, int id) const {
    const auto& e = dir.expert(l, id); uint64_t n = 0; if (as_stored(e)) return dir.expert_size(l, id);
    for (auto& p : e.part) n += align_up(qmat_bytes(held(p.fmt), p.rows, p.nc), 64);
    return std::max(align_up(n, kPage), dir.expert_size(l, id));
}
std::vector<std::pair<uint64_t, int>> WeightStore::loaded_sizes(int l) const {
    std::vector<std::pair<uint64_t, int>> r; if (!dir.experts[l].part[0].nc) return r;
    if (!dir.mixed.count(l)) return {{loaded_bytes(l, 0), per_layer_}};
    for (int x = 0; x < per_layer_; x++) { const uint64_t b = loaded_bytes(l, x); auto i = std::find_if(r.begin(), r.end(), [&](auto& s) { return s.first == b; }); if (i == r.end()) r.push_back({b, 1}); else i->second++; }
    return r;
}
// The least that lets a small batch of tokens run without evicting what it still needs. A long pass takes turns anyway, so it gets by
// with a few and has the rest as work space; the look-ahead layer has no part in it. Any batch may need only experts of one size, so this
// goes for each size of a layer, up to the number of its experts.
static int least_slots(int layer, int main) { return layer < main ? 96 : 32; }
static int few_slots(int layer, int main) { return layer < main ? 24 : 0; }
uint64_t WeightStore::least_cache(int layers, uint64_t lend) const {
    const int main = (int)dir.i("layers"); std::map<uint64_t, std::pair<int, int>> n;
    for (int l = 0; l < std::min(layers, (int)dir.experts.size()); l++) for (auto& [size, k] : loaded_sizes(l)) { auto& [a, b] = n[size]; a = std::max(a, std::min(k, least_slots(l, main))); b = std::max(b, std::min(k, few_slots(l, main))); }
    uint64_t least = 0, few = 0; for (auto& [b, c] : n) { least += b * c.first; few += b * c.second; }
    return least ? std::max(least, few + lend) : 0;
}
void WeightStore::init_cache(uint64_t ram, int layers) {
    layers = std::min(layers, (int)dir.experts.size()); if (!layers) return;
    std::vector<int> need; pools_.clear(); sizes_.assign(layers, {}); const int main = (int)dir.i("layers");  // an attempt with less room may have failed before
    for (int l = 0; l < layers; l++) for (auto& [b, k] : loaded_sizes(l)) {
        size_t i = 0; while (i < pools_.size() && pools_[i].bytes != b) i++;
        if (i == pools_.size()) { pools_.push_back({b, 0, 0}); need.push_back(0); }
        pools_[i].few = std::max(pools_[i].few, std::min(k, few_slots(l, main))); pools_[i].experts += k; sizes_[l].push_back({(int)i, k}); need[i] = std::max(need[i], std::min(k, least_slots(l, main)));
    }
    // What is left after the least is shared in proportion to the bytes each size stands for.
    uint64_t least = 0; double weight = 0; for (size_t i = 0; i < pools_.size(); i++) { pools_[i].count = need[i]; least += pools_[i].bytes * pools_[i].count; weight += double(pools_[i].bytes) * double(pools_[i].experts); }
    if (ram < least) throw std::runtime_error("the RAM budget is too small: it must leave at least " + std::to_string(least / 1000000) + " MB for experts");
    uint64_t left = ram - least, total = 0; nslots_ = 0;
    for (size_t i = 0; i < pools_.size(); i++) {
        auto& p = pools_[i]; p.count = (int)std::min<uint64_t>(p.count + uint64_t(left * (p.bytes * double(p.experts) / weight)) / p.bytes, uint64_t(p.experts));
        p.first = (int)nslots_; nslots_ += p.count; total += p.bytes * p.count;
    }
    if (hollow_) return;
    arena_.reset(total); slots_.resize(nslots_);
    {   // Take the memory now: getting it from the system page by page while generating would cost more than reading the experts.
        std::vector<std::thread> t; const int n = std::max(1u, std::thread::hardware_concurrency());
        for (int k = 0; k < n; k++) t.emplace_back([&, k] { const size_t pages = total / kPage; for (size_t i = pages * k / n; i < pages * (k + 1) / n; i++) ((volatile uint8_t*)arena_.p)[i * kPage] = 0; });
        for (auto& x : t) x.join();
    }
    uint8_t* at = arena_.p;
    for (auto& p : pools_) for (int i = 0; i < p.count; i++, at += p.bytes) slots_[p.first + i].p = at;
    pool_of_.assign(size_t(layers) * per_layer_, -1); for (int l = 0; l < layers; l++) for (int x = 0; x < per_layer_ && !sizes_[l].empty(); x++) for (auto& s : sizes_[l]) if (sizes_[l].size() == 1 || pools_[s.first].bytes == loaded_bytes(l, x)) pool_of_[key(l, x)] = s.first;
    lying_.clear(); if (map_) { for (int i = 0; i < 2 * per_layer_; i++) { lying_.push_back((int)slots_.size()); slots_.emplace_back().lies = true; } sure_.assign(size_t(layers) * per_layer_, 0); seen_.assign(sure_.size(), 0); nowhere_.reset(std::max<uint64_t>(kStep, dir.expert_bytes)); }
    where_.assign(size_t(layers) * per_layer_, -1); uses_.assign(where_.size(), {}); missing_.assign(layers, 0); old_.assign(layers, 0);
}

QMat WeightStore::mat(const std::string& n) const {
    auto it = dir.mats.find(n); if (it == dir.mats.end()) throw std::runtime_error("missing matrix " + n); asked_.insert(n);
    QMat m; m.fmt = it->second.fmt; m.lut = it->second.lut; m.nr = it->second.nr; m.nc = it->second.nc; m.pad = it->second.pad; m.ring = ring(it->second); if (const auto c = card_.find(n); c != card_.end()) m.data = kElsewhere, m.card = c->second; else m.data = mat_.at(n);
    return m;
}
const float* WeightStore::vec(const std::string& n) const {
    auto it = vec_.find(n); if (it == vec_.end()) throw std::runtime_error("missing vector " + n); asked_.insert(n); return reinterpret_cast<const float*>(it->second);
}

std::vector<float> WeightStore::read_vec(const std::string& n) const { const auto& v = dir.vecs.at(n); std::vector<float> x(v.n); asked_.insert(n); if (!hollow_) buffered_.read_at(x.data(), v.n * 4, v.off); return x; }

void WeightStore::bind(Slot& s, int k, uint8_t* p) const {
    auto& E = dir.expert(k / per_layer_, k % per_layer_); QMat* q[3] = {&s.e.gate, &s.e.up, &s.e.down}; size_t o = 0; const bool stored = as_stored(E);
    for (int i = 0; i < 3; i++) {
        auto& m = E.part[i];
        q[i]->fmt = held(m.fmt); q[i]->lut = m.lut; q[i]->nr = m.nr; q[i]->nc = m.nc; q[i]->pad = m.pad; q[i]->ring = ring(m);
        if (stored) o = m.off;
        q[i]->data = p + o; o += align_up(qmat_bytes(q[i]->fmt, m.rows, m.nc), 64);
    }
}

// How much an expert deserves its place: what it was used for lately counts most, but one that is needed again and again stays
// through a pause. Measured on recorded passes, this reads 4-6% less than a single memory of 32 tokens.
double WeightStore::worth(int k) const { return uses_[k].lately / now_.lately + 0.3 * uses_[k].often / now_.often; }
double WeightStore::value(const Slot& x, double near) const { const double w = worth(x.key); return x.copy ? -w / (1 + w) : w * near; }  // a copy of what lies elsewhere: less than anything else, and those first that will stay there longest
double WeightStore::near(int of, int layer) const { const int n = (int)missing_.size(); return 1 + kNear * (1 - double((of - layer + n) % n) / n); }
void WeightStore::new_subject() { std::fill(old_.begin(), old_.end(), 1); }
void WeightStore::tick() {
    static const double a = std::exp(1 / 8.0), b = std::exp(1 / 128.0); now_.lately *= a; now_.often *= b;
    if (now_.lately > 1e200) { for (auto& u : uses_) { u.lately /= now_.lately; u.often /= now_.often; } now_ = {1, 1}; }
}

// Up to `n` slots of a pool for experts of `layer`, those first that are free or hold the least useful experts.
void WeightStore::find_victims(int layer, int from, int n, double max_score, std::vector<int>& out) {
    out.clear(); if (n <= 0) return;
    const Pool& pool = pools_[from]; const int layers = (int)missing_.size(); std::vector<std::pair<double, int>> best;  // a heap, the worst on top
    std::vector<double> near(layers); for (int l = 0; l < layers; l++) near[l] = this->near(l, layer);
    for (int i = 0; i < pool.count + (int)pool.guests.size(); i++) {
        const int s = i < pool.count ? pool.first + i : pool.guests[i - pool.count]; auto& x = slots_[s]; if (x.pins) continue;
        const int st = x.state.load(std::memory_order_acquire); if (st == LOADING || st == EXPANDING) continue;
        const double v = st == FREE || st == FAILED ? -2 : value(x, near[x.key / per_layer_]); if (v > max_score || ((int)best.size() == n && v >= best[0].first)) continue;
        if ((int)best.size() == n) { std::pop_heap(best.begin(), best.end()); best.pop_back(); }
        best.push_back({v, s}); std::push_heap(best.begin(), best.end());
    }
    std::sort_heap(best.begin(), best.end()); for (auto& b : best) out.push_back(b.second);
}
// Only what is asked for again and again goes through the cache of the system: the rest would come more slowly and drive that out.
const File& WeightStore::by_use(int k) {
    const int l = k / per_layer_, id = k % per_layer_; return map_ && (uses_[k].often > 1.5 * now_.often || map_->there(dir.expert_off(l, id), dir.expert_size(l, id))) ? from(experts_from_) : direct_;
}
uint8_t* WeightStore::assign(int k, int s) {
    const int layer = k / per_layer_, id = k % per_layer_; auto& x = slots_[s]; if (x.key >= 0) where_[x.key] = -1;
    x.key = k; x.pins = 0; x.speculative = x.copy = false; x.state.store(LOADING, std::memory_order_release); where_[k] = s; bind(x, k, x.p);
    return as_stored(dir.expert(layer, id)) ? x.p : x.p + pools_[pool_of_[k]].bytes - dir.expert_size(layer, id);  // the compact form goes to the end of the slot, so that it can be expanded in place from the front
}
void WeightStore::start_load(int k, int s, bool urgent) {
    const int layer = k / per_layer_, id = k % per_layer_; uint8_t* to = assign(k, s); auto& x = slots_[s]; x.speculative = !urgent; const size_t n = dir.expert_size(layer, id);
    const File& f = by_use(k); io_.read(f, to, n, dir.expert_off(layer, id), &x.state, as_stored(dir.expert(layer, id)) ? READY : RAW, FAILED); stats.bytes_read += n; if (&f == &kept_) seen_[k] = 1;
}
void WeightStore::expand(Slot& s) {
    const int layer = s.key / per_layer_, id = s.key % per_layer_; uint8_t* p = s.p; auto& E = dir.expert(layer, id); const size_t n = dir.expert_size(layer, id);
    static thread_local std::vector<uint8_t> tmp; tmp.resize(n); std::memcpy(tmp.data(), p + pools_[pool_of_[s.key]].bytes - n, n); size_t o = 0;
    for (auto& m : E.part) {
        const uint8_t* src = tmp.data() + m.off;
        if (const Fmt to = held(m.fmt); to != m.fmt) {
            const size_t a = group_layout(m.fmt, m.nc).stride, b = group_layout(to, m.nc).stride;
            for (int g = 0; g < m.nr / kRows; g++) kernels().expand(m.fmt, src + a * g, m.nc, p + o + b * g);
            o += align_up(b * (m.nr / kRows), 64);
        } else { std::memcpy(p + o, src, m.bytes); o += align_up(m.bytes, 64); }
    }
}

// Slots of the right size for as many of the experts as there are any for, the first ones first; ids keeps the others. part: if not 0, only one of so many slots of each size.
std::vector<std::pair<int, int>> WeightStore::find_room(int layer, std::vector<int>& ids, int part) {
    const auto& sizes = sizes_[layer]; std::vector<std::vector<int>> to(sizes.size()); std::vector<size_t> used(sizes.size()); std::vector<std::pair<int, int>> r; std::vector<int> left;
    for (size_t i = 0; i < sizes.size(); i++) {
        const int p = sizes[i].first, n = (int)std::count_if(ids.begin(), ids.end(), [&](int id) { return pool_of_[key(layer, id)] == p; });
        find_victims(layer, p, part ? std::min(n, pools_[p].count / part) : n, std::numeric_limits<double>::infinity(), to[i]);
    }
    for (int id : ids) { size_t i = 0; while (sizes[i].first != pool_of_[key(layer, id)]) i++; if (used[i] < to[i].size()) r.push_back({id, to[i][used[i]++]}); else left.push_back(id); }
    ids = std::move(left); return r;
}
std::vector<size_t> WeightStore::turns(int layer, const std::vector<int>& ids) const {
    std::vector<int> all(pools_.size()), now(pools_.size()); for (int id : ids) all[pool_of_[key(layer, id)]]++;
    std::vector<size_t> cut{0}; bool fits = true; for (size_t p = 0; p < pools_.size(); p++) fits = fits && all[p] <= pools_[p].count - pools_[p].lent;
    for (size_t i = 0; i < ids.size() && !fits; i++) {
        const int p = pool_of_[key(layer, ids[i])], room = pools_[p].count - pools_[p].lent;
        if (all[p] > room && now[p] == std::max(1, room / 2)) { cut.push_back(i); std::fill(now.begin(), now.end(), 0); }  // of a size that fits as a whole, a turn has as many as come
        now[p]++;
    }
    cut.push_back(ids.size()); return cut;
}

void WeightStore::used(int layer, const int* ids, int n) {
    // Layer by layer, because until a layer is reached the best guess for it is what the conversation before used.
    if (old_[layer]) { for (int i = 0; i < per_layer_; i++) { auto& u = uses_[key(layer, i)]; u.lately *= kOld; u.often *= kOld; } old_[layer] = 0; }
    for (int i = 0; i < n; i++) { auto& u = uses_[key(layer, ids[i])]; u.lately += now_.lately; u.often += now_.often; }
}
// Whether the system has it in memory. That is asked only now and then.
bool WeightStore::kept(int layer, int id) {
    const int k = key(layer, id); if (!map_ || !as_stored(dir.expert(layer, id)) || dir.expert_off(layer, id) + dir.expert_size(layer, id) + 64 > map_->size()) return false;  // the kernels look a little beyond the end
    if (const double t = now_s(); t > sure_[k]) { if (!map_->there(dir.expert_off(layer, id), dir.expert_size(layer, id))) return false; sure_[k] = t + 1; }
    return true;
}
// Then it is computed where it lies there and takes no place here. The same goes for one that came through the cache of the system before and is not seen there,
// as Windows shows only what we have touched: it is read once more, into nothing, so that the system fetches it if it has to.
bool WeightStore::again(int layer, int id) { return !lying_.empty() && seen_[key(layer, id)] && as_stored(dir.expert(layer, id)) && &from(experts_from_) == &kept_; }
int WeightStore::lie(int layer, int id) {
    const int k = key(layer, id); const bool in = kept(layer, id); if (lying_.empty() || (!in && !again(layer, id))) return -1;
    const int s = lying_.back(); lying_.pop_back(); auto& x = slots_[s]; const uint64_t off = dir.expert_off(layer, id), n = dir.expert_size(layer, id);
    x.key = k; x.pins = 0; x.speculative = x.copy = false; x.p = const_cast<uint8_t*>(map_->at(off)); bind(x, k, x.p); x.state.store(in ? READY : LOADING, std::memory_order_release); where_[k] = s; stats.lying++;
    if (!in) { io_.read(kept_, nowhere_.p, n, off, &x.state, READY, FAILED); stats.bytes_read += n; }
    return s;
}
void WeightStore::release(int layer, const int* ids, int n) {
    for (int i = 0; i < n; i++) { int& w = where_[key(layer, ids[i])]; auto& x = slots_[w]; if (--x.pins || !x.lies) continue; io_.wait(x.state, LOADING); sure_[x.key] = now_s() + 1; x.key = -1; lying_.push_back(w); w = -1; }
}
void WeightStore::acquire(int layer, int* ids, int n) {
    used(layer, ids, n); int front = 0, early = 0;
    for (int i = 0; i < n; i++) {  // pin what is here first, so loading the rest cannot evict it
        int k = key(layer, ids[i]), s = where_[k];
        if (s >= 0 && slots_[s].state.load(std::memory_order_acquire) == FAILED) { where_[k] = -1; slots_[s].key = -1; s = -1; }
        if (s < 0 && (s = lie(layer, ids[i])) < 0) continue;
        slots_[s].pins++; stats.hits++; if (slots_[s].speculative) { slots_[s].speculative = false; stats.prefetch_used++; early++; }
        std::swap(ids[front++], ids[i]);
    }
    missing_[layer] += 0.1 * (n - front + early - missing_[layer]);
    std::vector<int> rest(ids + front, ids + n);
    for (int tries = 0; !rest.empty();) {
        const auto to = find_room(layer, rest, 0);
        if (to.empty()) { if (++tries > 1000000) throw std::runtime_error("expert cache exhausted"); io_.flush(); io_.poll(); std::this_thread::yield(); }  // everything is being read
        for (auto& [id, s] : to) { start_load(key(layer, id), s, true); slots_[s].pins++; stats.misses++; }
    }
    std::stable_partition(ids, ids + front, [&](int id) { return resident(layer, id); });
}
void WeightStore::prefetch(int layer, const int* ids, int n) {
    std::vector<int> want, here; bool read = false;
    for (int i = 0; i < n; i++) { const int k = key(layer, ids[i]); if (where_[k] < 0) {
        if (kept(layer, ids[i])) continue;
        if (!again(layer, ids[i])) { want.push_back(ids[i]); continue; }
        const uint64_t size = dir.expert_size(layer, ids[i]); io_.read(kept_, nowhere_.p, size, dir.expert_off(layer, ids[i]), &nobody_, READY, FAILED); stats.bytes_read += size; read = true;  // lie() will find it in the memory of the system
    } else { here.push_back(where_[k]); slots_[where_[k]].pins++; } }  // must not make room for the others
    const auto to = find_room(layer, want, 4);
    for (auto& [id, s] : to) { start_load(key(layer, id), s, false); stats.prefetched++; }
    for (int s : here) slots_[s].pins--;
    if (read || !to.empty()) io_.flush();
}
bool WeightStore::hold(int layer, int id) {
    const int s = where_[key(layer, id)]; if (s < 0) return false;
    auto& x = slots_[s]; const int st = x.state.load(std::memory_order_acquire); if (st != LOADING && st != RAW && (st != READY || !as_stored(dir.expert(layer, id)))) return false;
    x.pins++; stats.hits++; if (x.speculative) { x.speculative = false; stats.prefetch_used++; } return true;
}
std::vector<int> WeightStore::take(int layer, std::vector<int> ids) {
    for (int id : ids) if (const int k = key(layer, id), s = where_[k]; s >= 0 && slots_[s].state.load(std::memory_order_acquire) == FAILED) { where_[k] = -1; slots_[s].key = -1; }
    std::erase_if(ids, [&](int id) { return where_[key(layer, id)] >= 0; }); std::vector<int> r;
    for (auto& [id, s] : find_room(layer, ids, 0)) { start_load(key(layer, id), s, true); slots_[s].pins++; stats.misses++; r.push_back(id); }
    return r;
}
const uint8_t* WeightStore::stored(int layer, int id) {
    auto& x = slots_[where_[key(layer, id)]]; io_.wait(x.state, LOADING); if (x.state.load(std::memory_order_acquire) == FAILED) throw std::runtime_error("reading an expert from disk failed");
    return as_stored(dir.expert(layer, id)) ? x.p : x.p + pools_[pool_of_[key(layer, id)]].bytes - dir.expert_size(layer, id);
}
void WeightStore::fetch(int layer, int id, uint8_t* to, std::atomic<int>* state) {
    const uint64_t n = dir.expert_size(layer, id); io_.read(by_use(key(layer, id)), to, n, dir.expert_off(layer, id), state, 1, 2); stats.misses++; stats.bytes_read += n;
}
bool WeightStore::reads_to(uint8_t* page) const { try { direct_.read_at(page, kPage, 0); return true; } catch (const std::exception&) { return false; } }
void WeightStore::elsewhere(int layer, int id, bool yes) { if (const int s = where_[key(layer, id)]; s >= 0) slots_[s].copy = yes; }
void WeightStore::expect(std::vector<Return>& some, int now, size_t most) {
    std::erase_if(some, [&](auto& r) { return where_[key(r.layer, r.id)] >= 0; }); std::vector<std::pair<double, Return>> all; for (auto& r : some) all.push_back({worth(r.layer, r.id, now), r});
    std::sort(all.begin(), all.end(), [](auto& a, auto& b) { return a.first > b.first; }); if (all.size() > most) all.resize(most); some.clear();
    for (size_t p = 0; p < pools_.size() && !all.empty(); p++) {
        std::vector<std::pair<double, Return>> own; for (auto& x : all) if (pool_of_[key(x.second.layer, x.second.id)] == int(p)) own.push_back(x);
        std::vector<int> to; if (!own.empty()) find_victims(now, int(p), int(own.size()), own[0].first, to);
        for (size_t i = 0; i < to.size(); i++) {  // the best one in place of the worst one, as long as that gains something
            auto& x = slots_[to[i]]; const int st = x.state.load(std::memory_order_acquire); if (st != FREE && st != FAILED && value(x, near(x.key / per_layer_, now)) >= own[i].first) break;
            Return r = own[i].second; r.to = assign(key(r.layer, r.id), to[i]); x.pins = 1; some.push_back(r);
        }
    }
}
void WeightStore::arrived(const Return& r, bool whole) {
    int& w = where_[key(r.layer, r.id)]; auto& x = slots_[w]; x.pins = 0; x.state.store(!whole ? FREE : as_stored(dir.expert(r.layer, r.id)) ? READY : RAW, std::memory_order_release); if (!whole) x.key = w = -1;
}
const Expert& WeightStore::wait(int layer, int id) {
    auto& s = slots_[where_[key(layer, id)]]; io_.wait(s.state, LOADING); int st = RAW;
    if (s.state.compare_exchange_strong(st, EXPANDING, std::memory_order_acq_rel)) { expand(s); s.state.store(st = READY, std::memory_order_release); }
    while (st == EXPANDING) { std::this_thread::yield(); st = s.state.load(std::memory_order_acquire); }
    if (st != READY) throw std::runtime_error("reading an expert from disk failed");
    return s.e;
}
uint8_t* WeightStore::borrow(size_t& bytes) {
    std::vector<Pool*> order; for (auto& p : pools_) order.push_back(&p);  // from where most is left
    auto left = [](const Pool* p) { return p->bytes * (p->count - p->lent - p->few); }; std::sort(order.begin(), order.end(), [&](auto* a, auto* b) { return left(a) > left(b); });
    for (bool again : {false, true}) for (Pool* q : order) {
        auto& p = *q; const int n = int((bytes + p.bytes - 1) / p.bytes); if (n > p.count - p.lent - p.few) continue;
        io_.poll(); int from = -1, busy = 0; double sum = 0, best = 0; std::vector<double> v(p.count);  // -1: in use
        for (int i = 0; i < p.count; i++) {
            auto& x = slots_[p.first + i]; if (again && !x.pins) io_.wait(x.state, LOADING);  // reads under way may stand between free slots
            const int st = x.state.load(std::memory_order_acquire);
            v[i] = x.pins || st == LOADING || st == EXPANDING ? -1 : st == FREE || st == FAILED || x.copy ? 0 : worth(x.key);
            busy += v[i] < 0; sum += std::max(v[i], 0.0); if (i >= n) { busy -= v[i - n] < 0; sum -= std::max(v[i - n], 0.0); }
            if (i >= n - 1 && !busy && (from < 0 || sum < best)) { from = i - n + 1; best = sum; }
        }
        if (from < 0) continue;
        for (int i = from; i < from + n; i++) lend(size_t(p.first + i));
        p.lent += n; bytes = n * p.bytes; return slots_[p.first + from].p;
    }
    // No size has enough of its own. Their slots lie one after the other, so the end of one and the beginning of the next can do together.
    std::vector<int> taken(pools_.size()), of; for (size_t i = 0; i < pools_.size(); i++) of.insert(of.end(), pools_[i].count, (int)i);
    std::vector<double> v(nslots_); size_t from = 0, best_from = 0, best_end = 0, busy = 0; uint64_t size = 0; double sum = 0, best = 0;
    for (size_t e = 0; e < nslots_ && pools_.size() > 1; e++) {
        auto& x = slots_[e]; if (!x.pins) io_.wait(x.state, LOADING);
        const int st = x.state.load(std::memory_order_acquire); v[e] = x.pins || st == EXPANDING ? -1 : st == FREE || st == FAILED ? 0 : worth(x.key);
        size += pools_[of[e]].bytes; taken[of[e]]++; busy += v[e] < 0; sum += std::max(v[e], 0.0);
        for (; size - pools_[of[from]].bytes >= bytes; from++) { size -= pools_[of[from]].bytes; taken[of[from]]--; busy -= v[from] < 0; sum -= std::max(v[from], 0.0); }
        bool ok = size >= bytes && !busy; for (size_t i = 0; i < pools_.size(); i++) ok = ok && taken[i] <= std::max(0, pools_[i].count - pools_[i].lent - pools_[i].few);
        if (ok && (!best_end || sum < best)) { best = sum; best_from = from; best_end = e + 1; }
    }
    if (!best_end) return nullptr;
    bytes = 0; for (size_t i = best_from; i < best_end; i++) { lend(i); pools_[of[i]].lent++; bytes += pools_[of[i]].bytes; }
    return slots_[best_from].p;
}
void WeightStore::lend(size_t s) {
    auto& x = slots_[s]; if (x.key >= 0) where_[x.key] = -1;
    x.key = -1; x.speculative = false; x.state.store(FREE, std::memory_order_release); x.pins = 1; lent_.push_back((int)s);
}
void WeightStore::give_back() { for (int s : lent_) slots_[s].pins = 0; lent_.clear(); for (auto& p : pools_) p.lent = p.aside; }
void WeightStore::empty_out(uint64_t bytes, std::vector<int>& to) {
    const auto lent = std::exchange(lent_, {}); bytes = std::min<uint64_t>(bytes, arena_.n / 4);  // a pass has to find room, too
    for (size_t piece = size_t(32) << 20; bytes && piece >= size_t(1) << 20;) {
        size_t got = size_t(std::min<uint64_t>(bytes, piece)); std::vector<int> had; for (auto& p : pools_) had.push_back(p.lent);
        uint8_t* p = borrow(got); if (!p) { piece /= 2; continue; }
        if (leaves) leaves(p, got);
        big_forget(p, got); bytes -= std::min<uint64_t>(bytes, got); to.insert(to.end(), lent_.begin(), lent_.end()); lent_.clear(); for (size_t i = 0; i < pools_.size(); i++) pools_[i].aside += pools_[i].lent - had[i];
    }
    lent_ = lent;
}
void WeightStore::fill_again(std::vector<int>& from) {
    for (int s : from) { slots_[s].pins = 0; for (auto& p : pools_) if (s >= p.first && s < p.first + p.count) p.lent--, p.aside--; }
    from.clear();
}
void WeightStore::set_aside(uint64_t bytes) { const auto l = busy(); give_back(); empty_out(bytes, aside_); }
void WeightStore::take_back() { const auto l = busy(); fill_again(aside_); }
uint64_t WeightStore::make_room(uint64_t bytes) {
    for (wish_ = bytes; done_ != bytes; std::this_thread::sleep_for(std::chrono::milliseconds(1))) if (std::unique_lock l(busy_, std::try_to_lock); l) follow();
    const std::lock_guard l(busy_); return made_;
}
void WeightStore::follow() {
    const uint64_t bytes = wish_; if (bytes == done_) return;
    fill_again(away_); if (std::exchange(back_, -1) >= 0 || made_) for (int l = 0; l < (int)out_.size(); l++) if (out_[l]) bring(l), out_[l] = 0;
    uint64_t got = 0; if (bytes) { empty_out(bytes, away_); for (int s : away_) for (auto& p : pools_) if (s >= p.first && s < p.first + p.count) got += p.bytes; }
    uint64_t largest = 0; for (int l = (int)homes_.size() - 1; l >= 0 && got < bytes + largest; l--) {  // one of them is back while it is computed
        uint64_t n = 0; for (auto& h : homes_[l]) n += h.bytes;
        if (n) let_go(l), out_[l] = 1, got += n, largest = std::max(largest, n);
    }
    made_ = got - largest; done_ = bytes;
}
void WeightStore::bring(int layer) { for (auto& h : homes_[layer]) for (uint64_t o = 0; o < h.bytes; o += 32 << 20) direct_.read_at(h.p + o, std::min<uint64_t>(h.bytes - o, 32 << 20), h.off + o); }
void WeightStore::let_go(int layer) { for (auto& h : homes_[layer]) big_forget(h.p, h.bytes); }
std::vector<int> WeightStore::move_in(uint8_t* p, uint64_t bytes) {
    const auto l = busy();
    std::vector<int> in; std::vector<double> had(pools_.size());
    for (bytes = bytes / kPage * kPage;;) {  // in turn, so that every size gets its share, and from the end, which is needed last
        int best = -1; for (size_t i = 0; i < pools_.size(); i++) if (pools_[i].bytes <= bytes && pools_[i].count + (int)pools_[i].guests.size() < pools_[i].experts && (best < 0 || had[i] / pools_[i].count < had[best] / pools_[best].count)) best = (int)i;
        if (best < 0) { std::reverse(in.begin(), in.end()); return in; }
        if (unused_.empty()) { unused_.push_back((int)slots_.size()); slots_.emplace_back(); }
        const int s = unused_.back(); unused_.pop_back(); bytes -= pools_[best].bytes; had[best]++;
        slots_[s].p = p + bytes; pools_[best].guests.push_back(s); in.push_back(s);
    }
}
void WeightStore::move_out(int s, bool over) {
    const auto l = busy(); auto& x = slots_[s]; if (x.pins && !over) throw std::logic_error("an expert in use was to be moved");
    io_.wait(x.state, LOADING); while (x.state.load(std::memory_order_acquire) == EXPANDING) std::this_thread::yield();
    const int st = x.state.load(std::memory_order_acquire), k = x.key; Pool* pool = nullptr;
    for (auto& p : pools_) if (auto i = std::find(p.guests.begin(), p.guests.end(), s); i != p.guests.end()) { p.guests.erase(i); pool = &p; }
    if (k >= 0) {
        std::vector<int> to; if (st != FAILED && !x.copy) find_victims(k / per_layer_, pool_of_[k], 1, worth(k), to);
        where_[k] = -1;
        if (!to.empty()) {
            auto& y = slots_[to[0]]; if (y.key >= 0) where_[y.key] = -1;
            std::memcpy(y.p, x.p, pool->bytes); y.key = k; y.speculative = x.speculative; y.copy = false; bind(y, k, y.p); y.state.store(st, std::memory_order_release); where_[k] = to[0];
        }
    }
    x.key = -1; x.pins = 0; x.speculative = false; x.state.store(FREE, std::memory_order_release); unused_.push_back(s);
}

void WeightStore::read_rows(const PackRows& t, const File& f, const uint64_t* rows, int n, float* out, size_t stride) const {
    std::vector<uint8_t> b(t.row_bytes);
    for (int i = 0; i < n; i++) { f.read_at(b.data(), b.size(), t.off + rows[i] * t.row_bytes); dequant_row(t.type, b.data(), out + i * stride, t.dim); }
}

}  // namespace mk
