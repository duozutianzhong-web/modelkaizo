#include "fixed.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>

#include "record.h"

namespace fs = std::filesystem;
namespace mk {
namespace {
using Mat = std::vector<float>;
constexpr float kDamp[] = {0, 0.03f, 0.1f, 0.3f, 1};  // see factor(); the first way is the search without feedback
constexpr int kHeld = 5, kSome = 256, kSlice = 16384;  // rows to choose on, rows in memory
const std::string W = ".weight", kDown = "ffn_down_shexp.weight", kRouter = "ffn_gate_inp.weight";

std::string inputs_of(const std::string& name) {
    for (auto [own, like] : {std::pair("ssm_beta_alpha", "attn_qkv_gate"), {"attn_k", "attn_q"}, {"attn_v", "attn_q"}, {"ffn_gate_shexp", "ffn_gate_inp"}, {"ffn_up_shexp", "ffn_gate_inp"}})
        if (const size_t at = name.find("." + std::string(own) + W); at != std::string::npos) return name.substr(0, at + 1) + like + W;
    return name;
}
std::string moments_file(const std::string& folder, const std::string& name) { return folder + "/" + name + ".moments"; }
void add(const std::string& folder, const std::string& name, int n, int until, ThreadPool& pool, const std::function<Mat(int)>& inputs) {
    const std::string to = moments_file(folder, name); Gathered g; if (fs::exists(fs_path(to))) g = gathered(folder, name); else { g.n = n; g.seen.resize(size_t(n) * n); g.held = g.seen; }
    if (g.passages >= until) return;
    for (; g.passages < until; g.passages++) { const Mat x = inputs(g.passages); add_moments(x.data(), x.size() / n, n, 1, g.passages % kHeld == kHeld - 1 ? g.held : g.seen, pool); }
    { File f; f.open_rw(to + ".new"); const int head[2] = {n, until}; f.write_at(head, sizeof head, 0); f.write_at(g.seen.data(), g.seen.size() * 4, sizeof head); f.write_at(g.held.data(), g.held.size() * 4, sizeof head + g.seen.size() * 4); f.sync(); }
    replace_file(to + ".new", to);
}
}  // namespace

Gathered gathered(const std::string& folder, const std::string& name) {
    File f; f.open(moments_file(folder, inputs_of(name))); int head[2]; f.read_at(head, sizeof head, 0); Gathered g; g.n = head[0]; g.passages = head[1]; g.seen.resize(size_t(g.n) * g.n); g.held = g.seen;
    f.read_at(g.seen.data(), g.seen.size() * 4, sizeof head); f.read_at(g.held.data(), g.held.size() * 4, sizeof head + g.seen.size() * 4); return g;
}

void gather(Original& from, const Today& today, const std::string& folder, ThreadPool& pool) {
    int until = 0; std::ifstream(fs_path(folder + "/done")) >> until; std::vector<std::string> names;
    for (auto& e : fs::directory_iterator(fs_path(folder))) if (e.path().extension() == ".f16") names.push_back(e.path().stem().string());
    for (const auto& n : names) {
        const int nc = today.dir.mats.at(n).nc; auto x = [&](int p) { return recorded(folder, n, nc, 1, p); }; add(folder, n, nc, until, pool, x);
        if (const size_t at = n.find(kRouter); at != std::string::npos) {  // the experts' input gives that of the shared expert's `down`
            const std::string b = n.substr(0, at); const int ff = today.dir.mats.at(b + kDown).nc; const Mat g = from.rows(b + "ffn_gate_shexp" + W, 0, ff), u = from.rows(b + "ffn_up_shexp" + W, 0, ff);
            add(folder, b + kDown, ff, until, pool, [&](int p) { return middle(g, u, x(p), nc, pool); });
        }
        fs::remove(fs_path(folder + "/" + n + ".f16"));
    }
}

void make_fixed(Original& from, const Today& today, const std::string& moments, const std::string& folder, const std::string& name, Fmt f, ThreadPool& pool) {
    const std::string to = folder + "/" + name + ".groups"; if (fs::exists(fs_path(to))) return;
    const PackMat& m = today.dir.mats.at(name); const int rows = m.rows, nc = m.nc; const double t0 = now_s(); fs::create_directories(fs_path(folder)); const RingTable& t = ring_table(f); Gathered g = gathered(moments, name); if (g.n != nc || m.pad) throw std::runtime_error("other inputs than " + name);
    Mat some; const int blocks = std::min(rows, kSome) / kRows; for (int b = 0; b < blocks; b++) { const Mat w = from.rows(name, int64_t(rows / kRows) * b / blocks * kRows, kRows); some.insert(some.end(), w.begin(), w.end()); }
    int way = 0; double best = 0, plain = 0; const int n = blocks * kRows;
    for (int i = 0; i < int(std::size(kDamp)); i++) {
        Mat d = decode(f, t, search(f, t, some.data(), n, nc, factor(g.seen, nc, kDamp[i], i > 0, pool), pool), n, nc); for (size_t k = 0; k < d.size(); k++) d[k] -= some[k];
        const double e = output_size(d.data(), n, nc, g.held, pool); if (!i) plain = e; if (!i || e < best) { best = e; way = i; }
    }
    for (size_t i = 0; i < g.seen.size(); i++) g.seen[i] += g.held[i];
    const Moments all = factor(g.seen, nc, kDamp[way], way > 0, pool); g = {}; std::vector<uint8_t> out;
    for (int r = 0; r < rows; r += kSlice) { const int k = std::min(kSlice, rows - r); const Mat w = from.rows(name, r, k); const auto part = search(f, t, w.data(), k, nc, all, pool); out.insert(out.end(), part.begin(), part.end()); }
    const GroupHead h = group_head(name, -1, f, rows, nc, out); { File o; o.open_rw(to + ".part"); o.write_at(&h, sizeof h, 0); o.write_at(out.data(), out.size(), sizeof h); o.sync(); } replace_file(to + ".part", to);
    std::printf("%s: %.2f of the error without feedback on held back words, damp %.2f, %.0f s\n", name.c_str(), best / plain, kDamp[way], now_s() - t0); std::fflush(stdout);
}

Distance distance(Original& from, const Today& today, const std::string& moments, const std::string& folder, const std::string& name, ThreadPool& pool) {
    File f; f.open(folder + "/" + name + ".groups"); GroupHead h; f.read_at(&h, sizeof h, 0); std::vector<uint8_t> g(h.bytes); f.read_at(g.data(), g.size(), sizeof h); const Fmt k = Fmt(h.fmt); const int rows = int(h.rows), nc = int(h.nc);
    if (const GroupHead want = group_head(name, -1, k, rows, nc, g); std::memcmp(&h, &want, sizeof h)) throw std::runtime_error("damaged: " + name);
    Gathered t = gathered(moments, name); for (size_t i = 0; i < t.seen.size(); i++) t.seen[i] += t.held[i];
    double all = 0, d[2] = {}; const size_t group = qmat_bytes(k, kRows, nc);
    for (int r = 0; r < rows; r += kSlice) {
        const int n = std::min(kSlice, rows - r); const Mat w = from.rows(name, r, n); all += output_size(w.data(), n, nc, t.seen, pool);
        for (int s = 0; s < 2; s++) { Mat y = s ? decode(k, ring_table(k), {g.begin() + std::ptrdiff_t(group * (r / kRows)), g.begin() + std::ptrdiff_t(group * ((r + n + kRows - 1) / kRows))}, n, nc) : today.rows(name, r, n); for (size_t i = 0; i < y.size(); i++) y[i] -= w[i]; d[s] += output_size(y.data(), n, nc, t.seen, pool); }
    }
    return {d[0] / all, d[1] / all, today.dir.mats.at(name).bytes, h.bytes, k};
}

}  // namespace mk
