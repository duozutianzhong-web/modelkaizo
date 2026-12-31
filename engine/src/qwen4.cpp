#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <numeric>
#include <stdexcept>
#include <utility>

#include "qwen4.h"

namespace mk {

Qwen4::Qwen4(const Options& o) : BlockModel(o) {
    form_ = {0x3553534b4dull, 0x3453534b4dull, 0x3353534b4dull};  // "MKSS5", "MKSS4", "MKSS3"
    auto& d = ws->dir; name = d.text("name").empty() ? "Qwen4" : d.text("name"); auto I = [&](const char* k) { return d.count(k); };
    c.dim = I("embedding_length"); c.layers = I("layers");
    c.streams = I("hyper_connection.count"); c.lowrank = I("hyper_connection.low_rank");
    c.heads = I("attention.head_count"); c.kv_heads = I("attention.head_count_kv"); c.head_dim = I("attention.key_length"); c.rot = I("rope.dimension_count") / 2;
    c.ix_heads = I("attention.indexer.head_count"); c.ix_dim = I("attention.indexer.key_length"); c.ix_budget = I("attention.indexer.top_k");
    c.lin_k_heads = I("ssm.group_count"); c.lin_v_heads = I("ssm.time_step_rank"); c.lin_dim = I("ssm.state_size"); c.lin_conv = I("ssm.conv_kernel");
    c.experts = I("expert_count"); c.top_k = I("expert_used_count"); c.ff = I("expert_feed_forward_length");
    c.ple_layer = (int)d.i("ple.layers"); c.ngram = I("ple.ngram_size"); c.ngram_heads = I("ple.heads_per_ngram") * (c.ngram - 1); c.ple_dim = d.ngram.dim * c.ngram_heads;
    c.ple_eos = d.i("ple.eos_token_id"); c.eps = (float)d.real("attention.layer_norm_rms_epsilon"); c.rope_theta = d.real("rope.freq_base");
    ple_mul_ = d.list("ple.layer_multipliers"); ple_off_ = d.list("ple.head_offsets"); ple_size_ = d.list("ple.head_vocab_sizes");
    auto& rec = d.list("attention.recurrent_layers"); auto& ratio = d.list("attention.compress_ratios");
    c.block = 0; if ((int)std::min(rec.size(), ratio.size()) < c.layers) throw std::runtime_error("unsupported model shape");
    for (int l = 0; l < c.layers; l++) { c.linear.push_back(rec[l] != 0); if (!rec[l]) c.block = (int)ratio[l]; }
    if (c.block != 4 || c.streams != 4 || c.lin_conv != 4 || c.kv_heads != 2 || c.head_dim != 256 || c.rot != 32 || c.heads % 2 || c.heads > 32 || c.ix_dim != 128 || c.ix_budget < 4 || c.lin_dim % 64 || c.lin_dim > 128 || c.dim % 16 || c.top_k > c.experts
        || c.ngram < 2 || c.ngram > 8 || c.ple_layer < 0 || c.ple_layer >= c.layers || (int)ple_mul_.size() < c.ngram || (int)std::min(ple_off_.size(), ple_size_.size()) < c.ngram_heads) throw std::runtime_error("unsupported model shape");
    if (!d.ngram.rows) throw std::runtime_error("the model lacks per_layer_token_embd.weight, which may be in a file of its own");
    for (int h = 0; h < c.ngram_heads; h++) if (ple_size_[h] < 1 || ple_off_[h] < 0 || uint64_t(ple_off_[h]) + uint64_t(ple_size_[h]) > d.ngram.rows) throw std::runtime_error("unsupported model shape");

    auto planes = [&](const std::string& n) -> const float* {  // [channel][4] -> four planes, in place
        float* p = const_cast<float*>(ws->vec(n)); const int ch = int(ws->vec_len(n) / 4); const std::vector<float> w(p, p + size_t(ch) * 4);
        for (int i = 0; i < ch; i++) for (int k = 0; k < 4; k++) p[size_t(k) * ch + i] = w[i * 4 + k];
        return p;
    };
    ahead_ = o.draft && ws->dir.mats.count("blk." + std::to_string(c.layers) + ".nextn.eh_proj.weight"); if (ahead_) c.linear.push_back(0);
    ix_ = {c.ix_heads, c.ix_dim, c.ix_budget / 4, c.ix_dim}; rule_ = {c.dim, c.experts, c.top_k, c.ff};
    check_shapes(); open_weights(uint64_t(160) << 20, (uint64_t(128) << 20) + uint64_t(opt.max_batch) * 80000, c.layers + ahead_);
    int nl = 0, na = 0; gates_.resize(c.linear.size());
    for (int l = 0; l < (int)c.linear.size(); l++) {
        Layer y{}; const std::string b = "blk." + std::to_string(l) + ".";
        auto M = [&](const char* n) { return ws->mat(b + n + ".weight"); };
        auto V = [&](const std::string& n) { return ws->vec(b + n); };
        y.attn_mix = {V("hc_attn_norm.weight"), M("hc_attn_down_inject"), M("hc_attn_up")};
        y.ffn_mix = {V("hc_ffn_norm.weight"), M("hc_ffn_down_inject"), M("hc_ffn_up")};
        lin_index_.push_back(nl); attn_index_.push_back(na);
        if (c.linear[l]) {
            nl++; y.qkvz = M("attn_qkv_gate"); y.ba = M("ssm_beta_alpha"); y.out = M("ssm_out");
            y.a = V("ssm_a"); y.dt = V("ssm_dt.bias"); y.norm = V("ssm_norm.weight"); y.conv = planes(b + "ssm_conv1d.weight");
        } else {
            na++; y.q = M("attn_q"); y.k = M("attn_k"); y.v = M("attn_v"); y.o = M("attn_output"); y.ixq = M("indexer.q_proj"); y.ixk = M("indexer.k_proj");
            y.qn = V("attn_q_norm.weight"); y.kn = V("attn_k_norm.weight"); y.ixqn = V("indexer.q_norm.weight"); y.ixkn = V("indexer.k_norm.weight");
        }
        y.moe.router = M("ffn_gate_inp"); y.moe.sg = M("ffn_gate_shexp"); y.moe.su = M("ffn_up_shexp"); y.moe.sd = M("ffn_down_shexp"); y.moe.sgate = V("ffn_gate_inp_shexp.weight");
        L_.push_back(std::move(y));
    }
    head_mix_ = {ws->vec("output_hc_norm.weight"), ws->mat("output_hc_down.weight"), ws->mat("output_hc_up.weight")};
    head_ = ws->mat("output.weight");
    if (ahead_) { const std::string b = "blk." + std::to_string(c.layers) + ".nextn."; ahead_in_ = ws->mat(b + "eh_proj.weight"); ahead_en_ = ws->vec(b + "enorm.weight"); ahead_hn_ = ws->vec(b + "hnorm.weight"); ahead_mix_ = {ws->vec(b + "hc_head_norm.weight"), ws->mat(b + "hc_head_down.weight"), ws->mat(b + "hc_head_up.weight")}; }
    const std::string pb = "blk." + std::to_string(c.ple_layer) + ".ple_";
    ple_key_ = ws->mat(pb + "key.weight"); ple_value_ = ws->mat(pb + "value.weight"); ple_conv_ = planes(pb + "conv1d.weight");
    ple_nk_ = ws->vec(pb + "norm_key.weight"); ple_nq_ = ws->vec(pb + "norm_query.weight"); ple_nc_ = ws->vec(pb + "norm_conv.weight");

    rope_lo_.resize(1024 * 2 * c.rot); rope_hi_.resize(2048 * 2 * c.rot);
    for (int i = 0; i < c.rot; i++) {
        const double f = (double)(float)(1.0 / std::pow(c.rope_theta, 2.0 * i / (2 * c.rot)));
        for (int p = 0; p < 1024; p++) { rope_lo_[(p * 2) * c.rot + i] = (float)std::cos(p * f); rope_lo_[(p * 2 + 1) * c.rot + i] = (float)std::sin(p * f); }
        for (int p = 0; p < 2048; p++) { rope_hi_[(p * 2) * c.rot + i] = (float)std::cos(p * 1024.0 * f); rope_hi_[(p * 2 + 1) * c.rot + i] = (float)std::sin(p * 1024.0 * f); }
    }
    settle_on_card();
}

void Qwen4::check_shapes() const {
    const auto& d = ws->dir; const int D = c.dim, S = c.streams, W = D * S, R = c.lowrank, conv = (2 * c.lin_k_heads + c.lin_v_heads) * c.lin_dim, val = c.lin_v_heads * c.lin_dim, H = c.heads * c.head_dim, G = c.kv_heads * c.head_dim, xd = c.ix_dim, hd = c.head_dim;
    for (int l = 0; l < (int)c.linear.size(); l++) {
        const std::string b = "blk." + std::to_string(l) + "."; const int F = d.rows(b + "ffn_up_shexp.weight");
        d.check(b, {{"hc_attn_norm.weight", W}, {"hc_attn_down_inject.weight", R + S, W}, {"hc_attn_up.weight", W, R}, {"hc_ffn_norm.weight", W}, {"hc_ffn_down_inject.weight", R + S, W}, {"hc_ffn_up.weight", W, R},
            {"ffn_gate_inp.weight", c.experts, D}, {"ffn_gate_shexp.weight", F, D}, {"ffn_up_shexp.weight", F, D}, {"ffn_down_shexp.weight", D, F}, {"ffn_gate_inp_shexp.weight", D}});
        if (c.linear[l]) d.check(b, {{"attn_qkv_gate.weight", conv + val, D}, {"ssm_beta_alpha.weight", 2 * c.lin_v_heads, D}, {"ssm_out.weight", D, val}, {"ssm_a", c.lin_v_heads}, {"ssm_dt.bias", c.lin_v_heads}, {"ssm_norm.weight", c.lin_dim}, {"ssm_conv1d.weight", 4 * conv}});
        else d.check(b, {{"attn_q.weight", 2 * H, D}, {"attn_k.weight", G, D}, {"attn_v.weight", G, D}, {"attn_output.weight", D, H}, {"indexer.q_proj.weight", c.ix_heads * xd, D}, {"indexer.k_proj.weight", xd, D},
            {"attn_q_norm.weight", hd}, {"attn_k_norm.weight", hd}, {"indexer.q_norm.weight", xd}, {"indexer.k_norm.weight", xd}});
        d.check_experts(l, D, c.ff);
    }
    d.check("", {{"output_hc_norm.weight", W}, {"output_hc_down.weight", R, W}, {"output_hc_up.weight", W, R}, {"output.weight", d.rows("output.weight"), D}});
    d.check("blk." + std::to_string(c.ple_layer) + ".ple_", {{"key.weight", W, c.ple_dim}, {"value.weight", D, c.ple_dim}, {"conv1d.weight", 4 * W}, {"norm_key.weight", W}, {"norm_query.weight", W}, {"norm_conv.weight", W}});
    d.check("blk." + std::to_string(c.layers) + ".nextn.", {{"eh_proj.weight", D, 2 * D}, {"enorm.weight", D}, {"hnorm.weight", W}, {"hc_head_norm.weight", W}, {"hc_head_down.weight", R, W}, {"hc_head_up.weight", W, R}});
}

uint64_t Qwen4::state_bytes() const {
    const int na = (int)std::count(c.linear.begin(), c.linear.end(), 0), nl = (int)c.linear.size() - na;
    return block_bytes(na) + uint64_t(nl) * (uint64_t(c.lin_v_heads) * c.lin_dim * c.lin_dim * 4 + (uint64_t(3) << 19));
}
std::unique_ptr<State> Qwen4::new_state(const std::string& kv_path, const Vault& v) {
    auto s = std::make_unique<Qwen4State>(); const size_t conv = size_t(2 * c.lin_k_heads + c.lin_v_heads) * c.lin_dim; const int na = (int)std::count(c.linear.begin(), c.linear.end(), 0);
    init_blocks(*s, na, kv_path, v);
    for (size_t l = 0; l < c.linear.size() - na; l++) {
        Qwen4State::Linear x; x.S.reset(size_t(c.lin_v_heads) * c.lin_dim * c.lin_dim * 4); touch(x.S); x.conv.reset((3 + kUndo) * conv * 4);
        x.k.reset(size_t(c.lin_k_heads) * 2 * kGroup * c.lin_dim * 4); x.delta.reset(size_t(c.lin_v_heads) * 2 * kGroup * c.lin_dim * 4);
        x.decay.assign(size_t(c.lin_v_heads) * 2 * kGroup, 1); s->lin.push_back(std::move(x));
    }
    s->ple.reset((9 + kUndo) * size_t(c.dim) * c.streams * 4);
    if (ahead_) { s->ahead = std::make_unique<Ahead>(); auto& a = *s->ahead; const size_t W = size_t(c.dim) * c.streams * 4; a.h.reset((kUndo + 2) * W); a.res.reset(W); a.kv.reset(size_t(kUndo / 4 + 1) * KvStore::kBlock); }
    return s;
}

void Qwen4::turn(int64_t pos, float* cs, float* sn) const {
    const float* a = &rope_hi_[size_t(pos >> 10) * 2 * c.rot]; const float* b = &rope_lo_[size_t(pos & 1023) * 2 * c.rot];
    K.rope_angles(a, a + c.rot, b, b + c.rot, c.rot, cs, sn);
}
// Rows and columns of which nothing is left do not count, as with dropped blocks: so time never gets ahead of the count.
void Qwen4::locate(const Qwen4State& s) {
    spans_.clear(); int64_t lag = 0;  // how far time is behind the count
    for (auto& p : s.pictures) {
        const int64_t end = p.first + int64_t(p.cols) * p.rows; Span x{-1, 0, 0, {}}; std::vector<int> row(p.rows, -1), col(p.cols, -1);
        for (auto i = std::lower_bound(s.slots.begin(), s.slots.end(), p.first / 4, [&](int slot, int64_t b) { return s.origin[slot] < b; }); i != s.slots.end() && int64_t(s.origin[*i]) * 4 < end; ++i) for (int r = 0; r < 4; r++) {
            const int64_t t = int64_t(s.origin[*i]) * 4 + r; if (t < p.first || t >= end) continue;
            if (x.from < 0) { x.from = (i - s.slots.begin()) * 4 + r; x.time = x.from - lag; }
            const int at = int(t - p.first); x.cell.push_back({at / p.cols, at % p.cols}); row[at / p.cols] = col[at % p.cols] = 0;
        }
        if (x.from < 0) continue;
        int rows = 0, cols = 0; for (int& r : row) if (!r) r = rows++;
        for (int& r : col) if (!r) r = cols++;
        for (auto& [r, k] : x.cell) { r = row[r]; k = col[k]; }
        x.size = std::max(rows, cols); lag += (int64_t)x.cell.size() - x.size; spans_.push_back(std::move(x));
    }
}
void Qwen4::rope(int64_t count, float* cs, float* sn) const {
    auto i = std::upper_bound(spans_.begin(), spans_.end(), count, [](int64_t n, const Span& x) { return n < x.from; }); if (i == spans_.begin()) return turn(count, cs, sn);
    const Span& x = *--i; const int64_t in = count - x.from; if (in >= (int64_t)x.cell.size()) return turn(in - (int64_t)x.cell.size() + x.time + x.size, cs, sn);
    const auto [row, col] = x.cell[size_t(in)]; alignas(64) float a[2][2][32]; turn(x.time, cs, sn); turn(x.time + row, a[0][0], a[0][1]); turn(x.time + col, a[1][0], a[1][1]);
    for (int k = 0; k < c.rot; k++) if (k % 3) { cs[k] = a[k % 3 - 1][0][k]; sn[k] = a[k % 3 - 1][1][k]; }  // time, row and column take turns
}


// What the mix before the experts would give now, with the gates of the latest tokens instead of its own: nearly as good and nearly free.
void Qwen4::mix_guess(int layer, float* res, int n, float* cur, const Sum& add) {
    const int D = c.dim, S = c.streams, W = D * S; const float *w = L_[layer].ffn_mix.norm, *g = gates_[layer].data(); if (gates_[layer].empty()) return mix(L_[layer].ffn_mix, res, n, cur, nullptr, nullptr, add);
    float* xn = scratch(S_XN, size_t(n) * W);
    pool.steps(nullptr,
        pool.step(n * S, n * S, [&](int a, int e) { for (; a < e; a++) { take_up(res, add, a); K.rms_norm(res + size_t(a) * D, w + a % S * D, D, c.eps, xn + size_t(a) * D); } }),
        pool.step(n, n, [&](int a, int e) { for (; a < e; a++) K.gate_mean(xn + size_t(a) * W, g, S, D, cur + size_t(a) * D); }));
}
// usual: follows the gates over time. add: goes into the streams first. own: what the calling thread does while the others begin.
void Qwen4::mix(const Mix& m, float* res, int n, float* cur, float* inject, std::vector<float>* usual, const Sum& add, const std::function<void()>& own) {
    const int D = c.dim, S = c.streams, W = D * S, rd = m.down.nr, need = c.lowrank % kRows ? m.down.groups() : c.lowrank / kRows; const float r = 1.0f / S;
    float *xn = scratch(S_XN, size_t(n) * W), *lo = scratch(S_LO, size_t(n) * rd), *g = scratch(S_GATE, size_t(n) * W);
    const Inputs wide = places(m.down, xn, W, n, S_Q), low = places(m.up, lo, rd, n, S_QLO);
    pool.steps(own,
        pool.step(n * S, n * S, [&](int a, int e) { for (; a < e; a++) {
            const int t = a / S, s = a % S; take_up(res, add, a); K.rms_norm(res + size_t(a) * D, m.norm + s * D, D, c.eps, xn + size_t(a) * D); fill(wide, t, s * D, (s + 1) * D);
        } }),
        products(wide, Product{&m.down, lo, size_t(rd), 0, need}),
        pool.step(n, n, [&](int a, int e) { for (; a < e; a++) {
            float* p = lo + size_t(a) * rd; for (int i = 0; i < c.lowrank; i++) p[i] *= r;
            K.silu(p, c.lowrank); fill(low, a, 0, low.nc - low.pad);
        } }),
        products(low, Product{&m.down, lo, size_t(rd), inject ? need : m.down.groups(), INT_MAX, &wide}, Product{&m.up, g, size_t(W)}),  // the rows of `down` for inject can wait until here, which makes even shares
        pool.step(n + (usual != nullptr), n + 1, [&](int a, int e) { for (; a < e; a++) {
            if (a < n && inject) for (int s = 0; s < S; s++) inject[a * S + s] = 2 * one_sigmoid(K, lo[size_t(a) * rd + c.lowrank + s] * r);
            if (a < n) { K.gate_mean(xn + size_t(a) * W, g + size_t(a) * W, S, D, cur + size_t(a) * D); continue; }
            if (usual->empty()) usual->assign(g, g + W); else for (int i = 0; i < W; i++) (*usual)[i] += 0.1f * (g[i] - (*usual)[i]);
        } }));
}
void Qwen4::add_streams(float* res, const Sum& add, int n) { pool.split(n * c.streams, [&](int a, int e) { for (; a < e; a++) take_up(res, add, a); }); }

void Qwen4::linear(Qwen4State& st, int il, int64_t P, const float* x, int n, float* y) {
    const Layer& L = L_[il]; auto& s = st.lin[lin_index_[il]];
    const int d = c.lin_dim, kh = c.lin_k_heads, vh = c.lin_v_heads, conv = (2 * kh + vh) * d, val = vh * d, wide = conv + val, B = L.ba.nr;
    float *qz = scratch(S_QKVZ, size_t(n) * wide), *ba = scratch(S_BA, size_t(n) * B), *mixd = scratch(S_QKV, size_t(n) * conv);
    const int had = int(P % kGroup), all = had + n;  // k, delta and decay rows start at the group's first token
    float *kb = scratch(S_K, size_t(all) * kh * d), *qb = scratch(S_QH, size_t(n) * kh * d), *vb = scratch(S_V, size_t(n) * val);
    float *db = scratch(S_DELTA, size_t(all) * val), *ob = scratch(S_OUT, size_t(n) * val), *lo = scratch(S_LIN, size_t(n) * val);
    float* hist = s.conv.as<float>(); const float* w[4]; for (int k = 0; k < 4; k++) w[k] = L.conv + size_t(k) * conv;
    auto row = [&](int t) -> const float* { return t < 0 ? hist + size_t(3 + t) * conv : qz + size_t(t) * wide; };
    const int parts = n <= pool.size() ? 8 : 1, cw = conv / parts;  // few tokens are split by channels
    const float qs = 1.0f / std::sqrt((float)d); const int64_t g0 = P / kGroup, g1 = (P + n - 1) / kGroup; const size_t two = size_t(2) * kGroup;
    // The rows of new tokens to keep, those of the last two groups: copy(kept row, row, how many).
    auto fresh = [&](auto&& copy) { for (int64_t g = std::max(g0, g1 - 1); g <= g1; g++) { const size_t r = g == g0 ? had : size_t(g - g0) * kGroup, e = std::min<size_t>(all, size_t(g - g0 + 1) * kGroup); copy(size_t(g & 1) * kGroup + r % kGroup, r, e - r); } };
    const Inputs in = places(x, c.dim, n, L.qkvz.nc, L.qkvz.pad, S_Q), last = places(L.out, lo, val, n, S_QLO); const int cuts = n * slices(in);
    const auto settled = pool.step(cuts + 1, cuts + 1, [&](int a, int e) { if (e > cuts) { settle(s, 0); e--; } fill_slices(in, a, e); });
    const auto convolve = pool.step(n * parts, n * parts, [&](int a, int e) { for (; a < e; a++) {
        const int t = a / parts, o = (a % parts) * cw; const float *h[4], *ww[4];
        for (int k = 0; k < 4; k++) { h[k] = row(t - 3 + k) + o; ww[k] = w[k] + o; }
        K.conv4_silu(h, ww, cw, mixd + size_t(t) * conv + o);
    } });
    const auto norms = pool.step(kh + 1, kh + 1, [&](int a, int e) { for (int h = a; h < e; h++) {
        if (h == kh) {  // keep the last inputs, enough to step back by up to kUndo tokens
            const int keep = std::min(n, kUndo); s.held = keep;
            for (int i = 0; i < 3 + keep; i++) { const float* r = row(n - keep - 3 + i); if (r != hist + size_t(i) * conv) std::memcpy(hist + size_t(i) * conv, r, conv * 4); }
            continue;
        }
        std::memcpy(kb + size_t(h) * all * d, s.k.as<float>() + (h * two + (g0 & 1) * kGroup) * d, size_t(had) * d * 4);
        for (int t = 0; t < n; t++) {
            const float* p = mixd + size_t(t) * conv + h * d;
            K.l2_norm(p, d, 1e-6f, qs, qb + (size_t(h) * n + t) * d); K.l2_norm(p + kh * d, d, 1e-6f, 1.0f, kb + (size_t(h) * all + had + t) * d);
        }
    } });
    const auto rule = pool.step(vh, 1, [&](int from, int to) { for (int h = from; h < to; h++) {
        const int k = h % kh; alignas(64) float tmp[2 * kGroup * 128], part[128 * 128]; float dec[kChunk + kGroup], beta[kChunk];
        float *kr = kb + size_t(k) * all * d, *dr = db + size_t(h) * all * d, *old_d = s.delta.as<float>() + h * two * d, *old_c = &s.decay[h * two]; fold(s, h, P);
        std::memcpy(dr, old_d + (g0 & 1) * kGroup * d, size_t(had) * d * 4); std::memcpy(dec, old_c + (g0 & 1) * kGroup, had * 4);
        for (int t = 0; t < n; t++) {
            std::memcpy(vb + (size_t(h) * n + t) * d, mixd + size_t(t) * conv + (2 * kh + h) * d, d * 4);
            const float* p = ba + size_t(t) * B; beta[t] = one_sigmoid(K, p[h]); dec[had + t] = K.card ? card_decay(p[vh + h] + L.dt[h], L.a[h]) : std::exp(L.a[h] * std::log1p(std::exp(p[vh + h] + L.dt[h])));
        }
        float* S = s.S.as<float>() + size_t(h) * d * d;
        for (int t = 0; t < n;) {
            const int64_t g = (P + t) / kGroup; const int done = int((P + t) % kGroup), m = std::min(kGroup - done, n - t), r0 = int(g - g0) * kGroup;
            if (g > g0) {  // the latest group may be undone: what comes before it is only for this pass
                const size_t w = size_t(r0) - kGroup; float* to = g < g1 ? S : part; K.gdn_fold(S, to, d, d, kr + w * d, dr + w * d, dec + w); S = to;
            }
            GdnHead a; a.S = S; a.dk = a.dv = d; a.done = done; a.n = m; a.k = kr + size_t(r0) * d; a.decay = dec + r0; a.delta = dr + size_t(r0) * d;
            a.q = qb + (size_t(k) * n + t) * d; a.v = vb + (size_t(h) * n + t) * d; a.beta = beta + t; a.out = ob + (size_t(h) * n + t) * d; a.tmp = tmp; K.gdn(a); t += m;
        }
        fresh([&](size_t to, size_t from, size_t m) { std::memcpy(old_d + to * d, dr + from * d, m * d * 4); std::memcpy(old_c + to, dec + from, m * 4); });
        for (int t = 0; t < n; t++) {
            float* o = lo + size_t(t) * val + h * d; K.rms_norm(ob + (size_t(h) * n + t) * d, L.norm, d, c.eps, o); K.sigmoid_mul(o, qz + size_t(t) * wide + conv + h * d, d); fill(last, t, h * d, (h + 1) * d);
        }
    } });
    pool.steps(nullptr, settled, products(in, Product{&L.qkvz, qz, size_t(wide)}, Product{&L.ba, ba, size_t(B)}), convolve, norms, rule, products(last, Product{&L.out, y, size_t(c.dim)}));
    fresh([&](size_t to, size_t from, size_t m) { for (int h = 0; h < kh; h++) std::memcpy(s.k.as<float>() + (h * two + to) * d, kb + (size_t(h) * all + from) * d, m * d * 4); });
    s.base = std::max(g0, g1 - 1);
}

static void rotate(float* f, const float* cs, const float* sn, int n) { for (int i = 0; i < n; i++) { float a = f[i], b = f[i + n]; f[i] = a * cs[i] - b * sn[i]; f[i + n] = b * cs[i] + a * sn[i]; } }
void Qwen4::place(float* key, int64_t block) const { alignas(64) float cs[32], sn[32]; rope(block * 4, cs, sn); rotate(key, cs, sn, c.rot); }

// Block layout: 4 tokens x 2 heads x 256 int8 keys, then the same for values; keys are stored before rotation.
// Stores the keys, values and index keys of n new tokens with the inputs x. In the same region come more products of these inputs
// and then each(token, i) for i < `extra`.
template <class Each, class... More> void Qwen4::remember(Qwen4State& st, int il, int64_t P, const float* x, int n, const int8_t** at, std::vector<int8_t*>& fresh, int extra, const Each& each, const More&... more) {
    const int al = attn_index_[il]; const Layer& L = L_[il]; auto& s = st.attn[al]; const int hd = c.head_dim, G = c.kv_heads, xd = c.ix_dim, per = 1 + extra;
    float *k = scratch(S_ATTN_K, size_t(n) * G * hd), *v = scratch(S_ATTN_V, size_t(n) * G * hd), *ik = scratch(S_IXK, size_t(n) * xd);
    open_blocks(st, al, P, n, at, fresh); const int64_t b0 = P / 4; uint16_t* ks = s.scale.as<uint16_t>(); const size_t ring = 2 * kChunk; const Inputs in = places(x, c.dim, n, c.dim, 0, S_Q);
    pool.steps(nullptr, filling(in), products(in, more..., Product{&L.k, k, size_t(G) * hd}, Product{&L.v, v, size_t(G) * hd}, Product{&L.ixk, ik, size_t(xd)}), pool.step(n * per, n * per, [&](int a, int e) { for (; a < e; a++) {
        const int t = a / per; if (a % per) { each(t, a % per - 1); continue; }
        const int64_t p = P + t, b = p / 4; const int r = int(p & 3); alignas(64) float nk[256]; int8_t* d = fresh[b - b0]; uint16_t* sc = ks + size_t(st.slots[b]) * 16;
        for (int g = 0; g < G; g++) {
            K.rms_norm(k + (size_t(t) * G + g) * hd, L.kn, hd, c.eps, nk); sc[r * 2 + g] = quantize8(nk, hd, d + (r * 2 + g) * 256);
            sc[8 + r * 2 + g] = quantize8(v + (size_t(t) * G + g) * hd, hd, d + 2048 + (r * 2 + g) * 256);
        }
        std::memcpy(&s.raw[size_t(p % ring) * xd], ik + size_t(t) * xd, xd * 4);
    } }));
    close_blocks(st, al, P, n, [&](int64_t b, float* m) { for (int j = 0; j < 4; j++) K.add_scaled(m, &s.raw[size_t((b * 4 + j) % ring) * xd], 0.25f, xd); K.rms_norm(m, L.ixkn, xd, c.eps, m); });
}
void Qwen4::remember(Qwen4State& st, int il, int64_t P, const float* x, int n, const int8_t** at, std::vector<int8_t*>& fresh) { remember(st, il, P, x, n, at, fresh, 0, [](int, int) {}); }
void Qwen4::query(const Layer& L, int64_t pos, const float* q, float* qh) const {  // q: [head][query, gate]
    const int hd = c.head_dim; const float scale = 1.0f / std::sqrt((float)hd); alignas(64) float cs[32], sn[32]; rope(pos, cs, sn);
    for (int h = 0; h < c.heads; h++) { K.rms_norm(q + size_t(2 * h) * hd, L.qn, hd, c.eps, qh + h * hd); rotate(qh + h * hd, cs, sn, c.rot); for (int i = 0; i < hd; i++) qh[h * hd + i] *= scale; }
}
constexpr int kRowsAtOnce = 16;  // as floats they fit into the L1 cache
static const int8_t* key_row(const Seen& w, int g) { return w.data + (w.r * 2 + g) * 256; }
static const int8_t* value_row(const Seen& w, int g) { return w.data + 2048 + (w.r * 2 + g) * 256; }
void Qwen4::key_scores(const float* qh, const Seen* z, int a, int e, float* p, bool skip_late) const {
    const int hd = c.head_dim, G = c.kv_heads, gq = c.heads / G, most = seen_max(); alignas(64) float turns[kRowsAtOnce][2][32], k[kRowsAtOnce][256]; const float* row[kRowsAtOnce];
    for (int i = a, m; i < e; i += m) {
        if (skip_late && z[i].late) { m = 1; continue; }
        for (m = 0; m < kRowsAtOnce && i + m < e && !(skip_late && z[i + m].late); m++) rope(z[i + m].pos, turns[m][0], turns[m][1]);
        for (int g = 0; g < G; g++) {
            for (int j = 0; j < m; j++) { const Seen& w = z[i + j]; K.kv_floats(key_row(w, g), half_to_float(w.scale[w.r * 2 + g]), turns[j][0], turns[j][1], c.rot, hd, k[j]); row[j] = k[j]; }
            K.kv_scores(qh + size_t(g) * gq * hd, gq, hd, row, m, p + size_t(g) * gq * most + i, most);
        }
    }
}
void Qwen4::value_mix(const Seen* z, int m, float* p, int h0, int nh, float* out) const {
    const int hd = c.head_dim, share = c.heads / c.kv_heads, g = h0 / share, most = seen_max(); alignas(64) float v[kRowsAtOnce][256]; const float* row[kRowsAtOnce];
    if (const int k = share - h0 % share; k < nh) { value_mix(z, m, p, h0, k, out); return value_mix(z, m, p, h0 + k, nh - k, out); }  // one key/value head at a time
    std::memset(out + size_t(h0) * hd, 0, size_t(nh) * hd * 4);
    for (int h = h0; h < h0 + nh; h++) K.softmax(p + size_t(h) * most, m);
    for (int i = 0; i < m; i += kRowsAtOnce) {
        const int w = std::min(kRowsAtOnce, m - i);
        for (int j = 0; j < w; j++) { const Seen& u = z[i + j]; K.kv_floats(value_row(u, g), half_to_float(u.scale[8 + u.r * 2 + g]), nullptr, nullptr, 0, hd, v[j]); row[j] = v[j]; }
        K.kv_accum(row, w, p + size_t(h0) * most + i, most, nh, hd, out + size_t(h0) * hd);
    }
}
// Both for n tokens, a few blocks at a time: what several of them look at is turned into floats once.
void Qwen4::attend(const float* qh, const std::vector<Seen>* z, int n, float* p, float* out) const {
    const int hd = c.head_dim, G = c.kv_heads, gq = c.heads / G, most = seen_max(); const size_t w = size_t(c.heads) * hd, each = size_t(c.heads) * most;
    alignas(64) float turns[kRowsAtOnce][2][32], a[kRowsAtOnce][256]; const Seen* seen[kRowsAtOnce]; const float* row[kTogether][kRowsAtOnce]; int at[kTogether], took[kTogether], rows;
    // The next blocks by age, up to four: seen[] are their tokens, and row[t] those that t looks at, which are the next took[t] of its list.
    auto next = [&] {
        rows = 0; std::fill_n(took, n, 0);
        while (rows <= kRowsAtOnce - 4) {
            const Seen* first = nullptr; for (int t = 0; t < n; t++) if (const int i = at[t] + took[t]; i < (int)z[t].size() && (!first || z[t][i].pos < first->pos)) first = &z[t][i];
            if (!first) break;
            int most_rows = 0;
            for (int t = 0; t < n; t++) {
                int k = 0; for (int i = at[t] + took[t]; i + k < (int)z[t].size() && z[t][i + k].slot == first->slot; k++) { row[t][took[t] + k] = a[rows + k]; seen[rows + k] = &z[t][i + k]; }
                took[t] += k; most_rows = std::max(most_rows, k);
            }
            rows += most_rows;
        }
        return rows > 0;
    };
    std::fill_n(at, n, 0);
    while (next()) {
        for (int j = 0; j < rows; j++) rope(seen[j]->pos, turns[j][0], turns[j][1]);
        for (int g = 0; g < G; g++) {
            for (int j = 0; j < rows; j++) { const Seen& u = *seen[j]; K.kv_floats(key_row(u, g), half_to_float(u.scale[u.r * 2 + g]), turns[j][0], turns[j][1], c.rot, hd, a[j]); }
            for (int t = 0; t < n; t++) if (took[t]) K.kv_scores(qh + t * w + size_t(g) * gq * hd, gq, hd, row[t], took[t], p + t * each + size_t(g) * gq * most + at[t], most);
        }
        for (int t = 0; t < n; t++) at[t] += took[t];
    }
    std::memset(out, 0, n * w * 4); for (int t = 0; t < n; t++) for (int h = 0; h < c.heads; h++) K.softmax(p + t * each + size_t(h) * most, (int)z[t].size());
    std::fill_n(at, n, 0);
    while (next()) {
        for (int g = 0; g < G; g++) {
            for (int j = 0; j < rows; j++) { const Seen& u = *seen[j]; K.kv_floats(value_row(u, g), half_to_float(u.scale[8 + u.r * 2 + g]), nullptr, nullptr, 0, hd, a[j]); }
            for (int t = 0; t < n; t++) if (took[t]) K.kv_accum(row[t], took[t], p + t * each + size_t(g) * gq * most + at[t], most, gq, hd, out + t * w + size_t(g) * gq * hd);
        }
        for (int t = 0; t < n; t++) at[t] += took[t];
    }
}
// qh: the tokens' queries from query(), [token][head][dim]
BlockModel::Look Qwen4::looker(const float* qh, float* o) const {
    const size_t w = size_t(c.heads) * c.head_dim;
    return {c.heads, [=, this](int t, const Seen* z, int a, int e, float* p, bool skip) { key_scores(qh + t * w, z, a, e, p, skip); }, [=, this](int t, const Seen* z, int m, float* p, int h0, int nh) { value_mix(z, m, p, h0, nh, o + t * w); },
        [=, this](int t, const std::vector<Seen>* z, int n, float* p) { attend(qh + t * w, z, n, p, o + t * w); }};
}
void Qwen4::index_query(const float* iq, const Layer& L, int64_t pos, int8_t* qi, float* qs) const {
    const int xd = c.ix_dim; alignas(64) float cs[32], sn[32], f[128]; rope(pos, cs, sn);
    for (int h = 0; h < c.ix_heads; h++) { K.rms_norm(iq + size_t(h) * xd, L.ixqn, xd, c.eps, f); rotate(f, cs, sn, c.rot); qs[h] = half_to_float(quantize8(f, xd, qi + size_t(h) * xd)); }
}
void Qwen4::attention(Qwen4State& st, int il, int64_t P, const float* x, int n, float* y) {
    const int al = attn_index_[il]; const Layer& L = L_[il]; const int hd = c.head_dim, H = c.heads; const size_t w = size_t(H) * hd, xw = size_t(c.ix_heads) * c.ix_dim;
    float *q = scratch(S_ATTN_Q, n * 2 * w), *iq = scratch(S_IXQ, n * xw), *o = scratch(S_LIN, n * w), *qh = scratch(S_ATTN_QH, n * w);
    static thread_local std::vector<const int8_t*> at; if (at.size() < st.pos.size()) at.resize(st.pos.size());
    static thread_local std::vector<std::vector<int>> picked; if ((int)picked.size() < n) picked.resize(n);
    std::vector<int8_t*> fresh; std::vector<int8_t> qi(n * xw); std::vector<float> qs(size_t(n) * c.ix_heads);
    remember(st, il, P, x, n, at.data(), fresh, 2, [&](int t, int i) { if (i) query(L, P + t, q + t * 2 * w, qh + t * w); else index_query(iq + t * xw, L, P + t, &qi[t * xw], &qs[size_t(t) * c.ix_heads]); },
             Product{&L.q, q, 2 * w}, Product{&L.ixq, iq, xw});
    const double t0 = now_s(); select(st, al, P, qi.data(), qs.data(), n, picked); time.index += now_s() - t0;
    gather(st, al, P, n, picked, fresh, at.data(), looker(qh, o)); const Inputs in = places(L.o, o, w, n, S_Q);
    pool.steps(nullptr, pool.step(n * H, n * H, [&](int a, int e) { for (; a < e; a++) { const int t = a / H, h = a % H; K.sigmoid_mul(o + size_t(a) * hd, q + (size_t(t) * 2 * H + 2 * h + 1) * hd, hd); fill(in, t, h * hd, (h + 1) * hd); } }),
        products(in, Product{&L.o, y, size_t(c.dim)}));
}

// Table rows for each token: hashes of the latest 2 .. ngram tokens.
void Qwen4::ngram_rows(const Qwen4State& st, const int* tokens, int at, int n, std::vector<uint64_t>& rows) const {
    const int per = c.ngram_heads / (c.ngram - 1); const int64_t N = st.len(), P = N + at; rows.resize(size_t(n) * c.ngram_heads);
    auto tk = [&](int64_t p) -> int64_t { return p < 0 ? c.ple_eos : p < N ? st.tokens[p] : tokens[p - N]; };
    for (int t = 0; t < n; t++) {
        int64_t ctx[8]; ctx[0] = tk(P + t); bool cut = false;
        for (int s = 1; s < c.ngram; s++) { int64_t v = cut ? c.ple_eos : tk(P + t - s); cut = cut || v == c.ple_eos; ctx[s] = v; }
        for (int g = 2; g <= c.ngram; g++) {
            uint64_t m = 0; for (int j = 0; j < g; j++) m ^= uint64_t(ctx[j]) * uint64_t(ple_mul_[j]);
            for (int h = (g - 2) * per; h < (g - 1) * per; h++) rows[size_t(t) * c.ngram_heads + h] = m % uint64_t(ple_size_[h]) + uint64_t(ple_off_[h]);
        }
    }
}
// Asks for the rows of a short batch before anything else runs, so that the disk works in the background.
void Qwen4::ngram_start(const Qwen4State& st, const int* tokens, int n) {
    ngram_n_ = 0; for (auto& g : ngram_got_) ws->io().wait(g, 0);  // left over if the previous call failed half-way
    if (n > kUndo) return;
    const auto& T = ws->dir.ngram; ngram_rows(st, tokens, 0, n, ngram_ids_); ngram_raw_.resize(ngram_ids_.size() * T.row_bytes); ngram_got_ = std::vector<std::atomic<int>>(ngram_ids_.size());
    for (size_t i = 0; i < ngram_ids_.size(); i++) ws->io().read(ws->ngram_file(), &ngram_raw_[i * T.row_bytes], T.row_bytes, T.off + ngram_ids_[i] * T.row_bytes, &ngram_got_[i], 1, 2);
    ws->io().flush(); ngram_n_ = n;
}
const float* Qwen4::ngram_embed(const Qwen4State& st, const int* tokens, int at, int n) {
    const int hd = ws->dir.ngram.dim; float* emb = scratch(S_PLE, size_t(n) * c.ple_dim);
    if (ngram_n_ == n && at == 0) {
        for (size_t i = 0; i < ngram_ids_.size(); i++) { ws->io().wait(ngram_got_[i], 0); if (ngram_got_[i].load() != 1) throw std::runtime_error("reading the n-gram table failed"); dequant_row(ws->dir.ngram.type, &ngram_raw_[i * ws->dir.ngram.row_bytes], emb + i * hd, hd); }
        ngram_n_ = 0;
    } else {
        std::vector<uint64_t> rows; ngram_rows(st, tokens, at, n, rows);
        pool.dynamic((int)rows.size(), 4, [&](int a, int e) { ws->read_rows(ws->dir.ngram, ws->ngram_file(), &rows[a], e - a, emb + size_t(a) * hd, hd); });
    }
    return emb;
}
void Qwen4::ple(Qwen4State& st, const int* tokens, int at, int n, float* res) {
    const int D = c.dim, W = D * c.streams; const float* emb = ngram_embed(st, tokens, at, n);
    float *key = scratch(S_PK, size_t(n) * W), *val = scratch(S_PV, size_t(n) * D);
    float *gv = scratch(S_PG, size_t(n) * W), *gn = scratch(S_PN, size_t(n) * W);
    mm(ple_key_, emb, c.ple_dim, n, key, W); mm(ple_value_, emb, c.ple_dim, n, val, D);
    pool.split(n * c.streams, [&](int a, int e) {
        std::vector<float> qn(D);
        for (int i = a; i < e; i++) {
            const int s = i % c.streams, t = i / c.streams; float *k = key + size_t(i) * D, *o = gv + size_t(i) * D;
            K.rms_norm(k, ple_nk_ + s * D, D, c.eps, k); K.rms_norm(res + size_t(i) * D, ple_nq_ + s * D, D, c.eps, qn.data());
            float g = 0; for (int j = 0; j < D; j++) g += k[j] * qn[j];
            g /= std::sqrt((float)D); g = std::copysign(std::sqrt(std::max(std::fabs(g), 1e-6f)), g);
            std::memset(o, 0, D * 4); K.add_scaled(o, val + size_t(t) * D, one_sigmoid(K, g), D); K.rms_norm(o, ple_nc_ + s * D, D, c.eps, gn + size_t(i) * D);
        }
    });
    settle_ple(st, 0); float* hist = st.ple.as<float>(); const int H = 9; const float* w[4]; for (int k = 0; k < 4; k++) w[k] = ple_conv_ + size_t(k) * W;
    auto row = [&](int t) -> const float* { return t < 0 ? hist + size_t(H + t) * W : gn + size_t(t) * W; };
    float* cv = scratch(S_PQ, size_t(n) * W);
    pool.split(n, [&](int a, int e) { for (int t = a; t < e; t++) {
        const float* h[4]; for (int k = 0; k < 4; k++) h[k] = row(t - 3 * (3 - k));
        K.conv4_silu(h, w, W, cv + size_t(t) * W); K.add_scaled(res + size_t(t) * W, gv + size_t(t) * W, 1, W); K.add_scaled(res + size_t(t) * W, cv + size_t(t) * W, 1, W);
    } });
    const int keep = std::min(n, kUndo); std::vector<float> nh(size_t(H + keep) * W);
    for (int i = 0; i < H + keep; i++) std::memcpy(&nh[size_t(i) * W], row(n - keep - H + i), W * 4);
    std::memcpy(hist, nh.data(), nh.size() * 4); st.ple_held = keep;
}

void Qwen4::forward(State& base, const int* tokens, int n, float* logits, int n_logits) {
    auto& s = static_cast<Qwen4State&>(base);
    if (n < 1 || n > opt.max_batch) throw std::runtime_error("bad batch size");
    whole(s); meet(s); const auto busy = ws->pass();
    if (n_logits > std::min(n, kChunk)) throw std::runtime_error("too many logits requested at once");
    for (int t = 0; t < n; t++) if (tokens[t] < 0 || (uint64_t)tokens[t] >= ws->dir.embed.rows) throw std::runtime_error("token id out of range");
    if (!s.fresh.empty()) accept(s, (int)s.fresh.size());
    for (auto& p : s.pictures) if (!p.v && p.first < s.len() + n && p.first + int64_t(p.cols) * p.rows > s.len()) throw std::runtime_error("a picture is missing");
    const bool there = card_pass_ && s.pictures.empty(); if (!there || n <= kUndo) return pass(s, tokens, n, logits, n_logits, there);
    if (wanted(s, n) > (int)s.free_slots.size()) { leave(s); spans_.clear(); make_room(s, wanted(s, n)); }  // for all of them, so that the same blocks go wherever they are read. Without the pictures of another conversation
    const int from = n - n_logits, most = std::max(kUndo, reads_on_card()); int a = 0;  // on the card as much as it takes layer by layer, or in slices of all that can be rejected
    for (int k; a < n; a += k) {
        if (!s.fresh.empty()) accept(s, (int)s.fresh.size());
        const bool here = reading.here(n - a); k = here ? n - a : (n - a) % most ? (n - a) % most : most; if (on_layer && !here) on_layer(double(a) / n);
        const double t = now_s(); pass(s, tokens + a, k, logits + size_t(std::max(0, a - from)) * head_.nr, std::clamp(a + k - from, 0, k), !here); reading.add(here, k, now_s() - t);
    }
    s.early = n - (int)s.fresh.size(); s.fresh.insert(s.fresh.begin(), tokens, tokens + s.early);
}
bool Qwen4::forward_asking(State& base, const int* tokens, int n, float* logits, const std::vector<std::vector<int>>& asides, float* answers) {
    auto& s = static_cast<Qwen4State&>(base); int all = n, longest = 0; for (auto& a : asides) { all += (int)a.size(); longest = std::max(longest, (int)a.size()); if (a.empty()) return false; }
    if (card_pass_ || !s.pictures.empty() || n < 1 || asides.empty() || longest > kUndo || all > opt.max_batch) return false;
    whole(s); meet(s); const auto busy = ws->pass(); if (!s.fresh.empty()) accept(s, (int)s.fresh.size());
    if ((s.mem_len + n + longest + 3) / 4 - (int64_t)s.slots.size() > (int64_t)s.free_slots.size()) return false;  // what an aside drives out of the memory would be gone
    for (int i = 0; i < n; i++) if (tokens[i] < 0 || (uint64_t)tokens[i] >= ws->dir.embed.rows) throw std::runtime_error("token id out of range");
    for (auto& a : asides) for (int x : a) if (x < 0 || (uint64_t)x >= ws->dir.embed.rows) throw std::runtime_error("token id out of range");
    pass(s, tokens, n, logits, 1, false, asides, answers); accept(s, n); return true;
}
// Asides follow the last token one instead of the other. In every layer each of them is taken back before the next, so that they are computed as
// if they came one after the other, but all choose their experts together, and one that several need is read once.
void Qwen4::pass(Qwen4State& s, const int* tokens, int n, float* logits, int n_logits, bool there, const std::vector<std::vector<int>>& asides, float* answers) {
    if (!there || wanted(s, n) > (int)s.free_slots.size()) leave(s);
    const size_t gone = s.evicted.size(); spans_.clear();
    struct Piece { int row, n, at, back; const int* tokens; }; std::vector<Piece> pieces; std::vector<std::vector<int>> with; int N = n, longest = 0;  // at: place after the tokens there were; back: so many are taken back first; tokens: from the first one of the pass on
    for (int a = 0; a < n; a += kChunk) pieces.push_back({a, std::min(kChunk, n - a), a, 0, tokens});
    for (auto& a : asides) { auto& w = with.emplace_back(tokens, tokens + n); w.insert(w.end(), a.begin(), a.end()); pieces.push_back({N, (int)a.size(), n, N > n ? pieces.back().n : 0, nullptr}); N += (int)a.size(); longest = std::max(longest, (int)a.size()); }
    for (size_t i = 0; i < asides.size(); i++) pieces[pieces.size() - asides.size() + i].tokens = with[i].data();
    const int after = asides.empty() ? 0 : pieces.back().n;  // to be taken back at the end of a layer
    Work work(*this, N); add_blocks(s, n + longest); s.batch = n; if (!s.pictures.empty()) { locate(s); if (s.evicted.size() != gone) rebuild_index(s); }  // counts have moved
    const int64_t P = s.mem_len; const int D = c.dim, W = D * c.streams; ngram_start(s, tokens, n);
    if (there) { forward_on_card(s, tokens, n, logits, n_logits); s.fresh.assign(tokens + n - std::min(n, kUndo), tokens + n); for (int t = 0; t < n && n <= kUndo; t++) ws->tick(); return; }  // longer ones: GpuMoe::done()
    double t0 = now_s(); auto lap = [&](double& a) { double t = now_s(); a += t - t0; t0 = t; };
    float *all = scratch(S_RES, size_t(N) * W), *mid = scratch(S_X, size_t(N) * D), *inj = scratch(S_INJ, size_t(N) * c.streams), *y = scratch(S_Y, size_t(N) * D);
    float *cur = scratch(S_CUR, size_t(kChunk) * D), *cinj = scratch(S_BINJ, size_t(kChunk) * c.streams);
    { std::vector<uint64_t> r(tokens, tokens + n); for (auto& a : asides) r.insert(r.end(), a.begin(), a.end());
      ws->read_rows(ws->dir.embed, ws->file(), r.data(), N, all, W);
      for (auto& p : s.pictures) for (int64_t t = std::max(p.first, s.len()), e = std::min(p.first + int64_t(p.cols) * p.rows, s.len() + n); t < e; t++)
          std::memcpy(all + size_t(t - s.len()) * W, p.v + size_t(t - p.first) * D, D * 4);
      for (int t = 0; t < N; t++) for (int k = 1; k < c.streams; k++) std::memcpy(all + size_t(t) * W + k * D, all + size_t(t) * W, D * 4); }
    lap(time.embed);
    for (int l = 0; l < c.layers; l++) {
        enter(l); t0 = now_s(); const bool last = l + 1 == c.layers;
        const int g = std::min(kChunk, N); bool summed = false;  // g: tokens to guess the experts from; summed: that took up what the layer before gave
        for (const Piece& q : pieces) {
            const int a = q.row, m = q.n; float *res = all + size_t(a) * W, *z = y + size_t(a) * D;
            Sum add{l ? z : nullptr, inj + size_t(a) * c.streams}; std::function<void()> ask = [] {};  // add: from the layer before
            if (l == c.ple_layer) { if (l) add_streams(res, add, m); add.y = nullptr; if (q.back) settle_ple(s, q.back); ple(s, q.tokens, q.at, m, res); lap(time.ple); }
            if (summed) add.y = nullptr;
            if (!a && foresee(l, N) && (m == N || l != c.ple_layer)) {
                mix_guess(l, spread(S_SPREAD, all, W, N, g), g, cur, {add.y ? spread(S_SPREAD_Y, y, D, N, g) : nullptr, spread(S_SPREAD_INJ, inj, c.streams, N, g)});
                if (g == N) add.y = nullptr, summed = true;
                ask = expect(rule_, L_[l].moe, l, cur, g, N); lap(time.moe);
            }
            mix(L_[l].attn_mix, res, m, cur, cinj, nullptr, add, ask); lap(time.mix);
            if (c.linear[l]) { if (q.back) settle(s.lin[lin_index_[l]], q.back); linear(s, l, s.len() + q.at, cur, m, z); lap(time.linear); }
            else { if (q.back) step_back(s, attn_index_[l], P + n); attention(s, l, P + q.at, cur, m, z); lap(time.attn); }
            mix(L_[l].ffn_mix, res, m, mid + size_t(a) * D, inj + size_t(a) * c.streams, &gates_[l], {z, cinj}); lap(time.mix);
        }
        if (after) { if (c.linear[l]) settle(s.lin[lin_index_[l]], after); else step_back(s, attn_index_[l], P + n); if (l == c.ple_layer) settle_ple(s, after); }
        moe(rule_, L_[l].moe, l, mid, N, y); if (last) add_streams(all, {y, inj}, N); lap(time.moe);
    }
    if (s.ahead) { ahead_store(s, tokens, P, all, n); lap(time.draft); }
    if (n_logits > 0) {
        mix(head_mix_, all + size_t(n - n_logits) * W, n_logits, cur, nullptr); lap(time.mix);
        words(cur, n_logits, logits); lap(time.head);
    }
    for (size_t i = 0; i < asides.size(); i++) { const auto& q = pieces[pieces.size() - asides.size() + i]; mix(head_mix_, all + size_t(q.row + q.n - 1) * W, 1, cur, nullptr); mm(head_, cur, D, 1, answers + i * head_.nr, head_.nr); lap(time.head); }
    card_sound(); s.fresh.assign(tokens, tokens + n);
    for (int t = 0; t < n; t++) ws->tick();
}

// Drops the last `drop` tokens from the recent history.
void Qwen4::settle(Qwen4State::Linear& l, int drop) const {
    const size_t conv = size_t(2 * c.lin_k_heads + c.lin_v_heads) * c.lin_dim * 4;
    if (l.held) std::memmove(l.conv.p, l.conv.p + size_t(l.held - drop) * conv, 3 * conv);
    l.held = 0;
}
void Qwen4::fold(Qwen4State::Linear& l, int h, int64_t len) const {
    const size_t d = c.lin_dim; float* S = l.S.as<float>() + h * d * d;
    for (int64_t g = l.base; g < len / kGroup; g++) { const size_t o = size_t(g & 1) * kGroup, at = size_t(h) * 2 * kGroup + o; K.gdn_fold(S, S, (int)d, (int)d, l.k.as<float>() + (size_t(h % c.lin_k_heads) * 2 * kGroup + o) * d, l.delta.as<float>() + at * d, &l.decay[at]); }
}
void Qwen4::settle_ple(Qwen4State& s, int drop) const {
    const size_t W = size_t(c.dim) * c.streams * 4; if (s.ple_held) std::memmove(s.ple.p, s.ple.p + size_t(s.ple_held - drop) * W, 9 * W);
    s.ple_held = 0;
}
void Qwen4::accept(State& base, int n) {
    auto& s = static_cast<Qwen4State&>(base);
    int m = (int)s.fresh.size(); const int drop = m - n;
    if (n < 0 || drop < 0 || (drop && (m > kChunk || drop > std::min(m, kUndo)))) throw std::runtime_error("cannot step back that far");
    if (!m) return;
    s.fresh.erase(s.fresh.begin(), s.fresh.begin() + s.early); m -= s.early; n -= std::exchange(s.early, 0);
    if (std::exchange(s.again, false)) { const std::vector<int> t = std::exchange(s.fresh, {}); if (n) { forward(s, t.data(), n, nullptr, 0); accept(s, n); } return; }
    for (auto& l : s.lin) settle(l, drop);
    settle_ple(s, drop);
    if (s.ahead) { auto& a = *s.ahead; const size_t W = size_t(c.dim) * c.streams * 4; if (n && a.held) { std::memcpy(a.h.p, a.h.p + size_t(a.held - drop) * W, W); a.ready = true; } a.held = 0; }
    take_blocks(s, n); accept_blocks(s, n);
    if (drop) while (!s.pictures.empty() && s.pictures.back().first >= s.len()) s.pictures.pop_back();
}

}  // namespace mk
