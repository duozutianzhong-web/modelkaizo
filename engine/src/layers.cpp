// Building blocks shared by all models.
#include <algorithm>
#include <cmath>
#include <cstring>

#include "model.h"

namespace mk {

Model::Model(const Options& o) : pool(o.threads > 0 ? o.threads : physical_cores()), K(kernels()), opt(o) {
    ws = std::make_unique<WeightStore>(o.path, K.native_books, o.io_threads);
    vocab = (int)ws->dir.tokens.size(); tok.init(ws->dir);
}
void Model::open_weights(uint64_t work, int layers) {
    const uint64_t ram = opt.ram ? opt.ram : std::min<uint64_t>(total_ram_bytes() * 6 / 10, uint64_t(18) << 30), other = work + state_bytes();
    ws->load(ram > other ? ram - other : 0, layers);
}

float* Model::scratch(int id, size_t floats) {
    if ((size_t)id >= scr_.size()) scr_.resize(id + 1);
    auto& b = scr_[id]; if (b.n < floats * 4) b.reset(align_up(floats * 4, 64)); return b.as<float>();
}

uint16_t quantize8(const float* f, int len, int8_t* out) {
    float m = 0; for (int i = 0; i < len; i++) m = std::max(m, std::fabs(f[i]));
    const uint16_t h = float_to_half(m / 127.0f * 1.0005f); const float sc = half_to_float(h), inv = sc > 0 ? 1.0f / sc : 0;
    for (int i = 0; i < len; i++) out[i] = (int8_t)std::lrint(std::clamp(f[i] * inv, -127.0f, 127.0f));
    return h;
}

void Model::quantize_all(const float* x, size_t xs, int n, int nc, int id, int pad) {
    const size_t one_q = qinput_bytes(nc), st = one_q + (pad ? align_up(nc * 4, 64) : 0); uint8_t* b = reinterpret_cast<uint8_t*>(scratch(id, (n * st + 3) / 4));
    if ((int)qin_.size() < n) qin_.resize(n);
    auto one = [&](int i) {
        uint8_t* p = b + i * st; auto* q = (int8_t*)p; auto* qp = q + align_up(nc, 64);
        auto* sc = (float*)(qp + align_up(nc, 64)); auto* su = (int32_t*)((uint8_t*)sc + align_up(nc / 32 * 4, 64));
        const float* from = x + i * xs; if (pad) { auto* f = (float*)(p + one_q); std::memcpy(f, from, size_t(nc - pad) * 4); std::memset(f + nc - pad, 0, size_t(pad) * 4); from = f; }
        K.quantize(from, nc, q, qp, sc, su); qin_[i] = {from, q, qp, sc, su};
    };
    if (n == 1) one(0); else pool.split(n, [&](int a, int e) { for (int i = a; i < e; i++) one(i); });
}
void Model::mm_ready(const QMat& m, const QInput* in, int n, float* out, size_t os) {
    const int g = m.groups(), grain = std::max(1, g / (pool.size() * 4));
    pool.dynamic(g, grain, [&](int a, int e) { K.matmul(m, in, n, out + size_t(a) * kRows, os, a, e); });
}
void Model::mm(const QMat& m, const float* x, size_t xs, int n, float* out, size_t os) {
    if (m.fmt == Fmt::BF || m.fmt == Fmt::FF) { if ((int)qin_.size() < n) qin_.resize(n); for (int i = 0; i < n; i++) qin_[i].x = x + i * xs; }
    else quantize_all(x, xs, n, m.nc, S_Q, m.pad);
    mm_ready(m, qin_.data(), n, out, os);
}

void Model::mm_heads(const QMat& m, int heads, const float* x, size_t xs, size_t xh, int n, float* out, size_t os, size_t oh) {
    const size_t nc = m.nc, qb = qinput_bytes(m.nc), st = qb + align_up(nc * 4, 64); const int g = m.groups() / heads; const bool floats = m.fmt == Fmt::BF || m.fmt == Fmt::FF;
    uint8_t* b = floats ? nullptr : reinterpret_cast<uint8_t*>(scratch(S_QHEADS, size_t(heads) * n * st / 4));
    pool.dynamic(heads, 1, [&](int a, int e) { for (int h = a; h < e; h++) {
        std::vector<QInput> in(n);
        for (int t = 0; t < n; t++) {
            const float* from = x + t * xs + h * xh; if (floats) { in[t].x = from; continue; }
            uint8_t* p = b + (size_t(h) * n + t) * st; auto* q = (int8_t*)p; auto* qp = q + align_up(nc, 64); auto* sc = (float*)(qp + align_up(nc, 64)); auto* su = (int32_t*)((uint8_t*)sc + align_up(nc / 32 * 4, 64));
            if (m.pad) { auto* f = (float*)(p + qb); std::memcpy(f, from, (nc - m.pad) * 4); std::memset(f + nc - m.pad, 0, size_t(m.pad) * 4); from = f; }
            K.quantize(from, m.nc, q, qp, sc, su); in[t] = {from, q, qp, sc, su};
        }
        K.matmul(m, in.data(), n, out + h * oh, os, h * g, (h + 1) * g);
    } });
}

void Model::moe(const MoeRule& R, const MoeLayer& L, int il, const float* x, int n, float* y) {
    const int D = R.dim, E = R.experts, T = R.top_k, F = R.ff, RS = L.router.nr;
    auto act = [&](float* g, const float* u, int m) { R.clamp > 0 ? K.silu_mul_clamped(g, u, R.clamp, m) : K.silu_mul(g, u, m); };
    float* rl = scratch(S_ROUTER, size_t(n) * RS); mm(L.router, x, D, n, rl, RS);
    std::vector<int> pick(size_t(n) * T); std::vector<float> wt(size_t(n) * T);
    pool.split(n, [&](int a, int e) { for (int t = a; t < e; t++) {
        float* p = rl + size_t(t) * RS; if (R.sigmoid) for (int i = 0; i < E; i++) p[i] = sigmoid(p[i]); else K.softmax(p, E);
        if (L.bias) for (int i = 0; i < E; i++) p[i] += L.bias[i];  // the bias only affects the choice
        int* id = &pick[size_t(t) * T]; float* w = &wt[size_t(t) * T]; int m = 0;
        for (int i = 0; i < E; i++) {
            if (m == T && p[i] <= w[T - 1]) continue;
            int j = m < T ? m++ : T - 1; for (; j > 0 && w[j - 1] < p[i]; j--) { w[j] = w[j - 1]; id[j] = id[j - 1]; }
            w[j] = p[i]; id[j] = i;
        }
        if (L.bias) for (int j = 0; j < T; j++) w[j] -= L.bias[id[j]];
        float s = 0; for (int j = 0; j < T; j++) s += w[j];
        for (int j = 0; j < T; j++) w[j] = (R.normalize ? w[j] / s : w[j]) * R.scale;
    } });
    std::vector<std::vector<int>> by(E); std::vector<int> ids; for (int i = 0; i < n * T; i++) by[pick[i]].push_back(i);  // token * T + rank
    for (int i = 0; i < E; i++) if (!by[i].empty()) ids.push_back(i);
    const std::vector<int> order = ids; std::vector<char> ready(E);
    // If the cache cannot hold them all at once they take turns, half a cache at a time, with the next half being loaded meanwhile.
    const size_t all = order.size(), room = (size_t)ws->slots_for(il), turn = all <= room ? all : room / 2; size_t asked = 0, freed = 0;
    auto ask = [&](size_t to) { for (to = std::min(to, all); asked < to;) { const size_t m = std::min(turn, all - asked); int* p = ids.data() + asked; ws->acquire(il, p, (int)m); for (size_t i = 0; i < m; i++) ready[p[i]] = ws->resident(il, p[i]); asked += m; } };
    auto give = [&](size_t to) { if (to > freed) ws->release(il, order.data() + freed, int(to - freed)); freed = std::max(freed, to); };
    ask(1);

    const int DP = (int)align_up(D, kSuper), FP = (int)align_up(F, kSuper); quantize_all(x, D, n, DP, S_QMOE, DP - D);  // its own buffer: the shared expert below quantises again
    std::vector<QInput> in(qin_.begin(), qin_.begin() + n);
    const int H = L.sg.nr, m0 = std::min(n, kChunk); float *sg = scratch(S_SG, size_t(m0) * H), *su = scratch(S_SU, size_t(m0) * H), *sd = scratch(S_SD, size_t(m0) * D);
    if (!L.shared) std::memset(y, 0, size_t(n) * D * 4);
    for (int a = 0; a < n && L.shared; a += kChunk) {
        const int m = std::min(kChunk, n - a); mm_ready(L.sg, &in[a], m, sg, H); mm_ready(L.su, &in[a], m, su, H);
        for (int t = 0; t < m; t++) act(sg + size_t(t) * H, su + size_t(t) * H, H);
        mm(L.sd, sg, H, m, sd, D);
        pool.split(m, [&](int b, int e) { for (int t = b; t < e; t++) {
            const float* p = x + size_t(a + t) * D; float g = 0, *o = y + size_t(a + t) * D; if (L.sgate) for (int i = 0; i < D; i++) g += p[i] * L.sgate[i];
            std::memset(o, 0, D * 4); K.add_scaled(o, sd + size_t(t) * D, L.sgate ? sigmoid(g) : 1.0f, D);
        } });
    }
    // Experts are added in id order, whatever order they finish in: the result depends neither on timing nor on batching.
    struct Job { int expert, from, count, out; };
    const size_t qst = qinput_bytes(FP), per = size_t(16) * (2 * FP + D) + (16 * qst + 3) / 4; float* tb = scratch(S_QEXP, per * pool.size());
    std::vector<double> waited(pool.size() * 8); std::atomic<bool> bad{false};
    for (size_t e0 = 0; e0 < order.size();) {
        std::vector<Job> jobs; int outs = 0; size_t e1 = e0; std::vector<int> first; give(e0 / turn * turn); ask(e0 + turn + 1); const size_t end = std::min(all, (e0 / turn + 1) * turn);
        for (; e1 < end && (e1 == e0 || outs + (int)by[order[e1]].size() <= 2048); e1++) {
            const int cnt = (int)by[order[e1]].size(); first.push_back(outs); for (int i = 0; i < cnt; i += 16) jobs.push_back({order[e1], i, std::min(16, cnt - i), outs + i}); outs += cnt;
        }
        std::stable_partition(jobs.begin(), jobs.end(), [&](const Job& j) { return ready[j.expert]; });  // compute while the rest loads
        float* out = scratch(S_EXP, size_t(outs) * D); std::atomic<int> next{0};
        pool.run([&](int th) {
            float *g = tb + per * th, *u = g + 16 * FP, *r = u + 16 * FP; uint8_t* qb = (uint8_t*)(r + 16 * D);
            for (int j; (j = next.fetch_add(1)) < (int)jobs.size();) {
                const Job& J = jobs[j]; const int m = J.count, *at = &by[J.expert][J.from]; const Expert* e;
                try { if (ws->resident(il, J.expert)) e = &ws->wait(il, J.expert); else { double t0 = now_s(); e = &ws->wait(il, J.expert); waited[th * 8] += now_s() - t0; } } catch (...) { bad = true; return; }
                QInput a[16], b[16]; for (int i = 0; i < m; i++) a[i] = in[at[i] / T];
                K.matmul(e->gate, a, m, g, FP, 0, e->gate.groups()); K.matmul(e->up, a, m, u, FP, 0, e->up.groups());
                for (int i = 0; i < m; i++) {
                    float* f = g + i * FP; act(f, u + i * FP, F); std::memset(f + F, 0, size_t(FP - F) * 4);
                    uint8_t* p = qb + i * qst; auto* q = (int8_t*)p; auto* qp = q + align_up(FP, 64); auto* sc = (float*)(qp + align_up(FP, 64)); auto* sm = (int32_t*)((uint8_t*)sc + align_up(FP / 32 * 4, 64));
                    K.quantize(f, FP, q, qp, sc, sm); b[i] = {f, q, qp, sc, sm};
                }
                K.matmul(e->down, b, m, r, D, 0, e->down.groups()); std::memcpy(out + size_t(J.out) * D, r, size_t(m) * D * 4);
            }
        });
        if (bad) break;
        std::vector<std::vector<std::pair<int, int>>> adds(n); for (size_t e = e0; e < e1; e++) for (size_t i = 0; i < by[order[e]].size(); i++) adds[by[order[e]][i] / T].push_back({by[order[e]][i], first[e - e0] + (int)i});
        pool.split(n, [&](int a, int e) { for (int t = a; t < e; t++) for (auto [w, i] : adds[t]) K.add_scaled(y + size_t(t) * D, out + size_t(i) * D, wt[w], D); });
        e0 = e1;
    }
    give(asked);
    if (bad) throw std::runtime_error("reading an expert from disk failed");
    double w = 0; for (int t = 0; t < pool.size(); t++) w += waited[t * 8];
    time.io_wait += w / pool.size();
}

// The likeliest tokens. The top two bits of the weights are enough to find the candidates, which are then scored in full.
void Model::quick_head(const float* x, int most, Guess& g) {
    const int V = vocab, D = head_.nc, tile = 4096; float* lg = scratch(S_GUESS, size_t(head_.nr) + kRows); QMat rough = head_; if (rough.fmt == Fmt::K6) rough.fmt = Fmt::T6;
    quantize_all(x, D - head_.pad, 1, D, S_Q, head_.pad); const QInput in = qin_[0]; mm_ready(rough, &in, 1, lg, head_.nr);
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

}  // namespace mk
