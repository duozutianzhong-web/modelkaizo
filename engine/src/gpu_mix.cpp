#include "gpu_mix.h"

namespace mk {

#include "gpu/mix/words.inl"

static uint32_t words(size_t bytes) { return uint32_t(bytes / 4); }

GpuMix::Places GpuMix::places(const Shape& s, int most, size_t from) {
    Places p{}; size_t end = align_up(from, 4) / 4; auto take = [&](size_t floats) { const size_t a = end; end += floats * most; return uint32_t(a); };
    const int H = int(align_up(s.shared, kRows)); p.nc = int(align_up(s.dim, kSuper)); p.step_record = words(Gpu::input_bytes(Fmt::K6, p.nc));
    p.record = take(p.step_record); p.picks = take(size_t(2) * s.top_k); p.router = take(align_up(s.experts, kRows)); p.gate = take(H); p.up = take(H); p.low = take(align_up(s.shared, kSuper)); p.down = take(s.dim); p.share = take(1);  // low: floats need more than a record
    p.end = end * 4; return p;
}
GpuMix::GpuMix(Gpu& g, const Shape& shape, int most, size_t from) : g_(g), s(shape), most_(most), at_(places(s, most, from)) {
    if (s.dim % 32 || s.dim > 4096 || s.experts % 8 || s.experts > 2048 || s.top_k > s.experts) throw GpuError("a model of a size the card's programs do not know");  // 16 KB is all the shared memory a card must have
    act_ = g.shader(k_act, sizeof k_act); route_ = g.shader(k_route, sizeof k_route); weigh_ = g.shader(k_weigh, sizeof k_weigh); sum_ = g.shader(k_sum, sizeof k_sum);
}
GpuMix::Moe GpuMix::put(const QMat& router, const QMat& gate, const QMat& up, const QMat& down, const float* sgate) {
    Moe m{put(router), put(gate), put(up), put(down), g_.room(size_t(s.dim) * 4)}; g_.write(m.sgate, sgate, size_t(s.dim) * 4); return m;
}
void GpuMix::product(const Matrix& m, uint32_t x, int n, uint32_t to) {
    const bool plain = Gpu::floats(m.fmt); if (m.nc != (plain ? s.dim : at_.nc)) throw GpuError("a matrix of another shape");
    g_.product(m.at, size_t(plain ? x : at_.record) * 4, size_t(plain ? s.dim : at_.step_record) * 4, n, size_t(to) * 4, size_t(m.nr) * 4);
}
void GpuMix::ready(bool gated, uint32_t from, uint32_t up, uint32_t step_in, int count, int len, Fmt f, int nc, uint32_t to) {
    const struct { uint32_t from, up, step_in, count, len, to, step_to, nc; } p{from, up, step_in, uint32_t(count), uint32_t(len), to, words(Gpu::input_bytes(f, nc)), uint32_t(nc)};
    step(act_, {gated, Gpu::floats(f)}, p, (align_up(nc, 32) / 32 * count + 63) / 64);
}
void GpuMix::act(uint32_t gate, uint32_t up, uint32_t step_in, int count, int len, Fmt f, int nc, uint32_t to) { ready(true, gate, up, step_in, count, len, f, nc, to); }

void GpuMix::choose(const Moe& m, uint32_t x, int n) {
    if (n > most_) throw GpuError("too much at once");
    ready(false, x, 0, s.dim, n, s.dim, Fmt::K6, at_.nc, at_.record);
    const struct { uint32_t x, gate, to; } a{x, m.sgate.at, at_.share}; step(weigh_, {uint32_t(s.dim)}, a, n, m.sgate.arena);
    g_.then(); product(m.router, x, n, at_.router); product(m.gate, x, n, at_.gate); product(m.up, x, n, at_.up);
    g_.then(); const struct { uint32_t x, step_in, picks; } b{at_.router, uint32_t(m.router.nr), at_.picks}; step(route_, {uint32_t(s.experts), uint32_t(s.top_k)}, b, n);
    act(at_.gate, at_.up, m.gate.nr, n, s.shared, m.down.fmt, m.down.nc, at_.low);
}
void GpuMix::shared(const Moe& m, int n) { g_.product(m.down.at, size_t(at_.low) * 4, Gpu::input_bytes(m.down.fmt, m.down.nc), n, size_t(at_.down) * 4, size_t(s.dim) * 4); }
void GpuMix::sum(int n, uint32_t outs, uint32_t y) {
    const struct { uint32_t shared_out, weight, picks, outs, y; } p{at_.down, at_.share, at_.picks, outs, y}; step(sum_, {uint32_t(s.dim), uint32_t(s.top_k)}, p, n);
}

}  // namespace mk
