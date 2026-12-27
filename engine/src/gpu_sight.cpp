#include "gpu_sight.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace mk {

#include "gpu/sight/words.inl"

namespace {
uint32_t even(uint32_t n, uint32_t to) { return (n + to - 1) / to * to; }
uint32_t groups(int n, int of) { return uint32_t((n + of - 1) / of); }
constexpr double kAtOnce = 3e10;                 // products in one list
constexpr size_t kScores = size_t(64) << 20;     // bytes
int rows_of(const SightSteps::Shape& s) { return std::clamp(int(kScores / 4 / s.heads / s.n / 64) * 64, 64, 256); }
}  // namespace

SightSteps::Place SightSteps::lay(const Shape& s, size_t half, size_t turn) {
    const uint32_t n = uint32_t(s.n), dim = uint32_t(s.dim), H = uint32_t(s.heads), head = dim / H, most = std::min<uint32_t>(n, kTokens); uint32_t at = uint32_t(half / 2);  // two halves of bytes, in words
    auto take = [&](uint64_t words) { const uint32_t r = at; at += even(uint32_t(words), 16); return r; }; Place p;
    p.x = take(n * dim); p.turn = take(turn); p.place = take(2 * n); p.q = take(n * dim); p.k = take(H * even(n, 8) * head); p.v = take(H * n * even(head, 8)); p.o = take(n * dim);
    p.s = take(most * dim); p.f = take(most * std::max(3 * dim, uint32_t(s.ff))); p.score = take(size_t(rows_of(s)) * H * n); p.all = at; return p;
}
static size_t half_of(const SightSteps::Layer& l, const SightSteps::Matrix& a, const SightSteps::Matrix& b, const SightSteps::Shape& s, size_t small) {
    const size_t layer = l.qkv.bytes() + l.join.bytes() + l.up.bytes() + l.down.bytes() + size_t(l.qkv.out + l.join.out + l.up.out + l.down.out + 4 * s.dim) * 4, last = a.bytes() + b.bytes() + size_t(a.out + b.out + 2 * s.dim) * 4;
    return (std::max(layer, (std::max(last, size_t(s.n) * s.dim * 4 + small) + 1) / 2) + 255) / 256 * 256;  // the start goes the same way
}

SightPrograms::SightPrograms(Gpu& g) : product(g.shader(k_product, sizeof k_product)), norm(g.shader(k_norm, sizeof k_norm)), gelu(g.shader(k_gelu, sizeof k_gelu)), deal(g.shader(k_deal, sizeof k_deal)), soft(g.shader(k_soft, sizeof k_soft)) {}
SightSteps::SightSteps(Gpu& g, const SightPrograms& programs, const Shape& s, const Layer& most, const Matrix& first, const Matrix& second, const float* x, const std::vector<float>& turn, const std::vector<uint32_t>& place)
    : g_(g), s_(s), P(programs), head_(s.dim / s.heads), rows_(rows_of(s)), half_(half_of(most, first, second, s, (turn.size() + place.size()) * 4)),
      aside_(g, size_t((at_ = lay(s, half_, turn.size())).all) * 4, 2 * half_, size_t(s.n / 4) * s.out * 4) {
    uint8_t* to = g_.there(); size_t from = 0; g_.begin();
    auto put = [&](const void* p, size_t bytes, uint32_t place) { std::memcpy(to + from, p, bytes); g_.up(size_t(place) * 4, bytes, from); from += bytes; };
    put(x, size_t(s.n) * s.dim * 4, at_.x); put(turn.data(), turn.size() * 4, at_.turn); put(place.data(), place.size() * 4, at_.place); g_.run();
}

uint32_t SightSteps::send(int l, size_t bytes) { const size_t at = place(l); g_.up(at, bytes); g_.then(); return uint32_t(at / 4); }
void SightSteps::spent(double products) { done_ += products; if (done_ > kAtOnce) { g_.run(); g_.begin(); done_ = 0; } }
void SightSteps::product(const Matrix& m, uint32_t from, uint32_t step, uint32_t w, uint32_t bias, uint32_t to, uint32_t step_to, int rows, bool more) {
    const uint32_t p[] = {from, step, 0, w, 0, to, step_to, 0, bias, uint32_t(m.in), uint32_t(rows), uint32_t(m.out)}; g_.step(P.product, {m.half, more}, 0, p, sizeof p, groups(rows, 64), groups(m.out, 64)); g_.then(); spent(double(m.in) * m.out * rows);
}
void SightSteps::norm(uint32_t x, uint32_t w, int rows) {
    const struct { uint32_t x, to, w, rows, dim; float eps; } p{x, at_.s, w, uint32_t(rows), uint32_t(s_.dim), s_.eps}; g_.step(P.norm, {}, 0, &p, sizeof p, groups(rows, 64)); g_.then();
}
void SightSteps::gelu(int rows, int dim) { const uint32_t p[] = {at_.f, uint32_t(rows), uint32_t(dim)}; g_.step(P.gelu, {}, 0, p, sizeof p, groups(dim, 64), uint32_t(rows)); g_.then(); }

void SightSteps::run(int l, const Layer& m) {
    const uint32_t dim = uint32_t(s_.dim), n = uint32_t(s_.n), H = uint32_t(s_.heads), head = uint32_t(head_), ff = uint32_t(s_.ff); g_.begin(); done_ = 0;
    const Matrix* all[4] = {&m.qkv, &m.join, &m.up, &m.down}; size_t bytes = 4 * size_t(4 * dim); for (auto* a : all) bytes += a->bytes() + size_t(a->out) * 4;
    uint32_t at = send(l, bytes), w[4], bias[4]; for (int i = 0; i < 4; i++) { w[i] = at; at += uint32_t(all[i]->bytes() / 4); } for (int i = 0; i < 4; i++) { bias[i] = at; at += uint32_t(all[i]->out); }
    for (uint32_t t = 0; t < n; t += kTokens) {
        const uint32_t k = std::min<uint32_t>(kTokens, n - t); norm(at_.x + t * dim, at, int(k)); product(m.qkv, at_.s, dim, w[0], bias[0], at_.f, 3 * dim, int(k), false);
        const struct { uint32_t from, q, k, v, turn, place, first, rows, n, heads, head; float scale; } p{at_.f, at_.q, at_.k, at_.v, at_.turn, at_.place, t, k, n, H, head, 1 / std::sqrt(float(head))};
        g_.step(P.deal, {}, 0, &p, sizeof p, groups(int(k * H), 64)); g_.then();
    }
    for (uint32_t t = 0; t < n; t += uint32_t(rows_)) {  // the patches [t, t + r) look at all, in every head
        const uint32_t r = std::min(uint32_t(rows_), n - t), each = uint32_t(rows_) * n;
        const uint32_t p[] = {at_.q + t * head, head, n * head, at_.k, even(n, 8) * head, at_.score, n, r * n, 0, head, r, n}; g_.step(P.product, {0, 0}, 0, p, sizeof p, groups(int(r), 64), groups(int(n), 64), H); g_.then();
        const uint32_t e[] = {at_.score, n}; g_.step(P.soft, {}, 0, e, sizeof e, r * H); g_.then();
        const uint32_t v[] = {at_.score, n, r * n, at_.v, n * even(head, 8), at_.o + t * dim, dim, head, 0, n, r, head}; g_.step(P.product, {0, 0}, 0, v, sizeof v, groups(int(r), 64), groups(int(head), 64), H); g_.then();
        spent(2.0 * each * dim);
    }
    for (uint32_t t = 0; t < n; t += kTokens) {
        const uint32_t k = std::min<uint32_t>(kTokens, n - t), x = at_.x + t * dim; product(m.join, at_.o + t * dim, dim, w[1], bias[1], x, dim, int(k), true);
        norm(x, at + 2 * dim, int(k)); product(m.up, at_.s, dim, w[2], bias[2], at_.f, ff, int(k), false); gelu(int(k), int(ff)); product(m.down, at_.f, ff, w[3], bias[3], x, dim, int(k), true);
    }
    g_.run();
}

const float* SightSteps::end(const Matrix& a, const Matrix& b) {
    const uint32_t dim = uint32_t(s_.dim), n = uint32_t(s_.n), out = uint32_t(s_.out), wb = uint32_t(a.bytes() / 4), ba = wb + uint32_t(b.bytes() / 4), bb = ba + uint32_t(a.out), ln = bb + out; g_.begin(); done_ = 0;
    const uint32_t w = send(s_.layers, size_t(ln + 2 * dim) * 4), to = at_.q;  // nobody needs the queries any more
    for (uint32_t t = 0; t < n; t += kTokens) {
        const uint32_t k = std::min<uint32_t>(kTokens, n - t); norm(at_.x + t * dim, w + ln, int(k)); product(a, at_.s, 4 * dim, w, w + ba, at_.f, 4 * dim, int(k / 4), false); gelu(int(k / 4), int(4 * dim));
        product(b, at_.f, 4 * dim, w + wb, w + bb, to + t / 4 * out, out, int(k / 4), false);
    }
    g_.down(size_t(to) * 4, size_t(n / 4) * out * 4, 0); g_.run(); return reinterpret_cast<const float*>(g_.back());
}

}  // namespace mk
