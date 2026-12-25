// Qwen4 text model: 30 gated delta-net layers, 10 block-sparse attention layers, four residual streams, 256-expert MoE
// and a hashed n-gram table.
#pragma once
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "kernels.h"
#include "kv_store.h"
#include "threadpool.h"
#include "tokenizer.h"
#include "weight_store.h"

namespace mk {

struct Options {
    std::string path, draft;  // draft: GGUF of a DFlash2 model, optional
    uint64_t ram = 0;      // total budget in bytes; 0 = decide from the machine
    int threads = 0;       // 0 = physical cores
    int io_threads = 8;
    int max_batch = 2048;    // tokens whose experts are loaded together
    int64_t context = 32768; // tokens the attention memory holds; reserved up front
    uint64_t kv_ram = uint64_t(400) << 20;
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

constexpr int kUndo = 16;    // tokens of the latest forward() that can still be rejected
constexpr int kChunk = 256;  // tokens computed together inside a layer

// The draft model's view of a conversation: keys and values of the latest tokens, in a ring.
struct DraftState {
    static constexpr int kRing = 4608;
    Buffer k, v, ks, vs;      // [layer][position % kRing][head][dim], 8-bit, and their scales
    int64_t from = 0;         // positions before this one are missing
    std::vector<float> feat;  // summary of the latest forward(), stored once the tokens are accepted
};

// Everything the model remembers about one conversation. All of it is allocated up front.
struct State {
    struct Linear {
        Buffer S[2]; int cur = 0; int64_t base = 0;    // S[cur]: before token group `base`; the other one: a group earlier
        Buffer k, delta; std::vector<float> decay;     // the updates of the latest two groups: [head][group & 1][token]
        Buffer conv; int held = 0;                     // recent inputs of the short convolution
    };
    struct Attn { Buffer scale, index, index_scale; std::vector<float> raw; int64_t open_from = 0; float hint = -1; };
    std::vector<int> tokens;  // accepted tokens
    std::vector<int> fresh;   // from the latest forward(), not yet accepted
    std::vector<Linear> lin;
    std::vector<Attn> attn;
    Buffer ple; int ple_held = 0;  // recent inputs of the n-gram convolution

    // Attention memory: blocks of 4 tokens in fixed slots. A block's position is its rank by age, so the positions the
    // model sees stay within the capacity however long the conversation gets.
    int64_t capacity = 0, mem_len = 0;  // in tokens
    std::vector<int32_t> slots;         // by age
    std::vector<int32_t> pos, origin;   // by slot: rank (-1 = free), and which 4 tokens of the conversation it holds
    std::vector<float> use;             // by slot: how often recent tokens looked at it
    std::vector<int32_t> free_slots;    // smallest last
    std::vector<int32_t> evicted;       // origins of the blocks that were dropped
    int high = 0;                       // slots ever used
    std::unique_ptr<KvStore> kv;
    std::unique_ptr<DraftState> draft;
    std::function<void()> before_eviction;  // called once before slots of saved blocks are reused
    std::vector<int32_t> meta;              // the owner's notes, saved along
    int64_t len() const { return (int64_t)tokens.size(); }
};

struct Timing { double draft = 0, attn = 0, linear = 0, moe = 0, mix = 0, ple = 0, head = 0, embed = 0, io_wait = 0; };

class Draft;

class Model {
public:
    explicit Model(const Options& o);
    ~Model();
    std::unique_ptr<State> new_state(const std::string& kv_path = "");
    uint64_t state_bytes() const;  // RAM of one conversation
    // Runs n tokens after the accepted ones. logits receives the last n_logits rows (vocab_out() wide).
    void forward(State& s, const int* tokens, int n, float* logits, int n_logits);
    // Keeps the first n tokens of the latest forward(); the rest are undone.
    void accept(State& s, int n);
    void save(State& s, const std::string& file);
    void load(State& s, const std::string& file);
    int vocab_out() const { return head_.nr; }

    Config c;
    Tokenizer tok;
    std::unique_ptr<WeightStore> ws;
    std::unique_ptr<Draft> draft;
    ThreadPool pool;
    Timing time;
    const Kernels& K;
    Options opt;

private:
    friend class Draft;
    struct Mix { const float* norm; QMat down, up; };
    struct Layer {
        Mix attn_mix, ffn_mix;
        QMat qkvz, ba, out; const float *a, *dt, *norm; std::vector<float> conv;  // linear
        QMat q, k, v, o, ixq, ixk; const float *qn, *kn, *ixqn, *ixkn;            // attention
        QMat router, sg, su, sd; const float* sgate;                             // feed-forward
    };
    float* scratch(int id, size_t floats);
    static int draft_scratch();
    void quantize_all(const float* x, size_t xs, int n, int nc, int id);
    void mm(const QMat& m, const float* x, size_t xs, int n, float* out, size_t os);
    void mm_ready(const QMat& m, const QInput* in, int n, float* out, size_t os);
    void mix(const Mix& m, const float* res, int n, float* cur, float* inject);
    void add_streams(float* res, const float* y, const float* inject, int n);
    void linear(State& s, int il, int64_t P, const float* x, int n, float* y);
    void attention(State& s, int il, int64_t P, const float* x, int n, float* y);
    void moe(int il, const float* x, int n, float* y);
    void ngram_rows(const State& s, const int* tokens, int at, int n, std::vector<uint64_t>& rows) const;
    void ngram_start(const State& s, const int* tokens, int n);
    void ple(State& s, const int* tokens, int at, int n, float* res);
    void settle(State::Linear& l, int drop, int64_t len) const;
    void settle_ple(State& s, int drop) const;
    void rotate_key(float* f, int64_t block) const;
    void index_put(State::Attn& a, int slot, const BlockRecord& r, int64_t block) const;
    void rebuild_index(State& s);
    void make_room(State& s, int blocks);
    void select(State& s, State::Attn& a, int64_t P, const float* iq, int n, std::vector<std::vector<int>>& out);
    void rope(int64_t pos, float* cs, float* sn) const;

    std::vector<Layer> L_;
    Mix head_mix_;
    QMat head_, ple_key_, ple_value_;
    const float *ple_nk_, *ple_nq_, *ple_nc_;
    std::vector<float> ple_conv_;
    std::vector<int64_t> ple_mul_, ple_off_, ple_size_;
    std::vector<uint64_t> ngram_ids_; std::vector<uint8_t> ngram_raw_; std::vector<std::atomic<int>> ngram_got_; int ngram_n_ = 0;  // reads under way
    std::vector<float> rope_lo_, rope_hi_;
    std::vector<Buffer> scr_;
    std::vector<QInput> qin_;
    std::vector<int> lin_index_, attn_index_;
};

}  // namespace mk
