// Inkling 2: attention without rotation, which learns how much a distance matters, short convolutions around it, and layers
// that look back at what earlier blocks of layers have made. In the looped kind the middle layers run several times.
#pragma once
#include "transformer.h"

namespace mk {

class Inkling : public Transformer {
public:
    explicit Inkling(const Options& o);
    void forward(State& s, const int* tokens, int n, float* logits, int n_logits) override;
    uint64_t card_work() const override { return 0; }  // its layers have more than the card knows: only their products are computed there
    std::vector<uint64_t> card_beside() const override { return {}; }

private:
    struct Control { QMat down, gain, forget; };  // how much of a message comes in, and how much of what is there goes
    struct Extra {
        QMat rel, sink, k_taps, v_taps;                       // from a token: weights of the distance curves, the score of looking at nothing, more weights for the convolutions
        const float *q_clip, *rel_clip, *k_conv, *v_conv, *out_conv, *ffn_conv;
        const float *in_norm[3], *in_query, *ffn_query, *message_query; int in_queries;  // of queries, keys and values: one or three
        std::vector<float> curves; int extent;                // [relative_][extent], the farthest distance first
        Control control[4];                                   // of queries, keys, values and feed-forward input
    };
    enum { S_IN = S_LAST, S_NOW, S_REL, S_SINK, S_TAPS, S_OUT, S_MESSAGE, S_LOW2, S_GAIN, S_FORGET, S_PRELUDE, S_BANK, S_CUR, S_BLOCK };
    int physical(int slot) const { return slot < real_ ? slot : start_ + (slot - real_) % (end_ - start_); }
    void attend(TransformerState& s, int il, int64_t P, const float* const in[3], int n, float* y);
    void convolve(Recent& past, const float* x, int width, const float* taps, const float* more, size_t more_step, int heads, int n, float* out);  // more: weights per token and head
    void mix(const std::vector<const float*>& states, const float* queries, int m, int n, float* out);  // out[token][query]: a weighted mean of the states
    void steer(const Control& c, const float* message, size_t step, int n, float* x);
    void level(const float* x, int n, float* out);  // to the same length

    std::vector<Extra> X_; int real_, start_ = 0, end_ = 0, passes_ = 1, block_, relative_, taps_; const float *in_norm_, *last_query_; float qk_clip_, rel_limit_, log_floor_, log_alpha_;
};

}  // namespace mk
