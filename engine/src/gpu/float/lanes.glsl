// Four vectors in a work group, 16 invocations for each: sum_sq() of the kernels adds up its squares in 16 sums.
layout(constant_id = 0) const uint DIM = 128;
layout(local_size_x = 64) in;
shared float part[64];
float squares(uint at, bool there) {  // the same number for all 16
    const uint me = gl_LocalInvocationIndex, first = me & ~15u; precise float sum = 0.0f;
    if (there) for (uint c = me & 15u; c < DIM; c += 16) { const float x = number(at + c); sum = x * x + sum; }
    part[me] = sum; barrier();
    sum = part[first] + part[first + 8]; for (uint i = first + 1; i < first + 8; i++) { precise const float two = part[i] + part[i + 8]; sum = sum + two; }
    return sum;
}
