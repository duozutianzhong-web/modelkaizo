// A layer of experts on the graphics card, but for the experts' own products: router and choice, the shared expert, activations, and the
// sum. Every number has the bits that Model::moe gets from the scalar kernels.
// Each method adds steps to the list that the Gpu is making. It sets the then() between its own steps, but none before the first and
// none after the last: what it reads must be finished, and what it writes is so after the next then().
// Once the list has stopped (gpu/float.glsl) none of them changes anything.
//   choose(); then(); shared() and the experts' gate and up; then(); act() for them; then(); their down; then(); sum(); then();
#pragma once
#include "gpu.h"

namespace mk {

class GpuMix {
public:
    static constexpr uint32_t kNone = ~0u;
    struct Shape { int dim, experts, top_k, shared; };  // shared: inner size of the shared expert
    struct Matrix { int at = -1; Fmt fmt{}; int nr = 0, nc = 0; };
    struct Moe { Matrix router, gate, up, down; Gpu::Block sgate; };  // the last four: of the shared expert; sgate: [dim]
    // Where things are in the room for vectors, in words, for n tokens in a row.
    struct Places {
        uint32_t record, step_record;                 // the layer's input as put_input() makes it, with zeros up to nc: for the experts too
        uint32_t picks;                               // [n][2][top_k]: the numbers of a token's experts as uint32, best first; then their weights as floats, in the same order
        uint32_t router, gate, up, low, down, share;  // only within these steps; not to be used by others from choose() to sum()
        uint32_t step_low;                            // words from token to token in low, whatever the layout
        int nc; size_t end;                           // end: bytes, from 0
    };

    GpuMix(Gpu& g, const Shape& s, int most, size_t from = 0);  // for up to `most` tokens at a time. Its places begin at byte `from`; g.work(at().end) or more is needed
    static Places places(const Shape& s, int most, size_t from = 0);
    const Places& at() const { return at_; }
    Matrix put(const QMat& m) { return {g_.put(m), m.fmt, m.nr, m.nc}; }
    Moe put(const QMat& router, const QMat& gate, const QMat& up, const QMat& down, const float* sgate);
    static size_t picks_bytes(const Shape& s, int n) { return size_t(n) * 2 * s.top_k * 4; }  // to bring them back: g.down(at().picks * 4, picks_bytes())

    // x: [n][dim] floats, which at().record has to hold too, as put_input() makes them for at().nc inputs. Leaves picks, and the shared expert half done. 1 step, 3 products, then(), 2 steps
    void choose(const Moe& m, uint32_t x, int n);
    void shared(const Moe& m, int n);  // the rest of the shared expert, beside whatever the experts do. 1 product
    // y [n][dim] = 0 + the shared expert's share + weight * output of each chosen one, in the order of their numbers. outs: [n][top_k][dim], ranks as in picks, or kNone. 1 step
    void sum(int n, uint32_t outs, uint32_t y);
    // silu(gate) * up of `count` vectors of `len` numbers, `step` words apart in both, as inputs for matrices of this layout with nc inputs, input_bytes(f, nc) or `apart` words apart. 1 step
    void act(uint32_t gate, uint32_t up, uint32_t step, int count, int len, Fmt f, int nc, uint32_t to, uint32_t apart = 0);

private:
    void product(const Matrix& m, uint32_t x, int n, uint32_t to);  // of the layer's input
    template <class T> void step(int shader, std::initializer_list<uint32_t> constants, const T& push, size_t groups, int arena = 0) { static_assert(sizeof(T) <= 128); g_.step(shader, constants, arena, &push, sizeof push, uint32_t(groups)); }
    Gpu& g_; const Shape s; const int most_; const Places at_; int act_, route_, weigh_, sum_;
};

}  // namespace mk
