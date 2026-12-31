// Layers of the common transformer (transformer.h) on the graphics card, as one list (gpu_run.h): attention over all earlier tokens or a window of them,
// and the gated feed-forward part. What goes in and comes back are the vectors between the layers, and what the new tokens leave in the attention memory: the
// processor's copy stays whole, so either side can go on at any time. All that is computed has the bits of the scalar kernels.
#pragma once
#include <functional>
#include <optional>
#include <vector>

#include "gpu.h"
#include "gpu_long.h"
#include "gpu_products.h"
#include "gpu_run.h"

namespace mk {

class GpuLayers {
public:
    static constexpr int kTokens = 64;  // at once
    static constexpr uint32_t kNone = ~0u;
    static constexpr int kReaders = 16;  // queries that share one reading of the attention memory, at most
    struct Matrix { int at = -1; Fmt fmt{}; int nr = 0, nc = 0, pad = 0; explicit operator bool() const { return at >= 0; } };
    // Weights of norms and biases: words from the beginning of the layer's own room on, or kNone. keys, values: the same for the attention memory, [head][ring][length] half floats; ring here, `home` in RAM.
    struct Layer {
        Matrix q, k, v, qkv, o, pass, gate, up, down, own_gate, own, router; Gpu::Block room{-1, 0}; uint64_t bytes = 0;  // of the room
       
        uint32_t before = kNone, after = kNone, ffn_before = kNone, ffn_after = kNone, q_norm = kNone, k_norm = kNone, v_norm = kNone, q_bias = kNone, k_bias = kNone, v_bias = kNone, bias = kNone, sinks = kNone, own_after = kNone, route_norm = kNone, expert_norm = kNone, expert_after = kNone, sum_after = kNone, factor = kNone, tilt = kNone, gate_bias = kNone, up_bias = kNone, down_bias = kNone, keys = 0, values = 0;
        int heads = 0, kv_heads = 0, len = 0, from = 0, rope = 0; uint32_t ring = 0, home = 0, window = 0; float scale = 1;
        bool rotate = false, feeds = false, aside = false, experts = false;  // feeds: there is a feed-forward part; aside: whose result is not added at once, as that of the experts belongs to it; experts: a run has them if Tokens::experts
    };
    struct Shape {
        int dim, layers, own = 0, dims[2] = {0, 0}; bool pairs = false, gelu = false; float eps = 0, after_eps = 0, by = 1; uint64_t seen = 0;  // own: length of the embeddings that each layer has; dims: of the two rotations; seen: the most scores that one token needs
        int q = 0, kv = 0, inner = 0, pads = 0; uint64_t record = 0; int experts = 0, top = 0, ff = 0; bool shifted = false, shares = true; float share = 1;  // the largest matrix of queries, of keys, of the feed-forward part; of any input with its padding; bytes that a token leaves in the attention memory; of the experts, 0: none here; see Model::MoeRule
    };
    static uint64_t bytes(const Shape& s) { return places(s).end * 4; }  // of the room for vectors
    bool fits(int logits) const { return logits <= kTokens && uint64_t(logits) * uint64_t(end.head.nr) <= at_.scores; }  // whether one run can make so many
    GpuLayers(Gpu& g, const Shape& s);

    std::vector<Layer> layer;
    static constexpr int kFew = 16;  // tokens at once that the places for experts are sure to be enough for
    void take_experts(WeightStore& ws, uint64_t bytes, ThreadPool* pool, uint64_t ground, uint64_t besides);  // with so much of the card's memory; throws GpuError if that is too little. ground, besides: see CardExperts
    std::unique_ptr<CardExperts> store; std::unique_ptr<LongExperts> many;  // or null
    struct Tokens {
        int64_t P; int n; float* x;             // tokens before these; [n][dim], in and out
        const float *angles[2] = {}, *scale = nullptr;  // [n][dims], [n]
        const float* own = nullptr;                             // [n][layers][own]
        bool experts = false; float *aside = nullptr; int logits = 0; float* to = nullptr; uint32_t* picks = nullptr;  // aside: of the last layer, if it has such a part and the experts are left out; picks: which ones it wants then, [n][16] as LongExperts has them, or null; of how many of the last tokens the logits are wanted: then x does not come back
    };
    struct End { Matrix head; Gpu::Block norm; } end;  // what makes logits of the vectors
    using Memory = std::function<uint8_t*(int layer, bool values)>;  // the processor's, as it lies there
    void reach(Gpu::Block ground, int64_t tokens);  // so many will be in the attention memory; the rest of the rooms, which begin there, can hold experts
    void run(int first, int last, const Tokens& t, const Memory& m);  // layers [first, last), at most kTokens tokens
    // The rest of a layer after run() up to its experts: t.x, aside and picks as that has left them, x goes out. The experts have to be there, see LongExperts::bring().
    void experts(int l, const Tokens& t);
    // For a small model whose layers look at the memory of others: from its input to what its last norm gives, and that times `next`. angles: of place P, before which it looks.
    struct Ends { Matrix in, next; Gpu::Block norm; } ends;
    void guess(int first, const float* x, int64_t P, const float* const* angles, float* normed, float* next);  // layers [first, ...)
    void bring(int l, int64_t from, int64_t to, const Memory& m);     // what the tokens [from, to) left there, to the card

private:
    struct Places { uint32_t res, y, side, in[3], a, b, c, gate, out, angles[2], scale, own, picks, route, record, up, down, ready, outs, score; uint64_t end, scores; };
    static Places places(const Shape& s);
    struct Input { uint32_t floats = kNone, record = kNone; int nc = 0; };
    // Steps that make the input of all these matrices, and then their products.
    using Make = std::function<void(uint32_t to, uint32_t record, int nc)>;
    struct Job { const Matrix* m; uint32_t to; };
    void feed(std::vector<Job> jobs, const Make& make);
    void fit(Gpu::Block room, bool add, uint32_t x, uint32_t bias, uint32_t weight, uint32_t to, uint32_t record, int nc, float eps, float mul);
    void norm(Gpu::Block room, uint32_t x, uint32_t weight, float eps, const std::vector<Job>& jobs);
    void add(const Layer& L, uint32_t bias, uint32_t weight, float mul, uint32_t x);  // to what passes between the layers. It waits for start(), as both are one step then
    void start(const Layer& L, uint32_t weight, std::vector<Job> jobs);  // the products of what passes between the layers, after its norm
    void settle();  // the addition that waits: before anything else that needs it
    void act(int what, uint32_t x, int step_x, uint32_t g, int step_g, int have, const std::vector<Job>& jobs);
    void turn(const Layer& L, uint32_t x, int step, int heads, uint32_t bias, uint32_t weight, uint32_t to, bool store, bool turned);
    void attend(const Layer& L, const Layer& memory);
    void feed_forward(const Layer& L, int l, bool experts);  // experts: they come next
    void moe(const Layer& L, int l);
    void choose(const Layer& L, bool on);     // which experts; on: they come in the same run
    void enter(const Layer& L);               // the input of the experts
    void compute(const Layer& L, int l);      // them, and to the end of the layer
    void finish(const Layer& L, int l);  // adds the latest product, and the layer's own embedding of the token
    void stage(std::function<void()> f) { run_.add({[this, f](uint32_t) { f(); g_.then(); }, {}}); }
    void spans(const Layer& L, int64_t from, int64_t to, const std::function<void(size_t at, size_t home, size_t bytes)>& f) const;  // where these tokens lie in a memory, from its beginning
    struct Owed { Gpu::Block room; uint32_t x, bias, weight; float mul; }; std::optional<Owed> owed_;
    Gpu& g_; const Shape s_; const Places at_; GpuRun run_; int64_t P_ = 0; int n_ = 1, before_ = 1; struct { int norm, act, turn, score, softmax, mix, choose, gather; } do_; std::unique_ptr<ExpertProducts> products_; const PackDir* pack_ = nullptr;
};

}  // namespace mk
