// Floats with the bits of the scalar kernels (vec.h). Vulkan promises correct rounding only for sums and products; the rest is made here:
// divisions and roots are exact in whole numbers, vexp() is a chain of sums and products, exp_c() and log1p_c() stand for those of the C
// library and carry about 45 bits before they round. Subnormal results are written as such, but a card may read them as 0.
// tests/test_gpu_steps.cpp also reads this file as C++.

// m: 25 bits, the lowest of them for rounding; rest: whether anything is left below. The value is m * 2^(e - 151).
float rounded(uint m, bool rest, int e) {
    if (e >= 255) return uintBitsToFloat(0x7f800000u);
    if (e < 1) { const int s = 1 - e; if (s > 25) return 0.0f; rest = rest || (m & ((1u << s) - 1u)) != 0u; m >>= s; e = 1; }
    const uint k = (m >> 1) + (((m & 1u) != 0u && (rest || (m & 2u) != 0u)) ? 1u : 0u);
    return uintBitsToFloat((uint(e - 1) << 23) + k);
}
// a / b for a >= 0 and a normal b > 0. The card's own division is only the first guess.
float ratio(float a, float b) {
    const uint x = floatBitsToUint(a), y = floatBitsToUint(b); if (x < 0x800000u || x >= 0x7f800000u) return a;
    if (y >= 0x7f800000u) return 0.0f;
    const uint p = (x & 0x7fffffu) | 0x800000u, q = (y & 0x7fffffu) | 0x800000u; const int shift = p >= q ? 24 : 25;
    uint m = uint(float(p) / float(q) * float(1 << shift)); int r = int((p << shift) - m * q);  // what is left fits, though its parts do not
    const int more = int(floor(float(r) / float(q))); m += uint(more); r -= more * int(q);
    for (int i = 0; i < 2; i++) { if (r < 0) { m--; r += int(q); } if (r >= int(q)) { m++; r -= int(q); } }
    return rounded(m, r != 0, int(x >> 23) - int(y >> 23) + 151 - shift);
}
// The root of a normal a > 0, or 0.
float root(float a) {
    const uint x = floatBitsToUint(a); if (x < 0x800000u || x >= 0x7f800000u) return a;
    const int e = int(x >> 23) - 127, odd = e & 1; const uint p = (x & 0x7fffffu) | 0x800000u;  // a = p * 2^(e - 23)
    uint m = uint(sqrt(float(p << odd)) * 5792.6187f); int r = int((p << (25 + odd)) - m * m);  // 2^12.5
    for (int i = 0; i < 2; i++) { const int more = int(floor(float(r) / (2.0f * float(m)))); m += uint(more); r = int((p << (25 + odd)) - m * m); }
    for (int i = 0; i < 2; i++) { if (r < 0) { m--; r += int(2u * m + 1u); } if (r > int(2u * m)) { r -= int(2u * m + 1u); m++; } }
    return rounded(m, r != 0, (e - odd) / 2 + 127);
}

float times_power(float p, int n) { return uintBitsToFloat(floatBitsToUint(p) + (uint(n) << 23)); }
float vexp(float x) {
    x = x < -87.0f ? -87.0f : x > 88.0f ? 88.0f : x;
    precise const float t = x * 1.44269504088896341f; const int k = int(roundEven(t)); const float n = float(k);
    precise const float r0 = n * -0.693359375f + x; precise const float r = n * 2.12194440e-4f + r0; precise const float r2 = r * r;
    precise float p = 1.9875691500e-4f;
    p = p * r + 1.3981999507e-3f; p = p * r + 8.3334519073e-3f; p = p * r + 4.1665795894e-2f; p = p * r + 1.6666665459e-1f; p = p * r + 5.0000001201e-1f;
    p = p * r2 + r; p = p + 1.0f; return times_power(p, k);
}
float vsigmoid(float x) { precise const float y = 0.0f - x; precise const float s = 1.0f + vexp(y); return ratio(1.0f, s); }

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
float over(float a, float b) { const float q = ratio(abs(a), b); return a < 0.0f ? -q : q; }

const vec2 kPart[14] = {vec2(1.0f, 0.0f), vec2(1.0f, 0.0f), vec2(0.5f, 0.0f), vec2(0.166666672f, -4.96705388e-09f), vec2(0.0416666679f, -1.24176347e-09f), vec2(0.00833333377f, -4.34617203e-10f), vec2(0.00138888892f, -3.36310944e-11f),
    vec2(0.000198412701f, -2.72559687e-12f), vec2(2.48015876e-05f, -3.40699609e-13f), vec2(2.75573188e-06f, 3.79357122e-14f), vec2(2.755732e-07f, -7.57511221e-15f), vec2(2.50521079e-08f, 4.41762304e-16f), vec2(2.08767559e-09f, 1.10828391e-16f), vec2(1.60590444e-10f, -5.35252651e-18f)};  // 1 / k!
const vec2 kOdd[10] = {vec2(1.0f, 0.0f), vec2(0.333333343f, -9.93410776e-09f), vec2(0.200000003f, -2.98023228e-09f), vec2(0.142857149f, -6.386212e-09f), vec2(0.111111112f, -8.27842295e-10f), vec2(0.0909090936f, -2.70930212e-09f), vec2(0.0769230798f, -2.86560797e-09f),
    vec2(0.0666666701f, -3.47693763e-09f), vec2(0.0588235296f, -2.19134724e-10f), vec2(0.0526315793f, -3.92135824e-10f)};  // 1 / (2k + 1)
// std::exp(x), but 0 instead of a subnormal; infinity where that has it.
float exp_c(float x) {
    if (x < -87.33654f) return 0.0f;
    if (x > 88.72283f) return uintBitsToFloat(0x7f800000u);
    precise const float t = x * 1.44269504f; const int k = int(roundEven(t)); const float n = float(k); precise const float r0 = n * -0.693359375f + x;
    const vec2 r = add2(vec2(r0, 0.0f), mul2(vec2(n, 0.0f), vec2(2.12194442e-4f, -1.64659497e-12f)));
    vec2 p = kPart[13]; for (int i = 12; i >= 0; i--) p = add2(mul2(p, r), kPart[i]);
    return times_power(p.x, k);
}
// std::log1p(y) for y from 0 to 2^126: 1 + y = m * 2^k, then log(m) = 2 atanh((m - 1) / (m + 1)).
float log1p_c(float y) {
    if (y < 1.4901161e-08f) return y;
    const vec2 u = two_sum(1.0f, y); int k = int(floatBitsToUint(u.x) >> 23) - 127; if ((floatBitsToUint(u.x) & 0x7fffffu) > 0x3504f3u) k++;
    const float half_k = uintBitsToFloat(uint(127 - k) << 23); const vec2 f = k == 0 ? vec2(y, 0.0f) : add2(vec2(u.x * half_k, u.y * half_k), vec2(-1.0f, 0.0f)), b = add2(f, vec2(2.0f, 0.0f));
    const float q = over(f.x, b.x); const vec2 r = add2(f, mul2(vec2(-q, 0.0f), b)), s = two_sum(q, over(r.x, b.x)), z = mul2(s, s);
    vec2 p = kOdd[9]; for (int i = 8; i >= 0; i--) p = add2(mul2(p, z), kOdd[i]);
    p = mul2(p, s); return add2(vec2(2.0f * p.x, 2.0f * p.y), mul2(vec2(float(k), 0.0f), vec2(0.693147182f, -1.90465421e-09f))).x;
}
float sigmoid_c(float x) { if (x < -88.72283f) return 0.0f; precise const float s = 1.0f + exp_c(-x); return ratio(1.0f, s); }
