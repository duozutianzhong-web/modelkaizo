// The states of gated delta nets on the graphics card: what gdn() and gdn_fold() of the scalar kernels compute, bit for bit, for all heads
// of a layer. They follow DeltaState (delta_net.h): the matrices take in complete groups of kGroup tokens, the updates of the latest two
// groups are kept beside them, so taking tokens back costs nothing. Rules as in gpu_float.h.
#pragma once
#include "delta_net.h"
#include "gpu.h"

namespace mk {

class DeltaSteps {
public:
    // A layer's state on the PC: the matrices [head][dim][dim] and the updates of the latest two groups, [head][group & 1][token][dim or 1].
    struct Host { float *S, *k, *delta, *decay; };
    explicit DeltaSteps(Gpu& g);
    static size_t bytes(const DeltaRule& r);         // of a state on the card
    static size_t work(const DeltaRule& r, int n);   // of the room that add() needs for itself
    // n tokens after the P that the state has seen. k, q: [n][key head][dim]; v: [n][head][dim], `step_v` words from token to token; beta, decay: [n][head]; out: [n][head][dim].
    // If word 0 of the room is not 0, the state stays as it is, see stopped() in gpu/float.glsl. base: as DeltaState::base, is brought up to date. own: a free place of work() bytes.
    void add(Gpu::Block state, int64_t& base, const DeltaRule& r, int64_t P, int n, uint32_t k, uint32_t q, uint32_t v, uint32_t step_v, uint32_t beta, uint32_t decay, uint32_t out, uint32_t own);
    void put(Gpu::Block state, const DeltaRule& r, const Host& from);  // for conversations that are opened and saved
    void get(Gpu::Block state, const DeltaRule& r, const Host& to);

private:
    Gpu& g_; int dots_, columns_;
};

}  // namespace mk
