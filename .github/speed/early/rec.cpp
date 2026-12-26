// Lets the model answer some prompts, and writes down for every word: the state in front of the head after some layers, the look-ahead
// block's own state for the same word, the n-gram value of the word, and what a wrong guess in its place had led to.
//   rec MODEL RAM OUT PROMPTS WORDS [SECONDS]     PROMPTS: a line each, "T " (text) or "C " (code) in front. Stops after SECONDS at the end of a pass.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <set>

#include "qwen4.h"
using namespace mk;
static double noise(uint64_t seed, uint64_t at, int token) {  // as in decode.cpp
    uint64_t x = seed + at * 0x9E3779B97F4A7C15ull + uint64_t(token + 1) * 0xD1B54A32D192ED03ull;
    for (uint64_t k : {0xBF58476D1CE4E5B9ull, 0x94D049BB133111EBull}) { x ^= x >> 30; x *= k; x ^= x >> 27; } x ^= x >> 31;
    return -std::log(-std::log((double(x >> 11) + 0.5) / 9007199254740992.0));
}
static int draw(const std::vector<std::pair<float, int>>& top, uint64_t seed, uint64_t at) {
    double sum = 0, cut = 0, best = 0; int won = 0; const int n = (int)std::min<size_t>(20, top.size()); for (int i = 0; i < n; i++) sum += std::exp(double(top[i].first) - top[0].first);
    for (int i = 0; i < n && cut < .95 * sum; i++) { const double l = double(top[i].first) - top[0].first, v = l + noise(seed, at, top[i].second); cut += std::exp(l); if (!i || v > best) { best = v; won = top[i].second; } } return won;
}
int main(int c, char** v) {
    if (c < 6) { std::puts("rec MODEL RAM OUT PROMPTS WORDS [SECONDS]"); return 1; }
    Options o; o.path = v[1]; o.ram = uint64_t(std::atof(v[2]) * 1e9); o.context = 4096; Qwen4 m(o); if (!m.can_guess()) { std::puts("this model has no look-ahead block"); return 1; }
    const int words = std::atoi(v[5]), D = m.c.dim, Ls = m.c.layers, V = m.vocab_out(); const double t0 = now_s(), limit = c > 6 ? std::atof(v[6]) : 1e9;
    std::vector<int> at; for (int l : {8, 13, 17, 20, 23, 26, 29, 32, 36}) { l = std::max(1, l * Ls / 40); if (l < Ls && (at.empty() || l > at.back())) at.push_back(l); } m.watched.assign(Ls + 1, 0); for (int l : at) m.watched[l] = 1;
    // state[k][row]: k = 0 n-gram value, 1.. layers, last: the end; ahead: of the guess made last
    std::vector<std::vector<float>> state(at.size() + 2, std::vector<float>(size_t(2) * D)); std::vector<float> ahead(D); bool on = false;
    m.watch = [&](int what, const float* x, int n) {
        if (what < 0) { std::copy_n(x, D, ahead.data()); return; } if (!on || n > 2) return;
        const size_t k = what == 0 ? 0 : what == Ls ? at.size() + 1 : size_t(std::find(at.begin(), at.end(), what) - at.begin()) + 1; std::copy_n(x, size_t(n) * D, state[k].data());
    };
    FILE* f = std::fopen(v[3], "wb"); if (!f) { std::puts("cannot write"); return 1; } const int head[] = {0x52454131, D, (int)at.size()}; std::fwrite(head, 4, 3, f); std::fwrite(at.data(), 4, at.size(), f);
    std::vector<uint16_t> half(D); auto put = [&](const float* x) { for (int i = 0; i < D; i++) half[i] = float_to_half(std::clamp(x[i], -65000.f, 65000.f)); std::fwrite(half.data(), 2, D, f); };
    std::set<int> seen; std::ifstream in(v[4]); std::string line; int reply = 0, rows = 0, passes = 0, right = 0, made = 0; const int stop = m.tok.special("<|im_end|>"); std::vector<float> lg(size_t(2) * V), zero(D); std::vector<std::pair<float, int>> top;
    while (std::getline(in, line) && now_s() - t0 < limit) {
        if (line.size() < 3) continue; const bool code = line[0] == 'C'; const uint64_t seed = 100 + reply;
        std::vector<int> p; auto sp = [&](const char* n) { const int id = m.tok.special(n); if (id >= 0) p.push_back(id); }; auto tx = [&](const std::string& s) { for (int x : m.tok.encode(s)) p.push_back(x); };
        sp("<|im_start|>"); tx("user\n" + line.substr(2)); sp("<|im_end|>"); tx("\n"); sp("<|im_start|>"); tx("assistant\n"); sp("<think>"); tx("\n\n"); sp("</think>"); tx("\n\n");
        for (int x : p) m.notice(x); auto s = m.new_state(""); on = false; m.forward(*s, p.data(), (int)p.size(), lg.data(), 1); on = true; m.accept(*s, (int)p.size());
        auto pick = [&](const float* l, uint64_t place) { m.best(l, m.vocab, 64, top); for (auto& x : top) seen.insert(x.second); for (int i = 0; i < 16; i++) m.notice(top[i].second); return draw(top, seed, place); };
        int x = pick(lg.data(), 0), last = -1, count = 0; bool wrong = false; std::vector<float> behind(D); std::vector<int> text;  // x is the word at place `count`
        while (count < words && x != stop && now_s() - t0 < limit) {
            Guess g; std::vector<float> b[2]; int w[2]; for (int i = 0; i < 2; i++) { if (!m.guess(*s, i, i ? w[0] : x, g)) { std::puts("no guess"); return 1; } b[i] = ahead; w[i] = draw(g.top, seed, count + 1 + i); for (auto& e : g.top) seen.insert(e.second); }
            const int t[2] = {x, w[0]}; m.forward(*s, t, 2, lg.data(), 2); passes++; made++; int keep = 0, next = x; const int base = last;
            for (int i = 0; i < 2; i++) {
                const int fed = next; next = pick(&lg[size_t(i) * V], count + 1); seen.insert(next); const int r[] = {reply, code, i + 1, fed, next, w[i], i ? 0 : wrong, base}; std::fwrite(r, 4, 8, f);
                put(&state.back()[size_t(i) * D]); put(b[i].data()); put(&state[0][size_t(i) * D]); put(!i && wrong ? behind.data() : zero.data()); for (size_t k = 0; k < at.size(); k++) put(&state[k + 1][size_t(i) * D]);
                last = rows++; count++; keep++; text.push_back(fed); if (i || next != w[0]) break; right++; if (next == stop) break;
            }
            wrong = keep == 1 && next != w[0]; if (wrong) std::copy_n(&state.back()[D], D, behind.data()); m.accept(*s, keep); x = next;
        }
        std::fprintf(stderr, "reply %d (%s): %d words, %.0f s. %.120s\n", reply, code ? "code" : "text", count, now_s() - t0, m.tok.decode(text).c_str()); reply++;
    }
    std::fclose(f); f = std::fopen((std::string(v[3]) + ".words").c_str(), "wb"); const int n = (int)seen.size(); std::fwrite(&n, 4, 1, f); for (int x : seen) std::fwrite(&x, 4, 1, f); std::vector<float> row(D); for (int x : seen) { m.head_row(x, row.data()); put(row.data()); } std::fclose(f);
    std::printf("%d words of %d replies in %d passes, %.0f s; first guess right %.3f; %d different words in the lists\n", rows, reply, passes, now_s() - t0, double(right) / std::max(1, made), n);
}
