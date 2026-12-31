// Whole passes of Qwen4 on the graphics card against those of the scalar kernels, bit for bit: test_gpu_pass MODEL.mkp TOKENS [PLACES [CARD [RAM]]]
// PLACES: for blocks of the attention memory on the card, by layer. RAM: of the engine, in GB. CARD: MB of its memory for experts; without it their products are left to the processor. Without a driver there is nothing to test (77).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>

#include "gpu_moe.h"
#include "gpu_pass.h"
using namespace mk;
#include "gpu/words.inl"

struct HostExperts : GpuExperts {  // stops the pass for each layer
    Gpu& g; Qwen4& m; const Kernels& K; int shader, n_ = 0; uint32_t picks_ = 0, x_ = 0; Gpu::Block none; std::vector<float> outs;
    HostExperts(Gpu& g, Qwen4& m) : g(g), m(m), K(*kernels_by_name("card")), shader(g.shader(k_try_stop, sizeof k_try_stop)), none(g.room(4)) {}
    void look(int, uint32_t stage, uint32_t picks, int n, uint32_t x, uint32_t) override {
        n_ = n; picks_ = picks; x_ = x; g.down(size_t(picks) * 4, size_t(n) * 2 * m.c.top_k * 4); g.down(size_t(x) * 4, size_t(n) * m.c.dim * 4);
        const uint32_t push[4] = {stage, 0, none.at, 0}; g.step(shader, {}, none.arena, push, sizeof push, 1);
    }
    std::vector<float> times(const QMat& w, const std::vector<float>& x) const {
        std::vector<float> in(w.nc), out(w.nr); std::copy_n(x.begin(), std::min<size_t>(x.size(), w.nc), in.begin()); std::vector<int8_t> q(w.nc), p(w.nc); std::vector<float> s(w.nc / 32); std::vector<int32_t> u(w.nc / 16);
        QInput i{in.data(), nullptr, nullptr, nullptr, nullptr}; if (!Gpu::floats(w.fmt)) { K.quantize(in.data(), w.nc, q.data(), p.data(), s.data(), u.data()); i = {in.data(), q.data(), p.data(), s.data(), u.data()}; }
        K.matmul(w, &i, 1, out.data(), w.nr, 0, w.groups()); return out;
    }
    void supply(int layer, const GpuRun::Report&) override {
        const int D = m.c.dim, T = m.c.top_k; outs.assign(size_t(n_) * T * D, 0); const auto* x = reinterpret_cast<const float*>(g.back() + size_t(x_) * 4); const auto* pick = reinterpret_cast<const uint32_t*>(g.back() + size_t(picks_) * 4);
        for (int i = 0; i < n_ * T; i++) {
            int id = int(pick[i / T * 2 * T + i % T]); m.ws->acquire(layer, &id, 1); m.ws->send(); const Expert& e = m.ws->wait(layer, id); const std::vector<float> in(x + size_t(i / T) * D, x + size_t(i / T + 1) * D);
            auto a = times(e.gate, in), b = times(e.up, in); K.silu_mul(a.data(), b.data(), m.c.ff); a.resize(m.c.ff); const auto y = times(e.down, a); std::copy_n(y.begin(), D, &outs[size_t(i) * D]); m.ws->release(layer, &id, 1);
        }
    }
    void compute(int, uint32_t, uint32_t, int, uint32_t to) override { if (outs.empty()) return; std::memcpy(g.there() + size_t(to) * 4, outs.data(), outs.size() * 4); g.up(size_t(to) * 4, outs.size() * 4); g.then(); outs.clear(); }
};

std::vector<uint64_t> hashes(const Qwen4& m, const std::vector<int>& ids, int P, int n) {  // as Qwen4::ngram_rows()
    const Config& c = m.c; const auto &mul = m.ws->dir.list("ple.layer_multipliers"), &off = m.ws->dir.list("ple.head_offsets"), &size = m.ws->dir.list("ple.head_vocab_sizes"); std::vector<uint64_t> rows; const int per = c.ngram_heads / (c.ngram - 1);
    for (int t = P; t < P + n; t++) {
        uint64_t x = uint64_t(ids[t]) * uint64_t(mul[0]); bool cut = false;
        for (int g = 1; g < c.ngram; g++) {
            const int64_t v = cut || t < g ? c.ple_eos : ids[t - g]; cut = cut || v == c.ple_eos; x ^= uint64_t(v) * uint64_t(mul[g]);
            for (int h = (g - 1) * per; h < g * per; h++) rows.push_back(x % uint64_t(size[h]) + uint64_t(off[h]));
        }
    }
    return rows;
}

struct Few : GpuExperts {  // as if the card had room for the experts of so many tokens at a time
    GpuExperts& all; const int most; Few(GpuExperts& all, int most) : all(all), most(most) {}
    void look(int l, uint32_t stage, uint32_t picks, int n, uint32_t x, uint32_t record) override { all.look(l, stage, picks, n, x, record); }
    void supply(int l, const GpuRun::Report& r) override { all.supply(l, r); }
    void compute(int l, uint32_t picks, uint32_t record, int n, uint32_t outs) override { all.compute(l, picks, record, n, outs); }
    int bring(int l, const uint32_t* picks, int n) override { return all.bring(l, picks, std::min(n, most)); }
    void lend(const GpuAttention::Used& used) override { all.lend(used); }
    void count(int l, const uint32_t* picks, int n) override { all.count(l, picks, n); }
    void expect(int l) override { all.expect(l); }
    void done(int n, bool whole) override { all.done(n, whole); }
};

int main(int argc, char** argv) {
    if (argc < 3) { std::printf("needs a model and a number of tokens\n"); return 77; }
    std::string why; auto g = Gpu::open(0, 0, why); if (!g) { std::printf("%s\n", why.c_str()); return 77; }
#ifdef _WIN32
    _putenv_s("MK_ISA", "card");
#else
    setenv("MK_ISA", "card", 1);
#endif
    Options o; o.path = argv[1]; o.ram = argc > 5 ? uint64_t(std::atof(argv[5]) * 1e9) : 3000000000u; o.context = 4096; o.threads = 2; const auto model = open_model(o); auto& m = dynamic_cast<Qwen4&>(*model); const Config& c = m.c;
    std::mt19937 rng(7); std::vector<int> ids(std::atoi(argv[2])); for (int& i : ids) i = int(rng() % m.ws->dir.embed.rows);
    std::unique_ptr<GpuExperts> experts; uint32_t words = GpuRun::kReport;  // the PC's, or with a fourth argument the card's own in that many MB
    if (argc > 4) { experts = std::make_unique<GpuMoe>(*g, *m.ws, c, uint64_t(std::atof(argv[4]) * 1e6)); words = GpuMoe::words(c, int(m.ws->dir.experts.size())); } else experts = std::make_unique<HostExperts>(*g, m);
    const GpuPass::Size size{16, words, 1024, argc > 3 ? std::atoi(argv[3]) : 1024}; const uint64_t least = GpuPass::bytes(c, *m.ws, size), before = g->used();
    GpuPass pass(*g, c, *m.ws, size, *experts); pass.settle(); const uint64_t took = g->used() - before; std::printf("%.1f MB on the card besides experts, %.1f MB expected\n", took / 1e6, least / 1e6);
    const auto state = m.new_state("", {}); auto& s = static_cast<Qwen4State&>(*state); pass.open(s); std::vector<int32_t> slots; for (int i = 0; i < 1024; i++) slots.push_back(i); int bad = g->ram() > 2 * ((uint64_t(32) << 20) + GpuPass::for_blocks(c, size)) + (argc < 5 ? 0 : uint64_t(65) << 20), passes = 0, lists[2] = {}; double time[2] = {}; bad += argc < 5 && (took > least + (uint64_t(1) << 20) || least > took + (uint64_t(1) << 20)); const int V = m.vocab_out(); std::vector<float> want(size_t(16) * V), embed(size_t(16) * c.dim), hashed(size_t(16) * c.ple_dim);
    const int layers = int(std::count(c.linear.begin(), c.linear.end(), 0));
    const auto block = [&](int l, int slot, uint8_t* to) {
        std::vector<const int8_t*> at(1024); s.kv->pin(l, &slot, 1, at.data()); std::memcpy(to, at[slot], KvStore::kBlock); s.kv->unpin(l, &slot, 1); std::memcpy(to + KvStore::kBlock, s.attn[l].scale.as<uint16_t>() + size_t(slot) * 16, 32);
    };
    int guesses = 0, other = 0; double apart = 0;
    const int sizes[] = {1, 3, 16, 1, 1, 7, 2, 5};
    for (int P = 0, turn = 0; P < (int)ids.size(); turn++) {
        const int n = std::min<int>(sizes[turn % 8], int(ids.size()) - P), stay = turn % 5 == 3 ? n / 2 : n;  // sometimes only some of the tokens stay
        m.forward(s, &ids[P], n, want.data(), n); std::vector<uint64_t> rows(ids.begin() + P, ids.begin() + P + n); m.ws->read_rows(m.ws->dir.embed, m.ws->file(), rows.data(), n, embed.data(), c.dim);
        rows = hashes(m, ids, P, n); m.ws->read_rows(m.ws->dir.ngram, m.ws->ngram_file(), rows.data(), int(rows.size()), hashed.data(), m.ws->dir.ngram.dim);
        for (const bool cut : {turn % 2 == 0, turn % 2 != 0}) {  // all at once and a list for each stage: one takes back what the other one did
            pass.share() = cut ? GpuShare{1, 0} : GpuShare{1e9, 1e9}; const double t = now_s(); const int k = pass.run({P, P, n, n, embed.data(), hashed.data(), slots.data() + P / 4}, block); time[cut] += now_s() - t; lists[cut] += k; if (cut ? k < 10 : pass.share().most < 100) { std::printf("%d lists, and %g stages in the next\n", k, pass.share().most); bad++; }
            size_t off = 0; double worst = 0; for (size_t i = 0; i < size_t(n) * V; i++) if (std::memcmp(&want[i], pass.logits() + i, 4)) { off++; worst = std::max(worst, std::fabs(double(want[i]) - pass.logits()[i])); }
            if (off) { std::printf("pass %d, %d tokens after %d: %zu of %zu logits differ, by %g at most\n", turn, n, P, off, size_t(n) * V, worst); bad++; }
        }
        if (bad > 3) break;
        passes++; if (turn % 3) pass.share() = {1, 0};  // for the guesses
        m.accept(s, stay); P += stay;
        for (int l = 0; l < layers; l++) for (int b = (P - stay) / 4; b < P / 4; b++) {
            uint8_t mine[GpuAttention::kBlock], theirs[GpuAttention::kBlock]; pass.attention().get(l, b, mine); block(l, b, theirs); if (std::memcmp(mine, theirs, sizeof mine)) { std::printf("block %d of attention layer %d differs\n", b, l); bad++; }
        }
        for (int i = 0, token = ids[P % ids.size()]; i < 1 + turn % 5 && pass.ahead(); i++) {  // a guess after each, all of which the next pass takes back
            Guess want; if (!m.guess(s, i, token, want)) break;
            const uint64_t row = uint64_t(token); m.ws->read_rows(m.ws->dir.embed, m.ws->file(), &row, 1, embed.data(), c.dim); const int half = m.ws->mat("output.weight").groups() / 2;
            pass.guess({P + i, P + i, embed.data(), slots.data() + (P + i) / 4, {{0, half}, {half, INT_MAX}}}, block); guesses++;
            double off = 0; const auto [first, best] = want.top[0]; for (auto [l, id] : want.top) { const double d = std::fabs((double(l) - first) - (double(pass.logits()[id]) - pass.logits()[best])); if (!(d <= off)) off = d; }  // the engine gives them up to a constant
            const bool same = off < 1e-5; if (same) apart = std::max(apart, off);
            other += !same; if (!same && ((P + i + 1) / 4 <= c.ix_budget / 4 || (P + i + 1) / 4 == P / 4)) { std::printf("guess %d after %d is another one, by %g\n", i, P, off); bad++; }
            token = want.top[0].second;
        }
        if (turn % 7 == 4) {  // the PC goes on with what the card gives back, for some tokens alone, and hands the conversation over again
            for (auto& l : s.lin) { for (Buffer* b : {&l.S, &l.k, &l.delta, &l.conv}) std::memset(b->p, 0, b->n); std::fill(l.decay.begin(), l.decay.end(), 0.0f); }
            std::memset(s.ple.p, 0, s.ple.n); if (s.ahead) std::memset(s.ahead->h.p, 0, s.ahead->h.n);
            pass.close(s); const int more = std::min<int>(1 + turn % 6, int(ids.size()) - P); if (more) { m.forward(s, &ids[P], more, nullptr, 0); m.accept(s, more); P += more; } pass.open(s);
        }
    }
    if (argc > 4) {  // many tokens layer by layer, after some others; then a pass that takes some of them back. With so few places for blocks that those of its own beginning go
        const int before = 901, L = 230, back = 5, more = 7, N = before + L + more; std::vector<int> all(N); for (int& i : all) i = int(rng() % m.ws->dir.embed.rows); const int64_t P = before; const size_t D = size_t(c.dim), E = size_t(c.ple_dim);
        const auto first = m.new_state("", {}), whole = m.new_state("", {}); auto &a = static_cast<Qwen4State&>(*first), &b = static_cast<Qwen4State&>(*whole); std::vector<float> want(size_t(L) * V), then(size_t(more) * V), got(want), in(N * D), rows(N * E);
        for (auto* x : {&a, &b}) for (int at = 0, k; at < before; at += k) { k = std::min(200, before - at); m.forward(*x, &all[at], k, nullptr, 0); m.accept(*x, k); } m.forward(b, &all[before], L, want.data(), L); std::vector<uint64_t> r(all.begin(), all.end()); m.ws->read_rows(m.ws->dir.embed, m.ws->file(), r.data(), N, in.data(), c.dim);
        const auto theirs = [&](int l, int slot, uint8_t* to) { std::vector<const int8_t*> at(1024); b.kv->pin(l, &slot, 1, at.data()); std::memcpy(to, at[slot], KvStore::kBlock); b.kv->unpin(l, &slot, 1); std::memcpy(to + KvStore::kBlock, b.attn[l].scale.as<uint16_t>() + size_t(slot) * 16, 32); };
        r = hashes(m, all, 0, N); m.ws->read_rows(m.ws->dir.ngram, m.ws->ngram_file(), r.data(), int(r.size()), rows.data(), m.ws->dir.ngram.dim);
        std::vector<uint8_t> blocks_then(size_t(layers) * (N / 4) * GpuAttention::kBlock); const auto at_first = [&](int l, int block) { return &blocks_then[(size_t(l) * (N / 4) + block) * GpuAttention::kBlock]; };
        for (int l = 0; l < layers; l++) for (int64_t i = 0; i < (P + L) / 4; i++) theirs(l, int(i), at_first(l, int(i)));  // the last ones change below
        for (const int most : {1000, 40}) for (const bool cut : {false, true}) {
            const size_t waiting = pass.waiting(); const GpuPass::Size narrow{16, words, 1024, c.ix_budget / 4 * 16 + 12}; std::unique_ptr<GpuMoe> tight;  // with few experts, of which some lie where the attention memory grows
            if (cut) { uint64_t least = uint64_t(1) << 20; for (size_t l = 0; l < m.ws->dir.experts.size(); l++) least = std::max(least, m.ws->dir.expert_size(int(l)) * 50); tight = std::make_unique<GpuMoe>(*g, *m.ws, c, least, nullptr, align_up(GpuPass::remembers(*g, c, narrow), kPage), align_up(L * waiting, kPage)); if (!tight->store.lent()) { std::printf("nothing is lent\n"); bad++; } }
            Few few(cut ? *tight : *experts, most); GpuPass pass(*g, c, *m.ws, narrow, few); g->overwrite(); pass.widen(L, !cut); pass.settle(cut ? tight->store.ground() : std::nullopt); const int open = cut ? tight->store.open() : 0; pass.open(a); if (cut && tight->store.open() >= open) { std::printf("a conversation takes no place\n"); bad++; } int blocks = 0, wrong = 0, chose = 0; if (cut) pass.share(true) = {1, 0};
            pass.read({{P, P, L, L, &in[before * D], &rows[before * E], slots.data() + P / 4}, got.data(), [&](int l, int i, const uint8_t* x, const uint8_t*) { blocks++; wrong += std::memcmp(x, at_first(l, int(P / 4) + i), GpuAttention::kBlock) != 0; },
                [&](int, int, const std::vector<int>& s) { chose += int(s.size()) == c.ix_budget / 4; }, {}}, theirs);
            const int done = int((P + L) / 4 - P / 4) * layers; const bool same = !std::memcmp(want.data(), got.data(), want.size() * 4); std::printf("%d tokens at once, experts for %d at a time: %s, %d of %d blocks, %d of them wrong, %d choices\n", L, most, same ? "same bits" : "OTHER logits", blocks, done, wrong, chose); bad += !same || blocks != done || wrong || !chose;
            if (int(b.fresh.size()) == L) { m.accept(b, L - back); for (int i = 0; i < more; i++) all[before + L - back + i] = all[before + L + i]; r = hashes(m, all, before + L - back, more); }
            std::vector<float> e(more * D), h(more * E); m.ws->read_rows(m.ws->dir.ngram, m.ws->ngram_file(), r.data(), int(r.size()), h.data(), m.ws->dir.ngram.dim); std::copy_n(&in[(before + L) * D], more * D, e.begin());
            if (b.len() == P + L - back && b.fresh.empty()) m.forward(b, &all[before + L - back], more, then.data(), more);
            pass.run({P + L - back, P + L - back, more, more, e.data(), h.data(), slots.data() + (P + L - back) / 4}, theirs); if (std::memcmp(then.data(), pass.logits(), then.size() * 4)) { std::printf("OTHER logits after %d were taken back\n", back); bad++; }
        }
    }
    std::printf("%d passes in %.1f lists each, %.1f ms, and in %.1f lists, %.1f ms; %d guesses, the same up to %.1g but for %d that looked at other blocks: %s\n", passes, double(lists[0]) / passes, time[0] * 1000 / passes, double(lists[1]) / passes, time[1] * 1000 / passes, guesses, apart, other, bad ? "NOT the same" : "same bits"); return bad != 0;
}
