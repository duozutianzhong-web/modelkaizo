#include "inkling.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace mk {

namespace {
constexpr float kLevelEps = 1e-6f;
float dot(const float* a, const float* b, int n) { float s[16] = {}; for (int i = 0; i < n; i += 16) for (int j = 0; j < 16; j++) s[j] += a[i + j] * b[i + j]; float r = 0; for (float x : s) r += x; return r; }
}  // namespace

Inkling::Inkling(const Options& o) : Transformer(o, nullptr) {
    auto& d = ws->dir; const std::string arch = d.text("architecture"); name = d.text("name").empty() ? arch : d.text("name");
    dim_ = d.count("embedding_length"); real_ = layers_ = d.count("layers"); hd_ = (int)d.i("attention.key_length", dim_ / d.count("attention.head_count")); eps_ = (float)d.real("attention.layer_norm_rms_epsilon"); latent_ = 0; ff_ = 0;
    block_ = d.count("attn_res.block_size"); relative_ = d.count("attention.relative_length"); taps_ = d.count("shortconv.l_cache"); window_ = d.i("attention.sliding_window");
    qk_clip_ = (float)d.real("attention.qk_clip"); rel_limit_ = (float)d.real("attention.relative_clip"); log_floor_ = (float)d.i("attention.log_scale_floor"); log_alpha_ = (float)d.real("attention.log_scale_alpha"); final_cap_ = (float)d.r("final_logit_softcapping", 0); recurrent_ = true;
    if (arch == "inkling2_loop") {
        start_ = (int)d.i("loop.start"); end_ = (int)d.i("loop.end"); passes_ = d.count("loop.count"); if (passes_ > 256) throw std::runtime_error("unsupported model shape"); layers_ += (passes_ - 1) * (end_ - start_);
        if (start_ < 1 || start_ >= end_ || end_ > real_ || passes_ < 1 || block_ < 1 || start_ % block_ || end_ % block_) throw std::runtime_error("unsupported model shape");
    }
    if (dim_ % 16 || hd_ < 16 || hd_ % 16 || hd_ > 1024 || taps_ < 2 || taps_ > 64 || relative_ > 4096 || window_ < 1 || window_ > 1 << 20 || log_floor_ < 1) throw std::runtime_error("unsupported model shape");
    const int64_t trained = d.i("context_length", 32768); capacity_ = align_up(opt.context > 0 ? std::min(opt.context, trained) : trained, 64);
    const auto &qh = d.list("attention.head_count"), &kvh = d.list("attention.head_count_kv"), &local = d.list("attention.sliding_window_pattern");
    for (int l = 0; l < layers_; l++) {  // every run of a layer remembers for itself
        const int p = physical(l); Layer y{}; y.heads = (int)std::clamp<int64_t>(qh.size() > 1 ? qh.at(p) : qh.at(0), 0, 1 << 16); y.kv_heads = (int)std::clamp<int64_t>(kvh.size() > 1 ? kvh.at(p) : kvh.at(0), 0, y.heads + 1); y.key = y.value = hd_; y.from = l; y.local = local.at(p) != 0; y.slot = l * 4;
        if (!y.heads || !y.kv_heads || y.heads % y.kv_heads) throw std::runtime_error("unsupported model shape");
        L_.push_back(y); record_ += remembered(l); for (int w : {y.kv_heads * hd_, y.kv_heads * hd_, dim_, dim_}) pasts_.push_back({w, taps_ - 1});
    }
    if (opt.context <= 0) while (capacity_ > 4096 && state_bytes() > (opt.ram ? opt.ram : usual_ram_bytes()) / 4) capacity_ = align_up(capacity_ / 2, 64), shortened = true;
    opt.context = capacity_; open_weights(uint64_t(200) << 20, uint64_t(opt.max_batch) * dim_ * 4 * (5 + 2 * (real_ / block_ + 2)), real_); X_.resize(real_);
    for (int l = 0; l < real_; l++) {
        const std::string b = "blk." + std::to_string(l) + "."; Layer& y = L_[l]; Extra& x = X_[l]; const int H = y.heads, G = y.kv_heads;
        auto M = [&](const std::string& n) { return ws->mat(b + n + ".weight"); }; auto V = [&](const std::string& n) { return ws->vec(b + n + ".weight"); };
        y.q = M("attn_q"); y.k = M("attn_k"); y.v = M("attn_v"); y.o = M("attn_output"); y.og = M("attn_gate"); y.fn = V("ffn_norm"); y.experts = true; y.moe.router = M("ffn_gate_inp"); y.moe.bias = d.vecs.count(b + "exp_probs_b.bias") ? ws->vec(b + "exp_probs_b.bias") : nullptr; y.moe.shared = false;
        x.rel = M("attn_rel"); x.sink = M("attn_sink_proj"); x.q_clip = V("attn_q_clip"); x.rel_clip = V("attn_rel_clip"); x.k_conv = V("attn_k_conv"); x.v_conv = V("attn_v_conv"); x.out_conv = V("attn_post_conv"); x.ffn_conv = V("ffn_post_conv");
        x.in_query = l ? V("attn_res_query") : nullptr; x.in_queries = y.local ? 1 : 3; x.ffn_query = V("ffn_res_query");
        if (y.local) x.in_norm[0] = x.in_norm[1] = x.in_norm[2] = V("attn_norm"); else { x.in_norm[0] = V("attn_q_inp_norm"); x.in_norm[1] = V("attn_k_inp_norm"); x.in_norm[2] = V("attn_v_inp_norm"); x.k_taps = M("attn_k_conv_proj"); x.v_taps = M("attn_v_conv_proj"); }
        x.extent = y.local ? (int)window_ : d.count("attention.relative_extent"); const float* c = V("attn_rel_bias"); if (ws->vec_len(b + "attn_rel_bias.weight") != uint64_t(relative_) * x.extent) throw std::runtime_error("unsupported layer structure");
        const size_t row = align_up(x.extent, 16) + 16; x.curves.assign(row * relative_, 0.0f); for (int i = 0; i < x.extent; i++) for (int j = 0; j < relative_; j++) x.curves[j * row + (x.extent - 1 - i)] = c[size_t(i) * relative_ + j];
        if (l >= start_ && l < end_ && arch == "inkling2_loop") { x.message_query = V("loop_msg_query"); const char* of[] = {"q", "k", "v", "ffn"}; for (int i = 0; i < 4; i++) { const std::string n = std::string("loop_") + of[i] + "_ctrl_"; x.control[i] = {M(n + "down"), M(n + "gain"), M(n + "forget")}; } }
        const int D = dim_, W = G * hd_, Q = H * hd_, E = d.count("expert_count"); d.check(b, {{"attn_q.weight", Q, D}, {"attn_k.weight", W, D}, {"attn_v.weight", W, D}, {"attn_output.weight", D, Q}, {"attn_gate.weight", Q, D}, {"attn_rel.weight", H * relative_, D}, {"attn_sink_proj.weight", H, D},
            {"attn_k_conv_proj.weight", taps_ * G, D}, {"attn_v_conv_proj.weight", taps_ * G, D}, {"attn_q_clip.weight", Q}, {"attn_rel_clip.weight", H * relative_}, {"attn_k_conv.weight", W * taps_}, {"attn_v_conv.weight", W * taps_}, {"attn_post_conv.weight", D * taps_}, {"ffn_post_conv.weight", D * taps_},
            {"attn_norm.weight", D}, {"attn_q_inp_norm.weight", D}, {"attn_k_inp_norm.weight", D}, {"attn_v_inp_norm.weight", D}, {"attn_res_query.weight", x.in_queries * D}, {"ffn_res_query.weight", D}, {"loop_msg_query.weight", 4 * D}, {"ffn_norm.weight", D}, {"ffn_gate_inp.weight", E, D}, {"exp_probs_b.bias", E}});
        for (const char* of : {"q", "k", "v", "ffn"}) { const std::string n = b + "loop_" + of + "_ctrl_"; const int R = d.rows(n + "down.weight"); d.check(n, {{"down.weight", R, 2 * D}, {"gain.weight", D, R}, {"forget.weight", D, R}}); }
        if (d.experts.size() < (size_t)real_ || !d.experts[l].part[0].nc) throw std::runtime_error("unsupported layer structure");
        d.check_experts(l, D, d.experts.back().part[1].rows);
    }
    for (int l = real_; l < layers_; l++) { const Layer &p = L_[physical(l)]; const int slot = L_[l].slot; L_[l] = p; L_[l].from = l; L_[l].slot = slot; }
    in_norm_ = ws->vec("token_embd_norm.weight"); last_query_ = ws->vec("output_res_query.weight"); out_norm_ = ws->vec("output_norm.weight"); head_ = ws->mat("output.weight");
    rule_ = {dim_, d.count("expert_count"), d.count("expert_used_count"), d.experts.back().part[0].rows}; if (rule_.top_k > rule_.experts || !rule_.ff) throw std::runtime_error("unsupported model shape");
    d.check("", {{"token_embd_norm.weight", dim_}, {"output_res_query.weight", dim_}, {"output_norm.weight", dim_}, {"output.weight", d.rows("output.weight"), dim_}}); rule_.sigmoid = rule_.normalize = true; if (const double k = d.r("expert_weights_scale", 0)) rule_.scale = (float)k;
    rule_.situ = (float)d.real("activation.situ_beta"); rule_.situ_up = (float)d.real("activation.situ_linear_beta"); ones_.assign(std::max(dim_, hd_), 1.0f);
}

void Inkling::level(const float* x, int n, float* out) { pool.split(n, [&](int a, int e) { for (int t = a; t < e; t++) K.rms_norm(x + size_t(t) * dim_, ones_.data(), dim_, kLevelEps, out + size_t(t) * dim_); }); }

void Inkling::mix(const std::vector<const float*>& states, const float* queries, int m, int n, float* out) {
    const int S = (int)states.size(), D = dim_; const float scale = 1 / std::sqrt((float)D);
    pool.split(n, [&](int a, int e) {
        std::vector<float> w(S);
        for (int t = a; t < e; t++) for (int q = 0; q < m; q++) {
            float most = -INFINITY, sum = 0, *o = out + (size_t(t) * m + q) * D; for (int i = 0; i < S; i++) most = std::max(most, w[i] = dot(states[i] + size_t(t) * D, queries + size_t(q) * D, D) * scale);
            for (float& x : w) sum += x = std::exp(x - most);
            std::fill(o, o + D, 0.0f); for (int i = 0; i < S; i++) K.add_scaled(o, states[i] + size_t(t) * D, w[i] / sum, D);
        }
    });
}

void Inkling::steer(const Control& c, const float* message, size_t step, int n, float* x) {
    const int D = dim_, R = c.down.nr; float *both = scratch(S_LOW, size_t(n) * 2 * D), *low = scratch(S_LOW2, size_t(n) * R), *gain = scratch(S_GAIN, size_t(n) * D), *forget = scratch(S_FORGET, size_t(n) * D);
    pool.split(n, [&](int a, int e) { for (int t = a; t < e; t++) { float* p = both + size_t(t) * 2 * D; K.rms_norm(x + size_t(t) * D, ones_.data(), D, kLevelEps, p); K.rms_norm(message + t * step, ones_.data(), D, kLevelEps, p + D); } });
    mm(c.down, both, 2 * D, n, low, R); mm(c.gain, low, R, n, gain, D); mm(c.forget, low, R, n, forget, D);
    pool.split(n, [&](int a, int e) { std::vector<float> in(D), old(D); for (int t = a; t < e; t++) {  // x - tanh(forget) x + tanh(gain) message, with tanh(z) = 2 sigmoid(2 z) - 1
        float *p = x + size_t(t) * D, *g = gain + size_t(t) * D, *f = forget + size_t(t) * D; const float* z = message + t * step;
        for (int i = 0; i < D; i++) { g[i] *= 2; f[i] *= 2; in[i] = 2 * z[i]; old[i] = 2 * p[i]; } K.sigmoid_mul(in.data(), g, D); K.sigmoid_mul(old.data(), f, D);
        for (int i = 0; i < D; i++) p[i] = 2 * p[i] - old[i] + (in[i] - z[i]);
    } });
}

void Inkling::convolve(Recent& past, const float* x, int width, const float* taps, const float* more, size_t more_step, int heads, int n, float* out) {
    const int R = taps_, one = width / std::max(1, heads); const float scale = 1 / std::sqrt(float((more ? 2 : 1) * R + 1)); past.settle(0);
    pool.split(n, [&](int a, int e) { for (int t = a; t < e; t++) {
        float* o = out + size_t(t) * width; std::memcpy(o, x + size_t(t) * width, size_t(width) * 4);
        for (int lag = R - 1; lag >= 0; lag--) {
            const float *v = lag > t ? past.before(lag - t) : x + size_t(t - lag) * width, *w = taps + (R - 1 - lag); for (int i = 0; i < width; i++) o[i] += v[i] * w[size_t(i) * R];
            if (more) for (int h = 0; h < heads; h++) K.add_scaled(o + size_t(h) * one, v + size_t(h) * one, more[t * more_step + h * R + lag], one);
        }
        for (int i = 0; i < width; i++) o[i] *= scale;
    } });
    past.add(x, width, n);
}

void Inkling::attend(TransformerState& s, int il, int64_t P, const float* const in[3], int n, float* y) {
    const Layer& L = L_[il]; const Extra& E = X_[physical(il)]; const int H = L.heads, G = L.kv_heads, d = hd_, Q = H * d, W = G * d, D = dim_, rs = E.rel.nr, ss = E.sink.nr;
    float *q = scratch(S_QX, size_t(n) * Q), *k = scratch(S_KX, size_t(n) * W), *v = scratch(S_VX, size_t(n) * W), *o = scratch(S_O, size_t(n) * Q), *kc = scratch(S_QKV, size_t(n) * W), *vc = scratch(S_OUT, size_t(n) * W), *rel = scratch(S_REL, size_t(n) * rs), *sink = scratch(S_SINK, size_t(n) * ss);
    auto conv = [&](const QMat& m, const QMat& more, const float* from, const float* taps, int slot, float* raw, float* to) {
        mm(m, from, D, n, raw, W); float* w = more.data ? scratch(S_TAPS, size_t(n) * more.nr) : nullptr; if (w) mm(more, from, D, n, w, more.nr); convolve(s.conv[L.slot + slot], raw, W, taps, w, more.nr, G, n, to);
    };
    mm(L.q, in[0], D, n, q, Q); mm(E.rel, in[0], D, n, rel, rs); mm(E.sink, in[0], D, n, sink, ss); conv(L.k, E.k_taps, in[1], E.k_conv, 0, k, kc); conv(L.v, E.v_taps, in[2], E.v_conv, 1, v, vc);
    const int64_t ring = s.ring[il]; uint16_t *kr = s.k[il].as<uint16_t>(), *vr = s.v[il].as<uint16_t>(); const float root = 1 / std::sqrt((float)d);
    pool.split(n, [&](int a, int e) { for (int t = a; t < e; t++) {
        const float sharp = L.local ? 1.0f : float(1 + log_alpha_ * std::log(std::max(1.0, double(P + t + 1) / log_floor_))); const int64_t slot = (P + t) % ring;
        for (int h = 0; h < H; h++) {  // rows that are too long are shortened to the limit
            float *p = q + (size_t(t) * H + h) * d, *r = rel + size_t(t) * rs + h * relative_, sum = 0; for (int i = 0; i < d; i++) p[i] *= E.q_clip[h * d + i]; for (int i = 0; i < d; i++) sum += p[i] * p[i];
            const float qs = qk_clip_ / std::max(std::sqrt(sum), qk_clip_) * sharp * root; for (int i = 0; i < d; i++) p[i] *= qs;
            sum = 0; for (int i = 0; i < relative_; i++) { r[i] *= E.rel_clip[h * relative_ + i]; sum += r[i] * r[i]; } const float f = rel_limit_ / std::max(std::sqrt(sum), rel_limit_) * sharp; for (int i = 0; i < relative_; i++) r[i] *= f;
        }
        for (int g = 0; g < G; g++) {
            float *p = kc + (size_t(t) * G + g) * d, *z = vc + (size_t(t) * G + g) * d; const float f = qk_clip_ / std::max(std::sqrt(dot(p, p, d)), qk_clip_); for (int i = 0; i < d; i++) p[i] *= f;
            K.rms_norm(z, ones_.data(), d, eps_, z); K.to_half(p, kr + (g * ring + slot) * d, d); K.to_half(z, vr + (g * ring + slot) * d, d);
        }
    } });
    const size_t row = E.curves.size() / relative_;
    look(s, il, P, q, n, o, [&](int t, int h, float* r, int seen) {
        thread_local std::vector<float> sum; const int m = std::min(seen, E.extent); sum.assign(align_up(m, 16), 0.0f); const float* w = rel + size_t(t) * rs + h * relative_;
        for (int j = 0; j < relative_; j++) K.add_scaled(sum.data(), &E.curves[j * row + (E.extent - m)], w[j], m);
        for (int i = 0; i < m; i++) r[seen - m + i] += sum[i];
        return sink[size_t(t) * ss + h];
    });
    mm(L.og, in[0], D, n, q, Q); pool.split(n, [&](int a, int e) { K.sigmoid_mul(o + size_t(a) * Q, q + size_t(a) * Q, (e - a) * Q); });
    float* raw = scratch(S_OUT, size_t(n) * D); mm(L.o, o, Q, n, raw, D); convolve(s.conv[L.slot + 2], raw, D, E.out_conv, nullptr, 0, 1, n, y);
}

void Inkling::forward(State& base, const int* tokens, int n, float* logits, int n_logits) {
    auto& s = static_cast<TransformerState&>(base); const int D = dim_;
    if (n < 1 || n > opt.max_batch) throw std::runtime_error("bad batch size");
    meet(s); const auto busy = ws->pass();
    if (n_logits > std::min(n, kChunk)) throw std::runtime_error("too many logits requested at once");
    for (int t = 0; t < n; t++) if (tokens[t] < 0 || (uint64_t)tokens[t] >= ws->dir.embed.rows) throw std::runtime_error("token id out of range");
    if (!s.fresh.empty()) accept(s, (int)s.fresh.size());
    s.midway = recurrent_;
    const int64_t P = s.len(); s.reach(P + n); const size_t all = size_t(n) * D; const Work work(*this, n); double t0 = now_s(); auto lap = [&](double& a) { const double t = now_s(); a += t - t0; t0 = t; };
    float *x = scratch(S_X, all), *mid = scratch(S_MID, all), *y = scratch(S_Y, all), *now = scratch(S_NOW, size_t(kChunk) * D), *in = scratch(S_IN, size_t(kChunk) * 3 * D), *norms = scratch(S_N, size_t(kChunk) * 3 * D);
    std::vector<uint64_t> r(tokens, tokens + n); ws->read_rows(ws->dir.embed, ws->file(), r.data(), n, x, D);
    auto norm = [&](const float* w, const float* from, int m, float* to, float eps) { pool.split(m, [&](int a, int e) { for (int t = a; t < e; t++) K.rms_norm(from + size_t(t) * D, w, D, eps, to + size_t(t) * D); }); };
    norm(in_norm_, x, n, x, eps_); lap(time.embed);

    std::vector<const float*> blocks, bank; const int per = real_ / block_ + 2; int set = 0, used = 0;  // what layers look back at, brought to the same length; two sets, as a pass also looks at the blocks of the one before it
    auto run = [&](int il) {
        const int p = physical(il); const Layer& L = L_[il]; const Extra& E = X_[p]; const bool opens = p % block_ == 0; enter(p); t0 = now_s();
        float* block = opens ? scratch(S_BLOCK + set * per + used++, all) : nullptr; auto before = blocks; if (opens) blocks.push_back(block);
        auto part = [&](std::vector<const float*> v, size_t a) { for (auto& q : v) q += a * D; return v; };
        for (int a = 0; a < n; a += kChunk) {
            const int m = std::min(kChunk, n - a); float *cur = x + size_t(a) * D, *z = y + size_t(a) * D, *msg = nullptr; level(cur, m, now);
            if (!bank.empty()) { msg = scratch(S_MESSAGE, size_t(kChunk) * 4 * D); mix(part(bank, a), E.message_query, 4, m, msg); }
            if (opens) std::memcpy(block + size_t(a) * D, now, size_t(m) * D * 4);
            const float* ready[3]; const int kinds = msg ? 3 : E.in_queries;  // queries, keys and values may each get an input of their own
            if (E.in_query) { auto v = part(before, a); v.push_back(now); mix(v, E.in_query, E.in_queries, m, in); }
            for (int j = 0; j < 3; j++) {
                float* to = norms + size_t(j) * kChunk * D; if (j >= kinds) { ready[j] = ready[0]; continue; }
                for (int t = 0; t < m; t++) std::memcpy(to + size_t(t) * D, E.in_query ? in + (size_t(t) * E.in_queries + (E.in_queries > 1 ? j : 0)) * D : cur + size_t(t) * D, D * 4);
                if (msg) steer(E.control[j], msg + size_t(j) * D, size_t(4) * D, m, to);
                norm(E.in_norm[j], to, m, to, eps_); ready[j] = to;
            }
            attend(s, il, P + a, ready, m, z); if (opens) std::memcpy(cur, z, size_t(m) * D * 4); else K.add_scaled(cur, z, 1, m * D);
            level(cur, m, now); auto v = part(blocks, a); v.push_back(now); float* to = mid + size_t(a) * D; mix(v, E.ffn_query, 1, m, to);
            if (msg) steer(E.control[3], msg + size_t(3) * D, size_t(4) * D, m, to);
            norm(L.fn, to, m, to, eps_);
        }
        lap(time.attn); moe(rule_, L.moe, p, mid, n, y);
        for (int a = 0; a < n; a += kChunk) { const int m = std::min(kChunk, n - a); convolve(s.conv[L.slot + 3], y + size_t(a) * D, D, E.ffn_conv, nullptr, 0, 1, m, now); K.add_scaled(x + size_t(a) * D, now, 1, m * D); }
        lap(time.moe);
    };
    for (int l = 0; l < start_; l++) run(l);
    if (passes_ > 1) {
        const auto first = blocks; float *prelude = scratch(S_PRELUDE, all), *last = scratch(S_BANK, all); std::memcpy(prelude, x, all * 4); const int kept = used;
        for (int pass = 0; pass < passes_; pass++) {
            if (pass) { bank.assign(blocks.begin() + first.size() + 1, blocks.end()); level(x, n, last); bank.push_back(last); std::memcpy(x, prelude, all * 4); blocks = first; set = pass % 2; used = kept; }  // every pass starts anew, knowing what the one before it has made
            for (int l = start_; l < end_; l++) run(pass ? real_ + (pass - 1) * (end_ - start_) + l - start_ : l);
        }
        bank.clear();
    }
    for (int l = passes_ > 1 ? end_ : start_; l < real_; l++) run(l);
    if (n_logits > 0) {
        const size_t from = size_t(n - n_logits) * D; level(x + from, n_logits, now); auto v = blocks; for (auto& q : v) q += from; v.push_back(now); mix(v, last_query_, 1, n_logits, norms); norm(out_norm_, norms, n_logits, norms, eps_);
        mm(head_, norms, D, n_logits, logits, head_.nr); if (final_cap_ > 0) for (size_t i = 0; i < size_t(n_logits) * head_.nr; i++) logits[i] = final_cap_ * std::tanh(logits[i] / final_cap_);
        lap(time.head);
    }
    card_sound(); s.midway = false; s.fresh.assign(tokens, tokens + n); for (int t = 0; t < n; t++) ws->tick();
}

}  // namespace mk
