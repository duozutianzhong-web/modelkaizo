// Lets Qwen3-0.6B write many answers side by side (or reads given ones) and records what a drafter needs.
// rec MODEL PROMPTS(ids, one line each) OUT.bin STEPS WAYS FROM TO SEED ; one state holds the conversations interleaved
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <cstring>
#include <algorithm>
#include <cmath>
#include <ctime>
#include "decode.h"
namespace mk { extern int g_ways; extern void (*g_seen)(int, const float*, int); }
using namespace mk;
static std::vector<float> aux; static int W = 1;
static void seen(int l, const float* x, int n) { const int k = l == 1 ? 0 : l == 13 ? 1 : l == 24 ? 2 : -1; if (k < 0) return; for (int t = 0; t < n; t++) std::memcpy(&aux[(size_t(t) * 3 + k) * 1024], x + size_t(t) * 1024, 4096); }
static uint64_t rs; static double uni() { rs += 0x9E3779B97F4A7C15ull; uint64_t x = rs; x = (x ^ x >> 30) * 0xBF58476D1CE4E5B9ull; x = (x ^ x >> 27) * 0x94D049BB133111EBull; x ^= x >> 31; return (double(x >> 11) + .5) / 9007199254740992.0; }
int main(int c, char** v) {
    Options o; o.path = v[1]; o.threads = 2; o.max_batch = 32; o.ram = uint64_t(1.45e9); const int steps = atoi(v[4]); W = atoi(v[5]); const int from = atoi(v[6]), to = atoi(v[7]); rs = atoll(v[8]) * 1000003;
    o.context = (steps + 16) * W; auto m = open_model(o); const int V = m->vocab, D = 1024; aux.resize(size_t(W) * 3 * D); g_ways = W; g_seen = seen;
    std::vector<std::vector<int>> pr; { std::ifstream f(v[2]); std::string s; while (std::getline(f, s)) { std::istringstream i(s); std::vector<int> r; int x; while (i >> x) r.push_back(x); if (!r.empty()) pr.push_back(r); } }
    std::vector<float> lg(size_t(W) * m->vocab_out()); FILE* out = std::fopen(v[3], "ab"); const double t0 = now_s(), limit = atof(v[9]); long made = 0; double inside = 0;
    for (int a = from; a + W <= std::min<int>(to, pr.size()); a += W) {
        auto s = m->new_state(); std::vector<int> cur(W); std::vector<char> done(W, 0); std::vector<std::vector<uint8_t>> rec(W); std::vector<int> count(W, 0);
        for (int b = 0; b < W; b++) cur[b] = pr[a + b][0];
        for (int st = 0; st < steps; st++) {
            const double t1 = now_s(); m->forward(*s, cur.data(), W, lg.data(), W); m->accept(*s, W); inside += now_s() - t1;
            for (int b = 0; b < W; b++) {
                std::vector<std::pair<float, int>> top; float* l = &lg[size_t(b) * m->vocab_out()]; m->best(l, V, 32, top); m->K.softmax(&lg[size_t(b) * m->vocab_out()], V); const double z = 1 / std::max(1e-30, double(l[top[0].second]));
                const int fed = cur[b], given = st + 1 < (int)pr[a + b].size(); int next;
                if (given) next = pr[a + b][st + 1]; else { double sum = 0, cut = 0; for (int i = 0; i < 20; i++) sum += std::exp(double(top[i].first - top[0].first)); int k = 0; for (; k < 20 && cut < .95 * sum; k++) cut += std::exp(double(top[k].first - top[0].first)); double r = uni() * cut; next = top[k - 1].second; for (int i = 0; i < k; i++) { r -= std::exp(double(top[i].first - top[0].first)); if (r <= 0) { next = top[i].second; break; } } }
                if (!done[b]) {  // record: id, was it given, 3*1024 half floats, 32 ids, 32 log probabilities
                    auto& R = rec[b]; const size_t at = R.size(); R.resize(at + 8 + 3 * D * 2 + 32 * 8); uint8_t* p = &R[at]; std::memcpy(p, &fed, 4); std::memcpy(p + 4, &given, 4); m->K.to_half(&aux[size_t(b) * 3 * D], (uint16_t*)(p + 8), 3 * D); p += 8 + 6 * D;
                    for (int i = 0; i < 32; i++) { std::memcpy(p + 4 * i, &top[i].second, 4); const float lp = float(top[i].first - top[0].first - std::log(z)); std::memcpy(p + 128 + 4 * i, &lp, 4); } count[b]++; made += !given;
                    if (!given && (next == 151645 || next == 151643)) done[b] = 1;
                }
                cur[b] = next;
            }
            if (now_s() - t0 > limit) { std::printf("stopped at step %d\n", st); break; }
            if (std::all_of(done.begin(), done.end(), [](char x) { return x; })) break;
        }
        for (int b = 0; b < W; b++) { int h[2] = {a + b, count[b]}; std::fwrite(h, 4, 2, out); std::fwrite(rec[b].data(), 1, rec[b].size(), out); } std::fflush(out);
        std::printf("prompts %d-%d, %ld tokens written, %.0f s (model %.0f s; attention %.0f, feed forward %.0f, head %.0f), processor %.0f s, %.2f GB\n", a, a + W - 1, made, now_s() - t0, inside, m->time.attn, m->time.moe, m->time.head, double(clock()) / CLOCKS_PER_SEC, peak_rss_bytes() / 1e9); std::fflush(stdout);
        if (now_s() - t0 > limit) { std::printf("next %d\n", a + W); break; }
    }
}
