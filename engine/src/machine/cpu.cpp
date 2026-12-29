#include "cpu.h"
#include "ops.h"
#include <algorithm>
#include <cstring>

#if defined(__GNUC__) || defined(__clang__)
#define MK_JUMPS 1  // a jump from each instruction straight to the next one
#endif

namespace mk::vm {
namespace {
enum Cause : uint64_t { kFetchAligned = 0, kFetchAccess, kIllegal, kBreak, kLoadAligned, kLoadAccess, kStoreAligned, kStoreAccess, kCallU, kCallS, kCallM = 11, kFetchPage, kLoadPage, kStorePage = 15 };
constexpr uint64_t kSIE = 1 << 1, kMIE = 1 << 3, kSPIE = 1 << 5, kMPIE = 1 << 7, kSPP = 1 << 8, kMPP = 3 << 11, kMPRV = 1 << 17, kSUM = 1 << 18, kMXR = 1 << 19, kTVM = 1 << 20, kTW = 1 << 21, kTSR = 1 << 22, kXL = 10ull << 32, kSD = 1ull << 63;
constexpr uint64_t kSeen = kSIE | kSPIE | kSPP | kFS | kSUM | kMXR | 3ull << 32 | kSD;  // of mstatus in sstatus
constexpr uint64_t kSInterrupts = SSIP | STIP | SEIP;

inline int64_t bits(uint32_t i, int hi, int lo) { return int64_t(i >> lo & ((1u << (hi - lo + 1)) - 1)); }
}  // namespace

Cpu::Cpu(uint8_t* ram, uint64_t bytes, Bus& bus) : ram_(ram), size_(bytes), bus_(bus), pages_(new Page[4 * 3 * kPages]), jumps_(new Jump[3 * kJumps]()), blocks_(kBlocks), made_(bytes >> 12), code_(bytes >> 12) { status_ = kXL; start_translating(); forget(); }

void Cpu::forget() { flush(0, true); std::fill(blocks_.begin(), blocks_.end(), nullptr); std::fill(code_.begin(), code_.end(), 0); shelf_ = used_ = 0; code_at_ = code_begin_; goals_ = code_all_; views(); }
void Cpu::views() {
    const int m = data_mode(); view_ = m == M || !(satp_ >> 60) ? 3 : m == U ? 0 : status_ & kSUM ? 2 : 1;
    r_ = &pages_[view_ * 3 * kPages]; w_ = r_ + kPages; known_ = &jumps_[(mode == M ? 2 : mode) * kJumps];
}
void Cpu::forget_jumps() { if (!++age_) { std::fill_n(jumps_.get(), 3 * kJumps, Jump{}); age_ = 1; } std::memset(ran_, 0, sizeof ran_); }
void Cpu::flush(uint64_t va, bool all) {
    if (all || large_ || int64_t(va) < 0) { forget_jumps(); for (int i = 0; i < 4 * 3 * kPages; i++) pages_[i].tag = kNone; large_ = false; return; }  // one address stands for all of a large page
    if (ran_[va >> 18 & 1023] >> (va >> 12 & 63) & 1) forget_jumps();  // a program that fills its memory flushes page after page: those that were never run cost nothing
    for (int i = 0; i < 4 * 3; i++) pages_[i * kPages + (va >> 12) % kPages].tag = kNone;
}
void* Cpu::room(size_t n) {
    constexpr size_t kShelf = 4 << 20;
    if (used_ + n > kShelf || store_.empty()) { if (!store_.empty()) shelf_++; if (shelf_ == 8) forget(), shelf_ = 0; if (shelf_ >= store_.size()) store_.emplace_back(new uint8_t[kShelf]); used_ = 0; }
    void* p = store_[shelf_].get() + used_; used_ += (n + 15) & ~size_t(15); return p;
}

// ---- addresses

bool Cpu::walk(uint64_t va, int access, int mode, uint64_t& pa) {
    if (mode == M || !(satp_ >> 60)) { pa = va; return true; }
    static const uint64_t kFaults[3] = {kLoadPage, kStorePage, kFetchPage}, kDenied[3] = {kLoadAccess, kStoreAccess, kFetchAccess}; const auto bad = [&] { return fault(kFaults[access], va); };
    if (int64_t(va << 25) >> 25 != int64_t(va)) return bad();
    uint64_t table = (satp_ & ((1ull << 44) - 1)) << 12;
    for (int level = 2; level >= 0; level--) {
        const uint64_t at = table + (va >> (12 + 9 * level) & 511) * 8; if (at < kRam || at - kRam > size_ - 8) return fault(kDenied[access], va);
        uint64_t e; std::memcpy(&e, ram_ + (at - kRam), 8); const bool r = e & 2, w = e & 4, x = e & 8, user = e & 16;
        if (!(e & 1) || (w && !r) || e >> 54) return bad();
        if (!r && !x) { if (e & 0xd0) return bad(); table = (e >> 10 & ((1ull << 44) - 1)) << 12; continue; }
        if (mode == U ? !user : user && (access == 2 || !(status_ & kSUM))) return bad();
        if (access == 0 ? !(r || (x && (status_ & kMXR))) : access == 1 ? !w : !x) return bad();
        const uint64_t page = e >> 10 & ((1ull << 44) - 1), low = (1ull << (9 * level)) - 1; if (page & low) return bad();
        if (!(e & 0x40) || (access == 1 && !(e & 0x80))) return bad();  // the guest notes itself what was used and written
        large_ |= level && int64_t(va) >= 0; pa = (page | (va >> 12 & low)) << 12 | (va & 4095); return true;
    }
    return bad();
}

bool Cpu::slow_load(uint64_t va, int bytes, uint64_t& v) {
    if ((va & 4095) + bytes > 4096) { v = 0; for (int i = 0; i < bytes; i++) { uint64_t b; if (!slow_load(va + i, 1, b)) return false; v |= b << (8 * i); } return true; }
    uint64_t pa; if (!walk(va, 0, data_mode(), pa)) return false;
    if (pa >= kRam && pa - kRam < size_) {
        Page& p = r_[(va >> 12) % kPages]; p.tag = va & ~4095ull; p.add = uint64_t(ram_ + (pa - kRam)) - va; v = 0; std::memcpy(&v, ram_ + (pa - kRam), bytes); return true;
    }
    if (pa & (bytes - 1)) return fault(kLoadAligned, va);
    return bus_.load(pa, bytes, v) || fault(kLoadAccess, va);
}
bool Cpu::slow_store(uint64_t va, int bytes, uint64_t v) {
    uint64_t pa, last; if (!walk(va, 1, data_mode(), pa)) return false;
    if ((va & 4095) + bytes > 4096) { if (!walk(va + bytes - 1, 1, data_mode(), last)) return false; for (int i = 0; i < bytes; i++) if (!slow_store(va + i, 1, v >> (8 * i) & 255)) return false; return true; }
    if (pa >= kRam && pa - kRam < size_) {
        std::memcpy(ram_ + (pa - kRam), &v, bytes); const uint64_t page = (pa - kRam) >> 12;
        if (!code_[page]) { Page& p = w_[(va >> 12) % kPages]; p.tag = va & ~4095ull; p.add = uint64_t(ram_ + (pa - kRam)) - va; }
        else if (code_[page] & (1ull << ((pa & 4095) >> 6) | 1ull << (((pa & 4095) + bytes - 1) >> 6))) renew(page);
        return true;
    }
    if (pa & (bytes - 1)) return fault(kStoreAligned, va);
    return bus_.store(pa, bytes, v) || fault(kStoreAccess, va);
}
int Cpu::step(Cpu* c, const Op* o) {
    uint64_t* const x = c->x_; const uint64_t a = x[o->a], b = x[o->b], va = a + uint64_t(int64_t(o->imm)); uint64_t v = 0; const auto load = [&](int n) { return c->slow_load(va, n, v); }; bool ok = true;
    const auto floats = [&] { if (!(c->status_ & kFS)) return false; c->status_ |= kFS; c->floats_ = !c->frm_; return true; };
    switch (o->code) {
        case LB: if ((ok = load(1))) x[o->rd] = uint64_t(int64_t(int8_t(v))); break;
        case LH: if ((ok = load(2))) x[o->rd] = uint64_t(int64_t(int16_t(v))); break;
        case LW: if ((ok = load(4))) x[o->rd] = uint64_t(int64_t(int32_t(v))); break;
        case LBU: if ((ok = load(1))) x[o->rd] = v; break;
        case LHU: if ((ok = load(2))) x[o->rd] = v; break;
        case LWU: if ((ok = load(4))) x[o->rd] = v; break;
        case LD: if ((ok = load(8))) x[o->rd] = v; break;
        case SB: ok = c->slow_store(va, 1, b & 0xff); break;
        case SH: ok = c->slow_store(va, 2, b & 0xffff); break;
        case SW: ok = c->slow_store(va, 4, uint32_t(b)); break;
        case SD: ok = c->slow_store(va, 8, b); break;
        case FLW: if (!floats()) return kIllegalOp; if ((ok = load(4))) c->f_[o->rd] = boxed(uint32_t(v)); break;
        case FLD: if (!floats()) return kIllegalOp; if ((ok = load(8))) c->f_[o->rd] = v; break;
        case FSW: if (!floats()) return kIllegalOp; ok = c->slow_store(va, 4, uint32_t(c->f_[o->b])); break;
        case FSD: if (!floats()) return kIllegalOp; ok = c->slow_store(va, 8, c->f_[o->b]); break;
        case ATOMIC: ok = c->atomic(*o); break;
        case MULHSU: x[o->rd] = high(a, b) - (int64_t(a) < 0 ? b : 0); break;
        case DIV: case DIVU: case REM: case REMU: case DIVW: case DIVUW: case REMW: case REMUW: x[o->rd] = divided(o->code, a, b); break;
        default: if (!floats() || !c->floating(*o)) return kIllegalOp; break;
    }
    return !ok ? kFault : c->left_block_ ? kAfter : 0;
}
template <class T> bool Cpu::slow_or_not(uint64_t va, T t) { const Page& p = w_[(va >> 12) % kPages]; if (p.tag == (va & ~uint64_t(4095 - (sizeof(T) - 1)))) { std::memcpy(reinterpret_cast<void*>(va + p.add), &t, sizeof t); return true; } return slow_store(va, sizeof t, t); }
// A page that instructions are read from is written through slow_store() only, which sees when one of them changes.
void Cpu::now_code(uint64_t page) { if (!code_[page]) for (int view = 0; view < 4; view++) for (int i = 0; i < kPages; i++) pages_[(view * 3 + 1) * kPages + i].tag = kNone; }
void Cpu::renew(uint64_t page) { made_[page]++; code_[page] = 0; forget_jumps(); left_block_ = true; }
void Cpu::wrote(uint64_t at, uint64_t bytes) { if (bytes && at >= kRam && at - kRam < size_) for (uint64_t p = (at - kRam) >> 12, e = std::min(size_ - 1, at - kRam + bytes - 1) >> 12; p <= e; p++) if (code_[p]) renew(p); }

// ---- instructions

// The 32 bits that 16 of them stand for; 0 if none.
uint32_t Cpu::expand(uint32_t c) {
    const auto b = [&](int hi, int lo) { return c >> lo & ((1u << (hi - lo + 1)) - 1); };
    const uint32_t rd = b(11, 7), r2 = b(6, 2), d = 8 + b(4, 2), s = 8 + b(9, 7);
    const auto I = [](uint32_t op, uint32_t f3, uint32_t rd, uint32_t rs, uint32_t imm) { return (imm & 0xfff) << 20 | rs << 15 | f3 << 12 | rd << 7 | op; };
    const auto R = [](uint32_t op, uint32_t f7, uint32_t f3, uint32_t rd, uint32_t a, uint32_t b) { return f7 << 25 | b << 20 | a << 15 | f3 << 12 | rd << 7 | op; };
    const auto Sx = [](uint32_t op, uint32_t f3, uint32_t a, uint32_t b, uint32_t imm) { return (imm >> 5 & 127) << 25 | b << 20 | a << 15 | f3 << 12 | (imm & 31) << 7 | op; };
    const auto J = [](uint32_t rd, uint32_t i) { return (i >> 20 & 1) << 31 | (i >> 1 & 1023) << 21 | (i >> 11 & 1) << 20 | (i >> 12 & 255) << 12 | rd << 7 | 0x6f; };
    const auto B = [](uint32_t f3, uint32_t a, uint32_t i) { return (i >> 12 & 1) << 31 | (i >> 5 & 63) << 25 | a << 15 | f3 << 12 | (i >> 1 & 15) << 8 | (i >> 11 & 1) << 7 | 0x63; };
    const uint32_t imm = (b(12, 12) ? ~31u : 0) | r2, w = b(12, 10) << 3 | b(6, 6) << 2 | b(5, 5) << 6, l = b(12, 10) << 3 | b(6, 5) << 6, sh = b(12, 12) << 5 | r2;
    switch ((c & 3) << 3 | b(15, 13)) {
        case 0: { const uint32_t i = b(10, 7) << 6 | b(12, 11) << 4 | b(5, 5) << 3 | b(6, 6) << 2; return i ? I(0x13, 0, d, 2, i) : 0; }
        case 1: return I(0x07, 3, d, s, l);
        case 2: return I(0x03, 2, d, s, w);
        case 3: return I(0x03, 3, d, s, l);
        case 5: return Sx(0x27, 3, s, d, l);
        case 6: return Sx(0x23, 2, s, d, w);
        case 7: return Sx(0x23, 3, s, d, l);
        case 8: return I(0x13, 0, rd, rd, imm);
        case 9: return rd ? I(0x1b, 0, rd, rd, imm) : 0;
        case 10: return I(0x13, 0, rd, 0, imm);
        case 11: {
            if (rd == 2) { const uint32_t i = (b(12, 12) ? ~511u : 0) | b(4, 3) << 7 | b(5, 5) << 6 | b(2, 2) << 5 | b(6, 6) << 4; return i ? I(0x13, 0, 2, 2, i) : 0; }
            return imm ? (imm & 0xfffff) << 12 | rd << 7 | 0x37 : 0;
        }
        case 12:
            switch (b(11, 10)) {
                case 0: return I(0x13, 5, s, s, sh);
                case 1: return I(0x13, 5, s, s, sh | 0x400);
                case 2: return I(0x13, 7, s, s, imm);
                default: { static const uint32_t f3[4] = {0, 4, 6, 7}; const uint32_t k = b(6, 5); if (!b(12, 12)) return R(0x33, k ? 0 : 32, f3[k], s, s, d); return k > 1 ? 0 : R(0x3b, k ? 0 : 32, 0, s, s, d); }
            }
        case 13: return J(0, (b(12, 12) ? ~2047u : 0) | b(8, 8) << 10 | b(10, 9) << 8 | b(6, 6) << 7 | b(7, 7) << 6 | b(2, 2) << 5 | b(11, 11) << 4 | b(5, 3) << 1);
        case 14: case 15: return B(b(13, 13), s, (b(12, 12) ? ~255u : 0) | b(6, 5) << 6 | b(2, 2) << 5 | b(11, 10) << 3 | b(4, 3) << 1);
        case 16: return I(0x13, 1, rd, rd, sh);
        case 17: return I(0x07, 3, rd, 2, b(4, 2) << 6 | b(12, 12) << 5 | b(6, 5) << 3);
        case 18: return rd ? I(0x03, 2, rd, 2, b(3, 2) << 6 | b(12, 12) << 5 | b(6, 4) << 2) : 0;
        case 19: return rd ? I(0x03, 3, rd, 2, b(4, 2) << 6 | b(12, 12) << 5 | b(6, 5) << 3) : 0;
        case 20:
            if (!b(12, 12)) return r2 ? R(0x33, 0, 0, rd, 0, r2) : rd ? I(0x67, 0, 0, rd, 0) : 0;
            return r2 ? R(0x33, 0, 0, rd, rd, r2) : rd ? I(0x67, 0, 1, rd, 0) : 0x00100073;
        case 21: return Sx(0x27, 3, 2, r2, b(9, 7) << 6 | b(12, 10) << 3);
        case 22: return Sx(0x23, 2, 2, r2, b(8, 7) << 6 | b(12, 9) << 2);
        case 23: return Sx(0x23, 3, 2, r2, b(9, 7) << 6 | b(12, 10) << 3);
        default: return 0;
    }
}

Cpu::Op Cpu::decode(uint32_t i, int at) const {
    const int rd = int(bits(i, 11, 7)), f3 = int(bits(i, 14, 12)), f7 = int(bits(i, 31, 25)); const int32_t imm = int32_t(i) >> 20;
    Op o{ILLEGAL, uint8_t(rd ? rd : 32), uint8_t(bits(i, 19, 15)), uint8_t(bits(i, 24, 20)), uint8_t(at), int32_t(i)};
    const auto is = [&](int code, int32_t with) { o.code = uint16_t(code); o.imm = with; if (!rd && code != ILLEGAL) o.code = NOP; };
    switch (i & 127) {
        case 0x37: is(LI, int32_t(i & 0xfffff000)); break;
        case 0x17: is(AUIPC, int32_t(i & 0xfffff000)); break;
        case 0x13:
            if (f3 == 1) { if (!(imm >> 6)) is(SLLI, imm & 63); }
            else if (f3 == 5) { if (!(imm >> 6)) is(SRLI, imm & 63); else if (imm >> 6 == 16) is(SRAI, imm & 63); }
            else { static const int k[8] = {ADDI, 0, SLTI, SLTIU, XORI, 0, ORI, ANDI}; is(f3 == 0 && !o.a ? LI : f3 == 0 && !imm ? MV : k[f3], imm); }
            break;
        case 0x1b: if (f3 == 0) is(ADDIW, imm); else if (f3 == 1 && !f7) is(SLLIW, o.b); else if (f3 == 5 && !f7) is(SRLIW, o.b); else if (f3 == 5 && f7 == 32) is(SRAIW, o.b); break;
        case 0x33: {
            static const int a[8] = {ADD, SLL, SLT, SLTU, XOR, SRL, OR, AND}, m[8] = {MUL, MULH, MULHSU, MULHU, DIV, DIVU, REM, REMU};
            if (f7 == 1) is(m[f3], 0); else if (!f7) { is(a[f3], 0); if (f3 == 0 && !o.a && rd) { o.code = MV; o.a = o.b; } } else if (f7 == 32 && (f3 == 0 || f3 == 5)) is(f3 ? SRA : SUB, 0); break;
        }
        case 0x3b: {
            static const int m[8] = {MULW, 0, 0, 0, DIVW, DIVUW, REMW, REMUW};
            if (f7 == 1) { if (m[f3]) is(m[f3], 0); } else if (!f7) { if (f3 == 0 || f3 == 1 || f3 == 5) is(f3 == 0 ? ADDW : f3 == 1 ? SLLW : SRLW, 0); } else if (f7 == 32 && (f3 == 0 || f3 == 5)) is(f3 ? SRAW : SUBW, 0); break;
        }
        case 0x03: if (f3 < 7) { static const int k[7] = {LB, LH, LW, LD, LBU, LHU, LWU}; o.code = uint16_t(k[f3]); o.imm = imm; } break;
        case 0x23: if (f3 < 4) { o.code = uint16_t(SB + f3); o.imm = (int32_t(i) >> 25) * 32 | rd; } break;
        case 0x07: if (f3 == 2 || f3 == 3) { o.code = uint16_t(FLW + f3 - 2); o.rd = uint8_t(rd); o.imm = imm; } break;
        case 0x27: if (f3 == 2 || f3 == 3) { o.code = uint16_t(FSW + f3 - 2); o.imm = (int32_t(i) >> 25) * 32 | rd; } break;
        case 0x63: if (f3 != 2 && f3 != 3) { static const int k[8] = {BEQ, BNE, 0, 0, BLT, BGE, BLTU, BGEU}; o.code = uint16_t(k[f3]); o.imm = int32_t(int64_t(int32_t(i) >> 31) * 4096 | bits(i, 7, 7) << 11 | bits(i, 30, 25) << 5 | bits(i, 11, 8) << 1); } break;
        case 0x6f: o.code = rd ? JAL : J; o.imm = int32_t(int64_t(int32_t(i) >> 31) * 1048576 | bits(i, 19, 12) << 12 | bits(i, 20, 20) << 11 | bits(i, 30, 21) << 1); break;
        case 0x67: if (!f3) { o.code = JALR; o.imm = imm; } break;
        case 0x0f: if (f3 == 0) o.code = NOP; else if (f3 == 1) o.code = FENCEI; break;
        case 0x2f: { const int f5 = f7 >> 2; if ((f3 == 2 || f3 == 3) && (f5 <= 4 || f5 == 8 || f5 == 12 || f5 == 16 || f5 == 20 || f5 == 24 || f5 == 28) && !(f5 == 2 && o.b)) o.code = ATOMIC; break; }
        case 0x43: case 0x47: case 0x4b: case 0x4f: case 0x53:
            o.code = FLOAT; o.rd = uint8_t(rd);
            if ((i & 127) == 0x53 && f3 == 7) { switch (f7) { case 0: o.code = FADDS; break; case 1: o.code = FADDD; break; case 4: o.code = FSUBS; break; case 5: o.code = FSUBD; break; case 8: o.code = FMULS; break; case 9: o.code = FMULD; break; default: break; } }
            break;
        case 0x73:
            if (f3 == 4) break;
            if (f3) o.code = CSR; else if (i == 0x73) o.code = ECALL; else if (i == 0x100073) o.code = EBREAK; else if (i == 0x10200073) o.code = SRET; else if (i == 0x30200073) o.code = MRET; else if (i == 0x10500073) o.code = WFI; else if (f7 == 9 && !rd) o.code = SFENCE;
            break;
        default: break;
    }
    return o;
}

Cpu::Block* Cpu::find(uint64_t va) {
    uint64_t pa; Page& known = pages_[(mode == M || !(satp_ >> 60) ? 3 : mode == U ? 0 : 1) * 3 * kPages + 2 * kPages + (va >> 12) % kPages];
    if (known.tag == (va & ~4095ull)) pa = va + known.add;
    else { if (!walk(va, 2, mode, pa)) return nullptr; known.tag = va & ~4095ull; known.add = pa - va; }
    if (pa < kRam || pa - kRam >= size_) { fault(kFetchAccess, va); return nullptr; }
    const uint64_t page = (pa - kRam) >> 12; Block*& place = blocks_[(pa >> 1) % kBlocks]; uint64_t pa2 = 0; const auto at = [&](uint64_t p) { uint16_t h; std::memcpy(&h, ram_ + (p - kRam), 2); return uint32_t(h); };
    const bool across = (va & 4095) == 4094 && (at(pa) & 3) == 3; if (across) { if (!walk(va + 2, 2, mode, pa2)) return nullptr; if (pa2 < kRam || pa2 - kRam >= size_) { fault(kFetchAccess, va + 2); return nullptr; } }
    if (Block* b = place; b && b->pa == pa && b->made == made_[page] && b->pa2 == pa2 && (!pa2 || b->made2 == made_[(pa2 - kRam) >> 12])) return b;
    Op ops[kLongest + 1]; int n = 0; uint64_t p = pa; const uint64_t end = (pa | 4095) + 1; bool open = true; uint64_t lines = 0;
    while (open && n < kLongest && p < end) {
        const uint32_t h = at(p); const bool wide = (h & 3) == 3; if (wide && p + 2 == end && !across) break;  // of the next block
        const uint32_t i = wide ? h | at(p + 2 == end ? pa2 : p + 2) << 16 : expand(h); Op& o = ops[n++]; o = decode(i, int(p - pa) / 2); if (o.code == ILLEGAL) o.imm = int32_t(wide ? i : h); else if (o.code == AUIPC) o.b = 0;
        lines |= 1ull << ((p & 4095) >> 6) | 1ull << ((std::min(p + (wide ? 3 : 1), end - 1) & 4095) >> 6); p += wide ? 4 : 2;
        // Of what ends a block, rd2 (b) of jumps holds the length of the instruction, for the address after it.
        switch (o.code) { case JAL: case JALR: o.b = wide ? 4 : 2; open = false; break; case BEQ: case BNE: case BLT: case BGE: case BLTU: case BGEU: case J: case ILLEGAL: case CSR: case ECALL: case EBREAK: case SRET: case MRET: case WFI: case SFENCE: case FENCEI: open = false; break; default: break; }
    }
    const uint32_t count = uint32_t(n); ops[n] = Op{NEXT, 32, 0, 0, uint8_t((p - pa) / 2), 0}; n++;  // also after a branch: it falls through to there
    void* m = room(sizeof(Block) + n * sizeof(Op)); Block* b = static_cast<Block*>(m); *b = Block{pa, pa2, made_[page], pa2 ? made_[(pa2 - kRam) >> 12] : 0, count, 0, reinterpret_cast<Op*>(b + 1), {nullptr, nullptr}, nullptr, {nullptr, nullptr}}; std::memcpy(b->ops, ops, n * sizeof(Op));
    now_code(page); code_[page] |= lines; if (pa2) { const uint64_t q = (pa2 - kRam) >> 12; now_code(q); code_[q] |= 1; }
    blocks_[(pa >> 1) % kBlocks] = b; return b;
}

// ---- running

void Cpu::run(int64_t n) {
    uint64_t* const x = x_; const Op* o; Block* b; uint64_t at, target = 0; int way = 0; bool near = false; uint64_t v = 0;
    left_ = n; retired += uint64_t(n); waits_ = false; interrupt(); at = pc; host_floats();  // instructions done: retired - left_
    uint64_t* site = nullptr; uint32_t site_age = 0;  // the jump of a translated block that led here
    const auto look = [&](uint64_t a) -> Block* { Jump& j = known_[(a >> 1) % kJumps]; if (j.tag == a && j.age == age_) { j.code = j.b->code; return j.b; } Block* f = find(a); if (f && !f->pa2) { j = {a, age_, f, f->code}; ran_[a >> 18 & 1023] |= 1ull << (a >> 12 & 63); } return f; };
#define VA (x[o->a] + uint64_t(int64_t(o->imm)))
#define HERE (at + 2 * uint64_t(o->at))
#ifdef MK_JUMPS
#define X(n) &&L_##n,
    static const void* const kGo[] = {MK_OPS(X)};
#undef X
#define CASE(n) L_##n:
#define GO goto *kGo[o->code]
#else
#define CASE(n) case n:
#define GO goto again
#endif
#define NEXT_OP { ++o; GO; }
#define DO(n, e) CASE(n) { x[o->rd] = uint64_t(e); NEXT_OP }
#define A x[o->a]
#define B x[o->b]
#define IM uint64_t(int64_t(o->imm))
#define W(e) int64_t(int32_t(e))
#define LOAD(n, T, to, as) CASE(n) { const uint64_t va = VA; const Page& p = r_[(va >> 12) % kPages]; if (p.tag == (va & ~uint64_t(4095 - (sizeof(T) - 1)))) { T t; std::memcpy(&t, reinterpret_cast<const void*>(va + p.add), sizeof t); to = as(t); } else { if (!slow_load(va, sizeof(T), v)) goto faulted; to = as(T(v)); } NEXT_OP }
#define STORE(n, T, from) CASE(n) { const uint64_t va = VA; const Page& p = w_[(va >> 12) % kPages]; const T t = T(from); if (p.tag == (va & ~uint64_t(4095 - (sizeof(T) - 1)))) std::memcpy(reinterpret_cast<void*>(va + p.add), &t, sizeof t); else { if (!slow_store(va, sizeof(T), t)) goto faulted; if (left_block_) goto after; } NEXT_OP }
#define BRANCH(n, c) CASE(n) { if (c) { target = HERE + IM; way = 1; near = (target ^ at) < 4096; goto jump; } ++o; goto through; }
#define FLOATS if (!(status_ & kFS)) goto illegal; status_ |= kFS;
#define QUICK(n, e) CASE(n) { FLOATS if (frm_) goto floating; f_[o->rd] = e; NEXT_OP }
    b = look(at); if (!b) goto unfetched;
enter:
    if (left_ < 0) { pc = at; goto out; }
    if (b->code && left_ >= kLongest) {
        if (site && site_age == age_) *site = reinterpret_cast<uint64_t>(b->code);  // from now on without a detour
        site = nullptr; page_ = at & ~4095ull; floats_ = (status_ & kFS) == kFS && !frm_; const uint32_t end = go_(&x_[16], b->code); b = now_; o = b->ops + (end >> 8); at = page_ | (b->pa & 4095);
        switch (Way(end & 255)) {
            case kOut: goto enter;
            case kThrough: case kTaken: way = (end & 255) == kTaken; target = HERE + (way ? IM : 0); near = (target ^ at) < 4096; site = near ? b->site[way] : nullptr; site_age = age_; goto jump;
            case kInterpret: GO;
            case kFault: goto faulted;
            case kAfter: goto after;
            case kIllegalOp: goto illegal;
            case kJump: at = target_; b = look(at); if (!b) goto unfetched; goto enter;
        }
    }
    site = nullptr; if (++b->runs == hot && !b->pa2) { const uint32_t age = age_; translate(b); if (age != age_) goto anew; if (b->code) goto enter; }
    left_ -= b->count; o = b->ops;
#ifdef MK_JUMPS
    GO;
    {
#else
again:
    switch (o->code) {
#endif
    CASE(NOP) NEXT_OP
    DO(LI, IM) DO(MV, A) DO(AUIPC, HERE + IM) DO(ADDI, A + IM) DO(SLTI, int64_t(A) < o->imm) DO(SLTIU, A < IM) DO(XORI, A ^ IM) DO(ORI, A | IM) DO(ANDI, A & IM)
    DO(SLLI, A << o->imm) DO(SRLI, A >> o->imm) DO(SRAI, int64_t(A) >> o->imm)
    DO(ADD, A + B) DO(SUB, A - B) DO(SLL, A << (B & 63)) DO(SLT, int64_t(A) < int64_t(B)) DO(SLTU, A < B) DO(XOR, A ^ B) DO(SRL, A >> (B & 63)) DO(SRA, int64_t(A) >> (B & 63)) DO(OR, A | B) DO(AND, A & B)
    DO(ADDIW, W(A + IM)) DO(SLLIW, W(uint32_t(A) << o->imm)) DO(SRLIW, W(uint32_t(A) >> o->imm)) DO(SRAIW, int64_t(int32_t(A) >> o->imm))
    DO(ADDW, W(A + B)) DO(SUBW, W(A - B)) DO(SLLW, W(uint32_t(A) << (B & 31))) DO(SRLW, W(uint32_t(A) >> (B & 31))) DO(SRAW, int64_t(int32_t(A) >> (B & 31)))
    DO(MUL, A * B) DO(MULHU, high(A, B)) DO(MULH, high(A, B) - (int64_t(A) < 0 ? B : 0) - (int64_t(B) < 0 ? A : 0)) DO(MULHSU, high(A, B) - (int64_t(A) < 0 ? B : 0)) DO(MULW, W(A * B))
    DO(DIV, divided(DIV, A, B)) DO(DIVU, divided(DIVU, A, B)) DO(REM, divided(REM, A, B)) DO(REMU, divided(REMU, A, B)) DO(DIVW, divided(DIVW, A, B)) DO(DIVUW, divided(DIVUW, A, B)) DO(REMW, divided(REMW, A, B)) DO(REMUW, divided(REMUW, A, B))
    LOAD(LB, int8_t, x[o->rd], int64_t) LOAD(LH, int16_t, x[o->rd], int64_t) LOAD(LW, int32_t, x[o->rd], int64_t) LOAD(LD, uint64_t, x[o->rd], uint64_t) LOAD(LBU, uint8_t, x[o->rd], uint64_t) LOAD(LHU, uint16_t, x[o->rd], uint64_t) LOAD(LWU, uint32_t, x[o->rd], uint64_t)
    STORE(SB, uint8_t, B) STORE(SH, uint16_t, B) STORE(SW, uint32_t, B) STORE(SD, uint64_t, B)
    LOAD(FLW, uint32_t, FLOATS f_[o->rd], boxed) LOAD(FLD, uint64_t, FLOATS f_[o->rd], uint64_t)
    CASE(FSW) { FLOATS if (const uint64_t va = VA; !slow_or_not<uint32_t>(va, uint32_t(f_[o->b]))) goto faulted; if (left_block_) goto after; NEXT_OP }
    CASE(FSD) { FLOATS if (const uint64_t va = VA; !slow_or_not<uint64_t>(va, f_[o->b])) goto faulted; if (left_block_) goto after; NEXT_OP }
    BRANCH(BEQ, A == B) BRANCH(BNE, A != B) BRANCH(BLT, int64_t(A) < int64_t(B)) BRANCH(BGE, int64_t(A) >= int64_t(B)) BRANCH(BLTU, A < B) BRANCH(BGEU, A >= B)
    CASE(JAL) { target = HERE + IM; x[o->rd] = HERE + o->b; way = 1; near = (target ^ at) < 4096; goto jump; }
    CASE(J) { target = HERE + IM; way = 1; near = (target ^ at) < 4096; goto jump; }
    CASE(JALR) { target = VA & ~1ull; x[o->rd] = HERE + o->b; at = target; b = look(at); if (!b) goto unfetched; goto enter; }
    CASE(NEXT)
through:
    { target = HERE; way = 0; near = (target ^ at) < 4096; goto jump; }
    CASE(ATOMIC) { if (!atomic(*o)) goto faulted; if (left_block_) goto after; NEXT_OP }
    QUICK(FADDD, Real<double>::add(f_[o->a], f_[o->b])) QUICK(FSUBD, Real<double>::sub(f_[o->a], f_[o->b])) QUICK(FMULD, Real<double>::mul(f_[o->a], f_[o->b]))
    QUICK(FADDS, boxed(Real<float>::add(single(f_[o->a]), single(f_[o->b])))) QUICK(FSUBS, boxed(Real<float>::sub(single(f_[o->a]), single(f_[o->b])))) QUICK(FMULS, boxed(Real<float>::mul(single(f_[o->a]), single(f_[o->b]))))
    CASE(FLOAT) { FLOATS goto floating; }
    CASE(CSR) { retired -= uint64_t(left_); if (!csr(*o)) { retired += uint64_t(left_); goto illegal; } retired += uint64_t(left_); if (wanted()) soon(); ++o; at = HERE; goto anew; }
    CASE(ECALL) { pc = HERE; if (mode == S && firmware) { pc += 4; firmware(); if (wanted()) soon(); } else trap(mode == U ? kCallU : mode == S ? kCallS : kCallM, 0); at = pc; goto anew; }
    CASE(EBREAK) { pc = HERE; trap(kBreak, pc); at = pc; goto anew; }
    CASE(SRET) { if (mode == U || (mode == S && (status_ & kTSR))) goto illegal; leave(S); if (wanted()) soon(); at = pc; goto anew; }
    CASE(MRET) { if (mode != M) goto illegal; leave(M); if (wanted()) soon(); at = pc; goto anew; }
    CASE(WFI) { if (mode == U || (mode == S && (status_ & kTW))) goto illegal; ++o; if (!wanted()) waits_ = true; pc = HERE; goto out; }
    CASE(SFENCE) { if (mode == U || (mode == S && (status_ & kTVM))) goto illegal; flush(x[o->a], !o->a); ++o; at = HERE; goto anew; }
    CASE(FENCEI) { ++o; at = HERE; goto anew; }  // what is written into instructions counts at once
    CASE(ILLEGAL) CASE(FAULT) goto illegal;
    }
floating:
    if (!floating(*o)) goto illegal;
    ++o; GO;
jump:  // to target, in the same page if near: then the block stays right as long as this one
    at = target; if (near && !b->pa2) { Block*& to = b->to[way]; if (to) { b = to; goto enter; } Block* from = b; const uint32_t age = age_; b = look(at); if (!b) goto unfetched; if (!b->pa2 && age == age_) from->to[way] = b; goto enter; }
anew:
    left_block_ = false; b = look(at); if (!b) goto unfetched;
    goto enter;
after:  // the instruction is done, but the block may no longer be right, or somebody has to look
    left_block_ = false; left_ += b->count - (o - b->ops) - 1; ++o; at = HERE; goto anew;
illegal:
    why_ = kIllegal; { const uint64_t p = HERE; uint64_t pa; value_ = 0; if (o->code == ILLEGAL) value_ = uint32_t(o->imm); else if (walk(p, 2, mode, pa)) { uint32_t w = 0; for (int i = 0; i < 4; i += 2) { uint64_t q; uint16_t h; if (!walk(p + i, 2, mode, q)) break; std::memcpy(&h, ram_ + (q - kRam), 2); w |= uint32_t(h) << (8 * i); if ((w & 3) != 3) break; } value_ = w; } }
faulted:
    left_ += b->count - (o - b->ops) - 1; left_block_ = false; pc = HERE; trap(why_, value_); at = pc; goto anew;
unfetched:  // on to the handler, which is not where the jump of before leads
    site = nullptr; pc = at; trap(why_, value_); at = pc; if (--left_ < 0) goto out;  // counted, or a guest without a handler would hold us forever
    goto anew;
out:
    retired -= uint64_t(left_); flags_ |= take_flags();
}

// ---- traps and registers of the system

void Cpu::trap(uint64_t cause, uint64_t value) {
    const bool irq = cause >> 63; const uint64_t n = cause & 63; const int to = mode != M && ((irq ? mideleg : medeleg) >> n & 1) ? S : M, k = to == S;
    cause_[k] = cause; epc_[k] = pc; tval_[k] = value; held_ = ~0ull;
    if (to == S) status_ = (status_ & ~(kSPP | kSPIE | kSIE)) | (mode == S ? kSPP : 0) | (status_ & kSIE ? kSPIE : 0);
    else status_ = (status_ & ~(kMPP | kMPIE | kMIE)) | uint64_t(mode) << 11 | (status_ & kMIE ? kMPIE : 0);
    mode = to; pc = (tvec_[k] & ~3ull) + (irq && (tvec_[k] & 1) ? 4 * n : 0); views();
}
void Cpu::interrupt() {
    const uint64_t now = ip & ie; if (!now) return;
    const uint64_t m = now & ~mideleg, s = now & mideleg; const uint64_t take = m && (mode < M || (status_ & kMIE)) ? m : s && (mode < S || (mode == S && (status_ & kSIE))) ? s : 0; if (!take) return;
    for (int n : {11, 3, 7, 9, 1, 5}) if (take >> n & 1) { trap(1ull << 63 | uint64_t(n), 0); return; }
}
void Cpu::leave(int from) {
    if (from == S) { mode = status_ & kSPP ? S : U; status_ = (status_ & ~(kSIE | kSPP)) | (status_ & kSPIE ? kSIE : 0) | kSPIE; pc = epc_[1]; }
    else { mode = int(status_ >> 11 & 3); status_ = (status_ & ~(kMIE | kMPP)) | (status_ & kMPIE ? kMIE : 0) | kMPIE; pc = epc_[0]; }
    if (mode != M) status_ &= ~kMPRV;
    views();
}

bool Cpu::read_csr(int n, uint64_t& v) {
    const uint64_t status = status_ | ((status_ & kFS) == kFS ? kSD : 0);
    switch (n) {
        case 1: case 2: case 3: if (!(status_ & kFS)) return false; flags_ |= take_flags(); v = n == 1 ? flags_ : n == 2 ? frm_ : frm_ << 5 | flags_; return true;
        case 0xc00: case 0xc01: case 0xc02: if ((mode < M && !firmware && !(counters_[0] >> (n & 3) & 1)) || (mode < S && !(counters_[1] >> (n & 3) & 1))) return false; v = n == 0xc01 && clock ? clock() : retired - 1; return true;  // without this one
        case 0x100: v = status & kSeen; return true;
        case 0x104: v = ie & mideleg; return true;
        case 0x105: v = tvec_[1]; return true;
        case 0x106: v = counters_[1]; return true;
        case 0x10a: v = envcfg_; return true;
        case 0x140: v = scratch_[1]; return true;
        case 0x141: v = epc_[1]; return true;
        case 0x142: v = cause_[1]; return true;
        case 0x143: v = tval_[1]; return true;
        case 0x144: v = ip & mideleg; return true;
        case 0x180: if (mode == S && (status_ & kTVM)) return false; v = satp_; return true;
        case 0x300: v = status; return true;
        case 0x301: v = 2ull << 62 | 0x14112d; return true;  // I M A F D C S U
        case 0x302: v = medeleg; return true;
        case 0x303: v = mideleg; return true;
        case 0x304: v = ie; return true;
        case 0x305: v = tvec_[0]; return true;
        case 0x306: v = counters_[0]; return true;
        case 0x340: v = scratch_[0]; return true;
        case 0x341: v = epc_[0]; return true;
        case 0x342: v = cause_[0]; return true;
        case 0x343: v = tval_[0]; return true;
        case 0x344: v = ip; return true;
        case 0xb00: case 0xb02: v = retired - 1; return true;
        case 0xf14: v = hart; return true;
        case 0x30a: case 0x320: case 0xf11: case 0xf12: case 0xf13: case 0xf15: case 0x7a0: case 0x7a1: case 0x7a2: case 0x7a3: v = 0; return true;
        default: if ((n >= 0xb03 && n <= 0xb1f) || (n >= 0x323 && n <= 0x33f)) { v = 0; return true; } return false;
    }
}
bool Cpu::write_csr(int n, uint64_t v) {
    const auto status = [&](uint64_t may) { v = (status_ & ~may) | (v & may); if ((v >> 11 & 3) == 2) v = (v & ~kMPP) | (status_ & kMPP); if ((v ^ status_) & kMXR) flush(0, true); status_ = v; views(); };
    const auto program = [](uint64_t v) { return v & ~1ull; };
    switch (n) {
        case 1: case 2: case 3: if (!(status_ & kFS)) return false; status_ |= kFS; take_flags(); if (n != 2) flags_ = v & 31; if (n != 1) frm_ = uint32_t(n == 2 ? v : v >> 5) & 7; return true;
        case 0x100: status(kSIE | kSPIE | kSPP | kFS | kSUM | kMXR); return true;
        case 0x104: ie = (ie & ~mideleg) | (v & mideleg); return true;
        case 0x105: tvec_[1] = v & ~2ull; return true;
        case 0x106: counters_[1] = v & 7; return true;
        case 0x10a: envcfg_ = v & 1; return true;
        case 0x140: scratch_[1] = v; return true;
        case 0x141: epc_[1] = program(v); return true;
        case 0x142: cause_[1] = v; return true;
        case 0x143: tval_[1] = v; return true;
        case 0x144: ip = (ip & ~(SSIP & mideleg)) | (v & SSIP & mideleg); return true;
        case 0x180: if (mode == S && (status_ & kTVM)) return false; if (v >> 60 == 0 || v >> 60 == 8) { satp_ = v & ~(0xffffull << 44); flush(0, true); views(); } return true;
        case 0x300: status(kSIE | kMIE | kSPIE | kMPIE | kSPP | kMPP | kFS | kMPRV | kSUM | kMXR | kTVM | kTW | kTSR); return true;
        case 0x302: medeleg = v & 0xb3ff; return true;
        case 0x303: mideleg = v & kSInterrupts; return true;
        case 0x304: ie = v & (kSInterrupts | MSIP | MTIP | MEIP); return true;
        case 0x305: tvec_[0] = v & ~2ull; return true;
        case 0x306: counters_[0] = v & 7; return true;
        case 0x340: scratch_[0] = v; return true;
        case 0x341: epc_[0] = program(v); return true;
        case 0x342: cause_[0] = v; return true;
        case 0x343: tval_[0] = v; return true;
        case 0x344: ip = (ip & ~kSInterrupts) | (v & kSInterrupts); return true;
        case 0xb00: case 0xb02: retired = v; return true;
        case 0x301: case 0x30a: case 0x320: case 0x7a0: case 0x7a1: case 0x7a2: case 0x7a3: return true;
        default: return (n >= 0xb03 && n <= 0xb1f) || (n >= 0x323 && n <= 0x33f);
    }
}
bool Cpu::csr(const Op& o) {
    const uint32_t i = uint32_t(o.imm); const int n = int(i >> 20), f3 = int(i >> 12 & 7); const uint64_t with = f3 & 4 ? o.a : x_[o.a]; const bool write = (f3 & 3) == 1 || o.a, read = (f3 & 3) != 1 || o.rd != 32;
    if (mode < (n >> 8 & 3) || (write && n >> 10 == 3)) return false;
    uint64_t v = 0; if (read && !read_csr(n, v)) return false;
    uint64_t base = v; if (n == 0x344 || n == 0x144) base = v & ~SEIP;  // what the controller holds up is not written back
    if (write && !write_csr(n, (f3 & 3) == 1 ? with : (f3 & 3) == 2 ? base | with : base & ~with)) return false;
    x_[o.rd] = v; return true;
}

// ---- atomic instructions: with one processor every one is

uint8_t* Cpu::atomic_place(uint64_t va, int bytes, bool write, uint64_t& pa) {
    if (va & (bytes - 1)) { fault(write ? kStoreAligned : kLoadAligned, va); return nullptr; }
    if (!walk(va, write, data_mode(), pa)) return nullptr;
    if (pa < kRam || pa - kRam >= size_) { fault(write ? kStoreAccess : kLoadAccess, va); return nullptr; }
    return ram_ + (pa - kRam);
}
bool Cpu::atomic(const Op& o) {
    const uint32_t i = uint32_t(o.imm); const int f5 = int(i >> 27), bytes = (i >> 12 & 1) ? 8 : 4; const uint64_t va = x_[o.a], b = x_[o.b]; uint64_t pa; uint8_t* p;
    const Page& known = w_[(va >> 12) % kPages]; const bool quick = known.tag == (va & ~uint64_t(4095 - (bytes - 1)));
    if (quick) { p = reinterpret_cast<uint8_t*>(va + known.add); pa = uint64_t(p - ram_) + kRam; } else if (!(p = atomic_place(va, bytes, f5 != 2, pa))) return false;
    uint64_t v = 0; if (bytes == 8) std::memcpy(&v, p, 8); else { int32_t w; std::memcpy(&w, p, 4); v = uint64_t(int64_t(w)); }
    if (f5 == 2) { held_ = pa; x_[o.rd] = v; return true; }
    if (f5 == 3) { const bool ok = held_ == pa; held_ = ~0ull; x_[o.rd] = !ok; return !ok || (bytes == 8 ? slow_or_not<uint64_t>(va, b) : slow_or_not<uint32_t>(va, uint32_t(b))); }
    const uint64_t s = bytes == 8 ? b : uint64_t(int64_t(int32_t(b))); uint64_t r;
    switch (f5) {
        case 0: r = v + s; break;
        case 1: r = s; break;
        case 4: r = v ^ s; break;
        case 8: r = v | s; break;
        case 12: r = v & s; break;
        case 16: r = int64_t(v) < int64_t(s) ? v : s; break;
        case 20: r = int64_t(v) > int64_t(s) ? v : s; break;
        case 24: r = v < s ? v : s; break;  // the order of 32 bits stays the same when both are widened by their sign
        default: r = v > s ? v : s; break;
    }
    if (quick) std::memcpy(p, &r, bytes); else if (!slow_store(va, bytes, r)) return false;
    x_[o.rd] = v; return true;
}

// ---- floating point

bool Cpu::floating(const Op& o) {
    using D = Real<double>; using F = Real<float>; const uint32_t i = uint32_t(o.imm); const int major = int(i & 127), f7 = int(i >> 25), f5 = f7 >> 2, type = f7 & 3, f3 = int(i >> 12 & 7);
    if (type > 1) return false;
    const bool d = type; const uint64_t a = f_[o.a], b = f_[o.b]; const uint32_t sa = single(a), sb = single(b); uint32_t flags = 0; uint64_t& to = f_[o.rd]; const auto whole = [&](uint64_t v) { x_[o.rd ? o.rd : 32] = v; };
    const auto rounding = [&] { const int r = f3 == 7 ? int(frm_) : f3; return r > 4 ? -1 : r; };
    const auto rounded = [&](auto&& f) { const int r = rounding(); if (r < 0) return false; if (r) host_rounding(r); f(r == RMM); if (r) host_rounding(RNE); return true; };
    const uint64_t one = 0x3ff0000000000000, minus = Shape<double>::sign; const uint32_t sone = 0x3f800000, sm = Shape<float>::sign;  // a sum is a * 1 + b
    bool ok = true;
    if (major != 0x53) {  // a * b + c with signs
        const uint64_t c = f_[i >> 27]; const uint32_t sc = single(c); const bool less = major == 0x47 || major == 0x4f, turned = major == 0x4b || major == 0x4f;
        ok = rounded([&](bool far) {
            if (d) { const uint64_t p = turned ? a ^ minus : a, q = less ? c ^ minus : c, r = D::fused(p, b, q, flags); to = far ? D::away(r, p, b, q) : r; }
            else { const uint32_t p = turned ? sa ^ sm : sa, q = less ? sc ^ sm : sc, r = F::fused(p, sb, q, flags); to = boxed(far ? F::away(r, p, sb, q) : r); }
        });
    } else switch (f5) {
        case 0: ok = rounded([&](bool far) { if (d) { const uint64_t r = D::add(a, b); to = far ? D::away(r, a, one, b) : r; } else { const uint32_t r = F::add(sa, sb); to = boxed(far ? F::away(r, sa, sone, sb) : r); } }); break;
        case 1: ok = rounded([&](bool far) { if (d) { const uint64_t r = D::sub(a, b); to = far ? D::away(r, a, one, b ^ minus) : r; } else { const uint32_t r = F::sub(sa, sb); to = boxed(far ? F::away(r, sa, sone, sb ^ sm) : r); } }); break;
        case 2: ok = rounded([&](bool far) { if (d) { const uint64_t r = D::mul(a, b); to = far ? D::away(r, a, b, 0) : r; } else { const uint32_t r = F::mul(sa, sb); to = boxed(far ? F::away(r, sa, sb, 0) : r); } }); break;
        case 3: ok = rounded([&](bool far) { if (d) { const uint64_t r = D::div(a, b); to = far ? D::away_quotient(r, a, b) : r; } else { const uint32_t r = F::div(sa, sb); to = boxed(far ? F::away_quotient(r, sa, sb) : r); } }); break;
        case 11: ok = !o.b && rounded([&](bool) { to = d ? D::root(a) : boxed(F::root(sa)); }); break;
        case 4: if (f3 > 2) return false; if (d) { const uint64_t m = Shape<double>::sign, s = f3 == 0 ? b : f3 == 1 ? ~b : a ^ b; to = (a & ~m) | (s & m); } else { const uint32_t m = Shape<float>::sign, s = f3 == 0 ? sb : f3 == 1 ? ~sb : sa ^ sb; to = boxed((sa & ~m) | (s & m)); } break;
        case 5: if (f3 > 1) return false; to = d ? D::least(a, b, f3, flags) : boxed(F::least(sa, sb, f3, flags)); break;
        case 8: if (o.b != uint32_t(!d)) return false; ok = rounded([&](bool far) { to = d ? widened(sa, flags) : boxed(narrowed(a, far, flags)); }); break;
        case 20: if (f3 > 2) return false; whole(f3 == 2 ? (d ? D::equal(a, b, flags) : F::equal(sa, sb, flags)) : d ? D::less(a, b, !f3, flags) : F::less(sa, sb, !f3, flags)); break;
        case 24: { const int r = rounding(); if (r < 0 || o.b > 3) return false; const int width = o.b & 2 ? 64 : 32; whole(d ? D::integer(a, r, width, !(o.b & 1), flags) : F::integer(sa, r, width, !(o.b & 1), flags)); break; }
        case 26: { const int r = rounding(); if (r < 0 || o.b > 3) return false; const uint64_t v = o.b == 0 ? uint64_t(int64_t(int32_t(x_[o.a]))) : o.b == 1 ? uint64_t(uint32_t(x_[o.a])) : x_[o.a]; to = d ? D::from(v, !(o.b & 1), r, flags) : boxed(F::from(v, !(o.b & 1), r, flags)); break; }
        case 28: if (o.b || f3 > 1) return false; whole(f3 ? (d ? D::kind(a) : F::kind(sa)) : d ? a : uint64_t(int64_t(int32_t(uint32_t(a))))); break;
        case 30: if (o.b || f3) return false; to = d ? x_[o.a] : boxed(uint32_t(x_[o.a])); break;
        default: return false;
    }
    flags_ |= flags; return ok;
}

}  // namespace mk::vm
