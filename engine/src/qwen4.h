// Qwen4 text model: 30 gated delta-net layers, 10 block-sparse attention layers, four residual streams, 256-expert MoE,
// a hashed n-gram table, and a look-ahead layer that guesses tokens.
#pragma once
#include <algorithm>

#include "block_memory.h"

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
// Memory of the graphics card that belongs to one conversation.
struct CardRoom {
    CardRoom(std::shared_ptr<Gpu> g, uint64_t bytes) : card(std::move(g)), id(card->room(bytes)) {}
    ~CardRoom() { card->leave(id); }
    CardRoom(const CardRoom&) = delete;
    std::shared_ptr<Gpu> card; const int id;
};

struct Qwen4State : BlockState {
    struct Linear {
        Buffer S; int64_t base = 0;                    // S: before token group `base`, which no step back can undo
        Buffer k, delta; std::vector<float> decay;     // the updates of the latest two groups: [head][group & 1][token]
        Buffer conv; int held = 0;                     // recent inputs of the short convolution
    };
    std::vector<Linear> lin; std::unique_ptr<CardRoom> on_card;  // on_card: all but `base` of the layers that are there
    Buffer ple; int ple_held = 0;  // recent inputs of the n-gram convolution
    std::unique_ptr<Ahead> ahead;
};

class Qwen4 : public BlockModel {
public:
    explicit Qwen4(const Options& o);
    std::unique_ptr<State> new_state(const std::string& kv_path, const Vault& v) override;
    uint64_t state_bytes() const override;
    void forward(State& s, const int* tokens, int n, float* logits, int n_logits) override;
    void accept(State& s, int n) override;
    void save(State& s, const std::string& file, const Vault& v) override;
    void load(State& s, const std::string& file, const Vault& v) override;
    bool can_guess() const override { return ahead_; }
    int sees() const override { return c.dim; }
    bool guess(State& s, int i, int token, Guess& g) override;
    Config c;

private:
    void check_shapes() const;  // throws unless the matrices have the shapes that the numbers in the model file call for
    struct Mix { const float* norm; QMat down, up; };
    struct Layer {
        Mix attn_mix, ffn_mix;
        QMat qkvz, ba, out; const float *a, *dt, *norm, *conv;  // linear
        QMat q, k, v, o, ixq, ixk; const float *qn, *kn, *ixqn, *ixkn;            // attention
        MoeLayer moe;
        struct { uint32_t attn_mix, ffn_mix, sgate, conv, a, dt, norm; } at;  // the vectors on the graphics card
    };
    enum { S_RES = S_BLOCK_FIRST, S_XN, S_LO, S_GATE, S_CUR, S_INJ, S_Y, S_QKVZ, S_BA, S_QKV, S_K, S_QH, S_V, S_DELTA, S_OUT, S_LIN, S_ATTN_Q, S_ATTN_QH, S_ATTN_K, S_ATTN_V, S_IXQ, S_IXK,
           S_PLE, S_PK, S_PV, S_PQ, S_PG, S_PN, S_X, S_BINJ, S_AIN, S_ARES, S_QLO, S_SCORES, S_FIRST_GATES };
    struct Sum { const float *y, *inject; };  // a layer's result and how much of it each stream takes up
    void take_up(float* res, const Sum& add, int i) const { if (add.y) K.add_scaled(res + size_t(i) * c.dim, add.y + size_t(i / c.streams) * c.dim, add.inject[i], c.dim); }  // i: token * streams + stream
    void add_streams(float* res, const Sum& add, int n);
    void mix(const Mix& m, float* res, int n, float* cur, float* inject, std::vector<float>* usual = nullptr, const Sum& add = {}, const std::function<void()>& own = [] {});
    void mix_guess(int layer, float* res, int n, float* cur, const Sum& add);
    // Layers on the graphics card: see qwen4_card.cpp. Parts: where the inputs of the experts, the streams, how much of its result each
    // takes up, what the router says and the shared expert's part go to.
    struct Parts { float *x, *res, *inject, *scores, *y; };
    struct Whole { float* res; const Sum* add; float* gates; const Parts* to; };
    struct OnCard; friend struct OnCard;
    static constexpr int kCardChunk = 64, kWidest = 2048;  // kWidest: 64 invocations with 32 numbers each
    bool card_layer(int il) const;
    uint64_t card_bytes() const override;
    bool card_experts() const override { return !steps_.empty() && card_layers() > 0; }
    int card_layers() const override { return (int)std::count(steps_.begin(), steps_.end(), 1); }
    void prepare_card() override;
    void fill_card_vectors();
    void linear_on_card(Qwen4State& st, int il, int64_t P, float* res, int n, const Sum& add, float* gates, const Parts& to);
    void attention_on_card(int il, float* res, int n, const Sum& add, float* inject, const std::vector<std::pair<const QMat*, float*>>& to);
    void attended_on_card(int il, float* res, int n, const float* looked, const float* inject, float* gates, const Parts& to);
    void head_on_card(const float* res, int n, float* logits);
    void fetch_linear(Qwen4State& st, int il, Qwen4State::Linear& to);
    void send_linear(Qwen4State& st, int il, const Qwen4State::Linear& from);
    std::unique_ptr<CardRoom> card_room() const;
    std::vector<char> steps_; std::vector<int> lin_on_card_; std::vector<float> card_vecs_; int card_linear_ = 0; uint32_t card_head_ = 0; bool given_ = false;  // steps_: by layer, whether it is there; lin_on_card_: its place in the state; given_: remember() finds its products made
    void follow(int layer, const float* g) { auto& u = gates_[layer]; const int W = c.dim * c.streams; if (u.empty()) u.assign(g, g + W); else for (int i = 0; i < W; i++) u[i] += 0.1f * (g[i] - u[i]); }

    void linear(Qwen4State& s, int il, int64_t P, const float* x, int n, float* y);
    void attention(Qwen4State& s, int il, int64_t P, const float* x, int n, float* y, const Whole* card = nullptr);
    template <class Each, class... More> void remember(Qwen4State& s, int il, int64_t P, const float* x, int n, const int8_t** at, std::vector<int8_t*>& fresh, int extra, const Each& each, const More&... more);
    void remember(Qwen4State& s, int il, int64_t P, const float* x, int n, const int8_t** at, std::vector<int8_t*>& fresh);
    Look looker(const float* qh, float* o) const;
    void index_query(const float* iq, const Layer& L, int64_t pos, int8_t* qi, float* qs) const;  // iq, qi: [head][dim], qs: [head]
    void place(float* key, int64_t block) const override;
    void settle_all(State& s) override;
    void query(const Layer& L, int64_t pos, const float* q, float* qh) const;
    void key_scores(const float* qh, const Seen* z, int a, int e, float* p, bool skip_late) const;
    void value_mix(const Seen* z, int m, float* p, int h0, int nh, float* out) const;
    void attend(const float* qh, const std::vector<Seen>* z, int n, float* p, float* out) const;
    void ahead_input(const int* tokens, int n, const std::function<const float*(int)>& h, float* res);
    void ahead_store(Qwen4State& s, const int* tokens, int64_t P, const float* all, int n);
    void ngram_rows(const Qwen4State& s, const int* tokens, int at, int n, std::vector<uint64_t>& rows) const;
    void ngram_start(const Qwen4State& s, const int* tokens, int n);
    void ple(Qwen4State& s, const int* tokens, int at, int n, float* res);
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

    MoeRule rule_;
    std::vector<Layer> L_; std::vector<std::vector<float>> gates_;  // gates_: by layer, those of the mix before the experts lately
    Mix head_mix_, ahead_mix_;
    bool ahead_ = false; QMat ahead_in_; const float *ahead_en_ = nullptr, *ahead_hn_ = nullptr;
    QMat ple_key_, ple_value_;
    const float *ple_nk_, *ple_nq_, *ple_nc_, *ple_conv_;
    std::vector<int64_t> ple_mul_, ple_off_, ple_size_;
    std::vector<uint64_t> ngram_ids_; std::vector<uint8_t> ngram_raw_; std::vector<std::atomic<int>> ngram_got_; int ngram_n_ = 0;  // reads under way
    std::vector<float> rope_lo_, rope_hi_;
    std::vector<int> lin_index_, attn_index_;
};

}  // namespace mk
