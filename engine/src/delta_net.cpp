#include "delta_net.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>

#include "transformer.h"

namespace mk {

void Recent::add(const float* x, size_t step, int n) {
    settle(0); held = std::min(n, kUndo); const int from = n - held - reach;  // the row that becomes the first one
    for (int i = 0; i < reach + held; i++) {
        const float* p = from + i < 0 ? before(-(from + i)) : x + size_t(from + i) * step; float* to = rows.as<float>() + size_t(i) * width;
        if (p != to) std::memcpy(to, p, size_t(width) * 4);
    }
}

uint64_t DeltaState::bytes(const DeltaRule& r) {
    return uint64_t(4) * r.heads * r.dim * r.key_dim() + uint64_t(8) * (kGroup * (r.key_heads * r.key_dim() + r.heads * r.dim)) + uint64_t(8) * kGroup * r.heads * r.paces() + Recent::bytes(r.width(), 3);
}
DeltaState::DeltaState(const DeltaRule& r) : conv(r.width(), 3) {
    const size_t d = r.dim, dk = r.key_dim(), two = size_t(2) * kGroup * 4;
    S.reset(r.heads * dk * d * 4); touch(S);
    k.reset(r.key_heads * two * dk); delta.reset(r.heads * two * d); decay.reset(r.heads * two * r.paces());
}
void DeltaState::fold(const Kernels& K, const DeltaRule& r, int h, int64_t len) {
    const int d = r.dim, dk = r.key_dim(), D = r.paces(); const size_t key = r.grouped ? h / (r.heads / r.key_heads) : h % r.key_heads; float* m = S.as<float>() + size_t(h) * dk * d;
    for (int64_t g = base; g < len / kGroup; g++) {
        const size_t o = size_t(g & 1) * kGroup, at = size_t(h) * 2 * kGroup + o; const float *fk = k.as<float>() + (key * 2 * kGroup + o) * dk, *fd = delta.as<float>() + at * d, *fe = decay.as<float>() + at * D;
        if (r.channels) K.kda_fold(m, m, d, fk, fd, fe); else K.gdn_fold(m, m, dk, d, fk, fd, fe);
    }
}

std::vector<float> Transformer::planes(const std::vector<std::string>& names) const {
    size_t all = 0, at = 0; for (auto& n : names) all += ws->vec_len(n) / 4;
    std::vector<float> p(all * 4);
    for (auto& n : names) { const float* w = ws->vec(n); const size_t m = ws->vec_len(n) / 4; for (size_t i = 0; i < m; i++) for (int k = 0; k < 4; k++) p[k * all + at + i] = w[i * 4 + k]; at += m; }
    return p;
}

void Transformer::delta_net(const DeltaRule& r, const DeltaLayer& L, DeltaState& s, int64_t P, int n, const DeltaInput& in, float* out) {
    const int d = r.dim, kh = r.key_heads, vh = r.heads, W = r.width(), D = r.paces(), had = int(P % kGroup), all = had + n;  // k, delta and decay rows start at the group's first token
    float *mixd = scratch(S_CONV, size_t(n) * W), *kb = scratch(S_KEY, size_t(all) * kh * d), *qb = scratch(S_QUERY, size_t(n) * kh * d);
    s.conv.settle(0);
    auto row = [&](int t) -> const float* { return t < 0 ? s.conv.before(-t) : in.qkv + size_t(t) * in.qkv_step; };
    const int parts = n == 1 ? 8 : 1, cw = (int)align_up(W / parts, 16);  // a single token is split by channels
    pool.split(n * parts, [&](int a, int e) { for (int i = a; i < e; i++) {
        const int t = i / parts, o = (i % parts) * cw; const float *h[4], *w[4]; if (o >= W) continue;
        for (int k = 0; k < 4; k++) { h[k] = row(t - 3 + k) + o; w[k] = L.conv.data() + size_t(k) * W + o; }
        K.conv4_silu(h, w, std::min(cw, W - o), mixd + size_t(t) * W + o);
    } });
    s.conv.add(in.qkv, in.qkv_step, n);

    const float qs = 1.0f / std::sqrt((float)d); const int64_t g0 = P / kGroup, g1 = (P + n - 1) / kGroup; const size_t two = size_t(2) * kGroup;
    pool.split(kh, [&](int a, int e) { for (int h = a; h < e; h++) {
        std::memcpy(kb + size_t(h) * all * d, s.k.as<float>() + (h * two + (g0 & 1) * kGroup) * d, size_t(had) * d * 4);
        for (int t = 0; t < n; t++) {
            const float* p = mixd + size_t(t) * W + h * d;
            K.l2_norm(p, d, r.key_eps, qs, qb + (size_t(h) * n + t) * d); K.l2_norm(p + kh * d, d, r.key_eps, 1.0f, kb + (size_t(h) * all + had + t) * d);
        }
    } });
    const size_t per = align_up((size_t(all) + 2 * n + 5 * kGroup + d) * d + align_up(size_t(all) * D, 16) + n, 16); float* tb = scratch(S_HEAD, per * pool.size()); std::atomic<int> next{0};
    pool.share([&](int th) {
        float *db = tb + per * th, *vb = db + size_t(all) * d, *ob = vb + size_t(n) * d, *tmp = ob + size_t(n) * d, *part = tmp + size_t(5) * kGroup * d, *eb = part + size_t(d) * d, *beta = eb + align_up(size_t(all) * D, 16);
        for (int h; (h = next.fetch_add(1)) < vh;) {
            const int k = r.grouped ? h / (vh / kh) : h % kh; const float* kr = kb + size_t(k) * all * d; float *old_d = s.delta.as<float>() + h * two * d, *old_e = s.decay.as<float>() + h * two * D; s.fold(K, r, h, P);
            std::memcpy(db, old_d + (g0 & 1) * kGroup * d, size_t(had) * d * 4); std::memcpy(eb, old_e + (g0 & 1) * kGroup * D, size_t(had) * D * 4);
            for (int t = 0; t < n; t++) {
                std::memcpy(vb + size_t(t) * d, mixd + size_t(t) * W + (2 * kh + h) * d, d * 4); beta[t] = sigmoid(in.beta[t * in.beta_step + h]);
                float* e = eb + size_t(had + t) * D; const float* p = in.pace + t * in.pace_step + h * D;
                if (r.channels) { std::memcpy(e, p, d * 4); K.kda_decay(e, L.dt + h * d, L.a[h], r.low, d); } else *e = std::exp(L.a[h] * std::log1p(std::exp(*p + L.dt[h])));
            }
            float* S = s.S.as<float>() + size_t(h) * d * d;
            for (int t = 0; t < n;) {
                const int64_t g = (P + t) / kGroup; const int done = int((P + t) % kGroup), m = std::min(kGroup - done, n - t); const size_t r0 = size_t(g - g0) * kGroup;
                if (g > g0) {  // the latest group may be undone: what comes before it is only for this pass
                    const size_t w = r0 - kGroup; float* to = g < g1 ? S : part;
                    if (r.channels) K.kda_fold(S, to, d, kr + w * d, db + w * d, eb + w * D); else K.gdn_fold(S, to, d, d, kr + w * d, db + w * d, eb + w);
                    S = to;
                }
                const float *q = qb + (size_t(k) * n + t) * d, *v = vb + size_t(t) * d; float *o = ob + size_t(t) * d, *up = db + r0 * d;
                if (r.channels) K.kda({S, d, done, m, kr + r0 * d, eb + r0 * D, up, q, v, beta + t, o, tmp}); else K.gdn({S, d, d, done, m, kr + r0 * d, eb + r0, up, q, v, beta + t, o, tmp});
                t += m;
            }
            for (int64_t g = std::max(g0, g1 - 1); g <= g1; g++) {
                const size_t f = size_t(g - g0) * kGroup, m = std::min<size_t>(kGroup, all - f);
                std::memcpy(old_d + (g & 1) * kGroup * d, db + f * d, m * d * 4); std::memcpy(old_e + (g & 1) * kGroup * D, eb + f * D, m * D * 4);
            }
            for (int t = 0; t < n; t++) {
                float *o = out + (size_t(t) * vh + h) * d, *x = ob + size_t(t) * d; const float* z = in.gate + t * in.gate_step + h * d;
                if (r.silu) { K.rms_norm(x, L.norm, d, r.eps, x); std::memcpy(o, z, d * 4); K.silu_mul(o, x, d); } else { K.rms_norm(x, L.norm, d, r.eps, o); K.sigmoid_mul(o, z, d); }
            }
        }
    });
    for (int h = 0; h < kh; h++) for (int64_t g = std::max(g0, g1 - 1); g <= g1; g++) { const size_t f = size_t(g - g0) * kGroup, m = std::min<size_t>(kGroup, all - f); std::memcpy(s.k.as<float>() + (h * two + (g & 1) * kGroup) * d, kb + (size_t(h) * all + f) * d, m * d * 4); }
    s.base = std::max(g0, g1 - 1);
}

// Mamba-2: every head keeps a matrix that fades and to which each token adds one product of its state input and its value;
// the output is that matrix times what the token asks for. Nothing is replaced, otherwise it is a delta net.
void Transformer::mamba(TransformerState& st, int il, int64_t P, const float* x, int n, float* y) {
    const Layer& L = L_[il]; const DeltaRule& r = net_; const DeltaLayer& w = L.net.w; DeltaState& s = st.lin[L.slot];
    const int d = r.dim, dk = r.key_dim(), H = r.heads, G = r.key_heads, Q = H * d, W = r.width(), step = L.net.in.nr, had = int(P % kGroup), all = had + n;
    float *f = scratch(S_QKV, size_t(n) * step), *m = scratch(S_CONV, size_t(n) * W), *o = scratch(S_O, size_t(n) * Q), *kb = scratch(S_KEY, size_t(all) * G * dk), *with = scratch(S_QUERY, size_t(n) * G * kGroup); mm(L.net.in, x, dim_, n, f, step); s.conv.settle(0);
    auto row = [&](int t) -> const float* { return t < 0 ? s.conv.before(-t) : f + size_t(t) * step + Q; };
    pool.split(n, [&](int a, int e) { for (int t = a; t < e; t++) {
        float* p = m + size_t(t) * W; if (L.net.bias) std::memcpy(p, L.net.bias, size_t(W) * 4); else std::memset(p, 0, size_t(W) * 4);
        for (int k = 0; k < 4; k++) { const float *h = row(t - 3 + k), *c = w.conv.data() + size_t(k) * W; for (int i = 0; i < W; i++) p[i] += h[i] * c[i]; } K.silu(p, W);
    } });
    s.conv.add(f + Q, step, n);
    const int64_t g0 = P / kGroup, g1 = (P + n - 1) / kGroup; const size_t two = size_t(2) * kGroup;
    for (int g = 0; g < G; g++) { float* to = kb + size_t(g) * all * dk; std::memcpy(to, s.k.as<float>() + (g * two + (g0 & 1) * kGroup) * dk, size_t(had) * dk * 4); for (int t = 0; t < n; t++) std::memcpy(to + size_t(had + t) * dk, m + size_t(t) * W + Q + g * dk, dk * 4); }
    pool.split(n, [&](int a, int e) { for (int t = a; t < e; t++) for (int g = 0; g < G; g++) {  // what the token asks for times the state inputs of its token group so far
        const int in = int((P + t) % kGroup); const float *q = m + size_t(t) * W + Q + (G + g) * dk, *k = kb + (size_t(g) * all + had + t - in) * dk; float* to = with + (size_t(t) * G + g) * kGroup;
        for (int i = 0; i <= in; i++) { float sum[16] = {}; for (int j = 0; j < dk; j += 16) for (int l = 0; l < 16; l++) sum[l] += q[j + l] * k[size_t(i) * dk + j + l]; to[i] = 0; for (float v : sum) to[i] += v; }
    } });
    const size_t per = align_up(size_t(all) * (d + 1) + dk + 32, 16) + size_t(dk) * d; float* tb = scratch(S_HEAD, per * pool.size()); std::atomic<int> next{0};
    pool.share([&](int th) {
        float *db = tb + per * th, *eb = db + size_t(all) * d, *ask = db + align_up(size_t(all) * (d + 1), 16), *part = db + per - size_t(dk) * d;
        for (int h; (h = next.fetch_add(1)) < H;) {
            const int g = h / (H / G); const float* kr = kb + size_t(g) * all * dk; float *old_d = s.delta.as<float>() + h * two * d, *old_e = s.decay.as<float>() + h * two; s.fold(K, r, h, P);
            std::memcpy(db, old_d + (g0 & 1) * kGroup * d, size_t(had) * d * 4); std::memcpy(eb, old_e + (g0 & 1) * kGroup, size_t(had) * 4);
            float* S = s.S.as<float>() + size_t(h) * dk * d;
            for (int t = 0; t < n; t++) {
                const float pace = std::log1p(std::exp(f[size_t(t) * step + Q + W + h] + w.dt[h])), *v = m + size_t(t) * W + h * d; float *up = db + size_t(had + t) * d, *to = o + (size_t(t) * H + h) * d; eb[had + t] = std::exp(w.a[h] * pace); for (int i = 0; i < d; i++) up[i] = v[i] * pace;
                const int64_t tg = (P + t) / kGroup; const int in = int((P + t) % kGroup); const size_t r0 = size_t(tg - g0) * kGroup;
                if (tg > g0 && !in) { const size_t from = r0 - kGroup; float* to = tg < g1 ? S : part; K.gdn_fold(S, to, dk, d, kr + from * dk, db + from * d, eb + from); S = to; }  // as in delta_net()
                float fade[kGroup], c = 1; for (int i = in; i >= 0; i--) { fade[i] = c; c *= eb[r0 + i]; }
                const float *q = m + size_t(t) * W + Q + (G + g) * dk, *mine = with + (size_t(t) * G + g) * kGroup; for (int i = 0; i < dk; i++) ask[i] = q[i] * c;
                K.weighted_sum(S, ask, dk, d, to); for (int i = 0; i <= in; i++) K.add_scaled(to, db + (r0 + i) * d, fade[i] * mine[i], d); K.add_scaled(to, v, L.net.skip[h], d);
            }
            for (int64_t g = std::max(g0, g1 - 1); g <= g1; g++) { const size_t a = size_t(g - g0) * kGroup, c = std::min<size_t>(kGroup, all - a); std::memcpy(old_d + (g & 1) * kGroup * d, db + a * d, c * d * 4); std::memcpy(old_e + (g & 1) * kGroup, eb + a, c * 4); }
        }
    });
    for (int h = 0; h < G; h++) for (int64_t g = std::max(g0, g1 - 1); g <= g1; g++) { const size_t a = size_t(g - g0) * kGroup, c = std::min<size_t>(kGroup, all - a); std::memcpy(s.k.as<float>() + (h * two + (g & 1) * kGroup) * dk, kb + (size_t(h) * all + a) * dk, c * dk * 4); }
    s.base = std::max(g0, g1 - 1);
    pool.split(n, [&](int a, int e) { for (int t = a; t < e; t++) { float* p = f + size_t(t) * step; K.silu_mul(p, o + size_t(t) * Q, Q); for (int g = 0; g < G; g++) K.rms_norm(p + g * (Q / G), w.norm + g * (Q / G), Q / G, r.eps, p + g * (Q / G)); } });
    mm(L.o, f, step, n, y, dim_);
}

}  // namespace mk
