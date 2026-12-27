// Numbers as the graphics card makes them (gpu/float) where the scalar kernels ask the C library for single precision, which is not the same
// on every system. With MK_ISA=card the processor computes throughout as the card does, to check it.
#pragma once
#include <cmath>

namespace mk {

inline float card_sigmoid(float x) { return 1.0f / (1.0f + (float)std::exp(-(double)x)); }
// exp(a * log(1 + exp(x)))
inline float card_decay(float x, float a) { return (float)std::exp((double)(a * (float)std::log1p((double)(float)std::exp((double)x)))); }

}  // namespace mk
