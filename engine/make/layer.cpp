#include "layer.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <numeric>

#include "record.h"

namespace fs = std::filesystem;
namespace mk {
namespace {
using Mat = std::vector<float>;
constexpr int kDim = 2048, kFf = 512, kExperts = 256;
int rows_of(int part) { return part < 2 ? kFf : kDim; }
int inputs_of(int part) { return part < 2 ? kDim : kFf; }
uint64_t bytes_of(int part) { return qmat_bytes(kExpertKinds[part], rows_of(part), inputs_of(part)); }
uint64_t place(int expert, int part) { uint64_t all = 0, before = 0; for (int k = 0; k < 3; k++) { const uint64_t n = sizeof(GroupHead) + bytes_of(k); if (k < part) before += n; all += n; } return all * expert + before; }
RingTable ring(std::initializer_list<int> v, float step) { RingTable t; std::copy(v.begin(), v.end(), t.value); for (int i = 0; i < 16; i++) t.step[i] = step * std::exp2(float(i - 8) / 8); return t; }

// How far the words seen are trusted. prior: how many tokens the average input of the layer counts for besides the expert's own; damp: see factor().
// Every fifth passage is held back; what does best on it, on some of the rows, is then done with all passages. The first way is the search without feedback.
struct Trust { float prior, damp; };
constexpr Trust kTrust[] = {{0, 0}, {1000, 1}, {3000, 2}, {10000, 4}};
constexpr int kHeld = 5;
bool held(int token) { return token / kPassage % kHeld == kHeld - 1; }

struct Chosen { std::vector<uint8_t> groups; int way; double gain; };  // gain: error on what was held back, against that without feedback
Chosen best_search(Fmt f, const Mat& w, int nc, const Mat& seen, const Mat& unseen, const Mat& usual, float usual_tokens, ThreadPool& pool) {
    const RingTable& t = ring_table(f); const int rows = int(w.size() / nc), step = rows / 128; Mat some; for (int r = step / 2; r < rows; r += step) some.insert(some.end(), &w[size_t(r) * nc], &w[size_t(r) * nc] + nc);
    auto moments = [&](const Mat& own, Trust k) { Mat H = own; for (size_t i = 0; i < H.size(); i++) H[i] += k.prior / usual_tokens * usual[i]; return H; };
    double least = INFINITY, plain = 0; int way = 0;
    if (!unseen.empty()) for (int i = 0; i < int(std::size(kTrust)); i++) {
        Mat d = decode(f, t, search(f, t, some.data(), 128, nc, factor(moments(seen, kTrust[i ? i : 1]), nc, kTrust[i].damp, i > 0, pool), pool), 128, nc); for (size_t k = 0; k < d.size(); k++) d[k] -= some[k];
        const double e = output_size(d.data(), 128, nc, unseen, pool); if (!i) plain = e; if (e < least) { least = e; way = i; }
    }
    Mat H = seen; for (size_t i = 0; i < unseen.size(); i++) H[i] += unseen[i];
    return {search(f, t, w.data(), rows, nc, factor(moments(H, kTrust[way ? way : 1]), nc, kTrust[way].damp, way > 0, pool), pool), way, plain ? least / plain : 1};
}
}  // namespace

const RingTable& ring_table(Fmt f) {  // from `weights table`; the steps are an eighth of an octave apart, the ninth is for the size of the row
    static const RingTable t[3] = {
        ring({97, -9, 25, -65, -5, -37, 21, 69, 127, -63, -15, 37, -41, 77, 31, -1, -55, 27, 71, -17, 25, 79, -7, -47, -3, 41, 105, -49, -11, 21, 67, -45}, 0.020199f),
        ring({57, -67, -47, 41, 37, 69, -11, -31, -49, -3, -27, -69, -19, 9, -81, -3, -33, 51, 37, 99, 15, -55, -29, -11, 83, -15, 127, -99, -1, -17, 33, 15}, 0.022625f),
        ring({-47, -17, 39, -31, -65, 19, 33, -41, 127, -49, 13, -5, -1, -23, 7, 79, 53, 9, -39, 103, -29, 57, -89, 13, 21, 7, 1, -73, 63, 23, -31, -15}, 0.023985f)};
    return t[ring_planes(f)];
}
GroupHead group_head(const std::string& name, int expert, Fmt f, int rows, int nc, const std::vector<uint8_t>& g) {
    GroupHead h{}; std::memcpy(h.magic, "MKGROUP1", 8); h.fmt = uint32_t(f); h.rows = uint32_t(rows); h.nc = uint32_t(nc); h.expert = expert; h.bytes = g.size(); h.sum = digest(g.data(), g.size());
    const RingTable& t = ring_table(f); for (int i = 0; i < 32; i++) h.table[i] = t.value[i]; std::copy(t.step, t.step + 16, h.table + 32);
    if (name.size() >= sizeof h.name || g.size() != qmat_bytes(f, rows, nc)) throw std::runtime_error("cannot store " + name);
    std::memcpy(h.name, name.data(), name.size()); return h;
}
std::vector<uint8_t> read_part(const File& f, int layer, int expert, int part) {
    const uint64_t at = place(expert, part), n = bytes_of(part); if (f.size() < at + sizeof(GroupHead) + n) return {};
    GroupHead h; f.read_at(&h, sizeof h, at); std::vector<uint8_t> g(n); f.read_at(g.data(), n, at + sizeof h);
    const GroupHead want = group_head("blk." + std::to_string(layer) + "." + kExpertParts[part], expert, kExpertKinds[part], rows_of(part), inputs_of(part), g); return std::memcmp(&h, &want, sizeof h) ? std::vector<uint8_t>() : g;
}
std::string layer_file(const std::string& folder, int layer) { return folder + "/layer-" + std::to_string(layer) + ".groups"; }

Routed routed(Original& from, const std::string& folder, int layer, int first, int passages, ThreadPool& pool) {
    constexpr int T = 8; Routed r; const std::string n = "blk." + std::to_string(layer) + ".ffn_gate_inp.weight"; r.x = recorded(folder, n, kDim, passages, first); r.by.resize(kExperts);
    const Mat w = from.rows(n, 0, kExperts); const size_t m = r.x.size() / kDim; Mat l(m * kExperts); products(w.data(), kExperts, kDim, r.x.data(), m, l.data(), pool); std::vector<int> o(kExperts);
    for (size_t t = 0; t < m; t++) { const float* p = &l[t * kExperts]; std::iota(o.begin(), o.end(), 0); std::partial_sort(o.begin(), o.begin() + T, o.end(), [&](int a, int b) { return p[a] > p[b]; }); for (int i = 0; i < T; i++) r.by[o[i]].push_back(int(t)); }
    return r;
}
Mat middle(const Mat& gate, const Mat& up, const Mat& x, int dim, ThreadPool& pool) {
    const int ff = int(gate.size() / dim); const size_t m = x.size() / dim; Mat g(m * ff), u(m * ff); products(gate.data(), ff, dim, x.data(), m, g.data(), pool); products(up.data(), ff, dim, x.data(), m, u.data(), pool);
    for (size_t i = 0; i < g.size(); i++) g[i] = g[i] / (1 + std::exp(-g[i])) * u[i];
    return g;
}

void make_layer(Original& from, const std::string& inputs, int passages, const std::string& folder, int layer, ThreadPool& pool) {
    const std::string to = layer_file(folder, layer), part = to + ".part"; if (fs::exists(fs_path(to))) return;
    const double t0 = now_s(); fs::create_directories(fs_path(folder)); from.whole(layer); const double t1 = now_s(); File out; out.open_rw(part);
    std::vector<int> todo; for (int e = 0; e < kExperts; e++) { bool there = true; for (int k = 0; k < 3; k++) there = there && !read_part(out, layer, e, k).empty(); if (!there) todo.push_back(e); }
    const Routed r = routed(from, inputs, layer, 0, passages, pool); const std::string name = "blk." + std::to_string(layer) + ".";
    Mat some; const int apart = std::max(8, passages * kPassage / 8192); for (int t = 0; t < passages * kPassage; t += apart) if (!held(t)) some.insert(some.end(), &r.x[size_t(t) * kDim], &r.x[size_t(t) * kDim] + kDim);  // what the average input is taken from
    const float count = float(some.size() / kDim); Mat usual; add_moments(some.data(), some.size() / kDim, kDim, 1, usual, pool); const double t2 = now_s(); std::mutex lock; int ways[2][std::size(kTrust)] = {}; double gain[2] = {};
    pool.dynamic((int)todo.size(), 1, [&](int a, int b) { ThreadPool one(1); for (int i = a; i < b; i++) {
        const int e = todo[i]; Mat w[3], own[2], H[2], G[2], Gu; for (int k = 0; k < 3; k++) w[k] = from.rows(name + kExpertParts[k] + ".weight", 0, rows_of(k), e);
        for (int t : r.by[e]) own[held(t)].insert(own[held(t)].end(), &r.x[size_t(t) * kDim], &r.x[size_t(t) * kDim] + kDim);
        for (int k = 0; k < 2; k++) { const size_t m = own[k].size() / kDim; if (!m && k) continue; const Mat mid = middle(w[0], w[1], own[k], kDim, one); add_moments(own[k].data(), m, kDim, 1, H[k], one); add_moments(mid.data(), m, kFf, 1, G[k], one); }
        { const Mat mid = middle(w[0], w[1], some, kDim, one); add_moments(mid.data(), mid.size() / kFf, kFf, 1, Gu, one); }
        w[0].insert(w[0].end(), w[1].begin(), w[1].end());  // gate and up have the same inputs
        Chosen c[2] = {best_search(kExpertKinds[0], w[0], kDim, H[0], H[1], usual, count, one), best_search(kExpertKinds[2], w[2], kFf, G[0], G[1], Gu, count, one)};
        const auto half = c[0].groups.begin() + std::ptrdiff_t(bytes_of(0)); const std::vector<uint8_t> g[3] = {{c[0].groups.begin(), half}, {half, c[0].groups.end()}, std::move(c[1].groups)};
        for (int k = 0; k < 3; k++) { const GroupHead h = group_head(name + kExpertParts[k], e, kExpertKinds[k], rows_of(k), inputs_of(k), g[k]); std::vector<uint8_t> all(sizeof h + g[k].size()); std::memcpy(all.data(), &h, sizeof h); std::memcpy(&all[sizeof h], g[k].data(), g[k].size()); out.write_at(all.data(), all.size(), place(e, k)); }
        std::lock_guard l(lock); for (int k = 0; k < 2; k++) { ways[k][c[k].way]++; gain[k] += c[k].gain; }
    } });
    out.sync(); out.close(); const double n = std::max<double>(1, double(todo.size())); replace_file(part, to);
    std::printf("layer %d: %d experts in %.0f s, %.1f s of a core for each; %.0f s to read the original, %.0f s to sort the inputs; %.1f GB of RAM at most\n", layer, (int)todo.size(), now_s() - t2, (now_s() - t2) * pool.size() / n, t1 - t0, t2 - t1, double(peak_rss_bytes()) / 1e9);
    for (int k = 0; k < 2; k++) { std::printf("  %s: held back words %.2f of the error without feedback; experts by trust, from none:", k ? "down" : "gate and up", gain[k] / n); for (int x : ways[k]) std::printf(" %d", x); std::printf("\n"); }
    std::fflush(stdout);
}

}  // namespace mk
