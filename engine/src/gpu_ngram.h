// Qwen4::ple on the graphics card, from the rows of the n-gram table on: how well they fit each stream, and a convolution over the latest
// tokens. Every number has the bits that the scalar kernels give it.
#pragma once
#include "gpu.h"

namespace mk {

class GpuNgram {
public:
    static constexpr int kBack = 9, kMost = 16, kRing = kBack + kMost;  // rows that the convolution looks back, tokens at a time and to take back at most, rows of a history
    struct Shape { int dim, streams, ple_dim; float eps; };
    struct Source { QMat key, value; const float *norm_key, *norm_query, *norm_conv, *conv; };  // [streams][dim], conv: four of them
    // For up to `most` tokens at a time. What it needs of the room for vectors begins at byte `from`, not 0, and ends at end(); others may use it between two add().
    GpuNgram(Gpu& g, const Shape& s, const Source& m, int most, size_t from);
    static size_t end(const Shape& s, int most, size_t from);
    size_t end() const { return end(s, most_, from_); }

    // What a conversation has on the card: a token's row is its position modulo kRing. To take tokens back, go on at a smaller P, by up to kMost.
    // At P = 0 whatever is there counts as zeros, so a history serves the next conversation as it is.
    Gpu::Block history() { return g_.room(history_bytes(s)); }
    static size_t history_bytes(const Shape& s) { return size_t(kRing) * s.dim * s.streams * 4; }
    // Between lists: the kBack rows before position P, oldest first, as Qwen4State::ple has them once it is settled. After a put() no step back beyond P is possible.
    void put(Gpu::Block history, int64_t P, const float* rows);
    void get(Gpu::Block history, int64_t P, float* rows);

    // Tokens P .. P + n, in words of the room for vectors: emb [n][ple_dim], the rows of the table; res [n][streams][dim], the streams, which take up the result.
    // What is written before must be finished; the last steps are not, so then() has to follow. Once the list has stopped, nothing changes. 5 steps, 2 products, 3 then()
    void add(Gpu::Block history, int64_t P, int n, uint32_t emb, uint32_t res);

private:
    struct Matrix { int at; Fmt fmt; int nc; };
    size_t wide() const { return size_t(s.dim) * s.streams; }
    Gpu::Block row(Gpu::Block h, int64_t t) const { return {h.arena, h.at + uint32_t(t % kRing * int64_t(wide()))}; }
    void product(const Matrix& m, uint32_t emb, uint32_t record, int n, uint32_t to, size_t step);
    template <class T> void step(int shader, std::initializer_list<uint32_t> constants, int arena, const T& push, size_t groups) { static_assert(sizeof(T) <= 128); g_.step(shader, constants, arena, &push, sizeof push, uint32_t(groups)); }
    Gpu& g_; const Shape s; const int most_, padded_; const size_t from_; Matrix key_, value_; Gpu::Block fixed_; int record_, fit_, ring_, conv_;  // fixed_: the three norms, then the planes
};

}  // namespace mk
