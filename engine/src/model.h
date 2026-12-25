// Qwen4 text model: 30 gated delta-net layers, 10 block-sparse attention layers, four residual streams, 256-expert MoE
// and a hashed n-gram table.
#pragma once
#include <memory>
#include <string>
#include <vector>

#include "kernels.h"
#include "threadpool.h"
#include "tokenizer.h"
#include "weight_store.h"

namespace mk {

struct Options {
    std::string path;
    uint64_t ram = 0;      // total budget in bytes; 0 = decide from the machine
    int threads = 0;       // 0 = physical cores
    int io_threads = 8;
    int max_batch = 512;
    int64_t context = 32768;
};

struct Config {
    int vocab, dim, layers, streams, lowrank;
    int heads, kv_heads, head_dim, rot;          // attention; rot = rotated pairs
    int ix_heads, ix_dim, ix_budget, block;      // block index
    int lin_k_heads, lin_v_heads, lin_dim, lin_conv;
    int experts, top_k, ff;
    int ple_layer, ngram, ngram_heads, ple_dim;
    int64_t ple_eos;
    float eps; double rope_theta;
    std::vector<char> linear;  // per layer
};

constexpr int kUndo = 16;  // tokens of the latest forward() that can still be rejected

// Everything the model remembers about one conversation.
struct State {
    struct Linear { Buffer S, conv, pk, pd; std::vector<float> decay; };
    struct Attn { Buffer kv, scale, index, index_scale, raw; };
    std::vector<int> tokens;  // accepted tokens
    std::vector<int> fresh;   // from the latest forward(), not yet accepted
    int pend = 0;             // of those, tokens whose delta-net update is still held back
    std::vector<Linear> lin;
    std::vector<Attn> attn;
    Buffer ple;               // recent inputs of the n-gram convolution
    int64_t capacity = 0;
    int64_t len() const { return (int64_t)tokens.size(); }
};

struct Timing { double attn = 0, linear = 0, moe = 0, mix = 0, ple = 0, head = 0, embed = 0, io_wait = 0; };

class Model {
public:
    explicit Model(const Options& o);
    std::unique_ptr<State> new_state();
    // Runs n tokens after the accepted ones. logits receives the last n_logits rows (vocab_out() wide).
    void forward(State& s, const int* tokens, int n, float* logits, int n_logits);
    // Keeps the first n tokens of the latest forward(); the rest are undone.
    void accept(State& s, int n);
    int vocab_out() const { return head_.nr; }

    Config c;
    Tokenizer tok;
    std::unique_ptr<WeightStore> ws;
    ThreadPool pool;
    Timing time;
    const Kernels& K;
    Options opt;

private:
    struct Mix { const float* norm; QMat down, up; };
    struct Layer {
        Mix attn_mix, ffn_mix;
        QMat qkvz, ba, out; const float *a, *dt, *norm; std::vector<float> conv;  // linear
        QMat q, k, v, o, ixq, ixk; const float *qn, *kn, *ixqn, *ixkn;            // attention
        QMat router, sg, su, sd; const float* sgate;                             // feed-forward
    };
    float* scratch(int id, size_t floats);
    void quantize_all(const float* x, size_t xs, int n, int nc, int id);
    void mm(const QMat& m, const float* x, size_t xs, int n, float* out, size_t os);
    void mm_ready(const QMat& m, const QInput* in, int n, float* out, size_t os);
    void mix(const Mix& m, const float* res, int n, float* cur, float* inject);
    void add_streams(float* res, const float* y, const float* inject, int n);
    void linear(State& s, int il, const float* x, int n, float* y);
    void attention(State& s, int il, const float* x, int n, float* y);
    void moe(int il, const float* x, int n, float* y);
    void ple(State& s, const int* tokens, int n, float* res);
    void rope(int64_t pos, float* cs, float* sn) const;

    std::vector<Layer> L_;
    Mix head_mix_;
    QMat head_, ple_key_, ple_value_;
    const float *ple_nk_, *ple_nq_, *ple_nc_;
    std::vector<float> ple_conv_;
    std::vector<int64_t> ple_mul_, ple_off_, ple_size_;
    std::vector<float> rope_lo_, rope_hi_;
    std::vector<Buffer> scr_;
    std::vector<QInput> qin_;
    std::vector<int> lin_index_, attn_index_;
};

}  // namespace mk
