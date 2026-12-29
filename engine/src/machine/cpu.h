// The processor of the virtual PC: RV64GC with the modes M, S and U and Sv39. It runs blocks of decoded instructions; addresses go through
// tables of pages known already, so that most instructions cost a few cycles of the host. Blocks that run often become code of the host (translate.cpp)
// where that is x86-64 and the system allows it.
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace mk::vm {

struct Bus {  // everything that is no RAM. False: nothing lies there
    virtual ~Bus() = default;
    virtual bool load(uint64_t at, int bytes, uint64_t& v) = 0;
    virtual bool store(uint64_t at, int bytes, uint64_t v) = 0;
};

constexpr uint64_t kRam = 0x80000000;
enum Mode : int { U = 0, S = 1, M = 3 };
enum Interrupt : uint64_t { SSIP = 1 << 1, MSIP = 1 << 3, STIP = 1 << 5, MTIP = 1 << 7, SEIP = 1 << 9, MEIP = 1 << 11 };

class Cpu {
public:
    Cpu(uint8_t* ram, uint64_t bytes, Bus& bus);
    ~Cpu();
    // About n instructions, less when something wants to be looked at: an interrupt, a wait, a stop.
    void run(int64_t n);
    void soon() { retired -= uint64_t(left_); left_ = 0; }  // ends run() after this block; only from within
    bool waits() const { return waits_; }            // for an interrupt
    bool wanted() const { return ip & ie; }          // there is one
    void raise(uint64_t bits, bool on) { ip = on ? ip | bits : ip & ~bits; }
    void wrote(uint64_t at, uint64_t bytes);         // by a device, into RAM: instructions there are read anew
    void fence() { flush(0, true); }                 // the tables of addresses in RAM may have changed
    void forget();                                   // all that was derived from the state, after it was loaded
    template <class F> void state(F&& f) {           // everything that makes up the processor, for a snapshot
        f(x_, sizeof(uint64_t) * 32); f(f_, sizeof f_); for (uint64_t* p : {&pc, &ip, &ie, &status_, &tvec_[0], &tvec_[1], &scratch_[0], &scratch_[1], &epc_[0], &epc_[1], &cause_[0], &cause_[1], &tval_[0], &tval_[1], &counters_[0], &counters_[1], &medeleg, &mideleg, &satp_, &envcfg_, &retired, &held_}) f(p, sizeof *p);
        f(&flags_, sizeof flags_); f(&frm_, sizeof frm_); f(&mode, sizeof mode); f(&waits_, sizeof waits_);
    }

    uint64_t& x(int i) { return x_[i]; }
    uint64_t pc = kRam, ip = 0, ie = 0, medeleg = 0, mideleg = 0, retired = 0;
    int mode = M;
    std::function<void()> firmware;                  // answers calls from S mode instead of a program in M mode, if there is one
    std::function<uint64_t()> clock;                 // the register `time`
    uint64_t hart = 0;
    uint32_t hot = 32;                               // so often a block runs before it is translated; 0: never. It becomes 0 where the system allows no code of our own

private:
    struct Op { uint16_t code; uint8_t rd, a, b, at; int32_t imm; };  // at: distance from the start of the block in halves of a word
    struct Block { uint64_t pa, pa2; uint32_t made, made2, count, runs; Op* ops; Block* to[2]; uint8_t *code; uint64_t* site[2]; };  // code: translated; site: where its jumps to the blocks `to` read their goal
    struct Page { uint64_t tag, add; };              // the host's address of an address of the guest is it + add
    struct Jump { uint64_t tag; uint32_t age; Block* b; uint8_t* code; };
    enum Way { kOut = 1, kThrough, kTaken, kInterpret, kFault, kAfter, kIllegalOp, kJump };  // how a translated block came to its end
    static constexpr int kPages = 512, kJumps = 16384, kBlocks = 1 << 20, kLongest = 64;
    static constexpr uint64_t kNone = 1 << 11;       // a tag that no address has: what is compared keeps the page and the last three bits, never this one

    bool walk(uint64_t va, int access, int mode, uint64_t& pa);  // access: 0 read, 1 write, 2 execute
    bool slow_load(uint64_t va, int bytes, uint64_t& v);
    bool slow_store(uint64_t va, int bytes, uint64_t v);
    template <class T> bool slow_or_not(uint64_t va, T t);
    uint8_t* atomic_place(uint64_t va, int bytes, bool write, uint64_t& pa);
    bool atomic(const Op& o);
    bool csr(const Op& o);
    bool read_csr(int n, uint64_t& v); bool write_csr(int n, uint64_t v);
    bool floating(const Op& o);
    bool fault(uint64_t cause, uint64_t value) { why_ = cause; value_ = value; return false; }
    void trap(uint64_t cause, uint64_t value);
    void interrupt();
    void leave(int from);                            // SRET, MRET
    Block* find(uint64_t pc);                        // null: a fault
    Op decode(uint32_t i, int at) const;
    void translate(Block* b); void start_translating(); bool may_run(uint8_t* p, size_t n, bool yes);
    static int step(Cpu* c, const Op* o);            // one instruction that is no jump: 0 or a Way
    static uint32_t expand(uint32_t half);
    void now_code(uint64_t page); void renew(uint64_t page);
    void flush(uint64_t va, bool all); void forget_jumps(); void views();
    int data_mode() const { return mode == M && (status_ >> 17 & 1) ? int(status_ >> 11 & 3) : mode; }

    uint64_t x_[33] = {}, f_[32] = {};               // x_[32]: where results for x0 go
    uint8_t* const ram_; const uint64_t size_; Bus& bus_;
    uint64_t status_ = 0, tvec_[2] = {}, scratch_[2] = {}, epc_[2] = {}, cause_[2] = {}, tval_[2] = {}, counters_[2] = {}, satp_ = 0, envcfg_ = 0, held_ = ~0ull;  // [0] of M, [1] of S; held_: what LR reserved
    uint32_t flags_ = 0, frm_ = 0; bool waits_ = false, left_block_ = false, large_ = false;  // large_: a page of the guest's programs larger than 4 KB is known
    int64_t left_ = 0; uint64_t why_ = 0, value_ = 0;
    // Pages known by view: U, S, S that may use pages of U, no translation. For reading, writing, executing.
    std::unique_ptr<Page[]> pages_; Page *r_ = nullptr, *w_ = nullptr; int view_ = 0; std::unique_ptr<Jump[]> jumps_; uint32_t age_ = 1;
    uint64_t ran_[1024] = {};                        // which pages the table of jumps may know, by the lower 16 bits of their number
    std::vector<Block*> blocks_; std::vector<uint32_t> made_; std::vector<uint64_t> code_;  // by page of RAM: how often its blocks were dropped, and which 64ths of it are instructions
    // What translated blocks use: the page of the block, where a jump goes, whether floats are on and rounded to the nearest, what belongs to `tag` in this mode.
    uint64_t page_ = 0, target_ = 0, mark_ = 0; Block* now_ = nullptr; uint32_t floats_ = 0; Jump* known_ = nullptr;
    uint8_t *code_all_ = nullptr, *code_at_ = nullptr, *code_begin_ = nullptr, *goals_ = nullptr, *step_ = nullptr, *leave_ = nullptr; uint32_t (*go_)(void* x, uint8_t* code) = nullptr;
    std::vector<std::unique_ptr<uint8_t[]>> store_; size_t shelf_ = 0, used_ = 0; void* room(size_t n);
};

void tell_faults();  // from now on a fault of this program itself ends it with a line on the standard error and the code 3

}  // namespace mk::vm
