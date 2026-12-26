#include "vision.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <future>
#include <stdexcept>

#include "gguf.h"
#include "vision_math.h"

namespace mk {
namespace {

int even(int n, int to) { return (n + to - 1) / to * to; }

// A matrix as the arithmetic wants it: turned, so that every column belongs to one output, with the bias of the outputs.
struct Matrix { int in = 0, out = 0, width = 0; std::vector<float> panels, bias; };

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
    }

    int dim() const override { return out_; }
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

    Sight encode(const uint8_t* rgb, int width, int height, uint64_t ram, const Cancel& cancel) override {
        const Size z = fit(width, height); std::vector<uint8_t> small; if (z.width != width || z.height != height) { small = scaled(rgb, width, height, z.width, z.height, pool_); rgb = small.data(); }
        const int cols = z.width / patch_, rows = z.height / patch_, n = cols * rows, wide = even(n, 16), hw = even(head_, 16);
        const uint64_t weights = uint64_t(dim_) * (4 * dim_ + 2 * ff_) * 4, state = uint64_t(n) * dim_ * 4 + uint64_t(wide) * heads_ * (2 * head_ + hw) * 4, need = weights * 2 + state + uint64_t(kRows) * pool_.size() * (wide + 4 * dim_ + ff_) * 4 + (uint64_t(16) << 20);
        if (ram && need > ram) throw std::runtime_error("reading this picture needs " + std::to_string((need >> 20) + 1) + " MB of memory, more than there is");
        auto check = [&] { if (cancel && cancel()) throw std::runtime_error("cancelled"); };

        // The patches in the order of the vectors they end up in, four for each.
        std::vector<int> px(n), py(n); for (int i = 0, y = 0; y < rows; y += 2) for (int x = 0; x < cols; x += 2) for (int k = 0; k < 4; k++, i++) { px[i] = x + (k & 1); py[i] = y + (k >> 1); }
        std::vector<float> x(size_t(n) * dim_); look_at(rgb, z.width, cols, rows, px, py, x.data());
        const int quarter = head_ / 4; std::vector<float> turn(size_t(std::max(cols, rows)) * quarter * 2);  // [place][cos, sin]
        for (int p = 0; p < std::max(cols, rows); p++) for (int i = 0; i < quarter; i++) { const double w = p * std::pow(10000.0, -double(i) / quarter); turn[(size_t(p) * 2) * quarter + i] = (float)std::cos(w); turn[(size_t(p) * 2 + 1) * quarter + i] = (float)std::sin(w); }

        // By head: the queries, one row for each patch; keys and values as panels, the keys turned.
        std::vector<float> q(size_t(heads_) * n * head_), k(size_t(heads_) * wide * head_), v(size_t(heads_) * n * hw), scratch;
        const size_t per = size_t(kRows) * (wide + 4 * dim_ + ff_); scratch.resize(per * pool_.size());
        auto rotate = [&](float* a, int t) {
            float* b = a + head_ / 2; const float *cy = &turn[size_t(py[t]) * 2 * quarter], *cx = &turn[size_t(px[t]) * 2 * quarter];
            for (int part = 0; part < 2; part++) { const float *c = part ? cx : cy, *s = c + quarter; for (int i = 0; i < quarter; i++) { const int j = part * quarter + i; const float r = a[j], m = b[j]; a[j] = r * c[i] - m * s[i]; b[j] = r * s[i] + m * c[i]; } }
        };
        auto each = [&](int count, auto&& f) { std::atomic<int> next{0}; pool_.share([&](int th) { for (int a; (a = next.fetch_add(kRows, std::memory_order_relaxed)) < count;) f(a, std::min(kRows, count - a), scratch.data() + per * th); }); };
        const float scale = 1 / std::sqrt((float)head_); Layer L; auto coming = std::async(std::launch::async, [&] { return fetch(0); });
        for (int l = 0; l < layers_; l++) {
            check(); { const Raw raw = coming.get(); if (l + 1 < layers_) coming = std::async(std::launch::async, [&, l] { return fetch(l + 1); }); prepare(raw, L); }
            each(n, [&](int a, int m, float* s) {
                float* f = s + size_t(kRows) * dim_; for (int t = 0; t < m; t++) K.norm(&x[size_t(a + t) * dim_], L.norm[0].data(), L.norm[1].data(), dim_, eps_, s + size_t(t) * dim_);
                product(L.qkv, s, m, f);
                for (int t = 0; t < m; t++) for (int h = 0; h < heads_; h++) {
                    float *qt = f + size_t(t) * L.qkv.width + h * head_, *kt = qt + dim_, *vt = kt + dim_; const int at = a + t; rotate(qt, at); rotate(kt, at);
                    for (int i = 0; i < head_; i++) q[(size_t(h) * n + at) * head_ + i] = qt[i] * scale;
                    const int p = at / K.panel, w = std::min(K.panel, wide - p * K.panel); float* kp = &k[(size_t(h) * wide + size_t(p) * K.panel) * head_] + at % K.panel; for (int i = 0; i < head_; i++) kp[size_t(i) * w] = kt[i];
                    for (int c = 0; c < head_; c += K.panel) { const int u = std::min(K.panel, hw - c); std::memcpy(&v[size_t(h) * n * hw + size_t(c) * n + size_t(at) * u], vt + c, std::min(u, head_ - c) * 4); }
                }
            });
            check(); std::vector<float>& o = mixed_; o.resize(size_t(n) * dim_); const int parts = (n + kRows - 1) / kRows; std::atomic<int> next{0};
            pool_.share([&](int th) { for (int j; (j = next.fetch_add(1, std::memory_order_relaxed)) < parts * heads_;) {  // the threads share one head at a time
                const int h = j / parts, a = j % parts * kRows, m = std::min(kRows, n - a); float *s = scratch.data() + per * th, *f = s + size_t(kRows) * wide;
                K.multiply(&q[(size_t(h) * n + a) * head_], head_, m, &k[size_t(h) * wide * head_], head_, wide, s, wide);
                for (int t = 0; t < m; t++) { float* p = s + size_t(t) * wide; std::fill(p + n, p + wide, -1e30f); K.softmax(p, wide); }
                K.multiply(s, wide, m, &v[size_t(h) * n * hw], n, hw, f, hw);
                for (int t = 0; t < m; t++) std::memcpy(&o[size_t(a + t) * dim_ + h * head_], f + size_t(t) * hw, head_ * 4);
            } });
            check(); each(n, [&](int a, int m, float* s) {
                float *f = s + size_t(kRows) * dim_, *X = &x[size_t(a) * dim_]; product(L.join, &o[size_t(a) * dim_], m, s); for (size_t i = 0; i < size_t(m) * dim_; i++) X[i] += s[i];
                for (int t = 0; t < m; t++) K.norm(X + size_t(t) * dim_, L.norm[2].data(), L.norm[3].data(), dim_, eps_, s + size_t(t) * dim_);
                product(L.up, s, m, f); K.gelu(f, m * ff_); product(L.down, f, m, s); for (size_t i = 0; i < size_t(m) * dim_; i++) X[i] += s[i];
            });
        }
        check(); for (auto* b : {&q, &k, &v, &mixed_}) std::vector<float>().swap(*b); L = {};

        const auto nw = g_.read_f32(g_.get("v.post_ln.weight")), nb = g_.read_f32(g_.get("v.post_ln.bias")); const Matrix a = whole("mm.0"), b = whole("mm.2"); const int four = 4 * dim_;
        Sight seen{cols / 2, rows / 2, out_, std::vector<float>(size_t(n / 4) * out_)};
        pool_.dynamic(n / 4, 8, [&](int from, int to) {
            std::vector<float> s(size_t(to - from) * four), f(s.size()); for (int t = 0; t < (to - from) * 4; t++) K.norm(&x[size_t(from * 4 + t) * dim_], nw.data(), nb.data(), dim_, eps_, &s[size_t(t) * dim_]);
            product(a, s.data(), to - from, f.data()); K.gelu(f.data(), (int)f.size()); product(b, f.data(), to - from, &seen.v[size_t(from) * out_]);
        });
        return seen;
    }

private:
    static constexpr int kLeast = 8, kMost = 4096;  // vectors for one picture
    static constexpr int kRows = 48;                // patches that one thread takes at a time
    struct Layer { std::vector<float> norm[4]; Matrix qkv, join, up, down; };
    struct Raw { std::string at; std::vector<uint8_t> qkv, join, up, down; };

    std::vector<uint8_t> bytes(const std::string& name) const { const GTensor& t = g_.get(name); std::vector<uint8_t> b(t.bytes()); g_.files[t.file]->read_at(b.data(), b.size(), t.offset); return b; }
    Raw fetch(int l) const { const std::string b = "v.blk." + std::to_string(l) + "."; return {b, bytes(b + "attn_qkv.weight"), bytes(b + "attn_out.weight"), bytes(b + "ffn_up.weight"), bytes(b + "ffn_down.weight")}; }
    void turned(const std::string& name, const std::vector<uint8_t>& raw, Matrix& m) const {
        const GTensor& t = g_.get(name + ".weight"); m.in = (int)t.ne[0]; m.out = (int)t.rows(); m.width = even(m.out, 16); m.panels.assign(size_t(m.in) * m.width, 0.0f); m.bias = g_.read_f32(g_.get(name + ".bias")); m.bias.resize(m.width);
        pool_.dynamic((m.out + K.panel - 1) / K.panel, 1, [&](int a, int e) {
            std::vector<float> row(m.in); for (int p = a; p < e; p++) { const int c = p * K.panel, w = std::min(K.panel, m.width - c); float* to = &m.panels[size_t(c) * m.in];
                for (int j = 0; j < w && c + j < m.out; j++) { dequant_row(t.type, raw.data() + (c + j) * t.row_bytes(), row.data(), m.in); for (int i = 0; i < m.in; i++) to[size_t(i) * w + j] = row[i]; } }
        });
    }
    Matrix whole(const std::string& name) const { Matrix m; turned(name, bytes(name + ".weight"), m); return m; }
    void prepare(const Raw& r, Layer& L) const {
        const char* norms[4] = {"ln1.weight", "ln1.bias", "ln2.weight", "ln2.bias"}; for (int i = 0; i < 4; i++) L.norm[i] = g_.read_f32(g_.get(r.at + norms[i]));
        turned(r.at + "attn_qkv", r.qkv, L.qkv); turned(r.at + "attn_out", r.join, L.join); turned(r.at + "ffn_up", r.up, L.up); turned(r.at + "ffn_down", r.down, L.down);
    }
    void product(const Matrix& m, const float* x, int n, float* y) const { K.multiply(x, m.in, n, m.panels.data(), m.in, m.width, y, m.width); for (int t = 0; t < n; t++, y += m.width) for (int i = 0; i < m.width; i++) y[i] += m.bias[i]; }

    // What the transformer starts with: every patch as one vector, plus one learned for its place, taken from a square of them.
    void look_at(const uint8_t* rgb, int width, int cols, int rows, const std::vector<int>& px, const std::vector<int>& py, float* x) const {
        const int cells = patch_ * patch_ * 3; Matrix m; m.in = cells; m.out = m.width = dim_; m.bias = g_.read_f32(g_.get("v.patch_embd.bias")); m.panels.resize(size_t(cells) * dim_);
        const auto a = g_.read_f32(g_.get("v.patch_embd.weight")), b = g_.read_f32(g_.get("v.patch_embd.weight.1")), learned = g_.read_f32(g_.get("v.position_embd.weight"));  // two weights for two moments, which are the same in a still picture
        for (int j = 0; j < dim_; j++) { const int c = j / K.panel * K.panel, w = std::min(K.panel, dim_ - c); for (int i = 0; i < cells; i++) m.panels[size_t(c) * cells + size_t(i) * w + (j - c)] = a[size_t(j) * cells + i] + b[size_t(j) * cells + i]; }
        auto place = [&](int p, int n, int& lo, float& part) { const float f = n > 1 ? float(p) * float(side_ - 1) / float(n - 1) : 0.0f; lo = std::min((int)f, side_ - 1); part = f - lo; };
        pool_.dynamic((int)px.size(), 32, [&](int from, int to) {
            std::vector<float> in(size_t(to - from) * cells);
            for (int t = from; t < to; t++) for (int c = 0; c < 3; c++) for (int v = 0; v < patch_; v++) for (int u = 0; u < patch_; u++)
                in[(size_t(t - from) * 3 + c) * patch_ * patch_ + v * patch_ + u] = (rgb[((size_t(py[t]) * patch_ + v) * width + size_t(px[t]) * patch_ + u) * 3 + c] / 255.0f - mean_[c]) / std_[c];
            product(m, in.data(), to - from, x + size_t(from) * dim_);
            for (int t = from; t < to; t++) {
                int x0, y0; float fx, fy; place(px[t], cols, x0, fx); place(py[t], rows, y0, fy); const int x1 = std::min(x0 + 1, side_ - 1), y1 = std::min(y0 + 1, side_ - 1);
                auto at = [&](int yy, int xx) { return &learned[(size_t(yy) * side_ + xx) * dim_]; }; const float *p = at(y0, x0), *r = at(y0, x1), *s = at(y1, x0), *e = at(y1, x1);
                for (int i = 0; i < dim_; i++) x[size_t(t) * dim_ + i] += (p[i] * (1 - fx) + r[i] * fx) * (1 - fy) + (s[i] * (1 - fx) + e[i] * fx) * fy;
            }
        });
    }

    Gguf g_; ThreadPool& pool_; const VisionMath& K; std::vector<float> mixed_;
    int dim_, heads_, head_, ff_, layers_, patch_, out_, side_; float eps_, mean_[3], std_[3];
};

}  // namespace

std::unique_ptr<Vision> open_vision(const std::string& file, ThreadPool& pool) {
    { Gguf g({file}); if (!g.has("clip.projector_type") || g.meta("clip.projector_type").s != "qwen3vl_merger") throw std::runtime_error("unsupported kind of picture encoder"); }
    return std::make_unique<Patches>(file, pool);
}

}  // namespace mk
