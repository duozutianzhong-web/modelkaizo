// The engine's own weight layouts. Sixteen output rows are interleaved into one "group", so a matrix-vector product
// reads each group front to back and never needs a horizontal sum. Conversion from GGUF is lossless.
#pragma once
#include <cstdint>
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
};

// Value tables for N4. Codes 8..15 are the positive half, so bit 3 doubles as the sign.
enum : uint32_t { LUT_IQ3XXS = 0, LUT_IQ3S = 1, LUT_IQ4 = 2 };
extern const int8_t kLut[3][16];

struct QMat {
    Fmt fmt = Fmt::BF;
    uint32_t lut = 0;
    int nr = 0;  // rows including zero padding up to a multiple of 16
    int nc = 0;  // inputs, for quantised layouts including zero padding up to a multiple of 256
    int pad = 0;  // how many of them are padding
    const uint8_t* data = nullptr;
    int groups() const { return nr / kRows; }
};

// Byte offsets inside one group.
struct GroupLayout { size_t codes, extra, scales, mins, d, dmin, stride; };
GroupLayout group_layout(Fmt f, int nc);
inline size_t qmat_bytes(Fmt f, int nr, int nc) { return group_layout(f, nc).stride * ((nr + kRows - 1) / kRows); }

struct FmtChoice { Fmt fmt; uint32_t lut; };
FmtChoice choose_format(uint32_t gtype);

// Interleaves up to 16 GGUF rows (raw bytes, `have` of them) into one group.
void pack_group(uint32_t gtype, const uint8_t* rows, size_t row_bytes, int have, int nc, uint8_t* dst);
// Expands an X3 group to N4 for CPUs without a fast codebook lookup.
void expand_x3_group(const uint8_t* x3, int nc, uint8_t* n4);
// Exact values of a group: out[row * nc + col].
void decode_group(const QMat& m, int g, float* out);

// An input vector quantised to 8 bits with one scale per 32 values.
struct QInput {
    const float* x = nullptr;
    const int8_t* q = nullptr;     // natural order
    const int8_t* qp = nullptr;    // each run of 16 transposed as 4x4, the order X3 wants
    const float* scale = nullptr;  // nc / 32
    const int32_t* sum16 = nullptr;  // nc / 16
};
inline size_t qinput_bytes(int nc) { return align_up(nc, 64) * 2 + align_up(nc / 32 * 4, 64) + align_up(nc / 16 * 4, 64); }

}  // namespace mk
