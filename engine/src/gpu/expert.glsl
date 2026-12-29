// A row of an expert with M inputs, the first `count` of which are wanted: part of expert.comp, once for each M, so that a driver can keep all sums in registers.
void ROW(uint g, uint row, uint count) {
    const uint r = row & 15, bits = (r & 7) * 4, upper = r >> 3; uint from[M]; precise float acc[M]; for (uint i = 0; i < M; i++) { from[i] = p.from + pairs[i] / SHARE * p.step_in; acc[i] = 0; }
    if (KIND == 4 || KIND == 16 || KIND == 18) for (uint k = 0; k < NC / 32; k++) {
        int a[M]; for (uint i = 0; i < M; i++) a[i] = 0;
        if (KIND == 16) {  // value + 8, two to a byte
            for (uint c = k * 8; c < k * 8 + 8; c += 2) { const uint v = w[g + c * 8 + r], lo = v & 0x0f0f0f0fu, hi = v >> 4 & 0x0f0f0f0fu; for (uint i = 0; i < M; i++) a[i] += dot4(lo, b[from[i] + c]) + dot4(hi, b[from[i] + c + 1]); }
            for (uint i = 0; i < M; i++) { const uint q = from[i] + NC / 4 + NC / 32 + 2 * k; a[i] -= 8 * (int(b[q]) + int(b[q + 1])); }
        } else if (KIND == 18) for (uint c = k * 8; c < k * 8 + 8; c += 2) { const uint v = w[g + c * 8 + r], lo = values(v), hi = values(v >> 4); for (uint i = 0; i < M; i++) a[i] += dot4(lo, b[from[i] + c]) + dot4(hi, b[from[i] + c + 1]); }
        else for (uint c = k * 8; c < k * 8 + 8; c++) { const uint v = w[g + c * 16 + r]; for (uint i = 0; i < M; i++) a[i] += dot4(v, b[from[i] + c]); }
        const float f = KIND == 18 ? uintBitsToFloat(bitfieldExtract(w[g + p.scales + k * 4 + (r >> 2)], int(r & 3) * 8, 8) << 23) : half_float(bitfieldExtract(w[g + p.scales + k * 8 + (r >> 1)], int(r & 1) * 16, 16)); for (uint i = 0; i < M; i++) acc[i] = mul_add(product_of(f, get(from[i] + NC / 4 + k)), float(a[i]), acc[i]);
    } else for (uint s = 0; s < NC / 256; s++) {
        precise float sa[M], sm[M]; for (uint i = 0; i < M; i++) { sa[i] = 0; sm[i] = 0; }  // sm: of the minimums, only in K5 and K4
        for (uint k = s * 8; k < s * 8 + 8; k++) {
            int a[M], scale; for (uint i = 0; i < M; i++) a[i] = 0;
            if (KIND == 3) {  // each 16 inputs have a scale of their own, and codes that are 32 too large
                for (uint h = 2 * k; h < 2 * k + 2; h++) {
                    const uint more = w[g + p.extra + h * 16 + r]; int e[M]; for (uint i = 0; i < M; i++) e[i] = -32 * int(b[from[i] + NC / 4 + NC / 32 + h]);
                    for (uint j = 0; j < 2; j++) {
                        const uint v = w[g + (h * 2 + j) * 16 + r], lo = (v & 0x0f0f0f0fu) | ((j == 0 ? more << 4 : more) & 0x30303030u), hi = (v >> 4 & 0x0f0f0f0fu) | ((j == 0 ? more << 2 : more >> 2) & 0x30303030u), q = h * 4 + 2 * j;
                        for (uint i = 0; i < M; i++) e[i] += dot4(lo, b[from[i] + q]) + dot4(hi, b[from[i] + q + 1]);
                    }
                    const float f = float(bitfieldExtract(int(w[g + p.scales + h * 4 + (r >> 2)]), int(r & 3) * 8, 8)); for (uint i = 0; i < M; i++) sa[i] = mul_add(product_of(f, get(from[i] + NC / 4 + k)), float(e[i]), sa[i]);
                }
                continue;
            }
            if (KIND == 1) {
                for (uint j = 0; j < 4; j++) { const uint v = w[g + (k * 4 + j) * 16 + r], lo = values(v), hi = values(v >> 4), q = k * 8 + 2 * j; for (uint i = 0; i < M; i++) a[i] += dot4(lo, b[from[i] + q]) + dot4(hi, b[from[i] + q + 1]); }
                scale = bitfieldExtract(int(w[g + p.scales + k * 4 + (r >> 2)]), int(r & 3) * 8, 8);
            } else if (FIVE) {
                const uint more = KIND == 17 ? 0 : w[g + p.extra + k * 16 + r], at = k * 4 + (r >> 2), least = bitfieldExtract(w[g + p.scales + NC / 8 + at], int(r & 3) * 8, 8);
                for (uint j = 0; j < 4; j++) {
                    const uint v = w[g + (k * 4 + j) * 16 + r], lo = (v & 0x0f0f0f0fu) | (more >> 2 * j & 0x01010101u) << 4, hi = (v >> 4 & 0x0f0f0f0fu) | (more >> 2 * j + 1 & 0x01010101u) << 4, q = k * 8 + 2 * j;
                    for (uint i = 0; i < M; i++) a[i] += dot4(lo, b[from[i] + q]) + dot4(hi, b[from[i] + q + 1]);
                }
                for (uint i = 0; i < M; i++) { const uint q = from[i] + NC / 4 + NC / 32 + 2 * k; sm[i] = mul_add(float(least), product_of(get(from[i] + NC / 4 + k), float(int(b[q]) + int(b[q + 1]))), sm[i]); }
                scale = int(bitfieldExtract(w[g + p.scales + at], int(r & 3) * 8, 8));
            } else {
                const uint x = g + p.extra + k * (KIND == 11 ? 14 : 20) + upper;
                for (uint h = 0; h < 2; h++) {  // 16 inputs: a word of entries, and for each place in them the row's four signs, see signs3()
                    const uint v = w[g + (2 * k + h) * 16 + r], y = x + h * (KIND == 11 ? 6 : 8);
                    uint neg = (w[y] >> bits & 15) | (w[y + 2] >> bits & 15) << 8 | (w[y + 4] >> bits & 15) << 16, ninth = 0;
                    if (KIND == 11) { const uint e = w[x + 12] >> bits >> h & 5, o = neg ^ neg >> 8 ^ neg >> 16 ^ e; neg |= (e | ((o ^ o << 1) & 10)) << 24; }
                    else { neg |= (w[y + 6] >> bits & 15) << 24; ninth = w[x + 16 + 2 * h] >> bits; }
                    for (uint j = 0; j < 4; j++) {
                        const uint n = neg >> j & 0x01010101u, size = book[bitfieldExtract(v, int(j) * 8, 8) | (KIND == 11 ? 0 : (ninth >> j & 1) << 8)], v4 = (size ^ n * 255) + n, q = k * 8 + h * 4 + j;
                        for (uint i = 0; i < M; i++) a[i] += dot4(v4, b[from[i] + q]);
                    }
                }
                scale = int(2 * (w[g + p.scales + (k >> 1) * 4 + (r >> 2)] >> ((r & 3) * 8 + (k & 1) * 4) & 15) + 1);
            }
            for (uint i = 0; i < M; i++) sa[i] = mul_add(product_of(float(scale), get(from[i] + NC / 4 + k)), float(a[i]), sa[i]);
        }
        const float f = product_of(half_float(bitfieldExtract(w[g + p.d + s * 8 + (r >> 1)], int(r & 1) * 16, 16)), uintBitsToFloat(UNIT)); for (uint i = 0; i < M; i++) acc[i] = mul_add(f, sa[i], acc[i]);
        if (FIVE) { const float e = -half_float(bitfieldExtract(w[g + p.d + NC / 32 + s * 8 + (r >> 1)], int(r & 1) * 16, 16)); for (uint i = 0; i < M; i++) acc[i] = mul_add(e, sm[i], acc[i]); }
    }
    // A driver may leave out 0 + x at the beginning, and then a sum can be -0, which the scalar kernels never give.
    for (uint i = 0; i < M; i++) if (i < count) { const uint u = floatBitsToUint(acc[i]); b[p.to[gl_WorkGroupID.z] + pairs[i] * p.rows + row] = u == 0x80000000u ? 0 : u; }
}
#undef M
#undef ROW
