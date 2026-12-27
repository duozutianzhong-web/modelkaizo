#include "vision.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <future>
#include <stdexcept>

#include "gguf.h"
#include "gpu_sight.h"
#include "vision_math.h"

namespace mk {
namespace {

int even(int n, int to) { return (n + to - 1) / to * to; }

// A matrix as the arithmetic wants it: turned, so that every column belongs to one output, with the bias of the outputs.
struct Matrix { int in = 0, out = 0, width = 0; float* panels = nullptr; std::vector<float> bias; };

// Bicubic scaling as image libraries do it: when a picture shrinks, the curve gets as wide as the pixels it has to cover.
std::vector<uint8_t> scaled(const uint8_t* rgb, int w, int h, int W, int H, ThreadPool& pool) {
    struct Reach { int from; std::vector<float> w; };
    auto reach = [](int in, int out) {
        const double step = double(in) / out, wide = std::max(1.0, step), a = -0.5; std::vector<Reach> r(out);
        for (int i = 0; i < out; i++) {
            const double mid = (i + 0.5) * step; const int lo = std::max(0, int(mid - 2 * wide + 0.5)), hi = std::min(in, int(mid + 2 * wide + 0.5)); double sum = 0; std::vector<double> v;
            for (int k = lo; k < hi; k++) { const double x = std::abs((k + 0.5 - mid) / wide); v.push_back(x < 1 ? ((a + 2) * x - (a + 3)) * x * x + 1 : x < 2 ? (((x - 5) * x + 8) * x - 4) * a : 0); sum += v.back(); }
            r[i].from = lo; for (double x : v) r[i].w.push_back(float(x / sum));
        }
        return r;
    };
    const auto across = reach(w, W), down = reach(h, H); std::vector<float> mid(size_t(h) * W * 3); std::vector<uint8_t> out(size_t(H) * W * 3);
    auto byte = [](float v) { return (uint8_t)std::clamp(std::lround(v), 0l, 255l); };
    pool.split(h, [&](int a, int e) { for (int y = a; y < e; y++) for (int x = 0; x < W; x++) for (int c = 0; c < 3; c++) {
        const uint8_t* p = rgb + (size_t(y) * w + across[x].from) * 3 + c; float s = 0; for (float f : across[x].w) { s += f * *p; p += 3; }
        mid[(size_t(y) * W + x) * 3 + c] = byte(s);
    } });
    pool.split(H, [&](int a, int e) { std::vector<float> line(size_t(W) * 3); for (int y = a; y < e; y++) {
        std::fill(line.begin(), line.end(), 0.0f); const Reach& r = down[y];
        for (size_t k = 0; k < r.w.size(); k++) { const float* p = &mid[(r.from + k) * W * 3]; for (size_t i = 0; i < line.size(); i++) line[i] += r.w[k] * p[i]; }
        for (size_t i = 0; i < line.size(); i++) out[size_t(y) * W * 3 + i] = byte(line[i]);
    } });
    return out;
}

// The encoder of the Qwen3-VL kind: a transformer over patches of 16 x 16 pixels in which every patch looks at all others,
// after which each 2 x 2 patches become one vector.
class Patches : public Vision {
public:
    Patches(const std::string& file, ThreadPool& pool) : g_({file}), pool_(pool), K(vision_math()) {
        auto n = [&](const char* k) { return (int)g_.meta(std::string("clip.vision.") + k).i; };
        dim_ = n("embedding_length"); heads_ = n("attention.head_count"); ff_ = n("feed_forward_length"); layers_ = n("block_count"); patch_ = n("patch_size"); out_ = n("projection_dim");
        eps_ = (float)g_.meta("clip.vision.attention.layer_norm_epsilon").f; head_ = dim_ / heads_; side_ = (int)std::lround(std::sqrt((double)g_.get("v.position_embd.weight").rows()));
        for (int c = 0; c < 3; c++) { mean_[c] = (float)g_.meta("clip.vision.image_mean").af.at(c); std_[c] = (float)g_.meta("clip.vision.image_std").af.at(c); }
        bool deep = false; if (g_.has("clip.vision.is_deepstack_layers")) for (int64_t x : g_.meta("clip.vision.is_deepstack_layers").ai) deep |= x != 0;
        const GTensor& p = g_.get("v.patch_embd.weight");
        if (deep || dim_ % 16 || ff_ % 16 || out_ % 16 || dim_ % heads_ || head_ % 4 || n("spatial_merge_size") != 2 || g_.get("v.position_embd.weight").rows() != uint64_t(side_) * side_ || p.ne != std::vector<uint64_t>{(uint64_t)patch_, (uint64_t)patch_, 3, (uint64_t)dim_} || !g_.find("v.patch_embd.weight.1") || g_.get("mm.2.weight").rows() != uint64_t(out_))
            throw std::runtime_error("unsupported kind of picture encoder");
        auto shape = [&](const std::string& name, int in, int out) { if (g_.get(name + ".weight").ne != std::vector<uint64_t>{(uint64_t)in, (uint64_t)out}) throw std::runtime_error("the picture encoder is damaged: " + name); };
        for (int l = 0; l < layers_; l++) { const std::string b = "v.blk." + std::to_string(l) + "."; shape(b + kParts[0], dim_, 3 * dim_); shape(b + kParts[1], dim_, dim_); shape(b + kParts[2], dim_, ff_); shape(b + kParts[3], ff_, dim_); }
        shape("mm.0", 4 * dim_, 4 * dim_); shape("mm.2", 4 * dim_, out_); shape("v.position_embd", dim_, side_ * side_);
    }

    int dim() const override { return out_; }
    void use(Gpu* card) override { card_ = card; programs_.reset(card ? new SightPrograms(*card) : nullptr); }
    Size fit(int width, int height) const override {
        const int f = patch_ * 2; const double w = width, h = height; const int64_t least = int64_t(kLeast) * f * f, most = int64_t(kMost) * f * f;
        if (width < 1 || height < 1) throw std::runtime_error("the picture is empty");
        auto near = [&](double x) { return std::max(1.0, std::nearbyint(x / f)); };
        double c = near(w), r = near(h); const double area = c * r * f * f;
        if (area > most) { const double s = std::sqrt(w * h / most); c = std::floor(w / s / f); r = std::floor(h / s / f); }
        else if (area < least) { const double s = std::sqrt(least / (w * h)); c = std::ceil(w * s / f); r = std::ceil(h * s / f); }
        c = std::clamp(c, 1.0, double(kMost)); r = std::clamp(r, 1.0, std::floor(kMost / c));  // very long pictures
        return {int(c) * f, int(r) * f, int(c * r)};
    }

    uint64_t needs(int width, int height) const override { const Size z = fit(width, height); return lay(nullptr, z.width / patch_ * (z.height / patch_)).bytes; }

    Sight encode(const uint8_t* rgb, int width, int height, uint8_t* work, const Watch& watch) override {
        const Size z = fit(width, height); std::vector<uint8_t> small; if (z.width != width || z.height != height) { small = scaled(rgb, width, height, z.width, z.height, pool_); rgb = small.data(); }
        const int cols = z.width / patch_, rows = z.height / patch_, n = cols * rows;
        Buffer own; if (!work) { own.reset(lay(nullptr, n).bytes); work = own.p; } const Places at = lay(work, n);
        auto check = [&](double layers) { if (watch && watch(layers / layers_)) throw std::runtime_error("cancelled"); };

        // The patches in the order of the vectors they end up in, four for each.
        std::vector<int> px(n), py(n); for (int i = 0, y = 0; y < rows; y += 2) for (int x = 0; x < cols; x += 2) for (int k = 0; k < 4; k++, i++) { px[i] = x + (k & 1); py[i] = y + (k >> 1); }
        float* const x = at.x; look_at(rgb, z.width, cols, rows, px, py, at);
        const int quarter = head_ / 4; std::vector<float> turn(size_t(std::max(cols, rows)) * quarter * 2);  // [place][cos, sin]
        for (int p = 0; p < std::max(cols, rows); p++) for (int i = 0; i < quarter; i++) { const double w = p * std::pow(10000.0, -double(i) / quarter); turn[(size_t(p) * 2) * quarter + i] = (float)std::cos(w); turn[(size_t(p) * 2 + 1) * quarter + i] = (float)std::sin(w); }

        if (card_) try { return on_card(at, n, cols / 2, rows / 2, px, py, turn, check); } catch (const GpuError&) {}  // no room there, or it is gone; at.x is still as it was

        // By head: the queries and keys, one row for each patch, and values, turned in blocks.
        float *const q = at.q, *const k = at.k, *const v = at.v, *const o = at.o; const size_t per = scratch();
        auto rotate = [&](float* a, int t) {
            float* b = a + head_ / 2; const float *cy = &turn[size_t(py[t]) * 2 * quarter], *cx = &turn[size_t(px[t]) * 2 * quarter];
            for (int part = 0; part < 2; part++) { const float *c = part ? cx : cy, *s = c + quarter; for (int i = 0; i < quarter; i++) { const int j = part * quarter + i; const float r = a[j], m = b[j]; a[j] = r * c[i] - m * s[i]; b[j] = r * s[i] + m * c[i]; } }
        };
        const int step = std::clamp(n / (8 * pool_.size()) / 48 * 48, 48, kRows);  // fewer for many threads, so that all end together
        auto each = [&](int count, auto&& f) { std::atomic<int> next{0}; pool_.share([&](int th) { for (int a; (a = next.fetch_add(step, std::memory_order_relaxed)) < count;) f(a, std::min(step, count - a), at.scratch + per * th); }); };
        const float scale = 1 / std::sqrt((float)head_); Layer L; auto coming = std::async(std::launch::async, [&] { fetch(0, at); });
        for (int l = 0; l < layers_; l++) {
            check(l); coming.get(); if (l + 1 < layers_) coming = std::async(std::launch::async, [&, l] { fetch(l + 1, at); }); prepare(l, at, L);
            each(n, [&](int a, int m, float* s) {
                float* f = s + size_t(kRows) * dim_; for (int t = 0; t < m; t++) K.norm(&x[size_t(a + t) * dim_], L.norm[0].data(), L.norm[1].data(), dim_, eps_, s + size_t(t) * dim_);
                product(L.qkv, s, m, f);
                for (int t = 0; t < m; t++) for (int h = 0; h < heads_; h++) {
                    float *qt = f + size_t(t) * L.qkv.width + h * head_, *kt = qt + dim_, *vt = kt + dim_; const int to = a + t; rotate(qt, to); rotate(kt, to);
                    const size_t row = (size_t(h) * n + to) * head_; for (int i = 0; i < head_; i++) q[row + i] = qt[i] * scale;
                    std::memcpy(k + row, kt, head_ * 4);
                    const int block = to / kDeep * kDeep, w = std::min(kDeep, n - block); float* vp = v + (size_t(h) * n + block) * head_ + (to - block); for (int i = 0; i < head_; i++) vp[size_t(i) * w] = vt[i];
                }
            });
            check(l + 0.3); const int parts = (n + kRows - 1) / kRows; std::atomic<int> next{0};
            pool_.share([&](int th) { for (int j; (j = next.fetch_add(1, std::memory_order_relaxed)) < parts * heads_;) {  // the threads share one head at a time
                const int h = j / parts, a = j % parts * kRows; const size_t to = size_t(h) * n * head_;
                K.attend(&q[to + size_t(a) * head_], std::min(kRows, n - a), k + to, v + to, n, head_, &o[size_t(a) * dim_ + h * head_], dim_, at.scratch + per * th);
            } });
            check(l + 0.7); each(n, [&](int a, int m, float* s) {
                float *f = s + size_t(kRows) * dim_, *X = &x[size_t(a) * dim_]; product(L.join, &o[size_t(a) * dim_], m, s); for (size_t i = 0; i < size_t(m) * dim_; i++) X[i] += s[i];
                for (int t = 0; t < m; t++) K.norm(X + size_t(t) * dim_, L.norm[2].data(), L.norm[3].data(), dim_, eps_, s + size_t(t) * dim_);
                product(L.up, s, m, f); K.gelu(f, m * ff_); product(L.down, f, m, s); for (size_t i = 0; i < size_t(m) * dim_; i++) X[i] += s[i];
            });
        }
        check(layers_);
        const auto nw = g_.read_f32(g_.get("v.post_ln.weight")), nb = g_.read_f32(g_.get("v.post_ln.bias")); const Matrix a = whole("mm.0", at.first, at.last_raw), b = whole("mm.2", at.second, at.last_raw); const int four = 4 * dim_;
        Sight seen{cols / 2, rows / 2, out_, std::vector<float>(size_t(n / 4) * out_)};
        pool_.dynamic(n / 4, 8, [&](int from, int to) {
            std::vector<float> s(size_t(to - from) * four), f(s.size()); for (int t = 0; t < (to - from) * 4; t++) K.norm(&x[size_t(from * 4 + t) * dim_], nw.data(), nb.data(), dim_, eps_, &s[size_t(t) * dim_]);
            product(a, s.data(), to - from, f.data()); K.gelu(f.data(), (int)f.size()); product(b, f.data(), to - from, &seen.v[size_t(from) * out_]);
        });
        return seen;
    }

private:
    static constexpr int kLeast = 8, kMost = 4096;  // vectors for one picture
    static constexpr int kRows = 144;               // patches that one thread takes at a time, at most
    static constexpr const char* kParts[] = {"attn_qkv", "attn_out", "ffn_up", "ffn_down"};
    struct Layer { std::vector<float> norm[4]; Matrix qkv, join, up, down; };
    // Where everything lies in the memory for n patches. The start, the layers and the end use the same place one after the other.
    struct Places {
        float *x, *start, *start_a, *start_b, *learned, *q, *k, *v, *o, *scratch, *part[4], *first, *second; uint8_t *start_raw, *raw[2][4], *last_raw;  // raw: as in the file, of a layer and of the next one
        uint64_t bytes;
    };
    size_t scratch() const { return std::max(size_t(kRows) * (dim_ + std::max(3 * dim_, ff_)), (attend_needs(kRows, head_) + 15) / 16 * 16); }  // floats of one thread
    Places lay(uint8_t* p, int n) const {
        Places a; uint64_t at = 0, most = 0; auto take = [&](uint64_t bytes) { uint8_t* r = p ? p + at : nullptr; at += (bytes + 63) / 64 * 64; most = std::max(most, at); return r; }; auto floats = [&](uint64_t count) { return reinterpret_cast<float*>(take(count * 4)); };
        auto size = [&](const std::string& name) { return g_.get(name + ".weight").bytes(); }; auto matrix = [&](const std::string& name) { const GTensor& t = g_.get(name + ".weight"); return floats(t.ne[0] * even((int)t.rows(), 16)); };
        const uint64_t cells = uint64_t(patch_) * patch_ * 3 * dim_; a.x = floats(uint64_t(n) * dim_); const uint64_t shared = at;
        a.start = floats(cells); a.start_a = floats(cells); a.start_b = floats(cells); a.learned = floats(uint64_t(side_) * side_ * dim_); a.start_raw = take(std::max({size("v.patch_embd"), g_.get("v.patch_embd.weight.1").bytes(), size("v.position_embd")}));
        at = shared; a.q = floats(uint64_t(n) * dim_); a.k = floats(uint64_t(n) * dim_); a.v = floats(uint64_t(n) * dim_); a.o = floats(uint64_t(n) * dim_); a.scratch = floats(scratch() * pool_.size());
        for (int i = 0; i < 4; i++) a.part[i] = matrix(std::string("v.blk.0.") + kParts[i]);
        for (int j = 0; j < 2; j++) for (int i = 0; i < 4; i++) { uint64_t b = 0; for (int l = j; l < layers_; l += 2) b = std::max<uint64_t>(b, size("v.blk." + std::to_string(l) + "." + kParts[i])); a.raw[j][i] = take(b); }
        at = shared; a.first = matrix("mm.0"); a.second = matrix("mm.2"); a.last_raw = take(size("mm.0") + size("mm.2")); a.bytes = most; return a;
    }

    void read(const std::string& name, uint8_t* to) const { const GTensor& t = g_.get(name); g_.files[t.file]->read_at(to, t.bytes(), t.offset); }
    void read_f32(const std::string& name, uint8_t* raw, float* to) const { const GTensor& t = g_.get(name); read(name, raw); const size_t n = t.bytes() / t.row_bytes(); for (size_t i = 0; i < n; i++) dequant_row(t.type, raw + i * t.row_bytes(), to + i * t.ne[0], (int)t.ne[0]); }
    void fetch(int l, const Places& at) const { for (int i = 0; i < 4; i++) read("v.blk." + std::to_string(l) + "." + kParts[i] + ".weight", at.raw[l % 2][i]); }
    void turned(const std::string& name, const uint8_t* raw, float* panels, Matrix& m) const {
        const GTensor& t = g_.get(name + ".weight"); m.in = (int)t.ne[0]; m.out = (int)t.rows(); m.width = even(m.out, 16); m.panels = panels; m.bias = g_.read_f32(g_.get(name + ".bias")); m.bias.resize(m.width);
        pool_.dynamic((m.out + K.panel - 1) / K.panel, 1, [&](int a, int e) {
            std::vector<float> rows(size_t(m.in) * 8); for (int p = a; p < e; p++) { const int c = p * K.panel, w = std::min(K.panel, m.width - c);
                for (int j = 0; j < w; j += 8) {  // eight outputs at a time, in squares that stay in the nearest cache
                    for (int k = 0; k < 8; k++) { float* y = &rows[size_t(k) * m.in]; const int o = c + j + k; const uint8_t* b = raw + std::min(o, m.out - 1) * t.row_bytes(); if (o >= m.out) std::fill_n(y, m.in, 0.0f); else if (t.type == G_F16) K.widen(b, y, m.in); else dequant_row(t.type, b, y, m.in); }
                    float* to = panels + size_t(c) * m.in + j; for (int g = 0; g < m.in; g += 8) for (int i = g; i < g + 8; i++) for (int k = 0; k < 8; k++) to[size_t(i) * w + k] = rows[size_t(k) * m.in + i];
                } }
        });
    }
    static bool half(const GTensor& t) { return t.type == G_BF16; }
    SightSteps::Matrix shape(const std::string& name) const { const GTensor& t = g_.get(name + ".weight"); return {(int)t.ne[0], (int)t.rows(), half(t)}; }
    // Matrices for the card, see SightSteps, then the biases and what else there is. What is written lies in memory that is slow to read.
    uint8_t* deal(const std::vector<std::string>& names, const std::vector<std::string>& more, uint8_t* const* raw, uint8_t* to) const {
        for (size_t i = 0; i < names.size(); i++) {
            const GTensor& t = g_.get(names[i] + ".weight"); const SightSteps::Matrix m = shape(names[i]); const size_t row = t.row_bytes(), panel = m.bytes() / (m.out / 8);
            pool_.dynamic(m.out / 8, 4, [&](int a, int e) {
                std::vector<float> f(m.half ? 0 : size_t(m.in) * 8);
                for (int p = a; p < e; p++) {
                    const uint8_t* from = raw[i] + size_t(p) * 8 * row; uint8_t* o = to + p * panel;
                    if (!m.half) for (int k = 0; k < 8; k++) dequant_row(t.type, from + k * row, &f[size_t(k) * m.in], m.in);
                    for (int c = 0; c < m.in; c++) for (int k = 0; k < 8; k++) if (m.half) std::memcpy(o + (size_t(c) * 8 + k) * 2, from + k * row + c * 2, 2); else std::memcpy(o + (size_t(c) * 8 + k) * 4, &f[size_t(k) * m.in + c], 4);
                }
            });
            to += m.bytes();
        }
        for (auto& n : more) { const auto v = g_.read_f32(g_.get(n)); std::memcpy(to, v.data(), v.size() * 4); to += v.size() * 4; }
        return to;
    }
    template <class Check> Sight on_card(const Places& at, int n, int cols, int rows, const std::vector<int>& px, const std::vector<int>& py, const std::vector<float>& turn, const Check& check) {
        std::vector<SightSteps::Layer> layers; SightSteps::Layer most{}; std::vector<uint32_t> place; for (int i = 0; i < n; i++) { place.push_back(uint32_t(px[i])); place.push_back(uint32_t(py[i])); }
        for (int l = 0; l < layers_; l++) {
            const std::string b = "v.blk." + std::to_string(l) + "."; layers.push_back({shape(b + kParts[0]), shape(b + kParts[1]), shape(b + kParts[2]), shape(b + kParts[3])});
            if (!l) most = layers[0];
            const SightSteps::Layer& m = layers[l]; most.qkv.half &= m.qkv.half; most.join.half &= m.join.half; most.up.half &= m.up.half; most.down.half &= m.down.half;
        }
        const auto first = shape("mm.0"), second = shape("mm.2"); SightSteps steps(*card_, *programs_, {n, dim_, heads_, ff_, out_, layers_, eps_}, most, first, second, at.x, turn, place);
        auto bring = [&](int l) {  // on its way while the card works
            if (l == layers_) { uint8_t* const raw[] = {at.last_raw, at.last_raw + g_.get("mm.0.weight").bytes()}; read("mm.0.weight", raw[0]); read("mm.2.weight", raw[1]); deal({"mm.0", "mm.2"}, {"mm.0.bias", "mm.2.bias", "v.post_ln.weight", "v.post_ln.bias"}, raw, steps.weights(l)); return; }
            const std::string b = "v.blk." + std::to_string(l) + "."; std::vector<std::string> names, more; for (auto* p : kParts) { names.push_back(b + p); more.push_back(b + p + ".bias"); }
            for (const char* p : {"ln1.weight", "ln1.bias", "ln2.weight", "ln2.bias"}) more.push_back(b + p);
            fetch(l, at); deal(names, more, at.raw[l % 2], steps.weights(l));
        };
        bring(0); for (int l = 0; l < layers_; l++) { check(l); std::future<void> coming; if (l + 1 < layers_) coming = std::async(std::launch::async, bring, l + 1); steps.run(l, layers[l]); if (coming.valid()) coming.get(); }
        check(layers_); bring(layers_); const float* v = steps.end(first, second); return {cols, rows, out_, std::vector<float>(v, v + size_t(n / 4) * out_)};
    }
    Matrix whole(const std::string& name, float* panels, uint8_t* raw) const { Matrix m; read(name + ".weight", raw); turned(name, raw, panels, m); return m; }
    void prepare(int l, const Places& at, Layer& L) const {
        const std::string b = "v.blk." + std::to_string(l) + "."; const char* norms[4] = {"ln1.weight", "ln1.bias", "ln2.weight", "ln2.bias"}; for (int i = 0; i < 4; i++) L.norm[i] = g_.read_f32(g_.get(b + norms[i]));
        Matrix* m[4] = {&L.qkv, &L.join, &L.up, &L.down}; for (int i = 0; i < 4; i++) turned(b + kParts[i], at.raw[l % 2][i], at.part[i], *m[i]);
    }
    void product(const Matrix& m, const float* x, int n, float* y) const { K.multiply(x, m.in, n, m.panels, m.in, m.width, y, m.width); for (int t = 0; t < n; t++, y += m.width) for (int i = 0; i < m.width; i++) y[i] += m.bias[i]; }

    // What the transformer starts with: every patch as one vector, plus one learned for its place, taken from a square of them.
    void look_at(const uint8_t* rgb, int width, int cols, int rows, const std::vector<int>& px, const std::vector<int>& py, const Places& at) const {
        const int cells = patch_ * patch_ * 3; Matrix m; m.in = cells; m.out = m.width = dim_; m.bias = g_.read_f32(g_.get("v.patch_embd.bias")); m.panels = at.start; float *const x = at.x, *const a = at.start_a, *const b = at.start_b, *const learned = at.learned;
        read_f32("v.patch_embd.weight", at.start_raw, a); read_f32("v.patch_embd.weight.1", at.start_raw, b); read_f32("v.position_embd.weight", at.start_raw, learned);  // two weights for two moments, which are the same in a still picture
        for (int j = 0; j < dim_; j++) { const int c = j / K.panel * K.panel, w = std::min(K.panel, dim_ - c); for (int i = 0; i < cells; i++) m.panels[size_t(c) * cells + size_t(i) * w + (j - c)] = a[size_t(j) * cells + i] + b[size_t(j) * cells + i]; }
        auto place = [&](int p, int n, int& lo, float& part) { const float f = n > 1 ? float(p) * float(side_ - 1) / float(n - 1) : 0.0f; lo = std::min((int)f, side_ - 1); part = f - lo; };
        pool_.dynamic((int)px.size(), 32, [&](int from, int to) {
            std::vector<float> in(size_t(to - from) * cells);
            for (int t = from; t < to; t++) for (int c = 0; c < 3; c++) for (int v = 0; v < patch_; v++) for (int u = 0; u < patch_; u++)
                in[(size_t(t - from) * 3 + c) * patch_ * patch_ + v * patch_ + u] = (rgb[((size_t(py[t]) * patch_ + v) * width + size_t(px[t]) * patch_ + u) * 3 + c] / 255.0f - mean_[c]) / std_[c];
            product(m, in.data(), to - from, x + size_t(from) * dim_);
            for (int t = from; t < to; t++) {
                int x0, y0; float fx, fy; place(px[t], cols, x0, fx); place(py[t], rows, y0, fy); const int x1 = std::min(x0 + 1, side_ - 1), y1 = std::min(y0 + 1, side_ - 1);
                auto of = [&](int yy, int xx) { return &learned[(size_t(yy) * side_ + xx) * dim_]; }; const float *p = of(y0, x0), *r = of(y0, x1), *s = of(y1, x0), *e = of(y1, x1);
                for (int i = 0; i < dim_; i++) x[size_t(t) * dim_ + i] += (p[i] * (1 - fx) + r[i] * fx) * (1 - fy) + (s[i] * (1 - fx) + e[i] * fx) * fy;
            }
        });
    }

    Gpu* card_ = nullptr; std::unique_ptr<SightPrograms> programs_; Gguf g_; ThreadPool& pool_; const VisionMath& K;
    int dim_, heads_, head_, ff_, layers_, patch_, out_, side_; float eps_, mean_[3], std_[3];
};

}  // namespace

std::unique_ptr<Vision> open_vision(const std::string& file, ThreadPool& pool) {
    { Gguf g({file}); if (!g.has("clip.projector_type") || g.meta("clip.projector_type").s != "qwen3vl_merger") throw std::runtime_error("unsupported kind of picture encoder"); }
    return std::make_unique<Patches>(file, pool);
}

}  // namespace mk
