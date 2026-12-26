// dequant_row against ggml's own functions, on random blocks.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>
#include "gguf.h"
extern "C" {
#define D(n) void dequantize_row_##n(const void*, float*, int64_t);
D(q4_0) D(q4_1) D(q5_0) D(q5_1) D(q8_0) D(q2_K) D(q3_K) D(q4_K) D(q5_K) D(q6_K) D(iq2_xxs) D(iq2_xs) D(iq2_s) D(iq3_xxs) D(iq3_s) D(iq4_nl) D(iq4_xs) D(iq1_s) D(iq1_m) D(tq1_0) D(tq2_0) D(mxfp4) D(nvfp4) D(q1_0) D(q2_0) D(f8_e4m3)
void iq2xs_init_impl(int); void iq3xs_init_impl(int);
}
int main() {
    using namespace mk; struct T { uint32_t t; void (*f)(const void*, float*, int64_t); };
    const T all[] = {{G_Q4_0, dequantize_row_q4_0}, {G_Q4_1, dequantize_row_q4_1}, {G_Q5_0, dequantize_row_q5_0}, {G_Q5_1, dequantize_row_q5_1}, {G_Q8_0, dequantize_row_q8_0}, {G_Q2_K, dequantize_row_q2_K}, {G_Q3_K, dequantize_row_q3_K}, {G_Q4_K, dequantize_row_q4_K}, {G_Q5_K, dequantize_row_q5_K}, {G_Q6_K, dequantize_row_q6_K},
        {G_IQ2_XXS, dequantize_row_iq2_xxs}, {G_IQ2_XS, dequantize_row_iq2_xs}, {G_IQ2_S, dequantize_row_iq2_s}, {G_IQ3_XXS, dequantize_row_iq3_xxs}, {G_IQ3_S, dequantize_row_iq3_s}, {G_IQ4_NL, dequantize_row_iq4_nl}, {G_IQ4_XS, dequantize_row_iq4_xs}, {G_IQ1_S, dequantize_row_iq1_s}, {G_IQ1_M, dequantize_row_iq1_m}, {G_TQ1_0, dequantize_row_tq1_0}, {G_TQ2_0, dequantize_row_tq2_0},
        {G_MXFP4, dequantize_row_mxfp4}, {G_NVFP4, dequantize_row_nvfp4}, {G_Q1_0, dequantize_row_q1_0}, {G_Q2_0, dequantize_row_q2_0}, {G_F8_E4M3, dequantize_row_f8_e4m3}};
    std::mt19937 rng(3); int bad = 0; const int n = 256 * 400;
    for (auto& t : all) {
        const auto i = gtype_info(t.t); std::vector<uint8_t> raw(size_t(n / i.block) * i.bytes); for (auto& b : raw) b = uint8_t(rng());
        std::vector<float> a(n), b(n); dequant_row(t.t, raw.data(), a.data(), n); t.f(raw.data(), b.data(), n);
        double worst = 0; int nan = 0; for (int k = 0; k < n; k++) { if (!std::isfinite(a[k]) || !std::isfinite(b[k])) { if (std::isnan(a[k]) != std::isnan(b[k]) && std::isfinite(a[k]) != std::isfinite(b[k])) worst = 9; nan++; continue; } const double e = std::fabs(a[k] - b[k]) / std::max(1e-30f, std::fabs(b[k])); if (e > worst) worst = e; }
        std::printf("%-8s worst relative difference %.3g (%d not finite)\n", gtype_name(t.t), worst, nan); bad += worst > 3e-7;
    }
    return bad;
}
