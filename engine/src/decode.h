// Token-by-token generation. Tokens are guessed, by the model's look-ahead layer or by finding the latest words earlier in the
// conversation, and the main layers then check them together.
// Every token comes from the main layers' own distribution, with random numbers that depend only on the position, so guesses never change what is
// written. How far to guess is decided from measured costs and from how often guesses of a given confidence were right.
#pragma once
#include <functional>

#include "model.h"
#include "script.h"

namespace mk {

struct Sampling { double temperature = 1.0, top_p = 0.95; int top_k = 20; uint64_t seed = 0; Script home = Script::NONE; };  // home: see script.h

// Finds where the end of a text occurred before: next to the place that is being copied, or else the latest place, as the rows of a table look
// alike. Only looks at the last kSpan tokens of a conversation and at a few around that place, so its cost is constant.
class Echo {
public:
    void learn(const std::vector<int>& tokens);  // the accepted ones; call again when there are more
    // Text = tokens + tail. Returns where in the text the earlier occurrence continues, or -1. kind: by how many tokens agree, 0 to 7 for
    // the latest place and 8 to 14 for one next to the copying.
    int64_t find(const std::vector<int>& tokens, const std::vector<int>& tail, int& kind) const;
    static constexpr int kKinds = 15;

private:
    static constexpr int64_t kSpan = 1 << 16; static constexpr int kRuns[2] = {8, 3};  // lengths that are looked up, best first
    static constexpr int kBefore = 32, kBehind = 64, kLost = 24;  // how far around the copied place to look, and after how many tokens without agreement no more
    int64_t latest(const std::vector<int>& tokens, const std::vector<int>& tail, int& len) const;  // len: how many tokens agree
    int64_t beside(const std::vector<int>& tokens, const std::vector<int>& tail, int& len, bool& firm) const;  // firm: the copying goes on as before, at most with a word changed
    std::vector<int32_t> at_[2]; int64_t done_ = 0, back_ = 0; int lost_ = 0;  // back_: how far behind the end the copied place is, 0 = nothing is copied
};

class Decoder {
public:
    struct Stats { int64_t steps = 0, tokens = 0, guessed = 0, accepted = 0, tried = 0, echoed = 0, echo_right = 0; };
    Decoder(Model& m, const Sampling& s, uint64_t seed);
    // Runs `token` (sampled earlier, not yet part of the state) and hands each following token to take(). When take()
    // returns false generation ends: the state then holds everything before that token. Returns the last token sampled.
    int step(State& s, int token, const std::function<bool(int)>& take, bool& ended);
    int pick(const float* logits);  // the next token
    Stats stats;
    int most = 14;       // guesses of the look-ahead layer per step; 0 = none
    bool echo = true;    // guess by looking back as well
    bool always = false;  // for tests: use every guess, however unlikely

private:
    static constexpr int kBins = 12, kEchoBins = Echo::kKinds, kMostEcho = kUndo - 1;
    double chance(int b, double p) const { return (right_[b] + 3 * std::min(p, 0.97)) / (seen_[b] + 3); }
    static int bin(double p) { return p > 0.98 ? kBins - 1 : p > 0.95 ? kBins - 2 : std::min(int(p * 10), kBins - 3); }
    double per_token(bool copying) const;  // in the latest passes with copies or without: these are fast, and new text should not be judged by them
    double per_guess() const;  // what one more token in a pass costs
    Model& m_; Sampling sp_; uint64_t seed_, drawn_ = 0; std::vector<float> lg_; std::vector<std::pair<float, int>> top_; Guess g_; Echo echo_;
    double right_[kBins + kEchoBins] = {}, seen_[kBins + kEchoBins] = {};  // by confidence, then by the kind of place
    double w_ = 0, wn_ = 0, wt_ = 0, wnn_ = 0, wnt_ = 0;  // passes: fading sums over their size n and duration t
    double time_[2] = {}, tokens_[2] = {}, guess_cost_ = 0;  // of passes without and with copies
    std::vector<double> recent_; size_t at_ = 0; int idle_ = 0;
};

}  // namespace mk
