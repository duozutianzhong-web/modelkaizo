#include "gpu_delta.h"

#include <algorithm>

namespace mk {

#include "gpu/delta/words.inl"

namespace {
constexpr int kLead = 3 * kGroup - 1;  // most rows that a pass may need from the state: two groups that wait and a part of the next
struct Parts { uint32_t D, K, E, all; };  // of a state, in words; see pass.glsl
Parts parts(const DeltaRule& r) {
    const uint32_t two = 2 * kGroup, S = uint32_t(r.heads * r.dim * r.dim), D = uint32_t(r.heads * r.dim) * two, K = uint32_t(r.key_heads * r.dim) * two; return {S, S + D, S + D + K, S + D + K + uint32_t(r.heads) * two};
}
void check(const DeltaRule& r) { if (r.channels || r.grouped || r.key_dim() != r.dim || r.dim % 64 || r.heads < r.key_heads) throw GpuError("a delta net that the card does not know"); }
}  // namespace

DeltaSteps::DeltaSteps(Gpu& g) : g_(g), dots_(g.shader(k_dots, sizeof k_dots)), columns_(g.shader(k_columns, sizeof k_columns)) {}
size_t DeltaSteps::bytes(const DeltaRule& r) { return size_t(parts(r).all) * 4; }
size_t DeltaSteps::work(const DeltaRule& r, int n) {
    return 4 * (size_t(kLead + n) * (r.key_heads * r.dim + r.heads) + size_t(n) * r.key_heads * 2 * kGroup + (n > 1 ? size_t(r.heads) * r.dim * r.dim : 0));
}

void DeltaSteps::add(Gpu::Block state, int64_t& base, const DeltaRule& r, int64_t P, int n, uint32_t k, uint32_t q, uint32_t v, uint32_t step_v, uint32_t beta, uint32_t decay, uint32_t out, uint32_t own) {
    check(r); const int64_t lead = P - base * kGroup; if (lead < 0 || lead > kLead || n < 1) throw GpuError("a state that does not fit the tokens");
    const Parts at = parts(r); const uint32_t H = uint32_t(r.heads), G = uint32_t(r.key_heads), d = uint32_t(r.dim), rows = uint32_t(lead) + uint32_t(n), e = own + rows * G * d, c = e + rows * H;
    const struct { uint32_t lead, n, odd, heads, key_heads, d, S, D, K, E, k, q, v, step_v, beta, decay, to, rows_k, rows_e, c, part; } p{
        uint32_t(lead), uint32_t(n), uint32_t(base & 1), H, G, d, state.at, state.at + at.D, state.at + at.K, state.at + at.E, k, q, v, step_v, beta, decay, out, own, e, c, c + uint32_t(n) * G * 2 * kGroup};
    g_.step(dots_, {}, state.arena, &p, sizeof p, (rows * G * kGroup + 63) / 64); g_.then();
    g_.step(columns_, {uint32_t(n == 1 ? 1 : kGroup)}, state.arena, &p, sizeof p, H * d / 64);
    base = std::max(P / kGroup, (P + n - 1) / kGroup - 1);
}

// On the card the columns of a matrix lie together, and so do the updates of a group for one column.
void DeltaSteps::put(Gpu::Block state, const DeltaRule& r, const Host& from) {
    check(r); const Parts at = parts(r); const size_t d = r.dim; std::vector<float> w(at.all); float* D = w.data() + at.D;
    for (size_t h = 0; h < size_t(r.heads); h++) for (size_t i = 0; i < d; i++) for (size_t j = 0; j < d; j++) w[(h * d + j) * d + i] = from.S[(h * d + i) * d + j];
    for (size_t g = 0; g < size_t(r.heads) * 2; g++) for (size_t t = 0; t < kGroup; t++) for (size_t j = 0; j < d; j++) D[(g * d + j) * kGroup + t] = from.delta[(g * kGroup + t) * d + j];
    std::copy_n(from.k, at.E - at.K, w.data() + at.K); std::copy_n(from.decay, at.all - at.E, w.data() + at.E); g_.write(state, w.data(), w.size() * 4);
}
void DeltaSteps::get(Gpu::Block state, const DeltaRule& r, const Host& to) {
    check(r); const Parts at = parts(r); const size_t d = r.dim; std::vector<float> w(at.all); const float* D = w.data() + at.D; g_.read(state, w.data(), w.size() * 4);
    for (size_t h = 0; h < size_t(r.heads); h++) for (size_t i = 0; i < d; i++) for (size_t j = 0; j < d; j++) to.S[(h * d + i) * d + j] = w[(h * d + j) * d + i];
    for (size_t g = 0; g < size_t(r.heads) * 2; g++) for (size_t t = 0; t < kGroup; t++) for (size_t j = 0; j < d; j++) to.delta[(g * kGroup + t) * d + j] = D[(g * d + j) * kGroup + t];
    std::copy_n(w.data() + at.K, at.E - at.K, to.k); std::copy_n(w.data() + at.E, at.all - at.E, to.decay);
}

}  // namespace mk
