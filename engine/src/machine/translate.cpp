// Blocks of the guest as code of an x86-64 processor.
//   rbx points at x_[16] (every register of the guest is one byte of distance away), rbp holds left_, and ten registers of the guest live in registers of
//   the host (kHome). rax, rcx, rdx, xmm0 are free. After every instruction all is as the interpreter would have it, so a fault needs no undoing.
// The memory of the code can be written or run, never both at once; the goals of its jumps between blocks stand apart in memory that never runs.
// What is rare or long goes through Cpu::step(), what changes the state of the processor back to the interpreter.
#include "cpu.h"
#include "ops.h"
#include <algorithm>
#include <cstddef>
#include <cstring>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <signal.h>
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace mk::vm {
// Translated code has nothing that a system could look up when a fault happens in it, and Windows would end the process without a word.
#ifdef _WIN32
static LONG CALLBACK faulted(EXCEPTION_POINTERS* e) {
    const DWORD c = e->ExceptionRecord->ExceptionCode; if (c != EXCEPTION_ACCESS_VIOLATION && c != EXCEPTION_ILLEGAL_INSTRUCTION && c != EXCEPTION_PRIV_INSTRUCTION && c != EXCEPTION_INT_DIVIDE_BY_ZERO && c != EXCEPTION_STACK_OVERFLOW) return EXCEPTION_CONTINUE_SEARCH;
    static const char text[] = "modelkaizo machine: a fault in the machine itself\n"; DWORD n; WriteFile(GetStdHandle(STD_ERROR_HANDLE), text, sizeof text - 1, &n, nullptr); TerminateProcess(GetCurrentProcess(), 3); return EXCEPTION_CONTINUE_SEARCH;
}
void tell_faults() { AddVectoredExceptionHandler(1, faulted); }
#else
static void faulted(int) { static const char text[] = "modelkaizo machine: a fault in the machine itself\n"; if (write(2, text, sizeof text - 1)) {} _exit(3); }
void tell_faults() { for (int s : {SIGSEGV, SIGBUS, SIGILL, SIGFPE}) signal(s, faulted); }
#endif
#if defined(__x86_64__) || defined(_M_X64)
namespace {
constexpr size_t kGoals = 4 << 20, kRoom = kGoals + (44 << 20), kMost = 32 << 10;  // the goals, then the code; more than one block ever takes
enum Host { AX, CX, DX, BX, SP, BP, SI, DI, R8, R9, R10, R11, R12, R13, R14, R15 };
constexpr int8_t kHome[33] = {-1, -1, SI, -1, -1, -1, -1, -1, DI, R8, R9, R10, R11, R12, R13, R14, -1, -1, R15, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1};  // sp, s0, s1, a0-a5, s2
enum Cond { B_ = 2, AE_ = 3, E_ = 4, NE_ = 5, S_ = 8, P_ = 10, L_ = 12, GE_ = 13 };
struct Place { int reg; int32_t at; bool memory; };
inline Place reg(int r) { return {r, 0, false}; }
inline Place mem(int base, int32_t at) { return {base, at, true}; }
inline Place guest(int g) { return kHome[g] >= 0 ? reg(kHome[g]) : mem(BX, (g - 16) * 8); }

struct Writer {
    uint8_t* p;
    void b(int v) { *p++ = uint8_t(v); }
    void d(int32_t v) { std::memcpy(p, &v, 4); p += 4; }
    void q(uint64_t v) { std::memcpy(p, &v, 8); p += 8; }
    // An instruction with a register and a place; prefix 0, 0x66, 0xf2, 0xf3; code of one byte, or two with 0x0f in front.
    void op(int wide, int code, int r, Place m, int prefix = 0, bool byte = false) {
        if (prefix) b(prefix);
        const int rex = 0x40 | wide << 3 | (r >> 3) << 2 | m.reg >> 3; if (rex != 0x40 || (byte && ((r >= SP && r < 8) || (!m.memory && m.reg >= SP)))) b(rex);
        if (code > 0xff) b(code >> 8);
        b(code); const int n = m.reg & 7; if (!m.memory) { b(0xc0 | (r & 7) << 3 | n); return; }
        const int mod = !m.at && n != 5 ? 0 : m.at >= -128 && m.at < 128 ? 1 : 2; b(mod << 6 | (r & 7) << 3 | n); if (n == 4) b(0x24); if (mod == 1) b(m.at); else if (mod == 2) d(m.at);
    }
    void load(int r, Place m) { if (m.memory || m.reg != r) op(1, 0x8b, r, m); }
    void store(Place m, int r) { if (m.memory || m.reg != r) op(1, 0x89, r, m); }
    void imm(int alu, int wide, Place m, int32_t v) { if (v >= -128 && v < 128) { op(wide, 0x83, alu, m); b(v); } else { op(wide, 0x81, alu, m); d(v); } }  // alu: 0 add 1 or 4 and 5 sub 6 xor 7 cmp
    void shift(int kind, int wide, int r, int n) { if (n) { op(wide, 0xc1, kind, reg(r)); b(n); } }  // 4 left, 5 right, 7 right with the sign
    void value(int r, uint64_t v) { if (!v) op(0, 0x33, r, reg(r)); else if (v <= 0xffffffff) { if (r > 7) b(0x41); b(0xb8 | (r & 7)); d(int32_t(v)); } else if (int64_t(int32_t(v)) == int64_t(v)) { op(1, 0xc7, 0, reg(r)); d(int32_t(v)); } else { b(0x48 | r >> 3); b(0xb8 | (r & 7)); q(v); } }
    uint8_t* jump(int cond = -1) { if (cond < 0) b(0xe9); else { b(0x0f); b(0x80 | cond); } d(0); return p - 4; }  // where its distance stands
    void call(const uint8_t* to) { b(0xe8); d(0); land(p - 4, to); }
    static void land(uint8_t* site, const uint8_t* to) { const int32_t v = int32_t(to - (site + 4)); std::memcpy(site, &v, 4); }
    void here(uint8_t* site) { land(site, p); }
};
}  // namespace

#define FIELD(f) mem(BX, int32_t(reinterpret_cast<const uint8_t*>(&f) - reinterpret_cast<const uint8_t*>(&x_[16])))

bool Cpu::may_run(uint8_t* p, size_t n, bool yes) {
    uint8_t* const from = code_all_ + size_t(p - code_all_) / 4096 * 4096; n += size_t(p - from);
#ifdef _WIN32
    DWORD old; return VirtualProtect(from, n, yes ? PAGE_EXECUTE_READ : PAGE_READWRITE, &old) && (!yes || FlushInstructionCache(GetCurrentProcess(), from, n));
#else
    return !mprotect(from, (n + 4095) / 4096 * 4096, yes ? PROT_READ | PROT_EXEC : PROT_READ | PROT_WRITE);
#endif
}
void Cpu::start_translating() {
#ifdef _WIN32
    code_all_ = static_cast<uint8_t*>(VirtualAlloc(nullptr, kRoom, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
    void* m = mmap(nullptr, kRoom, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); code_all_ = m == MAP_FAILED ? nullptr : static_cast<uint8_t*>(m);
#endif
    if (!code_all_) return;
    Writer c{code_all_ + kGoals}; const auto homes = [&](bool save) { for (int g = 0; g < 32; g++) if (kHome[g] >= 0) c.op(1, save ? 0x89 : 0x8b, kHome[g], mem(BX, (g - 16) * 8)); c.op(1, save ? 0x89 : 0x8b, BP, FIELD(left_)); };
    const int kept[8] = {BX, BP, SI, DI, R12, R13, R14, R15};
#ifdef _WIN32
    const int first = CX, second = DX;
#else
    const int first = DI, second = SI;
#endif
    // go_(x, code): 8 registers and the way back take 72 bytes; 40 more make the stack even and leave room for what Windows wants there
    for (int r : kept) { if (r > 7) c.b(0x41); c.b(0x50 | (r & 7)); }
    c.imm(5, 1, reg(SP), 40); c.load(BX, reg(first)); c.load(AX, reg(second)); homes(false); c.op(0, 0xff, 4, reg(AX));
    leave_ = c.p; homes(true); c.imm(0, 1, reg(SP), 40); for (int i = 7; i >= 0; i--) { if (kept[i] > 7) c.b(0x41); c.b(0x58 | (kept[i] & 7)); } c.b(0xc3);
    // step(this, the instruction in rax), the answer in eax and in the flags
    step_ = c.p; c.imm(5, 1, reg(SP), 40); homes(true); if (second != AX) c.load(second, reg(AX)); c.op(1, 0x8d, first, mem(BX, -int32_t(reinterpret_cast<uint8_t*>(&x_[16]) - reinterpret_cast<uint8_t*>(this))));
    c.value(AX, reinterpret_cast<uint64_t>(&Cpu::step)); c.op(0, 0xff, 2, reg(AX)); homes(false); c.imm(0, 1, reg(SP), 40); c.op(0, 0x85, AX, reg(AX)); c.b(0xc3);
    if (may_run(code_all_ + kGoals, size_t(c.p - code_all_) - kGoals, true)) go_ = reinterpret_cast<uint32_t (*)(void*, uint8_t*)>(code_all_ + kGoals);
    code_begin_ = code_at_ = c.p;
}
Cpu::~Cpu() {
#ifdef _WIN32
    if (code_all_) VirtualFree(code_all_, 0, MEM_RELEASE);
#else
    if (code_all_) munmap(code_all_, kRoom);
#endif
}

void Cpu::translate(Block* block) {
    if (!go_) { hot = 0; return; }
    if (size_t(code_all_ + kRoom - code_at_) < kMost + 4096 || size_t(code_all_ + kGoals - goals_) < 16) { forget(); return; }
    if (!may_run(code_at_, kMost, false)) { hot = 0; forget(); return; }
    Writer c{code_at_}; uint8_t* const start = c.p; const int32_t begin = int32_t(block->pa & 4095);
    struct Later { int kind; uint8_t *from, *back; int index; uint64_t* goal = nullptr; }; std::vector<Later> later;  // what stands behind the block: 0 through step() and back, else a Way to leave
    const auto leave = [&](int way, uint8_t* site, int index) { later.push_back({way, site, nullptr, index}); };
    // To the address in rax, if it is known; else kJump.
    const auto look = [&] {
        c.load(CX, reg(AX)); c.op(1, 0x33, CX, FIELD(mark_)); c.op(0, 0x8b, DX, reg(AX)); c.shift(4, 0, DX, 4); c.imm(4, 0, reg(DX), (kJumps - 1) * 32); static_assert(sizeof(Jump) == 32); c.op(1, 0x03, DX, FIELD(known_));
        c.op(1, 0x3b, CX, mem(DX, offsetof(Jump, tag))); leave(kJump, c.jump(NE_), 0); c.op(0, 0x8b, CX, FIELD(age_)); c.op(0, 0x3b, CX, mem(DX, offsetof(Jump, age))); leave(kJump, c.jump(NE_), 0);
        c.load(CX, mem(DX, offsetof(Jump, code))); c.op(1, 0x85, CX, reg(CX)); leave(kJump, c.jump(E_), 0); c.imm(4, 1, reg(AX), -4096); c.store(FIELD(page_), AX); c.op(0, 0xff, 4, reg(CX));
    };
    // To a place at a fixed distance from the page of this block.
    const auto on = [&](int64_t to, int way, int index) {
        if (to == begin) { Writer::land(c.jump(), start); return; }
        if (to >= 0 && to < 4096) { c.b(0xff); c.b(0x25); c.d(int32_t(goals_ - (c.p + 4))); uint64_t* g = reinterpret_cast<uint64_t*>(goals_); goals_ += 8; block->site[way == kTaken] = g; later.push_back({way, nullptr, nullptr, index, g}); return; }  // jmp [goal]
        c.load(AX, FIELD(page_)); c.imm(0, 1, reg(AX), int32_t(to)); look();
    };
    c.op(1, 0x85, BP, reg(BP)); leave(kOut, c.jump(S_), 0); c.imm(5, 1, reg(BP), int32_t(block->count));
    bool open = true;
    for (int i = 0; open; i++) {
        const Op& o = block->ops[i]; const int home = o.rd < 32 ? kHome[o.rd] : -1, to = home >= 0 ? home : AX; const int64_t here = begin + 2 * o.at; const bool same = o.rd == o.b && o.rd != o.a;  // same: the result would overwrite the second operand too early
        const auto done = [&](int r) { if (o.rd < 32) c.store(guest(o.rd), r); };
        const auto slowly = [&](uint8_t* site) { later.push_back({0, site, c.p, i}); };
        const auto by_step = [&] { c.value(AX, reinterpret_cast<uint64_t>(&o)); c.call(step_); leave(kFault, c.jump(NE_), i); };
        const auto three = [&](int code, bool wide, bool either) {  // rd = a op b
            int r = to, a = o.a, b = o.b; if (same && home >= 0) { if (either) std::swap(a, b); else r = AX; }
            c.load(r, guest(a)); c.op(wide, code, r, guest(b)); if (!wide) c.op(1, 0x63, r, reg(r)); done(r);
        };
        const auto with = [&](int kind) { c.load(to, guest(o.a)); if (o.imm) c.imm(kind, 1, reg(to), o.imm); done(to); };
        const auto shifted = [&](int kind, bool wide) { c.load(to, guest(o.a)); c.shift(kind, wide, to, o.imm); if (!wide) c.op(1, 0x63, to, reg(to)); done(to); };
        const auto shifted_by = [&](int kind, bool wide) { c.load(CX, guest(o.b)); c.load(to, guest(o.a)); c.op(wide, 0xd3, kind, reg(to)); if (!wide) c.op(1, 0x63, to, reg(to)); done(to); };
        const auto truth = [&](int cond) { c.op(0, 0x0f90 | cond, 0, reg(AX), 0, true); c.op(0, 0x0fb6, to, reg(AX), 0, true); done(to); };
        const auto compare = [&] { const Place a = guest(o.a); int r = a.reg; if (a.memory) { r = AX; c.load(AX, a); } c.op(1, 0x3b, r, guest(o.b)); };
        // The place of `bytes` bytes at a + imm into rax, by the table of pages for reading or writing. It lies in the memory of the guest whatever the address
        // is: only slow_load() and slow_store() write into the table, and only pages that lie in it as a whole; the sum wraps round as that of the guest does; and
        // what is compared is the whole number of the page together with the bits of a crooked address, so nothing reaches beyond the end of the page, and an
        // empty entry (kNone) equals nothing. Everything else goes to those two.
        const auto place = [&](int bytes, const Page* const& table) {
            const Place a = guest(o.a); if (a.memory) { c.load(AX, a); if (o.imm) c.imm(0, 1, reg(AX), o.imm); } else c.op(1, 0x8d, AX, mem(a.reg, o.imm));
            c.op(0, 0x8b, DX, reg(AX)); c.shift(5, 0, DX, 8); c.imm(4, 0, reg(DX), (kPages - 1) * 16); static_assert(sizeof(Page) == 16); c.op(1, 0x03, DX, FIELD(table));
            c.load(CX, reg(AX)); c.imm(4, 1, reg(CX), -4096 | (bytes - 1)); c.op(1, 0x3b, CX, mem(DX, offsetof(Page, tag))); uint8_t* s = c.jump(NE_); c.op(1, 0x03, AX, mem(DX, offsetof(Page, add))); return s;
        };
        const auto load = [&](int bytes, int wide, int code) { uint8_t* s = place(bytes, r_); c.op(wide, code, to, mem(AX, 0)); done(to); slowly(s); };
        const auto store = [&](int bytes) {
            uint8_t* s = place(bytes, w_); const Place v = guest(o.b); int r = v.reg; if (v.memory) { r = CX; c.load(CX, v); }
            c.op(bytes == 8, bytes == 1 ? 0x88 : 0x89, r, mem(AX, 0), bytes == 2 ? 0x66 : 0, bytes == 1); slowly(s);
        };
        // Floats: only while they are on, rounded to the nearest, and no NaN comes out; everything else by step().
        const auto number = [&](int n) { return FIELD(f_[n]); }; const auto upper = [&](int n) { Place m = number(n); m.at += 4; return m; };
        const auto floats = [&] { c.imm(7, 0, FIELD(floats_), 0); return c.jump(E_); };
        const auto compute = [&](int code, bool twice) {
            std::vector<uint8_t*> s{floats()}; const int kind = twice ? 0xf2 : 0xf3; if (!twice) for (int n : {o.a, o.b}) { c.imm(7, 0, upper(n), -1); s.push_back(c.jump(NE_)); }
            c.op(0, 0x0f10, 0, number(o.a), kind); c.op(0, code, 0, number(o.b), kind); c.op(0, 0x0f2e, 0, reg(0), twice ? 0x66 : 0); s.push_back(c.jump(P_)); c.op(0, 0x0f11, 0, number(o.rd), kind);
            if (!twice) { c.op(0, 0xc7, 0, upper(o.rd)); c.d(-1); }
            for (uint8_t* at : s) slowly(at);
        };
        switch (o.code) {
            case NOP: break;
            case LI: c.value(to, uint64_t(int64_t(o.imm))); done(to); break;
            case MV: c.load(to, guest(o.a)); done(to); break;
            case AUIPC: c.load(to, FIELD(page_)); { const int64_t v = here + o.imm; if (v == int32_t(v)) c.imm(0, 1, reg(to), int32_t(v)); else { c.value(CX, uint64_t(v)); c.op(1, 0x03, to, reg(CX)); } } done(to); break;
            case ADDI: { const Place a = guest(o.a); if (!a.memory) { c.op(1, 0x8d, to, mem(a.reg, o.imm)); done(to); } else with(0); break; }
            case XORI: with(6); break;
            case ORI: with(1); break;
            case ANDI: if (o.imm) with(4); else { c.value(to, 0); done(to); } break;
            case SLTI: c.imm(7, 1, guest(o.a), o.imm); truth(L_); break;
            case SLTIU: c.imm(7, 1, guest(o.a), o.imm); truth(B_); break;
            case SLLI: shifted(4, true); break;
            case SRLI: shifted(5, true); break;
            case SRAI: shifted(7, true); break;
            case SLLIW: shifted(4, false); break;
            case SRLIW: shifted(5, false); break;
            case SRAIW: shifted(7, false); break;
            case ADDIW: c.load(to, guest(o.a)); if (o.imm) c.imm(0, 0, reg(to), o.imm); c.op(1, 0x63, to, reg(to)); done(to); break;
            case ADD: three(0x03, true, true); break;
            case SUB: three(0x2b, true, false); break;
            case XOR: three(0x33, true, true); break;
            case OR: three(0x0b, true, true); break;
            case AND: three(0x23, true, true); break;
            case ADDW: three(0x03, false, true); break;
            case SUBW: three(0x2b, false, false); break;
            case MUL: three(0x0faf, true, true); break;
            case MULW: three(0x0faf, false, true); break;
            case MULH: case MULHU: c.load(AX, guest(o.a)); c.op(1, 0xf7, o.code == MULH ? 5 : 4, guest(o.b)); c.load(to, reg(DX)); done(to); break;
            case SLL: shifted_by(4, true); break;
            case SRL: shifted_by(5, true); break;
            case SRA: shifted_by(7, true); break;
            case SLLW: shifted_by(4, false); break;
            case SRLW: shifted_by(5, false); break;
            case SRAW: shifted_by(7, false); break;
            case SLT: compare(); truth(L_); break;
            case SLTU: compare(); truth(B_); break;
            case LB: load(1, 1, 0x0fbe); break;
            case LH: load(2, 1, 0x0fbf); break;
            case LW: load(4, 1, 0x63); break;
            case LD: load(8, 1, 0x8b); break;
            case LBU: load(1, 0, 0x0fb6); break;
            case LHU: load(2, 0, 0x0fb7); break;
            case LWU: load(4, 0, 0x8b); break;
            case SB: store(1); break;
            case SH: store(2); break;
            case SW: store(4); break;
            case SD: store(8); break;
            case FLD: case FLW: { uint8_t *f = floats(), *s = place(o.code == FLD ? 8 : 4, r_); c.op(o.code == FLD, 0x8b, AX, mem(AX, 0)); c.op(o.code == FLD, 0x89, AX, number(o.rd)); if (o.code == FLW) { c.op(0, 0xc7, 0, upper(o.rd)); c.d(-1); } slowly(f); slowly(s); break; }
            case FSD: case FSW: { uint8_t *f = floats(), *s = place(o.code == FSD ? 8 : 4, w_); c.op(o.code == FSD, 0x8b, CX, number(o.b)); c.op(o.code == FSD, 0x89, CX, mem(AX, 0)); slowly(f); slowly(s); break; }
            case FADDD: compute(0x0f58, true); break;
            case FSUBD: compute(0x0f5c, true); break;
            case FMULD: compute(0x0f59, true); break;
            case FADDS: compute(0x0f58, false); break;
            case FSUBS: compute(0x0f5c, false); break;
            case FMULS: compute(0x0f59, false); break;
            case FLOAT: {
                const uint32_t n = uint32_t(o.imm); const int f7 = int(n >> 25), f3 = int(n >> 12 & 7); if ((n & 127) != 0x53) { by_step(); break; }
                if (f7 == 13 && f3 == 7) { compute(0x0f5e, true); break; }
                if (f7 == 17 && f3 == 0 && o.a == o.b) { uint8_t* f = floats(); c.load(AX, number(o.a)); c.store(number(o.rd), AX); slowly(f); break; }  // a copy
                if (f7 == 121 && !f3 && !o.b) { uint8_t* f = floats(); c.load(AX, guest(o.a)); c.store(number(o.rd), AX); slowly(f); break; }
                if (f7 == 113 && !f3 && !o.b && o.rd) { uint8_t* f = floats(); c.load(to, number(o.a)); done(to); slowly(f); break; }
                if (f7 == 81 && f3 < 3 && o.rd) {  // equal as "not unequal" of numbers; less with the operands turned, which leaves out the case of no order
                    uint8_t* f = floats(); const int x = f3 == 2 ? o.a : o.b, y = f3 == 2 ? o.b : o.a; c.op(0, 0x0f10, 0, number(x), 0xf2); c.op(0, f3 == 2 ? 0x0f2e : 0x0f2f, 0, number(y), 0x66); uint8_t* s = c.jump(P_); truth(f3 == 2 ? E_ : f3 ? 7 : AE_); slowly(f); slowly(s); break;
                }
                if (f7 == 105 && (o.b == 0 || o.b == 2) && (f3 == 7 || f3 == 0)) { uint8_t* f = floats(); c.op(0, 0x0f57, 0, reg(0)); c.op(o.b == 2, 0x0f2a, 0, guest(o.a), 0xf2); c.op(0, 0x0f11, 0, number(o.rd), 0xf2); slowly(f); break; }
                by_step(); break;
            }
            case ATOMIC: case MULHSU: case DIV: case DIVU: case REM: case REMU: case DIVW: case DIVUW: case REMW: case REMUW: by_step(); break;
            case BEQ: case BNE: case BLT: case BGE: case BLTU: case BGEU: {
                static const int k[6] = {E_, NE_, L_, GE_, B_, AE_}; compare(); uint8_t* taken = c.jump(k[o.code - BEQ]); on(begin + 2 * block->ops[i + 1].at, kThrough, i + 1); c.here(taken); on(here + o.imm, kTaken, i); open = false; break;
            }
            case JAL: c.load(to, FIELD(page_)); c.imm(0, 1, reg(to), int32_t(here + o.b)); done(to); on(here + o.imm, kTaken, i); open = false; break;
            case J: on(here + o.imm, kTaken, i); open = false; break;
            case JALR: {
                c.load(AX, guest(o.a)); if (o.imm) c.imm(0, 1, reg(AX), o.imm); c.imm(4, 1, reg(AX), -2);
                if (o.rd < 32) { const int r = home >= 0 ? home : CX; c.load(r, FIELD(page_)); c.imm(0, 1, reg(r), int32_t(here + o.b)); done(r); }
                look(); open = false; break;
            }
            case NEXT: on(here, kThrough, i); open = false; break;
            default: leave(kInterpret, c.jump(), i); open = false; break;
        }
    }
    for (const Later& l : later) {
        if (l.goal) *l.goal = reinterpret_cast<uint64_t>(c.p); else c.here(l.from);
        if (!l.kind) { c.value(AX, reinterpret_cast<uint64_t>(&block->ops[l.index])); c.call(step_); Writer::land(c.jump(E_), l.back); }
        if (l.kind == kJump) c.store(FIELD(target_), AX);
        c.value(CX, reinterpret_cast<uint64_t>(block)); c.store(FIELD(now_), CX);
        if (!l.kind || l.kind == kFault) { if (l.index) { c.op(0, 0x81, 1, reg(AX)); c.d(l.index << 8); } } else c.value(AX, uint32_t(l.kind | l.index << 8));
        Writer::land(c.jump(), leave_);
    }
    if (!may_run(start, kMost, true)) { hot = 0; forget(); return; }
    code_at_ = c.p; block->code = start;
}
#else
void Cpu::start_translating() {}
void Cpu::translate(Block*) { hot = 0; }
Cpu::~Cpu() = default;
#endif
}  // namespace mk::vm
