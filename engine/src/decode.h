// Token-by-token generation. The model's look-ahead layer guesses tokens, which the main layers then check together.
// Every token comes from the main layers' own distribution, one random draw per token, so guesses never change what is
// written. How far to guess is decided from measured costs and from how often guesses of a given confidence were right.
#pragma once
#include <functional>
#include <random>

#include "model.h"

namespace mk {

struct Sampling { double temperature = 1.0, top_p = 0.95; int top_k = 20; uint64_t seed = 0; };
int sample(const float* logits, int n, const Sampling& s, std::mt19937_64& rng);

class Decoder {
public:
    struct Stats { int64_t steps = 0, tokens = 0, guessed = 0, accepted = 0, tried = 0; };
    Decoder(Model& m, const Sampling& s, uint64_t seed);
    // Runs `token` (sampled earlier, not yet part of the state) and hands each following token to take(). When take()
    // returns false generation ends: the state then holds everything before that token. Returns the last token sampled.
    int step(State& s, int token, const std::function<bool(int)>& take, bool& ended);
    int pick(const float* logits) { return sample(logits, m_.c.vocab, sp_, rng_); }
    Stats stats;
    int most = 7;        // guesses per step; 0 = none
    bool always = false;  // for tests: use every guess, however unlikely

private:
    static constexpr int kBins = 12;
    double chance(double p) const { const int b = bin(p); return (right_[b] + 3 * std::min(p, 0.97)) / (seen_[b] + 3); }
    static int bin(double p) { return p > 0.98 ? kBins - 1 : p > 0.95 ? kBins - 2 : std::min(int(p * 10), kBins - 3); }
    double per_token() const { return tokens_ > 0 ? time_ / tokens_ : 0; }
    double per_guess() const;  // what one more token in a pass costs
    Model& m_; Sampling sp_; std::mt19937_64 rng_; std::vector<float> lg_; Guess g_;
    double right_[kBins] = {}, seen_[kBins] = {};           // by confidence
    double w_ = 0, wn_ = 0, wt_ = 0, wnn_ = 0, wnt_ = 0;  // passes: fading sums over their size n and duration t
    double time_ = 0, tokens_ = 0, guess_cost_ = 0;
    std::vector<double> recent_; size_t at_ = 0; int idle_ = 0;
};

}  // namespace mk
