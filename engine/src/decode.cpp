#include "decode.h"

#include <algorithm>
#include <cmath>

namespace mk {

static bool better(const std::pair<float, int>& a, const std::pair<float, int>& b) { return a.first != b.first ? a.first > b.first : a.second < b.second; }

// One draw from candidates sorted best first.
static int draw(const std::vector<std::pair<float, int>>& top, int k, const Sampling& s, std::mt19937_64& rng) {
    std::vector<double> p; double sum = 0; for (int i = 0; i < std::min(k, (int)top.size()); i++) { p.push_back(std::exp((top[i].first - top[0].first) / s.temperature)); sum += p.back(); }
    double cut = 0; size_t m = 0; while (m < p.size() && cut < s.top_p * sum) cut += p[m++];
    double r = std::uniform_real_distribution<double>(0, cut)(rng); for (size_t i = 0; i < m; i++) if ((r -= p[i]) <= 0) return top[i].second;
    return top[0].second;
}
static bool greedy(const Sampling& s) { return s.temperature <= 0 || s.top_k == 1; }
static int choices(const Sampling& s) { return std::clamp(s.top_k > 0 ? s.top_k : 1000, 1, 1000); }

int sample(const float* l, int n, const Sampling& s, std::mt19937_64& rng) {
    if (greedy(s)) return int(std::max_element(l, l + n) - l);
    const int k = std::min(n, choices(s)); std::vector<std::pair<float, int>> top; top.reserve(k + 1);
    for (int i = 0; i < n; i++) {
        if ((int)top.size() == k && l[i] <= top.front().first) continue;
        top.push_back({l[i], i}); std::push_heap(top.begin(), top.end(), better); if ((int)top.size() > k) { std::pop_heap(top.begin(), top.end(), better); top.pop_back(); }
    }
    std::sort(top.begin(), top.end(), better); return draw(top, k, s, rng);
}

Decoder::Decoder(Model& m, const Sampling& s, uint64_t seed) : m_(m), sp_(s), rng_(seed) {}

double Decoder::per_guess() const {
    if (w_ <= 0) return 0;
    // Least squares, leaning towards 30% of a single-token pass while there is little to go by.
    const double n = wn_ / w_, t = wt_ / w_, prior = 0.3 * t / (1 + 0.3 * (n - 1)), vn = wnn_ - w_ * n * n, vt = wnt_ - w_ * n * t;
    return std::max(0.0, (vt + 2 * prior) / (vn + 2));
}

int Decoder::step(State& s, int token, const std::function<bool(int)>& take, bool& ended) {
    std::vector<int> t{token}; std::vector<int> bins; const double t0 = now_s(); double sure = 1; const int most_now = m_.can_guess() ? (int)std::min<int64_t>(most, s.room() - 1) : 0;
    std::mt19937_64 rng = rng_;  // guesses use the very draws that the real tokens will use, which makes them match more often
    const double lambda = per_token(), extra = per_guess();
    while ((int)t.size() <= most_now) {
        const double before = now_s();
        if (!always && !recent_.empty() && lambda > 0 && idle_ < 24) {  // is a guess worth making? judged by the latest ones
            double gain = 0; for (double p : recent_) gain += std::max(0.0, sure * p * lambda - extra);
            if (gain / recent_.size() <= guess_cost_) break;
        }
        if (!m_.guess(s, (int)t.size() - 1, t.back(), g_)) break;
        idle_ = 0; stats.tried++; const int k = greedy(sp_) ? g_.top[0].second : draw(g_.top, choices(sp_), sp_, rng);
        double p = g_.p; if (!greedy(sp_)) for (auto& c : g_.top) if (c.second == k) p = g_.p * std::exp(double(c.first) - g_.top[0].first);
        const double c = chance(p), cost = now_s() - before; guess_cost_ = guess_cost_ > 0 ? 0.9 * guess_cost_ + 0.1 * cost : cost;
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
        if (keep < n) { const int b = bins[keep - 1]; for (double* x : {&right_[b], &seen_[b]}) *x *= 0.98; seen_[b] += 1; right_[b] += t[keep] == k; }
        if (ended || keep == n || t[keep] != k) break;
        stats.accepted++;
    }
    m_.accept(s, keep); time_ = 0.98 * time_ + (now_s() - t0); tokens_ = 0.98 * tokens_ + keep; return k;
}

}  // namespace mk
