#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <numeric>
#include <stdexcept>

#include "model.h"

namespace mk {

enum { S_RES, S_XN, S_LO, S_GATE, S_CUR, S_INJ, S_Y, S_Q, S_QKVZ, S_BA, S_QKV, S_K, S_QH, S_V, S_DELTA, S_OUT, S_LIN,
       S_ATTN_Q, S_ATTN_K, S_ATTN_V, S_IXQ, S_IXK, S_ROUTER, S_EXP, S_SG, S_SU, S_SD, S_PLE, S_PK, S_PV, S_PQ, S_PG, S_PN, S_THREAD, S_QEXP, S_QMOE, S_COUNT };

static float sigmoid(float x) { return 1.0f / (1.0f + std::exp(-x)); }

Model::Model(const Options& o) : pool(o.threads > 0 ? o.threads : physical_cores()), K(kernels()), opt(o), scr_(S_COUNT) {
    ws = std::make_unique<WeightStore>(o.path, K.native_x3, o.io_threads);
    auto& d = ws->dir; auto I = [&](const char* k) { return (int)d.i(k); };
    c.vocab = (int)d.tokens.size(); c.dim = I("embedding_length"); c.layers = I("layers");
    c.streams = I("hyper_connection.count"); c.lowrank = I("hyper_connection.low_rank");
    c.heads = I("attention.head_count"); c.kv_heads = I("attention.head_count_kv"); c.head_dim = I("attention.key_length"); c.rot = I("rope.dimension_count") / 2;
    c.ix_heads = I("attention.indexer.head_count"); c.ix_dim = I("attention.indexer.key_length"); c.ix_budget = I("attention.indexer.top_k");
    c.lin_k_heads = I("ssm.group_count"); c.lin_v_heads = I("ssm.time_step_rank"); c.lin_dim = I("ssm.state_size"); c.lin_conv = I("ssm.conv_kernel");
    c.experts = I("expert_count"); c.top_k = I("expert_used_count"); c.ff = I("expert_feed_forward_length");
    c.ple_layer = I("ple.layers"); c.ngram = I("ple.ngram_size"); c.ngram_heads = I("ple.heads_per_ngram") * (c.ngram - 1); c.ple_dim = d.ngram.dim * c.ngram_heads;
    c.ple_eos = d.i("ple.eos_token_id"); c.eps = (float)d.reals.at("attention.layer_norm_rms_epsilon"); c.rope_theta = d.reals.at("rope.freq_base");
    ple_mul_ = d.ints.at("ple.layer_multipliers"); ple_off_ = d.ints.at("ple.head_offsets"); ple_size_ = d.ints.at("ple.head_vocab_sizes");
    auto& rec = d.ints.at("attention.recurrent_layers"); auto& ratio = d.ints.at("attention.compress_ratios");
    c.block = 0;
    for (int l = 0; l < c.layers; l++) { c.linear.push_back(rec[l] != 0); if (!rec[l]) c.block = (int)ratio[l]; }
    if (c.block != 4 || c.streams != 4 || c.lin_conv != 4 || c.kv_heads != 2 || c.head_dim != 256 || c.rot != 32) throw std::runtime_error("unsupported model shape");
    tok.init(d.tokens, d.token_types, d.merges);

    auto planes = [&](const std::string& n) {  // [channel][4] -> four planes
        const float* w = ws->vec(n); int ch = int(ws->vec_len(n) / 4); std::vector<float> p(size_t(ch) * 4);
        for (int i = 0; i < ch; i++) for (int k = 0; k < 4; k++) p[size_t(k) * ch + i] = w[i * 4 + k];
        return p;
    };
    int nl = 0, na = 0;
    for (int l = 0; l < c.layers; l++) {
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
        y.router = M("ffn_gate_inp"); y.sg = M("ffn_gate_shexp"); y.su = M("ffn_up_shexp"); y.sd = M("ffn_down_shexp"); y.sgate = V("ffn_gate_inp_shexp.weight");
        L_.push_back(std::move(y));
    }
    head_mix_ = {ws->vec("output_hc_norm.weight"), ws->mat("output_hc_down.weight"), ws->mat("output_hc_up.weight")};
    head_ = ws->mat("output.weight");
    const std::string pb = "blk." + std::to_string(c.ple_layer) + ".ple_";
    ple_key_ = ws->mat(pb + "key.weight"); ple_value_ = ws->mat(pb + "value.weight"); ple_conv_ = planes(pb + "conv1d.weight");
    ple_nk_ = ws->vec(pb + "norm_key.weight"); ple_nq_ = ws->vec(pb + "norm_query.weight"); ple_nc_ = ws->vec(pb + "norm_conv.weight");

    rope_lo_.resize(1024 * 2 * c.rot); rope_hi_.resize(2048 * 2 * c.rot);
    for (int i = 0; i < c.rot; i++) {
        const double f = (double)(float)(1.0 / std::pow(c.rope_theta, 2.0 * i / (2 * c.rot)));
        for (int p = 0; p < 1024; p++) { rope_lo_[(p * 2) * c.rot + i] = (float)std::cos(p * f); rope_lo_[(p * 2 + 1) * c.rot + i] = (float)std::sin(p * f); }
        for (int p = 0; p < 2048; p++) { rope_hi_[(p * 2) * c.rot + i] = (float)std::cos(p * 1024.0 * f); rope_hi_[(p * 2 + 1) * c.rot + i] = (float)std::sin(p * 1024.0 * f); }
    }
    // What is left of the budget after resident weights, conversation state and work space goes to the expert cache.
    const uint64_t fixed = ws->resident_bytes() + (uint64_t(700) << 20);
    uint64_t ram = o.ram ? o.ram : std::min<uint64_t>(total_ram_bytes() * 6 / 10, uint64_t(18) << 30);
    ws->init_cache(ram > fixed ? ram - fixed : 0);
}

std::unique_ptr<State> Model::new_state() {
    auto s = std::make_unique<State>(); s->capacity = align_up(opt.context, 64);
    const size_t conv = size_t(2 * c.lin_k_heads + c.lin_v_heads) * c.lin_dim;
    for (int l = 0; l < c.layers; l++) {
        if (c.linear[l]) {
            State::Linear x; x.S.reset(size_t(c.lin_v_heads) * c.lin_dim * c.lin_dim * 4); x.conv.reset((3 + kUndo) * conv * 4);
            x.pk.reset(size_t(c.lin_k_heads) * kUndo * c.lin_dim * 4); x.pd.reset(size_t(c.lin_v_heads) * kUndo * c.lin_dim * 4);
            x.decay.assign(size_t(c.lin_v_heads) * kUndo, 1); s->lin.push_back(std::move(x));
        } else {
            State::Attn a; const size_t blocks = s->capacity / c.block;
            a.kv.reset(blocks * 4096); a.scale.reset(blocks * 16 * 2); a.index.reset(blocks * c.ix_dim); a.index_scale.reset(blocks * 4);
            a.raw.reset(size_t(4096) * c.ix_dim * 4); s->attn.push_back(std::move(a));
        }
    }
    s->ple.reset((9 + kUndo) * size_t(c.dim) * c.streams * 4);
    return s;
}

float* Model::scratch(int id, size_t floats) {
    auto& b = scr_[id]; if (b.n < floats * 4) b.reset(align_up(floats * 4, 64)); return b.as<float>();
}
void Model::rope(int64_t pos, float* cs, float* sn) const {
    const float* a = &rope_hi_[size_t(pos >> 10) * 2 * c.rot]; const float* b = &rope_lo_[size_t(pos & 1023) * 2 * c.rot];
    K.rope_angles(a, a + c.rot, b, b + c.rot, c.rot, cs, sn);
}

void Model::quantize_all(const float* x, size_t xs, int n, int nc, int id) {
    const size_t st = qinput_bytes(nc); uint8_t* b = reinterpret_cast<uint8_t*>(scratch(id, (n * st + 3) / 4));
    if ((int)qin_.size() < n) qin_.resize(n);
    auto one = [&](int i) {
        uint8_t* p = b + i * st; auto* q = (int8_t*)p; auto* qp = q + align_up(nc, 64);
        auto* sc = (float*)(qp + align_up(nc, 64)); auto* su = (int32_t*)((uint8_t*)sc + align_up(nc / 32 * 4, 64));
        K.quantize(x + i * xs, nc, q, qp, sc, su); qin_[i] = {x + i * xs, q, qp, sc, su};
    };
    if (n == 1) one(0); else pool.split(n, [&](int a, int e) { for (int i = a; i < e; i++) one(i); });
}
void Model::mm_ready(const QMat& m, const QInput* in, int n, float* out, size_t os) {
    const int g = m.groups(), grain = std::max(1, g / (pool.size() * 4));
    pool.dynamic(g, grain, [&](int a, int e) { K.matmul(m, in, n, out + size_t(a) * kRows, os, a, e); });
}
void Model::mm(const QMat& m, const float* x, size_t xs, int n, float* out, size_t os) {
    if (m.fmt == Fmt::BF) { if ((int)qin_.size() < n) qin_.resize(n); for (int i = 0; i < n; i++) qin_[i].x = x + i * xs; }
    else quantize_all(x, xs, n, m.nc, S_Q);
    mm_ready(m, qin_.data(), n, out, os);
}

void Model::mix(const Mix& m, const float* res, int n, float* cur, float* inject) {
    const int D = c.dim, W = D * c.streams, rd = m.down.nr;
    float *xn = scratch(S_XN, size_t(n) * W), *lo = scratch(S_LO, size_t(n) * rd), *g = scratch(S_GATE, size_t(n) * W);
    pool.split(n * c.streams, [&](int a, int e) { for (int i = a; i < e; i++) K.rms_norm(res + size_t(i) * D, m.norm + (i % c.streams) * D, D, c.eps, xn + size_t(i) * D); });
    mm(m.down, xn, W, n, lo, rd);
    const float r = 1.0f / c.streams;
    for (int t = 0; t < n; t++) {
        float* p = lo + size_t(t) * rd; for (int i = 0; i < rd; i++) p[i] *= r;
        if (inject) for (int s = 0; s < c.streams; s++) inject[t * c.streams + s] = 2 * sigmoid(p[c.lowrank + s]);
        K.silu(p, c.lowrank);
    }
    mm(m.up, lo, rd, n, g, W);
    pool.split(n, [&](int a, int e) { for (int t = a; t < e; t++) K.gate_mean(xn + size_t(t) * W, g + size_t(t) * W, c.streams, D, cur + size_t(t) * D); });
}
void Model::add_streams(float* res, const float* y, const float* inj, int n) {
    pool.split(n * c.streams, [&](int a, int e) { for (int i = a; i < e; i++) K.add_scaled(res + size_t(i) * c.dim, y + size_t(i / c.streams) * c.dim, inj[i], c.dim); });
}

void Model::linear(State& st, int il, const float* x, int n, float* y) {
    const Layer& L = L_[il]; auto& s = st.lin[lin_index_[il]];
    const int d = c.lin_dim, kh = c.lin_k_heads, vh = c.lin_v_heads, conv = (2 * kh + vh) * d, val = vh * d, wide = conv + val;
    float *qz = scratch(S_QKVZ, size_t(n) * wide), *ba = scratch(S_BA, size_t(n) * 2 * vh), *mixd = scratch(S_QKV, size_t(n) * conv);
    float *kb = scratch(S_K, size_t(n) * kh * d), *qb = scratch(S_QH, size_t(n) * kh * d), *vb = scratch(S_V, size_t(n) * val);
    float *db = scratch(S_DELTA, size_t(n) * val), *ob = scratch(S_OUT, size_t(n) * val), *lo = scratch(S_LIN, size_t(n) * val);
    mm(L.qkvz, x, c.dim, n, qz, wide); mm(L.ba, x, c.dim, n, ba, 2 * vh);

    float* hist = s.conv.as<float>(); const float* w[4]; for (int k = 0; k < 4; k++) w[k] = L.conv.data() + size_t(k) * conv;
    auto row = [&](int t) -> const float* { return t < 0 ? hist + size_t(3 + t) * conv : qz + size_t(t) * wide; };
    const int parts = n == 1 ? 8 : 1, cw = conv / parts;  // a single token is split by channels
    pool.split(n * parts, [&](int a, int e) {
        for (int i = a; i < e; i++) {
            int t = i / parts, o = (i % parts) * cw; const float *h[4], *ww[4];
            for (int k = 0; k < 4; k++) { h[k] = row(t - 3 + k) + o; ww[k] = w[k] + o; }
            K.conv4_silu(h, ww, cw, mixd + size_t(t) * conv + o);
        }
    });
    // Keep the last inputs, enough to step back by up to kUndo tokens.
    { const int keep = std::min(n, kUndo);
      for (int i = 0; i < 3 + keep; i++) { const float* r = row(n - keep - 3 + i); if (r != hist + size_t(i) * conv) std::memcpy(hist + size_t(i) * conv, r, conv * 4); } }

    const float qs = 1.0f / std::sqrt((float)d);
    pool.split(kh, [&](int a, int e) { for (int h = a; h < e; h++) for (int t = 0; t < n; t++) {
        const float* p = mixd + size_t(t) * conv + h * d;
        K.l2_norm(p, d, 1e-6f, qs, qb + (size_t(h) * n + t) * d); K.l2_norm(p + kh * d, d, 1e-6f, 1.0f, kb + (size_t(h) * n + t) * d);
    } });
    const int last = (n - 1) % kUndo + 1; std::vector<float> dec_last(size_t(vh) * kUndo);
    pool.dynamic(vh, 1, [&](int h, int) {
        const int k = h % kh; alignas(64) float tmp[2 * kUndo * 128]; float beta[kUndo], dec[kUndo], coef[kUndo];
        for (int t = 0; t < n; t++) std::memcpy(vb + (size_t(h) * n + t) * d, mixd + size_t(t) * conv + (2 * kh + h) * d, d * 4);
        GdnHead a; a.S = s.S.as<float>() + size_t(h) * d * d; a.dk = a.dv = d; a.tmp = tmp; a.beta = beta; a.decay = dec; a.pend_coef = coef;
        auto fold = [&](const float* dc, int m) { a.pend = m; a.pend_decay = 1; for (int t = m - 1; t >= 0; t--) { coef[t] = a.pend_decay; a.pend_decay *= dc[t]; } };
        fold(&s.decay[size_t(h) * kUndo], st.pend); a.pend_k = s.pk.as<float>() + size_t(k) * kUndo * d; a.pend_d = s.pd.as<float>() + size_t(h) * kUndo * d;
        for (int t0 = 0; t0 < n; t0 += kUndo) {
            const int m = std::min(kUndo, n - t0); const size_t at = (size_t(h) * n + t0) * d, ka = (size_t(k) * n + t0) * d;
            float nd[kUndo];
            for (int t = 0; t < m; t++) {
                const float* p = ba + size_t(t0 + t) * 2 * vh; beta[t] = sigmoid(p[h]);
                nd[t] = std::exp(L.a[h] * std::log1p(std::exp(p[vh + h] + L.dt[h])));
            }
            std::memcpy(dec, nd, sizeof nd);
            a.n = m; a.k = kb + ka; a.q = qb + ka; a.v = vb + at; a.delta = db + at; a.out = ob + at; K.gdn(a);
            fold(nd, m); a.pend_k = kb + ka; a.pend_d = db + at;
            if (t0 + m == n) std::memcpy(&dec_last[size_t(h) * kUndo], nd, m * 4);
        }
        for (int t = 0; t < n; t++) {
            float* o = lo + size_t(t) * val + h * d; K.rms_norm(ob + (size_t(h) * n + t) * d, L.norm, d, c.eps, o); K.sigmoid_mul(o, qz + size_t(t) * wide + conv + h * d, d);
        }
    });
    s.decay = std::move(dec_last);
    for (int h = 0; h < kh; h++) std::memcpy(s.pk.as<float>() + size_t(h) * kUndo * d, kb + (size_t(h) * n + n - last) * d, size_t(last) * d * 4);
    for (int h = 0; h < vh; h++) std::memcpy(s.pd.as<float>() + size_t(h) * kUndo * d, db + (size_t(h) * n + n - last) * d, size_t(last) * d * 4);
    mm(L.out, lo, val, n, y, c.dim);
}

// Block layout: 4 tokens x 2 heads x 256 int8 keys, then the same for values; keys are stored before rotation.
void Model::attention(State& st, int il, const float* x, int n, float* y) {
    const Layer& L = L_[il]; auto& s = st.attn[attn_index_[il]]; const int hd = c.head_dim, H = c.heads, G = c.kv_heads, xd = c.ix_dim, xh = c.ix_heads;
    const int64_t P = st.len(); const int gq = H / G;
    float *q = scratch(S_ATTN_Q, size_t(n) * H * 2 * hd), *k = scratch(S_ATTN_K, size_t(n) * G * hd), *v = scratch(S_ATTN_V, size_t(n) * G * hd);
    float *iq = scratch(S_IXQ, size_t(n) * xh * xd), *ik = scratch(S_IXK, size_t(n) * xd), *o = scratch(S_LIN, size_t(n) * H * hd);
    quantize_all(x, c.dim, n, c.dim, S_Q);
    mm_ready(L.q, qin_.data(), n, q, size_t(H) * 2 * hd); mm_ready(L.k, qin_.data(), n, k, size_t(G) * hd); mm_ready(L.v, qin_.data(), n, v, size_t(G) * hd);
    mm_ready(L.ixq, qin_.data(), n, iq, size_t(xh) * xd); mm_ready(L.ixk, qin_.data(), n, ik, xd);

    auto q8 = [&](const float* f, int len, int8_t* out) {
        float m = 0; for (int i = 0; i < len; i++) m = std::max(m, std::fabs(f[i]));
        const uint16_t h = float_to_half(m / 127.0f * 1.0005f); const float sc = half_to_float(h), inv = sc > 0 ? 1.0f / sc : 0;
        for (int i = 0; i < len; i++) out[i] = (int8_t)std::lrint(std::clamp(f[i] * inv, -127.0f, 127.0f));
        return h;
    };
    int8_t* kv = s.kv.as<int8_t>(); uint16_t* ks = s.scale.as<uint16_t>(); float* raw = s.raw.as<float>(); uint8_t* ix = s.index.p; float* ixs = s.index_scale.as<float>();
    pool.split(n, [&](int a, int e) { for (int t = a; t < e; t++) {
        const int64_t p = P + t, b = p / 4; const int r = int(p & 3); alignas(64) float nk[256];
        for (int g = 0; g < G; g++) {
            K.rms_norm(k + (size_t(t) * G + g) * hd, L.kn, hd, c.eps, nk);
            ks[b * 16 + r * 2 + g] = q8(nk, hd, kv + b * 4096 + (r * 2 + g) * 256);
            ks[b * 16 + 8 + r * 2 + g] = q8(v + (size_t(t) * G + g) * hd, hd, kv + b * 4096 + 2048 + (r * 2 + g) * 256);
        }
        std::memcpy(raw + size_t(p & 4095) * xd, ik + size_t(t) * xd, xd * 4);
    } });
    auto rotate = [&](float* f, const float* cs, const float* sn) { for (int i = 0; i < c.rot; i++) { float a = f[i], b = f[i + c.rot]; f[i] = a * cs[i] - b * sn[i]; f[i + c.rot] = b * cs[i] + a * sn[i]; } };
    for (int64_t b = P / 4; b < (P + n) / 4; b++) {  // blocks completed by this call enter the index
        alignas(64) float m[128] = {}, cs[32], sn[32]; int8_t t8[128];
        for (int r = 0; r < 4; r++) K.add_scaled(m, raw + size_t((b * 4 + r) & 4095) * xd, 0.25f, xd);
        K.rms_norm(m, L.ixkn, xd, c.eps, m); rope(b * 4, cs, sn); rotate(m, cs, sn);
        ixs[b] = half_to_float(q8(m, xd, t8)); uint8_t* g = ix + (b / 16) * 16 * xd;
        for (int i = 0; i < xd; i++) g[(i / 4) * 64 + (b % 16) * 4 + (i & 3)] = uint8_t(t8[i] + 128);
    }

    const int top = c.ix_budget / 4, most = c.ix_budget + 3; const float scale = 1.0f / std::sqrt((float)hd);
    // Selects the visible positions for token t: the best-scoring complete blocks plus the unfinished one.
    auto select = [&](int t, std::vector<int64_t>& pos, std::vector<float>& sc, std::vector<int>& idx) {
        const int64_t end = P + t + 1, nb = end / 4; pos.clear();
        if (nb <= top) { for (int64_t p = 0; p < end; p++) pos.push_back(p); return; }
        alignas(64) float qr[8 * 128], cs[32], sn[32]; int8_t qi[8 * 128]; float qs[8]; rope(P + t, cs, sn);
        for (int h = 0; h < xh; h++) { float* f = qr + h * xd; K.rms_norm(iq + (size_t(t) * xh + h) * xd, L.ixqn, xd, c.eps, f); rotate(f, cs, sn); qs[h] = half_to_float(q8(f, xd, qi + h * xd)); }
        const int groups = int((nb + 15) / 16); sc.resize(size_t(groups) * 16); idx.resize(nb);
        K.index_scan(qi, qs, xh, xd, ix, ixs, groups, sc.data()); std::iota(idx.begin(), idx.end(), 0);
        std::nth_element(idx.begin(), idx.begin() + top, idx.end(), [&](int a, int b) { return sc[a] != sc[b] ? sc[a] > sc[b] : a < b; });
        std::sort(idx.begin(), idx.begin() + top);
        for (int i = 0; i < top; i++) for (int r = 0; r < 4; r++) pos.push_back(int64_t(idx[i]) * 4 + r);
        for (int64_t p = nb * 4; p < end; p++) pos.push_back(p);
    };
    auto prepare_q = [&](int t, float* qh) {
        alignas(64) float cs[32], sn[32]; rope(P + t, cs, sn);
        for (int h = 0; h < H; h++) { K.rms_norm(q + (size_t(t) * 2 * H + 2 * h) * hd, L.qn, hd, c.eps, qh + h * hd); rotate(qh + h * hd, cs, sn); for (int i = 0; i < hd; i++) qh[h * hd + i] *= scale; }
    };
    auto scores = [&](const float* qh, const std::vector<int64_t>& pos, int a, int e, float* p) {
        alignas(64) float cs[32], sn[32]; float r[16];
        for (int i = a; i < e; i++) {
            const int64_t z = pos[i], b = z / 4; const int u = int(z & 3); rope(z, cs, sn);
            for (int g = 0; g < G; g++) { K.kv_scores(qh + size_t(g) * gq * hd, gq, hd, kv + b * 4096 + (u * 2 + g) * 256, half_to_float(ks[b * 16 + u * 2 + g]), cs, sn, c.rot, r); for (int h = 0; h < gq; h++) p[size_t(g * gq + h) * most + i] = r[h]; }
        }
    };
    auto values = [&](const std::vector<int64_t>& pos, float* p, int h0, int nh, float* out) {  // heads sharing one key/value head
        const int g = h0 / gq, m = (int)pos.size(); const int8_t* vp[64]; float vs[64];
        std::memset(out + size_t(h0) * hd, 0, size_t(nh) * hd * 4);
        for (int h = h0; h < h0 + nh; h++) K.softmax(p + size_t(h) * most, m);
        for (int i = 0; i < m; i += 64) {
            const int w = std::min(64, m - i);
            for (int j = 0; j < w; j++) { const int64_t z = pos[i + j], b = z / 4; const int u = int(z & 3); vp[j] = kv + b * 4096 + 2048 + (u * 2 + g) * 256; vs[j] = half_to_float(ks[b * 16 + 8 + u * 2 + g]); }
            K.kv_accum(vp, vs, w, p + size_t(h0) * most + i, most, nh, hd, out + size_t(h0) * hd);
        }
    };
    if (n == 1) {
        static thread_local std::vector<int64_t> pos; static thread_local std::vector<float> sc; static thread_local std::vector<int> idx;
        select(0, pos, sc, idx); alignas(64) float qh[16 * 256]; prepare_q(0, qh); float* p = scratch(S_THREAD, size_t(H) * most); const auto& ps = pos;
        pool.split((int)ps.size(), [&](int a, int e) { scores(qh, ps, a, e, p); });
        pool.dynamic(H / 4, 1, [&](int a, int) { values(ps, p, a * 4, 4, o); });
    } else {
        float* all = scratch(S_THREAD, size_t(pool.size()) * H * most); std::atomic<int> next{0};
        pool.run([&](int th) {
            std::vector<int64_t> pos; std::vector<float> sc; std::vector<int> idx; alignas(64) float qh[16 * 256]; float* p = all + size_t(th) * H * most;
            for (int t; (t = next.fetch_add(1)) < n;) { select(t, pos, sc, idx); prepare_q(t, qh); scores(qh, pos, 0, (int)pos.size(), p); for (int g = 0; g < G; g++) values(pos, p, g * gq, gq, o + size_t(t) * H * hd); }
        });
    }
    for (int t = 0; t < n; t++) for (int h = 0; h < H; h++) K.sigmoid_mul(o + (size_t(t) * H + h) * hd, q + (size_t(t) * 2 * H + 2 * h + 1) * hd, hd);
    mm(L.o, o, size_t(H) * hd, n, y, c.dim);
}

void Model::moe(int il, const float* x, int n, float* y) {
    const Layer& L = L_[il]; const int D = c.dim, E = c.experts, T = c.top_k, F = c.ff;
    float* rl = scratch(S_ROUTER, size_t(n) * E); mm(L.router, x, D, n, rl, E);
    std::vector<int> pick(size_t(n) * T); std::vector<float> wt(size_t(n) * T);
    pool.split(n, [&](int a, int e) { for (int t = a; t < e; t++) {
        float* p = rl + size_t(t) * E; K.softmax(p, E); int* id = &pick[size_t(t) * T]; float* w = &wt[size_t(t) * T]; int m = 0;
        for (int i = 0; i < E; i++) {
            if (m == T && p[i] <= w[T - 1]) continue;
            int j = m < T ? m++ : T - 1; for (; j > 0 && w[j - 1] < p[i]; j--) { w[j] = w[j - 1]; id[j] = id[j - 1]; }
            w[j] = p[i]; id[j] = i;
        }
        float s = 0; for (int j = 0; j < T; j++) s += w[j];
        for (int j = 0; j < T; j++) w[j] /= s;
    } });
    std::vector<int> count(E + 1), ids; for (int i : pick) count[i]++;
    for (int i = 0; i < E; i++) if (count[i]) ids.push_back(i);
    ws->acquire(il, ids.data(), (int)ids.size());

    quantize_all(x, D, n, D, S_QMOE);  // its own buffer: the shared expert below quantises again
    std::vector<QInput> in(qin_.begin(), qin_.begin() + n);
    // Work list: each expert with up to 16 of its tokens, resident experts first so loading overlaps with computing.
    struct Job { int expert; std::vector<int> at; };  // at = token * T + rank
    std::vector<Job> jobs; { std::vector<int> open(E, -1); std::vector<std::vector<int>> by(E); for (int i = 0; i < n * T; i++) by[pick[i]].push_back(i);
      for (int e : ids) for (size_t i = 0; i < by[e].size(); i += 16) jobs.push_back({e, {by[e].begin() + i, by[e].begin() + std::min(by[e].size(), i + 16)}}); }
    float* out = scratch(S_EXP, size_t(n) * T * D);
    float *sg = scratch(S_SG, size_t(n) * F), *su = scratch(S_SU, size_t(n) * F), *sd = scratch(S_SD, size_t(n) * D);
    mm_ready(L.sg, in.data(), n, sg, F); mm_ready(L.su, in.data(), n, su, F);
    for (int t = 0; t < n; t++) K.silu_mul(sg + size_t(t) * F, su + size_t(t) * F, F);
    mm(L.sd, sg, F, n, sd, D);

    const size_t per = size_t(16) * (2 * F + D) + (16 * qinput_bytes(F) + 3) / 4; float* tb = scratch(S_QEXP, per * pool.size());
    std::atomic<int> next{0}; std::vector<double> waited(pool.size() * 8);
    std::atomic<bool> bad{false};
    pool.run([&](int th) {
        float *g = tb + per * th, *u = g + 16 * F, *r = u + 16 * F; uint8_t* qb = (uint8_t*)(r + 16 * D); const size_t qst = qinput_bytes(F);
        for (int j; (j = next.fetch_add(1)) < (int)jobs.size();) {
            auto& J = jobs[j]; const int m = (int)J.at.size(); const Expert* e;
            if (!ws->resident(il, J.expert)) { double t0 = now_s(); try { ws->wait(il, J.expert); } catch (...) { bad = true; return; } waited[th * 8] += now_s() - t0; }
            e = &ws->wait(il, J.expert);
            QInput a[16], b[16]; for (int i = 0; i < m; i++) a[i] = in[J.at[i] / T];
            K.matmul(e->gate, a, m, g, F, 0, e->gate.groups()); K.matmul(e->up, a, m, u, F, 0, e->up.groups());
            for (int i = 0; i < m; i++) {
                K.silu_mul(g + i * F, u + i * F, F); uint8_t* p = qb + i * qst; auto* q = (int8_t*)p; auto* qp = q + align_up(F, 64); auto* sc = (float*)(qp + align_up(F, 64)); auto* sm = (int32_t*)((uint8_t*)sc + align_up(F / 32 * 4, 64));
                K.quantize(g + i * F, F, q, qp, sc, sm); b[i] = {g + i * F, q, qp, sc, sm};
            }
            if (m == 1) { K.matmul(e->down, b, 1, out + size_t(J.at[0]) * D, D, 0, e->down.groups()); continue; }
            K.matmul(e->down, b, m, r, D, 0, e->down.groups());
            for (int i = 0; i < m; i++) std::memcpy(out + size_t(J.at[i]) * D, r + size_t(i) * D, D * 4);
        }
    });
    ws->release(il, ids.data(), (int)ids.size());
    if (bad) throw std::runtime_error("reading an expert from disk failed");
    double w = 0; for (int t = 0; t < pool.size(); t++) w += waited[t * 8];
    time.io_wait += w / pool.size();
    pool.split(n, [&](int a, int e) { for (int t = a; t < e; t++) {  // summed in rank order: the result does not depend on scheduling
        float* o = y + size_t(t) * D; std::memset(o, 0, D * 4);
        for (int j = 0; j < T; j++) K.add_scaled(o, out + (size_t(t) * T + j) * D, wt[size_t(t) * T + j], D);
        const float* p = x + size_t(t) * D; float g = 0; for (int i = 0; i < D; i++) g += p[i] * L.sgate[i];
        K.add_scaled(o, sd + size_t(t) * D, sigmoid(g), D);
    } });
}

void Model::ple(State& st, const int* tokens, int n, float* res) {
    const int D = c.dim, W = D * c.streams, per = c.ngram_heads / (c.ngram - 1), hd = ws->dir.ngram.dim; const int64_t P = st.len();
    auto tk = [&](int64_t p) -> int64_t { return p < 0 ? c.ple_eos : p < P ? st.tokens[p] : tokens[p - P]; };
    float *emb = scratch(S_PLE, size_t(n) * c.ple_dim), *key = scratch(S_PK, size_t(n) * W), *val = scratch(S_PV, size_t(n) * D);
    float *gv = scratch(S_PG, size_t(n) * W), *gn = scratch(S_PN, size_t(n) * W);
    std::vector<uint64_t> rows(size_t(n) * c.ngram_heads);
    for (int t = 0; t < n; t++) {
        int64_t ctx[8]; ctx[0] = tk(P + t); bool cut = false;
        for (int s = 1; s < c.ngram; s++) { int64_t v = cut ? c.ple_eos : tk(P + t - s); cut = cut || v == c.ple_eos; ctx[s] = v; }
        for (int g = 2; g <= c.ngram; g++) {
            uint64_t m = 0; for (int j = 0; j < g; j++) m ^= uint64_t(ctx[j]) * uint64_t(ple_mul_[j]);
            for (int h = (g - 2) * per; h < (g - 1) * per; h++) rows[size_t(t) * c.ngram_heads + h] = m % uint64_t(ple_size_[h]) + uint64_t(ple_off_[h]);
        }
    }
    pool.dynamic((int)rows.size(), 4, [&](int a, int e) { ws->read_rows(ws->dir.ngram, ws->ngram_file(), &rows[a], e - a, emb + size_t(a) * hd, hd); });
    mm(ple_key_, emb, c.ple_dim, n, key, W); mm(ple_value_, emb, c.ple_dim, n, val, D);
    pool.split(n * c.streams, [&](int a, int e) {
        std::vector<float> qn(D);
        for (int i = a; i < e; i++) {
            const int s = i % c.streams, t = i / c.streams; float *k = key + size_t(i) * D, *o = gv + size_t(i) * D;
            K.rms_norm(k, ple_nk_ + s * D, D, c.eps, k); K.rms_norm(res + size_t(i) * D, ple_nq_ + s * D, D, c.eps, qn.data());
            float g = 0; for (int j = 0; j < D; j++) g += k[j] * qn[j];
            g /= std::sqrt((float)D); g = std::copysign(std::sqrt(std::max(std::fabs(g), 1e-6f)), g);
            std::memset(o, 0, D * 4); K.add_scaled(o, val + size_t(t) * D, sigmoid(g), D); K.rms_norm(o, ple_nc_ + s * D, D, c.eps, gn + size_t(i) * D);
        }
    });
    float* hist = st.ple.as<float>(); const int H = 9; const float* w[4]; for (int k = 0; k < 4; k++) w[k] = ple_conv_.data() + size_t(k) * W;
    auto row = [&](int t) -> const float* { return t < 0 ? hist + size_t(H + t) * W : gn + size_t(t) * W; };
    float* cv = scratch(S_PQ, size_t(n) * W);
    pool.split(n, [&](int a, int e) { for (int t = a; t < e; t++) {
        const float* h[4]; for (int k = 0; k < 4; k++) h[k] = row(t - 3 * (3 - k));
        K.conv4_silu(h, w, W, cv + size_t(t) * W); K.add_scaled(res + size_t(t) * W, gv + size_t(t) * W, 1, W); K.add_scaled(res + size_t(t) * W, cv + size_t(t) * W, 1, W);
    } });
    const int keep = std::min(n, kUndo); std::vector<float> nh(size_t(H + keep) * W);
    for (int i = 0; i < H + keep; i++) std::memcpy(&nh[size_t(i) * W], row(n - keep - H + i), W * 4);
    std::memcpy(hist, nh.data(), nh.size() * 4);
}

void Model::forward(State& s, const int* tokens, int n, float* logits, int n_logits) {
    if (n < 1 || n > opt.max_batch) throw std::runtime_error("bad batch size");
    if (!s.fresh.empty()) accept(s, (int)s.fresh.size());
    if (s.len() + n > s.capacity) throw std::runtime_error("the conversation is longer than the reserved context");
    const int D = c.dim, W = D * c.streams; double t0 = now_s(); auto lap = [&](double& a) { double t = now_s(); a += t - t0; t0 = t; };
    float *res = scratch(S_RES, size_t(n) * W), *cur = scratch(S_CUR, size_t(n) * D), *inj = scratch(S_INJ, size_t(n) * c.streams), *y = scratch(S_Y, size_t(n) * D);
    { std::vector<uint64_t> r(tokens, tokens + n); for (uint64_t v : r) if (v >= ws->dir.embed.rows) throw std::runtime_error("token id out of range");
      ws->read_rows(ws->dir.embed, ws->file(), r.data(), n, res, W); for (int t = 0; t < n; t++) for (int k = 1; k < c.streams; k++) std::memcpy(res + size_t(t) * W + k * D, res + size_t(t) * W, D * 4); }
    lap(time.embed);
    for (int l = 0; l < c.layers; l++) {
        if (l == c.ple_layer) { ple(s, tokens, n, res); lap(time.ple); }
        mix(L_[l].attn_mix, res, n, cur, inj); lap(time.mix);
        if (c.linear[l]) { linear(s, l, cur, n, y); lap(time.linear); } else { attention(s, l, cur, n, y); lap(time.attn); }
        add_streams(res, y, inj, n);
        mix(L_[l].ffn_mix, res, n, cur, inj); lap(time.mix);
        moe(l, cur, n, y); lap(time.moe);
        add_streams(res, y, inj, n);
    }
    if (n_logits > 0) {
        mix(head_mix_, res + size_t(n - n_logits) * W, n_logits, cur, nullptr); lap(time.mix);
        mm(head_, cur, D, n_logits, logits, head_.nr); lap(time.head);
    }
    s.fresh.assign(tokens, tokens + n); s.pend = (n - 1) % kUndo + 1;
    for (int t = 0; t < n; t++) ws->tick();
}

void Model::accept(State& s, int n) {
    const int m = (int)s.fresh.size(), drop = m - n;
    if (n < 0 || drop < 0 || drop > s.pend) throw std::runtime_error("cannot step back that far");
    if (m) {
        const size_t conv = size_t(2 * c.lin_k_heads + c.lin_v_heads) * c.lin_dim, W = size_t(c.dim) * c.streams; const int at = std::min(m, kUndo) - drop;
        for (auto& l : s.lin) std::memmove(l.conv.as<float>(), l.conv.as<float>() + size_t(at) * conv, 3 * conv * 4);
        std::memmove(s.ple.as<float>(), s.ple.as<float>() + size_t(at) * W, 9 * W * 4);
    }
    s.pend -= drop; s.tokens.insert(s.tokens.end(), s.fresh.begin(), s.fresh.begin() + n); s.fresh.clear();
}

}  // namespace mk
