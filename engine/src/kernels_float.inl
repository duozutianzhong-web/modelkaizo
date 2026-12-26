// Float kernels and the prefetcher, shared by every instruction set. Lengths are multiples of the vector width unless map1 is used.
#include <algorithm>
#include <vector>

namespace mk { namespace MK_NS {

// Brings what comes next into the cache. The hardware does not do it by itself, since a group is read as several short streams.
// Short groups: the group after this one. Long ones: codes and extra bits 3 KB ahead of their use, on into the next group, and the
// short rest of that; so the first group of a range does not come unannounced and little is fetched in vain after the last.
struct Fetch {
    const char *g, *rest, *from; size_t stride, codes, code, more, per; int steps, lead = 0;
    Fetch(const uint8_t* at, const GroupLayout& L, int n, size_t skip = 0) : g((const char*)at + skip), rest(g + L.stride), stride(L.stride), codes((L.extra ? skip ? L.scales : L.extra : L.stride) - skip), code(codes / n), more(skip ? 0 : (L.scales - L.extra) / n), per((L.stride - skip) / n + 1), steps(n) {
        if (L.stride > 8192) { lead = std::min(n, int(3072 / code)); const size_t used = codes + more * n; rest += used; per = (L.stride - skip - used + n - 1) / n; }
        from = rest;
    }
    void to(int i) {
        if (lead) {
            const bool on = i + lead >= steps; const char* p = on ? g + stride : g; const size_t x = on ? i + lead - steps : i + lead;
            for (size_t k = 0; k < code; k += 64) MK_PREFETCH(p + x * code + k);
            for (size_t k = 0; k < more; k += 64) MK_PREFETCH(p + codes + (x + 1) * more - 1 - k);
        }
        for (const char* e = from + per * (i + 1); rest < e; rest += 64) MK_PREFETCH(rest);
    }
};
// The same for many inputs, which take turns with one superblock: meanwhile a later one is fetched, a few lines at a time. A CPU can
// wait for a dozen or so at once and stands still when more are asked for.
struct Lines {
    std::vector<uint32_t> at;  // [superblock][n]: where the one 4 KB on lies, at least the next, seen from its group; the last are followed by the next group
    int n = 0, supers = 0; size_t codes = 0, stride = 0;
    void set(const GroupLayout& L, int count) {
        if (supers == count && codes == L.extra && stride == L.stride) return;
        const size_t d = size_t(count) * 32, part[] = {0, L.extra, L.scales, L.mins, L.d, L.dmin}; const int lead = std::max(1, std::min(count, int(4096 * size_t(count) / L.stride)));
        supers = count; codes = L.extra; stride = L.stride; at.clear();
        for (int s = lead; s < count + lead; s++) for (int p = 0; p < 6; p++) {
            const size_t size = p < 4 ? part[p + 1] - part[p] : part[p] + d <= stride ? d : 0, i = s % count, base = part[p] + (s >= count ? stride : 0);
            for (size_t x = (base + size * i / count) & ~size_t(63); x < base + size * (i + 1) / count; x += 64) at.push_back(uint32_t(x));
        }
        n = int(at.size()) / count;
    }
};
struct Ahead {
    const uint8_t* g; const uint32_t *next, *end; int per;
    Ahead(const Lines& l, const uint8_t* group, int s, int steps) : g(group), next(l.at.data() + size_t(s) * l.n), end(next + l.n) { steps -= std::min(steps / 2, 8); per = (l.n + steps - 1) / steps; }  // done some steps early: the last ones have to arrive too
    void step() { for (const uint32_t* e = std::min(next + per, end); next < e; next++) MK_PREFETCH(g + *next); }
};

static float sum_sq(const float* x, int n) {
    V a = V::set(0), b = a; int i = 0;
    for (; i + 2 * V::W <= n; i += 2 * V::W) { V p = V::load(x + i), q = V::load(x + i + V::W); a = fma(p, p, a); b = fma(q, q, b); }
    float s = (a + b).sum(); for (; i < n; i++) s += x[i] * x[i]; return s;
}
static void rms_norm(const float* x, const float* w, int n, float eps, float* out) {
    V s = V::set(1.0f / std::sqrt(sum_sq(x, n) / n + eps));
    for (int i = 0; i < n; i += V::W) (V::load(x + i) * s * V::load(w + i)).store(out + i);
}
static void l2_norm(const float* x, int n, float eps, float scale, float* out) {
    V s = V::set(scale / std::sqrt(sum_sq(x, n) + eps));
    for (int i = 0; i < n; i += V::W) (V::load(x + i) * s).store(out + i);
}
static void silu(float* x, int n) { map1(x, x, n, [](V a, int) { return a * vsigmoid(a); }); }
static void silu_mul(float* g, const float* u, int n) {
    for (int i = 0; i < n; i += V::W) { V a = V::load(g + i); (a * vsigmoid(a) * V::load(u + i)).store(g + i); }
}
static void sigmoid_mul(float* x, const float* g, int n) {
    for (int i = 0; i < n; i += V::W) (V::load(x + i) * vsigmoid(V::load(g + i))).store(x + i);
}
static void softmax(float* x, int n) {
    float m = x[0]; for (int i = 1; i < n; i++) m = std::max(m, x[i]);
    V vm = V::set(m); map1(x, x, n, [vm](V a, int) { return vexp(a - vm); });
    V a = V::set(0); int i = 0; for (; i + V::W <= n; i += V::W) a = a + V::load(x + i);
    float s = a.sum(); for (; i < n; i++) s += x[i];
    V r = V::set(1.0f / s); map1(x, x, n, [r](V v, int) { return v * r; });
}
static void add_scaled(float* y, const float* x, float a, int n) {
    V va = V::set(a); for (int i = 0; i < n; i += V::W) fma(V::load(x + i), va, V::load(y + i)).store(y + i);
}
static void gate_mean(const float* xn, const float* g, int streams, int n, float* out) {
    V r = V::set(1.0f / streams);
    for (int i = 0; i < n; i += V::W) {
        V a = V::set(0);
        for (int s = 0; s < streams; s++) a = fma(V::load(xn + s * n + i), vsigmoid(V::load(g + s * n + i)), a);
        (a * r).store(out + i);
    }
}
static void conv4_silu(const float* const h[4], const float* const w[4], int n, float* out) {
    for (int i = 0; i < n; i += V::W) {
        V a = V::load(h[0] + i) * V::load(w[0] + i);
        for (int k = 1; k < 4; k++) a = fma(V::load(h[k] + i), V::load(w[k] + i), a);
        (a * vsigmoid(a)).store(out + i);
    }
}
static float dot(const float* a, const float* b, int n) {
    V s = V::set(0); for (int i = 0; i < n; i += V::W) s = fma(V::load(a + i), V::load(b + i), s); return s.sum();
}

// A[i] = k_i^T S and B[i] = q_i^T S for n pairs of vectors.
static void state_products(const float* S, int dk, int dv, int n, const float* kv, const float* qv, float* A, float* B) {
    std::memset(A, 0, size_t(n) * dv * sizeof(float)); std::memset(B, 0, size_t(n) * dv * sizeof(float));
    for (int r = 0; r < dk; r += 4) {
        const float* s = S + size_t(r) * dv;
        for (int i = 0; i < n; i++) {
            const float *k = kv + i * dk + r, *q = qv + i * dk + r; float *pa = A + i * dv, *pb = B + i * dv;
            V k0 = V::set(k[0]), k1 = V::set(k[1]), k2 = V::set(k[2]), k3 = V::set(k[3]);
            V q0 = V::set(q[0]), q1 = V::set(q[1]), q2 = V::set(q[2]), q3 = V::set(q[3]);
            for (int j = 0; j < dv; j += V::W) {
                V s0 = V::load(s + j), s1 = V::load(s + dv + j), s2 = V::load(s + 2 * dv + j), s3 = V::load(s + 3 * dv + j);
                fma(k3, s3, fma(k2, s2, fma(k1, s1, fma(k0, s0, V::load(pa + j))))).store(pa + j);
                fma(q3, s3, fma(q2, s2, fma(q1, s1, fma(q0, s0, V::load(pb + j))))).store(pb + j);
            }
        }
    }
}
static void gdn(const GdnHead& a) {
    const int dk = a.dk, dv = a.dv, n = a.n; float *A = a.tmp, *B = a.tmp + size_t(n) * dv;
    state_products(a.S, dk, dv, n, a.k + size_t(a.done) * dk, a.q, A, B);
    for (int i = 0; i < n; i++) {
        const int at = a.done + i; const float* ki = a.k + at * dk; float *mem = A + i * dv, *o = B + i * dv, *d = a.delta + at * dv;
        float e = 1; for (int t = 0; t <= at; t++) e *= a.decay[t];
        V m = V::set(e); for (int j = 0; j < dv; j += V::W) { (V::load(mem + j) * m).store(mem + j); (V::load(o + j) * m).store(o + j); }
        float c = a.decay[at];  // decay accumulated since token t wrote its update
        for (int t = at - 1; t >= 0; t--) {
            add_scaled(mem, a.delta + t * dv, c * dot(ki, a.k + t * dk, dk), dv);
            add_scaled(o, a.delta + t * dv, c * dot(a.q + i * dk, a.k + t * dk, dk), dv);
            c *= a.decay[t];
        }
        V b = V::set(a.beta[i]), qk = V::set(dot(a.q + i * dk, ki, dk));
        for (int j = 0; j < dv; j += V::W) {
            V x = (V::load(a.v + i * dv + j) - V::load(mem + j)) * b;
            x.store(d + j); fma(qk, x, V::load(o + j)).store(a.out + i * dv + j);
        }
    }
}
// to[r] = S[r] * dec(r) + sum_t coef(t, r) * delta[t], over a complete group
template <class C, class E> inline void fold(const float* S, float* to, int dk, int dv, const float* delta, C coef, E dec) {
    for (int r = 0; r < dk; r++) {
        const float* in = S + size_t(r) * dv; float* out = to + size_t(r) * dv; const V e = V::set(dec(r));
        V c[kGroup]; for (int t = 0; t < kGroup; t++) c[t] = V::set(coef(t, r));
        for (int j = 0; j < dv; j += 4 * V::W) {
            V x[4]; for (int l = 0; l < 4; l++) x[l] = V::load(in + j + l * V::W) * e;
            for (int t = 0; t < kGroup; t++) { const float* d = delta + t * dv + j; for (int l = 0; l < 4; l++) x[l] = fma(c[t], V::load(d + l * V::W), x[l]); }
            for (int l = 0; l < 4; l++) x[l].store(out + j + l * V::W);
        }
    }
}
static void gdn_fold(const float* S, float* to, int dk, int dv, const float* k, const float* delta, const float* decay) {
    float coef[kGroup], e = 1; for (int t = kGroup - 1; t >= 0; t--) { coef[t] = e; e *= decay[t]; }
    fold(S, to, dk, dv, delta, [&](int t, int r) { return coef[t] * k[t * dk + r]; }, [e](int) { return e; });
}
static void times(float* x, const float* y, int n) { for (int i = 0; i < n; i += V::W) (V::load(x + i) * V::load(y + i)).store(x + i); }
// Token t's decay reaches the state (E) and the keys (R) of the group's earlier updates.
static void kda_step(int t, int d, const float* k, const float* decay, float* E, float* R) {
    times(E, decay + t * d, d); for (int r = 0; r < t; r++) times(R + r * d, decay + t * d, d); std::memcpy(R + t * d, k + t * d, d * 4);
}
static void kda(const KdaHead& a) {
    const int d = a.d, n = a.n; float *A = a.tmp, *B = A + size_t(n) * d, *X = B + size_t(n) * d, *Y = X + size_t(n) * d, *R = Y + size_t(n) * d;
    alignas(64) float E[256], ck[kGroup][kGroup], cq[kGroup][kGroup]; for (int i = 0; i < d; i++) E[i] = 1;
    for (int t = 0; t < a.done; t++) kda_step(t, d, a.k, a.decay, E, R);
    for (int i = 0; i < n; i++) {
        const int t = a.done + i; const float *k = a.k + t * d, *q = a.q + i * d; kda_step(t, d, a.k, a.decay, E, R);
        for (int j = 0; j < d; j += V::W) { const V e = V::load(E + j); (e * V::load(k + j)).store(X + i * d + j); (e * V::load(q + j)).store(Y + i * d + j); }
        for (int r = 0; r <= t; r++) { ck[i][r] = dot(k, R + r * d, d); cq[i][r] = dot(q, R + r * d, d); }
    }
    state_products(a.S, d, d, n, X, Y, A, B);
    for (int i = 0; i < n; i++) {
        const int t = a.done + i; float *mem = A + i * d, *o = B + i * d, *dl = a.delta + t * d; const V b = V::set(a.beta[i]), qk = V::set(cq[i][t]);
        for (int r = 0; r < t; r++) { add_scaled(mem, a.delta + r * d, ck[i][r], d); add_scaled(o, a.delta + r * d, cq[i][r], d); }
        for (int j = 0; j < d; j += V::W) { const V x = (V::load(a.v + i * d + j) - V::load(mem + j)) * b; x.store(dl + j); fma(qk, x, V::load(o + j)).store(a.out + i * d + j); }
    }
}
static void kda_fold(const float* S, float* to, int d, const float* k, const float* delta, const float* decay) {
    alignas(64) float E[256], R[kGroup * 256]; for (int i = 0; i < d; i++) E[i] = 1;
    for (int t = 0; t < kGroup; t++) kda_step(t, d, k, decay, E, R);
    fold(S, to, d, d, delta, [&](int t, int r) { return R[t * d + r]; }, [&](int r) { return E[r]; });
}
static void kda_decay(float* x, const float* bias, float a, float low, int n) {
    const V va = V::set(a), l = V::set(low), zero = V::set(0);
    if (low != 0) { for (int i = 0; i < n; i += V::W) vexp(l * vsigmoid(zero - (V::load(x + i) + V::load(bias + i)) * va)).store(x + i); return; }
    for (int i = 0; i < n; i++) x[i] = std::exp(std::log1p(std::exp(x[i] + bias[i])) * a);
}
static void silu_mul_clamped(float* g, const float* u, float limit, int n) {
    const V hi = V::set(limit), lo = V::set(-limit);
    for (int i = 0; i < n; i += V::W) { const V a = vmin(V::load(g + i), hi), b = vmax(vmin(V::load(u + i), hi), lo); (a * vsigmoid(a) * b).store(g + i); }
}
static void rope_angles(const float* ac, const float* as, const float* bc, const float* bs, int n, float* oc, float* os) {
    for (int i = 0; i < n; i += V::W) {
        V a = V::load(ac + i), b = V::load(as + i), c = V::load(bc + i), d = V::load(bs + i);
        (a * c - b * d).store(oc + i); fma(b, c, a * d).store(os + i);
    }
}
static void kv_scores(const float* q, int nq, int dim, const int8_t* k, float ks, const float* cs, const float* sn, int rot, float* out) {
    alignas(64) float t[1024];
    V s = V::set(ks);
    for (int i = 0; i < rot; i += V::W) {
        V a = V::i8(k + i) * s, b = V::i8(k + rot + i) * s, c = V::load(cs + i), d = V::load(sn + i);
        (a * c - b * d).store(t + i); fma(b, c, a * d).store(t + rot + i);
    }
    for (int i = 2 * rot; i < dim; i += V::W) (V::i8(k + i) * s).store(t + i);
    for (int h = 0; h < nq; h++) {
        const float* p = q + h * dim; V a[4]; for (V& x : a) x = V::set(0);
        for (int i = 0; i < dim; i += 4 * V::W) for (int l = 0; l < 4; l++) a[l] = fma(V::load(p + i + l * V::W), V::load(t + i + l * V::W), a[l]);
        out[h] = (a[0] + a[1] + (a[2] + a[3])).sum();
    }
}
static void kv_accum(const int8_t* const* v, const float* vs, int nt, const float* p, size_t ldp, int nq, int dim, float* out) {
    alignas(64) float t[4][1024];
    for (int b = 0; b < nt; b += 4) {
        int m = std::min(4, nt - b);
        for (int u = 0; u < 4; u++) {
            if (u >= m) { std::memset(t[u], 0, dim * sizeof(float)); continue; }
            V s = V::set(vs[b + u]); for (int i = 0; i < dim; i += V::W) (V::i8(v[b + u] + i) * s).store(t[u] + i);
        }
        for (int h = 0; h < nq; h++) {
            V w[4]; for (int u = 0; u < 4; u++) w[u] = V::set(u < m ? p[h * ldp + b + u] : 0.0f);
            float* o = out + h * dim;
            for (int i = 0; i < dim; i += V::W)
                fma(w[3], V::load(t[3] + i), fma(w[2], V::load(t[2] + i), fma(w[1], V::load(t[1] + i), fma(w[0], V::load(t[0] + i), V::load(o + i))))).store(o + i);
        }
    }
}
// tanh-shaped GELU, as the models were trained with
static void gelu_mul(float* g, const float* u, int n) {
    for (int i = 0; i < n; i += V::W) {
        V a = V::load(g + i), t = a * V::set(0.79788456080286535588f) * (V::set(1.0f) + V::set(0.044715f) * a * a);
        (a * vsigmoid(t + t) * V::load(u + i)).store(g + i);  // (1 + tanh(t)) / 2 = sigmoid(2t)
    }
}
static void to_half(const float* x, uint16_t* h, int n) { for (int i = 0; i < n; i += V::W) V::load(x + i).to_half(h + i); }
static void half_scores(const float* q, size_t ldq, int nq, int dim, const uint16_t* k, int nk, float* out, size_t ldo) {
    alignas(64) float t[16 * 1024];
    for (int b = 0; b < nk; b += 16) {
        const int m = std::min(16, nk - b); for (int i = 0; i < m * dim; i += V::W) V::half(k + size_t(b) * dim + i).store(t + i);
        for (int h = 0; h < nq; h++) for (int j = 0; j < m; j += 4) {
            const float *p = q + h * ldq, *x = t + j * dim; V a[4]; for (V& s : a) s = V::set(0); const int w = std::min(4, m - j);
            if (w == 4) for (int i = 0; i < dim; i += V::W) { V y = V::load(p + i); for (int l = 0; l < 4; l++) a[l] = fma(y, V::load(x + l * dim + i), a[l]); }
            else for (int l = 0; l < w; l++) for (int i = 0; i < dim; i += V::W) a[l] = fma(V::load(p + i), V::load(x + l * dim + i), a[l]);
            for (int l = 0; l < w; l++) out[h * ldo + b + j + l] = a[l].sum();
        }
    }
}
static void half_mix(const float* p, size_t ldp, int nq, const uint16_t* const* v, int nv, int dim, float* out, size_t ldo) {
    alignas(64) float t[8 * 1024];
    for (int b = 0; b < nv; b += 8) {
        for (int l = 0; l < 8; l++) for (int i = 0; i < dim; i += V::W) V::half(v[b + l] + i).store(t + l * dim + i);
        for (int h = 0; h < nq; h++) {
            V w[8]; for (int l = 0; l < 8; l++) w[l] = V::set(p[h * ldp + b + l]); float* o = out + h * ldo;
            for (int i = 0; i < dim; i += V::W) { V s = V::load(o + i); for (int l = 0; l < 8; l++) s = fma(w[l], V::load(t + l * dim + i), s); s.store(o + i); }
        }
    }
}
static void weighted_sum(const float* x, const float* w, int m, int n, float* out) {
    for (int i = 0; i < n; i += V::W) { V s = V::load(x + i) * V::set(w[0]); for (int h = 1; h < m; h++) s = fma(V::set(w[h]), V::load(x + size_t(h) * n + i), s); s.store(out + i); }
}
static void join_streams(float* x, const float* y, const float* w, const float* comb, int n) {
    V c[4][4], p[4]; for (int d = 0; d < 4; d++) { p[d] = V::set(w[d]); for (int s = 0; s < 4; s++) c[d][s] = V::set(comb[4 * s + d]); }
    for (int i = 0; i < n; i += V::W) {
        V a[4]; for (int s = 0; s < 4; s++) a[s] = V::load(x + size_t(s) * n + i);
        const V b = V::load(y + i); for (int d = 0; d < 4; d++) { V o = p[d] * b; for (int s = 0; s < 4; s++) o = fma(c[d][s], a[s], o); o.store(x + size_t(d) * n + i); }
    }
}
static void quantize(const float* x, int nc, int8_t* q, int8_t* qp, float* scale, int32_t* sum16) {
    for (int b = 0; b < nc / 32; b++) {
        const float* p = x + b * 32;
        V m = V::set(0); for (int i = 0; i < 32; i += V::W) { V a = V::load(p + i); m = vmax(m, vmax(a, V::set(0) - a)); }
        float mx = m.hmax(), inv = mx > 0 ? 127.0f / mx : 0.0f; scale[b] = mx / 127.0f;
        float t[32]; V vi = V::set(inv); for (int i = 0; i < 32; i += V::W) rnd(V::load(p + i) * vi).store(t + i);
        for (int i = 0; i < 32; i++) q[b * 32 + i] = (int8_t)t[i];
        for (int h = 0; h < 2; h++) {
            const int8_t* s = q + b * 32 + h * 16; int8_t* d = qp + b * 32 + h * 16; int sum = 0;
            for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) { d[4 * i + j] = s[4 * j + i]; sum += s[4 * i + j]; }
            sum16[b * 2 + h] = sum;
        }
    }
}

} }  // namespace mk::MK_NS

#define MK_FLOAT_KERNELS MK_NS::rms_norm, MK_NS::l2_norm, MK_NS::silu, MK_NS::silu_mul, MK_NS::sigmoid_mul, MK_NS::softmax, \
    MK_NS::add_scaled, MK_NS::gate_mean, MK_NS::conv4_silu, MK_NS::gdn, MK_NS::gdn_fold, MK_NS::kda, MK_NS::kda_fold, MK_NS::kda_decay, MK_NS::silu_mul_clamped, MK_NS::rope_angles, MK_NS::kv_scores, MK_NS::kv_accum, \
    MK_NS::gelu_mul, MK_NS::to_half, MK_NS::half_scores, MK_NS::half_mix, MK_NS::weighted_sum, MK_NS::join_streams
