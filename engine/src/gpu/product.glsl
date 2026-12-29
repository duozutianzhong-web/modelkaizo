// What product.comp and coded.comp share: the product of four bytes with four, and the places of the weights and of the vectors.
#ifdef DOT
#extension GL_EXT_spirv_intrinsics : require
spirv_instruction(extensions = ["SPV_KHR_integer_dot_product"], capabilities = [6018, 6019], id = 4450) int signed_dot(uint a, uint b, spirv_literal int packed);  // OpSDotKHR
#define dot4(a, b) signed_dot(a, b, 0)
#else
int dot4(uint a, uint b) {
    ivec4 x = ivec4(int(a << 24), int(a << 16), int(a << 8), int(a)) >> 24, y = ivec4(int(b << 24), int(b << 16), int(b << 8), int(b)) >> 24;
    x *= y; return x.x + x.y + x.z + x.w;
}
#endif
layout(local_size_x = 64) in;
layout(std430, binding = 0) readonly buffer Weights { uint w[]; };
layout(std430, binding = 1) buffer Work { uint b[]; };
// All places are counted in words of 32 bits. A vector: its bytes, then a scale for each 32 of them, then a sum for each 16; for BF and FF just floats.
layout(push_constant) uniform Push { uint at, stride, extra, scales, mins, d, dmin, rows, nc, from, step_in, to, step_out; } p;

float half_at(uint word, uint i) {
    const uint h = bitfieldExtract(w[word + (i >> 1)], int(i & 1) * 16, 16), m = h & 0x7fffu;
    precise const float f = m < 0x400u ? float(m) * 5.9604644775390625e-8 : uintBitsToFloat((m << 13) + 0x38000000u);
    return (h & 0x8000u) != 0 ? -f : f;
}
