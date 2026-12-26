// rec MODEL IDS OUT SECONDS TEMP D RAM : passes with D guesses of the look-ahead block; keeps what is right; records guesses' and true distributions
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include "model.h"
namespace mk { extern std::vector<std::pair<float, int>> g_full; extern double g_lse; extern bool g_exact; }
using namespace mk;
static double noise(uint64_t seed, uint64_t at, int token) {
    uint64_t x = seed + at * 0x9E3779B97F4A7C15ull + uint64_t(token + 1) * 0xD1B54A32D192ED03ull;
    for (uint64_t k : {0xBF58476D1CE4E5B9ull, 0x94D049BB133111EBull}) { x ^= x >> 30; x *= k; x ^= x >> 27; } x ^= x >> 31;
    return -std::log(-std::log((double(x >> 11) + 0.5) / 9007199254740992.0));
}
static double T;
static int draw(const std::vector<std::pair<float, int>>& top, int k, uint64_t seed, uint64_t at) {
    if (T <= 0) return top[0].second;
    std::vector<double> l; double sum = 0; for (int i = 0; i < std::min(k, (int)top.size()); i++) { l.push_back((top[i].first - top[0].first) / T); sum += std::exp(l.back()); }
    double cut = 0, best = 0; int won = 0; for (size_t i = 0; i < l.size() && cut < 0.95 * sum; i++) { cut += std::exp(l[i]); const double v = l[i] + noise(seed, at, top[i].second); if (!i || v > best) { best = v; won = top[i].second; } }
    return won;
}
int main(int c, char** v) {
    if (c < 8) return 2;
    const double start = now_s(); Options o; o.path = v[1]; const double lim = atof(v[4]); const int D = atoi(v[6]); T = atof(v[5]); o.ram = uint64_t(atof(v[7]) * 1e9);
    auto mp = open_model(o); Model& m = *mp; std::vector<int> ids; { std::ifstream f(v[2]); int x; while (f >> x) ids.push_back(x); }
    auto s = m.new_state(); const int V = m.vocab_out(), n = (int)ids.size(); std::vector<float> lg(size_t(D + 1) * V); double t0 = now_s();
    for (int i = 0; i < n; i += 1024) m.forward(*s, &ids[i], std::min(1024, n - i), lg.data(), i + 1024 >= n); m.accept(*s, (int)s->fresh.size()); fprintf(stderr, "prompt %d in %.1f s, %d slots\n", n, now_s() - t0, m.ws->slots());
    for (int i = std::max(0, n - 8192); i < n; i++) m.notice(ids[i]);
    std::vector<std::pair<float, int>> top; FILE* f = fopen(v[3], "wb"); uint64_t at = 0; auto w = [&](const void* p, size_t k) { fwrite(p, 1, k, f); };
    auto row = [&](int r) { const float* l = &lg[size_t(r) * V]; m.best(l, m.vocab, 24, top); double z = 0; for (int i = 0; i < m.vocab; i++) z += std::exp(double(l[i]) - top[0].first); return float(std::log(z) + top[0].first); };
    row(0); for (int i = 0; i < 16; i++) m.notice(top[i].second); int tok = draw(top, 20, 1, at++); int passes = 0, made = 0; t0 = now_s(); g_exact = true; bool done = false;
    while (!done && now_s() - start < lim) {
        std::vector<int> t{tok}; Guess g; const int32_t h[3] = {0x5ACE, D, tok}; w(h, 12);
        for (int d = 0; d < D; d++) {
            const double a = now_s(); if (!m.guess(*s, d, t.back(), g)) { fprintf(stderr, "no guess\n"); return 1; }
            const float x[3] = {float(g.p), float(g_lse), float((now_s() - a) * 1e3)}; const int k = draw(g.top, 20, 1, at + d); t.push_back(k); w(&k, 4); w(x, 12); w(g.top.data(), 32 * 8); w(g_full.data(), 32 * 8);
        }
        m.ws->stats = {}; m.time = {}; const double a = now_s(); m.forward(*s, t.data(), D + 1, lg.data(), D + 1); const float x[3] = {float((now_s() - a) * 1e3), float(m.ws->stats.bytes_read / 1e6), float(m.time.io_wait * 1e3)}; w(x, 12);
        int keep = 0; bool live = true;
        for (int r = 0; r <= D; r++) {
            const float z = row(r); w(&z, 4); w(top.data(), 24 * 8);
            if (live) { for (int i = 0; i < 16; i++) m.notice(top[i].second); tok = draw(top, 20, 1, at++); keep++; if (m.tok.is_control(tok) && m.tok.name(tok) == "<|im_end|>") { done = true; live = false; } if (r < D && t[r + 1] != tok) live = false; }
        }
        w(&keep, 4); w(&tok, 4); m.accept(*s, keep); passes++; made += keep;
    }
    fclose(f); fprintf(stderr, "%d passes, %d tokens, %.1f s\n%s\n", passes, made, now_s() - t0, m.tok.decode(std::vector<int>(s->tokens.begin() + n, s->tokens.end())).c_str());
}
