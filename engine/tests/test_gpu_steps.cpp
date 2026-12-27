// The float steps of the graphics card against the scalar kernels, bit for bit, used as Qwen4 uses them; and log1p()
// (gpu/float/log1p.glsl, read here as C++) against the C library's. The rest of their arithmetic: test_gpu_float.cpp. Without a driver only the second part is tested (77).
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>
#if defined(__x86_64__) || defined(_M_X64)
#include <xmmintrin.h>
#endif

#include "gpu_float.h"
#include "kernels.h"
#include "model.h"
using namespace mk;

namespace glsl {
using uint = uint32_t; struct vec2 { float x, y; };
#define precise
static uint floatBitsToUint(float f) { return std::bit_cast<uint>(f); }
static float uintBitsToFloat(uint u) { return std::bit_cast<float>(u); }
static float divide(float a, float b) { return a / b; }
static float exact_exp(float x) { return x > 88.72283f ? INFINITY : x < -87.33654f ? 0 : float(std::exp(double(x))); }
static float sigmoid(float x) { return x < -88.72283f ? 0 : 1 / (1 + exact_exp(-x)); }
#include "gpu/float/log1p.glsl"
#undef precise
}  // namespace glsl

static int bad = 0;
static std::mt19937 rng(5);
static uint32_t bits(float f) { return std::bit_cast<uint32_t>(f); }
static int64_t apart(float a, float b) { return std::llabs(int64_t(int32_t(bits(a))) - int32_t(bits(b))); }
static void say(const char* what, bool ok) { std::printf("%-44s %s\n", what, ok ? "ok" : "FAILED"); bad += !ok; }

static void arithmetic() {
    // Those of the C library: rounded once from far more digits, and beside what this PC's library gives.
    bool e = true; const int n = 1000000; int wrong[3] = {}, other[3] = {}, chain = 0; int64_t most[3] = {}, far = 0; std::uniform_real_distribution<float> pace(-80, 80), a(-4, 0);
    for (int i = 0; i < n; i++) {
        const float p = pace(rng), f = a(rng), e1 = std::exp(p), l = std::log1p(e1), e2 = std::exp(f * l); if (f * l < -87) continue;  // subnormal
        const float mine[3] = {glsl::exact_exp(p), glsl::log1p_c(e1), glsl::exact_exp(f * l)}, theirs[3] = {e1, l, e2};
        const float exact[3] = {float(std::exp(double(p))), float(std::log1p(double(e1))), float(std::exp(double(f * l)))};
        for (int k = 0; k < 3; k++) { wrong[k] += bits(mine[k]) != bits(exact[k]); other[k] += bits(mine[k]) != bits(theirs[k]); most[k] = std::max(most[k], apart(mine[k], theirs[k])); }
        const float whole = glsl::exact_exp(f * glsl::log1p_c(mine[0])); chain += bits(whole) != bits(e2); far = std::max(far, apart(whole, e2));
    }
    const char* name[] = {"exp", "log1p", "exp of the product"};
    for (int k = 0; k < 3; k++) { std::printf("%s: %d of %d not rounded correctly; %d unlike this C library, by %lld units at most\n", name[k], wrong[k], n, other[k], (long long)most[k]); e = e && wrong[k] < 5 && most[k] <= 2; }
    std::printf("whole decay: %d unlike this C library, by %lld units at most\n", chain, (long long)far); say("exp and log1p", e);
}

// Fills places of the room, runs steps, and compares what they left.
struct Bench {
    Gpu& g; size_t end = 16;  // word 0 would stop the list
    uint32_t give(const std::vector<float>& x) { const size_t at = end; std::memcpy(g.there() + at * 4, x.data(), x.size() * 4); end += x.size(); return uint32_t(at); }
    uint32_t space(size_t n) { const size_t at = end; end += n; return uint32_t(at); }
    template <class F> void run(F f) { std::memset(g.there(), 0, 64); g.begin(); g.up(0, end * 4); g.then(); f(); g.then(); g.down(0, end * 4); g.run(); }
    const float* at(uint32_t w) const { return reinterpret_cast<const float*>(g.back()) + w; }
    // In twins(): what differs from the first reference has to be as the second one. slack: units that may be missing, and then subnormal numbers may be anything as small
    mutable std::vector<std::vector<size_t>> differ; mutable size_t call = 0; mutable bool last = false;
    bool same(uint32_t w, const std::vector<float>& want, const char* what, int64_t slack = 0) const {
        const auto wrong = [&](size_t i) { return bits(at(w)[i]) != bits(want[i]) && !(slack && (std::max(std::fabs(at(w)[i]), std::fabs(want[i])) < 1.2e-38f || apart(at(w)[i], want[i]) <= slack)); };
        if (!last) { differ.emplace_back(); for (size_t i = 0; i < want.size(); i++) if (wrong(i)) differ.back().push_back(i); return true; }
        size_t off = 0; int64_t most = 0; for (size_t i : differ[call++]) if (wrong(i)) { off++; most = std::max(most, apart(at(w)[i], want[i])); }
        if (off) std::printf("%s: %zu of %zu differ, by %lld units at most\n", what, off, want.size(), (long long)most);
        return !off;
    }
    bool one(bool ok) const { if (!last) { differ.push_back(ok ? std::vector<size_t>{} : std::vector<size_t>{0}); return true; } return differ[call++].empty() || ok; }  // the same for what is compared as a whole
};
// The record of n rows of x, `have` floats each and `step` apart, for a product with nc inputs: what the card made at `to` must be the same.
static bool record_is(const Bench& b, uint32_t to, size_t step_to, const float* x, size_t step, int have, int nc, int n) {
    const Kernels& K = *kernels_by_name("scalar"); std::vector<int8_t> q(nc), qp(nc); std::vector<float> sc(nc / 32), v(nc), want(Gpu::input_bytes(Fmt::B8, nc) / 4); std::vector<int32_t> su(nc / 16); if (!step_to) step_to = want.size();
    for (int t = 0; t < n; t++) { std::copy_n(x + t * step, have, v.begin()); K.quantize(v.data(), nc, q.data(), qp.data(), sc.data(), su.data()); Gpu::put_input(Fmt::B8, nc, {v.data(), q.data(), qp.data(), sc.data(), su.data()}, reinterpret_cast<uint8_t*>(want.data())); if (std::memcmp(want.data(), b.at(uint32_t(to + t * step_to)), want.size() * 4)) return false; }
    return true;
}
static bool ready(const Bench& b, uint32_t to, size_t step_to, const float* x, size_t step, int have, int nc, int n) { return b.one(record_is(b, to, step_to, x, step, have, nc, n)); }
static size_t record(int nc) { return Gpu::input_bytes(Fmt::B8, nc) / 4; }
static std::vector<float> some(size_t n, float size = 1) { std::normal_distribution<float> d(0, 1); std::vector<float> x(n); float s = size; for (size_t i = 0; i < n; i++) { if (i % 64 == 0) s = size * std::exp(1.5f * d(rng)); x[i] = s * d(rng); } return x; }
static Gpu::Block keep(Gpu& g, const std::vector<float>& x) { const auto b = g.room(x.size() * 4); g.write(b, x.data(), x.size() * 4); return b; }

// Vulkan leaves it to the card, and that for each step anew, whether a number below 2^-126 is 0. So the scalar kernels compute all twice, with and
// without such numbers, and what the card made must be one of the two, bit for bit. Here only to be told: the sigmoid of -87.5 is such a number, its product with -87.5 is not.
static bool flushes(Gpu& g, FloatSteps& f) { keep(g, {0}); Bench b{g}; const auto p = b.give(std::vector<float>(16, -87.5f)); b.run([&] { f.low(p, 16, 16, 1, 1, f.kNone); }); return *b.at(p) == 0; }
static void flush(bool on) {
#if defined(__x86_64__) || defined(_M_X64)
    constexpr unsigned kBoth = 0x8040; _mm_setcsr((_mm_getcsr() & ~kBoth) | (on ? kBoth : 0));  // of what is read and of what is written
#else
    (void)on;
#endif
}
// f computes with the scalar kernels, on copies of its own, and compares. Set right before each time, as a driver may leave it changed.
template <class F> static bool twins(const Bench& b, const F& f) {
    b.differ.clear(); F kept = f, none = f; flush(false); b.last = false; b.call = 0; kept(); flush(true); b.last = true; b.call = 0; const bool ok = none(); flush(false); return ok;
}

static void steps(Gpu& g, FloatSteps& f, int n, int D, int d, int kh, int vh) {
    const Kernels& K = *kernels_by_name("scalar"); const int S = 4, W = S * D, rank = 32, conv = (2 * kh + vh) * d, wide = conv + vh * d; const float eps = 1e-6f; const size_t N = n;
    auto done = [&](const char* what, bool ok) { char name[80]; std::snprintf(name, sizeof name, "%s, %d tokens, %d/%d", what, n, D, d); say(name, ok); };
    for (const float size : {1.0f, 1e-9f, 1e6f}) for (const bool more : {true, false}) {
        auto res = some(N * W, size), y = some(N * D, size); const auto inj = some(N * S), norm = some(W); std::fill_n(res.begin(), D, 0.0f); std::fill_n(y.begin(), D, n > 1 ? 0.0f : 1.0f);
        const auto pn = keep(g, norm); Bench b{g}; const auto r = b.give(res), py = b.give(y), pi = b.give(inj), px = b.space(N * W), pr = b.space(N * record(W)); b.run([&] { f.streams(r, more ? py : f.kNone, pi, pn, px, n, S, D, eps, more ? pr : f.kNone); });
        done("streams", twins(b, [=, &b, &K]() mutable { std::vector<float> xn(res.size()); for (size_t i = 0; i < N * S; i++) { float* p = &res[i * D]; if (more) K.add_scaled(p, &y[i / S * D], inj[i], D); K.rms_norm(p, &norm[i % S * D], D, eps, &xn[i * D]); }
        return b.same(r, res, "streams") & b.same(px, xn, "their norms") & (!more || ready(b, pr, 0, xn.data(), W, W, W, n)); }));
    }
    for (const int nc : {256, 2048, 8192}) for (const int pad : {0, 192}) {
        const int have = nc - pad, step = have + 7; std::vector<float> x = some(N * step); for (size_t i = 0; i < x.size(); i++) { const size_t k = i % step / 32 % 11; x[i] = k == 3 ? 0 : k == 5 ? x[i] * 1e-30f : k == 7 ? x[i] * 1e20f : x[i]; }
        const size_t out = Gpu::input_bytes(Fmt::B8, nc) / 4 + 5; Bench b{g}; const auto px = b.give(x), to = b.space(N * out); b.run([&] { f.quantize(px, step, nc, pad, n, to, uint32_t(out)); }); const bool ok = twins(b, [=, &b, &K]() mutable { return ready(b, to, out, x.data(), step, have, nc, n); });
        done(pad ? "quantize with padding" : "quantize", ok);
    }
    for (const bool inject : {true, false}) {
        const int step = 48; auto lo = some(N * step, 4); Bench b{g}; const auto p = b.give(lo), to = b.space(N * S), pr = b.space(N * record(256)); b.run([&] { f.low(p, step, rank, S, n, inject ? to : f.kNone, pr, 256); });
        done("low", twins(b, [=, &b, &K]() mutable { std::vector<float> want(N * S); for (size_t t = 0; t < N; t++) { float* x = &lo[t * step]; for (int s = 0; s < S; s++) want[t * S + s] = 2 * sigmoid(x[rank + s] * 0.25f); for (int i = 0; i < rank; i++) x[i] *= 0.25f; K.silu(x, rank); }
        return b.same(p, lo, "low") & ready(b, pr, 0, lo.data(), step, rank, 256, n) & (!inject || b.same(to, want, "inject, whose exp is the C library's", 2)); }));
    }
    {
        const int nc = int(align_up(D, kSuper)); const auto xn = some(N * W), gate = some(N * W, 3); Bench b{g}; const auto px = b.give(xn), pg = b.give(gate), to = b.space(N * D), pr = b.space(N * record(nc)); b.run([&] { f.gate_mean(px, pg, S, D, n, to, pr, nc); });
        done("gate_mean", twins(b, [=, &b, &K]() mutable { std::vector<float> want(N * D); for (size_t t = 0; t < N; t++) K.gate_mean(&xn[t * W], &gate[t * W], S, D, &want[t * D]); return b.same(to, want, "gate_mean") & ready(b, pr, 0, want.data(), D, D, nc, n); }));
    }
    {   // before the third pass, as many tokens as can be are taken back
        const auto weights = some(size_t(4) * conv, 0.6f); const auto both = g.room(size_t(f.kRing + 4) * conv * 4); const Gpu::Block pw{both.arena, both.at + uint32_t(f.kRing * conv)}; g.write(pw, weights.data(), weights.size() * 4); std::vector<float> past(size_t(3) * conv, 0.0f); int64_t P = 0; bool ok = true;
        for (int turn = 0; turn < 4; turn++) {
            const auto x = some(N * wide); Bench b{g}; const auto px = b.give(x), q = b.space(N * kh * d), key = b.space(N * kh * d), v = b.space(N * vh * d); b.run([&] { f.convolve(px, wide, kh, vh, d, both, pw, P, n, q, key, v); g.then(); f.remember(px, wide, conv, both, P, n); });
            for (size_t t = 0; t < N; t++) past.insert(past.end(), &x[t * wide], &x[t * wide] + conv);
            ok &= twins(b, [&] { std::vector<float> want(N * conv); for (size_t t = 0; t < N; t++) { const float *h[4], *w[4]; for (int k = 0; k < 4; k++) { h[k] = &past[size_t(P + t + k) * conv]; w[k] = &weights[size_t(k) * conv]; } K.conv4_silu(h, w, conv, &want[t * conv]); }
            std::vector<float> wq(N * kh * d), wk(wq), wv;
            for (size_t t = 0; t < N; t++) {
                const float* m = &want[t * conv]; for (int h = 0; h < kh; h++) { K.l2_norm(m + h * d, d, 1e-6f, 1.0f / std::sqrt((float)d), &wq[(t * kh + h) * d]); K.l2_norm(m + (kh + h) * d, d, 1e-6f, 1.0f, &wk[(t * kh + h) * d]); }
                wv.insert(wv.end(), m + 2 * kh * d, m + conv);
            }
            return b.same(q, wq, "queries") & b.same(key, wk, "keys") & b.same(v, wv, "values"); }); P += n; if (turn == 1) { P -= std::min(n, kUndo); past.resize(size_t(3 + P) * conv); }
        }
        done("convolve, remember", ok);
    }
    {
        const int B = 2 * vh + 16; auto ba = some(N * B, 3), both = some(size_t(2) * vh); ba[0] = 200; ba[1] = -200; ba[vh] = 200; ba[vh + 1] = -200; float *dt = both.data(), *a = dt + vh; for (int h = 0; h < vh; h++) a[h] = -std::fabs(a[h]);
        const auto pd = keep(g, both); Bench b{g}; const auto p = b.give(ba), beta = b.space(N * vh), decay = b.space(N * vh); b.run([&] { f.paces(p, B, vh, {pd.arena, pd.at + uint32_t(vh)}, pd, n, beta, decay); });
        done("paces", twins(b, [&] { std::vector<float> want[4]; for (auto& w : want) w.resize(N * vh);
        for (size_t t = 0; t < N; t++) for (int h = 0; h < vh; h++) {
            const float *x = &ba[t * B], s = x[vh + h] + dt[h]; const size_t i = t * vh + h; want[0][i] = sigmoid(x[h]); want[1][i] = std::exp(a[h] * std::log1p(std::exp(s)));
            want[2][i] = glsl::sigmoid(x[h]); want[3][i] = s > 88.72283f ? 0 : glsl::exact_exp(a[h] * (s > 64.0f ? s : glsl::log1p_c(glsl::exact_exp(s))));
        }
        const bool near = b.same(beta, want[0], "beta, whose exp is the C library's", 2) & b.same(decay, want[1], "decay, the same", 64), exact = b.same(beta, want[2], "beta") & b.same(decay, want[3], "decay"); return near && exact; }));
    }
    {
        const auto x = some(N * vh * d), z = some(N * wide, 3), norm = some(d); const auto pn = keep(g, norm); Bench b{g}; const auto p = b.give(x), pz = b.give(z), to = b.space(x.size()); const int val = vh * d; const bool full = val % kSuper == 0; const auto pr = b.space(full ? N * record(val) : 0); b.run([&] { f.gated(p, pz + conv, wide, pn, vh, d, n, eps, to, full ? pr : f.kNone); });
        done("gated", twins(b, [&] { std::vector<float> want(x.size()); for (size_t t = 0; t < N; t++) for (int h = 0; h < vh; h++) { float* o = &want[(t * vh + h) * d]; K.rms_norm(&x[(t * vh + h) * d], norm.data(), d, eps, o); K.sigmoid_mul(o, &z[t * wide + conv + h * d], d); }
        return b.same(to, want, "gated") & (!full || ready(b, pr, 0, want.data(), val, val, val, n)); }));
    }
}

int main() {
    arithmetic(); std::string why; const auto all = Gpu::list(why); if (all.empty()) { std::printf("%s\n", why.c_str()); return bad ? 1 : 77; }
    for (int i = 0; i < (int)all.size(); i++) {
        auto g = Gpu::open(i, uint64_t(2) << 30, why); if (!g) { std::printf("%s\n", why.c_str()); bad++; continue; }
        std::printf("%s\n", all[i].name.c_str()); g->work(size_t(120) << 20); FloatSteps f(*g); std::printf("numbers below 2^-126 are %s\n", flushes(*g, f) ? "0" : "kept");
        for (const int n : {1, 5, 40}) steps(*g, f, n, 2048, 128, 16, 32);
        steps(*g, f, 256, 64, 64, 2, 4); steps(*g, f, 256, 256, 128, 2, 7);
    }
    std::printf("%s\n", bad ? "FAILED" : "all passed"); return bad != 0;
}
