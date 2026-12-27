// Makes the weights of our own format from the original model.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <numeric>
#include <random>

#include "fixed.h"
#include "layer.h"
#include "record.h"

using namespace mk;

namespace {
constexpr Fmt kFmts[3] = {Fmt::R2, Fmt::R3, Fmt::R4};

// How far the outputs of matrices are from the original's, squared and relative, today's file against ours, on text that the search has not seen.
struct Measure {
    Today today; Original from; ThreadPool pool{4}; std::string cal, test; int cals, tests, first; float prior, damp;  // passages; prior: how many tokens the average input of the layer counts for in the moments of an expert
    using Mat = std::vector<float>;
    Mat moments(const Mat& x, int nc) { Mat H; add_moments(x.data(), x.size() / nc, nc, 1, H, pool); return H; }
    void line(const std::string& name, const char* how, double e) { std::printf("%-34s %-14s %.6f\n", name.c_str(), how, e); std::fflush(stdout); }
    // Returns ours: [kind][without, with feedback]
    std::array<std::array<Mat, 2>, 3> matrix(const std::string& name, const Mat& w, const Mat& t, int nc, const Mat& H, const Mat& Ht) {
        const int rows = int(w.size() / nc); std::array<std::array<Mat, 2>, 3> r; const double all = output_size(w.data(), rows, nc, Ht, pool); Mat d(w.size());
        auto error = [&](const Mat& y) { for (size_t i = 0; i < d.size(); i++) d[i] = w[i] - y[i]; return output_size(d.data(), rows, nc, Ht, pool) / all; };
        line(name, "today", error(t)); const double t0 = now_s();
        for (int fb = 0; fb < 2; fb++) { const Moments m = factor(H, nc, damp, fb, pool); for (int k = 0; k < 3; k++) { r[k][fb] = decode(kFmts[k], ring_table(kFmts[k]), search(kFmts[k], ring_table(kFmts[k]), w.data(), rows, nc, m, pool), rows, nc); line(name, ("R" + std::to_string(k + 2) + (fb ? " feedback" : " plain")).c_str(), error(r[k][fb])); } }
        line(name, "seconds", now_s() - t0); return r;
    }
    Mat times(const Mat& w, int nc, const Mat& x) { const int rows = int(w.size() / nc); Mat y(x.size() / nc * rows); products(w.data(), rows, nc, x.data(), x.size() / nc, y.data(), pool); return y; }
    Mat middle(const Mat& g, const Mat& u, const Mat& x) { return mk::middle(g, u, x, 2048, pool); }

    void experts(int layer) {
        const std::string b = "blk." + std::to_string(layer) + "."; const Routed rx = routed(from, cal, layer, 0, cals, pool), rz = routed(from, test, layer, first, tests, pool); const int D = rx.dim, E = 256; const Mat &x = rx.x, &z = rz.x;
        const auto &by = rx.by, &bz = rz.by; std::vector<int> order; for (int e = 0; e < E; e++) if (bz[e].size() >= 24) order.push_back(e);
        std::stable_sort(order.begin(), order.end(), [&](int a, int c) { return by[a].size() > by[c].size(); });
        auto take = [&](const Mat& in, const std::vector<int>& at, size_t most) { Mat r; for (size_t i = 0; i < std::min(most, at.size()); i++) r.insert(r.end(), &in[size_t(at[i]) * D], &in[size_t(at[i]) * D] + D); return r; };
        Mat some; for (size_t t = 0; t < x.size() / D; t += 8) some.insert(some.end(), &x[t * D], &x[t * D] + D); const Mat Hx = moments(some, D);
        for (int q : {3, 15, 30, 45, 75, 85, 92, 98}) {
            const int e = order[order.size() * q / 100]; const std::string at = ":" + std::to_string(e); Mat w[3], t[3]; for (int k = 0; k < 3; k++) { const std::string n = b + kExpertParts[k] + ".weight"; const int rows = k < 2 ? 512 : 2048; w[k] = from.rows(n, 0, rows, e); t[k] = today.rows(n, 0, rows, e); }
            const Mat in = take(x, by[e], SIZE_MAX), out = take(z, bz[e], 2048); line(b + "expert" + at, "tokens", double(by[e].size())); line(b + "expert" + at, "test tokens", double(bz[e].size()));
            Mat H = moments(in, D); const float share = prior / float(some.size() / D); for (size_t i = 0; i < H.size(); i++) H[i] += share * Hx[i];
            const Mat Ht = moments(out, D); std::array<std::array<Mat, 2>, 3> r[3]; for (int k = 0; k < 2; k++) r[k] = matrix(b + kExpertParts[k] + at, w[k], t[k], D, H, Ht);
            Mat Hd; const Mat mi = middle(w[0], w[1], in), mo = middle(w[0], w[1], out), ms = middle(w[0], w[1], some); add_moments(mi.data(), mi.size() / 512, 512, 1, Hd, pool); add_moments(ms.data(), ms.size() / 512, 512, share, Hd, pool); r[2] = matrix(b + kExpertParts[2] + at, w[2], t[2], 512, Hd, moments(mo, 512));
            // The whole expert, for every way to mix the kinds.
            const Mat y = times(w[2], 512, mo); auto whole = [&](const Mat& mid, const Mat& d) { const Mat v = times(d, 512, mid); double a = 0, s = 0; for (size_t i = 0; i < v.size(); i++) { a += (v[i] - y[i]) * (v[i] - y[i]); s += y[i] * y[i]; } return a / s; };
            line(b + "expert" + at, "today", whole(middle(t[0], t[1], out), t[2]));
            for (int fb = 0; fb < 2; fb++) for (int g = 0; g < 3; g++) for (int u = 0; u < 3; u++) { const Mat mid = middle(r[0][g][fb], r[1][u][fb], out); for (int d = 0; d < 3; d++) line(b + "expert" + at, ("R" + std::to_string(g + 2) + std::to_string(u + 2) + std::to_string(d + 2) + (fb ? " feedback" : " plain")).c_str(), whole(mid, r[2][d][fb])); }
        }
    }
    // Every expert of a finished layer on the test: layer, expert, then for each kind of text (documents modulo 4) its words, today's error and ours, each the mean over
    // the words of the error's share of the output; then the word farthest off, today's and ours, and how many of ours are off by a fifth and twice as far as today's.
    // starts: of beginnings instead, those that the maker has not seen.
    void judge(const std::string& folder, int layer, const Kinds& kinds, const std::vector<uint8_t>& sort, bool starts) {
        const Routed z = starts ? routed(from, test, layer, 0, 0, pool, kStarts + tests) : routed(from, test, layer, first, tests, pool); const int D = z.dim, F = 512, from_word = starts ? kStarts * kStart : 0; File f; f.open(layer_file(folder, layer)); from.whole(layer);
        for (int e = 0; e < 256; e++) {
            Mat in, y[3]; std::vector<int> words; for (int t : z.by[e]) if (t >= from_word) { words.push_back(t); in.insert(in.end(), &z.x[size_t(t) * D], &z.x[size_t(t) * D] + D); }
            if (read_part(f, kinds, layer, e, 0).empty()) continue;
            for (int s = 0; s < 3; s++) {
                Mat w[3]; for (int k = 0; k < 3; k++) { const std::string n = "blk." + std::to_string(layer) + "." + kExpertParts[k] + ".weight"; const int rows = k < 2 ? F : D; w[k] = !s ? from.rows(n, 0, rows, e) : s < 2 ? today.rows(n, 0, rows, e) : decode(kinds[k], ring_table(kinds[k]), read_part(f, kinds, layer, e, k), rows, k < 2 ? D : F); }
                y[s] = times(w[2], F, middle(w[0], w[1], in));
            }
            double share[4][2] = {}, most[2] = {}; int n[4] = {}, far = 0;
            for (size_t i = 0; i < words.size(); i++) {
                double size = 1e-30, d[2] = {}; for (int r = 0; r < D; r++) { const float o = y[0][i * D + r]; size += o * o; for (int s = 0; s < 2; s++) { const float a = y[s + 1][i * D + r] - o; d[s] += a * a; } }
                const int k = sort.at(size_t(words[i])); n[k]++; far += d[1] > .2 * size && d[1] > 2 * d[0]; for (int s = 0; s < 2; s++) { share[k][s] += d[s] / size; most[s] = std::max(most[s], d[s] / size); }
            }
            std::printf("%d %d", layer, e); for (int k = 0; k < 4; k++) std::printf(" %d %.6f %.6f", n[k], share[k][0] / std::max(1, n[k]), share[k][1] / std::max(1, n[k])); std::printf(" %.4f %.4f %d\n", most[0], most[1], far);
        }
    }
};
Kinds kinds_of(const std::string& s) {  // such as 334: bits of gate, up and down
    Kinds k; if (s.size() != 3 || s[0] != s[1]) throw std::runtime_error("kinds are three digits, the first two the same");
    for (int i = 0; i < 3; i++) { if (s[i] < '2' || s[i] > '4') throw std::runtime_error("kinds have 2 to 4 bits"); k[i] = kFmts[s[i] - '2']; }
    return k;
}
}  // namespace

int main(int argc, char** argv) try {
    const auto a = utf8_args(argc, argv); const std::string cmd = a.size() > 1 ? a[1] : "";
    if (cmd == "check" && a.size() > 4) {  // MODEL FOLDER_OF_THE_ORIGINAL NAME[:EXPERT]...: how far today's file is from the original, first rows
        Today t(a[2]); Original o(a[3]);
        for (size_t i = 4; i < a.size(); i++) {
            const size_t c = a[i].find(':'); const std::string n = a[i].substr(0, c); const int e = c == std::string::npos ? 0 : std::atoi(a[i].c_str() + c + 1), nr = t.dir.mats.count(n) ? t.dir.mats.at(n).rows : 512;
            const auto x = o.rows(n, 0, std::min(nr, 8192), e), y = t.rows(n, 0, std::min(nr, 8192), e); double d = 0, s = 0; if (x.size() != y.size()) throw std::runtime_error(n + " has another shape"); for (size_t k = 0; k < x.size(); k++) { d += (x[k] - y[k]) * (x[k] - y[k]); s += x[k] * x[k]; }
            std::printf("%-34s %.5f\n", a[i].c_str(), d / s); std::fflush(stdout);
        }
        return 0;
    }
    if (cmd == "record" && a.size() > 7) {  // MODEL TEXT FOLDER PASSAGES[xTOKENS] SECONDS NAME...: goes on where it was stopped
        record(a[2], a[3], a[4], {a.begin() + 7, a.end()}, std::atoi(a[5].c_str()), std::atof(a[6].c_str()), 9.5, a[5].find('x') == std::string::npos ? kPassage : std::atoi(a[5].c_str() + a[5].find('x') + 1)); return 0;
    }
    if (cmd == "make" && a.size() > 8) {  // MODEL FOLDER_OF_THE_ORIGINAL INPUTS PASSAGES OUT KINDS LAYER...: goes on where it was stopped; KINDS 334+3: see make_down
        const Kinds kinds = kinds_of(a[7].substr(0, 3)); const bool extra = a[7].size() > 3; if (extra && (a[7].size() != 5 || a[7][3] != '+' || a[7][4] < '2' || a[7][4] >= a[7][2])) throw std::runtime_error("after + stands one digit, smaller than that of down");
        ThreadPool pool(physical_cores()); const Today t(a[2]); Original o(a[3]); for (size_t i = 8; i < a.size(); i++) {
            const int l = std::atoi(a[i].c_str()), passages = std::atoi(a[5].c_str()); make_layer(o, t, a[4], passages, a[6], l, kinds, pool); if (extra) make_down(o, t, a[4], passages, a[6], l, kinds, kFmts[a[7][4] - '2'], pool); o.clear();
        }
        return 0;
    }
    if (cmd == "judge" && a.size() > 8) {  // MODEL FOLDER_OF_THE_ORIGINAL TEXT INPUTS PASSAGES[xTOKENS] OUT KINDS LAYER...
        const int n = std::atoi(a[6].c_str()); const bool starts = a[6].find('x') != std::string::npos; Measure m{Today(a[2]), Original(a[3]), ThreadPool(4), "", a[5], 0, n, 0, 0, 0}; const auto sort = starts ? text_kinds(a[2], a[4], kStarts + n, kStart) : text_kinds(a[2], a[4], n);
        for (int k = 0; k < 4; k++) std::fprintf(stderr, "kind %d: %.3f of the text\n", k, double(std::count(sort.begin(), sort.end(), k)) / double(sort.size()));
        for (size_t i = 9; i < a.size(); i++) { m.judge(a[7], std::atoi(a[i].c_str()), kinds_of(a[8]), sort, starts); m.from.clear(); }
        return 0;
    }
    if (cmd == "gather" && a.size() == 5) {  // MODEL FOLDER_OF_THE_ORIGINAL FOLDER: turns what `record` left there into moments; `record` can then go on
        ThreadPool pool(physical_cores()); Original o(a[3]); gather(o, Today(a[2]), a[4], pool); return 0;
    }
    if (cmd == "fixed" && a.size() > 6) {  // MODEL FOLDER_OF_THE_ORIGINAL MOMENTS OUT NAME:BITS...: matrices that are not experts, in 2 to 4 bits
        ThreadPool pool(physical_cores()); const Today t(a[2]); Original o(a[3]);
        for (size_t i = 6; i < a.size(); i++) { const size_t c = a[i].find(':'); const int bits = c == std::string::npos ? 0 : std::atoi(a[i].c_str() + c + 1); if (bits < 2 || bits > 4) throw std::runtime_error("bits are 2 to 4: " + a[i]); make_fixed(o, t, a[4], a[5], a[i].substr(0, c), kFmts[bits - 2], pool); }
        return 0;
    }
    if (cmd == "distance" && a.size() > 6) {  // MODEL FOLDER_OF_THE_ORIGINAL MOMENTS_OF_OTHER_WORDS OUT NAME...: bits, today's error, ours, MB saved
        ThreadPool pool(physical_cores()); const Today t(a[2]); Original o(a[3]);
        for (size_t i = 6; i < a.size(); i++) { const Distance d = distance(o, t, a[4], a[5], a[i], pool); std::printf("%-36s R%d %.6f %.6f %.3f\n", a[i].c_str(), ring_planes(d.fmt) + 2, d.today, d.ours, (double(d.before) - double(d.after)) / 1e6); std::fflush(stdout); }
        return 0;
    }
    if (cmd == "table") {  // trains the tables and says how good they are, rounding included
        ThreadPool pool(4); std::mt19937 r(5); std::normal_distribution<float> gauss; std::vector<float> w(size_t(256) * 2048); for (auto& x : w) x = gauss(r); std::vector<float> H(size_t(2048) * 2048); for (int i = 0; i < 2048; i++) H[size_t(i) * 2049] = 1; const Moments m = factor(H, 2048, 0, false, pool);
        for (Fmt f : {Fmt::R2, Fmt::R3, Fmt::R4}) {
            const RingTable t = train_table(f, 24, pool); const double t0 = now_s(); const auto y = decode(f, t, search(f, t, w.data(), 256, 2048, m, pool), 256, 2048); double d = 0, s = 0; for (size_t i = 0; i < w.size(); i++) { d += (w[i] - y[i]) * (w[i] - y[i]); s += w[i] * w[i]; }
            std::printf("%d bits: error %.4f, %.0f ns a weight\n    {{", 2 + ring_planes(f), d / s, (now_s() - t0) * 4e9 / double(w.size())); for (int v : t.value) std::printf("%d, ", v); std::printf("}, %.6ff},\n", t.step[8]); std::fflush(stdout);
        }
        return 0;
    }
    if (cmd == "measure" && a.size() > 11) {  // MODEL FOLDER_OF_THE_ORIGINAL INPUTS PASSAGES INPUTS_FOR_THE_TEST FIRST PASSAGES PRIOR DAMP LAYER...
        Measure m{Today(a[2]), Original(a[3]), ThreadPool(4), a[4], a[6], std::atoi(a[5].c_str()), std::atoi(a[8].c_str()), std::atoi(a[7].c_str()), (float)std::atof(a[9].c_str()), (float)std::atof(a[10].c_str())};
        for (size_t i = 11; i < a.size(); i++) m.experts(std::atoi(a[i].c_str()));
        return 0;
    }
    std::fprintf(stderr, "commands: check, record, gather, table, make, fixed, judge, distance, measure\n"); return 2;
} catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); return 1; }
