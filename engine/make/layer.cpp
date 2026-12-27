#include "layer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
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
uint64_t bytes_of(const Kinds& kinds, int part) { return qmat_bytes(kinds[part], rows_of(part), inputs_of(part)); }
uint64_t place(const Kinds& kinds, int expert, int part) { uint64_t all = 0, before = 0; for (int k = 0; k < 3; k++) { const uint64_t n = sizeof(GroupHead) + bytes_of(kinds, k); if (k < part) before += n; all += n; } return all * expert + before; }
RingTable ring(std::initializer_list<int> v, float step) { RingTable t; std::copy(v.begin(), v.end(), t.value); for (int i = 0; i < 16; i++) t.step[i] = step * std::exp2(float(i - 8) / 8); return t; }

// How far the words seen are trusted. prior: how many tokens the average input of the layer counts for besides the expert's own; damp: see factor().
// Every fifth passage is held back; what does best on it, on some of the rows, is then done with all passages. The first way is the search without feedback.
struct Trust { float prior, damp; };
constexpr Trust kTrust[] = {{1000, 0}, {100, 0.1f}, {300, 0.3f}, {1000, 1}, {5000, 3}};
constexpr int kHeld = 5;
// The first words of a text have inputs of their own, and in some experts outputs a million times as large as all others; every later word looks back at them.
// So there are short beginnings besides the passages, and the first words count more often.
constexpr int kFirst = 3; constexpr float kOften = 16;
struct Word { int text, place; };
Word word(const Routed& r, int t) { const int p = r.passages * kPassage; return t < p ? Word{t / kPassage, t % kPassage} : Word{(t - p) / kStart, (t - p) % kStart}; }
bool held(const Routed& r, int t) { return word(r, t).text % kHeld == kHeld - 1; }

// gain: error on what was held back, against that without feedback. ours, today: the same error as a share of the output, matrix by matrix, added up:
// nearly what a whole expert has. It is that of a search that has not seen these words, so it is no better than what new text will get.
struct Chosen { std::vector<uint8_t> groups; int way; double gain, ours, today; };
// now: today's rows. parts: matrices with the same inputs, one below the other. only: the way already chosen, to have its errors again without the search of all rows.
Chosen best_search(Fmt f, const Mat& w, const Mat& now, int parts, int nc, const Mat& seen, const Mat& unseen, const Mat& usual, float usual_tokens, ThreadPool& pool, int only = -1) {
    constexpr int kSome = 128; const RingTable& t = ring_table(f); const int rows = int(w.size() / nc), step = rows / kSome; Mat some, then; for (int r = step / 2; r < rows; r += step) for (auto& [to, x] : {std::pair(&some, &w), {&then, &now}}) to->insert(to->end(), &(*x)[size_t(r) * nc], &(*x)[size_t(r) * nc] + nc);
    auto moments = [&](const Mat& own, Trust k) { Mat H = own; for (size_t i = 0; i < H.size(); i++) H[i] += k.prior / usual_tokens * usual[i]; return H; };
    double size[2] = {}; auto share = [&](Mat y) { double e = 0; for (size_t k = 0; k < y.size(); k++) y[k] -= some[k]; for (int p = 0; p < parts; p++) e += output_size(&y[y.size() / parts * p], kSome / parts, nc, unseen, pool) / size[p]; return e; };
    Chosen c{{}, 0, 1, 0, 0}; double plain = 0;
    if (!unseen.empty()) {
        for (int p = 0; p < parts; p++) size[p] = output_size(&some[some.size() / parts * p], kSome / parts, nc, unseen, pool) + 1e-30;
        c.today = share(then);
        for (int i = 0; i < int(std::size(kTrust)); i++) { if (only >= 0 && i != only) continue; const double e = share(decode(f, t, search(f, t, some.data(), kSome, nc, factor(moments(seen, kTrust[i]), nc, kTrust[i].damp, i > 0, pool), pool), kSome, nc)); if (!i) plain = e; if (!i || i == only || e < c.ours) { c.ours = e; c.way = i; } }
        c.gain = c.ours / std::max(plain, 1e-30);
    }
    if (only >= 0) return c;
    Mat H = seen; for (size_t i = 0; i < unseen.size(); i++) H[i] += unseen[i];
    c.groups = search(f, t, w.data(), rows, nc, factor(moments(H, kTrust[c.way]), nc, kTrust[c.way].damp, c.way > 0, pool), pool); return c;
}
Mat sample(const Routed& r) {  // what the average input is taken from
    Mat some; const int apart = std::max(8, r.passages * kPassage / 8192); for (int t = 0; t < r.passages * kPassage; t += apart) if (!held(r, t)) some.insert(some.end(), &r.x[size_t(t) * kDim], &r.x[size_t(t) * kDim] + kDim);
    return some;
}
// The moments of the inputs of an expert, [1]: of the words held back; of gate and up, of down, and of down for the average input.
// down: a word counts by the share of its output that an error is, not by the size of the error, or a few words outweigh all others.
struct Seen { Mat x[2], mid[2], usual; };
Seen seen(const Routed& r, int e, const Mat* w, const Mat& some, ThreadPool& pool) {
    Seen s; Mat own[2]; std::vector<float> often[2]; float usual_size = 0;
    for (int t : r.by[e]) { const int k = held(r, t); own[k].insert(own[k].end(), &r.x[size_t(t) * kDim], &r.x[size_t(t) * kDim] + kDim); often[k].push_back(word(r, t).place < kFirst ? std::sqrt(kOften) : 1.f); }
    auto middles = [&](const Mat& x, const std::vector<float>* often) {
        Mat mid = middle(w[0], w[1], x, kDim, pool); const size_t m = mid.size() / kFf; if (!m) return mid; Mat y(m * kDim); products(w[2].data(), kDim, kFf, mid.data(), m, y.data(), pool);
        std::vector<float> size(m); for (size_t i = 0; i < y.size(); i++) size[i / kDim] += y[i] * y[i];
        if (!usual_size) { auto o = size; std::nth_element(o.begin(), o.begin() + std::ptrdiff_t(m / 2), o.end()); usual_size = o[m / 2] + 1e-20f; }
        for (size_t i = 0; i < mid.size(); i++) mid[i] *= std::sqrt(usual_size / (size[i / kFf] + usual_size)) * (often ? (*often)[i / kFf] : 1);
        return mid;
    };
    for (int k = 0; k < 2; k++) {
        if (own[k].empty() && k) continue;
        const Mat mid = middles(own[k], &often[k]); add_moments(mid.data(), mid.size() / kFf, kFf, 1, s.mid[k], pool);
        for (size_t i = 0; i < own[k].size(); i++) own[k][i] *= often[k][i / kDim];
        add_moments(own[k].data(), own[k].size() / kDim, kDim, 1, s.x[k], pool);
    }
    const Mat mid = middles(some, nullptr); add_moments(mid.data(), mid.size() / kFf, kFf, 1, s.usual, pool); return s;
}
void put(File& out, uint64_t at, const GroupHead& h, const std::vector<uint8_t>& g) { std::vector<uint8_t> all(sizeof h + g.size()); std::memcpy(all.data(), &h, sizeof h); std::memcpy(&all[sizeof h], g.data(), g.size()); out.write_at(all.data(), all.size(), at); }
}  // namespace

Today::Today(const std::string& path) { f.open(path); dir = read_pack_dir(f); }
std::vector<float> Today::rows(const std::string& name, int first, int n, int expert) const {  // as the engine reads them
    const PackMat* m = nullptr; uint64_t off = 0; for (int k = 0; k < 3; k++) if (name.find(kExpertParts[k]) != std::string::npos) { const int l = std::atoi(name.c_str() + 4); m = &dir.expert(l, std::max(0, expert)).part[k]; off = dir.expert_off(l, std::max(0, expert)) + m->off; }
    if (!m) { m = &dir.mats.at(name); off = m->off; }
    const size_t st = group_layout(m->fmt, m->nc).stride; std::vector<uint8_t> b(st); QMat q; q.fmt = m->fmt; q.lut = m->lut; q.nr = kRows; q.nc = m->nc; q.data = b.data(); std::vector<float> g(size_t(kRows) * m->nc), w;
    for (int r = first / kRows * kRows; r < first + n; r += kRows) { f.read_at(b.data(), st, off + uint64_t(r / kRows) * st); decode_group(q, 0, g.data()); for (int i = 0; i < kRows; i++) if (r + i >= first && r + i < first + n) w.insert(w.end(), &g[size_t(i) * m->nc], &g[size_t(i) * m->nc] + m->nc); }
    return w;
}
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
std::vector<uint8_t> read_part(const File& f, const Kinds& kinds, int layer, int expert, int part) {
    const uint64_t at = place(kinds, expert, part), n = bytes_of(kinds, part); if (f.size() < at + sizeof(GroupHead) + n) return {};
    GroupHead h; f.read_at(&h, sizeof h, at); std::vector<uint8_t> g(n); f.read_at(g.data(), n, at + sizeof h);
    const GroupHead want = group_head("blk." + std::to_string(layer) + "." + kExpertParts[part], expert, kinds[part], rows_of(part), inputs_of(part), g); return std::memcmp(&h, &want, sizeof h) ? std::vector<uint8_t>() : g;
}
std::string layer_file(const std::string& folder, int layer) { return folder + "/layer-" + std::to_string(layer) + ".groups"; }

Routed routed(Original& from, const std::string& folder, int layer, int first, int passages, ThreadPool& pool, int starts) {
    constexpr int T = 8; Routed r; const std::string n = "blk." + std::to_string(layer) + ".ffn_gate_inp.weight"; if (passages) r.x = recorded(folder, n, kDim, passages, first);
    r.passages = passages;
    if (starts) { const Mat s = recorded(folder + "/starts", n, kDim, starts, 0, kStart); r.x.insert(r.x.end(), s.begin(), s.end()); } r.by.resize(kExperts);
    const Mat w = from.rows(n, 0, kExperts); const size_t m = r.x.size() / kDim; Mat l(m * kExperts); products(w.data(), kExperts, kDim, r.x.data(), m, l.data(), pool); std::vector<int> o(kExperts);
    for (size_t t = 0; t < m; t++) { const float* p = &l[t * kExperts]; std::iota(o.begin(), o.end(), 0); std::partial_sort(o.begin(), o.begin() + T, o.end(), [&](int a, int b) { return p[a] > p[b]; }); for (int i = 0; i < T; i++) r.by[o[i]].push_back(int(t)); }
    return r;
}
Mat middle(const Mat& gate, const Mat& up, const Mat& x, int dim, ThreadPool& pool) {
    const int ff = int(gate.size() / dim); const size_t m = x.size() / dim; Mat g(m * ff), u(m * ff); products(gate.data(), ff, dim, x.data(), m, g.data(), pool); products(up.data(), ff, dim, x.data(), m, u.data(), pool);
    for (size_t i = 0; i < g.size(); i++) g[i] = g[i] / (1 + std::exp(-g[i])) * u[i];
    return g;
}

void make_layer(Original& from, const Today& today, const std::string& inputs, int passages, const std::string& folder, int layer, const Kinds& kinds, ThreadPool& pool) {
    const std::string to = layer_file(folder, layer), part = to + ".part", notes = folder + "/layer-" + std::to_string(layer) + ".notes"; if (fs::exists(fs_path(to))) return;
    const double t0 = now_s(); fs::create_directories(fs_path(folder)); from.whole(layer); const double t1 = now_s(); File out; out.open_rw(part);
    std::vector<int> todo; for (int e = 0; e < kExperts; e++) { bool there = true; for (int k = 0; k < 3; k++) there = there && !read_part(out, kinds, layer, e, k).empty(); if (!there) todo.push_back(e); }
    const Routed r = routed(from, inputs, layer, 0, passages, pool, kStarts); const std::string name = "blk." + std::to_string(layer) + ".";
    const Mat some = sample(r);
    const float count = float(some.size() / kDim); Mat usual; add_moments(some.data(), some.size() / kDim, kDim, 1, usual, pool); const double t2 = now_s(); std::mutex lock; int ways[2][std::size(kTrust)] = {}; double gain[2] = {};
    pool.dynamic((int)todo.size(), 1, [&](int a, int b) { ThreadPool one(1); for (int i = a; i < b; i++) {
        const int e = todo[i]; Mat w[3], now[3]; for (int k = 0; k < 3; k++) { const std::string n = name + kExpertParts[k] + ".weight"; w[k] = from.rows(n, 0, rows_of(k), e); now[k] = today.rows(n, 0, rows_of(k), e); }
        const Seen v = seen(r, e, w, some, one);
        for (auto* x : {w, now}) x[0].insert(x[0].end(), x[1].begin(), x[1].end());  // gate and up have the same inputs
        Chosen c[2] = {best_search(kinds[0], w[0], now[0], 2, kDim, v.x[0], v.x[1], usual, count, one), best_search(kinds[2], w[2], now[2], 1, kFf, v.mid[0], v.mid[1], v.usual, count, one)};
        const auto half = c[0].groups.begin() + std::ptrdiff_t(bytes_of(kinds, 0)); const std::vector<uint8_t> g[3] = {{c[0].groups.begin(), half}, {half, c[0].groups.end()}, std::move(c[1].groups)};
        for (int k = 0; k < 3; k++) put(out, place(kinds, e, k), group_head(name + kExpertParts[k], e, kinds[k], rows_of(k), inputs_of(k), g[k]), g[k]);
        std::lock_guard l(lock); { std::ofstream log(fs_path(notes), std::ios::app); log << e << ' ' << r.by[e].size() << ' ' << c[0].way << ' ' << c[1].way << ' ' << c[0].ours + c[1].ours << ' ' << c[0].today + c[1].today << '\n'; } for (int k = 0; k < 2; k++) { ways[k][c[k].way]++; gain[k] += c[k].gain; }
    } });
    out.sync(); out.close();
    std::map<int, std::array<double, 2>> all; { std::ifstream in(fs_path(notes)); double e, words, a, b, ours, then; while (in >> e >> words >> a >> b >> ours >> then) all[int(e)] = {ours, then}; }
    std::string worse; double ratio = 0; int bad = 0; for (auto& [e, x] : all) if (x[1] > 0) { ratio += x[0] / x[1]; if (x[0] > x[1]) { worse += " " + std::to_string(e); bad++; } }
    uint64_t ours = 0, before = 0, more = 0; for (int k = 0; k < 3; k++) { ours += bytes_of(kinds, k) * kExperts; more += (qmat_bytes(Fmt::R4, rows_of(k), inputs_of(k)) - bytes_of(kinds, k)) * bad; before += today.dir.experts.at(layer).part[k].bytes * kExperts; }
    { char s[400]; std::snprintf(s, sizeof s, "layer %d, on held back words: %.2f of today's error on average over %zu experts; %.1f MB instead of %.1f; R4 in all parts for those that are worse would take %.2f MB more\nworse than today, %d:", layer, ratio / std::max<double>(1, double(all.size())), all.size(), double(ours) / 1e6, double(before) / 1e6, double(more) / 1e6, bad);
      std::ofstream(fs_path(folder + "/layer-" + std::to_string(layer) + ".log")) << s << worse << '\n'; std::printf("%s%s\n", s, worse.c_str()); }
    const double n = std::max<double>(1, double(todo.size())); replace_file(part, to);
    std::printf("layer %d: %d experts in %.0f s, %.1f s of a core for each; %.0f s to read the original, %.0f s to sort the inputs; %.1f GB of RAM at most\n", layer, (int)todo.size(), now_s() - t2, (now_s() - t2) * pool.size() / n, t1 - t0, t2 - t1, double(peak_rss_bytes()) / 1e9);
    for (int k = 0; k < 2; k++) { std::printf("  %s: held back words %.2f of the error without feedback; experts by trust, from none:", k ? "down" : "gate and up", gain[k] / n); for (int x : ways[k]) std::printf(" %d", x); std::printf("\n"); }
    std::fflush(stdout);
}

void make_down(Original& from, const Today& today, const std::string& inputs, int passages, const std::string& folder, int layer, const Kinds& kinds, Fmt f, ThreadPool& pool) {
    const std::string first = folder + "/layer-" + std::to_string(layer), base = first + ".down" + std::to_string(2 + ring_planes(f)), to = base + ".groups", part = to + ".part", name = "blk." + std::to_string(layer) + "." + kExpertParts[2];
    uint64_t ours = 0, before = 0; for (int k = 0; k < 3; k++) { ours += bytes_of(kinds, k) * kExperts; before += today.dir.experts.at(layer).part[k].bytes * kExperts; }
    if (ours <= before || fs::exists(fs_path(to))) return;
    struct Note { int way; double ours, today; }; std::map<int, Note> notes; { std::ifstream in(fs_path(first + ".notes")); int e, words, a, b; double x, y; while (in >> e >> words >> a >> b >> x >> y) notes[e] = {b, x, y}; }
    if (notes.size() != kExperts) throw std::runtime_error(first + ".notes does not name every expert");
    auto read = [&] { std::map<int, std::array<double, 4>> all; std::ifstream in(fs_path(base + ".notes")); int e; double a, b, c, d; while (in >> e >> a >> b >> c >> d) all[e] = {a, b, c, d}; return all; };
    const double t0 = now_s(); from.whole(layer); File out; out.open_rw(part); const uint64_t n = qmat_bytes(f, kDim, kFf), each = sizeof(GroupHead) + n; std::vector<int> todo; const auto have = read();
    for (int e = 0; e < kExperts; e++) {
        bool there = have.count(e) && out.size() >= each * (e + 1); if (there) { GroupHead h; std::vector<uint8_t> g(n); out.read_at(&h, sizeof h, each * e); out.read_at(g.data(), n, each * e + sizeof h); const GroupHead want = group_head(name, e, f, kDim, kFf, g); there = !std::memcmp(&h, &want, sizeof h); }
        if (!there) todo.push_back(e);
    }
    const Routed r = routed(from, inputs, layer, 0, passages, pool, kStarts); const Mat some = sample(r); const float count = float(some.size() / kDim); std::mutex lock;
    pool.dynamic((int)todo.size(), 1, [&](int a, int b) { ThreadPool one(1); for (int i = a; i < b; i++) {
        const int e = todo[i]; Mat w[3]; for (int k = 0; k < 3; k++) w[k] = from.rows("blk." + std::to_string(layer) + "." + kExpertParts[k] + ".weight", 0, rows_of(k), e);
        const Mat now = today.rows(name + ".weight", 0, kDim, e); const Seen v = seen(r, e, w, some, one);
        const Chosen c = best_search(f, w[2], now, 1, kFf, v.mid[0], v.mid[1], v.usual, count, one), big = best_search(kinds[2], w[2], now, 1, kFf, v.mid[0], v.mid[1], v.usual, count, one, notes[e].way);
        put(out, each * e, group_head(name, e, f, kDim, kFf, c.groups), c.groups);
        std::lock_guard l(lock); std::ofstream(fs_path(base + ".notes"), std::ios::app) << e << ' ' << notes[e].ours - big.ours << ' ' << big.ours << ' ' << c.ours << ' ' << notes[e].today << '\n';
    } });
    out.sync(); out.close();
    int near = 0; double all = 0, mixed = 0; for (const auto& [e, x] : read()) if (x[3] > 0) { const double small = (x[0] + x[2]) / x[3]; all += small; near += small < 1; mixed += small < 1 ? small : (x[0] + x[1]) / x[3]; }
    const double less = double(bytes_of(kinds, 2) - n) / 1e6; char s[400]; std::snprintf(s, sizeof s, "layer %d, down in %d bits: %.2f of today's error on average, %d of %d experts nearer than today; %.1f MB instead of %.1f. Only for those: %.2f of today's error, %.1f MB; %.0f s\n", layer, 2 + ring_planes(f), all / kExperts, near, kExperts, double(ours) / 1e6 - less * kExperts, double(before) / 1e6, mixed / kExperts, double(ours) / 1e6 - less * near, now_s() - t0);
    std::ofstream(fs_path(base + ".log")) << s; replace_file(part, to); std::printf("%s", s); std::fflush(stdout);
}

}  // namespace mk
