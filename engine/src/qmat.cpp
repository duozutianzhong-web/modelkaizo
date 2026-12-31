#include "qmat.h"

#include <cctype>
#include <cstring>
#include <stdexcept>
#include <vector>

#include "iq_tables.h"

namespace mk {

const float kLutUnit[LUTS] = {0.25f, 1, 1, 0.125f, 1};
const int8_t kLut[LUTS][16] = {
    {-4, -12, -20, -28, -36, -44, -52, -62, 4, 12, 20, 28, 36, 44, 52, 62},
    {-1, -3, -5, -7, -9, -11, -13, -15, 1, 3, 5, 7, 9, 11, 13, 15},
    {-127, -104, -83, -65, -49, -35, -22, -10, 1, 13, 25, 38, 53, 69, 89, 113},
    {-8, -25, -43, 0, 0, 0, 0, 0, 8, 25, 43, 0, 0, 0, 0, 0},
    {0, 1, 2, 3, 4, 6, 8, 12, 0, -1, -2, -3, -4, -6, -8, -12},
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
        case Fmt::D3: lay(1024, 448, 64, 0, 32, 0); break;
        case Fmt::Y3: lay(1024, 640, 64, 0, 32, 0); break;
        case Fmt::N4: lay(2048, 0, 128, 0, 32, 0); break;
        case Fmt::X2: lay(1024, 0, 128, 0, 32, 0); break;
        case Fmt::Y2: lay(1024, 128, 128, 0, 32, 0); break;
        case Fmt::X1: lay(1024, 0, 0, 0, 32, 0); break;
        case Fmt::S4: lay(2048, 0, 256, 0, 32, 0); break;
        case Fmt::K2: lay(1024, 0, 256, 0, 32, 32); break;
        case Fmt::K3: lay(1024, 512, 256, 0, 32, 0); break;
        case Fmt::K5: lay(2048, 512, 128, 128, 32, 32); break;
        case Fmt::K4: lay(2048, 0, 128, 128, 32, 32); break;
        case Fmt::K6: case Fmt::T6: lay(2048, 1024, 256, 0, 32, 0); break;
        case Fmt::B8: lay(4096, 0, 256, 0, 0, 0); break;
        case Fmt::P8: case Fmt::H8: lay(2048, 2048, 256, 0, 0, 0); break;
        case Fmt::Q4: lay(2048, 0, 256, 0, 0, 0); break;
        case Fmt::M4: lay(2048, 0, 128, 0, 0, 0); break;
        case Fmt::R2: case Fmt::R3: case Fmt::R4: lay(1024 + 512 * ring_planes(f), 0, 32, 0, 0, 0); l.dmin = l.d + 2 * kRows; l.stride = align_up(l.dmin, 64); break;
        case Fmt::BF: l.stride = align_up((size_t)nc * kRows * 2, 64); break;
        case Fmt::FF: l.stride = (size_t)nc * kRows * 4; break;
    }
    return l;
}

FmtChoice choose_format(uint32_t t, Dense how) {
    const bool dense = how != Dense::NO;
    switch (t) {
        case G_IQ2_XS: return {Fmt::X2, LUT_IQ2};
        case G_IQ2_XXS: return {Fmt::X1, LUT_IQ2};
        case G_IQ2_S: return {how == Dense::ALL ? Fmt::Y2 : Fmt::S4, LUT_IQ2};
        case G_Q2_K: return {Fmt::K2, 0};
        case G_IQ3_XXS: return {dense ? Fmt::D3 : Fmt::X3, LUT_IQ3XXS};
        case G_IQ3_S: return {dense ? Fmt::Y3 : Fmt::N4, LUT_IQ3S};
        case G_IQ4_XS: return {Fmt::N4, LUT_IQ4};
        case G_Q4_K: return {Fmt::K4, 0};
        case G_Q5_K: return {Fmt::K5, 0};
        case G_Q3_K: return {how == Dense::ALL ? Fmt::K3 : Fmt::K6, 0};
        case G_Q6_K: return {Fmt::K6, 0};
        case G_Q4_0: return {Fmt::Q4, 0};
        case G_MXFP4: return {Fmt::M4, LUT_MX};
        case G_Q8_0: case G_Q5_0: case G_IQ4_NL: return {Fmt::B8, 0};
        case G_BF16: case G_F16: case G_F32: return {Fmt::BF, 0};
    }
    throw Unreadable(gtype_name(t));
}
std::string unreadable_in(const std::string& name) {
    std::string low = name; for (char& c : low) c = c == '-' ? '_' : (char)std::tolower((unsigned char)c);
    for (uint32_t t : {G_Q4_1, G_Q5_1, G_IQ1_S, G_IQ1_M, G_TQ1_0, G_TQ2_0, G_MXFP4, G_NVFP4, G_Q1_0, G_Q2_0}) try { choose_format(t); } catch (const Unreadable& u) {
        std::string k = u.type; for (char& c : k) c = (char)std::tolower((unsigned char)c);
        for (size_t a = 0; (a = low.find(k, a)) != std::string::npos; a++) if ((!a || !std::isalnum((unsigned char)low[a - 1])) && (a + k.size() == low.size() || !std::isalnum((unsigned char)low[a + k.size()]))) return u.type;
    }
    return "";
}

static uint16_t rd16(const uint8_t* p) { uint16_t v; std::memcpy(&v, p, 2); return v; }
static uint32_t rd32(const uint8_t* p) { uint32_t v; std::memcpy(&v, p, 4); return v; }
static uint64_t rd64(const uint8_t* p) { uint64_t v; std::memcpy(&v, p, 8); return v; }
static void or32(uint8_t* p, uint32_t v) { v |= rd32(p); std::memcpy(p, &v, 4); }

// X2: 32 inputs x 16 rows take 128 bytes, arranged for the AVX-512 kernel. Eight inputs of a row are a codebook entry and the signs
// s0..s7, whose number is even. The first 64 bytes hold the low 8 bits of the entries. In the others each byte (row*4 + k) has two
// halves, one for each run of 16 inputs, about its inputs 4k..4k+3: s0 s1 s2 and s0^s1^s2^s3 if k is even, s4 s5 s6 and the ninth
// bit of some entry if k is odd (s4^s5^s6^s7 equals the bit in the half before). X1 is the same without a ninth bit: the four of a row are
// the 4-bit scale of its 32 inputs, the lowest one first.
static int x2_at(int r, int word) { return (r >> 2) * 16 + (word >> 1) * 8 + (r & 3) * 2 + (word & 1); }  // word = 0..3
static int x2_ninth(int at) { return (at >> 1) * 16 + (at & 1 ? 15 : 11); }  // which bit of the second half
static int parity4(int x) { return (0x6996 >> (x & 15)) & 1; }
static void x2_put(uint8_t* g, int r, int word, int v) {  // v as in the GGUF: entry, s0..s6
    const int e = v & 511, s = v >> 9, at = x2_at(r, word), nine = x2_ninth(at), up = word & 2 ? 4 : 0; uint8_t* h = g + 64 + r * 4 + (word & 1) * 2;
    g[at] = uint8_t(e); h[0] |= uint8_t(((s & 7) | parity4(s) << 3) << up); h[1] |= uint8_t(((s >> 4) & 7) << up); g[64 + nine / 8] |= uint8_t((e >> 8) << (nine & 7));
}
int x2_code(Fmt f, const uint8_t* g, int r, int c) {  // c = 0..31
    const int word = c >> 3, i = c & 7, at = x2_at(r, word), nine = x2_ninth(at), up = word & 2 ? 4 : 0; const uint8_t* h = g + 64 + r * 4 + (word & 1) * 2;
    const int e = g[at] | ((g[64 + nine / 8] >> (nine & 7)) & 1) << 8, par = (h[0] >> up >> 3) & 1, three = (h[i >> 2] >> up) & 7, k = i & 3;
    return (((f == Fmt::X1 ? kGridIQ2XXS[g[at]] : kGridIQ2XS[e]) >> (2 * i)) & 3) | ((k < 3 ? (three >> k) & 1 : parity4(three | par << 3)) ? 0 : 8);
}

// Y2 has the places of X1, but all eight signs, bit 3 of a nibble being the fourth one. Byte r of the 16 extra ones has two more bits for each of a row's entries.
int y2_code(const uint8_t* g, const GroupLayout& L, int r, int c) {
    const int b = c / 32, word = c >> 3 & 3; const uint8_t* x = g + L.codes + size_t(b) * 128; const int e = x[x2_at(r, word)] | (g[L.extra + size_t(b) * 16 + r] >> (2 * word) & 3) << 8;
    return (kGridIQ2S[e] >> (2 * (c & 7)) & 3) | (x[64 + r * 4 + (word & 1) * 2 + (c >> 2 & 1)] >> ((word & 2 ? 4 : 0) + (c & 3)) & 1 ? 0 : 8);
}
int x2_scale(Fmt f, const uint8_t* g, const GroupLayout& L, int r, int c) {
    if (f != Fmt::X1) return 2 * ((g[L.scales + size_t(c / 32) * kRows + r] >> (c & 16 ? 4 : 0)) & 15) + 1;
    const uint32_t h = rd32(g + size_t(c / 32) * 128 + 64 + r * 4); return 2 * int((h >> 11 & 1) | (h >> 14 & 2) | (h >> 25 & 4) | (h >> 28 & 8)) + 1;
}

void pack_group(uint32_t gt, const uint8_t* rows, size_t rb, int have, int nc, uint8_t* dst, Dense how) {
    const auto ch = choose_format(gt, how); const bool dense = how != Dense::NO;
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
    // Four or eight neighbouring inputs of a row are laid at once, one to a byte of a word.
    // Low nibbles: chunk = 8 inputs x 16 rows; byte (row*4 + k) holds inputs k (low half) and k+4 (high half).
    auto nibs = [&](int r, int c, uint64_t v) { const uint32_t w = uint32_t(v) | uint32_t(v >> 32) << 4; std::memcpy(dst + L.codes + size_t(c / 8) * 64 + r * 4, &w, 4); };
    // Fields of 2 bits: chunk = 16 inputs x 16 rows; byte (row*4 + k) holds inputs k, k+4, k+8 and k+12.
    auto pairs = [&](size_t base, int r, int c, uint32_t v) { or32(dst + base + size_t(c / 16) * 64 + r * 4, v << (2 * ((c >> 2) & 3))); };
    // Signs of 8 inputs. Planes of 64 bits: per 16 inputs, plane k = input index mod 4, bit = row*4 + input/4.
    auto signs = [&](uint8_t* planes, int n, int r, int c, uint32_t s) { for (int k = 0; k < n; k++) planes[k * 8 + r / 2] |= uint8_t(((s >> k & 1) | (s >> (k + 4) & 1) << 1) << ((r & 1) * 4 + (c >> 2 & 2))); };
    constexpr uint64_t kNib = 0x0F0F0F0F0F0F0F0Fu; constexpr uint32_t kPair = 0x03030303u;
    for (int r = 0; r < have; r++) {
        for (int s = 0; s < nc / kSuper; s++) {
            const int c0 = s * kSuper;
            auto put_d = [&](size_t base, uint16_t h) { std::memcpy(dst + base + (s * kRows + r) * 2, &h, 2); };
            if (ch.fmt == Fmt::Q4 || ch.fmt == Fmt::M4) {  // the codes stay as they are: value + 8, or places in the table
                const bool mx = ch.fmt == Fmt::M4; const size_t each = gtype_info(gt).bytes;
                for (int b = 0; b < 8; b++) {
                    const uint8_t* q = rows + r * rb + (s * 8 + b) * each; const size_t at = (s * 8 + b) * kRows + r;
                    if (mx) dst[L.scales + at] = uint8_t(q[0] ? q[0] - 1 : 0); else std::memcpy(dst + L.scales + at * 2, q, 2);  // M4: the exponent as a float has it, of the table's unit, which is a half
                    for (int i = 0; i < 32; i += 8) { const uint64_t v = rd64(q + each - 16 + i % 16); nibs(r, c0 + b * 32 + i, (i < 16 ? v : v >> 4) & kNib); }
                }
                continue;
            }
            if (ch.fmt == Fmt::B8) {
                for (int b = 0; b < 8; b++) {
                    const uint8_t* q = rows + r * rb + (s * 8 + b) * gtype_info(gt).bytes; const uint32_t hi = rd32(q + 2); int8_t v[32];
                    std::memcpy(dst + L.scales + ((s * 8 + b) * kRows + r) * 2, q, 2);
                    if (gt == G_Q8_0) std::memcpy(v, q + 2, 32);
                    else for (int i = 0; i < 32; i++) {
                        const int sh = i / 16 * 4, four = (q[2 + (i & 15)] >> sh) & 15;
                        v[i] = int8_t(gt == G_IQ4_NL ? kLut[LUT_IQ4][four] : int(((q[6 + (i & 15)] >> sh) & 15) | ((hi >> i) & 1) << 4) - 16);
                    }
                    for (int k = 0; k < 8; k++) std::memcpy(dst + L.codes + size_t((c0 + b * 32) / 4 + k) * 64 + r * 4, v + k * 4, 4);
                }
                continue;
            }
            const uint8_t* q = rows + r * rb + size_t(s) * gtype_info(gt).bytes;
            auto small_scale = [&](int b, int v) { dst[L.scales + (s * 4 + b / 2) * kRows + r] |= uint8_t(v << (b & 1 ? 4 : 0)); };  // D3 and Y3: 2 v + 1
            auto scale = [&](int b) -> uint8_t& { return dst[L.scales + (s * 8 + b) * kRows + r]; };
            switch (gt) {
            case G_IQ2_XS:  // two 4-bit scales to a byte
                put_d(L.d, rd16(q));
                for (int w = 0; w < 32; w++) x2_put(dst + L.codes + size_t(c0 / 32 + w / 4) * 128, r, w & 3, rd16(q + 2 + 2 * w));
                for (int b = 0; b < 8; b++) scale(b) = q[66 + b];
                break;
            case G_IQ2_XXS:
                put_d(L.d, rd16(q));
                for (int b = 0; b < 8; b++) {
                    const uint32_t u = rd32(q + 6 + 8 * b), n = u >> 28; uint8_t* g = dst + L.codes + size_t(c0 / 32 + b) * 128;
                    for (int w = 0; w < 4; w++) x2_put(g, r, w, q[2 + 8 * b + w] | int(u >> (7 * w) & 127) << 9);
                    or32(g + 64 + r * 4, (n & 1) << 11 | (n & 2) << 14 | (n & 4) << 25 | (n & 8) << 28);
                }
                break;
            case G_IQ2_S: if (ch.fmt == Fmt::Y2) {
                put_d(L.d, rd16(q));
                for (int w = 0; w < 32; w++) {
                    uint8_t* g = dst + L.codes + size_t(c0 / 32 + w / 4) * 128; const int up = w & 2 ? 4 : 0, s = q[34 + w]; g[x2_at(r, w & 3)] = q[2 + w];
                    uint8_t* h = g + 64 + r * 4 + (w & 1) * 2; h[0] |= uint8_t((s & 15) << up); h[1] |= uint8_t((s >> 4) << up);
                }
                for (int b = 0; b < 8; b++) { dst[L.extra + size_t(c0 / 32 + b) * 16 + r] = q[66 + b]; scale(b) = q[74 + b]; }
                break;
            } else {
                int code[256], sc[16]; iq2_codes(gt, q, code, sc); put_d(L.d, rd16(q));
                for (int i = 0; i < 256; i += 8) { uint64_t v = 0; for (int k = 0; k < 8; k++) v |= uint64_t(code[i + k] ^ (code[i + k] & 4 ? 4 : 8)) << (8 * k); nibs(r, c0 + i, v); }
                for (int b = 0; b < 16; b++) dst[L.scales + (s * 16 + b) * kRows + r] = uint8_t(sc[b]);
                break; }
            case G_Q2_K:
                put_d(L.d, rd16(q + 80)); put_d(L.dmin, rd16(q + 82));
                for (int i = 0; i < 256; i += 4) pairs(L.codes, r, c0 + i, (rd32(q + 16 + i / 128 * 32 + i % 32) >> (i % 128 / 32 * 2)) & kPair);
                for (int b = 0; b < 16; b++) dst[L.scales + (s * 16 + b) * kRows + r] = q[b];
                break;
            case G_IQ3_XXS:
                put_d(L.d, rd16(q));
                for (int b = 0; b < 8; b++) {
                    const uint32_t u = rd32(q + 66 + 4 * b);
                    if (dense) small_scale(b, u >> 28); else scale(b) = uint8_t(2 * (u >> 28) + 1);  // value = d * 0.25 * scale
                    for (int g = 0; g < 8; g += 4) std::memcpy(dst + L.codes + size_t((c0 + b * 32) / 16 + g / 4) * 64 + r * 4, q + 2 + b * 8 + g, 4);
                    for (int g = 0; g < 4; g++) {
                        uint32_t sg = (u >> (7 * g)) & 127, par = sg; par ^= par >> 4; par ^= par >> 2; par ^= par >> 1; sg |= (par & 1) << 7;
                        const int c = c0 + b * 32 + g * 8, half = g >> 1; uint8_t* p = dst + L.extra + size_t(c / 32) * (dense ? 56 : 64);
                        if (!dense) { signs(p + half * 32, 4, r, c, sg); continue; }
                        signs(p + half * 24, 3, r, c, sg); p[48 + r / 2] |= uint8_t((sg >> 3 & 1) << ((r & 1) * 4 + (c >> 2 & 2) + half));
                    }
                }
                break;
            case G_IQ3_S: {
                const uint8_t *ql = q + 2, *qh = q + 66, *sg = q + 74, *sc = q + 106;
                put_d(L.d, rd16(q));
                for (int b = 0; b < 8; b++) {
                    const int v = (sc[b / 2] >> (4 * (b & 1))) & 15; if (dense) small_scale(b, v); else scale(b) = uint8_t(1 + 2 * v);
                    for (int g = 0; g < 4; g++) {  // eight inputs: two entries
                        const int c = c0 + b * 32 + g * 8, half = g >> 1, at = b * 8 + g * 2, nine = (qh[b] >> (2 * g)) & 3; const uint32_t neg = sg[b * 4 + g];
                        if (!dense) { uint64_t m = 0; for (int k = 0; k < 8; k++) m |= uint64_t(((kGridIQ3S[ql[at + k / 4] | ((nine >> (k / 4)) & 1) << 8] >> (3 * (k & 3))) & 7) | (neg >> k & 1 ? 0 : 8)) << (8 * k); nibs(r, c, m); continue; }
                        uint8_t* p = dst + L.extra + size_t(c / 32) * 80; signs(p + half * 32, 4, r, c, neg);
                        std::memcpy(dst + L.codes + size_t(c / 16) * 64 + r * 4 + (g & 1) * 2, ql + at, 2); p[64 + half * 8 + r / 2] |= uint8_t(nine << ((r & 1) * 4 + (g & 1) * 2));
                    }
                }
                break; }
            case G_IQ4_XS: {
                int sh = rd16(q + 2); put_d(L.d, rd16(q));
                for (int b = 0; b < 8; b++) {
                    scale(b) = uint8_t(int8_t((((q[4 + b / 2] >> (4 * (b & 1))) & 15) | (((sh >> (2 * b)) & 3) << 4)) - 32));
                    for (int i = 0; i < 32; i += 8) nibs(r, c0 + b * 32 + i, (rd64(q + 8 + b * 16 + (i & 15)) >> (i / 16 * 4)) & kNib);
                }
                break; }
            case G_Q4_K: case G_Q5_K: {  // same structure but for the high bits
                const bool five = gt == G_Q5_K; const uint8_t *k = q + 4, *ql = q + (five ? 48 : 16);
                put_d(L.d, rd16(q)); put_d(L.dmin, rd16(q + 2));
                for (int b = 0; b < 8; b++) {
                    scale(b) = uint8_t(b < 4 ? k[b] & 63 : (k[b + 4] & 15) | ((k[b - 4] >> 6) << 4));
                    dst[L.mins + (s * 8 + b) * kRows + r] = uint8_t(b < 4 ? k[b + 4] & 63 : (k[b + 4] >> 4) | ((k[b] >> 6) << 4));
                    for (int i = 0; i < 32; i += 8) nibs(r, c0 + b * 32 + i, (rd64(ql + (b / 2) * 32 + i) >> (4 * (b & 1))) & kNib);
                    // High bits: one 64-byte vector per 32 inputs; bit (input/4) of byte (row*4 + input mod 4).
                    if (five) { uint32_t v = 0; for (int i = 0; i < 8; i++) v |= ((rd32(q + 16 + i * 4) >> b) & 0x01010101u) << i; std::memcpy(dst + L.extra + size_t((c0 + b * 32) / 32) * 64 + r * 4, &v, 4); }
                }
                break; }
            case G_Q3_K:
                put_d(L.d, rd16(q + 108));
                for (int b = 0; b < 16; b++) dst[L.scales + (s * 16 + b) * kRows + r] = uint8_t(int8_t(q3k_scale(q, b)));
                if (ch.fmt == Fmt::K3) for (int i = 0; i < 256; i += 4) {  // code + 4
                    const int h = i / 128, k = i % 128 / 32, l = i & 31; pairs(L.codes, r, c0 + i, (rd32(q + 32 + h * 32 + l) >> (2 * k)) & kPair);
                    or32(dst + L.extra + size_t((c0 + i) / 32) * 64 + r * 4, ((rd32(q + l) >> (4 * h + k)) & 0x01010101u) << (l >> 2));
                }
                else for (int i = 0; i < 256; i += 8) {  // code + 32 = 28 + three bits, the third of which says that the code is not negative
                    const int h = i / 128, k = i % 128 / 32, l = i & 31; const uint64_t v = 0x1C1C1C1C1C1C1C1Cu + (((rd64(q + 32 + h * 32 + l) >> (2 * k)) & 0x0303030303030303u) | ((rd64(q + l) >> (4 * h + k)) & 0x0101010101010101u) << 2);
                    nibs(r, c0 + i, v & kNib); pairs(L.extra, r, c0 + i, uint32_t(v >> 4) & kPair); pairs(L.extra, r, c0 + i + 4, uint32_t(v >> 36) & kPair);
                }
                break;
            case G_Q6_K: {
                put_d(L.d, rd16(q + 208));
                for (int i = 0; i < 256; i += 8) {
                    const int h = i / 128, j = i % 128; const uint64_t hi = (rd64(q + 128 + h * 32 + j % 32) >> (j / 32 * 2)) & 0x0303030303030303u;
                    nibs(r, c0 + i, (rd64(q + h * 64 + j % 64) >> (j / 64 * 4)) & kNib); pairs(L.extra, r, c0 + i, uint32_t(hi)); pairs(L.extra, r, c0 + i + 4, uint32_t(hi >> 32));
                }
                for (int b = 0; b < 16; b++) dst[L.scales + (s * 16 + b) * kRows + r] = q[192 + b];
                break; }
            }
        }
    }
}

int book3_code(Fmt f, const uint8_t* g, const GroupLayout& L, int r, int c) {
    const int bit = r * 4 + ((c >> 2) & 3), low = g[L.codes + size_t(c / 16) * 64 + bit]; uint64_t neg[4]; signs3(f, g, L, c / 16, neg);
    const int entry = f == Fmt::Y3 ? kGridIQ3S[low | ((ninth3(g, L, c / 16) >> bit) & 1) << 8] : kGridIQ3XXS[low];
    return ((entry >> (3 * (c & 3))) & 7) | ((neg[c & 3] >> bit) & 1 ? 0 : 8);
}
int book3_scale(Fmt f, const uint8_t* g, const GroupLayout& L, int r, int b) { return f == Fmt::X3 ? g[L.scales + size_t(b) * kRows + r] : 2 * ((g[L.scales + size_t(b / 2) * kRows + r] >> (b & 1 ? 4 : 0)) & 15) + 1; }

static void expand_x2_group(Fmt f, const uint8_t* x2, int nc, uint8_t* s4) {  // to S4 or N4, whose codes lie alike
    const auto A = group_layout(f, nc), B = group_layout(expanded(f), nc); const int each = f == Fmt::X2 ? 16 : 32;
    // Eight 4-bit codes per 32 bits: the first four in the low halves of four bytes, the others in the high halves.
    static const auto mags = [] { std::vector<uint32_t> t(768); for (int e = 0; e < 768; e++) for (int i = 0; i < 8; i++) t[e] |= uint32_t(((e < 512 ? kGridIQ2XS[e] : kGridIQ2XXS[e - 512]) >> (2 * i)) & 3) << (8 * (i & 3) + (i & 4)); return t; }();
    static const auto signs = [] { std::vector<uint32_t> t(16); for (int n = 0; n < 16; n++) for (int k = 0; k < 4; k++) t[n] |= uint32_t(!(k < 3 ? (n >> k) & 1 : parity4(n))) << (8 * k + 3); return t; }();
    for (int c = 0; c < nc / 32; c++) {
        const uint8_t *g = x2 + A.codes + size_t(c) * 128, *h = g + 64;
        for (int r = 0; r < kRows; r++) for (int w = 0; w < 4; w++) {
            const int at = x2_at(r, w), nine = x2_ninth(at), up = w & 2 ? 4 : 0, a = h[r * 4 + (w & 1) * 2] >> up, b = h[r * 4 + (w & 1) * 2 + 1] >> up;
            const uint32_t v = mags[g[at] | (f == Fmt::X1 ? 512 : ((h[nine / 8] >> (nine & 7)) & 1) << 8)] | signs[a & 15] | signs[(b & 7) | (a & 8)] << 4;
            std::memcpy(s4 + B.codes + size_t(c * 4 + w) * 64 + r * 4, &v, 4);
        }
    }
    for (int c = 0; c < nc; c += each) for (int r = 0; r < kRows; r++) s4[B.scales + size_t(c / each) * kRows + r] = uint8_t(x2_scale(f, x2, A, r, c));
    std::memcpy(s4 + B.d, x2 + A.d, nc / kSuper * 32);
}

static void expand_book3(Fmt f, const uint8_t* x3, int nc, uint8_t* n4) {
    auto A = group_layout(f, nc), B = group_layout(Fmt::N4, nc);
    // Four 4-bit codes per codebook entry, spread over four bytes.
    static const auto table = [] {
        std::vector<uint32_t> t(768);  // first the small codebook, then the large one
        for (int i = 0; i < 768; i++) for (int k = 0; k < 4; k++) t[i] |= uint32_t(((i < 256 ? kGridIQ3XXS[i] : kGridIQ3S[i - 256]) >> (3 * k)) & 7) << (8 * k);
        return t;
    }();
    for (int c = 0; c < nc / 16; c++) {
        const uint8_t* idx = x3 + A.codes + size_t(c) * 64;
        uint64_t neg[4]; signs3(f, x3, A, c, neg); const uint64_t nine = f == Fmt::Y3 ? ninth3(x3, A, c) : 0; const uint32_t* from = table.data() + (f == Fmt::Y3 ? 256 : 0);
        for (int r = 0; r < kRows; r++) {
            uint32_t w[4];
            for (int g = 0; g < 4; g++) {
                int bit = r * 4 + g;
                uint32_t pos = 0;
                for (int k = 0; k < 4; k++) pos |= uint32_t(((neg[k] >> bit) & 1) ^ 1) << (8 * k + 3);
                w[g] = from[idx[bit] | ((nine >> bit) & 1) << 8] | pos;
            }
            uint32_t a = w[0] | w[1] << 4, b = w[2] | w[3] << 4;
            std::memcpy(n4 + B.codes + size_t(c) * 128 + r * 4, &a, 4);
            std::memcpy(n4 + B.codes + size_t(c) * 128 + 64 + r * 4, &b, 4);
        }
    }
    for (int b = 0; b < nc / 32; b++) for (int r = 0; r < kRows; r++) n4[B.scales + size_t(b) * kRows + r] = uint8_t(book3_scale(f, x3, A, r, b));
    std::memcpy(n4 + B.d, x3 + A.d, nc / kSuper * 32);
}

void expand_group(Fmt f, const uint8_t* src, int nc, uint8_t* dst) { if (small_book(f)) expand_x2_group(f, src, nc, dst); else expand_book3(f, src, nc, dst); }

void split_group(uint8_t* g, int nc) {
    const size_t half = size_t(nc) * 8; std::vector<uint8_t> up(half); uint8_t* h = up.data();
    for (size_t c = 0; c < half; c += 64) for (int i = 0; i < 64; i++) { const uint8_t a = g[2 * c + i], b = g[2 * c + 64 + i]; h[c + i] = uint8_t((a >> 4 | (b & 0xF0)) ^ 0x88); g[c + i] = uint8_t((a & 15) | b << 4); }
    std::memcpy(g + half, h, half);
}

int ring_window(Fmt f, const uint8_t* g, int row, int input) {
    const int p = ring_planes(f), at = 2 * ring_place(input); g += size_t(input / 32) * (128 + 64 * p);
    uint64_t u; std::memcpy(&u, g + (row >> 1 & 1) * 64 + ring_word(row) * 8, 8); int v = int((at ? u >> at | u << (64 - at) : u) & (63 >> p));
    if (p) { const RingBits b = ring_bits(f, row, input >> 3 & 3, input & 7); v |= (g[b.byte] >> b.shift & ((1 << p) - 1)) << (6 - p); }
    return v;
}
void put_ring(Fmt f, uint8_t* g, int row, int ring, const uint8_t* bits) {
    const int p = ring_planes(f); g += size_t(ring) * (128 + 64 * p); uint64_t u = 0;
    for (int at = 0; at < 32; at++) { u |= uint64_t(bits[at] & 3) << (2 * at); if (p) { const RingBits b = ring_bits(f, row, at & 3, at >> 2); g[b.byte] |= uint8_t(bits[at] >> 2 << b.shift); } }
    std::memcpy(g + (row >> 1 & 1) * 64 + ring_word(row) * 8, &u, 8);
}

int k3_code(const uint8_t* g, const GroupLayout& L, int r, int c) {
    const int at = r * 4 + (c & 3); return ((g[L.codes + size_t(c / 16) * 64 + at] >> (2 * ((c >> 2) & 3))) & 3) | ((g[L.extra + size_t(c / 32) * 64 + at] >> ((c & 31) >> 2)) & 1) << 2;
}

void decode_group(const QMat& m, int gi, float* out) {
    auto L = group_layout(m.fmt, m.nc);
    const uint8_t* g = m.data + L.stride * gi;
    for (int r = 0; r < kRows; r++) for (int c = 0; c < m.nc; c++) {
        float v = 0;
        int s = c / kSuper, b = c / 32;
        auto h16 = [&](size_t base, int i) { return half_to_float(rd16(g + base + i * 2)); };
        auto nib = [&] { return (g[L.codes + size_t(c / 8) * 64 + r * 4 + (c & 3)] >> ((c & 4) ? 4 : 0)) & 15; };
        auto upper = [&] { return (g[L.extra + size_t(c / 8) * 64 + r * 4 + (c & 3)] >> (c & 4)) & 15; };
        switch (m.fmt) {
        case Fmt::X3: case Fmt::D3: case Fmt::Y3: v = h16(L.d, s * kRows + r) * kLutUnit[m.lut] * book3_scale(m.fmt, g, L, r, b) * kLut[m.lut][book3_code(m.fmt, g, L, r, c)]; break;
        case Fmt::N4: v = h16(L.d, s * kRows + r) * kLutUnit[m.lut] * (int8_t)g[L.scales + b * kRows + r] * kLut[m.lut][nib()]; break;
        case Fmt::S4: v = h16(L.d, s * kRows + r) * kLutUnit[m.lut] * (int8_t)g[L.scales + (c / 16) * kRows + r] * kLut[m.lut][nib()]; break;
        case Fmt::X2: case Fmt::X1: v = h16(L.d, s * kRows + r) * kLutUnit[LUT_IQ2] * x2_scale(m.fmt, g, L, r, c) * kLut[LUT_IQ2][x2_code(m.fmt, g + L.codes + size_t(c / 32) * 128, r, c & 31)]; break;
        case Fmt::K2: { const int sc = g[L.scales + (c / 16) * kRows + r]; v = h16(L.d, s * kRows + r) * (sc & 15) * ((g[L.codes + size_t(c / 16) * 64 + r * 4 + (c & 3)] >> (2 * ((c >> 2) & 3))) & 3) - h16(L.dmin, s * kRows + r) * (sc >> 4); break; }
        case Fmt::Y2: v = h16(L.d, s * kRows + r) * kLutUnit[LUT_IQ2] * x2_scale(m.fmt, g, L, r, c) * kLut[LUT_IQ2][y2_code(g, L, r, c)]; break;
        case Fmt::K3: v = h16(L.d, s * kRows + r) * (int8_t)g[L.scales + (c / 16) * kRows + r] * (k3_code(g, L, r, c) - 4); break;
        case Fmt::K4: v = h16(L.d, s * kRows + r) * g[L.scales + b * kRows + r] * nib() - h16(L.dmin, s * kRows + r) * g[L.mins + b * kRows + r]; break;
        case Fmt::K5: {
            int q = nib() | ((g[L.extra + size_t(b) * 64 + r * 4 + (c & 3)] >> ((c & 31) >> 2)) & 1) << 4;
            v = h16(L.d, s * kRows + r) * g[L.scales + b * kRows + r] * q - h16(L.dmin, s * kRows + r) * g[L.mins + b * kRows + r]; break; }
        case Fmt::K6: {
            int q = nib() | ((g[L.extra + size_t(c / 16) * 64 + r * 4 + (c & 3)] >> (2 * ((c >> 2) & 3))) & 3) << 4;
            v = h16(L.d, s * kRows + r) * (int8_t)g[L.scales + (c / 16) * kRows + r] * (q - 32); break; }
        case Fmt::B8: v = h16(L.scales, b * kRows + r) * (int8_t)g[L.codes + size_t(c / 4) * 64 + r * 4 + (c & 3)]; break;
        case Fmt::Q4: v = h16(L.scales, b * kRows + r) * (nib() - 8); break;
        case Fmt::P8: v = h16(L.scales, b * kRows + r) * (upper() * 16 + nib() - 128); break;
        case Fmt::H8: v = h16(L.scales, b * kRows + r) * (upper() * 16 - 120.5f); break;
        case Fmt::M4: v = power_of_two(g[L.scales + b * kRows + r]) * kLut[LUT_MX][nib()]; break;
        case Fmt::T6: v = h16(L.d, s * kRows + r) * (int8_t)g[L.scales + (c / 16) * kRows + r] * (((g[L.extra + size_t(c / 16) * 64 + r * 4 + (c & 3)] >> (2 * ((c >> 2) & 3))) & 3) * 16 - 24.5f); break;
        case Fmt::R2: case Fmt::R3: case Fmt::R4: { const uint32_t u = uint32_t(rd16(g + L.d + r * 2)) << 16; std::memcpy(&v, &u, 4); v *= m.ring->step[ring_scale(g, L, r, c)] * ring_value(*m.ring, ring_window(m.fmt, g, r, c)); break; }
        case Fmt::BF: { uint32_t u = uint32_t(rd16(g + (size_t(c) * kRows + r) * 2)) << 16; std::memcpy(&v, &u, 4); break; }
        case Fmt::FF: std::memcpy(&v, g + (size_t(c) * kRows + r) * 4, 4); break;
        }
        out[size_t(r) * m.nc + c] = v;
    }
}

}  // namespace mk
