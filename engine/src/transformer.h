// The common transformer: attention over all earlier tokens (or a sliding window), a gated delta net, Mamba-2
// or a short convolution, followed by a feed-forward part or a mixture of experts. Which of the variations a model uses is read from its file.
#pragma once
#include <cstring>
#include "block_drafter.h"
#include "delta_net.h"
#include "gpu_layers.h"
#include "model.h"
#include "reading.h"

namespace mk {

struct Drafter;

struct TransformerState : State {
    std::vector<Buffer> k, v;      // by layer: [kv head][ring][length] half floats (compressed attention has no v); the slot of a token is its position modulo the ring
    std::vector<int64_t> ring;
    std::vector<DeltaState> lin;   // of the layers that are delta nets
    std::vector<Recent> conv;      // of the layers that are short convolutions
    File file; std::unique_ptr<Units> units; int64_t stored = 0, slots = 0;  // the same on disk, one record per token, in a ring of `slots`; tokens before `stored` are there
    struct Part {  // of k and v, what one head has: most conversations never fill it, and until then it holds experts
        Lent rest; uint8_t* at; size_t each; int64_t ring;
        void claim(int64_t tokens, bool over) {
            const auto w = rest.store.lock(); const size_t had = rest.next; if (!w || had == rest.in.size()) return;
            const auto lies = [&](size_t i) { return i < rest.in.size() ? size_t(w->slot_memory(rest.in[i]) - at) : each * ring; }; const size_t from = lies(had);
            rest.claim(at + std::min((int64_t)align_up(tokens, 8), ring) * each, over); if (rest.next > had && !over) std::memset(at + from, 0, lies(rest.next) - from);  // the kernels read eight tokens at once, and what is no token yet must be a number
        }
    };
    std::vector<Part> parts;
    void reach(int64_t tokens, bool over = false) { for (auto& p : parts) p.claim(tokens, over); }  // so many will be there
    ~TransformerState() override { reach(INT64_MAX / 2, true); }
    std::shared_ptr<char> alive = std::make_shared<char>();  // for the graphics card, which may have some of it
    bool midway = false;           // a pass has ended in the middle, and what the recurrent layers know, or what a long one has written over, cannot be taken back
    std::vector<float> late, last, drafted;  // for guessing: the final vectors of the latest pass, that of the last accepted token, and what the guess before this one leaves to the next
    BlockGuess block;              // see block_drafter.h
    std::vector<uint32_t> sums;    // the checksum of every record there, as the file has no seals and noise would be computed with unnoticed
};

class Transformer : public Model {
public:
    explicit Transformer(const Options& o);
    static const std::vector<std::string>& architectures();
    // Whether a small model that guesses is worth its RAM: with little room for experts each of them is worth more. weights: all others, of which the card takes what it can.
    static bool room_to_guess(uint64_t ram, uint64_t besides, uint64_t weights, uint64_t card, uint64_t experts) { return !experts || ram > besides + weights - std::min(weights, card) + experts / 6; }
    std::unique_ptr<State> new_state(const std::string& kv_path, const Vault& v) override;
    std::vector<Memory> memory_files(uint64_t) const override { if (!record_) return {}; return {{".kv", (size_t)record_}}; }
    uint64_t state_bytes() const override;
    void forward(State& s, const int* tokens, int n, float* logits, int n_logits) override;
    void accept(State& s, int n) override;
    int card_layers() const override; bool card_guesses() const override;
    bool card_reads() const;  // whether it can take a long text there although not all experts have a place; the clock decides, see reading.h
    Reading reading;
    bool keeps_all(bool in_pass) const override { return !in_pass || !recurrent_; }
    uint64_t card_work() const override;
    bool card_carries() const override;
    std::vector<uint64_t> card_beside() const override;
    void save(State& s, const std::string& file, const Vault& v) override;
    void load(State& s, const std::string& file, const Vault& v) override;
    bool can_guess() const override { return draft_ || block_; }
    bool guess(State& s, int i, int token, Guess& g) override;  // see drafter.h

protected:
    Transformer(const Options& o, std::nullptr_t) : Model(o) {}  // for models that share only the attention memory
    struct Layer {
        QMat q, k, v, qkv, o, gate, up, down; MoeLayer moe;
        QMat qa, qup, kva, kup, vup; const float *qan, *kvan;  // compressed attention: down and up projections
        const float *an, *pan, *fn, *pfn;                 // norms before and after attention and feed-forward; null = none
        struct { QMat in, ga, gb, ba, beta, fa, fb; DeltaLayer w; const float *bias, *skip; } net;  // delta net; ga, fa: the first of two factors if there is a second one; the last two are for Mamba-2: of the convolution, and how much of its output bypasses the matrices
        const float *qn, *kn, *qb, *kb, *vb, *ob, *qkvb;  // norms and biases of queries, keys, values, output
        const float* sinks;        // for each head: a score that competes with the tokens' but brings nothing
        QMat og;                   // decides from the input how much of the output passes, element by element
        int heads, kv_heads, key, value;  // the last two: length of what is remembered per head
        enum { Attention, Delta, Conv, Mamba, Nothing } sort; int slot;  // what comes before the feed-forward part; its place among those of its sort
        QMat low, high; const float *upb, *downb;  // experts that work on shorter vectors: there and back; biases of the feed-forward part
        QMat into; const float* taps;     // short convolution: makes two gates and the input from a token; weights, [channel][reach]
        bool shared_memory = true;        // whether others look at its keys and values
        int from;                         // the layer whose keys and values it looks at: itself or an earlier one
        const float *router, *en, *pen, *pdn;  // experts beside a feed-forward part: norms before the choice and the experts, after the experts and the other part
        QMat lgate, lproj; const float* lpn;   // brings in the layer's own embedding of the token
        float scale;                           // of everything, at the end of the layer
        bool full_norm, local, rotate, experts, by_head, paired, open;  // open: all tokens of a pass see each other; by_head: og has one gate per head; paired: every query comes with a gate for what it gathers
    };
    void join_drafter(); std::shared_ptr<const Drafter> draft_;  // its layers stand in L_ behind those of the model
    // The guesser of block_drafter.h; its layers stand there as well, with a memory of their own.
    void join_block(); std::shared_ptr<const BlockDrafter> block_;
    void read_block(TransformerState& s, int l, int64_t P, const float* x, int n);
    void remember_block(TransformerState& s, int j, int64_t P, const float* x, int n);
    void turn_block(float* x, int64_t pos) const;
    void fill_block(TransformerState& s, int token);
    bool guess_block(TransformerState& s, int i, int token, Guess& g);
    void check_shapes() const;  // throws unless the matrices have the shapes that the numbers in the model file call for
    enum { S_X = S_FIRST, S_N, S_Y, S_MID, S_QX, S_KX, S_VX, S_QKV, S_O, S_THREAD, S_GATE, S_UP, S_SIDE, S_ROUTE, S_OWN, S_ROWS, S_BP, S_LOW, S_CONV, S_KEY, S_QUERY, S_HEAD, S_SHORT, S_SHORTY, S_TAP, S_TAPS, S_LAST };
    int64_t window(const Layer& L) const { return L.local ? std::min<int64_t>(window_, capacity_) : capacity_; }
    uint64_t remembered(int l) const { const Layer& L = L_[l]; return L.from != l ? 0 : uint64_t(L.kv_heads) * (L.key + (latent_ ? 0 : L.value)) * 2; }  // bytes per token
    // A layer works through a pass in parts of kChunk, so its memory needs no room for all tokens of a pass, unless somebody else looks at it afterwards. A pass that ends in the middle has then
    // written over what came before: midway.
    static constexpr int kPart = kChunk + kUndo;
    int64_t ring(const Layer& L) const { return (int64_t)align_up(window(L) + (L.shared_memory ? opt.max_batch : std::min(opt.max_batch, kPart)), 64); }
    bool overwrites(const TransformerState& s, int64_t len) const { return len > *std::min_element(s.ring.begin(), s.ring.end()); }
    float sharpness(int64_t pos) const;  // what the queries of the token at pos are multiplied by
    struct Rope { int dims; std::vector<double> freq; std::vector<float> at; };  // at: angles of the tokens under way, [token][cos, sin]
    const float* angles(const Layer& L, int64_t t) const { const Rope& r = rope_[L.local]; return &r.at[size_t(t) * r.dims]; }  // t: counted from the first token of the pass
    void rotate(float* x, int half, const float* angles) const;
    void attention(TransformerState& s, int il, int64_t P, const float* x, int n, float* y);
    void latent_attention(TransformerState& s, int il, int64_t P, const float* x, int n, float* y);
    void mamba(TransformerState& s, int il, int64_t P, const float* x, int n, float* y);
    void convolution(TransformerState& s, int il, const float* x, int n, float* y);
    void linear(TransformerState& s, int il, int64_t P, const float* x, int n, float* y);
    // One layer of a gated delta net: [n][heads * dim] to out, given the products of its input with the layer's matrices.
    void delta_net(const DeltaRule& r, const DeltaLayer& L, DeltaState& s, int64_t P, int n, const DeltaInput& in, float* out);
    std::vector<float> planes(const std::vector<std::string>& names) const;  // weights of short convolutions, [channel][4], as four planes
    // Changes the scores of one query, of token t and head h, before the softmax: r[i] belongs to the token n - 1 - i earlier; returns the score of looking at nothing.
    using Adjust = std::function<float(int t, int h, float* r, int n)>;
    void look(const TransformerState& s, int il, int64_t P, const float* q, int n, float* o, const Adjust& adjust = {});
    void own_embeddings(const uint64_t* tokens, const float* x, int n, float* out);
    void feed_forward(const Layer& L, const float* x, int n, float* y);
    void records(TransformerState& s, int64_t a, int64_t b, bool write, bool known = false);
    // On the graphics card (transformer_card.cpp): layers whose matrices are all there run there whole, but for their experts.
    struct OnCard; struct Drop { void operator()(OnCard* p) const; }; std::unique_ptr<OnCard, Drop> on_card_;  // null: only products are computed there
    GpuLayers::Shape card_shape() const;
    bool card_knows(int l) const;  // whether the card has the steps for this layer; asked before the weights are there
    int with_experts_ = 0;  // so many tokens at most are computed from beginning to end on the card, with the experts
    bool card_knows_experts() const;  // of all layers
    int64_t card_ring(const Layer& L) const; void settle_on_card(); void guesser_on_card(OnCard& o, uint64_t ground); bool guess_on_card(TransformerState& s, const float* in, float* normed, float* angles[2]); const QMat* guess_head() const;
    void card_meets(TransformerState& s, int n);  // at the start of a pass: it gets what it lacks of this conversation, and n more tokens get their room
    // Computes layers from l on if they are there, and returns the first one that is left to do. That one's part before the experts may be done already: half; its feed-forward part is then in `side`. read: for more tokens than with_experts_, the experts too: all tokens go through a layer before the next one begins, see gpu_long.h. made: the logits too.
    int run_on_card(TransformerState& s, int l, int n, float* x, const float* own, float* side, float* logits, int n_logits, bool& half, bool& made, bool read = false);
    void has_read(int n);  // after a pass of n tokens with `read`, also if it was broken off
    bool recurrent_ = false;
    int64_t slots() const { return (int64_t)align_up(capacity_ + std::max<int64_t>(full_batch_, capacity_ / 4), 64); }  // in the file: some more than are needed, so that earlier states can still be loaded

    int dim_, layers_, heads_, hd_, vd_, latent_, ff_; bool pairs_, gelu_, erf_, square_, norm_last_, embed_norm_, norm_values_; float eps_, post_eps_; int own_ = 0;  // own_: length of the embeddings that each layer has of its own
    float embed_scale_ = 1, residual_scale_ = 1, logit_scale_ = 1, attn_scale_, attn_cap_ = 0, final_cap_ = 0, rope_mag_ = 1, temper_ = 0;
    int64_t window_ = 0, capacity_, temper_len_ = 1; uint64_t record_ = 0;
    Rope rope_[2];             // of layers that see everything and of those with a window
    std::vector<float> ones_;  // the weight of norms that have none
    std::vector<Layer> L_; const float* out_norm_ = nullptr; MoeRule rule_{}; DeltaRule net_{}; int reach_ = 0;  // how many earlier tokens the short convolutions read
    std::vector<std::pair<int, int>> pasts_;  // width and reach of every short convolution
    std::vector<std::unique_ptr<std::vector<float>>> made_;  // vectors that the file has in another form
    QMat own_proj_; std::vector<float> own_norm_;
};

}  // namespace mk
