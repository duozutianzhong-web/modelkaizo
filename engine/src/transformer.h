// The common transformer: attention over all earlier tokens (or a sliding window) followed by a feed-forward part or a
// mixture of experts. Which of the variations a model uses is read from its file.
#pragma once
#include "model.h"

namespace mk {

struct TransformerState : State {
    std::vector<Buffer> k, v;      // by layer: [kv head][ring][length] half floats (compressed attention has no v); the slot of a token is its position modulo the ring
    std::vector<int64_t> ring;
    File file; int64_t stored = 0;  // the same on disk, one record per token; tokens before `stored` are there
    int64_t last_saves[2] = {0, 0};
};

class Transformer : public Model {
public:
    explicit Transformer(const Options& o);
    static const std::vector<std::string>& architectures();
    std::unique_ptr<State> new_state(const std::string& kv_path) override;
    uint64_t state_bytes() const override;
    void forward(State& s, const int* tokens, int n, float* logits, int n_logits) override;
    void accept(State& s, int n) override;
    void save(State& s, const std::string& file) override;
    void load(State& s, const std::string& file) override;

private:
    struct Layer {
        QMat q, k, v, qkv, o, gate, up, down; MoeLayer moe;
        QMat qa, qup, kva, kup, vup; const float *qan, *kvan;  // compressed attention: down and up projections
        const float *an, *pan, *fn, *pfn;                 // norms before and after attention and feed-forward; null = none
        const float *qn, *kn, *qb, *kb, *vb, *ob, *qkvb;  // norms and biases of queries, keys, values, output
        QMat og;                   // decides from the input how much of the output passes, element by element
        int heads, kv_heads, key, value;  // the last two: length of what is remembered per head
        bool full_norm, local, rotate, experts;
    };
    enum { S_X = S_FIRST, S_N, S_Y, S_MID, S_QX, S_KX, S_VX, S_QKV, S_O, S_THREAD, S_GATE, S_UP };
    int64_t window(const Layer& L) const { return L.local ? std::min<int64_t>(window_, capacity_) : capacity_; }
    int64_t ring(const Layer& L) const { return (int64_t)align_up(window(L) + opt.max_batch, 64); }
    float sharpness(int64_t pos) const;  // what the queries of the token at pos are multiplied by
    struct Rope { int dims; std::vector<double> freq; std::vector<float> at; };  // at: angles of the tokens under way, [token][cos, sin]
    const float* angles(const Layer& L, int64_t t) const { const Rope& r = rope_[L.local]; return &r.at[size_t(t) * r.dims]; }  // t: counted from the first token of the pass
    void rotate(float* x, int half, const float* angles) const;
    void attention(TransformerState& s, int il, int64_t P, const float* x, int n, float* y);
    void latent_attention(TransformerState& s, int il, int64_t P, const float* x, int n, float* y);
    void look(const TransformerState& s, int il, int64_t P, const float* q, int n, float* o);
    void feed_forward(const Layer& L, const float* x, int n, float* y);
    void records(TransformerState& s, int64_t a, int64_t b, bool write);

    int dim_, layers_, heads_, hd_, vd_, latent_, ff_; bool pairs_, gelu_, norm_last_, embed_norm_; float eps_, post_eps_;
    float embed_scale_ = 1, residual_scale_ = 1, logit_scale_ = 1, attn_scale_, attn_cap_ = 0, final_cap_ = 0, rope_mag_ = 1, temper_ = 0;
    int64_t window_ = 0, capacity_, temper_len_ = 1; uint64_t record_ = 0;
    Rope rope_[2];             // of layers that see everything and of those with a window
    std::vector<float> ones_;  // the weight of norms that have none
    std::vector<Layer> L_; const float* out_norm_ = nullptr; MoeRule rule_{};
    std::vector<std::unique_ptr<std::vector<float>>> gates_;  // of shared experts
};

}  // namespace mk
