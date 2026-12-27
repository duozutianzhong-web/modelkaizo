// Token-by-token generation. Tokens are guessed, by the model's look-ahead layer or by finding the latest words earlier in the
// conversation, and the main layers then check them together.
// Every token comes from the main layers' own distribution, with random numbers that depend only on the position, so guesses never change what is
// written. How far to guess is decided from measured costs and from how often guesses of a given confidence were right.
#pragma once
#include <algorithm>
#include <cmath>
#include <functional>

#include "model.h"
#include "script.h"

namespace mk {

struct Sampling { double temperature = 1.0, top_p = 0.95; int top_k = 20; uint64_t seed = 0; Script home = Script::NONE; bool latin = true; std::unordered_set<int> own; bool prose = false; double presence = 0; };  // home, latin, own, prose: see script.h. presence: taken off the logit of what the answer has already
// What the makers of a model recommend, with and without thinking.
Sampling recommended(const PackDir& d, bool thinking);

// One of the k likeliest tokens, sorted best first; at temperature 0 the best. None that is a slip into another script.
int draw(const Tokenizer& tok, const std::vector<std::pair<float, int>>& top, int k, const Sampling& s, uint64_t seed, uint64_t at);

// Finds where the end of a text occurred before. Only looks at the last kSpan tokens of a conversation, so its cost is constant.
class Echo {
public:
    void learn(const std::vector<int>& tokens);  // the accepted ones; call again when there are more
    // Text = tokens + tail. Returns where in the text the earlier occurrence continues, and in len how many tokens agree (0 = none).
    int64_t find(const std::vector<int>& tokens, const std::vector<int>& tail, int& len) const;

private:
    static constexpr int64_t kSpan = 1 << 16; static constexpr int kRuns[2] = {8, 3};  // lengths that are looked up, best first
    std::vector<int32_t> at_[2]; int64_t done_ = 0;
};

class Decoder {
public:
    struct Stats { int64_t steps = 0, tokens = 0, guessed = 0, accepted = 0, tried = 0, echoed = 0, echo_right = 0; };
    Decoder(Model& m, const Sampling& s, uint64_t seed);
    // Runs `token` (sampled earlier, not yet part of the state) and hands each following token to take(). When take()
    // returns false generation ends: the state then holds everything before that token. Returns the last token sampled.
    int step(State& s, int token, const std::function<bool(int)>& take, bool& ended);
    int pick(const float* logits);  // the next token
    void never(std::vector<int> t) { never_ = std::move(t); }  // tokens that are not written, from the next one on
    void written(const std::vector<int>& t) { said_.insert(t.begin(), t.end()); }  // of this answer, before now
    void presence(double p) { sp_.presence = p; }
    void prose(bool is) { sp_.prose = is; }
    // What is written now is not to be an earlier text once more: of kRun tokens in a row that stand in `old`, the last is another one, and a shorter run is made less likely. What stands in `free`, too, may be said again.
    void unlike(const std::vector<std::vector<int>>& old, const std::vector<std::vector<int>>& free);
    void unlike(bool now) { apart_ = now; }
    void temperature(double t) { sp_.temperature = t; }  // from the next token on, within a step too: guesses made before are checked by it
    Stats stats;
    int most = 14;       // guesses of the look-ahead layer per step; 0 = none
    bool echo = true;    // guess by looking back as well
    bool always = false;  // for tests: use every guess, however unlikely

private:
    static constexpr int kRun = 16; static constexpr std::pair<int, float> kLess[] = {{8, 1.5f}, {12, 1.5f}, {kRun, 1e9f}};  // what a run of so many takes off
    std::vector<int> never_; std::unordered_set<int> said_; std::unordered_set<uint64_t> old_; std::vector<int> tail_; bool apart_ = false;
    static constexpr int kBins = 12, kEchoBins = 8, kMostEcho = kUndo - 1;
    // How often guesses of class b are right: what was seen, and `expected` with the weight of three guesses.
    double chance(int b, double expected) const { return (right_[b] + 3 * expected) / (seen_[b] + 3); }
    // The same for a probability of the look-ahead layer, which is too doubtful of unlikely tokens.
    static double expected(double p) { return std::max(std::min(p, 0.99), 1 / (1 + 1.65 * std::pow(1 / std::clamp(p, 1e-9, 1.0) - 1, 0.6))); }
    static int echo_bin(int len) { return kBins + (len < 7 ? len - 3 : len < 9 ? 4 : len < 13 ? 5 : len < 21 ? 6 : 7); }
    static int bin(double p) { return p > 0.98 ? kBins - 1 : p > 0.95 ? kBins - 2 : std::min(int(p * 10), kBins - 3); }
    double per_token() const { return tokens_ > 0 ? time_ / tokens_ : 0.1; }
    double per_guess() const;  // what one more token in a pass costs
    Model& m_; Sampling sp_; uint64_t seed_, drawn_ = 0; Buffer lg_; std::vector<std::pair<float, int>> top_; Guess g_; Echo echo_;
    double right_[kBins + kEchoBins] = {}, seen_[kBins + kEchoBins] = {};  // by confidence, then by the length that agreed
    double w_ = 0, wn_ = 0, wt_ = 0, wnn_ = 0, wnt_ = 0;  // passes: fading sums over their size n and duration t
    double time_ = 0, tokens_ = 0, guess_cost_ = 0;
    std::vector<double> recent_; size_t at_ = 0; int idle_ = 0;
};

}  // namespace mk
