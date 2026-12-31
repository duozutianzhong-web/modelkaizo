// Portable fallback. Also the reading of each layout that the SIMD versions are tested against.
#define MK_NS scalar
#include "kernels.h"
#include "vec.h"
#include "kernels_float.inl"
#include "iq_tables.h"

namespace mk { namespace scalar {

static void matmul(const QMat& m, const QInput* in, int n, float* out, size_t stride, int g0, int g1) {
    const auto L = group_layout(m.fmt, m.nc); const bool book3 = m.fmt == Fmt::X3 || m.fmt == Fmt::D3 || m.fmt == Fmt::Y3;
    for (int gi = g0; gi < g1; gi++) {
        const uint8_t* g = m.data + L.stride * gi;
        for (int i = 0; i < n; i++) {
            float* o = out + i * stride + (gi - g0) * kRows; const QInput& x = in[i];
            float acc[kRows] = {};
            if (m.fmt == Fmt::BF) {
                for (int c = 0; c < m.nc; c++) {
                    const uint8_t* w = g + size_t(c) * kRows * 2; float xc = x.x[c];
                    for (int r = 0; r < kRows; r++) { uint16_t h; std::memcpy(&h, w + r * 2, 2); uint32_t u = uint32_t(h) << 16; float f; std::memcpy(&f, &u, 4); acc[r] += f * xc; }
                }
                std::memcpy(o, acc, sizeof acc); continue;
            }
            if (m.fmt == Fmt::FF) {
                for (int c = 0; c < m.nc; c++) for (int r = 0; r < kRows; r++) { float f; std::memcpy(&f, g + (size_t(c) * kRows + r) * 4, 4); acc[r] += f * x.x[c]; }
                std::memcpy(o, acc, sizeof acc); continue;
            }
            if (m.fmt == Fmt::T6) {
                for (int s = 0; s < m.nc / kSuper; s++) for (int r = 0; r < kRows; r++) {
                    float t = 0; for (int b = s * 16; b < s * 16 + 16; b++) { int32_t a = 0; for (int c = 0; c < 16; c++) a += ((g[L.extra + size_t(b) * 64 + r * 4 + (c & 3)] >> (2 * (c >> 2))) & 3) * x.q[b * 16 + c]; t += (16.0f * a - 24.5f * x.sum16[b]) * (int8_t)g[L.scales + size_t(b) * kRows + r] * x.scale[b / 2]; }
                    uint16_t h; std::memcpy(&h, g + L.d + (s * kRows + r) * 2, 2); acc[r] += half_to_float(h) * t;
                }
                std::memcpy(o, acc, sizeof acc); continue;
            }
            if (ring_layout(m.fmt)) {
                for (int r = 0; r < kRows; r++) {
                    for (int b = 0; b < m.nc / 32; b++) {
                        int32_t a = 0; for (int c = b * 32; c < b * 32 + 32; c++) a += ring_value(*m.ring, ring_window(m.fmt, g, r, c)) * x.q[c];
                        acc[r] = std::fma(float(a), x.scale[b] * m.ring->step[ring_scale(g, L, r, b * 32)], acc[r]);
                    }
                    uint16_t h; std::memcpy(&h, g + L.d + r * 2, 2); const uint32_t u = uint32_t(h) << 16; float size; std::memcpy(&size, &u, 4); acc[r] *= size;
                }
                std::memcpy(o, acc, sizeof acc); continue;
            }
            for (int s = 0; s < m.nc / kSuper; s++) {
                float sa[kRows] = {}, sm[kRows] = {};
                const bool five = m.fmt == Fmt::K5 || m.fmt == Fmt::K4, fine = m.fmt == Fmt::K6 || m.fmt == Fmt::S4 || m.fmt == Fmt::K2 || m.fmt == Fmt::K3 || m.fmt == Fmt::X2 || m.fmt == Fmt::Y2; const int step = fine ? 16 : 32;
                for (int c0 = s * kSuper; c0 < (s + 1) * kSuper; c0 += step) {
                    int32_t ia[kRows] = {};
                    for (int c = c0; c < c0 + step; c++) {
                        const int q = x.q[c], byte = c & 3;
                        for (int r = 0; r < kRows; r++) {
                            int w;
                            if (m.fmt == Fmt::P8 || m.fmt == Fmt::H8) { const size_t at = size_t(c / 8) * 64 + r * 4 + byte; const int up = g[L.extra + at] >> (c & 4) & 15; w = m.fmt == Fmt::H8 ? up * 32 - 241 : up * 16 + (g[at] >> (c & 4) & 15) - 128; }
                            else if (m.fmt == Fmt::B8) w = (int8_t)g[size_t(c / 4) * 64 + r * 4 + byte];
                            else if (m.fmt == Fmt::K3) w = k3_code(g, L, r, c) - 4;
                            else if (m.fmt == Fmt::Y2) w = kLut[LUT_IQ2][y2_code(g, L, r, c)];
                            else if (small_book(m.fmt)) w = kLut[LUT_IQ2][x2_code(m.fmt, g + size_t(c / 32) * 128, r, c & 31)];
                            else if (book3) w = kLut[m.lut][book3_code(m.fmt, g, L, r, c)];
                            else if (m.fmt == Fmt::K2) w = (g[size_t(c / 16) * 64 + r * 4 + byte] >> (2 * ((c >> 2) & 3))) & 3;
                            else {
                                w = (g[size_t(c / 8) * 64 + r * 4 + byte] >> (c & 4)) & 15;
                                if (m.fmt == Fmt::N4 || m.fmt == Fmt::S4 || m.fmt == Fmt::M4) w = kLut[m.lut][w];
                                else if (m.fmt == Fmt::Q4) w -= 8;
                                else if (m.fmt == Fmt::K4) {}
                                else if (m.fmt == Fmt::K5) w |= ((g[L.extra + size_t(c / 32) * 64 + r * 4 + byte] >> ((c & 31) >> 2)) & 1) << 4;
                                else w = (w | ((g[L.extra + size_t(c / 16) * 64 + r * 4 + byte] >> (2 * ((c >> 2) & 3))) & 3) << 4) - 32;
                            }
                            ia[r] += w * q;
                        }
                    }
                    const float xs = x.scale[c0 / 32];
                    const int32_t sum = x.sum16[c0 / 16] + (step == 32 ? x.sum16[c0 / 16 + 1] : 0);
                    for (int r = 0; r < kRows; r++) {
                        if (m.fmt == Fmt::B8 || m.fmt == Fmt::Q4 || only_read(m.fmt)) { uint16_t h; std::memcpy(&h, g + L.scales + (size_t(c0 / 32) * kRows + r) * 2, 2); acc[r] += half_to_float(h) * xs * ia[r] * (m.fmt == Fmt::H8 ? 0.5f : 1.0f); continue; }
                        if (m.fmt == Fmt::M4) { acc[r] += power_of_two(g[L.scales + size_t(c0 / 32) * kRows + r]) * xs * ia[r]; continue; }
                        uint8_t sc = book3 ? uint8_t(book3_scale(m.fmt, g, L, r, c0 / 32)) : two_bit_book(m.fmt) ? uint8_t(x2_scale(m.fmt, g, L, r, c0)) : g[L.scales + size_t(c0 / step) * kRows + r];
                        float f = five || book3 ? (float)sc : (float)(int8_t)sc;
                        if (m.fmt == Fmt::K2) { f = float(sc & 15); sm[r] += float(sc >> 4) * (xs * sum); }
                        sa[r] += f * xs * ia[r];
                        if (five) sm[r] += g[L.mins + size_t(c0 / 32) * kRows + r] * (xs * sum);
                    }
                }
                if (m.fmt == Fmt::B8 || m.fmt == Fmt::Q4 || m.fmt == Fmt::M4 || only_read(m.fmt)) continue;
                const float k = book3 || two_bit_book(m.fmt) || m.fmt == Fmt::N4 || m.fmt == Fmt::S4 ? kLutUnit[m.lut] : 1.0f;
                for (int r = 0; r < kRows; r++) {
                    uint16_t h; std::memcpy(&h, g + L.d + (s * kRows + r) * 2, 2); acc[r] += half_to_float(h) * k * sa[r];
                    if (five || m.fmt == Fmt::K2) { std::memcpy(&h, g + L.dmin + (s * kRows + r) * 2, 2); acc[r] -= half_to_float(h) * sm[r]; }
                }
            }
            std::memcpy(o, acc, sizeof acc);
        }
    }
}
// Decodes the weights and multiplies in float, with no rounding of the inputs. Slow; the yardstick for the fast kernels.
static void matmul_exact(const QMat& m, const QInput* in, int n, float* out, size_t stride, int g0, int g1) {
    std::vector<float> w(size_t(kRows) * m.nc);
    for (int gi = g0; gi < g1; gi++) {
        decode_group(m, gi, w.data());
        for (int i = 0; i < n; i++) for (int r = 0; r < kRows; r++) out[i * stride + size_t(gi - g0) * kRows + r] = dot(&w[size_t(r) * m.nc], in[i].x, m.nc);
    }
}
static void index_scan(const int8_t* q, const float* qs, int nq, int dim, const uint8_t* keys, const float* ks, int groups, float* out) {
    for (int g = 0; g < groups; g++) {
        const uint8_t* k = keys + size_t(g) * dim * 16; float acc[16] = {};
        for (int h = 0; h < nq; h++) {
            int32_t d[16] = {}; const int8_t* p = q + h * dim;
            for (int c = 0; c < dim; c++) for (int l = 0; l < 16; l++) d[l] += (int(k[size_t(c / 4) * 64 + l * 4 + (c & 3)]) - 128) * p[c];
            for (int l = 0; l < 16; l++) if (d[l] > 0) acc[l] += d[l] * qs[h];
        }
        for (int l = 0; l < 16; l++) out[g * 16 + l] = acc[l] * ks[g * 16 + l];
    }
}
static int filter(const float* x, int n, float a, int* idx) { int m = 0; for (int i = 0; i < n; i++) { idx[m] = i; m += x[i] > a; } return m; }
}  // namespace scalar

extern const Kernels kScalar;
const Kernels kScalar = {"scalar", 0, scalar::quantize, scalar::matmul, MK_FLOAT_KERNELS, scalar::index_scan, scalar::filter, expand_group};
extern const Kernels kExact;
const Kernels kExact = {"exact", 1, scalar::quantize, scalar::matmul_exact, MK_FLOAT_KERNELS, scalar::index_scan, scalar::filter, expand_group};
extern const Kernels kLikeCard;  // the graphics card's twin, to check it
const Kernels kLikeCard = {"card", 0, scalar::quantize, scalar::matmul, MK_FLOAT_KERNELS, scalar::index_scan, scalar::filter, expand_group, true};
}  // namespace mk
