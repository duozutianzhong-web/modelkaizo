// The transformer of the picture encoder (vision.cpp) on the graphics card. The weights pass through the card's memory layer by layer and
// nothing stays there. The card rounds as it likes to, so the results differ from the processor's in their last bits.
#pragma once
#include <vector>

#include "gpu.h"

namespace mk {

struct SightPrograms { int product, norm, gelu, deal, soft; explicit SightPrograms(Gpu& g); };  // made once
class SightSteps {
public:
    struct Shape { int n, dim, heads, ff, out, layers; float eps; };  // n: patches, a multiple of 4
    // Weights as the card takes them: panels of 8 outputs, [panel][input][8], as the upper halves of floats or whole; then the bias.
    struct Matrix { int in, out; bool half; size_t bytes() const { return size_t(in) * out / (half ? 2 : 1) * 4; } };
    struct Layer { Matrix qkv, join, up, down; };
    // turn: [place][cos, sin][head / 4]; place: column and row of each patch. x: [n][dim].
    SightSteps(Gpu& g, const SightPrograms& programs, const Shape& s, const Layer& most, const Matrix& first, const Matrix& second, const float* x, const std::vector<float>& turn, const std::vector<uint32_t>& place);
    // Where to write the weights of a layer: its four matrices, their biases one after the other, then the weights and biases of its two
    // norms. While run(l) works, the place of l + 1 may be filled, but for the end, which needs both places: two matrices, their biases, and a norm.
    uint8_t* weights(int l) { return g_.there() + place(l); }
    void run(int l, const Layer& m);
    const float* end(const Matrix& a, const Matrix& b);  // [n / 4][out]

private:
    static constexpr int kTokens = 1024;  // patches whose numbers between two matrices are kept at a time
    enum { W, X, Q, K, V, O };  // places of their own: two times the weights of a layer, the patches, their queries, keys, values, and what they saw
    struct Place { uint32_t turn, place, x, s, f, score, all; int rows; } at_;  // in the room for vectors, which holds some patches at a time. rows: patches that look at all others in one step
    static Place lay(const Shape& s, size_t turn, uint64_t range);
    size_t place(int l) const { return l < s_.layers ? size_t(l % 2) * half_ : 0; }
    uint32_t send(int l, size_t bytes);  // the weights, and where they lie, in words
    void product(const Matrix& m, uint32_t from, uint32_t step, uint32_t w, uint32_t bias, uint32_t to, uint32_t step_to, int rows, bool more = false);
    void step(int shader, std::initializer_list<uint32_t> constants, int own, const void* push, size_t bytes, uint32_t x, uint32_t y = 1, uint32_t z = 1);  // then all that comes waits for it
    void take(int own, uint32_t from, uint32_t to, uint32_t words, bool out = false);  // from a place of its own into the room; out: the other way
    void norm(uint32_t x, uint32_t w, int rows);
    void gelu(int rows, int dim);
    void spent(double products);  // counts them, between two steps; if they are enough for one list, another one begins
    void run();
    Gpu& g_; Shape s_; const SightPrograms& P; int head_; size_t half_; Gpu::Aside aside_; GpuShare share_{3e9}; double done_ = 0;  // products
};

}  // namespace mk
