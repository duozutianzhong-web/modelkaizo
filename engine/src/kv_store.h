// Attention memory on SSD with a fixed-size cache in RAM. One block = 4 tokens of one layer = exactly 4096 bytes.
// Next to it lives one small record per block (index key before rotation, plus the scales of the 8-bit values).
#pragma once
#include <deque>
#include <functional>
#include <string>
#include <vector>

#include "async_read.h"

namespace mk {

struct BlockRecord { int8_t key[128]; uint16_t key_scale, scale[16], unused; };  // 164 bytes
static_assert(sizeof(BlockRecord) == 164);

class KvStore {
public:
    static constexpr int kBlock = 4096;
    struct Stats { uint64_t hits = 0, misses = 0, reads = 0; double wait_s = 0; };

    // `path` is a prefix for the files. Empty: nothing is written and ram_blocks must cover layers * slots.
    KvStore(int layers, int slots, size_t ram_blocks, const std::string& path, int io_threads);

    int8_t* create(int layer, int slot);  // a new block, held in RAM until finish() or discard()
    int8_t* reopen(int layer, int slot);  // an existing block, to continue filling it
    void finish(int layer, const int* slots, int n);  // writes blocks out; the cache may then reuse their RAM
    void write(int layer, int slot);                  // writes a block that stays open
    void discard(int layer, int slot);
    // Holds blocks in RAM, reading the missing ones; ptr[slot] receives their address.
    void pin(int layer, const int* slots, int n, const int8_t** ptr);
    void unpin(int layer, const int* slots, int n);
    // The same in steps, so that computing goes on meanwhile: start() returns true if some blocks have to be read, late()
    // tells which. Then submit() once, await() for each block before its use, on any thread, and finish_reads() at the end.
    // expect() may come first: blocks that will probably be needed; their reads begin at once.
    void expect(int layer, const int* slots, int n);
    bool start(int layer, const int* slots, int n, const int8_t** ptr, bool at_once = true);  // at_once: submit() sends every read
    bool late(int layer, int slot) const { const int w = where_[key(layer, slot)]; return w >= 0 && entries_[w].late; }
    void submit() { if (!open_) return; open_ = false; ask(); }
    bool reading() const { return !runs_.empty(); }
    void await(int layer, int slot);
    void finish_reads();
    void put_records(int layer, int slot, const BlockRecord* r, int n);
    void get_records(int layer, int slot, BlockRecord* r, int n) const;
    void sync();
    // `claim` will be called with the end of the RAM needed so far each time before more of it is used, always on the thread that runs
    // the pass, and with the end of all and `over` when it goes.
    void lend(std::function<void(const uint8_t* end, bool over)> claim) { claim_ = std::move(claim); }
    uint8_t* ram() const { return ram_.p; }
    size_t ram_bytes() const { return ram_.n; }
    ~KvStore() { if (claim_) claim_(ram_.p + ram_.n, true); }
    size_t ram_blocks() const { return entries_.size(); }
    bool on_disk() const { return file_.is_open(); }
    bool holds(int layer, int slot) const { return !on_disk() || file_.size() >= offset(key(layer, slot)) + kBlock; }  // the file goes as far as this block
    Stats stats;

private:
    struct Entry { int64_t key = -1; int pins = 0; bool used = false, late = false; int run = 0; };
    int64_t key(int layer, int slot) const { return int64_t(layer) * slots_ + slot; }
    uint64_t offset(int64_t key) const;
    uint64_t record_offset(int layer, int slot) const { return (uint64_t(slot / 1024) * layers_ + layer) * 1024 * sizeof(BlockRecord) + uint64_t(slot % 1024) * sizeof(BlockRecord); }
    int take(int64_t key);
    int layers_, slots_;
    Buffer ram_, rec_ram_;
    std::vector<Entry> entries_;
    std::vector<int32_t> where_;
    size_t hand_ = 0, high_ = 0;  // high_: entries that have been in use
    std::function<void(const uint8_t*, bool)> claim_;
    File file_, read_, rec_;
    Buffer staging_;  // for runs of neighbouring blocks
    struct Run { int from, n; uint8_t* at; };
    std::vector<int> miss_; std::vector<Run> runs_; std::deque<std::atomic<int>> done_; size_t asked_ = 0, early_ = 0; bool open_ = false;  // reads under way; the first early_ were only expected
    bool land(size_t run);
    void ask();
    AsyncReader io_;
};

}  // namespace mk
