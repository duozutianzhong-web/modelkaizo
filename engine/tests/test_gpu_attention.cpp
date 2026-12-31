// The attention of gpu_attention.h against a plain use of the scalar kernels, bit for bit: conversations that grow and step back, few and
// many blocks, equal scores, free slots, blocks that are not on the card. Without a driver there is nothing to test (77).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <random>

#include "gpu_attention.h"
#include "model.h"
using namespace mk;

namespace {
constexpr int kDim = 256, kIx = 128, kRot = 32, kN = GpuAttention::kTokens;
const Kernels& K = *kernels_by_name("scalar");
using Shape = GpuAttention::Shape; using Where = GpuAttention::Where; using Floats = std::vector<float>;
struct Block { int8_t data[4096]; uint16_t scale[16]; };
static_assert(sizeof(Block) == GpuAttention::kBlock);

struct Angles {
    Floats low, high; std::vector<Where> where;  // where: of each token, or none
    Angles() : low(1024 * 64), high(2048 * 64) { for (int i = 0; i < kRot; i++) { const double f = std::pow(1e6, -i / double(kRot)); for (int k = 0; k < 2; k++) for (int p = 0; p < (k ? 2048 : 1024); p++) { float* t = &(k ? high : low)[size_t(p) * 64 + i]; const double a = p * (k ? 1024.0 : 1.0) * f; t[0] = float(std::cos(a)); t[kRot] = float(std::sin(a)); } } }
    void at(int64_t count, float* cs, float* sn) const {
        const Where w = where.empty() ? Where{uint32_t(count), 0, 0} : where[count];
        for (int d = 0; d < 3; d++) { const uint32_t p = w.time + (d == 1 ? w.row : d == 2 ? w.col : 0); float c[kRot], s[kRot]; const float *a = &high[size_t(p >> 10) * 64], *b = &low[size_t(p & 1023) * 64]; K.rope_angles(a, a + kRot, b, b + kRot, kRot, c, s); for (int k = d; k < kRot; k += 3) { cs[k] = c[k]; sn[k] = s[k]; } }
    }
    void turn(float* f, int64_t count) const { float cs[kRot], sn[kRot]; at(count, cs, sn); for (int i = 0; i < kRot; i++) { const float a = f[i], b = f[i + kRot]; f[i] = a * cs[i] - b * sn[i]; f[i + kRot] = b * cs[i] + a * sn[i]; } }
};
// One layer as qwen4.cpp and block_memory.cpp have it.
struct Layer {
    Floats kn, qn, ixqn, ixkn, scale, raw; std::vector<uint8_t> index; std::map<int, Block> block; std::function<Block(int)> made;  // made: gives the blocks that no pass has written yet
    Block& at(int slot) { if (auto i = block.find(slot); i != block.end()) return i->second; return block[slot] = made ? made(slot) : Block{}; }
};
struct Input { Floats k, v, ix_k, q, ix_q; };
struct Output { std::vector<std::vector<int>> choice; std::vector<uint8_t> record, input; };
struct Conversation { std::vector<int32_t> slots, ranks, free; int64_t P = 0; };

class Plain {
public:
    Plain(const Shape& s, const Angles& a) : s_(s), a_(a) {}
    Output pass(Layer& L, const Conversation& c, int n, const Input& in) const {
        Output r; const int64_t P = c.P; const int H = s_.heads, X = s_.ix_heads;
        for (int t = 0; t < n; t++) {
            Block& b = L.at(c.slots[(P + t) / 4]); const int row = int((P + t) & 3); float f[kDim];
            for (int g = 0; g < 2; g++) { K.rms_norm(&in.k[(size_t(t) * 2 + g) * kDim], L.kn.data(), kDim, s_.eps, f); b.scale[row * 2 + g] = quantize8(f, kDim, b.data + (row * 2 + g) * kDim); b.scale[8 + row * 2 + g] = quantize8(&in.v[(size_t(t) * 2 + g) * kDim], kDim, b.data + 2048 + (row * 2 + g) * kDim); }
            L.raw.resize(std::max(L.raw.size(), size_t(P + t + 1) * kIx)); std::copy_n(&in.ix_k[size_t(t) * kIx], kIx, &L.raw[size_t(P + t) * kIx]);
        }
        for (int64_t b = P / 4; b < (P + n) / 4; b++) {
            float m[kIx] = {}; int8_t q[kIx]; uint16_t h[2] = {}; const int slot = c.slots[b]; for (int j = 0; j < 4; j++) K.add_scaled(m, &L.raw[size_t(b * 4 + j) * kIx], 0.25f, kIx);
            K.rms_norm(m, L.ixkn.data(), kIx, s_.eps, m); h[0] = quantize8(m, kIx, q); r.record.insert(r.record.end(), q, q + kIx); r.record.insert(r.record.end(), (uint8_t*)h, (uint8_t*)(h + 2));
            for (int i = 0; i < kIx; i++) m[i] = q[i] * half_to_float(h[0]);
            a_.turn(m, b * 4); L.scale[slot] = half_to_float(quantize8(m, kIx, q)); for (int i = 0; i < kIx; i++) L.index[size_t(slot / 16) * 16 * kIx + i / 4 * 64 + slot % 16 * 4 + (i & 3)] = uint8_t(q[i] + 128);
        }
        const size_t each = Gpu::input_bytes(Fmt::K6, H * kDim); r.input.resize(each * n); const int groups = int(c.ranks.size() / 16); Floats score(c.ranks.size());
        for (int t = 0; t < n; t++) {
            const int64_t end = P + t + 1; std::vector<int8_t> qi(size_t(X) * kIx); Floats qs(X), q(size_t(H) * kDim), o(size_t(H) * kDim);
            for (int h = 0; h < X; h++) { float f[kIx]; K.rms_norm(&in.ix_q[(size_t(t) * X + h) * kIx], L.ixqn.data(), kIx, s_.eps, f); a_.turn(f, P + t); qs[h] = half_to_float(quantize8(f, kIx, &qi[size_t(h) * kIx])); }
            std::vector<int> pick; for (int v = 0; v < (int)c.ranks.size(); v++) if (c.ranks[v] >= 0 && c.ranks[v] < end / 4) pick.push_back(v);
            if (int(pick.size()) > s_.top) {
                K.index_scan(qi.data(), qs.data(), X, kIx, L.index.data(), L.scale.data(), groups, score.data());
                std::sort(pick.begin(), pick.end(), [&](int a, int b) { return score[a] != score[b] ? score[a] > score[b] : c.ranks[a] < c.ranks[b]; }); pick.resize(s_.top);
            }
            std::sort(pick.begin(), pick.end(), [&](int a, int b) { return c.ranks[a] < c.ranks[b]; }); r.choice.push_back(pick);
            const int m = int(pick.size()) * 4 + int(end & 3); if (end & 3) pick.push_back(c.slots[end / 4]);
            for (int h = 0; h < H; h++) { K.rms_norm(&in.q[(size_t(t) * H + h) * 2 * kDim], L.qn.data(), kDim, s_.eps, &q[size_t(h) * kDim]); a_.turn(&q[size_t(h) * kDim], P + t); for (int i = 0; i < kDim; i++) q[size_t(h) * kDim + i] *= 1.0f / 16; }
            std::vector<Block> seen; for (int v : pick) seen.push_back(L.at(v));
            for (int g = 0; g < 2; g++) {
                Floats k(size_t(m) * kDim), v(k), p(size_t(H) / 2 * m); std::vector<const float*> kr(m), vr(m);
                for (int i = 0; i < m; i++) {
                    const Block& b = seen[i / 4]; const int row = (i & 3) * 2 + g; float cs[kRot], sn[kRot]; a_.at(int64_t(c.ranks[pick[i / 4]]) * 4 + (i & 3), cs, sn); kr[i] = &k[size_t(i) * kDim]; vr[i] = &v[size_t(i) * kDim];
                    K.kv_floats(b.data + row * kDim, half_to_float(b.scale[row]), cs, sn, kRot, kDim, &k[size_t(i) * kDim]); K.kv_floats(b.data + 2048 + row * kDim, half_to_float(b.scale[8 + row]), nullptr, nullptr, 0, kDim, &v[size_t(i) * kDim]);
                }
                K.kv_scores(&q[size_t(g) * H / 2 * kDim], H / 2, kDim, kr.data(), m, p.data(), m); for (int h = 0; h < H / 2; h++) K.softmax(&p[size_t(h) * m], m);
                K.kv_accum(vr.data(), m, p.data(), m, H / 2, kDim, &o[size_t(g) * H / 2 * kDim]);
            }
            for (int h = 0; h < H; h++) K.sigmoid_mul(&o[size_t(h) * kDim], &in.q[((size_t(t) * H + h) * 2 + 1) * kDim], kDim);
            const int nc = H * kDim; std::vector<int8_t> x(nc), y(nc); Floats sc(nc / 32); std::vector<int32_t> sum(nc / 16); K.quantize(o.data(), nc, x.data(), y.data(), sc.data(), sum.data()); Gpu::put_input(Fmt::K6, nc, {o.data(), x.data(), y.data(), sc.data(), sum.data()}, &r.input[each * t]);
        }
        return r;
    }
private:
    const Shape s_; const Angles& a_;
};

class Test {
public:
    // lent: what the memory does not need yet belongs to others, who write there whenever they may
    Test(Gpu& g, const Shape& s, bool lent = false) : g_(g), s_(s), layers_(s.layers), plain_(s, a_) {
        const size_t one = size_t(kN) * (4 * kDim + kIx + 2 * s.heads * kDim + s.ix_heads * kIx); in_ = GpuRun::kReport + uint32_t(GpuAttention::work(s) / 4); out_ = in_ + uint32_t(one * s.layers); step_ = uint32_t(Gpu::input_bytes(Fmt::K6, s.heads * kDim) / 4); open_ = out_ + kN * step_ * s.layers;
        g.work((open_ + s.layers * 4 * sizeof(Block) / 4) * 4); card_ = std::make_unique<GpuAttention>(g, s, GpuRun::kReport, a_.low.data(), a_.high.data()); c_.ranks.assign((s.slots + 15) / 16 * 16, -1);
        for (int v = 0; v < s.slots; v++) c_.free.push_back(v);
        std::shuffle(c_.free.begin(), c_.free.end(), rng_);
        for (int l = 0; l < s.layers; l++) {
            Layer& L = layers_[l]; for (auto [x, n] : {std::pair{&L.kn, kDim}, {&L.qn, kDim}, {&L.ixqn, kIx}, {&L.ixkn, kIx}}) { *x = some(n, 0.2f); for (float& f : *x) f += 1; }
            card_->norms(l, L.kn.data(), L.qn.data(), L.ixqn.data(), L.ixkn.data()); L.scale.resize(c_.ranks.size()); L.index.resize(c_.ranks.size() * kIx);
        }
        if (!lent) { card_->settle(); return; }
        const size_t all = GpuAttention::bytes(s); const auto at = g.room(all, false);
        card_->settle(at, [this, at, all](const GpuAttention::Used& used) {
            const std::vector<uint8_t> theirs(1 << 20, 0x5a); size_t from = 0; steps.push_back(0);
            for (size_t i = 0; i <= used.size(); i++) { const size_t to = i < used.size() ? used[i].first : all; expect(from <= to && to <= all, "what is in use"); for (; from < to; from += std::min(theirs.size(), to - from)) g_.write({at.arena, at.at + uint32_t(from / 4)}, theirs.data(), std::min(theirs.size(), to - from)); if (i < used.size()) steps.back() += used[i].second - used[i].first, from = used[i].second; }
        });
    }
    Floats some(size_t n, float size) { Floats r(n); for (float& f : r) { f = std::ldexp(float(int(rng_() % 2000001) - 1000000), -20) * size; } return r; }
    // A conversation of P tokens that comes from elsewhere. kinds: so many different index keys, so that many scores are the same
    void open(int64_t P, int kinds) {
        const int blocks = int((P + 3) / 4), S = int(c_.ranks.size()); c_.P = P; for (int b = 0; b < blocks; b++) { const int v = c_.free.back(); c_.free.pop_back(); c_.slots.push_back(v); c_.ranks[v] = b; }
        for (int l = 0; l < s_.layers; l++) {
            Layer& L = layers_[l]; std::vector<uint8_t> key(size_t(kinds) * kIx); for (auto& x : key) x = uint8_t(1 + rng_() % 255);
            for (int v = 0; v < S; v++) { const int k = int(rng_() % kinds); L.scale[v] = c_.ranks[v] < 0 ? 0 : 0.01f + 0.001f * float(k % 7); for (int i = 0; i < kIx; i++) L.index[size_t(v / 16) * 16 * kIx + i / 4 * 64 + v % 16 * 4 + (i & 3)] = key[size_t(k) * kIx + i]; }
            L.made = [l](int slot) { Block b; std::mt19937 r(uint32_t(slot * 16 + l)); for (int i = 0; i < 1024; i++) { const uint32_t x = r() | 0x01010101u; std::memcpy(b.data + i * 4, &x, 4); } for (int i = 0; i < 4096; i++) b.data[i] = int8_t(std::max<int>(b.data[i], -127)); for (auto& h : b.scale) h = float_to_half(0.001f + float(r() % 1000) * 1e-5f); return b; };
            L.raw = some(size_t(P) * kIx, 1);
        }
        card_->open(c_.slots, index(), false, a_.where.empty() ? nullptr : a_.where.data());
        for (int l = 0; l < s_.layers; l++) { Layer& L = layers_[l]; card_->put_raw(l, P - 8, 8, &L.raw[size_t(P - 8) * kIx]); card_->put(l, {c_.slots.back()}, reader(l));
        }
    }
    void pass(int n) {
        while (int64_t(c_.slots.size()) > (c_.P + 3) / 4) { const int v = c_.slots.back(); c_.slots.pop_back(); c_.ranks[v] = -1; c_.free.push_back(v); }
        while (int64_t(c_.slots.size()) < (c_.P + n + 3) / 4) { const int v = c_.free.back(); c_.free.pop_back(); c_.ranks[v] = int(c_.slots.size()); c_.slots.push_back(v); }
        std::vector<Input> in(s_.layers); std::vector<Output> want(s_.layers); GpuRun run(g_); const size_t H = s_.heads, X = s_.ix_heads, N = n; const int64_t P = c_.P;
        auto place = [&](int l) { std::array<uint32_t, 5> at; uint32_t x = in_ + uint32_t((out_ - in_) / s_.layers * l); const size_t size[] = {2 * kDim, 2 * kDim, kIx, 2 * H * kDim, X * kIx}; for (int i = 0; i < 5; i++) { at[i] = x; x += uint32_t(size[i] * kN); } return at; };
        card_->reach(P, n, &c_.slots[size_t(P / 4)]);
        run.add({[&](uint32_t) {
            card_->start(P, n, &c_.slots[size_t(P / 4)], a_.where.empty() ? nullptr : &a_.where[size_t(P)]);
            for (int l = 0; l < s_.layers; l++) { const auto at = place(l); const Floats* x[] = {&in[l].k, &in[l].v, &in[l].ix_k, &in[l].q, &in[l].ix_q}; for (int i = 0; i < 5; i++) { std::memcpy(g_.there() + size_t(at[i]) * 4, x[i]->data(), x[i]->size() * 4); g_.up(size_t(at[i]) * 4, x[i]->size() * 4); } }
            g_.then();
        }, {}});
        for (int l = 0; l < s_.layers; l++) {
            const float size = float(1 + rng_() % 4); in[l] = {some(N * 2 * kDim, size), some(N * 2 * kDim, 3), some(N * kIx, 1), some(N * H * 2 * kDim, 5), some(N * X * kIx, 2)}; Layer& L = layers_[l];
            for (size_t i = 0; i < in[l].k.size(); i++) if (i % 5 == 0 && i < in[l].q.size()) in[l].q[i] = in[l].k[i] * 4;  // so that some tokens matter more than others
            want[l] = plain_.pass(L, c_, n, in[l]); const auto at = place(l);
            run.add({[=, this](uint32_t stage) { card_->remember(l, at[0], at[1], at[2]); card_->query(l, at[3], at[4]); g_.then(); card_->choose(l, stage); g_.then(); }, [=, this](const GpuRun::Report& r) { misses += r.count; card_->bring(l, r, reader(l)); }});
            run.add({[=, this](uint32_t) { card_->attend(l, out_ + l * kN * step_, step_); g_.then(); }, {}});
        }
        run.add({[&](uint32_t) { card_->down_choices(); for (int l = 0; l < s_.layers; l++) { card_->down_records(l); g_.down(size_t(out_ + l * kN * step_) * 4, N * step_ * 4); for (int64_t b = P / 4; b < (P + n) / 4; b++) card_->down_block(l, c_.slots[b], size_t(open_) * 4 + (l * 4 + b - P / 4) * sizeof(Block)); } }, {}});
        lists += run.run(); passes++;
        for (int l = 0; l < s_.layers; l++) {
            const Output& w = want[l]; for (int t = 0; t < n; t++) expect(card_->choice(l, t) == w.choice[t], "choice"); expect(!std::memcmp(g_.back() + size_t(out_ + l * kN * step_) * 4, w.input.data(), w.input.size()), "attention");
            for (int64_t b = P / 4; b < (P + n) / 4; b++) {
                const int i = int(b - P / 4), v = c_.slots[b]; expect(!std::memcmp(card_->record(l, i), &w.record[size_t(i) * GpuAttention::kRecord], GpuAttention::kRecord), "record");
                expect(!std::memcmp(g_.back() + size_t(open_) * 4 + (l * 4 + i) * sizeof(Block), &layers_[l].at(v), sizeof(Block)), "block");
            }
        }
        c_.P += n;
    }
    void back(int n) { c_.P -= std::min<int64_t>(n, c_.P); }
    // Some blocks are dropped: the others move up, and the index is made anew.
    void drop(int step) {
        c_.P -= c_.P % 4; c_.slots.resize(size_t(c_.P / 4)); const auto had = c_.slots; c_.slots.clear(); std::fill(c_.ranks.begin(), c_.ranks.end(), -1); std::vector<int> from; c_.free.clear();
        for (int b = 0; b < (int)had.size(); b++) if (b % step != 1) { c_.ranks[had[b]] = int(c_.slots.size()); c_.slots.push_back(had[b]); from.push_back(b); }
        for (int v = s_.slots; v-- > 0;) if (c_.ranks[v] < 0) c_.free.push_back(v);
        card_->open(c_.slots, index(), true, a_.where.empty() ? nullptr : a_.where.data()); c_.P = int64_t(c_.slots.size()) * 4;
        for (auto& L : layers_) { Floats raw; for (int b : from) raw.insert(raw.end(), &L.raw[size_t(b) * 4 * kIx], &L.raw[size_t(b) * 4 * kIx] + 4 * kIx); L.raw = raw; card_->put_raw(int(&L - &layers_[0]), c_.P - 32, 32, &L.raw[size_t(c_.P - 32) * kIx]); }
    }
    void pictures(int tokens) { a_.where.resize(tokens); for (int i = 0; i < tokens; i++) a_.where[i] = {uint32_t(i * 3 / 4), uint16_t(rng_() % 40), uint16_t(rng_() % 60)}; }
    int64_t tokens() const { return c_.P; }
    // Another conversation, with nothing of the one before.
    void leave() { for (int v : c_.slots) c_.free.push_back(v), c_.ranks[v] = -1; c_.slots.clear(); c_.P = 0; std::sort(c_.free.rbegin(), c_.free.rend()); for (auto& L : layers_) L.block.clear(), L.made = nullptr, L.raw.clear(); card_->open({}, {}); }
    std::vector<size_t> steps;  // bytes in use after each change
    int misses = 0, lists = 0, passes = 0; bool good = true;
private:
    std::vector<GpuAttention::Index> index() const { std::vector<GpuAttention::Index> r; for (auto& L : layers_) r.push_back({L.index.data(), L.scale.data()}); return r; }
    GpuAttention::Read reader(int l) { return [this, l](int slot, uint8_t* to) { std::memcpy(to, &layers_[l].at(slot), sizeof(Block)); }; }
    void expect(bool ok, const char* what) { if (!ok && good) { std::printf("  wrong: %s at %lld\n", what, (long long)c_.P); good = false; } }
    Gpu& g_; const Shape s_; Angles a_; std::vector<Layer> layers_; Plain plain_; std::mt19937 rng_{5}; Conversation c_; std::unique_ptr<GpuAttention> card_; uint32_t in_, out_, step_, open_;
};
}  // namespace

int main() {
    int bad = 0; std::string why; auto told = [&](const char* name, const Test& t) { std::printf("%-34s %s: %d passes, %d lists, %d blocks brought\n", name, t.good ? "same bits" : "DIFFERENT", t.passes, t.lists, t.misses); bad += !t.good; };
    for (int plain = 0; plain < 2; plain++) {
        auto g = Gpu::open(0, 0, why, plain); if (!g) { std::printf("%s\n", why.c_str()); return 77; }
        std::mt19937 rng(9); Test t(*g, {4, 3, 8, 2, 250, plain ? 260 : 134, 1e-6f, plain != 0}); if (plain) t.pictures(1000);
        while (t.tokens() < 700) { t.pass(1 + int(rng() % 16)); if (rng() % 4 == 0) t.back(1 + int(rng() % 16)); }
        t.drop(5); for (int i = 0; i < 20; i++) t.pass(1 + int(rng() % 16));
        if (plain ? t.misses != 0 : t.misses == 0) { std::printf("blocks brought: %d\n", t.misses); bad++; }
        told(plain ? "growing, pictures, all fits" : "growing, few places", t);
    }
    auto g = Gpu::open(0, 0, why);
    for (const bool pictures : {false, true}) {
        const Shape s{4, 3, 8, 3, 2600, 300, 1e-6f, pictures}; Test t(*g, s, true); if (pictures) t.pictures(9000); std::mt19937 rng(4); const auto grow = [&](int64_t to) { while (t.tokens() < to) { t.pass(1 + int(rng() % 16)); if (rng() % 6 == 0) t.back(1 + int(rng() % 16)); } };
        t.leave(); t.steps.clear(); grow(500); const auto steps = t.steps; bool fine = steps.size() > 1; for (size_t i = 1; i < steps.size(); i++) fine = fine && steps[i] > steps[i - 1] && steps[i] - steps[i - 1] <= 3 * 64 * GpuAttention::kBlock;
        t.leave(); fine = fine && t.steps.back() < steps[0]; t.open(4090 * 2 + 2, 50); fine = fine && t.steps.back() <= GpuAttention::bytes(s) && t.steps.back() > steps.back(); grow(8300); t.leave(); grow(200); t.drop(5); grow(260); fine = fine && t.steps.back() < steps.back();
        if (!fine) std::printf("other room in use than expected\n"), bad++;
        told(pictures ? "lent room, pictures" : "lent room", t);
    }
    { Test t(*g, {16, 8, 512, 1, 262144, 4096, 1e-6f}); t.open(230000 * 4 + 2, 300); for (int n : {1, 5, 1}) t.pass(n); told("262144 slots, equal scores", t); }
    { Test t(*g, {16, 8, 512, 1, 4096, 3000, 1e-6f}); t.open(3000 * 4 + 3, 100000); for (int n : {3, 16}) t.pass(n); told("4096 slots, 16 tokens", t); }
    return bad != 0;
}
