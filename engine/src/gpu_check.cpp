#include "gpu_check.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>

#include "gpu.h"
#include "kernels.h"
#include "pack.h"

namespace mk {
namespace {
struct Named { std::string name; QMat m; };
class Check {
public:
    explicit Check(Gpu& g) : g_(g) {}
    std::vector<uint8_t> some(Fmt f, int nr, int nc) {
        const auto L = group_layout(f, nc); std::vector<uint8_t> w(qmat_bytes(f, nr, nc)); for (size_t i = 0; i + 4 <= w.size(); i += 4) { const uint32_t v = rng_(); std::memcpy(&w[i], &v, 4); }
        auto half = [&] { return uint16_t((rng_() & 0x8000) | (rng_() % 40 == 0 ? rng_() % 1024 : (8 + rng_() % 12) << 10 | rng_() % 1024)); };  // some without a leading one
        auto brain = [&] { return uint16_t((rng_() & 0x8000) | (100 + rng_() % 40) << 7 | rng_() % 128); };
        for (int g = 0; g < nr / kRows; g++) {
            const size_t a = f == Fmt::B8 ? L.scales : Gpu::floats(f) ? 0 : L.d, e = f == Fmt::B8 ? a + size_t(nc) / 32 * kRows * 2 : L.stride;
            if (f == Fmt::FF) for (size_t i = a; i < e; i += 4) { const float v = float(int(rng_() % 20001) - 10000) / 7000; std::memcpy(&w[L.stride * g + i], &v, 4); }
            else for (size_t i = a; i < e; i += 2) { const uint16_t h = f == Fmt::BF ? brain() : half(); std::memcpy(&w[L.stride * g + i], &h, 2); }
        }
        return w;
    }
    // The groups [first, end) with n vectors on both sides.
    bool same(const std::string& name, const QMat& m, int n, int first = 0, int end = 0) {
        if (!end) end = m.groups();
        const int card = g_.put(m), nr = (end - first) * kRows; std::vector<float> a(size_t(n) * nr); const auto q = vectors(m, n); const Kernels& K = *kernels_by_name("scalar");
        K.matmul(m, q.data(), n, a.data(), nr, first, end); const size_t in = align_up(Gpu::input_bytes(m.fmt, m.nc), 64), out = size_t(nr) * 4; run(card, m, q, first, end);
        size_t off = 0; double worst = 0; const auto* b = reinterpret_cast<const float*>(g_.back() + in * n);
        for (size_t i = 0; i < a.size(); i++) if (std::memcmp(&a[i], &b[i], 4)) { off++; worst = std::max(worst, std::fabs(double(a[i]) - b[i]) / std::max(1e-30, std::fabs(double(a[i])))); }
        (void)out; std::printf("  %-28s %6d x %5d, %2d vectors: ", name.c_str(), nr, m.nc, n); if (off) std::printf("WRONG, %zu of %zu numbers differ, by %.2g of them at most\n", off, a.size(), worst); else std::printf("same bits\n");
        std::fflush(stdout); return !off;
    }
    // Milliseconds of one product; the best of several.
    double time(int card, const QMat& m, int n) { const auto q = vectors(m, n); double best = 1e9; for (int i = 0; i < 20; i++) { const double t = now_s(); run(card, m, q, 0, m.groups()); best = std::min(best, now_s() - t); } return best * 1000; }
private:
    std::vector<QInput> vectors(const QMat& m, int n) {
        x_.resize(size_t(n) * m.nc); std::normal_distribution<float> d(0, 1); for (int i = 0; i < n; i++) { const float s = std::exp(4 * d(rng_)); for (int j = 0; j < m.nc; j++) x_[size_t(i) * m.nc + j] = i % 4 == 1 || j / 32 % 9 == 8 ? 0 : s * d(rng_); }
        const size_t one = align_up(qinput_bytes(m.nc), 64); room_.reset(one * n); std::vector<QInput> q(n);
        for (int i = 0; i < n; i++) {
            uint8_t* p = room_.p + one * i; auto* v = reinterpret_cast<int8_t*>(p); auto* vp = v + align_up(m.nc, 64); auto* sc = reinterpret_cast<float*>(vp + align_up(m.nc, 64)); auto* su = reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(sc) + align_up(m.nc / 32 * 4, 64));
            const float* f = &x_[size_t(i) * m.nc]; kernels_by_name("scalar")->quantize(f, m.nc, v, vp, sc, su); q[i] = {f, v, vp, sc, su};
        }
        return q;
    }
    void run(int card, const QMat& m, const std::vector<QInput>& q, int first, int end) {
        const int n = (int)q.size(); const size_t in = align_up(Gpu::input_bytes(m.fmt, m.nc), 64), out = size_t(end - first) * kRows * 4; g_.work((in + out) * n);
        for (int i = 0; i < n; i++) Gpu::put_input(m.fmt, m.nc, q[i], g_.there() + in * i);
        g_.begin(); g_.up(0, in * n); g_.then(); g_.product(card, 0, in, n, in * n, out, first, end); g_.then(); g_.down(in * n, out * n); g_.run();
    }
    Gpu& g_; std::mt19937 rng_{7}; std::vector<float> x_; Buffer room_;
};
const char* name_of(Fmt f) { return f == Fmt::K5 ? "K5" : f == Fmt::K6 ? "K6" : f == Fmt::B8 ? "B8" : f == Fmt::BF ? "BF" : "FF"; }
QMat random_mat(Check& c, Fmt f, int nr, int nc, std::vector<uint8_t>& w) { w = c.some(f, nr, nc); QMat m; m.fmt = f; m.nr = nr; m.nc = nc; m.data = w.data(); return m; }
}  // namespace

bool check_gpu(const std::string& model, bool* none) {
    static const char* const kKinds[] = {"something else", "part of the processor", "a card of its own", "a virtual card", "a program that acts as a card"};
    std::string why; const auto all = Gpu::list(why); if (none) *none = all.empty();
    if (all.empty()) { std::printf("no graphics card can be used: %s\n", why.c_str()); return true; }
    bool good = true; auto expect = [&](bool ok) { good = good && ok; };
    for (int which = 0; which < (int)all.size(); which++) {
        const auto& i = all[which]; std::printf("%d: %s, %s, %.1f GB, %.1f GB free\n", which, i.name.c_str(), kKinds[i.kind < 0 || i.kind > 4 ? 0 : i.kind], i.memory / 1e9, i.free / 1e9);
        for (int plain = i.dot ? 0 : 1; plain < 2; plain++) try {
            auto g = Gpu::open(which, 0, why, plain); if (!g) { std::printf("  cannot be used: %s\n", why.c_str()); good = false; break; }
            std::printf(" %s fast integer products\n", plain ? "without" : "with"); Check c(*g); std::vector<uint8_t> w;
            for (Fmt f : {Fmt::K5, Fmt::K6, Fmt::B8, Fmt::BF, Fmt::FF}) for (int n : {1, 3, 8, 13}) { const QMat m = random_mat(c, f, n == 3 ? 272 : 1024, n == 1 ? 256 : 2048, w); expect(c.same(name_of(f), m, n)); if (n == 3) expect(c.same(name_of(f), m, n, 5, 11)); }
            for (Fmt f : {Fmt::K6, Fmt::B8, Fmt::BF, Fmt::FF}) {  // nothing but -0 to add up: the kernels start at 0, so the sum is 0
                const QMat m = random_mat(c, f, 16, 256, w); const auto L = group_layout(f, m.nc); if (f == Fmt::K6) std::memset(&w[L.scales], 0xff, L.d - L.scales);
                for (size_t i = f == Fmt::B8 ? L.scales + 1 : f == Fmt::K6 ? L.stride : f == Fmt::FF ? 3 : 1; i < L.stride; i += f == Fmt::FF ? 4 : 2) w[i] |= 0x80;
                expect(c.same(std::string(name_of(f)) + ", all below 0", m, 2));
            }
            if (!model.empty()) {
                File file; file.open(model); const PackDir d = read_pack_dir(file); std::string last;
                for (const char* layer : {"blk.0.", "blk.3.", ""}) for (auto& [n, x] : d.mats) {
                    if (!Gpu::takes(x.fmt) || (*layer ? n.rfind(layer, 0) != 0 : n.rfind("blk.", 0) == 0) || g->left() < x.bytes * 2) continue;
                    std::vector<uint8_t> v(x.bytes); file.read_at(v.data(), x.bytes, x.off); QMat m; m.fmt = x.fmt; m.nr = x.nr; m.nc = x.nc; m.data = v.data(); expect(c.same(n, m, x.bytes > 100000000 ? 1 : 3));
                }
            }
            { const QMat m = random_mat(c, Fmt::BF, 16, 256, w); std::printf("  there and back: %.3f ms\n", c.time(g->put(m), m, 1)); }
            for (Fmt f : {Fmt::K5, Fmt::K6, Fmt::B8}) {
                const QMat m = random_mat(c, f, 12288, 2048, w); const int card = g->put(m); const double mb = qmat_bytes(f, m.nr, m.nc) / 1e6; std::printf("  %s, %.0f MB:", name_of(f), mb);
                for (int n : {1, 2, 4, 8}) { const double t = c.time(card, m, n); std::printf("  %d vectors %.2f ms (%.0f GB/s)", n, t, mb / t); }
                std::printf("\n");
            }
        } catch (const GpuError& e) { std::printf("  %s\n", e.what()); good = false; }
    }
    std::printf(good ? "everything is right\n" : "SOMETHING IS WRONG\n"); return good;
}

}  // namespace mk
