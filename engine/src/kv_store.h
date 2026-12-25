// Attention memory on SSD with a fixed-size cache in RAM. One block = 4 tokens of one layer = exactly 4096 bytes.
// Next to it lives one small record per block (index key before rotation, plus the scales of the 8-bit values).
#pragma once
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
    void put_records(int layer, int slot, const BlockRecord* r, int n);
    void get_records(int layer, int slot, BlockRecord* r, int n) const;
    void sync();
    size_t ram_blocks() const { return entries_.size(); }
    bool on_disk() const { return file_.is_open(); }
    Stats stats;

private:
    struct Entry { int64_t key = -1; int pins = 0; bool used = false; };
    int64_t key(int layer, int slot) const { return int64_t(layer) * slots_ + slot; }
    uint64_t offset(int64_t key) const;
    uint64_t record_offset(int layer, int slot) const { return (uint64_t(slot / 1024) * layers_ + layer) * 1024 * sizeof(BlockRecord) + uint64_t(slot % 1024) * sizeof(BlockRecord); }
    int take(int64_t key);
    int layers_, slots_;
    Buffer ram_, rec_ram_;
    std::vector<Entry> entries_;
    std::vector<int32_t> where_;
    size_t hand_ = 0;
    File file_, read_, rec_;
    Buffer staging_;  // for runs of neighbouring blocks
    AsyncReader io_;
};

}  // namespace mk
