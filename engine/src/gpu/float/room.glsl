layout(std430, binding = 0) buffer Arena { uint w[]; };
layout(std430, binding = 1) buffer Room { uint b[]; };
float number(uint at) { return uintBitsToFloat(b[at]); }
float fixed_number(uint at) { return uintBitsToFloat(w[at]); }
void put(uint at, float f) { b[at] = floatBitsToUint(f); }
