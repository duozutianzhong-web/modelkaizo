// The arithmetic of the picture encoder. It works with full floats, unlike the kernels of the language model: its weights come
// as 16-bit floats, and nothing of them is rounded away. AVX2 and AVX-512 give the same bits.
#pragma once
#include <cstddef>

namespace mk {

struct VisionMath {
    const char* name;
    int panel;  // columns that are computed together. A matrix of `depth` rows is stored as panels of that many columns, row by row; the last panel is as wide as needed, in steps of 16
    void (*multiply)(const float* a, size_t lda, int rows, const float* panels, int depth, int width, float* c, size_t ldc);  // c[rows][width] = a[rows][depth] * panels; width: a multiple of 16
    void (*softmax)(float* x, int n);                                                            // n: a multiple of 16
    void (*gelu)(float* x, int n);                                                               // the tanh form; a multiple of 16
    void (*norm)(const float* x, const float* w, const float* b, int n, float eps, float* out);  // mean 0, variance 1, then w and b; a multiple of 16
    void (*widen)(const void* half, float* x, int n);                                            // 16-bit floats to 32; a multiple of 16
};
const VisionMath& vision_math();  // for the instruction set that kernels() chose

}  // namespace mk
