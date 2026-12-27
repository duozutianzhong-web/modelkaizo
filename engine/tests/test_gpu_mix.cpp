// A layer of experts on the graphics card against the same steps with the scalar kernels, as Model::moe does them, bit for bit. Without a
// driver there is nothing to test (77).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>

#include "gpu_float.h"
#include "gpu_mix.h"
#include "kernels.h"
#include "model.h"
using namespace mk;

static const Kernels& K = *kernels_by_name("scalar");
static std::mt19937 rng(11);
static int bad = 0;

struct Some { std::vector<uint8_t> w; QMat m; };
static Some some(Fmt f, int nr, int cols) {  // weights of a size that keeps the results near 1
    const int nc = Gpu::floats(f) ? cols : int(align_up(cols, kSuper)); nr = int(align_up(nr, kRows)); const auto L = group_layout(f, nc); Some r; r.w.resize(qmat_bytes(f, nr, nc) + 64); for (auto& x : r.w) x = uint8_t(rng());
    auto half = [&](size_t at, int exponent) { const uint16_t h = uint16_t((rng() & 0x8000) | (exponent + rng() % 2) << 10 | rng() % 1024); std::memcpy(&r.w[at], &h, 2); };
    for (int g = 0; g < nr / kRows; g++) {
        const size_t p = L.stride * g;
        if (f == Fmt::B8) for (size_t i = 0; i < size_t(nc) / 32 * kRows; i++) half(p + L.scales + i * 2, 3);
        else if (f == Fmt::BF) for (size_t i = 0; i < size_t(nc) * kRows; i++) { const uint16_t h = uint16_t((rng() & 0x8000) | (119 + rng() % 4) << 7 | rng() % 128); std::memcpy(&r.w[p + i * 2], &h, 2); }
        else if (f == Fmt::FF) for (size_t i = 0; i < size_t(nc) * kRows; i++) { const float x = std::ldexp(float(int(rng() % 20001) - 10000), -18); std::memcpy(&r.w[p + i * 4], &x, 4); }
        else for (size_t i = L.d; i < L.stride; i += 2) half(p + i, 0);
    }
    r.m.fmt = f; r.m.nr = nr; r.m.nc = nc; r.m.pad = nc - cols; return r;
}
static std::vector<float> floats(size_t n, float size = 1) { std::normal_distribution<float> d(0, size); std::vector<float> r(n); for (auto& x : r) x = d(rng); return r; }
static std::vector<float> times(const QMat& m, const std::vector<float>& x, int n) {  // x: n rows without the padding
    const int cols = m.nc - m.pad; std::vector<float> out(size_t(n) * m.nr), f(m.nc);
    for (int i = 0; i < n; i++) {
        std::copy_n(&x[size_t(i) * cols], cols, f.begin()); std::vector<int8_t> q(m.nc), qp(m.nc); std::vector<float> sc(m.nc / 32 + 1); std::vector<int32_t> su(m.nc / 16 + 1);
        if (!Gpu::floats(m.fmt)) K.quantize(f.data(), m.nc, q.data(), qp.data(), sc.data(), su.data());
        const QInput in{f.data(), q.data(), qp.data(), sc.data(), su.data()}; K.matmul(m, &in, 1, &out[size_t(i) * m.nr], m.nr, 0, m.groups());
    }
    return out;
}
static void same(const char* what, const void* got, const void* want, size_t numbers) {
    size_t off = 0, first = 0; for (size_t i = numbers; i--;) if (std::memcmp(static_cast<const char*>(got) + i * 4, static_cast<const char*>(want) + i * 4, 4)) { off++; first = i; }
    if (!off) return;
    float a, b; std::memcpy(&a, static_cast<const char*>(got) + first * 4, 4); std::memcpy(&b, static_cast<const char*>(want) + first * 4, 4); std::printf("  %s: %zu of %zu differ, first %zu: %a instead of %a\n", what, off, numbers, first, a, b); bad++;
}

// ties: many experts are equally good. The experts' products are left out: their gates, ups and outputs are random numbers.
static void layer(Gpu& g, int D, int F, int H, int n, const Fmt (&f)[4], bool ties) {
    const int E = 256, T = 8; Some router = some(f[0], E, D), sg = some(f[1], H, D), su = some(f[2], H, D), sd = some(f[3], D, H);
    if (ties) for (int i = 1; i < E / kRows; i++) std::memcpy(&router.w[i * group_layout(f[0], router.m.nc).stride], router.w.data(), group_layout(f[0], router.m.nc).stride);
    for (Some* s : {&router, &sg, &su, &sd}) s->m.data = s->w.data();
    const auto x = floats(size_t(n) * D), sgate = floats(D, 0.03f), outs = floats(size_t(n) * T * D); const int FP = int(align_up(F, kRows)), FC = int(align_up(F, kSuper)); const auto gate = floats(size_t(n) * T * FP, 3), up = floats(size_t(n) * T * FP);
    std::vector<uint32_t> picks(size_t(n) * 2 * T); std::vector<float> y(size_t(n) * D), alone(y);
    auto logits = times(router.m, x, n), a = times(sg.m, x, n), b = times(su.m, x, n); std::vector<float> low;
    for (int t = 0; t < n; t++) { float* p = &a[size_t(t) * sg.m.nr]; K.silu_mul(p, &b[size_t(t) * sg.m.nr], int(align_up(H, 8))); low.insert(low.end(), p, p + H); }
    const auto down = times(sd.m, low, n); int tied = 0;
    for (int t = 0; t < n; t++) {
        float* p = &logits[size_t(t) * E]; K.softmax(p, E); std::vector<int> id(E); for (int i = 0; i < E; i++) id[i] = i;
        std::stable_sort(id.begin(), id.end(), [&](int i, int j) { return p[i] > p[j]; }); id.resize(T); float sum = 0; for (int i : id) sum += p[i];
        std::vector<std::pair<int, int>> order; for (int j = 0; j < T; j++) { const float w = p[id[j]] / sum; picks[(size_t(t) * 2) * T + j] = uint32_t(id[j]); std::memcpy(&picks[(size_t(t) * 2 + 1) * T + j], &w, 4); order.push_back({id[j], j}); tied += j && p[id[j]] == p[id[j - 1]]; }
        float s = 0; for (int i = 0; i < D; i++) s += x[size_t(t) * D + i] * sgate[i];
        float* o = &y[size_t(t) * D]; K.add_scaled(o, &down[size_t(t) * D], card_sigmoid(s), D); std::copy_n(o, D, &alone[size_t(t) * D]);
        std::sort(order.begin(), order.end()); for (auto [i, j] : order) { float w; std::memcpy(&w, &picks[(size_t(t) * 2 + 1) * T + j], 4); K.add_scaled(o, &outs[(size_t(t) * T + j) * D], w, D); }
    }
    if (ties && !tied) { std::printf("  no ties\n"); bad++; }

    const size_t from = 64 + size_t(n) * 4 * (D * 3 + T * (D + 2 * FP + 2 * FC)); GpuMix M(g, {D, E, T, H}, n, from); const auto m = M.put(router.m, sg.m, su.m, sd.m, sgate.data()); FloatSteps steps(g); g.work(M.at().end);
    uint32_t end = 16; auto put = [&](size_t count, const std::vector<float>* v) { const uint32_t at = end; end += uint32_t(count); if (v) std::memcpy(g.there() + size_t(at) * 4, v->data(), count * 4); return at; };
    const uint32_t px = put(x.size(), &x), po = put(outs.size(), &outs), pg = put(gate.size(), &gate), pu = put(up.size(), &up), sent = end, py = put(y.size(), nullptr), pa = put(y.size(), nullptr), pr = put(size_t(n) * T * FC, nullptr), pf = put(size_t(n) * T * FC, nullptr);
    auto list = [&](uint32_t stop) {
        std::memcpy(g.there(), &stop, 4); g.begin(stop != 0); g.up(0, size_t(sent) * 4); g.then(); steps.quantize(px, D, M.at().nc, M.at().nc - D, n, M.at().record, M.at().step_record); g.then(); M.choose(m, px, n); M.act(pg, pu, FP, n * T, F, Fmt::K6, FC, pr); M.act(pg, pu, FP, n * T, F, Fmt::BF, F, pf); g.then(); M.shared(m, n); g.then(); M.sum(n, po, py); M.sum(n, GpuMix::kNone, pa); g.then(); g.down(0, M.at().end); g.run();
    };
    list(0);
    auto got = [&](uint32_t at) { return g.back() + size_t(at) * 4; };
    same("picks", got(M.at().picks), picks.data(), picks.size()); same("shared expert", got(pa), alone.data(), y.size()); same("sum", got(py), y.data(), y.size());
    const size_t one = Gpu::input_bytes(Fmt::K6, FC); std::vector<uint8_t> want(one);
    auto record = [&](const char* what, const float* v, int len, int nc, const uint8_t* at) {
        std::vector<float> z(nc), sc(nc / 32); std::copy_n(v, len, z.begin()); std::vector<int8_t> q(nc), qp(nc); std::vector<int32_t> s16(nc / 16); K.quantize(z.data(), nc, q.data(), qp.data(), sc.data(), s16.data());
        std::vector<uint8_t> r(Gpu::input_bytes(Fmt::K6, nc)); Gpu::put_input(Fmt::K6, nc, {z.data(), q.data(), qp.data(), sc.data(), s16.data()}, r.data()); same(what, at, r.data(), r.size() / 4);
    };
    for (int i = 0; i < n * T; i++) {
        std::vector<float> v(gate.begin() + size_t(i) * FP, gate.begin() + size_t(i + 1) * FP); K.silu_mul(v.data(), &up[size_t(i) * FP], FP);
        record("activation", v.data(), F, FC, got(pr) + one * i); same("activation, floats", got(pf + uint32_t(i * F)), v.data(), F);
    }
    const std::vector<uint8_t> before(got(sent), g.back() + M.at().end); const auto other = floats(sent - 16); std::memcpy(g.there() + 64, other.data(), other.size() * 4); list(1); same("a stopped list", got(sent), before.data(), before.size() / 4);
}
int main() {
    std::string why; auto g = Gpu::open(0, 0, why); if (!g) { std::printf("%s\n", why.c_str()); return 77; }
    const Fmt K5 = Fmt::K5, K6 = Fmt::K6, B8 = Fmt::B8, BF = Fmt::BF, FF = Fmt::FF;
    struct { int D, F, H, n; Fmt f[4]; bool ties; } all[] = {{256, 128, 256, 1, {K6, K6, K6, K6}, false}, {256, 200, 200, 3, {BF, K5, B8, BF}, true}, {64, 48, 40, 3, {B8, BF, K6, K5}, false}, {64, 12, 40, 3, {BF, K6, K5, K6}, false}, {64, 48, 40, 16, {FF, B8, FF, FF}, true},
        {2048, 512, 1024, 1, {BF, K5, K5, K6}, false}, {2048, 512, 1024, 3, {K6, K6, K6, K5}, true}, {2048, 1000, 1024, 16, {B8, K5, K5, K6}, false}};
    for (auto& t : all) { const int before = bad; layer(*g, t.D, t.F, t.H, t.n, t.f, t.ties); std::printf("dim %4d, experts %4d, shared %4d, %2d tokens%s: %s\n", t.D, t.F, t.H, t.n, t.ties ? ", ties" : "", bad == before ? "same bits" : "DIFFERENT"); }
    return bad != 0;
}
