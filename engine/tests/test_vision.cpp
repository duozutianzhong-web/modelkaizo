// The picture encoder against a plain one in double precision, with a small random model written here. With FILE RGB WIDTH HEIGHT
// OUT [THREADS] [CARD]: encodes a real picture and reports how long it takes. CARD: a number in the list of graphics cards.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <random>
#include <sstream>

#include "gguf.h"
#include "gpu.h"
#include "vision.h"
#include "vision_math.h"

using namespace mk;
constexpr int D = 64, H = 4, F = 96, L = 2, P = 16, O = 32, SIDE = 6;
// Written as the upper halves of floats if nothing is lost by it.
static bool half(const std::pair<std::vector<uint64_t>, std::vector<float>>& t) { return std::all_of(t.second.begin(), t.second.end(), [](float x) { uint32_t u; std::memcpy(&u, &x, 4); return !(u & 0xffff); }); }
using Tensors = std::map<std::string, std::pair<std::vector<uint64_t>, std::vector<float>>>;

static void write(const std::string& path, const Tensors& t) {
    std::ofstream f(path, std::ios::binary); auto raw = [&](const auto& v) { f.write((const char*)&v, sizeof v); };
    auto str = [&](const std::string& s) { raw((uint64_t)s.size()); f << s; }; auto key = [&](const char* k, uint32_t type) { str(k); raw(type); };
    f << "GGUF"; raw(uint32_t(3)); raw((uint64_t)t.size()); raw(uint64_t(12));
    key("clip.projector_type", 8); str("qwen3vl_merger");
    for (auto [k, v] : std::initializer_list<std::pair<const char*, uint32_t>>{{"embedding_length", D}, {"attention.head_count", H}, {"feed_forward_length", F}, {"block_count", L}, {"patch_size", P}, {"projection_dim", O}, {"spatial_merge_size", 2}, {"image_size", 96}}) { key(("clip.vision." + std::string(k)).c_str(), 4); raw(v); }
    key("clip.vision.attention.layer_norm_epsilon", 6); raw(1e-6f);
    for (const char* k : {"clip.vision.image_mean", "clip.vision.image_std"}) { key(k, 9); raw(uint32_t(6)); raw(uint64_t(3)); for (int i = 0; i < 3; i++) raw(0.5f); }
    uint64_t at = 0; for (auto& [n, x] : t) { str(n); raw((uint32_t)x.first.size()); for (uint64_t e : x.first) raw(e); raw(uint32_t(half(x) ? 30 : 0)); raw(at); at += (x.second.size() * (half(x) ? 2 : 4) + 31) / 32 * 32; }
    while (f.tellp() % 32) f.put(0);
    for (auto& [n, x] : t) { if (half(x)) for (float v : x.second) f.write((const char*)&v + 2, 2); else f.write((const char*)x.second.data(), x.second.size() * 4); while (f.tellp() % 32) f.put(0); }
}

// Slow and obvious: rows of patches, one after the other, in double precision.
static std::vector<double> plain(const Tensors& T, const uint8_t* rgb, int cols, int rows) {
    using M = std::vector<std::vector<double>>; const int n = cols * rows, hd = D / H; auto V = [&](const std::string& k) -> const std::vector<float>& { return T.at(k).second; };
    auto apply = [&](const M& x, const std::string& k) { const auto &w = V(k + ".weight"), &b = V(k + ".bias"); const size_t in = x[0].size(), out = b.size(); M y(x.size(), std::vector<double>(out)); for (size_t t = 0; t < x.size(); t++) for (size_t j = 0; j < out; j++) { double s = b[j]; for (size_t i = 0; i < in; i++) s += x[t][i] * w[j * in + i]; y[t][j] = s; } return y; };
    auto norm = [&](M x, const std::string& k) { const auto &w = V(k + ".weight"), &b = V(k + ".bias"); for (auto& r : x) { double m = 0, v = 0; for (double a : r) m += a / D; for (double a : r) v += (a - m) * (a - m) / D; for (int i = 0; i < D; i++) r[i] = (r[i] - m) / std::sqrt(v + 1e-6) * w[i] + b[i]; } return x; };
    auto gelu = [](M x) { for (auto& r : x) for (double& a : r) a = 0.5 * a * (1 + std::tanh(std::sqrt(2 / 3.14159265358979323846) * (a + 0.044715 * a * a * a))); return x; };
    M x(n, std::vector<double>(D)); const auto &a = V("v.patch_embd.weight"), &b = V("v.patch_embd.weight.1"), &e = V("v.position_embd.weight");
    for (int t = 0; t < n; t++) for (int j = 0; j < D; j++) {
        const int px = t % cols, py = t / cols; double s = V("v.patch_embd.bias")[j]; for (int c = 0; c < 3; c++) for (int v = 0; v < P; v++) for (int u = 0; u < P; u++) { const size_t i = (size_t(c) * P + v) * P + u; s += (rgb[((py * P + v) * cols * P + px * P + u) * 3 + c] / 127.5 - 1) * (double(a[j * 768 + i]) + b[j * 768 + i]); }
        const double fx = px * (SIDE - 1.0) / (cols - 1), fy = py * (SIDE - 1.0) / (rows - 1); for (int yy = 0; yy < SIDE; yy++) for (int xx = 0; xx < SIDE; xx++) s += std::max(0.0, 1 - std::abs(fx - xx)) * std::max(0.0, 1 - std::abs(fy - yy)) * e[(yy * SIDE + xx) * D + j];
        x[t][j] = s;
    }
    for (int l = 0; l < L; l++) {
        const std::string k = "v.blk." + std::to_string(l) + "."; M q = apply(norm(x, k + "ln1"), k + "attn_qkv"), o(n, std::vector<double>(D));
        for (int t = 0; t < n; t++) for (int part = 0; part < 2; part++) for (int h = 0; h < H; h++) for (int i = 0; i < hd / 2; i++) {
            const int quarter = hd / 4, place = i < quarter ? t / cols : t % cols; const double w = place * std::pow(10000.0, -double(i % quarter) / quarter); double *p = &q[t][part * D + h * hd + i], r = p[0], m = p[hd / 2]; p[0] = r * std::cos(w) - m * std::sin(w); p[hd / 2] = r * std::sin(w) + m * std::cos(w);
        }
        for (int h = 0; h < H; h++) for (int t = 0; t < n; t++) {
            std::vector<double> s(n); double top = -1e300, all = 0; for (int u = 0; u < n; u++) { for (int i = 0; i < hd; i++) s[u] += q[t][h * hd + i] * q[u][D + h * hd + i] / std::sqrt((double)hd); top = std::max(top, s[u]); }
            for (double& v : s) all += v = std::exp(v - top);
            for (int u = 0; u < n; u++) for (int i = 0; i < hd; i++) o[t][h * hd + i] += s[u] / all * q[u][2 * D + h * hd + i];
        }
        for (int part = 0; part < 2; part++) { const M y = part ? apply(gelu(apply(norm(x, k + "ln2"), k + "ffn_up")), k + "ffn_down") : apply(o, k + "attn_out"); for (int t = 0; t < n; t++) for (int i = 0; i < D; i++) x[t][i] += y[t][i]; }
    }
    x = norm(x, "v.post_ln"); M four; for (int y = 0; y < rows; y += 2) for (int c = 0; c < cols; c += 2) { four.emplace_back(); for (int k = 0; k < 4; k++) { auto& p = x[(y + k / 2) * cols + c + k % 2]; four.back().insert(four.back().end(), p.begin(), p.end()); } }
    std::vector<double> r; for (auto& v : apply(gelu(apply(four, "mm.0")), "mm.2")) r.insert(r.end(), v.begin(), v.end()); return r;
}

static int measure(char** v, int threads, int which) {
    ThreadPool pool(threads); std::string why; auto card = which < 0 ? nullptr : Gpu::open(which, 0, why); if (which >= 0 && !card) { std::printf("%s\n", why.c_str()); return 1; }
    auto e = open_vision(v[1], pool); e->use(card.get()); const int w = std::atoi(v[3]), h = std::atoi(v[4]); std::ifstream f(v[2], std::ios::binary); std::stringstream s; s << f.rdbuf(); const std::string b = s.str(); if (b.size() != size_t(w) * h * 3) { std::printf("the file does not have that size\n"); return 1; }
    const auto t0 = std::chrono::steady_clock::now(); const Sight r = e->encode((const uint8_t*)b.data(), w, h); std::printf("%d x %d vectors, %.2f s, %s\n", r.cols, r.rows, std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(), vision_math().name);
    std::ofstream(v[5], std::ios::binary).write((const char*)r.v.data(), r.v.size() * 4); return 0;
}

int main(int argc, char** argv) {
    if (argc > 5) return measure(argv, argc > 6 ? std::atoi(argv[6]) : 4, argc > 7 ? std::atoi(argv[7]) : -1);
    int bad = 0; auto check = [&](bool ok, const char* what, double x) { std::printf("%-4s %-34s %s %.3g\n", ok ? "ok" : "FAIL", what, vision_math().name, x); bad += !ok; };
    std::mt19937 rng(3); std::normal_distribution<float> g; Tensors T;
    auto add = [&](const std::string& n, std::vector<uint64_t> ne, float scale, float mid = 0) { size_t c = 1; for (uint64_t e : ne) c *= e; std::vector<float> x(c); for (float& a : x) a = mid + scale * g(rng); T[n] = {std::move(ne), std::move(x)}; };
    auto both = [&](const std::string& n, uint64_t in, uint64_t out) { add(n + ".weight", {in, out}, 1.5f / std::sqrt((float)in)); if (n.find("ffn") != n.npos || n == "mm.0") for (float& x : T[n + ".weight"].second) { uint32_t u; std::memcpy(&u, &x, 4); u &= 0xffff0000u; std::memcpy(&x, &u, 4); } add(n + ".bias", {out}, 0.1f); };
    for (const char* n : {"v.patch_embd.weight", "v.patch_embd.weight.1"}) add(n, {P, P, 3, D}, 0.05f);
    add("v.patch_embd.bias", {D}, 0.1f); add("v.position_embd.weight", {D, SIDE * SIDE}, 0.5f); both("mm.0", 4 * D, 4 * D); both("mm.2", 4 * D, O);
    auto norm = [&](const std::string& n) { add(n + ".weight", {D}, 0.2f, 1); add(n + ".bias", {D}, 0.1f); }; norm("v.post_ln");
    for (int l = 0; l < L; l++) { const std::string b = "v.blk." + std::to_string(l) + "."; norm(b + "ln1"); norm(b + "ln2"); both(b + "attn_qkv", D, 3 * D); both(b + "attn_out", D, D); both(b + "ffn_up", D, F); both(b + "ffn_down", F, D); }
    const auto dir = std::filesystem::temp_directory_path() / ("mk_vision_" + std::to_string(std::random_device{}())); std::filesystem::create_directories(dir); const std::string file = (dir / "tiny.gguf").string(); write(file, T);
    {
        ThreadPool one(1), three(3); auto a = open_vision(file, one), b = open_vision(file, three);
        for (auto [w, h] : {std::pair{128, 64}, {96, 224}, {320, 320}}) {
            std::vector<uint8_t> rgb(size_t(w) * h * 3); for (auto& x : rgb) x = (uint8_t)rng(); const Sight s = a->encode(rgb.data(), w, h), t = b->encode(rgb.data(), w, h); const auto want = plain(T, rgb.data(), w / P, h / P);
            double most = 0, size = 0; for (size_t i = 0; i < want.size(); i++) { most = std::max(most, std::abs(want[i] - s.v[i])); size += want[i] * want[i]; }
            check(s.cols == w / 32 && s.rows == h / 32 && s.dim == O && s.v.size() == want.size() && most < 2e-4 * std::sqrt(size / want.size()), "against double precision", most); check(s.v == t.v, "same bits with other threads", 0);
        }
        std::vector<uint8_t> even(300 * 100 * 3, 77), flat(288 * 96 * 3, 77); check(a->encode(even.data(), 300, 100).v == a->encode(flat.data(), 288, 96).v, "scaling keeps an even picture", 0);
        bool sizes = true; for (auto [w, h] : {std::pair{1, 1}, {31, 4000}, {4000, 3000}, {100000, 10}, {10, 100000}, {8000, 8000}, {1024, 1024}, {50, 50}}) { const auto z = a->fit(w, h), again = a->fit(z.width, z.height); sizes &= z.width >= 32 && z.height >= 32 && z.width % 32 == 0 && z.height % 32 == 0 && z.tokens == z.width / 32 * (z.height / 32) && z.tokens >= 8 && z.tokens <= 4096 && again.width == z.width && again.height == z.height; if (!sizes) std::printf("%d x %d -> %d x %d\n", w, h, z.width, z.height); }
        check(sizes, "sizes", 0); bool stopped = false; try { a->encode(flat.data(), 288, 96, nullptr, [](double) { return true; }); } catch (const std::exception&) { stopped = true; } check(stopped, "can be cancelled", 0);
        double last = 0; int told = 0; bool rising = true; a->encode(flat.data(), 288, 96, nullptr, [&](double x) { rising &= x >= last && x <= 1; last = x; told++; return false; }); check(rising && last == 1 && told > L, "says how far it is", last);
        std::string why; const auto cards = Gpu::list(why); for (size_t c = 0; c < cards.size(); c++) {
            auto g = Gpu::open((int)c, 0, why); if (!g) { check(false, why.c_str(), 0); continue; }
            b->use(g.get()); const uint64_t free = g->left();
            for (auto [w, h] : {std::pair{64, 128}, {96, 224}, {1056, 544}}) {
                std::vector<uint8_t> rgb(size_t(w) * h * 3); for (auto& x : rgb) x = (uint8_t)rng(); const Sight s = b->encode(rgb.data(), w, h), t = a->encode(rgb.data(), w, h);
                double most = 0, size = 0; for (size_t i = 0; i < t.v.size(); i++) { most = std::max<double>(most, std::abs(s.v[i] - t.v[i])); size += t.v[i] * t.v[i]; }
                check(most > 0 && most < 2e-4 * std::sqrt(size / t.v.size()), "the card against the processor", most);  // 0: the card was not asked
            }
            check(free - g->left() <= 4096, "nothing stays on the card", double(free - g->left()));
            {  // in a part of memory that belongs to others: the same bits, and nothing beside it is touched
                std::vector<uint8_t> rgb(224 * 96 * 3); for (auto& x : rgb) x = (uint8_t)rng(); const Sight own = b->encode(rgb.data(), 224, 96); const size_t beside = 12344, most = size_t(16) << 20; const auto at = g->room(most + 2 * beside); std::vector<uint8_t> theirs(beside, 0xA5), is(beside);
                const Gpu::Block mine{at.arena, at.at + uint32_t(beside / 4)}, end{at.arena, mine.at + uint32_t(most / 4)}; for (auto& x : {at, end}) g->write(x, theirs.data(), beside);
                size_t given = 0; int times = 0; const uint64_t left = g->left(); bool none = true; g->lends = [&](uint64_t n) -> std::optional<Gpu::Block> { given = n; times++; if (n > most) return {}; return mine; };
                const Sight lent = b->encode(rgb.data(), 224, 96, nullptr, [&](double) { none &= g->left() == left; return false; }); check(times == 2 && !given && none, "it works in what is lent, and gives it back", times); check(lent.v == own.v, "same bits there", 0);
                bool whole = true; for (auto& x : {at, end}) { g->read(x, is.data(), beside); whole &= is == theirs; } check(whole, "nothing beside it is touched", 0); g->lends = nullptr;
            }
            auto small = Gpu::open((int)c, 1 << 16, why); b->use(small.get()); check(small && b->encode(flat.data(), 288, 96).v == a->encode(flat.data(), 288, 96).v, "a full card: computed here", 0); b->use(nullptr);
        }
        // In memory it is given: nothing that lies there matters, and nothing behind it is touched.
        bool within = true; for (auto [w, h] : {std::pair{96, 96}, {320, 320}, {64, 640}}) {
            std::vector<uint8_t> rgb(size_t(w) * h * 3); for (auto& x : rgb) x = (uint8_t)rng(); const size_t n = b->needs(w, h); Buffer m(n + 4096); std::memset(m.p, 0xFF, m.n);
            within &= b->encode(rgb.data(), w, h, m.p).v == b->encode(rgb.data(), w, h).v; for (size_t i = n; i < m.n; i++) within &= m.p[i] == 0xFF;
        }
        check(within, "keeps to the memory it is given", 0);
    }
    std::filesystem::remove_all(dir); std::printf(bad ? "%d failed\n" : "all passed\n", bad); return bad != 0;
}
