// The n-gram part on the graphics card against Qwen4::ple's steps with the scalar kernels, bit for bit, over several passes with tokens
// taken back. Without a driver there is nothing to test (77).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>

#include "gpu_ngram.h"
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

static void passes(Gpu& g, int D, int E, Fmt fk, Fmt fv) {
    const int S = 4, W = D * S, back = GpuNgram::kBack; const float eps = 1e-6f; Some key = some(fk, W, E), value = some(fv, D, E); key.m.data = key.w.data(); value.m.data = value.w.data();
    const auto nk = floats(W), nq = floats(W), nc = floats(W), conv = floats(size_t(W) * 4); const GpuNgram::Shape shape{D, S, E, eps}; const size_t from = 64 + size_t(16) * (E + W) * 4;
    GpuNgram N(g, shape, {key.m, value.m, nk.data(), nq.data(), nc.data(), conv.data()}, 16, from); g.work(N.end()); Gpu::Block h = N.history();
    std::vector<float> all(size_t(back) * W);  // the rows of all tokens so far, after those of zeros
    auto pass = [&](int n, bool stop = false) {
        const int64_t P = int64_t(all.size() / W) - back; const auto emb = floats(size_t(n) * E); auto res = floats(size_t(n) * W, 2); const auto was = all; const uint32_t word = stop, pe = 16, pr = pe + n * E;
        std::memcpy(g.there(), &word, 4); std::memcpy(g.there() + 64, emb.data(), emb.size() * 4); std::memcpy(g.there() + size_t(pr) * 4, res.data(), res.size() * 4);
        g.begin(stop); g.up(0, size_t(pr) * 4 + res.size() * 4); g.then(); N.add(h, P, n, pe, pr); g.then(); g.down(size_t(pr) * 4, res.size() * 4); g.run(); const std::vector<uint8_t> got(g.back() + size_t(pr) * 4, g.back() + (size_t(pr) + res.size()) * 4);
        if (!stop) {
            auto k = times(key.m, emb, n); const auto v = times(value.m, emb, n); std::vector<float> o(size_t(n) * W), q(D), c(W); all.resize(all.size() + size_t(n) * W); float* fresh = all.data() + was.size();
            for (int i = 0; i < n * S; i++) {
                const int s = i % S; float *a = &k[size_t(i) * D], *to = &o[size_t(i) * D]; K.rms_norm(a, &nk[s * D], D, eps, a); K.rms_norm(&res[size_t(i) * D], &nq[s * D], D, eps, q.data()); float f = 0; for (int j = 0; j < D; j++) f += a[j] * q[j];
                f /= std::sqrt((float)D); f = std::copysign(std::sqrt(std::max(std::fabs(f), 1e-6f)), f); K.add_scaled(to, &v[size_t(i / S) * D], card_sigmoid(f), D); K.rms_norm(to, &nc[s * D], D, eps, fresh + size_t(i) * D);
            }
            for (int t = 0; t < n; t++) {
                const float *r[4], *w[4]; for (int j = 0; j < 4; j++) { r[j] = fresh + (ptrdiff_t(t) - 3 * (3 - j)) * W; w[j] = &conv[size_t(j) * W]; }
                K.conv4_silu(r, w, W, c.data()); K.add_scaled(&res[size_t(t) * W], &o[size_t(t) * W], 1, W); K.add_scaled(&res[size_t(t) * W], c.data(), 1, W);
            }
        }
        same(stop ? "streams of a stopped list" : "streams", got.data(), res.data(), res.size());
    };
    auto take_back = [&](int n) { all.resize(all.size() - size_t(n) * W); };
    auto look = [&] { std::vector<float> rows(size_t(back) * W); N.get(h, int64_t(all.size() / W) - back, rows.data()); same("history", rows.data(), &all[all.size() - rows.size()], rows.size()); };
    pass(1); look(); pass(3); take_back(2); pass(1); pass(16); take_back(16); pass(3); pass(16); look(); pass(3); take_back(16); look(); pass(16, true); look(); pass(16); pass(1); take_back(1); pass(3); look();
    Gpu::Block other = N.history(); N.put(other, int64_t(all.size() / W) - back, &all[all.size() - size_t(back) * W]); h = other; pass(3); pass(16); look();  // a conversation that comes from the PC
    all.assign(size_t(back) * W, 0); pass(3); look(); take_back(3); pass(16); look();                                                                           // and a new one where another was
}
int main() {
    std::string why; auto g = Gpu::open(0, 0, why); if (!g) { std::printf("%s\n", why.c_str()); return 77; }
    struct { int D, E; Fmt key, value; } all[] = {{64, 96, Fmt::K6, Fmt::BF}, {256, 256, Fmt::FF, Fmt::BF}, {2048, 1024, Fmt::B8, Fmt::K5}, {2048, 1000, Fmt::BF, Fmt::K6}};
    for (auto& t : all) { const int before = bad; passes(*g, t.D, t.E, t.key, t.value); std::printf("dim %4d, rows of %4d: %s\n", t.D, t.E, bad == before ? "same bits" : "DIFFERENT"); }
    return bad != 0;
}
