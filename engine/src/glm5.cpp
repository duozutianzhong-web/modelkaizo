#include "glm5.h"

#include <algorithm>
#include <cstring>

#include "state_file.h"

namespace mk {

void Glm5::check(const PackDir& d) {
    const auto I = [&](const char* k) { return d.i(k); }; const int64_t lat = I("attention.kv_lora_rank"), lin = I("kda.head_dim");
    if (I("attention.indexer.kpool") != 4 || I("hyper_connection.count") != 4 || I("ssm.conv_kernel") != 4 || d.i("rope.dimension_count", 0) || lat % 16 || lat * 8 > int64_t(KvStore::kBlock) || lin % 64 || lin > 256 || I("attention.indexer.key_length") != 128 || I("attention.indexer.head_count") > kIndexHeads)
        throw std::runtime_error("unsupported model dimensions");
    if (auto it = d.ints.find("attention.indexer.types"); it != d.ints.end() && std::count(it->second.begin(), it->second.end(), 0)) throw std::runtime_error("layers that share a block index are not supported yet");
    if (!d.i("attention.indexer.kpool_select_tail", 1)) throw std::runtime_error("models whose attention leaves out the latest tokens are not supported");
}
Glm5::Glm5(const Options& o) : BlockModel(o) {
    form_ = {0x33474b4dull, 0x32474b4dull, 0x31474b4dull};  // "MKG3", "MKG2", "MKG1"
    const auto& d = ws->dir; auto I = [&](const std::string& k) { return d.count(k); }; name = d.text("name").empty() ? "GLM-5.3" : d.text("name");
    dim_ = I("embedding_length"); layers_ = I("layers"); heads_ = I("attention.head_count"); lin_dim_ = I("kda.head_dim"); lat_ = I("attention.kv_lora_rank"); qr_ = I("attention.q_lora_rank");
    key_ = I("attention.key_length_mla"); value_ = I("attention.value_length_mla"); eps_ = (float)d.r("attention.layer_norm_rms_epsilon", 1e-5); ln_eps_ = (float)d.r("attention.layer_norm_epsilon", 1e-6);
    low_ = (float)d.r("kda.gate_lower_bound", 0); sinkhorn_ = I("hyper_connection.sinkhorn_iterations"); hc_eps_ = (float)d.r("hyper_connection.epsilon", 1e-6); attn_scale_ = 1 / std::sqrt((float)key_);
    ix_ = {I("attention.indexer.head_count"), I("attention.indexer.key_length"), I("attention.indexer.top_k") / 4, 2 * I("attention.indexer.key_length")};
    if (dim_ % 16 || key_ % 16 || value_ % 16 || ix_.top < 1 || I("expert_used_count") > I("expert_count") || (int)d.list("attention.head_count_kv").size() < layers_) throw std::runtime_error("unsupported model dimensions");
    check(d); const int all = I("block_count"), lead = (int)d.i("leading_dense_block_count", 0); ahead_ = all == layers_ + 1 && o.draft && d.mats.count("blk." + std::to_string(layers_) + ".nextn.eh_proj.weight"); const auto& kinds = d.list("attention.head_count_kv"); int slots[2] = {};
    for (int l = 0; l < layers_ + ahead_; l++) { linear_.push_back(l < layers_ && kinds.at(l) == 0); (linear_[l] ? lin_layers_ : attn_layers_)++; }
    if (o.context <= 0) {  // as much as the model was made for, unless its index would take RAM that the experts need more
        const uint64_t most = (opt.ram ? opt.ram : usual_ram_bytes()) / 16; opt.context = d.i("context_length", 1048576); while (opt.context > 32768 && block_bytes(attn_layers_) > most) opt.context = (opt.context + 1) / 2;
        opt.max_batch = (int)std::min<int64_t>(opt.max_batch, std::max<int64_t>(64, opt.context / 4));
    }
    const auto open = [&] { check_shapes(); open_weights(uint64_t(160) << 20, (uint64_t(128) << 20) + uint64_t(opt.max_batch) * dim_ * 40, layers_ + ahead_); };
    try { open(); } catch (const std::exception&) {  // guesses only save time: with too little RAM for the look-ahead layer as well, the model does without it
        if (!ahead_ || need().least <= opt.ram) throw;
        ahead_ = false; linear_.pop_back(); attn_layers_--; open();
    }
    for (int l = 0; l < layers_ + ahead_; l++) {
        const std::string b = "blk." + std::to_string(l) + "."; Layer L{};
        auto M = [&](const char* n) { return ws->mat(b + n + ".weight"); }; auto V = [&](const std::string& n) { return ws->vec(b + n); };
        const bool lin = linear_[l]; L.slot = slots[lin]++; L.attn_norm = V("attn_norm.weight"); L.ffn_norm = V("ffn_norm.weight"); L.out = M("attn_output");
        if (l < layers_) { L.attn_mix = {M("hc_attn_fn"), V("hc_attn_base.weight"), V("hc_attn_scale.weight")}; L.ffn_mix = {M("hc_ffn_fn"), V("hc_ffn_base.weight"), V("hc_ffn_scale.weight")}; }
        if (lin) {
            L.q = M("attn_q"); L.k = M("attn_k"); L.v = M("attn_v"); L.beta = M("ssm_beta"); L.fa = M("ssm_f_a"); L.fb = M("ssm_f_b"); L.ga = M("ssm_g_a"); L.gb = M("ssm_g_b"); L.a = V("ssm_a"); L.dt = V("ssm_dt.bias"); L.norm = V("ssm_norm.weight");
            const int W = heads_ * lin_dim_; L.conv.resize(size_t(12) * W); const char* n[3] = {"ssm_conv1d_q.weight", "ssm_conv1d_k.weight", "ssm_conv1d_v.weight"};
            for (int p = 0; p < 3; p++) { const float* w = V(n[p]); for (int i = 0; i < W; i++) for (int j = 0; j < 4; j++) L.conv[size_t(j) * 3 * W + size_t(p) * W + i] = w[size_t(i) * 4 + j]; }
        } else {
            L.qa = M("attn_q_a"); L.qb = M("attn_q_b"); L.kb = M("attn_k_b"); L.vb = M("attn_v_b"); L.kva = M("attn_kv_a_mqa"); L.qn = V("attn_q_a_norm.weight"); L.kvn = V("attn_kv_a_norm.weight");
            L.ixq = M("indexer.attn_q_b"); L.ixk = M("indexer.attn_k"); L.ixw = M("indexer.proj"); L.ixg = M("indexer_compressor_gate"); L.ixn = V("indexer.k_norm.weight"); L.ixnb = V("indexer.k_norm.bias"); L.ape = V("indexer_compressor_ape.weight");
        }
        auto limit = [&](const std::string& k, double otherwise) { return (float)d.r(k + "." + std::to_string(l), d.r(k, otherwise)); };
        const float ce = limit("swiglu_clamp_exp", 0); L.clamp = limit("swiglu_clamp_shexp", ce);
        if (l < lead) { L.up = M("ffn_up"); L.gate = M("ffn_gate"); L.down = M("ffn_down"); }
        else {
            if (ce != L.clamp) throw std::runtime_error("different activation limits in one layer are not supported");
            L.moe.router = M("ffn_gate_inp"); L.moe.bias = V("exp_probs_b.bias"); L.moe.sg = M("ffn_gate_shexp"); L.moe.su = M("ffn_up_shexp"); L.moe.sd = M("ffn_down_shexp");
            L.rule = {dim_, I("expert_count"), I("expert_used_count"), I("expert_feed_forward_length"), d.i("expert_gating_func", 2) != 1, d.i("expert_weights_norm", 0) != 0, (float)d.r("expert_weights_scale", 1), ce};
        }
        L_.push_back(std::move(L));
    }
    out_norm_ = ws->vec("output_norm.weight"); head_ = ws->mat("output.weight"); ones_.assign(size_t(4) * dim_, 1.0f);
    if (ahead_) {
        const std::string b = "blk." + std::to_string(layers_) + ".nextn."; ahead_in_ = ws->mat(b + "eh_proj.weight"); ahead_en_ = ws->vec(b + "enorm.weight"); ahead_hn_ = ws->vec(b + "hnorm.weight");
        ahead_norm_ = d.vecs.count(b + "shared_head_norm.weight") ? ws->vec(b + "shared_head_norm.weight") : out_norm_;
    }
}

void Glm5::check_shapes() const {
    const auto& d = ws->dir; const int D = dim_, H = heads_, Q = H * lin_dim_, X = ix_.dim, R = qr_, C = lat_;
    for (int l = 0; l < (int)linear_.size(); l++) {
        const std::string b = "blk." + std::to_string(l) + "."; const int U = d.rows(b + "ffn_up.weight"), S = d.rows(b + "ffn_up_shexp.weight"), E = (int)d.i("expert_count"), fa = d.rows(b + "ssm_f_a.weight"), ga = d.rows(b + "ssm_g_a.weight");
        d.check(b, {{"attn_norm.weight", D}, {"ffn_norm.weight", D}, {"hc_attn_fn.weight", 24, 4 * D}, {"hc_attn_base.weight", 24}, {"hc_attn_scale.weight", 3}, {"hc_ffn_fn.weight", 24, 4 * D}, {"hc_ffn_base.weight", 24}, {"hc_ffn_scale.weight", 3},
            {"ffn_up.weight", U, D}, {"ffn_gate.weight", U, D}, {"ffn_down.weight", D, U}, {"ffn_gate_inp.weight", E, D}, {"exp_probs_b.bias", E}, {"ffn_gate_shexp.weight", S, D}, {"ffn_up_shexp.weight", S, D}, {"ffn_down_shexp.weight", D, S}});
        if (linear_[l]) d.check(b, {{"attn_q.weight", Q, D}, {"attn_k.weight", Q, D}, {"attn_v.weight", Q, D}, {"attn_output.weight", D, Q}, {"ssm_beta.weight", H, D}, {"ssm_f_a.weight", fa, D}, {"ssm_f_b.weight", Q, fa}, {"ssm_g_a.weight", ga, D}, {"ssm_g_b.weight", Q, ga},
            {"ssm_a", H}, {"ssm_dt.bias", Q}, {"ssm_norm.weight", lin_dim_}, {"ssm_conv1d_q.weight", 4 * Q}, {"ssm_conv1d_k.weight", 4 * Q}, {"ssm_conv1d_v.weight", 4 * Q}});
        else d.check(b, {{"attn_q_a.weight", R, D}, {"attn_q_b.weight", H * key_, R}, {"attn_k_b.weight", H * C, key_}, {"attn_v_b.weight", H * value_, C}, {"attn_kv_a_mqa.weight", C, D}, {"attn_output.weight", D, H * value_}, {"attn_q_a_norm.weight", R}, {"attn_kv_a_norm.weight", C},
            {"indexer.attn_q_b.weight", ix_.heads * X, R}, {"indexer.attn_k.weight", X, D}, {"indexer.proj.weight", ix_.heads, D}, {"indexer_compressor_gate.weight", X, D}, {"indexer.k_norm.weight", X}, {"indexer.k_norm.bias", X}, {"indexer_compressor_ape.weight", 4 * X}});
        d.check_experts(l, D, (int)d.i("expert_feed_forward_length"));
    }
    d.check("", {{"output_norm.weight", D}, {"output.weight", d.rows("output.weight"), D}});
    d.check("blk." + std::to_string(layers_) + ".nextn.", {{"eh_proj.weight", D, 2 * D}, {"enorm.weight", D}, {"hnorm.weight", D}, {"shared_head_norm.weight", D}});
}

uint64_t Glm5::state_bytes() const { return block_bytes(attn_layers_) + uint64_t(lin_layers_) * heads_ * lin_dim_ * 4 * (lin_dim_ + 6 * kGroup + 3 * (3 + kUndo)); }
std::unique_ptr<State> Glm5::new_state(const std::string& kv_path, const Vault& v) {
    auto s = std::make_unique<Glm5State>(); init_blocks(*s, attn_layers_, kv_path, v); const size_t W = size_t(heads_) * lin_dim_ * 4;
    for (int l = 0; l < lin_layers_; l++) {
        Glm5State::Linear x; x.S.reset(W * lin_dim_); touch(x.S); x.conv.reset(size_t(3 + kUndo) * 3 * W);
        for (Buffer* b : {&x.k, &x.decay, &x.delta}) b->reset(W * 2 * kGroup);
        s->lin.push_back(std::move(x));
    }
    if (ahead_) { s->h.reset(size_t(kUndo + 2) * dim_ * 4); s->own.reset(size_t(kUndo / 4 + 1) * KvStore::kBlock); }
    return s;
}

void Glm5::share(const float* x, int n) { const int P = (int)align_up(dim_, kSuper); quantize_all(x, dim_, n, P, S_IN, P - dim_); }

// The four streams are weighed into one input. What comes out of the layer goes back to all of them, while the streams
// are mixed by a 4 x 4 matrix whose rows and columns each sum to one.
void Glm5::split(const Streams& m, const float* res, int n, float* cur, float* join) {
    const int D = dim_, R = m.fn.nr; const size_t W = size_t(4) * D; float *flat = scratch(S_FLAT, n * W), *mixes = scratch(S_MIXES, size_t(n) * R);
    pool.split(n, [&](int a, int e) { for (int t = a; t < e; t++) K.rms_norm(res + t * W, ones_.data(), (int)W, eps_, flat + t * W); });
    mm(m.fn, flat, W, n, mixes, R);
    pool.split(n, [&](int a, int e) { for (int t = a; t < e; t++) {
        const float* p = mixes + size_t(t) * R; float w[4], *post = join + size_t(t) * 20, *c = post + 4;  // c[4 * from + to]
        for (int i = 0; i < 4; i++) { w[i] = sigmoid(p[i] * m.scale[0] + m.base[i]) + hc_eps_; post[i] = 2 * sigmoid(p[4 + i] * m.scale[1] + m.base[4 + i]); }
        K.weighted_sum(res + t * W, w, 4, D, cur + size_t(t) * D);
        for (int f = 0; f < 4; f++) {
            float *r = c + 4 * f, top = -INFINITY, sum = 0; for (int i = 0; i < 4; i++) { r[i] = p[8 + 4 * f + i] * m.scale[2] + m.base[8 + 4 * f + i]; top = std::max(top, r[i]); }
            for (int i = 0; i < 4; i++) sum += r[i] = std::exp(r[i] - top);
            for (int i = 0; i < 4; i++) r[i] = r[i] / sum + hc_eps_;
        }
        auto even = [&](int along, int across) { for (int i = 0; i < 4; i++) { float* r = c + i * along; float sum = hc_eps_; for (int j = 0; j < 4; j++) sum += r[j * across]; for (int j = 0; j < 4; j++) r[j * across] /= sum; } };
        even(1, 4); for (int i = 1; i < sinkhorn_; i++) { even(4, 1); even(1, 4); }
    } });
}
void Glm5::join(float* res, const float* y, const float* join, int n) {
    pool.split(n, [&](int a, int e) { for (int t = a; t < e; t++) K.join_streams(res + size_t(t) * 4 * dim_, y + size_t(t) * dim_, join + size_t(t) * 20, join + size_t(t) * 20 + 4, dim_); });
}

void Glm5::linear(Glm5State& st, const Layer& L, int64_t P, const float* x, int n, float* y) {
    auto& s = st.lin[L.slot]; const int d = lin_dim_, H = heads_, Q = d * H, W = 3 * Q, had = int(P % kGroup), all = had + n, B = L.beta.nr;  // rows of k, decay and delta start at the group's first token
    float *raw = scratch(S_RAW, size_t(n) * W), *mixd = scratch(S_CONV, size_t(n) * W), *beta = scratch(S_BETA, size_t(n) * B), *lo = scratch(S_LIN, size_t(n) * Q);
    float *fa = scratch(S_FA, size_t(n) * L.fa.nr), *fd = scratch(S_FD, size_t(n) * Q), *ga = scratch(S_GA, size_t(n) * L.ga.nr), *gd = scratch(S_GD, size_t(n) * Q);
    share(x, n); const QInput* in = qin_.data(); mm_ready(L.q, in, n, raw, W); mm_ready(L.k, in, n, raw + Q, W); mm_ready(L.v, in, n, raw + 2 * Q, W); mm_ready(L.beta, in, n, beta, B); mm_ready(L.fa, in, n, fa, L.fa.nr); mm_ready(L.ga, in, n, ga, L.ga.nr);
    mm(L.fb, fa, L.fa.nr, n, fd, Q); mm(L.gb, ga, L.ga.nr, n, gd, Q);

    settle(s, 0);
    float* hist = s.conv.as<float>(); auto row = [&](int t) -> const float* { return t < 0 ? hist + size_t(3 + t) * W : raw + size_t(t) * W; };
    const int parts = n == 1 && W % 192 == 0 ? 12 : 1, cw = W / parts;  // a single token is split by channels
    pool.split(n * parts, [&](int a, int e) { for (int i = a; i < e; i++) {
        const int t = i / parts, o = (i % parts) * cw; const float *h[4], *w[4]; for (int k = 0; k < 4; k++) { h[k] = row(t - 3 + k) + o; w[k] = L.conv.data() + size_t(k) * W + o; }
        K.conv4_silu(h, w, cw, mixd + size_t(t) * W + o);
    } });
    { const int keep = std::min(n, kUndo);  // the last inputs, enough to step back by up to kUndo tokens
      for (int i = 0; i < 3 + keep; i++) { const float* r = row(n - keep - 3 + i); if (r != hist + size_t(i) * W) std::memcpy(hist + size_t(i) * W, r, size_t(W) * 4); }
      s.held = keep; }

    const float qs = 1.0f / std::sqrt((float)d); const int64_t g0 = P / kGroup, g1 = (P + n - 1) / kGroup; const size_t two = size_t(2) * kGroup, per = size_t(3 * all + 3 * n + 5 * kGroup + d) * d + n; float* tb = scratch(S_HEAD, per * pool.size()); std::atomic<int> next{0};
    pool.share([&](int th) {
        float *kb = tb + per * th, *eb = kb + size_t(all) * d, *db = eb + size_t(all) * d, *qb = db + size_t(all) * d, *vb = qb + size_t(n) * d, *ob = vb + size_t(n) * d, *tmp = ob + size_t(n) * d, *part = tmp + size_t(5) * kGroup * d, *be = part + size_t(d) * d;
        for (int h; (h = next.fetch_add(1)) < H;) {
            float* old[3]; const size_t ho = h * two * d; old[0] = s.k.as<float>() + ho; old[1] = s.decay.as<float>() + ho; old[2] = s.delta.as<float>() + ho; float* rows[3] = {kb, eb, db}; fold(s, h, P);
            for (int i = 0; i < 3; i++) std::memcpy(rows[i], old[i] + (g0 & 1) * kGroup * d, size_t(had) * d * 4);
            for (int t = 0; t < n; t++) {
                const float* p = mixd + size_t(t) * W + h * d; K.l2_norm(p, d, 1e-6f, qs, qb + t * d); K.l2_norm(p + Q, d, 1e-6f, 1.0f, kb + (had + t) * d); std::memcpy(vb + t * d, p + 2 * Q, d * 4);
                float* f = eb + (had + t) * d; std::memcpy(f, fd + size_t(t) * Q + h * d, d * 4); K.kda_decay(f, L.dt + h * d, L.a[h], low_, d); be[t] = sigmoid(beta[size_t(t) * B + h]);
            }
            float* S = s.S.as<float>() + size_t(h) * d * d;
            for (int t = 0; t < n;) {
                const int64_t g = (P + t) / kGroup; const int done = int((P + t) % kGroup), m = std::min(kGroup - done, n - t); const size_t r0 = size_t(g - g0) * kGroup * d;
                if (g > g0) {  // the latest group may be undone: what comes before it is only for this pass
                    const size_t w = r0 - size_t(kGroup) * d; float* to = g < g1 ? S : part; K.kda_fold(S, to, d, kb + w, db + w, eb + w); S = to;
                }
                KdaHead a; a.S = S; a.d = d; a.done = done; a.n = m; a.k = kb + r0; a.decay = eb + r0; a.delta = db + r0; a.q = qb + t * d; a.v = vb + t * d; a.beta = be + t; a.out = ob + t * d; a.tmp = tmp; K.kda(a); t += m;
            }
            for (int64_t g = std::max(g0, g1 - 1); g <= g1; g++) { const size_t r = size_t(g - g0) * kGroup, m = std::min<size_t>(kGroup, all - r); for (int i = 0; i < 3; i++) std::memcpy(old[i] + (g & 1) * kGroup * d, rows[i] + r * d, m * d * 4); }
            for (int t = 0; t < n; t++) { float* o = lo + size_t(t) * Q + h * d; K.rms_norm(ob + t * d, L.norm, d, eps_, o); K.sigmoid_mul(o, gd + size_t(t) * Q + h * d, d); }
        }
    });
    s.base = std::max(g0, g1 - 1); mm(L.out, lo, Q, n, y, dim_);
}

// Of a token the attention remembers one short vector, from which every head makes its own key and value. The heads'
// queries are brought into its space instead, and what they gather there is expanded once.
void Glm5::remember(Glm5State& st, const Layer& L, int64_t P, int n, const int8_t** at, std::vector<int8_t*>& fresh) {
    auto& s = st.attn[L.slot]; const int xd = ix_.dim, C = lat_; const size_t ring = 2 * kChunk;
    float *lat = scratch(S_LAT, size_t(n) * L.kva.nr), *ik = scratch(S_IXK, size_t(n) * xd), *ig = scratch(S_IXG, size_t(n) * xd);
    mm_ready(L.kva, qin_.data(), n, lat, L.kva.nr); mm_ready(L.ixk, qin_.data(), n, ik, xd); mm_ready(L.ixg, qin_.data(), n, ig, xd);
    open_blocks(st, L.slot, P, n, at, fresh); const int64_t b0 = P / 4;
    pool.split(n, [&](int a, int e) { for (int t = a; t < e; t++) {
        const int64_t p = P + t; float *z = lat + size_t(t) * L.kva.nr, *k = ik + size_t(t) * xd, *r = &s.raw[size_t(p % ring) * 2 * xd];
        K.rms_norm(z, L.kvn, C, eps_, z); K.to_half(z, reinterpret_cast<uint16_t*>(fresh[p / 4 - b0]) + (p & 3) * C, C);
        float mean = 0, var = 0; for (int i = 0; i < xd; i++) mean += k[i]; mean /= xd; for (int i = 0; i < xd; i++) var += (k[i] - mean) * (k[i] - mean);
        const float f = 1 / std::sqrt(var / xd + ln_eps_); for (int i = 0; i < xd; i++) r[i] = (k[i] - mean) * f * L.ixn[i] + L.ixnb[i];
        std::memcpy(r + xd, ig + size_t(t) * xd, xd * 4);
    } });
    close_blocks(st, L.slot, P, n, [&](int64_t b, float* m) {  // a softmax over the block's tokens, channel by channel
        const float* r[4]; for (int j = 0; j < 4; j++) r[j] = &s.raw[size_t((b * 4 + j) % ring) * 2 * xd];
        for (int i = 0; i < xd; i++) {
            float w[4], top = -INFINITY, sum = 0, v = 0; for (int j = 0; j < 4; j++) top = std::max(top, w[j] = r[j][xd + i] + L.ape[j * xd + i]); for (int j = 0; j < 4; j++) { w[j] = std::exp(w[j] - top); sum += w[j]; v += w[j] * r[j][i]; } m[i] = v / sum; }
    });
}
void Glm5::ask(const Layer& L, int n, float* qz, std::vector<int8_t>& qi, std::vector<float>& qs) {
    const int xh = ix_.heads, xd = ix_.dim, R = L.qa.nr, X = L.ixw.nr; const size_t w = size_t(heads_) * key_;
    float *a = scratch(S_QA, size_t(n) * R), *q = scratch(S_QX, n * w), *iq = scratch(S_IXQ, size_t(n) * xh * xd), *iw = scratch(S_IXW, size_t(n) * X);
    mm_ready(L.qa, qin_.data(), n, a, R); mm_ready(L.ixw, qin_.data(), n, iw, X);
    pool.split(n, [&](int b, int e) { for (int t = b; t < e; t++) K.rms_norm(a + size_t(t) * R, L.qn, qr_, eps_, a + size_t(t) * R); });
    mm(L.qb, a, R, n, q, w); mm(L.ixq, a, R, n, iq, size_t(xh) * xd); mm_heads(L.kb, heads_, q, w, key_, n, qz, size_t(heads_) * lat_, lat_);
    qi.resize(size_t(n) * xh * xd); qs.resize(size_t(n) * xh); const float f = 1 / std::sqrt((float)xh * xd);
    pool.split(n, [&](int b, int e) { for (int t = b; t < e; t++) {
        float* p = qz + size_t(t) * heads_ * lat_; for (int i = 0; i < heads_ * lat_; i++) p[i] *= attn_scale_;
        for (int h = 0; h < xh; h++) { const size_t i = size_t(t) * xh + h; qs[i] = half_to_float(quantize8(iq + i * xd, xd, &qi[i * xd])) * iw[size_t(t) * X + h] * f; }
    } });
}
void Glm5::answer(const Layer& L, const float* o, int n, float* y) {
    const size_t w = size_t(heads_) * value_; float* v = scratch(S_OV, n * w); mm_heads(L.vb, heads_, o, size_t(heads_) * lat_, lat_, n, v, w, value_); mm(L.out, v, w, n, y, dim_);
}
BlockModel::Look Glm5::looker(const float* qz, float* o) const {
    const size_t w = size_t(heads_) * lat_; const int C = lat_, most = seen_max();
    return {heads_, [=, this](int t, const Seen* z, int a, int e, float* p, bool skip) {
        for (int i = a, m; i < e; i += m) {  // the rows of a block lie next to each other
            for (m = 1; i + m < e && z[i + m].data == z[i].data; m++) {}
            if (!skip || !z[i].late) K.half_scores(qz + t * w, C, heads_, C, reinterpret_cast<const uint16_t*>(z[i].data) + z[i].r * C, m, p + i, most);
        }
    }, [=, this](int t, const Seen* z, int m, float* p, int h0, int nh) {
        const int m8 = (int)align_up(m, 8); const uint16_t* row[256]; float* out = o + t * w + size_t(h0) * C; std::memset(out, 0, size_t(nh) * C * 4);
        for (int h = h0; h < h0 + nh; h++) { float* r = p + size_t(h) * most; K.softmax(r, m); std::fill(r + m, r + m8, 0.0f); }
        for (int a = 0; a < m8; a += 256) {
            const int k = std::min(256, m8 - a); for (int i = 0; i < k; i++) { const Seen& s = z[std::min(a + i, m - 1)]; row[i] = reinterpret_cast<const uint16_t*>(s.data) + s.r * C; }
            K.half_mix(p + size_t(h0) * most + a, most, nh, row, k, C, out, C);
        }
    }};
}
void Glm5::attention(Glm5State& st, const Layer& L, int64_t P, const float* x, int n, float* y) {
    static thread_local std::vector<const int8_t*> at; if (at.size() < st.pos.size()) at.resize(st.pos.size());
    static thread_local std::vector<std::vector<int>> picked; if ((int)picked.size() < n) picked.resize(n);
    const size_t w = size_t(heads_) * lat_; float *qz = scratch(S_QZ, n * w), *o = scratch(S_O, n * w); std::vector<int8_t*> fresh; std::vector<int8_t> qi; std::vector<float> qs;
    share(x, n); remember(st, L, P, n, at.data(), fresh); ask(L, n, qz, qi, qs);
    const double t0 = now_s(); select(st, L.slot, P, qi.data(), qs.data(), n, picked); time.index += now_s() - t0;
    gather(st, L.slot, P, n, picked, fresh, at.data(), looker(qz, o)); answer(L, o, n, y);
}

void Glm5::feed_forward(const Layer& L, int il, const float* x, int n, float* y) {
    if (!L.up.data) { moe(L.rule, L.moe, il, x, n, y); return; }
    const int U = L.up.nr; for (int a = 0; a < n; a += kChunk) {
        const int m = std::min(kChunk, n - a); float *u = scratch(S_UP, size_t(m) * U), *g = scratch(S_GATE, size_t(m) * U); share(x + size_t(a) * dim_, m); mm_ready(L.up, qin_.data(), m, u, U); mm_ready(L.gate, qin_.data(), m, g, U);
        pool.split(m, [&](int b, int e) { for (int t = b; t < e; t++) { float *p = g + size_t(t) * U, *q = u + size_t(t) * U; L.clamp > 0 ? K.silu_mul_clamped(p, q, L.clamp, U) : K.silu_mul(p, q, U); } });
        mm(L.down, g, U, m, y + size_t(a) * dim_, dim_);
    }
}
void Glm5::finish(const float* res, int n, float* h) {
    const float w[4] = {0.25f, 0.25f, 0.25f, 0.25f}; const int D = dim_;
    pool.split(n, [&](int a, int e) { for (int t = a; t < e; t++) { K.weighted_sum(res + size_t(t) * 4 * D, w, 4, D, h + size_t(t) * D); K.rms_norm(h + size_t(t) * D, out_norm_, D, eps_, h + size_t(t) * D); } });
}

void Glm5::forward(State& base, const int* tokens, int n, float* logits, int n_logits) {
    auto& s = static_cast<Glm5State&>(base);
    if (n < 1 || n > opt.max_batch) throw std::runtime_error("bad batch size");
    meet(s); const auto busy = ws->pass();
    if (n_logits > std::min(n, kChunk)) throw std::runtime_error("too many logits requested at once");
    for (int t = 0; t < n; t++) if (tokens[t] < 0 || (uint64_t)tokens[t] >= ws->dir.embed.rows) throw std::runtime_error("token id out of range");
    if (!s.fresh.empty()) accept(s, (int)s.fresh.size());
    Work work(*this, n); add_blocks(s, n); const int64_t P = s.mem_len; const int D = dim_; const size_t W = size_t(4) * D;
    double t0 = now_s(); auto lap = [&](double& a) { double t = now_s(); a += t - t0; t0 = t; };
    float *all = scratch(S_RES, n * W), *x = scratch(S_X, size_t(n) * D), *y = scratch(S_Y, size_t(n) * D), *cur = scratch(S_CUR, size_t(kChunk) * D), *jo = scratch(S_JOIN, size_t(n + kChunk) * 20), *jc = jo + size_t(n) * 20;
    { std::vector<uint64_t> r(tokens, tokens + n); ws->read_rows(ws->dir.embed, ws->file(), r.data(), n, all, W); for (int t = 0; t < n; t++) for (int k = 1; k < 4; k++) std::memcpy(all + t * W + size_t(k) * D, all + t * W, size_t(D) * 4); }
    lap(time.embed);
    auto norm = [&](float* p, const float* w, int m) { pool.split(m, [&](int a, int e) { for (int t = a; t < e; t++) K.rms_norm(p + size_t(t) * D, w, D, eps_, p + size_t(t) * D); }); };
    for (int l = 0; l < layers_; l++) {
        const Layer& L = L_[l]; enter(l); t0 = now_s();
        for (int a = 0; a < n; a += kChunk) {
            const int m = std::min(kChunk, n - a); float *res = all + a * W, *z = y + size_t(a) * D, *f = x + size_t(a) * D;
            if (!a && !L.up.data && foresee(l, n)) { split(L.ffn_mix, spread(S_SPREAD, all, W, n, m), m, f, jo); norm(f, L.ffn_norm, m); expect(L.rule, L.moe, l, f, m, n)(); lap(time.moe); }
            split(L.attn_mix, res, m, cur, jc); norm(cur, L.attn_norm, m); lap(time.mix);
            if (linear_[l]) { linear(s, L, s.len() + a, cur, m, z); lap(time.linear); } else { attention(s, L, P + a, cur, m, z); lap(time.attn); }
            join(res, z, jc, m); split(L.ffn_mix, res, m, f, jo + size_t(a) * 20); norm(f, L.ffn_norm, m); lap(time.mix);
        }
        feed_forward(L, l, x, n, y); lap(time.moe); join(all, y, jo, n); lap(time.mix);
    }
    const int from = ahead_ ? 0 : n - n_logits; float* h = scratch(S_LAST, size_t(n) * D); if (n > from) finish(all + from * W, n - from, h + size_t(from) * D);
    if (n_logits > 0) { mm(head_, h + size_t(n - n_logits) * D, D, n_logits, logits, head_.nr); lap(time.head); }
    if (ahead_) { ahead_store(s, tokens, P, h, n); lap(time.draft); }
    card_sound(); s.fresh.assign(tokens, tokens + n);
    for (int t = 0; t < n; t++) ws->tick();
}

// Drops the last `drop` tokens from the recent history, leaving `len` tokens processed.
void Glm5::settle(Glm5State::Linear& l, int drop) const {
    const size_t W = size_t(3) * heads_ * lin_dim_ * 4; if (l.held) std::memmove(l.conv.p, l.conv.p + size_t(l.held - drop) * W, 3 * W);
    l.held = 0;
}
void Glm5::fold(Glm5State::Linear& l, int h, int64_t len) const {
    const size_t d = lin_dim_; float* S = l.S.as<float>() + h * d * d;
    for (int64_t g = l.base; g < len / kGroup; g++) { const size_t at = (size_t(h) * 2 + size_t(g & 1)) * kGroup * d; K.kda_fold(S, S, (int)d, l.k.as<float>() + at, l.delta.as<float>() + at, l.decay.as<float>() + at); }
}
void Glm5::settle_all(State& base, int64_t was) { auto& s = static_cast<Glm5State&>(base); for (auto& l : s.lin) { settle(l, 0); for (int h = 0; h < heads_; h++) fold(l, h, was); l.base = s.len() / kGroup; } }
void Glm5::accept(State& base, int n) {
    auto& s = static_cast<Glm5State&>(base); const int m = (int)s.fresh.size(), drop = m - n;
    if (n < 0 || drop < 0 || (drop && (m > kChunk || drop > std::min(m, kUndo)))) throw std::runtime_error("cannot step back that far");
    if (!m) return;
    for (auto& l : s.lin) settle(l, drop);
    if (ahead_) { const size_t W = size_t(dim_) * 4; if (n && s.held) { std::memcpy(s.h.p, s.h.p + size_t(s.held - drop) * W, W); s.ready = true; } s.held = 0; }
    accept_blocks(s, n);
}

// The look-ahead layer: row t joins the embedding of tokens[t] with what the model made of the token before it, h(t).
void Glm5::ahead_input(const int* tokens, int n, const std::function<const float*(int)>& h, float* x) {
    const int D = dim_; float* in = scratch(S_AH, size_t(n) * 2 * D);
    pool.split(n, [&](int a, int e) { for (int t = a; t < e; t++) { const uint64_t row = tokens[t]; float* p = in + size_t(t) * 2 * D; ws->read_rows(ws->dir.embed, ws->file(), &row, 1, p, D); K.rms_norm(p, ahead_en_, D, eps_, p); K.rms_norm(h(t), ahead_hn_, D, eps_, p + D); } });
    mm(ahead_in_, in, 2 * D, n, x, D);
}
// Runs after the main layers: puts the new tokens into the layer's attention memory. Nothing else of it is needed for them.
void Glm5::ahead_store(Glm5State& s, const int* tokens, int64_t P, const float* h, int n) {
    static thread_local std::vector<const int8_t*> at; if (at.size() < s.pos.size()) at.resize(s.pos.size());
    const Layer& L = L_[layers_]; const int D = dim_; std::vector<int8_t*> fresh; std::vector<float> none; const float* before = s.h.as<float>(); if (!s.ready) { none.resize(D); before = none.data(); }
    float* cur = scratch(S_CUR, size_t(kChunk) * D);
    for (int a = 0; a < n; a += kChunk) {
        const int m = std::min(kChunk, n - a); ahead_input(tokens + a, m, [&](int t) { return a + t ? h + size_t(a + t - 1) * D : before; }, cur);
        pool.split(m, [&](int b, int e) { for (int t = b; t < e; t++) K.rms_norm(cur + size_t(t) * D, L.attn_norm, D, eps_, cur + size_t(t) * D); }); share(cur, m); remember(s, L, P + a, m, at.data(), fresh);
    }
    s.held = std::min(n, kUndo + 1); std::memcpy(s.h.as<float>() + D, h + size_t(n - s.held) * D, size_t(s.held) * D * 4);
}
bool Glm5::guess(State& base, int i, int token, Guess& g) {
    auto& s = static_cast<Glm5State&>(base); if (!ahead_ || !s.ready || !s.fresh.empty() || i >= kUndo) return false;
    const Layer& L = L_[layers_]; const int D = dim_; const size_t w = size_t(heads_) * lat_; std::vector<float> res(D), cur(D), y(D), lat(L.kva.nr), qz(w), o(w); std::vector<int8_t> qi; std::vector<float> qs; s.guessed.resize(D);
    ahead_input(&token, 1, [&](int) { return i ? s.guessed.data() : s.h.as<float>(); }, res.data()); K.rms_norm(res.data(), L.attn_norm, D, eps_, cur.data());
    share(cur.data(), 1); mm_ready(L.kva, qin_.data(), 1, lat.data(), lat.size()); K.rms_norm(lat.data(), L.kvn, lat_, eps_, lat.data()); K.to_half(lat.data(), reinterpret_cast<uint16_t*>(s.own.p + size_t(i / 4) * KvStore::kBlock) + (i & 3) * lat_, lat_);
    ask(L, 1, qz.data(), qi, qs); static const uint16_t unused[2 * 16 * 4] = {}; gather_guess(s, L.slot, i, qi.data(), qs.data(), s.own.p, unused, looker(qz.data(), o.data())); answer(L, o.data(), 1, y.data());
    for (int j = 0; j < D; j++) res[j] += y[j];
    K.rms_norm(res.data(), L.ffn_norm, D, eps_, cur.data()); feed_forward(L, layers_, cur.data(), 1, y.data()); for (int j = 0; j < D; j++) res[j] += y[j];
    K.rms_norm(res.data(), ahead_norm_, D, eps_, s.guessed.data()); quick_head(s.guessed.data(), 32, g); return true;
}

void Glm5::save(State& base, const std::string& file, const Vault& v) {
    auto& s = static_cast<Glm5State&>(base); if (!s.fresh.empty()) accept(s, (int)s.fresh.size());
    const size_t W = size_t(heads_) * lin_dim_; StateOut o(file, v); save_head(o, s); save_slots(o, s);
    for (auto& l : s.lin) { settle(l, 0); for (int h = 0; h < heads_; h++) fold(l, h, s.len()); l.base = s.len() / kGroup; o.floats(l.S.as<float>(), W * lin_dim_); o.one(l.base); o.floats(l.conv.as<float>(), 9 * W); for (Buffer* b : {&l.k, &l.decay, &l.delta}) open_group(o, b->as<float>(), heads_, lin_dim_, l.base, s.len()); }
    for (int l = 0; l < (int)s.attn.size(); l++) save_tail(o, s, l);
    o.one<uint8_t>(s.ready); if (s.ready) o.floats(s.h.as<float>(), dim_);
    s.kv->sync(); o.done();
}
void Glm5::load(State& base, const std::string& file, const Vault& v) {
    auto& s = static_cast<Glm5State&>(base); const size_t W = size_t(heads_) * lin_dim_;
    StateIn i(file, v, form_.now, ws->mark(), form_.older, ws->file().size(), form_.unchecked); if (i.one<uint32_t>() != s.attn.size()) throw std::runtime_error("the conversation was saved with a different model or version");
    load_slots(i, s);
    for (auto& l : s.lin) { i.floats(l.S.as<float>(), W * lin_dim_); l.held = 0; l.base = i.one<int64_t>(); i.floats(l.conv.as<float>(), 9 * W); for (Buffer* b : {&l.k, &l.decay, &l.delta}) open_group(i, b->as<float>(), heads_, lin_dim_, l.base, s.len()); }
    for (int l = 0; l < (int)s.attn.size(); l++) load_tail(i, s, l);
    if (i.one<uint8_t>() && ahead_) { i.floats(s.h.as<float>(), dim_); s.ready = true; }
    i.done(); rebuild_index(s);
}

}  // namespace mk
