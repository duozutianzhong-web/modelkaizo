// The engine's own weight layouts. Sixteen output rows are interleaved into one "group", so a matrix-vector product
// reads each group front to back and never needs a horizontal sum. Conversion from GGUF is lossless.
#pragma once
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

#include "gguf.h"

namespace mk {

constexpr int kRows = 16;    // rows per group
constexpr int kSuper = 256;  // inputs per superblock

enum class Fmt : uint32_t {
    X3 = 0,  // 256-entry codebook of four 3-bit magnitudes + sign bits, 3.31 bits per weight
    N4 = 1,  // 4-bit code into a 16-entry table, 4.31 bits
    K5 = 2,  // 5-bit unsigned with per-32 scale and minimum, 5.63 bits
    K6 = 3,  // 6-bit signed with per-16 scale, 6.56 bits
    B8 = 4,  // 8-bit signed with per-32 half-float scale, 8.5 bits
    BF = 5,  // bfloat16
    FF = 6,  // float32
    T6 = 7,  // reads a K6 matrix but only the top 2 of its 6 bits: a cheap estimate, for guesses that get checked
    X2 = 8,  // 512-entry codebook of eight 2-bit magnitudes + 7 sign bits (the eighth follows from them), 2.31 bits
    S4 = 9,  // N4 with a scale per 16 inputs, 4.56 bits
    K2 = 10,  // 2-bit unsigned with per-16 scale and minimum, 2.63 bits
    D3 = 11,  // X3 as small as its source: seven signs of eight and 4-bit scales, 3.06 bits. For experts, which wait for the SSD
    Y3 = 12,  // the same with a 512-entry codebook and all signs, 3.44 bits
    R2 = 13, R3 = 14, R4 = 15,  // our own: entries of a table of 64, each chosen by a window of 6 bits of which 2, 3 or 4 are new; 2.08, 3.08 and 4.08 bits. See below
    Q4 = 16,  // 4-bit signed with per-32 half-float scale, 4.5 bits: what B8 would hold, for the same results
    K4 = 17,  // K5 of weights that need no fifth bit, 4.63 bits, for the same results
    M4 = 18,  // 4-bit code into a 16-entry table with a power of two per 32, 4.25 bits: MXFP4 as it is
    X1 = 19,  // X2 with a 256-entry codebook and a scale per 32 inputs, 2.06 bits: IQ2_XXS, no larger than its file
    K3 = 20,  // 3-bit signed with per-16 scale, 3.56 bits: what K6 would hold of Q3_K, for the same results
    Y2 = 21,  // 2-bit magnitudes from a 1024-entry codebook, explicit signs, a scale per 16, 2.56 bits: IQ2_S, no larger than its file
    P8 = 22,  // B8 with the lower and the upper four bits of its weights apart, for the same results. Only in RAM, see split_group
    H8 = 23,  // reads a P8 matrix but only the upper four bits, as T6 does with K6
};
constexpr int kFmts = int(Fmt::H8) + 1;  // behind the last

// Value tables for N4, whose codes 8..15 are the positive half, so bit 3 doubles as the sign, and for M4, where they are the negative one.
enum : uint32_t { LUT_IQ3XXS = 0, LUT_IQ3S = 1, LUT_IQ4 = 2, LUT_IQ2 = 3, LUT_MX = 4, LUTS = 5 };
extern const int8_t kLut[LUTS][16];
extern const float kLutUnit[LUTS];  // what a table's values are multiplied by

// What R2, R3 and R4 need besides their bits; a model file holds one or more of these and every matrix names its own in `lut`.
struct RingTable {
    int8_t value[32];  // odd numbers. Window 63 - w means the opposite of window w, so half of the 64 are enough
    float step[16];    // the sizes that a scale can have
};

struct QMat {
    Fmt fmt = Fmt::BF;
    uint32_t lut = 0;
    int nr = 0;  // rows including zero padding up to a multiple of 16
    int nc = 0;  // inputs, for quantised layouts including zero padding up to a multiple of 256
    int pad = 0;  // how many of them are padding
    const uint8_t* data = nullptr;
    const RingTable* ring = nullptr;  // of R2, R3 and R4
    int card = -1;  // its number on the graphics card (see gpu.h), which has its weights then, and not `data`; -1: it does not
    int groups() const { return nr / kRows; }
};

// Byte offsets inside one group.
struct GroupLayout { size_t codes, extra, scales, mins, d, dmin, stride; };
GroupLayout group_layout(Fmt f, int nc);
inline float power_of_two(uint8_t e) { const uint32_t u = uint32_t(e) << 23; float f; std::memcpy(&f, &u, 4); return f; }  // the scale in M4
inline size_t qmat_bytes(Fmt f, int nr, int nc) { return group_layout(f, nc).stride * ((nr + kRows - 1) / kRows); }

struct FmtChoice { Fmt fmt; uint32_t lut; };
enum class Dense { NO, EXPERT, ALL };  // EXPERT: D3 and Y3 instead of what is faster. ALL: K3 and Y2, too, in a model whose size is what matters
FmtChoice choose_format(uint32_t gtype, Dense dense = Dense::NO);
struct Unreadable : std::runtime_error { std::string type; explicit Unreadable(const std::string& t) : std::runtime_error("no matrix layout for " + t), type(t) {} };
std::string unreadable_in(const std::string& name);  // the type of weights in the name of a file that choose_format does not know; empty if there is none

// Interleaves up to 16 GGUF rows (raw bytes, `have` of them) into one group.
void pack_group(uint32_t gtype, const uint8_t* rows, size_t row_bytes, int have, int nc, uint8_t* dst, Dense dense = Dense::NO);
// The codebook layouts, X3, X2 and those like them, are expanded for CPUs without a fast lookup into large tables. The others stay as they are.
inline bool small_book(Fmt f) { return f == Fmt::X2 || f == Fmt::X1; }
inline bool two_bit_book(Fmt f) { return small_book(f) || f == Fmt::Y2; }
inline Fmt expanded(Fmt f) { return f == Fmt::X3 || f == Fmt::D3 || f == Fmt::Y3 || f == Fmt::X1 ? Fmt::N4 : f == Fmt::X2 ? Fmt::S4 : f; }
void expand_group(Fmt f, const uint8_t* src, int nc, uint8_t* dst);
inline Fmt rough(Fmt f) { return f == Fmt::K6 ? Fmt::T6 : f == Fmt::P8 ? Fmt::H8 : f; }  // the same matrix by the highest bits alone, where they lie together
inline bool only_read(Fmt f) { return f == Fmt::T6 || f == Fmt::P8 || f == Fmt::H8; }  // in no file
void split_group(uint8_t* g, int nc);  // from B8 to P8, where it lies
int x2_code(Fmt f, const uint8_t* block, int row, int input);  // the code in kLut[LUT_IQ2] of one of the 32 inputs that a block of X2 or X1 covers
int y2_code(const uint8_t* g, const GroupLayout& L, int row, int input);
int x2_scale(Fmt f, const uint8_t* g, const GroupLayout& L, int row, int input);
int k3_code(const uint8_t* g, const GroupLayout& L, int row, int input);  // the weight of K3 + 4
int book3_code(Fmt f, const uint8_t* g, const GroupLayout& L, int row, int input);  // the code in kLut[LUT_IQ3XXS or LUT_IQ3S] of a weight in X3, D3 or Y3
int book3_scale(Fmt f, const uint8_t* g, const GroupLayout& L, int row, int block);
// Signs of the inputs 16c..16c+15 in these layouts: bit row * 4 + k of neg[p] is about input 4k + p. In D3 the eighth sign of a run
// of eight inputs is the parity of the others, so the last plane keeps only its even bits; those of two c share a word.
static inline void signs3(Fmt f, const uint8_t* g, const GroupLayout& L, size_t c, uint64_t* neg) {
    if (f != Fmt::D3) { std::memcpy(neg, g + L.extra + (f == Fmt::X3 ? c * 32 : (c >> 1) * 80 + (c & 1) * 32), 32); return; }
    const uint8_t* p = g + L.extra + (c >> 1) * 56; uint64_t w; std::memcpy(neg, p + (c & 1) * 24, 24); std::memcpy(&w, p + 48, 8);
    w = (w >> (c & 1)) & 0x5555555555555555u; const uint64_t x = neg[0] ^ neg[1] ^ neg[2] ^ w; neg[3] = w | ((x ^ (x << 1)) & 0xAAAAAAAAAAAAAAAAu);
}
static inline uint64_t ninth3(const uint8_t* g, const GroupLayout& L, size_t c) { uint64_t v; std::memcpy(&v, g + L.extra + (c >> 1) * 80 + 64 + (c & 1) * 8, 8); return v; }  // Y3: the ninth bits of the entries

// R2, R3, R4. The 32 inputs that start at input 32b are the 32 places of a ring, in a row for itself: input 8j + k stands at place 4k + j.
// Every place has 2 bits of a 64-bit word that is read as a circle, and 0, 1 or 2 bits in planes. The window of a place is its own 2 bits
// and the ones after them (6, 5 or 4 in all, from place 31 on to place 0), lowest first, with the plane bits above. So 4, 3 or 2 bits are shared with
// the next places, and whoever makes the weights looks for the best way round the ring (16, 8 or 4 states).
//   weight = value(window) * step[scale of the row for 64 inputs, 4 bits] * size of the row, a bfloat16
//   product of a row: acc = fma(float(sum of value * q over 32 inputs), input scale * step, acc) over the rings in order from 0, then acc * size
// Bytes of a group: per ring 64 for the rows with r & 2 = 0 (half 0) and 64 for the others, eight words each, then 64 for each plane.
// R3: byte word * 8 + k, bit half * 4 + j. R4: byte half * 64 + word * 8 + k, bits 2j and 2j + 1. After all rings the scales, 8 bytes per 64 inputs, even rows in the low halves; then 16 sizes.
inline bool ring_layout(Fmt f) { return f == Fmt::R2 || f == Fmt::R3 || f == Fmt::R4; }
inline int ring_planes(Fmt f) { return int(f) - int(Fmt::R2); }
inline int ring_place(int input) { return 4 * (input & 7) + (input >> 3 & 3); }
inline int ring_word(int row) { return (row & 1) | (row >> 2) << 1; }  // with half = row >> 1 & 1
struct RingBits { size_t byte; int shift; };  // where the plane bits of input 8j + k of a ring are, from the ring's first byte on
inline RingBits ring_bits(Fmt f, int row, int j, int k) { const int half = row >> 1 & 1; return {size_t(128 + (f == Fmt::R4 ? half * 64 : 0) + ring_word(row) * 8 + k), f == Fmt::R4 ? 2 * j : half * 4 + j}; }
int ring_window(Fmt f, const uint8_t* g, int row, int input);
inline int ring_value(const RingTable& t, int window) { return window < 32 ? t.value[window] : -t.value[63 - window]; }
inline int ring_scale(const uint8_t* g, const GroupLayout& L, int row, int input) { return g[L.scales + size_t(input / 64) * 8 + row / 2] >> (4 * (row & 1)) & 15; }
void put_ring(Fmt f, uint8_t* g, int row, int ring, const uint8_t* bits);  // the 32 places' own bits: 2 of the word, planes above. g must be zero there
// Exact values of a group: out[row * nc + col].
void decode_group(const QMat& m, int g, float* out);

// An input vector quantised to 8 bits with one scale per 32 values.
struct QInput {
    const float* x = nullptr;
    const int8_t* q = nullptr;     // natural order
    const int8_t* qp = nullptr;    // each run of 16 transposed as 4x4, the order the codebook layouts want
    const float* scale = nullptr;  // nc / 32
    const int32_t* sum16 = nullptr;  // nc / 16
};
inline size_t qinput_bytes(int nc) { return align_up(nc, 64) * 2 + align_up(nc / 32 * 4, 64) + align_up(nc / 16 * 4, 64); }

}  // namespace mk
