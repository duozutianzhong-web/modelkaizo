// Token-by-token generation, with drafts when a draft model is loaded. Every token comes from the main model's own
// distribution, one random draw per token, so drafts never change what is written.
#pragma once
#include <functional>
#include <random>

#include "model.h"

namespace mk {

struct Sampling { double temperature = 1.0, top_p = 0.95; int top_k = 20; uint64_t seed = 0; };
int sample(const float* logits, int n, const Sampling& s, std::mt19937_64& rng);

class Decoder {
public:
    struct Stats { int64_t steps = 0, tokens = 0, drafted = 0, accepted = 0; };
    Decoder(Model& m, const Sampling& s, uint64_t seed);
    // Runs `token` (sampled earlier, not yet part of the state) and hands each following token to take(). When take()
    // returns false generation ends: the state then holds everything before that token. Returns the last token sampled.
    int step(State& s, int token, const std::function<bool(int)>& take, bool& ended);
    int pick(const float* logits) { return sample(logits, m_.c.vocab, sp_, rng_); }
    Stats stats;
    double p_min = 0.2; int most = 7;

private:
    Model& m_; Sampling sp_; std::mt19937_64 rng_; std::vector<float> lg_;
};

}  // namespace mk
