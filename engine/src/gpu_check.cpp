#include "gpu_check.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>

#include "card_math.h"
#include "gpu.h"
#include "gpu_float.h"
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
            if (f == Fmt::M4) { for (size_t i = L.scales; i < L.d; i++) w[L.stride * g + i] = uint8_t(rng_() % 40 ? 100 + rng_() % 40 : 0); continue; }
            const bool whole = f == Fmt::B8 || f == Fmt::Q4; const size_t a = whole ? L.scales : Gpu::floats(f) ? 0 : L.d, e = whole ? a + size_t(nc) / 32 * kRows * 2 : L.stride;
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
    // Quotients, roots, exp and log1p, which Vulkan leaves open: as the passes of Qwen4 use them.
    bool numbers() {  // word 0 of the room stays 0, else the steps do nothing
        constexpr int H = 32, D = 128, n = 256; const int B = 2 * H, words = 16 + n * (B + 2 * H + 3 * H * D); const Kernels& K = *kernels_by_name("scalar"); FloatSteps steps(g_); size_t wrong[3] = {};
        std::normal_distribution<float> d(0, 1); std::vector<float> stay(2 * H + D); for (int i = 0; i < 2 * H + D; i++) stay[i] = i < H ? -0.01f - std::fabs(d(rng_)) : d(rng_);
        const Gpu::Block b = g_.room(stay.size() * 4); g_.write(b, stay.data(), stay.size() * 4); g_.work(size_t(words) * 4); const uint32_t ba = 16, beta = ba + n * B, decay = beta + n * H, x = decay + n * H, gate = x + n * H * D, to = gate + n * H * D;
        for (int round = 0; round < 8; round++) {
            auto* in = reinterpret_cast<float*>(g_.there()); for (uint32_t i = 0; i < to; i++) if (i < ba) in[i] = 0; else { const float size = i < beta ? 8.0f : i >= gate ? 5.0f : std::exp2(float(int(i / D % 41) - 20)); in[i] = size * d(rng_); }
            const std::vector<float> had(in, in + to); g_.begin(); g_.up(0, size_t(to) * 4); g_.then(); steps.paces(ba, B, H, b, {b.arena, b.at + H}, n, beta, decay); steps.gated(x, gate, H * D, {b.arena, b.at + 2 * H}, H, D, n, 1e-6f, to); g_.then(); g_.down(0, size_t(words) * 4); g_.run();
            const float* got = reinterpret_cast<const float*>(g_.back()); float want[D];
            for (int t = 0; t < n; t++) for (int h = 0; h < H; h++) {
                const float *v = &had[ba + size_t(t) * B], e[2] = {card_sigmoid(v[h]), card_decay(v[H + h] + stay[H + h], stay[h])}; const size_t i = size_t(t) * H + h; for (int k = 0; k < 2; k++) wrong[k] += std::isnormal(e[k]) && std::memcmp(&e[k], &got[(k ? decay : beta) + i], 4);
                K.rms_norm(&had[x + i * D], &stay[2 * H], D, 1e-6f, want); K.sigmoid_mul(want, &had[gate + i * D], D); for (int j = 0; j < D; j++) wrong[2] += std::isnormal(want[j]) && std::memcmp(&want[j], &got[to + i * D + j], 4);
            }
        }
        const char* const names[] = {"sigmoid", "decay", "quotients and roots"}; for (int k = 0; k < 3; k++) { std::printf("  %s: ", names[k]); if (wrong[k]) std::printf("WRONG, %zu of %d\n", wrong[k], 8 * n * H * (k == 2 ? D : 1)); else std::printf("same bits\n"); }
        return !wrong[0] && !wrong[1] && !wrong[2];
    }
    // Milliseconds of one product; the best of several: of 20, or of as many as fit into a fifth of a second (a program that acts as a card needs seconds for one).
    double time(int card, const QMat& m, int n) {
        const auto q = vectors(m, n); double best = 1e9; const double from = now_s();
        for (int i = 0; i < 20 && (i < 2 || now_s() - from < 0.2); i++) { const double t = now_s(); run(card, m, q, 0, m.groups()); best = std::min(best, now_s() - t); }
        return best * 1000;
    }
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
const char* name_of(Fmt f) { return f == Fmt::K5 ? "K5" : f == Fmt::K6 ? "K6" : f == Fmt::B8 ? "B8" : f == Fmt::Q4 ? "Q4" : f == Fmt::K4 ? "K4" : f == Fmt::M4 ? "M4" : f == Fmt::BF ? "BF" : f == Fmt::FF ? "FF" : f == Fmt::N4 ? "N4" : f == Fmt::X2 ? "X2" : f == Fmt::S4 ? "S4" : f == Fmt::K2 ? "K2" : f == Fmt::D3 ? "D3" : f == Fmt::Y3 ? "Y3" : f == Fmt::X1 ? "X1" : f == Fmt::K3 ? "K3" : "Y2"; }
QMat random_mat(Check& c, Fmt f, int nr, int nc, std::vector<uint8_t>& w) { w = c.some(f, nr, nc); QMat m; m.fmt = f; m.lut = f == Fmt::M4 ? LUT_MX : f == Fmt::N4 ? LUT_IQ4 : f == Fmt::Y3 ? LUT_IQ3S : two_bit_book(f) || f == Fmt::S4 ? LUT_IQ2 : LUT_IQ3XXS; m.nr = nr; m.nc = nc; m.data = w.data(); return m; }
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
            std::printf(" %s fast integer products\n", plain ? "without" : "with"); Check c(*g); std::vector<uint8_t> w; expect(c.numbers());
            for (Fmt f : {Fmt::K5, Fmt::K4, Fmt::K6, Fmt::B8, Fmt::Q4, Fmt::M4, Fmt::N4, Fmt::X2, Fmt::S4, Fmt::K2, Fmt::D3, Fmt::Y3, Fmt::X1, Fmt::K3, Fmt::Y2, Fmt::BF, Fmt::FF}) for (int n : {1, 3, 13, 17}) { const QMat m = random_mat(c, f, n == 3 ? 272 : 1024, n == 1 ? 256 : 2048, w); expect(c.same(name_of(f), m, n)); if (n == 3) expect(c.same(name_of(f), m, n, 5, 11)); }
            for (Fmt f : {Fmt::K6, Fmt::B8, Fmt::BF, Fmt::FF}) {  // nothing but -0 to add up: the kernels start at 0, so the sum is 0
                const QMat m = random_mat(c, f, 16, 256, w); const auto L = group_layout(f, m.nc); if (f == Fmt::K6) std::memset(&w[L.scales], 0xff, L.d - L.scales);
                for (size_t i = f == Fmt::B8 ? L.scales + 1 : f == Fmt::K6 ? L.stride : f == Fmt::FF ? 3 : 1; i < L.stride; i += f == Fmt::FF ? 4 : 2) w[i] |= 0x80;
                expect(c.same(std::string(name_of(f)) + ", all below 0", m, 2));
            }
            if (!model.empty()) {
                File file; file.open(model); const PackDir d = read_pack_dir(file); std::string last;
                for (const char* layer : {"blk.0.", "blk.3.", ""}) for (auto& [n, x] : d.mats) {
                    if (!Gpu::takes(x.fmt) || (*layer ? n.rfind(layer, 0) != 0 : n.rfind("blk.", 0) == 0) || g->left() < x.bytes * 2) continue;
                    std::vector<uint8_t> v(x.bytes); file.read_at(v.data(), x.bytes, x.off); QMat m; m.fmt = x.fmt; m.lut = x.lut; m.nr = x.nr; m.nc = x.nc; m.data = v.data(); expect(c.same(n, m, x.bytes > 100000000 ? 1 : 3));
                }
            }
            { const QMat m = random_mat(c, Fmt::BF, 16, 256, w); std::printf("  there and back: %.3f ms\n", c.time(g->put(m), m, 1)); }
            for (Fmt f : {Fmt::K5, Fmt::K4, Fmt::K6, Fmt::B8, Fmt::Q4, Fmt::M4, Fmt::N4, Fmt::X2, Fmt::S4, Fmt::K2, Fmt::D3, Fmt::Y3, Fmt::X1, Fmt::K3, Fmt::Y2}) {
                const QMat m = random_mat(c, f, 12288, 2048, w); const int card = g->put(m); const double mb = qmat_bytes(f, m.nr, m.nc) / 1e6; std::printf("  %s, %.0f MB:", name_of(f), mb);
                for (int n : {1, 2, 4, 8}) { const double t = c.time(card, m, n); std::printf("  %d vectors %.2f ms (%.0f GB/s)", n, t, mb / t); }
                std::printf("\n");
            }
        } catch (const GpuError& e) { std::printf("  %s\n", e.what()); good = false; }
    }
    std::printf(good ? "everything is right\n" : "SOMETHING IS WRONG\n"); return good;
}

}  // namespace mk
