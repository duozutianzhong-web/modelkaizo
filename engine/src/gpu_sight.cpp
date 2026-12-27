#include "gpu_sight.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

namespace mk {

#include "gpu/sight/words.inl"

namespace {
uint32_t even(uint32_t n, uint32_t to) { return (n + to - 1) / to * to; }
uint32_t groups(int n, int of) { return uint32_t((n + of - 1) / of); }
constexpr uint64_t kScores = uint64_t(64) << 20;  // bytes
}  // namespace

SightPrograms::SightPrograms(Gpu& g) : product(g.shader(k_product, sizeof k_product)), norm(g.shader(k_norm, sizeof k_norm)), gelu(g.shader(k_gelu, sizeof k_gelu)), deal(g.shader(k_deal, sizeof k_deal)), soft(g.shader(k_soft, sizeof k_soft)) {}

SightSteps::Place SightSteps::lay(const Shape& s, size_t turn, uint64_t range) {
    const uint32_t n = uint32_t(s.n), dim = uint32_t(s.dim), most = std::min<uint32_t>(n, kTokens); uint64_t at = 0; const auto take = [&](uint64_t words) { const uint64_t r = at; at += (words + 15) / 16 * 16; return uint32_t(r); };
    Place p; p.turn = take(turn); p.place = take(2 * n); p.x = take(most * dim); p.s = take(most * dim); p.f = take(most * std::max(3 * dim, uint32_t(std::max(s.ff, s.out))));
    const uint64_t row = uint64_t(s.heads) * n * 4, left = std::min(kScores, range - std::min(range, at * 4)); p.rows = int(std::min<uint64_t>(left / row, 256) / 8 * 8); if (!p.rows) throw GpuError("too much at once");
    p.score = take(p.rows * row / 4); p.all = uint32_t(at); return p;
}
static size_t half_of(const SightSteps::Layer& l, const SightSteps::Matrix& a, const SightSteps::Matrix& b, const SightSteps::Shape& s) {
    const size_t layer = l.qkv.bytes() + l.join.bytes() + l.up.bytes() + l.down.bytes() + size_t(l.qkv.out + l.join.out + l.up.out + l.down.out + 4 * s.dim) * 4, last = a.bytes() + b.bytes() + size_t(a.out + b.out + 2 * s.dim) * 4;
    return (std::max(layer, (last + 1) / 2) + 255) / 256 * 256;
}
static std::vector<size_t> places(const SightSteps::Shape& s, size_t half) {
    const size_t all = size_t(s.n) * s.dim * 4, head = size_t(s.dim / s.heads); return {2 * half, all, all, size_t(s.heads) * even(uint32_t(s.n), 8) * head * 4, size_t(s.heads) * s.n * even(uint32_t(head), 8) * 4, all};
}

SightSteps::SightSteps(Gpu& g, const SightPrograms& programs, const Shape& s, const Layer& most, const Matrix& first, const Matrix& second, const float* x, const std::vector<float>& turn, const std::vector<uint32_t>& place)
    : at_(lay(s, turn.size(), g.range())), g_(g), s_(s), P(programs), head_(s.dim / s.heads), half_(half_of(most, first, second, s)),
      aside_(g, size_t(at_.all) * 4, std::max(2 * half_, (size_t(s.n) * s.dim + turn.size() + place.size()) * 4), size_t(s.n / 4) * s.out * 4, places(s, half_)) {
    const size_t all = size_t(s.n) * s.dim * 4, turns = turn.size() * 4, where = place.size() * 4; std::memcpy(g_.there(), x, all); std::memcpy(g_.there() + all, turn.data(), turns); std::memcpy(g_.there() + all + turns, place.data(), where);
    g_.begin(); g_.up_to(aside_.more(X), 0, all); g_.up(size_t(at_.turn) * 4, turns, all); g_.up(size_t(at_.place) * 4, where, all + turns); g_.run();
}

uint32_t SightSteps::send(int l, size_t bytes) { const Gpu::Block b = aside_.more(W); const uint32_t at = uint32_t(place(l) / 4); g_.up_to({b.arena, at}, place(l), bytes); g_.then(); return at; }
void SightSteps::spent(double products) { done_ += products; if (done_ > share_.most) { run(); g_.begin(); g_.then(); } }
void SightSteps::run() { g_.run(); share_.ran(std::exchange(done_, 0), g_.took()); }
void SightSteps::step(int shader, std::initializer_list<uint32_t> constants, int own, const void* push, size_t bytes, uint32_t x, uint32_t y, uint32_t z) { g_.step(shader, constants, aside_.more(own).arena, push, bytes, x, y, z); g_.then(); }
void SightSteps::take(int own, uint32_t from, uint32_t to, uint32_t words, bool out) { g_.move({aside_.more(own).arena, from}, size_t(to) * 4, size_t(words) * 4, out); g_.then(); }
void SightSteps::product(const Matrix& m, uint32_t from, uint32_t step, uint32_t w, uint32_t bias, uint32_t to, uint32_t step_to, int rows, bool more) {
    const uint32_t p[] = {from, step, 0, w, 0, to, step_to, 0, bias, uint32_t(m.in), uint32_t(rows), uint32_t(m.out)}; this->step(P.product, {m.half, more}, W, p, sizeof p, groups(rows, 64), groups(m.out, 64)); spent(double(m.in) * m.out * rows);
}
void SightSteps::norm(uint32_t x, uint32_t w, int rows) {
    const struct { uint32_t x, to, w, rows, dim; float eps; } p{x, at_.s, w, uint32_t(rows), uint32_t(s_.dim), s_.eps}; step(P.norm, {}, W, &p, sizeof p, groups(rows, 64));
}
void SightSteps::gelu(int rows, int dim) { const uint32_t p[] = {at_.f, uint32_t(rows), uint32_t(dim)}; step(P.gelu, {}, W, p, sizeof p, groups(dim, 64), uint32_t(rows)); }

void SightSteps::run(int l, const Layer& m) {
    const uint32_t dim = uint32_t(s_.dim), n = uint32_t(s_.n), H = uint32_t(s_.heads), head = uint32_t(head_), ff = uint32_t(s_.ff); g_.begin();
    const Matrix* all[4] = {&m.qkv, &m.join, &m.up, &m.down}; size_t bytes = 4 * size_t(4 * dim); for (auto* a : all) bytes += a->bytes() + size_t(a->out) * 4;
    uint32_t at = send(l, bytes), w[4], bias[4]; for (int i = 0; i < 4; i++) { w[i] = at; at += uint32_t(all[i]->bytes() / 4); } for (int i = 0; i < 4; i++) { bias[i] = at; at += uint32_t(all[i]->out); }
    for (uint32_t t = 0; t < n; t += kTokens) {
        const uint32_t k = std::min<uint32_t>(kTokens, n - t); take(X, t * dim, at_.x, k * dim); norm(at_.x, at, int(k)); product(m.qkv, at_.s, dim, w[0], bias[0], at_.f, 3 * dim, int(k));
        for (uint32_t part = 0; part < 3; part++) {
            const struct { uint32_t from, to, turn, place, first, rows, n, heads, head; float scale; } p{at_.f, 0, at_.turn, at_.place, t, k, n, H, head, part ? 1.0f : 1 / std::sqrt(float(head))}; g_.step(P.deal, {part}, aside_.more(Q + int(part)).arena, &p, sizeof p, groups(int(k * H), 64));
        }
        g_.then(); spent(3.0 * k * dim * dim);
    }
    for (uint32_t t = 0; t < n; t += uint32_t(at_.rows)) {  // the patches [t, t + r) look at all, in every head
        const uint32_t r = std::min(uint32_t(at_.rows), n - t); take(Q, t * dim, at_.s, r * dim);
        const uint32_t p[] = {at_.s, dim, head, 0, even(n, 8) * head, at_.score, n, r * n, 0, head, r, n}; step(P.product, {0, 0}, K, p, sizeof p, groups(int(r), 64), groups(int(n), 64), H);
        const uint32_t e[] = {at_.score, n}; step(P.soft, {}, K, e, sizeof e, r * H);
        const uint32_t v[] = {at_.score, n, r * n, 0, n * even(head, 8), at_.x, dim, head, 0, n, r, head}; step(P.product, {0, 0}, V, v, sizeof v, groups(int(r), 64), groups(int(head), 64), H);
        take(O, t * dim, at_.x, r * dim, true); spent(2.0 * r * n * dim);
    }
    for (uint32_t t = 0; t < n; t += kTokens) {
        const uint32_t k = std::min<uint32_t>(kTokens, n - t); take(X, t * dim, at_.x, k * dim); take(O, t * dim, at_.s, k * dim); product(m.join, at_.s, dim, w[1], bias[1], at_.x, dim, int(k), true);
        norm(at_.x, at + 2 * dim, int(k)); product(m.up, at_.s, dim, w[2], bias[2], at_.f, ff, int(k)); gelu(int(k), int(ff)); product(m.down, at_.f, ff, w[3], bias[3], at_.x, dim, int(k), true); take(X, t * dim, at_.x, k * dim, true); spent((dim + 2.0 * ff) * k * dim);
    }
    run();
}

const float* SightSteps::end(const Matrix& a, const Matrix& b) {
    const uint32_t dim = uint32_t(s_.dim), n = uint32_t(s_.n), out = uint32_t(s_.out), wb = uint32_t(a.bytes() / 4), ba = wb + uint32_t(b.bytes() / 4), bb = ba + uint32_t(a.out), ln = bb + out; g_.begin();
    const uint32_t w = send(s_.layers, size_t(ln + 2 * dim) * 4);
    for (uint32_t t = 0; t < n; t += kTokens) {
        const uint32_t k = std::min<uint32_t>(kTokens, n - t), four = k / 4; take(X, t * dim, at_.x, k * dim); norm(at_.x, w + ln, int(k)); product(a, at_.s, 4 * dim, w, w + ba, at_.f, 4 * dim, int(four)); gelu(int(four), int(4 * dim));
        product(b, at_.f, 4 * dim, w + wb, w + bb, at_.x, out, int(four)); g_.down(size_t(at_.x) * 4, size_t(four) * out * 4, size_t(t / 4) * out * 4); g_.then(); spent(4.0 * (4 * dim + out) * four * dim);
    }
    run(); return reinterpret_cast<const float*>(g_.back());
}

}  // namespace mk
