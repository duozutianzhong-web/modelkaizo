layout(std430, binding = 0) buffer Arena { uint w[]; };
layout(std430, binding = 1) buffer Room { uint b[]; };
float constant(uint at) { return uintBitsToFloat(w[at]); }
