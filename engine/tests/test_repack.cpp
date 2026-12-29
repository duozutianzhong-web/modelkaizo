// Replaces matrices of a small random model. The engine has to compute with the new file, and what does not fit must cost nothing.
// test_repack MODEL.mkp OUT LAYER NAME: writes records for `repack` from a real model, the experts of the layer in R3, R3 and R4 and the
// fixed matrix in N4. The search is a crude one: for trying out sizes and times, not for use.
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <random>
#include <sstream>

#include "groups.h"
#include "../make/repack.h"
#include "model.h"

using namespace mk;
namespace fs = std::filesystem;

static int bad = 0;
static void check(const std::string& what, bool ok) { if (!ok) { std::printf("%s FAILED\n", what.c_str()); bad++; } }
template <class F> static void refuses(const std::string& what, const std::string& reason, F&& f) {
    try { f(); check(what + ": not refused", false); } catch (const std::exception& e) { check(what + ": " + e.what(), std::string(e.what()).find(reason) != std::string::npos); }
}
static std::string bytes_of(const std::string& p) { std::ifstream f(fs_path(p), std::ios::binary); std::stringstream s; s << f.rdbuf(); return s.str(); }
static void put(const std::string& p, const std::string& b) { std::ofstream(fs_path(p), std::ios::binary) << b; }

static RingTable ring(std::initializer_list<int> v, float step) { RingTable t; std::copy(v.begin(), v.end(), t.value); for (int i = 0; i < 16; i++) t.step[i] = step * std::exp2(float(i - 8) / 8); return t; }
static const RingTable kR3 = ring({57, -67, -47, 41, 37, 69, -11, -31, -49, -3, -27, -69, -19, 9, -81, -3, -33, 51, 37, 99, 15, -55, -29, -11, 83, -15, 127, -99, -1, -17, 33, 15}, 0.022625f);
static const RingTable kR4 = ring({-47, -17, 39, -31, -65, 19, 33, -41, 127, -49, 13, -5, -1, -23, 7, 79, 53, 9, -39, 103, -29, 57, -89, 13, 21, 7, 1, -73, 63, 23, -31, -15}, 0.023985f);

using Mat = std::vector<float>;
struct Made { QMat m; std::vector<uint8_t> g; int rows = 0; RingTable t{}; QMat mat() const { QMat q = m; q.data = g.data(); q.ring = ring_layout(m.fmt) ? &t : nullptr; return q; } };
static Mat decoded(const Made& a) {
    const QMat m = a.mat(); const int in = m.nc - m.pad; Mat g(size_t(kRows) * m.nc), w(size_t(a.rows) * in);
    for (int r = 0; r < a.rows; r++) { if (r % kRows == 0) decode_group(m, r / kRows, g.data()); std::copy_n(&g[size_t(r % kRows) * m.nc], in, &w[size_t(r) * in]); }
    return w;
}
static float rms(const float* x, int n) { double s = 0; for (int i = 0; i < n; i++) s += x[i] * x[i]; return float(std::sqrt(s / n)); }

static void ring_row(Fmt f, const RingTable& t, uint8_t* g, const GroupLayout& L, int r, const float* w, int nc) {  // the best bits of one place after the other, against the direction of the ring
    const float all = rms(w, nc); uint32_t u; std::memcpy(&u, &all, 4); u &= 0xFFFF0000u; float size; std::memcpy(&size, &u, 4); const uint16_t top = uint16_t(u >> 16); std::memcpy(g + L.d + r * 2, &top, 2);
    const int planes = ring_planes(f);
    for (int c = 0; c < nc; c += 64) {
        const float one = size > 0 ? rms(w + c, 64) / size : 0; const int s = one > 0 ? std::clamp(int(std::lround(8 + 8 * std::log2(one))), 0, 15) : 0; g[L.scales + size_t(c / 64) * 8 + r / 2] |= uint8_t(s << (4 * (r & 1)));
        const float by = size > 0 ? 1 / (size * t.step[s]) : 0;
        for (int b = 0; b < 2; b++) {
            float x[32]; for (int i = 0; i < 32; i++) x[ring_place(i)] = w[c + 32 * b + i] * by; uint8_t bits[32] = {};
            for (int at = 63; at >= 0; at--) {  // twice around
                const int p = at & 31, after = ((bits[(p + 1) & 31] & 3) << 2 | (bits[(p + 2) & 31] & 3) << 4) & (63 >> planes); float least = INFINITY;
                for (int own = 0; own < 4 << planes; own++) if (const float e = std::fabs(float(ring_value(t, (own & 3) | after | (own >> 2) << (6 - planes))) - x[p]); e < least) { least = e; bits[p] = uint8_t(own); }
            }
            put_ring(f, g, r, c / 32 + b, bits);
        }
    }
}
static void n4_row(uint8_t* g, const GroupLayout& L, int r, const float* w, int nc) {
    const auto& lut = kLut[LUT_IQ4];
    for (int s = 0; s < nc / kSuper; s++) {
        float most = 0; for (int i = 0; i < kSuper; i++) most = std::max(most, std::fabs(w[s * kSuper + i])); const uint16_t h = float_to_half(most / (113 * 31)); std::memcpy(g + L.d + (s * kRows + r) * 2, &h, 2); const float d = half_to_float(h);
        for (int b = s * 8; b < s * 8 + 8; b++) {
            float top = 0; for (int i = 0; i < 32; i++) top = std::max(top, std::fabs(w[b * 32 + i])); const int k = d > 0 ? std::clamp(int(std::lround(top / (113 * d))), 1, 127) : 0; g[L.scales + b * kRows + r] = uint8_t(k);
            for (int c = b * 32; c < b * 32 + 32; c++) { int best = 0; float least = INFINITY; for (int v = 0; v < 16; v++) if (const float e = std::fabs(d * float(k * lut[v]) - w[c]); e < least) { least = e; best = v; } g[L.codes + size_t(c / 8) * 64 + r * 4 + (c & 3)] |= uint8_t(best << (c & 4 ? 4 : 0)); }
        }
    }
}
static Made make(Fmt f, const Mat& w, int rows, const RingTable& t = {}) {
    const int in = int(w.size() / rows); Made a; a.rows = rows; a.t = t; a.m.fmt = f; a.m.lut = f == Fmt::N4 ? uint32_t(LUT_IQ4) : 0; a.m.nc = f == Fmt::FF ? in : (int)align_up(in, kSuper); a.m.pad = a.m.nc - in; a.m.nr = (int)align_up(rows, kRows);
    const auto L = group_layout(f, a.m.nc); a.g.resize(qmat_bytes(f, rows, a.m.nc)); Mat x(a.m.nc);
    for (int r = 0; r < rows; r++) {
        std::copy_n(&w[size_t(r) * in], in, x.begin()); uint8_t* g = &a.g[r / kRows * L.stride];
        if (f == Fmt::FF) for (int c = 0; c < in; c++) std::memcpy(g + (size_t(c) * kRows + r % kRows) * 4, &x[c], 4); else if (f == Fmt::N4) n4_row(g, L, r % kRows, x.data(), a.m.nc); else ring_row(f, a.t, g, L, r % kRows, x.data(), a.m.nc);
    }
    return a;
}
static double error(const Mat& a, const Mat& b) { double d = 0, s = 0; for (size_t i = 0; i < a.size(); i++) { d += (a[i] - b[i]) * (a[i] - b[i]); s += a[i] * a[i]; } return a.size() == b.size() ? d / s : 1e9; }

struct Pack {
    File f; PackDir d; explicit Pack(const std::string& p) { f.open(p); d = read_pack_dir(f); }
    Made get(const std::string& name, int expert = -1) const {
        const PackMat* m = nullptr; uint64_t off = 0; if (expert < 0) { m = &d.mats.at(name); off = m->off; }
        else for (int l = std::atoi(name.c_str() + 4), p = 0; p < 3; p++) if (name.find(kExpertParts[p]) != std::string::npos) { m = &d.expert(l, expert).part[p]; off = d.expert_off(l, expert) + m->off; }
        Made a; a.rows = m->rows; a.m.fmt = m->fmt; a.m.lut = m->lut; a.m.nc = m->nc; a.m.pad = m->pad; a.m.nr = m->nr; if (ring_layout(m->fmt)) a.t = d.rings.at(m->lut); a.g.resize(m->bytes); f.read_at(a.g.data(), a.g.size(), off); return a;
    }
};
struct Named { std::string name; int expert; Made a; };
static void save(const std::string& p, const std::vector<const Named*>& v) { File f; f.create(p); uint64_t at = 0; for (auto* x : v) put_groups(f, at, x->name, x->expert, x->a.rows, x->a.mat()); }

static int from_model(const std::string& model, const std::string& to, int layer, const std::string& name) {
    const Pack p(model); File f; f.create(to); uint64_t at = 0; ThreadPool pool(4); const int ne = (int)p.d.i("expert_count"); std::mutex m; double t = now_s();
    for (int k = 0; k < 3; k++) {
        const std::string n = "blk." + std::to_string(layer) + "." + kExpertParts[k]; double e = 0;
        pool.dynamic(ne, 1, [&](int a, int b) { for (int x = a; x < b; x++) { const Made was = p.get(n, x); const Mat w = decoded(was); const Made is = make(k < 2 ? Fmt::R3 : Fmt::R4, w, was.rows, k < 2 ? kR3 : kR4); const double d = error(w, decoded(is)); std::lock_guard<std::mutex> l(m); e += d; put_groups(f, at, n, x, is.rows, is.mat()); } });
        std::printf("%s: error %.4f of today's\n", n.c_str(), e / ne);
    }
    const Made was = p.get(name); const Mat w = decoded(was); const Made is = make(Fmt::N4, w, was.rows); put_groups(f, at, name, -1, is.rows, is.mat());
    std::printf("%s: error %.4f of today's\n%.0f s\n", name.c_str(), error(w, decoded(is)), now_s() - t); return 0;
}

struct Gguf1 {  // a model with two layers of experts, contents random
    uint64_t F = 96, E = 8, used = 3;
    std::string b; std::mt19937 r{3}; uint64_t n = 0; template <class T> void pod(T v) { b.append(reinterpret_cast<const char*>(&v), sizeof v); }
    void str(const std::string& s) { pod<uint64_t>(s.size()); b += s; }
    void number(const std::string& k, uint32_t v) { str(k); pod<uint32_t>(4); pod(v); n++; }
    void real(const std::string& k, float v) { str(k); pod<uint32_t>(6); pod(v); n++; }
    std::string make() {
        const std::string A = "qwen3moe."; const uint64_t D = 64, V = 64;
        str("general.architecture"); pod<uint32_t>(8); str("qwen3moe"); n++; str("tokenizer.ggml.tokens"); pod<uint32_t>(9); pod<uint32_t>(8); pod<uint64_t>(V); for (uint64_t i = 0; i < V; i++) str("t" + std::to_string(i)); n++;
        for (auto& [k, v] : std::map<std::string, uint32_t>{{"block_count", 2}, {"embedding_length", D}, {"context_length", 512}, {"attention.head_count", 4}, {"attention.head_count_kv", 2}, {"attention.key_length", 16}, {"attention.value_length", 16}, {"rope.dimension_count", 16}, {"feed_forward_length", F}, {"expert_feed_forward_length", F}, {"expert_count", E}, {"expert_used_count", used}}) number(A + k, v);
        number("tokenizer.ggml.eos_token_id", 1); real(A + "attention.layer_norm_rms_epsilon", 1e-5f); real(A + "rope.freq_base", 10000);
        struct T { std::string name; std::vector<uint64_t> ne; }; std::vector<T> ts{{"token_embd.weight", {D, V}}, {"output_norm.weight", {D}}, {"output.weight", {D, V}}};
        for (std::string l : {"blk.0.", "blk.1."}) for (auto& t : std::vector<T>{{"attn_norm", {D}}, {"ffn_norm", {D}}, {"attn_q", {D, 64}}, {"attn_k", {D, 32}}, {"attn_v", {D, 32}}, {"attn_output", {64, D}}, {"attn_q_norm", {16}}, {"attn_k_norm", {16}}, {"ffn_gate_inp", {D, E}}, {"ffn_gate_exps", {D, F, E}}, {"ffn_up_exps", {D, F, E}}, {"ffn_down_exps", {F, D, E}}}) ts.push_back({l + t.name + ".weight", t.ne});
        std::string data; std::normal_distribution<float> gauss; auto raw = [&](const void* p, size_t k) { data.append(static_cast<const char*>(p), k); };
        for (auto& t : ts) {
            const bool vec = t.ne.size() == 1, plain = vec || t.name.find("gate_inp") != std::string::npos; str(t.name); pod<uint32_t>((uint32_t)t.ne.size()); uint64_t all = 1; for (auto x : t.ne) { pod(x); all *= x; } pod<uint32_t>(plain ? G_F32 : G_Q8_0); pod<uint64_t>(data.size());
            if (plain) for (uint64_t i = 0; i < all; i++) { const float x = vec ? 1 + .1f * gauss(r) : .3f * gauss(r); raw(&x, 4); }
            else for (uint64_t i = 0; i < all; i += 32) { const uint16_t d = 0x1400; raw(&d, 2); for (int k = 0; k < 32; k++) { const int8_t v = int8_t(std::clamp(gauss(r) * 40, -127.f, 127.f)); raw(&v, 1); } }  // 2^-10
            data.resize(align_up(data.size(), 32));
        }
        std::string head = "GGUF"; std::swap(head, b); pod<uint32_t>(3); pod<uint64_t>(ts.size()); pod<uint64_t>(n); b += head; b.resize(align_up(b.size(), 32)); return b + data;
    }
};
static Mat logits(const std::string& p) {
    Options o; o.path = p; o.ram = uint64_t(1) << 30; o.threads = 2; o.context = 256; const auto m = open_model(o); auto s = m->new_state("", {}); int ids[40]; for (int i = 0; i < 40; i++) ids[i] = 2 + i * 7 % 60;
    Mat x(size_t(40) * m->vocab_out()); m->forward(*s, ids, 40, x.data(), 40); return x;
}


// A layer whose experts differ in kind. More of them than the smallest cache holds, so that they take turns.
constexpr int kMany = 200;
struct Way { int batch, threads; bool least, spare = false, lend = false; };
static Mat logits(const std::string& p, Way w, int n) {
    Options o; o.path = p; o.ram = uint64_t(1) << 30; o.threads = w.threads; o.context = 512; o.spare = w.spare; auto m = open_model(o); if (w.least) { o.ram = m->need().least; m.reset(); m = open_model(o); }
    auto s = m->new_state("", {}); Mat x(size_t(n) * m->vocab_out()); std::vector<int> ids; for (int i = 0; i < n; i++) ids.push_back(2 + (i * 7 + i / 60) % 60);
    for (int i = 0; i < n; i += w.batch) { if (w.lend) m->ws->make_room(uint64_t(i / w.batch % 3) * 300000); const int k = std::min(w.batch, n - i), last = std::min(k, 40); m->forward(*s, &ids[i], k, &x[size_t(i + k - last) * m->vocab_out()], last); m->accept(*s, k); }
    x.erase(x.begin(), x.end() - ptrdiff_t(20) * m->vocab_out()); return x;  // of the last 20
}
// Everything the engine does with the cache, in any order: whatever is acquired must be the expert's own weights.
static void use_cache(const std::string& p, float compact, bool least, const std::vector<std::array<Mat, 3>>& want, uint64_t spare) {
    const uint64_t lend = 8 << 20; uint64_t ram = uint64_t(1) << 30; if (least) { WeightStore w(p, compact, 2); w.load(ram, 2, lend); ram = w.need().least; }
    WeightStore w(p, compact, 2, spare); w.load(ram, 2, lend); std::mt19937 r(7); const std::string how = std::string(spare > 2 << 20 ? "kept by the system, " : spare ? "some of it kept by the system, " : "") + "cache " + std::to_string(compact) + (least ? ", least: " : ", large: "); Buffer guests(40 * 30000); std::vector<int> in; size_t taken = 0, turned = 0;
    if (least) refuses(how + "with less", "too small", [&] { WeightStore x(p, compact, 2); x.load(ram - kPage, 2, lend); });
    auto right = [&](int l, int x) { const Expert& e = w.wait(l, x); const QMat* q[3] = {&e.gate, &e.up, &e.down}; for (int k = 0; k < 3; k++) { const QMat& m = *q[k]; const Mat& a = want[size_t(l) * kMany + x][k]; const int inputs = m.nc - m.pad; Mat g(size_t(kRows) * m.nc); bool same = m.nr >= int(a.size()) / inputs; for (int i = 0; same && i < int(a.size()) / inputs; i++) { if (i % kRows == 0) decode_group(m, i / kRows, g.data()); same = !std::memcmp(&g[size_t(i % kRows) * m.nc], &a[size_t(i) * inputs], size_t(inputs) * 4); } if (!same) return false; } return true; };
    bool good = true, lent = true;
    for (int round = 0; round < 60; round++) for (int l = 0; l < 2; l++) {
        const bool lending = round % 3 == 1; if (lending) for (size_t some : {size_t(3) << 20, size_t(round % 2 ? 2500 : 200) << 10}) { const size_t asked = some; uint8_t* m = w.borrow(some); lent = lent && m && some >= asked; if (m) std::memset(m, 0xEE, some); }
        if (round % 10 == 2 && in.empty()) { in = w.move_in(guests.p, guests.n); taken = 0; }
        std::vector<int> ids(kMany); for (int i = 0; i < kMany; i++) ids[i] = i; std::shuffle(ids.begin(), ids.end(), r);
        if (round % 5 == 3) { const auto& of = w.dir.mixed.at(l).of; std::stable_partition(ids.begin(), ids.end(), [&](int x) { return of[x] == round % 2; }); }  // all of one size
        ids.resize(round % 4 ? 1 + r() % kMany : kMany); const auto order = ids; const auto cut = w.turns(l, order); const size_t n = cut.size() - 1; turned += n > 1; good = good && cut[0] == 0 && cut[n] == order.size();
        if (round % 2 && !lending) w.prefetch(1 - l, order.data(), int(order.size()));
        for (size_t t = 0; t < n; t++) {  // as moe() does it: a turn and the one after it at the same time
            if (t > 1) w.release(l, order.data() + cut[t - 2], int(cut[t - 1] - cut[t - 2]));
            good = good && cut[t] < cut[t + 1]; w.acquire(l, ids.data() + cut[t], int(cut[t + 1] - cut[t])); w.send(); for (size_t i = cut[t]; i < cut[t + 1]; i += 1 + r() % 9) good = good && right(l, ids[i]);
        }
        const size_t from = cut[n > 1 ? n - 2 : 0]; for (size_t i = from; i < order.size(); i += 1 + r() % 9) good = good && right(l, order[i]); w.release(l, order.data() + from, int(order.size() - from));
        if (lending) w.give_back();
        for (int k = 0; k < 4 && taken < in.size(); k++) w.move_out(in[taken++], false);
        if (taken == in.size()) in.clear();
        w.tick(); if (round == 30) w.new_subject();
    }
    check(how + "the experts are their own", good); check(how + "work space", lent); check(how + "turns", !least || turned > 5); for (; taken < in.size(); taken++) w.move_out(in[taken], true); check(how + "no guests are left", w.guests() == 0);
}
static void mixed(const std::function<std::string(const char*)>& in) {
    const std::string old = in("many.mkp"), to = in("mixed.mkp"); { Gguf1 g; g.F = 64; g.E = kMany; g.used = 5; put(in("many.gguf"), g.make()); } write_pack({in("many.gguf")}, old, 2, [](double) {}); const Pack p(old); check("a model without mixed layers is as before", bytes_of(old).substr(0, 8) == "MKPACK01" && p.d.mixed.empty());
    // As the makers leave it: layer 0 whole and the small ones apart, of layer 1 only `down`.
    std::vector<Named> large[2], small[2]; for (int l = 0; l < 2; l++) for (int k = l ? 2 : 0; k < 3; k++) for (int x = 0; x < kMany; x++) {
        const std::string n = "blk." + std::to_string(l) + "." + kExpertParts[k]; const Made was = p.get(n, x); const Mat w = decoded(was); large[l].push_back({n, x, make(k < 2 ? Fmt::R3 : Fmt::R4, w, was.rows, k < 2 ? kR3 : kR4)}); if (k == 2) small[l].push_back({n, x, make(Fmt::R3, w, was.rows, kR3)});
    }
    auto all = [](const std::vector<Named>& v) { std::vector<const Named*> o; for (auto& x : v) o.push_back(&x); return o; }; auto is_small = [](int l, int x) { return l ? x % 10 == 9 : (x * 7) % 10 < 6; };
    std::vector<std::string> files; std::string notes[2]; for (int l = 0; l < 2; l++) {
        const std::string base = in(l ? "layer-1" : "layer-0"); save(base + ".groups", all(large[l])); save(base + ".down3.groups", all(small[l])); files.push_back(base + ".down3.groups"); files.push_back(base + ".groups");
        for (int x = kMany - 1; x >= 0; x--) { char s[99]; std::snprintf(s, sizeof s, "%d 0.02 %g %g 0.05\n", x, x % 50 ? .01 : .04, is_small(l, x) ? .03 : .031); notes[l] += s; if (x == 5) notes[l] = "5 9 9 9 1\n" + notes[l]; } put(base + ".down3.notes", notes[l]);
    }
    const auto done = repack(old, files, to); const std::string whole = bytes_of(to); const Pack q(to); check("a mixed model", whole.substr(0, 8) == "MKPACK02" && verify_pack(to) && q.d.mixed.size() == 2 && done.tables == 2);
    check("what was chosen", done.chosen.size() == 3 && done.chosen[0].find("layer 0: 120 experts with down in R3, 80 in R4;") == 0 && done.chosen[1].find("layer 1: 20 experts with down in R3, 180 in R4;") == 0 && done.chosen[2].find("these 2 layers: 140 experts") == 0 && done.chosen[0].find("4 worse than today") == std::string::npos); for (auto& x : done.chosen) std::printf("%s\n", x.c_str());
    bool right = true; uint64_t at = q.d.experts[0].off; std::vector<std::array<Mat, 3>> want(2 * kMany); std::vector<Named> floats; for (int l = 0; l < 2; l++, at = l < 2 ? q.d.experts[l].off : at) for (int x = 0; x < kMany; x++) {
        const bool s = is_small(l, x); right = right && q.d.expert_off(l, x) == at && at % kPage == 0 && q.d.expert(l, x).part[2].fmt == (s ? Fmt::R3 : Fmt::R4); at += q.d.expert_size(l, x);
        for (int k = 0; k < 3; k++) { const std::string n = "blk." + std::to_string(l) + "." + kExpertParts[k]; const Made is = q.get(n, x), &own = k == 2 && s ? small[l][x].a : l ? large[l][x].a : large[l][k * kMany + x].a; const Made kept = l && k < 2 ? p.get(n, x) : own; right = right && is.g == kept.g && is.m.fmt == kept.m.fmt; want[size_t(l) * kMany + x][k] = decoded(is); right = right && want[size_t(l) * kMany + x][k] == decoded(kept); floats.push_back({n, x, make(Fmt::FF, decoded(is), is.rows)}); }
    }
    check("every expert as it was handed over, one after the other", right); check("two sizes", q.d.expert_size(0, 0) != q.d.expert_size(0, 1) && q.d.layer_bytes(0) == 120 * q.d.expert_size(0, 0) + 80 * q.d.expert_size(0, 1) && q.d.expert_bytes == std::max(q.d.expert_size(0, 1), q.d.expert_size(1, 0)));
    std::reverse(files.begin(), files.end()); const std::string again = in("again.mkp"); repack(old, files, again); check("mixed, in another order: the same file", bytes_of(again) == whole);  // q has the first one open, and Windows does not replace such a file

    const std::string plain = in("floats.mkp"); save(in("a"), all(floats)); repack(to, {in("a")}, plain); check("no longer mixed", Pack(plain).d.mixed.empty() && bytes_of(plain).substr(0, 8) == "MKPACK01"); for (const auto& path : {to, old}) for (int n : {40, 300}) {  // 300 by 40 ends with 20
        const Mat first = logits(path, {n, 2, false}, n); if (path == to) { const double e = error(logits(plain, {n, 2, false}, n), first); check("the engine computes with a mixed layer as with floats: " + std::to_string(e), e < 1e-3 && e >= 0 && rms(first.data(), int(first.size())) > 0); }
        for (int batch : {1, 7, 40, 300}) for (int threads : {1, 2, 3}) for (bool least : {true, false}) if (batch <= n && (n == 40 || batch > 7)) for (bool lend : {false, true}) check(std::string(path == to ? "mixed" : "not mixed") + ", logits of " + std::to_string(n) + " tokens by " + std::to_string(batch) + ", " + std::to_string(threads) + " threads" + (least ? ", least RAM" : "") + (lend ? ", lending" : ""), logits(path, {batch, threads, least, threads == 2, lend}, n) == first);
    }
    for (float compact : {0.f, .25f, 1.f}) for (bool least : {true, false}) for (uint64_t spare : {uint64_t(0), uint64_t(2) << 20, ~uint64_t(0)}) use_cache(to, compact, least, want, spare);

    // On top of a mixed file: its other parts stay, and once all are of a kind again it is as if it had never been mixed.
    { std::vector<Named> v; for (int x = 0; x < kMany; x++) v.push_back({"blk.0.ffn_up_exps", x, make(Fmt::N4, want[x][1], 64)}); save(in("a"), all(v)); repack(to, {in("a")}, plain); const Pack x(plain); bool same = x.d.mixed.size() == 2; for (int i = 0; i < kMany; i++) same = same && x.get("blk.0.ffn_up_exps", i).g == v[i].a.g && x.get("blk.0.ffn_down_exps", i).g == q.get("blk.0.ffn_down_exps", i).g && x.get("blk.0.ffn_gate_exps", i).g == q.get("blk.0.ffn_gate_exps", i).g && x.get("blk.1.ffn_down_exps", i).g == q.get("blk.1.ffn_down_exps", i).g; check("another part of a mixed layer", same && logits(plain) != logits(to)); }
    { repack(old, files, plain, {}, 0); check("a limit that none keeps", Pack(plain).d.mixed.empty()); const std::string none = bytes_of(plain); repack(old, {in("layer-0.groups"), in("layer-1.groups")}, plain); check("is the model without a choice", bytes_of(plain) == none); repack(to, {in("layer-0.groups"), in("layer-1.groups")}, plain); check("also on top of the mixed one", bytes_of(plain) == none);
      const auto x = repack(old, files, plain, {}, 100); check("a limit that all keep", Pack(plain).d.mixed.empty() && x.chosen[0].find("200 experts with down in R3, 0 in R4;") != std::string::npos && x.chosen[0].find("80 worse than today") != std::string::npos); }

    // A layer's two files as one. Here no expert's large one is worse than today, so that all have one of ours, as repack() chooses.
    { const std::string worse = " 0.02 0.04 "; std::string near = notes[1]; for (size_t i; (i = near.find(worse)) != std::string::npos;) near.replace(i, worse.size(), " 0.02 0.01 "); put(in("layer-1.down3.notes"), near);
      const std::string base[2] = {in("layer-0"), in("layer-1")}, one[2] = {in("one-0.groups"), in("one-1.groups")}; for (int l = 0; l < 2; l++) merge(old, {base[l] + ".down3.groups", base[l] + ".groups"}, one[l]); repack(old, {one[1], one[0]}, plain); check("merged files make the same model", bytes_of(plain) == whole);
      check("nothing is in them twice", fs::file_size(fs_path(one[1])) < fs::file_size(fs_path(base[1] + ".groups")) && !fs::exists(fs_path(one[0] + ".part"))); const std::string is = bytes_of(one[0]); refuses("a merged file that is there", "is there already", [&] { merge(old, {base[1] + ".groups"}, one[0]); }); check("it stays", bytes_of(one[0]) == is);
      const std::string none = in("none.groups"); refuses("two layers in one file", "of one layer", [&] { merge(old, {base[0] + ".groups", base[1] + ".groups"}, none); }); refuses("merged without the large ones", "no file has the large ones", [&] { merge(old, {base[0] + ".down3.groups"}, none); });
      { auto v = all(large[1]); v.pop_back(); save(in("a"), v); refuses("merged with one missing", "experts are missing", [&] { merge(old, {in("a")}, none); }); } check("nothing is written", !fs::exists(fs_path(none)) && !fs::exists(fs_path(none + ".part"))); put(in("layer-1.down3.notes"), notes[1]); }

    // What is not nearer than today with either, or is named, stays as today: here in N4, beside ours in R3 and R4.
    { const std::string one = in("third.groups"), keep = in("keep"), base = in("layer-0"), own = in("layer-0.notes"); fs::remove(fs_path(one)); std::string said, alone;
      auto way = [](int x) { return x == 7 || x == 8 || x % 3 == 0 ? 2 : x % 3 == 1; };  // the small one, the large one, today's; two of them by name
      for (int x = 0; x < kMany; x++) { const int w = x == 7 ? 1 : x == 8 ? 0 : way(x); said += std::to_string(x) + (w == 0 ? " .02 .01 .02 .05\n" : w == 1 ? " .02 .02 .04 .05\n" : " .02 .03 .04 .05\n"); alone += std::to_string(x) + (w < 2 ? " 9 3 -1 .04 .05\n" : " 9 3 4 .05 .05\n"); }  // as near as today is not nearer
      put(base + ".down3.notes", said); put(keep, "0 7\n\n1 9\n0 8\n"); const std::string line = merge(old, {base + ".groups", base + ".down3.groups"}, one, 1, keep); std::printf("%s\n", line.c_str());
      int many[3] = {}; for (int x = 0; x < kMany; x++) many[way(x)]++;
      check("the line about it", line.find("layer 0: " + std::to_string(many[0]) + " experts with down in R3, " + std::to_string(many[1]) + " experts with down in R4, " + std::to_string(many[2]) + " as today (0, 3, 6-9, 12, ") == 0 && line.find(", 198; named to stay: 7-8); ") != std::string::npos);
      repack(old, {one}, plain); const Pack m(plain); const auto same = [](const Made& a, const Made& b) { return a.g == b.g && a.m.fmt == b.m.fmt && a.m.lut == b.m.lut && a.m.pad == b.m.pad && a.rows == b.rows && a.m.nc == b.m.nc; }; bool as_today = true, ours = true;
      auto all_right = [&](const Pack& m, const std::function<int(int)>& way) { for (int x = 0; x < kMany; x++) for (int k = 0; k < 3; k++) { const std::string n = std::string("blk.0.") + kExpertParts[k]; const Made is = m.get(n, x); if (way(x) == 2) as_today = as_today && same(is, p.get(n, x)); else { const Made& a = k == 2 && !way(x) ? small[0][x].a : large[0][k * kMany + x].a; ours = ours && is.g == a.g && is.m.fmt == a.m.fmt; } } };
      all_right(m, way); check("today's experts have today's bytes", as_today); check("and the others ours", ours); check("three ways", m.d.mixed.at(0).ways.size() == 3 && verify_pack(plain));
      { const Mat first = logits(plain, {40, 2, false}, 40); check("the engine computes the same in any order", logits(plain, {7, 3, true}, 40) == first && logits(plain, {1, 1, true}, 40) == first && logits(plain, {7, 2, true, true}, 40) == first && first != logits(old, {40, 2, false}, 40)); }

      // A layer without a small `down`.
      put(own, alone); const std::string two = in("alone.groups"), other = in("alone.mkp"); const std::string says = merge(old, {base + ".groups"}, two, 1, keep); std::printf("%s\n", says.c_str()); repack(old, {two}, other); const Pack a(other);
      all_right(a, [&](int x) { return way(x) == 2 ? 2 : 1; }); check("without a small one", as_today && ours && a.d.mixed.at(0).ways.size() == 2 && says.find("layer 0: " + std::to_string(many[0] + many[1]) + " experts with down in R4, " + std::to_string(many[2]) + " as today") == 0);
      std::string none_near; for (int x = 0; x < kMany; x++) none_near += std::to_string(x) + " 1 1 1 2 1\n"; put(own, none_near); fs::remove(fs_path(two)); merge(old, {base + ".groups"}, two); const std::string back = in("back.mkp"); repack(old, {two}, back); check("all as today: the same model", bytes_of(back) == bytes_of(old));

      const std::string none = in("none.groups"); auto no = [&](const std::string& what, const std::string& reason, const std::function<void()>& f) { refuses(what, reason, f); check(what + ": nothing is written", !fs::exists(fs_path(none)) && !fs::exists(fs_path(none + ".part"))); };
      auto keeps = [&](const std::string& s) { put(keep, s); return [&] { merge(old, {base + ".groups"}, none, 1, keep); }; };
      no("an expert to keep that is not there", "no expert 200 in layer 0", keeps("0 200\n")); no("one of no layer", "no expert 1 in layer 2", keeps("2 1\n")); no("a line that says more", "not a layer and an expert: 0 1 2", keeps("0 1 2\n")); no("a line of words", "not a layer and an expert", keeps("all\n")); no("no such file", "cannot open", [&] { merge(old, {base + ".groups"}, none, 1, in("nothing")); });
      put(own, alone.substr(0, alone.rfind("199 "))); no("an expert without its error", "experts are missing: 199", keeps("")); put(own, said); no("other notes", "not an expert with its words", keeps("")); fs::remove(fs_path(own)); no("a layer without notes", "cannot open", keeps(""));
      // Ours in the kind that today's have, with another table.
      std::vector<Named> v; for (int x = 0; x < kMany; x++) { v.push_back({"blk.0.ffn_down_exps", x, large[0][2 * kMany + x].a}); v.back().a.t = kR3; v.back().a.m.fmt = Fmt::R4; } save(in("other.groups"), all(v)); put(in("other.notes"), alone); no("two tables for a kind", "must have the same table", [&] { merge(to, {in("other.groups")}, none); });
      put(base + ".down3.notes", notes[0]); }

    // Files that do not go together.
    const std::string some = in("layer-0.down3.groups"), base = in("layer-0.groups"), said = in("layer-0.down3.notes"); auto no = [&](const std::string& what, const std::string& reason, const std::vector<std::string>& f) { refuses(what, reason, [&] { repack(old, f, to); }); check(what + ": nothing has changed", bytes_of(to) == whole); };
    no("only the small ones", "no file has the large ones of the experts 0-199", {some}); auto say = [&](const std::string& s) { put(said, s); return std::vector<std::string>{base, some}; };
    no("an expert without errors", "experts are missing: 199", say(notes[0].substr(notes[0].find('\n', notes[0].find("199 ")) + 1))); no("half a line", "four errors: 7 0.1 0.1", say(notes[0] + "7 0.1 0.1")); no("too long a line", "four errors", say(notes[0] + "7 1 1 1 1 1\n")); no("not a number", "four errors", say(notes[0] + "7 1 nan 1 1\n")); no("an expert too many", "four errors", say(notes[0] + "200 1 1 1 1\n")); no("the notes as target", "", say(notes[0] + "x"));
    fs::remove(fs_path(said)); no("no notes", "cannot open", {base, some}); refuses("the notes as target", "is one of the files", [&] { repack(old, say(notes[0]), said); }); check("the notes stay", bytes_of(said) == notes[0]);
    { auto v = all(small[0]); v.pop_back(); save(some, v); no("a small one is missing", "experts are missing: 199", {base, some}); v = all(small[0]); v.push_back(&large[0][0]); save(some, v); no("more than `down`", "only the `down`", {base, some}); }

    // Damaged tables of the kinds, with checksums that are right.
    const std::string bad_one = in("bad.mkp"); PackHead h; std::memcpy(&h, whole.data(), sizeof h); auto damaged = [&](const std::string& what, const std::string& reason, const std::string& dir, const char* magic = kMixedMagic, bool sums = true) {
        std::string x = whole.substr(0, h.dir) + dir; PackHead g = h; std::memcpy(g.magic, magic, 8); g.dir_bytes = dir.size(); g.dir_sum = digest(dir.data(), dir.size()); if (!sums) g.pieces = 0; std::memcpy(&x[0], &g, sizeof g); put(bad_one, x); refuses(what, reason, [&] { Pack y(bad_one); }); };
    const std::string dir = pack_dir_bytes(q.d); check("the directory", whole.substr(h.dir) == dir); { std::string x = whole; std::memcpy(&x[0], &h, sizeof h); put(bad_one, x); Pack y(bad_one); }
    auto wrong = [&](const std::string& what, const std::function<void(PackDir&, PackMixed&)>& f) { PackDir d = q.d; f(d, d.mixed.at(0)); damaged(what, "damaged model file", pack_dir_bytes(d)); };
    wrong("a kind that is not there", [](auto&, auto& m) { m.of[9] = 2; }); wrong("kinds in another order", [](auto&, auto& m) { for (auto& x : m.of) x = !x; }); wrong("a kind that nobody has", [](auto&, auto& m) { std::fill(m.of.begin(), m.of.end(), uint8_t(0)); }); wrong("an expert too few", [](auto&, auto& m) { m.of.pop_back(); }); wrong("an expert too many", [](auto&, auto& m) { m.of.push_back(1); }); wrong("two kinds alike", [](auto&, auto& m) { m.ways[1] = m.ways[0]; }); wrong("a single kind", [](auto&, auto& m) { m.ways.pop_back(); });
    wrong("a kind with a place", [](auto&, auto& m) { m.ways[1].off = 4096; }); wrong("other rows", [](auto&, auto& m) { auto& x = m.ways[1].part[2]; x.rows -= 16; x.nr -= 16; x.bytes = qmat_bytes(x.fmt, x.rows, x.nc); }); wrong("other inputs", [](auto&, auto& m) { m.ways[1].part[2].pad++; }); wrong("another size", [](auto&, auto& m) { m.ways[1].part[2].bytes += 64; }); wrong("another place of a part", [](auto&, auto& m) { m.ways[1].part[2].off += 64; }); wrong("a table that is not there", [](auto&, auto& m) { m.ways[1].part[2].lut = 2; });
    wrong("a layer that is not there", [](auto& d, auto& m) { d.mixed[7] = m; }); wrong("larger than the file", [](auto& d, auto&) { d.experts[1].off = d.experts[0].off + d.layer_bytes(0); d.experts[1].off += d.layer_bytes(1); d.ints["layers"] = {2}; }); wrong("without experts", [](auto& d, auto&) { d.experts[0].part[0].nc = 0; });
    damaged("something behind", "damaged model file", dir + std::string(8, '\0')); damaged("cut off", "damaged model file", dir.substr(0, dir.size() - 1)); damaged("no checksums", "damaged model file", dir, kMixedMagic, false); damaged("called an older one", "damaged model file", dir, kPackMagic); damaged("one that is not mixed", "damaged model file", [&] { PackDir d = q.d; d.mixed.clear(); return pack_dir_bytes(d); }()); damaged("a later one", "needs a newer version", dir, "MKPACK03");
}

int main(int argc, char** argv) try {
    if (const auto a = utf8_args(argc, argv); a.size() == 5) return from_model(a[1], a[2], std::atoi(a[3].c_str()), a[4]);
    const auto dir = fs::temp_directory_path() / ("mk-repack-" + std::to_string(std::random_device()())); fs::create_directories(dir); auto in = [&](const char* n) { return utf8(dir / fs_path(n)); };
    const std::string old = in("モデル.mkp"), to = in("new.mkp"), a = in("a"), b = in("b"), c = in("c"); put(in("m.gguf"), Gguf1().make()); write_pack({in("m.gguf")}, old, 2, [](double) {}); const std::string whole = bytes_of(old); const Mat before = logits(old); const Pack p(old);
    check("the logits are numbers", std::all_of(before.begin(), before.end(), [](float x) { return std::isfinite(x); }) && rms(before.data(), (int)before.size()) > 0); const auto mark = [](const std::string& f) { File x; x.open(f); return pack_mark(x); };
    std::mt19937 r(1); auto files = [&](const std::vector<Named>& v) { std::vector<const Named*> o; for (auto& x : v) o.push_back(&x); std::shuffle(o.begin(), o.end(), r); const auto i = o.begin() + ptrdiff_t(o.size() / 3), j = i + ptrdiff_t(o.size() / 3); save(a, {o.begin(), i}); save(b, {i, j}); save(c, {j, o.end()}); std::vector<std::string> f{c}; if (i != o.begin()) f = {a, b, c}; std::shuffle(f.begin(), f.end(), r); return f; };
    auto own = [&](const Pack& p) { std::vector<Named> v; for (auto& [n, m] : p.d.mats) v.push_back({n, -1, p.get(n)}); for (int l = 0; l < 2; l++) for (auto* k : kExpertParts) for (int x = 0; x < 8; x++) { const std::string n = "blk." + std::to_string(l) + "." + k; v.push_back({n, x, p.get(n, x)}); } return v; };

    repack(old, files(own(p)), to); check("a model from its own matrices is the same file", bytes_of(to) == whole); check("and computes the same", logits(to) == before);
    { std::string x = whole; std::fill(x.begin() + 24, x.begin() + 40, '\0'); put(in("early.mkp"), x); repack(in("early.mkp"), files({{"output.weight", -1, p.get("output.weight")}}), to); check("a model without checksums gets them", verify_pack(to) && mark(to) != mark(in("early.mkp")) && logits(to) == before); }

    // Our own kinds, made from today's weights. Layer 1 keeps two parts of its experts.
    RingTable other = kR3; other.step[0] = 0; std::vector<Named> v, plain; auto add = [&](const std::string& n, int x, Fmt f, const RingTable& t) { const Made was = p.get(n, x), is = make(f, decoded(was), was.rows, t); check(n + " keeps its contents", error(decoded(was), decoded(is)) < .2); v.push_back({n, x, is}); plain.push_back({n, x, make(Fmt::FF, decoded(is), is.rows)}); };
    add("blk.0.attn_q.weight", -1, Fmt::N4, {}); add("blk.1.attn_output.weight", -1, Fmt::R4, kR4); add("output.weight", -1, Fmt::R3, kR3);
    for (int x = 0; x < 8; x++) { add("blk.0.ffn_gate_exps", x, Fmt::R3, kR3); add("blk.0.ffn_up_exps", x, Fmt::R3, other); add("blk.0.ffn_down_exps", x, Fmt::R4, kR4); add("blk.1.ffn_down_exps", x, Fmt::N4, {}); }
    const auto done = repack(old, files(v), to); const std::string first = bytes_of(to); const Mat ours = logits(to); put(in("two.mkp"), first); const Pack q(in("two.mkp")); check("three tables", done.tables == 3 && q.d.rings.size() == 3 && done.replaced.size() == 7); check("another mark", done.mark == mark(to) && done.mark != mark(old));
    check("the sizes of experts", q.d.expert_size(0) != p.d.expert_size(0) && q.d.expert_bytes == std::max(q.d.expert_size(0), q.d.expert_size(1)) && q.d.experts[0].part[1].off == align_up(q.d.experts[0].part[0].bytes, 64)); check("what was not named stays", q.get("blk.1.ffn_up_exps", 5).g == p.get("blk.1.ffn_up_exps", 5).g && q.get("blk.0.attn_k.weight").g == p.get("blk.0.attn_k.weight").g);
    v.push_back(v[3]); repack(old, files(v), to); check("another order, one of them twice: the same file", bytes_of(to) == first); v.pop_back();
    repack(old, files(plain), to); const double e = error(logits(to), ours), far = error(before, ours); check("the engine computes with them as with floats: " + std::to_string(e), e < 1e-3); std::printf("logits: %.2g from the same weights as floats, %.2g from before\n", e, far); 
    { Options o; o.path = old; o.ram = uint64_t(1) << 30; o.threads = 1; o.context = 256; const auto m = open_model(o); auto s = m->new_state(in("kv"), {}); int id = 5; Mat x(m->vocab_out()); m->forward(*s, &id, 1, x.data(), 1); m->accept(*s, 1); m->save(*s, in("state"), {}); s.reset(); o.path = in("two.mkp"); const auto n = open_model(o); auto t = n->new_state(in("kv"), {}); refuses("a conversation of the old model", "different model", [&] { n->load(*t, in("state"), {}); }); }
    check("and not as before: " + std::to_string(far), far > e && far < 1);

    // A file grows layer by layer: the same as all at once, except for the numbers of the tables.
    { v.clear(); for (int x = 0; x < 8; x++) for (auto* k : kExpertParts) add(std::string("blk.1.") + k, x, Fmt::R4, kR4); const auto last = v; std::vector<Named> all = last; for (int x = 0; x < 8; x++) for (auto* k : kExpertParts) { const std::string n = std::string("blk.0.") + k; add(n, x, Fmt::R4, other); all.push_back(v.back()); }
      repack(old, files(last), in("grown.mkp")); const Pack one(in("grown.mkp")); check("only one layer is another", one.d.expert_size(0) == p.d.expert_size(0) && one.get("blk.0.ffn_up_exps", 7).g == p.get("blk.0.ffn_up_exps", 7).g && one.d.experts[1].part[0].fmt == Fmt::R4); v.erase(v.begin(), v.begin() + ptrdiff_t(last.size()));
      repack(in("grown.mkp"), files(v), to); const Mat grown = logits(to); check("two tables", Pack(to).d.rings.size() == 2); repack(old, files(all), to); check("layer after layer", logits(to) == grown && grown != before); }

    // On top of that file: its tables stay.
    repack(in("two.mkp"), files(own(q)), to); check("tables that are there are used", bytes_of(to) == first); other.step[0] = 1e-3f; v.clear(); add("blk.0.attn_k.weight", -1, Fmt::R3, other);
    repack(in("two.mkp"), files(v), to); { const Pack x(to); bool same = x.d.rings.size() == 4 && x.d.mats.at("blk.0.attn_k.weight").lut == 3; for (int i = 0; i < 3 && same; i++) same = !std::memcmp(&x.d.rings[i], &q.d.rings[i], sizeof(RingTable)); check("a fourth table", same); }

    // A matrix of the same size with other contents: early conversations look at the size of the file only.
    { Made m = p.get("output.weight"); m.g[7] ^= 1; const auto x = repack(old, files({{"output.weight", -1, m}}), to); check("the same size", x.is != whole.size() && x.mark != mark(old) && logits(to) != before); }

    // What does not fit.
    const std::string last = bytes_of(to); auto no = [&](const std::string& what, const std::string& reason, const std::vector<std::string>& f) { refuses(what, reason, [&] { repack(old, f, to); }); check(what + ": nothing has changed", bytes_of(to) == last && bytes_of(old) == whole && !fs::exists(fs_path(to + ".part"))); };
    const Named one{"output.weight", -1, p.get("output.weight")}; save(a, {&one}); const std::string good = bytes_of(a); auto with = [&](size_t at, auto x) { std::string s = good; std::memcpy(&s[at], &x, sizeof x); put(b, s); return std::vector<std::string>{b}; };
    no("nothing", "no file", {}); put(b, ""); no("an empty file", "is empty", {b}); put(b, "Hello, world"); no("something else", "not a file of matrices", {b}); put(b, good.substr(0, 200)); no("half a head", "cut off", {b}); put(b, good.substr(0, good.size() - 1)); no("a cut file", "cut off", {b}); put(b, good + good.substr(0, 5)); no("a cut second record", "cut off", {b}); put(b, good + "more"); no("something behind", "no matrix begins", {b});
    no("a changed byte", "checksum", with(good.size() - 9, 'x')); no("another sum", "checksum", with(40, uint64_t(1))); no("rows", "its shape", with(12, 63)); no("inputs", "its shape", with(16, 512)); no("padding", "its shape", with(20, 1)); no("bytes", "bytes, not", with(32, uint64_t(1))); no("a kind", "not stored as", with(8, 99)); no("T6", "not stored as", with(8, int(Fmt::T6))); no("a lut", "does not go with", with(28, 1)); no("a table", "no table", with(48, 1.f));
    no("a name", "no such matrix", with(240, 'x')); no("after the name", "followed by zeros", with(319, 'x')); no("an expert of a fixed matrix", "not a matrix of experts", with(24, 0));
    { Named x = one; x.a.g[0] ^= 1; save(b, {&x}); no("two contents", "another one is in", {a, b}); } { Named x{"output.weight", -1, make(Fmt::R3, decoded(one.a), one.a.rows, kR3)}; for (float s : {-1.f, NAN, INFINITY}) { x.a.t.step[3] = s; save(b, {&x}); no("a step", "its table has the step", {b}); } x.a.t = kR3; x.a.t.value[3] = 2; save(b, {&x}); no("a value", "its table has the value", {b}); }
    std::vector<Named> g; for (int x = 0; x < 8; x++) { const Mat w = decoded(p.get("blk.0.ffn_up_exps", x)); g.push_back({"blk.0.ffn_up_exps", x, make(Fmt::R3, w, 96, kR3)}); }
    { auto x = g; x.erase(x.begin() + 5); x.erase(x.begin(), x.begin() + 3); no("missing experts", "4 of 8 experts are missing: 0-2, 5", files(x)); } { auto x = g; x[2].a.t = kR4; no("two tables", "not all of one kind", files(x)); } { auto x = g; x[2].a = make(Fmt::N4, decoded(g[2].a), 96); const auto f = files(x); repack(old, f, in("kinds.mkp")); const Pack k(in("kinds.mkp")); check("two kinds", k.d.mixed.at(0).of == std::vector<uint8_t>{0, 0, 1, 0, 0, 0, 0, 0} && k.get("blk.0.ffn_up_exps", 2).g == x[2].a.g && k.get("blk.0.ffn_up_exps", 3).g == x[3].a.g); x[4].a = x[2].a; x[4].a.m.lut = 1; no("two kinds, one of them with two tables", "N4 with lut 1: 4; N4 with lut 2: 2; R3 with table 0: 0-1, 3, 5-7", files(x)); } { auto x = g; x[2].expert = 8; no("an expert too many", "0 to 7", files(x)); x[2].expert = -1; no("without a number", "0 to 7", files(x)); }
    put(a, good); { std::string x = whole; x[p.d.mats.at("blk.0.attn_k.weight").off + 5] ^= 1; put(in("early.mkp"), x); refuses("a damaged model", "damaged model file", [&] { repack(in("early.mkp"), {a}, to); }); check("nothing is left", bytes_of(to) == last && !fs::exists(fs_path(to + ".part"))); }
    refuses("the model itself", "is one of the files", [&] { repack(old, {a}, old); }); refuses("a file of matrices as target", "is one of the files", [&] { repack(old, {a}, a); }); put(b, "text"); refuses("another file", "is not a model file", [&] { repack(old, {a}, b); }); check("all are as they were", bytes_of(old) == whole && bytes_of(a) == good && bytes_of(b) == "text");
    mixed(in); std::error_code ec; fs::remove_all(dir, ec); std::printf(bad ? "%d failed\n" : "all passed\n", bad); return bad != 0;
} catch (const std::exception& e) { std::printf("%s\nFAILED\n", e.what()); return 1; }
