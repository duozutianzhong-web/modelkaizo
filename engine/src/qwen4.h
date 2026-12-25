// Qwen4 text model: 30 gated delta-net layers, 10 block-sparse attention layers, four residual streams, 256-expert MoE,
// a hashed n-gram table, and a look-ahead layer that guesses tokens.
#pragma once
#include "model.h"

namespace mk {

struct Config {
    int vocab, dim, layers, streams, lowrank;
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
struct Seen { const int8_t* data; const uint16_t* scale; int64_t pos; int r, slot; bool late; };  // one token of attention memory: the r-th of its block; late: not yet read from disk

// Everything the model remembers about one conversation.
struct Qwen4State : State {
    struct Linear {
        Buffer S[2]; int cur = 0; int64_t base = 0;    // S[cur]: before token group `base`; the other one: a group earlier
        Buffer k, delta; std::vector<float> decay;     // the updates of the latest two groups: [head][group & 1][token]
        Buffer conv; int held = 0;                     // recent inputs of the short convolution
    };
    struct Attn { Buffer scale, index, index_scale; std::vector<float> raw; int64_t open_from = 0; };
    std::vector<Linear> lin;
    std::vector<Attn> attn;
    Buffer ple; int ple_held = 0;  // recent inputs of the n-gram convolution

    // Attention memory: blocks of 4 tokens in fixed slots. A block's position is its rank by age, so the positions the
    // model sees stay within the capacity however long the conversation gets.
    std::vector<int32_t> slots;         // by age
    std::vector<int32_t> pos, origin;   // by slot: rank (-1 = free), and which 4 tokens of the conversation it holds
    std::vector<float> use;             // by slot: how often recent tokens looked at it
    std::vector<int32_t> free_slots;    // smallest last
    std::vector<int32_t> evicted;       // origins of the blocks that were dropped
    int high = 0;                       // slots ever used
    std::unique_ptr<KvStore> kv;
    std::unique_ptr<Ahead> ahead;
    int batch = 0;                                     // size of the latest forward()
    std::vector<std::pair<int64_t, int32_t>> looked;   // which slots its last tokens looked at: counted once they are accepted
    int64_t room() const override { return int64_t(slots.size() + free_slots.size()) * 4 - mem_len; }
    KvStore::Stats* disk() override { return &kv->stats; }
    bool sound() const override;
};

class Qwen4 : public Model {
public:
    explicit Qwen4(const Options& o);
    std::unique_ptr<State> new_state(const std::string& kv_path) override;
    uint64_t state_bytes() const override;
    void forward(State& s, const int* tokens, int n, float* logits, int n_logits) override;
    void accept(State& s, int n) override;
    void save(State& s, const std::string& file) override;
    void load(State& s, const std::string& file) override;
    bool can_guess() const override { return ahead_; }
    bool guess(State& s, int i, int token, Guess& g) override;
    void stretch(State& s, int64_t len, uint64_t seed) override;
    Config c;

private:
    struct Mix { const float* norm; QMat down, up; };
    struct Layer {
        Mix attn_mix, ffn_mix;
        QMat qkvz, ba, out; const float *a, *dt, *norm; std::vector<float> conv;  // linear
        QMat q, k, v, o, ixq, ixk; const float *qn, *kn, *ixqn, *ixkn;            // attention
        MoeLayer moe;
    };
    enum { S_RES = S_FIRST, S_XN, S_LO, S_GATE, S_CUR, S_INJ, S_Y, S_QKVZ, S_BA, S_QKV, S_K, S_QH, S_V, S_DELTA, S_OUT, S_LIN, S_ATTN_Q, S_ATTN_K, S_ATTN_V, S_IXQ, S_IXK,
           S_PLE, S_PK, S_PV, S_PQ, S_PG, S_PN, S_THREAD, S_X, S_BINJ, S_AIN, S_ARES };
    void mix(const Mix& m, const float* res, int n, float* cur, float* inject);
    void add_streams(float* res, const float* y, const float* inject, int n);
    void linear(Qwen4State& s, int il, int64_t P, const float* x, int n, float* y);
    void attention(Qwen4State& s, int il, int64_t P, const float* x, int n, float* y);
    void remember(Qwen4State& s, int il, int64_t P, int n, const int8_t** at, std::vector<int8_t*>& fresh);
    int seen_max() const { return c.ix_budget + 3 + kUndo; }
    void query(const Layer& L, int64_t pos, const float* q, float* qh) const;
    void key_scores(const float* qh, const Seen* z, int a, int e, float* p, bool skip_late) const;
    void value_mix(const Seen* z, int m, float* p, int h0, int nh, float* out) const;
    void attend(const Layer& L, int64_t pos, const float* q, const std::vector<Seen>& z, float* o, KvStore* reading, int al);
    void ahead_input(const int* tokens, int n, const std::function<const float*(int)>& h, float* res);
    void ahead_store(Qwen4State& s, const int* tokens, int64_t P, const float* all, int n);
    void ngram_rows(const Qwen4State& s, const int* tokens, int at, int n, std::vector<uint64_t>& rows) const;
    void ngram_start(const Qwen4State& s, const int* tokens, int n);
    void ple(Qwen4State& s, const int* tokens, int at, int n, float* res);
    void settle(Qwen4State::Linear& l, int drop, int64_t len) const;
    void settle_ple(Qwen4State& s, int drop) const;
    void index_put(Qwen4State::Attn& a, int slot, const BlockRecord& r, int64_t block) const;
    void rebuild_index(Qwen4State& s);
    void make_room(Qwen4State& s, int blocks);
    void select(Qwen4State& s, Qwen4State::Attn& a, int64_t P, const float* iq, int n, std::vector<std::vector<int>>& out, int64_t limit = INT64_MAX);
    void rope(int64_t pos, float* cs, float* sn) const;

    MoeRule rule_;
    std::vector<Layer> L_;
    Mix head_mix_, ahead_mix_;
    bool ahead_ = false; QMat ahead_in_; const float *ahead_en_ = nullptr, *ahead_hn_ = nullptr;
    QMat ple_key_, ple_value_;
    const float *ple_nk_, *ple_nq_, *ple_nc_;
    std::vector<float> ple_conv_;
    std::vector<int64_t> ple_mul_, ple_off_, ple_size_;
    std::vector<uint64_t> ngram_ids_; std::vector<uint8_t> ngram_raw_; std::vector<std::atomic<int>> ngram_got_; int ngram_n_ = 0;  // reads under way
    std::vector<float> rope_lo_, rope_hi_;
    std::vector<int> lin_index_, attn_index_;
};

}  // namespace mk
