// log1p() of the C library with about 45 bits before it is rounded, from float.glsl, sums and products.
// tests/test_gpu_steps.cpp also reads this file as C++.

// Sums of two floats, the second below the last bit of the first.
vec2 two_sum(float a, float b) { precise const float s = a + b; precise const float c = s - a; precise const float d = s - c; precise const float e = a - d; precise const float f = b - c; precise const float g = e + f; return vec2(s, g); }
vec2 two_product(float a, float b) {
    const float ah = uintBitsToFloat(floatBitsToUint(a) & 0xfffff000u), bh = uintBitsToFloat(floatBitsToUint(b) & 0xfffff000u); precise const float al = a - ah; precise const float bl = b - bh;
    precise const float p = a * b; precise const float e0 = ah * bh - p; precise const float e1 = ah * bl + e0; precise const float e2 = al * bh + e1; precise const float e3 = al * bl + e2; return vec2(p, e3);
}
vec2 add2(vec2 a, vec2 b) {
    const vec2 s = two_sum(a.x, b.x), t = two_sum(a.y, b.y); precise const float c = s.y + t.x; const vec2 u = two_sum(s.x, c); precise const float d = u.y + t.y; return two_sum(u.x, d);
}
vec2 mul2(vec2 a, vec2 b) { const vec2 p = two_product(a.x, b.x); precise const float c = a.x * b.y; precise const float d = a.y * b.x + c; precise const float e = p.y + d; return two_sum(p.x, e); }

const vec2 kOdd[10] = {vec2(1.0f, 0.0f), vec2(0.333333343f, -9.93410776e-09f), vec2(0.200000003f, -2.98023228e-09f), vec2(0.142857149f, -6.386212e-09f), vec2(0.111111112f, -8.27842295e-10f), vec2(0.0909090936f, -2.70930212e-09f), vec2(0.0769230798f, -2.86560797e-09f),
    vec2(0.0666666701f, -3.47693763e-09f), vec2(0.0588235296f, -2.19134724e-10f), vec2(0.0526315793f, -3.92135824e-10f)};  // 1 / (2k + 1)
// std::log1p(y) for y from 0 to 2^126: 1 + y = m * 2^k, then log(m) = 2 atanh((m - 1) / (m + 1)).
float log1p_c(float y) {
    if (y < 1.4901161e-08f) return y;
    const vec2 u = two_sum(1.0f, y); int k = int(floatBitsToUint(u.x) >> 23) - 127; if ((floatBitsToUint(u.x) & 0x7fffffu) > 0x3504f3u) k++;
    const float half_k = uintBitsToFloat(uint(127 - k) << 23); const vec2 f = k == 0 ? vec2(y, 0.0f) : add2(vec2(u.x * half_k, u.y * half_k), vec2(-1.0f, 0.0f)), b = add2(f, vec2(2.0f, 0.0f));
    const float q = divide(f.x, b.x); const vec2 r = add2(f, mul2(vec2(-q, 0.0f), b)), s = two_sum(q, divide(r.x, b.x)), z = mul2(s, s);
    vec2 p = kOdd[9]; for (int i = 8; i >= 0; i--) p = add2(mul2(p, z), kOdd[i]);
    p = mul2(p, s); return add2(vec2(2.0f * p.x, 2.0f * p.y), mul2(vec2(float(k), 0.0f), vec2(0.693147182f, -1.90465421e-09f))).x;
}
