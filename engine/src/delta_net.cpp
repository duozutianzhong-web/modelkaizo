#include "delta_net.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>

#include "transformer.h"

namespace mk {

uint64_t DeltaState::bytes(const DeltaRule& r) {
    return uint64_t(r.dim) * 4 * (2 * r.heads * r.dim + 2 * kGroup * (r.key_heads + r.heads)) + uint64_t(8) * kGroup * r.heads * r.paces() + uint64_t(3 + kUndo) * r.width() * 4;
}
DeltaState::DeltaState(const DeltaRule& r) {
    const size_t d = r.dim, two = size_t(2) * kGroup * 4;
    for (auto& s : S) { s.reset(r.heads * d * d * 4); touch(s); }
    k.reset(r.key_heads * two * d); delta.reset(r.heads * two * d); decay.reset(r.heads * two * r.paces()); conv.reset(size_t(3 + kUndo) * r.width() * 4);
}
size_t DeltaState::recent() const { return conv.n / (3 + kUndo) * 3; }
void DeltaState::settle(int drop, int64_t len) {
    if (held) std::memmove(conv.p, conv.p + size_t(held - drop) * (recent() / 3), recent());
    held = 0; if (len < base * kGroup) { base--; cur ^= 1; }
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
    s.settle(0, P);
    float* hist = s.conv.as<float>(); auto row = [&](int t) -> const float* { return t < 0 ? hist + size_t(3 + t) * W : in.qkv + size_t(t) * in.qkv_step; };
    const int parts = n == 1 ? 8 : 1, cw = (int)align_up(W / parts, 16);  // a single token is split by channels
    pool.split(n * parts, [&](int a, int e) { for (int i = a; i < e; i++) {
        const int t = i / parts, o = (i % parts) * cw; const float *h[4], *w[4]; if (o >= W) continue;
        for (int k = 0; k < 4; k++) { h[k] = row(t - 3 + k) + o; w[k] = L.conv.data() + size_t(k) * W + o; }
        K.conv4_silu(h, w, std::min(cw, W - o), mixd + size_t(t) * W + o);
    } });
    { const int keep = std::min(n, kUndo);  // the last inputs, enough to step back by up to kUndo tokens
      for (int i = 0; i < 3 + keep; i++) { const float* p = row(n - keep - 3 + i); if (p != hist + size_t(i) * W) std::memcpy(hist + size_t(i) * W, p, size_t(W) * 4); }
      s.held = keep; }

    const float qs = 1.0f / std::sqrt((float)d); const int64_t g0 = P / kGroup, g1 = (P + n - 1) / kGroup; const size_t two = size_t(2) * kGroup;
    pool.split(kh, [&](int a, int e) { for (int h = a; h < e; h++) {
        std::memcpy(kb + size_t(h) * all * d, s.k.as<float>() + (h * two + (g0 & 1) * kGroup) * d, size_t(had) * d * 4);
        for (int t = 0; t < n; t++) {
            const float* p = mixd + size_t(t) * W + h * d;
            K.l2_norm(p, d, r.key_eps, qs, qb + (size_t(h) * n + t) * d); K.l2_norm(p + kh * d, d, r.key_eps, 1.0f, kb + (size_t(h) * all + had + t) * d);
        }
    } });
    const size_t per = align_up((size_t(all) + 2 * n + 5 * kGroup) * d + align_up(size_t(all) * D, 16) + n, 16); float* tb = scratch(S_HEAD, per * pool.size()); std::atomic<int> next{0};
    pool.share([&](int th) {
        float *db = tb + per * th, *vb = db + size_t(all) * d, *ob = vb + size_t(n) * d, *tmp = ob + size_t(n) * d, *eb = tmp + size_t(5) * kGroup * d, *beta = eb + align_up(size_t(all) * D, 16);
        for (int h; (h = next.fetch_add(1)) < vh;) {
            const int k = r.grouped ? h / (vh / kh) : h % kh; const float *kr = kb + size_t(k) * all * d, *old_k = s.k.as<float>() + k * two * d; float *old_d = s.delta.as<float>() + h * two * d, *old_e = s.decay.as<float>() + h * two * D;
            std::memcpy(db, old_d + (g0 & 1) * kGroup * d, size_t(had) * d * 4); std::memcpy(eb, old_e + (g0 & 1) * kGroup * D, size_t(had) * D * 4);
            for (int t = 0; t < n; t++) {
                std::memcpy(vb + size_t(t) * d, mixd + size_t(t) * W + (2 * kh + h) * d, d * 4); beta[t] = sigmoid(in.beta[t * in.beta_step + h]);
                float* e = eb + size_t(had + t) * D; const float* p = in.pace + t * in.pace_step + h * D;
                if (r.channels) { std::memcpy(e, p, d * 4); K.kda_decay(e, L.dt + h * d, L.a[h], r.low, d); } else *e = std::exp(L.a[h] * std::log1p(std::exp(*p + L.dt[h])));
            }
            int cur = s.cur; int64_t base = s.base; const size_t so = size_t(h) * d * d;
            for (int t = 0; t < n;) {
                const int64_t g = (P + t) / kGroup; const int done = int((P + t) % kGroup), m = std::min(kGroup - done, n - t); const size_t r0 = size_t(g - g0) * kGroup;
                if (g != base) {
                    const bool kept = base < g0; const size_t o = kept ? size_t(base & 1) * kGroup : size_t(base - g0) * kGroup; const float *S = s.S[cur].as<float>() + so, *fk = (kept ? old_k : kr) + o * d, *fd = (kept ? old_d : db) + o * d, *fe = (kept ? old_e : eb) + o * D; float* to = s.S[cur ^ 1].as<float>() + so;
                    if (r.channels) K.kda_fold(S, to, d, fk, fd, fe); else K.gdn_fold(S, to, d, d, fk, fd, fe);
                    cur ^= 1; base = g;
                }
                const float *S = s.S[cur].as<float>() + so, *q = qb + (size_t(k) * n + t) * d, *v = vb + size_t(t) * d; float *o = ob + size_t(t) * d, *up = db + r0 * d;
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
    s.cur ^= int((g1 - s.base) & 1); s.base = g1;
}

}  // namespace mk
