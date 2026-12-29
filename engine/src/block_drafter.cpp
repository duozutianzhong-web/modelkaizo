#include "block_drafter.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "platform.h"
#include "transformer.h"

namespace mk {

static float bf(uint16_t h) { const uint32_t u = uint32_t(h) << 16; float x; std::memcpy(&x, &u, 4); return x; }

bool BlockDrafter::is(const std::string& file) { File f; f.open(file); char m[4] = {}; if (f.size() < 4) return false; f.read_at(m, 4, 0); return !std::memcmp(m, "GGUF", 4); }

BlockDrafter::BlockDrafter(const std::string& file, int main, int main_layers, int64_t rows) {
    const auto wrong = [] { throw std::runtime_error("the model for guessing has an unknown form"); }; const Gguf g({file});
    if (g.meta("general.architecture").s != "dflash" || !g.has("dflash.selector_rank")) wrong();
    const auto num = [&](const char* k) { const auto& v = g.meta(std::string("dflash.") + k); const double x = v.i ? (double)v.i : v.f; if (!(x > 0 && x < 1 << 24)) wrong(); return x; };
    dim = (int)num("embedding_length"); heads = (int)num("attention.head_count"); kv_heads = (int)num("attention.head_count_kv"); key = (int)num("attention.key_length"); block = (int)num("block_size"); group = (int)num("conv_group_size"); rank = (int)num("selector_rank");
    window = (int64_t)num("attention.sliding_window"); eps = (float)num("attention.layer_norm_rms_epsilon"); blank = (int)g.meta("tokenizer.ggml.mask_token_id").i; for (int64_t x : g.meta("dflash.target_layers").ai) at.push_back((int)x);
    for (int i = 0; i < key / 2; i++) freq.push_back(std::pow(num("rope.freq_base"), -2.0 * i / key));
    if (dim != main || dim % kSuper || heads % kv_heads || key % 16 || key > 1024 || block < 2 || block > 16 || dim % group || num("conv_kernel_size") != 2 || blank < 0 || blank >= rows || at.empty()) wrong();
    for (int l : at) if (l < 0 || l >= main_layers) wrong();
    const auto tensor = [&](const std::string& n, int64_t r, int64_t c) -> const GTensor& { const GTensor& t = g.get(n); if ((int64_t)t.ne[0] != c || (int64_t)t.rows() != r) wrong(); return t; };
    const auto vec = [&](const std::string& n, int64_t r, int64_t c) { return g.read_f32(tensor(n, r, c)); };
    const auto raw = [&](const GTensor& t, uint64_t row, uint64_t n, uint8_t* to) { g.files[t.file]->read_at(to, t.row_bytes() * n, t.offset + t.row_bytes() * row); };
    const auto mat = [&](const std::string& n, int64_t r, int64_t c, int part = 0, int parts = 1) {  // one of equal parts of the columns
        const GTensor& t = tensor(n, r, c * parts); if (r % kRows || c % kSuper) wrong();
        const auto choice = choose_format(t.type); QMat m; m.fmt = choice.fmt; m.lut = choice.lut; m.nr = (int)r; m.nc = (int)c; const size_t step = group_layout(m.fmt, m.nc).stride, row = t.row_bytes(); own_.push_back(std::make_unique<Buffer>(step * m.groups())); uint8_t* to = own_.back()->p;
        std::vector<uint8_t> some(row * kRows); for (int a = 0; a < m.groups(); a++) { raw(t, uint64_t(a) * kRows, kRows, some.data()); pack_group(t.type, some.data() + row / parts * part, row, kRows, m.nc, to + step * a); }
        m.data = to; bytes += step * m.groups(); return m;
    };
    const auto book = [&](const std::string& n) { const GTensor& t = tensor(n, rows, rank); if (t.type != G_BF16) wrong(); std::vector<uint16_t> b(size_t(rows) * rank); raw(t, 0, rows, reinterpret_cast<uint8_t*>(b.data())); bytes += b.size() * 2; return b; };
    for (size_t j = 0; j < at.size(); j++) in.push_back(mat("fc.weight", dim, dim, (int)j, (int)at.size()));
    in_norm = vec("enc.output_norm.weight", 1, dim); norm = vec("output_norm.weight", 1, dim); hidden = mat("selector_hidden.weight", rank, dim); before = book("selector_predecessor.weight"); after = book("selector_successor.weight");
    const int n = (int)num("block_count"), ff = (int)num("feed_forward_length"), Q = heads * key, W = kv_heads * key, by = 4 * dim / group; if (n > 64) wrong();
    for (int l = 0; l < n; l++) {
        const std::string b = "blk." + std::to_string(l) + "."; Layer y;
        y.q = mat(b + "attn_q.weight", Q, dim); y.k = mat(b + "attn_k.weight", W, dim); y.v = mat(b + "attn_v.weight", W, dim); y.o = mat(b + "attn_output.weight", dim, Q); y.gate = mat(b + "ffn_gate.weight", ff, dim); y.up = mat(b + "ffn_up.weight", ff, dim); y.down = mat(b + "ffn_down.weight", dim, ff);
        y.around = mat(b + "attn_conv_proj.weight", by, dim); y.beside = mat(b + "ffn_conv_proj.weight", by, dim); y.base = vec(b + "attn_conv_base", 4, dim); y.base2 = vec(b + "ffn_conv_base", 4, dim);
        y.an = vec(b + "attn_norm.weight", 1, dim); y.fn = vec(b + "ffn_norm.weight", 1, dim); y.qn = vec(b + "attn_q_norm.weight", 1, key); y.kn = vec(b + "attn_k_norm.weight", 1, key); layers.push_back(std::move(y));
    }
}

void BlockDrafter::mix(const Layer& L, bool attention, int side, const float* by, float* x) const {
    const int G = dim / group; const float* base = (attention ? L.base : L.base2).data() + size_t(side) * 2 * dim;
    for (int t = block - 1; t >= 0; t--) {
        const float *own = by + size_t(t) * 4 * G + size_t(side) * 2 * G, *old = own + G; float *to = x + size_t(t) * dim; const float* last = t ? to - dim : nullptr;
        for (int g = 0; g < G; g++) for (int c = g * group; c < (g + 1) * group; c++) to[c] = (base[c] + own[g]) * to[c] + (last ? (base[dim + c] + old[g]) * last[c] : 0);
    }
}

void Transformer::join_block() {
    const auto& d = *block_; if (d.window != window_ || latent_) throw std::runtime_error("the model for guessing belongs to another model");
    for (size_t j = 0; j < d.layers.size(); j++) { Layer L{}; L.from = (int)L_.size(); L.heads = d.heads; L.kv_heads = d.kv_heads; L.key = L.value = d.key; L.local = L.open = true; L_.push_back(L); }
}

// Keys and values of n tokens for layer j of the guesser, from its inputs.
void Transformer::remember_block(TransformerState& s, int j, int64_t P, const float* x, int n) {
    const auto& d = *block_; const auto& y = d.layers[j]; const int il = layers_ + j, W = d.kv_heads * d.key; const int64_t ring = s.ring[il]; float *k = scratch(S_KX, size_t(n) * W), *v = scratch(S_VX, size_t(n) * W); mm(y.k, x, dim_, n, k, W); mm(y.v, x, dim_, n, v, W);
    uint16_t *kr = s.k[il].as<uint16_t>(), *vr = s.v[il].as<uint16_t>();
    pool.split(n, [&](int a, int e) { for (int t = a; t < e; t++) for (int g = 0; g < d.kv_heads; g++) {
        float* p = k + size_t(t) * W + size_t(g) * d.key; const size_t slot = size_t(g * ring + (P + t) % ring) * d.key; K.rms_norm(p, y.kn.data(), d.key, d.eps, p); turn_block(p, P + t); K.to_half(p, kr + slot, d.key); K.to_half(v + size_t(t) * W + size_t(g) * d.key, vr + slot, d.key);
    } });
}

void Transformer::turn_block(float* x, int64_t pos) const {
    const int h = block_->key / 2; for (int i = 0; i < h; i++) { const double w = double(pos) * block_->freq[i]; const float c = (float)std::cos(w), z = (float)std::sin(w), a = x[i], b = x[i + h]; x[i] = a * c - b * z; x[i + h] = a * z + b * c; }
}

// Reads what layer l of the main model is given; after the last of them all it has read goes into its memory.
void Transformer::read_block(TransformerState& s, int l, int64_t P, const float* x, int n) {
    const auto& d = *block_; const int D = dim_; float *sum = scratch(S_TAP, size_t(n) * D), *part = scratch(S_TAPS, size_t(kChunk) * D);
    for (size_t j = 0; j < d.at.size(); j++) if (d.at[j] == l) for (int a = 0; a < n; a += kChunk) {
        const int m = std::min(kChunk, n - a); float* to = sum + size_t(a) * D; if (!j) std::memset(to, 0, size_t(m) * D * 4); mm(d.in[j], x + size_t(a) * D, D, m, part, D); K.add_scaled(to, part, 1, m * D);
        if (j + 1 < d.at.size()) continue;
        for (int t = 0; t < m; t++) K.rms_norm(to + size_t(t) * D, d.in_norm.data(), D, d.eps, to + size_t(t) * D);
        for (size_t i = 0; i < d.layers.size(); i++) remember_block(s, (int)i, P + a, to, m);
    }
}

void Transformer::fill_block(TransformerState& s, int token) {
    const auto& d = *block_; const int D = dim_, B = d.block, Q = d.heads * d.key, F = d.layers[0].up.nr, by = 4 * D / d.group, V = head_.nr, k = BlockDrafter::kTop; const int64_t P = s.len();
    std::vector<uint64_t> row(B, d.blank); row[0] = token; float *x = scratch(S_X, size_t(B) * D), *z = scratch(S_N, size_t(B) * D), *y = scratch(S_Y, size_t(B) * D), *c = scratch(S_BP, size_t(B) * by), *q = scratch(S_QX, size_t(B) * Q), *o = scratch(S_O, size_t(B) * Q); ws->read_rows(ws->dir.embed, ws->file(), row.data(), B, x, D);
    const auto norm = [&](const std::vector<float>& w, const float* from, float* to) { for (int t = 0; t < B; t++) K.rms_norm(from + size_t(t) * D, w.data(), D, d.eps, to + size_t(t) * D); };
    for (size_t j = 0; j < d.layers.size(); j++) {
        const auto& L = d.layers[j]; norm(L.an, x, z); mm(L.around, z, D, B, c, by); d.mix(L, true, 0, c, z); mm(L.q, z, D, B, q, Q); remember_block(s, (int)j, P, z, B);
        const float sharp = 1 / std::sqrt((float)d.key); pool.split(B, [&](int a, int e) { for (int t = a; t < e; t++) for (int h = 0; h < d.heads; h++) { float* p = q + size_t(t) * Q + size_t(h) * d.key; K.rms_norm(p, L.qn.data(), d.key, d.eps, p); turn_block(p, P + t); for (int i = 0; i < d.key; i++) p[i] *= sharp; } });
        look(s, layers_ + (int)j, P, q, B, o); mm(L.o, o, Q, B, y, D); d.mix(L, true, 1, c, y); K.add_scaled(x, y, 1, B * D);
        norm(L.fn, x, z); mm(L.beside, z, D, B, c, by); d.mix(L, false, 0, c, z); float *g = scratch(S_GATE, size_t(B) * F), *u = scratch(S_UP, size_t(B) * F); mm(L.gate, z, D, B, g, F); mm(L.up, z, D, B, u, F);
        pool.split(B, [&](int a, int e) { for (int t = a; t < e; t++) K.silu_mul(g + size_t(t) * F, u + size_t(t) * F, F); }); mm(L.down, g, F, B, y, D); d.mix(L, false, 1, c, y); K.add_scaled(x, y, 1, B * D);
    }
    norm(d.norm, x, x); auto& b = s.block; const int n = B - 1; b.place = P; b.ids.resize(size_t(n) * k); b.share.resize(size_t(n) * k); b.rest.resize(n); b.gate.resize(size_t(n) * d.rank); mm(d.hidden, x + D, D, n, b.gate.data(), d.rank);
    float* lg = scratch(S_GUESS, size_t(n) * V); mm(head_, x + D, D, n, lg, V);
    pool.dynamic(n, 1, [&](int a, int e) { for (int t = a; t < e; t++) {
        float* p = lg + size_t(t) * V; for (int i = vocab; i < V; i++) p[i] = -1e30f;
        if (d.scale != 1 || d.cap > 0) for (int i = 0; i < vocab; i++) { p[i] *= d.scale; if (d.cap > 0) p[i] = d.cap * std::tanh(p[i] / d.cap); }
        std::vector<std::pair<float, int>> top; best(p, V, k, top); K.softmax(p, V); double rest = 1; for (int i = 0; i < k; i++) { const int id = top[i].second; b.ids[t * k + i] = id; b.share[t * k + i] = p[id]; rest -= p[id]; } b.rest[t] = (float)std::max(rest, 0.0);
    } });
}

bool Transformer::guess_block(TransformerState& s, int i, int token, Guess& g) {
    const auto& d = *block_; auto& b = s.block; const int k = BlockDrafter::kTop, R = d.rank; if (!s.fresh.empty() || i + 1 >= d.block || token < 0 || uint64_t(token) >= ws->dir.embed.rows || (i && b.place != s.len())) return false;
    if (!i) fill_block(s, token);
    std::vector<float> w(R); for (int r = 0; r < R; r++) w[r] = bf(d.before[size_t(token) * R + r]) * b.gate[size_t(i) * R + r];
    g.top.clear(); double all = b.rest[i], most = 0; for (int c = 0; c < k; c++) { const int id = b.ids[size_t(i) * k + c]; float x = 0; for (int r = 0; r < R; r++) x += w[r] * bf(d.after[size_t(id) * R + r]); const double p = b.share[size_t(i) * k + c] * std::exp(double(x)); all += p; most = std::max(most, p); g.top.push_back({p > 0 ? (float)std::log(p) : -100.0f, id}); }
    std::sort(g.top.begin(), g.top.end(), [](auto& a, auto& z) { return a.first != z.first ? a.first > z.first : a.second < z.second; }); g.p = most / all; return true;
}

}  // namespace mk
