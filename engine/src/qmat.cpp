#include "qmat.h"

#include <cstring>
#include <stdexcept>

#include "iq_tables.h"

namespace mk {

const int8_t kLut[3][16] = {
    {-4, -12, -20, -28, -36, -44, -52, -62, 4, 12, 20, 28, 36, 44, 52, 62},
    {-1, -3, -5, -7, -9, -11, -13, -15, 1, 3, 5, 7, 9, 11, 13, 15},
    {-127, -104, -83, -65, -49, -35, -22, -10, 1, 13, 25, 38, 53, 69, 89, 113},
};

GroupLayout group_layout(Fmt f, int nc) {
    size_t s = nc / kSuper;
    GroupLayout l{};
    auto lay = [&](size_t codes, size_t extra, size_t scales, size_t mins, size_t d, size_t dmin) {
        l.codes = 0; l.extra = codes * s; l.scales = l.extra + extra * s; l.mins = l.scales + scales * s;
        l.d = l.mins + mins * s; l.dmin = l.d + d * s; l.stride = align_up(l.dmin + dmin * s, 64);
    };
    switch (f) {
        case Fmt::X3: lay(1024, 512, 128, 0, 32, 0); break;
        case Fmt::N4: lay(2048, 0, 128, 0, 32, 0); break;
        case Fmt::K5: lay(2048, 512, 128, 128, 32, 32); break;
        case Fmt::K6: case Fmt::T6: lay(2048, 1024, 256, 0, 32, 0); break;
        case Fmt::B8: lay(4096, 0, 256, 0, 0, 0); break;
        case Fmt::BF: l.stride = align_up((size_t)nc * kRows * 2, 64); break;
        case Fmt::FF: l.stride = (size_t)nc * kRows * 4; break;
    }
    return l;
}

FmtChoice choose_format(uint32_t t) {
    switch (t) {
        case G_IQ3_XXS: return {Fmt::X3, LUT_IQ3XXS};
        case G_IQ3_S: return {Fmt::N4, LUT_IQ3S};
        case G_IQ4_XS: return {Fmt::N4, LUT_IQ4};
        case G_Q4_K: case G_Q5_K: return {Fmt::K5, 0};
        case G_Q6_K: case G_Q3_K: return {Fmt::K6, 0};
        case G_Q8_0: case G_Q4_0: case G_Q5_0: case G_IQ4_NL: return {Fmt::B8, 0};
        case G_BF16: case G_F16: case G_F32: return {Fmt::BF, 0};
    }
    throw std::runtime_error(std::string("no matrix layout for ") + gtype_name(t));
}

static uint16_t rd16(const uint8_t* p) { uint16_t v; std::memcpy(&v, p, 2); return v; }
static void or64(uint8_t* p, int bit) { p[bit >> 3] |= uint8_t(1u << (bit & 7)); }

void pack_group(uint32_t gt, const uint8_t* rows, size_t rb, int have, int nc, uint8_t* dst) {
    auto ch = choose_format(gt);
    auto L = group_layout(ch.fmt, nc);
    std::memset(dst, 0, L.stride);
    if (ch.fmt == Fmt::BF) {
        std::vector<float> f(nc);
        for (int r = 0; r < have; r++) {
            dequant_row(gt, rows + r * rb, f.data(), nc);
            for (int c = 0; c < nc; c++) {
                uint32_t u; std::memcpy(&u, &f[c], 4);
                if (u & 0xFFFF) throw std::runtime_error("float matrix is not exactly representable as bfloat16");
                uint16_t v = u >> 16; std::memcpy(dst + (size_t(c) * kRows + r) * 2, &v, 2);
            }
        }
        return;
    }
    // Low nibble store: chunk = 8 inputs x 16 rows; byte (row*4 + k) holds inputs k (low half) and k+4 (high half).
    auto nib = [&](int r, int c, int v) { dst[L.codes + size_t(c / 8) * 64 + r * 4 + (c & 3)] |= uint8_t(v << ((c & 4) ? 4 : 0)); };
    for (int r = 0; r < have; r++) {
        for (int s = 0; s < nc / kSuper; s++) {
            const int c0 = s * kSuper;
            auto put_d = [&](size_t base, uint16_t h) { std::memcpy(dst + base + (s * kRows + r) * 2, &h, 2); };
            if (ch.fmt == Fmt::B8) {
                for (int b = 0; b < 8; b++) {
                    const uint8_t* q = rows + r * rb + (s * 8 + b) * gtype_info(gt).bytes; uint32_t hi; std::memcpy(&hi, q + 2, 4);
                    std::memcpy(dst + L.scales + ((s * 8 + b) * kRows + r) * 2, q, 2);
                    for (int i = 0; i < 32; i++) {
                        const int c = c0 + b * 32 + i, sh = i / 16 * 4, four = (q[2 + (i & 15)] >> sh) & 15;
                        const int v = gt == G_Q8_0 ? (int8_t)q[2 + i] : gt == G_Q4_0 ? four - 8 : gt == G_IQ4_NL ? kLut[LUT_IQ4][four] : int(((q[6 + (i & 15)] >> sh) & 15) | ((hi >> i) & 1) << 4) - 16;
                        dst[L.codes + size_t(c / 4) * 64 + r * 4 + (c & 3)] = uint8_t(int8_t(v));
                    }
                }
                continue;
            }
            const uint8_t* q = rows + r * rb + size_t(s) * gtype_info(gt).bytes;
            auto scale = [&](int b) -> uint8_t& { return dst[L.scales + (s * 8 + b) * kRows + r]; };
            switch (gt) {
            case G_IQ3_XXS:
                put_d(L.d, rd16(q));
                for (int b = 0; b < 8; b++) {
                    uint32_t u; std::memcpy(&u, q + 66 + 4 * b, 4);
                    scale(b) = uint8_t(2 * (u >> 28) + 1);  // value = d * 0.25 * scale
                    for (int g = 0; g < 8; g++) dst[L.codes + size_t((c0 + b * 32 + g * 4) / 16) * 64 + r * 4 + (g & 3)] = q[2 + b * 8 + g];
                    for (int i = 0; i < 32; i++) {
                        uint32_t sg = (u >> (7 * (i / 8))) & 127, par = sg; par ^= par >> 4; par ^= par >> 2; par ^= par >> 1; sg |= (par & 1) << 7;
                        // Sign planes: per 16 inputs, plane p = input index mod 4, bit = row*4 + input/4.
                        int c = c0 + b * 32 + i;
                        if ((sg >> (i & 7)) & 1) or64(dst + L.extra + size_t(c / 16) * 32 + (c & 3) * 8, r * 4 + ((c >> 2) & 3));
                    }
                }
                break;
            case G_IQ3_S: {
                const uint8_t *ql = q + 2, *qh = q + 66, *sg = q + 74, *sc = q + 106;
                put_d(L.d, rd16(q));
                for (int b = 0; b < 8; b++) {
                    scale(b) = uint8_t(1 + 2 * ((sc[b / 2] >> (4 * (b & 1))) & 15));
                    for (int i = 0; i < 32; i++) {
                        int gi = b * 8 + i / 4, idx = ql[gi] | (((qh[gi / 8] >> (gi & 7)) & 1) << 8);
                        int mag = (kGridIQ3S[idx] >> (3 * (i & 3))) & 7, neg = (sg[b * 4 + i / 8] >> (i & 7)) & 1;
                        nib(r, c0 + b * 32 + i, mag | (neg ? 0 : 8));
                    }
                }
                break; }
            case G_IQ4_XS: {
                int sh = rd16(q + 2); put_d(L.d, rd16(q));
                for (int b = 0; b < 8; b++) {
                    scale(b) = uint8_t(int8_t((((q[4 + b / 2] >> (4 * (b & 1))) & 15) | (((sh >> (2 * b)) & 3) << 4)) - 32));
                    for (int i = 0; i < 32; i++) nib(r, c0 + b * 32 + i, (q[8 + b * 16 + (i & 15)] >> (i / 16 * 4)) & 15);
                }
                break; }
            case G_Q4_K: case G_Q5_K: {  // same structure; the 4-bit kind has no high bits
                static const uint8_t none[32] = {}; const bool five = gt == G_Q5_K; const uint8_t *k = q + 4, *qh = five ? q + 16 : none, *ql = q + (five ? 48 : 16);
                put_d(L.d, rd16(q)); put_d(L.dmin, rd16(q + 2));
                for (int b = 0; b < 8; b++) {
                    scale(b) = uint8_t(b < 4 ? k[b] & 63 : (k[b + 4] & 15) | ((k[b - 4] >> 6) << 4));
                    dst[L.mins + (s * 8 + b) * kRows + r] = uint8_t(b < 4 ? k[b + 4] & 63 : (k[b + 4] >> 4) | ((k[b] >> 6) << 4));
                    for (int i = 0; i < 32; i++) {
                        int c = c0 + b * 32 + i; nib(r, c, (ql[(b / 2) * 32 + i] >> (4 * (b & 1))) & 15);
                        // High bits: one 64-byte vector per 32 inputs; bit (input/4) of byte (row*4 + input mod 4).
                        if ((qh[i] >> b) & 1) dst[L.extra + size_t(c / 32) * 64 + r * 4 + (i & 3)] |= uint8_t(1u << (i >> 2));
                    }
                }
                break; }
            case G_Q3_K:
                put_d(L.d, rd16(q + 108));
                for (int i = 0; i < 256; i++) { const int c = c0 + i, v = q3k_code(q, i) + 32; nib(r, c, v & 15); dst[L.extra + size_t(c / 16) * 64 + r * 4 + (c & 3)] |= uint8_t((v >> 4) << (2 * ((c >> 2) & 3))); }
                for (int b = 0; b < 16; b++) dst[L.scales + (s * 16 + b) * kRows + r] = uint8_t(int8_t(q3k_scale(q, b)));
                break;
            case G_Q6_K: {
                put_d(L.d, rd16(q + 208));
                for (int i = 0; i < 256; i++) {
                    int blk = i / 128, j = i % 128, c = c0 + i;
                    nib(r, c, (q[blk * 64 + j % 64] >> (j / 64 * 4)) & 15);
                    int hi = (q[128 + blk * 32 + j % 32] >> (j / 32 * 2)) & 3;
                    // Two high bits: one 64-byte vector per 16 inputs, field (input/4).
                    dst[L.extra + size_t(c / 16) * 64 + r * 4 + (c & 3)] |= uint8_t(hi << (2 * ((c >> 2) & 3)));
                }
                for (int b = 0; b < 16; b++) dst[L.scales + (s * 16 + b) * kRows + r] = q[192 + b];
                break; }
            }
        }
    }
}

static int x3_code(const uint8_t* g, const GroupLayout& L, int r, int c) {
    int idx = g[L.codes + size_t(c / 16) * 64 + r * 4 + ((c >> 2) & 3)];
    int bit = r * 4 + ((c >> 2) & 3);
    int neg = (g[L.extra + size_t(c / 16) * 32 + (c & 3) * 8 + (bit >> 3)] >> (bit & 7)) & 1;
    return ((kGridIQ3XXS[idx] >> (3 * (c & 3))) & 7) | (neg ? 0 : 8);
}

void expand_x3_group(const uint8_t* x3, int nc, uint8_t* n4) {
    auto A = group_layout(Fmt::X3, nc), B = group_layout(Fmt::N4, nc);
    // Four 4-bit codes per codebook entry, spread over four bytes.
    static const auto table = [] {
        std::vector<uint32_t> t(256);
        for (int i = 0; i < 256; i++) for (int k = 0; k < 4; k++) t[i] |= uint32_t((kGridIQ3XXS[i] >> (3 * k)) & 7) << (8 * k);
        return t;
    }();
    for (int c = 0; c < nc / 16; c++) {
        const uint8_t* idx = x3 + A.codes + size_t(c) * 64;
        uint64_t neg[4]; std::memcpy(neg, x3 + A.extra + size_t(c) * 32, 32);
        for (int r = 0; r < kRows; r++) {
            uint32_t w[4];
            for (int g = 0; g < 4; g++) {
                int bit = r * 4 + g;
                uint32_t pos = 0;
                for (int k = 0; k < 4; k++) pos |= uint32_t(((neg[k] >> bit) & 1) ^ 1) << (8 * k + 3);
                w[g] = table[idx[bit]] | pos;
            }
            uint32_t a = w[0] | w[1] << 4, b = w[2] | w[3] << 4;
            std::memcpy(n4 + B.codes + size_t(c) * 128 + r * 4, &a, 4);
            std::memcpy(n4 + B.codes + size_t(c) * 128 + 64 + r * 4, &b, 4);
        }
    }
    std::memcpy(n4 + B.scales, x3 + A.scales, nc / kSuper * 128);
    std::memcpy(n4 + B.d, x3 + A.d, nc / kSuper * 32);
}

void decode_group(const QMat& m, int gi, float* out) {
    auto L = group_layout(m.fmt, m.nc);
    const uint8_t* g = m.data + L.stride * gi;
    for (int r = 0; r < kRows; r++) for (int c = 0; c < m.nc; c++) {
        float v = 0;
        int s = c / kSuper, b = c / 32;
        auto h16 = [&](size_t base, int i) { return half_to_float(rd16(g + base + i * 2)); };
        auto nib = [&] { return (g[L.codes + size_t(c / 8) * 64 + r * 4 + (c & 3)] >> ((c & 4) ? 4 : 0)) & 15; };
        switch (m.fmt) {
        case Fmt::X3: v = h16(L.d, s * kRows + r) * 0.25f * g[L.scales + b * kRows + r] * kLut[LUT_IQ3XXS][x3_code(g, L, r, c)]; break;
        case Fmt::N4: v = h16(L.d, s * kRows + r) * (m.lut == LUT_IQ3XXS ? 0.25f : 1.0f) * (int8_t)g[L.scales + b * kRows + r] * kLut[m.lut][nib()]; break;
        case Fmt::K5: {
            int q = nib() | ((g[L.extra + size_t(b) * 64 + r * 4 + (c & 3)] >> ((c & 31) >> 2)) & 1) << 4;
            v = h16(L.d, s * kRows + r) * g[L.scales + b * kRows + r] * q - h16(L.dmin, s * kRows + r) * g[L.mins + b * kRows + r]; break; }
        case Fmt::K6: {
            int q = nib() | ((g[L.extra + size_t(c / 16) * 64 + r * 4 + (c & 3)] >> (2 * ((c >> 2) & 3))) & 3) << 4;
            v = h16(L.d, s * kRows + r) * (int8_t)g[L.scales + (c / 16) * kRows + r] * (q - 32); break; }
        case Fmt::B8: v = h16(L.scales, b * kRows + r) * (int8_t)g[L.codes + size_t(c / 4) * 64 + r * 4 + (c & 3)]; break;
        case Fmt::T6: v = h16(L.d, s * kRows + r) * (int8_t)g[L.scales + (c / 16) * kRows + r] * (((g[L.extra + size_t(c / 16) * 64 + r * 4 + (c & 3)] >> (2 * ((c >> 2) & 3))) & 3) * 16 - 24.5f); break;
        case Fmt::BF: { uint32_t u = uint32_t(rd16(g + (size_t(c) * kRows + r) * 2)) << 16; std::memcpy(&v, &u, 4); break; }
        case Fmt::FF: std::memcpy(&v, g + (size_t(c) * kRows + r) * 4, 4); break;
        }
        out[size_t(r) * m.nc + c] = v;
    }
}

}  // namespace mk
