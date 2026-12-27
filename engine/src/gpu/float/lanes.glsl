// Four vectors in a work group, 16 invocations for each: sum_sq() of the kernels adds up its squares in 16 sums.
layout(constant_id = 0) const uint DIM = 128;
layout(local_size_x = 64) in;
shared float part[64];
float joined(float mine) {  // the 16 sums of a vector as sum_sq() joins them, for all 16
    const uint me = gl_LocalInvocationIndex, first = me & ~15u; part[me] = mine; barrier();
    float sum = sum_of(part[first], part[first + 8]); for (uint i = first + 1; i < first + 8; i++) sum = sum_of(sum, sum_of(part[i], part[i + 8]));
    return sum;
}
float squares(uint at, bool there) {
    float sum = 0.0f; if (there) for (uint c = gl_LocalInvocationIndex & 15u; c < DIM; c += 16) { const float x = get(at + c); sum = mul_add(x, x, sum); }
    return joined(sum);
}
