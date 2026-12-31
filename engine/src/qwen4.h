// Qwen4 text model: 30 gated delta-net layers, 10 block-sparse attention layers, four residual streams, 256-expert MoE,
// a hashed n-gram table, and a look-ahead layer that guesses tokens.
#pragma once
#include "block_memory.h"
#include "reading.h"

namespace mk {

struct Config {
    int dim, layers, streams, lowrank;
    int heads, kv_heads, head_dim, rot;          // attention; rot = rotated pairs
    int ix_heads, ix_dim, ix_budget, block;      // block index
    int lin_k_heads, lin_v_heads, lin_dim, lin_conv;
    int experts, top_k, ff;
    int ple_layer, ngram, ngram_heads, ple_dim;
    int64_t ple_eos;
    float eps; double rope_theta;
    std::vector<char> linear;  // per layer; the look-ahead layer comes last, when there is one
};

// What the look-ahead layer needs besides its attention memory, which is kept with the other layers'.
struct Ahead {
    Buffer h;            // row 0: the main model's residual streams after the last accepted token; then those of the latest forward()
    int held = 0;        // rows after the first
    bool ready = false;
    Buffer res, kv;      // of the guesses being made: residual streams of the latest one, keys and values of all
    uint16_t scale[2 * 16 * 4];
};

// Everything the model remembers about one conversation.
struct Qwen4State : BlockState {
    struct Linear {
        Buffer S; int64_t base = 0;                    // S: before token group `base`, which no step back can undo
        Buffer k, delta; std::vector<float> decay;     // the updates of the latest two groups: [head][group & 1][token]
        Buffer conv; int held = 0;                     // recent inputs of the short convolution
    };
    std::vector<Linear> lin; Idle rest;  // rest: in place of the buffers of `lin`, which are not there while the card has the conversation
    Buffer ple; int ple_held = 0;  // recent inputs of the n-gram convolution
    std::unique_ptr<Ahead> ahead;
    bool lost = false;  // it was on the graphics card when a pass there broke off: what is here is older than its tokens
    int early = 0;  // so many of `fresh` are accepted already, as the card takes few at a time: none of them can be rejected
    bool again = false;  // the rest of `fresh` was taken back: see Qwen4::step_aside()
    std::shared_ptr<char> alive = std::make_shared<char>();  // gone with the state: see Qwen4::OnCard
};

class Qwen4 : public BlockModel {
public:
    explicit Qwen4(const Options& o); ~Qwen4() { ngram_wait(); }
    std::unique_ptr<State> new_state(const std::string& kv_path, const Vault& v) override;
    uint64_t state_bytes() const override;
    void forward(State& s, const int* tokens, int n, float* logits, int n_logits) override;
    void accept(State& s, int n) override;
    bool forward_asking(State& s, const int* tokens, int n, float* logits, const std::vector<std::vector<int>>& asides, float* answers) override;
    void save(State& s, const std::string& file, const Vault& v) override;
    void load(State& s, const std::string& file, const Vault& v) override;
    bool can_guess() const override { return ahead_; }
    int sees() const override { return c.dim; }
    uint64_t card_work() const override;
    int card_layers() const override { return card_pass_ ? c.layers : 0; }
    int open_on_card() const;   // places there that experts may lie in now, of those that card_experts and card_lent count
    int reads_on_card() const;  // tokens that it takes at a time layer by layer, 0: it does not
    bool guess(State& s, int i, int token, Guess& g) override;
    void stretch(State& s, int64_t len, uint64_t seed) override { if (!s.fresh.empty()) accept(s, (int)s.fresh.size()); leave(s); BlockModel::stretch(s, len, seed); }
    Config c;
    Reading reading;

private:
    void check_shapes() const;  // throws unless the matrices have the shapes that the numbers in the model file call for
    struct Mix { const float* norm; QMat down, up; };
    struct Layer {
        Mix attn_mix, ffn_mix;
        QMat qkvz, ba, out; const float *a, *dt, *norm, *conv;  // linear
        QMat q, k, v, o, ixq, ixk; const float *qn, *kn, *ixqn, *ixkn;            // attention
        MoeLayer moe;
    };
    enum { S_RES = S_BLOCK_FIRST, S_XN, S_LO, S_GATE, S_CUR, S_INJ, S_Y, S_QKVZ, S_BA, S_QKV, S_K, S_QH, S_V, S_DELTA, S_OUT, S_LIN, S_ATTN_Q, S_ATTN_QH, S_ATTN_K, S_ATTN_V, S_IXQ, S_IXK,
           S_PLE, S_PK, S_PV, S_PQ, S_PG, S_PN, S_X, S_BINJ, S_AIN, S_ARES, S_QLO };
    struct Sum { const float *y, *inject; };  // a layer's result and how much of it each stream takes up
    void take_up(float* res, const Sum& add, int i) const { if (add.y) K.add_scaled(res + size_t(i) * c.dim, add.y + size_t(i / c.streams) * c.dim, add.inject[i], c.dim); }  // i: token * streams + stream
    void add_streams(float* res, const Sum& add, int n);
    void mix(const Mix& m, float* res, int n, float* cur, float* inject, std::vector<float>* usual = nullptr, const Sum& add = {}, const std::function<void()>& own = [] {});
    void mix_guess(int layer, float* res, int n, float* cur, const Sum& add);
    void linear(Qwen4State& s, int il, int64_t P, const float* x, int n, float* y);
    void attention(Qwen4State& s, int il, int64_t P, const float* x, int n, float* y);
    template <class Each, class... More> void remember(Qwen4State& s, int il, int64_t P, const float* x, int n, const int8_t** at, std::vector<int8_t*>& fresh, int extra, const Each& each, const More&... more);
    void remember(Qwen4State& s, int il, int64_t P, const float* x, int n, const int8_t** at, std::vector<int8_t*>& fresh);
    Look looker(const float* qh, float* o) const;
    void index_query(const float* iq, const Layer& L, int64_t pos, int8_t* qi, float* qs) const;  // iq, qi: [head][dim], qs: [head]
    void place(float* key, int64_t block) const override;
    void settle_all(State& s, int64_t was) override;
    void query(const Layer& L, int64_t pos, const float* q, float* qh) const;
    void key_scores(const float* qh, const Seen* z, int a, int e, float* p, bool skip_late) const;
    void value_mix(const Seen* z, int m, float* p, int h0, int nh, float* out) const;
    void attend(const float* qh, const std::vector<Seen>* z, int n, float* p, float* out) const;
    void ahead_input(const int* tokens, int n, const std::function<const float*(int)>& h, float* res);
    void ahead_store(Qwen4State& s, const int* tokens, int64_t P, const float* all, int n);
    void ngram_rows(const Qwen4State& s, const int* tokens, int at, int n, std::vector<uint64_t>& rows) const;
    void ngram_start(const Qwen4State& s, const int* tokens, int n);
    const float* ngram_embed(const Qwen4State& s, const int* tokens, int at, int n);  // [n][ple_dim]
    void ple(Qwen4State& s, const int* tokens, int at, int n, float* res);
    void make(Qwen4State::Linear& l) const;  // its buffers
    void settle(Qwen4State::Linear& l, int drop) const;
    void fold(Qwen4State::Linear& l, int h, int64_t len) const;  // takes the groups that are complete within `len` tokens into the matrix of head h; then base is len / kGroup
    void settle_ple(Qwen4State& s, int drop) const;
    // Pictures: a token of one stands at a time, a row and a column; all of its tokens share the time. The attention memory only counts
    // tokens, so rope() finds out what a count means, from where the pictures of the conversation at hand are.
    struct Span { int64_t from, time; int size; std::vector<std::pair<int, int>> cell; };  // tokens still remembered: count and time of the first; how much time passes; row and column of each
    std::vector<Span> spans_;
    void locate(const Qwen4State& s);
    void rope(int64_t count, float* cs, float* sn) const;
    void turn(int64_t pos, float* cs, float* sn) const;

    // Whole passes on the graphics card: qwen4_card.cpp
    void pass(Qwen4State& s, const int* tokens, int n, float* logits, int n_logits, bool there, const std::vector<std::vector<int>>& asides = {}, float* answers = nullptr);  // there: on the card, at most kUndo tokens or reads_on_card()
    struct OnCard; struct Drop { void operator()(OnCard* p) const; }; std::unique_ptr<OnCard, Drop> card_pass_;  // null: there is no card, or too little room on it
    void settle_on_card();
    bool holds(const State& s) const;
    void step_aside(Qwen4State& s);  // the same with tokens that can still be rejected: they are taken back, and accept() computes those that stay again
    void lose(Qwen4State& s, const char* why);  // why: null unless it is the card that failed
    static void whole(const Qwen4State& s) { if (s.lost) throw std::runtime_error("the conversation was lost with a pass on the graphics card"); }
    void leave(State& s);  // what the card has of this conversation comes back; all of its tokens are accepted
    std::function<void(int layer, int slot, uint8_t* to)> blocks(Qwen4State& s);
    void forward_on_card(Qwen4State& s, const int* tokens, int n, float* logits, int n_logits);
    void read_on_card(Qwen4State& s, const int* tokens, int n, const float* embed, const float* hashed, float* logits, int n_logits);  // more than kUndo
    void take_blocks(Qwen4State& s, int n);
    void take_block(Qwen4State& s, int l, int rank, const uint8_t* b, const uint8_t* key);
    bool guess_on_card(Qwen4State& s, int i, int token, Guess& g);

    MoeRule rule_;
    std::vector<Layer> L_; std::vector<std::vector<float>> gates_;  // gates_: by layer, those of the mix before the experts lately
    Mix head_mix_, ahead_mix_;
    bool ahead_ = false; QMat ahead_in_; const float *ahead_en_ = nullptr, *ahead_hn_ = nullptr;
    QMat ple_key_, ple_value_;
    const float *ple_nk_, *ple_nq_, *ple_nc_, *ple_conv_;
    std::vector<int64_t> ple_mul_, ple_off_, ple_size_;
    std::vector<uint64_t> ngram_ids_; std::vector<uint8_t> ngram_raw_; std::vector<std::atomic<int>> ngram_got_; int ngram_n_ = 0; void ngram_wait() { for (auto& g : ngram_got_) ws->io().wait(g, 0); }  // reads under way; left over if a call failed half-way
    std::vector<float> rope_lo_, rope_hi_;
    std::vector<int> lin_index_, attn_index_;
};

}  // namespace mk
