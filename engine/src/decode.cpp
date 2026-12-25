#include "decode.h"

#include <algorithm>
#include <cmath>

#include "draft.h"

namespace mk {

int sample(const float* l, int n, const Sampling& s, std::mt19937_64& rng) {
    if (s.temperature <= 0 || s.top_k == 1) return int(std::max_element(l, l + n) - l);
    const int k = std::clamp(s.top_k > 0 ? s.top_k : 1000, 1, std::min(n, 1000));
    std::vector<std::pair<float, int>> top; top.reserve(k + 1); auto worse = [](auto& a, auto& b) { return a.first != b.first ? a.first > b.first : a.second < b.second; };
    for (int i = 0; i < n; i++) {
        if ((int)top.size() == k && l[i] <= top.front().first) continue;
        top.push_back({l[i], i}); std::push_heap(top.begin(), top.end(), worse); if ((int)top.size() > k) { std::pop_heap(top.begin(), top.end(), worse); top.pop_back(); }
    }
    std::sort(top.begin(), top.end(), worse);
    std::vector<double> p; double sum = 0; for (auto& t : top) { p.push_back(std::exp((t.first - top[0].first) / s.temperature)); sum += p.back(); }
    double cut = 0; size_t m = 0; while (m < p.size() && cut < s.top_p * sum) cut += p[m++];
    double r = std::uniform_real_distribution<double>(0, cut)(rng); for (size_t i = 0; i < m; i++) if ((r -= p[i]) <= 0) return top[i].second;
    return top[0].second;
}

Decoder::Decoder(Model& m, const Sampling& s, uint64_t seed) : m_(m), sp_(s), rng_(seed) {}

int Decoder::step(State& s, int token, const std::function<bool(int)>& take, bool& ended) {
    std::vector<int> t{token}; const double t0 = now_s();
    if (m_.draft && s.draft && most > 0) for (int g : m_.draft->propose(*s.draft, s.len(), token, most, p_min)) t.push_back(g);
    m_.time.draft += now_s() - t0;
    const int n = (int)t.size(), V = m_.vocab_out(); if (lg_.size() < size_t(n) * V) lg_.resize(size_t(n) * V);
    m_.forward(s, t.data(), n, lg_.data(), n); stats.steps++; stats.drafted += n - 1;
    int keep = 0, k = token;
    while (keep < n) {
        k = pick(&lg_[size_t(keep) * V]); keep++; stats.tokens++; ended = !take(k);
        if (ended || keep == n || t[keep] != k) break;
        stats.accepted++;
    }
    m_.accept(s, keep); return k;
}

}  // namespace mk
