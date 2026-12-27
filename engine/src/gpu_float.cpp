#include "gpu_float.h"

#include <algorithm>
#include <cmath>

namespace mk {

#include "gpu/float/words.inl"

static uint32_t groups(int n, int each) { return uint32_t((n + each - 1) / each); }
static uint32_t in_ring(int64_t count) { return uint32_t(count % FloatSteps::kRing); }

FloatSteps::FloatSteps(Gpu& g) : g_(g) {
    auto put = [&](const auto& words) { return g.shader(words, sizeof words); };
    streams_ = put(k_streams); quantize_ = put(k_quantize); low_ = put(k_low); mean_ = put(k_mean); convolve_ = put(k_convolve); remember_ = put(k_remember); paces_ = put(k_paces); gated_ = put(k_gated);
}
void FloatSteps::streams(uint32_t res, uint32_t y, uint32_t inject, Gpu::Block norm, uint32_t xn, int n, int streams, int dim, float eps, uint32_t record) {
    if (dim > 4064) throw GpuError("vectors longer than its programs take");  // they lie in the 16 KB that a work group shares
    const struct { uint32_t res, y, inject, norm, xn, streams, record; float eps; } p{res, y, inject, norm.at, xn, uint32_t(streams), record, eps}; g_.step(streams_, {uint32_t(dim)}, norm.arena, &p, sizeof p, uint32_t(streams), uint32_t(n));
}
void FloatSteps::quantize(uint32_t x, uint32_t step, int nc, int pad, int n, uint32_t to, uint32_t step_to) {
    const uint32_t p[] = {x, step, uint32_t(nc), uint32_t(nc - pad), to, step_to}; g_.step(quantize_, {}, 0, p, sizeof p, groups(nc / 32, 64), uint32_t(n));
}
void FloatSteps::low(uint32_t lo, uint32_t step, int rank, int streams, int n, uint32_t inject, uint32_t record, int nc) {
    if (rank > 256) throw GpuError("vectors longer than its programs take");
    const struct { uint32_t lo, step, rank, streams, inject, to, nc; float by; } p{lo, step, uint32_t(rank), uint32_t(streams), inject, record, uint32_t(nc), 1.0f / streams}; g_.step(low_, {}, 0, &p, sizeof p, 1, uint32_t(n));
}
void FloatSteps::gate_mean(uint32_t xn, uint32_t gate, int streams, int dim, int n, uint32_t to, uint32_t record, int nc) {
    const struct { uint32_t xn, gate, streams, dim, to, record, nc; float by; } p{xn, gate, uint32_t(streams), uint32_t(dim), to, record, uint32_t(nc), 1.0f / streams}; g_.step(mean_, {}, 0, &p, sizeof p, groups(record == kNone ? dim : std::max(dim, nc), 64), uint32_t(n));
}
void FloatSteps::convolve(uint32_t x, uint32_t step, int key_heads, int heads, int dim, Gpu::Block history, Gpu::Block weights, int64_t P, int n, uint32_t q, uint32_t k, uint32_t v) {
    const struct { uint32_t x, step, key_heads, heads, history, weights, had, q, k, v; float shrink; } p{x, step, uint32_t(key_heads), uint32_t(heads), history.at, weights.at, in_ring(P), q, k, v, 1.0f / std::sqrt(float(dim))};
    g_.step(convolve_, {uint32_t(dim), kRing}, history.arena, &p, sizeof p, groups(2 * key_heads + heads, 4), uint32_t(n));
}
void FloatSteps::remember(uint32_t x, uint32_t step, int width, Gpu::Block history, int64_t P, int n) {
    const int keep = std::min(n, kRing); const uint32_t p[] = {x, step, uint32_t(width), history.at, in_ring(P), uint32_t(n - keep)}; g_.step(remember_, {kRing}, history.arena, p, sizeof p, groups(width, 64), uint32_t(keep));
}
void FloatSteps::paces(uint32_t ba, uint32_t step, int heads, Gpu::Block a, Gpu::Block dt, int n, uint32_t beta, uint32_t decay) {
    const uint32_t p[] = {ba, step, uint32_t(heads), a.at, dt.at, beta, decay}; g_.step(paces_, {}, a.arena, p, sizeof p, groups(heads, 64), uint32_t(n));
}
void FloatSteps::gated(uint32_t x, uint32_t gate, uint32_t step_gate, Gpu::Block norm, int heads, int dim, int n, float eps, uint32_t to, uint32_t record) {
    const struct { uint32_t x, gate, step_gate, norm, heads, to, record; float eps; } p{x, gate, step_gate, norm.at, uint32_t(heads), to, record, eps}; g_.step(gated_, {uint32_t(dim)}, norm.arena, &p, sizeof p, groups(heads, 4), uint32_t(n));
}

}  // namespace mk
