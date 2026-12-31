#define MK_NS avx512
#define MK_AVX512 1
#include <algorithm>
#include <vector>

#include "kernels.h"
#include "vec.h"
#include "kernels_float.inl"
#include "iq_tables.h"

namespace mk { namespace avx512 {

using I = __m512i;
#ifdef _MSC_VER
#define ALWAYS_INLINE __forceinline
#else
#define ALWAYS_INLINE __attribute__((always_inline)) inline
#endif
static inline I ld(const uint8_t* p) { return _mm512_loadu_si512(p); }
static inline I four(const int8_t* q) { int32_t v; std::memcpy(&v, q, 4); return _mm512_set1_epi32(v); }
static inline I shl(I x, int s) { return s >= 0 ? _mm512_sll_epi16(x, _mm_cvtsi32_si128(s)) : _mm512_srl_epi16(x, _mm_cvtsi32_si128(-s)); }
// n + the products of unsigned x with four inputs, which every lane shares.
static inline I dot(I n, I x, const int8_t* q) {
#if defined(__GNUC__)
    __asm__("vpdpbusd %2%{1to16%}, %1, %0" : "+v"(n) : "v"(x), "m"(*(const int32_t(*)[1])q)); return n;  // compilers use two instructions for this
#else
    return _mm512_dpbusd_epi32(n, x, four(q));
#endif
}
static inline __m512 half16(const uint8_t* p) { return _mm512_cvtph_ps(_mm256_loadu_si256((const __m256i*)p)); }
static inline __m512 i8f(const uint8_t* p) { return _mm512_cvtepi32_ps(_mm512_cvtepi8_epi32(_mm_loadu_si128((const __m128i*)p))); }
static inline __m512 u8f(const uint8_t* p) { return _mm512_cvtepi32_ps(_mm512_cvtepu8_epi32(_mm_loadu_si128((const __m128i*)p))); }
static inline I lut16(const int8_t* t) { return _mm512_broadcast_i32x4(_mm_loadu_si128((const __m128i*)t)); }

// The layouts with codebooks of four 3-bit magnitudes: turns 64 entries and their signs into 256 weights, as unsigned bytes: the
// weight + 62. A lookup in 256 entries takes four permutations, so it fetches the 3-bit levels of two weights at a time.
// The tables are made by the compiler: code of this file that ran at start would stop the program on a CPU without AVX-512.
template <int N> struct Levels {
    alignas(64) uint8_t t[2][N] = {}, v[16] = {};
    constexpr Levels(const uint16_t (&grid)[N], const uint8_t (&mag)[8]) {
        for (int i = 0; i < N; i++) for (int h = 0; h < 2; h++) t[h][i] = uint8_t(((grid[i] >> (6 * h)) & 7) | ((grid[i] >> (6 * h + 3)) & 7) << 4);
        for (int i = 0; i < 8; i++) { v[i] = uint8_t(62 + mag[i]); v[i + 8] = uint8_t(62 - mag[i]); }  // bit 3: negative
    }
};
static constexpr Levels<256> kSmallBook(kGridIQ3XXS, kMagIQ3XXS);
static constexpr Levels<512> kLargeBook(kGridIQ3S, kMagIQ3S);
template <Fmt F> struct Book {
    static constexpr int parts = F == Fmt::Y3 ? 8 : 4;
    I t[2][parts], value, b6 = _mm512_set1_epi8(64), minus = _mm512_set1_epi8(8);
    __m512 odd = _mm512_setr_ps(1, 3, 5, 7, 9, 11, 13, 15, 17, 19, 21, 23, 25, 27, 29, 31);
    Book() {
        const uint8_t* from = F == Fmt::Y3 ? kLargeBook.t[0] : kSmallBook.t[0]; value = lut16((const int8_t*)(F == Fmt::Y3 ? kLargeBook.v : kSmallBook.v));
        for (int h = 0; h < 2; h++) for (int j = 0; j < parts; j++) t[h][j] = ld(from + 64 * (h * parts + j));
    }
    ALWAYS_INLINE void weights(const uint8_t* g, const GroupLayout& L, size_t c, I* w) const {  // of the inputs 16c..16c+15
        const I e = ld(g + c * 64); const __mmask64 m6 = _mm512_test_epi8_mask(e, b6), m7 = _mm512_movepi8_mask(e); uint64_t neg[4]; signs3(F, g, L, c, neg);
        __mmask64 m8 = 0; if constexpr (F == Fmt::Y3) m8 = _cvtu64_mask64(ninth3(g, L, c));
        for (int h = 0; h < 2; h++) {
            auto part = [&](int j) { return _mm512_mask_permutexvar_epi8(_mm512_permutexvar_epi8(e, t[h][j]), m6, e, t[h][j + 1]); };
            I two = _mm512_mask_blend_epi8(m7, part(0), part(2)); if constexpr (F == Fmt::Y3) two = _mm512_mask_blend_epi8(m8, two, _mm512_mask_blend_epi8(m7, part(4), part(6)));
            const I next = _mm512_srli_epi16(two, 4);
            w[2 * h] = _mm512_shuffle_epi8(value, _mm512_mask_add_epi8(two, _cvtu64_mask64(neg[2 * h]), two, minus)); w[2 * h + 1] = _mm512_shuffle_epi8(value, _mm512_mask_add_epi8(next, _cvtu64_mask64(neg[2 * h + 1]), next, minus));
        }
    }
    ALWAYS_INLINE __m512 scale(const uint8_t* g, const GroupLayout& L, size_t b) const {  // of the inputs 32b..32b+31
        if constexpr (F == Fmt::X3) return u8f(g + L.scales + b * kRows);
        const I both = _mm512_cvtepu8_epi32(_mm_loadu_si128((const __m128i*)(g + L.scales + (b >> 1) * kRows))); return _mm512_permutexvar_ps(b & 1 ? _mm512_srli_epi32(both, 4) : both, odd);
    }
};
template <int N> struct X2Tables {
    alignas(64) uint8_t first[N] = {}, last[N] = {};  // the 2-bit magnitudes of an entry's inputs 0-3 and 4-7
    // t[k]: from a magnitude (bits 0-1) and three signs with the parity of the four (2-5) the k-th of the four weights, + 43
    alignas(64) uint8_t t[4][64] = {};
    constexpr X2Tables(const uint16_t (&grid)[N]) {
        for (int e = 0; e < N; e++) { first[e] = uint8_t(grid[e]); last[e] = uint8_t(grid[e] >> 8); }
        for (int i = 0; i < 64; i++) for (int k = 0; k < 4; k++) { const int s = i >> 2, neg = k < 3 || N == 1024 ? (s >> k) & 1 : (0x6996 >> s) & 1, m = kMagIQ2[i & 3]; t[k][i] = uint8_t(43 + (neg ? -m : m)); }
    }
};
static constexpr X2Tables<512> kX2(kGridIQ2XS);
static constexpr X2Tables<256> kX1(kGridIQ2XXS);
static constexpr X2Tables<1024> kY2(kGridIQ2S);  // whose fourth sign is there itself
// Two lookups in the codebook turn 64 entries into the 2-bit magnitudes of 512 weights, a third kind adds the signs. The weights
// are taken + 43 to make them unsigned, which the sums of the inputs put right.
template <Fmt F> struct Book2 {
    static constexpr int parts = F == Fmt::Y2 ? 16 : F == Fmt::X2 ? 8 : 4;
    I A[parts], B[parts], W[4], two = _mm512_set1_epi8(3), b6 = _mm512_set1_epi8(64), ninth = _mm512_set1_epi16(int16_t(0x8800)), top = _mm512_set1_epi16(int16_t(0x8000));
    __m512 odd = _mm512_setr_ps(1, 3, 5, 7, 9, 11, 13, 15, 17, 19, 21, 23, 25, 27, 29, 31);
    Book2() { const auto from = [&](const auto& x) { for (int j = 0; j < parts; j++) { A[j] = ld(x.first + 64 * j); B[j] = ld(x.last + 64 * j); } for (int k = 0; k < 4; k++) W[k] = ld(x.t[k]); }; if constexpr (F == Fmt::X2) from(kX2); else if constexpr (F == Fmt::X1) from(kX1); else from(kY2); }
    // For the 64 entries: the byte of its row in `more`, and there the ninth bit of its number.
    I row = _mm512_add_epi32(_mm512_broadcast_i32x4(_mm_setr_epi8(0, 0, 1, 1, 2, 2, 3, 3, 0, 0, 1, 1, 2, 2, 3, 3)), _mm512_setr_epi32(0, 0, 0, 0, 0x04040404, 0x04040404, 0x04040404, 0x04040404, 0x08080808, 0x08080808, 0x08080808, 0x08080808, 0x0C0C0C0C, 0x0C0C0C0C, 0x0C0C0C0C, 0x0C0C0C0C));
    I bit8 = _mm512_broadcast_i32x4(_mm_setr_epi32(0x04010401, 0x04010401, 0x40104010, 0x40104010));
    struct Block { I mag[2], sign[2]; };  // of 32 inputs
    ALWAYS_INLINE Block block(const uint8_t* at, [[maybe_unused]] const uint8_t* more) const {  // more: the upper bits of Y2's entries
        const I e = ld(at), h = ld(at + 64);
        const __mmask64 m6 = _mm512_test_epi8_mask(e, b6), m7 = _mm512_movepi8_mask(e);
        [[maybe_unused]] __mmask64 m8 = 0, m9 = 0;
        if constexpr (F == Fmt::Y2) {
            const I x = _mm512_shuffle_epi8(_mm512_broadcast_i32x4(_mm_loadu_si128((const __m128i*)more)), row); m8 = _mm512_test_epi8_mask(x, bit8); m9 = _mm512_test_epi8_mask(x, _mm512_add_epi8(bit8, bit8));
        }
        auto look = [&](const I* T) {
            auto pair = [&](int j) { return _mm512_mask_permutexvar_epi8(_mm512_permutexvar_epi8(e, T[j]), m6, e, T[j + 1]); };
            const I low = _mm512_mask_blend_epi8(m7, pair(0), pair(2)); if constexpr (F == Fmt::X1) return low;
            else if constexpr (F == Fmt::Y2) {
                auto half = [&](int j) { return _mm512_mask_blend_epi8(m8, _mm512_mask_blend_epi8(m7, pair(j), pair(j + 2)), _mm512_mask_blend_epi8(m7, pair(j + 4), pair(j + 6))); };
                return _mm512_mask_blend_epi8(m9, half(0), half(8));
            } else return _mm512_mask_blend_epi8(_mm512_movepi8_mask(_mm512_ternarylogic_epi64(top, h, _mm512_srli_epi16(h, 4), 0xCA)), low, _mm512_mask_blend_epi8(m7, pair(4), pair(6)));
        };
        const I a = look(A), z = look(B), signs = F == Fmt::Y2 ? h : _mm512_ternarylogic_epi64(ninth, _mm512_slli_epi16(h, 8), h, 0xCA);
        return {{_mm512_unpacklo_epi8(a, z), _mm512_unpackhi_epi8(a, z)}, {_mm512_slli_epi16(signs, 2), _mm512_srli_epi16(signs, 2)}};
    }
    ALWAYS_INLINE void weights(const Block& x, int half, I* w) const {  // of sixteen of them
        const I m = x.mag[half], s = x.sign[half]; auto part = [&](I m, int k) { return _mm512_permutexvar_epi8(_mm512_ternarylogic_epi64(two, m, s, 0xCA), W[k]); };
        w[0] = part(m, 0); w[1] = part(_mm512_srli_epi16(m, 2), 1); w[2] = part(_mm512_srli_epi16(m, 4), 2); w[3] = part(_mm512_srli_epi16(m, 6), 3);
    }
    // Of the inputs 32b + 16half and on. The lookup reads the lowest four bits of each number only.
    ALWAYS_INLINE __m512 scale(const uint8_t* g, const GroupLayout& L, size_t b, int half) const {
        if constexpr (F == Fmt::X1) {
            const I h = ld(g + b * 128 + 64), low = _mm512_ternarylogic_epi64(_mm512_set1_epi32(2), _mm512_srli_epi32(h, 14), _mm512_srli_epi32(h, 11), 0xCA), high = _mm512_ternarylogic_epi64(_mm512_set1_epi32(8), _mm512_srli_epi32(h, 28), _mm512_srli_epi32(h, 25), 0xCA);
            return _mm512_permutexvar_ps(_mm512_ternarylogic_epi64(_mm512_set1_epi32(12), high, low, 0xCA), odd);
        }
        const uint8_t* at = g + L.scales + b * kRows; const I both = _mm512_cvtepu8_epi32(_mm_loadu_si128((const __m128i*)at)); return _mm512_permutexvar_ps(half ? _mm512_srli_epi32(both, 4) : both, odd);
    }
};
// R2, R3 and R4. The weights are made unsigned by adding 127. A window comes out of its word with one instruction, which reads it as a circle.
alignas(32) static constexpr uint8_t kBack[32] = {31, 30, 29, 28, 27, 26, 25, 24, 23, 22, 21, 20, 19, 18, 17, 16, 15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0};
template <Fmt F> struct Ring {
    I value, own = _mm512_set1_epi8(F == Fmt::R3 ? 31 : 15), at[4]; __m512 step;
    explicit Ring(const RingTable& t) {
        const __m256i v = _mm256_add_epi8(_mm256_loadu_si256((const __m256i*)t.value), _mm256_set1_epi8(127));
        value = _mm512_inserti64x4(_mm512_castsi256_si512(v), _mm256_sub_epi8(_mm256_set1_epi8(-2), _mm256_permutexvar_epi8(_mm256_load_si256((const __m256i*)kBack), v)), 1); step = _mm512_loadu_ps(t.step);
        for (int j = 0; j < 4; j++) at[j] = _mm512_set1_epi64(0x3830282018100800 + 0x0202020202020202 * j);
    }
    ALWAYS_INLINE void weights(const uint8_t* r, I* w) const {  // of a ring: w[4h + j] holds the inputs 8j..8j+7 of the rows of half h
        for (int h = 0; h < 2; h++) {
            const I x = ld(r + h * 64), p = F == Fmt::R2 ? x : ld(r + 128 + (F == Fmt::R4 ? h * 64 : 0));
            for (int j = 0; j < 4; j++) {
                I i = _mm512_multishift_epi64_epi8(at[j], x);
                if (F != Fmt::R2) i = _mm512_ternarylogic_epi64(shl(p, F == Fmt::R3 ? 5 - 4 * h - j : 4 - 2 * j), i, own, 0xD8);  // own ? i : plane bits
                w[4 * h + j] = _mm512_permutexvar_epi8(i, value);
            }
        }
    }
    ALWAYS_INLINE __m512 scale(const uint8_t* g, const GroupLayout& L, size_t b) const {
        const __m128i v = _mm_loadl_epi64((const __m128i*)(g + L.scales + (b >> 1) * 8)); return _mm512_permutexvar_ps(_mm512_cvtepu8_epi32(_mm_unpacklo_epi8(v, _mm_srli_epi16(v, 4))), step);
    }
};
static inline __m512 sizes(const uint8_t* g, const GroupLayout& L) { return _mm512_castsi512_ps(_mm512_slli_epi32(_mm512_cvtepu16_epi32(_mm256_loadu_si256((const __m256i*)(g + L.d))), 16)); }
// The two sums that each row has in one of these, in the order of the rows.
static inline __m512 row_sums(I a, I b) { const __m512 x = _mm512_castsi512_ps(a), y = _mm512_castsi512_ps(b); return _mm512_cvtepi32_ps(_mm512_add_epi32(_mm512_castps_si512(_mm512_shuffle_ps(x, y, 0x88)), _mm512_castps_si512(_mm512_shuffle_ps(x, y, 0xDD)))); }
static inline I eight(const int8_t* q) { int64_t v; std::memcpy(&v, q, 8); return _mm512_set1_epi64(v); }

#define EACH for (int i = 0; i < M; i++)

// Weights are made unsigned by adding a constant, which the sums of the inputs put right.
static inline I start(const QInput& x, int b, int shift) { return _mm512_set1_epi32(-shift * (x.sum16[2 * b] + x.sum16[2 * b + 1])); }  // for 32 inputs
template <int M, Fmt F> static void book3(const uint8_t* g, const GroupLayout& L, int nc, const QInput* in, float* const* out) {
    __m512 acc[M]; EACH acc[i] = _mm512_setzero_ps();
    const Book<F> book; Fetch f(g, L, nc / 32);
    for (int s = 0; s < nc / kSuper; s++) {
        __m512 sa[M]; EACH sa[i] = _mm512_setzero_ps();
        for (int b = s * 8; b < s * 8 + 8; b++) {
            f.to(b); I ia[M]; EACH ia[i] = start(in[i], b, 62);
            for (int c = b * 2; c < b * 2 + 2; c++) {
                I w[4]; book.weights(g, L, c, w);
                for (int p = 0; p < 4; p++) EACH ia[i] = dot(ia[i], w[p], in[i].qp + c * 16 + p * 4);
            }
            __m512 sc = book.scale(g, L, b);
            EACH sa[i] = _mm512_fmadd_ps(_mm512_cvtepi32_ps(ia[i]), _mm512_mul_ps(sc, _mm512_set1_ps(in[i].scale[b])), sa[i]);
        }
        __m512 d = _mm512_mul_ps(half16(g + L.d + size_t(s) * 32), _mm512_set1_ps(kLutUnit[F == Fmt::Y3 ? LUT_IQ3S : LUT_IQ3XXS]));
        EACH acc[i] = _mm512_fmadd_ps(sa[i], d, acc[i]);
    }
    EACH _mm512_storeu_ps(out[i], acc[i]);
}

// N = how many runs of 8 inputs share a scale: 4 in N4, 2 in S4.
template <int M, int N> static void n4(const uint8_t* g, const GroupLayout& L, int nc, uint32_t lut, const QInput* in, float* const* out) {
    alignas(16) uint8_t t[16]; for (int i = 0; i < 16; i++) t[i] = uint8_t(kLut[lut][i] + 128);
    const I value = lut16((const int8_t*)t), nib = _mm512_set1_epi8(15);
    __m512 acc[M]; EACH acc[i] = _mm512_setzero_ps();
    Fetch f(g, L, nc / (8 * N));
    for (int s = 0; s < nc / kSuper; s++) {
        __m512 sa[M]; EACH sa[i] = _mm512_setzero_ps();
        for (int b = s * 32 / N; b < (s + 1) * 32 / N; b++) {
            f.to(b); I ia[M]; EACH ia[i] = N == 4 ? start(in[i], b, 128) : _mm512_set1_epi32(-128 * in[i].sum16[b]);
            for (int c = b * N; c < b * N + N; c++) {
                const I v = ld(g + size_t(c) * 64), lo = _mm512_shuffle_epi8(value, _mm512_and_si512(v, nib)), hi = _mm512_shuffle_epi8(value, _mm512_and_si512(_mm512_srli_epi16(v, 4), nib));
                EACH { ia[i] = dot(ia[i], lo, in[i].q + c * 8); ia[i] = dot(ia[i], hi, in[i].q + c * 8 + 4); }
            }
            __m512 sc = i8f(g + L.scales + size_t(b) * kRows);
            EACH sa[i] = _mm512_fmadd_ps(_mm512_cvtepi32_ps(ia[i]), _mm512_mul_ps(sc, _mm512_set1_ps(in[i].scale[b * N / 4])), sa[i]);
        }
        const __m512 d = _mm512_mul_ps(half16(g + L.d + size_t(s) * 32), _mm512_set1_ps(kLutUnit[lut]));
        EACH acc[i] = _mm512_fmadd_ps(sa[i], d, acc[i]);
    }
    EACH _mm512_storeu_ps(out[i], acc[i]);
}

// FIVE: K5, otherwise K4.
template <int M, bool FIVE> static void k5(const uint8_t* g, const GroupLayout& L, int nc, const QInput* in, float* const* out) {
    const I nib = _mm512_set1_epi8(15), b4 = _mm512_set1_epi8(16);
    __m512 acc[M]; EACH acc[i] = _mm512_setzero_ps();
    Fetch f(g, L, nc / 32);
    for (int s = 0; s < nc / kSuper; s++) {
        __m512 sa[M], sm[M]; EACH sa[i] = sm[i] = _mm512_setzero_ps();
        for (int b = s * 8; b < s * 8 + 8; b++) {
            f.to(b); I ia[M]; EACH ia[i] = _mm512_setzero_si512();
            const I h = FIVE ? ld(g + L.extra + size_t(b) * 64) : _mm512_setzero_si512();
            for (int k = 0; k < 4; k++) {
                const int c = b * 4 + k;
                I v = ld(g + size_t(c) * 64);
                // bits 2k and 2k+1 of h move to bit 4
                I lo = _mm512_and_si512(v, nib), hi = _mm512_and_si512(_mm512_srli_epi16(v, 4), nib);
                if (FIVE) lo = _mm512_or_si512(lo, _mm512_and_si512(shl(h, 4 - 2 * k), b4)), hi = _mm512_or_si512(hi, _mm512_and_si512(shl(h, 3 - 2 * k), b4));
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
    Fetch f(g, L, nc / 32); const I flip = _mm512_set1_epi8(-128);
    for (int b = 0; b < nc / 32; b++) {
        f.to(b); I ia[M]; EACH ia[i] = start(in[i], b, 128);
        for (int c = b * 8; c < b * 8 + 8; c++) {
            const I w = _mm512_xor_si512(ld(g + size_t(c) * 64), flip);
            EACH ia[i] = dot(ia[i], w, in[i].q + c * 4);
        }
        __m512 sc = half16(g + L.scales + size_t(b) * 32);
        EACH acc[i] = _mm512_fmadd_ps(_mm512_cvtepi32_ps(ia[i]), _mm512_mul_ps(sc, _mm512_set1_ps(in[i].scale[b])), acc[i]);
    }
    EACH _mm512_storeu_ps(out[i], acc[i]);
}

static inline I mx_table() { return _mm512_broadcast_i32x4(_mm_setr_epi8(12, 13, 14, 15, 16, 18, 20, 24, 12, 11, 10, 9, 8, 6, 4, 0)); }
static inline __m512 powers(const uint8_t* p) { return _mm512_castsi512_ps(_mm512_slli_epi32(_mm512_cvtepu8_epi32(_mm_loadu_si128((const __m128i*)p)), 23)); }
// MX: M4, whose codes are places in a table, here of values made unsigned by 12.
template <int M, bool MX> static void q4(const uint8_t* g, const GroupLayout& L, int nc, const QInput* in, float* const* out) {
    const I tab = mx_table(); __m512 acc[M]; EACH acc[i] = _mm512_setzero_ps();
    Fetch f(g, L, nc / 32); const I nib = _mm512_set1_epi8(15);
    for (int b = 0; b < nc / 32; b++) {
        f.to(b); I ia[M]; EACH ia[i] = start(in[i], b, MX ? 12 : 8);
        for (int c = b * 4; c < b * 4 + 4; c++) {
            const I v = ld(g + size_t(c) * 64); I lo = _mm512_and_si512(v, nib), hi = _mm512_and_si512(_mm512_srli_epi16(v, 4), nib);
            if (MX) lo = _mm512_shuffle_epi8(tab, lo), hi = _mm512_shuffle_epi8(tab, hi);
            EACH { ia[i] = dot(ia[i], lo, in[i].q + c * 8); ia[i] = dot(ia[i], hi, in[i].q + c * 8 + 4); }
        }
        const __m512 sc = MX ? powers(g + L.scales + size_t(b) * kRows) : half16(g + L.scales + size_t(b) * 32);
        EACH acc[i] = _mm512_fmadd_ps(_mm512_cvtepi32_ps(ia[i]), _mm512_mul_ps(sc, _mm512_set1_ps(in[i].scale[b])), acc[i]);
    }
    EACH _mm512_storeu_ps(out[i], acc[i]);
}

// B8 in two planes. The upper one alone: every weight as if the lower four bits were 7.5, twice that to stay whole.
template <int M, bool ALL> static void p8(const uint8_t* g, const GroupLayout& L, int nc, const QInput* in, float* const* out) {
    __m512 acc[M]; EACH acc[i] = _mm512_setzero_ps();
    Fetch f(g, L, nc / 32, L.extra); const I nib = _mm512_set1_epi8(15);
    const auto plane = [&](const uint8_t* p, int b, I* ia) { for (int c = b * 4; c < b * 4 + 4; c++) { const I v = ld(p + size_t(c) * 64), lo = _mm512_and_si512(v, nib), hi = _mm512_and_si512(_mm512_srli_epi16(v, 4), nib); EACH { ia[i] = dot(ia[i], lo, in[i].q + c * 8); ia[i] = dot(ia[i], hi, in[i].q + c * 8 + 4); } } };
    for (int b = 0; b < nc / 32; b++) {
        f.to(b); I ia[M]; EACH ia[i] = _mm512_setzero_si512(); plane(g + L.extra, b, ia); EACH ia[i] = _mm512_add_epi32(_mm512_slli_epi32(ia[i], ALL ? 4 : 5), start(in[i], b, ALL ? 128 : 241)); if (ALL) plane(g, b, ia);
        __m512 sc = half16(g + L.scales + size_t(b) * 32); if (!ALL) sc = _mm512_mul_ps(sc, _mm512_set1_ps(0.5f));
        EACH acc[i] = _mm512_fmadd_ps(_mm512_cvtepi32_ps(ia[i]), _mm512_mul_ps(sc, _mm512_set1_ps(in[i].scale[b])), acc[i]);
    }
    EACH _mm512_storeu_ps(out[i], acc[i]);
}

template <int M> static void bf(const uint8_t* g, const GroupLayout& L, int nc, const QInput* in, float* const* out) {
    __m512 acc[M][4]; EACH for (auto& a : acc[i]) a = _mm512_setzero_ps();
    Fetch f(g, L, nc / 4);
    for (int c = 0; c < nc; c += 4) for (int u = 0; u < 4; u++) {
        if (!u) f.to(c / 4);
        __m512 w = _mm512_castsi512_ps(_mm512_slli_epi32(_mm512_cvtepu16_epi32(_mm256_loadu_si256((const __m256i*)(g + size_t(c + u) * 32))), 16));
        EACH acc[i][u] = _mm512_fmadd_ps(w, _mm512_set1_ps(in[i].x[c + u]), acc[i][u]);
    }
    EACH _mm512_storeu_ps(out[i], _mm512_add_ps(_mm512_add_ps(acc[i][0], acc[i][1]), _mm512_add_ps(acc[i][2], acc[i][3])));
}

template <int M> static void ff(const uint8_t* g, const GroupLayout& L, int nc, const QInput* in, float* const* out) {
    __m512 acc[M]; EACH acc[i] = _mm512_setzero_ps();
    Fetch f(g, L, nc);
    for (int c = 0; c < nc; c++) { f.to(c); __m512 w = _mm512_loadu_ps(g + size_t(c) * 64); EACH acc[i] = _mm512_fmadd_ps(w, _mm512_set1_ps(in[i].x[c]), acc[i]); }
    EACH _mm512_storeu_ps(out[i], acc[i]);
}
// K3: the weights + 4 of the inputs 16b..16b+15.
ALWAYS_INLINE static void three_bits(const uint8_t* g, const GroupLayout& L, size_t b, I* w) {
    const I v = ld(g + b * 64), h = ld(g + L.extra + (b >> 1) * 64), x = b & 1 ? _mm512_srli_epi16(h, 4) : h, two = _mm512_set1_epi8(3), top = _mm512_set1_epi8(4);
    auto join = [&](I low, I high) { return _mm512_ternarylogic_epi64(_mm512_and_si512(low, two), high, top, 0xF8); };
    w[0] = join(v, _mm512_slli_epi16(x, 2)); w[1] = join(_mm512_srli_epi16(v, 2), _mm512_slli_epi16(x, 1)); w[2] = join(_mm512_srli_epi16(v, 4), x); w[3] = join(_mm512_srli_epi16(v, 6), _mm512_srli_epi16(x, 1));
}
template <int M> static void k3(const uint8_t* g, const GroupLayout& L, int nc, const QInput* in, float* const* out) {
    __m512 acc[M]; EACH acc[i] = _mm512_setzero_ps();
    Fetch f(g, L, nc / 16);
    for (int s = 0; s < nc / kSuper; s++) {
        __m512 sa[M]; EACH sa[i] = _mm512_setzero_ps();
        for (int b = s * 16; b < s * 16 + 16; b++) {
            f.to(b); I w[4]; three_bits(g, L, size_t(b), w); const __m512 sc = i8f(g + L.scales + size_t(b) * kRows);
            EACH {
                const int8_t* q = in[i].q + b * 16; I a = _mm512_set1_epi32(-4 * in[i].sum16[b]); for (int k = 0; k < 4; k++) a = _mm512_dpbusd_epi32(a, w[k], four(q + 4 * k));
                sa[i] = _mm512_fmadd_ps(_mm512_cvtepi32_ps(a), _mm512_mul_ps(sc, _mm512_set1_ps(in[i].scale[b / 2])), sa[i]);
            }
        }
        const __m512 d = half16(g + L.d + size_t(s) * 32); EACH acc[i] = _mm512_fmadd_ps(sa[i], d, acc[i]);
    }
    EACH _mm512_storeu_ps(out[i], acc[i]);
}
template <int M> static void k2(const uint8_t* g, const GroupLayout& L, int nc, const QInput* in, float* const* out) {
    const I two = _mm512_set1_epi8(3); const __m128i four_bits = _mm_set1_epi8(15); __m512 acc[M]; EACH acc[i] = _mm512_setzero_ps();
    Fetch f(g, L, nc / 16);
    for (int s = 0; s < nc / kSuper; s++) {
        __m512 sa[M], sm[M]; EACH sa[i] = sm[i] = _mm512_setzero_ps();
        for (int b = s * 16; b < s * 16 + 16; b++) {
            f.to(b); const I h = ld(g + size_t(b) * 64), w0 = _mm512_and_si512(h, two), w1 = _mm512_and_si512(_mm512_srli_epi16(h, 2), two), w2 = _mm512_and_si512(_mm512_srli_epi16(h, 4), two), w3 = _mm512_and_si512(_mm512_srli_epi16(h, 6), two);
            const __m128i both = _mm_loadu_si128((const __m128i*)(g + L.scales + size_t(b) * kRows));
            const __m512 sc = _mm512_cvtepi32_ps(_mm512_cvtepu8_epi32(_mm_and_si128(both, four_bits))), mn = _mm512_cvtepi32_ps(_mm512_cvtepu8_epi32(_mm_and_si128(_mm_srli_epi16(both, 4), four_bits)));
            EACH {
                const int8_t* q = in[i].q + b * 16; I a = _mm512_dpbusd_epi32(_mm512_setzero_si512(), w0, four(q)); a = _mm512_dpbusd_epi32(a, w1, four(q + 4)); a = _mm512_dpbusd_epi32(a, w2, four(q + 8)); a = _mm512_dpbusd_epi32(a, w3, four(q + 12));
                const float xs = in[i].scale[b / 2]; sa[i] = _mm512_fmadd_ps(_mm512_cvtepi32_ps(a), _mm512_mul_ps(sc, _mm512_set1_ps(xs)), sa[i]); sm[i] = _mm512_fmadd_ps(mn, _mm512_set1_ps(xs * float(in[i].sum16[b])), sm[i]);
            }
        }
        const __m512 d = half16(g + L.d + size_t(s) * 32), dm = half16(g + L.dmin + size_t(s) * 32);
        EACH acc[i] = _mm512_fnmadd_ps(sm[i], dm, _mm512_fmadd_ps(sa[i], d, acc[i]));
    }
    EACH _mm512_storeu_ps(out[i], acc[i]);
}

template <int M, Fmt F> static void x2(const uint8_t* g, const GroupLayout& L, int nc, const QInput* in, float* const* out) {
    __m512 acc[M]; EACH acc[i] = _mm512_setzero_ps();
    const Book2<F> book; Fetch f(g, L, nc / 32);
    for (int s = 0; s < nc / kSuper; s++) {
        __m512 sa[M]; alignas(64) int32_t off[M][16];
        EACH { sa[i] = _mm512_setzero_ps(); _mm512_store_si512(off[i], _mm512_mullo_epi32(_mm512_loadu_si512(in[i].sum16 + s * 16), _mm512_set1_epi32(-43))); }
        for (int b = 0; b < 8; b++) {
            f.to(s * 8 + b); const auto x = book.block(g + size_t(s * 8 + b) * 128, g + L.extra + size_t(s * 8 + b) * 16);
            if constexpr (F == Fmt::X1) {
                I n[M]; EACH n[i] = _mm512_set1_epi32(off[i][b * 2] + off[i][b * 2 + 1]);
                for (int half = 0; half < 2; half++) { I w[4]; book.weights(x, half, w); EACH { const int8_t* q = in[i].qp + (s * 16 + b * 2 + half) * 16; for (int k = 0; k < 4; k++) n[i] = _mm512_dpbusd_epi32(n[i], w[k], four(q + k * 4)); } }
                const __m512 scale = book.scale(g, L, size_t(s * 8 + b), 0); EACH sa[i] = _mm512_fmadd_ps(_mm512_cvtepi32_ps(n[i]), _mm512_mul_ps(scale, _mm512_set1_ps(in[i].scale[s * 8 + b])), sa[i]);
            } else for (int half = 0; half < 2; half++) {
                I w[4]; book.weights(x, half, w); const __m512 scale = book.scale(g, L, size_t(s * 8 + b), half);
                EACH {
                    const int8_t* q = in[i].qp + (s * 16 + b * 2 + half) * 16; I n = _mm512_set1_epi32(off[i][b * 2 + half]);
                    for (int k = 0; k < 4; k++) n = _mm512_dpbusd_epi32(n, w[k], four(q + k * 4));
                    sa[i] = _mm512_fmadd_ps(_mm512_cvtepi32_ps(n), _mm512_mul_ps(scale, _mm512_set1_ps(in[i].scale[s * 8 + b])), sa[i]);
                }
            }
        }
        const __m512 d = _mm512_mul_ps(half16(g + L.d + size_t(s) * 32), _mm512_set1_ps(kLutUnit[LUT_IQ2]));
        EACH acc[i] = _mm512_fmadd_ps(sa[i], d, acc[i]);
    }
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

template <int M, Fmt F> static void ring(const RingTable& t, const uint8_t* g, const GroupLayout& L, int nc, const QInput* in, float* const* out) {
    __m512 acc[M]; EACH acc[i] = _mm512_setzero_ps();
    const Ring<F> ring(t); Fetch f(g, L, nc / 32); const size_t per = L.scales / (nc / 32); __m512 sc = acc[0];
    for (int b = 0; b < nc / 32; b++) {
        f.to(b); I w[8]; ring.weights(g + b * per, w); I n[M][2]; EACH n[i][0] = n[i][1] = _mm512_maskz_mov_epi32(0x5555, start(in[i], b, 127));
        for (int j = 0; j < 4; j++) EACH { const I q = eight(in[i].q + b * 32 + j * 8); n[i][0] = _mm512_dpbusd_epi32(n[i][0], w[j], q); n[i][1] = _mm512_dpbusd_epi32(n[i][1], w[4 + j], q); }
        if (b % 2 == 0) sc = ring.scale(g, L, size_t(b));
        EACH acc[i] = _mm512_fmadd_ps(row_sums(n[i][0], n[i][1]), _mm512_mul_ps(sc, _mm512_set1_ps(in[i].scale[b])), acc[i]);
    }
    EACH _mm512_storeu_ps(out[i], _mm512_mul_ps(acc[i], sizes(g, L)));
}

template <int M> static void group(const QMat& m, const GroupLayout& L, const uint8_t* g, const QInput* in, float* const* out) {
    switch (m.fmt) {
        case Fmt::X3: book3<M, Fmt::X3>(g, L, m.nc, in, out); break;
        case Fmt::D3: book3<M, Fmt::D3>(g, L, m.nc, in, out); break;
        case Fmt::Y3: book3<M, Fmt::Y3>(g, L, m.nc, in, out); break;
        case Fmt::N4: n4<M, 4>(g, L, m.nc, m.lut, in, out); break;
        case Fmt::S4: n4<M, 2>(g, L, m.nc, m.lut, in, out); break;
        case Fmt::X2: x2<M, Fmt::X2>(g, L, m.nc, in, out); break;
        case Fmt::Y2: x2<M, Fmt::Y2>(g, L, m.nc, in, out); break;
        case Fmt::X1: x2<M, Fmt::X1>(g, L, m.nc, in, out); break;
        case Fmt::K3: k3<M>(g, L, m.nc, in, out); break;
        case Fmt::K2: k2<M>(g, L, m.nc, in, out); break;
        case Fmt::K5: k5<M, true>(g, L, m.nc, in, out); break;
        case Fmt::K4: k5<M, false>(g, L, m.nc, in, out); break;
        case Fmt::K6: k6<M>(g, L, m.nc, in, out); break;
        case Fmt::B8: b8<M>(g, L, m.nc, in, out); break;
        case Fmt::Q4: q4<M, false>(g, L, m.nc, in, out); break;
        case Fmt::P8: p8<M, true>(g, L, m.nc, in, out); break;
        case Fmt::H8: p8<M, false>(g, L, m.nc, in, out); break;
        case Fmt::M4: q4<M, true>(g, L, m.nc, in, out); break;
        case Fmt::BF: bf<M>(g, L, m.nc, in, out); break;
        case Fmt::FF: ff<M>(g, L, m.nc, in, out); break;
        case Fmt::T6: t6<M>(g, L, m.nc, in, out); break;
        case Fmt::R2: ring<M, Fmt::R2>(*m.ring, g, L, m.nc, in, out); break;
        case Fmt::R3: ring<M, Fmt::R3>(*m.ring, g, L, m.nc, in, out); break;
        case Fmt::R4: ring<M, Fmt::R4>(*m.ring, g, L, m.nc, in, out); break;
    }
}
// For several inputs at once: a superblock's weights are unpacked once, to unsigned bytes, and then every input costs one instruction
// per 64 weights. Being unsigned adds `shift` to each weight, which the sums of the inputs put right.
struct Panel {
    I w[64];                     // [run of 4 inputs][row][input]; of the ring layouts [ring][half of the rows][run of 8 inputs][row][input]
    __m512 scale[16], least[16];  // by run of inputs that share them
};
struct Shape { int share, shift; bool least, transposed; };  // share: how many runs of 4 inputs have one scale; transposed: the inputs are taken in the order of qp
static Shape shape(const QMat& m) {
    switch (m.fmt) {
        case Fmt::X3: case Fmt::D3: case Fmt::Y3: return {8, 62, false, true};
        case Fmt::N4: return {8, 128, false, false};
        case Fmt::S4: return {4, 128, false, false};
        case Fmt::Q4: return {8, 8, false, false};
        case Fmt::M4: return {8, 12, false, false};
        case Fmt::K5: case Fmt::K4: return {8, 0, true, false};
        case Fmt::K6: return {4, 32, false, false};
        case Fmt::K2: return {4, 0, true, false};
        case Fmt::K3: return {4, 4, false, false};
        case Fmt::X2: case Fmt::Y2: return {4, 43, false, true};
        case Fmt::X1: return {8, 43, false, true};
        case Fmt::R2: case Fmt::R3: case Fmt::R4: return {8, 127, false, false};
        default: return {8, 128, false, false};  // B8
    }
}
template <Fmt F> static void unpack3(const GroupLayout& L, const uint8_t* g, int s, Panel& P) {
    const Book<F> book; for (int c = 0; c < 16; c++) book.weights(g, L, size_t(s) * 16 + c, &P.w[c * 4]);
    for (int b = 0; b < 8; b++) P.scale[b] = book.scale(g, L, size_t(s) * 8 + b);
}
template <Fmt F> static void unpack_ring(const RingTable& t, const GroupLayout& L, const uint8_t* g, size_t s, Panel& P) {
    const Ring<F> ring(t); constexpr size_t per = F == Fmt::R2 ? 128 : F == Fmt::R3 ? 192 : 256;
    for (size_t b = 0; b < 8; b++) { ring.weights(g + (s * 8 + b) * per, &P.w[b * 8]); P.scale[b] = ring.scale(g, L, s * 8 + b); }
}
template <Fmt F> static void unpack2(const GroupLayout& L, const uint8_t* g, size_t blocks, Panel& P) {
    const Book2<F> book; for (size_t b = 0; b < 8; b++) { const auto x = book.block(g + (blocks + b) * 128, g + L.extra + (blocks + b) * 16); for (int h = 0; h < 2; h++) { book.weights(x, h, &P.w[b * 8 + h * 4]); if (F != Fmt::X1) P.scale[b * 2 + h] = book.scale(g, L, blocks + b, h); } if (F == Fmt::X1) P.scale[b] = book.scale(g, L, blocks + b, 0); }
}
static void unpack(const QMat& m, const GroupLayout& L, const uint8_t* g, int s, Panel& P) {
    const I nib = _mm512_set1_epi8(15); const size_t blocks = size_t(s) * (kSuper / 32);
    switch (m.fmt) {
        case Fmt::X3: unpack3<Fmt::X3>(L, g, s, P); break;
        case Fmt::D3: unpack3<Fmt::D3>(L, g, s, P); break;
        case Fmt::Y3: unpack3<Fmt::Y3>(L, g, s, P); break;
        case Fmt::R2: unpack_ring<Fmt::R2>(*m.ring, L, g, size_t(s), P); break;
        case Fmt::R3: unpack_ring<Fmt::R3>(*m.ring, L, g, size_t(s), P); break;
        case Fmt::R4: unpack_ring<Fmt::R4>(*m.ring, L, g, size_t(s), P); break;
        case Fmt::X2: unpack2<Fmt::X2>(L, g, blocks, P); break;
        case Fmt::Y2: unpack2<Fmt::Y2>(L, g, blocks, P); break;
        case Fmt::X1: unpack2<Fmt::X1>(L, g, blocks, P); break;
        case Fmt::K3: for (int b = 0; b < 16; b++) { const size_t at = size_t(s) * 16 + b; three_bits(g, L, at, &P.w[b * 4]); P.scale[b] = i8f(g + L.scales + at * kRows); } break;
        case Fmt::N4: case Fmt::S4: {
            alignas(16) uint8_t t[16]; for (int i = 0; i < 16; i++) t[i] = uint8_t(kLut[m.lut][i] + 128);
            const I T = lut16((const int8_t*)t); const int n = m.fmt == Fmt::S4 ? 16 : 8;
            for (int c = 0; c < 32; c++) { const I v = ld(g + (size_t(s) * 32 + c) * 64); P.w[2 * c] = _mm512_shuffle_epi8(T, _mm512_and_si512(v, nib)); P.w[2 * c + 1] = _mm512_shuffle_epi8(T, _mm512_and_si512(_mm512_srli_epi16(v, 4), nib)); }
            for (int b = 0; b < n; b++) P.scale[b] = i8f(g + L.scales + (size_t(s) * n + b) * kRows);
            break;
        }
        case Fmt::K5: {
            const I b4 = _mm512_set1_epi8(16);
            for (int b = 0; b < 8; b++) {
                const uint8_t* v = g + (blocks + b) * 256; const I h = ld(g + L.extra + (blocks + b) * 64); I* w = &P.w[b * 8];
                const I v0 = ld(v), v1 = ld(v + 64), v2 = ld(v + 128), v3 = ld(v + 192);
                // nibble | (one bit of h, moved to bit 4)
                auto join = [&](I low, I high) { return _mm512_ternarylogic_epi64(_mm512_and_si512(low, nib), high, b4, 0xF8); };
                w[0] = join(v0, _mm512_slli_epi16(h, 4)); w[1] = join(_mm512_srli_epi16(v0, 4), _mm512_slli_epi16(h, 3));
                w[2] = join(v1, _mm512_slli_epi16(h, 2)); w[3] = join(_mm512_srli_epi16(v1, 4), _mm512_slli_epi16(h, 1));
                w[4] = join(v2, h); w[5] = join(_mm512_srli_epi16(v2, 4), _mm512_srli_epi16(h, 1));
                w[6] = join(v3, _mm512_srli_epi16(h, 2)); w[7] = join(_mm512_srli_epi16(v3, 4), _mm512_srli_epi16(h, 3));
                P.scale[b] = u8f(g + L.scales + (blocks + b) * kRows); P.least[b] = u8f(g + L.mins + (blocks + b) * kRows);
            }
            break;
        }
        case Fmt::K6: {
            const I h2 = _mm512_set1_epi8(0x30);
            for (int b = 0; b < 16; b++) {
                const size_t at = size_t(s) * 16 + b; const I v0 = ld(g + at * 128), v1 = ld(g + at * 128 + 64), h = ld(g + L.extra + at * 64); I* w = &P.w[b * 4];
                auto join = [&](I low, I high) { return _mm512_ternarylogic_epi64(_mm512_and_si512(low, nib), high, h2, 0xF8); };
                w[0] = join(v0, _mm512_slli_epi16(h, 4)); w[1] = join(_mm512_srli_epi16(v0, 4), _mm512_slli_epi16(h, 2)); w[2] = join(v1, h); w[3] = join(_mm512_srli_epi16(v1, 4), _mm512_srli_epi16(h, 2));
                P.scale[b] = i8f(g + L.scales + at * kRows);
            }
            break;
        }
        case Fmt::K2: {
            const I two = _mm512_set1_epi8(3);
            for (int b = 0; b < 16; b++) {
                const size_t at = size_t(s) * 16 + b; const I h = ld(g + at * 64); I* w = &P.w[b * 4];
                w[0] = _mm512_and_si512(h, two); w[1] = _mm512_and_si512(_mm512_srli_epi16(h, 2), two); w[2] = _mm512_and_si512(_mm512_srli_epi16(h, 4), two); w[3] = _mm512_and_si512(_mm512_srli_epi16(h, 6), two);
                const I both = _mm512_cvtepu8_epi32(_mm_loadu_si128((const __m128i*)(g + L.scales + at * kRows))); P.scale[b] = _mm512_cvtepi32_ps(_mm512_and_si512(both, _mm512_set1_epi32(15))); P.least[b] = _mm512_cvtepi32_ps(_mm512_srli_epi32(both, 4));
            }
            break;
        }
        case Fmt::Q4: case Fmt::K4: {
            for (int c = 0; c < 32; c++) { const I v = ld(g + (size_t(s) * 32 + c) * 64); P.w[2 * c] = _mm512_and_si512(v, nib); P.w[2 * c + 1] = _mm512_and_si512(_mm512_srli_epi16(v, 4), nib); }
            for (int b = 0; b < 8; b++) if (m.fmt == Fmt::Q4) P.scale[b] = half16(g + L.scales + (blocks + b) * 32); else P.scale[b] = u8f(g + L.scales + (blocks + b) * kRows), P.least[b] = u8f(g + L.mins + (blocks + b) * kRows);
            break;
        }
        case Fmt::M4: {
            const I T = mx_table(); for (int c = 0; c < 32; c++) { const I v = ld(g + (size_t(s) * 32 + c) * 64); P.w[2 * c] = _mm512_shuffle_epi8(T, _mm512_and_si512(v, nib)); P.w[2 * c + 1] = _mm512_shuffle_epi8(T, _mm512_and_si512(_mm512_srli_epi16(v, 4), nib)); }
            for (int b = 0; b < 8; b++) P.scale[b] = powers(g + L.scales + (blocks + b) * kRows);
            break;
        }
        default: {
            const I flip = _mm512_set1_epi8(-128); for (int c = 0; c < 64; c++) P.w[c] = _mm512_xor_si512(ld(g + (size_t(s) * 64 + c) * 64), flip);
            for (int b = 0; b < 8; b++) P.scale[b] = half16(g + L.scales + (blocks + b) * 32);
        }
    }
}
// Some inputs that are worked on together. For each run that shares a scale: what the integer sum begins with, the scale, and the
// factor of the minimum.
constexpr int kTile = 6;
struct Run { int32_t start[kTile]; float scale[kTile], least[kTile]; };
struct Tile { const int8_t* q[kTile]; std::vector<Run> run; };
template <int M, int R, bool LEAST> static void apply(const Panel& P, const Tile& t, int s, Ahead& f, __m512* sa, __m512* sm) {
    const int8_t* q[M]; __m512 a[M], l[M]; EACH { q[i] = t.q[i] + size_t(s) * kSuper; a[i] = sa[i]; if (LEAST) l[i] = sm[i]; }
    const Run* r = &t.run[size_t(s) * (64 / R)];
    for (int b = 0; b < 64 / R; b++, r++) {
        f.step();
        // Two sums per input, so that few inputs do not wait for the previous addition.
        I n[M], m[M]; EACH { n[i] = _mm512_set1_epi32(r->start[i]); m[i] = _mm512_setzero_si512(); }
        for (ptrdiff_t c = b * R; c < b * R + R / 2; c++) { const I x = P.w[c], y = P.w[c + R / 2]; EACH { n[i] = dot(n[i], x, q[i] + 4 * c); m[i] = dot(m[i], y, q[i] + 4 * c + 2 * R); } }
        EACH {
            a[i] = _mm512_fmadd_ps(_mm512_cvtepi32_ps(_mm512_add_epi32(n[i], m[i])), _mm512_mul_ps(P.scale[b], _mm512_set1_ps(r->scale[i])), a[i]);
            if (LEAST) l[i] = _mm512_fmadd_ps(P.least[b], _mm512_set1_ps(r->least[i]), l[i]);
        }
    }
    EACH { sa[i] = a[i]; if (LEAST) sm[i] = l[i]; }
}
template <int M> static void apply_ring(const Panel& P, const Tile& t, int s, Ahead& f, __m512* sum) {
    const int8_t* q[M]; __m512 a[M]; EACH { q[i] = t.q[i] + size_t(s) * kSuper; a[i] = sum[i]; }
    const Run* r = &t.run[size_t(s) * 8];
    for (int b = 0; b < 8; b++, r++) {
        f.step(); I n[M], m[M]; EACH n[i] = m[i] = _mm512_maskz_set1_epi32(0x5555, r->start[i]);
        for (ptrdiff_t j = 0; j < 4; j++) { const I x = P.w[b * 8 + j], y = P.w[b * 8 + 4 + j]; EACH { const I v = eight(q[i] + b * 32 + j * 8); n[i] = _mm512_dpbusd_epi32(n[i], x, v); m[i] = _mm512_dpbusd_epi32(m[i], y, v); } }
        EACH a[i] = _mm512_fmadd_ps(row_sums(n[i], m[i]), _mm512_mul_ps(P.scale[b], _mm512_set1_ps(r->scale[i])), a[i]);
    }
    EACH sum[i] = a[i];
}
static void apply_rings(const Panel& P, const Tile* t, int n, int s, Ahead f, __m512* sum) {
    for (; n >= kTile; n -= kTile, t++, sum += kTile) apply_ring<kTile>(P, *t, s, f, sum);
    switch (n) {
        case 5: return apply_ring<5>(P, *t, s, f, sum);
        case 4: return apply_ring<4>(P, *t, s, f, sum);
        case 3: return apply_ring<3>(P, *t, s, f, sum);
        case 2: return apply_ring<2>(P, *t, s, f, sum);
        case 1: return apply_ring<1>(P, *t, s, f, sum);
    }
}
template <int R, bool LEAST> static void apply_all(const Panel& P, const Tile* t, int n, int s, Ahead f, __m512* sa, __m512* sm) {
    for (; n >= kTile; n -= kTile, t++, sa += kTile, sm += kTile) apply<kTile, R, LEAST>(P, *t, s, f, sa, sm);
    switch (n) {
        case 5: return apply<5, R, LEAST>(P, *t, s, f, sa, sm);
        case 4: return apply<4, R, LEAST>(P, *t, s, f, sa, sm);
        case 3: return apply<3, R, LEAST>(P, *t, s, f, sa, sm);
        case 2: return apply<2, R, LEAST>(P, *t, s, f, sa, sm);
        case 1: return apply<1, R, LEAST>(P, *t, s, f, sa, sm);
    }
}
// Floating-point weights: turned into 32 bits once for all inputs, some columns at a time. The sums are the same as in bf() and ff().
template <int M, bool BF16> static void apply_floats(const float* w, const QInput* in, int c0, int n, __m512 (*sum)[4]) {
    constexpr int U = BF16 ? 4 : 1; __m512 acc[M][U]; const float* x[M]; EACH { x[i] = in[i].x + c0; for (int u = 0; u < U; u++) acc[i][u] = sum[i][u]; }
    for (int c = 0; c < n; c += U) for (int u = 0; u < U; u++) { const __m512 v = _mm512_load_ps(w + size_t(c + u) * 16); EACH acc[i][u] = _mm512_fmadd_ps(v, _mm512_set1_ps(x[i][c + u]), acc[i][u]); }
    EACH for (int u = 0; u < U; u++) sum[i][u] = acc[i][u];
}
template <bool BF16> static void several_floats(const QMat& m, const GroupLayout& L, const QInput* in, int n, float* out, size_t stride, int g0, int g1) {
    constexpr int kCols = 128; alignas(64) float w[kCols * 16]; constexpr size_t per = BF16 ? 32 : 64;
    for (int from = 0; from < n; from += kMost) {
        const int k = std::min(kMost, n - from);
        for (int gi = g0; gi < g1; gi++) {
            const uint8_t* g = m.data + L.stride * gi; __m512 sum[kMost][4]; for (int i = 0; i < k; i++) for (auto& a : sum[i]) a = _mm512_setzero_ps();
            for (int c0 = 0; c0 < m.nc; c0 += kCols) {
                const int cols = std::min(kCols, m.nc - c0);
                for (int c = 0; c < cols; c++) {
                    const uint8_t* p = g + size_t(c0 + c) * per; _mm_prefetch((const char*)p + 4096, _MM_HINT_T0);
                    _mm512_store_ps(w + c * 16, BF16 ? _mm512_castsi512_ps(_mm512_slli_epi32(_mm512_cvtepu16_epi32(_mm256_loadu_si256((const __m256i*)p)), 16)) : _mm512_loadu_ps((const float*)p));
                }
                int i = 0; for (; i + 6 <= k; i += 6) apply_floats<6, BF16>(w, in + from + i, c0, cols, sum + i);
                for (; i + 2 <= k; i += 2) apply_floats<2, BF16>(w, in + from + i, c0, cols, sum + i);
                if (i < k) apply_floats<1, BF16>(w, in + from + i, c0, cols, sum + i);
            }
            for (int i = 0; i < k; i++) _mm512_storeu_ps(out + (from + i) * stride + size_t(gi - g0) * kRows, BF16 ? _mm512_add_ps(_mm512_add_ps(sum[i][0], sum[i][1]), _mm512_add_ps(sum[i][2], sum[i][3])) : sum[i][0]);
        }
    }
}
static void several(const QMat& m, const GroupLayout& L, const QInput* in, int n, float* out, size_t stride, int g0, int g1) {
    const Shape S = shape(m); const int runs = m.nc / (4 * S.share); static thread_local Tile tile[kMost / kTile];
    static thread_local Lines lines; lines.set(L, m.nc / kSuper);
    const bool plain = m.fmt == Fmt::B8 || m.fmt == Fmt::Q4 || m.fmt == Fmt::M4, rings = ring_layout(m.fmt); const float unit = m.fmt == Fmt::X3 || m.fmt == Fmt::D3 || m.fmt == Fmt::Y3 || m.fmt == Fmt::N4 || m.fmt == Fmt::S4 || two_bit_book(m.fmt) ? kLutUnit[m.lut] : 1.0f;
    for (int from = 0; from < n; from += kMost) {
        const int k = std::min(kMost, n - from), steps = (k + kTile - 1) / kTile * (64 / S.share);
        for (int i = 0; i < k; i++) {
            const QInput& x = in[from + i]; Tile& t = tile[i / kTile]; const int j = i % kTile; t.q[j] = S.transposed ? x.qp : x.q; if ((int)t.run.size() < runs) t.run.resize(runs);
            for (int b = 0; b < runs; b++) { const bool wide = S.share == 8; const int32_t sum = wide ? x.sum16[2 * b] + x.sum16[2 * b + 1] : x.sum16[b]; const float sc = x.scale[wide ? b : b / 2]; Run& r = t.run[b]; r.start[j] = -S.shift * sum; r.scale[j] = sc; r.least[j] = sc * float(sum); }
        }
        for (int gi = g0; gi < g1; gi++) {
            const uint8_t* g = m.data + L.stride * gi; __m512 acc[kMost], sa[kMost], sm[kMost]; Panel P; for (int i = 0; i < k; i++) acc[i] = _mm512_setzero_ps();
            for (int s = 0; s < m.nc / kSuper; s++) {
                const Ahead f(lines, g, s, steps);
                unpack(m, L, g, s, P);
                if (rings) { apply_rings(P, tile, k, s, f, acc); continue; }
                if (plain) { apply_all<8, false>(P, tile, k, s, f, acc, sm); continue; }
                for (int i = 0; i < k; i++) sa[i] = sm[i] = _mm512_setzero_ps();
                if (S.share == 8) S.least ? apply_all<8, true>(P, tile, k, s, f, sa, sm) : apply_all<8, false>(P, tile, k, s, f, sa, sm); else S.least ? apply_all<4, true>(P, tile, k, s, f, sa, sm) : apply_all<4, false>(P, tile, k, s, f, sa, sm);
                __m512 d = half16(g + L.d + size_t(s) * 32); if (unit != 1.0f) d = _mm512_mul_ps(d, _mm512_set1_ps(unit));
                for (int i = 0; i < k; i++) acc[i] = _mm512_fmadd_ps(sa[i], d, acc[i]);
                if (S.least) { const __m512 dm = half16(g + L.dmin + size_t(s) * 32); for (int i = 0; i < k; i++) acc[i] = _mm512_fnmadd_ps(sm[i], dm, acc[i]); }
            }
            if (rings) for (int i = 0; i < k; i++) acc[i] = _mm512_mul_ps(acc[i], sizes(g, L));
            for (int i = 0; i < k; i++) _mm512_storeu_ps(out + (from + i) * stride + size_t(gi - g0) * kRows, acc[i]);
        }
    }
}

static void matmul(const QMat& m, const QInput* in, int n, float* out, size_t stride, int g0, int g1) {
    const auto L = group_layout(m.fmt, m.nc);
    // Fewer inputs do not make up for the unpacking.
    if (n >= 5 && !only_read(m.fmt) && m.fmt != Fmt::BF && m.fmt != Fmt::FF) return several(m, L, in, n, out, stride, g0, g1);
    if (n >= 5 && m.fmt == Fmt::BF) return several_floats<true>(m, L, in, n, out, stride, g0, g1);
    if (n >= 5 && m.fmt == Fmt::FF) return several_floats<false>(m, L, in, n, out, stride, g0, g1);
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
const Kernels kAvx512 = {"avx512", 1, avx512::quantize, avx512::matmul, MK_FLOAT_KERNELS, avx512::index_scan, avx512::filter, expand_group};
}
