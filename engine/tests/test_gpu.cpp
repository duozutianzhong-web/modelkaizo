// The products of the graphics card against those of the scalar kernels, bit for bit; on any driver, also one that only acts as a card.
// test_gpu [MODEL.mkp]: with a model also its own matrices. Without a driver there is nothing to test (77).
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>

#include "gpu.h"
#include "kernels.h"
#include "model.h"
using namespace mk;

static int bad = 0;
static std::mt19937 rng(7);
static uint16_t some_half() { return uint16_t((rng() & 0x8000) | (rng() % 40 == 0 ? rng() % 1024 : (8 + rng() % 12) << 10 | rng() % 1024)); }  // also some without a leading one
static std::vector<uint8_t> some(Fmt f, int nr, int nc) {
    const auto L = group_layout(f, nc); std::vector<uint8_t> w(qmat_bytes(f, nr, nc) + 64); for (auto& x : w) x = uint8_t(rng());
    for (int g = 0; g < nr / kRows; g++) {
        uint8_t* p = w.data() + L.stride * g; auto halves = [&](size_t from, size_t to) { for (; from < to; from += 2) { const uint16_t h = some_half(); std::memcpy(p + from, &h, 2); } };
        if (f == Fmt::B8) halves(L.scales, L.scales + size_t(nc) / 32 * kRows * 2);
        else if (f == Fmt::BF) for (size_t i = 0; i < size_t(nc) * kRows; i++) { const uint16_t h = uint16_t((rng() & 0x8000) | (100 + rng() % 40) << 7 | rng() % 128); std::memcpy(p + i * 2, &h, 2); }
        else halves(L.d, L.stride);
    }
    return w;
}
static bool same(Gpu& g, const char* name, const QMat& m, int n) {
    const Gpu::Matrix c = g.put(m); std::vector<float> x(size_t(n) * m.nc), a(size_t(n) * m.nr), b(a); std::normal_distribution<float> d(0, 1);
    for (int i = 0; i < n; i++) { const float s = std::exp(4 * d(rng)); for (int j = 0; j < m.nc; j++) x[size_t(i) * m.nc + j] = j / 32 % 9 == 8 ? 0 : s * d(rng); }
    const size_t one = align_up(qinput_bytes(m.nc), 64), in = align_up(Gpu::input_bytes(m.fmt, m.nc), 64), out = size_t(m.nr) * 4; std::vector<uint8_t> room(one * n + 64); std::vector<QInput> q(n);
    g.work(in * n + out * n); const Kernels& K = *kernels_by_name("scalar");
    for (int i = 0; i < n; i++) {
        uint8_t* p = reinterpret_cast<uint8_t*>(align_up(reinterpret_cast<uintptr_t>(room.data()), 64)) + one * i; auto* v = reinterpret_cast<int8_t*>(p); auto* vp = v + align_up(m.nc, 64); auto* sc = reinterpret_cast<float*>(vp + align_up(m.nc, 64));
        auto* su = reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(sc) + align_up(m.nc / 32 * 4, 64)); const float* f = &x[size_t(i) * m.nc]; K.quantize(f, m.nc, v, vp, sc, su); q[i] = {f, v, vp, sc, su}; Gpu::put_input(m.fmt, m.nc, q[i], g.there() + in * i);
    }
    K.matmul(m, q.data(), n, a.data(), m.nr, 0, m.groups());
    g.begin(); g.up(0, in * n); g.then(); g.product(c, 0, in, n, in * n, out); g.then(); g.down(in * n, out * n); g.run(); std::memcpy(b.data(), g.back() + in * n, out * n);
    size_t off = 0; double worst = 0; for (size_t i = 0; i < a.size(); i++) if (std::memcmp(&a[i], &b[i], 4)) { off++; worst = std::max(worst, std::fabs(double(a[i]) - b[i]) / std::max(1e-30, std::fabs(double(a[i])))); }
    std::printf("%-28s %6d x %5d, %2d vectors, %d parts: %s", name, m.nr, m.nc, n, (int)c.part.size(), off ? "" : "same bits\n"); if (off) { std::printf("%zu of %zu differ, by %.2g at most\n", off, a.size(), worst); bad++; }
    return !off;
}
int main(int argc, char** argv) {
    std::string why; const auto all = Gpu::list(why); for (auto& i : all) std::printf("%s: kind %d, %.1f GB, %.1f free, fast integers %d\n", i.name.c_str(), i.kind, i.memory / 1e9, i.free / 1e9, i.dot);
    if (all.empty()) { std::printf("%s\n", why.c_str()); return 77; }
    for (int turn = 0; turn < 2 * (int)all.size(); turn++) {
        const int which = turn / 2; const bool plain = turn & 1; if (!plain && !all[which].dot) continue;
        std::printf("%s, %s\n", all[which].name.c_str(), plain ? "without fast integers" : "with fast integers");
        auto g = Gpu::open(which, uint64_t(3) << 30, why, plain); if (!g) { std::printf("%s\n", why.c_str()); bad++; continue; }
        for (Fmt f : {Fmt::K5, Fmt::K6, Fmt::B8, Fmt::BF}) for (int n : {1, 3, 8, 13}) { const int nr = n == 3 ? 272 : 1024, nc = n == 1 ? 256 : 2048; const auto w = some(f, nr, nc); QMat m; m.fmt = f; m.nr = nr; m.nc = nc; m.data = w.data(); same(*g, f == Fmt::K5 ? "K5" : f == Fmt::K6 ? "K6" : f == Fmt::B8 ? "B8" : "BF", m, n); }
        { std::unique_ptr<Gpu> little = Gpu::open(which, 1 << 20, why); bool full = false; const auto w = some(Fmt::B8, 2048, 2048); QMat m; m.fmt = Fmt::B8; m.nr = m.nc = 2048; m.data = w.data(); try { little->put(m); } catch (const GpuError&) { full = true; } std::printf("a card that is full says so: %s\n", full ? "ok" : "NO"); bad += !full; }
        if (argc > 1) {
            Options o; o.path = argv[1]; o.ram = 5000000000u; o.context = 4096; auto m = open_model(o);
            for (const char* n : {"blk.0.attn_qkv_gate", "blk.0.ssm_out", "blk.0.ssm_beta_alpha", "blk.0.hc_attn_down_inject", "blk.0.hc_attn_up", "blk.0.hc_ffn_down_inject", "blk.0.hc_ffn_up", "blk.0.ffn_gate_inp", "blk.0.ffn_gate_shexp", "blk.0.ffn_up_shexp", "blk.0.ffn_down_shexp", "blk.3.attn_q", "blk.3.attn_k", "blk.3.attn_v", "blk.3.attn_output", "blk.3.indexer.q_proj", "blk.3.indexer.k_proj", "output"})
                same(*g, n, m->ws->mat(std::string(n) + ".weight"), n[0] == 'o' ? 2 : 3);
        }
    }
    return bad != 0;
}
