// The input of the look-ahead layer on the graphics card, as Qwen4::ahead_input() computes it: it joins the embedding of each token with the
// residual streams after the token before it, which the card keeps. Rules for the steps as in gpu_float.h.
#pragma once
#include "gpu.h"

namespace mk {

class GpuAhead {
public:
    static constexpr int kRing = 32;  // tokens whose streams are kept: a token's row is its position modulo kRing, so up to 16 tokens at a time can be taken back
    struct Source { QMat in; const float *embed, *streams; };  // the two norms: [dim], [streams][dim]
    GpuAhead(Gpu& g, const Source& m, int dim, int streams, float eps);
    static size_t input_bytes(int dim, int streams) { return size_t(streams) * 2 * dim * 4; }  // of the room for vectors, for each token
    // Between lists: the streams after the last of P tokens, [streams][dim]. P is not 0: before the first token there are none, and none are needed.
    void put(int64_t P, const float* streams) { g_.write(row(P - 1), streams, wide() * 4); }
    void get(int64_t P, float* streams) { g_.read(row(P - 1), streams, wide() * 4); }
    // embed: [n][dim]; room: a place of input_bytes() for each token; res: [n][streams][dim]. 1 step, then(), 1 product
    void input(int64_t P, int n, uint32_t embed, uint32_t room, uint32_t res);
    void keep(int64_t P, int n, uint32_t res);  // the streams after the tokens P .. P + n. 1 step

private:
    size_t wide() const { return size_t(dim_) * streams_; }
    Gpu::Block row(int64_t t) const { return {own_.arena, ring_ + uint32_t(size_t(t % kRing) * wide())}; }
    Gpu& g_; int dim_, streams_; float eps_; int in_; Fmt fmt_; Gpu::Block own_; uint32_t ring_; int join_, keep_;  // own_: the norms, then the ring
};

}  // namespace mk
