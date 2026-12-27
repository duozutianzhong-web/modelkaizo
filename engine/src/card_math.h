// Numbers as the graphics card makes them (gpu/layer.comp) where the scalar kernels ask the C library, which is not the same on every
// system. With MK_ISA=card the processor computes throughout as the card does, to check it.
#pragma once
#include <bit>
#include <cmath>
#include <cstdint>
#include <initializer_list>

namespace mk {

inline float card_exp(float x) {
    x = x > -87.0f ? x : -87.0f; x = x < 88.0f ? x : 88.0f; const float n = std::nearbyint(x * 1.44269504088896341f); float r = n * -0.693359375f + x; r = n * 2.12194440e-4f + r;
    float p = 1.9875691500e-4f; for (float c : {1.3981999507e-3f, 8.3334519073e-3f, 4.1665795894e-2f, 1.6666665459e-1f, 5.0000001201e-1f}) p = p * r + c;
    const float q = r * r; p = p * q + r; return std::ldexp(p + 1.0f, int(n));
}
inline float card_sigmoid(float x) { return 1.0f / (1.0f + card_exp(0.0f - x)); }
// exp(a * log(1 + exp(x)))
inline float card_decay(float x, float a) {
    const float e = card_exp(x), y = 1.0f + e, lost = e - (y - 1.0f); const uint32_t i = std::bit_cast<uint32_t>(y); int k = int(i >> 23) - 127; float m = std::bit_cast<float>((i & 0x7fffffu) | 0x3f800000u); if (m > 1.41421356f) { m *= 0.5f; k++; }
    const float f = m - 1.0f, s = f * f, g = float(k); float q = 7.0376836292e-2f;
    for (float c : {-1.1514610310e-1f, 1.1676998740e-1f, -1.2420140846e-1f, 1.4249322787e-1f, -1.6668057665e-1f, 2.0000714765e-1f, -2.4999993993e-1f, 3.3333331174e-1f}) q = q * f + c;
    q = q * f * s; q = g * -2.12194440e-4f + q; q = s * -0.5f + q; float l = f + q; l = g * 0.693359375f + l; l = lost * (1.0f / y) + l; return card_exp(l * a);
}
inline float card_dot(const float* a, const float* b, int n) {
    float lane[64] = {}, s = 0; for (int i = 0; i < n; i++) lane[i & 63] = a[i] * b[i] + lane[i & 63];
    for (float x : lane) s += x;
    return s;
}

}  // namespace mk
