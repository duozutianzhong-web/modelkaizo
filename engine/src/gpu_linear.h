// Whole layers of Qwen4 with linear attention on the graphics card: the mix of the streams, the delta net, and the mix before the experts,
// as Qwen4::mix() and Qwen4::linear() compute them, without a way back to the processor. Adds to the list that the Gpu is making.
//   g.begin(); g.up(residual streams...); g.then(); L.add(s, 0, P, n, kNone); (experts: at().mid -> at().y) L.add(s, 1, P, n, L.at().y); ... g.run(); L.ran(s, 0, 2);
#pragma once
#include "gpu_delta.h"
#include "gpu_float.h"

namespace mk {

struct LinearShape { int dim, streams, lowrank; DeltaRule rule; float eps; };  // rule: heads that take turns with the keys, one pace per head

class LinearLayers {
public:
    static constexpr size_t kFirst = 64;  // word 0 of the room stops a list, see stopped() in gpu/float.glsl: whoever begins one sends a 0 there
    static constexpr uint32_t kNone = FloatSteps::kNone;
    struct MixSource { const float* norm; QMat down, up; };
    struct Source { MixSource attn, ffn; QMat qkvz, ba, out; const float *a, *dt, *norm, *conv; };  // conv: four planes
    struct Matrix { int number; Fmt fmt; int nr, nc, pad; };  // on the card
    struct Mix { Gpu::Block norm; Matrix down, up; };
    // Where things are in the room for vectors, in words; rows of n tokens follow each other without gaps.
    struct Places {
        uint32_t res, y, inject, mid, gates;  // for the steps around: [n][streams][dim], [n][dim], [n][streams], [n][dim], [n][streams][dim]
        uint32_t cur, in, inject_attn, beta, decay;  // in: cur as a product reads it
        uint32_t xn, wide, lo, low;                          // only within a mix
        uint32_t qkvz, ba, v, q, k, out, last, own;  // only within the delta net, where the mixes have theirs
        size_t end;                                          // bytes, from the start of the room
    };
    // What a conversation has on the card. Its tokens are counted by the caller: to take some back, go on with a smaller P (at most kUndo less).
    class State { friend class LinearLayers; struct One { Gpu::Block conv, history, delta; int64_t base = 0, next = 0; }; std::vector<One> layer_; };
    // The same on the PC, as in Qwen4State::Linear: [head][dim][dim], the updates of the latest two groups, and the inputs of the convolution of the latest three tokens.
    struct Host { DeltaSteps::Host delta; float* conv; int64_t* base; };

    // For up to `most` tokens at a time. Its places begin at byte `from`, not before kFirst; before the first list g.work(at().end) or more is needed.
    LinearLayers(Gpu& g, const LinearShape& s, int most, size_t from = kFirst);
    static Places places(const LinearShape& s, int most, size_t from = kFirst);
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
    // finished; the last step is not, so then() has to follow. at().y is overwritten. ready, nc: for at().mid, as in mix(). It moves the state on at once: if later
    // layers are recorded anew after a stop, ran() has to be called before.
    void add(State& s, int layer, int64_t P, int n, uint32_t y, uint32_t ready = kNone, int nc = 0);
    // The delta net alone, as Qwen4::linear(): x are its inputs as floats and `ready` the same as put_input() makes them for K5, without gaps between tokens; the result goes to `to`.
    void net(State& s, int layer, int64_t P, int n, uint32_t x, uint32_t ready, uint32_t to);
    // After run(): the layers [first, end) of the list are done. The others have changed nothing of the state if the list was stopped() before them or was given up.
    void ran(State& s, int first, int end) const { for (int i = 0; i < int(s.layer_.size()); i++) { auto& l = s.layer_[size_t(i)]; if (i >= first && i < end) l.base = l.next; else l.next = l.base; } }
    // For layers of the other kind: takes up y, then `to` and `inject` (or kNone) as Qwen4::mix() makes them; the gates stay in at().gates.
    // ready: also `to` as put_input() makes it for nc inputs.
    Mix put(const MixSource& m);
    void mix(const Mix& m, uint32_t y, uint32_t take, int n, uint32_t to, uint32_t inject, uint32_t ready = kNone, int nc = 0);

private:
    struct Layer { Mix attn, ffn; Matrix qkvz, ba, out; Gpu::Block a, dt, norm; std::vector<float> conv; };
    size_t history_bytes() const { return size_t(FloatSteps::kRing) * shape_.rule.width() * 4; }
    size_t one_state() const { return size_t(shape_.rule.width()) * 16 + history_bytes() + DeltaSteps::bytes(shape_.rule); }
    Gpu::Block row(const State::One& s, int64_t t) const { return {s.history.arena, s.history.at + uint32_t((t + FloatSteps::kRing) % FloatSteps::kRing * shape_.rule.width())}; }
    Matrix card(const QMat& m) { return {g_.put(m), m.fmt, m.nr, m.nc, m.pad}; }
    // What a product reads: the floats at x, or their record at `ready`.
    struct Input { uint32_t at, step; };
    Input input(const Matrix& m, uint32_t x, uint32_t step, uint32_t ready) const { return Gpu::floats(m.fmt) ? Input{x, step} : Input{ready, uint32_t(Gpu::input_bytes(m.fmt, m.nc) / 4)}; }
    void product(const Matrix& m, Input in, int n, uint32_t to, uint32_t step) { g_.product(m.number, size_t(in.at) * 4, size_t(in.step) * 4, n, size_t(to) * 4, size_t(step) * 4); }

    Gpu& g_; LinearShape shape_; int most_; Places at_; FloatSteps float_; DeltaSteps delta_;
    std::vector<Layer> layers_; std::vector<State> free_;
};

}  // namespace mk
