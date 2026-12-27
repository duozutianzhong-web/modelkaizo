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
static bool greedy(const Sampling& s) { return s.temperature <= 0 || s.top_k == 1; }
static int choices(const Sampling& s) { return greedy(s) ? s.home == Script::NONE ? 1 : 20 : std::clamp(s.top_k > 0 ? s.top_k : 1000, 1, 1000); }
// One draw from candidates sorted best first. The highest sum of logit / temperature and noise wins, which picks every token with
// exactly its probability. A guess that adds the same noise to slightly different logits mostly finds the same winner.
int draw(const Tokenizer& tok, const std::vector<std::pair<float, int>>& top, int k, const Sampling& s, uint64_t seed, uint64_t at) {
    k = std::min(k, (int)top.size()); std::vector<char> out; strangers(tok, top, k, s.home, out, s.latin, s.own, s.prose);
    if (greedy(s)) return top[std::find(out.begin(), out.end(), 0) - out.begin()].second;  // the best that is no slip: there always is one
    std::vector<double> l(k); double sum = 0; for (int i = 0; i < k; i++) { l[i] = (top[i].first - top[0].first) / s.temperature; if (!out[i]) sum += std::exp(l[i]); }
    double cut = 0, best = 0; int won = -1; for (int i = 0; i < k && cut < s.top_p * sum; i++) { if (out[i]) continue; cut += std::exp(l[i]); const double v = l[i] + noise(seed, at, top[i].second); if (won < 0 || v > best) { best = v; won = top[i].second; } }
    return won;
}

Sampling recommended(const PackDir& d, bool thinking) {
    Sampling s; if (d.text("architecture") == "qwen4exp") {  // a GGUF has only one set, theirs for thinking. They also recommend 1.5 for presence without it: that brought Chinese words into 7 of 12 Japanese stories, against 1 with nothing
        s.temperature = 0.7; s.top_p = thinking ? 0.95 : 0.8; return s;
    }
    s.temperature = d.r("sampling.temp", 0.7); s.top_p = d.r("sampling.top_p", 0.95); s.top_k = (int)d.r("sampling.top_k", 20); return s;
}

static uint64_t run_of(const int* t, int n, int next) { uint64_t h = (uint64_t)n; for (int i = 0; i <= n - 1; i++) h = (h ^ uint32_t(i < n - 1 ? t[i] : next)) * 0x9E3779B97F4A7C15ull, h ^= h >> 29; return h; }
void Decoder::unlike(const std::vector<std::vector<int>>& old, const std::vector<std::vector<int>>& free) {
    const auto all = [](const std::vector<std::vector<int>>& l, auto&& f) { for (auto& t : l) for (auto& [n, less] : kLess) for (size_t i = 0; i + n <= t.size(); i++) f(run_of(&t[i], n, t[i + n - 1])); };
    old_.clear(); all(old, [&](uint64_t h) { old_.insert(h); }); all(free, [&](uint64_t h) { old_.erase(h); });
}

int Decoder::pick(const float* logits) {
    const int k = choices(sp_); const bool less = sp_.presence > 0 && !greedy(sp_); const auto again = [&](int t) { return less && said_.count(t); };
    // What has been said moves down, and what was behind it up: k that are new have to be among them.
    for (int most = less ? k + 64 : std::max(k, 16);; most *= 4) { m_.best(logits, m_.vocab, most, top_); if (!less || most >= m_.vocab || std::count_if(top_.begin(), top_.end(), [&](auto& x) { return !again(x.second); }) >= k) break; }
    for (size_t i = 0; i < std::min<size_t>(16, top_.size()); i++) m_.notice(top_[i].second);
    if (less) { for (auto& x : top_) if (again(x.second)) x.first -= (float)sp_.presence; std::sort(top_.begin(), top_.end(), better); }
    if (apart_ && !old_.empty()) {
        for (auto& x : top_) for (auto& [n, less] : kLess) if ((int)tail_.size() >= n - 1 && old_.count(run_of(tail_.data() + tail_.size() - (n - 1), n, x.second))) x.first -= less;
        std::sort(top_.begin(), top_.end(), better);
    }
    if (!never_.empty()) std::erase_if(top_, [&](auto& x) { return std::find(never_.begin(), never_.end(), x.second) != never_.end(); });
    const int won = k == 1 ? top_[0].second : draw(m_.tok, top_, k, sp_, seed_, drawn_++); if (less) said_.insert(won); if (apart_) { if (tail_.size() > 4 * kRun) tail_.erase(tail_.begin(), tail_.end() - kRun); tail_.push_back(won); } else tail_.clear(); return won;
}

Decoder::Decoder(Model& m, const Sampling& s, uint64_t seed) : m_(m), sp_(s), seed_(seed) {}

double Decoder::per_guess() const {
    if (w_ <= 0) return per_token() / 2;  // nothing is measured yet
    // Least squares, leaning towards 30% of a single-token pass while there is little to go by.
    const double n = wn_ / w_, t = wt_ / w_, prior = 0.3 * t / (1 + 0.3 * (n - 1)), vn = wnn_ - w_ * n * n, vt = wnt_ - w_ * n * t;
    return std::max(0.0, (vt + 2 * prior) / (vn + 2));
}

static uint32_t run_hash(const int* end, int n) { uint64_t h = 0; for (int i = 1; i <= n; i++) h = (h ^ (uint32_t)end[-i]) * 0x9E3779B97F4A7C15ull; return uint32_t(h >> 48); }
void Echo::learn(const std::vector<int>& t) {
    const int64_t n = (int64_t)t.size(); if (at_[0].empty() || n < done_) { for (auto& a : at_) a.assign(1 << 16, -1); done_ = 0; }
    done_ = std::max(done_, n - kSpan);
    for (; done_ < n; done_++) for (int r = 0; r < 2; r++) if (done_ + 1 >= kRuns[r]) at_[r][run_hash(&t[done_] + 1, kRuns[r])] = (int32_t)done_;
}
int64_t Echo::find(const std::vector<int>& t, const std::vector<int>& tail, int& len) const {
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

int Decoder::step(State& s, int token, const std::function<bool(int)>& take, bool& ended) {
    std::vector<int> t{token}; std::vector<int> bins; const double t0 = now_s(); double sure = 1; const int room = (int)std::min<int64_t>(kUndo, s.room() - 1), ahead = m_.can_guess() ? std::min(most, room) : 0;
    const double lambda = per_token(), extra = per_guess(); if (echo) echo_.learn(s.tokens);
    if (!stats.steps) for (size_t i = s.tokens.size() - std::min<size_t>(s.tokens.size(), 8192); i < s.tokens.size(); i++) m_.notice(s.tokens[i]);
    static const double kPrior[kEchoBins] = {0.3, 0.4, 0.5, 0.55, 0.65, 0.75, 0.85, 0.92}; double usual = 0; for (double p : recent_) usual += p / recent_.size();  // how often the look-ahead layer is right
    for (bool looking_back = false;;) {
        // Copying costs nothing, so it goes first wherever it is at least as reliable. The look-ahead layer cannot take over after that.
        int len = 0; const int64_t from = echo && !always && (int)t.size() <= std::min(room, kMostEcho) ? echo_.find(s.tokens, t, len) : -1;
        if (from >= 0) {
            const int b = echo_bin(len); const double c = chance(b, kPrior[b - kBins]); const int64_t n = (int64_t)s.tokens.size();
            if ((looking_back || ahead == 0 || c >= usual || (int)t.size() > ahead) && (!stats.steps || sure * c * lambda > extra)) { t.push_back(from < n ? s.tokens[from] : t[from - n]); bins.push_back(b); sure *= c; looking_back = true; stats.echoed++; continue; }
        }
        if (looking_back || (int)t.size() > ahead) break;
        const double before = now_s();
        if (!always && recent_.size() >= 16 && idle_ < 24) {  // is a guess worth making? judged by the latest ones, once there are enough
            double gain = 0; for (double p : recent_) gain += std::max(0.0, sure * p * lambda - extra);
            if (gain / recent_.size() <= guess_cost_) break;
        }
        if (!m_.guess(s, (int)t.size() - 1, t.back(), g_)) break;
        idle_ = 0; stats.tried++; double all = 1; const float first = g_.top[0].first;
        if (sp_.presence > 0 && !greedy(sp_)) { for (auto& c : g_.top) if (said_.count(c.second) || std::find(t.begin() + 1, t.end(), c.second) != t.end()) all -= g_.p * std::exp(double(c.first) - first) * (1 - std::exp(-sp_.presence)), c.first -= (float)sp_.presence; std::sort(g_.top.begin(), g_.top.end(), better); }
        const int k = choices(sp_) == 1 ? g_.top[0].second : draw(m_.tok, g_.top, choices(sp_), sp_, seed_, drawn_ + t.size() - 1);  // with the very noise the real token will get
        double p = g_.p; for (auto& c : g_.top) if (c.second == k) p = g_.p * std::exp(double(c.first) - first) / all;
        const double c = chance(bin(p), expected(p)), cost = now_s() - before; guess_cost_ = guess_cost_ > 0 ? 0.9 * guess_cost_ + 0.1 * cost : cost;
        if (recent_.size() < 64) recent_.push_back(c); else recent_[at_++ % 64] = c;
        if (!always && sure * c * lambda <= extra) break;
        t.push_back(k); bins.push_back(bin(p)); sure *= c;
    }
    idle_++; const double t1 = now_s(); m_.time.draft += t1 - t0;
    const int n = (int)t.size(), V = m_.vocab_out(); if (!lg_.p) lg_.reset(size_t(kUndo + 1) * V * 4);  // only what is written takes RAM
    float* lg = lg_.as<float>(); m_.forward(s, t.data(), n, lg, n); const double pass = now_s() - t1; stats.steps++; stats.guessed += n - 1;
    const double f = 0.97; w_ = f * w_ + 1; wn_ = f * wn_ + n; wt_ = f * wt_ + pass; wnn_ = f * wnn_ + double(n) * n; wnt_ = f * wnt_ + n * pass;
    int keep = 0, k = token;
    while (keep < n) {
        k = pick(lg + size_t(keep) * V); keep++; stats.tokens++; ended = !take(k);
        if (keep < n) { const int b = bins[keep - 1]; for (double* x : {&right_[b], &seen_[b]}) *x *= 0.98; seen_[b] += 1; right_[b] += t[keep] == k; stats.echo_right += b >= kBins && t[keep] == k; }
        if (ended || keep == n || t[keep] != k) break;
        stats.accepted++;
    }
    m_.accept(s, keep); time_ = 0.98 * time_ + (now_s() - t0); tokens_ = 0.98 * tokens_ + keep; return k;
}

}  // namespace mk
