#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <numeric>
#include <stdexcept>

#include "model.h"

namespace mk {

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
    ahead_ = o.draft && ws->dir.mats.count("blk." + std::to_string(c.layers) + ".nextn.eh_proj.weight"); if (ahead_) c.linear.push_back(0);
    int nl = 0, na = 0;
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
        y.router = M("ffn_gate_inp"); y.sg = M("ffn_gate_shexp"); y.su = M("ffn_up_shexp"); y.sd = M("ffn_down_shexp"); y.sgate = V("ffn_gate_inp_shexp.weight");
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
    // What is left of the budget after resident weights, conversation state and work space goes to the expert cache.
    const uint64_t work = (uint64_t(ahead_ ? 280 : 250) << 20) + uint64_t(opt.max_batch) * 80000, fixed = ws->resident_bytes() + state_bytes() + work;
    uint64_t ram = o.ram ? o.ram : std::min<uint64_t>(total_ram_bytes() * 6 / 10, uint64_t(18) << 30);
    ws->init_cache(ram > fixed ? ram - fixed : 0);
}

uint64_t Model::state_bytes() const {
    const int na = (int)std::count(c.linear.begin(), c.linear.end(), 0); const uint64_t blocks = align_up(opt.context, 64) / c.block;
    return blocks * na * (32 + c.ix_dim + 4) + std::min<uint64_t>(opt.kv_ram, blocks * na * KvStore::kBlock) + uint64_t((int)c.linear.size() - na) * (uint64_t(c.lin_v_heads) * c.lin_dim * c.lin_dim * 8 + (uint64_t(3) << 19));
}
std::unique_ptr<State> Model::new_state(const std::string& kv_path) {
    auto s = std::make_unique<State>(); s->capacity = align_up(opt.context, 64);
    const size_t conv = size_t(2 * c.lin_k_heads + c.lin_v_heads) * c.lin_dim, blocks = s->capacity / c.block;
    auto touch = [](Buffer& b) { for (size_t i = 0; i < b.n; i += kPage) ((volatile uint8_t*)b.p)[i] = 0; };  // take the memory now, not as the conversation grows
    for (size_t l = 0; l < c.linear.size(); l++) {
        if (c.linear[l]) {
            State::Linear x; for (auto& S : x.S) { S.reset(size_t(c.lin_v_heads) * c.lin_dim * c.lin_dim * 4); touch(S); } x.conv.reset((3 + kUndo) * conv * 4);
            x.k.reset(size_t(c.lin_k_heads) * 2 * kGroup * c.lin_dim * 4); x.delta.reset(size_t(c.lin_v_heads) * 2 * kGroup * c.lin_dim * 4);
            x.decay.assign(size_t(c.lin_v_heads) * 2 * kGroup, 1); s->lin.push_back(std::move(x));
        } else {
            State::Attn a; a.scale.reset(blocks * 16 * 2); a.index.reset(blocks * c.ix_dim); a.index_scale.reset(blocks * 4);
            a.raw.resize(size_t(2 * kChunk) * c.ix_dim); touch(a.scale); touch(a.index); touch(a.index_scale); s->attn.push_back(std::move(a));
        }
    }
    s->ple.reset((9 + kUndo) * size_t(c.dim) * c.streams * 4);
    if (ahead_) { s->ahead = std::make_unique<Ahead>(); auto& a = *s->ahead; const size_t W = size_t(c.dim) * c.streams * 4; a.h.reset((kUndo + 2) * W); a.res.reset(W); a.kv.reset(size_t(kUndo / 4 + 1) * KvStore::kBlock); }
    s->pos.assign(blocks, -1); s->origin.assign(blocks, 0); s->use.assign(blocks, 0); s->slots.reserve(blocks);
    for (int i = (int)blocks - 1; i >= 0; i--) s->free_slots.push_back(i);
    s->kv = std::make_unique<KvStore>((int)s->attn.size(), (int)blocks, kv_path.empty() ? SIZE_MAX : opt.kv_ram / KvStore::kBlock, kv_path, 32);
    return s;
}

Model::~Model() = default;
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

void Model::linear(State& st, int il, int64_t P, const float* x, int n, float* y) {
    const Layer& L = L_[il]; auto& s = st.lin[lin_index_[il]];
    const int d = c.lin_dim, kh = c.lin_k_heads, vh = c.lin_v_heads, conv = (2 * kh + vh) * d, val = vh * d, wide = conv + val;
    float *qz = scratch(S_QKVZ, size_t(n) * wide), *ba = scratch(S_BA, size_t(n) * 2 * vh), *mixd = scratch(S_QKV, size_t(n) * conv);
    const int had = int(P % kGroup), all = had + n;  // k, delta and decay rows start at the group's first token
    float *kb = scratch(S_K, size_t(all) * kh * d), *qb = scratch(S_QH, size_t(n) * kh * d), *vb = scratch(S_V, size_t(n) * val);
    float *db = scratch(S_DELTA, size_t(all) * val), *ob = scratch(S_OUT, size_t(n) * val), *lo = scratch(S_LIN, size_t(n) * val);
    mm(L.qkvz, x, c.dim, n, qz, wide); mm(L.ba, x, c.dim, n, ba, 2 * vh);

    settle(s, 0, P);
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
      for (int i = 0; i < 3 + keep; i++) { const float* r = row(n - keep - 3 + i); if (r != hist + size_t(i) * conv) std::memcpy(hist + size_t(i) * conv, r, conv * 4); }
      s.held = keep; }

    const float qs = 1.0f / std::sqrt((float)d); const int64_t g0 = P / kGroup, g1 = (P + n - 1) / kGroup; const size_t two = size_t(2) * kGroup;
    pool.split(kh, [&](int a, int e) { for (int h = a; h < e; h++) {
        std::memcpy(kb + size_t(h) * all * d, s.k.as<float>() + (h * two + (g0 & 1) * kGroup) * d, size_t(had) * d * 4);
        for (int t = 0; t < n; t++) {
            const float* p = mixd + size_t(t) * conv + h * d;
            K.l2_norm(p, d, 1e-6f, qs, qb + (size_t(h) * n + t) * d); K.l2_norm(p + kh * d, d, 1e-6f, 1.0f, kb + (size_t(h) * all + had + t) * d);
        }
    } });
    pool.dynamic(vh, 1, [&](int from, int to) { for (int h = from; h < to; h++) {
        const int k = h % kh; alignas(64) float tmp[2 * kGroup * 128]; float dec[kChunk + kGroup], beta[kChunk];
        float *kr = kb + size_t(k) * all * d, *dr = db + size_t(h) * all * d, *old_d = s.delta.as<float>() + h * two * d, *old_c = &s.decay[h * two];
        std::memcpy(dr, old_d + (g0 & 1) * kGroup * d, size_t(had) * d * 4); std::memcpy(dec, old_c + (g0 & 1) * kGroup, had * 4);
        for (int t = 0; t < n; t++) {
            std::memcpy(vb + (size_t(h) * n + t) * d, mixd + size_t(t) * conv + (2 * kh + h) * d, d * 4);
            const float* p = ba + size_t(t) * 2 * vh; beta[t] = sigmoid(p[h]); dec[had + t] = std::exp(L.a[h] * std::log1p(std::exp(p[vh + h] + L.dt[h])));
        }
        int cur = s.cur; int64_t base = s.base; const size_t so = size_t(h) * d * d;
        for (int t = 0; t < n;) {
            const int64_t g = (P + t) / kGroup; const int done = int((P + t) % kGroup), m = std::min(kGroup - done, n - t), r0 = int(g - g0) * kGroup;
            if (g != base) {
                const bool kept = base < g0; const size_t o = size_t(base & 1) * kGroup, w = kept ? 0 : size_t(base - g0) * kGroup;
                K.gdn_fold(s.S[cur].as<float>() + so, s.S[cur ^ 1].as<float>() + so, d, d, kept ? s.k.as<float>() + (k * two + o) * d : kr + w * d, kept ? old_d + o * d : dr + w * d, kept ? old_c + o : dec + w);
                cur ^= 1; base = g;
            }
            GdnHead a; a.S = s.S[cur].as<float>() + so; a.dk = a.dv = d; a.done = done; a.n = m; a.k = kr + size_t(r0) * d; a.decay = dec + r0; a.delta = dr + size_t(r0) * d;
            a.q = qb + (size_t(k) * n + t) * d; a.v = vb + (size_t(h) * n + t) * d; a.beta = beta + t; a.out = ob + (size_t(h) * n + t) * d; a.tmp = tmp; K.gdn(a); t += m;
        }
        for (int64_t g = std::max(g0, g1 - 1); g <= g1; g++) {
            const size_t r = size_t(g - g0) * kGroup, m = std::min<size_t>(kGroup, all - r);
            std::memcpy(old_d + (g & 1) * kGroup * d, dr + r * d, m * d * 4); std::memcpy(old_c + (g & 1) * kGroup, dec + r, m * 4);
        }
        for (int t = 0; t < n; t++) {
            float* o = lo + size_t(t) * val + h * d; K.rms_norm(ob + (size_t(h) * n + t) * d, L.norm, d, c.eps, o); K.sigmoid_mul(o, qz + size_t(t) * wide + conv + h * d, d);
        }
    } });
    for (int h = 0; h < kh; h++) for (int64_t g = std::max(g0, g1 - 1); g <= g1; g++) { const size_t r = size_t(g - g0) * kGroup, m = std::min<size_t>(kGroup, all - r); std::memcpy(s.k.as<float>() + (h * two + (g & 1) * kGroup) * d, kb + (size_t(h) * all + r) * d, m * d * 4); }
    s.cur ^= int((g1 - s.base) & 1); s.base = g1;
    mm(L.out, lo, val, n, y, c.dim);
}

uint16_t quantize8(const float* f, int len, int8_t* out) {
    float m = 0; for (int i = 0; i < len; i++) m = std::max(m, std::fabs(f[i]));
    const uint16_t h = float_to_half(m / 127.0f * 1.0005f); const float sc = half_to_float(h), inv = sc > 0 ? 1.0f / sc : 0;
    for (int i = 0; i < len; i++) out[i] = (int8_t)std::lrint(std::clamp(f[i] * inv, -127.0f, 127.0f));
    return h;
}
static void rotate(float* f, const float* cs, const float* sn, int n) { for (int i = 0; i < n; i++) { float a = f[i], b = f[i + n]; f[i] = a * cs[i] - b * sn[i]; f[i + n] = b * cs[i] + a * sn[i]; } }

void Model::index_put(State::Attn& a, int slot, const BlockRecord& r, int64_t block) const {
    alignas(64) float m[128], cs[32], sn[32]; int8_t t[128]; const float s = half_to_float(r.key_scale); const int xd = c.ix_dim;
    for (int i = 0; i < xd; i++) m[i] = r.key[i] * s;
    rope(block * 4, cs, sn); rotate(m, cs, sn, c.rot); a.index_scale.as<float>()[slot] = half_to_float(quantize8(m, xd, t));
    uint8_t* g = a.index.p + size_t(slot / 16) * 16 * xd; for (int i = 0; i < xd; i++) g[(i / 4) * 64 + (slot % 16) * 4 + (i & 3)] = uint8_t(t[i] + 128);
}
// Recomputes everything derived from the block records: after loading, or after positions have moved.
void Model::rebuild_index(State& s) {
    for (int l = 0; l < (int)s.attn.size(); l++) {
        auto& a = s.attn[l]; const int64_t done = s.mem_len / 4;
        for (int at = 0; at < s.high; at += 4096) {
            const int n = std::min(4096, s.high - at); std::vector<BlockRecord> r(n); s.kv->get_records(l, at, r.data(), n);
            pool.split((n + 15) / 16, [&](int g0, int g1) { for (int i = g0 * 16; i < std::min(n, g1 * 16); i++) {
                const int slot = at + i, p = s.pos[slot];
                if (p < 0 || p >= done) { a.index_scale.as<float>()[slot] = 0; continue; }
                std::memcpy(a.scale.as<uint16_t>() + size_t(slot) * 16, r[i].scale, 32); index_put(a, slot, r[i], p);
            } });
        }
    }
}
// Frees at least `blocks` slots by dropping the blocks recent tokens looked at least, not the oldest ones.
void Model::make_room(State& s, int blocks) {
    if ((int)s.free_slots.size() >= blocks) return;
    const int64_t total = s.mem_len / 4; const int want = std::max<int>(blocks, int(s.capacity / 4 / 16));
    const int64_t first = std::min<int64_t>(64, total / 16), last = total - total / 8;  // the opening and the latest part always stay
    if (last - first < want) throw std::runtime_error("the attention memory is too small for this much input at once");
    std::vector<int32_t> cand(s.slots.begin() + first, s.slots.begin() + last);
    std::nth_element(cand.begin(), cand.begin() + want - 1, cand.end(), [&](int a, int b) { return s.use[a] != s.use[b] ? s.use[a] < s.use[b] : s.pos[a] < s.pos[b]; });
    if (s.before_eviction) s.before_eviction();
    std::vector<int32_t> gone;
    for (int i = 0; i < want; i++) { const int v = cand[i]; gone.push_back(s.origin[v]); s.pos[v] = -1; s.use[v] = 0; s.free_slots.push_back(v); for (int l = 0; l < (int)s.attn.size(); l++) { s.kv->discard(l, v); s.attn[l].index_scale.as<float>()[v] = 0; } }
    std::sort(gone.begin(), gone.end()); s.evicted.insert(s.evicted.end(), gone.begin(), gone.end());
    std::sort(s.free_slots.begin(), s.free_slots.end(), std::greater<>());
    s.slots.erase(std::remove_if(s.slots.begin(), s.slots.end(), [&](int v) { return s.pos[v] < 0; }), s.slots.end());
    for (size_t i = 0; i < s.slots.size(); i++) s.pos[s.slots[i]] = (int)i;
    for (float& u : s.use) u *= 0.5f;
    s.mem_len -= int64_t(want) * 4; for (auto& a : s.attn) a.open_from = s.mem_len / 4;
    rebuild_index(s);
}

// The best-scoring complete blocks for each token. Every block is scored; tiles keep the index in cache across tokens.
void Model::select(State& s, State::Attn& a, int64_t P, const float* iq, int n, std::vector<std::vector<int>>& out, int64_t limit_blocks) {
    auto blocks = [&](int t) { return std::min<int64_t>((P + t + 1) / 4, limit_blocks); };
    const int xh = c.ix_heads, xd = c.ix_dim, top = c.ix_budget / 4, tile = 128;  // tile in groups of 16 blocks
    std::vector<int> todo; for (int t = 0; t < n; t++) { out[t].clear(); const int64_t nb = blocks(t); if (nb > top) todo.push_back(t); else out[t].assign(s.slots.begin(), s.slots.begin() + nb); }
    if (todo.empty()) return;
    std::vector<int8_t> qi(size_t(n) * xh * xd); std::vector<float> qs(size_t(n) * xh);
    for (int t : todo) { alignas(64) float cs[32], sn[32], f[128]; rope(P + t, cs, sn); for (int h = 0; h < xh; h++) { std::memcpy(f, iq + (size_t(t) * xh + h) * xd, xd * 4); rotate(f, cs, sn, c.rot); qs[t * xh + h] = half_to_float(quantize8(f, xd, &qi[(size_t(t) * xh + h) * xd])); } }
    struct Hit { float score; int slot; };
    std::vector<std::vector<Hit>> hits(size_t(pool.size()) * n); const int groups = (s.high + 15) / 16; float least = 1e30f;
    for (float limit = a.hint; !todo.empty(); limit = -1) {
        for (auto& h : hits) h.clear();
        std::atomic<int> next{0};
        pool.run([&](int th) {
            alignas(64) float sc[tile * 16]; int idx[tile * 16 + 16];
            for (int g; (g = next.fetch_add(tile)) < groups;) for (int t : todo) {
                const int m = std::min(tile, groups - g), nb = (int)blocks(t);
                K.index_scan(&qi[size_t(t) * xh * xd], &qs[t * xh], xh, xd, a.index.p + size_t(g) * 16 * xd, a.index_scale.as<float>() + size_t(g) * 16, m, sc);
                auto& h = hits[size_t(th) * n + t]; const int k = K.filter(sc, m * 16, limit, idx);
                for (int i = 0; i < k; i++) { const int slot = g * 16 + idx[i]; if (slot < s.high && s.pos[slot] >= 0 && s.pos[slot] < nb) h.push_back({sc[idx[i]], slot}); }
            }
        });
        std::vector<char> ok(todo.size()); std::vector<float> kth(todo.size());
        pool.split((int)todo.size(), [&](int b, int e) { std::vector<Hit> all; for (int j = b; j < e; j++) {
            const int t = todo[j]; all.clear(); for (int th = 0; th < pool.size(); th++) { auto& h = hits[size_t(th) * n + t]; all.insert(all.end(), h.begin(), h.end()); }
            if ((int)all.size() < top) continue;
            auto better = [&](const Hit& x, const Hit& y) { return x.score != y.score ? x.score > y.score : s.pos[x.slot] < s.pos[y.slot]; };
            std::nth_element(all.begin(), all.begin() + top - 1, all.end(), better); kth[j] = all[top - 1].score; ok[j] = 1;
            for (int i = 0; i < top; i++) out[t].push_back(all[i].slot);
            std::sort(out[t].begin(), out[t].end(), [&](int x, int y) { return s.pos[x] < s.pos[y]; });
        } });
        std::vector<int> rest; for (size_t j = 0; j < todo.size(); j++) { if (ok[j]) least = std::min(least, kth[j]); else rest.push_back(todo[j]); }
        if (limit < 0 && !rest.empty()) throw std::runtime_error("block index is inconsistent");
        todo = std::move(rest);
    }
    a.hint = least * 0.85f - 1e-6f;
    if (limit_blocks != INT64_MAX) return;  // guesses must not influence which blocks are kept
    for (int t = 0; t < n; t++) if (blocks(t) > top) { const bool firm = P + t < s.mem_len + s.batch - kUndo; for (int v : out[t]) if (firm) s.use[v] += 1; else s.looked.push_back({P + t, v}); }
}

// Block layout: 4 tokens x 2 heads x 256 int8 keys, then the same for values; keys are stored before rotation.
// Stores the keys, values and index keys of n new tokens. Their quantised inputs are in qin_.
void Model::remember(State& st, int il, int64_t P, int n, const int8_t** at, std::vector<int8_t*>& fresh) {
    const int al = attn_index_[il]; const Layer& L = L_[il]; auto& s = st.attn[al]; auto& store = *st.kv; const int hd = c.head_dim, G = c.kv_heads, xd = c.ix_dim;
    float *k = scratch(S_ATTN_K, size_t(n) * G * hd), *v = scratch(S_ATTN_V, size_t(n) * G * hd), *ik = scratch(S_IXK, size_t(n) * xd);
    mm_ready(L.k, qin_.data(), n, k, size_t(G) * hd); mm_ready(L.v, qin_.data(), n, v, size_t(G) * hd); mm_ready(L.ixk, qin_.data(), n, ik, xd);
    // Blocks stay open while a rejected token could still change them.
    if (P / 4 > s.open_from) { store.finish(al, &st.slots[s.open_from], int(P / 4 - s.open_from)); s.open_from = P / 4; }
    const int64_t b0 = P / 4, b1 = (P + n - 1) / 4; fresh.assign(b1 - b0 + 1, nullptr);
    for (int64_t b = b0; b <= b1; b++) {
        const int slot = st.slots[b];
        if (b == b0 && P % 4) { store.pin(al, &slot, 1, at); store.unpin(al, &slot, 1); fresh[0] = const_cast<int8_t*>(at[slot]); } else fresh[b - b0] = store.create(al, slot);
    }
    uint16_t* ks = s.scale.as<uint16_t>(); const size_t ring = 2 * kChunk;
    pool.split(n, [&](int a, int e) { for (int t = a; t < e; t++) {
        const int64_t p = P + t, b = p / 4; const int r = int(p & 3); alignas(64) float nk[256]; int8_t* d = fresh[b - b0]; uint16_t* sc = ks + size_t(st.slots[b]) * 16;
        for (int g = 0; g < G; g++) {
            K.rms_norm(k + (size_t(t) * G + g) * hd, L.kn, hd, c.eps, nk); sc[r * 2 + g] = quantize8(nk, hd, d + (r * 2 + g) * 256);
            sc[8 + r * 2 + g] = quantize8(v + (size_t(t) * G + g) * hd, hd, d + 2048 + (r * 2 + g) * 256);
        }
        std::memcpy(&s.raw[size_t(p % ring) * xd], ik + size_t(t) * xd, xd * 4);
    } });
    std::vector<BlockRecord> rec;
    for (int64_t b = P / 4; b < (P + n) / 4; b++) {  // blocks completed by this call enter the index
        alignas(64) float m[128] = {}; BlockRecord r{}; const int slot = st.slots[b];
        for (int j = 0; j < 4; j++) K.add_scaled(m, &s.raw[size_t((b * 4 + j) % ring) * xd], 0.25f, xd);
        K.rms_norm(m, L.ixkn, xd, c.eps, m); r.key_scale = quantize8(m, xd, r.key); std::memcpy(r.scale, ks + size_t(slot) * 16, 32); index_put(s, slot, r, b); rec.push_back(r);
    }
    for (size_t i = 0; i < rec.size();) { size_t m = 1; const int slot = st.slots[b0 + i]; while (i + m < rec.size() && st.slots[b0 + i + m] == slot + (int)m) m++; store.put_records(al, slot, &rec[i], (int)m); i += m; }
}
void Model::query(const Layer& L, int64_t pos, const float* q, float* qh) const {  // q: [head][query, gate]
    const int hd = c.head_dim; const float scale = 1.0f / std::sqrt((float)hd); alignas(64) float cs[32], sn[32]; rope(pos, cs, sn);
    for (int h = 0; h < c.heads; h++) { K.rms_norm(q + size_t(2 * h) * hd, L.qn, hd, c.eps, qh + h * hd); rotate(qh + h * hd, cs, sn, c.rot); for (int i = 0; i < hd; i++) qh[h * hd + i] *= scale; }
}
void Model::key_scores(const float* qh, const Seen* z, int a, int e, float* p) const {
    const int hd = c.head_dim, G = c.kv_heads, gq = c.heads / G, most = seen_max(); alignas(64) float cs[32], sn[32]; float r[16];
    for (int i = a; i < e; i++) {
        const Seen& w = z[i]; rope(w.pos, cs, sn);
        for (int g = 0; g < G; g++) { K.kv_scores(qh + size_t(g) * gq * hd, gq, hd, w.data + (w.r * 2 + g) * 256, half_to_float(w.scale[w.r * 2 + g]), cs, sn, c.rot, r); for (int h = 0; h < gq; h++) p[size_t(g * gq + h) * most + i] = r[h]; }
    }
}
void Model::value_mix(const Seen* z, int m, float* p, int h0, int nh, float* out) const {  // heads sharing one key/value head
    const int hd = c.head_dim, g = h0 / (c.heads / c.kv_heads), most = seen_max(); const int8_t* vp[64]; float vs[64];
    std::memset(out + size_t(h0) * hd, 0, size_t(nh) * hd * 4);
    for (int h = h0; h < h0 + nh; h++) K.softmax(p + size_t(h) * most, m);
    for (int i = 0; i < m; i += 64) {
        const int w = std::min(64, m - i);
        for (int j = 0; j < w; j++) { const Seen& u = z[i + j]; vp[j] = u.data + 2048 + (u.r * 2 + g) * 256; vs[j] = half_to_float(u.scale[8 + u.r * 2 + g]); }
        K.kv_accum(vp, vs, w, p + size_t(h0) * most + i, most, nh, hd, out + size_t(h0) * hd);
    }
}
void Model::attend(const Layer& L, int64_t pos, const float* q, const std::vector<Seen>& z, float* o) {  // one token, on all threads
    alignas(64) float qh[16 * 256]; query(L, pos, q, qh); float* p = scratch(S_THREAD, size_t(c.heads) * seen_max());
    pool.split((int)z.size(), [&](int a, int e) { key_scores(qh, z.data(), a, e, p); });
    pool.dynamic(c.heads / 4, 1, [&](int a, int e) { for (; a < e; a++) value_mix(z.data(), (int)z.size(), p, a * 4, 4, o); });
}

void Model::attention(State& st, int il, int64_t P, const float* x, int n, float* y) {
    const int al = attn_index_[il]; const Layer& L = L_[il]; auto& s = st.attn[al]; auto& store = *st.kv;
    const int hd = c.head_dim, H = c.heads, G = c.kv_heads, xd = c.ix_dim, xh = c.ix_heads, gq = H / G;
    float *q = scratch(S_ATTN_Q, size_t(n) * H * 2 * hd), *iq = scratch(S_IXQ, size_t(n) * xh * xd), *o = scratch(S_LIN, size_t(n) * H * hd);
    static thread_local std::vector<const int8_t*> where; if (where.size() < st.pos.size()) where.resize(st.pos.size());
    static thread_local std::vector<uint32_t> stamp; static thread_local uint32_t mark = 0; if (stamp.size() < st.pos.size()) stamp.resize(st.pos.size());
    const int8_t** at = where.data(); std::vector<int8_t*> fresh; const int64_t b0 = P / 4;
    quantize_all(x, c.dim, n, c.dim, S_Q);
    mm_ready(L.q, qin_.data(), n, q, size_t(H) * 2 * hd); mm_ready(L.ixq, qin_.data(), n, iq, size_t(xh) * xd);
    remember(st, il, P, n, at, fresh);
    pool.split(n * xh, [&](int a, int e) { for (int i = a; i < e; i++) K.rms_norm(iq + size_t(i) * xd, L.ixqn, xd, c.eps, iq + size_t(i) * xd); });
    static thread_local std::vector<std::vector<int>> sel; if ((int)sel.size() < n) sel.resize(n);
    auto& picked = sel; select(st, s, P, iq, n, picked);

    const uint16_t* ks = s.scale.as<uint16_t>(); const int most = seen_max();
    auto view = [&](int t, std::vector<Seen>& z) {
        z.clear(); const int64_t end = P + t + 1;
        for (int slot : picked[t]) for (int r = 0; r < 4; r++) z.push_back({at[slot], ks + size_t(slot) * 16, int64_t(st.pos[slot]) * 4 + r, r});
        for (int64_t p = end / 4 * 4; p < end; p++) { const int slot = st.slots[p / 4]; z.push_back({at[slot], ks + size_t(slot) * 16, p, int(p & 3)}); }
    };
    const bool few = n < 2 * pool.size();  // then the threads share each token instead of taking one each
    float* all = few ? nullptr : scratch(S_THREAD, size_t(pool.size()) * H * most); std::vector<int> need; std::vector<Seen> one; const size_t room = store.ram_blocks() / 2;
    for (int t0 = 0; t0 < n;) {  // as many tokens at a time as the block cache can hold together
        need.clear(); mark++; int t1 = t0;
        for (; t1 < n; t1++) { const size_t had = need.size(); for (int v : picked[t1]) if (stamp[v] != mark) { stamp[v] = mark; need.push_back(v); } if (need.size() > room && t1 > t0) { need.resize(had); break; } }
        store.pin(al, need.data(), (int)need.size(), at); for (size_t b = 0; b < fresh.size(); b++) at[st.slots[b0 + b]] = fresh[b];
        if (few) for (int t = t0; t < t1; t++) { view(t, one); attend(L, P + t, q + size_t(t) * 2 * H * hd, one, o + size_t(t) * H * hd); }
        else {
            std::atomic<int> next{t0};
            pool.run([&](int th) {
                std::vector<Seen> z; alignas(64) float qh[16 * 256]; float* p = all + size_t(th) * H * most;
                for (int t; (t = next.fetch_add(1)) < t1;) { view(t, z); query(L, P + t, q + size_t(t) * 2 * H * hd, qh); key_scores(qh, z.data(), 0, (int)z.size(), p); for (int g = 0; g < G; g++) value_mix(z.data(), (int)z.size(), p, g * gq, gq, o + size_t(t) * H * hd); }
            });
        }
        store.unpin(al, need.data(), (int)need.size()); t0 = t1;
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
    std::vector<std::vector<int>> by(E); std::vector<int> ids; for (int i = 0; i < n * T; i++) by[pick[i]].push_back(i);  // token * T + rank
    for (int i = 0; i < E; i++) if (!by[i].empty()) ids.push_back(i);
    const std::vector<int> order = ids; std::vector<char> ready(E); ws->acquire(il, ids.data(), (int)ids.size()); for (int e : ids) ready[e] = ws->resident(il, e);

    quantize_all(x, D, n, D, S_QMOE);  // its own buffer: the shared expert below quantises again
    std::vector<QInput> in(qin_.begin(), qin_.begin() + n);
    float *sg = scratch(S_SG, size_t(std::min(n, kChunk)) * F), *su = scratch(S_SU, size_t(std::min(n, kChunk)) * F), *sd = scratch(S_SD, size_t(std::min(n, kChunk)) * D);
    for (int a = 0; a < n; a += kChunk) {
        const int m = std::min(kChunk, n - a); mm_ready(L.sg, &in[a], m, sg, F); mm_ready(L.su, &in[a], m, su, F);
        for (int t = 0; t < m; t++) K.silu_mul(sg + size_t(t) * F, su + size_t(t) * F, F);
        mm(L.sd, sg, F, m, sd, D);
        pool.split(m, [&](int b, int e) { for (int t = b; t < e; t++) {
            const float* p = x + size_t(a + t) * D; float g = 0, *o = y + size_t(a + t) * D; for (int i = 0; i < D; i++) g += p[i] * L.sgate[i];
            std::memset(o, 0, D * 4); K.add_scaled(o, sd + size_t(t) * D, sigmoid(g), D);
        } });
    }
    // Experts are added in id order, whatever order they finish in: the result depends neither on timing nor on batching.
    struct Job { int expert, from, count, out; };
    const size_t qst = qinput_bytes(F), per = size_t(16) * (2 * F + D) + (16 * qst + 3) / 4; float* tb = scratch(S_QEXP, per * pool.size());
    std::vector<double> waited(pool.size() * 8); std::atomic<bool> bad{false};
    for (size_t e0 = 0; e0 < order.size();) {
        std::vector<Job> jobs; int outs = 0; size_t e1 = e0; std::vector<int> first;
        for (; e1 < order.size() && (e1 == e0 || outs + (int)by[order[e1]].size() <= 2048); e1++) {
            const int cnt = (int)by[order[e1]].size(); first.push_back(outs); for (int i = 0; i < cnt; i += 16) jobs.push_back({order[e1], i, std::min(16, cnt - i), outs + i}); outs += cnt;
        }
        std::stable_partition(jobs.begin(), jobs.end(), [&](const Job& j) { return ready[j.expert]; });  // compute while the rest loads
        float* out = scratch(S_EXP, size_t(outs) * D); std::atomic<int> next{0};
        pool.run([&](int th) {
            float *g = tb + per * th, *u = g + 16 * F, *r = u + 16 * F; uint8_t* qb = (uint8_t*)(r + 16 * D);
            for (int j; (j = next.fetch_add(1)) < (int)jobs.size();) {
                const Job& J = jobs[j]; const int m = J.count, *at = &by[J.expert][J.from]; const Expert* e;
                try { if (ws->resident(il, J.expert)) e = &ws->wait(il, J.expert); else { double t0 = now_s(); e = &ws->wait(il, J.expert); waited[th * 8] += now_s() - t0; } } catch (...) { bad = true; return; }
                QInput a[16], b[16]; for (int i = 0; i < m; i++) a[i] = in[at[i] / T];
                K.matmul(e->gate, a, m, g, F, 0, e->gate.groups()); K.matmul(e->up, a, m, u, F, 0, e->up.groups());
                for (int i = 0; i < m; i++) {
                    K.silu_mul(g + i * F, u + i * F, F); uint8_t* p = qb + i * qst; auto* q = (int8_t*)p; auto* qp = q + align_up(F, 64); auto* sc = (float*)(qp + align_up(F, 64)); auto* sm = (int32_t*)((uint8_t*)sc + align_up(F / 32 * 4, 64));
                    K.quantize(g + i * F, F, q, qp, sc, sm); b[i] = {g + i * F, q, qp, sc, sm};
                }
                K.matmul(e->down, b, m, r, D, 0, e->down.groups()); std::memcpy(out + size_t(J.out) * D, r, size_t(m) * D * 4);
            }
        });
        if (bad) break;
        std::vector<std::vector<std::pair<int, int>>> adds(n); for (size_t e = e0; e < e1; e++) for (size_t i = 0; i < by[order[e]].size(); i++) adds[by[order[e]][i] / T].push_back({by[order[e]][i], first[e - e0] + (int)i});
        pool.split(n, [&](int a, int e) { for (int t = a; t < e; t++) for (auto [w, i] : adds[t]) K.add_scaled(y + size_t(t) * D, out + size_t(i) * D, wt[w], D); });
        e0 = e1;
    }
    ws->release(il, ids.data(), (int)ids.size());
    if (bad) throw std::runtime_error("reading an expert from disk failed");
    double w = 0; for (int t = 0; t < pool.size(); t++) w += waited[t * 8];
    time.io_wait += w / pool.size();
}

// Table rows for each token: hashes of the latest 2 .. ngram tokens.
void Model::ngram_rows(const State& st, const int* tokens, int at, int n, std::vector<uint64_t>& rows) const {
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
void Model::ngram_start(const State& st, const int* tokens, int n) {
    ngram_n_ = 0; for (auto& g : ngram_got_) ws->io().wait(g, 0);  // left over if the previous call failed half-way
    if (n > kUndo) return;
    const auto& T = ws->dir.ngram; ngram_rows(st, tokens, 0, n, ngram_ids_); ngram_raw_.resize(ngram_ids_.size() * T.row_bytes); ngram_got_ = std::vector<std::atomic<int>>(ngram_ids_.size());
    for (size_t i = 0; i < ngram_ids_.size(); i++) ws->io().read(ws->ngram_file(), &ngram_raw_[i * T.row_bytes], T.row_bytes, T.off + ngram_ids_[i] * T.row_bytes, &ngram_got_[i], 1, 2);
    ws->io().flush(); ngram_n_ = n;
}
void Model::ple(State& st, const int* tokens, int at, int n, float* res) {
    const int D = c.dim, W = D * c.streams, hd = ws->dir.ngram.dim;
    float *emb = scratch(S_PLE, size_t(n) * c.ple_dim), *key = scratch(S_PK, size_t(n) * W), *val = scratch(S_PV, size_t(n) * D);
    float *gv = scratch(S_PG, size_t(n) * W), *gn = scratch(S_PN, size_t(n) * W);
    if (ngram_n_ == n && at == 0) {
        for (size_t i = 0; i < ngram_ids_.size(); i++) { ws->io().wait(ngram_got_[i], 0); if (ngram_got_[i].load() != 1) throw std::runtime_error("reading the n-gram table failed"); dequant_row(ws->dir.ngram.type, &ngram_raw_[i * ws->dir.ngram.row_bytes], emb + i * hd, hd); }
        ngram_n_ = 0;
    } else {
        std::vector<uint64_t> rows; ngram_rows(st, tokens, at, n, rows);
        pool.dynamic((int)rows.size(), 4, [&](int a, int e) { ws->read_rows(ws->dir.ngram, ws->ngram_file(), &rows[a], e - a, emb + size_t(a) * hd, hd); });
    }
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
    settle_ple(st, 0); float* hist = st.ple.as<float>(); const int H = 9; const float* w[4]; for (int k = 0; k < 4; k++) w[k] = ple_conv_.data() + size_t(k) * W;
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

void Model::forward(State& s, const int* tokens, int n, float* logits, int n_logits) {
    if (n < 1 || n > opt.max_batch) throw std::runtime_error("bad batch size");
    if (n_logits > std::min(n, kChunk)) throw std::runtime_error("too many logits requested at once");
    for (int t = 0; t < n; t++) if (tokens[t] < 0 || (uint64_t)tokens[t] >= ws->dir.embed.rows) throw std::runtime_error("token id out of range");
    if (!s.fresh.empty()) accept(s, (int)s.fresh.size());
    make_room(s, int((s.mem_len + n + 3) / 4 - (int64_t)s.slots.size()));
    const int64_t P = s.mem_len; const int D = c.dim, W = D * c.streams;
    for (int64_t b = (int64_t)s.slots.size(); b <= (P + n - 1) / 4; b++) {
        const int v = s.free_slots.back(); s.free_slots.pop_back(); s.slots.push_back(v); s.pos[v] = (int)b; s.use[v] = 0; s.high = std::max(s.high, v + 1);
        s.origin[v] = int32_t((s.len() + b * 4 - P) / 4); for (auto& a : s.attn) a.index_scale.as<float>()[v] = 0;
    }
    s.batch = n; ngram_start(s, tokens, n);
    double t0 = now_s(); auto lap = [&](double& a) { double t = now_s(); a += t - t0; t0 = t; };
    float *all = scratch(S_RES, size_t(n) * W), *mid = scratch(S_X, size_t(n) * D), *inj = scratch(S_INJ, size_t(n) * c.streams), *y = scratch(S_Y, size_t(n) * D);
    float *cur = scratch(S_CUR, size_t(kChunk) * D), *cinj = scratch(S_BINJ, size_t(kChunk) * c.streams);
    { std::vector<uint64_t> r(tokens, tokens + n);
      ws->read_rows(ws->dir.embed, ws->file(), r.data(), n, all, W); for (int t = 0; t < n; t++) for (int k = 1; k < c.streams; k++) std::memcpy(all + size_t(t) * W + k * D, all + size_t(t) * W, D * 4); }
    lap(time.embed);
    for (int l = 0; l < c.layers; l++) {
        for (int a = 0; a < n; a += kChunk) {
            const int m = std::min(kChunk, n - a); float *res = all + size_t(a) * W, *z = y + size_t(a) * D;
            if (l == c.ple_layer) { ple(s, tokens, a, m, res); lap(time.ple); }
            mix(L_[l].attn_mix, res, m, cur, cinj); lap(time.mix);
            if (c.linear[l]) { linear(s, l, s.len() + a, cur, m, z); lap(time.linear); } else { attention(s, l, P + a, cur, m, z); lap(time.attn); }
            add_streams(res, z, cinj, m);
            mix(L_[l].ffn_mix, res, m, mid + size_t(a) * D, inj + size_t(a) * c.streams); lap(time.mix);
        }
        moe(l, mid, n, y); lap(time.moe);
        add_streams(all, y, inj, n);
    }
    if (s.ahead) { ahead_store(s, tokens, P, all, n); lap(time.draft); }
    if (n_logits > 0) {
        mix(head_mix_, all + size_t(n - n_logits) * W, n_logits, cur, nullptr); lap(time.mix);
        mm(head_, cur, D, n_logits, logits, head_.nr); lap(time.head);
    }
    s.fresh.assign(tokens, tokens + n);
    for (int t = 0; t < n; t++) ws->tick();
}

// Drops the last `drop` tokens from the recent history, leaving `len` tokens processed.
void Model::settle(State::Linear& l, int drop, int64_t len) const {
    const size_t conv = size_t(2 * c.lin_k_heads + c.lin_v_heads) * c.lin_dim * 4;
    if (l.held) std::memmove(l.conv.p, l.conv.p + size_t(l.held - drop) * conv, 3 * conv);
    l.held = 0; if (len < l.base * kGroup) { l.base--; l.cur ^= 1; }
}
void Model::settle_ple(State& s, int drop) const {
    const size_t W = size_t(c.dim) * c.streams * 4; if (s.ple_held) std::memmove(s.ple.p, s.ple.p + size_t(s.ple_held - drop) * W, 9 * W);
    s.ple_held = 0;
}
void Model::accept(State& s, int n) {
    const int m = (int)s.fresh.size(), drop = m - n;
    if (n < 0 || drop < 0 || (drop && (m > kChunk || drop > std::min(m, kUndo)))) throw std::runtime_error("cannot step back that far");
    if (!m) return;
    for (auto& l : s.lin) settle(l, drop, s.len() + n);
    settle_ple(s, drop);
    if (s.ahead) { auto& a = *s.ahead; const size_t W = size_t(c.dim) * c.streams * 4; if (n && a.held) { std::memcpy(a.h.p, a.h.p + size_t(a.held - drop) * W, W); a.ready = true; } a.held = 0; }
    for (auto [p, v] : s.looked) if (p < s.mem_len + n) s.use[v] += 1;
    s.looked.clear();
    s.mem_len += n; const int64_t keep = (s.mem_len + 3) / 4, done = s.mem_len / 4;
    for (int l = 0; l < (int)s.attn.size(); l++) {
        auto& a = s.attn[l]; if (done > a.open_from) { s.kv->finish(l, &s.slots[a.open_from], int(done - a.open_from)); a.open_from = done; }
        for (int64_t b = keep; b < (int64_t)s.slots.size(); b++) s.kv->discard(l, s.slots[b]);
        for (int64_t b = done; b < (int64_t)s.slots.size(); b++) a.index_scale.as<float>()[s.slots[b]] = 0;
    }
    while ((int64_t)s.slots.size() > keep) { const int v = s.slots.back(); s.slots.pop_back(); s.pos[v] = -1; s.free_slots.push_back(v); }
    s.tokens.insert(s.tokens.end(), s.fresh.begin(), s.fresh.begin() + n); s.fresh.clear();
}

}  // namespace mk
