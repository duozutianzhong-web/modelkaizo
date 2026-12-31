#include "gpu_attention.h"

#include <algorithm>
#include <cstring>

namespace mk {

#include "gpu/attention/words.inl"

namespace {
constexpr uint32_t kRaw = 64, kPairs = 96, kOwnPairs = 24, kOwn = 64;  // raw index keys kept; changes of the tables for all layers and for one, and words for these; then slot and place of five blocks
constexpr int kOpen = 6;  // the latest blocks: they can still change, as 16 tokens can be taken back
struct Places {  // as in gpu/attention/attn.glsl, which explains them
    uint32_t scale, rank, slot, place, token, raw, norm, low, blocks, own, lists, records, keys; size_t card, room;
    explicit Places(const GpuAttention::Shape& s) {
        const uint32_t S = s.slots, N = GpuAttention::kTokens, H = s.heads, X = s.ix_heads, L = s.layers;
        scale = S * 32; rank = scale + S; slot = rank + S; place = slot + S; token = place + S; raw = token + (s.pictures ? S * 8 : 0); norm = raw + kRaw * 128; low = norm + 768; blocks = low + 3072 * 64; card = blocks + size_t(s.places) * GpuAttention::kBlock / 4;
        own = kPairs * 2; lists = own + L * kOwn; records = lists + L * N * s.top; const uint32_t query = records + L * 4 * 33;
        keys = query + N * H * 512 + N * X * 33 + N * H * (s.top * 4 + 4) + N * (2050 + S / 16 + S / 512); room = keys + size_t(N) * S;
    }
};
GpuAttention::Shape rounded(GpuAttention::Shape s) { s.slots = (s.slots + 1023) / 1024 * 1024; return s; }
}  // namespace
struct GpuAttention::Pairs { uint32_t *at, most, n = 0; void set(uint32_t place, uint32_t value) {
    for (uint32_t i = 0; i < n; i++) if (at[2 * i] == place) { at[2 * i + 1] = value; return; }  // all are written at the same time
    if (n == most) throw GpuError("too many changes of the attention memory at once");
    at[2 * n] = place; at[2 * n++ + 1] = value;
} };

uint64_t GpuAttention::bytes(const Shape& s) { return uint64_t(Places(rounded(s)).card) * 4 * s.layers; }
size_t GpuAttention::work(const Shape& s) { return Places(rounded(s)).room * 4; }

GpuAttention::GpuAttention(Gpu& g, const Shape& s, uint32_t own, const float* low, const float* high) : g_(g), s_(rounded(s)), news_(own) {
    if (s.heads < 2 || s.heads % 2 || s.heads > 32 || s.ix_heads < 1 || s.top < 1 || s.top > 512 || s.places < s.top + 2 * kOpen || s_.slots > 1 << 20) throw GpuError("an attention memory it cannot hold");
    const Places p(s_); scale_ = p.scale; rank_ = p.rank; slot_ = p.slot; place_ = p.place; token_ = p.token; raw_ = p.raw; norm_ = p.norm; low_ = p.low; blocks_ = p.blocks; own_ = own + p.own; lists_ = own + p.lists; records_ = own + p.records; keys_ = own + p.keys;
#define MK_X(name) run_.name = g.shader(k_##name, sizeof k_##name);
    MK_X(news) MK_X(vector) MK_X(count) MK_X(limit) MK_X(mark) MK_X(list) MK_X(score) MK_X(softmax) MK_X(mix)
#undef MK_X
    run_.scan = g.info().dot ? g.shader(k_scan_dot, sizeof k_scan_dot) : g.shader(k_scan, sizeof k_scan);
    for (int l = 0; l < s_.layers; l++) { at_.push_back(g.room(p.card * 4)); write(l, low_, low, 1024 * 64); write(l, low_ + 1024 * 64, high, 2048 * 64); }
    where_.assign(s_.layers, std::vector<int32_t>(s_.slots, -1)); holds_.assign(s_.layers, std::vector<int32_t>(s_.places, -1)); kept_.assign(s_.layers, std::vector<char>(s_.places, 0)); hand_.assign(s_.layers, 0); alone_.assign(s_.layers, 0); open({});
}
void GpuAttention::norms(int layer, const float* key, const float* query, const float* ix_query, const float* ix_key) {
    write(layer, norm_, key, 256); write(layer, norm_ + 256, query, 256); write(layer, norm_ + 512, ix_query, 128); write(layer, norm_ + 640, ix_key, 128);
}

void GpuAttention::open(const std::vector<int32_t>& slots, bool same, const Where* where) {
    if (slots.size() > size_t(s_.slots) || (s_.pictures && !where && !slots.empty())) throw GpuError("an attention memory it cannot hold");
    slots_ = slots; ranks_.assign(s_.slots, -1); high_ = 0; for (size_t i = 0; i < slots.size(); i++) { ranks_[slots[i]] = int(i); high_ = std::max(high_, slots[i] + 1); }
    now_ = int(slots.size());
    for (int l = 0; l < s_.layers; l++) {
        for (int v = 0; v < s_.slots; v++) if (where_[l][v] >= 0 && (!same || ranks_[v] < 0)) leave(l, v);
        write(l, rank_, ranks_.data(), s_.slots); write(l, place_, where_[l].data(), s_.slots); if (!slots.empty()) write(l, slot_, slots.data(), slots.size());
        if (s_.pictures && !slots.empty()) write(l, token_, where, slots.size() * 8);
    }
}
void GpuAttention::put_index(int layer, int slot, int n, const uint8_t* keys, const float* scales) { write(layer, uint32_t(slot) * 32, keys, size_t(n) * 32); write(layer, scale_ + slot, scales, n); }
void GpuAttention::put_raw(int layer, int64_t from, int n, const float* x) { for (int i = std::max(0, n - int(kRaw)); i < n; i++) write(layer, raw_ + uint32_t((from + i) % kRaw) * 128, x + size_t(i) * 128, 128); }

void GpuAttention::get_raw(int layer, int64_t from, int n, float* x) { for (int i = 0; i < n; i++) g_.read({at_[layer].arena, at_[layer].at + raw_ + uint32_t((from + i) % kRaw) * 128}, x + size_t(i) * 128, 128 * 4); }
void GpuAttention::leave(int layer, int slot) { int32_t& p = where_[layer][slot]; if (p >= 0) { holds_[layer][p] = -1; kept_[layer][p] = 0; p = -1; } }
int GpuAttention::take(int layer, int slot, int& gone) {
    gone = -1; int32_t& p = where_[layer][slot]; if (p >= 0) return p;
    for (int i = 0; i < 2 * s_.places; i++) {
        const int at = hand_[layer]; hand_[layer] = (at + 1) % s_.places; const int v = holds_[layer][at]; char& kept = kept_[layer][at];
        if (v >= 0) {
            if (kept == 2 || ranks_[v] >= now_ - kOpen) continue;
            if (kept) { kept = 0; continue; }
            gone = v; leave(layer, v);
        }
        holds_[layer][at] = slot; return p = at;
    }
    throw GpuError("too few places for the attention memory");
}
void GpuAttention::put(int layer, const std::vector<int>& slots, const Read& read) {
    const size_t most = size_t(kTokens) * s_.slots / (4 + kBlock / 4);  // through the room of the scores, which nothing needs now
    for (size_t from = 0; from < slots.size(); from += most) {
        const int m = int(std::min(most, slots.size() - from)); auto* words = reinterpret_cast<uint32_t*>(g_.there()); uint32_t *pairs = words + keys_, n = 0; const size_t data = (size_t(keys_) + 4 * m) * 4; std::vector<int> at(m);
        for (int i = 0; i < m; i++) {
            const int slot = slots[from + i]; int gone; at[i] = take(layer, slot, gone); kept_[layer][at[i]] = 2; read(slot, g_.there() + data + i * kBlock);
            if (gone >= 0) { pairs[2 * n] = place_ + gone; pairs[2 * n++ + 1] = ~0u; }
            pairs[2 * n] = place_ + slot; pairs[2 * n++ + 1] = uint32_t(at[i]);
        }
        words[0] = 0; g_.begin(); g_.up(0, 4); g_.up(size_t(keys_) * 4, size_t(n) * 8);  // word 0: this has to run after a stop
        for (int i = 0, k; i < m; i += k) { for (k = 1; i + k < m && at[i + k] == at[i] + k;) k++; g_.up_to({at_[layer].arena, block_at(layer, at[i])}, data + i * kBlock, k * kBlock); }
        g_.then(); step(run_.news, 0, layer, (n + 63) / 64, 1, keys_, n); g_.then(); g_.run();
    }
    for (int v : slots) kept_[layer][where_[layer][v]] = 1;
}
void GpuAttention::bring(int layer, const GpuRun::Report& r, const Read& read) {
    const size_t at = (lists_ + size_t(layer) * kTokens * s_.top) * 4; g_.begin(); g_.down(at, size_t(n_) * s_.top * 4); g_.run();
    std::vector<int> slots(r.missing, r.missing + r.count); std::sort(slots.begin(), slots.end()); slots.erase(std::unique(slots.begin(), slots.end()), slots.end());
    auto& kept = kept_[layer]; for (int t = 0; t < n_; t++) for (int v : choice(layer, t)) if (const int p = where_[layer][v]; p >= 0) kept[p] = 2;
    put(layer, slots, read); for (char& k : kept) if (k) k = 1;
}

void GpuAttention::step(int shader, uint32_t mode, int layer, uint32_t x, uint32_t y, uint32_t a, uint32_t b, uint32_t c, uint32_t stage) {
    uint32_t eps; std::memcpy(&eps, &s_.eps, 4); const Push push{at_[layer].at, uint32_t(P_), uint32_t(n_), uint32_t(layer), uint32_t(high_ + 15) / 16 * 16, stage, a, b, c}; auto u = [](int v) { return uint32_t(v); };
    g_.step(shader, {u(s_.heads), u(s_.ix_heads), u(s_.top), u(s_.slots), u(s_.layers), s_.pictures, news_, eps, mode, u(s_.heads * 4)}, at_[layer].arena, &push, sizeof push, x, y);
}
void GpuAttention::begin(int64_t P, int n, const int32_t* slots) {
    if (n < 1 || P + n > int64_t(s_.slots) * 4 || (P + 3) / 4 > int64_t(slots_.size())) throw GpuError("tokens the attention memory has no room for");
    popped_.clear(); took_.clear(); const int first = int(P / 4), last = int((P + n - 1) / 4); from_ = P;
    while (int(slots_.size()) > (P + 3) / 4) { const int v = slots_.back(); slots_.pop_back(); ranks_[v] = -1; popped_.push_back(v); for (int l = 0; l < s_.layers; l++) leave(l, v); }
    had_ = int(slots_.size()); for (int b = had_; b <= last; b++) { const int v = slots[b - first]; slots_.push_back(v); ranks_[v] = b; high_ = std::max(high_, v + 1); }
}
void GpuAttention::table(Pairs& all, int first, int last) const {
    if (P_ == from_) for (int v : popped_) all.set(rank_ + v, ~0u);
    for (int b = std::max(first, had_); b <= last; b++) { all.set(rank_ + slots_[b], b); all.set(slot_ + b, slots_[b]); }
}
void GpuAttention::places(int layer, uint32_t* at, int first, int last) {
    Pairs own{at, kOwnPairs};
    for (int b = first; b <= last; b++) {
        const int v = slots_[b]; int gone, p = where_[layer][v]; if (p < 0 && b < had_) throw GpuError("the unfinished block is not there");
        if (p < 0) { p = take(layer, v, gone); took_.push_back({P_, v, p, gone}); if (gone >= 0) own.set(place_ + gone, ~0u); own.set(place_ + v, p); }
        at[2 * kOwnPairs + 2 * (b - first)] = v; at[2 * kOwnPairs + 2 * (b - first) + 1] = p;
    }
    alone_[layer] = own.n;
}
void GpuAttention::start(int64_t P, int n, const int32_t* slots, const Where* where) {
    if (n > kTokens) throw GpuError("tokens the attention memory has no room for");
    begin(P, n, slots); P_ = P; n_ = n; now_ = int(slots_.size()); auto* words = reinterpret_cast<uint32_t*>(g_.there()); Pairs all{words + news_, kPairs}; const int first = int(P / 4), last = int((P + n - 1) / 4); table(all, first, last);
    if (s_.pictures) for (int t = 0; t < n; t++) { const Where w = where ? where[t] : Where{uint32_t(P + t), 0, 0}; all.set(token_ + uint32_t(P + t) * 2, w.time); all.set(token_ + uint32_t(P + t) * 2 + 1, w.row | uint32_t(w.col) << 16); }
    common_ = all.n; for (int l = 0; l < s_.layers; l++) places(l, words + own_ + l * kOwn, first, last);
    g_.up(size_t(news_) * 4, size_t(lists_ - news_) * 4);
}
void GpuAttention::start(int layer, int64_t P, int n, size_t from) {
    static_assert(kNews == (2 * kPairs + kOwn) * 4); if (P == from_) took_.clear();
    P_ = P; n_ = n; const int first = int(P / 4), last = int((P + n - 1) / 4); now_ = last + 1; auto* words = reinterpret_cast<uint32_t*>(g_.there() + from); Pairs all{words, kPairs};
    table(all, first, last); common_ = all.n; places(layer, words + 2 * kPairs, first, last); g_.up(size_t(news_) * 4, 2 * kPairs * 4, from); g_.up((size_t(own_) + size_t(layer) * kOwn) * 4, kOwn * 4, from + 2 * kPairs * 4);
}
void GpuAttention::back_to(int layer, int64_t P, int n) {
    for (; !took_.empty() && took_.back().P > P; took_.pop_back()) { const Took& t = took_.back(); leave(layer, t.slot); if (t.gone >= 0) { where_[layer][t.gone] = t.place; holds_[layer][t.place] = t.gone; } }
    P_ = P; n_ = n; now_ = int((P + n - 1) / 4) + 1;
}
void GpuAttention::remember(int layer, uint32_t k, uint32_t v, uint32_t ix_k) {
    step(run_.news, 1, layer, 2 * n_, 1, news_, common_, alone_[layer], ix_k); step(run_.vector, 0, layer, n_ * 4, 1, k, v);
    if (const auto done = uint32_t((P_ + n_) / 4 - P_ / 4)) step(run_.vector, 3, layer, done, 1, ix_k);
}
void GpuAttention::follow(int layer) { if (const uint32_t n = std::max(common_, alone_[layer])) step(run_.news, 0, layer, (n + 63) / 64, 1, news_, common_, alone_[layer]); }
void GpuAttention::query(int layer, uint32_t q, uint32_t ix_q) { step(run_.vector, 1, layer, n_ * s_.heads, 1, q); step(run_.vector, 2, layer, n_ * s_.ix_heads, 1, ix_q); }
void GpuAttention::choose(int layer, uint32_t stage) {
    if ((P_ + n_) / 4 <= s_.top) return step(run_.list, 1, layer, n_, 1, 0, 0, 0, stage);
    const uint32_t groups = uint32_t(high_ + 63) / 64; step(run_.scan, 0, layer, groups); g_.then();
    for (uint32_t i = 0; i < 3; i++) { step(run_.count, i, layer, (groups + 63) / 64, n_); g_.then(); step(run_.limit, i, layer, n_); g_.then(); }
    step(run_.mark, 0, layer, groups, n_); g_.then(); step(run_.list, 0, layer, n_, 1, 0, 0, 0, stage);
}
void GpuAttention::attend(int layer, uint32_t to, uint32_t apart, bool floats) {
    step(run_.score, 0, layer, uint32_t(std::min<int64_t>((P_ + n_) / 4, s_.top)) + 1, n_); g_.then(); step(run_.softmax, 0, layer, n_ * s_.heads); g_.then(); step(run_.mix, floats, layer, n_ * s_.heads, 1, to, apart);
}

void GpuAttention::down_choices() { for (int l = 0; l < s_.layers; l++) g_.down((lists_ + size_t(l) * kTokens * s_.top) * 4, size_t(n_) * s_.top * 4); }
std::vector<int> GpuAttention::choice(int layer, int64_t P, const uint8_t* from) {
    const auto* at = reinterpret_cast<const int32_t*>(from); std::vector<int> r(at, at + std::min<int64_t>((P + 1) / 4, s_.top));
    for (int v : r) if (const int p = where_[layer][v]; p >= 0) kept_[layer][p] = std::max<char>(kept_[layer][p], 1);
    return r;
}
void GpuAttention::down_records(int layer, size_t to) { if (const int64_t done = (P_ + n_) / 4 - P_ / 4) g_.down((records_ + size_t(layer) * 4 * 33) * 4, size_t(done) * kRecord, to); }
const uint8_t* GpuAttention::record(int layer, int i) const { return g_.back() + (records_ + (size_t(layer) * 4 + i) * 33) * 4; }

}  // namespace mk
