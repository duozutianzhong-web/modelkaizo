// The small float steps between the matrix products, on the graphics card: norms, activations, the short convolution, streams, and the
// rounding of a product's inputs. Every number has the bits that the scalar kernels give it, on every card: divisions, roots and
// exponentials are made of whole numbers, additions and products (gpu/float/float.glsl), because Vulkan leaves their last bits open.
// Each function adds to the list that the Gpu is making. Places are in words of the room for vectors. What a step reads must be finished:
// the caller puts then() before it; a step that needs one inside sets it by itself.
#pragma once
#include "gpu.h"

namespace mk {

class FloatSteps {
public:
    static constexpr int kRing = 32;  // rows of a convolution's history: a token's is its count modulo kRing, so taking tokens back costs nothing
    explicit FloatSteps(Gpu& g);
    // `record`, where a function has one: the place for the same results as put_input() makes them for the next product, one after the other without
    // gaps; so no step of its own is needed. nc: the inputs of that product, whose last ones may be padding; without nc there is none.
    // res[t][s] += y[t] * inject[t][s] if y is not kNone, then xn[t][s] = rms_norm(res[t][s], norm[s]). [n][streams][dim]
    static constexpr uint32_t kNone = ~0u;
    void streams(uint32_t res, uint32_t y, uint32_t inject, Gpu::Block norm, uint32_t xn, int n, int streams, int dim, float eps, uint32_t record = kNone);
    // x: n rows of `nc - pad` floats, `step` words apart; to: as put_input() makes them for nc inputs, `step_to` words apart.
    void quantize(uint32_t x, uint32_t step, int nc, int pad, int n, uint32_t to, uint32_t step_to);
    // Between the two products of a mix: lo[t][0..rank) = silu(lo * r); inject[t][s] = 2 * sigmoid(lo[t][rank + s] * r) if it is not kNone. r = 1 / streams
    void low(uint32_t lo, uint32_t step, int rank, int streams, int n, uint32_t inject, uint32_t record = kNone, int nc = 0);  // rank: 256 at most
    void gate_mean(uint32_t xn, uint32_t gate, int streams, int dim, int n, uint32_t to, uint32_t record = kNone, int nc = 0);
    // m[t] = conv4_silu of x[t - 3 .. t]; rows before token P come from history[count % kRing][width]. weights: four planes, in the same arena. m holds queries
    // and keys, [key_heads][dim] each, and values: q[t][h] = l2_norm(query) / sqrt(dim), k[t][h] = l2_norm(key), both with 1e-6; v[t][head] as they are.
    void convolve(uint32_t x, uint32_t step, int key_heads, int heads, int dim, Gpu::Block history, Gpu::Block weights, int64_t P, int n, uint32_t q, uint32_t k, uint32_t v);
    void remember(uint32_t x, uint32_t step, int width, Gpu::Block history, int64_t P, int n);  // the latest rows into the history, after convolve()
    // ba[t]: `heads` for beta, then as many for the pace. beta = sigmoid, decay = exp(a * log1p(exp(p + dt))) with a[heads], dt[heads] in one arena
    void paces(uint32_t ba, uint32_t step, int heads, Gpu::Block a, Gpu::Block dt, int n, uint32_t beta, uint32_t decay);
    // to[t][h] = rms_norm(x[t][h], norm) * sigmoid(gate[t][h]); `to` may be kNone if there is a record
    void gated(uint32_t x, uint32_t gate, uint32_t step_gate, Gpu::Block norm, int heads, int dim, int n, float eps, uint32_t to, uint32_t record = kNone);

private:
    Gpu& g_; int streams_, quantize_, low_, mean_, convolve_, remember_, paces_, gated_;
};

}  // namespace mk
