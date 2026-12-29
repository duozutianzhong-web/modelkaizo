#include "gpu_layers.h"

#include <algorithm>
#include <cstring>
#include <utility>

namespace mk {

#include "gpu/layers/words.inl"

static uint32_t groups(int64_t n, int each) { return uint32_t((n + each - 1) / each); }

GpuLayers::Places GpuLayers::places(const Shape& s) {
    uint64_t at = align_up(GpuRun::kReport, 16); const auto room = [&](uint64_t each) { const uint64_t a = at; at += align_up(each * kTokens, 16); return uint32_t(a); }; const uint64_t D = s.dim; Places p;
    p.res = room(D); p.side = room(D); for (int i = 0; i < 2; i++) p.angles[i] = room(s.dims[i]); p.scale = room(1); p.own = room(uint64_t(s.layers) * s.own);  // these first: they go there or come back
    p.y = room(D); for (uint32_t& i : p.in) i = room(uint64_t(&i == p.in ? s.pads : align_up(D, kSuper)) * 43 / 32); p.a = room(std::max(s.q + 2 * s.kv, s.inner)); p.b = room(std::max(s.kv, s.inner)); p.c = room(s.kv); p.gate = room(s.q); p.out = room(s.q);
    p.scores = std::max<uint64_t>(uint64_t(2) << 20, s.seen); p.score = uint32_t(at); p.end = std::max(at + p.scores, align_up(GpuRun::kReport, 16) + (2 * D * 4 + s.record) * kTokens / 4 + p.scores + 16); return p;
}
GpuLayers::GpuLayers(Gpu& g, const Shape& s) : g_(g), s_(s), at_(places(s)), run_(g) {
    const auto put = [&](const auto& words) { return g.shader(words, sizeof words); }; do_ = {put(k_norm), put(k_act), put(k_turn), put(k_score), put(k_softmax), put(k_mix)}; g.work(at_.end * 4);
}

void GpuLayers::feed(std::vector<Job> jobs, const Make& make) {
    std::vector<Input> in; std::vector<int> of; std::erase_if(jobs, [](const Job& j) { return !*j.m; });
    for (auto& j : jobs) {
        size_t i = 0; while (i < in.size() && in[i].nc != j.m->nc) i++;
        if (i == in.size()) { if (i == std::size(at_.in)) throw GpuError("matrices with too many paddings"); in.push_back({kNone, kNone, j.m->nc}); }
        if (Gpu::floats(j.m->fmt)) in[i].floats = at_.in[i]; else in[i].record = at_.in[i] + uint32_t(j.m->nc) * n_;
        of.push_back(int(i));
    }
    for (auto& i : in) make(i.floats, i.record, i.nc);
    g_.then();
    for (size_t k = 0; k < jobs.size(); k++) { const Matrix& m = *jobs[k].m; const Input& i = in[of[k]]; g_.product(m.at, size_t(Gpu::floats(m.fmt) ? i.floats : i.record) * 4, Gpu::input_bytes(m.fmt, m.nc), n_, size_t(jobs[k].to) * 4, size_t(m.nr) * 4); }
}
void GpuLayers::fit(Gpu::Block room, bool add, uint32_t x, uint32_t bias, uint32_t weight, uint32_t to, uint32_t record, int nc, float eps, float mul) {
    const struct { uint32_t x, bias, weight, dim, to, record, nc; float eps, by, mul; } p{x, bias == kNone ? kNone : room.at + bias, room.at + weight, uint32_t(s_.dim), to, record, uint32_t(nc), eps, s_.by, mul}; g_.step(do_.norm, {weight != kNone, add}, room.arena, &p, sizeof p, uint32_t(n_));
}
void GpuLayers::norm(Gpu::Block room, uint32_t x, uint32_t weight, float eps, const std::vector<Job>& jobs) { feed(jobs, [&](uint32_t to, uint32_t record, int nc) { fit(room, false, x, kNone, weight, to, record, nc, eps, 1); }); }
void GpuLayers::add(const Layer& L, uint32_t bias, uint32_t weight, float mul) { fit(L.room, true, at_.y, bias, weight, at_.res, kNone, 0, s_.after_eps, mul); }
void GpuLayers::act(int what, uint32_t x, int step_x, uint32_t g, int step_g, int have, const std::vector<Job>& jobs) {
    feed(jobs, [&](uint32_t to, uint32_t record, int nc) { const uint32_t p[] = {x, uint32_t(step_x), g, uint32_t(step_g), uint32_t(have), to, record, uint32_t(nc)}; g_.step(do_.act, {uint32_t(what)}, 0, p, sizeof p, groups(nc, 32 * 64), uint32_t(n_)); });
}
void GpuLayers::turn(const Layer& L, uint32_t x, int step, int heads, uint32_t bias, uint32_t weight, uint32_t to, bool store, bool turned) {
    const auto own = [&](uint32_t at) { return at == kNone ? kNone : L.room.at + at; }; const uint32_t half = uint32_t(s_.dims[L.rope] / 2);
    const struct { uint32_t x, step, heads, len, bias, weight, angles, half, scale, to, P, ring; float eps; } p{x, uint32_t(step), uint32_t(heads), uint32_t(L.len), own(bias), own(weight), at_.angles[L.rope], half, at_.scale, store ? own(to) : to, uint32_t(P_ % L.ring), L.ring, s_.eps};
    g_.step(do_.turn, {store, turned && half ? s_.pairs ? 2u : 1u : 0u}, L.room.arena, &p, sizeof p, uint32_t(heads), uint32_t(n_));
}

void GpuLayers::attend(const Layer& L, const Layer& memory) {
    const int H = L.heads, Q = H * L.len, W = memory.kv_heads * L.len, G = L.kv_heads, share = H / G; const bool own = &L == &memory, joined = bool(L.qkv); const uint32_t P = uint32_t(P_);
    stage([=, this, &L] { norm(L.room, at_.res, L.before, s_.eps, joined ? std::vector<Job>{{&L.qkv, at_.a}, {&L.pass, at_.gate}} : std::vector<Job>{{&L.q, at_.a}, {&L.k, at_.b}, {&L.v, at_.c}, {&L.pass, at_.gate}}); });
    stage([=, this, &L] {
        const int st = joined ? L.qkv.nr : L.q.nr; turn(L, at_.a, st, H, L.q_bias, L.q_norm, at_.out, false, L.rotate); if (!own) return;
        const uint32_t k = joined ? at_.a + Q : at_.b, v = joined ? k + W : L.v ? at_.c : at_.b; const int sk = joined ? st : L.k.nr, sv = joined ? st : L.v ? L.v.nr : L.k.nr;
        turn(L, k, sk, G, L.k_bias, L.k_norm, L.keys, true, L.rotate); turn(L, v, sv, G, L.v_bias, L.v_norm, L.values, true, false);
    });
    const uint32_t most = uint32_t(std::min<int64_t>(P_ + n_, L.window)), step = uint32_t(align_up(most + 1, 16)); const int each = std::max(1, int(std::min<uint64_t>(n_, at_.scores / (uint64_t(H) * step))));
    for (int t = 0; t < n_; t += each) {
        const uint32_t rows = uint32_t(std::min(each, n_ - t) * H), q = at_.out + uint32_t(t * Q), at = P + uint32_t(t);
        stage([=, this, &L, &memory] {
            const uint32_t p[] = {q, memory.room.at + memory.keys, uint32_t(L.len), uint32_t(H), uint32_t(share), at, L.window, L.ring, at_.score, step}; g_.step(do_.score, {}, memory.room.arena, p, sizeof p, groups(most, 64), rows); g_.then();
            const uint32_t s[] = {at_.score, step, uint32_t(H), at, L.window, L.sinks == kNone ? kNone : L.room.at + L.sinks}; g_.step(do_.softmax, {}, L.room.arena, s, sizeof s, rows); g_.then();
            const uint32_t m[] = {at_.score, memory.room.at + memory.values, uint32_t(L.len), uint32_t(H), uint32_t(share), at, L.window, L.ring, q, step}; g_.step(do_.mix, {}, memory.room.arena, m, sizeof m, rows);  // the queries are not needed any more
        });
    }
    stage([=, this, &L] { act(L.pass ? 1 : 0, at_.out, Q, at_.gate, L.pass.nr, Q, {{&L.o, at_.y}}); });
    stage([=, this, &L] { add(L, L.bias, L.after, 1); });
}
void GpuLayers::feed_forward(const Layer& L, int l) {
    const int U = L.up.nr, F = L.gate ? U : U / 2, kind = s_.gelu ? 2 : 3;
    stage([=, this, &L] { norm(L.room, at_.res, L.ffn_before, s_.eps, {{&L.up, at_.b}, {&L.gate, at_.a}}); });
    stage([=, this, &L] { L.gate ? act(kind, at_.a, U, at_.b, U, F, {{&L.down, at_.y}}) : act(kind, at_.b, U, at_.b + uint32_t(F), U, F, {{&L.down, at_.y}}); });
    if (L.aside) { stage([=, this, &L] { fit(L.room, false, at_.y, kNone, L.ffn_after, at_.side, kNone, s_.dim, s_.after_eps, 1); }); return; }
    stage([=, this, &L] { add(L, kNone, L.ffn_after, s_.own ? 1 : L.scale); }); if (!s_.own) return;
    stage([=, this, &L] { act(0, at_.res, s_.dim, 0, 0, s_.dim, {{&L.own_gate, at_.a}}); });
    stage([=, this, &L] { act(2, at_.a, L.own_gate.nr, at_.own + uint32_t(l * s_.own), s_.layers * s_.own, s_.own, {{&L.own, at_.y}}); });
    stage([=, this, &L] { add(L, kNone, L.own_after, L.scale); });
}

void GpuLayers::spans(const Layer& L, int64_t from, int64_t to, const std::function<void(size_t, size_t)>& f) const {
    const int64_t R = L.ring; const size_t one = size_t(L.len) * 2; from = std::max(from, to - R);
    for (int g = 0; g < L.kv_heads; g++) for (int64_t a = from; a < to;) { const int64_t at = a % R, c = std::min(to - a, R - at); f((size_t(g) * R + at) * one, size_t(c) * one); a += c; }
}
void GpuLayers::bring(int l, int64_t from, int64_t to, const Memory& m) {
    const Layer& L = layer[l]; if (L.from != l) return;
    for (const bool v : {false, true}) spans(L, from, to, [&](size_t at, size_t bytes) { g_.write({L.room.arena, L.room.at + (v ? L.values : L.keys) + uint32_t(at / 4)}, m(l, v) + at, bytes); });
}

void GpuLayers::run(int first, int last, const Tokens& t, const Memory& m) {
    P_ = t.P; n_ = t.n; const size_t D = size_t(s_.dim) * 4, n = size_t(n_), own = size_t(s_.layers) * s_.own * 4; const Layer& end_of = layer[last - 1];
    const auto send = [&](uint32_t to, const float* from, size_t bytes) { if (bytes) { std::memcpy(g_.there() + size_t(to) * 4, from, bytes); g_.up(size_t(to) * 4, bytes); } };
    run_.clear(); run_.add({[&](uint32_t) { send(at_.res, t.x, n * D); for (int i = 0; i < 2; i++) if (t.angles[i]) send(at_.angles[i], t.angles[i], n * s_.dims[i] * 4); send(at_.scale, t.scale, n * 4); send(at_.own, t.own, n * own); g_.then(); }, {}});
    for (int l = first; l < last; l++) { const Layer& L = layer[l]; attend(L, layer[L.from]); if (L.feeds) feed_forward(L, l); }
    if (t.logits) {
        const uint32_t from = at_.res + uint32_t((n_ - t.logits) * s_.dim); const int k = t.logits;
        stage([=, this] { const int all = std::exchange(n_, k); norm(end.norm, from, 0, s_.eps, {{&end.head, at_.score}}); n_ = all; });
    }
    size_t back = align_up(GpuRun::kReport, 16) * 4; const auto place = [&](size_t bytes) { const size_t a = back; back += bytes; return a; };
    const size_t out = size_t(t.logits) * end.head.nr * 4, x = place(n * D), logits = place(out), side = end_of.aside ? place(n * D) : 0, memory = back;
    run_.add({[&](uint32_t) {
        g_.down(size_t(at_.res) * 4, n * D, x); if (out) g_.down(size_t(at_.score) * 4, out, logits);
        if (end_of.aside) g_.down(size_t(at_.side) * 4, n * D, side);
        size_t to = memory; for (int l = first; l < last; l++) if (const Layer& L = layer[l]; L.from == l) for (const bool v : {false, true}) spans(L, P_, P_ + n_, [&](size_t at, size_t bytes) { g_.down_from({L.room.arena, L.room.at + (v ? L.values : L.keys) + uint32_t(at / 4)}, to, bytes); to += bytes; });
        g_.then();
    }, {}});
    if (n_ > before_) run_.share.most = std::max(1.0, run_.share.most * before_ / n_);  // what was measured with one token says little about many
    before_ = n_; run_.run();
    std::memcpy(t.x, g_.back() + x, n * D); if (out) std::memcpy(t.to, g_.back() + logits, out);
    if (end_of.aside) std::memcpy(t.aside, g_.back() + side, n * D);
    size_t from = memory; for (int l = first; l < last; l++) if (const Layer& L = layer[l]; L.from == l) for (const bool v : {false, true}) spans(L, P_, P_ + n_, [&](size_t at, size_t bytes) { std::memcpy(m(l, v) + at, g_.back() + from, bytes); from += bytes; });
}

}  // namespace mk
