// Included once for each instruction set. Sums run in 16 lanes everywhere, so that the vector width does not show in the results.
#include <algorithm>

#include "kernels.h"
#include "vec.h"
#include "vision_math.h"

namespace mk { namespace MK_NS {

constexpr int kLanes = 16 / V::W;
#ifdef MK_AVX512
constexpr int kPanel = 48, kTile = 9;
#else
constexpr int kPanel = 16, kTile = 6;
#endif

// Numbers below 1e-38 count as 0 while this lives: computers take a hundred times as long for them.
struct Flush {
#if defined(MK_AVX512) || defined(MK_AVX2)
    unsigned was = _mm_getcsr();
    Flush() { _mm_setcsr(was | 0x8040); }
    ~Flush() { _mm_setcsr(was); }
#else
    Flush() {}
#endif
};
struct Lanes {
    V v[kLanes];
    Lanes() { for (V& a : v) a = V::set(0); }
    float sum() const { float t[16], s = 0; for (int i = 0; i < kLanes; i++) v[i].store(t + i * V::W); for (float x : t) s += x; return s; }
};

// R rows of the result, N vectors wide: c[r][.] = (more: +) sum over k of a[k * step + r * lda] * b[k][.]. Every element is added up in the same order, whatever R and N are.
template <int R, int N> static void tile(const float* a, size_t step, size_t lda, const float* b, int depth, float* c, size_t ldc, bool more) {
    V s[R][N]; for (int r = 0; r < R; r++) for (int j = 0; j < N; j++) s[r][j] = V::set(0);
    for (int k = 0; k < depth; k++, a += step, b += N * V::W) {
        V w[N]; for (int j = 0; j < N; j++) w[j] = V::load(b + j * V::W);
        for (int r = 0; r < R; r++) { const V x = V::set(a[r * lda]); for (int j = 0; j < N; j++) s[r][j] = fma(x, w[j], s[r][j]); }
    }
    for (int r = 0; r < R; r++) for (int j = 0; j < N; j++) { float* p = c + r * ldc + j * V::W; (more ? V::load(p) + s[r][j] : s[r][j]).store(p); }
}
template <int N, int R = kTile> static void tiles(int rows, const float* a, size_t step, size_t lda, const float* b, int depth, float* c, size_t ldc, bool more) {
    for (; rows >= R; rows -= R, a += R * lda, c += R * ldc) tile<R, N>(a, step, lda, b, depth, c, ldc, more);
    if constexpr (R > 1) if (rows) tiles<N, R - 1>(rows, a, step, lda, b, depth, c, ldc, more);
}
static void ahead(const float* p, size_t n) { for (size_t i = 0; i < n; i += 16) MK_PREFETCH_FAR(p + i); }
static void multiply(const float* a, size_t lda, int rows, const float* panels, int depth, int width, float* c, size_t ldc) {
    const Flush f; for (int p = 0; p < width; p += kPanel) {
        const int w = std::min(kPanel, width - p); const float* b = panels + size_t(p) * depth;
        for (int k = 0; k < depth; k += kDeep) {
            const int m = std::min(kDeep, depth - k); const float* y = b + size_t(k) * w; const size_t part = size_t(m) * w * kTile / rows + 1;
            for (int r = 0; r < rows; r += kTile) {  // while it works on this part of the panel, the next one comes from memory
                const int h = std::min(kTile, rows - r); const float* x = a + r * lda + k; float* o = c + r * ldc + p; ahead(y + size_t(m) * w + r / kTile * part, part);
                if (w == 16) tiles<kLanes>(h, x, 1, lda, y, m, o, ldc, k > 0);
                else if constexpr (kPanel > 16) { if (w == 32) tiles<2 * kLanes>(h, x, 1, lda, y, m, o, ldc, k > 0); else tiles<3 * kLanes>(h, x, 1, lda, y, m, o, ldc, k > 0); }
            }
        }
    }
}
// Some patches at a time, so that their weights never leave the nearest cache: the weights are taken relative to the largest exponent
// so far, and when a larger one comes, what is already added up shrinks accordingly.
static void attend(const float* q, int rows, const float* k, const float* v, int n, int head, float* out, size_t ldo, float* work) {
    const Flush flush; constexpr int kWide = 48; const int parts = (rows + kWide - 1) / kWide; const size_t each = size_t(2 * head + 2) * kWide; float* const w = work + parts * each;
    for (int g = 0; g < parts; g++) {  // the queries turned, then the sums of the values, of the weights, and the largest exponents
        float* t = work + g * each; std::fill_n(t, each - kWide, 0.0f); std::fill_n(t + each - kWide, kWide, -1e30f);
        for (int r = g * kWide; r < std::min(rows, (g + 1) * kWide); r++) for (int i = 0; i < head; i++) t[(r % kWide / kPanel * head + i) * kPanel + r % kPanel] = q[size_t(r) * head + i];
    }
    for (int a = 0; a < n; a += kDeep) {
        const int m = std::min(kDeep, n - a); const float *ka = k + size_t(a) * head, *va = v + size_t(a) * head;  // values: a row for each number, not for each patch
        for (int g = 0; g < parts; g++) for (int p = 0; p < kWide; p += kPanel) {
            float *t = work + g * each + p * head, *sum = work + g * each + head * kWide + p * head, *all = work + g * each + 2 * head * kWide + p, *top = all + kWide;
            tiles<kPanel / V::W>(m, ka, 1, head, t, head, w, kPanel, false);
            constexpr int N = kPanel / V::W; V x[N], less[N], add[N];
            for (int j = 0; j < N; j++) { x[j] = V::load(top + j * V::W); add[j] = V::set(0); }
            for (int i = 0; i < m; i++) for (int j = 0; j < N; j++) x[j] = vmax(x[j], V::load(w + i * kPanel + j * V::W));
            for (int j = 0; j < N; j++) { less[j] = vexp(V::load(top + j * V::W) - x[j]); x[j].store(top + j * V::W); }
            for (int i = 0; i < m; i++) for (int j = 0; j < N; j++) { float* e = w + i * kPanel + j * V::W; const V y = vexp(V::load(e) - x[j]); y.store(e); add[j] = add[j] + y; }
            for (int i = 0; i < head; i++) for (int j = 0; j < N; j++) { float* y = sum + i * kPanel + j * V::W; (V::load(y) * less[j]).store(y); }
            for (int j = 0; j < N; j++) fma(V::load(all + j * V::W), less[j], add[j]).store(all + j * V::W);
            tiles<N>(head, va, 1, m, w, m, sum, kPanel, true);
        }
    }
    for (int r = 0; r < rows; r++) {
        const float *t = work + r / kWide * each + head * kWide, f = 1 / t[size_t(head) * kWide + r % kWide]; for (int i = 0; i < head; i++) out[r * ldo + i] = t[(r % kWide / kPanel * head + i) * kPanel + r % kPanel] * f;
    }
}
static void gelu(float* x, int n) {  // (1 + tanh(t)) / 2 = sigmoid(2t)
    const Flush f; for (int i = 0; i < n; i += V::W) { const V a = V::load(x + i); (a * vsigmoid(a * V::set(1.59576912160573f) * fma(a * a, V::set(0.044715f), V::set(1.0f)))).store(x + i); }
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
#define MK_VISION_MATH(name) {name, MK_NS::kPanel, MK_NS::multiply, MK_NS::attend, MK_NS::gelu, MK_NS::norm, MK_NS::widen}
