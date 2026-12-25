#include "draft.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numeric>
#include <stdexcept>

namespace mk {

Draft::Draft(Model& m, const std::string& path) : m_(m), g_(std::make_unique<Gguf>(std::vector<std::string>{path})) {
    auto I = [&](const char* k) { return (int)g_->meta(std::string("dflash.") + k).i; };
    if (g_->meta("general.architecture").s != "dflash" || !g_->has("dflash.selector_rank")) throw std::runtime_error("the draft file is not a DFlash2 model");
    dim_ = I("embedding_length"); heads_ = I("attention.head_count"); kv_heads_ = I("attention.head_count_kv"); hd_ = I("attention.key_length"); ff_ = I("feed_forward_length");
    block_ = I("block_size"); window_ = I("attention.sliding_window"); rank_ = I("selector_rank"); top_ = I("selector_top_k"); mask_ = (int)g_->meta("tokenizer.ggml.mask_token_id").i;
    eps_ = (float)g_->meta("dflash.attention.layer_norm_rms_epsilon").f; for (int64_t l : g_->meta("dflash.target_layers").ai) taps_.push_back((int)l);
    if (dim_ != m.c.dim || kv_heads_ != 2 || hd_ != 128 || I("conv_kernel_size") != 2 || I("conv_group_size") != 16 || window_ + 2048 + 64 > DraftState::kRing) throw std::runtime_error("the draft model does not fit this model");
    for (int i = 0; i < hd_ / 2; i++) freq_.push_back((float)(1.0 / std::pow(g_->meta("dflash.rope.freq_base").f, 2.0 * i / hd_)));
    for (size_t k = 0; k < taps_.size(); k++) fc_.push_back(pack("fc.weight", int(k) * dim_, dim_));
    in_norm_ = vec("enc.output_norm.weight"); out_norm_ = vec("output_norm.weight"); sel_hidden_ = pack("selector_hidden.weight");
    for (int l = 0; l < I("block_count"); l++) {
        const std::string b = "blk." + std::to_string(l) + "."; auto P = [&](const char* n) { return pack(b + n + ".weight"); }; auto V = [&](const char* n) { return vec(b + n); };
        L_.push_back({P("attn_q"), P("attn_k"), P("attn_v"), P("attn_output"), P("ffn_up"), P("ffn_gate"), P("ffn_down"), P("attn_conv_proj"), P("ffn_conv_proj"),
            V("attn_norm.weight"), V("ffn_norm.weight"), V("attn_q_norm.weight"), V("attn_k_norm.weight"), V("attn_conv_base"), V("ffn_conv_base")});
    }
    auto raw = [&](const char* n, std::vector<uint8_t>& to, uint32_t& type) { auto& t = g_->get(n); to.resize(t.bytes()); g_->files[t.file]->read_at(to.data(), to.size(), t.offset); type = t.type; bytes_ += to.size(); };
    raw("selector_predecessor.weight", prev_, prev_type_); raw("selector_successor.weight", next_, next_type_);
    g_.reset();
}
QMat Draft::pack(const std::string& name, int col, int cols) {
    auto& t = g_->get(name); const int nr = (int)t.rows(), nc = cols ? cols : (int)t.ne[0]; const auto ch = choose_format(t.type); const auto info = gtype_info(t.type);
    if (nr % kRows || nc % kSuper || col % info.block) throw std::runtime_error("unexpected shape in the draft model: " + name);
    std::vector<uint8_t> raw(t.bytes()); g_->files[t.file]->read_at(raw.data(), raw.size(), t.offset);
    Buffer b(qmat_bytes(ch.fmt, nr, nc)); const size_t rb = t.row_bytes(), skip = size_t(col / info.block) * info.bytes, stride = group_layout(ch.fmt, nc).stride;
    m_.pool.split(nr / kRows, [&](int a, int e) { for (int g = a; g < e; g++) pack_group(t.type, raw.data() + size_t(g) * kRows * rb + skip, rb, kRows, nc, b.p + size_t(g) * stride); });
    QMat q; q.fmt = ch.fmt; q.lut = ch.lut; q.nr = nr; q.nc = nc; q.data = b.p; bytes_ += b.n; keep_.push_back(std::move(b)); return q;
}
const float* Draft::vec(const std::string& name) {
    auto v = g_->read_f32(g_->get(name)); Buffer b(align_up(v.size() * 4, 64)); std::memcpy(b.p, v.data(), v.size() * 4); bytes_ += b.n; keep_.push_back(std::move(b)); return keep_.back().as<float>();
}
std::unique_ptr<DraftState> Draft::new_state() const {
    auto s = std::make_unique<DraftState>(); const size_t n = L_.size() * DraftState::kRing * kv_heads_;
    s->k.reset(n * hd_); s->v.reset(n * hd_); s->ks.reset(n * 4); s->vs.reset(n * 4); return s;
}

void Draft::rope(int64_t pos, float* cs, float* sn) const { for (int i = 0; i < hd_ / 2; i++) { const double a = double(pos) * freq_[i]; cs[i] = (float)std::cos(a); sn[i] = (float)std::sin(a); } }
static void turn(float* f, const float* cs, const float* sn, int n) { for (int i = 0; i < n; i++) { const float a = f[i], b = f[i + n]; f[i] = a * cs[i] - b * sn[i]; f[i + n] = b * cs[i] + a * sn[i]; } }
static float to8(const float* f, int n, int8_t* o) {
    float m = 0; for (int i = 0; i < n; i++) m = std::max(m, std::fabs(f[i]));
    const float s = m / 127, inv = s > 0 ? 1 / s : 0; for (int i = 0; i < n; i++) o[i] = (int8_t)std::lrint(f[i] * inv); return s;
}

void Draft::feed(DraftState& s, int tap, const float* res, int n) {
    const int S = m_.c.streams, D = dim_; std::vector<float> mean(size_t(n) * D), part(size_t(std::min(n, kChunk)) * D);
    m_.pool.split(n, [&](int a, int e) { for (int t = a; t < e; t++) for (int k = 0; k < S; k++) m_.K.add_scaled(&mean[size_t(t) * D], res + (size_t(t) * S + k) * D, 1.0f / S, D); });
    if (tap == 0) s.feat.assign(size_t(n) * D, 0);
    for (int a = 0; a < n; a += kChunk) {
        const int m = std::min(kChunk, n - a); m_.mm(fc_[tap], &mean[size_t(a) * D], D, m, part.data(), D);
        for (int t = 0; t < m; t++) m_.K.add_scaled(&s.feat[size_t(a + t) * D], &part[size_t(t) * D], 1, D);
    }
}
void Draft::finish(DraftState& s, int n) { m_.pool.split(n, [&](int a, int e) { for (int t = a; t < e; t++) m_.K.rms_norm(&s.feat[size_t(t) * dim_], in_norm_, dim_, eps_, &s.feat[size_t(t) * dim_]); }); }

void Draft::store(DraftState& s, int64_t pos, int n) {
    const int kd = kv_heads_ * hd_, skip = std::max(0, n - window_);
    for (int a = skip; a < n; a += kChunk) {
        const int m = std::min(kChunk, n - a); std::vector<float> k(size_t(m) * kd), v(size_t(m) * kd), cs(size_t(m) * hd_ / 2), sn(cs.size()); const float* x = &s.feat[size_t(a) * dim_];
        for (int t = 0; t < m; t++) rope(pos + a + t, &cs[size_t(t) * hd_ / 2], &sn[size_t(t) * hd_ / 2]);
        for (size_t l = 0; l < L_.size(); l++) {
            m_.mm(L_[l].k, x, dim_, m, k.data(), kd); m_.mm(L_[l].v, x, dim_, m, v.data(), kd);
            m_.pool.split(m, [&](int b, int e) { for (int t = b; t < e; t++) for (int h = 0; h < kv_heads_; h++) {
                const size_t at = (l * DraftState::kRing + size_t((pos + a + t) % DraftState::kRing)) * kv_heads_ + h; float* f = &k[size_t(t) * kd + h * hd_];
                m_.K.rms_norm(f, L_[l].kn, hd_, eps_, f); turn(f, &cs[size_t(t) * hd_ / 2], &sn[size_t(t) * hd_ / 2], hd_ / 2);
                s.ks.as<float>()[at] = to8(f, hd_, s.k.as<int8_t>() + at * hd_); s.vs.as<float>()[at] = to8(&v[size_t(t) * kd + h * hd_], hd_, s.v.as<int8_t>() + at * hd_);
            } });
        }
    }
    if (skip) s.from = pos + skip;
}

// Each position mixes itself with the one before it, with weights that depend on the token.
void Draft::conv(const float* x, const float* dyn, const float* base, int side, int n, float* y) const {
    const int D = dim_, G = D / 16;
    for (int t = 0; t < n; t++) for (int tap = 0; tap < 2; tap++) {
        const float *c = dyn + (size_t(t) * 4 + side * 2 + tap) * G, *b = base + size_t(side * 2 + tap) * D, *in = x + size_t(t - tap) * D; float* o = y + size_t(t) * D;
        if (tap == 0) for (int i = 0; i < D; i++) o[i] = (c[i >> 4] + b[i]) * in[i];
        else if (t) for (int i = 0; i < D; i++) o[i] += (c[i >> 4] + b[i]) * in[i];
    }
}

std::vector<int> Draft::propose(DraftState& s, int64_t pos, int anchor, int most, double p_min) {
    const int B = std::min(block_, most + 1), D = dim_, H = heads_, G = kv_heads_, hd = hd_, half = hd / 2, gq = H / G; auto& K = m_.K; auto& pool = m_.pool;
    if (B < 2) return {};
    std::vector<float> x(size_t(B) * D), a(x.size()), b(x.size()), c(x.size()), dyn(size_t(B) * 4 * D / 16), q(size_t(B) * H * hd), k(size_t(B) * G * hd), v(k.size()), up(size_t(B) * ff_), gate(up.size()), cs(size_t(B) * half), sn(cs.size());
    std::vector<uint64_t> row(B, mask_); row[0] = anchor; m_.ws->read_rows(m_.ws->dir.embed, m_.ws->file(), row.data(), B, x.data(), D);
    for (int t = 0; t < B; t++) rope(pos + t, &cs[size_t(t) * half], &sn[size_t(t) * half]);
    std::vector<int8_t> k8(k.size()), v8(k.size()); std::vector<float> ks(size_t(B) * G), vs(ks.size()); const std::vector<float> one(half, 1), zero(half, 0); const float scale = 1 / std::sqrt((float)hd);
    const int64_t lo = std::max(s.from, pos + B - 1 - window_ + 1); const int past = (int)std::max<int64_t>(0, pos - std::max<int64_t>(0, lo)); const int all = past + B;
    std::vector<float> score(size_t(B) * H * all);
    for (size_t l = 0; l < L_.size(); l++) {
        const Layer& y = L_[l];
        for (int t = 0; t < B; t++) K.rms_norm(&x[size_t(t) * D], y.an, D, eps_, &a[size_t(t) * D]);
        m_.mm(y.aconv, a.data(), D, B, dyn.data(), D / 4); conv(a.data(), dyn.data(), y.abase, 0, B, b.data());
        m_.mm(y.q, b.data(), D, B, q.data(), size_t(H) * hd); m_.mm(y.k, b.data(), D, B, k.data(), size_t(G) * hd); m_.mm(y.v, b.data(), D, B, v.data(), size_t(G) * hd);
        for (int t = 0; t < B; t++) {
            for (int h = 0; h < H; h++) { float* f = &q[(size_t(t) * H + h) * hd]; K.rms_norm(f, y.qn, hd, eps_, f); turn(f, &cs[size_t(t) * half], &sn[size_t(t) * half], half); for (int i = 0; i < hd; i++) f[i] *= scale; }
            for (int h = 0; h < G; h++) { const size_t i = size_t(t) * G + h; float* f = &k[i * hd]; K.rms_norm(f, y.kn, hd, eps_, f); turn(f, &cs[size_t(t) * half], &sn[size_t(t) * half], half); ks[i] = to8(f, hd, &k8[i * hd]); vs[i] = to8(&v[i * hd], hd, &v8[i * hd]); }
        }
        pool.dynamic(B * G, 1, [&](int from, int to) { for (int j = from; j < to; j++) {
            const int t = j / G, g = j % G, n = past + t + 1; float* p = &score[(size_t(t) * H + g * gq) * all]; float r[16]; const float* Q = &q[(size_t(t) * H + g * gq) * hd]; float* o = &c[size_t(t) * D] + g * gq * hd;
            std::vector<const int8_t*> vp(n); std::vector<float> vv(n);
            for (int i = 0; i < n; i++) {
                const int8_t* kp; float sc;
                if (i < past) { const size_t at = (l * DraftState::kRing + size_t((pos - past + i) % DraftState::kRing)) * G + g; kp = s.k.as<int8_t>() + at * hd; sc = s.ks.as<float>()[at]; vp[i] = s.v.as<int8_t>() + at * hd; vv[i] = s.vs.as<float>()[at]; }
                else { const size_t at = size_t(i - past) * G + g; kp = &k8[at * hd]; sc = ks[at]; vp[i] = &v8[at * hd]; vv[i] = vs[at]; }
                K.kv_scores(Q, gq, hd, kp, sc, one.data(), zero.data(), half, r); for (int h = 0; h < gq; h++) p[size_t(h) * all + i] = r[h];
            }
            for (int h = 0; h < gq; h++) K.softmax(p + size_t(h) * all, n);
            std::memset(o, 0, size_t(gq) * hd * 4); for (int i = 0; i < n; i += 64) K.kv_accum(&vp[i], &vv[i], std::min(64, n - i), p + i, all, gq, hd, o);
        } });
        m_.mm(y.o, c.data(), D, B, a.data(), D); conv(a.data(), dyn.data(), y.abase, 1, B, b.data());
        for (int t = 0; t < B; t++) { K.add_scaled(&x[size_t(t) * D], &b[size_t(t) * D], 1, D); K.rms_norm(&x[size_t(t) * D], y.fn, D, eps_, &a[size_t(t) * D]); }
        m_.mm(y.fconv, a.data(), D, B, dyn.data(), D / 4); conv(a.data(), dyn.data(), y.fbase, 0, B, b.data());
        m_.quantize_all(b.data(), D, B, D, Model::draft_scratch()); m_.mm_ready(y.gate, m_.qin_.data(), B, gate.data(), ff_); m_.mm_ready(y.up, m_.qin_.data(), B, up.data(), ff_);
        for (int t = 0; t < B; t++) K.silu_mul(&gate[size_t(t) * ff_], &up[size_t(t) * ff_], ff_);
        m_.mm(y.down, gate.data(), ff_, B, a.data(), D); conv(a.data(), dyn.data(), y.fbase, 1, B, b.data());
        for (int t = 0; t < B; t++) K.add_scaled(&x[size_t(t) * D], &b[size_t(t) * D], 1, D);
    }
    for (int t = 0; t < B; t++) K.rms_norm(&x[size_t(t) * D], out_norm_, D, eps_, &a[size_t(t) * D]);

    // Candidates per position, then a walk that also scores how well neighbours fit together.
    const int V = m_.head_.nr; std::vector<float> lg(size_t(B - 1) * V), w(size_t(B) * sel_hidden_.nr), prev(rank_), next(rank_); m_.mm(m_.head_, &a[D], D, B - 1, lg.data(), V); m_.mm(sel_hidden_, a.data(), D, B, w.data(), sel_hidden_.nr);
    std::vector<std::vector<std::pair<float, int>>> cand(B);
    pool.dynamic(B - 1, 1, [&](int from, int to) { for (int t = from; t < to; t++) {
        const float* z = &lg[size_t(t) * V]; auto& h = cand[t + 1]; auto more = std::greater<std::pair<float, int>>(); 
        for (int i = 0; i < m_.c.vocab; i++) { if ((int)h.size() == top_ && z[i] <= h.front().first) continue; h.push_back({z[i], i}); std::push_heap(h.begin(), h.end(), more); if ((int)h.size() > top_) { std::pop_heap(h.begin(), h.end(), more); h.pop_back(); } }
        std::sort(h.begin(), h.end(), more);
    } });
    std::vector<int> out; int last = anchor; double sure = 1; const size_t pb = prev_.size() / m_.c.vocab, nb = next_.size() / m_.c.vocab;
    for (int t = 1; t < B; t++) {
        dequant_row(prev_type_, prev_.data() + size_t(last) * pb, prev.data(), rank_); for (int i = 0; i < rank_; i++) prev[i] *= w[size_t(t) * sel_hidden_.nr + i];
        std::vector<double> z; for (auto& [u, id] : cand[t]) { dequant_row(next_type_, next_.data() + size_t(id) * nb, next.data(), rank_); double d = u; for (int i = 0; i < rank_; i++) d += prev[i] * next[i]; z.push_back(d); }
        const size_t best = size_t(std::max_element(z.begin(), z.end()) - z.begin()); double sum = 0; for (double d : z) sum += std::exp(d - z[best]);
        sure /= sum; if (sure < p_min) break;
        out.push_back(last = cand[t][best].second);
    }
    return out;
}

}  // namespace mk
