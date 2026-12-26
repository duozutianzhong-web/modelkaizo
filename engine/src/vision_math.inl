// Included once for each instruction set. Sums run in 16 lanes everywhere, so that the vector width does not show in the results.
#include <algorithm>

#include "kernels.h"
#include "vec.h"
#include "vision_math.h"

namespace mk { namespace MK_NS {

constexpr int kLanes = 16 / V::W;
#ifdef MK_AVX512
constexpr int kPanel = 48, kTile = 8;
#else
constexpr int kPanel = 16, kTile = 6;
#endif
constexpr int kDeep = 256;  // rows of a panel that are used at a time, so that they stay in the nearest cache
constexpr int kNext = kPanel * kTile / 48;  // floats of the next rows that every step fetches: all of them, while 48 rows of the result are computed

struct Lanes {
    V v[kLanes];
    Lanes() { for (V& a : v) a = V::set(0); }
    float sum() const { float t[16], s = 0; for (int i = 0; i < kLanes; i++) v[i].store(t + i * V::W); for (float x : t) s += x; return s; }
};

// R rows of the result, N vectors wide. Every element is added up in the same order, whatever R and N are.
template <int R, int N> static void tile(const float* a, size_t lda, const float* b, const float* next, int depth, float* c, size_t ldc, bool more) {
    V s[R][N];
    for (int r = 0; r < R; r++) for (int j = 0; j < N; j++) s[r][j] = more ? V::load(c + r * ldc + j * V::W) : V::set(0);
    for (int k = 0; k < depth; k++, b += N * V::W) {
        MK_PREFETCH(next + k * kNext);  // no branch here: the compiler would keep the sums in memory
        V w[N]; for (int j = 0; j < N; j++) w[j] = V::load(b + j * V::W);
        for (int r = 0; r < R; r++) { const V x = V::set(a[r * lda + k]); for (int j = 0; j < N; j++) s[r][j] = fma(x, w[j], s[r][j]); }
    }
    for (int r = 0; r < R; r++) for (int j = 0; j < N; j++) s[r][j].store(c + r * ldc + j * V::W);
}
template <int N, int R = kTile> static void tiles(int rows, const float* a, size_t lda, const float* b, const float* next, int depth, float* c, size_t ldc, bool more) {
    for (; rows >= R; rows -= R, a += R * lda, c += R * ldc, next += depth * kNext) tile<R, N>(a, lda, b, next, depth, c, ldc, more);
    if constexpr (R > 1) if (rows) tiles<N, R - 1>(rows, a, lda, b, next, depth, c, ldc, more);
}
static void multiply(const float* a, size_t lda, int rows, const float* panels, int depth, int width, float* c, size_t ldc) {
    for (int p = 0; p < width; p += kPanel) {
        const int w = std::min(kPanel, width - p); const float* b = panels + size_t(p) * depth;
        for (int k = 0; k < depth; k += kDeep) {
            const int m = std::min(kDeep, depth - k); const float *x = a + k, *y = b + size_t(k) * w, *z = y + size_t(m) * w;
            if (w == 16) tiles<kLanes>(rows, x, lda, y, z, m, c + p, ldc, k > 0);
            else if constexpr (kPanel > 16) { if (w == 32) tiles<2 * kLanes>(rows, x, lda, y, z, m, c + p, ldc, k > 0); else tiles<3 * kLanes>(rows, x, lda, y, z, m, c + p, ldc, k > 0); }
        }
    }
}
static void softmax(float* x, int n) {
    float m = x[0]; { V a = V::load(x); for (int i = V::W; i < n; i += V::W) a = vmax(a, V::load(x + i)); m = a.hmax(); }
    const V top = V::set(m); Lanes s;
    for (int i = 0; i < n; i += 16) for (int j = 0; j < kLanes; j++) { float* p = x + i + j * V::W; const V e = vexp(V::load(p) - top); e.store(p); s.v[j] = s.v[j] + e; }
    const V r = V::set(1.0f / s.sum()); for (int i = 0; i < n; i += V::W) (V::load(x + i) * r).store(x + i);
}
static void gelu(float* x, int n) {  // (1 + tanh(t)) / 2 = sigmoid(2t)
    for (int i = 0; i < n; i += V::W) { const V a = V::load(x + i); (a * vsigmoid(a * V::set(1.59576912160573f) * fma(a * a, V::set(0.044715f), V::set(1.0f)))).store(x + i); }
}
static void norm(const float* x, const float* w, const float* b, int n, float eps, float* out) {
    Lanes s, q; for (int i = 0; i < n; i += 16) for (int j = 0; j < kLanes; j++) s.v[j] = s.v[j] + V::load(x + i + j * V::W);
    const V mean = V::set(s.sum() / float(n));
    for (int i = 0; i < n; i += 16) for (int j = 0; j < kLanes; j++) { const V d = V::load(x + i + j * V::W) - mean; q.v[j] = fma(d, d, q.v[j]); }
    const V r = V::set(1.0f / std::sqrt(q.sum() / float(n) + eps));
    for (int i = 0; i < n; i += V::W) fma((V::load(x + i) - mean) * r, V::load(w + i), V::load(b + i)).store(out + i);
}
static void widen(const void* half, float* x, int n) { for (int i = 0; i < n; i += V::W) V::half((const uint16_t*)half + i).store(x + i); }

} }  // namespace mk::MK_NS
#define MK_VISION_MATH(name) {name, MK_NS::kPanel, MK_NS::multiply, MK_NS::softmax, MK_NS::gelu, MK_NS::norm, MK_NS::widen}
