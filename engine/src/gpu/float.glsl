// Floats on the card, bit for bit as kernels_scalar.cpp makes them. A Vulkan card adds and multiplies exactly as a processor does, but
// may be off by some units in a division or a root, and may join a product with a sum; so those are written out here. Only numbers below
// 2^-126, and what is made from them, may become 0. Programs include this after they have declared their working memory as `uint b[]`.
float sum_of(float a, float b) { precise const float r = a + b; return r; }
float product_of(float a, float b) { precise const float r = a * b; return r; }
float mul_add(float a, float b, float c) { precise const float t = a * b; precise const float r = t + c; return r; }  // V's fma of the scalar kernel: rounded twice
float power2(int e) { return uintBitsToFloat(uint(e + 127) << 23); }
// a / b for b > 0, neither infinite: a guess, put right by what is left over. Only its low bits are needed, as the guess is off by a few units.
float divide(float a, float b) {
    const uint ua = floatBitsToUint(a), ub = floatBitsToUint(b), sign = ua & 0x80000000u; if ((ua & 0x7f800000u) == 0) return uintBitsToFloat(sign);
    const uint ma = (ua & 0x7fffffu) | 0x800000u, mb = (ub & 0x7fffffu) | 0x800000u, up = ma < mb ? 24 : 23;
    uint q = uint(float(ma) / float(mb) * float(1u << up)); int left = int((ma << up) - q * mb);
    for (int i = 0; i < 8 && left < 0; i++) { q--; left += int(mb); }
    for (int i = 0; i < 8 && left >= int(mb); i++) { q++; left -= int(mb); }
    const int e = int(ua >> 23 & 255) - int(ub >> 23 & 255) + 150 - int(up);
    if (e < 1) {  // below 2^-126, where a card may go on with 0
        const int down = 1 - e; if (down > 24) return uintBitsToFloat(sign);
        const uint half_way = 1u << (down - 1), rest = q & (2u * half_way - 1); q >>= down; if (rest > half_way || (rest == half_way && (left > 0 || (q & 1) == 1))) q++;
        return uintBitsToFloat(sign | q);
    }
    if (2 * uint(left) > mb) q++;
    return uintBitsToFloat(sign | ((uint(e) << 23) + (q - 0x800000u)));  // q can be 2^24: the carry goes into the exponent
}
float root(float a) {  // the square root of a >= 0
    const uint u = floatBitsToUint(a); if ((u & 0x7f800000u) == 0) return 0;
    const int e = int(u >> 23) - 127, odd = e & 1; const uint m = ((u & 0x7fffffu) | 0x800000u), up = 23 + odd;  // m * 2^up lies between 2^46 and 2^48
    uint q = uint(sqrt(float(m) * float(1u << odd)) * 2896.309375740099); int left = int((m << up) - q * q);
    for (int i = 0; i < 8 && left < 0; i++) { q--; left += int(2 * q + 1); }
    for (int i = 0; i < 8 && left > int(2 * q); i++) { left -= int(2 * q + 1); q++; }
    if (left > int(q)) q++;
    return uintBitsToFloat((uint((e - odd) / 2 + 127) << 23) + (q - 0x800000u));
}
float vexp(float x) {  // as in vec.h
    x = min(max(x, -87.0), 88.0); const float n = roundEven(product_of(x, 1.44269504088896341)), r = mul_add(n, 2.12194440e-4, mul_add(n, -0.693359375, x));
    float p = mul_add(1.9875691500e-4, r, 1.3981999507e-3); p = mul_add(p, r, 8.3334519073e-3); p = mul_add(p, r, 4.1665795894e-2); p = mul_add(p, r, 1.6666665459e-1); p = mul_add(p, r, 5.0000001201e-1);
    p = sum_of(mul_add(p, product_of(r, r), r), 1.0); return uintBitsToFloat(floatBitsToUint(p) + (uint(int(n)) << 23));
}
float vsigmoid(float x) { return divide(1.0, sum_of(1.0, vexp(sum_of(0.0, -x)))); }
float vsilu(float x) { return product_of(x, vsigmoid(x)); }

// std::exp, rounded to the nearest float: 2^(x * log2 e) with 64 binary places. x: low word, y: high word.
uvec2 high_product(uvec2 a, uvec2 b) {
    uint l0, h0, l1, h1, l2, h2, l3, h3, c, d; umulExtended(a.x, b.x, h0, l0); umulExtended(a.x, b.y, h1, l1); umulExtended(a.y, b.x, h2, l2); umulExtended(a.y, b.y, h3, l3);
    uint m = uaddCarry(h0, l1, c); m = uaddCarry(m, l2, d); uint r = uaddCarry(l3, h1, l0), s; r = uaddCarry(r, h2, s); uint t; r = uaddCarry(r, c + d, t); return uvec2(r, h3 + l0 + s + t);
}
float exact_exp(float x) {
    const uint u = floatBitsToUint(x), e = u >> 23 & 255; if ((u & 0x7fffffffu) > 0x7f800000u) return x; if (x > 88.72283) return uintBitsToFloat(0x7f800000u); if (x < -87.33654) return 0; if (e < 90) return 1;
    // |x| * log2 e as 32 whole bits and 64 places: 24 bits times (log2 e) / 2, moved by the exponent
    const uint m = (u & 0x7fffffu) | 0x800000u; uint l0, h0, l1, h1, c; umulExtended(m, 0x5c17f0bcu, h0, l0); umulExtended(m, 0xb8aa3b29u, h1, l1);
    uvec3 t = uvec3(l0, uaddCarry(h0, l1, c), 0); t.z = h1 + c; uint down = 149 - e;
    for (; down >= 32; down -= 32) t = uvec3(t.y, t.z, 0);
    if (down > 0) t = uvec3(t.x >> down | t.y << (32 - down), t.y >> down | t.z << (32 - down), t.z >> down);
    if ((u & 0x80000000u) != 0) { t = ~t; t.x = uaddCarry(t.x, 1u, c); t.y = uaddCarry(t.y, c, c); t.z += c; }
    const uvec2 y = high_product(t.xy, uvec2(0xd1cf79acu, 0xb17217f7u)); uvec2 a = uvec2(0, 0x40000000u);  // times ln 2; a: two whole bits
    for (uint k = 20; k > 0; k--) { a = high_product(a, y); const uint r = (a.y % k) << 16 | a.x >> 16; a = uvec2((r / k) << 16 | ((r % k) << 16 | (a.x & 0xffffu)) / k, a.y / k); a.y += 0x40000000u; }
    return uintBitsToFloat(uint(int(t.z) + 126 << 23) + ((a.y + 64) >> 7));
}
float sigmoid(float x) { if (x < -88.72283) return 0; return divide(1.0, sum_of(1.0, exact_exp(-x))); }  // as in model.h

float half_float(uint h) {
    const uint m = h & 0x7fffu; const float f = m < 0x400u ? float(m) * 5.9604644775390625e-8 : m < 0x7c00u ? uintBitsToFloat((m << 13) + 0x38000000u) : uintBitsToFloat((m << 13) + 0x70000000u);
    return (h & 0x8000u) != 0 ? -f : f;
}
uint to_half(float f) {  // f >= 0
    if (f >= 65520.0) return 0x7c00u;
    if (f < 6.103515625e-05) return uint(roundEven(product_of(f, 16777216.0)));
    const uint u = floatBitsToUint(f), q = (u >> 13) - 0x1c000u, rest = u & 0x1fffu; return q + (rest > 0x1000u || (rest == 0x1000u && (q & 1) == 1) ? 1 : 0);
}

float get(uint at) { return uintBitsToFloat(b[at]); }
void set(uint at, float x) { b[at] = floatBitsToUint(x); }
// Thirty-two floats as part `k` of an input for product.comp, which lies at the word `to` and has nc numbers: Gpu::put_input() writes the same.
void put_part(uint to, uint nc, uint k, const float x[32]) {
    float top = 0; for (int i = 0; i < 32; i++) top = max(top, abs(x[i]));
    const float up = top > 0 ? divide(127.0, top) : 0; set(to + nc / 4 + k, divide(top, 127.0));
    for (int h = 0; h < 2; h++) { int sum = 0; for (int w = 0; w < 4; w++) { uint v = 0; for (int i = 0; i < 4; i++) { const int q = int(roundEven(product_of(x[h * 16 + w * 4 + i], up))); sum += q; v |= uint(q & 255) << (8 * i); } b[to + k * 8 + h * 4 + w] = v; } b[to + nc / 4 + nc / 32 + 2 * k + h] = uint(sum); }
}

// Word 0 of the working memory: not 0 once a program has found out that something is missing on the card. What comes after it then must not change anything.
bool stopped() { return b[0] != 0; }
