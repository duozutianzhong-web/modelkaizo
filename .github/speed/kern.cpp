// The speed of the kernels on one thread with everything in the cache, and a sum of the bits they give.
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <random>
#include "kernels.h"
#include "platform.h"
#include "vision_math.h"
using namespace mk;
static uint64_t sum_of(const void* p, size_t n) { uint64_t h = 1469598103934665603u; for (size_t i = 0; i < n; i++) h = (h ^ ((const uint8_t*)p)[i]) * 1099511628211u; return h; }
template <class F> static void time_it(const Kernels& K, const char* what, int n, double units, const void* out, size_t bytes, F f) {
    int k = 1; for (;; k *= 2) { const double t = now_s(); for (int i = 0; i < k; i++) f(); if (now_s() - t > 2e-3) break; }
    double best = 1e9; for (int r = 0; r < 9; r++) { const double t = now_s(); for (int i = 0; i < k; i++) f(); best = std::min(best, (now_s() - t) / k); }
    std::printf("KERN %s %s_%d %.5f %016llx\n", K.name, what, n, best * 1e9 / units, (unsigned long long)sum_of(out, bytes));
}
int main() {
    std::mt19937 rng(7); auto nrm = [&] { return (float(rng() % 20001) - 10000) / 4000; };
    struct { const char* name; Fmt f; uint32_t lut; } kinds[] = {{"N4-xxs", Fmt::N4, 0}, {"N4-s", Fmt::N4, 1}, {"N4-iq4", Fmt::N4, 2}, {"N4-iq2", Fmt::N4, 3}, {"S4", Fmt::S4, 3}, {"K5", Fmt::K5, 0}, {"K6", Fmt::K6, 0}, {"K2", Fmt::K2, 0}, {"T6", Fmt::T6, 0},
        {"B8", Fmt::B8, 0}, {"BF", Fmt::BF, 0}, {"FF", Fmt::FF, 0}, {"X3", Fmt::X3, 0}, {"D3", Fmt::D3, 0}, {"Y3", Fmt::Y3, 1}, {"X2", Fmt::X2, 3}};
    const int nc = 1024, G = 4, most = 16; std::vector<float> x(most * nc); for (auto& v : x) v = nrm();
    for (auto* K : supported_kernels()) {
        if (!std::strcmp(K->name, "scalar")) continue;
        Buffer qb(most * nc), pb(most * nc), sb(most * nc), ub(most * nc); std::vector<QInput> in(most);
        for (int i = 0; i < most; i++) {
            auto *q = (int8_t*)qb.p + i * nc, *qp = (int8_t*)pb.p + i * nc; float* s = (float*)(sb.p + i * nc); auto* u = (int32_t*)(ub.p + i * nc);
            K->quantize(&x[i * nc], nc, q, qp, s, u); in[i] = {&x[i * nc], q, qp, s, u};
        }
        time_it(*K, "quantize", 1, nc, qb.p, nc, [&] { K->quantize(x.data(), nc, (int8_t*)qb.p, (int8_t*)pb.p, (float*)sb.p, (int32_t*)ub.p); });
        for (auto& k : kinds) {
            const auto L = group_layout(k.f, nc); Buffer b(L.stride * (G + 1)); rng.seed(5);
            for (size_t i = 0; i + 4 <= b.n; i += 4) { const uint32_t v = rng(); std::memcpy(b.p + i, &v, 4); }
            auto halves = [&](size_t from, size_t to) { for (int g = 0; g < G; g++) for (size_t i = from; i < to; i += 2) { const uint16_t h = uint16_t(0x2000 + rng() % 0x1000); std::memcpy(b.p + g * L.stride + i, &h, 2); } };
            if (k.f == Fmt::FF) for (size_t i = 0; i < b.n / 4; i++) ((float*)b.p)[i] = nrm();
            else if (k.f == Fmt::BF) for (size_t i = 0; i < b.n / 2; i++) { const float v = nrm(); std::memcpy(b.p + 2 * i, (const char*)&v + 2, 2); }
            else if (k.f == Fmt::B8) { for (size_t i = 0; i < b.n; i++) if (b.p[i] == 128) b.p[i] = 0; halves(L.scales, L.scales + nc / 32 * 32); }
            else { halves(L.d, L.d + nc / 256 * 32); if (k.f == Fmt::K5 || k.f == Fmt::K2) halves(L.dmin, L.dmin + nc / 256 * 32); }
            QMat m; m.fmt = k.f; m.lut = k.lut; m.nr = G * 16; m.nc = nc; m.data = b.p; std::vector<float> out(most * G * 16);
            for (int n : {1, 2, 3, 4, 8, 16}) time_it(*K, k.name, n, double(n) * G * 16 * nc / 1000, out.data(), size_t(n) * G * 64, [&] { K->matmul(m, in.data(), n, out.data(), G * 16, 0, G); });
            if (const Fmt to = expanded(k.f); to != k.f) { Buffer y(group_layout(to, nc).stride); time_it(*K, (std::string(k.name) + "-expand").c_str(), 1, 16 * nc / 1000., y.p, y.n, [&] { K->expand(k.f, b.p, nc, y.p); }); }
        }
        const int n = 1024; std::vector<float> a(n), c(n), o(n); for (auto& v : a) v = nrm(); for (auto& v : c) v = nrm();
        auto fl = [&](const char* name, auto f) { time_it(*K, name, 1, n, o.data(), n * 4, f); };
        fl("rms_norm", [&] { K->rms_norm(a.data(), c.data(), n, 1e-5f, o.data()); });
        fl("silu_mul", [&] { std::memcpy(o.data(), a.data(), n * 4); K->silu_mul(o.data(), c.data(), n); });
        fl("silu", [&] { std::memcpy(o.data(), a.data(), n * 4); K->silu(o.data(), n); });
        fl("gelu_mul", [&] { std::memcpy(o.data(), a.data(), n * 4); K->gelu_mul(o.data(), c.data(), n); });
        fl("sigmoid_mul", [&] { std::memcpy(o.data(), a.data(), n * 4); K->sigmoid_mul(o.data(), c.data(), n); });
        fl("softmax", [&] { std::memcpy(o.data(), a.data(), n * 4); K->softmax(o.data(), n); });
        fl("silu_mul_clamped", [&] { std::memcpy(o.data(), a.data(), n * 4); K->silu_mul_clamped(o.data(), c.data(), 1.5f, n); });
        fl("kda_decay", [&] { std::memcpy(o.data(), a.data(), n * 4); K->kda_decay(o.data(), c.data(), -1.5f, -5.f, n); });
        fl("l2_norm", [&] { K->l2_norm(a.data(), n, 1e-5f, 0.7f, o.data()); });
        fl("gate_mean", [&] { K->gate_mean(a.data(), c.data(), 4, n / 4, o.data()); });
        fl("rope_angles", [&] { K->rope_angles(a.data(), a.data() + 256, c.data(), c.data() + 256, 256, o.data(), o.data() + 256); });
        fl("weighted_sum", [&] { K->weighted_sum(a.data(), c.data(), 4, n / 4, o.data()); });
        fl("conv4_silu", [&] { const float *h[4] = {&a[0], &a[256], &a[512], &a[768]}, *w[4] = {&c[0], &c[256], &c[512], &c[768]}; K->conv4_silu(h, w, 256, o.data()); });
        fl("join_streams", [&] { std::memcpy(o.data(), a.data(), n * 4); K->join_streams(o.data(), c.data(), c.data(), c.data() + 4, n / 4); });
        fl("add_scaled", [&] { std::memcpy(o.data(), a.data(), n * 4); K->add_scaled(o.data(), c.data(), 0.5f, n); });
        {
            const int dk = 128, dv = 128; std::vector<float> S(dk * dv), to(dk * dv), k(kGroup * dk), q(kGroup * dk), v(kGroup * dv), be(kGroup, .2f), de(kGroup, .99f), dc(kGroup * dk, .98f), del(kGroup * dv), out(kGroup * dv), tmp((5 * kGroup) * dk);
            for (auto& z : S) z = nrm() / 10; for (auto& z : k) z = nrm() / 11; for (auto& z : q) z = nrm() / 120; for (auto& z : v) z = nrm(); for (auto& z : del) z = nrm();
            for (int m : {1, 4}) {
                GdnHead h; h.S = S.data(); h.dk = dk; h.dv = dv; h.done = 4; h.n = m; h.k = k.data(); h.decay = de.data(); h.delta = del.data(); h.q = q.data(); h.v = v.data(); h.beta = be.data(); h.out = out.data(); h.tmp = tmp.data();
                time_it(*K, "gdn", m, dk * dv * m, out.data(), size_t(m) * dv * 4, [&] { K->gdn(h); });
                KdaHead d; d.S = S.data(); d.d = dk; d.done = 4; d.n = m; d.k = k.data(); d.decay = dc.data(); d.delta = del.data(); d.q = q.data(); d.v = v.data(); d.beta = be.data(); d.out = out.data(); d.tmp = tmp.data();
                time_it(*K, "kda", m, dk * dv * m, out.data(), size_t(m) * dv * 4, [&] { K->kda(d); });
            }
            time_it(*K, "gdn_fold", 1, dk * dv, to.data(), to.size() * 4, [&] { K->gdn_fold(S.data(), to.data(), dk, dv, k.data(), v.data(), de.data()); });
            time_it(*K, "kda_fold", 1, dk * dv, to.data(), to.size() * 4, [&] { K->kda_fold(S.data(), to.data(), dk, k.data(), v.data(), dc.data()); });
        }
        {
            const int dim = 256, nq = 8, nk = 64; std::vector<float> Q(nq * dim), cs(32, .8f), sn(32, .6f), p(nq * nk, .1f), vs(nk, .01f), out(nq * std::max(dim, nk)); std::vector<int8_t> kv(nk * dim); std::vector<uint16_t> h(nk * dim); std::vector<float> f(nk * dim);
            for (auto& z : Q) z = nrm(); for (auto& z : kv) z = int8_t(rng() % 255 - 127); for (auto& z : f) z = nrm(); std::vector<const int8_t*> vp; std::vector<const uint16_t*> hp; for (int i = 0; i < nk; i++) { vp.push_back(&kv[i * dim]); hp.push_back(&h[i * dim]); }
            time_it(*K, "to_half", 1, nk * dim, h.data(), h.size() * 2, [&] { K->to_half(f.data(), h.data(), nk * dim); });
            time_it(*K, "kv_scores", nq, nq * dim, out.data(), nq * 4, [&] { K->kv_scores(Q.data(), nq, dim, kv.data(), .02f, cs.data(), sn.data(), 32, out.data()); });
            time_it(*K, "kv_accum", nq, nq * dim * nk, out.data(), nq * dim * 4, [&] { std::fill(out.begin(), out.end(), 0.f); K->kv_accum(vp.data(), vs.data(), nk, p.data(), nk, nq, dim, out.data()); });
            time_it(*K, "half_scores", nq, nq * dim * nk, out.data(), nq * nk * 4, [&] { K->half_scores(Q.data(), dim, nq, dim, h.data(), nk, out.data(), nk); });
            time_it(*K, "half_mix", nq, nq * dim * nk, out.data(), nq * dim * 4, [&] { std::fill(out.begin(), out.end(), 0.f); K->half_mix(p.data(), nk, nq, hp.data(), nk, dim, out.data(), dim); });
            const int g = 32; std::vector<uint8_t> keys(g * 2048); std::vector<int8_t> qi(32 * 128); std::vector<float> ks(g * 16, .5f), sc(g * 16), qs(32, .03f); for (auto& z : keys) z = uint8_t(1 + rng() % 255); for (auto& z : qi) z = int8_t(rng() % 255 - 127);
            time_it(*K, "index_scan", 32, 32 * 128 * g * 16 / 1000., sc.data(), sc.size() * 4, [&] { K->index_scan(qi.data(), qs.data(), 32, 128, keys.data(), ks.data(), g, sc.data()); });
        }
    }
    const auto& V = vision_math(); const int rows = 24, depth = 128, w = 64; std::vector<float> A(rows * depth), P(depth * w), C(rows * w); for (auto& z : A) z = nrm(); for (auto& z : P) z = nrm();
    const Kernels& K = kernels(); if (w % V.panel && V.panel > w) return 0;
    time_it(K, "vision_multiply", 1, rows * depth * w / 1000., C.data(), C.size() * 4, [&] { V.multiply(A.data(), depth, rows, P.data(), depth, w, C.data(), w); });
    std::vector<float> t(1024), b(1024, .1f); auto vf = [&](const char* name, auto f) { time_it(K, name, 1, 1024, t.data(), 4096, [&] { std::memcpy(t.data(), A.data(), 4096); f(); }); };
    vf("vision_softmax", [&] { V.softmax(t.data(), 1024); }); vf("vision_gelu", [&] { V.gelu(t.data(), 1024); }); vf("vision_norm", [&] { V.norm(A.data(), P.data(), b.data(), 1024, 1e-6f, t.data()); });
}
