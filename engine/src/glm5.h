// GLM-5.3: channel-wise delta-net layers, every fourth layer block-sparse attention over compressed keys, four residual
// streams mixed by doubly stochastic matrices, mixtures of experts, and a look-ahead layer that guesses tokens.
#pragma once
#include "block_memory.h"

namespace mk {

struct Glm5State : BlockState {
    struct Linear {
        Buffer S; int64_t base = 0;                  // S: before token group `base`, which no step back can undo
        Buffer k, decay, delta;                      // the updates of the latest two groups: [head][group & 1][token][dim]
        Buffer conv; int held = 0;                   // recent inputs of the short convolution
    };
    std::vector<Linear> lin;
    // For the look-ahead layer. Row 0 of h: what the model made of the last accepted token; then the rows of the latest forward().
    Buffer h, own; int held = 0; bool ready = false;  // own: compressed keys of the guesses being made
    std::vector<float> guessed;                       // what the look-ahead layer made of its latest guess
};

class Glm5 : public BlockModel {
public:
    explicit Glm5(const Options& o);
    static void check(const PackDir& d);  // throws if the model is of a kind that would not be computed correctly
    std::unique_ptr<State> new_state(const std::string& kv_path, const Vault& v) override;
    uint64_t state_bytes() const override;
    void forward(State& s, const int* tokens, int n, float* logits, int n_logits) override;
    void accept(State& s, int n) override;
    void save(State& s, const std::string& file, const Vault& v) override;
    void load(State& s, const std::string& file, const Vault& v) override;
    bool can_guess() const override { return ahead_; }
    bool guess(State& s, int i, int token, Guess& g) override;

private:
    void check_shapes() const;  // throws unless the matrices have the shapes that the numbers in the model file call for
    struct Streams { QMat fn; const float *base, *scale; };
    struct Layer {
        int slot;  // among the layers of its kind
        Streams attn_mix, ffn_mix; const float *attn_norm, *ffn_norm;
        QMat q, k, v, out, beta, fa, fb, ga, gb; const float *a, *dt, *norm; std::vector<float> conv;              // linear
        QMat qa, qb, kb, vb, kva, ixq, ixk, ixw, ixg; const float *qn, *kvn, *ixn, *ixnb, *ape;                    // attention
        QMat up, gate, down; MoeLayer moe; MoeRule rule; float clamp;
    };
    enum { S_RES = S_BLOCK_FIRST, S_X, S_Y, S_CUR, S_JOIN, S_FLAT, S_MIXES, S_IN, S_QKV, S_RAW, S_CONV, S_BETA, S_FA, S_FD, S_GA, S_GD, S_LIN, S_HEAD, S_QA, S_QX, S_QZ, S_O, S_OV,
           S_IXQ, S_IXW, S_LAT, S_IXK, S_IXG, S_UP, S_GATE, S_LAST, S_AH };
    void share(const float* x, int n);  // quantises x once for the matrices that read it
    void split(const Streams& m, const float* res, int n, float* cur, float* join);  // join: [n][4 + 16], see join_streams
    void join(float* res, const float* y, const float* join, int n);
    void linear(Glm5State& s, const Layer& L, int64_t P, const float* x, int n, float* y);
    void attention(Glm5State& s, const Layer& L, int64_t P, const float* x, int n, float* y);
    void remember(Glm5State& s, const Layer& L, int64_t P, int n, const int8_t** at, std::vector<int8_t*>& fresh);
    void ask(const Layer& L, int n, float* qz, std::vector<int8_t>& qi, std::vector<float>& qs);  // queries for the attention and for the index
    void answer(const Layer& L, const float* o, int n, float* y);
    Look looker(const float* qz, float* o) const;
    void feed_forward(const Layer& L, int il, const float* x, int n, float* y);
    void finish(const float* res, int n, float* h);  // residual streams to what the head reads
    void ahead_input(const int* tokens, int n, const std::function<const float*(int)>& h, float* x);
    void ahead_store(Glm5State& s, const int* tokens, int64_t P, const float* h, int n);
    void settle(Glm5State::Linear& l, int drop) const;
    void fold(Glm5State::Linear& l, int h, int64_t len) const;  // takes the groups that are complete within `len` tokens into the matrix of head h; then base is len / kGroup
    void settle_all(State& s, int64_t was) override;

    int dim_, layers_, heads_, lin_dim_, lat_, qr_, key_, value_, attn_layers_ = 0, lin_layers_ = 0, sinkhorn_;
    float eps_, ln_eps_, hc_eps_, low_, attn_scale_;
    std::vector<Layer> L_;  // the look-ahead layer comes last, when there is one
    std::vector<char> linear_;
    const float *out_norm_, *ahead_en_ = nullptr, *ahead_hn_ = nullptr, *ahead_norm_ = nullptr;
    std::vector<float> ones_;
    bool ahead_ = false; QMat ahead_in_;
};

}  // namespace mk
