#include "search.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <random>

namespace mk {
namespace {
constexpr int kRing = 32, kLanes = 16;
int input_at(int p) { return p / kRing * kRing + (p & 3) * 8 + (p >> 2 & 7); }  // the opposite of ring_place()

// The windows as a graph. A state is the bits that a window shares with the one before it. The lanes of a vector hold all states, for as many
// different beginnings as there is room.
struct Graph {
    int planes, states, ways; alignas(64) int32_t from[16][kLanes], window[16][kLanes];  // [way into a state][lane]
    explicit Graph(Fmt f) : planes(ring_planes(f)), states(1 << (4 - planes)), ways(4 << planes) {
        for (int a = 0; a < ways; a++) for (int l = 0; l < kLanes; l++) {
            const int s = l % states, w = (s << 2 | (a & 3)) | (a >> 2) << (6 - planes); window[a][l] = w; from[a][l] = l - s + (w & (states - 1));
        }
    }
};
struct Trace { alignas(16) uint8_t from[kRing][kLanes], window[kRing][kLanes]; };

// All best ways through a ring, one for every last state: J has the costs of the first states and gets those of the last ones.
// w: the weights, t: what is aimed at, that is w and the share of the errors before the ring; M: [place][place], stride n, null without feedback.
void walk(const Graph& g, const __m512* value, const float* w, const float* t, const float* D, const float* M, size_t n, __m512& J, Trace* trace) {
    __m512 T[kRing]; for (int k = 0; k < kRing; k++) T[k] = _mm512_set1_ps(t[k]);
    for (int j = 0; j < kRing; j++) {
        __m512 best = _mm512_set1_ps(INFINITY), v = best; __m512i from = _mm512_setzero_si512(), win = from; const __m512 d = _mm512_set1_ps(D[j]);
        for (int x = 0; x < 4; x++) {
            const __m512i f = _mm512_load_si512(g.from[x]); const __m512 aim = _mm512_permutexvar_ps(f, T[j]), before = _mm512_permutexvar_ps(f, J);
            for (int a = x; a < g.ways; a += 4) {
                const __m512 e = _mm512_sub_ps(aim, value[a]), c = _mm512_fmadd_ps(_mm512_mul_ps(e, e), d, before); const __mmask16 m = _mm512_cmp_ps_mask(c, best, _CMP_LT_OQ);
                best = _mm512_mask_mov_ps(best, m, c); v = _mm512_mask_mov_ps(v, m, value[a]); from = _mm512_mask_mov_epi32(from, m, f); win = _mm512_mask_mov_epi32(win, m, _mm512_load_si512(g.window[a]));
            }
        }
        if (M) { const __m512 e = _mm512_sub_ps(_mm512_set1_ps(w[j]), v); const float* r = M + size_t(j) * n; for (int k = j + 1; k < kRing; k++) T[k] = _mm512_fmadd_ps(e, _mm512_set1_ps(r[k]), _mm512_permutexvar_ps(from, T[k])); }
        J = best; if (trace) { _mm_store_si128((__m128i*)trace->from[j], _mm512_cvtepi32_epi8(from)); _mm_store_si128((__m128i*)trace->window[j], _mm512_cvtepi32_epi8(win)); }
    }
}
void follow(const Trace& t, int lane, uint8_t* window) { for (int j = kRing; j--;) { window[j] = t.window[j][lane]; lane = t.from[j][lane]; } }
void values(const Graph& g, const RingTable& t, float size, __m512* v) { for (int a = 0; a < g.ways; a++) { alignas(64) float x[kLanes]; for (int l = 0; l < kLanes; l++) x[l] = size * (float)ring_value(t, g.window[a][l]); v[a] = _mm512_load_ps(x); } }
// The best way round: it ends in the state it began with.
float round_trip(const Graph& g, const __m512* v, const float* w, const float* t, const float* D, const float* M, size_t n, uint8_t* window) {
    float best = INFINITY; const int at_once = kLanes / g.states;
    for (int s = 0; s < g.states; s += at_once) {
        alignas(64) float J[kLanes]; for (int l = 0; l < kLanes; l++) J[l] = l % g.states == s + l / g.states ? 0 : INFINITY;
        __m512 j = _mm512_load_ps(J); Trace tr; walk(g, v, w, t, D, M, n, j, &tr); _mm512_store_ps(J, j);
        for (int h = 0; h < at_once; h++) if (const int l = h * g.states + s + h; J[l] < best) { best = J[l]; follow(tr, l, window); }
    }
    return best;
}
void pass_on(const float* e, const float* M, size_t n, int count, float* t, int from, int to) {  // t[k] += sum of e[j] M[j][k]
    int k = from;
    for (; k + 64 <= to; k += 64) { __m512 a[4]; for (int i = 0; i < 4; i++) a[i] = _mm512_loadu_ps(t + k + 16 * i); for (int j = 0; j < count; j++) { const __m512 x = _mm512_set1_ps(e[j]); const float* r = M + size_t(j) * n + k; for (int i = 0; i < 4; i++) a[i] = _mm512_fmadd_ps(x, _mm512_loadu_ps(r + 16 * i), a[i]); } for (int i = 0; i < 4; i++) _mm512_storeu_ps(t + k + 16 * i, a[i]); }
    for (; k < to; k += 16) { __m512 a = _mm512_loadu_ps(t + k); for (int j = 0; j < count; j++) a = _mm512_fmadd_ps(_mm512_set1_ps(e[j]), _mm512_loadu_ps(M + size_t(j) * n + k), a); _mm512_storeu_ps(t + k, a); }
}
float dot(const float* a, const float* b, int n) {
    __m512 s = _mm512_setzero_ps(), u = s; int i = 0; for (; i + 32 <= n; i += 32) { s = _mm512_fmadd_ps(_mm512_loadu_ps(a + i), _mm512_loadu_ps(b + i), s); u = _mm512_fmadd_ps(_mm512_loadu_ps(a + i + 16), _mm512_loadu_ps(b + i + 16), u); }
    float r = _mm512_reduce_add_ps(_mm512_add_ps(s, u)); for (; i < n; i++) r += a[i] * b[i]; return r;
}
uint16_t to_bf16(float x) { uint32_t u; std::memcpy(&u, &x, 4); return uint16_t((u + 0x8000) >> 16); }
float from_bf16(uint16_t h) { const uint32_t u = uint32_t(h) << 16; float x; std::memcpy(&x, &u, 4); return x; }
}  // namespace

void add_moments(const float* x, size_t tokens, int n, float weight, std::vector<float>& H, ThreadPool& pool) {
    constexpr size_t kDeep = 256; constexpr int kWide = 32; if (H.empty()) H.assign(size_t(n) * n, 0.0f);
    std::vector<float> p(kDeep * n);  // columns of kWide inputs, token after token
    for (size_t t0 = 0; t0 < tokens; t0 += kDeep) {
        const size_t m = std::min(kDeep, tokens - t0);
        pool.dynamic(n / kWide, 4, [&](int a, int e) { for (int b = a; b < e; b++) for (size_t t = 0; t < m; t++) std::memcpy(&p[(size_t(b) * kDeep + t) * kWide], x + (t0 + t) * n + b * kWide, kWide * 4); });
        pool.dynamic(n / 8, 4, [&](int a, int e) { for (int r = a; r < e; r++) for (int b = 0; b <= r / 4; b++) {
            const float *q = &p[(size_t(b) * kDeep) * kWide], *y = &p[(size_t(r / 4) * kDeep) * kWide + r % 4 * 8]; __m512 s[8][2]; for (auto& v : s) v[0] = v[1] = _mm512_setzero_ps();
            for (size_t t = 0; t < m; t++, q += kWide, y += kWide) { const __m512 u = _mm512_loadu_ps(q), v = _mm512_loadu_ps(q + 16); for (int i = 0; i < 8; i++) { const __m512 z = _mm512_set1_ps(y[i]); s[i][0] = _mm512_fmadd_ps(z, u, s[i][0]); s[i][1] = _mm512_fmadd_ps(z, v, s[i][1]); } }
            const __m512 k = _mm512_set1_ps(weight); for (int i = 0; i < 8; i++) for (int j = 0; j < 2; j++) { float* h = &H[size_t(r * 8 + i) * n + b * kWide + j * 16]; _mm512_storeu_ps(h, _mm512_fmadd_ps(k, s[i][j], _mm512_loadu_ps(h))); }
        } });
    }
}

void products(const float* w, int rows, int nc, const float* x, size_t tokens, float* out, ThreadPool& pool) {
    pool.dynamic((int)tokens, 16, [&](int a, int e) { for (int r0 = 0; r0 < rows; r0 += 16) for (int t = a; t < e; t++) for (int r = r0; r < std::min(rows, r0 + 16); r++) out[size_t(t) * rows + r] = dot(w + size_t(r) * nc, x + size_t(t) * nc, nc); });
}
double output_size(const float* w, int rows, int nc, const std::vector<float>& H, ThreadPool& pool) {
    std::vector<double> s(rows); pool.dynamic(rows, 4, [&](int a, int e) { for (int r = a; r < e; r++) { const float* x = w + size_t(r) * nc; for (int i = 0; i < nc; i++) { const float* h = &H[size_t(i) * nc]; s[r] += double(x[i]) * (2 * double(dot(h, x, i)) + double(h[i]) * x[i]); } } });
    double all = 0; for (double x : s) all += x; return all;
}

Moments factor(const std::vector<float>& H, int n, float damp, bool feedback, ThreadPool& pool) {
    Moments m; m.n = n; m.D.resize(n); double mean = 0; for (int i = 0; i < n; i++) mean += H[size_t(i) * n + i]; const float least = float(mean / n) * 1e-4f + 1e-20f; auto diagonal = [&](int a) { return H[size_t(a) * n + a] * (1 + damp) + least; };
    if (!feedback) { for (int i = 0; i < n; i++) { const int a = input_at(i); m.D[i] = H[size_t(a) * n + a] + least; } return m; }
    // From the last place to the first this is the factorisation of Cholesky: L[i][j] belongs to the places n-1-i and n-1-j.
    std::vector<float> L(size_t(n) * n); constexpr int kBlock = 64;
    pool.dynamic(n, 16, [&](int a, int e) { for (int i = a; i < e; i++) { const int p = input_at(n - 1 - i); for (int j = 0; j <= i; j++) { const int q = input_at(n - 1 - j); L[size_t(i) * n + j] = H[p > q ? size_t(p) * n + q : size_t(q) * n + p]; } L[size_t(i) * n + i] = diagonal(p); } });
    for (int b = 0; b < n; b += kBlock) {
        const int e = std::min(n, b + kBlock);
        auto row = [&](int i, int last) { float* l = &L[size_t(i) * n]; for (int j = b; j < last; j++) l[j] = (l[j] - dot(l, &L[size_t(j) * n], j)) / L[size_t(j) * n + j]; };
        for (int i = b; i < e; i++) { row(i, i); float* l = &L[size_t(i) * n]; l[i] = std::sqrt(std::max(l[i] - dot(l, l, i), least * 0.01f)); }
        pool.dynamic(n - e, 8, [&](int x, int y) { for (int i = x; i < y; i++) row(e + i, e); });
    }
    m.M.assign(size_t(n) * n, 0.0f); for (int j = 0; j < n; j++) { const float d = L[size_t(n - 1 - j) * n + n - 1 - j]; m.D[j] = d * d; }
    pool.dynamic(n, 16, [&](int a, int e) { for (int i = a; i < e; i++) for (int j = i; j < n; j++) { const int c = n - 1 - j; m.M[size_t(i) * n + j] = L[size_t(n - 1 - i) * n + c] / L[size_t(c) * n + c]; } });
    return m;
}

std::vector<uint8_t> search(Fmt f, const RingTable& tb, const float* W, int rows, int nc, const Moments& mo, ThreadPool& pool, std::vector<double>* cost) {
    const Graph g(f); const auto Y = group_layout(f, nc); std::vector<uint8_t> out(Y.stride * ((rows + kRows - 1) / kRows)); if (cost) cost->assign(rows, 0); const float* M = mo.M.empty() ? nullptr : mo.M.data(); const size_t n = nc;
    pool.dynamic((rows + kRows - 1) / kRows, 1, [&](int a, int e) { for (int r = a * kRows; r < std::min(rows, e * kRows); r++) {
        uint8_t* to = &out[Y.stride * (r / kRows)]; std::vector<float> w(nc), t; double s = 0, all = 0; for (int i = 0; i < nc; i++) { w[i] = W[size_t(r) * nc + input_at(i)]; s += w[i] * w[i]; }
        t = w; const uint16_t half = to_bf16((float)std::sqrt(s / nc)); const float size = from_bf16(half); std::memcpy(to + Y.d + r % kRows * 2, &half, 2);
        __m512 v[16][16]; for (int i = 0; i < 16; i++) values(g, tb, size * tb.step[i], v[i]);
        for (int c = 0; c < nc; c += 64) {
            // Which step: judged by ways that need not close, for the sizes around that of what is aimed at.
            const float *D = &mo.D[c], *m = M ? M + size_t(c) * n + c : nullptr; float x = 0, d = 0; for (int i = 0; i < 64; i++) { x += D[i] * t[c + i] * t[c + i]; d += D[i]; }
            const float want = std::sqrt(x / std::max(d, 1e-30f)) / std::max(size, 1e-30f) * tb.step[8]; int near = 0; for (int i = 1; i < 16; i++) if (std::fabs(tb.step[i] - want) < std::fabs(tb.step[near] - want)) near = i;
            uint8_t win[64]; float err[64];
            auto errors = [&](int step, int ring) { for (int i = ring * kRing; i < (ring + 1) * kRing; i++) err[i] = w[c + i] - size * tb.step[step] * (float)ring_value(tb, win[i]); };
            auto second = [&](float* u) { std::memcpy(u, &t[c + kRing], kRing * 4); if (m) pass_on(err, m + kRing, n, kRing, u, 0, kRing); };
            float least = INFINITY; int step = near;
            for (int i = std::max(0, near - 2); i <= std::min(15, near + 2); i++) {
                Trace tr; float u[kRing]; __m512 J = _mm512_setzero_ps(); walk(g, v[i], &w[c], &t[c], D, m, n, J, &tr); alignas(64) float j[kLanes]; _mm512_store_ps(j, J); const int l = int(std::min_element(j, j + g.states) - j); const float one = j[l]; if (one >= least) continue;
                follow(tr, l, win); errors(i, 0); second(u); J = _mm512_setzero_ps(); walk(g, v[i], &w[c + kRing], u, D + kRing, m ? m + kRing * n + kRing : nullptr, n, J, nullptr); if (const float both = one + _mm512_reduce_min_ps(J); both < least) { least = both; step = i; }
            }
            float u[kRing]; all += round_trip(g, v[step], &w[c], &t[c], D, m, n, win); errors(step, 0); second(u);
            all += round_trip(g, v[step], &w[c + kRing], u, D + kRing, m ? m + kRing * n + kRing : nullptr, n, win + kRing); errors(step, 1);
            if (M) pass_on(err, M + size_t(c) * n, n, 64, t.data(), c + 64, nc);
            for (int i = 0; i < 2; i++) { uint8_t bits[kRing]; for (int k = 0; k < kRing; k++) bits[k] = uint8_t((win[i * kRing + k] & 3) | (win[i * kRing + k] >> (6 - g.planes)) << 2); put_ring(f, to, r % kRows, c / kRing + i, bits); }
            to[Y.scales + size_t(c / 64) * 8 + r % kRows / 2] |= uint8_t(step << (4 * (r & 1)));
        }
        if (cost) (*cost)[r] = all;
    } });
    return out;
}
std::vector<float> decode(Fmt f, const RingTable& t, const std::vector<uint8_t>& g, int rows, int nc) {
    QMat m; m.fmt = f; m.nr = int(align_up(rows, kRows)); m.nc = nc; m.data = g.data(); m.ring = &t; std::vector<float> w(size_t(m.nr) * nc); for (int i = 0; i < m.groups(); i++) decode_group(m, i, &w[size_t(i) * kRows * nc]);
    w.resize(size_t(rows) * nc); return w;
}

RingTable train_table(Fmt f, int tries, ThreadPool& pool) {
    const Graph g(f); constexpr int kCount = 4096; std::vector<std::pair<double, std::array<float, 64>>> found(tries); std::vector<float> D(kRing, 1.0f);
    pool.dynamic(tries, 1, [&](int a, int e) { for (int tr = a; tr < e; tr++) {
        std::mt19937 r(tr + 1); std::normal_distribution<float> gauss; auto& [error, T] = found[tr]; std::vector<float> q(4096), x(size_t(kCount) * kRing); for (auto& y : q) y = gauss(r); std::sort(q.begin(), q.end());
        // Windows that leave the same state get values far from each other.
        std::vector<int> ps(g.states); for (int i = 0; i < g.states; i++) ps[i] = i; std::shuffle(ps.begin(), ps.end(), r);
        for (int s = 0; s < g.states; s++) { std::vector<int> ws; for (int w = 0; w < 64; w++) if ((w & (g.states - 1)) == s) ws.push_back(w); std::shuffle(ws.begin(), ws.end(), r); for (size_t i = 0; i < ws.size(); i++) T[ws[i]] = q[(i * g.states + ps[s]) * 64 + 32]; }
        for (int it = 0; it <= 40; it++) {
            for (int w = 0; w < 32; w++) { T[w] = (T[w] - T[63 - w]) / 2; T[63 - w] = -T[w]; }
            for (auto& y : x) y = gauss(r);
            __m512 v[16]; for (int k = 0; k < g.ways; k++) v[k] = _mm512_i32gather_ps(_mm512_load_si512(g.window[k]), T.data(), 4);
            double sum[64] = {}, count[64] = {}; error = 0;
            for (int i = 0; i < kCount; i++) { uint8_t win[kRing]; const float* y = &x[size_t(i) * kRing]; error += round_trip(g, v, y, y, D.data(), nullptr, 0, win); for (int k = 0; k < kRing; k++) { sum[win[k]] += y[k]; count[win[k]]++; } }
            error /= double(kCount) * kRing; if (it < 40) for (int w = 0; w < 64; w++) T[w] = count[w] ? float(sum[w] / count[w]) : gauss(r);
        }
    } });
    const auto& T = std::min_element(found.begin(), found.end())->second; float top = 0; for (float x : T) top = std::max(top, std::fabs(x));
    RingTable t; for (int w = 0; w < 32; w++) t.value[w] = int8_t(std::clamp(2 * (int)std::floor(T[w] / top * 63.5f) + 1, -127, 127));
    for (int i = 0; i < 16; i++) t.step[i] = top / 127 * std::exp2(float(i - 8) / 8);
    return t;
}

}  // namespace mk
