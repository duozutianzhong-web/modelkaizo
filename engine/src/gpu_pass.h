// A pass of Qwen4 on the graphics card, from the embedded tokens to the logits, as one list (gpu_run.h). All that is computed there has
// the bits of the scalar kernels. The engine sends the rows of the two tables and gets the logits and what the
// attention memory has to keep on disk. The look-ahead layer, if the model has one, remembers the tokens of each pass and then guesses more.
#pragma once
#include "gpu_ahead.h"
#include "gpu_attention.h"
#include "gpu_linear.h"
#include "gpu_mix.h"
#include "gpu_ngram.h"
#include "gpu_run.h"
#include "qwen4.h"

namespace mk {

// The experts' own part of a pass. Places are in words of the room for vectors, rows of n tokens follow each other.
struct GpuExperts {
    virtual ~GpuExperts() = default;
    // Adds the steps that look for the chosen ones, [n][2 * top_k] as in GpuMix::Places::picks, and stop the pass at `stage` if one is missing; x: their input as floats, record: as put_input() makes it
    virtual void look(int layer, uint32_t stage, uint32_t picks, int n, uint32_t x, uint32_t record) = 0;
    virtual void supply(int layer, const GpuRun::Report& r) = 0;
    virtual void compute(int layer, uint32_t picks, uint32_t record, int n, uint32_t outs) = 0;  // outs: [n][top_k][dim], ranks as in picks
    // For GpuPass::read(), between lists. bring(): the experts that the first of these n tokens chose, picks as above, will all be there for compute() without look(); returns how many
    // tokens that are, 0: it cannot. count(): that is what all tokens chose; done() makes use of it. expect(): this layer is next, so what it is likely to need can be read while the card computes.
    virtual int bring(int /*layer*/, const uint32_t* /*picks*/, int /*n*/) { return 0; }
    virtual void count(int /*layer*/, const uint32_t* /*picks*/, int /*n*/) {}
    virtual void expect(int /*layer*/) {}
    virtual void lend(const GpuAttention::Used& /*used*/) {}  // see GpuAttention::settle(), if the attention memory lies where experts do
    virtual void done(int /*tokens*/, bool /*whole*/) {}  // after each pass and each guess; whole: it was not broken off
};

class GpuPass {
public:
    // words: how much of the room for vectors is taken from its beginning, by the report and by the experts' tables. slots: blocks that the attention memory can have; places: of these on the card, by layer
    struct Size { int most; uint32_t words; int slots, places; };
    GpuPass(Gpu& g, const Config& c, const WeightStore& ws, const Size& s, GpuExperts& experts);
    // Of the card's memory, as if it was empty but for the matrices that are there already; the way there and back takes as much of the PC's as the room for vectors, twice.
    static uint64_t bytes(const Config& c, const WeightStore& ws, const Size& s);
    static uint64_t remembers(const Gpu& g, const Config& c, const Size& s);  // the part of it that is the attention memory
    void settle(std::optional<Gpu::Block> at = {});  // before anything else but widen(): there lies the attention memory, and as long as a conversation does not need it, experts, see GpuExperts::lend(). Without that it takes room of its own
    static uint64_t for_blocks(const Config& c, const Size& s);  // what that room takes besides 32 MB: the part that grows with the conversation, and 10 MB, as the rest is less than 42
    struct Tokens {
        int64_t P, mem; int n, logits;           // tokens before these, all and in the attention memory; how many; of how many of the last ones the logits are wanted
        const float *embed, *ngram;              // [n][dim], [n][ple_dim]
        const int32_t* slots;                    // of the blocks that they go to, from mem / 4 on
    };
    using Read = std::function<void(int layer, int slot, uint8_t* to)>;
    // Between lists: a conversation comes to the card, all of whose tokens are accepted; then what passes there have changed goes back into it, but for the blocks
    // that they completed and their index keys, which the caller has to have taken over after each. Pictures are not supported yet.
    void open(const Qwen4State& s);
    void close(Qwen4State& s);
    int run(const Tokens& t, const Read& block);  // block: reads one of the attention memory. Returns how many lists it took
    // Many tokens, layer by layer: each layer takes all of them in slices of Size::most before the next one begins, so that an expert comes once for all of them. Experts and linear layers
    // take kTogether slices as one, so that they read fewer weights. Between the layers what
    // belongs to the tokens waits on the card. The bits are those of run(), slice by slice, the first one shorter if need be, and only the last slice can be taken back.
    struct Long {
        Tokens tokens; float* logits;                                                                              // n up to wide(); logits: [tokens.logits][rows of the head]
        std::function<void(int attention, int i, const uint8_t* block, const uint8_t* record)> done;               // the i-th block that they complete, as block() and GpuAttention::record(). Before anybody asks for it
        std::function<void(int attention, int token, const std::vector<int>& slots)> looked;                      // the blocks a token chose, if there were more
        std::function<void(double part)> between;                                                                  // after each layer; may throw
    };
    void read(const Long& t, const Read& block);
    void widen(int tokens, bool own = true);  // makes room for so many, once; or not its own, but what Gpu::lends() gives while it reads
    size_t waiting() const;  // bytes on the card that each of them needs
    int wide() const { return wide_; }
    // What the look-ahead layer expects after a token that follows the P there are, be they from run() or guesses themselves. Each guess stands in the attention memory
    // where the next run() puts its tokens: that one begins at the first guess or before. In a layer that looks at all blocks there are, the logits are those of
    // Qwen4::guess(); beyond that, a block that guesses complete is chosen like any other, while it always looks at its own.
    struct Guess {
        int64_t P, mem; const float* embed; const int32_t* slot;  // as in Tokens, for one token
        std::vector<std::pair<int, int>> rows;                    // groups of rows of the head [first, end): logits() has theirs one after the other
    };
    int guess(const Guess& t, const Read& block);
    const float* logits() const { return reinterpret_cast<const float*>(g_.back() + size_t(logits_) * 4); }   // [logits][rows of the head]
    GpuAttention& attention() { return attention_; }
    GpuShare& share(bool many = false) { return many ? long_.share : run_.share; }  // of the stages; many: of read()
    // Of the pass before, until the next list: the i-th block that its tokens complete, as GpuAttention::Read has it, and its index key, as GpuAttention::record(). choice() of the
    // attention there knows which blocks a token looked at, if there are more than that.
    const uint8_t* block(int attention, int i) const { return g_.back() + size_t(blocks_) * 4 + (size_t(attention) * kDone + i) * GpuAttention::kBlock; }
    bool chose(int64_t mem) const { return mem / 4 > c_.ix_budget / 4; }  // whether a token after which so many are remembered had a choice
    bool ahead() const { return ahead_ != nullptr; }  // whether the model has the layer for guesses

private:
    static constexpr int kDone = GpuAttention::kTokens / 4;  // blocks that a pass can complete
    struct Input { uint32_t at, step; };
    struct Matrix { int at; Fmt fmt; int nr, nc, pad; };
    struct Layer { int linear = -1, attention = -1; LinearLayers::Mix before, after; Matrix q, k, v, o, ixq, ixk; GpuMix::Moe moe; };
    static LinearShape shape(const Config& c) { LinearShape s{c.dim, c.streams, c.lowrank, {}, c.eps}; s.rule.key_heads = c.lin_k_heads; s.rule.heads = c.lin_v_heads; s.rule.dim = c.lin_dim; return s; }
    static GpuNgram::Source source(const Config& c, const WeightStore& ws);
    static std::vector<float> angles(const Config& c, int n, double step);
    Matrix put(const QMat& m) { return {g_.put(m), m.fmt, m.nr, m.nc, m.pad}; }
    void product(const Matrix& m, uint32_t x, uint32_t record, int n, uint32_t to, int first = 0, int end = INT_MAX) { const bool f = Gpu::floats(m.fmt); g_.product(m.at, size_t(f ? x : record) * 4, f ? size_t(m.nc) * 4 : Gpu::input_bytes(m.fmt, m.nc), n, size_t(to) * 4, size_t(m.nr) * 4, first, end); }
    static LinearLayers::Host host(const Qwen4State::Linear& l, int64_t* base) { return {{l.S.as<float>(), l.k.as<float>(), l.delta.as<float>(), const_cast<float*>(l.decay.data())}, l.conv.as<float>(), base}; }
    void attend(const Layer& L, int n, uint32_t y, bool asks);  // a layer of attention up to its choice of blocks: all that needs only the new tokens. asks: not just remembers them
    void add(int l, int64_t P, int n, uint32_t y, int done, const Read& block);
    void attended(const Layer& L, int n);  // and from there to the input of the experts
    void hash(int l, int64_t P, int n);    // the n-gram layer before layer l, whose rows are there
    void last(int64_t P, int n, int logits);  // after all layers, and the memory of the look-ahead layer but for its attention
    // What waits on the card for a token of read(), in this order, with its place in the room for vectors.
    struct Kept { uint32_t at, words; }; std::vector<Kept> kept() const; enum { RES, INJECT, RECORD, PICKS, LOW, SHARE, BETWEEN, EMBED = BETWEEN, HASHED, MADE };
    void keep(int what, int token, int n, bool out, uint32_t to = 0, int times = 1);
    size_t back_each() const { return kDone * (GpuAttention::kBlock + GpuAttention::kRecord) + size_t(size_.most) * (2 * c_.top_k + c_.ix_budget / 4) * 4; }  // that a slice of a layer sends back: blocks, records, picks, choices
    static constexpr int kTogether = 4;
    static constexpr int kSlices = 128;  // in a list, so that these have room where the logits come back
    int wide_ = 0, keep_; std::vector<Gpu::Block> waits_; GpuRun long_;
    int finish(int n);  // 0: a guess, whose only token does not stay
    int n_ = 1;  // tokens of the pass before: what was measured with one of them says little about the time of 16, see GpuShare
    Gpu& g_; const Config c_; const Size size_; GpuExperts& experts_; GpuRun run_;
    LinearLayers linear_; GpuMix mix_; GpuAttention attention_; GpuNgram ngram_; FloatSteps float_; std::unique_ptr<GpuAhead> ahead_;
    std::vector<Layer> layers_; LinearLayers::Mix last_, guess_; Matrix head_;
    LinearLayers::State state_; Gpu::Block history_;  // of the conversation at hand
    uint32_t record_, q_, k_, v_, ixq_, ixk_, o_, outs_, logits_, rows_, embed_ = 0, joined_ = 0, blocks_;
};

}  // namespace mk
