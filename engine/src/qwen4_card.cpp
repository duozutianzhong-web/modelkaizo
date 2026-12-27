// Whole layers on the graphics card. A linear layer is one list of steps: the mixes, the delta net with its state, which stays on the
// card, what the router says and the shared expert; the experts themselves follow on the processor. An attention layer takes two lists,
// as its memory is in RAM and on the SSD. The residual streams go there and back. The steps are those of qwen4.cpp, bit for bit the
// same as with MK_ISA=card.
#include <algorithm>
#include <bit>
#include <cstring>

#include "qwen4.h"

namespace mk {
namespace {
uint32_t w(size_t bytes) { return uint32_t(bytes / 4); }
uint32_t bits(float x) { return std::bit_cast<uint32_t>(x); }
// Collects the steps first, as they need to know how much memory all of them take together.
class List {
public:
    explicit List(Gpu& card) : g(card) {}
    size_t room(size_t bytes) { const size_t r = at_; at_ = align_up(at_ + bytes, 64); return r; }
    size_t up(const void* from, size_t bytes) { const size_t r = room(bytes); before_.push_back([=, this] { std::memcpy(g.there() + r, from, bytes); }); add([=, this] { g.up(r, bytes); }); return r; }
    void down(size_t from, void* to, size_t bytes) { add([=, this] { g.down(from, bytes); }); after_.push_back([=, this] { std::memcpy(to, g.back() + from, bytes); }); }
    void then() { add([this] { g.then(); }); }
    void step(Gpu::Step s, std::vector<uint32_t> p, int state, int x, int y = 1) { add([=, this] { g.step(s, p, state, uint32_t(x), uint32_t(y)); }); }
    template <class F> void add(F f) { steps_.push_back(std::move(f)); }
    void run() { g.work(at_); for (auto& f : before_) f(); g.begin(); for (auto& f : steps_) f(); g.run(); for (auto& f : after_) f(); }
    Gpu& g;
private:
    size_t at_ = 0; std::vector<std::function<void()>> before_, steps_, after_;
};
// n vectors as the matrices take them: as they are, and in bytes.
struct Both { size_t x, sx, q, sq; };
}  // namespace

struct Qwen4::OnCard {
    List l; const Qwen4& m; const int n;
    OnCard(const Qwen4& model, int tokens) : l(*model.card), m(model), n(tokens) {}
    Both both(int count, int nc) { const size_t s = align_up(size_t(nc) * 4, 64), q = align_up(Gpu::input_bytes(Fmt::B8, nc), 64); return {l.room(s * count), s, l.room(q * count), q}; }
    size_t product(const QMat& a, const Both& in, int count, int groups = INT_MAX) {
        const size_t to = l.room(size_t(a.nr) * 4 * count), step = size_t(a.nr) * 4; groups = std::min(groups, a.groups()); const bool f = Gpu::floats(a.fmt);
        l.add([=, this, card = a.card] { l.g.product(card, f ? in.x : in.q, f ? in.sx : in.sq, count, to, step, 0, groups); }); return to;
    }
    // The input of a layer's half from the streams at `res`, after they took up y. inject: how much of its result each takes up then.
    Both mix(const Mix& a, uint32_t norm, size_t res, const size_t* y, const size_t* inj, int nc, size_t* inject, float* usual = nullptr) {
        const Config& c = m.c; const int D = c.dim, S = c.streams, W = D * S, need = inject ? a.down.groups() : c.lowrank % kRows ? a.down.groups() : c.lowrank / kRows; const float r = 1.0f / S;
        const Both xn = both(n, W), low = both(n, a.up.nc), cur = both(n, nc);
        l.step(Gpu::TAKE, {w(res), y ? w(*y) : 0, inj ? w(*inj) : 0, norm, w(xn.x), w(xn.q), w(xn.sq), uint32_t(D), y != nullptr, bits(c.eps), uint32_t(S), uint32_t(W)}, -1, n * S); l.then();
        const size_t lo = product(a.down, xn, n, need); l.then(); if (inject) *inject = l.room(size_t(n) * S * 4);
        l.step(Gpu::LOW, {w(lo), uint32_t(a.down.nr), w(low.x), w(low.sx), w(low.q), w(low.sq), uint32_t(c.lowrank), uint32_t(a.up.nc), uint32_t(S), inject ? w(*inject) : 0, inject != nullptr, bits(r)}, -1, n); l.then();
        const size_t g = product(a.up, low, n); l.then(); if (usual) l.down(g, usual, size_t(W) * 4);
        l.step(Gpu::GATE, {w(xn.x), w(g), w(cur.x), w(cur.sx), w(cur.q), w(cur.sq), uint32_t(D), uint32_t(nc), uint32_t(S), bits(1.0f / S)}, -1, n); l.then(); return cur;
    }
    // From the result of a layer's first half to what the processor needs for the experts.
    void second(int il, size_t res, size_t y, size_t inj, float* gates, const Parts& to) {
        const Config& c = m.c; const auto& L = m.L_[il]; const MoeLayer& M = L.moe; const int D = c.dim, F = M.su.nr; size_t inject; const Both x = mix(L.ffn_mix, L.at.ffn_mix, res, &y, &inj, M.su.nc, &inject, gates);
        const size_t scores = product(M.router, x, n), g = product(M.sg, x, n), u = product(M.su, x, n); const Both a = both(n, M.sd.nc); l.then();
        l.step(Gpu::ACT, {w(g), w(u), uint32_t(F), w(a.x), w(a.sx), w(a.q), w(a.sq), uint32_t(F), uint32_t(M.sd.nc)}, -1, n); l.then(); const size_t d = product(M.sd, a, n), out = l.room(size_t(n) * D * 4); l.then();
        l.step(Gpu::SHARE, {w(x.x), w(x.sx), L.at.sgate, w(d), uint32_t(M.sd.nr), w(out), uint32_t(D)}, -1, n); l.then();
        for (int t = 0; t < n; t++) l.down(x.x + t * x.sx, to.x + size_t(t) * D, size_t(D) * 4);
        l.down(res, to.res, size_t(n) * D * c.streams * 4); l.down(inject, to.inject, size_t(n) * c.streams * 4); l.down(scores, to.scores, size_t(n) * M.router.nr * 4); l.down(out, to.y, size_t(n) * D * 4);
    }
};

// Words of a layer's state: matrices, keys, updates, decays, inputs of the convolution. The latter ones are rings of 32 tokens, so that a
// step back needs nothing: what it takes away gets overwritten. At the end there is a place for matrices that only one pass needs.
struct Places { uint32_t S, k, delta, decay, conv, size; };
static Places places_of(const Config& c, int layer) {
    const uint32_t d = c.lin_dim, vh = c.lin_v_heads, kh = c.lin_k_heads, conv = (2 * kh + vh) * d; Places p; p.size = uint32_t(align_up(vh * d * d + 32 * (kh * d + vh * d + vh + conv), 16));
    p.S = p.size * layer; p.k = p.S + vh * d * d; p.delta = p.k + 32 * kh * d; p.decay = p.delta + 32 * vh * d; p.conv = p.decay + 32 * vh; return p;
}
static size_t room_bytes(const Config& c, int layers) { return (size_t(places_of(c, 0).size) * layers + size_t(c.lin_v_heads) * c.lin_dim * c.lin_dim) * 4; }

bool Qwen4::card_layer(int il) const { return !steps_.empty() && il < (int)steps_.size() && steps_[il]; }
uint64_t Qwen4::card_bytes() const {
    uint64_t v = 0; for (auto& [n, x] : ws->dir.vecs) v += x.n * 4;
    return v + 2 * room_bytes(c, (int)std::count(c.linear.begin(), c.linear.end(), 1)) + (uint64_t(8) << 20);  // two conversations
}
// The vectors of the layers that are there. Before the constructor has filled in the layers.
void Qwen4::prepare_card() {
    if (c.dim % 32 || c.lin_dim % 32 || c.lin_dim > 128 || std::max(c.dim, c.lowrank) > kWidest || c.streams > 8) return;
    card_vecs_.assign(16, 0); steps_.assign(c.linear.size(), 0); lin_on_card_.assign(c.linear.size(), -1); int nl = 0;
    for (int l = 0; l < c.layers; l++) if (ws->on_card(l)) { steps_[l] = 1; if (c.linear[l]) lin_on_card_[l] = nl++; }
    card_linear_ = nl;
}
void Qwen4::fill_card_vectors() {
    if (steps_.empty()) return;
    auto put = [&](const float* p, size_t n) { const uint32_t at = uint32_t(card_vecs_.size()); card_vecs_.insert(card_vecs_.end(), p, p + n); return at; }; const size_t W = size_t(c.dim) * c.streams;
    for (int l = 0; l < c.layers; l++) if (steps_[l]) {
        auto& L = L_[l]; const auto all = {&L.attn_mix.down, &L.attn_mix.up, &L.ffn_mix.down, &L.ffn_mix.up, &L.moe.router, &L.moe.sg, &L.moe.su, &L.moe.sd}; bool ok = !L.moe.bias && L.moe.sgate && L.moe.sg.nc == L.moe.su.nc;
        for (auto* m : all) ok = ok && m->card >= 0;
        for (auto* m : c.linear[l] ? std::vector<const QMat*>{&L.qkvz, &L.ba, &L.out} : std::vector<const QMat*>{&L.q, &L.k, &L.v, &L.o, &L.ixq, &L.ixk}) ok = ok && m->card >= 0;
        if (!ok) throw std::runtime_error("グラフィックカードを使えません: this model has a layer of another kind");
        L.at.attn_mix = put(L.attn_mix.norm, W); L.at.ffn_mix = put(L.ffn_mix.norm, W); L.at.sgate = put(L.moe.sgate, c.dim);
        if (c.linear[l]) { const size_t conv = size_t(2 * c.lin_k_heads + c.lin_v_heads) * c.lin_dim; L.at.conv = put(L.conv, 4 * conv); L.at.a = put(L.a, c.lin_v_heads); L.at.dt = put(L.dt, c.lin_v_heads); L.at.norm = put(L.norm, c.lin_dim); }
    }
    if (head_.card >= 0 && head_mix_.down.card >= 0 && head_mix_.up.card >= 0) card_head_ = put(head_mix_.norm, W);
    card->vectors(card_vecs_); card_vecs_ = {};
}

void Qwen4::linear_on_card(Qwen4State& st, int il, int64_t P, float* res, int n, const Sum& add, float* gates, const Parts& to) {
    OnCard o(*this, n); List& l = o.l; const Layer& L = L_[il]; auto& s = st.lin[lin_index_[il]]; const Places z = places_of(c, lin_on_card_[il]); const int room = st.on_card->id; const uint32_t spare = places_of(c, card_linear_).S;
    const int D = c.dim, d = c.lin_dim, kh = c.lin_k_heads, vh = c.lin_v_heads, conv = (2 * kh + vh) * d; const size_t streams = size_t(n) * D * c.streams * 4;
    const size_t r = l.up(res, streams), y = add.y ? l.up(add.y, size_t(n) * D * 4) : 0, inj = add.y ? l.up(add.inject, size_t(n) * c.streams * 4) : 0; l.then();
    auto fold = [&](int64_t g, uint32_t from, uint32_t into) { l.step(Gpu::FOLD, {from, into, z.k, z.delta, z.decay, uint32_t(g & 1) * kGroup, uint32_t(d), uint32_t(kh)}, room, vh * d); };
    const int64_t g0 = P / kGroup, g1 = (P + n - 1) / kGroup; for (int64_t g = s.base; g < g0; g++) { fold(g, z.S, z.S); l.then(); }
    size_t inject; const Both x = o.mix(L.attn_mix, L.at.attn_mix, r, add.y ? &y : nullptr, add.y ? &inj : nullptr, L.qkvz.nc, &inject);
    const size_t qz = o.product(L.qkvz, x, n), ba = o.product(L.ba, x, n), mixed = l.room(size_t(n) * conv * 4), queries = l.room(size_t(n) * kh * d * 4); const Both last = o.both(n, L.out.nc); l.then();
    l.step(Gpu::CONVOLVE, {w(qz), uint32_t(L.qkvz.nr), L.at.conv, w(mixed), uint32_t(conv), z.conv, uint32_t(P & 31)}, room, (conv + 511) / 512, n); l.then();
    const int kept = std::min(n, 32); l.step(Gpu::KEEP, {w(qz) + uint32_t(n - kept) * uint32_t(L.qkvz.nr), uint32_t(L.qkvz.nr), z.conv, uint32_t((P + n - kept) & 31), uint32_t(conv)}, room, (conv + 63) / 64, kept);
    uint32_t S = z.S;
    for (int t = 0; t < n;) {
        const int64_t g = (P + t) / kGroup; const int m = std::min(kGroup - int((P + t) % kGroup), n - t);
        if (g > g0) { const uint32_t into = g < g1 ? z.S : spare; l.then(); fold(g - 1, S, into); l.then(); S = into; }  // the latest group may be undone: what comes before it is only for this pass
        const size_t q = queries + size_t(t) * kh * d * 4, from = mixed + size_t(t) * conv * 4;
        l.step(Gpu::LENGTHS, {w(from), uint32_t(conv), w(q), z.k, uint32_t((P + t) & 31), uint32_t(kh), uint32_t(d), bits(1.0f / std::sqrt(float(d))), bits(1e-6f)}, room, kh, m); l.then();
        const std::vector<uint32_t> p{S, z.k, z.delta, z.decay, w(q), w(from) + uint32_t(2 * kh * d), uint32_t(conv), w(ba) + uint32_t(t * L.ba.nr), uint32_t(L.ba.nr), L.at.a, L.at.dt, L.at.norm,
            w(qz) + uint32_t(t * L.qkvz.nr + conv), w(last.x + t * last.sx), w(last.sx), w(last.q + t * last.sq), w(last.sq), uint32_t(L.out.nc), uint32_t(d), uint32_t(kh), uint32_t(vh), uint32_t(m), uint32_t((P + t) & 31), bits(c.eps), uint32_t(L.qkvz.nr)};
        l.step(Gpu::DELTA, p, room, vh); l.then(); t += m;
    }
    const size_t out = o.product(L.out, last, n); l.then(); o.second(il, r, out, inject, gates, to); l.run(); s.base = std::max(g0, g1 - 1);
}

// The first half of an attention layer up to queries, keys and values, which go where qwen4.cpp expects them.
void Qwen4::attention_on_card(int il, float* res, int n, const Sum& add, float* inject, const std::vector<std::pair<const QMat*, float*>>& to) {
    OnCard o(*this, n); List& l = o.l; const Layer& L = L_[il]; const size_t streams = size_t(n) * c.dim * c.streams * 4, r = l.up(res, streams), y = add.y ? l.up(add.y, size_t(n) * c.dim * 4) : 0, inj = add.y ? l.up(add.inject, size_t(n) * c.streams * 4) : 0; l.then();
    size_t share; const Both x = o.mix(L.attn_mix, L.at.attn_mix, r, add.y ? &y : nullptr, add.y ? &inj : nullptr, L.q.nc, &share); std::vector<size_t> at; for (auto& t : to) at.push_back(o.product(*t.first, x, n));
    l.then(); for (size_t i = 0; i < to.size(); i++) l.down(at[i], to[i].second, size_t(n) * to[i].first->nr * 4);
    l.down(r, res, streams); l.down(share, inject, size_t(n) * c.streams * 4); l.run();
}
void Qwen4::attended_on_card(int il, float* res, int n, const float* looked, const float* inject, float* gates, const Parts& to) {
    OnCard o(*this, n); List& l = o.l; const Layer& L = L_[il]; const int H = c.heads * c.head_dim; const size_t r = l.up(res, size_t(n) * c.dim * c.streams * 4), from = l.up(looked, size_t(n) * H * 4), inj = l.up(inject, size_t(n) * c.streams * 4);
    const Both x = o.both(n, L.o.nc); l.then(); const Both given{from, size_t(H) * 4, x.q, x.sq}; l.step(Gpu::BYTES, {w(from), uint32_t(H), w(x.q), w(x.sq), uint32_t(H), uint32_t(L.o.nc)}, -1, n, (L.o.nc + 2047) / 2048); l.then();
    const size_t y = o.product(L.o, given, n); l.then(); o.second(il, r, y, inj, gates, to); l.run();
}
void Qwen4::head_on_card(const float* res, int n, float* logits) {
    OnCard o(*this, n); List& l = o.l; const size_t r = l.up(res, size_t(n) * c.dim * c.streams * 4); l.then(); const Both x = o.mix(head_mix_, card_head_, r, nullptr, nullptr, head_.nc, nullptr);
    const size_t at = o.product(head_, x, n); l.then(); l.down(at, logits, size_t(n) * head_.nr * 4); l.run();
}

// Between the card and the form in which qwen4_state.cpp saves a layer. The matrices take in all complete groups first.
void Qwen4::fetch_linear(Qwen4State& st, int il, Qwen4State::Linear& to) {
    auto& s = st.lin[lin_index_[il]]; const Places z = places_of(c, lin_on_card_[il]); const size_t d = c.lin_dim, kh = c.lin_k_heads, vh = c.lin_v_heads, conv = (2 * kh + vh) * d; const int64_t P = st.len(); const int room = st.on_card->id; Gpu& g = *card;
    g.work(size_t(z.size) * 4); g.begin(); for (; s.base < P / kGroup; s.base++) { g.step(Gpu::FOLD, {z.S, z.S, z.k, z.delta, z.decay, uint32_t(s.base & 1) * kGroup, uint32_t(d), uint32_t(kh)}, room, uint32_t(vh * d)); g.then(); }
    g.down_from(room, size_t(z.S) * 4, 0, size_t(z.size) * 4); g.run(); const auto* b = reinterpret_cast<const float*>(g.back()); auto part = [&](uint32_t at) { return b + (at - z.S); };
    to.S.reset(vh * d * d * 4); std::memcpy(to.S.p, b, to.S.n); to.base = s.base; to.k.reset(kh * 32 * d * 4); std::memcpy(to.k.p, part(z.k), to.k.n); to.delta.reset(vh * 32 * d * 4); std::memcpy(to.delta.p, part(z.delta), to.delta.n);
    to.decay.assign(part(z.decay), part(z.decay) + vh * 32); to.conv.reset(3 * conv * 4); for (int i = 0; i < 3; i++) std::memcpy(to.conv.as<float>() + i * conv, part(z.conv) + size_t((P - 3 + i) & 31) * conv, conv * 4);
}
void Qwen4::send_linear(Qwen4State& st, int il, const Qwen4State::Linear& from) {
    auto& s = st.lin[lin_index_[il]]; const Places z = places_of(c, lin_on_card_[il]); const size_t d = c.lin_dim, conv = size_t(2 * c.lin_k_heads + c.lin_v_heads) * d; const int64_t P = st.len(); Gpu& g = *card;
    g.work(size_t(z.size) * 4); auto* b = reinterpret_cast<float*>(g.there()); std::memset(b, 0, size_t(z.size) * 4); auto part = [&](uint32_t at) { return b + (at - z.S); };
    std::memcpy(b, from.S.p, from.S.n); std::memcpy(part(z.k), from.k.p, from.k.n); std::memcpy(part(z.delta), from.delta.p, from.delta.n); std::copy(from.decay.begin(), from.decay.end(), part(z.decay));
    for (int i = 0; i < 3; i++) std::memcpy(part(z.conv) + size_t((P - 3 + i) & 31) * conv, from.conv.as<float>() + i * conv, conv * 4);
    g.begin(); g.up_to(st.on_card->id, 0, size_t(z.S) * 4, size_t(z.size) * 4); g.then(); g.run(); s.base = from.base;
}
std::unique_ptr<CardRoom> Qwen4::card_room() const { return card_linear_ ? std::make_unique<CardRoom>(card, room_bytes(c, card_linear_)) : nullptr; }

}  // namespace mk
