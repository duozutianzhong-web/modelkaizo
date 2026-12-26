#include "decode.h"

#include <algorithm>
#include <cmath>

namespace mk {

// Gumbel noise: a random number of its own for every token of the vocabulary at every position.
static double noise(uint64_t seed, uint64_t at, int token) {
    uint64_t x = seed + at * 0x9E3779B97F4A7C15ull + uint64_t(token + 1) * 0xD1B54A32D192ED03ull;
    for (uint64_t k : {0xBF58476D1CE4E5B9ull, 0x94D049BB133111EBull}) { x ^= x >> 30; x *= k; x ^= x >> 27; } x ^= x >> 31;
    return -std::log(-std::log((double(x >> 11) + 0.5) / 9007199254740992.0));
}
// One draw from candidates sorted best first. The highest sum of logit / temperature and noise wins, which picks every token with
// exactly its probability. A guess that adds the same noise to slightly different logits mostly finds the same winner.
static int draw(const Tokenizer& tok, const std::vector<std::pair<float, int>>& top, int k, const Sampling& s, uint64_t seed, uint64_t at) {
    k = std::min(k, (int)top.size()); std::vector<char> out; strangers(tok, top, k, s.home, out);
    std::vector<double> l(k); double sum = 0; for (int i = 0; i < k; i++) { l[i] = (top[i].first - top[0].first) / s.temperature; if (!out[i]) sum += std::exp(l[i]); }
    double cut = 0, best = 0; int won = -1; for (int i = 0; i < k && cut < s.top_p * sum; i++) { if (out[i]) continue; cut += std::exp(l[i]); const double v = l[i] + noise(seed, at, top[i].second); if (won < 0 || v > best) { best = v; won = top[i].second; } }
    return won;
}
static bool greedy(const Sampling& s) { return s.temperature <= 0 || s.top_k == 1; }
static int choices(const Sampling& s) { return std::clamp(s.top_k > 0 ? s.top_k : 1000, 1, 1000); }

int Decoder::pick(const float* logits) {
    const int k = greedy(sp_) ? 1 : choices(sp_); m_.best(logits, m_.vocab, std::max(k, 16), top_);
    for (int i = 0; i < 16; i++) m_.notice(top_[i].second);
    return k == 1 ? top_[0].second : draw(m_.tok, top_, k, sp_, seed_, drawn_++);
}

Decoder::Decoder(Model& m, const Sampling& s, uint64_t seed) : m_(m), sp_(s), seed_(seed) {}

double Decoder::per_token(bool copying) const {
    if (tokens_[copying] > 0) return time_[copying] / tokens_[copying];
    if (w_ <= 0) return copying ? 0 : 0.1;  // nothing is measured yet: copies are taken unseen, guesses are not
    return copying ? time_[0] / tokens_[0] : std::max(per_guess(), wt_ / w_ - (wn_ / w_ - 1) * per_guess());  // a pass of one token
}
double Decoder::per_guess() const {
    if (w_ <= 0) return 0.3 * per_token(false);
    // Least squares, leaning towards 30% of a single-token pass while there is little to go by.
    const double n = wn_ / w_, t = wt_ / w_, prior = 0.3 * t / (1 + 0.3 * (n - 1)), vn = wnn_ - w_ * n * n, vt = wnt_ - w_ * n * t;
    return std::max(0.0, (vt + 2 * prior) / (vn + 2));
}

static uint32_t run_hash(const int* end, int n) { uint64_t h = 0; for (int i = 1; i <= n; i++) h = (h ^ (uint32_t)end[-i]) * 0x9E3779B97F4A7C15ull; return uint32_t(h >> 48); }
void Echo::learn(const std::vector<int>& t) {
    const int64_t n = (int64_t)t.size(); if (at_[0].empty() || n < done_) { for (auto& a : at_) a.assign(1 << 16, -1); done_ = back_ = 0; }
    if (done_ && n > done_) {  // where does the text run along now?
        int l, m; bool firm; const int64_t p = beside(t, {}, l, firm), q = latest(t, {}, m); lost_ = firm || l >= 3 ? 0 : lost_ + int(n - done_);
        if (p >= 0 && l >= 2) back_ = n - p;
        if (lost_ > kLost) back_ = 0;
        if (!firm && m >= kRuns[0] && m > l) { back_ = n - q; lost_ = 0; }
    }
    done_ = std::max(done_, n - kSpan);
    for (; done_ < n; done_++) for (int r = 0; r < 2; r++) if (done_ + 1 >= kRuns[r]) at_[r][run_hash(&t[done_] + 1, kRuns[r])] = (int32_t)done_;
}
int64_t Echo::latest(const std::vector<int>& t, const std::vector<int>& tail, int& len) const {
    const int64_t n = (int64_t)t.size(), all = n + (int64_t)tail.size(); auto at = [&](int64_t i) { return i < n ? t[i] : tail[i - n]; }; len = 0; if (at_[0].empty()) return -1;
    for (int r = 0; r < 2; r++) {
        if (all < kRuns[r]) continue;
        int end[8]; for (int i = 0; i < kRuns[r]; i++) end[i] = at(all - kRuns[r] + i);
        const int64_t p = at_[r][run_hash(end + kRuns[r], kRuns[r])]; if (p < 0) continue;
        while (len < 32 && len <= p && at(p - len) == at(all - 1 - len)) len++;
        if (len >= kRuns[1]) return p + 1;
        len = 0;
    }
    return -1;
}
int64_t Echo::beside(const std::vector<int>& t, const std::vector<int>& tail, int& len, bool& firm) const {
    const int64_t n = (int64_t)t.size(), all = n + (int64_t)tail.size(), on = all - back_; len = 0; firm = false; if (!back_) return -1;
    auto at = [&](int64_t i) { return i < n ? t[i] : tail[i - n]; }; auto agree = [&](int64_t p, int64_t end) { int l = 0; while (l < 32 && l < p && at(p - 1 - l) == at(end - 1 - l)) l++; return l; };
    if (on >= 16 && on < n && (at(on - 1) == at(all - 1) || at(on - 2) == at(all - 2))) {
        int same = 0; for (int i = 1; i <= 16; i++) same += at(on - i) == at(all - i);
        if (same >= 12) { firm = true; len = agree(on, all); if (len) len = std::min(32, len + agree(on - len - 1, all - len - 1)); return on; }
    }
    int64_t best = -1;  // the longest agreement, else the nearest place
    for (int i = 0; i <= 2 * kBehind; i++) {
        const int d = i & 1 ? -(i + 1) / 2 : i / 2; const int64_t p = on + d; if (d < -kBefore || p <= 0 || p >= n) continue;
        if (const int l = agree(p, all); best < 0 || l > len) { best = p; len = l; }
    }
    return best;
}
int64_t Echo::find(const std::vector<int>& t, const std::vector<int>& tail, int& kind) const {
    int l, m; bool firm; const int64_t p = beside(t, tail, l, firm), q = latest(t, tail, m);
    if (p >= 0 && (firm || m < kRuns[0] || m <= l)) { kind = 8 + (l < 3 ? l : l < 5 ? 3 : l < 9 ? 4 : l < 17 ? 5 : 6); return p; }
    kind = m < 7 ? m - 3 : m < 9 ? 4 : m < 13 ? 5 : m < 21 ? 6 : 7; return q;
}

int Decoder::step(State& s, int token, const std::function<bool(int)>& take, bool& ended) {
    std::vector<int> t{token}; std::vector<int> bins; const double t0 = now_s(); double sure = 1; const int room = (int)std::min<int64_t>(kUndo, s.room() - 1), ahead = m_.can_guess() ? std::min(most, room) : 0;
    const double lambda = per_token(false), copied = per_token(true), extra = per_guess(); if (echo) echo_.learn(s.tokens);
    if (!stats.steps) for (size_t i = s.tokens.size() - std::min<size_t>(s.tokens.size(), 8192); i < s.tokens.size(); i++) m_.notice(s.tokens[i]);
    static const double kPrior[kEchoBins] = {0.3, 0.4, 0.5, 0.55, 0.65, 0.75, 0.85, 0.92, 0.2, 0.3, 0.45, 0.7, 0.85, 0.95, 0.98}; double usual = 0; for (double p : recent_) usual += p / recent_.size();  // how often the look-ahead layer is right
    bool looking_back = false; for (;;) {
        // Copying costs nothing, so it goes first wherever it is at least as reliable. The look-ahead layer cannot take over after that.
        int kind = 0; const int64_t from = echo && !always && (int)t.size() <= std::min(room, kMostEcho) ? echo_.find(s.tokens, t, kind) : -1;
        if (from >= 0) {
            const int b = kBins + kind; const double c = chance(b, kPrior[kind]); const int64_t n = (int64_t)s.tokens.size();
            if ((looking_back || ahead == 0 || c >= usual || (int)t.size() > ahead) && (copied <= 0 || sure * c * copied > extra)) { t.push_back(from < n ? s.tokens[from] : t[from - n]); bins.push_back(b); sure *= c; looking_back = true; stats.echoed++; continue; }
        }
        if (looking_back || (int)t.size() > ahead) break;
        const double before = now_s();
        if (!always && !recent_.empty() && lambda > 0 && idle_ < 24) {  // is a guess worth making? judged by the latest ones
            double gain = 0; for (double p : recent_) gain += std::max(0.0, sure * p * lambda - extra);
            if (gain / recent_.size() <= guess_cost_) break;
        }
        if (!m_.guess(s, (int)t.size() - 1, t.back(), g_)) break;
        idle_ = 0; stats.tried++; const int k = greedy(sp_) ? g_.top[0].second : draw(m_.tok, g_.top, choices(sp_), sp_, seed_, drawn_ + t.size() - 1);  // with the very noise the real token will get
        double p = g_.p; if (!greedy(sp_)) for (auto& c : g_.top) if (c.second == k) p = g_.p * std::exp(double(c.first) - g_.top[0].first);
        const double c = chance(bin(p), p), cost = now_s() - before; guess_cost_ = guess_cost_ > 0 ? 0.9 * guess_cost_ + 0.1 * cost : cost;
        if (recent_.size() < 64) recent_.push_back(c); else recent_[at_++ % 64] = c;
        if (!always && lambda > 0 && sure * c * lambda <= extra) break;
        t.push_back(k); bins.push_back(bin(p)); sure *= c;
    }
    idle_++; const double t1 = now_s(); m_.time.draft += t1 - t0;
    const int n = (int)t.size(), V = m_.vocab_out(); if (lg_.size() < size_t(n) * V) lg_.resize(size_t(n) * V);
    m_.forward(s, t.data(), n, lg_.data(), n); const double pass = now_s() - t1; stats.steps++; stats.guessed += n - 1;
    const double f = 0.97; w_ = f * w_ + 1; wn_ = f * wn_ + n; wt_ = f * wt_ + pass; wnn_ = f * wnn_ + double(n) * n; wnt_ = f * wnt_ + n * pass;
    int keep = 0, k = token;
    while (keep < n) {
        k = pick(&lg_[size_t(keep) * V]); keep++; stats.tokens++; ended = !take(k);
        if (keep < n) { const int b = bins[keep - 1]; for (double* x : {&right_[b], &seen_[b]}) *x *= 0.98; seen_[b] += 1; right_[b] += t[keep] == k; stats.echo_right += b >= kBins && t[keep] == k; }
        if (ended || keep == n || t[keep] != k) break;
        stats.accepted++;
    }
    m_.accept(s, keep); double &time = time_[looking_back], &made = tokens_[looking_back]; time = 0.98 * time + (now_s() - t0); made = 0.98 * made + keep; return k;
}

}  // namespace mk
