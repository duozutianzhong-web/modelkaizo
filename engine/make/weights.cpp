// Makes the weights of our own format from the original model.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <numeric>
#include <random>

#include "original.h"
#include "pack.h"
#include "record.h"
#include "search.h"

using namespace mk;

namespace {
RingTable ring(std::initializer_list<int> v, float step) { RingTable t; std::copy(v.begin(), v.end(), t.value); for (int i = 0; i < 16; i++) t.step[i] = step * std::exp2(float(i - 8) / 8); return t; }
struct Today { File f; PackDir dir; explicit Today(const std::string& path) { f.open(path); dir = read_pack_dir(f); }
    std::vector<float> rows(const std::string& name, int first, int n, int expert = 0) {  // as the engine reads them
        const PackMat* m = nullptr; uint64_t off = 0; for (int k = 0; k < 3; k++) if (name.find(kExpertParts[k]) != std::string::npos) { const auto& e = dir.experts.at(std::atoi(name.c_str() + 4)); m = &e.part[k]; off = e.off + dir.expert_size(std::atoi(name.c_str() + 4)) * expert + m->off; }
        if (!m) { m = &dir.mats.at(name); off = m->off; }
        const size_t st = group_layout(m->fmt, m->nc).stride; std::vector<uint8_t> b(st); QMat q; q.fmt = m->fmt; q.lut = m->lut; q.nr = kRows; q.nc = m->nc; q.data = b.data(); std::vector<float> g(size_t(kRows) * m->nc), w;
        for (int r = first / kRows * kRows; r < first + n; r += kRows) { f.read_at(b.data(), st, off + uint64_t(r / kRows) * st); decode_group(q, 0, g.data()); for (int i = 0; i < kRows; i++) if (r + i >= first && r + i < first + n) w.insert(w.end(), &g[size_t(i) * m->nc], &g[size_t(i) * m->nc] + m->nc); }
        return w;
    }
};
const RingTable& table(Fmt f) {  // from `weights table`; the steps are an eighth of an octave apart, the ninth is for the size of the row
    static const RingTable t[3] = {
        ring({97, -9, 25, -65, -5, -37, 21, 69, 127, -63, -15, 37, -41, 77, 31, -1, -55, 27, 71, -17, 25, 79, -7, -47, -3, 41, 105, -49, -11, 21, 67, -45}, 0.020199f),
        ring({57, -67, -47, 41, 37, 69, -11, -31, -49, -3, -27, -69, -19, 9, -81, -3, -33, 51, 37, 99, 15, -55, -29, -11, 83, -15, 127, -99, -1, -17, 33, 15}, 0.022625f),
        ring({-47, -17, 39, -31, -65, 19, 33, -41, 127, -49, 13, -5, -1, -23, 7, 79, 53, 9, -39, 103, -29, 57, -89, 13, 21, 7, 1, -73, 63, 23, -31, -15}, 0.023985f)};
    return t[ring_planes(f)];
}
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
        for (int fb = 0; fb < 2; fb++) { const Moments m = factor(H, nc, damp, fb, pool); for (int k = 0; k < 3; k++) { r[k][fb] = decode(kFmts[k], table(kFmts[k]), search(kFmts[k], table(kFmts[k]), w.data(), rows, nc, m, pool), rows, nc); line(name, ("R" + std::to_string(k + 2) + (fb ? " feedback" : " plain")).c_str(), error(r[k][fb])); } }
        line(name, "seconds", now_s() - t0); return r;
    }
    static void act(Mat& g, const Mat& u) { for (size_t i = 0; i < g.size(); i++) g[i] = g[i] / (1 + std::exp(-g[i])) * u[i]; }
    Mat times(const Mat& w, int nc, const Mat& x) { const int rows = int(w.size() / nc); Mat y(x.size() / nc * rows); products(w.data(), rows, nc, x.data(), x.size() / nc, y.data(), pool); return y; }
    Mat middle(const Mat& g, const Mat& u, const Mat& x) { Mat a = times(g, 2048, x); act(a, times(u, 2048, x)); return a; }

    void experts(int layer) {
        const std::string b = "blk." + std::to_string(layer) + "."; const int D = 2048, E = 256; const Mat x = recorded(cal, b + "ffn_gate_inp.weight", D, cals), z = recorded(test, b + "ffn_gate_inp.weight", D, tests, first), router = from.rows(b + "ffn_gate_inp.weight", 0, E);
        auto chosen = [&](const Mat& in) { const Mat l = times(router, D, in); std::vector<std::vector<int>> by(E); std::vector<int> o(E); for (size_t t = 0; t < in.size() / D; t++) { std::iota(o.begin(), o.end(), 0); std::partial_sort(o.begin(), o.begin() + 8, o.end(), [&](int a, int c) { return l[t * E + a] > l[t * E + c]; }); for (int i = 0; i < 8; i++) by[o[i]].push_back((int)t); } return by; };
        const auto by = chosen(x), bz = chosen(z); std::vector<int> order; for (int e = 0; e < E; e++) if (bz[e].size() >= 24) order.push_back(e);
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
    void fixed() {
        struct One { const char *name, *in; int nc; }; std::string last; Mat H, Ht;
        for (const One& o : {One{"blk.20.attn_qkv_gate", "blk.20.attn_qkv_gate", 2048}, {"blk.20.ssm_beta_alpha", "blk.20.attn_qkv_gate", 2048}, {"blk.20.ssm_out", "blk.20.ssm_out", 4096}, {"blk.20.hc_attn_down_inject", "blk.20.hc_attn_down_inject", 8192}, {"blk.20.hc_attn_up", "blk.20.hc_attn_up", 256},
                 {"blk.19.attn_q", "blk.19.attn_q", 2048}, {"blk.19.attn_k", "blk.19.attn_q", 2048}, {"blk.19.attn_v", "blk.19.attn_q", 2048}, {"blk.19.attn_output", "blk.19.attn_output", 4096},
                 {"blk.20.ffn_gate_shexp", "blk.20.ffn_gate_inp", 2048}, {"blk.20.ffn_up_shexp", "blk.20.ffn_gate_inp", 2048}, {"blk.20.ffn_down_shexp", "", 512}, {"output", "output", 2048}}) {
            const std::string W = ".weight", n = o.name + W; const int rows = std::min(today.dir.mats.at(n).rows, 8192);
            if (last != o.in) {
                last = o.in; H = Ht = {}; const std::string b = "blk.20.ffn_"; Mat g, u; if (last.empty()) { g = from.rows(b + "gate_shexp.weight", 0, 512); u = from.rows(b + "up_shexp.weight", 0, 512); }
                auto add = [&](const std::string& f, int a, int n, Mat& to) { for (int p = a; p < a + n; p++) { const Mat x = last.empty() ? middle(g, u, recorded(f, b + "gate_inp.weight", 2048, 1, p)) : recorded(f, last + W, o.nc, 1, p); add_moments(x.data(), x.size() / o.nc, o.nc, 1, to, pool); } };
                add(cal, 0, cals, H); add(test, first, tests, Ht);
            }
            matrix(o.name, from.rows(n, 0, rows), today.rows(n, 0, rows), o.nc, H, Ht);
        }
    }
};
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
    if (cmd == "record" && a.size() > 7) { record(a[2], a[3], a[4], {a.begin() + 7, a.end()}, std::atoi(a[5].c_str()), std::atof(a[6].c_str()), 9.5); return 0; }  // MODEL TEXT FOLDER PASSAGES SECONDS NAME...
    if (cmd == "table") {  // trains the tables and says how good they are, rounding included
        ThreadPool pool(4); std::mt19937 r(5); std::normal_distribution<float> gauss; std::vector<float> w(size_t(256) * 2048); for (auto& x : w) x = gauss(r); std::vector<float> H(size_t(2048) * 2048); for (int i = 0; i < 2048; i++) H[size_t(i) * 2049] = 1; const Moments m = factor(H, 2048, 0, false, pool);
        for (Fmt f : {Fmt::R2, Fmt::R3, Fmt::R4}) {
            const RingTable t = train_table(f, 24, pool); const double t0 = now_s(); const auto y = decode(f, t, search(f, t, w.data(), 256, 2048, m, pool), 256, 2048); double d = 0, s = 0; for (size_t i = 0; i < w.size(); i++) { d += (w[i] - y[i]) * (w[i] - y[i]); s += w[i] * w[i]; }
            std::printf("%d bits: error %.4f, %.0f ns a weight\n    {{", 2 + ring_planes(f), d / s, (now_s() - t0) * 4e9 / double(w.size())); for (int v : t.value) std::printf("%d, ", v); std::printf("}, %.6ff},\n", t.step[8]); std::fflush(stdout);
        }
        return 0;
    }
    if (cmd == "measure" && a.size() > 11) {  // MODEL FOLDER_OF_THE_ORIGINAL INPUTS PASSAGES INPUTS_FOR_THE_TEST FIRST PASSAGES PRIOR DAMP fixed|LAYER...
        Measure m{Today(a[2]), Original(a[3]), ThreadPool(4), a[4], a[6], std::atoi(a[5].c_str()), std::atoi(a[8].c_str()), std::atoi(a[7].c_str()), (float)std::atof(a[9].c_str()), (float)std::atof(a[10].c_str())};
        for (size_t i = 11; i < a.size(); i++) if (a[i] == "fixed") m.fixed(); else m.experts(std::atoi(a[i].c_str()));
        return 0;
    }
    std::fprintf(stderr, "commands: check, record, table, measure\n"); return 2;
} catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); return 1; }
