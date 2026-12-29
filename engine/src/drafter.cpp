#include "drafter.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "json.h"
#include "platform.h"
#include "transformer.h"

namespace mk {

// Guesses may be rough. With 8 bits as many are right as with 16; with 4 bits a few less, but that is worth it where all words are looked through.
static void rough(const uint8_t* bf16, int n, int padded, bool eight, uint8_t* to) {
    const size_t block = eight ? 34 : 18;
    for (int a = 0; a < padded; a += 32, to += block) {
        float x[32] = {}, far = 0; for (int i = 0; i < 32 && a + i < n; i++) { uint32_t u = uint32_t(bf16[2 * (a + i)] | bf16[2 * (a + i) + 1] << 8) << 16; std::memcpy(&x[i], &u, 4); if (std::fabs(x[i]) > std::fabs(far)) far = x[i]; }
        const uint16_t h = float_to_half(eight ? std::fabs(far) / 127 * 1.0005f : far / -8); const float s = half_to_float(h), by = s != 0 ? 1 / s : 0; std::memcpy(to, &h, 2); std::fill(to + 2, to + block, uint8_t(0));
        for (int i = 0; i < 32; i++) { if (eight) to[2 + i] = uint8_t(int8_t(std::lround(x[i] * by))); else to[2 + i % 16] |= uint8_t(std::clamp((int)std::lround(x[i] * by) + 8, 0, 15) << (i / 16 * 4)); }
    }
}

Drafter::Drafter(const std::string& file, int main) {
    File f; f.open(file); uint64_t n = 0; const uint64_t all = f.size(); f.read_at(&n, 8, 0); if (n < 2 || n > (uint64_t(1) << 24) || n + 8 > all) throw std::runtime_error("the model for guessing is damaged");
    std::string s(n, 0); f.read_at(s.data(), n, 8); const Json j = Json::parse(s);
    struct Part { uint64_t at, bytes; std::vector<int64_t> shape; std::string type; };
    const auto part = [&](const std::string& name) { const Json* t = j.find(name); if (!t) throw std::runtime_error("the model for guessing lacks " + name); Part p; p.type = t->str("dtype"); for (auto& x : t->find("shape")->a) p.shape.push_back((int64_t)x.n); const auto& o = t->find("data_offsets")->a; p.at = 8 + n + (uint64_t)o[0].n; p.bytes = uint64_t(o[1].n - o[0].n);
        uint64_t want = p.type == "I64" ? 8 : p.type == "BF16" ? 2 : 0; for (int64_t d : p.shape) want *= (uint64_t)d; if (!want || want != p.bytes || p.at + p.bytes > all) throw std::runtime_error("the model for guessing has an unknown form"); return p; };
    const auto read = [&](const Part& p) { std::vector<uint8_t> b(p.bytes); f.read_at(b.data(), b.size(), p.at); return b; };
    const auto vec = [&](const std::string& name, int64_t len) { const Part p = part(name); if (p.type != "BF16" || p.bytes != uint64_t(len) * 2) throw std::runtime_error("the model for guessing has an unknown form"); const auto b = read(p); std::vector<float> v(len); for (int64_t i = 0; i < len; i++) { const uint32_t x = uint32_t(b[2 * i] | b[2 * i + 1] << 8) << 16; std::memcpy(&v[i], &x, 4); } return v; };
    const bool eight = j.find("masked_embedding.token_ordering");
    const auto mat = [&](const std::string& name, int64_t cols, const std::vector<int32_t>* rows = nullptr) {  // rows: which one stands where
        const Part p = part(name); if (p.type != "BF16" || p.shape.size() != 2 || p.shape[1] != cols || p.shape[0] > 1 << 24) throw std::runtime_error("the model for guessing has an unknown form");
        const int R = (int)p.shape[0]; const size_t in = size_t(cols) * 2; QMat m; m.fmt = eight ? Fmt::B8 : Fmt::Q4; m.nr = (int)align_up(R, kRows); m.nc = (int)align_up(cols, kSuper); m.pad = m.nc - (int)cols;
        const size_t step = group_layout(m.fmt, m.nc).stride, row = size_t(m.nc / 32) * (eight ? 34 : 18); own_.push_back(std::make_unique<Buffer>(step * m.groups())); uint8_t* to = own_.back()->p;
        std::vector<uint8_t> part(in * kRows), g(row * kRows);  // a piece of the file at a time
        for (int a = 0; a < R; a += kRows) {
            const int k = std::min(kRows, R - a); if (!rows) f.read_at(part.data(), in * k, p.at + in * a); else for (int i = 0; i < k; i++) f.read_at(&part[in * i], in, p.at + in * (*rows)[a + i]);
            for (int i = 0; i < k; i++) rough(&part[in * i], (int)cols, m.nc, eight, &g[row * i]);
            pack_group(eight ? G_Q8_0 : G_Q4_0, g.data(), row, k, m.nc, to + step * (a / kRows));
        }
        m.data = to; bytes += step * m.groups(); return m;
    };
    dim = (int)part("model.norm.weight").shape.at(0); norm = vec("model.norm.weight", dim); in = mat("pre_projection.weight", 2 * int64_t(main)); out = mat("post_projection.weight", dim);
    if (eight) {
        const auto b = read(part("masked_embedding.token_ordering")); order.resize(b.size() / 8); std::vector<char> seen(order.size());
        for (size_t i = 0; i < order.size(); i++) { int64_t v; std::memcpy(&v, &b[8 * i], 8); if (v < 0 || v >= (int64_t)order.size() || std::exchange(seen[v], 1)) throw std::runtime_error("the model for guessing is damaged"); order[i] = (int32_t)v; }
        groups = mat("masked_embedding.centroids.weight", dim); const size_t n = (size_t)part("masked_embedding.centroids.weight").shape[0]; run = int(order.size() / n); if (run % kRows || run * n != order.size() || (int64_t)order.size() != part("model.embed_tokens.weight").shape[0]) throw std::runtime_error("the model for guessing has an unknown form");
    }
    head = mat("model.embed_tokens.weight", dim, order.empty() ? nullptr : &order);
    for (int l = 0; j.find("model.layers." + std::to_string(l) + ".self_attn.q_proj.weight"); l++) {
        const std::string b = "model.layers." + std::to_string(l) + "."; Layer y; y.q = mat(b + "self_attn.q_proj.weight", dim); y.key = (int)part(b + "self_attn.q_norm.weight").shape.at(0); y.heads = y.q.nr / y.key; y.qn = vec(b + "self_attn.q_norm.weight", y.key);
        y.o = mat(b + "self_attn.o_proj.weight", y.q.nr); y.gate = mat(b + "mlp.gate_proj.weight", dim); y.up = mat(b + "mlp.up_proj.weight", dim); y.down = mat(b + "mlp.down_proj.weight", y.up.nr); y.scale = vec(b + "layer_scalar", 1)[0];
        y.an = vec(b + "input_layernorm.weight", dim); y.pan = vec(b + "post_attention_layernorm.weight", dim); y.fn = vec(b + "pre_feedforward_layernorm.weight", dim); y.pfn = vec(b + "post_feedforward_layernorm.weight", dim); layers.push_back(std::move(y));
    }
    for (auto& y : layers) y.local = &y != &layers.back();  // all but the last look through the window
    if (layers.empty() || dim % 16) throw std::runtime_error("the model for guessing has an unknown form");
}

void Transformer::join_drafter() {
    const Drafter& d = *draft_;
    int last[2] = {-1, -1}; for (int l = 0; l < layers_; l++) if (L_[l].from == l && L_[l].sort == Layer::Attention) last[L_[l].local] = l;
    for (size_t j = 0; j < d.layers.size(); j++) {
        const auto& y = d.layers[j]; const int from = last[y.local]; if (from < 0 || L_[from].key != y.key || y.heads % L_[from].kv_heads) throw std::runtime_error("the model for guessing belongs to another model");
        Layer L = L_[from]; L.from = from; L.heads = y.heads; L.sinks = nullptr; L_.push_back(L);
    }
}

bool Transformer::guess(State& base, int i, int token, Guess& g) {
    auto& s = static_cast<TransformerState&>(base); if (block_) return guess_block(s, i, token, g);
    if (!draft_ || !s.fresh.empty() || i >= kUndo || !s.len() || (int)s.last.size() != dim_ || token < 0 || uint64_t(token) >= ws->dir.embed.rows) return false;
    const Drafter& d = *draft_; const int D = d.dim, B = dim_; const int64_t P = s.len(); std::vector<float> in(2 * B), x(D), xn(D), y(D);
    const uint64_t row = token; ws->read_rows(ws->dir.embed, ws->file(), &row, 1, in.data(), B); if (embed_scale_ != 1) for (int k = 0; k < B; k++) in[k] *= embed_scale_;
    std::memcpy(&in[B], i ? s.drafted.data() : s.last.data(), size_t(B) * 4);
    std::vector<float> turned[2]; for (int i = 0; i < 2; i++) { const Rope& r = rope_[i]; const int half = r.dims / 2; turned[i].resize(r.dims); for (int k = 0; k < half; k++) { const double w = double(P) * r.freq[k]; turned[i][k] = rope_mag_ * (float)std::cos(w); turned[i][half + k] = rope_mag_ * (float)std::sin(w); } }
    if (on_card_) { float* angles[2] = {turned[0].data(), turned[1].data()}; if (guess_on_card(s, in.data(), x.data(), angles)) { quick_head(x.data(), 32, g, {}, guess_head()); return true; } }
    mm(d.in, in.data(), 2 * B, 1, x.data(), D);
    const auto add = [&](const std::vector<float>& w) { K.rms_norm(y.data(), w.data(), D, post_eps_, y.data()); K.add_scaled(x.data(), y.data(), 1, D); };
    for (size_t j = 0; j < d.layers.size(); j++) {
        const auto& L = d.layers[j]; const Rope& r = rope_[L.local]; const int half = r.dims / 2, Q = L.heads * L.key; std::vector<float> q(Q), o(Q), up(L.up.nr), gate(L.up.nr);
        K.rms_norm(x.data(), L.an.data(), D, eps_, xn.data()); mm(L.q, xn.data(), D, 1, q.data(), Q);
        for (int h = 0; h < L.heads; h++) { float* p = &q[size_t(h) * L.key]; K.rms_norm(p, L.qn.data(), L.key, eps_, p); rotate(p, half, turned[L.local].data()); }
        look(s, layers_ + (int)j, P - 1, q.data(), 1, o.data()); mm(L.o, o.data(), Q, 1, y.data(), D); add(L.pan);
        K.rms_norm(x.data(), L.fn.data(), D, eps_, xn.data()); mm(L.up, xn.data(), D, 1, up.data(), up.size()); mm(L.gate, xn.data(), D, 1, gate.data(), gate.size()); K.gelu_mul(gate.data(), up.data(), (int)up.size());
        mm(L.down, gate.data(), gate.size(), 1, y.data(), D); add(L.pfn); for (float& v : x) v *= L.scale;
    }
    K.rms_norm(x.data(), d.norm.data(), D, eps_, x.data()); s.drafted.resize(B); mm(d.out, x.data(), D, 1, s.drafted.data(), B);
    if (d.order.empty()) { quick_head(x.data(), 32, g, {}, &d.head); return true; }
    std::vector<float> near(d.groups.nr); mm(d.groups, x.data(), D, 1, near.data(), near.size()); const int count = int(d.order.size() / d.run); std::fill(near.begin() + count, near.end(), -INFINITY); std::vector<std::pair<float, int>> best_groups; best(near.data(), (int)near.size(), std::min(count, Drafter::kGroups), best_groups);
    const int run = d.run; std::vector<float> lg(size_t(run) * best_groups.size()); inputs(d.head, x.data(), D, 1); const QInput q = qin_[0];
    for (size_t k = 0; k < best_groups.size(); k++) { const int a = best_groups[k].second * (run / kRows); K.matmul(d.head, &q, 1, &lg[k * run], run, a, a + run / kRows); }
    best(lg.data(), (int)lg.size(), 32, g.top); for (auto& [l, id] : g.top) id = d.order[size_t(best_groups[id / run].second) * run + id % run];
    double sum = 0; const float top = g.top[0].first; for (float v : lg) sum += std::exp(double(v) - top); g.p = 1 / sum; return true;
}

}  // namespace mk
