// The decoded instructions, shared by what interprets and what translates them.
#pragma once
#include "float.h"

namespace mk::vm {

#define MK_OPS(X) X(ILLEGAL) X(NOP) X(LI) X(MV) X(AUIPC) X(ADDI) X(SLTI) X(SLTIU) X(XORI) X(ORI) X(ANDI) X(SLLI) X(SRLI) X(SRAI) X(ADD) X(SUB) X(SLL) X(SLT) X(SLTU) X(XOR) X(SRL) X(SRA) X(OR) X(AND) \
    X(ADDIW) X(SLLIW) X(SRLIW) X(SRAIW) X(ADDW) X(SUBW) X(SLLW) X(SRLW) X(SRAW) X(MUL) X(MULH) X(MULHSU) X(MULHU) X(DIV) X(DIVU) X(REM) X(REMU) X(MULW) X(DIVW) X(DIVUW) X(REMW) X(REMUW) \
    X(LB) X(LH) X(LW) X(LD) X(LBU) X(LHU) X(LWU) X(SB) X(SH) X(SW) X(SD) X(FLW) X(FLD) X(FSW) X(FSD) X(BEQ) X(BNE) X(BLT) X(BGE) X(BLTU) X(BGEU) X(JAL) X(J) X(JALR) X(ATOMIC) X(FLOAT) \
    X(FADDD) X(FSUBD) X(FMULD) X(FADDS) X(FSUBS) X(FMULS) X(CSR) X(ECALL) X(EBREAK) X(SRET) X(MRET) X(WFI) X(SFENCE) X(FENCEI) X(NEXT) X(FAULT)
enum Code : uint16_t {
#define X(n) n,
    MK_OPS(X)
#undef X
};
constexpr uint64_t kFS = 3 << 13;  // of mstatus: floats are on and changed
inline uint64_t high(uint64_t a, uint64_t b) {
#ifdef _MSC_VER
    return __umulh(a, b);
#else
    return uint64_t((unsigned __int128)a * b >> 64);
#endif
}
inline uint64_t boxed(uint32_t v) { return 0xffffffff00000000ull | v; }
inline uint32_t single(uint64_t v) { return v >> 32 == 0xffffffff ? uint32_t(v) : Shape<float>::nan; }
// Division as the guest knows it: by zero and past the end nothing traps.
inline uint64_t divided(int code, uint64_t a, uint64_t b) {
    const auto w = [](uint32_t v) { return uint64_t(int64_t(int32_t(v))); }; const uint32_t c = uint32_t(a), d = uint32_t(b);
    switch (code) {
        case DIV: return !b ? ~0ull : b == ~0ull ? 0 - a : uint64_t(int64_t(a) / int64_t(b));
        case DIVU: return b ? a / b : ~0ull;
        case REM: return !b ? a : b == ~0ull ? 0 : uint64_t(int64_t(a) % int64_t(b));
        case REMU: return b ? a % b : a;
        case DIVW: return !d ? ~0ull : d == ~0u ? w(0 - c) : w(uint32_t(int32_t(c) / int32_t(d)));
        case DIVUW: return d ? w(c / d) : ~0ull;
        case REMW: return !d ? w(c) : d == ~0u ? 0 : w(uint32_t(int32_t(c) % int32_t(d)));
        default: return d ? w(c % d) : w(c);
    }
}

}  // namespace mk::vm
