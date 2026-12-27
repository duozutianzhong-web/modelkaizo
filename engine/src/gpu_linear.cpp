#include "gpu_linear.h"

#include <algorithm>

namespace mk {

LinearLayers::LinearLayers(Gpu& g, const LinearShape& s, int most, size_t from) : g_(g), shape_(s), most_(most), at_(places(s, most, from)), float_(g), delta_(g) {
    const DeltaRule& r = s.rule; if (r.channels || r.silu || r.grouped || r.key_dim() != r.dim || r.key_eps != 1e-6f) throw GpuError("a delta net the card does not know");
}
LinearLayers::Places LinearLayers::places(const LinearShape& s, int most, size_t from) {
    const DeltaRule& r = s.rule; const size_t n = size_t(most), D = s.dim, W = D * s.streams, conv = r.width(), val = size_t(r.heads) * r.dim, keys = size_t(r.key_heads) * r.dim; size_t at = align_up(std::max(from, kFirst), 64) / 4;
    auto room = [&](size_t words) { const size_t a = at; at += align_up(words, 16); return uint32_t(a); };
    auto input = [](size_t nc) { return Gpu::input_bytes(Fmt::K5, int(align_up(nc, kSuper))) / 4; };
    Places p; p.res = room(n * W); p.y = room(n * D); p.inject = room(n * s.streams); p.mid = room(n * D); p.cur = room(n * D); p.inject_attn = room(n * s.streams); p.beta = room(n * r.heads); p.decay = room(n * r.heads);
    p.in = room(n * input(D)); const size_t both = at; p.gates = room(n * W); p.xn = room(n * W); p.wide = room(n * input(W)); p.lo = room(n * align_up(s.lowrank + s.streams, kRows)); p.low = room(n * input(s.lowrank));
    const size_t end = at; at = both; p.qkvz = room(n * (conv + val)); p.ba = room(n * align_up(2 * r.heads, kRows)); p.v = room(n * val); p.q = room(n * keys); p.k = room(n * keys);
    p.out = room(n * val); p.last = room(n * input(val)); p.own = room(DeltaSteps::work(r, most) / 4 + 1); p.end = std::max(at, end) * 4; return p;
}

LinearLayers::Mix LinearLayers::put(const MixSource& m) {
    const size_t W = size_t(shape_.dim) * shape_.streams; Mix r{g_.room(W * 4), card(m.down), card(m.up)}; g_.write(r.norm, m.norm, W * 4); return r;
}
int LinearLayers::put(const Source& s) {
    const int d = shape_.rule.dim, H = shape_.rule.heads; Layer l; l.attn = put(s.attn); l.ffn = put(s.ffn); l.qkvz = card(s.qkvz); l.ba = card(s.ba); l.out = card(s.out);
    if (Gpu::floats(s.qkvz.fmt) != Gpu::floats(s.ba.fmt)) throw GpuError("matrices that do not share their inputs");
    l.a = g_.room(size_t(2 * H + d) * 4); l.dt = {l.a.arena, l.a.at + uint32_t(H)}; l.norm = {l.a.arena, l.dt.at + uint32_t(H)}; g_.write(l.a, s.a, size_t(H) * 4); g_.write(l.dt, s.dt, size_t(H) * 4); g_.write(l.norm, s.norm, size_t(d) * 4);
    l.conv.assign(s.conv, s.conv + size_t(shape_.rule.width()) * 4); layers_.push_back(std::move(l)); return layers() - 1;
}

LinearLayers::State LinearLayers::new_state() {
    State s;
    if (!free_.empty() && free_.back().layer_.size() == layers_.size()) {
        s = std::move(free_.back()); free_.pop_back(); for (auto& l : s.layer_) { g_.write(l.history, nullptr, one_state() - size_t(shape_.rule.width()) * 16); l.base = l.next = 0; }
        return s;
    }
    for (auto& l : layers_) {  // the weights of the convolution stand by its history: a step sees one arena
        const Gpu::Block b = g_.room(one_state()), h{b.arena, b.at + uint32_t(shape_.rule.width()) * 4}; g_.write(b, l.conv.data(), l.conv.size() * 4); s.layer_.push_back({b, h, {b.arena, h.at + uint32_t(history_bytes() / 4)}});
    }
    return s;
}
void LinearLayers::drop(State&& s) { if (!s.layer_.empty()) free_.push_back(std::move(s)); s.layer_.clear(); }
void LinearLayers::put(State& s, int layer, int64_t P, const Host& from) {
    auto& l = s.layer_[layer]; const size_t W = shape_.rule.width(); delta_.put(l.delta, shape_.rule, from.delta); l.base = l.next = *from.base;
    for (int i = 0; i < 3; i++) g_.write(row(l, P - 3 + i), from.conv + i * W, W * 4);
}
void LinearLayers::get(const State& s, int layer, int64_t P, const Host& to) {
    const auto& l = s.layer_[layer]; const size_t W = shape_.rule.width(); delta_.get(l.delta, shape_.rule, to.delta); *to.base = l.base;
    for (int i = 0; i < 3; i++) g_.read(row(l, P - 3 + i), to.conv + i * W, W * 4);
}

void LinearLayers::mix(const Mix& m, uint32_t y, uint32_t take, int n, uint32_t to, uint32_t inject, uint32_t ready, int nc) {
    const int D = shape_.dim, S = shape_.streams, W = D * S, rd = m.down.nr; const bool all = !m.down.pad, floats = Gpu::floats(m.down.fmt);
    float_.streams(at_.res, y, take, m.norm, at_.xn, n, S, D, shape_.eps, all && !floats ? at_.wide : kNone); g_.then();
    if (!all && !floats) { float_.quantize(at_.xn, W, m.down.nc, m.down.pad, n, at_.wide, input(m.down, 0, 0, 0).step); g_.then(); }
    product(m.down, input(m.down, at_.xn, W, at_.wide), n, at_.lo, rd); g_.then();
    float_.low(at_.lo, rd, shape_.lowrank, S, n, inject, Gpu::floats(m.up.fmt) ? kNone : at_.low, m.up.nc); g_.then();
    product(m.up, input(m.up, at_.lo, rd, at_.low), n, at_.gates, W); g_.then();
    float_.gate_mean(at_.xn, at_.gates, S, D, n, to, ready, nc);
}
void LinearLayers::add(State& st, int layer, int64_t P, int n, uint32_t y, uint32_t ready, int nc) {
    if (n < 1 || n > most_) throw GpuError("too much at once");
    const Layer& L = layers_[layer]; mix(L.attn, y, at_.inject, n, at_.cur, at_.inject_attn, Gpu::floats(L.qkvz.fmt) ? kNone : at_.in, L.qkvz.nc); g_.then();
    net(st, layer, P, n, at_.cur, at_.in, at_.y); g_.then(); mix(L.ffn, at_.y, at_.inject_attn, n, at_.mid, at_.inject, ready, nc);
}
void LinearLayers::net(State& st, int layer, int64_t P, int n, uint32_t x, uint32_t ready, uint32_t to) {
    if (n < 1 || n > most_) throw GpuError("too much at once");
    const Layer& L = layers_[layer]; auto& s = st.layer_[layer]; const DeltaRule& r = shape_.rule; const int D = shape_.dim, H = r.heads, W = r.width(), val = H * r.dim, wide = W + val, B = L.ba.nr;
    const Input in = input(L.qkvz, x, uint32_t(D), ready); product(L.qkvz, in, n, at_.qkvz, wide); product(L.ba, in, n, at_.ba, B); g_.then();
    float_.convolve(at_.qkvz, wide, r.key_heads, H, r.dim, s.history, s.conv, P, n, at_.q, at_.k, at_.v); float_.paces(at_.ba, B, H, L.a, L.dt, n, at_.beta, at_.decay); g_.then();
    float_.remember(at_.qkvz, wide, W, s.history, P, n);
    delta_.add(s.delta, s.next, r, P, n, at_.k, at_.q, at_.v, val, at_.beta, at_.decay, at_.out, at_.own); g_.then();
    const bool floats = Gpu::floats(L.out.fmt), all = !L.out.pad;  // the gated heads replace the values, which are no longer needed
    float_.gated(at_.out, at_.qkvz + W, wide, L.norm, H, r.dim, n, shape_.eps, floats || !all ? at_.v : kNone, floats || !all ? kNone : at_.last); g_.then();
    if (!all && !floats) { float_.quantize(at_.v, val, L.out.nc, L.out.pad, n, at_.last, input(L.out, 0, 0, 0).step); g_.then(); }
    product(L.out, input(L.out, at_.v, val, at_.last), n, to, D);
}

}  // namespace mk
