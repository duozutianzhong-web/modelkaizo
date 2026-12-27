#include "gpu_ngram.h"

#include <algorithm>
#include <cstring>

namespace mk {

#include "gpu/ngram/words.inl"

static size_t record_words(int nc) { return Gpu::input_bytes(Fmt::K6, nc) / 4; }

size_t GpuNgram::end(const Shape& s, int most, size_t from) {
    const size_t W = size_t(s.dim) * s.streams; return align_up(from, 4) + (most * (record_words(int(align_up(s.ple_dim, kSuper))) + 3 * W + s.dim) + kBack * W) * 4;
}
GpuNgram::GpuNgram(Gpu& g, const Shape& shape, const Source& m, int most, size_t from) : g_(g), s(shape), most_(most), padded_(int(align_up(s.ple_dim, kSuper))), from_(align_up(from, 4)) {
    if (s.dim % 32 || s.dim > 4000 || most > kMost) throw GpuError("a model of a size the card's programs do not know");  // 16 KB is all the shared memory a card must have
    auto matrix = [&](const QMat& x, size_t rows) { if (size_t(x.nr) != rows || x.nc != (Gpu::floats(x.fmt) ? s.ple_dim : padded_)) throw GpuError("a matrix of another shape"); return Matrix{g.put(x), x.fmt, x.nc}; };
    key_ = matrix(m.key, wide()); value_ = matrix(m.value, s.dim); fixed_ = g.room(7 * wide() * 4); uint32_t at = fixed_.at;
    for (const float* p : {m.norm_key, m.norm_query, m.norm_conv, m.conv}) { const size_t n = wide() * (p == m.conv ? 4 : 1); g.write({fixed_.arena, at}, p, n * 4); at += uint32_t(n); }
    record_ = g.shader(k_record, sizeof k_record); fit_ = g.shader(k_fit, sizeof k_fit); ring_ = g.shader(k_ring, sizeof k_ring); conv_ = g.shader(k_conv, sizeof k_conv);
}
void GpuNgram::put(Gpu::Block h, int64_t P, const float* rows) { for (int i = int(std::max<int64_t>(0, kBack - P)); i < kBack; i++) g_.write(row(h, P - kBack + i), rows + i * wide(), wide() * 4); }
void GpuNgram::get(Gpu::Block h, int64_t P, float* rows) {
    for (int i = 0; i < kBack; i++) if (P - kBack + i < 0) std::memset(rows + i * wide(), 0, wide() * 4); else g_.read(row(h, P - kBack + i), rows + i * wide(), wide() * 4);
}
void GpuNgram::product(const Matrix& m, uint32_t emb, uint32_t record, int n, uint32_t to, size_t step_out) {
    const bool plain = Gpu::floats(m.fmt); g_.product(m.at, size_t(plain ? emb : record) * 4, (plain ? s.ple_dim : record_words(padded_)) * 4, n, size_t(to) * 4, step_out * 4);
}
void GpuNgram::add(Gpu::Block history, int64_t P, int n, uint32_t emb, uint32_t res) {
    if (n > most_) throw GpuError("too much at once");
    const uint32_t W = uint32_t(wide()), D = s.dim, N = n, each = uint32_t(record_words(padded_)), planes = fixed_.at + 3 * W;
    const uint32_t record = uint32_t(from_ / 4), key = record + most_ * each, value = key + most_ * W, direct = value + most_ * D, rows = direct + most_ * W, fresh = rows + kBack * W;
    auto jobs = [&](int count) { return (size_t(W) / 8 * count + 63) / 64; };
    if (!Gpu::floats(key_.fmt) || !Gpu::floats(value_.fmt)) { const struct { uint32_t from, len, n, to, step_to, nc; } p{emb, uint32_t(s.ple_dim), N, record, each, uint32_t(padded_)}; step(record_, {}, 0, p, (size_t(padded_) / 32 * n + 63) / 64); }
    struct Ring { uint32_t ring, room, first, n, wide, none; };
    const Ring before{history.at, rows, uint32_t((P + kRing - kBack) % kRing), uint32_t(kBack), W, uint32_t(std::max<int64_t>(0, kBack - P))}, after{history.at, fresh, uint32_t(P % kRing), N, W, 0};
    step(ring_, {uint32_t(kRing), 0}, history.arena, before, jobs(kBack));
    g_.then(); product(key_, emb, record, n, key, W); product(value_, emb, record, n, value, D);
    g_.then(); const struct { uint32_t res, key, value, norms, to, normed; float eps; } fit{res, key, value, fixed_.at, direct, fresh, s.eps}; step(fit_, {D, uint32_t(s.streams)}, fixed_.arena, fit, size_t(n) * s.streams);
    g_.then(); const struct { uint32_t res, direct, rows, planes, n, wide; } conv{res, direct, rows, planes, N, W}; step(conv_, {}, fixed_.arena, conv, jobs(n)); step(ring_, {uint32_t(kRing), 1}, history.arena, after, jobs(n));
}

}  // namespace mk
