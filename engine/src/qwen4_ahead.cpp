// Guessing tokens with the model's own look-ahead layer: from the residual streams after one token and the token that
// follows it, the layer predicts the one after that. The main model checks every guess, so guesses change only the speed.
#include <algorithm>
#include <cmath>
#include <cstring>

#include "qwen4.h"

namespace mk {

// Row t joins the embedding of tokens[t] with h(t), the streams after the token before it.
void Qwen4::ahead_input(const int* tokens, int n, const std::function<const float*(int)>& h, float* res) {
    const int D = c.dim, S = c.streams, step = 64; float* in = scratch(S_AIN, size_t(std::min(n, step)) * S * 2 * D);
    for (int a = 0; a < n; a += step) {
        const int m = std::min(step, n - a);
        pool.split(m, [&](int from, int to) { std::vector<float> e(D); for (int t = from; t < to; t++) {
            const uint64_t row = tokens[a + t]; ws->read_rows(ws->dir.embed, ws->file(), &row, 1, e.data(), D); const float* p = h(a + t); K.rms_norm(e.data(), ahead_en_, D, c.eps, e.data());
            for (int s = 0; s < S; s++) { float* o = in + (size_t(t) * S + s) * 2 * D; std::memcpy(o, e.data(), D * 4); K.rms_norm(p + s * D, ahead_hn_ + s * D, D, c.eps, o + D); }
        } });
        mm(ahead_in_, in, 2 * D, m * S, res + size_t(a) * S * D, D);
    }
}

// Runs after the main layers: puts the new tokens into the layer's attention memory. Nothing else of it is needed for them.
void Qwen4::ahead_store(Lanes lanes, const int* tokens, const float* all, int n) {
    const int W = c.dim * c.streams, il = c.layers; Lane own; std::vector<float> none; Fresh fresh;
    static thread_local std::vector<const int8_t*> at; for (auto& l : lanes) { if (at.size() < l.s->pos.size()) at.resize(l.s->pos.size()); if (!l.s->ahead->ready) none.resize(W); }
    float *res = scratch(S_ARES, size_t(std::min(n, kChunk)) * W), *cur = scratch(S_GUESS, size_t(kChunk) * c.dim);
    for (int a = 0; a < n; a += kChunk) {
        const int m = std::min(kChunk, n - a); const Lanes ls = part(lanes, a, m, own);
        ahead_input(tokens + a, m, [&](int t) { const Lane& l = ls[whose(ls, t)]; return l.at + t > l.first ? all + size_t(a + t - 1) * W : l.s->ahead->ready ? l.s->ahead->h.as<float>() : none.data(); }, res);
        mix(L_[il].attn_mix, res, m, cur, nullptr); remember(ls, il, cur, m, at.data(), fresh);
    }
    for (auto& l : lanes) { auto& A = *l.s->ahead; A.held = std::min(l.n, kUndo + 1); std::memcpy(A.h.as<float>() + W, all + size_t(l.first + l.n - A.held) * W, size_t(A.held) * W * 4); }
}

bool Qwen4::guess(State& base, int i, int token, Guess& g) {
    auto& s = static_cast<Qwen4State&>(base);
    if (!s.ahead || !s.ahead->ready || !s.fresh.empty() || i >= kUndo) return false;
    auto& A = *s.ahead; const int il = c.layers, al = attn_index_[il]; const Layer& L = L_[il]; 
    const int D = c.dim, H = c.heads, G = c.kv_heads, hd = c.head_dim, xh = c.ix_heads, xd = c.ix_dim; const int64_t P = s.mem_len + i;
    std::vector<float> cur(D), y(D), inj(c.streams), q(size_t(H) * 2 * hd), k(size_t(G) * hd), v(size_t(G) * hd), iq(size_t(xh) * xd), o(size_t(H) * hd); float* res = A.res.as<float>();
    ahead_input(&token, 1, [&](int) { return i ? res : A.h.as<float>(); }, res);
    mix(L.attn_mix, res, 1, cur.data(), inj.data()); { const Inputs in = places(cur.data(), D, 1, D, 0, S_Q); pool.steps(nullptr, filling(in), products(in, Product{&L.q, q.data(), q.size()}, Product{&L.k, k.data(), k.size()}, Product{&L.v, v.data(), v.size()}, Product{&L.ixq, iq.data(), iq.size()})); }
    // Keys and values of guesses stay in a buffer of their own, laid out like the stored blocks.
    int8_t* d = (int8_t*)A.kv.p + size_t(i / 4) * KvStore::kBlock; uint16_t* sc = A.scale + i / 4 * 16; const int r = i & 3; alignas(64) float nk[256];
    for (int j = 0; j < G; j++) { K.rms_norm(&k[size_t(j) * hd], L.kn, hd, c.eps, nk); sc[r * 2 + j] = quantize8(nk, hd, d + (r * 2 + j) * 256); sc[8 + r * 2 + j] = quantize8(&v[size_t(j) * hd], hd, d + 2048 + (r * 2 + j) * 256); }
    std::vector<int8_t> qi(iq.size()); std::vector<float> qs(xh), qh(size_t(H) * hd); index_query(iq.data(), L, P, qi.data(), qs.data()); query(L, P, q.data(), qh.data());
    gather_guess(s, al, i, qi.data(), qs.data(), A.kv.p, A.scale, looker(qh.data(), o.data()));
    for (int h = 0; h < H; h++) K.sigmoid_mul(&o[size_t(h) * hd], &q[size_t(2 * h + 1) * hd], hd);
    std::vector<float> to(c.streams); mm(L.o, o.data(), o.size(), 1, y.data(), D); mix(L.ffn_mix, res, 1, cur.data(), to.data(), nullptr, {y.data(), inj.data()});
    moe(rule_, L.moe, il, cur.data(), 1, y.data()); mix(ahead_mix_, res, 1, cur.data(), nullptr, nullptr, {y.data(), to.data()}); quick_head(cur.data(), 32, g); return true;
}

}  // namespace mk
