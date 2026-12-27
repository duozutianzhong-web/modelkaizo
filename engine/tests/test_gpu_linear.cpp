// Whole linear-attention layers on the graphics card against the scalar kernels put together as in Qwen4::mix() and Qwen4::linear(), bit for bit.
// test_gpu_linear [MODEL.mkp]: with a small model also its own layers. Without a driver there is nothing to test (77).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>

#include "gpu_linear.h"
#include "kernels.h"
#include "model.h"
using namespace mk;
using Floats = std::vector<float>;

static int bad = 0;
static std::mt19937 rng(7);
static const Kernels& K = *kernels_by_name("scalar");
static float normal() { static std::normal_distribution<float> d(0, 1); return d(rng); }
static void say(const char* what, bool ok) { std::printf("%-86s %s\n", what, ok ? "ok" : "NO"); bad += !ok; }

// What reaches the driver, counted at the functions that the Gpu has fetched from it.
struct Count { int submits = 0, steps = 0, barriers = 0; size_t bytes = 0; };
static Count count; static vk::Functions real;
template <auto M> struct Open { friend vk::Functions& functions(Gpu& g) { return g.*M; } };
vk::Functions& functions(Gpu& g);
template struct Open<&Gpu::f_>;
static void listen(Gpu& g) {
    auto& f = functions(g); real = f;
    f.QueueSubmit = [](vk::Queue q, uint32_t n, const vk::Submit* s, vk::Handle h) MK_VK { count.submits++; return real.QueueSubmit(q, n, s, h); };
    f.CmdDispatch = [](vk::Commands c, uint32_t x, uint32_t y, uint32_t z) MK_VK { count.steps++; real.CmdDispatch(c, x, y, z); };
    f.CmdCopyBuffer = [](vk::Commands c, vk::Handle a, vk::Handle b, uint32_t n, const vk::Copy* p) MK_VK { for (uint32_t i = 0; i < n; i++) count.bytes += p[i].size; real.CmdCopyBuffer(c, a, b, n, p); };
    f.CmdPipelineBarrier = [](vk::Commands c, vk::Flags a, vk::Flags b, vk::Flags d, uint32_t n, const vk::Barrier* p, uint32_t m, const void* q, uint32_t k, const void* r) MK_VK { count.barriers += b != 0x4000; real.CmdPipelineBarrier(c, a, b, d, n, p, m, q, k, r); };
}

struct Matrix {
    std::vector<uint8_t> w; QMat m;
    Matrix(Fmt f, int nr, int nc, float size) {
        m.fmt = f; m.nr = (int)align_up(nr, kRows); m.nc = f == Fmt::BF ? nc : (int)align_up(nc, kSuper); m.pad = m.nc - nc; const auto L = group_layout(f, m.nc); w.resize(qmat_bytes(f, m.nr, m.nc) + 64);
        auto half = [&](uint8_t* p, float x) { const uint16_t h = float_to_half(x); std::memcpy(p, &h, 2); };
        for (int g = 0; g < m.groups(); g++) {
            uint8_t* p = w.data() + L.stride * g; const size_t supers = size_t(m.nc) / kSuper * kRows;
            if (f == Fmt::BF) { for (int i = 0; i < m.nc * kRows; i++) { const float x = size * normal(); std::memcpy(p + i * 2, reinterpret_cast<const uint8_t*>(&x) + 2, 2); } continue; }
            for (size_t i = 0; i < L.stride; i++) p[i] = uint8_t(rng());
            if (f == Fmt::B8) { for (size_t i = 0; i < size_t(m.nc) / 32 * kRows; i++) half(p + L.scales + i * 2, size / 74 * (0.5f + float(rng() % 100) / 100)); continue; }
            if (f == Fmt::K5) std::memcpy(p + L.mins, p + L.scales, size_t(m.nc) / 32 * kRows);
            for (size_t i = 0; i < supers; i++) { const float d = size / (f == Fmt::K5 ? 1200 : 1300) * (0.5f + float(rng() % 100) / 100); half(p + L.d + i * 2, d); if (f == Fmt::K5) half(p + L.dmin + i * 2, d * 15.5f); }
        }
        m.data = w.data();
    }
};
static Floats some(size_t n, float mean, float spread) { Floats x(n); for (float& v : x) v = mean + spread * normal(); return x; }

// Exponentials of the C library: their last bit is its own, and another on each system. So the processor's side can take on the card's numbers.
struct Loose { Floats beta, decay, attn, ffn; };
static float off = 0;
static float rather(float mine, const Floats* card, size_t at) { if (!card) return mine; off = std::max(off, std::fabs((*card)[at] / mine - 1)); return (*card)[at]; }
// The processor's side.
struct Cpu {
    const LinearShape& s; const LinearLayers::Source& L; const DeltaRule& r = s.rule; const int d = r.dim, kh = r.key_heads, vh = r.heads, W = r.width(), D = s.dim, S = s.streams;
    static constexpr size_t two = size_t(2) * kGroup; Floats state, k, delta, decay, conv; int64_t base = 0;
    Cpu(const LinearShape& s, const LinearLayers::Source& L) : s(s), L(L), state(size_t(vh) * d * d), k(kh * two * d), delta(vh * two * d), decay(vh * two, 1), conv(size_t(3) * W) {}
    LinearLayers::Host host() { return {{state.data(), k.data(), delta.data(), decay.data()}, conv.data(), &base}; }

    static Floats times(const QMat& m, const Floats& x, size_t step, int n) {
        const size_t one = align_up(qinput_bytes(m.nc), 64); std::vector<uint8_t> room(one * n + 64); std::vector<QInput> q(n); Floats f(size_t(n) * m.nc), y(size_t(n) * m.nr);
        for (int i = 0; i < n; i++) {
            auto* v = reinterpret_cast<int8_t*>(align_up(reinterpret_cast<uintptr_t>(room.data()), 64) + one * i); auto* vp = v + align_up(m.nc, 64); auto* sc = reinterpret_cast<float*>(vp + align_up(m.nc, 64)); auto* su = reinterpret_cast<int32_t*>(sc + align_up(m.nc / 32 * 4, 64) / 4);
            float* p = &f[size_t(i) * m.nc]; std::memcpy(p, &x[i * step], size_t(m.nc - m.pad) * 4); K.quantize(p, m.nc & ~31, v, vp, sc, su); q[i] = {p, v, vp, sc, su};
        }
        K.matmul(m, q.data(), n, y.data(), m.nr, 0, m.groups()); return y;
    }
    void mix(const LinearLayers::MixSource& m, Floats& res, const Floats* y, const Floats* take, int n, Floats& cur, Floats& inject, Floats& gates, const Floats* card) const {
        const int rd = m.down.nr, w = D * S; const float by = 1.0f / S; Floats xn(size_t(n) * w); cur.resize(size_t(n) * D); inject.resize(size_t(n) * S);
        for (int a = 0; a < n * S; a++) { float* p = &res[size_t(a) * D]; if (y) K.add_scaled(p, &(*y)[size_t(a / S) * D], (*take)[a], D); K.rms_norm(p, m.norm + a % S * D, D, s.eps, &xn[size_t(a) * D]); }
        Floats lo = times(m.down, xn, w, n);
        for (int t = 0; t < n; t++) { float* p = &lo[size_t(t) * rd]; for (int i = 0; i < s.lowrank; i++) p[i] *= by; K.silu(p, s.lowrank); for (int i = 0; i < S; i++) inject[t * S + i] = rather(2 * sigmoid(p[s.lowrank + i] * by), card, size_t(t) * S + i); }
        gates = times(m.up, lo, rd, n); for (int t = 0; t < n; t++) K.gate_mean(&xn[size_t(t) * w], &gates[size_t(t) * w], S, D, &cur[size_t(t) * D]);
    }
    void fold(int h, int64_t len) {
        float* m = &state[size_t(h) * d * d];
        for (int64_t g = base; g < len / kGroup; g++) { const size_t o = size_t(g & 1) * kGroup, at = h * two + o; K.gdn_fold(m, m, d, d, &k[(h % kh * two + o) * d], &delta[at * d], &decay[at]); }
    }
    Floats linear(int64_t P, const Floats& x, int n, const Loose* card) {
        const int val = vh * d, wide = W + val, had = int(P % kGroup), all = had + n; const Floats qz = times(L.qkvz, x, D, n), ba = times(L.ba, x, D, n); const size_t B = L.ba.nr;
        Floats m(size_t(n) * W), kb(size_t(all) * kh * d), qb(size_t(n) * kh * d), last(size_t(n) * val), past(conv); past.resize(size_t(3 + n) * W); for (int t = 0; t < n; t++) std::memcpy(&past[size_t(3 + t) * W], &qz[size_t(t) * wide], size_t(W) * 4);
        for (int t = 0; t < n; t++) { const float *h[4], *w[4]; for (int i = 0; i < 4; i++) { h[i] = &past[size_t(t + i) * W]; w[i] = L.conv + size_t(i) * W; } K.conv4_silu(h, w, W, &m[size_t(t) * W]); }
        const float qs = 1.0f / std::sqrt((float)d); const int64_t g0 = P / kGroup, g1 = (P + n - 1) / kGroup;
        for (int h = 0; h < kh; h++) {
            std::memcpy(&kb[size_t(h) * all * d], &k[(h * two + (g0 & 1) * kGroup) * d], size_t(had) * d * 4);
            for (int t = 0; t < n; t++) { const float* p = &m[size_t(t) * W + h * d]; K.l2_norm(p, d, 1e-6f, qs, &qb[(size_t(h) * n + t) * d]); K.l2_norm(p + kh * d, d, 1e-6f, 1.0f, &kb[(size_t(h) * all + had + t) * d]); }
        }
        for (int h = 0; h < vh; h++) {
            Floats tmp(two * d), part(size_t(d) * d), dr(size_t(all) * d), dec(all), beta(n), v(size_t(n) * d), o(size_t(n) * d); const float* kr = &kb[size_t(h % kh) * all * d]; fold(h, P);
            std::memcpy(dr.data(), &delta[(h * two + (g0 & 1) * kGroup) * d], size_t(had) * d * 4); std::memcpy(dec.data(), &decay[h * two + (g0 & 1) * kGroup], size_t(had) * 4);
            for (int t = 0; t < n; t++) {
                const float* p = &ba[t * B]; const size_t at = size_t(t) * vh + h; std::memcpy(&v[size_t(t) * d], &m[size_t(t) * W + (2 * kh + h) * d], d * 4); beta[t] = rather(sigmoid(p[h]), card ? &card->beta : nullptr, at);
                dec[had + t] = rather(std::exp(L.a[h] * std::log1p(std::exp(p[vh + h] + L.dt[h]))), card ? &card->decay : nullptr, at);
            }
            float* now = &state[size_t(h) * d * d];
            for (int t = 0; t < n;) {
                const int64_t g = (P + t) / kGroup; const int done = int((P + t) % kGroup), c = std::min(kGroup - done, n - t), r0 = int(g - g0) * kGroup;
                if (g > g0) { const size_t w = size_t(r0) - kGroup; float* to = g < g1 ? now : part.data(); K.gdn_fold(now, to, d, d, kr + w * d, &dr[w * d], &dec[w]); now = to; }
                K.gdn({now, d, d, done, c, kr + size_t(r0) * d, &dec[r0], &dr[size_t(r0) * d], &qb[(size_t(h % kh) * n + t) * d], &v[size_t(t) * d], &beta[t], &o[size_t(t) * d], tmp.data()}); t += c;
            }
            for (int64_t g = std::max(g0, g1 - 1); g <= g1; g++) for (size_t f = size_t(g - g0) * kGroup, i = f; i < std::min<size_t>(f + kGroup, all); i++) { const size_t to = h * two + (g & 1) * kGroup + i - f; std::memcpy(&delta[to * d], &dr[i * d], d * 4); decay[to] = dec[i]; }
            for (int t = 0; t < n; t++) { float* q = &last[size_t(t) * val + h * d]; K.rms_norm(&o[size_t(t) * d], L.norm, d, s.eps, q); K.sigmoid_mul(q, &qz[size_t(t) * wide + W + h * d], d); }
        }
        for (int h = 0; h < kh; h++) for (int64_t g = std::max(g0, g1 - 1); g <= g1; g++) for (size_t f = size_t(g - g0) * kGroup, i = f; i < std::min<size_t>(f + kGroup, all); i++) std::memcpy(&k[(h * two + (g & 1) * kGroup + i - f) * d], &kb[(size_t(h) * all + i) * d], d * 4);
        base = std::max(g0, g1 - 1); inputs = std::move(past); return times(L.out, last, val, n);
    }
    Floats inputs;  // of the convolution: three rows from before the latest pass, then its own
    void accept(int n) { std::memcpy(conv.data(), &inputs[size_t(n) * W], size_t(3) * W * 4); }  // the first n tokens of the latest pass stay
};

static size_t differ(const float* a, const float* b, size_t n) { size_t k = 0; for (size_t i = 0; i < n; i++) k += std::memcmp(a + i, b + i, 4) != 0; return k; }
static float farthest(const Floats& a, const Floats& b) { float m = 0, top = 0; for (size_t i = 0; i < a.size(); i++) { m = std::max(m, std::fabs(a[i] - b[i])); top = std::max(top, std::fabs(a[i])); } return m / top; }

// Passes of these many tokens, of which so many stay. All layers in one list; the input of a layer's experts stands for their result.
struct Pass { int n, stay; };
static void walk(Gpu& g, const char* name, const LinearShape& s, const std::vector<LinearLayers::Source>& source, int most, const std::vector<Pass>& passes) {
    LinearLayers card(g, s, most); for (auto& x : source) card.put(x);
    const auto& at = card.at(); g.work(at.end); auto st = card.new_state(); const int N = card.layers(), D = s.dim, S = s.streams; const size_t W = size_t(D) * S;
    std::vector<Cpu> same, own; for (auto& x : source) { same.emplace_back(s, x); own.emplace_back(s, x); }  // with the card's exponentials, and with the C library's
    int64_t P = 0; size_t wrong = 0, all = 0; float far = 0; Count one; off = 0;
    for (size_t pass = 0; pass < passes.size(); pass++) {
        const auto [n, stay] = passes[pass]; const Floats start = some(n * W, 0, 1); std::vector<Loose> loose; const size_t heads = size_t(n) * s.rule.heads;
        auto taken = [&](uint32_t place, size_t words) { const float* p = reinterpret_cast<const float*>(g.back()) + place; return Floats(p, p + words); };
        auto send = [&](uint32_t stop = 0) { std::memcpy(g.there(), &stop, 4); std::memcpy(g.there() + at.res * size_t(4), start.data(), n * W * 4); g.begin(); g.up(0, 4); g.up(at.res * size_t(4), n * W * 4); g.then(); };
        auto results = [&] { g.down(at.res * size_t(4), n * W * 4); g.down(at.mid * size_t(4), size_t(n) * D * 4); g.down(at.inject * size_t(4), size_t(n) * S * 4); g.down(at.gates * size_t(4), n * W * 4); };
        auto look = [&] { return std::vector<Floats>{taken(at.res, n * W), taken(at.mid, size_t(n) * D), taken(at.inject, size_t(n) * S), taken(at.gates, n * W)}; };
        // A list that is stopped changes nothing, whatever it was about to do.
        if (pass % 3 == 0) { send(1); for (int l = 0; l < N; l++) { card.add(st, l, P, n, l ? at.mid : LinearLayers::kNone); g.then(); } g.run(); card.ran(st, 0, 0); }
        // A pass that can be taken back runs twice from the same state: all layers in one list, then a list for each, which shows its exponentials.
        std::vector<Floats> together; if (n <= kUndo) { count = {}; send(); for (int l = 0; l < N; l++) { card.add(st, l, P, n, l ? at.mid : LinearLayers::kNone); g.then(); } results(); g.run(); card.ran(st, 0, N); together = look(); if (n == 1) one = count; }
        for (int l = 0; l < N; l++) { if (l) g.begin(); else send(); card.add(st, l, P, n, l ? at.mid : LinearLayers::kNone); g.then(); g.down(at.beta * size_t(4), heads * 4); g.down(at.decay * size_t(4), heads * 4); g.down(at.inject_attn * size_t(4), size_t(n) * S * 4); results(); g.run(); card.ran(st, l, l + 1); loose.push_back({taken(at.beta, heads), taken(at.decay, heads), taken(at.inject_attn, size_t(n) * S), taken(at.inject, size_t(n) * S)}); }
        const auto last = look(); const Floats &res = last[0], &mid = last[1], &inj = last[2], &gates = last[3]; for (size_t i = 0; i < together.size(); i++) wrong += differ(together[i].data(), last[i].data(), last[i].size());
        for (auto* side : {&same, &own}) {
            Floats r = start, cur, y, z, i0, i1, gate; const bool mine = side == &same;
            for (int l = 0; l < N; l++) { auto& c = (*side)[l]; c.mix(c.L.attn, r, l ? &y : nullptr, &i1, n, cur, i0, gate, mine ? &loose[l].attn : nullptr); z = c.linear(P, cur, n, mine ? &loose[l] : nullptr); c.mix(c.L.ffn, r, &z, &i0, n, y, i1, gate, mine ? &loose[l].ffn : nullptr); }
            if (mine) { wrong += differ(r.data(), res.data(), r.size()) + differ(y.data(), mid.data(), y.size()) + differ(i1.data(), inj.data(), i1.size()) + differ(gate.data(), gates.data(), gate.size()); all += r.size() + y.size() + i1.size() + gate.size(); }
            else far = std::max({far, farthest(r, res), farthest(y, mid)});
            for (auto& c : *side) c.accept(stay);
        }
        P += stay;
        // What the card remembers; sometimes it goes over to the PC and back, into another room.
        for (int l = 0; l < N; l++) {
            Cpu x(s, source[l]); card.get(st, l, P, x.host()); auto& c = same[l]; const size_t d = s.rule.dim, two = 2 * kGroup; all += x.state.size() + x.conv.size();
            wrong += differ(x.state.data(), c.state.data(), x.state.size()) + differ(x.conv.data(), c.conv.data(), x.conv.size()) + (x.base != c.base);
            for (int64_t t = c.base * kGroup; t < P; t++) { const size_t i = size_t(t) % two; for (int h = 0; h < s.rule.heads; h++) wrong += differ(&x.delta[(h * two + i) * d], &c.delta[(h * two + i) * d], d) + differ(&x.decay[h * two + i], &c.decay[h * two + i], 1); for (int h = 0; h < s.rule.key_heads; h++) wrong += differ(&x.k[(h * two + i) * d], &c.k[(h * two + i) * d], d); }
        }
        if (pass % 4 == 1) {
            std::vector<Cpu> kept; for (int l = 0; l < N; l++) { kept.emplace_back(s, source[l]); card.get(st, l, P, kept[l].host()); }
            card.drop(std::move(st)); st = card.new_state(); for (int l = 0; l < N; l++) card.put(st, l, P, kept[l].host());
        }
    }
    char text[200]; std::snprintf(text, sizeof text, "%s: %d layers, %zu passes, %lld tokens: %zu of %zu numbers differ", name, N, passes.size(), (long long)P, wrong, all); say(text, !wrong);
    std::printf("    beta, decay and inject against the C library: at most %.2g apart; what follows from that in the results: %.2g of the largest number\n", off, far);
    if (one.steps) std::printf("    one token through %d layers: %d list, %d steps, %d barriers, %.1f kB over the bus with all results; room %.1f MB, a conversation's states %.1f MB\n", N, one.submits, one.steps, one.barriers, one.bytes / 1e3, at.end / 1e6, card.state_bytes() / 1e6);
    card.drop(std::move(st));
}

struct Made {  // random weights
    std::vector<Matrix> m; std::vector<Floats> v; std::vector<LinearLayers::Source> layer;
    Made(const LinearShape& s, int layers, Fmt big, Fmt small) {
        const int D = s.dim, W = D * s.streams, H = s.rule.heads, val = H * s.rule.dim, conv = s.rule.width(); m.reserve(size_t(layers) * 7); v.reserve(size_t(layers) * 6);
        auto M = [&](Fmt f, int nr, int nc) { m.emplace_back(f, nr, nc, 2 / std::sqrt(float(nc))); return m.back().m; }; auto V = [&](size_t n, float mean, float spread) { v.push_back(some(n, mean, spread)); return v.back().data(); };
        for (int l = 0; l < layers; l++) {
            LinearLayers::Source x; for (auto* p : {&x.attn, &x.ffn}) *p = {V(W, 1, 0.3f), M(small, s.lowrank + s.streams, W), M(small, W, s.lowrank)};
            x.qkvz = M(big, conv + val, D); x.ba = M(big == Fmt::BF ? Fmt::BF : Fmt::B8, 2 * H, D); x.out = M(small, D, val); float* a = v.emplace_back(some(H, 0, 0.5f)).data(); for (int i = 0; i < H; i++) a[i] = -std::exp(a[i]);
            x.a = a; x.dt = V(H, -3, 1); x.norm = V(s.rule.dim, 1, 0.3f); x.conv = V(size_t(conv) * 4, 0, 0.6f); layer.push_back(x);
        }
    }
};
static LinearShape shape(int D, int keys, int heads) { return {D, 4, 32, {keys, heads, 128, 1e-6f}, 1e-6f}; }

int main(int argc, char** argv) {
    std::string why; const auto all = Gpu::list(why); if (all.empty()) { std::printf("%s\n", why.c_str()); return 77; }
    for (int turn = 0; turn < 2 * (int)all.size(); turn++) {
        const int which = turn / 2; const bool plain = turn & 1; if (!plain && !all[which].dot) continue;
        std::printf("%s, %s\n", all[which].name.c_str(), plain ? "without fast integers" : "with fast integers");
        auto g = Gpu::open(which, uint64_t(3) << 30, why, plain); if (!g) { std::printf("%s\n", why.c_str()); bad++; continue; }
        listen(*g); std::vector<Pass> few; int left = 0; for (int n : {1, 2, 1, 16, 1, 5, 40, 40, 1, 17, 33, 1, 1, 9, 24}) few.push_back({n, n > 2 && ++left % 2 ? n - std::min(16, n - 1) + left : n});
        try {
            { const auto s = shape(64, 2, 4); Made w(s, 3, Fmt::K5, Fmt::B8); walk(*g, "small", s, w.layer, 256, few); if (!plain) walk(*g, "small, long passes", s, w.layer, 256, {{256, 250}, {1, 1}, {256, 256}, {16, 0}, {7, 7}}); }
            if (!plain) { const auto s = shape(256, 2, 8); Made w(s, 2, Fmt::BF, Fmt::BF); walk(*g, "floats", s, w.layer, 40, few); }
            if (!plain) { const auto s = shape(256, 2, 8); Made w(s, 2, Fmt::K6, Fmt::K6); walk(*g, "six bits", s, w.layer, 40, few); }
            { const auto s = shape(2048, 16, 32); Made w(s, 1, Fmt::K5, Fmt::B8); walk(*g, "as large as the real ones", s, w.layer, 256, {{1, 1}, {1, 1}, {3, 1}}); }
            if (argc > 1) {
                Options o; o.path = argv[1]; o.ram = 1000000000u; o.context = 1024; auto m = open_model(o); auto& ws = *m->ws; std::vector<LinearLayers::Source> own; LinearShape s{};
                for (int l = 0; ws.dir.mats.count("blk." + std::to_string(l) + ".ffn_gate_inp.weight"); l++) {
                    const std::string b = "blk." + std::to_string(l) + "."; if (!ws.dir.mats.count(b + "attn_qkv_gate.weight")) continue;
                    auto M = [&](const char* n) { return ws.mat(b + n + ".weight"); }; auto V = [&](const char* n) { return ws.vec(b + n); }; const auto& d = ws.dir;
                    s = {d.count("embedding_length"), d.count("hyper_connection.count"), d.count("hyper_connection.low_rank"), {d.count("ssm.group_count"), d.count("ssm.time_step_rank"), d.count("ssm.state_size"), 0}, (float)d.real("attention.layer_norm_rms_epsilon")};
                    own.push_back({{V("hc_attn_norm.weight"), M("hc_attn_down_inject"), M("hc_attn_up")}, {V("hc_ffn_norm.weight"), M("hc_ffn_down_inject"), M("hc_ffn_up")}, M("attn_qkv_gate"), M("ssm_beta_alpha"), M("ssm_out"), V("ssm_a"), V("ssm_dt.bias"), V("ssm_norm.weight"), V("ssm_conv1d.weight")});  // the model has turned the last into planes
                }
                if (own.empty()) say("the model has no such layers", false); else walk(*g, "the model's own layers", s, own, 256, few);
            }
            { const auto s = shape(64, 2, 4); Made w(s, 3, Fmt::K5, Fmt::B8); auto little = Gpu::open(which, 3 << 20, why, plain); LinearLayers card(*little, s, 1); int fit = 0; bool full = false; try { for (; fit < 100; fit++) card.put(w.layer[fit % 3]); } catch (const GpuError&) { full = true; } say("a card that is full says so and keeps the layers it has", full && fit == card.layers()); }
        } catch (const std::exception& e) { say(e.what(), false); }
    }
    return bad != 0;
}
