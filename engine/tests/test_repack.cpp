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

#include "../make/groups.h"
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
        else for (int l = std::atoi(name.c_str() + 4), p = 0; p < 3; p++) if (name.find(kExpertParts[p]) != std::string::npos) { m = &d.experts.at(l).part[p]; off = d.experts[l].off + d.expert_size(l) * expert + m->off; }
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

struct Gguf1 {  // a model with two layers of eight experts, contents random
    std::string b; std::mt19937 r{3}; uint64_t n = 0; template <class T> void pod(T v) { b.append(reinterpret_cast<const char*>(&v), sizeof v); }
    void str(const std::string& s) { pod<uint64_t>(s.size()); b += s; }
    void number(const std::string& k, uint32_t v) { str(k); pod<uint32_t>(4); pod(v); n++; }
    void real(const std::string& k, float v) { str(k); pod<uint32_t>(6); pod(v); n++; }
    std::string make() {
        const std::string A = "qwen3moe."; const uint64_t D = 64, V = 64, F = 96, E = 8;
        str("general.architecture"); pod<uint32_t>(8); str("qwen3moe"); n++; str("tokenizer.ggml.tokens"); pod<uint32_t>(9); pod<uint32_t>(8); pod<uint64_t>(V); for (uint64_t i = 0; i < V; i++) str("t" + std::to_string(i)); n++;
        for (auto& [k, v] : std::map<std::string, uint32_t>{{"block_count", 2}, {"embedding_length", D}, {"context_length", 512}, {"attention.head_count", 4}, {"attention.head_count_kv", 2}, {"attention.key_length", 16}, {"attention.value_length", 16}, {"rope.dimension_count", 16}, {"feed_forward_length", F}, {"expert_feed_forward_length", F}, {"expert_count", E}, {"expert_used_count", 3}}) number(A + k, v);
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
    { auto x = g; x.erase(x.begin() + 5); x.erase(x.begin(), x.begin() + 3); no("missing experts", "4 of 8 experts are missing: 0-2, 5", files(x)); } { auto x = g; x[2].a.t = kR4; no("two tables", "not all of one kind", files(x)); } { auto x = g; x[2].a = make(Fmt::N4, decoded(g[2].a), 96); no("two kinds", "N4 with lut 2: 2; R3 with table 0: 0-1, 3-7", files(x)); } { auto x = g; x[2].expert = 8; no("an expert too many", "0 to 7", files(x)); x[2].expert = -1; no("without a number", "0 to 7", files(x)); }
    put(a, good); { std::string x = whole; x[p.d.mats.at("blk.0.attn_k.weight").off + 5] ^= 1; put(in("early.mkp"), x); refuses("a damaged model", "damaged model file", [&] { repack(in("early.mkp"), {a}, to); }); check("nothing is left", bytes_of(to) == last && !fs::exists(fs_path(to + ".part"))); }
    refuses("the model itself", "is one of the files", [&] { repack(old, {a}, old); }); refuses("a file of matrices as target", "is one of the files", [&] { repack(old, {a}, a); }); put(b, "text"); refuses("another file", "is not a model file", [&] { repack(old, {a}, b); }); check("all are as they were", bytes_of(old) == whole && bytes_of(a) == good && bytes_of(b) == "text");
    std::error_code ec; fs::remove_all(dir, ec); std::printf(bad ? "%d failed\n" : "all passed\n", bad); return bad != 0;
} catch (const std::exception& e) { std::printf("%s\nFAILED\n", e.what()); return 1; }
