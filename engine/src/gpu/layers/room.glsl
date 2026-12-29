// What the programs of the common transformer share: buffer 0 is the arena with a layer's own room (attention memory as half floats, weights of norms, biases), buffer 1 the room for vectors.
layout(std430, binding = 0) buffer Arena { uint w[]; };
layout(std430, binding = 1) coherent buffer Room { uint b[]; };
#include "float.glsl"
const uint NONE = ~0u;
float constant(uint at) { return uintBitsToFloat(w[at]); }
// What a product reads: part k of a record for nc inputs at the word `to`. What stays below 3e-36 in a whole part counts as zero, since cards may do so.
void ready(uint to, uint nc, uint k, float x[32]) {
    float top = 0; for (uint i = 0; i < 32; i++) top = max(top, abs(x[i]));
    if (top < 3e-36) for (uint i = 0; i < 32; i++) x[i] = 0;
    put_part(to, nc, k, x);
}
uint record(uint nc) { return nc / 32 * 11; }  // words
