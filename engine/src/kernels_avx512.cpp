#define MK_NS avx512
#define MK_AVX512 1
#include "kernels.h"
#include "vec.h"
#include "kernels_float.inl"
#include "iq_tables.h"

namespace mk { namespace avx512 {

using I = __m512i;
static inline I ld(const uint8_t* p) { return _mm512_loadu_si512(p); }
static inline I four(const int8_t* q) { int32_t v; std::memcpy(&v, q, 4); return _mm512_set1_epi32(v); }
static inline I shl(I x, int s) { return s >= 0 ? _mm512_sll_epi16(x, _mm_cvtsi32_si128(s)) : _mm512_srl_epi16(x, _mm_cvtsi32_si128(-s)); }
static inline I neg_if(I x, __mmask64 m) { return _mm512_mask_sub_epi8(x, m, _mm512_setzero_si512(), x); }
static inline __m512 half16(const uint8_t* p) { return _mm512_cvtph_ps(_mm256_loadu_si256((const __m256i*)p)); }
static inline __m512 i8f(const uint8_t* p) { return _mm512_cvtepi32_ps(_mm512_cvtepi8_epi32(_mm_loadu_si128((const __m128i*)p))); }
static inline __m512 u8f(const uint8_t* p) { return _mm512_cvtepi32_ps(_mm512_cvtepu8_epi32(_mm_loadu_si128((const __m128i*)p))); }
static inline I lut16(const int8_t* t) { return _mm512_broadcast_i32x4(_mm_loadu_si128((const __m128i*)t)); }

struct X3Tables {
    alignas(64) uint8_t t[4][256];
    X3Tables() { for (int i = 0; i < 256; i++) for (int k = 0; k < 4; k++) t[k][i] = kMagIQ3XXS[(kGridIQ3XXS[i] >> (3 * k)) & 7]; }
};
static const X3Tables kX3;

#define EACH for (int i = 0; i < M; i++)

// Brings the group after this one into the cache while this one is computed. The hardware does not do it by itself, since a
// group is read as several short streams.
struct Fetch {
    const char *p, *from; size_t stride; int steps;
    Fetch(const uint8_t* g, const GroupLayout& L, int n, size_t skip = 0) : p((const char*)g + L.stride + skip), from(p), stride(L.stride - skip), steps(n) {}
    void to(int i) { for (const char* e = from + stride * (i + 1) / steps; p < e; p += 64) _mm_prefetch(p, _MM_HINT_T0); }
};
template <int M> static void x3(const uint8_t* g, const GroupLayout& L, int nc, const QInput* in, float* const* out) {
    __m512 acc[M]; EACH acc[i] = _mm512_setzero_ps();
    I T[4][4]; for (int p = 0; p < 4; p++) for (int j = 0; j < 4; j++) T[p][j] = _mm512_load_si512(kX3.t[p] + 64 * j);
    Fetch f(g, L, nc / 32);
    for (int s = 0; s < nc / kSuper; s++) {
        __m512 sa[M]; EACH sa[i] = _mm512_setzero_ps();
        for (int b = s * 8; b < s * 8 + 8; b++) {
            f.to(b); I ia[M]; EACH ia[i] = _mm512_setzero_si512();
            for (int c = b * 2; c < b * 2 + 2; c++) {
                I idx = ld(g + size_t(c) * 64); __mmask64 top = _mm512_movepi8_mask(idx);
                const uint8_t* sg = g + L.extra + size_t(c) * 32;
                for (int p = 0; p < 4; p++) {
                    I mag = _mm512_mask_blend_epi8(top, _mm512_permutex2var_epi8(T[p][0], idx, T[p][1]), _mm512_permutex2var_epi8(T[p][2], idx, T[p][3]));
                    uint64_t nm; std::memcpy(&nm, sg + 8 * p, 8); __mmask64 neg = _cvtu64_mask64(nm);
                    EACH ia[i] = _mm512_dpbusd_epi32(ia[i], mag, neg_if(four(in[i].qp + c * 16 + p * 4), neg));
                }
            }
            __m512 sc = u8f(g + L.scales + size_t(b) * kRows);
            EACH sa[i] = _mm512_fmadd_ps(_mm512_cvtepi32_ps(ia[i]), _mm512_mul_ps(sc, _mm512_set1_ps(in[i].scale[b])), sa[i]);
        }
        __m512 d = _mm512_mul_ps(half16(g + L.d + size_t(s) * 32), _mm512_set1_ps(0.25f));
        EACH acc[i] = _mm512_fmadd_ps(sa[i], d, acc[i]);
    }
    EACH _mm512_storeu_ps(out[i], acc[i]);
}

template <int M> static void n4(const uint8_t* g, const GroupLayout& L, int nc, uint32_t lut, const QInput* in, float* const* out) {
    alignas(16) int8_t mt[16]; for (int i = 0; i < 16; i++) mt[i] = kLut[lut][i] < 0 ? -kLut[lut][i] : kLut[lut][i];
    const I mags = lut16(mt), nib = _mm512_set1_epi8(15), bit3 = _mm512_set1_epi8(8);
    __m512 acc[M]; EACH acc[i] = _mm512_setzero_ps();
    Fetch f(g, L, nc / 32);
    for (int s = 0; s < nc / kSuper; s++) {
        __m512 sa[M]; EACH sa[i] = _mm512_setzero_ps();
        for (int b = s * 8; b < s * 8 + 8; b++) {
            f.to(b); I ia[M]; EACH ia[i] = _mm512_setzero_si512();
            for (int c = b * 4; c < b * 4 + 4; c++) {
                I v = ld(g + size_t(c) * 64), lo = _mm512_and_si512(v, nib), hi = _mm512_and_si512(_mm512_srli_epi16(v, 4), nib);
                I ml = _mm512_shuffle_epi8(mags, lo), mh = _mm512_shuffle_epi8(mags, hi);
                __mmask64 nl = _mm512_testn_epi8_mask(lo, bit3), nh = _mm512_testn_epi8_mask(hi, bit3);
                EACH {
                    ia[i] = _mm512_dpbusd_epi32(ia[i], ml, neg_if(four(in[i].q + c * 8), nl));
                    ia[i] = _mm512_dpbusd_epi32(ia[i], mh, neg_if(four(in[i].q + c * 8 + 4), nh));
                }
            }
            __m512 sc = i8f(g + L.scales + size_t(b) * kRows);
            EACH sa[i] = _mm512_fmadd_ps(_mm512_cvtepi32_ps(ia[i]), _mm512_mul_ps(sc, _mm512_set1_ps(in[i].scale[b])), sa[i]);
        }
        __m512 d = half16(g + L.d + size_t(s) * 32);
        if (lut == LUT_IQ3XXS) d = _mm512_mul_ps(d, _mm512_set1_ps(0.25f));
        EACH acc[i] = _mm512_fmadd_ps(sa[i], d, acc[i]);
    }
    EACH _mm512_storeu_ps(out[i], acc[i]);
}

template <int M> static void k5(const uint8_t* g, const GroupLayout& L, int nc, const QInput* in, float* const* out) {
    const I nib = _mm512_set1_epi8(15), b4 = _mm512_set1_epi8(16);
    __m512 acc[M]; EACH acc[i] = _mm512_setzero_ps();
    Fetch f(g, L, nc / 32);
    for (int s = 0; s < nc / kSuper; s++) {
        __m512 sa[M], sm[M]; EACH sa[i] = sm[i] = _mm512_setzero_ps();
        for (int b = s * 8; b < s * 8 + 8; b++) {
            f.to(b); I ia[M]; EACH ia[i] = _mm512_setzero_si512();
            I h = ld(g + L.extra + size_t(b) * 64);
            for (int k = 0; k < 4; k++) {
                const int c = b * 4 + k;
                I v = ld(g + size_t(c) * 64);
                // bits 2k and 2k+1 of h move to bit 4
                I hl = _mm512_and_si512(shl(h, 4 - 2 * k), b4);
                I hh = _mm512_and_si512(shl(h, 3 - 2 * k), b4);
                I lo = _mm512_or_si512(_mm512_and_si512(v, nib), hl), hi = _mm512_or_si512(_mm512_and_si512(_mm512_srli_epi16(v, 4), nib), hh);
                EACH { ia[i] = _mm512_dpbusd_epi32(ia[i], lo, four(in[i].q + c * 8)); ia[i] = _mm512_dpbusd_epi32(ia[i], hi, four(in[i].q + c * 8 + 4)); }
            }
            __m512 sc = u8f(g + L.scales + size_t(b) * kRows), mn = u8f(g + L.mins + size_t(b) * kRows);
            EACH {
                float xs = in[i].scale[b];
                sa[i] = _mm512_fmadd_ps(_mm512_cvtepi32_ps(ia[i]), _mm512_mul_ps(sc, _mm512_set1_ps(xs)), sa[i]);
                sm[i] = _mm512_fmadd_ps(mn, _mm512_set1_ps(xs * float(in[i].sum16[2 * b] + in[i].sum16[2 * b + 1])), sm[i]);
            }
        }
        __m512 d = half16(g + L.d + size_t(s) * 32), dm = half16(g + L.dmin + size_t(s) * 32);
        EACH acc[i] = _mm512_fnmadd_ps(sm[i], dm, _mm512_fmadd_ps(sa[i], d, acc[i]));
    }
    EACH _mm512_storeu_ps(out[i], acc[i]);
}

template <int M> static void k6(const uint8_t* g, const GroupLayout& L, int nc, const QInput* in, float* const* out) {
    const I nib = _mm512_set1_epi8(15), h2 = _mm512_set1_epi8(0x30);
    __m512 acc[M]; EACH acc[i] = _mm512_setzero_ps();
    Fetch f(g, L, nc / 16);
    for (int s = 0; s < nc / kSuper; s++) {
        __m512 sa[M]; EACH sa[i] = _mm512_setzero_ps();
        for (int b = s * 16; b < s * 16 + 16; b++) {
            f.to(b); I v0 = ld(g + size_t(b) * 128), v1 = ld(g + size_t(b) * 128 + 64), h = ld(g + L.extra + size_t(b) * 64);
            I w0 = _mm512_or_si512(_mm512_and_si512(v0, nib), _mm512_and_si512(_mm512_slli_epi16(h, 4), h2));
            I w1 = _mm512_or_si512(_mm512_and_si512(_mm512_srli_epi16(v0, 4), nib), _mm512_and_si512(_mm512_slli_epi16(h, 2), h2));
            I w2 = _mm512_or_si512(_mm512_and_si512(v1, nib), _mm512_and_si512(h, h2));
            I w3 = _mm512_or_si512(_mm512_and_si512(_mm512_srli_epi16(v1, 4), nib), _mm512_and_si512(_mm512_srli_epi16(h, 2), h2));
            __m512 sc = i8f(g + L.scales + size_t(b) * kRows);
            EACH {
                const int8_t* q = in[i].q + b * 16;
                I a = _mm512_set1_epi32(-32 * in[i].sum16[b]);
                a = _mm512_dpbusd_epi32(a, w0, four(q)); a = _mm512_dpbusd_epi32(a, w1, four(q + 4));
                a = _mm512_dpbusd_epi32(a, w2, four(q + 8)); a = _mm512_dpbusd_epi32(a, w3, four(q + 12));
                sa[i] = _mm512_fmadd_ps(_mm512_cvtepi32_ps(a), _mm512_mul_ps(sc, _mm512_set1_ps(in[i].scale[b / 2])), sa[i]);
            }
        }
        __m512 d = half16(g + L.d + size_t(s) * 32);
        EACH acc[i] = _mm512_fmadd_ps(sa[i], d, acc[i]);
    }
    EACH _mm512_storeu_ps(out[i], acc[i]);
}

template <int M> static void b8(const uint8_t* g, const GroupLayout& L, int nc, const QInput* in, float* const* out) {
    __m512 acc[M]; EACH acc[i] = _mm512_setzero_ps();
    Fetch f(g, L, nc / 32);
    for (int b = 0; b < nc / 32; b++) {
        f.to(b); I ia[M]; EACH ia[i] = _mm512_setzero_si512();
        for (int c = b * 8; c < b * 8 + 8; c++) {
            I w = ld(g + size_t(c) * 64), mag = _mm512_abs_epi8(w); __mmask64 neg = _mm512_movepi8_mask(w);
            EACH ia[i] = _mm512_dpbusd_epi32(ia[i], mag, neg_if(four(in[i].q + c * 4), neg));
        }
        __m512 sc = half16(g + L.scales + size_t(b) * 32);
        EACH acc[i] = _mm512_fmadd_ps(_mm512_cvtepi32_ps(ia[i]), _mm512_mul_ps(sc, _mm512_set1_ps(in[i].scale[b])), acc[i]);
    }
    EACH _mm512_storeu_ps(out[i], acc[i]);
}

template <int M> static void bf(const uint8_t* g, int nc, const QInput* in, float* const* out) {
    __m512 acc[M][4]; EACH for (auto& a : acc[i]) a = _mm512_setzero_ps();
    for (int c = 0; c < nc; c += 4) for (int u = 0; u < 4; u++) {
        __m512 w = _mm512_castsi512_ps(_mm512_slli_epi32(_mm512_cvtepu16_epi32(_mm256_loadu_si256((const __m256i*)(g + size_t(c + u) * 32))), 16));
        EACH acc[i][u] = _mm512_fmadd_ps(w, _mm512_set1_ps(in[i].x[c + u]), acc[i][u]);
    }
    EACH _mm512_storeu_ps(out[i], _mm512_add_ps(_mm512_add_ps(acc[i][0], acc[i][1]), _mm512_add_ps(acc[i][2], acc[i][3])));
}

template <int M> static void ff(const uint8_t* g, int nc, const QInput* in, float* const* out) {
    __m512 acc[M]; EACH acc[i] = _mm512_setzero_ps();
    for (int c = 0; c < nc; c++) { __m512 w = _mm512_loadu_ps(g + size_t(c) * 64); EACH acc[i] = _mm512_fmadd_ps(w, _mm512_set1_ps(in[i].x[c]), acc[i]); }
    EACH _mm512_storeu_ps(out[i], acc[i]);
}
template <int M> static void t6(const uint8_t* g, const GroupLayout& L, int nc, const QInput* in, float* const* out) {
    const I two = _mm512_set1_epi8(3); __m512 acc[M]; EACH acc[i] = _mm512_setzero_ps();
    Fetch f(g, L, nc / 16, L.extra);
    for (int s = 0; s < nc / kSuper; s++) {
        __m512 sa[M]; EACH sa[i] = _mm512_setzero_ps();
        for (int b = s * 16; b < s * 16 + 16; b++) {
            f.to(b); const I h = ld(g + L.extra + size_t(b) * 64), w0 = _mm512_and_si512(h, two), w1 = _mm512_and_si512(_mm512_srli_epi16(h, 2), two), w2 = _mm512_and_si512(_mm512_srli_epi16(h, 4), two), w3 = _mm512_and_si512(_mm512_srli_epi16(h, 6), two);
            const __m512 sc = i8f(g + L.scales + size_t(b) * kRows);
            EACH {
                const int8_t* q = in[i].q + b * 16; I a = _mm512_dpbusd_epi32(_mm512_setzero_si512(), w0, four(q)); a = _mm512_dpbusd_epi32(a, w1, four(q + 4)); a = _mm512_dpbusd_epi32(a, w2, four(q + 8)); a = _mm512_dpbusd_epi32(a, w3, four(q + 12));
                sa[i] = _mm512_fmadd_ps(_mm512_fmadd_ps(_mm512_cvtepi32_ps(a), _mm512_set1_ps(16), _mm512_set1_ps(-24.5f * in[i].sum16[b])), _mm512_mul_ps(sc, _mm512_set1_ps(in[i].scale[b / 2])), sa[i]);
            }
        }
        const __m512 d = half16(g + L.d + size_t(s) * 32); EACH acc[i] = _mm512_fmadd_ps(sa[i], d, acc[i]);
    }
    EACH _mm512_storeu_ps(out[i], acc[i]);
}

template <int M> static void group(const QMat& m, const GroupLayout& L, const uint8_t* g, const QInput* in, float* const* out) {
    switch (m.fmt) {
        case Fmt::X3: x3<M>(g, L, m.nc, in, out); break;
        case Fmt::N4: n4<M>(g, L, m.nc, m.lut, in, out); break;
        case Fmt::K5: k5<M>(g, L, m.nc, in, out); break;
        case Fmt::K6: k6<M>(g, L, m.nc, in, out); break;
        case Fmt::B8: b8<M>(g, L, m.nc, in, out); break;
        case Fmt::BF: bf<M>(g, m.nc, in, out); break;
        case Fmt::FF: ff<M>(g, m.nc, in, out); break;
        case Fmt::T6: t6<M>(g, L, m.nc, in, out); break;
    }
}
static void matmul(const QMat& m, const QInput* in, int n, float* out, size_t stride, int g0, int g1) {
    const auto L = group_layout(m.fmt, m.nc);
    for (int gi = g0; gi < g1; gi++) {
        const uint8_t* g = m.data + L.stride * gi;
        for (int i = 0; i < n;) {
            const int k = n - i >= 4 ? 4 : n - i; float* o[4];
            for (int j = 0; j < k; j++) o[j] = out + (i + j) * stride + size_t(gi - g0) * kRows;
            switch (k) { case 4: group<4>(m, L, g, in + i, o); break; case 3: group<3>(m, L, g, in + i, o); break;
                         case 2: group<2>(m, L, g, in + i, o); break; default: group<1>(m, L, g, in + i, o); }
            i += k;
        }
    }
}
template <int M> static void scan_groups(const int8_t* q, const __m512* s, const I* off, int nq, int dim, const uint8_t* k, const float* ks, float* out) {
    const size_t next = size_t(dim) * 16; __m512 sum[M]; EACH sum[i] = _mm512_setzero_ps();
    for (int h0 = 0; h0 < nq; h0 += 4) {
        const int H = std::min(4, nq - h0); I d[4][M]; for (int h = 0; h < 4; h++) EACH d[h][i] = off[std::min(h0 + h, nq - 1)];
        const int8_t *q0 = q + size_t(h0) * dim, *q1 = q0 + (H > 1 ? dim : 0), *q2 = q0 + (H > 2 ? 2 * dim : 0), *q3 = q0 + (H > 3 ? 3 * dim : 0);
        for (int c = 0; c < dim; c += 4) {
            const I a0 = four(q0 + c), a1 = four(q1 + c), a2 = four(q2 + c), a3 = four(q3 + c);
            EACH { _mm_prefetch((const char*)k + i * next + size_t(c) * 16 + 8192, _MM_HINT_T0); const I v = ld(k + i * next + size_t(c) * 16); d[0][i] = _mm512_dpbusd_epi32(d[0][i], v, a0); d[1][i] = _mm512_dpbusd_epi32(d[1][i], v, a1); d[2][i] = _mm512_dpbusd_epi32(d[2][i], v, a2); d[3][i] = _mm512_dpbusd_epi32(d[3][i], v, a3); }
        }
        for (int h = 0; h < H; h++) EACH sum[i] = _mm512_fmadd_ps(_mm512_cvtepi32_ps(_mm512_max_epi32(d[h][i], _mm512_setzero_si512())), s[h0 + h], sum[i]);
    }
    EACH _mm512_storeu_ps(out + i * 16, _mm512_mul_ps(sum[i], _mm512_loadu_ps(ks + i * 16)));
}
static void index_scan(const int8_t* q, const float* qs, int nq, int dim, const uint8_t* keys, const float* ks, int groups, float* out) {
    I off[kIndexHeads]; __m512 s[kIndexHeads];
    for (int h = 0; h < nq; h++) { int t = 0; for (int c = 0; c < dim; c++) t += q[h * dim + c]; off[h] = _mm512_set1_epi32(-128 * t); s[h] = _mm512_set1_ps(qs[h]); }
    int g = 0; const size_t next = size_t(dim) * 16;
    for (; g + 4 <= groups; g += 4) scan_groups<4>(q, s, off, nq, dim, keys + g * next, ks + g * 16, out + g * 16);
    for (; g < groups; g++) scan_groups<1>(q, s, off, nq, dim, keys + g * next, ks + g * 16, out + g * 16);
}
// n is a multiple of 16; idx needs room for 16 extra entries.
static int filter(const float* x, int n, float a, int* idx) {
    int m = 0; const __m512 t = _mm512_set1_ps(a); I at = _mm512_setr_epi32(0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15);
    for (int i = 0; i < n; i += 16, at = _mm512_add_epi32(at, _mm512_set1_epi32(16))) {
        __mmask16 k = _mm512_cmp_ps_mask(_mm512_loadu_ps(x + i), t, _CMP_GT_OQ);
        if (k) { _mm512_storeu_si512(idx + m, _mm512_maskz_compress_epi32(k, at)); for (unsigned b = k; b; b &= b - 1) m++; }
    }
    return m;
}
#undef EACH
} }  // namespace mk::avx512

namespace mk {
extern const Kernels kAvx512;
const Kernels kAvx512 = {"avx512", true, avx512::quantize, avx512::matmul, MK_FLOAT_KERNELS, avx512::index_scan, avx512::filter};
}
