// How much of the attention index would a token still read if safe upper bounds let the engine skip the rest, with exactly the
// same choice of blocks? Answers it for a real conversation. Prints figures only: no text, no token numbers, no vectors, no paths.
//
// Build in the folder `engine` (the linker has to accept a second mk::kernels(): the one here records the queries):
//   Linux:          cmake -S . -B build && cmake --build build -j --target mk
//                   g++ -O3 -std=c++20 -Isrc ../tools/index_bounds.cpp -Wl,--allow-multiple-definition build/libmk.a -lpthread -o index_bounds
//   Windows, MinGW: the same with -static, and -lws2_32 -lpsapi -lshell32 instead of -lpthread
//   Windows, MSVC:  cmake --build build --config Release --target mk
//                   cl /O2 /std:c++20 /utf-8 /EHsc /MT /DNOMINMAX /DWIN32_LEAN_AND_MEAN /D_WIN32_WINNT=0x0A00 /Isrc ..\tools\index_bounds.cpp build\Release\mk.lib ws2_32.lib psapi.lib shell32.lib /link /FORCE:MULTIPLE
// Run, with the chat program closed:
//   index_bounds --model model.mkp --conversation FOLDER --work EMPTY_FOLDER [--state NAME] [--text FILE] [--isa avx2] [--ram 6]
//                [--threads 4] [--context 1310720] [--tokens 96] [--passes 16] [--no-state] [--stretch TOKENS]
// FOLDER holds memory.kv, memory.rec and state-<tokens> (or `state`). The three are copied to --work, only the copies are opened by
// the engine, and they are deleted at the end (after a crash: delete index-bounds-copy.* there). --work needs as much room as they take.
//
// The queries come from passes that continue the conversation: a built-in question and what the model answers, or the text of --text.
// --no-state: for when only memory.kv and memory.rec are left. They hold the keys but no queries, and without queries there are no
// shares. The state also holds the linear layers' memory and which blocks were dropped or moved. The tool then takes all blocks in the
// order of the file and lets a model whose linear layers begin empty read --text (best: text like that of the conversation, 1,000
// tokens or more) or the question. That gives a hint, not a result. Better: let the engine read the conversation's text again.
// --stretch: only to test time and RAM. The added keys are noisy copies, so the shares mean nothing.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <mutex>
#include <numeric>
#include <random>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "block_memory.h"
#include "platform.h"

using namespace mk;
namespace fs = std::filesystem;

// ---- Recording the queries ----
struct Query { int layer; const int8_t* at; std::vector<int8_t> q; std::vector<float> scale; int64_t blocks; };  // blocks: it chooses among so many
static const Kernels* real_ = nullptr; static Kernels ours_; static std::mutex lock_; static std::vector<const uint8_t*> first_; static std::vector<Query> seen_; static int dim_ = 0, heads_ = 0;
static void recording_scan(const int8_t* q, const float* qs, int nq, int dim, const uint8_t* keys, const float* ks, int groups, float* out) {
    for (size_t l = 0; l < first_.size(); l++) if (keys == first_[l]) {  // each token scans the beginning of a layer's index once
        std::lock_guard<std::mutex> g(lock_); dim_ = dim; heads_ = nq; seen_.push_back({(int)l, q, {q, q + size_t(nq) * dim}, {qs, qs + nq}, 0});
    }
    real_->index_scan(q, qs, nq, dim, keys, ks, groups, out);
}
namespace mk { const Kernels& kernels() { return ours_; } }

static void parallel(int threads, int n, const std::function<void(int)>& f) {
    std::atomic<int> next{0}; std::vector<std::thread> t; for (int i = 0; i < threads; i++) t.emplace_back([&] { for (int k; (k = next++) < n;) f(k); }); for (auto& x : t) x.join();
}

// ---- The index of one layer, without gaps, and the bounds ----
constexpr int D = 128, kSub = 256;  // key length; most subsets of query heads
static float up(double x) { return std::nextafter(float(x * (1 + 1e-9)), INFINITY); }

struct Grouping {
    std::string name; int size = 0; int64_t closed = 0;                   // blocks in groups; the others are read in any case
    std::vector<int> order; std::vector<int8_t> centre; std::vector<float> scale, radius; double loose = 0;  // loose: mean radius in key lengths
    int groups() const { return int((closed + size - 1) / size); }
};
struct Layer {
    std::vector<double> metric;  // [D][D], see learn(); its inverse is applied to queries
    std::vector<double> inverse; int n = 0; std::vector<int8_t> k; std::vector<float> s, rest3, rest4; std::vector<int> pos; Buffer keys, scales; std::vector<Grouping> groupings;
    const int8_t* key(int i) const { return &k[size_t(i) * D]; }
};

static void dots(const int8_t* k, const int8_t* q, int& high3, int& high4, int& all) {  // of the key's high bits and of all
    int a = 0, b = 0, c = 0; for (int i = 0; i < D; i++) { const int v = k[i], w = q[i]; a += (v >> 5) * w; b += (v >> 4) * w; c += v * w; } high3 = a; high4 = b; all = c;
}
static int dot(const int8_t* k, const int8_t* q) { int c = 0; for (int i = 0; i < D; i++) c += int(k[i]) * q[i]; return c; }
static float dot(const float* a, const float* b) { float s[8] = {}; for (int i = 0; i < D; i += 8) for (int j = 0; j < 8; j++) s[j] += a[i + j] * b[i + j]; return s[0] + s[1] + s[2] + s[3] + s[4] + s[5] + s[6] + s[7]; }

static void apply(const std::vector<double>& m, const double* x, double* y) { std::fill(y, y + D, 0.0); for (int j = 0; j < D; j++) { const double* r = &m[size_t(j) * D]; for (int i = 0; i < D; i++) y[i] += r[i] * x[j]; } }
static double length(const double* x) { double t = 0; for (int i = 0; i < D; i++) t += x[i] * x[i]; return std::sqrt(t); }
// |v . r| <= |M^-1 v| |M r| for every M. The rests are measured with the one that fits queries of this layer best: the fourth root of
// their second moments, from tokens read before those that are judged. An engine could keep such a matrix for each layer.
static void learn(Layer& L, const std::vector<Query>& from) {
    std::vector<double> a(D * D, 0), v(D * D, 0); double trace = 0;
    for (auto& q : from) { const int H = (int)q.scale.size(); for (int h = 0; h <= H; h++) { double x[D] = {}; for (int g = 0; g < H; g++) if (h == H || g == h) for (int i = 0; i < D; i++) x[i] += double(q.scale[g]) * q.q[size_t(g) * D + i]; for (int i = 0; i < D; i++) for (int j = 0; j < D; j++) a[i * D + j] += x[i] * x[j]; } }
    for (int i = 0; i < D; i++) { v[i * D + i] = 1; trace += a[i * D + i]; } if (trace <= 0) { trace = D; for (int i = 0; i < D; i++) a[i * D + i] = 1; }
    for (int sweep = 0; sweep < 12; sweep++) for (int p = 0; p < D; p++) for (int q = p + 1; q < D; q++) {  // Jacobi's method
        const double off = a[p * D + q]; if (std::abs(off) < 1e-15 * trace) continue;
        const double z = (a[q * D + q] - a[p * D + p]) / (2 * off), t = (z < 0 ? -1 : 1) / (std::abs(z) + std::sqrt(z * z + 1)), c = 1 / std::sqrt(t * t + 1), s = t * c;
        for (int i = 0; i < D; i++) { const double x = a[i * D + p], y = a[i * D + q]; a[i * D + p] = c * x - s * y; a[i * D + q] = s * x + c * y; }
        for (int i = 0; i < D; i++) { const double x = a[p * D + i], y = a[q * D + i]; a[p * D + i] = c * x - s * y; a[q * D + i] = s * x + c * y; }
        for (int i = 0; i < D; i++) { const double x = v[p * D + i], y = v[q * D + i]; v[p * D + i] = c * x - s * y; v[q * D + i] = s * x + c * y; }
    }
    L.metric.assign(D * D, 0); L.inverse.assign(D * D, 0);  // by column of the result: the e-th value is w^(1/4) times the part along direction e
    for (int e = 0; e < D; e++) { const double w = std::pow((std::max(a[e * D + e], 0.0) + .05 * trace / D) / trace * D, .25); for (int i = 0; i < D; i++) { L.metric[i * D + e] = v[e * D + i] * w; L.inverse[i * D + e] = v[e * D + i] / w; } }
}

// sum_h max(0, q_h . k) is the largest sum over a subset of the heads. For k = c + r with |r| <= t the subset S gives at most
// sum_S q_h . c + |sum_S q_h| t, both lengths in the metric. The last line covers the rounding here and in the engine, whose sums have no negative terms.
struct Bound {
    int subsets = 0; double len[kSub] = {}; double scale[8] = {}, sum[8] = {}; int heads = 0;
    Bound(const Query& q, const Layer& L) : heads((int)q.scale.size()) {
        subsets = 1 << heads; for (int h = 0; h < heads; h++) { scale[h] = q.scale[h]; for (int i = 0; i < D; i++) sum[h] += q.q[size_t(h) * D + i]; }
        for (int m = 1; m < subsets; m++) { double x[D] = {}, y[D]; for (int h = 0; h < heads; h++) if (m >> h & 1) for (int i = 0; i < D; i++) x[i] += scale[h] * q.q[size_t(h) * D + i]; apply(L.inverse, x, y); len[m] = length(y); }
    }
    float operator()(const double* a, double t) const {  // a: q_h . c
        double s[kSub], best = 0, size = 0; s[0] = 0; for (int h = 0; h < heads; h++) size += std::abs(a[h]);
        for (int m = 1, h = 0; m < subsets; m++) { if (m >> (h + 1)) h++; s[m] = s[m ^ (1 << h)] + a[h]; best = std::max(best, s[m] + len[m] * t); }
        return up(best * (1 + 2e-6) + size * 1e-12);
    }
};

// ---- Grouping by likeness: a stretch of blocks is reordered so that neighbours are alike ----
static void unit_sum(const std::vector<float>& x, const int* id, int n, float* c) { std::fill(c, c + D, 0.f); for (int i = 0; i < n; i++) { const float* v = &x[size_t(id[i]) * D]; for (int j = 0; j < D; j++) c[j] += v[j]; } for (int j = 0; j < D; j++) c[j] /= float(n); }
// Halves it again and again: k-means with two centres and halves of equal size, begun along the direction in which the keys differ most.
static void halve(const std::vector<float>& x, int* id, int n, int least, std::mt19937& rng) {
    if (n <= least) return;
    float mean[D], dir[D]; unit_sum(x, id, n, mean); for (float& v : dir) v = float(int(rng() % 2001) - 1000); std::vector<std::pair<float, int>> p(n);
    for (int it = 0; it < 6; it++) {
        const float base = dot(dir, mean); float next[D] = {}, len = 0;
        for (int i = 0; i < n; i++) { const float* v = &x[size_t(id[i]) * D]; const float a = dot(dir, v) - base; for (int j = 0; j < D; j++) next[j] += a * (v[j] - mean[j]); }
        for (float v : next) len += v * v; len = std::sqrt(len) + 1e-30f; for (int j = 0; j < D; j++) dir[j] = next[j] / len;
    }
    for (int it = 0; it < 6; it++) {
        for (int i = 0; i < n; i++) p[i] = {dot(dir, &x[size_t(id[i]) * D]), id[i]};
        std::nth_element(p.begin(), p.begin() + n / 2, p.end()); for (int i = 0; i < n; i++) id[i] = p[i].second;
        float a[D], b[D]; unit_sum(x, id, n / 2, a); unit_sum(x, id + n / 2, n - n / 2, b); for (int j = 0; j < D; j++) dir[j] = b[j] - a[j];
    }
    halve(x, id, n / 2, least, rng); halve(x, id + n / 2, n - n / 2, least, rng);
}
// Takes a block and those most like it, moves to their centre, takes the nearest again; then the same with what is left.
static void nearest(const std::vector<float>& x, int* id, int n, int size) {
    std::vector<std::pair<float, int>> p; for (int from = 0; n - from > size; from += size) {
        float c[D]; std::memcpy(c, &x[size_t(id[from]) * D], sizeof c);
        for (int it = 0; it < 2; it++) {
            p.clear(); for (int i = from; i < n; i++) { const float* v = &x[size_t(id[i]) * D]; p.push_back({dot(v, v) - 2 * dot(v, c), id[i]}); }
            std::nth_element(p.begin(), p.begin() + size, p.end()); for (int i = 0; i < n - from; i++) id[from + i] = p[i].second; unit_sum(x, id + from, size, c);
        }
    }
}
static void centres(const Layer& L, Grouping& g) {
    const int G = g.groups(); g.centre.assign(size_t(G) * D, 0); g.scale.assign(G, 0); g.radius.assign(G, 0); double loose = 0, len = 0;
    for (int i = 0; i < G; i++) {
        const int a = i * g.size, e = (int)std::min<int64_t>(g.closed, a + g.size); double m[D] = {}, most = 0, r = 0;
        for (int j = a; j < e; j++) { const int b = g.order[j]; for (int c = 0; c < D; c++) m[c] += double(L.key(b)[c]) * L.s[b] / (e - a); }
        for (double v : m) most = std::max(most, std::abs(v));
        const float s = float(most / 127); int8_t* q = &g.centre[size_t(i) * D]; if (s > 0) for (int c = 0; c < D; c++) q[c] = (int8_t)std::clamp((int)std::lround(m[c] / s), -127, 127);
        for (int j = a; j < e; j++) { const int b = g.order[j]; double k[D], d[D], y[D]; for (int c = 0; c < D; c++) { k[c] = double(L.key(b)[c]) * L.s[b]; d[c] = k[c] - double(q[c]) * s; } apply(L.metric, d, y); r = std::max(r, length(y)); apply(L.metric, k, y); len += length(y); }
        g.scale[i] = s; g.radius[i] = up(r); loose += r;
    }
    g.loose = G ? loose / G / (len / double(g.closed)) : 0;
}

static void prepare(Layer& L, int threads) {
    const int n = L.n; L.rest3.resize(n); L.rest4.resize(n); L.keys.reset(align_up(n, 16) * D); L.scales.reset(align_up(n, 16) * 4); std::memset(L.keys.p, 128, L.keys.n);
    std::vector<float> x(size_t(n) * D);
    parallel(threads, (n + 1023) / 1024, [&](int part) { for (int i = part * 1024; i < std::min(n, (part + 1) * 1024); i++) {
        const int8_t* k = L.key(i); const double s = L.s[i]; double a[D], b[D], c[D], y[D]; for (int j = 0; j < D; j++) { a[j] = s * ((k[j] & 31) - 15.5); b[j] = s * ((k[j] & 15) - 7.5); c[j] = s * k[j]; }
        apply(L.metric, a, y); L.rest3[i] = up(length(y)); apply(L.metric, b, y); L.rest4[i] = up(length(y)); apply(L.metric, c, y); for (int j = 0; j < D; j++) x[size_t(i) * D + j] = float(y[j]);
    } });
    for (int i = 0; i < n; i++) {
        const int8_t* k = L.key(i); L.scales.as<float>()[i] = L.s[i];
        uint8_t* g = L.keys.p + size_t(i / 16) * 16 * D; for (int c = 0; c < D; c++) g[(c / 4) * 64 + (i % 16) * 4 + (c & 3)] = uint8_t(k[c] + 128);
    }
    std::vector<int> as_is(n); std::iota(as_is.begin(), as_is.end(), 0);
    for (int size : {4, 16, 64}) { Grouping g; g.name = "neighbours, groups of " + std::to_string(size); g.size = size; g.closed = n; g.order = as_is; L.groupings.push_back(std::move(g)); }
    for (int stretch : {4096, 16384}) for (int how : {0, 16, 64}) {  // 0: halving, which serves both sizes
        std::vector<int> order = as_is; const int whole = n / stretch;
        parallel(threads, whole, [&](int i) { std::mt19937 rng(i); int* id = &order[size_t(i) * stretch]; if (how) nearest(x, id, stretch, how); else halve(x, id, stretch, 16, rng); });
        for (int size : {16, 64}) if (!how || size == how) { Grouping g; g.name = std::string(how ? "alike (nearest)" : "alike (2-means)") + " in " + std::to_string(stretch) + ", groups of " + std::to_string(size); g.size = size; g.closed = int64_t(whole) * stretch; g.order = order; L.groupings.push_back(std::move(g)); }
    }
    parallel(threads, (int)L.groupings.size(), [&](int i) { centres(L, L.groupings[i]); });
}

// ---- What a pass reads ----
struct Share { double bytes = 0, all = 0; void add(double b, double a) { bytes += b; all += a; } double value() const { return all > 0 ? bytes / all : NAN; } };
struct Tally { std::vector<Share> total, closed; std::atomic<int64_t> above{0}, checked{0}, other{0}, choices{0}; };
constexpr double kBlockBytes = D + 4;

// The best blocks read so far and the limit they give.
struct Best {
    int top; std::vector<float> v; float limit = -INFINITY; explicit Best(int t) : top(t) {}
    void settle() { if ((int)v.size() < top) return; std::nth_element(v.begin(), v.begin() + top - 1, v.end(), std::greater<float>()); v.resize(top); limit = v[top - 1]; }
};
// What an engine could do, which does not know the final limit: read the units (blocks or groups) with the highest bounds, at first
// 2 * top blocks, take the limit from their scores, and go on with twice as many until no bound reaches the limit.
template <class Read> static float best_first(const std::vector<float>& bound, int unit, int64_t blocks, Best& b, const Read& read) {
    std::vector<int> order(bound.size()); std::iota(order.begin(), order.end(), 0); size_t at = 0; int64_t done = 0, round = 2 * b.top;
    auto higher = [&](int x, int y) { return bound[x] != bound[y] ? bound[x] > bound[y] : x < y; };
    while (at < order.size()) {
        const size_t m = std::min(order.size() - at, size_t((round + unit - 1) / unit)); if (m < order.size() - at) std::nth_element(order.begin() + at, order.begin() + at + m, order.end(), higher);
        bool any = false; for (size_t i = at; i < at + m; i++) if (bound[order[i]] >= b.limit) { read(order[i], b.limit, b.v); any = true; }
        at += m; done += int64_t(m) * unit; b.settle(); round = std::min(done, blocks); if (!any) break;
    }
    return b.limit;
}

static std::vector<std::string> names(const Layer& L) { std::vector<std::string> v = {"d) high 4 bits + rest length, then the rest", "e) high 3 bits, 4th bit, the rest"}; for (auto& g : L.groupings) v.push_back((g.closed == L.n && g.name[0] == 'n' ? "b) " : "   ") + g.name); return v; }

// out: for each method the bytes with the final limit known beforehand, then with the limit an engine could have
static void pass(const Layer& L, const std::vector<const Query*>& tokens, int top, Tally& out) {
    const int n = L.n, M = 2 + (int)L.groupings.size(); enum { FOURTH = 1, REST = 2 };
    std::vector<std::vector<uint8_t>> need(size_t(M) * 2); for (auto& v : need) v.resize(size_t(n));
    std::vector<float> score(align_up(n, 16)), b3(n), b4(n); int64_t above = 0, checked = 0, other = 0;
    for (const Query* q : tokens) {
        const Bound bound(*q, L); const int H = bound.heads; real_->index_scan(q->q.data(), q->scale.data(), H, D, L.keys.p, L.scales.as<float>(), (n + 15) / 16, score.data());
        auto mine = [&](int i) { return L.pos[i] < q->blocks; }; std::vector<float> all; for (int i = 0; i < n; i++) if (mine(i)) all.push_back(score[i]);
        std::nth_element(all.begin(), all.begin() + top - 1, all.end(), std::greater<float>()); const float limit = all[top - 1];
        for (int i = 0; i < n; i++) {
            if (!mine(i)) { b3[i] = b4[i] = -INFINITY; continue; }
            double a[8], b[8]; for (int h = 0; h < H; h++) { int x, y, z; dots(L.key(i), &q->q[size_t(h) * D], x, y, z); const double f = double(L.s[i]) * bound.scale[h]; a[h] = f * (32.0 * x + 15.5 * bound.sum[h]); b[h] = f * (16.0 * y + 7.5 * bound.sum[h]); }
            b3[i] = bound(a, L.rest3[i]); b4[i] = bound(b, L.rest4[i]); above += (score[i] > b3[i]) + (score[i] > b4[i]); checked += 2;
        }
        auto exact = [&](int method, const Best& b) { other += b.limit != limit; int64_t missing = 0; for (int i = 0; i < n; i++) missing += mine(i) && score[i] >= limit && !(need[size_t(method) * 2 + 1][i] & REST); other += missing; };
        for (int i = 0; i < n; i++) if (mine(i)) { if (b4[i] >= limit) need[0][i] |= REST; if (b3[i] >= limit) need[2][i] |= b4[i] >= limit ? REST | FOURTH : FOURTH; }
        { Best b(top); best_first(b4, 1, n, b, [&](int i, float, std::vector<float>& v) { if (mine(i)) { need[1][i] |= REST; v.push_back(score[i]); } }); exact(0, b); }
        { Best b(top); best_first(b3, 1, n, b, [&](int i, float low, std::vector<float>& v) { if (!mine(i)) return; need[3][i] |= FOURTH; if (b4[i] >= low) { need[3][i] |= REST; v.push_back(score[i]); } }); exact(1, b); }
        for (int m = 2; m < M; m++) {
            const auto& g = L.groupings[m - 2]; const int G = g.groups(); std::vector<float> top_of(G); auto &known = need[size_t(m) * 2], &found = need[size_t(m) * 2 + 1]; Best b(top);
            for (int j = 0; j < G; j++) {
                double a[8]; for (int h = 0; h < H; h++) a[h] = double(g.scale[j]) * bound.scale[h] * dot(&g.centre[size_t(j) * D], &q->q[size_t(h) * D]);
                top_of[j] = bound(a, g.radius[j]); const int64_t e = std::min<int64_t>(g.closed, int64_t(j + 1) * g.size);
                for (int64_t x = int64_t(j) * g.size; x < e; x++) { const int i = g.order[x]; if (mine(i)) { above += score[i] > top_of[j]; checked++; } if (top_of[j] >= limit) known[i] |= REST; }
            }
            for (int64_t x = g.closed; x < n; x++) { const int i = g.order[x]; known[i] |= REST; found[i] |= REST; if (mine(i)) b.v.push_back(score[i]); } b.settle();
            best_first(top_of, g.size, g.closed, b, [&](int j, float, std::vector<float>& v) { for (int64_t x = int64_t(j) * g.size, e = std::min<int64_t>(g.closed, x + g.size); x < e; x++) { const int i = g.order[x]; found[i] |= REST; if (mine(i)) v.push_back(score[i]); } });
            exact(m, b);
        }
    }
    std::lock_guard<std::mutex> l(lock_); out.above += above; out.checked += checked; out.other += other; out.choices += int64_t(M) * (int64_t)tokens.size(); out.total.resize(size_t(M) * 2); out.closed.resize(size_t(M) * 2);
    for (int x = 0; x < 2 * M; x++) {
        double fourth = 0, rest = 0, in_groups = 0; for (uint8_t v : need[x]) { fourth += (v & FOURTH) != 0; rest += (v & REST) != 0; }
        if (x < 2) out.total[x].add(n * (D / 2 + 8.0) + rest * D / 2, n * kBlockBytes);
        else if (x < 4) out.total[x].add(n * (D * 3 / 8 + 8.0) + fourth * (D / 8 + 4) + rest * D / 2, n * kBlockBytes);  // each step has its own rest length
        else { const auto& g = L.groupings[x / 2 - 2]; const double c = g.groups() * (D + 8.0); for (int64_t j = 0; j < g.closed; j++) in_groups += (need[x][g.order[j]] & REST) != 0; out.total[x].add(c + rest * kBlockBytes, n * kBlockBytes); out.closed[x].add(c + in_groups * kBlockBytes, double(g.closed) * kBlockBytes); }
    }
}

// ---- The conversation ----
static std::vector<fs::path> copies_;
static void clean() { for (auto& p : copies_) { std::error_code ec; fs::remove(p, ec); } }
static void on_signal(int) { clean(); std::_Exit(130); }
struct Cleaner { ~Cleaner() { clean(); } };
struct Told : std::runtime_error { using std::runtime_error::runtime_error; };  // its message names no path
struct Stamp { uint64_t size; fs::file_time_type time; bool operator==(const Stamp&) const = default; };
static Stamp stamp(const fs::path& p) { std::error_code ec; const auto n = fs::file_size(p, ec); if (ec) throw Told("a file of the conversation cannot be read"); return {n, fs::last_write_time(p)}; }

int main(int argc, char** argv) {
    if (!std::freopen(
#ifdef _WIN32
        "NUL",
#else
        "/dev/null",
#endif
        "w", stderr)) return 1;  // the engine's messages can name files
    std::map<std::string, std::string> o = {{"state", ""}, {"text", ""}, {"isa", ""}, {"ram", "6"}, {"threads", "4"}, {"context", "1310720"}, {"tokens", "96"}, {"passes", "16"}, {"stretch", "0"}, {"no-state", ""}, {"model", ""}, {"conversation", ""}, {"work", ""}};
    const char* stage = "reading the arguments"; Cleaner cleaner; std::signal(SIGINT, on_signal); std::signal(SIGTERM, on_signal);
    try {
        const auto args = utf8_args(argc, argv);
        for (size_t i = 1; i < args.size(); i++) { const std::string k = args[i].rfind("--", 0) ? "" : args[i].substr(2); if (!o.count(k)) throw Told("unknown argument; see the beginning of index_bounds.cpp"); if (k == "no-state") o[k] = "1"; else if (++i < args.size()) o[k] = args[i]; else throw Told("an argument has no value"); }
        if (o["model"].empty() || o["conversation"].empty() || o["work"].empty()) throw Told("needed: --model FILE --conversation FOLDER --work FOLDER");
        const bool no_state = !o["no-state"].empty(); const int threads = std::max(1, std::atoi(o["threads"].c_str())), passes = std::max(1, std::atoi(o["passes"].c_str())), count = std::max(3, std::atoi(o["tokens"].c_str()) / 3 * 3); const int64_t stretch = std::atoll(o["stretch"].c_str());
        real_ = o["isa"].empty() ? supported_kernels()[0] : kernels_by_name(o["isa"].c_str()); if (!real_) throw Told("this processor lacks that instruction set"); ours_ = *real_; ours_.index_scan = recording_scan;

        stage = "copying the conversation"; double t0 = now_s(); const fs::path from = fs_path(o["conversation"]), work = fs_path(o["work"]);
        if (std::error_code ec; !fs::is_directory(work, ec) || fs::equivalent(from, work, ec)) throw Told("--work has to be an existing folder other than the conversation's");
        std::vector<fs::path> files = {from / "memory.kv", from / "memory.rec"};
        if (!no_state) {
            std::string name = o["state"]; int64_t most = -1;
            if (name.empty()) for (auto& e : fs::directory_iterator(from)) { const std::string f = utf8(e.path().filename()); if (f == "state" && most < 0) { name = f; most = 0; } if (f.rfind("state-", 0) == 0 && f.size() < 20 && f.size() > 6 && f.find_first_not_of("0123456789", 6) == std::string::npos && std::stoll(f.substr(6)) > most) { most = std::stoll(f.substr(6)); name = f; } }
            if (name.empty()) throw Told("there is no saved state. memory.kv and memory.rec alone hold keys but no queries, and shares need both: --no-state gives a hint, see the beginning of index_bounds.cpp");
            files.push_back(from / fs_path(name));
        }
        std::vector<Stamp> before; uint64_t bytes = 0; for (auto& f : files) { before.push_back(stamp(f)); bytes += before.back().size; }
        if (fs::space(work).available < bytes + (uint64_t(2) << 30) + uint64_t(std::max<int64_t>(stretch, 0)) * 11000) throw Told("--work has too little room");
        const char* ends[] = {".kv", ".rec", ".state"}; const fs::path copy = work / "index-bounds-copy"; const std::string prefix = utf8(copy), state = prefix + ".state";
        for (const char* e : ends) { const fs::path p = fs_path(prefix + e); if (fs::exists(p)) throw Told("--work holds an earlier copy: delete index-bounds-copy.* there"); }
        for (const char* e : {".kv", ".rec", ".state", ".state.tmp"}) copies_.push_back(fs_path(prefix + e));
        for (size_t i = 0; i < files.size(); i++) fs::copy_file(files[i], copies_[i]);
        for (size_t i = 0; i < files.size(); i++) if (!(stamp(files[i]) == before[i])) throw Told("the conversation changed meanwhile: close the program that uses it");
        std::printf("copied %.2f GB in %.0f s\n", double(bytes) / 1e9, now_s() - t0); std::fflush(stdout);

        stage = "loading the model"; t0 = now_s(); Options opt; opt.path = o["model"]; opt.ram = uint64_t(std::atof(o["ram"].c_str()) * 1e9); opt.threads = threads; opt.context = std::atoll(o["context"].c_str());
        auto mp = open_model(opt); Model& m = *mp; m.pool.resize(threads);
        std::vector<int> ids, lead;  // recorded; read before that
        if (!o["text"].empty()) {
            std::ifstream f(fs_path(o["text"]), std::ios::binary); const auto all = m.tok.encode(std::string(std::istreambuf_iterator<char>(f), {}));
            if ((int)all.size() < count) throw Told("--text is shorter than --tokens"); const size_t skip = std::min<size_t>(all.size() - count, 2048); lead.assign(all.begin(), all.begin() + skip); ids.assign(all.begin() + skip, all.begin() + skip + count);
        } else {
            auto mark = [&](const char* s) { if (const int t = m.tok.special(s); t >= 0) lead.push_back(t); }; auto say = [&](const char* s) { for (int t : m.tok.encode(s)) lead.push_back(t); };
            mark("<|im_end|>"); say("\n"); mark("<|im_start|>"); say("user\nPlease go through our whole conversation once more: what were the most important points, and which questions are still open?"); mark("<|im_end|>"); say("\n"); mark("<|im_start|>"); say("assistant\n");
        }
        struct Pass { std::vector<std::vector<Query>> by_layer; }; std::vector<Pass> ran[2]; std::vector<Layer> index; std::vector<std::vector<Query>> before_them; int top = 0; int64_t len = 0;
        for (int round = 0; round < 2; round++) {  // the same tokens one at a time, and three at a time
            stage = "loading the conversation"; first_.clear(); auto base = m.new_state(prefix); auto* s = dynamic_cast<BlockState*>(base.get()); if (!s || s->key != D) throw Told("this model has no such index");
            if (!no_state || (round && stretch)) m.load(*s, state);
            else {  // all blocks in the order of the file, as if none had ever been dropped
                int n = 0; const int last = (int)s->attn.size() - 1, room = (int)s->pos.size(); BlockRecord r; s->tokens.clear();
                for (const uint64_t have = before[1].size / sizeof r / s->attn.size(); n < room && uint64_t(n) < have; n++) { s->kv->get_record(last, n, r); if (!r.key_scale) break; }
                if (n == room) throw Told("more blocks than --context allows"); if (!s->kv->holds(last, std::max(n - 1, 0))) throw Told("memory.kv is shorter than memory.rec");
                s->reach(n); s->slots.resize(n); std::iota(s->slots.begin(), s->slots.end(), 0); s->pos.assign(room, -1); s->free_slots.clear(); for (int i = room; i-- > n;) s->free_slots.push_back(i);
                for (int i = 0; i < n; i++) s->pos[i] = s->origin[i] = i; s->mem_len = int64_t(n) * 4; s->tokens.assign(size_t(n) * 4, 0); for (auto& a : s->attn) a.open_from = n; m.stretch(*s, 0, 0);  // builds the index
            }
            if (stretch && !round) { if (stretch > s->len()) m.stretch(*s, stretch, 7); m.save(*s, state); }
            if (!round) std::printf("%s, %d threads: loaded in %.0f s, %lld tokens, %lld of them in the attention memory, %lld blocks forgotten\n%s%s", real_->name, threads, now_s() - t0, (long long)s->len(), (long long)s->mem_len, (long long)s->evicted.size(),
                no_state ? "NO STATE: the queries come from a model without the conversation's linear memory. A hint, not a result.\n" : "", stretch ? "STRETCHED: the added keys are noisy copies. Only time and RAM mean anything, the shares do not.\n" : ""); std::fflush(stdout);
            if (s->room() < int64_t(lead.size()) + count + 256) throw Told("the attention memory is full and would drop blocks: take a larger --context");
            stage = "running the passes"; t0 = now_s(); const int V = m.vocab_out(), by = round ? 3 : 1; std::vector<float> logits(V); std::mt19937 rng(1);
            auto pick = [&] {  // temperature 1, no control tokens
                double sum = 0; const float most = *std::max_element(logits.begin(), logits.end()); std::vector<double> p(V); for (int i = 0; i < V; i++) sum += p[i] = i < m.tok.size() && m.tok.is_control(i) ? 0 : std::exp(double(logits[i] - most));
                double x = double(rng()) / 4294967296.0 * sum; for (int i = 0; i < V; i++) if ((x -= p[i]) < 0) return i; return 0;
            };
            for (auto& a : s->attn) first_.push_back(a.index.p);
            seen_.clear(); if (!lead.empty()) { m.forward(*s, lead.data(), (int)lead.size(), logits.data(), 1); m.accept(*s, (int)lead.size()); }
            if (ids.empty()) for (int i = 0; i < 160; i++) { lead.push_back(pick()); m.forward(*s, &lead.back(), 1, logits.data(), 1); m.accept(*s, 1); }  // the metric needs more tokens than the question has
            if (ids.empty()) ids.push_back(pick());
            if (!round) { before_them.resize(s->attn.size()); for (auto& q : seen_) before_them[q.layer].push_back(std::move(q)); }
            for (int i = 0; i < count; i += by) {
                seen_.clear(); const int64_t P = s->mem_len; m.forward(*s, &ids[i], by, logits.data(), 1); const size_t looked = s->looked.size(); m.accept(*s, by); if ((int)ids.size() < count && !round) ids.push_back(pick());
                Pass p; p.by_layer.resize(s->attn.size()); for (auto& q : seen_) p.by_layer[q.layer].push_back(std::move(q));
                std::erase_if(p.by_layer, [](auto& v) { return v.empty(); }); if (p.by_layer.empty()) throw Told("the conversation is too short: every block is chosen");  // the layer that guesses is not part of the pass
                top = int(looked / (p.by_layer.size() * by));
                for (auto& v : p.by_layer) { std::sort(v.begin(), v.end(), [](const Query& a, const Query& b) { return a.at < b.at; }); if ((int)v.size() != by) throw Told("the queries are incomplete"); for (int t = 0; t < by; t++) v[t].blocks = (P + t + 1) / 4; }
                ran[round].push_back(std::move(p));
            }
            std::printf("%d passes of %d: %.0f ms each\n", count / by, by, (now_s() - t0) * 1000 * by / count); std::fflush(stdout);
            if (!round) continue;
            const int64_t done = s->mem_len / 4; len = done; std::vector<int> used; for (size_t l = 0; l < s->attn.size(); l++) if (std::any_of(seen_.begin(), seen_.end(), [&](const Query& q) { return q.layer == (int)l; })) used.push_back((int)l);
            index.resize(used.size());
            for (size_t l = 0; l < index.size(); l++) {
                auto& a = s->attn[used[l]]; auto& L = index[l]; learn(L, before_them[used[l]]); const float* sc = a.index_scale.as<float>(); L.k.reserve(size_t(done) * D);
                for (int v = 0; v < s->high; v++) if (s->pos[v] >= 0 && s->pos[v] < done) { const uint8_t* g = a.index.p + size_t(v / 16) * 16 * D; for (int c = 0; c < D; c++) L.k.push_back(int8_t(g[(c / 4) * 64 + (v % 16) * 4 + (c & 3)] - 128)); L.s.push_back(sc[v]); L.pos.push_back(s->pos[v]); }
                L.n = (int)L.pos.size();
            }
        }
        if (heads_ < 1 || heads_ > 8 || dim_ != D || top < 1) throw Told("this model's index has another shape");
        int64_t same = 0, compared = 0;
        for (int i = 0; i < count; i++) for (size_t l = 0; l < index.size(); l++) { const auto &a = ran[0][i].by_layer[l][0], &b = ran[1][i / 3].by_layer[l][i % 3]; same += a.q == b.q && a.scale == b.scale; compared++; }
        mp.reset(); clean(); const double loaded = double(peak_rss_bytes()) / 1e9;
        for (size_t i = 0; i < files.size(); i++) if (!(stamp(files[i]) == before[i])) throw Told("the conversation's files changed during the run");
        std::printf("queries of passes of 1 and 3 tokens identical: %lld of %lld; peak RAM so far %.1f GB; copies deleted, originals unchanged\n", (long long)same, (long long)compared, loaded); std::fflush(stdout);

        stage = "calculating the shares"; t0 = now_s(); std::vector<std::vector<Tally>> t(2); for (auto& v : t) v = std::vector<Tally>(index.size()); std::vector<std::string> name; std::vector<double> loose;
        for (size_t l = 0; l < index.size(); l++) {
            auto& L = index[l]; prepare(L, threads); if (name.empty()) name = names(L); loose.resize(L.groupings.size()); for (size_t g = 0; g < loose.size(); g++) loose[g] += L.groupings[g].loose / double(index.size());
            std::vector<std::pair<int, int>> jobs; for (int r = 1; r >= 0; r--) { const int all = (int)ran[r].size(), n = std::min(passes, all); for (int i = 0; i < n; i++) jobs.push_back({r, int(int64_t(i) * all / n)}); }
            parallel(threads, (int)jobs.size(), [&](int j) { const auto [r, i] = jobs[j]; std::vector<const Query*> q; for (auto& x : ran[r][i].by_layer[l]) q.push_back(&x); pass(L, q, top, t[r][l]); });
            L = Layer(); std::printf("layer %zu of %zu, %.0f s\n", l + 1, index.size(), now_s() - t0); std::fflush(stdout);
        }
        int64_t above = 0, checked = 0, other = 0, choices = 0; double least[2] = {9, 9};
        for (int r = 0; r < 2; r++) {
            std::printf("\n%s: share of the index bytes read (128 + 4 bytes a block, %lld blocks, best %d chosen), centres, radii and rest lengths included, %d passes\n%-52s %8s %8s %8s  by layer, limit an engine could have\n", r ? "3 tokens in the pass" : "1 token in the pass", (long long)len, top, std::min(passes, (int)ran[r].size()), "", "ideal", "engine", "closed");
            for (size_t x = 0; x < name.size(); x++) {
                Share all[2], closed; std::string row; char num[32]; for (auto& y : t[r]) { for (int k : {0, 1}) all[k].add(y.total[2 * x + k].bytes, y.total[2 * x + k].all); closed.add(y.closed[2 * x + 1].bytes, y.closed[2 * x + 1].all); std::snprintf(num, sizeof num, " %.2f", y.total[2 * x + 1].value()); row += num; }
                least[r] = std::min(least[r], all[1].value()); std::snprintf(num, sizeof num, closed.all > 0 ? "%.3f" : "-", closed.value()); std::printf("%-52s %8.3f %8.3f %8s %s\n", name[x].c_str(), all[0].value(), all[1].value(), num, row.c_str());
            }
            for (auto& y : t[r]) { above += y.above; checked += y.checked; other += y.other; choices += y.choices; }
        }
        std::printf("\nideal: the final limit is known beforehand. engine: the highest bounds first, the limit from the scores read so far. closed: the same without the blocks after the last closed stretch, which are read whole.\nWhat is read in any case: 54.5%% in d, 42.4%% in e. So only groups could come under 40%%.\nmean radius of a group in key lengths, in the metric of the queries:"); for (size_t g = 0; g < loose.size(); g++) std::printf(" %.2f", loose[g]);
        std::printf(" (in the order of the rows)\nscores above their bound: %lld of %lld -> the bounds are %s\nchoices that differ from the engine's: %lld of %lld\nleast share with the limit an engine could have: %.1f%% (1 token), %.1f%% (3 tokens); under 40%% would reopen the idea\ncalculated in %.0f s, peak RAM %.1f GB\n",
            (long long)above, (long long)checked, above ? "NOT SAFE" : "safe", (long long)other, (long long)choices, least[0] * 100, least[1] * 100, now_s() - t0, double(peak_rss_bytes()) / 1e9);
        return above || other;
    } catch (const Told& e) { std::printf("stopped while %s: %s\n", stage, e.what()); }
    catch (const std::exception& e) { const std::string w = e.what(); std::printf("stopped while %s: %s\n", stage, w.find_first_of("/\\") == std::string::npos ? w.c_str() : "a file could not be used (its name is not shown here)"); }
    return 1;
}
