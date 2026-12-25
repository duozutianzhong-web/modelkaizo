// AVX2 kernels, compiled twice: plain AVX2 and with the 256-bit VNNI dot product.
#define MK_AVX2 1
#include "kernels.h"
#include "vec.h"
#include "kernels_float.inl"

namespace mk { namespace MK_NS {

using I = __m256i;
static inline I dp(I acc, I u, I s) {  // u8 x i8; |u| <= 128 and |s| <= 127 keep the 16-bit step from saturating
#ifdef MK_VNNI
    return _mm256_dpbusd_avx_epi32(acc, u, s);
#else
    return _mm256_add_epi32(acc, _mm256_madd_epi16(_mm256_maddubs_epi16(u, s), _mm256_set1_epi16(1)));
#endif
}
static inline I ld(const uint8_t* p) { return _mm256_loadu_si256((const I*)p); }
static inline I four(const int8_t* q) { int32_t v; std::memcpy(&v, q, 4); return _mm256_set1_epi32(v); }
static inline __m256 half8(const uint8_t* p) { return _mm256_cvtph_ps(_mm_loadu_si128((const __m128i*)p)); }
static inline __m256 i8f(const uint8_t* p) { return _mm256_cvtepi32_ps(_mm256_cvtepi8_epi32(_mm_loadl_epi64((const __m128i*)p))); }
static inline __m256 u8f(const uint8_t* p) { return _mm256_cvtepi32_ps(_mm256_cvtepu8_epi32(_mm_loadl_epi64((const __m128i*)p))); }

#define EACH for (int i = 0; i < M; i++)

// Each function covers eight of the group's sixteen rows; `o` is 0 or 8.
// Brings the group after this one into the cache while this one is computed. The hardware does not do it by itself, since a
// group is read as several short streams.
struct Fetch {
    const char *p, *from; size_t stride; int steps;
    Fetch(const uint8_t* g, const GroupLayout& L, int n, bool on, size_t skip = 0) : p((const char*)g + L.stride + skip), from(p), stride(on ? L.stride - skip : 0), steps(n) {}
    void to(int i) { for (const char* e = from + stride * (i + 1) / steps; p < e; p += 64) _mm_prefetch(p, _MM_HINT_T0); }
};
// N = how many runs of 8 inputs share a scale: 4 in N4, 2 in S4.
template <int M, int N> static void n4(const uint8_t* g, const GroupLayout& L, int nc, uint32_t lut, int o, const QInput* in, float* const* out) {
    const I tab = _mm256_broadcastsi128_si256(_mm_loadu_si128((const __m128i*)kLut[lut])), nib = _mm256_set1_epi8(15);
    __m256 acc[M]; EACH acc[i] = _mm256_setzero_ps();
    Fetch f(g, L, nc / (8 * N), o == 0);
    for (int s = 0; s < nc / kSuper; s++) {
        __m256 sa[M]; EACH sa[i] = _mm256_setzero_ps();
        for (int b = s * 32 / N; b < (s + 1) * 32 / N; b++) {
            f.to(b); I ia[M]; EACH ia[i] = _mm256_setzero_si256();
            for (int c = b * N; c < b * N + N; c++) {
                I v = ld(g + size_t(c) * 64 + o * 4);
                I lo = _mm256_shuffle_epi8(tab, _mm256_and_si256(v, nib)), hi = _mm256_shuffle_epi8(tab, _mm256_and_si256(_mm256_srli_epi16(v, 4), nib));
                I ml = _mm256_abs_epi8(lo), mh = _mm256_abs_epi8(hi);
                EACH {
                    ia[i] = dp(ia[i], ml, _mm256_sign_epi8(four(in[i].q + c * 8), lo));
                    ia[i] = dp(ia[i], mh, _mm256_sign_epi8(four(in[i].q + c * 8 + 4), hi));
                }
            }
            __m256 sc = i8f(g + L.scales + size_t(b) * kRows + o);
            EACH sa[i] = _mm256_fmadd_ps(_mm256_cvtepi32_ps(ia[i]), _mm256_mul_ps(sc, _mm256_set1_ps(in[i].scale[b * N / 4])), sa[i]);
        }
        const __m256 d = _mm256_mul_ps(half8(g + L.d + size_t(s) * 32 + o * 2), _mm256_set1_ps(kLutUnit[lut]));
        EACH acc[i] = _mm256_fmadd_ps(sa[i], d, acc[i]);
    }
    EACH _mm256_storeu_ps(out[i] + o, acc[i]);
}

template <int M> static void k5(const uint8_t* g, const GroupLayout& L, int nc, int o, const QInput* in, float* const* out) {
    const I nib = _mm256_set1_epi8(15), b4 = _mm256_set1_epi8(16);
    __m256 acc[M]; EACH acc[i] = _mm256_setzero_ps();
    Fetch f(g, L, nc / 32, o == 0);
    for (int s = 0; s < nc / kSuper; s++) {
        __m256 sa[M], sm[M]; EACH sa[i] = sm[i] = _mm256_setzero_ps();
        for (int b = s * 8; b < s * 8 + 8; b++) {
            f.to(b); I ia[M]; EACH ia[i] = _mm256_setzero_si256();
            I h = ld(g + L.extra + size_t(b) * 64 + o * 4);
            for (int k = 0; k < 8; k++) {  // nibble vector k takes its fifth bit from bit k of h
                I v = ld(g + size_t(b * 4 + k / 2) * 64 + o * 4);
                I lo = _mm256_and_si256((k & 1) ? _mm256_srli_epi16(v, 4) : v, nib);
                I hb = k <= 4 ? _mm256_sll_epi16(h, _mm_cvtsi32_si128(4 - k)) : _mm256_srl_epi16(h, _mm_cvtsi32_si128(k - 4));
                lo = _mm256_or_si256(lo, _mm256_and_si256(hb, b4));
                EACH ia[i] = dp(ia[i], lo, four(in[i].q + b * 32 + k * 4));
            }
            __m256 sc = u8f(g + L.scales + size_t(b) * kRows + o), mn = u8f(g + L.mins + size_t(b) * kRows + o);
            EACH {
                float xs = in[i].scale[b];
                sa[i] = _mm256_fmadd_ps(_mm256_cvtepi32_ps(ia[i]), _mm256_mul_ps(sc, _mm256_set1_ps(xs)), sa[i]);
                sm[i] = _mm256_fmadd_ps(mn, _mm256_set1_ps(xs * float(in[i].sum16[2 * b] + in[i].sum16[2 * b + 1])), sm[i]);
            }
        }
        __m256 d = half8(g + L.d + size_t(s) * 32 + o * 2), dm = half8(g + L.dmin + size_t(s) * 32 + o * 2);
        EACH acc[i] = _mm256_fnmadd_ps(sm[i], dm, _mm256_fmadd_ps(sa[i], d, acc[i]));
    }
    EACH _mm256_storeu_ps(out[i] + o, acc[i]);
}

template <int M> static void k6(const uint8_t* g, const GroupLayout& L, int nc, int o, const QInput* in, float* const* out) {
    const I nib = _mm256_set1_epi8(15), h2 = _mm256_set1_epi8(0x30);
    __m256 acc[M]; EACH acc[i] = _mm256_setzero_ps();
    Fetch f(g, L, nc / 16, o == 0);
    for (int s = 0; s < nc / kSuper; s++) {
        __m256 sa[M]; EACH sa[i] = _mm256_setzero_ps();
        for (int b = s * 16; b < s * 16 + 16; b++) {
            f.to(b); I v0 = ld(g + size_t(b) * 128 + o * 4), v1 = ld(g + size_t(b) * 128 + 64 + o * 4), h = ld(g + L.extra + size_t(b) * 64 + o * 4);
            I w[4] = {
                _mm256_or_si256(_mm256_and_si256(v0, nib), _mm256_and_si256(_mm256_slli_epi16(h, 4), h2)),
                _mm256_or_si256(_mm256_and_si256(_mm256_srli_epi16(v0, 4), nib), _mm256_and_si256(_mm256_slli_epi16(h, 2), h2)),
                _mm256_or_si256(_mm256_and_si256(v1, nib), _mm256_and_si256(h, h2)),
                _mm256_or_si256(_mm256_and_si256(_mm256_srli_epi16(v1, 4), nib), _mm256_and_si256(_mm256_srli_epi16(h, 2), h2))};
            __m256 sc = i8f(g + L.scales + size_t(b) * kRows + o);
            EACH {
                I a = _mm256_set1_epi32(-32 * in[i].sum16[b]);
                for (int k = 0; k < 4; k++) a = dp(a, w[k], four(in[i].q + b * 16 + k * 4));
                sa[i] = _mm256_fmadd_ps(_mm256_cvtepi32_ps(a), _mm256_mul_ps(sc, _mm256_set1_ps(in[i].scale[b / 2])), sa[i]);
            }
        }
        __m256 d = half8(g + L.d + size_t(s) * 32 + o * 2);
        EACH acc[i] = _mm256_fmadd_ps(sa[i], d, acc[i]);
    }
    EACH _mm256_storeu_ps(out[i] + o, acc[i]);
}

template <int M> static void b8(const uint8_t* g, const GroupLayout& L, int nc, int o, const QInput* in, float* const* out) {
    __m256 acc[M]; EACH acc[i] = _mm256_setzero_ps();
    Fetch f(g, L, nc / 32, o == 0);
    for (int b = 0; b < nc / 32; b++) {
        f.to(b); I ia[M]; EACH ia[i] = _mm256_setzero_si256();
        for (int c = b * 8; c < b * 8 + 8; c++) {
            I w = ld(g + size_t(c) * 64 + o * 4), mag = _mm256_abs_epi8(w);
            EACH ia[i] = dp(ia[i], mag, _mm256_sign_epi8(four(in[i].q + c * 4), w));
        }
        __m256 sc = half8(g + L.scales + size_t(b) * 32 + o * 2);
        EACH acc[i] = _mm256_fmadd_ps(_mm256_cvtepi32_ps(ia[i]), _mm256_mul_ps(sc, _mm256_set1_ps(in[i].scale[b])), acc[i]);
    }
    EACH _mm256_storeu_ps(out[i] + o, acc[i]);
}

template <int M> static void bf(const uint8_t* g, int nc, int o, const QInput* in, float* const* out) {
    __m256 acc[M][4]; EACH for (auto& a : acc[i]) a = _mm256_setzero_ps();
    for (int c = 0; c < nc; c += 4) for (int u = 0; u < 4; u++) {
        __m256 w = _mm256_castsi256_ps(_mm256_slli_epi32(_mm256_cvtepu16_epi32(_mm_loadu_si128((const __m128i*)(g + size_t(c + u) * 32 + o * 2))), 16));
        EACH acc[i][u] = _mm256_fmadd_ps(w, _mm256_set1_ps(in[i].x[c + u]), acc[i][u]);
    }
    EACH _mm256_storeu_ps(out[i] + o, _mm256_add_ps(_mm256_add_ps(acc[i][0], acc[i][1]), _mm256_add_ps(acc[i][2], acc[i][3])));
}

template <int M> static void ff(const uint8_t* g, int nc, int o, const QInput* in, float* const* out) {
    __m256 acc[M]; EACH acc[i] = _mm256_setzero_ps();
    for (int c = 0; c < nc; c++) { __m256 w = _mm256_loadu_ps((const float*)(g + size_t(c) * 64) + o); EACH acc[i] = _mm256_fmadd_ps(w, _mm256_set1_ps(in[i].x[c]), acc[i]); }
    EACH _mm256_storeu_ps(out[i] + o, acc[i]);
}
template <int M> static void k2(const uint8_t* g, const GroupLayout& L, int nc, int o, const QInput* in, float* const* out) {
    const I two = _mm256_set1_epi8(3); const __m128i four_bits = _mm_set1_epi8(15); __m256 acc[M]; EACH acc[i] = _mm256_setzero_ps();
    Fetch f(g, L, nc / 16, o == 0);
    for (int s = 0; s < nc / kSuper; s++) {
        __m256 sa[M], sm[M]; EACH sa[i] = sm[i] = _mm256_setzero_ps();
        for (int b = s * 16; b < s * 16 + 16; b++) {
            f.to(b); const I h = ld(g + size_t(b) * 64 + o * 4), w[4] = {_mm256_and_si256(h, two), _mm256_and_si256(_mm256_srli_epi16(h, 2), two), _mm256_and_si256(_mm256_srli_epi16(h, 4), two), _mm256_and_si256(_mm256_srli_epi16(h, 6), two)};
            const __m128i both = _mm_loadl_epi64((const __m128i*)(g + L.scales + size_t(b) * kRows + o));
            const __m256 sc = _mm256_cvtepi32_ps(_mm256_cvtepu8_epi32(_mm_and_si128(both, four_bits))), mn = _mm256_cvtepi32_ps(_mm256_cvtepu8_epi32(_mm_and_si128(_mm_srli_epi16(both, 4), four_bits)));
            EACH {
                I a = _mm256_setzero_si256(); for (int k = 0; k < 4; k++) a = dp(a, w[k], four(in[i].q + b * 16 + k * 4));
                const float xs = in[i].scale[b / 2]; sa[i] = _mm256_fmadd_ps(_mm256_cvtepi32_ps(a), _mm256_mul_ps(sc, _mm256_set1_ps(xs)), sa[i]); sm[i] = _mm256_fmadd_ps(mn, _mm256_set1_ps(xs * float(in[i].sum16[b])), sm[i]);
            }
        }
        const __m256 d = half8(g + L.d + size_t(s) * 32 + o * 2), dm = half8(g + L.dmin + size_t(s) * 32 + o * 2);
        EACH acc[i] = _mm256_fnmadd_ps(sm[i], dm, _mm256_fmadd_ps(sa[i], d, acc[i]));
    }
    EACH _mm256_storeu_ps(out[i] + o, acc[i]);
}

template <int M> static void t6(const uint8_t* g, const GroupLayout& L, int nc, int o, const QInput* in, float* const* out) {
    const I two = _mm256_set1_epi8(3); __m256 acc[M]; EACH acc[i] = _mm256_setzero_ps();
    Fetch f(g, L, nc / 16, o == 0, L.extra);
    for (int s = 0; s < nc / kSuper; s++) {
        __m256 sa[M]; EACH sa[i] = _mm256_setzero_ps();
        for (int b = s * 16; b < s * 16 + 16; b++) {
            f.to(b); const I h = ld(g + L.extra + size_t(b) * 64 + o * 4), w[4] = {_mm256_and_si256(h, two), _mm256_and_si256(_mm256_srli_epi16(h, 2), two), _mm256_and_si256(_mm256_srli_epi16(h, 4), two), _mm256_and_si256(_mm256_srli_epi16(h, 6), two)};
            const __m256 sc = i8f(g + L.scales + size_t(b) * kRows + o);
            EACH {
                I a = _mm256_setzero_si256(); for (int k = 0; k < 4; k++) a = dp(a, w[k], four(in[i].q + b * 16 + k * 4));
                sa[i] = _mm256_fmadd_ps(_mm256_fmadd_ps(_mm256_cvtepi32_ps(a), _mm256_set1_ps(16), _mm256_set1_ps(-24.5f * in[i].sum16[b])), _mm256_mul_ps(sc, _mm256_set1_ps(in[i].scale[b / 2])), sa[i]);
            }
        }
        const __m256 d = half8(g + L.d + size_t(s) * 32 + o * 2); EACH acc[i] = _mm256_fmadd_ps(sa[i], d, acc[i]);
    }
    EACH _mm256_storeu_ps(out[i] + o, acc[i]);
}

template <int M> static void group(const QMat& m, const GroupLayout& L, const uint8_t* g, const QInput* in, float* const* out) {
    for (int o = 0; o < 16; o += 8) switch (m.fmt) {
        case Fmt::N4: n4<M, 4>(g, L, m.nc, m.lut, o, in, out); break;
        case Fmt::S4: n4<M, 2>(g, L, m.nc, m.lut, o, in, out); break;
        case Fmt::K2: k2<M>(g, L, m.nc, o, in, out); break;
        case Fmt::K5: k5<M>(g, L, m.nc, o, in, out); break;
        case Fmt::K6: k6<M>(g, L, m.nc, o, in, out); break;
        case Fmt::B8: b8<M>(g, L, m.nc, o, in, out); break;
        case Fmt::BF: bf<M>(g, m.nc, o, in, out); break;
        case Fmt::FF: ff<M>(g, m.nc, o, in, out); break;
        case Fmt::T6: t6<M>(g, L, m.nc, o, in, out); break;
        case Fmt::X3: case Fmt::X2: break;  // handled by the caller
    }
}
static void matmul(const QMat& m0, const QInput* in, int n, float* out, size_t stride, int g0, int g1) {
    QMat m = m0; auto L = group_layout(m.fmt, m.nc); const size_t src = L.stride;
    static thread_local Buffer tmp;
    m.fmt = expanded(m0.fmt); const bool book = m.fmt != m0.fmt;
    if (book) { L = group_layout(m.fmt, m.nc); if (tmp.n < L.stride) tmp.reset(L.stride); }
    for (int gi = g0; gi < g1; gi++) {
        const uint8_t* g = m0.data + src * gi;
        if (book) { expand_group(m0.fmt, g, m.nc, tmp.p); g = tmp.p; }
        for (int i = 0; i < n;) {
            const int k = n - i >= 2 ? 2 : 1; float* o[2];
            for (int j = 0; j < k; j++) o[j] = out + (i + j) * stride + size_t(gi - g0) * kRows;
            if (k == 2) group<2>(m, L, g, in + i, o); else group<1>(m, L, g, in + i, o);
            i += k;
        }
    }
}
static void index_scan(const int8_t* q, const float* qs, int nq, int dim, const uint8_t* keys, const float* ks, int groups, float* out) {
    const I flip = _mm256_set1_epi8(-128), zero = _mm256_setzero_si256();
#ifdef MK_VNNI
    int32_t off[kIndexHeads]; for (int h = 0; h < nq; h++) { int t = 0; for (int c = 0; c < dim; c++) t += q[h * dim + c]; off[h] = -128 * t; }
#endif
    for (int g = 0; g < groups; g++) {
        const uint8_t* k = keys + size_t(g) * dim * 16; __m256 sum[2] = {_mm256_setzero_ps(), _mm256_setzero_ps()};
        for (int h0 = 0; h0 < nq; h0 += 4) {
            const int H = std::min(4, nq - h0); I d[4][2]; const int8_t* p = q + size_t(h0) * dim;
            for (int h = 0; h < H; h++) d[h][0] = d[h][1] =
#ifdef MK_VNNI
                _mm256_set1_epi32(off[h0 + h]);
            (void)flip;
#else
                zero;
#endif
            for (int c = 0; c < dim; c += 4) {  // both halves of a cache line in one go
                const uint8_t* at = k + size_t(c) * 16; if (!h0) _mm_prefetch((const char*)at + 8192, _MM_HINT_T0);
#ifdef MK_VNNI
                const I v0 = ld(at), v1 = ld(at + 32);
                for (int h = 0; h < H; h++) { const I f = four(p + h * dim + c); d[h][0] = _mm256_dpbusd_avx_epi32(d[h][0], v0, f); d[h][1] = _mm256_dpbusd_avx_epi32(d[h][1], v1, f); }
#else
                const I v0 = _mm256_xor_si256(ld(at), flip), v1 = _mm256_xor_si256(ld(at + 32), flip), m0 = _mm256_abs_epi8(v0), m1 = _mm256_abs_epi8(v1);
                for (int h = 0; h < H; h++) { const I f = four(p + h * dim + c); d[h][0] = dp(d[h][0], m0, _mm256_sign_epi8(f, v0)); d[h][1] = dp(d[h][1], m1, _mm256_sign_epi8(f, v1)); }
#endif
            }
            for (int h = 0; h < H; h++) for (int o = 0; o < 2; o++) sum[o] = _mm256_fmadd_ps(_mm256_cvtepi32_ps(_mm256_max_epi32(d[h][o], zero)), _mm256_set1_ps(qs[h0 + h]), sum[o]);
        }
        for (int o = 0; o < 2; o++) _mm256_storeu_ps(out + g * 16 + o * 8, _mm256_mul_ps(sum[o], _mm256_loadu_ps(ks + g * 16 + o * 8)));
    }
}
static int filter(const float* x, int n, float a, int* idx) {
    int m = 0; const __m256 t = _mm256_set1_ps(a);
    for (int i = 0; i < n; i += 8) { int k = _mm256_movemask_ps(_mm256_cmp_ps(_mm256_loadu_ps(x + i), t, _CMP_GT_OQ)); if (k) for (int j = 0; j < 8; j++) { idx[m] = i + j; m += (k >> j) & 1; } }
    return m;
}
#undef EACH
} }  // namespace mk
