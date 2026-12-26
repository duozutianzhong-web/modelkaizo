// Minimal float vector wrapper; the instruction set is picked by the including translation unit.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>

#include "gguf.h"
#if defined(MK_AVX512) || defined(MK_AVX2)
#include <immintrin.h>
#endif

namespace mk { namespace MK_NS {

#if defined(MK_AVX512)
struct V {
    static constexpr int W = 16;
    __m512 v;
    static V load(const float* p) { return {_mm512_loadu_ps(p)}; }
    static V set(float a) { return {_mm512_set1_ps(a)}; }
    static V half(const uint16_t* p) { return {_mm512_cvtph_ps(_mm256_loadu_si256((const __m256i*)p))}; }
    void to_half(uint16_t* p) const { _mm256_storeu_si256((__m256i*)p, _mm512_cvtps_ph(v, 0)); }
    static V i8(const int8_t* p) { return {_mm512_cvtepi32_ps(_mm512_cvtepi8_epi32(_mm_loadu_si128((const __m128i*)p)))}; }
    void store(float* p) const { _mm512_storeu_ps(p, v); }
    float sum() const { return _mm512_reduce_add_ps(v); }
    float hmax() const { return _mm512_reduce_max_ps(v); }
};
inline V operator+(V a, V b) { return {_mm512_add_ps(a.v, b.v)}; }
inline V operator-(V a, V b) { return {_mm512_sub_ps(a.v, b.v)}; }
inline V operator*(V a, V b) { return {_mm512_mul_ps(a.v, b.v)}; }
inline V operator/(V a, V b) { return {_mm512_div_ps(a.v, b.v)}; }
inline V fma(V a, V b, V c) { return {_mm512_fmadd_ps(a.v, b.v, c.v)}; }
inline V fnma(V a, V b, V c) { return {_mm512_fnmadd_ps(a.v, b.v, c.v)}; }
inline V vmin(V a, V b) { return {_mm512_min_ps(a.v, b.v)}; }
inline V vmax(V a, V b) { return {_mm512_max_ps(a.v, b.v)}; }
inline V rnd(V a) { return {_mm512_roundscale_ps(a.v, 8)}; }
inline V pow2(V p, V n) { return {_mm512_scalef_ps(p.v, n.v)}; }
inline V sums(const V (&x)[16]) {  // x[i].sum() in place i, added up in the same order
    __m512 a[8], b[4], c[2];
    for (int i = 0; i < 8; i++) { const __m512 p = x[i / 4 * 8 + i % 4].v, q = x[i / 4 * 8 + i % 4 + 4].v; a[i] = _mm512_add_ps(_mm512_shuffle_f32x4(p, q, 0x44), _mm512_shuffle_f32x4(p, q, 0xEE)); }
    for (int i = 0; i < 4; i++) b[i] = _mm512_add_ps(_mm512_shuffle_f32x4(a[i], a[i + 4], 0x88), _mm512_shuffle_f32x4(a[i], a[i + 4], 0xDD));
    for (int i = 0; i < 2; i++) { const __m512d p = _mm512_castps_pd(b[2 * i]), q = _mm512_castps_pd(b[2 * i + 1]); c[i] = _mm512_add_ps(_mm512_castpd_ps(_mm512_unpacklo_pd(p, q)), _mm512_castpd_ps(_mm512_unpackhi_pd(p, q))); }
    return {_mm512_add_ps(_mm512_shuffle_ps(c[0], c[1], 0x88), _mm512_shuffle_ps(c[0], c[1], 0xDD))};
}
#elif defined(MK_AVX2)
struct V {
    static constexpr int W = 8;
    __m256 v;
    static V load(const float* p) { return {_mm256_loadu_ps(p)}; }
    static V set(float a) { return {_mm256_set1_ps(a)}; }
    static V half(const uint16_t* p) { return {_mm256_cvtph_ps(_mm_loadu_si128((const __m128i*)p))}; }
    void to_half(uint16_t* p) const { _mm_storeu_si128((__m128i*)p, _mm256_cvtps_ph(v, 0)); }
    static V i8(const int8_t* p) { return {_mm256_cvtepi32_ps(_mm256_cvtepi8_epi32(_mm_loadl_epi64((const __m128i*)p)))}; }
    void store(float* p) const { _mm256_storeu_ps(p, v); }
    float sum() const {
        __m128 a = _mm_add_ps(_mm256_castps256_ps128(v), _mm256_extractf128_ps(v, 1));
        a = _mm_add_ps(a, _mm_movehl_ps(a, a)); return _mm_cvtss_f32(_mm_add_ss(a, _mm_movehdup_ps(a)));
    }
    float hmax() const {
        __m128 a = _mm_max_ps(_mm256_castps256_ps128(v), _mm256_extractf128_ps(v, 1));
        a = _mm_max_ps(a, _mm_movehl_ps(a, a)); return _mm_cvtss_f32(_mm_max_ss(a, _mm_movehdup_ps(a)));
    }
};
inline V operator+(V a, V b) { return {_mm256_add_ps(a.v, b.v)}; }
inline V operator-(V a, V b) { return {_mm256_sub_ps(a.v, b.v)}; }
inline V operator*(V a, V b) { return {_mm256_mul_ps(a.v, b.v)}; }
inline V operator/(V a, V b) { return {_mm256_div_ps(a.v, b.v)}; }
inline V fma(V a, V b, V c) { return {_mm256_fmadd_ps(a.v, b.v, c.v)}; }
inline V fnma(V a, V b, V c) { return {_mm256_fnmadd_ps(a.v, b.v, c.v)}; }
inline V vmin(V a, V b) { return {_mm256_min_ps(a.v, b.v)}; }
inline V vmax(V a, V b) { return {_mm256_max_ps(a.v, b.v)}; }
inline V rnd(V a) { return {_mm256_round_ps(a.v, _MM_FROUND_TO_NEAREST_INT | _MM_FROUND_NO_EXC)}; }
inline V pow2(V p, V n) {
    __m256i e = _mm256_slli_epi32(_mm256_add_epi32(_mm256_cvtps_epi32(n.v), _mm256_set1_epi32(127)), 23);
    return {_mm256_mul_ps(p.v, _mm256_castsi256_ps(e))};
}
inline V sums(const V (&x)[8]) {  // x[i].sum() in place i, added up in the same order
    __m256 a[4], b[2];
    for (int i = 0; i < 4; i++) a[i] = _mm256_add_ps(_mm256_permute2f128_ps(x[i].v, x[i + 4].v, 0x20), _mm256_permute2f128_ps(x[i].v, x[i + 4].v, 0x31));
    for (int i = 0; i < 2; i++) { const __m256d p = _mm256_castps_pd(a[2 * i]), q = _mm256_castps_pd(a[2 * i + 1]); b[i] = _mm256_add_ps(_mm256_castpd_ps(_mm256_unpacklo_pd(p, q)), _mm256_castpd_ps(_mm256_unpackhi_pd(p, q))); }
    return {_mm256_add_ps(_mm256_shuffle_ps(b[0], b[1], 0x88), _mm256_shuffle_ps(b[0], b[1], 0xDD))};
}
#else
struct V {
    static constexpr int W = 8;
    float v[W];
    static V load(const float* p) { V r; std::memcpy(r.v, p, sizeof r.v); return r; }
    static V set(float a) { V r; for (float& x : r.v) x = a; return r; }
    static V half(const uint16_t* p) { V r; for (int i = 0; i < W; i++) r.v[i] = half_to_float(p[i]); return r; }
    void to_half(uint16_t* p) const { for (int i = 0; i < W; i++) p[i] = float_to_half(v[i]); }
    static V i8(const int8_t* p) { V r; for (int i = 0; i < W; i++) r.v[i] = p[i]; return r; }
    void store(float* p) const { std::memcpy(p, v, sizeof v); }
    float sum() const { float s = 0; for (float x : v) s += x; return s; }
    float hmax() const { float m = v[0]; for (float x : v) m = x > m ? x : m; return m; }
};
#define MK_OP(name, expr) inline V name(V a, V b) { V r; for (int i = 0; i < V::W; i++) r.v[i] = expr; return r; }
MK_OP(operator+, a.v[i] + b.v[i]) MK_OP(operator-, a.v[i] - b.v[i]) MK_OP(operator*, a.v[i] * b.v[i]) MK_OP(operator/, a.v[i] / b.v[i])
MK_OP(vmin, a.v[i] < b.v[i] ? a.v[i] : b.v[i]) MK_OP(vmax, a.v[i] > b.v[i] ? a.v[i] : b.v[i])
MK_OP(pow2, std::ldexp(a.v[i], (int)b.v[i]))
#undef MK_OP
inline V fma(V a, V b, V c) { V r; for (int i = 0; i < V::W; i++) r.v[i] = a.v[i] * b.v[i] + c.v[i]; return r; }
inline V fnma(V a, V b, V c) { V r; for (int i = 0; i < V::W; i++) r.v[i] = c.v[i] - a.v[i] * b.v[i]; return r; }
inline V rnd(V a) { V r; for (int i = 0; i < V::W; i++) r.v[i] = std::nearbyint(a.v[i]); return r; }
inline V sums(const V (&x)[8]) { V r; for (int i = 0; i < V::W; i++) r.v[i] = x[i].sum(); return r; }
#endif

inline V vexp(V x) {
    x = vmin(vmax(x, V::set(-87.0f)), V::set(88.0f));
    V n = rnd(x * V::set(1.44269504088896341f));
    V r = fma(n, V::set(-0.693359375f), x);
    r = fma(n, V::set(2.12194440e-4f), r);
    V p = V::set(1.9875691500e-4f);
    p = fma(p, r, V::set(1.3981999507e-3f)); p = fma(p, r, V::set(8.3334519073e-3f)); p = fma(p, r, V::set(4.1665795894e-2f));
    p = fma(p, r, V::set(1.6666665459e-1f)); p = fma(p, r, V::set(5.0000001201e-1f));
    p = fma(p, r * r, r) + V::set(1.0f);
    return pow2(p, n);
}
inline V vsigmoid(V x) { return V::set(1.0f) / (V::set(1.0f) + vexp(V::set(0.0f) - x)); }

// Applies f(V, offset) over n elements; the tail goes through a padded buffer.
template <class F> inline void map1(const float* a, float* o, int n, F f) {
    int i = 0;
    for (; i + V::W <= n; i += V::W) f(V::load(a + i), i).store(o + i);
    if (i < n) { float t[V::W] = {}, u[V::W]; std::memcpy(t, a + i, (n - i) * 4); f(V::load(t), i).store(u); std::memcpy(o + i, u, (n - i) * 4); }
}

} }  // namespace mk::MK_NS
