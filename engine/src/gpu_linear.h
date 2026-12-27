// Whole layers of Qwen4 with linear attention on the graphics card: the mix of the streams, the delta net, and the mix before the experts,
// as Qwen4::mix() and Qwen4::linear() compute them, without a way back to the processor. Adds to the list that the Gpu is making.
//   g.begin(); g.up(residual streams...); g.then(); L.add(s, 0, P, n, kNone); (experts: at().mid -> at().y) L.add(s, 1, P, n, L.at().y); ... g.run(); L.ran(s, true);
#pragma once
#include "gpu_delta.h"
#include "gpu_float.h"

namespace mk {

struct LinearShape { int dim, streams, lowrank; DeltaRule rule; float eps; };  // rule: heads that take turns with the keys, one pace per head

class LinearLayers {
public:
    static constexpr uint32_t kNone = FloatSteps::kNone;
    struct MixSource { const float* norm; QMat down, up; };
    struct Source { MixSource attn, ffn; QMat qkvz, ba, out; const float *a, *dt, *norm, *conv; };  // conv: four planes
    struct Mix { Gpu::Block norm; Gpu::Matrix down, up; int pad_down, pad_up; };
    // Where things are in the room for vectors, in words; rows of n tokens follow each other without gaps.
    struct Places {
        uint32_t res, y, inject, mid, gates;  // for the steps around: [n][streams][dim], [n][dim], [n][streams], [n][dim], [n][streams][dim]
        uint32_t cur, inject_attn, beta, decay;
        uint32_t xn, wide, lo, low;                          // only within a mix
        uint32_t in, qkvz, ba, mixed, q, k, out, last, own;  // only within the delta net, where the mixes have theirs
        size_t end;                                          // bytes, from 0
    };
    // What a conversation has on the card. Its tokens are counted by the caller: to take some back, go on with a smaller P (at most kUndo less).
    class State { friend class LinearLayers; struct One { Gpu::Block conv, history, delta; int64_t base = 0, next = 0; }; std::vector<One> layer_; };
    // The same on the PC, as in Qwen4State::Linear: [head][dim][dim], the updates of the latest two groups, and the inputs of the convolution of the latest three tokens.
    struct Host { DeltaSteps::Host delta; float* conv; int64_t* base; };

    // For up to `most` tokens at a time. Its places begin at byte `from`; before the first list g.work(at().end) or more is needed.
    LinearLayers(Gpu& g, const LinearShape& s, int most, size_t from = 0);
    static Places places(const LinearShape& s, int most, size_t from = 0);
    const Places& at() const { return at_; }
    int put(const Source& s);  // one more layer, its number is returned; if there is no room, GpuError, and those before stay usable
    int layers() const { return int(layers_.size()); }

    size_t state_bytes() const { return layers_.size() * one_state(); }
    State new_state();         // empty, for all layers there are
    void drop(State&& s);      // its room serves the next one
    void put(State& s, int layer, int64_t P, const Host& from);
    void get(const State& s, int layer, int64_t P, const Host& to);  // after P tokens

    // Tokens P .. P + n of layer `layer`. y: where the result of the layer before lies, which goes into the streams first by at().inject; kNone: nothing.
    // Afterwards at().res lacks only the experts' result, whose input is at().mid and which is to be taken up by the new at().inject. What is written before must be
    // finished; the last step is not, so then() has to follow. at().y is overwritten.
    void add(State& s, int layer, int64_t P, int n, uint32_t y);
    void ran(State& s, bool ok) const { for (auto& l : s.layer_) (ok ? l.base : l.next) = ok ? l.next : l.base; }  // after run(), or when the list was given up before it
    // For layers of the other kind: takes up y, then `to` and `inject` (or kNone) as Qwen4::mix() makes them; the gates stay in at().gates.
    Mix put(const MixSource& m);
    void mix(const Mix& m, uint32_t y, uint32_t take, int n, uint32_t to, uint32_t inject);

private:
    struct Layer { Mix attn, ffn; Gpu::Matrix qkvz, ba, out; int pad_in, pad_out; Gpu::Block a, dt, norm; std::vector<float> conv; };
    size_t history_bytes() const { return size_t(FloatSteps::kRing) * shape_.rule.width() * 4; }
    size_t one_state() const { return size_t(shape_.rule.width()) * 16 + history_bytes() + DeltaSteps::bytes(shape_.rule); }
    Gpu::Block row(const State::One& s, int64_t t) const { return {s.history.arena, s.history.at + uint32_t((t + FloatSteps::kRing) % FloatSteps::kRing * shape_.rule.width())}; }
    struct Input { uint32_t at, step; };
    Input input(Fmt f, int nc, int pad, uint32_t x, uint32_t step, int n, uint32_t room);  // what a product reads for these rows; made in `room` unless it takes floats
    void product(const Gpu::Matrix& m, Input in, int n, uint32_t to, uint32_t step) { g_.product(m, size_t(in.at) * 4, size_t(in.step) * 4, n, size_t(to) * 4, size_t(step) * 4); }

    Gpu& g_; LinearShape shape_; int most_; Places at_; FloatSteps float_; DeltaSteps delta_;
    std::vector<Layer> layers_; std::vector<State> free_;
};

}  // namespace mk
