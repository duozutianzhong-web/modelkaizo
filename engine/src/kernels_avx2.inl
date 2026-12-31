// AVX2 kernels, compiled twice: plain AVX2 and with the 256-bit VNNI dot product.
#define MK_AVX2 1
#include <algorithm>
#include <utility>
#include <vector>

#include "iq_tables.h"
#include "kernels.h"
#include "vec.h"
#include "kernels_float.inl"

namespace mk { namespace MK_NS {

using I = __m256i;
// Everything a kernel calls belongs into it. cl leaves some of the lambdas and small functions outside, and the vectors then take the way
// through memory, which makes it three to five times as slow.
#if defined(_MSC_VER) && !defined(__clang__)
#define FLATTEN [[msvc::flatten]]
#else
#define FLATTEN
#endif
#ifdef _MSC_VER
#define NOINLINE __declspec(noinline)
#else
#define NOINLINE __attribute__((noinline))
#endif
// Keeps GCC from working out all products of a sum before it adds the first one, which leaves most of them waiting in memory.
static inline I now(I x) {
#if defined(__GNUC__)
    __asm__("" : "+x"(x));
#endif
    return x;
}
static inline I dp(I acc, I u, I s) {  // u8 x i8; |u| <= 128 and |s| <= 127 keep the 16-bit step from saturating
#ifdef MK_VNNI
    return now(_mm256_dpbusd_avx_epi32(acc, u, s));
#else
    return now(_mm256_add_epi32(acc, _mm256_madd_epi16(_mm256_maddubs_epi16(u, s), _mm256_set1_epi16(1))));
#endif
}
// The k-th product of a row of them. P products of a pair of such weights with inputs fit into 16 bits, so that only every P-th has to be
// widened: `half` collects them until then.
template <int P> static inline void add(I& sum, [[maybe_unused]] I& half, [[maybe_unused]] int k, I u, I s) {
#ifdef MK_VNNI
    sum = dp(sum, u, s);
#else
    const I x = _mm256_maddubs_epi16(u, s); half = now(k % P ? _mm256_add_epi16(half, x) : x);
    if (k % P == P - 1) sum = now(_mm256_add_epi32(sum, _mm256_madd_epi16(half, _mm256_set1_epi16(1))));
#endif
}
// f(0) ... f(N - 1), each with a constant of its own: compilers leave such loops with their branches and counted shifts as they are.
template <int N, class F> static inline void times(F&& f) { [&]<int... K>(std::integer_sequence<int, K...>) { (f(std::integral_constant<int, K>()), ...); }(std::make_integer_sequence<int, N>()); }
static inline I ld(const uint8_t* p) { return _mm256_loadu_si256((const I*)p); }
static inline I four(const int8_t* q) { int32_t v; std::memcpy(&v, q, 4); return _mm256_set1_epi32(v); }
static inline __m256 half8(const uint8_t* p) { return _mm256_cvtph_ps(_mm_loadu_si128((const __m128i*)p)); }
static inline __m256 i8f(const uint8_t* p) { return _mm256_cvtepi32_ps(_mm256_cvtepi8_epi32(_mm_loadl_epi64((const __m128i*)p))); }
static inline __m256 u8f(const uint8_t* p) { return _mm256_cvtepi32_ps(_mm256_cvtepu8_epi32(_mm_loadl_epi64((const __m128i*)p))); }

#define EACH for (int i = 0; i < M; i++)

// The functions take eight of a group's sixteen rows at a time, `o` = 0 or 8, and change between them every superblock at the latest:
// going through a long group twice would leave the memory idle half of the time.
// N = how many runs of 8 inputs share a scale: 4 in N4, 2 in S4. The values of a table are made unsigned, and halved if all are even or
// all are odd: value = (code's entry << TWICE) - OFF, which the sums of the inputs put right. P: see add(); 0 = the values are too
// far apart for that and stay signed.
template <int M, int N, int P, int TWICE, int OFF> FLATTEN static void n4_as(const uint8_t* g, const GroupLayout& L, int nc, uint32_t lut, const QInput* in, float* const* out) {
    alignas(16) int8_t t[16]; for (int i = 0; i < 16; i++) t[i] = int8_t((kLut[lut][i] + OFF) >> TWICE);
    const I tab = _mm256_broadcastsi128_si256(_mm_load_si128((const __m128i*)t)), nib = _mm256_set1_epi8(15);
    __m256 acc[M][2]; EACH acc[i][0] = acc[i][1] = _mm256_setzero_ps();
    Fetch f(g, L, nc / (8 * N));
    for (int s = 0; s < nc / kSuper; s++) for (int o = 0; o < 16; o += 8) {
        __m256 sa[M]; EACH sa[i] = _mm256_setzero_ps();
        for (int b = s * 32 / N; b < (s + 1) * 32 / N; b++) {
            if (!o) f.to(b);
            I ia[M], half[M]; EACH ia[i] = half[i] = _mm256_setzero_si256();
            times<N>([&](auto k) {
                const int c = b * N + k; const I v = ld(g + size_t(c) * 64 + o * 4);
                const I lo = _mm256_shuffle_epi8(tab, _mm256_and_si256(v, nib)), hi = _mm256_shuffle_epi8(tab, _mm256_and_si256(_mm256_srli_epi16(v, 4), nib));
                if constexpr (P > 0) EACH { add<P>(ia[i], half[i], 2 * k, lo, four(in[i].q + c * 8)); add<P>(ia[i], half[i], 2 * k + 1, hi, four(in[i].q + c * 8 + 4)); }
                else {
                    const I ml = _mm256_abs_epi8(lo), mh = _mm256_abs_epi8(hi);
                    EACH { ia[i] = dp(ia[i], ml, _mm256_sign_epi8(four(in[i].q + c * 8), lo)); ia[i] = dp(ia[i], mh, _mm256_sign_epi8(four(in[i].q + c * 8 + 4), hi)); }
                }
            });
            if constexpr (P > 0) EACH ia[i] = _mm256_sub_epi32(_mm256_slli_epi32(ia[i], TWICE), _mm256_set1_epi32(OFF * (N == 4 ? in[i].sum16[2 * b] + in[i].sum16[2 * b + 1] : in[i].sum16[b])));
            __m256 sc = i8f(g + L.scales + size_t(b) * kRows + o);
            EACH sa[i] = _mm256_fmadd_ps(_mm256_cvtepi32_ps(ia[i]), _mm256_mul_ps(sc, _mm256_set1_ps(in[i].scale[b * N / 4])), sa[i]);
        }
        const __m256 d = _mm256_mul_ps(half8(g + L.d + size_t(s) * 32 + o * 2), _mm256_set1_ps(kLutUnit[lut]));
        EACH acc[i][o / 8] = _mm256_fmadd_ps(sa[i], d, acc[i][o / 8]);
    }
    EACH { _mm256_storeu_ps(out[i], acc[i][0]); _mm256_storeu_ps(out[i] + 8, acc[i][1]); }
}
template <int M, int N> static void n4(const uint8_t* g, const GroupLayout& L, int nc, uint32_t lut, const QInput* in, float* const* out) {
#ifdef MK_VNNI
    n4_as<M, N, 1, 0, 128>(g, L, nc, lut, in, out);
#else
    switch (lut) {
        case LUT_IQ3XXS: return n4_as<M, N, 2, 1, 62>(g, L, nc, lut, in, out);  // 0..62
        case LUT_IQ3S: return n4_as<M, N, 2 * N, 1, 15>(g, L, nc, lut, in, out);  // 0..15
        case LUT_IQ2: return n4_as<M, N, 1, 0, 43>(g, L, nc, lut, in, out);  // 0..86
        default: return n4_as<M, N, 0, 0, 0>(g, L, nc, lut, in, out);
    }
#endif
}

// Some inputs that are worked on together. For each run that shares a scale: what the integer sum begins with, the scale, and the
// factor of the minimum.
#ifdef MK_VNNI
constexpr int kTile = 6, kWidth = 6;
#else
constexpr int kTile = 3, kWidth = 4;  // more do not fit into the registers; kWidth: with the weights unpacked on the way
#endif
struct Run { int32_t start[kWidth]; float scale[kWidth], least[kWidth]; };
struct Tile { const int8_t* q[kWidth]; std::vector<Run> run; };
static inline __m256 all(const float* x) { return _mm256_broadcast_ss(x); }
static inline I all(const int32_t* x) { return _mm256_castps_si256(_mm256_broadcast_ss((const float*)x)); }

// For a number of four bits: bit k as 16.
alignas(16) static const uint8_t kBit[4][16] = {{0, 16, 0, 16, 0, 16, 0, 16, 0, 16, 0, 16, 0, 16, 0, 16}, {0, 0, 16, 16, 0, 0, 16, 16, 0, 0, 16, 16, 0, 0, 16, 16},
    {0, 0, 0, 0, 16, 16, 16, 16, 0, 0, 0, 0, 16, 16, 16, 16}, {0, 0, 0, 0, 0, 0, 0, 0, 16, 16, 16, 16, 16, 16, 16, 16}};
template <int M, bool FIVE> FLATTEN static void k5(const uint8_t* g, const GroupLayout& L, int nc, const Tile& t, float* const* out) {
    const I nib = _mm256_set1_epi8(15);
    __m256 acc[M][2]; EACH acc[i][0] = acc[i][1] = _mm256_setzero_ps();
    Fetch f(g, L, nc / 32);
    for (int s = 0; s < nc / kSuper; s++) for (int o = 0; o < 16; o += 8) {
        __m256 sa[M], sm[M]; EACH sa[i] = sm[i] = _mm256_setzero_ps();
        for (int b = s * 8; b < s * 8 + 8; b++) {
            if (!o) f.to(b);
            I ia[M], half[M]; EACH ia[i] = half[i] = _mm256_setzero_si256();
            const I h = FIVE ? ld(g + L.extra + size_t(b) * 64 + o * 4) : nib, h0 = _mm256_and_si256(h, nib), h1 = _mm256_and_si256(_mm256_srli_epi16(h, 4), nib);
            times<8>([&](auto k) {  // nibble vector k takes its fifth bit from bit k of h
                const I v = ld(g + size_t(b * 4 + k / 2) * 64 + o * 4), low = _mm256_and_si256(k % 2 ? _mm256_srli_epi16(v, 4) : v, nib);
                const I w = !FIVE ? low : _mm256_or_si256(low, _mm256_shuffle_epi8(_mm256_broadcastsi128_si256(_mm_load_si128((const __m128i*)kBit[k % 4])), k < 4 ? h0 : h1));
                EACH add<4>(ia[i], half[i], k, w, four(t.q[i] + b * 32 + k * 4));
            });
            const __m256 sc = u8f(g + L.scales + size_t(b) * kRows + o), mn = u8f(g + L.mins + size_t(b) * kRows + o); const Run& r = t.run[b];
            EACH { sa[i] = _mm256_fmadd_ps(_mm256_cvtepi32_ps(ia[i]), _mm256_mul_ps(sc, all(r.scale + i)), sa[i]); sm[i] = _mm256_fmadd_ps(mn, all(r.least + i), sm[i]); }
        }
        __m256 d = half8(g + L.d + size_t(s) * 32 + o * 2), dm = half8(g + L.dmin + size_t(s) * 32 + o * 2);
        EACH acc[i][o / 8] = _mm256_fnmadd_ps(sm[i], dm, _mm256_fmadd_ps(sa[i], d, acc[i][o / 8]));
    }
    EACH { _mm256_storeu_ps(out[i], acc[i][0]); _mm256_storeu_ps(out[i] + 8, acc[i][1]); }
}

template <int M> FLATTEN static void k6(const uint8_t* g, const GroupLayout& L, int nc, const Tile& t, float* const* out) {
    const I nib = _mm256_set1_epi8(15), h2 = _mm256_set1_epi8(0x30);
    const I up0 = _mm256_set1_epi32(0x30201000), up1 = _mm256_setr_epi32(0, 0x10101010, 0x20202020, 0x30303030, 0, 0x10101010, 0x20202020, 0x30303030);
    __m256 acc[M][2]; EACH acc[i][0] = acc[i][1] = _mm256_setzero_ps();
    Fetch f(g, L, nc / 16);
    for (int s = 0; s < nc / kSuper; s++) for (int o = 0; o < 16; o += 8) {
        __m256 sa[M]; EACH sa[i] = _mm256_setzero_ps();
        for (int b = s * 16; b < s * 16 + 16; b++) {
            if (!o) f.to(b);
            const I v[2] = {ld(g + size_t(b) * 128 + o * 4), ld(g + size_t(b) * 128 + 64 + o * 4)}, h = ld(g + L.extra + size_t(b) * 64 + o * 4), h0 = _mm256_and_si256(h, nib);
            const Run& r = t.run[b]; I ia[M], half[M]; EACH { ia[i] = all(r.start + i); half[i] = _mm256_setzero_si256(); }
            times<4>([&](auto k) {  // nibble vector k takes its upper bits from bits 2k and 2k + 1 of h
                const I high = k < 2 ? _mm256_shuffle_epi8(k ? up1 : up0, h0) : _mm256_and_si256(k == 2 ? h : _mm256_srli_epi16(h, 2), h2);
                const I w = _mm256_or_si256(_mm256_and_si256(k % 2 ? _mm256_srli_epi16(v[k / 2], 4) : v[k / 2], nib), high);
                EACH add<2>(ia[i], half[i], k, w, four(t.q[i] + b * 16 + k * 4));
            });
            const __m256 sc = i8f(g + L.scales + size_t(b) * kRows + o);
            EACH sa[i] = _mm256_fmadd_ps(_mm256_cvtepi32_ps(ia[i]), _mm256_mul_ps(sc, all(r.scale + i)), sa[i]);
        }
        __m256 d = half8(g + L.d + size_t(s) * 32 + o * 2);
        EACH acc[i][o / 8] = _mm256_fmadd_ps(sa[i], d, acc[i][o / 8]);
    }
    EACH { _mm256_storeu_ps(out[i], acc[i][0]); _mm256_storeu_ps(out[i] + 8, acc[i][1]); }
}

static inline __m256 powers(const uint8_t* p) { return _mm256_castsi256_ps(_mm256_slli_epi32(_mm256_cvtepu8_epi32(_mm_loadl_epi64((const __m128i*)p)), 23)); }
// MX: M4, whose codes are places in a table, here of values made unsigned by 12.
template <int M, bool MX> FLATTEN static void q4(const uint8_t* g, const GroupLayout& L, int nc, const QInput* in, float* const* out) {
    constexpr int P = MX ? 4 : 8, BY = MX ? 12 : 8; const I tab = _mm256_broadcastsi128_si256(_mm_setr_epi8(12, 13, 14, 15, 16, 18, 20, 24, 12, 11, 10, 9, 8, 6, 4, 0));
    const I nib = _mm256_set1_epi8(15); __m256 acc[M][2]; EACH acc[i][0] = acc[i][1] = _mm256_setzero_ps();
    Fetch f(g, L, nc / 32);
    for (int b = 0; b < nc / 32; b++) for (int o = 0; o < 16; o += 8) {
        if (!o) f.to(b);
        I ia[M], half[M]; EACH ia[i] = half[i] = _mm256_setzero_si256();
        times<4>([&](auto k) {
            const int c = b * 4 + k; const I v = ld(g + size_t(c) * 64 + o * 4); I lo = _mm256_and_si256(v, nib), hi = _mm256_and_si256(_mm256_srli_epi16(v, 4), nib);
            if constexpr (MX) lo = _mm256_shuffle_epi8(tab, lo), hi = _mm256_shuffle_epi8(tab, hi);
            EACH { add<P>(ia[i], half[i], 2 * k, lo, four(in[i].q + c * 8)); add<P>(ia[i], half[i], 2 * k + 1, hi, four(in[i].q + c * 8 + 4)); }
        });
        const __m256 sc = MX ? powers(g + L.scales + size_t(b) * kRows + o) : half8(g + L.scales + size_t(b) * 32 + o * 2);
        EACH acc[i][o / 8] = _mm256_fmadd_ps(_mm256_cvtepi32_ps(_mm256_sub_epi32(ia[i], _mm256_set1_epi32(BY * (in[i].sum16[2 * b] + in[i].sum16[2 * b + 1])))), _mm256_mul_ps(sc, _mm256_set1_ps(in[i].scale[b])), acc[i][o / 8]);
    }
    EACH { _mm256_storeu_ps(out[i], acc[i][0]); _mm256_storeu_ps(out[i] + 8, acc[i][1]); }
}
// B8 in two planes. The upper one alone: every weight as if the lower four bits were 7.5, twice that to stay whole.
template <int M, bool ALL> FLATTEN static void p8(const uint8_t* g, const GroupLayout& L, int nc, const QInput* in, float* const* out) {
    const I nib = _mm256_set1_epi8(15); __m256 acc[M][2]; EACH acc[i][0] = acc[i][1] = _mm256_setzero_ps();
    Fetch f(g, L, nc / 32, L.extra);
    for (int b = 0; b < nc / 32; b++) for (int o = 0; o < 16; o += 8) {
        if (!o) f.to(b);
        const auto plane = [&](const uint8_t* p, I* ia) {
            I half[M]; EACH ia[i] = half[i] = _mm256_setzero_si256();
            times<4>([&](auto k) { const int c = b * 4 + k; const I v = ld(p + size_t(c) * 64 + o * 4), lo = _mm256_and_si256(v, nib), hi = _mm256_and_si256(_mm256_srli_epi16(v, 4), nib); EACH { add<8>(ia[i], half[i], 2 * k, lo, four(in[i].q + c * 8)); add<8>(ia[i], half[i], 2 * k + 1, hi, four(in[i].q + c * 8 + 4)); } });
        };
        I ia[M], low[M]; plane(g + L.extra, ia); if (ALL) plane(g, low);
        const __m256 sc = ALL ? half8(g + L.scales + size_t(b) * 32 + o * 2) : _mm256_mul_ps(half8(g + L.scales + size_t(b) * 32 + o * 2), _mm256_set1_ps(0.5f));
        EACH {
            I a = _mm256_sub_epi32(_mm256_slli_epi32(ia[i], ALL ? 4 : 5), _mm256_set1_epi32((ALL ? 128 : 241) * (in[i].sum16[2 * b] + in[i].sum16[2 * b + 1]))); if (ALL) a = _mm256_add_epi32(a, low[i]);
            acc[i][o / 8] = _mm256_fmadd_ps(_mm256_cvtepi32_ps(a), _mm256_mul_ps(sc, _mm256_set1_ps(in[i].scale[b])), acc[i][o / 8]);
        }
    }
    EACH { _mm256_storeu_ps(out[i], acc[i][0]); _mm256_storeu_ps(out[i] + 8, acc[i][1]); }
}
#ifdef MK_VNNI  // the weights made unsigned; both halves of a cache line in one go
template <int M> FLATTEN static void b8(const uint8_t* g, const GroupLayout& L, int nc, const QInput*, const Tile& t, float* const* out) {
    const I flip = _mm256_set1_epi8(-128); __m256 acc[M][2]; EACH acc[i][0] = acc[i][1] = _mm256_setzero_ps();
    Fetch f(g, L, nc / 32);
    for (int b = 0; b < nc / 32; b++) {
        f.to(b); const Run& r = t.run[b]; I n[M][2]; EACH n[i][0] = n[i][1] = all(r.start + i);
        times<8>([&](auto k) {
            const int c = b * 8 + k; const I x = _mm256_xor_si256(ld(g + size_t(c) * 64), flip), y = _mm256_xor_si256(ld(g + size_t(c) * 64 + 32), flip);
            EACH { const I q = four(t.q[i] + c * 4); n[i][0] = dp(n[i][0], x, q); n[i][1] = dp(n[i][1], y, q); }
        });
        for (int o = 0; o < 2; o++) { const __m256 sc = half8(g + L.scales + size_t(b) * 32 + o * 16); EACH acc[i][o] = _mm256_fmadd_ps(_mm256_cvtepi32_ps(n[i][o]), _mm256_mul_ps(sc, all(r.scale + i)), acc[i][o]); }
    }
    EACH { _mm256_storeu_ps(out[i], acc[i][0]); _mm256_storeu_ps(out[i] + 8, acc[i][1]); }
}
#else
template <int M> FLATTEN static void b8(const uint8_t* g, const GroupLayout& L, int nc, const QInput* in, const Tile&, float* const* out) {
    __m256 acc[M][2]; EACH acc[i][0] = acc[i][1] = _mm256_setzero_ps();
    Fetch f(g, L, nc / 32);
    for (int b = 0; b < nc / 32; b++) for (int o = 0; o < 16; o += 8) {
        if (!o) f.to(b);
        I ia[M]; EACH ia[i] = _mm256_setzero_si256();
        for (int c = b * 8; c < b * 8 + 8; c++) {
            I w = ld(g + size_t(c) * 64 + o * 4), mag = _mm256_abs_epi8(w);
            EACH ia[i] = dp(ia[i], mag, _mm256_sign_epi8(four(in[i].q + c * 4), w));
        }
        __m256 sc = half8(g + L.scales + size_t(b) * 32 + o * 2);
        EACH acc[i][o / 8] = _mm256_fmadd_ps(_mm256_cvtepi32_ps(ia[i]), _mm256_mul_ps(sc, _mm256_set1_ps(in[i].scale[b])), acc[i][o / 8]);
    }
    EACH { _mm256_storeu_ps(out[i], acc[i][0]); _mm256_storeu_ps(out[i] + 8, acc[i][1]); }
}
#endif

template <int M> FLATTEN static void bf(const uint8_t* g, const GroupLayout& L, int nc, const QInput* in, float* const* out) {
    __m256 acc[2][M][4]; for (auto& h : acc) EACH for (auto& a : h[i]) a = _mm256_setzero_ps();
    Fetch f(g, L, nc / 4);
    for (int c0 = 0; c0 < nc; c0 += 64) for (int o = 0; o < 2; o++) for (int c = c0; c < std::min(c0 + 64, nc); c += 4) for (int u = 0; u < 4; u++) {
        if (!u && !o) f.to(c / 4);
        __m256 w = _mm256_castsi256_ps(_mm256_slli_epi32(_mm256_cvtepu16_epi32(_mm_loadu_si128((const __m128i*)(g + size_t(c + u) * 32 + o * 16))), 16));
        EACH acc[o][i][u] = _mm256_fmadd_ps(w, _mm256_set1_ps(in[i].x[c + u]), acc[o][i][u]);
    }
    for (int o = 0; o < 2; o++) EACH _mm256_storeu_ps(out[i] + o * 8, _mm256_add_ps(_mm256_add_ps(acc[o][i][0], acc[o][i][1]), _mm256_add_ps(acc[o][i][2], acc[o][i][3])));
}

template <int M> FLATTEN static void ff(const uint8_t* g, const GroupLayout& L, int nc, const QInput* in, float* const* out) {
    __m256 acc[M][2]; EACH acc[i][0] = acc[i][1] = _mm256_setzero_ps();
    Fetch f(g, L, nc);
    for (int c = 0; c < nc; c++) {
        f.to(c); const float* p = (const float*)(g + size_t(c) * 64); const __m256 w0 = _mm256_loadu_ps(p), w1 = _mm256_loadu_ps(p + 8);
        EACH { const __m256 x = _mm256_set1_ps(in[i].x[c]); acc[i][0] = _mm256_fmadd_ps(w0, x, acc[i][0]); acc[i][1] = _mm256_fmadd_ps(w1, x, acc[i][1]); }
    }
    EACH { _mm256_storeu_ps(out[i], acc[i][0]); _mm256_storeu_ps(out[i] + 8, acc[i][1]); }
}
template <int M> FLATTEN static void k2(const uint8_t* g, const GroupLayout& L, int nc, const QInput* in, float* const* out) {
    const I two = _mm256_set1_epi8(3); const __m128i four_bits = _mm_set1_epi8(15); __m256 acc[M][2]; EACH acc[i][0] = acc[i][1] = _mm256_setzero_ps();
    Fetch f(g, L, nc / 16);
    for (int s = 0; s < nc / kSuper; s++) for (int o = 0; o < 16; o += 8) {
        __m256 sa[M], sm[M]; EACH sa[i] = sm[i] = _mm256_setzero_ps();
        for (int b = s * 16; b < s * 16 + 16; b++) {
            if (!o) f.to(b);
            const I h = ld(g + size_t(b) * 64 + o * 4), w[4] = {_mm256_and_si256(h, two), _mm256_and_si256(_mm256_srli_epi16(h, 2), two), _mm256_and_si256(_mm256_srli_epi16(h, 4), two), _mm256_and_si256(_mm256_srli_epi16(h, 6), two)};
            const __m128i both = _mm_loadl_epi64((const __m128i*)(g + L.scales + size_t(b) * kRows + o));
            const __m256 sc = _mm256_cvtepi32_ps(_mm256_cvtepu8_epi32(_mm_and_si128(both, four_bits))), mn = _mm256_cvtepi32_ps(_mm256_cvtepu8_epi32(_mm_and_si128(_mm_srli_epi16(both, 4), four_bits)));
            EACH {
                I a = _mm256_setzero_si256(), half = a; times<4>([&](auto k) { add<4>(a, half, k, w[k], four(in[i].q + b * 16 + k * 4)); });
                const float xs = in[i].scale[b / 2]; sa[i] = _mm256_fmadd_ps(_mm256_cvtepi32_ps(a), _mm256_mul_ps(sc, _mm256_set1_ps(xs)), sa[i]); sm[i] = _mm256_fmadd_ps(mn, _mm256_set1_ps(xs * float(in[i].sum16[b])), sm[i]);
            }
        }
        const __m256 d = half8(g + L.d + size_t(s) * 32 + o * 2), dm = half8(g + L.dmin + size_t(s) * 32 + o * 2);
        EACH acc[i][o / 8] = _mm256_fnmadd_ps(sm[i], dm, _mm256_fmadd_ps(sa[i], d, acc[i][o / 8]));
    }
    EACH { _mm256_storeu_ps(out[i], acc[i][0]); _mm256_storeu_ps(out[i] + 8, acc[i][1]); }
}

template <int M> FLATTEN static void t6(const uint8_t* g, const GroupLayout& L, int nc, const QInput* in, float* const* out) {
    const I two = _mm256_set1_epi8(3); __m256 acc[M][2]; EACH acc[i][0] = acc[i][1] = _mm256_setzero_ps();
    Fetch f(g, L, nc / 16, L.extra);
    for (int s = 0; s < nc / kSuper; s++) for (int o = 0; o < 16; o += 8) {
        __m256 sa[M]; EACH sa[i] = _mm256_setzero_ps();
        for (int b = s * 16; b < s * 16 + 16; b++) {
            if (!o) f.to(b);
            const I h = ld(g + L.extra + size_t(b) * 64 + o * 4), w[4] = {_mm256_and_si256(h, two), _mm256_and_si256(_mm256_srli_epi16(h, 2), two), _mm256_and_si256(_mm256_srli_epi16(h, 4), two), _mm256_and_si256(_mm256_srli_epi16(h, 6), two)};
            const __m256 sc = i8f(g + L.scales + size_t(b) * kRows + o);
            EACH {
                I a = _mm256_setzero_si256(), half = a; times<4>([&](auto k) { add<4>(a, half, k, w[k], four(in[i].q + b * 16 + k * 4)); });
                sa[i] = _mm256_fmadd_ps(_mm256_fmadd_ps(_mm256_cvtepi32_ps(a), _mm256_set1_ps(16), _mm256_set1_ps(-24.5f * in[i].sum16[b])), _mm256_mul_ps(sc, _mm256_set1_ps(in[i].scale[b / 2])), sa[i]);
            }
        }
        const __m256 d = half8(g + L.d + size_t(s) * 32 + o * 2); EACH acc[i][o / 8] = _mm256_fmadd_ps(sa[i], d, acc[i][o / 8]);
    }
    EACH { _mm256_storeu_ps(out[i], acc[i][0]); _mm256_storeu_ps(out[i] + 8, acc[i][1]); }
}

static inline bool book_layout(Fmt f) { return f == Fmt::X3 || f == Fmt::D3 || f == Fmt::Y3; }
// The magnitudes of the codebook entries, one byte per weight; the small codebook's are halved, so that four products with an input
// fit into 16 bits.
struct Magnitudes {
    uint32_t t[768];
    Magnitudes() { for (int i = 0; i < 768; i++) { t[i] = 0; for (int k = 0; k < 4; k++) { const int c = 8 + ((i < 256 ? kGridIQ3XXS[i] : kGridIQ3S[i - 256]) >> (3 * k) & 7); t[i] |= uint32_t(i < 256 ? kLut[LUT_IQ3XXS][c] / 2 : kLut[LUT_IQ3S][c]) << (8 * k); } } }
};
static const Magnitudes kMagnitudes;
// The codebook entries of eight rows, whose numbers stand four apart; 16-bit ones with rows 2 and 3 after 4 and 5. Plain loads: gather
// instructions are slow on many CPUs.
template <class E> static inline I entries(const uint32_t* T, const E* e) {
    auto at = [&](int r) { return _mm256_castps_si256(_mm256_broadcast_ss((const float*)(T + e[4 * (sizeof(E) == 2 && r >= 2 && r < 6 ? r ^ 6 : r)]))); };
    const I a = _mm256_blend_epi32(at(0), at(1), 0x22), b = _mm256_blend_epi32(at(2), at(3), 0x88), c = _mm256_blend_epi32(at(4), at(5), 0x22), d = _mm256_blend_epi32(at(6), at(7), 0x88);
    return _mm256_blend_epi32(_mm256_blend_epi32(a, b, 0xCC), _mm256_blend_epi32(c, d, 0xCC), 0xF0);
}
#ifdef MK_VNNI
// The p-th entries of eight rows, whose numbers' bytes are in v and, for Y3, ninth bits in nine (a row's four in the lowest bits of its word).
// A CPU with this instruction set gathers faster than it loads them one by one.
template <Fmt F, int p> static inline I gathered(const uint32_t* T, I v, [[maybe_unused]] I nine) {
    I n = _mm256_srli_epi32(v, 8 * p); if (p < 3) n = _mm256_and_si256(n, _mm256_set1_epi32(255));
    if (F == Fmt::Y3) n = _mm256_or_si256(n, _mm256_and_si256(_mm256_slli_epi32(nine, 8 - p), _mm256_set1_epi32(256)));
    return _mm256_i32gather_epi32((const int*)T, n, 4);
}
static inline I nines(uint64_t all, int o) { return _mm256_srlv_epi32(_mm256_set1_epi32(int32_t(all >> (32 * o))), _mm256_setr_epi32(0, 4, 8, 12, 16, 20, 24, 28)); }
#endif
// signs3() without a detour through memory: loading four words that were just stored one by one as a whole would have to wait.
template <Fmt F> static inline I signs_of(const uint8_t* g, const GroupLayout& L, size_t c) {
    if (F != Fmt::D3) return ld(g + L.extra + (F == Fmt::X3 ? c * 32 : (c >> 1) * 80 + (c & 1) * 32));
    const uint8_t *p = g + L.extra + (c >> 1) * 56, *n = p + (c & 1) * 24; auto word = [](const uint8_t* at) { uint64_t v; std::memcpy(&v, at, 8); return v; };
    const uint64_t w = (word(p + 48) >> (c & 1)) & 0x5555555555555555u, x = word(n) ^ word(n + 8) ^ word(n + 16) ^ w;
    return _mm256_blend_epi32(ld(n), _mm256_set1_epi64x(int64_t(w | ((x ^ (x << 1)) & 0xAAAAAAAAAAAAAAAAu))), 0xC0);
}
// Half o of the rows of these signs. Byte k of a row: those of the k-th weights of its four entries, in the upper half of the byte, which is never 0.
static inline I row_signs(I s, int o) {
    const I halves = _mm256_setr_epi32(0, 2, 4, 6, 1, 3, 5, 7), up = _mm256_setr_epi32(4, 0, 4, 0, 4, 0, 4, 0), plane = _mm256_setr_epi8(0, 4, 8, 12, 0, 4, 8, 12, 1, 5, 9, 13, 1, 5, 9, 13, 2, 6, 10, 14, 2, 6, 10, 14, 3, 7, 11, 15, 3, 7, 11, 15);
    s = _mm256_permutevar8x32_epi32(s, halves); return _mm256_or_si256(_mm256_sllv_epi32(_mm256_shuffle_epi8(o ? _mm256_permute2x128_si256(s, s, 0x11) : _mm256_permute2x128_si256(s, s, 0x00), plane), up), _mm256_set1_epi8(1));
}
// The numbers of the entries of a superblock of Y3, in the order entries() wants. All before the first is used: reading single numbers
// out of vectors just stored is slow.
static inline void numbers(const uint8_t* g, const GroupLayout& L, size_t s, uint16_t* to) {
    const I byte = _mm256_setr_epi8(0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 2, 2, 2, 2, 3, 3, 3, 3, 3, 3, 3, 3), bits = _mm256_set1_epi64x(int64_t(0x8040201008040201u)), one = _mm256_set1_epi8(1);
    for (size_t c = s * 16; c < s * 16 + 16; c++) {
        const uint64_t nine = ninth3(g, L, c);
        for (int o = 0; o < 2; o++, to += 32) {
            const I v = ld(g + c * 64 + o * 32), h = _mm256_min_epu8(_mm256_and_si256(_mm256_shuffle_epi8(_mm256_set1_epi32(int32_t(nine >> (32 * o))), byte), bits), one);
            _mm256_store_si256((I*)to, _mm256_unpacklo_epi8(v, h)); _mm256_store_si256((I*)(to + 16), _mm256_unpackhi_epi8(v, h));
        }
    }
}
template <Fmt F> static inline void scales3(const uint8_t* g, const GroupLayout& L, size_t b, __m256* sc) {  // of the inputs 32b..32b+31
    if (F == Fmt::X3) { sc[0] = i8f(g + L.scales + b * kRows); sc[1] = i8f(g + L.scales + b * kRows + 8); return; }
    const __m128i both = _mm_loadu_si128((const __m128i*)(g + L.scales + (b >> 1) * kRows)), v = _mm_and_si128(b & 1 ? _mm_srli_epi16(both, 4) : both, _mm_set1_epi8(15)), odd = _mm_or_si128(_mm_add_epi8(v, v), _mm_set1_epi8(1));
    sc[0] = _mm256_cvtepi32_ps(_mm256_cvtepi8_epi32(odd)); sc[1] = _mm256_cvtepi32_ps(_mm256_cvtepi8_epi32(_mm_srli_si128(odd, 8)));
}
// X3, D3 and Y3 for few inputs, all sixteen rows, without a detour through another layout. The integer sums are those of n4().
// Inside its caller the compiler runs out of registers, which costs a sixth of the speed.
template <int M, Fmt F> FLATTEN NOINLINE static void book3(const uint8_t* g, const GroupLayout& L, int nc, const QInput* in, float* const* out) {
    constexpr bool large = F == Fmt::Y3; const uint32_t* T = kMagnitudes.t + (large ? 256 : 0);
    __m256 acc[M][2]; EACH acc[i][0] = acc[i][1] = _mm256_setzero_ps();
    Fetch f(g, L, nc / 32);
    for (int s = 0; s < nc / kSuper; s++) {
        __m256 sa[M][2]; EACH sa[i][0] = sa[i][1] = _mm256_setzero_ps();
#ifndef MK_VNNI
        alignas(32) uint16_t wide[1024]; if (large) numbers(g, L, size_t(s), wide);
#endif
        for (int b = s * 8; b < s * 8 + 8; b++) {
            f.to(b); I ia[M][2]; EACH ia[i][0] = ia[i][1] = _mm256_setzero_si256();
            for (int c = 2 * b; c < 2 * b + 2; c++) {
                const I sign = signs_of<F>(g, L, size_t(c)); const uint8_t* e = g + size_t(c) * 64;
#ifdef MK_VNNI
                // Both halves in one go over the inputs, written out: compilers keep the loops, which loses more than this gains.
                const uint64_t nine = large ? ninth3(g, L, size_t(c)) : 0; const I signs[2] = {row_signs(sign, 0), row_signs(sign, 1)}, v[2] = {ld(e), ld(e + 32)}, ninth[2] = {nines(nine, 0), nines(nine, 1)};
#define STEP(p, o) { const I w = gathered<F, p>(T, v[o], ninth[o]), n = _mm256_slli_epi16(signs[o], 3 - p); EACH ia[i][o] = dp(ia[i][o], w, _mm256_sign_epi8(four(in[i].q + c * 16 + p * 4), n)); }
                STEP(0, 0) STEP(0, 1) STEP(1, 0) STEP(1, 1) STEP(2, 0) STEP(2, 1) STEP(3, 0) STEP(3, 1)
#undef STEP
#else
                const uint16_t* n16 = wide + (c & 15) * 64;
                for (int o = 0; o < 2; o++) {
                    const I signs = row_signs(sign, o); I sum[M]; EACH sum[i] = _mm256_setzero_si256();
                    for (int p = 0; p < 4; p++) {
                        const I w = large ? entries(T, n16 + o * 32 + p) : entries(T, e + o * 32 + p), n = _mm256_slli_epi16(signs, 3 - p);  // the top bit of a byte is the sign
                        EACH sum[i] = _mm256_add_epi16(sum[i], _mm256_maddubs_epi16(w, _mm256_sign_epi8(four(in[i].q + c * 16 + p * 4), n)));
                    }
                    EACH ia[i][o] = _mm256_add_epi32(ia[i][o], _mm256_madd_epi16(sum[i], _mm256_set1_epi16(1)));
                }
#endif
            }
            __m256 sc[2]; scales3<F>(g, L, size_t(b), sc);
            EACH for (int o = 0; o < 2; o++) sa[i][o] = _mm256_fmadd_ps(_mm256_cvtepi32_ps(large ? ia[i][o] : _mm256_add_epi32(ia[i][o], ia[i][o])), _mm256_mul_ps(sc[o], _mm256_set1_ps(in[i].scale[b])), sa[i][o]);
        }
        for (int o = 0; o < 2; o++) { const __m256 d = _mm256_mul_ps(half8(g + L.d + size_t(s) * 32 + o * 16), _mm256_set1_ps(kLutUnit[large ? LUT_IQ3S : LUT_IQ3XXS])); EACH acc[i][o] = _mm256_fmadd_ps(sa[i][o], d, acc[i][o]); }
    }
    EACH { _mm256_storeu_ps(out[i], acc[i][0]); _mm256_storeu_ps(out[i] + 8, acc[i][1]); }
}

template <int N, int ADD> struct Entries2 {  // the magnitudes of an entry, one byte per weight
    uint64_t t[N] = {};
    constexpr Entries2(const uint16_t (&grid)[N]) { for (int e = 0; e < N; e++) for (int k = 0; k < 8; k++) t[e] |= uint64_t(ADD + kMagIQ2[(grid[e] >> (2 * k)) & 3]) << (8 * k); }
};
// X1, eight rows of a block of 32 inputs. An entry gives the magnitudes of eight inputs, three signs and a lookup the signs of four of them, as 1
// or -1: the fourth is the parity of the three but for the bit that says the parity of all.
static constexpr Entries2<256, 0> kEntries1(kGridIQ2XXS);
struct Signs1 { I t = _mm256_setr_epi32(0x01010101, int(0xFF0101FF), int(0xFF01FF01), 0x0101FFFF, int(0xFFFF0101), 0x01FF01FF, 0x01FFFF01, int(0xFFFFFFFF)), one = _mm256_set1_epi8(1), last = _mm256_set1_epi32(int(0x80000000)); };
template <int W> static inline void weights1(const uint8_t* at, I h, const Signs1& S, I* mag, I* sign) {  // of the inputs 8W..8W+7: magnitudes and signs of four and of four more
    const uint8_t* n = at + (W >> 1) * 8 + (W & 1); auto entry = [&](int k) { return _mm256_castpd_si256(_mm256_broadcast_sd((const double*)(kEntries1.t + n[k]))); };
    const I a = _mm256_blend_epi32(_mm256_blend_epi32(entry(0), entry(2), 0x0C), _mm256_blend_epi32(entry(16), entry(18), 0xC0), 0xF0), b = _mm256_blend_epi32(_mm256_blend_epi32(entry(4), entry(6), 0x0C), _mm256_blend_epi32(entry(20), entry(22), 0xC0), 0xF0);
    mag[0] = _mm256_castps_si256(_mm256_shuffle_ps(_mm256_castsi256_ps(a), _mm256_castsi256_ps(b), 0x88)); mag[1] = _mm256_castps_si256(_mm256_shuffle_ps(_mm256_castsi256_ps(a), _mm256_castsi256_ps(b), 0xDD));
    constexpr int from = (W & 1) * 16 + (W >> 1) * 4; const I turn = _mm256_or_si256(_mm256_and_si256(_mm256_slli_epi32(h, 28 - from), S.last), S.one);
    sign[0] = _mm256_sign_epi8(_mm256_permutevar8x32_epi32(S.t, _mm256_srli_epi32(h, from)), turn); sign[1] = _mm256_sign_epi8(_mm256_permutevar8x32_epi32(S.t, _mm256_srli_epi32(h, from + 8)), turn);
}
static inline __m256 scale1(I h) {
    auto bit = [&](int from, int to) { return _mm256_and_si256(_mm256_srli_epi32(h, from - to), _mm256_set1_epi32(1 << to)); };  // to where it is in 2q + 1
    return _mm256_cvtepi32_ps(_mm256_or_si256(_mm256_or_si256(_mm256_or_si256(bit(11, 1), bit(15, 2)), _mm256_or_si256(bit(27, 3), bit(31, 4))), _mm256_set1_epi32(1)));
}
// Y2: the same with entries of ten bits and signs that are all there. n: the numbers of the entries, see numbers2().
static constexpr Entries2<1024, 0> kEntriesY(kGridIQ2S);
template <int W> static inline void weights2(const uint16_t* n, I h, I* mag, I* sign) {
    auto entry = [&](int k) { return _mm256_castpd_si256(_mm256_broadcast_sd((const double*)(kEntriesY.t + n[(W >> 1) * 16 + (W & 1) + 2 * k]))); };
    const I a = _mm256_blend_epi32(_mm256_blend_epi32(entry(0), entry(1), 0x0C), _mm256_blend_epi32(entry(4), entry(5), 0xC0), 0xF0), b = _mm256_blend_epi32(_mm256_blend_epi32(entry(2), entry(3), 0x0C), _mm256_blend_epi32(entry(6), entry(7), 0xC0), 0xF0);
    mag[0] = _mm256_castps_si256(_mm256_shuffle_ps(_mm256_castsi256_ps(a), _mm256_castsi256_ps(b), 0x88)); mag[1] = _mm256_castps_si256(_mm256_shuffle_ps(_mm256_castsi256_ps(a), _mm256_castsi256_ps(b), 0xDD));
    const I bit = _mm256_set1_epi32(W >> 1 ? int(0x80402010) : 0x08040201), first = _mm256_add_epi8(_mm256_broadcastsi128_si256(_mm_setr_epi8(0, 0, 0, 0, 4, 4, 4, 4, 8, 8, 8, 8, 12, 12, 12, 12)), _mm256_set1_epi8((W & 1) * 2));
    for (int k = 0; k < 2; k++) sign[k] = _mm256_or_si256(_mm256_cmpeq_epi8(_mm256_and_si256(_mm256_shuffle_epi8(h, _mm256_add_epi8(first, _mm256_set1_epi8(char(k)))), bit), bit), _mm256_set1_epi8(1));
}
static inline void numbers2(const uint8_t* g, const GroupLayout& L, size_t s, uint16_t (*to)[2][32]) {  // of a superblock: [32 inputs][eight rows]
    const I bit8 = _mm256_broadcastsi128_si256(_mm_setr_epi32(0x04010401, 0x04010401, 0x40104010, 0x40104010)), bit9 = _mm256_add_epi8(bit8, bit8), one = _mm256_set1_epi8(1), two = _mm256_set1_epi8(2);
    const I row = _mm256_add_epi32(_mm256_broadcastsi128_si256(_mm_setr_epi8(0, 0, 1, 1, 2, 2, 3, 3, 0, 0, 1, 1, 2, 2, 3, 3)), _mm256_setr_epi32(0, 0, 0, 0, 0x04040404, 0x04040404, 0x04040404, 0x04040404));
    for (size_t b = 0; b < 8; b++) {
        const I more = _mm256_broadcastsi128_si256(_mm_loadu_si128((const __m128i*)(g + L.extra + (s * 8 + b) * 16)));
        for (int o = 0; o < 2; o++) {
            const I e = ld(g + (s * 8 + b) * 128 + o * 32), x = _mm256_shuffle_epi8(more, o ? _mm256_add_epi8(row, _mm256_set1_epi8(8)) : row), h = _mm256_or_si256(_mm256_min_epu8(_mm256_and_si256(x, bit8), one), _mm256_min_epu8(_mm256_and_si256(x, bit9), two));
            _mm256_store_si256((I*)to[b][o], _mm256_unpacklo_epi8(e, h)); _mm256_store_si256((I*)(to[b][o] + 16), _mm256_unpackhi_epi8(e, h));
        }
    }
}
template <int M> FLATTEN NOINLINE static void y2(const uint8_t* g, const GroupLayout& L, int nc, const QInput* in, float* const* out) {
    __m256 acc[M][2]; EACH acc[i][0] = acc[i][1] = _mm256_setzero_ps();
    Fetch f(g, L, nc / 32);
    for (int s = 0; s < nc / kSuper; s++) {
        __m256 sa[M][2]; EACH sa[i][0] = sa[i][1] = _mm256_setzero_ps(); alignas(32) uint16_t number[8][2][32]; numbers2(g, L, size_t(s), number);
        for (int b = s * 8; b < s * 8 + 8; b++) {
            f.to(b); __m256 scale[2][2]; scales3<Fmt::D3>(g, L, size_t(2 * b), scale[0]); scales3<Fmt::D3>(g, L, size_t(2 * b + 1), scale[1]);  // laid out alike
            for (int o = 0; o < 2; o++) {
                const I h = ld(g + size_t(b) * 128 + 64 + o * 32);
                times<2>([&](auto part) {
                    I n[M]; EACH n[i] = _mm256_setzero_si256();
                    times<2>([&](auto w) {
                        I mag[2], sign[2]; weights2<part * 2 + w>(number[b & 7][o], h, mag, sign);
                        EACH { I half = n[i]; for (int k = 0; k < 2; k++) add<2>(n[i], half, k, mag[k], _mm256_sign_epi8(four(in[i].q + b * 32 + part * 16 + w * 8 + k * 4), sign[k])); }
                    });
                    EACH sa[i][o] = _mm256_fmadd_ps(_mm256_cvtepi32_ps(n[i]), _mm256_mul_ps(scale[part][o], _mm256_set1_ps(in[i].scale[b])), sa[i][o]);
                });
            }
        }
        for (int o = 0; o < 2; o++) { const __m256 d = _mm256_mul_ps(half8(g + L.d + size_t(s) * 32 + o * 16), _mm256_set1_ps(kLutUnit[LUT_IQ2])); EACH acc[i][o] = _mm256_fmadd_ps(sa[i][o], d, acc[i][o]); }
    }
    EACH { _mm256_storeu_ps(out[i], acc[i][0]); _mm256_storeu_ps(out[i] + 8, acc[i][1]); }
}
// For few inputs straight from the entries; the signs go to the inputs instead of the weights.
template <int M> FLATTEN NOINLINE static void x1(const uint8_t* g, const GroupLayout& L, int nc, const QInput* in, float* const* out) {
    __m256 acc[M][2]; EACH acc[i][0] = acc[i][1] = _mm256_setzero_ps();
    const Signs1 S; Fetch f(g, L, nc / 32);
    for (int s = 0; s < nc / kSuper; s++) {
        __m256 sa[M][2]; EACH sa[i][0] = sa[i][1] = _mm256_setzero_ps();
        for (int b = s * 8; b < s * 8 + 8; b++) {
            f.to(b);
            for (int o = 0; o < 2; o++) {
                const uint8_t* at = g + size_t(b) * 128 + o * 32; const I h = ld(at + 64); I n[M]; EACH n[i] = _mm256_setzero_si256();
                times<4>([&](auto w) {
                    I mag[2], sign[2]; weights1<w>(at, h, S, mag, sign);
                    EACH { I half = n[i]; for (int k = 0; k < 2; k++) add<2>(n[i], half, k, mag[k], _mm256_sign_epi8(four(in[i].q + b * 32 + w * 8 + k * 4), sign[k])); }
                });
                const __m256 scale = scale1(h); EACH sa[i][o] = _mm256_fmadd_ps(_mm256_cvtepi32_ps(n[i]), _mm256_mul_ps(scale, _mm256_set1_ps(in[i].scale[b])), sa[i][o]);
            }
        }
        for (int o = 0; o < 2; o++) { const __m256 d = _mm256_mul_ps(half8(g + L.d + size_t(s) * 32 + o * 16), _mm256_set1_ps(kLutUnit[LUT_IQ2])); EACH acc[i][o] = _mm256_fmadd_ps(sa[i][o], d, acc[i][o]); }
    }
    EACH { _mm256_storeu_ps(out[i], acc[i][0]); _mm256_storeu_ps(out[i] + 8, acc[i][1]); }
}

// R2, R3 and R4. The weights are taken as (value + 127) / 2, which is 0..127. The upper half of the windows is turned round, looked up among 32
// and turned back: value(63 - w) = -value(w).
struct RingBook {
    I t[2]; __m256 step[2];
    explicit RingBook(const RingTable& r, Fmt f) {
        const I v = _mm256_add_epi8(ld((const uint8_t*)r.value), _mm256_set1_epi8(127)), u = _mm256_and_si256(_mm256_srli_epi16(v, 1), _mm256_set1_epi8(127));
        t[0] = _mm256_permute2x128_si256(u, u, 0x00); t[1] = _mm256_xor_si256(t[0], _mm256_permute2x128_si256(u, u, 0x11));
        if (f == Fmt::R4) for (auto& x : t) x = _mm256_or_si256(x, _mm256_set1_epi8(-128));
        step[0] = _mm256_loadu_ps(r.step); step[1] = _mm256_loadu_ps(r.step + 8);
    }
    // i: a number of 0..31, of which a shuffle takes the lower four bits. more: the same with the top bit set, which gives 0, where it is below 16.
    // So the second table holds what the upper 16 values differ in; in R4 all have a top bit as well, against the one that is in `turn`.
    inline I look(I i, I more, I turn) const { return _mm256_xor_si256(_mm256_xor_si256(_mm256_shuffle_epi8(t[0], i), _mm256_shuffle_epi8(t[1], more)), turn); }
    inline void scales(const uint8_t* g, const GroupLayout& L, size_t b, __m256* to) const {  // of the inputs 32b..32b+31
        const __m128i v = _mm_loadl_epi64((const __m128i*)(g + L.scales + (b >> 1) * 8)), n = _mm_unpacklo_epi8(v, _mm_srli_epi16(v, 4));
        for (int o = 0; o < 2; o++) { const I k = _mm256_cvtepu8_epi32(o ? _mm_srli_si128(n, 8) : n); to[o] = _mm256_blendv_ps(_mm256_permutevar8x32_ps(step[0], k), _mm256_permutevar8x32_ps(step[1], k), _mm256_castsi256_ps(_mm256_slli_epi32(k, 28))); }
    }
};
// From four plane bits: 127 where bit J of them says that the window is to be turned round. For R4, from two pairs of them, the same with 128
// where the lower 16 of the 32 are meant.
alignas(16) static const uint8_t kTurn[4][16] = {{0, 127, 0, 127, 0, 127, 0, 127, 0, 127, 0, 127, 0, 127, 0, 127}, {0, 0, 127, 127, 0, 0, 127, 127, 0, 0, 127, 127, 0, 0, 127, 127},
    {0, 0, 0, 0, 127, 127, 127, 127, 0, 0, 0, 0, 127, 127, 127, 127}, {0, 0, 0, 0, 0, 0, 0, 0, 127, 127, 127, 127, 127, 127, 127, 127}};
alignas(16) static const uint8_t kTurn4[2][16] = {{128, 0, 127, 255, 128, 0, 127, 255, 128, 0, 127, 255, 128, 0, 127, 255}, {128, 128, 128, 128, 0, 0, 0, 0, 127, 127, 127, 127, 255, 255, 255, 255}};
static inline I both(const uint8_t* t) { return _mm256_broadcastsi128_si256(_mm_load_si128((const __m128i*)t)); }
template <int S> static inline I pick(I a, I b) { return _mm256_castps_si256(_mm256_shuffle_ps(_mm256_castsi256_ps(a), _mm256_castsi256_ps(b), S)); }
// 32 inputs of eight rows, in two parts. RUNS: every second run of 4 inputs, the rows in their order; else all inputs of four rows, the words 0-3 or 4-7.
// x: the bits of the words as they are and read on from bit 4, as circles. p: plane bits of the inputs, four to a byte.
template <Fmt F, bool RUNS> struct RingPart {
    I x[2], p[2];
    RingPart(const uint8_t* r, int o, int i) {
        const I a = ld(r + o * 32), b = ld(r + 64 + o * 32), nib = _mm256_set1_epi8(15); auto take = [&](I u, I v) { return RUNS ? i ? pick<0xDD>(u, v) : pick<0x88>(u, v) : i ? v : u; };
        x[0] = take(a, b); x[1] = RUNS ? _mm256_or_si256(_mm256_srli_epi32(x[0], 4), _mm256_slli_epi32(i ? pick<0x88>(a, b) : pick<0xDD>(a, b), 28)) : _mm256_or_si256(_mm256_srli_epi64(x[0], 4), _mm256_slli_epi64(x[0], 60));
        if (F == Fmt::R3) { const I v = ld(r + 128 + o * 32); p[0] = p[1] = _mm256_and_si256(take(v, _mm256_srli_epi16(v, 4)), nib); }
        if (F == Fmt::R4) { const I v = take(ld(r + 128 + o * 32), ld(r + 192 + o * 32)); p[0] = _mm256_and_si256(v, nib); p[1] = _mm256_and_si256(_mm256_srli_epi16(v, 4), nib); }
    }
    template <int J> inline I weights(const RingBook& book) const {  // of the inputs 8J..8J+7, or four of them
        const I w = J % 2 ? _mm256_srli_epi16(x[J / 2], 2) : x[J / 2];
        if (F == Fmt::R4) {
            const I turn = _mm256_shuffle_epi8(both(kTurn4[J % 2]), p[J / 2]), i = _mm256_xor_si256(_mm256_and_si256(w, _mm256_set1_epi8(15)), turn);
            return book.look(_mm256_and_si256(i, _mm256_set1_epi8(127)), i, turn);
        }
        const I turn = F == Fmt::R3 ? _mm256_shuffle_epi8(both(kTurn[J]), p[0]) : _mm256_and_si256(_mm256_cmpgt_epi8(_mm256_setzero_si256(), _mm256_slli_epi16(w, 2)), _mm256_set1_epi8(127));
        const I i = _mm256_and_si256(_mm256_xor_si256(w, turn), _mm256_set1_epi8(31));
        return book.look(i, _mm256_sub_epi8(i, _mm256_set1_epi8(16)), turn);
    }
};
// n + the doubled products of the weights. VNNI wants them doubled before, as in the panel, or the sums afterwards.
#ifdef MK_VNNI
constexpr bool kDoubled = true;
static inline I twice(I n, I u, I s) { return dp(n, u, s); }
#else
constexpr bool kDoubled = false;
static inline I twice(I n, I u, I s) { return now(_mm256_add_epi32(n, _mm256_madd_epi16(_mm256_maddubs_epi16(u, s), _mm256_set1_epi16(2)))); }
#endif
static inline I eight(const int8_t* q) { return _mm256_castpd_si256(_mm256_broadcast_sd((const double*)q)); }
static inline __m256 sizes(const uint8_t* g, const GroupLayout& L, int o) { return _mm256_castsi256_ps(_mm256_slli_epi32(_mm256_cvtepu16_epi32(_mm_loadu_si128((const __m128i*)(g + L.d + o * 16))), 16)); }
template <int M, Fmt F> FLATTEN static void ring(const RingTable& table, const uint8_t* g, const GroupLayout& L, int nc, const Tile& t, float* const* out) {
    const RingBook book(table, F); __m256 acc[M][2], sc[2]; EACH acc[i][0] = acc[i][1] = _mm256_setzero_ps();
    Fetch f(g, L, nc / 32); const size_t per = L.scales / (nc / 32);
    for (int b = 0; b < nc / 32; b++) {
        f.to(b); if (b % 2 == 0) book.scales(g, L, size_t(b), sc);
        const Run& r = t.run[b];
        for (int o = 0; o < 2; o++) {
            const RingPart<F, (M > 2)> x(g + b * per, o, 0), y(g + b * per, o, 1); I n[M];
            if constexpr (M > 2) {
                EACH n[i] = kDoubled ? _mm256_setzero_si256() : all(r.start + i);
                times<8>([&](auto c) { const I w = (c % 2 ? y : x).template weights<c / 2>(book); EACH n[i] = twice(n[i], w, four(t.q[i] + b * 32 + c * 4)); });
            } else {
                I m[M]; EACH n[i] = m[i] = kDoubled ? _mm256_setzero_si256() : _mm256_blend_epi32(_mm256_setzero_si256(), all(r.start + i), 0x55);
                times<4>([&](auto j) { const I w = x.template weights<j>(book); EACH n[i] = twice(n[i], w, eight(t.q[i] + b * 32 + j * 8)); });
                times<4>([&](auto j) { const I w = y.template weights<j>(book); EACH m[i] = twice(m[i], w, eight(t.q[i] + b * 32 + j * 8)); });
                EACH n[i] = _mm256_hadd_epi32(n[i], m[i]);
            }
            EACH acc[i][o] = _mm256_fmadd_ps(_mm256_cvtepi32_ps(kDoubled ? _mm256_add_epi32(_mm256_add_epi32(n[i], n[i]), all(r.start + i)) : n[i]), _mm256_mul_ps(sc[o], all(r.scale + i)), acc[i][o]);
        }
    }
    EACH for (int o = 0; o < 2; o++) _mm256_storeu_ps(out[i] + o * 8, _mm256_mul_ps(acc[i][o], sizes(g, L, o)));
}

template <int M> static void group(const QMat& m, const GroupLayout& L, const uint8_t* g, const QInput* in, const Tile& t, float* const* out) {
    switch (m.fmt) {
        case Fmt::N4: n4<M, 4>(g, L, m.nc, m.lut, in, out); break;
        case Fmt::S4: n4<M, 2>(g, L, m.nc, m.lut, in, out); break;
        case Fmt::K2: k2<M>(g, L, m.nc, in, out); break;
        case Fmt::K5: k5<M, true>(g, L, m.nc, t, out); break;
        case Fmt::K4: k5<M, false>(g, L, m.nc, t, out); break;
        case Fmt::K6: k6<M>(g, L, m.nc, t, out); break;
        case Fmt::B8: b8<M>(g, L, m.nc, in, t, out); break;
        case Fmt::Q4: q4<M, false>(g, L, m.nc, in, out); break;
        case Fmt::P8: p8<M, true>(g, L, m.nc, in, out); break;
        case Fmt::H8: p8<M, false>(g, L, m.nc, in, out); break;
        case Fmt::M4: q4<M, true>(g, L, m.nc, in, out); break;
        case Fmt::BF: bf<M>(g, L, m.nc, in, out); break;
        case Fmt::FF: ff<M>(g, L, m.nc, in, out); break;
        case Fmt::T6: t6<M>(g, L, m.nc, in, out); break;
        case Fmt::X3: book3<M, Fmt::X3>(g, L, m.nc, in, out); break;
        case Fmt::D3: book3<M, Fmt::D3>(g, L, m.nc, in, out); break;
        case Fmt::Y3: book3<M, Fmt::Y3>(g, L, m.nc, in, out); break;
        case Fmt::R2: ring<M, Fmt::R2>(*m.ring, g, L, m.nc, t, out); break;
        case Fmt::R3: ring<M, Fmt::R3>(*m.ring, g, L, m.nc, t, out); break;
        case Fmt::R4: ring<M, Fmt::R4>(*m.ring, g, L, m.nc, t, out); break;
        case Fmt::X1: x1<M>(g, L, m.nc, in, out); break;
        case Fmt::Y2: y2<M>(g, L, m.nc, in, out); break;
        case Fmt::X2: case Fmt::K3: break;  // always several()
    }
}
template <int M> static void group_any(int k, const QMat& m, const GroupLayout& L, const uint8_t* g, const QInput* in, const Tile& t, float* const* out) {
    if constexpr (M > 1) if (k < M) return group_any<M - 1>(k, m, L, g, in, t, out);
    group<M>(m, L, g, in, t, out);
}
// Several inputs at once: the weights of a superblock are unpacked once and then applied to every input.
struct Panel {
    I w[64][2];                      // [run of 4 inputs][eight rows][row, input]
    __m256 scale[16][2], least[16][2];  // by run of inputs that share them
};
// share: how many runs of 4 inputs have one scale. shift: what was added to the weights to make them unsigned, or -1 if they stay
// signed. sums: how many products of a pair fit into 16 bits (only used without VNNI). by: what the weights were divided by before.
struct Shape { int share, shift, sums; bool least; int by = 1; };
static Shape shape(const QMat& m) {
    switch (m.fmt) {
        case Fmt::K5: case Fmt::K4: return {8, 0, 4, true};
        case Fmt::Q4: return {8, 8, 4, false};
        case Fmt::M4: return {8, 12, 4, false};
        case Fmt::K6: return {4, 32, 2, false};
        case Fmt::K2: return {4, 0, 4, true};
        case Fmt::X3: case Fmt::D3: return {8, 31, 2, false, 2};
        case Fmt::Y3: return {8, 15, 4, false};
        case Fmt::X2: case Fmt::Y2: return {4, 43, 1, false};
        case Fmt::X1: return {8, 43, 1, false};
        case Fmt::K3: return {4, 4, 4, false};
        case Fmt::R2: case Fmt::R3: case Fmt::R4: return {8, 127, 1, false, 2};
#ifdef MK_VNNI
        case Fmt::N4: return {8, 128, 1, false};
        case Fmt::S4: return {4, 128, 1, false};
        default: return {8, 128, 1, false};
#else
        case Fmt::N4: case Fmt::S4: {
            int low = 0, high = 0; for (int v : kLut[m.lut]) { low = v < low ? v : low; high = v > high ? v : high; }
            const bool even = std::all_of(kLut[m.lut], kLut[m.lut] + 16, [](int v) { return v % 2 == 0; }); const int by = even ? 2 : 1, most = (high - low) / by;
            return {m.fmt == Fmt::S4 ? 4 : 8, most <= 129 ? -low / by : -1, most <= 32 ? 4 : most <= 64 ? 2 : 1, false, by};
        }
        default: return {8, -1, 1, false};
#endif
    }
}
// Straight from the codebook: writing another layout first would cost more than the products of a few inputs.
template <Fmt F> FLATTEN NOINLINE static void unpack3(const GroupLayout& L, const uint8_t* g, size_t s, int shift, Panel& P) {
    constexpr bool large = F == Fmt::Y3; const uint32_t* T = kMagnitudes.t + (large ? 256 : 0); const I add = _mm256_set1_epi8(char(shift));
#ifndef MK_VNNI
    alignas(32) uint16_t wide[1024]; if (large) numbers(g, L, s, wide);
#endif
    for (int c = 0; c < 16; c++) {
        const I sign = signs_of<F>(g, L, s * 16 + c); const uint8_t* e = g + (s * 16 + c) * 64;
        for (int o = 0; o < 2; o++) {
            const I signs = row_signs(sign, o);
#ifdef MK_VNNI
            const I v = ld(e + o * 32), nine = nines(large ? ninth3(g, L, s * 16 + c) : 0, o); auto entry = [&](auto p) { return gathered<F, p>(T, v, nine); };
#else
            auto entry = [&](int p) { return large ? entries(T, wide + c * 64 + o * 32 + p) : entries(T, e + o * 32 + p); };
#endif
            times<4>([&](auto p) { P.w[c * 4 + p][o] = _mm256_add_epi8(_mm256_sign_epi8(entry(p), _mm256_slli_epi16(signs, 3 - p)), add); });
        }
    }
    for (int b = 0; b < 8; b++) scales3<F>(g, L, s * 8 + b, P.scale[b]);
}
static constexpr Entries2<512, 43> kEntries2(kGridIQ2XS);
// X2. See qmat.cpp for where its bits are.
FLATTEN NOINLINE static void unpack2(const GroupLayout& L, const uint8_t* g, size_t s, Panel& P) {
    alignas(32) uint16_t number[16][2][16]; const I low = _mm256_set1_epi16(255), ninth = _mm256_set1_epi16(256), nib = _mm256_set1_epi8(15);  // the entries' numbers: all before the first is used, as in numbers()
    for (int i = 0; i < 16; i++) {
        const uint8_t* at = g + (s * 16 + i) / 2 * 128 + i % 2 * 32; const I e = ld(at), h = ld(at + 64);
        _mm256_store_si256((I*)number[i][0], _mm256_or_si256(_mm256_and_si256(e, low), _mm256_and_si256(_mm256_srli_epi16(h, 3), ninth)));
        _mm256_store_si256((I*)number[i][1], _mm256_or_si256(_mm256_srli_epi16(e, 8), _mm256_and_si256(_mm256_srli_epi16(h, 7), ninth)));
    }
    // Three signs and the parity of four: all four signs. Then those of a run of four inputs in each of its bytes, of which each keeps its own.
    const I four_signs = _mm256_broadcastsi128_si256(_mm_setr_epi8(0, 9, 10, 3, 12, 5, 6, 15, 8, 1, 2, 11, 4, 13, 14, 7)), upper = _mm256_slli_epi16(four_signs, 4), run = _mm256_broadcastsi128_si256(_mm_setr_epi32(0, 0x04040404, 0x08080808, 0x0C0C0C0C));
    const I own[2] = {_mm256_set1_epi32(0x08040201), _mm256_set1_epi32(int(0x80402010))}, flip = _mm256_set1_epi8(87);  // ~(43 + x) + 87 = 43 - x
    for (int i = 0; i < 16; i++) {
        const I h = ld(g + (s * 16 + i) / 2 * 128 + i % 2 * 32 + 64), all = _mm256_or_si256(_mm256_and_si256(h, _mm256_set1_epi16(0x77FF)), _mm256_and_si256(_mm256_slli_epi16(h, 8), _mm256_set1_epi16(int16_t(0x8800))));
        const I signs = _mm256_or_si256(_mm256_shuffle_epi8(four_signs, _mm256_and_si256(all, nib)), _mm256_shuffle_epi8(upper, _mm256_and_si256(_mm256_srli_epi16(all, 4), nib)));
        for (int w = 0; w < 4; w++) {  // eight inputs each
            const uint16_t* n = number[i][w & 1] + (w >> 1) * 4; auto at = [&](int k) { return _mm256_castpd_si256(_mm256_broadcast_sd((const double*)(kEntries2.t + n[k]))); };
            const I a = _mm256_blend_epi32(_mm256_blend_epi32(at(0), at(2), 0x0C), _mm256_blend_epi32(at(8), at(10), 0xC0), 0xF0), b = _mm256_blend_epi32(_mm256_blend_epi32(at(1), at(3), 0x0C), _mm256_blend_epi32(at(9), at(11), 0xC0), 0xF0);
            const I v[2] = {_mm256_blend_epi32(a, _mm256_slli_epi64(b, 32), 0xAA), _mm256_blend_epi32(_mm256_srli_epi64(a, 32), b, 0xAA)}, mask = own[w >> 1];
            for (int k = 0; k < 2; k++) {
                const I neg = _mm256_cmpeq_epi8(_mm256_and_si256(_mm256_shuffle_epi8(signs, _mm256_add_epi8(run, _mm256_set1_epi8(char((w & 1) * 2 + k)))), mask), mask);
                P.w[i / 2 * 8 + w * 2 + k][i % 2] = _mm256_add_epi8(_mm256_xor_si256(v[k], neg), _mm256_and_si256(neg, flip));
            }
        }
    }
    for (int b = 0; b < 16; b++) scales3<Fmt::D3>(g, L, s * 16 + b, P.scale[b]);  // laid out alike
}
FLATTEN NOINLINE static void unpack1(const uint8_t* g, size_t s, Panel& P) {
    const Signs1 S; const I shift = _mm256_set1_epi8(43);
    for (int b = 0; b < 8; b++) for (int o = 0; o < 2; o++) {
        const uint8_t* at = g + (s * 8 + b) * 128 + o * 32; const I h = ld(at + 64); P.scale[b][o] = scale1(h);
        times<4>([&](auto w) { I mag[2], sign[2]; weights1<w>(at, h, S, mag, sign); for (int k = 0; k < 2; k++) P.w[b * 8 + w * 2 + k][o] = _mm256_add_epi8(_mm256_sign_epi8(mag[k], sign[k]), shift); });
    }
}
FLATTEN NOINLINE static void unpackY(const GroupLayout& L, const uint8_t* g, size_t s, Panel& P) {
    alignas(32) uint16_t number[8][2][32]; numbers2(g, L, s, number); const I shift = _mm256_set1_epi8(43);
    for (int b = 0; b < 8; b++) for (int o = 0; o < 2; o++) {
        const I h = ld(g + (s * 8 + b) * 128 + 64 + o * 32);
        times<4>([&](auto w) { I mag[2], sign[2]; weights2<w>(number[b][o], h, mag, sign); for (int k = 0; k < 2; k++) P.w[b * 8 + w * 2 + k][o] = _mm256_add_epi8(_mm256_sign_epi8(mag[k], sign[k]), shift); });
    }
    for (int b = 0; b < 16; b++) scales3<Fmt::D3>(g, L, s * 16 + b, P.scale[b]);
}
template <Fmt F> FLATTEN NOINLINE static void unpack_ring(const RingTable& t, const GroupLayout& L, const uint8_t* g, size_t s, Panel& P) {
    const RingBook book(t, F); constexpr size_t per = F == Fmt::R2 ? 128 : F == Fmt::R3 ? 192 : 256;
    for (size_t b = 0; b < 8; b++) {
        for (int o = 0; o < 2; o++) {
            const uint8_t* r = g + (s * 8 + b) * per; const RingPart<F, true> x(r, o, 0), y(r, o, 1);
            times<8>([&](auto c) { const I w = (c % 2 ? y : x).template weights<c / 2>(book); P.w[b * 8 + c][o] = kDoubled ? _mm256_add_epi8(w, w) : w; });
        }
        book.scales(g, L, s * 8 + b, P.scale[b]);
    }
}
FLATTEN static void unpack(const QMat& m, const GroupLayout& L, const uint8_t* g, int s, const Shape& S, Panel& P) {
    if (m.fmt == Fmt::X3) return unpack3<Fmt::X3>(L, g, size_t(s), S.shift, P);
    if (m.fmt == Fmt::D3) return unpack3<Fmt::D3>(L, g, size_t(s), S.shift, P);
    if (m.fmt == Fmt::Y3) return unpack3<Fmt::Y3>(L, g, size_t(s), S.shift, P);
    if (m.fmt == Fmt::X2) return unpack2(L, g, size_t(s), P);
    if (m.fmt == Fmt::Y2) return unpackY(L, g, size_t(s), P);
    if (m.fmt == Fmt::X1) return unpack1(g, size_t(s), P);
    if (m.fmt == Fmt::R2) return unpack_ring<Fmt::R2>(*m.ring, L, g, size_t(s), P);
    if (m.fmt == Fmt::R3) return unpack_ring<Fmt::R3>(*m.ring, L, g, size_t(s), P);
    if (m.fmt == Fmt::R4) return unpack_ring<Fmt::R4>(*m.ring, L, g, size_t(s), P);
    const int shift = std::max(S.shift, 0); const I nib = _mm256_set1_epi8(15); const int runs = m.fmt == Fmt::K5 || m.fmt == Fmt::K4 || m.fmt == Fmt::N4 || m.fmt == Fmt::B8 || m.fmt == Fmt::Q4 || m.fmt == Fmt::M4 ? 8 : 16; const size_t first = size_t(s) * runs;
    for (int o = 0; o < 2; o++) {
        switch (m.fmt) {
            case Fmt::N4: case Fmt::S4: case Fmt::M4: {
                alignas(16) uint8_t t[16]; for (int i = 0; i < 16; i++) t[i] = uint8_t(kLut[m.lut][i] / S.by + shift);
                const I T = _mm256_broadcastsi128_si256(_mm_load_si128((const __m128i*)t));
                for (int c = 0; c < 32; c++) { const I v = ld(g + (size_t(s) * 32 + c) * 64 + o * 32); P.w[2 * c][o] = _mm256_shuffle_epi8(T, _mm256_and_si256(v, nib)); P.w[2 * c + 1][o] = _mm256_shuffle_epi8(T, _mm256_and_si256(_mm256_srli_epi16(v, 4), nib)); }
                break;
            }
            case Fmt::Q4: case Fmt::K4: for (int c = 0; c < 32; c++) { const I v = ld(g + (size_t(s) * 32 + c) * 64 + o * 32); P.w[2 * c][o] = _mm256_and_si256(v, nib); P.w[2 * c + 1][o] = _mm256_and_si256(_mm256_srli_epi16(v, 4), nib); } break;
            case Fmt::K5: {
                const I b4 = _mm256_set1_epi8(16);
                for (int b = 0; b < 8; b++) {
                    const uint8_t* v = g + (first + b) * 256 + o * 32; const I h = ld(g + L.extra + (first + b) * 64 + o * 32), v0 = ld(v), v1 = ld(v + 64), v2 = ld(v + 128), v3 = ld(v + 192);
                    auto put = [&](int k, I low, I high) { P.w[b * 8 + k][o] = _mm256_or_si256(_mm256_and_si256(low, nib), _mm256_and_si256(high, b4)); };
                    put(0, v0, _mm256_slli_epi16(h, 4)); put(1, _mm256_srli_epi16(v0, 4), _mm256_slli_epi16(h, 3)); put(2, v1, _mm256_slli_epi16(h, 2)); put(3, _mm256_srli_epi16(v1, 4), _mm256_slli_epi16(h, 1));
                    put(4, v2, h); put(5, _mm256_srli_epi16(v2, 4), _mm256_srli_epi16(h, 1)); put(6, v3, _mm256_srli_epi16(h, 2)); put(7, _mm256_srli_epi16(v3, 4), _mm256_srli_epi16(h, 3));
                }
                break;
            }
            case Fmt::K6: {
                const I h2 = _mm256_set1_epi8(0x30);
                for (int b = 0; b < 16; b++) {
                    const I v0 = ld(g + (first + b) * 128 + o * 32), v1 = ld(g + (first + b) * 128 + 64 + o * 32), h = ld(g + L.extra + (first + b) * 64 + o * 32);
                    auto put = [&](int k, I low, I high) { P.w[b * 4 + k][o] = _mm256_or_si256(_mm256_and_si256(low, nib), _mm256_and_si256(high, h2)); };
                    put(0, v0, _mm256_slli_epi16(h, 4)); put(1, _mm256_srli_epi16(v0, 4), _mm256_slli_epi16(h, 2)); put(2, v1, h); put(3, _mm256_srli_epi16(v1, 4), _mm256_srli_epi16(h, 2));
                }
                break;
            }
            case Fmt::K3: {
                const I two = _mm256_set1_epi8(3), top = _mm256_set1_epi8(4);
                for (int b = 0; b < 16; b++) {
                    const I v = ld(g + (first + b) * 64 + o * 32), h = ld(g + L.extra + (first + b) / 2 * 64 + o * 32), x = b & 1 ? _mm256_srli_epi16(h, 4) : h;
                    auto put = [&](int k, I low, I high) { P.w[b * 4 + k][o] = _mm256_or_si256(_mm256_and_si256(low, two), _mm256_and_si256(high, top)); };
                    put(0, v, _mm256_slli_epi16(x, 2)); put(1, _mm256_srli_epi16(v, 2), _mm256_slli_epi16(x, 1)); put(2, _mm256_srli_epi16(v, 4), x); put(3, _mm256_srli_epi16(v, 6), _mm256_srli_epi16(x, 1));
                }
                break;
            }
            case Fmt::K2: {
                const I two = _mm256_set1_epi8(3);
                for (int b = 0; b < 16; b++) {
                    const I h = ld(g + (first + b) * 64 + o * 32); P.w[b * 4][o] = _mm256_and_si256(h, two); P.w[b * 4 + 1][o] = _mm256_and_si256(_mm256_srli_epi16(h, 2), two);
                    P.w[b * 4 + 2][o] = _mm256_and_si256(_mm256_srli_epi16(h, 4), two); P.w[b * 4 + 3][o] = _mm256_and_si256(_mm256_srli_epi16(h, 6), two);
                }
                break;
            }
            default: { const I add = _mm256_set1_epi8(char(shift)); for (int c = 0; c < 64; c++) P.w[c][o] = _mm256_add_epi8(ld(g + (size_t(s) * 64 + c) * 64 + o * 32), add); }
        }
        for (int b = 0; b < runs; b++) {
            const uint8_t* sc = g + L.scales + (first + b) * kRows + o * 8;
            if (m.fmt == Fmt::K5 || m.fmt == Fmt::K4) { P.scale[b][o] = u8f(sc); P.least[b][o] = u8f(g + L.mins + (first + b) * kRows + o * 8); }
            else if (m.fmt == Fmt::B8 || m.fmt == Fmt::Q4) P.scale[b][o] = half8(g + L.scales + (first + b) * 32 + o * 16);
            else if (m.fmt == Fmt::K2) { const I both = _mm256_cvtepu8_epi32(_mm_loadl_epi64((const __m128i*)sc)); P.scale[b][o] = _mm256_cvtepi32_ps(_mm256_and_si256(both, _mm256_set1_epi32(15))); P.least[b][o] = _mm256_cvtepi32_ps(_mm256_srli_epi32(both, 4)); }
            else P.scale[b][o] = m.fmt == Fmt::M4 ? powers(sc) : i8f(sc);
        }
    }
}
#define HALF for (int o = 0; o < 2; o++)
// SUMS = 0: signed weights.
template <int M, int R, bool LEAST, int SUMS> FLATTEN static void apply(const Panel& P, const Tile& t, int s, Ahead& f, __m256 (*sa)[2], __m256 (*sm)[2]) {
    const int8_t* q[M]; EACH q[i] = t.q[i] + size_t(s) * kSuper;
    const Run* r = &t.run[size_t(s) * (64 / R)]; const I (*w)[2] = P.w;
    for (int b = 0; b < 64 / R; b++, r++, w += R) {
        f.step();
        I n[M][2], half[M][2]; EACH HALF n[i][o] = _mm256_setzero_si256();
        times<R>([&](auto c) {
            const I x = w[c][0], y = w[c][1];
            if constexpr (SUMS == 0) {
                const I mx = _mm256_abs_epi8(x), my = _mm256_abs_epi8(y);
                EACH { const I x4 = four(q[i] + 4 * c); n[i][0] = dp(n[i][0], mx, _mm256_sign_epi8(x4, x)); n[i][1] = dp(n[i][1], my, _mm256_sign_epi8(x4, y)); }
            } else EACH { const I x4 = four(q[i] + 4 * c); add<SUMS>(n[i][0], half[i][0], c, x, x4); add<SUMS>(n[i][1], half[i][1], c, y, x4); }
        });
        EACH HALF {
            sa[i][o] = _mm256_fmadd_ps(_mm256_cvtepi32_ps(_mm256_add_epi32(n[i][o], _mm256_set1_epi32(r->start[i]))), _mm256_mul_ps(P.scale[b][o], _mm256_set1_ps(r->scale[i])), sa[i][o]);
            if (LEAST) sm[i][o] = _mm256_fmadd_ps(P.least[b][o], _mm256_set1_ps(r->least[i]), sm[i][o]);
        }
        EACH q[i] += 4 * R;
    }
}
template <int M> FLATTEN static void apply_ring(const Panel& P, const Tile& t, int s, Ahead& f, __m256 (*sum)[2]) {
    const int8_t* q[M]; EACH q[i] = t.q[i] + size_t(s) * kSuper;
    const Run* r = &t.run[size_t(s) * 8]; const I (*w)[2] = P.w;
    for (int b = 0; b < 8; b++, r++, w += 8) {
        f.step();
        I n[M][2]; EACH HALF n[i][o] = all(r->start + i);
        times<8>([&](auto c) { const I x = w[c][0], y = w[c][1]; EACH { const I v = four(q[i] + 4 * c); n[i][0] = twice(n[i][0], x, v); n[i][1] = twice(n[i][1], y, v); } });
        EACH HALF sum[i][o] = _mm256_fmadd_ps(_mm256_cvtepi32_ps(n[i][o]), _mm256_mul_ps(P.scale[b][o], all(r->scale + i)), sum[i][o]);
        EACH q[i] += 32;
    }
}
template <int M = kWidth> static void apply_rings(const Panel& P, const Tile* t, int n, int s, Ahead f, __m256 (*sum)[2]) {
    for (; n >= M; n -= M, t++, sum += M) apply_ring<M>(P, *t, s, f, sum);
    if constexpr (M > 1) if (n) apply_rings<M - 1>(P, t, n, s, f, sum);
}
template <int R, bool LEAST, int SUMS, int M = kTile> static void apply_all(const Panel& P, const Tile* t, int n, int s, Ahead f, __m256 (*sa)[2], __m256 (*sm)[2]) {
    for (; n >= M; n -= M, t++, sa += M, sm += M) apply<M, R, LEAST, SUMS>(P, *t, s, f, sa, sm);
    if constexpr (M > 1) if (n) apply_all<R, LEAST, SUMS, M - 1>(P, t, n, s, f, sa, sm);
}
template <int R> static void apply_any(const Shape& S, const Panel& P, const Tile* t, int n, int s, const Ahead& f, __m256 (*sa)[2], __m256 (*sm)[2]) {
#ifdef MK_VNNI
    S.least ? apply_all<R, true, 1>(P, t, n, s, f, sa, sm) : apply_all<R, false, 1>(P, t, n, s, f, sa, sm);
#else
    if (S.least) apply_all<R, true, 4>(P, t, n, s, f, sa, sm);
    else if (S.shift < 0) apply_all<R, false, 0>(P, t, n, s, f, sa, sm);
    else if (S.sums == 4) apply_all<R, false, 4>(P, t, n, s, f, sa, sm);
    else S.sums == 2 ? apply_all<R, false, 2>(P, t, n, s, f, sa, sm) : apply_all<R, false, 1>(P, t, n, s, f, sa, sm);
#endif
}
static thread_local Tile tile[kMost / kTile];
static thread_local Lines lines;
static void prepare(const Shape& S, int nc, const QInput* in, int k, int each) {
    const int runs = nc / (4 * S.share); const bool wide = S.share == 8;
    for (int i = 0; i < k; i++) {
        const QInput& x = in[i]; Tile& t = tile[i / each]; const int j = i % each; t.q[j] = x.q; if ((int)t.run.size() < runs) t.run.resize(runs);
        for (int b = 0; b < runs; b++) {
            const int32_t sum = wide ? x.sum16[2 * b] + x.sum16[2 * b + 1] : x.sum16[b]; const float sc = x.scale[wide ? b : b / 2];
            Run& r = t.run[b]; r.start[j] = S.shift < 0 ? 0 : -S.shift * sum; r.scale[j] = sc; r.least[j] = sc * float(sum);
        }
    }
}
// One group of rows; o[i] is where the result of input i goes. `on`: the next group follows.
// Floating-point weights: turned into 32 bits once for all inputs, some columns of eight rows at a time. The sums are the same as
// in bf() and ff().
template <int M, bool BF16> FLATTEN static void apply_floats(const float* w, const QInput* in, int c0, int n, __m256 (*sum)[4]) {
    constexpr int U = BF16 ? 4 : 1; __m256 acc[M][U]; const float* x[M]; EACH { x[i] = in[i].x + c0; for (int u = 0; u < U; u++) acc[i][u] = sum[i][u]; }
    for (int c = 0; c < n; c += U) for (int u = 0; u < U; u++) { const __m256 v = _mm256_load_ps(w + size_t(c + u) * 8); EACH acc[i][u] = _mm256_fmadd_ps(v, _mm256_broadcast_ss(x[i] + c + u), acc[i][u]); }
    EACH { for (int u = 0; u < U; u++) sum[i][u] = acc[i][u]; }
}
template <bool BF16> static void several_floats(const QMat& m, const GroupLayout& L, const QInput* in, int n, float* out, size_t stride, int g0, int g1) {
    constexpr int kCols = 128, kStep = BF16 ? 3 : 6; alignas(64) float w[kCols * 8]; constexpr size_t per = BF16 ? 2 : 4;
    for (int from = 0; from < n; from += kMost) for (int gi = g0; gi < g1; gi++) for (int o = 0; o < 16; o += 8) {
        const int k = std::min(kMost, n - from); const uint8_t* g = m.data + L.stride * gi + o * per; __m256 sum[kMost][4]; for (int i = 0; i < k; i++) for (auto& a : sum[i]) a = _mm256_setzero_ps();
        for (int c0 = 0; c0 < m.nc; c0 += kCols) {
            const int cols = std::min(kCols, m.nc - c0);
            for (int c = 0; c < cols; c++) {
                const uint8_t* p = g + size_t(c0 + c) * 16 * per; if (!o) _mm_prefetch((const char*)p + 4096, _MM_HINT_T0);
                _mm256_store_ps(w + c * 8, BF16 ? _mm256_castsi256_ps(_mm256_slli_epi32(_mm256_cvtepu16_epi32(_mm_loadu_si128((const __m128i*)p)), 16)) : _mm256_loadu_ps((const float*)p));
            }
            int i = 0; for (; i + kStep <= k; i += kStep) apply_floats<kStep, BF16>(w, in + from + i, c0, cols, sum + i);
            for (; i < k; i++) apply_floats<1, BF16>(w, in + from + i, c0, cols, sum + i);
        }
        for (int i = 0; i < k; i++) _mm256_storeu_ps(out + (from + i) * stride + size_t(gi - g0) * kRows + o, BF16 ? _mm256_add_ps(_mm256_add_ps(sum[i][0], sum[i][1]), _mm256_add_ps(sum[i][2], sum[i][3])) : sum[i][0]);
    }
}
static void several(const QMat& m, const GroupLayout& L, const Shape& S, const uint8_t* g, int k, float* out, size_t stride) {
    __m256 acc[kMost][2], sa[kMost][2], sm[kMost][2]; Panel P; const bool plain = m.fmt == Fmt::B8 || m.fmt == Fmt::Q4 || m.fmt == Fmt::M4, rings = ring_layout(m.fmt); const int each = rings ? kWidth : kTile, steps = (k + each - 1) / each * (64 / S.share);
    const float unit = m.fmt == Fmt::N4 || m.fmt == Fmt::S4 || two_bit_book(m.fmt) || book_layout(m.fmt) ? kLutUnit[m.lut] * float(S.by) : 1.0f;
    for (int i = 0; i < k; i++) HALF acc[i][o] = _mm256_setzero_ps();
    for (int s = 0; s < m.nc / kSuper; s++) {
        const Ahead f(lines, g, s, steps);
        unpack(m, L, g, s, S, P);
        if (rings) { apply_rings(P, tile, k, s, f, acc); continue; }
        if (plain) { apply_any<8>(S, P, tile, k, s, f, acc, sm); continue; }
        for (int i = 0; i < k; i++) HALF sa[i][o] = sm[i][o] = _mm256_setzero_ps();
        S.share == 8 ? apply_any<8>(S, P, tile, k, s, f, sa, sm) : apply_any<4>(S, P, tile, k, s, f, sa, sm);
        HALF {
            const __m256 d = _mm256_mul_ps(half8(g + L.d + size_t(s) * 32 + o * 16), _mm256_set1_ps(unit));
            for (int i = 0; i < k; i++) acc[i][o] = _mm256_fmadd_ps(sa[i][o], d, acc[i][o]);
            if (S.least) { const __m256 dm = half8(g + L.dmin + size_t(s) * 32 + o * 16); for (int i = 0; i < k; i++) acc[i][o] = _mm256_fnmadd_ps(sm[i][o], dm, acc[i][o]); }
        }
    }
    if (rings) for (int i = 0; i < k; i++) HALF acc[i][o] = _mm256_mul_ps(acc[i][o], sizes(g, L, o));
    for (int i = 0; i < k; i++) HALF _mm256_storeu_ps(out + i * stride + o * 8, acc[i][o]);
}
#undef HALF
// X3, D3 and Y3 to N4.
template <Fmt F> FLATTEN static void expand3(const uint8_t* src, int nc, uint8_t* dst) {
    static const struct Book { uint32_t t[768]; Book() { for (int i = 0; i < 768; i++) { t[i] = 0; for (int k = 0; k < 4; k++) t[i] |= uint32_t(((i < 256 ? kGridIQ3XXS[i] : kGridIQ3S[i - 256]) >> (3 * k)) & 7) << (8 * k); } } } book;
    constexpr bool large = F == Fmt::Y3; const uint32_t* T = book.t + (large ? 256 : 0); const auto A = group_layout(F, nc), B = group_layout(Fmt::N4, nc); const I eight = _mm256_set1_epi8(8);
    for (int s = 0; s < nc / kSuper; s++) {
        alignas(32) uint16_t wide[1024]; if (large) numbers(src, A, size_t(s), wide);
        for (int k = 0; k < 16; k++) {
            const size_t c = size_t(s) * 16 + k; const uint8_t* e = src + c * 64; const I sign = signs_of<F>(src, A, c); _mm_prefetch((const char*)e + 1024, _MM_HINT_T0);
            for (int o = 0; o < 2; o++) {
                const I signs = row_signs(sign, o);
                auto code = [&](int p) { return _mm256_or_si256(large ? entries(T, wide + k * 64 + o * 32 + p) : entries(T, e + o * 32 + p), _mm256_andnot_si256(_mm256_srli_epi16(signs, p + 1), eight)); };  // bit 3: positive
                _mm256_storeu_si256((I*)(dst + c * 128 + o * 32), _mm256_or_si256(code(0), _mm256_slli_epi16(code(1), 4)));
                _mm256_storeu_si256((I*)(dst + c * 128 + 64 + o * 32), _mm256_or_si256(code(2), _mm256_slli_epi16(code(3), 4)));
            }
        }
    }
    if (F == Fmt::X3) std::memcpy(dst + B.scales, src + A.scales, size_t(nc / kSuper) * 128);
    else for (int b = 0; b < nc / 32; b++) {
        const __m128i both = _mm_loadu_si128((const __m128i*)(src + A.scales + size_t(b >> 1) * kRows)), v = _mm_and_si128(b & 1 ? _mm_srli_epi16(both, 4) : both, _mm_set1_epi8(15));
        _mm_storeu_si128((__m128i*)(dst + B.scales + size_t(b) * kRows), _mm_or_si128(_mm_add_epi8(v, v), _mm_set1_epi8(1)));
    }
    std::memcpy(dst + B.d, src + A.d, size_t(nc / kSuper) * 32);
}
static void expand(Fmt f, const uint8_t* src, int nc, uint8_t* dst) {
    f == Fmt::X3 ? expand3<Fmt::X3>(src, nc, dst) : f == Fmt::D3 ? expand3<Fmt::D3>(src, nc, dst) : f == Fmt::Y3 ? expand3<Fmt::Y3>(src, nc, dst) : expand_group(f, src, nc, dst);
}
static void matmul(const QMat& m, const QInput* in, int n, float* out, size_t stride, int g0, int g1) {
    const auto L = group_layout(m.fmt, m.nc);
    if (n >= 3 && m.fmt == Fmt::BF) return several_floats<true>(m, L, in, n, out, stride, g0, g1);
    if (n >= 3 && m.fmt == Fmt::FF) return several_floats<false>(m, L, in, n, out, stride, g0, g1);
    // Fewer inputs do not make up for the unpacking.
    if (n >= (m.fmt == Fmt::X2 || m.fmt == Fmt::K3 ? 1 : book_layout(m.fmt) ? 4 : 5) && !only_read(m.fmt)) {
        const Shape S = shape(m); lines.set(L, m.nc / kSuper);
        for (int from = 0; from < n; from += kMost) {
            const int k = std::min(kMost, n - from); prepare(S, m.nc, in + from, k, ring_layout(m.fmt) ? kWidth : kTile);
            for (int gi = g0; gi < g1; gi++) several(m, L, S, m.data + L.stride * gi, k, out + from * stride + size_t(gi - g0) * kRows, stride);
        }
        return;
    }
    if (m.fmt == Fmt::K5 || m.fmt == Fmt::K4 || m.fmt == Fmt::K6 || ring_layout(m.fmt) || (m.fmt == Fmt::B8 && shape(m).shift > 0)) prepare(shape(m), m.nc, in, n, 4);  // at most four, see above
    for (int gi = g0; gi < g1; gi++) {
        const uint8_t* g = m.data + L.stride * gi;
        for (int i = 0; i < n;) {
            const int k = std::min(n - i, 4); float* o[4];
            for (int j = 0; j < k; j++) o[j] = out + (i + j) * stride + size_t(gi - g0) * kRows;
            group_any<4>(k, m, L, g, in + i, tile[0], o); i += k;  // formats that use the tile come with four inputs at most
        }
    }
}
FLATTEN static void index_scan(const int8_t* q, const float* qs, int nq, int dim, const uint8_t* keys, const float* ks, int groups, float* out) {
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
