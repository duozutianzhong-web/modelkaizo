// rms_norm of the kernels for one vector of DIM numbers, by one work group of 64: each has 32 numbers in a row, and again 32 every 2048.
#define MINE(j) for (uint k_ = gl_LocalInvocationIndex * 32; k_ < DIM; k_ += 2048) for (uint j = k_; j < k_ + 32; j++)
shared float v[DIM]; shared float part[16]; shared float factor;
void measure(float eps) {  // finds the factor for what everyone has put into v
    barrier(); const uint l = gl_LocalInvocationIndex;
    if (l < 16) { float a = 0; for (uint j = l; j < DIM; j += 16) a = mul_add(v[j], v[j], a); part[l] = a; }
    barrier();
    if (l == 0) { float s = 0; for (uint i = 0; i < 8; i++) s = sum_of(s, sum_of(part[i], part[i + 8])); factor = divide(1.0, root(sum_of(divide(s, float(DIM)), eps))); }
    barrier();
}
