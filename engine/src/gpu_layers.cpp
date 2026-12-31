#include "gpu_layers.h"

#include <algorithm>
#include <cstring>
#include <utility>

namespace mk {

#include "gpu/layers/words.inl"

static uint32_t groups(int64_t n, int each) { return uint32_t((n + each - 1) / each); }

GpuLayers::Places GpuLayers::places(const Shape& s) {
    uint64_t at = align_up(GpuRun::kReport + (s.experts ? uint64_t(s.layers) * CardExperts::kEach : 0), 16); const auto room = [&](uint64_t each) { const uint64_t a = at; at += align_up(each * kTokens, 16); return uint32_t(a); }; const uint64_t D = s.dim; Places p;
    p.res = room(D); p.side = room(D); for (int i = 0; i < 2; i++) p.angles[i] = room(s.dims[i]); p.scale = room(1); p.own = room(uint64_t(s.layers) * s.own);  // these first: they go there or come back
    p.y = room(D); for (uint32_t& i : p.in) i = room(uint64_t(&i == p.in ? s.pads : align_up(D, kSuper)) * 43 / 32); p.a = room(std::max(s.q + 2 * s.kv, s.inner)); p.b = room(std::max(s.kv, s.inner)); p.c = room(s.kv); p.gate = room(s.q); p.out = room(s.q);
    if (s.experts) {
        const uint64_t F = align_up(s.ff, kRows);
        p.picks = room(16); p.route = room(align_up(s.experts, kRows)); p.record = room(align_up(D, kSuper) * 43 / 32); p.up = room(8 * F); p.down = room(8 * F); p.ready = room(8 * align_up(s.ff, kSuper) * 43 / 32); p.outs = room(8 * align_up(D, kRows));
    }
    p.scores = std::max<uint64_t>(uint64_t(2) << 20, s.seen); p.score = uint32_t(at); p.end = std::max(at + p.scores, align_up(GpuRun::kReport, 16) + (2 * D * 4 + s.record + 64) * kTokens / 4 + p.scores + 16); return p;
}
GpuLayers::GpuLayers(Gpu& g, const Shape& s) : g_(g), s_(s), at_(places(s)), run_(g) {
    const auto put = [&](const auto& words) { return g.shader(words, sizeof words); }; do_ = {put(k_norm), put(k_act), put(k_turn), put(k_score), put(k_softmax), put(k_mix), put(k_choose), put(k_gather)}; g.work(at_.end * 4);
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
void GpuLayers::add(const Layer& L, uint32_t bias, uint32_t weight, float mul, uint32_t x) { settle(); owed_ = Owed{L.room, x, bias, weight, mul}; }
void GpuLayers::settle() { if (const auto o = std::exchange(owed_, std::nullopt)) stage([=, this] { fit(o->room, true, o->x, o->bias, o->weight, at_.res, kNone, 0, s_.after_eps, o->mul); }); }
void GpuLayers::start(const Layer& L, uint32_t weight, std::vector<Job> jobs) {
    std::erase_if(jobs, [](const Job& j) { return !*j.m; }); const bool one = std::all_of(jobs.begin(), jobs.end(), [&](const Job& j) { return j.m->nc == jobs[0].m->nc; });
    if (!one || jobs.empty() || (owed_ && owed_->room.arena != L.room.arena)) settle();
    if (const auto o = std::exchange(owed_, std::nullopt)) stage([=, this, &L] { feed(jobs, [&](uint32_t to, uint32_t record, int nc) {
        const struct { uint32_t x, bias, weight, dim, to, record, nc; float eps, by, mul; uint32_t next_to, next_weight; float next_eps; } p{o->x, o->bias == kNone ? kNone : o->room.at + o->bias, o->room.at + o->weight, uint32_t(s_.dim), at_.res, record, uint32_t(nc), s_.after_eps, s_.by, o->mul, to, L.room.at + weight, s_.eps};
        g_.step(do_.norm, {o->weight != kNone, 1, weight == kNone ? 1u : 2u}, L.room.arena, &p, sizeof p, uint32_t(n_));
    }); });
    else stage([=, this, &L] { norm(L.room, at_.res, weight, s_.eps, jobs); });
}
void GpuLayers::act(int what, uint32_t x, int step_x, uint32_t g, int step_g, int have, const std::vector<Job>& jobs) {
    feed(jobs, [&](uint32_t to, uint32_t record, int nc) { const uint32_t p[] = {x, uint32_t(step_x), g, uint32_t(step_g), uint32_t(have), to, record, uint32_t(nc), 0, kNone, kNone}; g_.step(do_.act, {uint32_t(what)}, 0, p, sizeof p, groups(nc, 32 * 64), uint32_t(n_)); });
}
void GpuLayers::turn(const Layer& L, uint32_t x, int step, int heads, uint32_t bias, uint32_t weight, uint32_t to, bool store, bool turned) {
    const auto own = [&](uint32_t at) { return at == kNone ? kNone : L.room.at + at; }; const uint32_t half = uint32_t(s_.dims[L.rope] / 2);
    const struct { uint32_t x, step, heads, len, bias, weight, angles, half, scale, to, P, ring; float eps; } p{x, uint32_t(step), uint32_t(heads), uint32_t(L.len), own(bias), own(weight), at_.angles[L.rope], half, at_.scale, store ? own(to) : to, uint32_t(P_ % L.ring), L.ring, s_.eps};
    g_.step(do_.turn, {store, turned && half ? s_.pairs ? 2u : 1u : 0u}, L.room.arena, &p, sizeof p, uint32_t(heads), uint32_t(n_));
}

void GpuLayers::attend(const Layer& L, const Layer& memory) {
    const int H = L.heads, Q = H * L.len, W = memory.kv_heads * L.len, G = L.kv_heads, share = H / G; const bool own = &L == &memory, joined = bool(L.qkv); const uint32_t P = uint32_t(P_);
    start(L, L.before, joined ? std::vector<Job>{{&L.qkv, at_.a}, {&L.pass, at_.gate}} : std::vector<Job>{{&L.q, at_.a}, {&L.k, at_.b}, {&L.v, at_.c}, {&L.pass, at_.gate}});
    stage([=, this, &L] {
        const int st = joined ? L.qkv.nr : L.q.nr; turn(L, at_.a, st, H, L.q_bias, L.q_norm, at_.out, false, L.rotate); if (!own) return;
        const uint32_t k = joined ? at_.a + Q : at_.b, v = joined ? k + W : L.v ? at_.c : at_.b; const int sk = joined ? st : L.k.nr, sv = joined ? st : L.v ? L.v.nr : L.k.nr;
        turn(L, k, sk, G, L.k_bias, L.k_norm, L.keys, true, L.rotate); turn(L, v, sv, G, L.v_bias, L.v_norm, L.values, true, false);
    });
    const uint32_t most = uint32_t(std::min<int64_t>(P_ + n_, L.window)), step = uint32_t(align_up(most + 1, 16)); const int each = std::max(1, int(std::min<uint64_t>(n_, at_.scores / (uint64_t(H) * step))));
    int heads = std::min(share, kReaders); while (share % heads) heads--; int tokens = 1; while (tokens < each && 2 * tokens * heads <= kReaders) tokens *= 2;  // that share one reading of the memory
    const bool ready = !L.pass && L.o.nc == Q && L.len % 32 == 0 && !Gpu::floats(L.o.fmt); const uint32_t record = at_.in[0], one = uint32_t(Gpu::input_bytes(L.o.fmt, L.o.nc) / 4);  // the last step can make the input of the next product, too
    for (int t = 0; t < n_; t += each) {
        const uint32_t k = uint32_t(std::min(each, n_ - t)), rows = k * uint32_t(H), many = groups(k, tokens) * uint32_t(H / heads), q = at_.out + uint32_t(t * Q), at = P + uint32_t(t), seen = uint32_t(std::min<int64_t>(P_ + t + k, int64_t(most) + tokens - 1));
        stage([=, this, &L, &memory] {
            const uint32_t p[] = {q, memory.room.at + memory.keys, uint32_t(L.len), uint32_t(H), uint32_t(share), at, L.window, L.ring, at_.score, step, k}; g_.step(do_.score, {uint32_t(heads), uint32_t(tokens)}, memory.room.arena, p, sizeof p, groups(seen, 64), many); g_.then();
            const uint32_t s[] = {at_.score, step, uint32_t(H), at, L.window, L.sinks == kNone ? kNone : L.room.at + L.sinks}; g_.step(do_.softmax, {}, L.room.arena, s, sizeof s, rows); g_.then();
            const uint32_t m[] = {at_.score, memory.room.at + memory.values, uint32_t(L.len), uint32_t(H), uint32_t(share), at, L.window, L.ring, q, step, k, record + uint32_t(t) * one}; g_.step(do_.mix, {uint32_t(heads), uint32_t(tokens), ready}, memory.room.arena, m, sizeof m, many);  // the queries are not needed any more
        });
    }
    if (ready) stage([=, this, &L] { g_.product(L.o.at, size_t(record) * 4, size_t(one) * 4, n_, size_t(at_.y) * 4, size_t(L.o.nr) * 4); });
    else stage([=, this, &L] { act(L.pass ? 1 : 0, at_.out, Q, at_.gate, L.pass.nr, Q, {{&L.o, at_.y}}); });
    add(L, L.bias, L.after, 1, at_.y);
}
void GpuLayers::feed_forward(const Layer& L, int l, bool experts) {
    const int U = L.up.nr, F = L.gate ? U : U / 2, kind = s_.gelu ? 2 : 3;
    start(L, L.ffn_before, {{&L.up, at_.b}, {&L.gate, at_.a}});
    stage([=, this, &L] { L.gate ? act(kind, at_.a, U, at_.b, U, F, {{&L.down, at_.y}}) : act(kind, at_.b, U, at_.b + uint32_t(F), U, F, {{&L.down, at_.y}}); });
    if (L.aside) { if (!experts) stage([=, this, &L] { fit(L.room, false, at_.y, kNone, L.ffn_after, at_.side, kNone, s_.dim, s_.after_eps, 1); }); return; }
    finish(L, l);
}
void GpuLayers::finish(const Layer& L, int l) {
    add(L, kNone, L.aside ? L.sum_after : L.ffn_after, s_.own ? 1 : L.scale, L.aside && L.experts ? at_.side : at_.y); if (!s_.own) return;
    start(L, kNone, {{&L.own_gate, at_.a}});
    stage([=, this, &L] { act(2, at_.a, L.own_gate.nr, at_.own + uint32_t(l * s_.own), s_.layers * s_.own, s_.own, {{&L.own, at_.y}}); });
    add(L, kNone, L.own_after, L.scale, at_.y);
}

void GpuLayers::take_experts(WeightStore& ws, uint64_t bytes, ThreadPool* pool, uint64_t ground, uint64_t besides) {
    auto s = std::make_unique<CardExperts>(g_, ws, int(layer.size()), bytes, pool, ground, besides); auto p = std::make_unique<ExpertProducts>(g_); pack_ = &ws.dir;
    for (int l = 0; l < int(layer.size()); l++) if (layer[l].experts) { std::vector<ExpertProducts::Shelf> at; for (auto& x : s->shelves(l)) at.push_back({x.at, x.first, x.end}); p->lie(l, std::move(at), pack_->expert_size(l)); }
    products_ = std::move(p); store = std::move(s); many = std::make_unique<LongExperts>(*store, ws, int(layer.size()));
}
void GpuLayers::choose(const Layer& L, bool on) {
    settle(); stage([=, this, &L] { if (on && L.aside) fit(L.room, false, at_.y, kNone, L.ffn_after, at_.side, kNone, s_.dim, s_.after_eps, 1);
        if (on) enter(L);
        norm(L.room, at_.res, L.route_norm, s_.eps, {{&L.router, at_.route}}); });
    stage([=, this, &L] { const auto own = [&](uint32_t at) { return at == kNone ? kNone : L.room.at + at; }; const struct { uint32_t x, step, picks, factor, tilt; float scale; } p{at_.route, uint32_t(L.router.nr), at_.picks, own(L.factor), own(L.tilt), s_.share}; g_.step(do_.choose, {uint32_t(s_.experts), uint32_t(s_.top), s_.shares}, L.room.arena, &p, sizeof p, uint32_t(n_)); });
}
void GpuLayers::enter(const Layer& L) { fit(L.room, false, at_.res, kNone, L.expert_norm, kNone, at_.record, pack_->experts[size_t(&L - layer.data())].part[1].nc, s_.eps, 1); }
void GpuLayers::moe(const Layer& L, int l) {
    choose(L, true);
    run_.add({[=, this](uint32_t stage) { store->look(l, stage, at_.picks, n_); g_.then(); }, [=, this](const GpuRun::Report& r) { store->supply(l, r); }});
    compute(L, l);
}
void GpuLayers::compute(const Layer& L, int l) {
    const PackExperts& e = pack_->experts[l]; const PackMat &up = e.part[1], &down = e.part[2]; const ExpertProducts::Which w{at_.picks, CardExperts::kTable, l, e}; const uint32_t F = uint32_t(up.nr);
    stage([=, this, &L] {
        store->head(); products_->gate_up(w, n_, at_.record, uint32_t(Gpu::input_bytes(up.fmt, up.nc) / 4), at_.up, at_.down); g_.then();
        const auto own = [&](uint32_t at) { return at == kNone ? kNone : L.room.at + at; }; const uint32_t p[] = {at_.up, F, at_.down, F, uint32_t(s_.ff), kNone, at_.ready, uint32_t(down.nc), at_.picks, own(L.gate_bias), own(L.up_bias)};
        g_.step(do_.act, {s_.shifted ? 4u : s_.gelu ? 2u : 3u}, L.room.arena, p, sizeof p, groups(down.nc, 32 * 64), uint32_t(n_ * 8)); g_.then();
        products_->down(w, n_, at_.ready, uint32_t(Gpu::input_bytes(down.fmt, down.nc) / 4), at_.outs);
    });
    stage([=, this, &L] { const uint32_t p[] = {at_.picks, at_.outs, uint32_t(down.nr), uint32_t(s_.dim), at_.y, L.down_bias == kNone ? kNone : L.room.at + L.down_bias}; g_.step(do_.gather, {uint32_t(s_.top)}, L.room.arena, p, sizeof p, uint32_t(n_)); });
    if (L.aside) stage([=, this, &L] { const struct { uint32_t x, bias, weight, dim, to, record, nc; float eps, by, mul; } p{at_.y, kNone, L.room.at + L.expert_after, uint32_t(s_.dim), at_.side, kNone, 0, s_.after_eps, 1, 1}; g_.step(do_.norm, {L.expert_after != kNone, 1}, L.room.arena, &p, sizeof p, uint32_t(n_)); });
    finish(L, l);
}

void GpuLayers::spans(const Layer& L, int64_t from, int64_t to, const std::function<void(size_t, size_t, size_t)>& f) const {  // f: where a piece lies here, where in RAM, its bytes
    const int64_t R = L.ring, M = L.home; const size_t one = size_t(L.len) * 2; from = std::max(from, to - std::min(R, M));
    for (int g = 0; g < L.kv_heads; g++) for (int64_t a = from; a < to;) { const int64_t at = a % R, there = a % M, c = std::min({to - a, R - at, M - there}); f((size_t(g) * R + at) * one, (size_t(g) * M + there) * one, size_t(c) * one); a += c; }
}
void GpuLayers::reach(Gpu::Block ground, int64_t tokens) {
    std::vector<std::pair<uint64_t, uint64_t>> used;
    for (int l = 0; l < int(layer.size()); l++) if (const Layer& L = layer[l]; L.room.arena >= 0) {
        const uint64_t at = uint64_t(L.room.at - ground.at) * 4, one = size_t(L.len) * 2; uint64_t end = 0;
        if (L.from == l) for (const uint32_t part : {L.keys, L.values}) for (int g = 0; g < L.kv_heads; g++) { const uint64_t from = at + uint64_t(part) * 4 + g * L.ring * one; used.push_back({from, from + std::min<uint64_t>(tokens, L.ring) * one}); end = from + L.ring * one; }
        used.push_back({std::max(at, end), at + L.bytes});
    }
    store->need(used);
}
void GpuLayers::bring(int l, int64_t from, int64_t to, const Memory& m) {
    const Layer& L = layer[l]; if (L.from != l) return;
    for (const bool v : {false, true}) spans(L, from, to, [&](size_t at, size_t home, size_t bytes) { g_.write({L.room.arena, L.room.at + (v ? L.values : L.keys) + uint32_t(at / 4)}, m(l, v) + home, bytes); });
}

void GpuLayers::guess(int first, const float* x, int64_t P, const float* const* angles, float* normed, float* next) {
    P_ = P - 1; n_ = 1; const float one = 1; const int have = ends.in.nc - ends.in.pad; const size_t a = align_up(GpuRun::kReport, 16) * 4, b = a + size_t(s_.dim) * 4;
    run_.clear(); run_.add({[&](uint32_t) {
        const auto send = [&](uint32_t to, const float* from, int n) { std::memcpy(g_.there() + size_t(to) * 4, from, size_t(n) * 4); g_.up(size_t(to) * 4, size_t(n) * 4); };
        send(at_.side, x, have); for (int i = 0; i < 2; i++) if (s_.dims[i]) send(at_.angles[i], angles[i], s_.dims[i]); send(at_.scale, &one, 1); g_.then();
    }, {}});
    stage([=, this] { act(0, at_.side, have, 0, 0, have, {{&ends.in, at_.res}}); });
    for (int l = first; l < int(layer.size()); l++) { attend(layer[l], layer[layer[l].from]); feed_forward(layer[l], l, false); }
    settle(); stage([=, this] { feed({{&ends.next, at_.y}}, [&](uint32_t to, uint32_t record, int nc) { fit(ends.norm, false, at_.res, kNone, 0, at_.a, kNone, s_.dim, s_.eps, 1); fit(ends.norm, false, at_.res, kNone, 0, to, record, nc, s_.eps, 1); }); });
    run_.add({[&](uint32_t) { g_.down(size_t(at_.a) * 4, size_t(s_.dim) * 4, a); g_.down(size_t(at_.y) * 4, size_t(ends.next.nr) * 4, b); g_.then(); }, {}});
    run_.run(); std::memcpy(normed, g_.back() + a, size_t(s_.dim) * 4); std::memcpy(next, g_.back() + b, size_t(ends.next.nr) * 4);
}

void GpuLayers::run(int first, int last, const Tokens& t, const Memory& m) {
    P_ = t.P; n_ = t.n; const size_t D = size_t(s_.dim) * 4, n = size_t(n_), own = size_t(s_.layers) * s_.own * 4;
    const auto send = [&](uint32_t to, const float* from, size_t bytes) { if (bytes) { std::memcpy(g_.there() + size_t(to) * 4, from, bytes); g_.up(size_t(to) * 4, bytes); } };
    run_.clear(); run_.add({[&](uint32_t) { send(at_.res, t.x, n * D); for (int i = 0; i < 2; i++) if (t.angles[i]) send(at_.angles[i], t.angles[i], n * s_.dims[i] * 4); send(at_.scale, t.scale, n * 4); send(at_.own, t.own, n * own); g_.then(); }, {}});
    for (int l = first; l < last; l++) { const Layer& L = layer[l]; attend(L, layer[L.from]); const bool experts = L.experts && t.experts; if (L.feeds) feed_forward(L, l, experts); if (experts) moe(L, l); else if (t.picks) choose(L, false); }
    settle();
    if (t.logits) {
        const uint32_t from = at_.res + uint32_t((n_ - t.logits) * s_.dim); const int k = t.logits;
        stage([=, this] { const int all = std::exchange(n_, k); norm(end.norm, from, 0, s_.eps, {{&end.head, at_.score}}); n_ = all; });
    }
    size_t back = align_up(GpuRun::kReport, 16) * 4; const auto place = [&](size_t bytes) { const size_t a = back; back += bytes; return a; };
    const size_t out = size_t(t.logits) * end.head.nr * 4, x = place(n * D), logits = place(out), side = t.aside ? place(n * D) : 0, picks = t.picks ? place(n * 64) : 0, memory = back;
    run_.add({[&](uint32_t) {
        g_.down(size_t(at_.res) * 4, n * D, x); if (out) g_.down(size_t(at_.score) * 4, out, logits);
        if (t.aside) g_.down(size_t(at_.side) * 4, n * D, side);
        if (t.picks) g_.down(size_t(at_.picks) * 4, n * 64, picks);
        size_t to = memory; for (int l = first; l < last; l++) if (const Layer& L = layer[l]; L.from == l) for (const bool v : {false, true}) spans(L, P_, P_ + n_, [&](size_t at, size_t, size_t bytes) { g_.down_from({L.room.arena, L.room.at + (v ? L.values : L.keys) + uint32_t(at / 4)}, to, bytes); to += bytes; });
        g_.then();
    }, {}});
    if (n_ > before_) run_.share.most = std::max(1.0, run_.share.most * before_ / n_);  // what was measured with one token says little about many
    before_ = n_; struct Over { CardExperts* s; ~Over() { if (s) s->done(); } } over{t.experts ? store.get() : nullptr}; run_.run(); if (over.s) store->used();
    std::memcpy(t.x, g_.back() + x, n * D); if (out) std::memcpy(t.to, g_.back() + logits, out);
    if (t.aside) std::memcpy(t.aside, g_.back() + side, n * D);
    if (t.picks) std::memcpy(t.picks, g_.back() + picks, n * 64);
    size_t from = memory; for (int l = first; l < last; l++) if (const Layer& L = layer[l]; L.from == l) for (const bool v : {false, true}) spans(L, P_, P_ + n_, [&](size_t, size_t home, size_t bytes) { std::memcpy(m(l, v) + home, g_.back() + from, bytes); from += bytes; });
}
void GpuLayers::experts(int l, const Tokens& t) {
    n_ = t.n; const Layer& L = layer[l]; const size_t n = size_t(n_), D = n * s_.dim * 4, x = align_up(GpuRun::kReport, 16) * 4; run_.clear();
    run_.add({[&](uint32_t) {
        const auto send = [&](uint32_t to, const void* from, size_t bytes) { if (from && bytes) { std::memcpy(g_.there() + size_t(to) * 4, from, bytes); g_.up(size_t(to) * 4, bytes); } };
        send(at_.res, t.x, D); send(at_.side, t.aside, D); send(at_.own, t.own, n * s_.layers * s_.own * 4); send(at_.picks, t.picks, n * 64); g_.then(); enter(L); g_.then();
    }, {}});
    compute(L, l); settle(); stage([=, this] { g_.down(size_t(at_.res) * 4, D, x); });
    if (n_ > before_) run_.share.most = std::max(1.0, run_.share.most * before_ / n_);
    before_ = n_; run_.run(); std::memcpy(t.x, g_.back() + x, D);
}

}  // namespace mk
