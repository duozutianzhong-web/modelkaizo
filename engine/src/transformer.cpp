#include "transformer.h"

#include <algorithm>
#include <cstring>
#include <filesystem>

namespace mk {
namespace {
// What the metadata does not say.
struct Kind { const char* name; bool pairs; bool gelu = false; bool scale_embedding = false; int pattern = 0; bool experts_normalised = true; };
const Kind kKinds[] = {
    {"llama", true}, {"mistral3", true}, {"qwen2", false}, {"qwen3", false}, {"qwen2moe", false, false, false, 0, false}, {"qwen3moe", false}, {"olmoe", false, false, false, 0, false}, {"olmo2", false, false, false, 4},
    {"granite", true}, {"granitemoe", true}, {"gemma", false, true, true}, {"gemma2", false, true, true, 2}, {"gemma3", false, true, true, 6},
    {"glm4", true}, {"glm4moe", false}, {"phi3", false}, {"smollm3", true}, {"internlm2", true}, {"seed_oss", false}, {"hunyuan-dense", false}, {"ernie4_5", true},
};
const Kind& kind_of(const std::string& arch) { for (auto& k : kKinds) if (arch == k.name) return k; throw std::runtime_error("unsupported architecture: " + arch); }
constexpr uint64_t kMagic = 0x3153544b4dull;  // "MKTS1"
}  // namespace

const std::vector<std::string>& Transformer::architectures() { static const auto v = [] { std::vector<std::string> r; for (auto& k : kKinds) r.push_back(k.name); return r; }(); return v; }

Transformer::Transformer(const Options& o) : Model(o) {
    auto& d = ws->dir; const std::string arch = d.text("architecture"); const Kind& kind = kind_of(arch); name = d.text("name").empty() ? arch : d.text("name");
    dim_ = (int)d.i("embedding_length"); layers_ = (int)d.i("layers"); heads_ = (int)d.i("attention.head_count"); hd_ = (int)d.i("attention.key_length", dim_ / heads_); ff_ = (int)d.i("feed_forward_length", 0);
    rot_ = (int)d.i("rope.dimension_count", hd_); eps_ = (float)d.reals.at("attention.layer_norm_rms_epsilon"); pairs_ = kind.pairs; gelu_ = kind.gelu;
    capacity_ = align_up(std::min<int64_t>(opt.context, d.i("context_length", opt.context)), 64);
    embed_scale_ = kind.scale_embedding ? std::sqrt((float)dim_) : (float)d.r("embedding_scale", 1); residual_scale_ = (float)d.r("residual_scale", 1); logit_scale_ = 1 / (float)d.r("logit_scale", 1);
    attn_cap_ = (float)d.r("attn_logit_softcapping", 0); final_cap_ = (float)d.r("final_logit_softcapping", 0);
    attn_scale_ = (float)d.r("attention.scale", 0); if (attn_scale_ == 0) attn_scale_ = 1 / std::sqrt((float)hd_);
    if ((arch == "gemma2" && layers_ == 46) || (arch == "gemma3" && layers_ == 62)) attn_scale_ = 1 / std::sqrt(float(dim_ / heads_));  // the 27B sizes
    if (dim_ % 16 || hd_ % 16 || hd_ > 512 || rot_ % 2 || rot_ > hd_) throw std::runtime_error("unsupported model shape");
    if (kind.pattern) window_ = d.i("attention.sliding_window", arch == "gemma2" ? 4096 : 0);

    const double base = d.r("rope.freq_base", 10000), base_local = d.r("rope.freq_base_swa", arch == "gemma3" ? 10000 : base); const std::string scaling = d.text("rope.scaling.type");
    if (scaling == "yarn") throw std::runtime_error("this model's position scaling (yarn) is not supported yet");
    const double stretch = scaling == "linear" ? d.r("rope.scaling.factor", 1) : 1; const float* factor = nullptr; const std::string longer = "rope_factors_long.weight";
    if (d.vecs.count("rope_freqs.weight")) factor = ws->vec("rope_freqs.weight");
    if (d.vecs.count(longer)) { factor = ws->vec(capacity_ > d.i("rope.scaling.original_context_length", 0) ? longer : "rope_factors_short.weight"); rope_mag_ = (float)d.r("rope.scaling.attn_factor", 1); }
    for (int i = 0; i < rot_ / 2; i++) { const double e = -2.0 * i / rot_; freq_.push_back(std::pow(base, e) / stretch / (factor ? factor[i] : 1)); freq_local_.push_back(std::pow(base_local, e) / (arch == "gemma2" ? stretch : 1)); }

    const auto& kvh = d.ints.count("attention.head_count_kv") ? d.ints.at("attention.head_count_kv") : d.ints.at("attention.head_count"); const auto pat = d.ints.find("attention.sliding_window_pattern");
    for (int l = 0; l < layers_; l++) {
        const std::string b = "blk." + std::to_string(l) + "."; Layer y{};
        auto M = [&](const char* n) { return d.mats.count(b + n + ".weight") ? ws->mat(b + n + ".weight") : QMat{}; };
        auto V = [&](const std::string& n) { return d.vecs.count(b + n) ? ws->vec(b + n) : nullptr; };
        y.q = M("attn_q"); y.k = M("attn_k"); y.v = M("attn_v"); y.qkv = M("attn_qkv"); y.o = M("attn_output"); y.gate = M("ffn_gate"); y.up = M("ffn_up"); y.down = M("ffn_down");
        y.an = V("attn_norm.weight"); y.pan = V("post_attention_norm.weight"); y.fn = V("ffn_norm.weight"); y.pfn = V("post_ffw_norm.weight"); y.qn = V("attn_q_norm.weight"); y.kn = V("attn_k_norm.weight");
        y.qb = V("attn_q.bias"); y.kb = V("attn_k.bias"); y.vb = V("attn_v.bias"); y.ob = V("attn_output.bias"); y.qkvb = V("attn_qkv.bias");
        y.full_norm = y.qn && ws->vec_len(b + "attn_q_norm.weight") > (uint64_t)hd_;
        y.kv_heads = (int)(kvh.size() > 1 ? kvh.at(l) : kvh[0]);
        if (window_ > 0) { if (pat != d.ints.end() && pat->second.size() > 1) y.local = pat->second.at(l) != 0; else { const int p = pat != d.ints.end() ? (int)pat->second[0] : kind.pattern; y.local = l % p < p - 1; } }
        y.rotate = !(arch == "smollm3" && l % 4 == 3);
        y.experts = d.experts.size() > (size_t)l && d.experts[l].part[0].nc > 0;
        if (y.experts) { y.moe.router = M("ffn_gate_inp"); y.moe.bias = V("exp_probs_b.bias"); y.moe.sg = M("ffn_gate_shexp"); y.moe.su = M("ffn_up_shexp"); y.moe.sd = M("ffn_down_shexp"); y.moe.shared = y.moe.sd.data; y.moe.sgate = V("ffn_gate_inp_shexp.weight"); if (!y.moe.router.data) throw std::runtime_error("the model lacks an expert router"); }
        if (!y.o.data || !(y.qkv.data || (y.q.data && y.k.data && y.v.data)) || !(y.experts || (y.up.data && y.down.data)) || heads_ % y.kv_heads) throw std::runtime_error("unsupported layer structure");
        record_ += uint64_t(y.kv_heads) * hd_ * 4; L_.push_back(y);
    }
    out_norm_ = ws->vec("output_norm.weight"); head_ = ws->mat("output.weight");
    if (const int ne = (int)d.i("expert_count", 0)) {
        rule_ = {dim_, ne, (int)d.i("expert_used_count"), d.experts.back().part[0].rows}; const int64_t gating = d.i("expert_gating_func", arch == "glm4moe" ? 2 : 1); rule_.sigmoid = gating == 2;
        rule_.normalize = d.i("expert_weights_norm", arch == "glm4moe" ? 0 : kind.experts_normalised) != 0; if (const double k = d.r("expert_weights_scale", 0)) rule_.scale = (float)k;
        if (gating > 2 || d.i("expert_group_count", 1) > 1) throw std::runtime_error("this model's way of choosing experts is not supported yet");
    }
    share_ram(uint64_t(200) << 20);
}

uint64_t Transformer::state_bytes() const { uint64_t n = 0; for (auto& L : L_) n += uint64_t(ring(L)) * L.kv_heads * hd_ * 4; return n; }
std::unique_ptr<State> Transformer::new_state(const std::string& kv_path) {
    auto s = std::make_unique<TransformerState>(); s->capacity = capacity_;
    for (auto& L : L_) {
        const int64_t r = ring(L); s->ring.push_back(r);
        for (auto* b : {&s->k, &s->v}) { b->emplace_back(size_t(r) * L.kv_heads * hd_ * 2); auto& x = b->back(); for (size_t i = 0; i < x.n; i += kPage) ((volatile uint8_t*)x.p)[i] = 0; }  // take the memory now, not as the conversation grows
    }
    if (!kv_path.empty()) s->file.open_rw(kv_path + ".kv");
    return s;
}

void Transformer::rotate(float* x, const float* cs, const float* sn) const {
    const int h = rot_ / 2;
    if (pairs_) for (int i = 0; i < h; i++) { const float a = x[2 * i], b = x[2 * i + 1]; x[2 * i] = a * cs[i] - b * sn[i]; x[2 * i + 1] = a * sn[i] + b * cs[i]; }
    else for (int i = 0; i < h; i++) { const float a = x[i], b = x[i + h]; x[i] = a * cs[i] - b * sn[i]; x[i + h] = a * sn[i] + b * cs[i]; }
}

void Transformer::attention(TransformerState& s, int il, int64_t P, const float* x, int n, float* y) {
    const Layer& L = L_[il]; const int H = heads_, G = L.kv_heads, R = H / G, hd = hd_, Q = H * hd, W = G * hd;
    float *q = scratch(S_QX, size_t(n) * Q), *k = scratch(S_KX, size_t(n) * W), *v = scratch(S_VX, size_t(n) * W), *o = scratch(S_O, size_t(n) * Q);
    if (L.qkv.data) {
        const size_t st = L.qkv.nr; float* f = scratch(S_QKV, n * st); mm(L.qkv, x, dim_, n, f, st);
        for (int t = 0; t < n; t++) { float* a = f + t * st; if (L.qkvb) for (int i = 0; i < Q + 2 * W; i++) a[i] += L.qkvb[i]; std::memcpy(q + size_t(t) * Q, a, Q * 4); std::memcpy(k + size_t(t) * W, a + Q, W * 4); std::memcpy(v + size_t(t) * W, a + Q + W, W * 4); }
    } else { mm(L.q, x, dim_, n, q, Q); mm(L.k, x, dim_, n, k, W); mm(L.v, x, dim_, n, v, W); }
    const int64_t ring = s.ring[il], win = window(L); uint16_t *kr = s.k[il].as<uint16_t>(), *vr = s.v[il].as<uint16_t>(); const int half = rot_ / 2;
    pool.split(n, [&](int a, int e) { for (int t = a; t < e; t++) {
        float *qt = q + size_t(t) * Q, *kt = k + size_t(t) * W, *vt = v + size_t(t) * W; const float* cs = &angles_[(size_t(L.local) * opt.max_batch + (P - s.len()) + t) * 2 * half], *sn = cs + half;
        if (L.qb) for (int i = 0; i < Q; i++) qt[i] += L.qb[i];
        if (L.kb) for (int i = 0; i < W; i++) kt[i] += L.kb[i];
        if (L.vb) for (int i = 0; i < W; i++) vt[i] += L.vb[i];
        if (L.full_norm) { K.rms_norm(qt, L.qn, Q, eps_, qt); K.rms_norm(kt, L.kn, W, eps_, kt); }
        for (int h = 0; h < H; h++) { float* p = qt + h * hd; if (L.qn && !L.full_norm) K.rms_norm(p, L.qn, hd, eps_, p); if (L.rotate) rotate(p, cs, sn); for (int i = 0; i < hd; i++) p[i] *= attn_scale_; }
        const int64_t slot = (P + t) % ring;
        for (int g = 0; g < G; g++) {
            float* p = kt + g * hd; if (L.kn && !L.full_norm) K.rms_norm(p, L.kn, hd, eps_, p);
            if (L.rotate) rotate(p, cs, sn);
            K.to_half(p, kr + (g * ring + slot) * hd, hd); K.to_half(vt + g * hd, vr + (g * ring + slot) * hd, hd);
        }
    } });
    // Tiles of one kv head and a few tokens. Everything is aligned to positions, so a token's result does not depend on the tile it is in.
    const int64_t most = std::min<int64_t>(P + n, win) + 32; const int tt = (int)std::clamp<int64_t>((int64_t(1) << 19) / (R * most), 1, 16), tiles = (n + tt - 1) / tt;
    const size_t per = size_t(tt) * R * (most + tt + 2 * hd); float* tb = scratch(S_THREAD, per * pool.size()); std::atomic<int> next{0};
    pool.run([&](int th) {
        for (int j; (j = next.fetch_add(1)) < tiles * G;) {
            const int g = j % G, t0 = j / G * tt, t1 = std::min(n, t0 + tt), m = (t1 - t0) * R; float *qb = tb + per * th, *out = qb + size_t(m) * hd, *p = out + size_t(m) * hd;
            const int64_t A = std::max<int64_t>(0, P + t0 - win + 1) & ~int64_t(7), E = P + t1, E8 = (E + 7) & ~int64_t(7), w = E8 - A;
            for (int t = t0; t < t1; t++) std::memcpy(qb + size_t(t - t0) * R * hd, q + size_t(t) * Q + size_t(g) * R * hd, size_t(R) * hd * 4);
            for (int64_t a = A; a < E;) { const int64_t sl = a % ring, c = std::min(E - a, ring - sl); K.half_scores(qb, hd, m, hd, kr + (g * ring + sl) * hd, (int)c, p + (a - A), w); a += c; }
            for (int i = 0; i < m; i++) {
                const int64_t t = P + t0 + i / R, lo = std::max<int64_t>(0, t - win + 1) - A, hi = t + 1 - A; float* r = p + i * w;
                if (attn_cap_ > 0) for (int64_t u = lo; u < hi; u++) r[u] = attn_cap_ * std::tanh(r[u] / attn_cap_);
                std::fill(r, r + lo, 0.0f); std::fill(r + hi, r + w, 0.0f); K.softmax(r + lo, int(hi - lo));
            }
            std::memset(out, 0, size_t(m) * hd * 4);
            for (int64_t a = A; a < E8;) { const int64_t sl = a % ring, c = std::min(E8 - a, ring - sl); K.half_mix(p + (a - A), w, m, vr + (g * ring + sl) * hd, (int)c, hd, out, hd); a += c; }
            for (int t = t0; t < t1; t++) std::memcpy(o + size_t(t) * Q + size_t(g) * R * hd, out + size_t(t - t0) * R * hd, size_t(R) * hd * 4);
        }
    });
    mm(L.o, o, Q, n, y, dim_); if (L.ob) for (int t = 0; t < n; t++) for (int i = 0; i < dim_; i++) y[size_t(t) * dim_ + i] += L.ob[i];
}

void Transformer::feed_forward(const Layer& L, const float* x, int n, float* y) {
    const int U = L.up.nr, F = L.gate.data ? U : U / 2; float *u = scratch(S_UP, size_t(n) * U), *g = L.gate.data ? scratch(S_GATE, size_t(n) * U) : u;
    mm(L.up, x, dim_, n, u, U); if (L.gate.data) mm(L.gate, x, dim_, n, g, U);
    pool.split(n, [&](int a, int e) { for (int t = a; t < e; t++) { float* p = g + size_t(t) * U; const float* q = L.gate.data ? u + size_t(t) * U : p + F; gelu_ ? K.gelu_mul(p, q, F) : K.silu_mul(p, q, F); } });
    mm(L.down, g, U, n, y, dim_);
}

void Transformer::forward(State& base, const int* tokens, int n, float* logits, int n_logits) {
    auto& s = static_cast<TransformerState&>(base);
    if (n < 1 || n > opt.max_batch) throw std::runtime_error("bad batch size");
    if (n_logits > std::min(n, kChunk)) throw std::runtime_error("too many logits requested at once");
    for (int t = 0; t < n; t++) if (tokens[t] < 0 || (uint64_t)tokens[t] >= ws->dir.embed.rows) throw std::runtime_error("token id out of range");
    if (!s.fresh.empty()) accept(s, (int)s.fresh.size());
    const int64_t P = s.len(); const int D = dim_, half = rot_ / 2;
    double t0 = now_s(); auto lap = [&](double& a) { double t = now_s(); a += t - t0; t0 = t; };
    angles_.resize(size_t(window_ > 0 ? 2 : 1) * opt.max_batch * 2 * half);
    for (int v = 0; v < (window_ > 0 ? 2 : 1); v++) pool.split(n, [&](int a, int e) { for (int t = a; t < e; t++) { float* c = &angles_[(size_t(v) * opt.max_batch + t) * 2 * half]; for (int i = 0; i < half; i++) { const double w = double(P + t) * (v ? freq_local_ : freq_)[i]; c[i] = rope_mag_ * (float)std::cos(w); c[half + i] = rope_mag_ * (float)std::sin(w); } } });
    float *all = scratch(S_X, size_t(n) * D), *mid = scratch(S_MID, size_t(n) * D), *y = scratch(S_Y, size_t(n) * D), *xn = scratch(S_N, size_t(kChunk) * D);
    { std::vector<uint64_t> r(tokens, tokens + n); ws->read_rows(ws->dir.embed, ws->file(), r.data(), n, all, D); if (embed_scale_ != 1) for (size_t i = 0; i < size_t(n) * D; i++) all[i] *= embed_scale_; }
    lap(time.embed);
    auto norm = [&](const float* w, const float* from, int m, float* to) { if (w) pool.split(m, [&](int a, int e) { for (int t = a; t < e; t++) K.rms_norm(from + size_t(t) * D, w, D, eps_, to + size_t(t) * D); }); else if (from != to) std::memcpy(to, from, size_t(m) * D * 4); };
    auto add = [&](float* res, float* z, const float* post, int m) { if (post) norm(post, z, m, z); for (int t = 0; t < m; t++) K.add_scaled(res + size_t(t) * D, z + size_t(t) * D, residual_scale_, D); };
    for (int l = 0; l < layers_; l++) {
        const Layer& L = L_[l];
        for (int a = 0; a < n; a += kChunk) {
            const int m = std::min(kChunk, n - a); float *res = all + size_t(a) * D, *z = y + size_t(a) * D;
            norm(L.an, res, m, xn); attention(s, l, P + a, xn, m, z); add(res, z, L.pan, m); lap(time.attn);
            if (L.experts) { norm(L.fn, res, m, mid + size_t(a) * D); continue; }
            norm(L.fn, res, m, xn); feed_forward(L, xn, m, z); add(res, z, L.pfn, m); lap(time.moe);
        }
        if (L.experts) { moe(rule_, L.moe, l, mid, n, y); add(all, y, L.pfn, n); lap(time.moe); }
    }
    if (n_logits > 0) {
        norm(out_norm_, all + size_t(n - n_logits) * D, n_logits, xn); mm(head_, xn, D, n_logits, logits, head_.nr);
        if (logit_scale_ != 1 || final_cap_ > 0) for (size_t i = 0; i < size_t(n_logits) * head_.nr; i++) { logits[i] *= logit_scale_; if (final_cap_ > 0) logits[i] = final_cap_ * std::tanh(logits[i] / final_cap_); }
        lap(time.head);
    }
    s.fresh.assign(tokens, tokens + n); for (int t = 0; t < n; t++) ws->tick();
}
void Transformer::accept(State& s, int n) {
    if (n < 0 || n > (int)s.fresh.size()) throw std::runtime_error("bad accept count");
    s.tokens.insert(s.tokens.end(), s.fresh.begin(), s.fresh.begin() + n); s.fresh.clear(); s.mem_len = std::min(s.len(), capacity_);
}

// Copies tokens [a, b) between memory and the file. Sliding-window layers only hold the latest ones.
void Transformer::records(TransformerState& s, int64_t a, int64_t b, bool write) {
    const int64_t slots = align_up(capacity_ + opt.max_batch, 64), len = b; Buffer buf(record_ * 64);
    while (a < b) {
        const int m = (int)std::min<int64_t>({b - a, 64, slots - a % slots}); if (!write) s.file.read_at(buf.p, record_ * m, uint64_t(a % slots) * record_);
        pool.split(m, [&](int t0, int t1) { for (int t = t0; t < t1; t++) {
            uint8_t* p = buf.p + record_ * t;
            for (int l = 0; l < layers_; l++) for (auto* x : {&s.k[l], &s.v[l]}) for (int g = 0; g < L_[l].kv_heads; g++, p += hd_ * 2) {
                const int64_t r = s.ring[l]; uint16_t* at = x->as<uint16_t>() + (g * r + (a + t) % r) * hd_;
                if (write) std::memcpy(p, at, hd_ * 2); else if (a + t >= len - r) std::memcpy(at, p, hd_ * 2);
            }
        } });
        if (write) s.file.write_at(buf.p, record_ * m, uint64_t(a % slots) * record_);
        a += m;
    }
}
void Transformer::save(State& base, const std::string& path) {
    auto& s = static_cast<TransformerState&>(base); if (!s.file.is_open()) throw std::runtime_error("this conversation has no files to be saved in");
    if (!s.fresh.empty()) accept(s, (int)s.fresh.size());
    const int64_t slots = align_up(capacity_ + opt.max_batch, 64), len = s.len();
    if (s.before_eviction && len - slots > std::max<int64_t>(0, s.last_saves[0] - capacity_)) s.before_eviction();
    records(s, std::max(s.stored, std::max<int64_t>(0, len - capacity_)), len, true); s.file.sync(); s.stored = len; s.last_saves[0] = s.last_saves[1]; s.last_saves[1] = len;
    std::vector<int64_t> h{(int64_t)kMagic, (int64_t)ws->file().size(), slots, (int64_t)record_, len, (int64_t)s.meta.size()};
    File f; f.create(path + ".tmp"); uint64_t at = 0; auto put = [&](const void* p, size_t n) { if (n) f.write_at(p, n, at); at += n; };
    put(h.data(), h.size() * 8); put(s.tokens.data(), s.tokens.size() * 4); put(s.meta.data(), s.meta.size() * 4); put(h.data(), 8); f.sync(); f.close(); std::filesystem::rename(fs_path(path + ".tmp"), fs_path(path));
}
void Transformer::load(State& base, const std::string& path) {
    auto& s = static_cast<TransformerState&>(base); File f; f.open(path); int64_t h[6]; if (f.size() < sizeof h) throw std::runtime_error("saved conversation is damaged");
    f.read_at(h, sizeof h, 0); if (h[0] != (int64_t)kMagic || h[1] != (int64_t)ws->file().size() || h[2] != (int64_t)align_up(capacity_ + opt.max_batch, 64) || h[3] != (int64_t)record_) throw std::runtime_error("the conversation was saved with a different model or context size");
    if (h[4] < 0 || h[5] < 0 || f.size() != sizeof h + uint64_t(h[4] + h[5]) * 4 + 8) throw std::runtime_error("saved conversation is damaged");
    s.tokens.resize(h[4]); s.meta.resize(h[5]); if (h[4]) f.read_at(s.tokens.data(), h[4] * 4, sizeof h);
    if (h[5]) f.read_at(s.meta.data(), h[5] * 4, sizeof h + h[4] * 4);
    s.mem_len = std::min(s.len(), capacity_); s.stored = s.last_saves[0] = s.last_saves[1] = s.len(); records(s, std::max<int64_t>(0, s.len() - capacity_), s.len(), false);
}

}  // namespace mk
