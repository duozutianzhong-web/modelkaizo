#include "gpu_ahead.h"

namespace mk {

#include "gpu/ahead/words.inl"

GpuAhead::GpuAhead(Gpu& g, const Source& m, int dim, int streams, float eps) : g_(g), dim_(dim), streams_(streams), eps_(eps) {
    if (dim % (Gpu::floats(m.in.fmt) ? 32 : 128) || dim > 4000) throw GpuError("a model of a size the card's programs do not know");  // 16 KB is all the shared memory a card must have
    if (m.in.nc != 2 * dim || m.in.nr != dim) throw GpuError("a matrix of another shape");
    in_ = g.put(m.in); fmt_ = m.in.fmt; const size_t norms = size_t(streams + 1) * dim; own_ = g.room((norms + kRing * wide()) * 4); ring_ = own_.at + uint32_t(norms);
    g.write(own_, m.embed, size_t(dim) * 4); g.write({own_.arena, own_.at + uint32_t(dim)}, m.streams, wide() * 4); join_ = g.shader(k_join, sizeof k_join); keep_ = g.shader(k_keep, sizeof k_keep);
}
void GpuAhead::input(int64_t P, int n, uint32_t embed, uint32_t room, uint32_t res) {
    const struct { uint32_t embed, ring, first, norms, to; float eps; uint32_t none; } p{embed, ring_, uint32_t((P + kRing - 1) % kRing), own_.at, room, eps_, P == 0};
    g_.step(join_, {uint32_t(dim_), uint32_t(streams_), uint32_t(kRing), Gpu::floats(fmt_)}, own_.arena, &p, sizeof p, uint32_t(2 * streams_), uint32_t(n)); g_.then();
    g_.product(in_, size_t(room) * 4, Gpu::input_bytes(fmt_, 2 * dim_), n * streams_, size_t(res) * 4, size_t(dim_) * 4);
}
void GpuAhead::keep(int64_t P, int n, uint32_t res) {
    const uint32_t p[] = {res, ring_, uint32_t(P % kRing), uint32_t(n), uint32_t(wide())}; g_.step(keep_, {uint32_t(kRing)}, own_.arena, p, sizeof p, uint32_t((wide() / 8 * n + 63) / 64));
}

}  // namespace mk
