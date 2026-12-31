// Every layout and instruction set against plain decoding of the same random GGUF blocks.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>

#include "iq_tables.h"
#include "kernels.h"

using namespace mk;
static int failures = 0;
static void check(bool ok, const char* what, const char* isa, double err) {
    if (!ok) failures++;
    std::printf("%-4s %-22s %-8s err=%.3g\n", ok ? "ok" : "FAIL", what, isa, err);
}
static std::mt19937 rng(7);
static float nrm() { static std::normal_distribution<float> d; return d(rng); }

// One number for the bits of everything a set of kernels computes from fixed inputs. It has to be the same with every compiler; only a
// deliberate change of what a kernel computes changes it.
static uint64_t bits_of(const Kernels& K) {
    std::mt19937 raw(5); auto num = [&] { return (float(raw() % 20001) - 10000) / 4000; };  // the library's distributions differ
    auto many = [&](size_t n, float by = 1) { std::vector<float> v(n); for (auto& x : v) x = num() * by; return v; };
    uint64_t sum = 14695981039346656037u; auto add = [&](const auto& v) { const auto* p = (const uint8_t*)v.data(); for (size_t i = 0; i < v.size() * sizeof v[0]; i++) sum = (sum ^ p[i]) * 1099511628211u; };
    const int nc = 512, N = 16, n = 256; const auto x = many(N * nc), a = many(4 * n), b = many(4 * n);
    std::vector<int8_t> q(N * nc), qp(q); std::vector<float> scale(N * nc / 32); std::vector<int32_t> sums(N * nc / 16); std::vector<QInput> in(N);
    for (int i = 0; i < N; i++) { in[i] = {&x[i * nc], &q[i * nc], &qp[i * nc], &scale[i * nc / 32], &sums[i * nc / 16]}; K.quantize(&x[i * nc], nc, &q[i * nc], &qp[i * nc], &scale[i * nc / 32], &sums[i * nc / 16]); }
    add(q); add(qp); add(scale); add(sums);
    for (auto [f, lut] : {FmtChoice{Fmt::X3, 0}, {Fmt::N4, 0}, {Fmt::N4, 1}, {Fmt::N4, 2}, {Fmt::N4, 3}, {Fmt::K5, 0}, {Fmt::K6, 0}, {Fmt::B8, 0}, {Fmt::BF, 0}, {Fmt::FF, 0}, {Fmt::T6, 0}, {Fmt::X2, 3}, {Fmt::S4, 3}, {Fmt::K2, 0}, {Fmt::D3, 0}, {Fmt::Y3, 1}, {Fmt::M4, LUT_MX}, {Fmt::X1, 3}, {Fmt::K3, 0}, {Fmt::Y2, 3}, {Fmt::P8, 0}, {Fmt::H8, 0}}) {
        const auto L = group_layout(f, nc); Buffer w(L.stride * 2); for (size_t i = 0; i < w.n; i++) if ((w.p[i] = uint8_t(raw())) == 128 && f == Fmt::B8) w.p[i] = 0;
        auto put = [&](size_t from, size_t bytes, int size) { for (int g = 0; g < 2; g++) for (size_t i = 0; i < bytes; i += size) { const float v = num(); const uint16_t h = float_to_half(v / 100); std::memcpy(w.p + g * L.stride + from + i, size == 4 ? (const char*)&v : f == Fmt::BF ? (const char*)&v + 2 : (const char*)&h, size); } };
        if (f == Fmt::BF || f == Fmt::FF) put(0, L.stride, f == Fmt::FF ? 4 : 2); else if (f == Fmt::B8 || f == Fmt::P8 || f == Fmt::H8) put(L.scales, nc, 2); else if (f == Fmt::M4) { for (int g = 0; g < 2; g++) for (size_t i = L.scales; i < L.d; i++) { uint8_t& e = w.p[g * L.stride + i]; e = uint8_t(112 + e % 16); } } else { put(L.d, nc / 8, 2); if (f == Fmt::K5 || f == Fmt::K2) put(L.dmin, nc / 8, 2); }
        QMat m; m.fmt = f; m.lut = lut; m.nr = 32; m.nc = nc; m.data = w.p; for (int k : {1, 2, 3, 4, 8, 16}) { std::vector<float> out(k * 32); K.matmul(m, in.data(), k, out.data(), 32, 0, 2); add(out); }
    }
    std::vector<float> o(4 * n); auto next = [&] { add(o); o = a; };
    K.rms_norm(a.data(), b.data(), n, 1e-5f, o.data()); next(); K.l2_norm(a.data(), n, 1e-5f, 0.7f, o.data()); next(); K.silu(o.data(), n); next(); K.silu_mul(o.data(), b.data(), n); next(); K.gelu_mul(o.data(), b.data(), n); next();
    K.sigmoid_mul(o.data(), b.data(), n); next(); K.softmax(o.data(), n); next(); K.add_scaled(o.data(), b.data(), 0.7f, n); next(); K.silu_mul_clamped(o.data(), b.data(), 1.5f, n); next(); K.kda_decay(o.data(), b.data(), -1.5f, -5, n); next();
    K.gate_mean(a.data(), b.data(), 4, n, o.data()); next(); K.weighted_sum(a.data(), b.data(), 4, n, o.data()); next(); K.join_streams(o.data(), b.data(), b.data(), b.data() + 4, n); next(); K.rope_angles(&a[0], &a[n], &b[0], &b[n], n, &o[0], &o[n]); next();
    const float *h[4] = {&a[0], &a[n], &a[2 * n], &a[3 * n]}, *w[4] = {&b[0], &b[n], &b[2 * n], &b[3 * n]}; K.conv4_silu(h, w, n, o.data()); next();
    const int d = 64, had = 4, now = 3; const auto S = many(d * d, .1f), k = many(kGroup * d, .1f), v = many(kGroup * d), beta = many(kGroup, .1f); auto decay = many(kGroup * d, .01f), delta = many(kGroup * d), tmp = many(5 * kGroup * d), to = S; for (auto& z : decay) z += 0.97f;
    GdnHead g; g.S = S.data(); g.dk = g.dv = d; g.done = had; g.n = now; g.k = k.data(); g.decay = decay.data(); g.delta = delta.data(); g.q = v.data(); g.v = v.data(); g.beta = beta.data(); g.out = o.data(); g.tmp = tmp.data(); K.gdn(g); next();
    KdaHead c; c.S = S.data(); c.d = d; c.done = had; c.n = now; c.k = k.data(); c.decay = decay.data(); c.delta = delta.data(); c.q = v.data(); c.v = v.data(); c.beta = beta.data(); c.out = o.data(); c.tmp = tmp.data(); K.kda(c); next();
    K.gdn_fold(S.data(), to.data(), d, d, k.data(), v.data(), decay.data()); add(to); K.kda_fold(S.data(), to.data(), d, k.data(), v.data(), decay.data()); add(to); add(delta);
    std::vector<int8_t> kv(8 * n); for (auto& z : kv) z = int8_t(raw() % 255 - 127); std::vector<float> key(n), val(8 * n); const float *one = key.data(), *rows[8]; for (int i = 0; i < 8; i++) { rows[i] = &val[i * n]; K.kv_floats(&kv[i * n], b[i], nullptr, nullptr, 0, n, &val[i * n]); }
    K.kv_floats(kv.data(), .02f, &b[0], &b[n], 32, n, key.data()); K.kv_scores(a.data(), 4, n, &one, 1, o.data(), 1); next(); K.kv_accum(rows, 7, a.data(), 8, 4, n, o.data()); next();
    std::vector<uint16_t> half(4 * n); K.to_half(a.data(), half.data(), 4 * n); add(half); const uint16_t* hv[8]; for (int i = 0; i < 8; i++) hv[i] = &half[i % 4 * n];
    K.half_scores(b.data(), n, 4, n, half.data(), 4, o.data(), n); next(); K.half_mix(b.data(), 8, 4, hv, 8, n, o.data(), n); next();
    std::vector<uint8_t> keys(2 * 2048); for (auto& z : keys) z = uint8_t(1 + raw() % 255); K.index_scan(q.data(), a.data(), 8, 128, keys.data(), b.data(), 2, o.data()); next();
    return sum;
}

int main() {
    const struct { const char* isa; uint64_t bits; } right[] = {{"avx512", 4332946121310426635u}, {"avxvnni", 3572618934955566709u}, {"avx2", 3572618934955566709u}, {"scalar", 5839453722754937499u}};
    for (auto* K : supported_kernels()) for (auto& r : right) if (!std::strcmp(r.isa, K->name)) { const uint64_t got = bits_of(*K); check(got == r.bits, ("the same bits: " + std::to_string(got)).c_str(), K->name, 0); }
    {   // a table in Q5_1: step 1/2, least -3, the codes 0 to 31 in order; the fifth bits stand by themselves
        uint8_t b[24] = {0x00, 0x38, 0x00, 0xc2, 0, 0, 0xff, 0xff}; for (int i = 0; i < 16; i++) b[8 + i] = uint8_t(i * 17);
        float y[32]; dequant_row(G_Q5_1, b, y, 32); bool same = true; for (int i = 0; i < 32; i++) same = same && y[i] == 0.5f * i - 3; check(same, "rows of a table in Q5_1", "", 0);
    }
    const uint32_t types[] = {G_IQ3_XXS, G_IQ3_S, G_IQ4_XS, G_Q4_K, G_Q5_K, G_Q6_K, G_Q8_0, G_Q4_0, G_MXFP4, G_Q5_0, G_IQ4_NL, G_Q3_K, G_IQ2_XXS, G_IQ2_XS, G_IQ2_S, G_Q2_K, G_BF16};
    const int nr = 40, nc = 512, n = kMost + 1;  // 40 rows: the last group is half padding
    for (Dense how : {Dense::NO, Dense::EXPERT, Dense::ALL}) for (uint32_t t : types) {
        const bool dense = how != Dense::NO; if (dense && choose_format(t, how).fmt == choose_format(t, Dense(int(how) - 1)).fmt) continue;
        auto ti = gtype_info(t); size_t rb = size_t(nc / ti.block) * ti.bytes;
        std::vector<uint8_t> raw(rb * nr); for (auto& b : raw) b = (uint8_t)rng();
        auto half_at = [&](size_t off, float v) { uint16_t h = float_to_half(v); std::memcpy(&raw[off], &h, 2); };
        for (int r = 0; r < nr; r++) for (int b = 0; b < nc / ti.block; b++) {
            size_t o = r * rb + size_t(b) * ti.bytes; float v = 0.001f + 0.01f * std::fabs(nrm());
            if (t == G_BF16) { float f = nrm(); std::memcpy(&raw[o], (char*)&f + 2, 2); }
            else if (t == G_MXFP4) raw[o] = uint8_t(rng() % 20 ? 112 + rng() % 16 : 0);
            else if (t == G_Q6_K) half_at(o + 208, v); else if (t == G_Q3_K) half_at(o + 108, v); else if (t == G_Q2_K) { half_at(o + 80, v); half_at(o + 82, v); }
            else half_at(o, v);
            if (t == G_Q4_K || t == G_Q5_K) half_at(o + 2, v * 3);
            if (t == G_Q8_0) for (int i = 2; i < 34; i++) if (raw[o + i] == 128) raw[o + i] = 0;
        }
        if (t == G_IQ2_XXS) for (int i = 0; i < 4; i++) for (int k = 0; k < 8; k++) {  // the entry and the signs with which the sums of the largest inputs come out largest
            int entry = 0; for (int e = 1; e < 256; e++) { auto size = [](int e) { int s = 0; for (int j = 0; j < 8; j++) s += kMagIQ2[(kGridIQ2XXS[e] >> (2 * j)) & 3]; return s; }; if (size(e) > size(entry)) entry = e; }
            uint8_t* q = &raw[size_t(i) * rb + 2 + 8 * k]; std::memset(q, entry, 4); std::memset(q + 4, i % 2 ? 0xFF : 0, 4);
        }
        std::vector<float> ref(size_t(nr) * nc);
        for (int r = 0; r < nr; r++) dequant_row(t, &raw[r * rb], &ref[size_t(r) * nc], nc);

        auto ch = choose_format(t, how); QMat m; m.fmt = ch.fmt; m.lut = ch.lut; m.nr = 48; m.nc = nc;
        Buffer packed(qmat_bytes(ch.fmt, nr, nc)); m.data = packed.p; size_t st = group_layout(ch.fmt, nc).stride;
        for (int g = 0; g < 3; g++) pack_group(t, &raw[g * 16 * rb], rb, std::min(16, nr - g * 16), nc, packed.p + st * g, how);
        std::vector<float> dec(size_t(16) * nc); double e = 0;
        for (int g = 0; g < 3; g++) { decode_group(m, g, dec.data()); for (int r = 0; r < 16; r++) for (int c = 0; c < nc; c++)
            e = std::max(e, (double)std::fabs(dec[r * nc + c] - (g * 16 + r < nr ? ref[size_t(g * 16 + r) * nc + c] : 0))); }
        check(e < 1e-6, dense ? "dense repack is lossless" : "repack is lossless", gtype_name(t), e);

        std::vector<QMat> mats{m}; Buffer ex;
        if (const Fmt to = expanded(ch.fmt); to != ch.fmt) {
            QMat x = m; x.fmt = to; ex.reset(qmat_bytes(to, nr, nc)); x.data = ex.p;
            for (int g = 0; g < 3; g++) expand_group(ch.fmt, packed.p + st * g, nc, ex.p + group_layout(to, nc).stride * g);
            mats.push_back(x);
            for (auto* K : supported_kernels()) {
                Buffer y(ex.n); for (int g = 0; g < 3; g++) K->expand(ch.fmt, packed.p + st * g, nc, y.p + group_layout(to, nc).stride * g);
                check(!std::memcmp(y.p, ex.p, qmat_bytes(to, nr, nc)), "expansion is the same", K->name, 0);
            }
        }
        if (ch.fmt == Fmt::Q4) {  // the same weights in B8
            const size_t wide = size_t(nc / 32) * 34; std::vector<uint8_t> b(wide * nr); QMat x = m; x.fmt = Fmt::B8; ex.reset(qmat_bytes(x.fmt, nr, nc)); x.data = ex.p;
            for (int i = 0; i < nr * nc / 32; i++) { const uint8_t* f = &raw[size_t(i) * ti.bytes]; uint8_t* to = &b[size_t(i) * 34]; std::memcpy(to, f, 2); for (int k = 0; k < 32; k++) to[2 + k] = uint8_t(((f[2 + k % 16] >> (k / 16 * 4)) & 15) - 8); }
            for (int g = 0; g < 3; g++) pack_group(G_Q8_0, &b[g * 16 * wide], wide, std::min(16, nr - g * 16), nc, ex.p + group_layout(x.fmt, nc).stride * g);
            mats.push_back(x);
        }
        if (ch.fmt == Fmt::K4) {  // the same in K5, with no fifth bit set
            QMat x = m; x.fmt = Fmt::K5; const auto A = group_layout(Fmt::K4, nc), B = group_layout(Fmt::K5, nc); ex.reset(qmat_bytes(x.fmt, nr, nc)); x.data = ex.p;
            for (int g = 0; g < 3; g++) { std::memcpy(ex.p + B.stride * g, packed.p + st * g, A.extra); std::memcpy(ex.p + B.stride * g + B.scales, packed.p + st * g + A.scales, A.dmin + size_t(nc) / 8 - A.scales); }
            mats.push_back(x);
        }
        if (ch.fmt == Fmt::K6) { QMat x = m; x.fmt = Fmt::T6; mats.push_back(x); }
        if (ch.fmt == Fmt::B8) { QMat x = m; x.fmt = Fmt::P8; ex.reset(qmat_bytes(x.fmt, nr, nc)); std::memcpy(ex.p, packed.p, st * 3); for (int g = 0; g < 3; g++) split_group(ex.p + st * g, nc); x.data = ex.p; mats.push_back(x); x.fmt = Fmt::H8; mats.push_back(x); }
        if (ch.fmt == Fmt::BF) { QMat x = m; x.fmt = Fmt::FF; ex.reset(qmat_bytes(Fmt::FF, nr, nc)); x.data = ex.p; for (int g = 0; g < 3; g++) { decode_group(m, g, dec.data()); for (int r = 0; r < 16; r++) for (int c = 0; c < nc; c++) x.data ? void(std::memcpy(ex.p + (size_t(g) * nc * 16 + c * 16 + r) * 4, &dec[size_t(r) * nc + c], 4)) : void(); } mats.push_back(x); }
        std::vector<float> x(size_t(n) * nc); for (auto& v : x) v = nrm(); std::fill(x.end() - nc, x.end(), 1.f);
        std::vector<float> compact;
        for (auto* K : supported_kernels()) for (auto& mm : mats) {
            std::vector<int8_t> q(x.size()), qp(x.size()); std::vector<float> sc(x.size() / 32); std::vector<int32_t> su(x.size() / 16);
            std::vector<QInput> in(n);
            for (int i = 0; i < n; i++) {
                K->quantize(&x[i * nc], nc, &q[i * nc], &qp[i * nc], &sc[i * nc / 32], &su[i * nc / 16]);
                in[i] = {&x[i * nc], &q[i * nc], &qp[i * nc], &sc[i * nc / 32], &su[i * nc / 16]};
            }
            std::vector<float> out(size_t(n) * 48); K->matmul(mm, in.data(), n, out.data(), 48, 0, 3);
            double err = 0, mag = 0;
            for (int i = 0; i < n; i++) for (int r = 0; r < 48; r++) {
                double want = 0;  // exact product with the quantised input, so only float rounding may differ
                if (r % 16 == 0) decode_group(mm, r / 16, dec.data());
                if (r < nr) for (int c = 0; c < nc; c++) want += (double)dec[size_t(r % 16) * nc + c] * (mm.fmt == Fmt::BF || mm.fmt == Fmt::FF ? x[i * nc + c] : q[i * nc + c] * sc[(i * nc + c) / 32]);
                err = std::max(err, std::fabs(want - out[i * 48 + r])); mag = std::max(mag, std::fabs(want));
            }
            std::string w = std::string("matmul ") + gtype_name(t) + (dense ? " dense" : "") + (&mm == &mats[0] ? "" : mm.fmt == Fmt::T6 || mm.fmt == Fmt::H8 ? " top bits" : mm.fmt == Fmt::FF ? " as float" : " expanded");
            check(err < 2e-6 * mag + 1e-6, w.c_str(), K->name, err / mag);
            std::vector<float> some(out.size()); double off = 0;  // the same down to the last bit, however many inputs are worked on together
            for (int k = 1; k < n; k += k < 17 ? 1 : k < 25 ? 8 : k < 60 ? 35 : 1) { K->matmul(mm, &in[n - k], k, some.data(), 48, 0, 3); for (int i = 0; i < k * 48; i++) off += std::memcmp(&some[i], &out[(n - k) * 48 + i], 4) != 0; }
            if (off) check(false, (w + ", other batches").c_str(), K->name, off);
            if (&mm == &mats[0]) compact = out;
            else if (mm.fmt == expanded(ch.fmt) || ch.fmt == Fmt::Q4 || ch.fmt == Fmt::K4 || mm.fmt == Fmt::P8) check(!std::memcmp(compact.data(), out.data(), out.size() * 4), (w + " = compact").c_str(), K->name, 0);  // which of the two is in RAM depends on the budget
        }
    }

    // Gated delta rule: batched with deferred updates vs. the token-by-token definition.
    const int dk = 128, dv = 128, T = 38;
    std::vector<float> k(T * dk), q(T * dk), v(T * dv), be(T), de(T), S0(dk * dv);
    for (auto& a : S0) a = nrm();
    for (int t = 0; t < T; t++) {
        for (int j = 0; j < dk; j++) { k[t * dk + j] = nrm() / 11; q[t * dk + j] = nrm() / 120; }
        for (int j = 0; j < dv; j++) v[t * dv + j] = nrm();
        be[t] = 0.1f + 0.02f * t; de[t] = 1 - 0.005f * t;
    }
    std::vector<double> S(S0.begin(), S0.end()), want(T * dv);
    for (int t = 0; t < T; t++) for (int j = 0; j < dv; j++) {
        double mem = 0; for (int r = 0; r < dk; r++) { S[r * dv + j] *= de[t]; mem += S[r * dv + j] * k[t * dk + r]; }
        double d = (v[t * dv + j] - mem) * be[t], o = 0;
        for (int r = 0; r < dk; r++) { S[r * dv + j] += k[t * dk + r] * d; o += S[r * dv + j] * q[t * dk + r]; }
        want[t * dv + j] = o;
    }
    for (auto* K : supported_kernels()) {
        auto run = [&](std::vector<int> steps) {
            std::vector<float> St(S0), next(S0), out(T * dv), del(T * dv), tmp(2 * T * dv); int at = 0;
            for (int step : steps) for (int left = step; left > 0;) {
                const int g = at / kGroup * kGroup, done = at - g, m = std::min(left, kGroup - done);
                if (!done && at) { K->gdn_fold(St.data(), next.data(), dk, dv, &k[(g - kGroup) * dk], &del[(g - kGroup) * dv], &de[g - kGroup]); St.swap(next); }
                GdnHead a; a.S = St.data(); a.dk = dk; a.dv = dv; a.done = done; a.n = m; a.k = &k[g * dk]; a.decay = &de[g]; a.delta = &del[g * dv];
                a.q = &q[at * dk]; a.v = &v[at * dv]; a.beta = &be[at]; a.out = &out[at * dv]; a.tmp = tmp.data(); K->gdn(a); at += m; left -= m;
            }
            return out;
        };
        auto out = run({1, 4, 14, 19}), same = run(std::vector<int>(T, 1));
        double e = 0; for (int i = 0; i < T * dv; i++) e = std::max(e, std::fabs(out[i] - want[i]));
        check(e < 1e-5, "gated delta rule", K->name, e); check(out == same, "gated delta rule, batched = one by one", K->name, 0);
    }

    // The delta rule with a decay per key channel.
    const int d = 128; std::vector<float> dc(T * d); for (auto& a : dc) a = 1 - 0.2f * std::min(1.0f, std::fabs(nrm()));
    S.assign(S0.begin(), S0.end());
    for (int t = 0; t < T; t++) for (int j = 0; j < d; j++) {
        double mem = 0; for (int r = 0; r < d; r++) { S[r * d + j] *= dc[t * d + r]; mem += S[r * d + j] * k[t * d + r]; }
        const double u = (v[t * d + j] - mem) * be[t]; double o = 0;
        for (int r = 0; r < d; r++) { S[r * d + j] += k[t * d + r] * u; o += S[r * d + j] * q[t * d + r]; }
        want[t * d + j] = o;
    }
    for (auto* K : supported_kernels()) {
        auto run = [&](std::vector<int> steps) {
            std::vector<float> St(S0), next(S0), out(T * d), del(T * d), tmp((4 * kGroup + kGroup) * d); int at = 0;
            for (int step : steps) for (int left = step; left > 0;) {
                const int g = at / kGroup * kGroup, done = at - g, m = std::min(left, kGroup - done);
                if (!done && at) { K->kda_fold(St.data(), next.data(), d, &k[(g - kGroup) * d], &del[(g - kGroup) * d], &dc[(g - kGroup) * d]); St.swap(next); }
                KdaHead a; a.S = St.data(); a.d = d; a.done = done; a.n = m; a.k = &k[g * d]; a.decay = &dc[g * d]; a.delta = &del[g * d];
                a.q = &q[at * d]; a.v = &v[at * d]; a.beta = &be[at]; a.out = &out[at * d]; a.tmp = tmp.data(); K->kda(a); at += m; left -= m;
            }
            return out;
        };
        auto out = run({1, 4, 14, 19}), same = run(std::vector<int>(T, 1));
        double e = 0; for (int i = 0; i < T * d; i++) e = std::max(e, std::fabs(out[i] - want[i]));
        check(e < 1e-5, "channel-wise delta rule", K->name, e); check(out == same, "channel-wise delta rule, batched = one by one", K->name, 0);
        std::vector<float> x(64), b(64), g(64), u(64), y; for (auto& a : x) a = 3 * nrm(); for (auto& a : b) a = nrm(); for (auto& a : g) a = 9 * nrm(); for (auto& a : u) a = 9 * nrm();
        for (float low : {-5.0f, 0.0f}) {
            y = x; K->kda_decay(y.data(), b.data(), -1.5f, low, 64); e = 0;
            for (int i = 0; i < 64; i++) { const double z = double(x[i]) + b[i], w = low != 0 ? std::exp(low / (1 + std::exp(z * -1.5))) : std::exp(std::log1p(std::exp(z)) * -1.5); e = std::max(e, std::fabs(w - y[i])); }
            check(e < 1e-6, low != 0 ? "bounded decay" : "free decay", K->name, e);
        }
        y = g; K->silu_mul_clamped(y.data(), u.data(), 10, 64); e = 0;
        for (int i = 0; i < 64; i++) { const double a = std::min(g[i], 10.0f), w = a / (1 + std::exp(-a)) * std::clamp(u[i], -10.0f, 10.0f); e = std::max(e, std::fabs(w - y[i]) / (1 + std::fabs(w))); }
        check(e < 1e-6, "limited activation", K->name, e);
    }

    // The ring layouts, against a second reading of their definition in qmat.h, from bits that were put in one by one.
    for (Fmt f : {Fmt::R2, Fmt::R3, Fmt::R4}) {
        const int nc = 512, nr = 32, p = int(f) - int(Fmt::R2), own = 2 + p; const auto L = group_layout(f, nc); std::vector<uint8_t> d(qmat_bytes(f, nr, nc)), bits(size_t(nr) * nc); std::vector<float> w(16 * nc); RingTable t; double e = 0;
        for (auto& v : t.value) v = int8_t(int(rng() % 128) * 2 - 127); for (int i = 0; i < 16; i++) t.step[i] = std::exp2(i * .25f);
        for (auto& b : bits) b = uint8_t(rng() & ((1 << own) - 1)); QMat m; m.fmt = f; m.nr = nr; m.nc = nc; m.data = d.data(); m.ring = &t;
        auto scale = [](int r, int c) { return (r * 7 + c / 64 * 5) & 15; }; auto size = [](int r) { return .001f * (r + 1); };
        for (int r = 0; r < nr; r++) {
            uint8_t* g = &d[r / 16 * L.stride]; for (int b = 0; b < nc / 32; b++) put_ring(f, g, r % 16, b, &bits[size_t(r) * nc + b * 32]);
            for (int c = 0; c < nc; c += 64) g[L.scales + c / 64 * 8 + r % 16 / 2] |= uint8_t(scale(r, c) << (4 * (r & 1)));
            const float s = size(r); std::memcpy(g + L.d + r % 16 * 2, (const char*)&s + 2, 2);
        }
        for (int r = 0; r < nr; r++) { if (r % 16 == 0) decode_group(m, r / 16, w.data()); for (int c = 0; c < nc; c++) {
            const uint8_t* ring = &bits[size_t(r) * nc + c / 32 * 32]; const int at = c % 8 * 4 + c % 32 / 8; int win = 0;
            for (int i = 0; i < 6 - p; i++) win |= (ring[(at + i / 2) % 32] >> (i % 2) & 1) << i;
            win |= ring[at] >> 2 << (6 - p); const double want = (win < 32 ? t.value[win] : -t.value[63 - win]) * std::exp2(scale(r, c) * .25) * size(r);
            e = std::max(e, std::fabs(w[r % 16 * nc + c] - want) / std::fabs(want)); } }
        check(e < .008, "ring layout", p == 0 ? "R2" : p == 1 ? "R3" : "R4", e);  // the size of a row has 8 bits
        std::vector<int8_t> q(nc); std::vector<float> xs(nc / 32), o(nr); for (auto& a : q) a = int8_t(int(rng() % 255) - 127); for (auto& a : xs) a = std::fabs(nrm()); QInput in; in.q = q.data(); in.scale = xs.data();
        kernels_by_name("scalar")->matmul(m, &in, 1, o.data(), nr, 0, 2); e = 0;
        for (int r = 0; r < nr; r++) { if (r % 16 == 0) decode_group(m, r / 16, w.data()); double a = 0, all = 0; for (int c = 0; c < nc; c++) { const double v = double(w[r % 16 * nc + c]) * q[c] * xs[c / 32]; a += v; all += std::fabs(v); } e = std::max(e, std::fabs(a - o[r]) / all); }
        check(e < 1e-6, "ring layout, products", p == 0 ? "R2" : p == 1 ? "R3" : "R4", e);
    }

    // The ring layouts everywhere the same down to the last bit, with whatever tables, however many inputs and groups are worked on together.
    for (Fmt f : {Fmt::R2, Fmt::R3, Fmt::R4}) for (int nc : {256, 512, 2048}) for (int kind = 0; kind < 4; kind++) {
        const int groups = 3, nr = groups * 16; const auto L = group_layout(f, nc); Buffer d(L.stride * groups); for (size_t i = 0; i < d.n; i++) d.p[i] = uint8_t(rng());
        RingTable t; for (int i = 0; i < 32; i++) t.value[i] = int8_t(kind == 0 ? 127 : kind == 1 ? (i & 1 ? 127 : -127) : int(rng() % 128) * 2 - 127); for (auto& v : t.step) v = std::exp2(nrm());
        for (int g = 0; g < groups; g++) for (int r = 0; r < 16; r++) { const float s = nrm() * .01f; std::memcpy(d.p + g * L.stride + L.d + r * 2, (const char*)&s + 2, 2); }
        std::vector<float> x(size_t(n) * nc), sc(x.size() / 32); std::vector<int8_t> q(x.size()), qp(q); std::vector<int32_t> su(x.size() / 16); std::vector<QInput> in(n); const Kernels& S = *kernels_by_name("scalar");
        for (int i = 0; i < n; i++) { for (int c = 0; c < nc; c++) x[i * nc + c] = i % 8 == 1 ? 1.f : i % 8 == 2 ? -1.f : i % 8 == 3 ? (rng() & 1 ? 1.f : -1.f) : nrm(); S.quantize(&x[i * nc], nc, &q[i * nc], &qp[i * nc], &sc[i * nc / 32], &su[i * nc / 16]); in[i] = {&x[i * nc], &q[i * nc], &qp[i * nc], &sc[i * nc / 32], &su[i * nc / 16]}; }
        QMat m; m.fmt = f; m.nr = nr; m.nc = nc; m.data = d.p; m.ring = &t; std::vector<float> want(size_t(n) * nr), got(want.size()); S.matmul(m, in.data(), n, want.data(), nr, 0, groups);
        for (auto* K : supported_kernels()) {
            size_t off = 0;
            for (int k = 1; k <= n; k += k < 17 ? 1 : k < 25 ? 8 : k < 60 ? 35 : 1) for (int from = 0; from < 2; from++) {  // all groups at once, then without the first
                std::fill(got.begin(), got.end(), 0.f); K->matmul(m, &in[n - k], k, got.data(), nr, from, groups);
                for (int i = 0; i < k; i++) off += std::memcmp(&got[size_t(i) * nr], &want[size_t(n - k + i) * nr + from * 16], (groups - from) * 16 * sizeof(float)) != 0;
            }
            check(!off, ("ring layout R" + std::to_string(ring_planes(f) + 2) + ", " + std::to_string(nc) + " inputs = plain code").c_str(), K->name, double(off));
        }
    }

    // Attention over stored int8 keys/values, and the block index.
    for (auto* K : supported_kernels()) {
        const int dim = 256, nq = 9, rot = 32, nt = 17; std::vector<float> Q(nq * dim), cs(rot), sn(rot), p(nq * nt), vs(nt), o(nq * dim), got(nq); std::vector<int8_t> kv(nt * dim);
        for (auto& a : Q) a = nrm(); for (auto& a : kv) a = (int8_t)(rng() % 255 - 127); for (auto& a : p) a = std::fabs(nrm()); for (auto& a : vs) a = 0.01f * std::fabs(nrm());
        for (int i = 0; i < rot; i++) { float a = nrm(); cs[i] = std::cos(a); sn[i] = std::sin(a); }
        std::vector<float> turned(nt * dim), plain(nt * dim), all(nq * nt), alone(nq * dim); const float *kp[nt], *vp[nt]; for (int i = 0; i < nt; i++) { kp[i] = &turned[i * dim]; vp[i] = &plain[i * dim]; }
        for (int i = 0; i < nt; i++) { K->kv_floats(&kv[i * dim], 0.02f, cs.data(), sn.data(), rot, dim, &turned[i * dim]); K->kv_floats(&kv[i * dim], vs[i], nullptr, nullptr, 0, dim, &plain[i * dim]); }
        K->kv_scores(Q.data(), nq, dim, kp, 1, got.data(), 1); double e = 0;
        for (int h = 0; h < nq; h++) { double w = 0; for (int i = 0; i < dim; i++) { double x = kv[i] * 0.02; if (i < rot) x = x * cs[i] - kv[i + rot] * 0.02 * sn[i]; else if (i < 2 * rot) x = x * cs[i - rot] + kv[i - rot] * 0.02 * sn[i - rot]; w += x * Q[h * dim + i]; } e = std::max(e, std::fabs(w - got[h])); }
        check(e < 1e-3, "attention scores", K->name, e);
        K->kv_accum(vp, nt, p.data(), nt, nq, dim, o.data()); e = 0;
        for (int h = 0; h < nq; h++) for (int i = 0; i < dim; i++) { double w = 0; for (int t = 0; t < nt; t++) w += p[h * nt + t] * vs[t] * kv[t * dim + i]; e = std::max(e, std::fabs(w - o[h * dim + i])); }
        check(e < 1e-4, "attention values", K->name, e);
        bool same = true;  // whatever comes with them
        for (int q = 1; q <= nq; q++) for (int n = 1; n <= nt; n++) { K->kv_scores(Q.data(), q, dim, kp, n, all.data(), nt); for (int h = 0; h < q; h++) for (int t = 0; t < n; t++) { float one; K->kv_scores(&Q[h * dim], 1, dim, kp + t, 1, &one, 1); same &= one == all[h * nt + t]; } }
        for (int t = 0; t < nt; t++) K->kv_accum(vp + t, 1, &p[t], nt, nq, dim, alone.data());
        check(same && alone == o, "attention, together = one by one", K->name, 0);
        for (int nh : {4, 32}) {
        std::vector<uint8_t> keys(3 * 16 * 128); std::vector<int8_t> qi(nh * 128); std::vector<float> ks(48, 0.5f), sc(48), qs(nh); for (int h = 0; h < nh; h++) qs[h] = nh == 4 ? .1f * (h + 1) : nrm() / 32;
        for (auto& a : keys) a = (uint8_t)(1 + rng() % 255); for (auto& a : qi) a = (int8_t)(rng() % 255 - 127);
        K->index_scan(qi.data(), qs.data(), nh, 128, keys.data(), ks.data(), 3, sc.data()); e = 0;
        for (int b = 0; b < 48; b++) { double w = 0, sum = 0; for (int h = 0; h < nh; h++) { int d = 0; for (int c = 0; c < 128; c++) d += (keys[(b / 16) * 2048 + (c / 4) * 64 + (b % 16) * 4 + c % 4] - 128) * qi[h * 128 + c]; if (d > 0) { w += d * (double)qs[h]; sum += d * std::fabs((double)qs[h]); } } e = std::max(e, std::fabs(w * 0.5 - sc[b]) / (1 + sum)); }  // positive and negative parts may cancel
        check(e < 1e-6, nh == 4 ? "block index scan" : "block index scan, 32 heads", K->name, e);
        }
    }
    std::printf(failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures != 0;
}
