// Guessing tokens with the model's own look-ahead layer: from the residual streams after one token and the token that
// follows it, the layer predicts the one after that. The main model checks every guess, so guesses change only the speed.
#include <algorithm>
#include <cmath>
#include <cstring>

#include "model.h"

namespace mk {

// Row t joins the embedding of tokens[t] with h(t), the streams after the token before it.
void Model::ahead_input(const int* tokens, int n, const std::function<const float*(int)>& h, float* res) {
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
void Model::ahead_store(State& s, const int* tokens, int64_t P, const float* all, int n) {
    const int W = c.dim * c.streams, il = c.layers; auto& A = *s.ahead; const float* before = A.h.as<float>();
    static thread_local std::vector<const int8_t*> at; if (at.size() < s.pos.size()) at.resize(s.pos.size());
    std::vector<int8_t*> fresh; std::vector<float> none; if (!A.ready) { none.resize(W); before = none.data(); }
    float *res = scratch(S_ARES, size_t(std::min(n, kChunk)) * W), *cur = scratch(S_GUESS, size_t(kChunk) * c.dim);
    for (int a = 0; a < n; a += kChunk) {
        const int m = std::min(kChunk, n - a); ahead_input(tokens + a, m, [&](int t) { return a + t ? all + size_t(a + t - 1) * W : before; }, res);
        mix(L_[il].attn_mix, res, m, cur, nullptr); quantize_all(cur, c.dim, m, c.dim, S_Q); remember(s, il, P + a, m, at.data(), fresh);
    }
    A.held = std::min(n, kUndo + 1); std::memcpy(A.h.as<float>() + W, all + size_t(n - A.held) * W, size_t(A.held) * W * 4);
}

// The likeliest tokens. The top two bits of the weights are enough to find the candidates, which are then scored in full.
void Model::quick_head(const float* x, int most, Guess& g) {
    const int V = c.vocab, tile = 4096; float* lg = scratch(S_GUESS, size_t(head_.nr) + kRows); QMat rough = head_; if (rough.fmt == Fmt::K6) rough.fmt = Fmt::T6;
    quantize_all(x, c.dim, 1, c.dim, S_Q); const QInput in = qin_[0]; mm_ready(rough, &in, 1, lg, head_.nr);
    auto better = [](auto& a, auto& b) { return a.first != b.first ? a.first > b.first : a.second < b.second; }; std::vector<int> idx(tile + 16); auto& top = g.top; top.clear();
    for (int a = 0; a < V; a += tile) {
        const int k = K.filter(lg + a, std::min(tile, V - a), (int)top.size() < most ? -1e30f : top.front().first, idx.data());
        for (int i = 0; i < k; i++) {
            const int id = a + idx[i]; if ((int)top.size() == most && lg[id] <= top.front().first) continue;
            top.push_back({lg[id], id}); std::push_heap(top.begin(), top.end(), better); if ((int)top.size() > most) { std::pop_heap(top.begin(), top.end(), better); top.pop_back(); }
        }
    }
    K.softmax(lg, V); double sum = 1, first = 0; float best = -1e30f;
    for (auto& [l, id] : top) {  // swaps each candidate's rough share of the total for the exact one
        alignas(64) float e[kRows]; K.matmul(head_, &in, 1, e, kRows, id / kRows, id / kRows + 1); const float exact = e[id % kRows]; const double w = lg[id] * std::exp(double(exact) - l);
        sum += w - lg[id]; l = exact; if (exact > best) { best = exact; first = w; }
    }
    std::sort(top.begin(), top.end(), better); g.p = first / sum;
}

bool Model::guess(State& s, int i, int token, Guess& g) {
    if (!s.ahead || !s.ahead->ready || !s.fresh.empty() || i >= kUndo) return false;
    auto& A = *s.ahead; const int il = c.layers, al = attn_index_[il]; const Layer& L = L_[il]; auto& a = s.attn[al]; auto& store = *s.kv;
    const int D = c.dim, H = c.heads, G = c.kv_heads, hd = c.head_dim, xh = c.ix_heads, xd = c.ix_dim; const int64_t N = s.mem_len, P = N + i;
    static thread_local std::vector<const int8_t*> at; if (at.size() < s.pos.size()) at.resize(s.pos.size());
    std::vector<float> cur(D), y(D), inj(c.streams), q(size_t(H) * 2 * hd), k(size_t(G) * hd), v(size_t(G) * hd), iq(size_t(xh) * xd), o(size_t(H) * hd); float* res = A.res.as<float>();
    ahead_input(&token, 1, [&](int) { return i ? res : A.h.as<float>(); }, res);
    mix(L.attn_mix, res, 1, cur.data(), inj.data()); quantize_all(cur.data(), D, 1, D, S_Q);
    mm_ready(L.q, qin_.data(), 1, q.data(), q.size()); mm_ready(L.k, qin_.data(), 1, k.data(), k.size()); mm_ready(L.v, qin_.data(), 1, v.data(), v.size()); mm_ready(L.ixq, qin_.data(), 1, iq.data(), iq.size());
    // Keys and values of guesses stay in a buffer of their own, laid out like the stored blocks.
    int8_t* d = (int8_t*)A.kv.p + size_t(i / 4) * KvStore::kBlock; uint16_t* sc = A.scale + i / 4 * 16; const int r = i & 3; alignas(64) float nk[256];
    for (int j = 0; j < G; j++) { K.rms_norm(&k[size_t(j) * hd], L.kn, hd, c.eps, nk); sc[r * 2 + j] = quantize8(nk, hd, d + (r * 2 + j) * 256); sc[8 + r * 2 + j] = quantize8(&v[size_t(j) * hd], hd, d + 2048 + (r * 2 + j) * 256); }
    for (int h = 0; h < xh; h++) K.rms_norm(&iq[size_t(h) * xd], L.ixqn, xd, c.eps, &iq[size_t(h) * xd]);
    std::vector<std::vector<int>> picked(1); select(s, a, P, iq.data(), 1, picked, N / 4); auto& pick = picked[0]; const size_t complete = pick.size(); if (N % 4) pick.push_back(s.slots[N / 4]);
    store.pin(al, pick.data(), (int)pick.size(), at.data()); std::vector<Seen> z; const uint16_t* ks = a.scale.as<uint16_t>();
    for (size_t b = 0; b < pick.size(); b++) for (int j = 0; j < (b < complete ? 4 : int(N % 4)); j++) z.push_back({at[pick[b]], ks + size_t(pick[b]) * 16, int64_t(s.pos[pick[b]]) * 4 + j, j});
    for (int j = 0; j <= i; j++) z.push_back({(int8_t*)A.kv.p + size_t(j / 4) * KvStore::kBlock, A.scale + j / 4 * 16, N + j, j & 3});
    attend(L, P, q.data(), z, o.data()); store.unpin(al, pick.data(), (int)pick.size());
    for (int h = 0; h < H; h++) K.sigmoid_mul(&o[size_t(h) * hd], &q[size_t(2 * h + 1) * hd], hd);
    mm(L.o, o.data(), o.size(), 1, y.data(), D); add_streams(res, y.data(), inj.data(), 1);
    mix(L.ffn_mix, res, 1, cur.data(), inj.data()); moe(il, cur.data(), 1, y.data()); add_streams(res, y.data(), inj.data(), 1);
    mix(ahead_mix_, res, 1, cur.data(), nullptr); quick_head(cur.data(), 32, g); return true;
}

}  // namespace mk
