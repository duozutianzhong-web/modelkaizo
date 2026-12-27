// The delta states of the graphics card against gdn() and gdn_fold() of the scalar kernels, bit for bit: passes of many lengths with
// tokens taken back in between, states that move from the PC to the card and back. Without a driver there is nothing to test (77).
#include <cmath>
#include <cstdio>
#include <random>

#include "gpu_delta.h"
using namespace mk;

static std::mt19937 rng(5);
static float some() { return std::normal_distribution<float>(0, 1)(rng); }
struct Held {
    std::vector<float> S, k, delta, decay; int64_t base = 0;
    explicit Held(const DeltaRule& r) : S(size_t(r.heads) * r.dim * r.dim), k(size_t(r.key_heads) * 2 * kGroup * r.dim), delta(size_t(r.heads) * 2 * kGroup * r.dim), decay(size_t(r.heads) * 2 * kGroup) {}
    DeltaSteps::Host host() { return {S.data(), k.data(), delta.data(), decay.data()}; }
    void clean(const DeltaRule& r, int64_t P) {  // places without a token that counts may hold anything
        const size_t two = 2 * kGroup, d = r.dim;
        for (size_t i = 0; i < two; i++) {
            const int64_t t = P - 1 - (P - 1 - int64_t(i) + int64_t(two) * 2) % int64_t(two); if (t >= base * kGroup && t >= 0) continue;
            for (size_t h = 0; h < size_t(r.heads); h++) { std::fill_n(&delta[(h * two + i) * d], d, 0.f); decay[h * two + i] = 0; }
            for (size_t h = 0; h < size_t(r.key_heads); h++) std::fill_n(&k[(h * two + i) * d], d, 0.f);
        }
    }
    bool operator==(const Held& o) const {
        auto same = [](const std::vector<float>& a, const std::vector<float>& b) { return !std::memcmp(a.data(), b.data(), a.size() * 4); }; return base == o.base && same(S, o.S) && same(k, o.k) && same(delta, o.delta) && same(decay, o.decay);
    }
};
struct Input { std::vector<float> k, q, v, beta, decay; };  // as DeltaSteps::add() wants them
static Input inputs(const DeltaRule& r, int n) {
    Input x; const size_t d = r.dim, G = size_t(n) * r.key_heads, H = size_t(n) * r.heads; x.k.resize(G * d); x.q.resize(G * d); x.v.resize(H * d); x.beta.resize(H); x.decay.resize(H); const Kernels& K = *kernels_by_name("scalar");
    for (auto* p : {&x.k, &x.q}) for (size_t i = 0; i < G; i++) { std::vector<float> f(d); for (float& y : f) y = some(); K.l2_norm(f.data(), int(d), 1e-6f, p == &x.k ? 1 : 1 / std::sqrt(float(d)), p->data() + i * d); }
    for (float& y : x.v) y = some();
    for (float& y : x.beta) y = 1 / (1 + std::exp(some()));
    for (float& y : x.decay) y = std::exp(-0.3f * std::fabs(some()));
    return x;
}
// As Qwen4::linear() does it.
static std::vector<float> on_pc(const DeltaRule& r, Held& s, int64_t P, int n, const Input& x) {
    const Kernels& K = *kernels_by_name("scalar"); const int d = r.dim, G = r.key_heads, H = r.heads, had = int(P % kGroup), all = had + n; const int64_t g0 = P / kGroup, g1 = (P + n - 1) / kGroup; const size_t two = 2 * kGroup;
    std::vector<float> out(size_t(n) * H * d), kr(size_t(G) * all * d), dr(size_t(all) * d), dec(all), q(size_t(n) * d), v(q), beta(n), o(q), tmp(size_t(2) * kGroup * d), part(size_t(d) * d);
    for (int h = 0; h < G; h++) { std::memcpy(&kr[size_t(h) * all * d], &s.k[(h * two + (g0 & 1) * kGroup) * d], size_t(had) * d * 4); for (int t = 0; t < n; t++) std::memcpy(&kr[(size_t(h) * all + had + t) * d], &x.k[(size_t(t) * G + h) * d], d * 4); }
    auto keep = [&](auto&& copy) { for (int64_t g = std::max(g0, g1 - 1); g <= g1; g++) { const size_t f = size_t(g - g0) * kGroup, m = std::min<size_t>(kGroup, all - f); copy(size_t(g & 1) * kGroup, f, m); } };
    for (int h = 0; h < H; h++) {
        float *S = &s.S[size_t(h) * d * d], *key = &kr[size_t(h % G) * all * d];
        for (int64_t g = s.base; g < g0; g++) { const size_t f = size_t(g & 1) * kGroup; K.gdn_fold(S, S, d, d, &s.k[(h % G * two + f) * d], &s.delta[(h * two + f) * d], &s.decay[h * two + f]); }
        std::memcpy(dr.data(), &s.delta[(h * two + (g0 & 1) * kGroup) * d], size_t(had) * d * 4); std::memcpy(dec.data(), &s.decay[h * two + (g0 & 1) * kGroup], had * 4);
        for (int t = 0; t < n; t++) { std::memcpy(&q[size_t(t) * d], &x.q[(size_t(t) * G + h % G) * d], d * 4); std::memcpy(&v[size_t(t) * d], &x.v[(size_t(t) * H + h) * d], d * 4); beta[t] = x.beta[size_t(t) * H + h]; dec[had + t] = x.decay[size_t(t) * H + h]; }
        for (int t = 0; t < n;) {
            const int64_t g = (P + t) / kGroup; const int done = int((P + t) % kGroup), m = std::min(kGroup - done, n - t); const size_t r0 = size_t(g - g0) * kGroup;
            if (g > g0) { const size_t w = r0 - kGroup; float* to = g < g1 ? S : part.data(); K.gdn_fold(S, to, d, d, key + w * d, &dr[w * d], &dec[w]); S = to; }
            GdnHead a; a.S = S; a.dk = a.dv = d; a.done = done; a.n = m; a.k = key + r0 * d; a.decay = &dec[r0]; a.delta = &dr[r0 * d]; a.q = &q[size_t(t) * d]; a.v = &v[size_t(t) * d]; a.beta = &beta[t]; a.out = &o[size_t(t) * d]; a.tmp = tmp.data(); K.gdn(a); t += m;
        }
        keep([&](size_t to, size_t f, size_t m) { std::memcpy(&s.delta[(h * two + to) * d], &dr[f * d], m * d * 4); std::memcpy(&s.decay[h * two + to], &dec[f], m * 4); });
        for (int t = 0; t < n; t++) std::memcpy(&out[(size_t(t) * H + h) * d], &o[size_t(t) * d], d * 4);
    }
    keep([&](size_t to, size_t f, size_t m) { for (int h = 0; h < G; h++) std::memcpy(&s.k[(h * two + to) * d], &kr[(size_t(h) * all + f) * d], m * d * 4); });
    s.base = std::max(g0, g1 - 1); return out;
}
static std::vector<float> on_card(Gpu& g, DeltaSteps& steps, Gpu::Block at, int64_t& base, const DeltaRule& r, int64_t P, int n, const Input& x) {
    size_t end = 4; std::memset(g.there(), 0, end); auto send = [&](const std::vector<float>& f) { std::memcpy(g.there() + end, f.data(), f.size() * 4); const size_t from = end; end += f.size() * 4; return uint32_t(from / 4); };
    const uint32_t k = send(x.k), q = send(x.q), v = send(x.v), beta = send(x.beta), decay = send(x.decay); const size_t in = end, out = size_t(n) * r.heads * r.dim * 4;
    g.begin(); g.up(0, in); g.then(); steps.add(at, base, r, P, n, k, q, v, uint32_t(r.heads * r.dim), beta, decay, uint32_t(in / 4), uint32_t((in + out) / 4)); g.then(); g.down(in, out); g.run();
    std::vector<float> o(out / 4); std::memcpy(o.data(), g.back() + in, out); return o;
}
static bool same(Gpu& g, DeltaSteps& steps, const DeltaRule& r) {
    Held pc(r), back(r); const auto at = g.room(DeltaSteps::bytes(r)); const size_t W = size_t(256) * r.dim * 4 * (2 * r.key_heads + 2 * r.heads) + size_t(256) * 8 * r.heads + DeltaSteps::work(r, 256) + 4; g.work(W);
    int64_t P = 0, base = 0; const int sizes[] = {1, 3, 16, 17, 40, 256}; bool ok = true;
    auto pass = [&](int n) { const Input x = inputs(r, n); const auto a = on_pc(r, pc, P, n, x), b = on_card(g, steps, at, base, r, P, n, x); ok = ok && !std::memcmp(a.data(), b.data(), a.size() * 4) && base == pc.base; P += n; };
    auto equal = [&] { steps.get(at, r, back.host()); back.base = base; pc.clean(r, P); back.clean(r, P); ok = ok && pc == back; };
    for (int i = 0; i < 40; i++) { const int n = i < 20 ? 1 : i < 26 ? sizes[i - 20] : sizes[rng() % 6]; pass(n); if (rng() % 2) P -= rng() % (std::min(n, kUndo) + 1); if (i % 8 == 7) equal(); }
    for (int n : {16, 16}) { pass(n); P -= 16; pass(n); }  // whole groups taken back, and two that wait
    equal(); { const Input x = inputs(r, 40); const auto a = on_pc(r, pc, P, 40, x), b = on_pc(r, back, P, 40, x); P += 40; pc.clean(r, P); back.clean(r, P); ok = ok && a == b && pc == back; }  // the PC goes on with what the card had
    steps.put(at, r, pc.host()); base = pc.base; for (int n : {1, 17, 3}) pass(n);
    equal(); std::printf("%2d heads, %2d of keys, of %3d, %4d tokens: %s\n", r.heads, r.key_heads, r.dim, int(P), ok ? "same bits" : "NOT the same"); return ok;
}
int main() {
    std::string why; const auto all = Gpu::list(why); if (all.empty()) { std::printf("%s\n", why.c_str()); return 77; }
    int bad = 0;
    for (int which = 0; which < (int)all.size(); which++) {
        auto g = Gpu::open(which, uint64_t(1) << 30, why); std::printf("%s\n", all[which].name.c_str()); if (!g) { std::printf("%s\n", why.c_str()); bad++; continue; }
        DeltaSteps steps(*g); for (int d : {64, 128}) { bad += !same(*g, steps, {2, 4, d, 1e-6f}); bad += !same(*g, steps, {16, 32, d, 1e-6f}); }
        try { DeltaRule r{2, 4, 64, 1e-6f}; r.channels = true; int64_t base = 0; steps.add({}, base, r, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0); bad++; std::printf("takes a rule it does not know\n"); } catch (const GpuError&) {}
    }
    return bad != 0;
}
