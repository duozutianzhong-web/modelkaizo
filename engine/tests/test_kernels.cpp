// Every layout and instruction set against plain decoding of the same random GGUF blocks.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>

#include "kernels.h"

using namespace mk;
static int failures = 0;
static void check(bool ok, const char* what, const char* isa, double err) {
    if (!ok) failures++;
    std::printf("%-4s %-22s %-8s err=%.3g\n", ok ? "ok" : "FAIL", what, isa, err);
}
static std::mt19937 rng(7);
static float nrm() { static std::normal_distribution<float> d; return d(rng); }

int main() {
    const uint32_t types[] = {G_IQ3_XXS, G_IQ3_S, G_IQ4_XS, G_Q4_K, G_Q5_K, G_Q6_K, G_Q8_0, G_Q4_0, G_Q5_0, G_IQ4_NL, G_Q3_K, G_IQ2_XXS, G_IQ2_XS, G_IQ2_S, G_Q2_K, G_BF16};
    const int nr = 40, nc = 512, n = 17;  // 40 rows: the last group is half padding
    for (bool dense : {false, true}) for (uint32_t t : types) {
        if (dense && choose_format(t, true).fmt == choose_format(t).fmt) continue;
        auto ti = gtype_info(t); size_t rb = size_t(nc / ti.block) * ti.bytes;
        std::vector<uint8_t> raw(rb * nr); for (auto& b : raw) b = (uint8_t)rng();
        auto half_at = [&](size_t off, float v) { uint16_t h = float_to_half(v); std::memcpy(&raw[off], &h, 2); };
        for (int r = 0; r < nr; r++) for (int b = 0; b < nc / ti.block; b++) {
            size_t o = r * rb + size_t(b) * ti.bytes; float v = 0.001f + 0.01f * std::fabs(nrm());
            if (t == G_BF16) { float f = nrm(); std::memcpy(&raw[o], (char*)&f + 2, 2); }
            else if (t == G_Q6_K) half_at(o + 208, v); else if (t == G_Q3_K) half_at(o + 108, v); else if (t == G_Q2_K) { half_at(o + 80, v); half_at(o + 82, v); }
            else half_at(o, v);
            if (t == G_Q5_K) half_at(o + 2, v * 3);
            if (t == G_Q8_0) for (int i = 2; i < 34; i++) if (raw[o + i] == 128) raw[o + i] = 0;
        }
        std::vector<float> ref(size_t(nr) * nc);
        for (int r = 0; r < nr; r++) dequant_row(t, &raw[r * rb], &ref[size_t(r) * nc], nc);

        auto ch = choose_format(t, dense); QMat m; m.fmt = ch.fmt; m.lut = ch.lut; m.nr = 48; m.nc = nc;
        Buffer packed(qmat_bytes(ch.fmt, nr, nc)); m.data = packed.p; size_t st = group_layout(ch.fmt, nc).stride;
        for (int g = 0; g < 3; g++) pack_group(t, &raw[g * 16 * rb], rb, std::min(16, nr - g * 16), nc, packed.p + st * g, dense);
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
        if (ch.fmt == Fmt::K6) { QMat x = m; x.fmt = Fmt::T6; mats.push_back(x); }
        if (ch.fmt == Fmt::BF) { QMat x = m; x.fmt = Fmt::FF; ex.reset(qmat_bytes(Fmt::FF, nr, nc)); x.data = ex.p; for (int g = 0; g < 3; g++) { decode_group(m, g, dec.data()); for (int r = 0; r < 16; r++) for (int c = 0; c < nc; c++) x.data ? void(std::memcpy(ex.p + (size_t(g) * nc * 16 + c * 16 + r) * 4, &dec[size_t(r) * nc + c], 4)) : void(); } mats.push_back(x); }
        std::vector<float> x(size_t(n) * nc); for (auto& v : x) v = nrm();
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
            std::string w = std::string("matmul ") + gtype_name(t) + (dense ? " dense" : "") + (&mm == &mats[0] ? "" : mm.fmt == Fmt::T6 ? " top bits" : mm.fmt == Fmt::FF ? " as float" : " expanded");
            check(err < 2e-6 * mag + 1e-6, w.c_str(), K->name, err / mag);
            std::vector<float> some(out.size()); double off = 0;  // the same down to the last bit, however many inputs are worked on together
            for (int k = 1; k < n; k++) { K->matmul(mm, &in[n - k], k, some.data(), 48, 0, 3); for (int i = 0; i < k * 48; i++) off += std::memcmp(&some[i], &out[(n - k) * 48 + i], 4) != 0; }
            if (off) check(false, (w + ", other batches").c_str(), K->name, off);
            if (&mm == &mats[0]) compact = out;
            else if (mm.fmt == expanded(ch.fmt)) check(!std::memcmp(compact.data(), out.data(), out.size() * 4), (w + " = compact").c_str(), K->name, 0);  // which of the two is in RAM depends on the budget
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

    // Attention over stored int8 keys/values, and the block index.
    for (auto* K : supported_kernels()) {
        const int dim = 256, nq = 8, rot = 32, nt = 6; std::vector<float> Q(nq * dim), cs(rot), sn(rot), p(nq * nt), vs(nt), o(nq * dim), got(nq); std::vector<int8_t> kv(nt * dim);
        for (auto& a : Q) a = nrm(); for (auto& a : kv) a = (int8_t)(rng() % 255 - 127); for (auto& a : p) a = std::fabs(nrm()); for (auto& a : vs) a = 0.01f * std::fabs(nrm());
        for (int i = 0; i < rot; i++) { float a = nrm(); cs[i] = std::cos(a); sn[i] = std::sin(a); }
        K->kv_scores(Q.data(), nq, dim, kv.data(), 0.02f, cs.data(), sn.data(), rot, got.data()); double e = 0;
        for (int h = 0; h < nq; h++) { double w = 0; for (int i = 0; i < dim; i++) { double x = kv[i] * 0.02; if (i < rot) x = x * cs[i] - kv[i + rot] * 0.02 * sn[i]; else if (i < 2 * rot) x = x * cs[i - rot] + kv[i - rot] * 0.02 * sn[i - rot]; w += x * Q[h * dim + i]; } e = std::max(e, std::fabs(w - got[h])); }
        check(e < 1e-3, "attention scores", K->name, e);
        const int8_t* vp[nt]; for (int i = 0; i < nt; i++) vp[i] = &kv[i * dim];
        K->kv_accum(vp, vs.data(), nt, p.data(), nt, nq, dim, o.data()); e = 0;
        for (int h = 0; h < nq; h++) for (int i = 0; i < dim; i++) { double w = 0; for (int t = 0; t < nt; t++) w += p[h * nt + t] * vs[t] * kv[t * dim + i]; e = std::max(e, std::fabs(w - o[h * dim + i])); }
        check(e < 1e-4, "attention values", K->name, e);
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
