// Attention memory on SSD with a fixed-size cache in RAM. One block = 4 tokens of one layer = exactly 4096 bytes.
// Next to it lives one small record per block (index key before rotation, plus the scales of the 8-bit values).
#pragma once
#include <deque>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

#include "async_read.h"
#include "sealed.h"

namespace mk {

// sum: the checksum of the block, own: that of all before it. The files have no seals, and noise in one would be computed with unnoticed.
struct BlockRecord { int8_t key[128]; uint16_t key_scale, scale[16], unused; uint32_t sum, own; };
constexpr size_t kOlderRecord = 164;  // the older form ends before the checksums
static_assert(sizeof(BlockRecord) == kOlderRecord + 8);
uint32_t short_sum(const void* p, size_t n);
// What a conversation remembers, or what came of it, cannot be right. Reading the conversation again helps if a file was damaged.
struct Spoiled : std::runtime_error { using std::runtime_error::runtime_error; };

class KvStore {
public:
    static constexpr int kBlock = 4096, kExtent = 64, kOlderExtent = 1024;  // blocks of one layer that lie next to each other in the files; files of the older form keep theirs
    struct Stats { uint64_t hits = 0, misses = 0, reads = 0; double wait_s = 0; };

    // `path` is a prefix for the files, which only v opens. Empty: nothing is written and ram_blocks must cover layers * slots.
    KvStore(int layers, int slots, size_t ram_blocks, const std::string& path, const Vault& v, int io_threads);

    int8_t* create(int layer, int slot);  // a new block, held in RAM until finish() or discard()
    int8_t* reopen(int layer, int slot);  // an existing block, to continue filling it
    const int8_t* held(int layer, int slot) const { return ram_.as<int8_t>() + size_t(where_[key(layer, slot)]) * kBlock; }  // one that is in RAM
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
    void get_record(int layer, int slot, BlockRecord& r) const;
    // All layers at once, in the order of the file: extent which * layers + layer has the places [which * extent(), (which + 1) * extent()). What was never written is zero.
    void get_extents(int from, int n, std::vector<uint8_t>& b) const;                 // as they are on disk
    void open_extent(int from, int x, const std::vector<uint8_t>& b, BlockRecord* r) const;  // then decrypts the x-th of them, on any thread
    // Checksums, which only files have. The older form has none, and conversations that began with it keep it.
    uint32_t sum(int layer, int slot);                               // of a block in RAM that is complete, for its record
    bool trust(int layer, int slot, const BlockRecord& r);           // false: the record is not what was written. From then on the block is compared with it whenever it is read
    bool checked() const { return record_ == sizeof(BlockRecord); }
    void unchecked() { record_ = kOlderRecord; }
    void sync();
    // A slot that gets new contents moves to another place in the files, the one given up longest ago. So the old block stays there
    // for a while, and with it what was saved earlier can still be used. Slots move when the conversation has `len` tokens; returns
    // how many tokens a state needs to have in order to stay usable.
    int64_t move(const std::vector<int>& slots, int64_t len);
    int place(int slot) const { return place_.empty() ? slot : place_[slot]; }
    struct Spare { int64_t place, since; };
    int extent() const { return extent_; }
    void older_order() { extent_ = kOlderExtent; }
    template <class F> void save_places(F& o) const { o.one(extent_); o.vec(place_); o.vec(spare_); }
    template <class F> void load_places(F& i) { i.same(extent_); i.vec(place_); i.vec(spare_); set_places(); }
    // `claim` will be called with the end of the RAM needed so far each time before more of it is used, always on the thread that runs
    // the pass, and with the end of all and `over` when it goes.
    void lend(std::function<void(const uint8_t* end, bool over)> claim) { claim_ = std::move(claim); }
    uint8_t* ram() const { return ram_.p; }
    size_t ram_bytes() const { return ram_.n; }
    ~KvStore() { for (size_t i = 0; i < asked_; i++) io_.wait(done_[i], 0); if (claim_) claim_(ram_.p + ram_.n, true); }
    size_t ram_blocks() const { return entries_.size(); }
    bool on_disk() const { return file_.is_open(); }
    bool holds(int layer, int slot) const { return !on_disk() || file_.size() >= offset(key(layer, slot)) + kBlock; }  // the file goes as far as this block
    Stats stats;

private:
    struct Entry { int64_t key = -1; int pins = 0; bool used = false, late = false; int run = 0; };
    int64_t key(int layer, int slot) const { return int64_t(layer) * slots_ + slot; }
    uint64_t offset(int64_t key) const { return block(int(key / slots_), int(key % slots_)) * kBlock; }
    uint64_t block(int layer, int slot) const { const int p = place(slot); return (uint64_t(p / extent_) * layers_ + layer) * extent_ + p % extent_; }  // its number in the files
    void set_places();
    int take(int64_t key);
    int layers_, slots_, extent_ = kExtent;
    Buffer ram_, rec_ram_;
    std::vector<Entry> entries_;
    std::vector<int32_t> where_, place_;  // place_: empty until the first slot moves
    std::vector<uint32_t> sums_; size_t record_ = sizeof(BlockRecord);
    std::vector<Spare> spare_;            // places without a slot, given up longest ago first
    size_t hand_ = 0, high_ = 0;  // high_: entries that have been in use
    std::function<void(const uint8_t*, bool)> claim_;
    File file_, read_, rec_; Units kv_units_, rec_units_;
    Buffer staging_;  // for runs of neighbouring blocks
    struct Run { int from, n; uint8_t* at; };
    std::vector<int> miss_; std::vector<Run> runs_; std::deque<std::atomic<int>> done_; size_t asked_ = 0, early_ = 0; bool open_ = false;  // reads under way; the first early_ were only expected
    bool land(size_t run);
    void ask();
    AsyncReader io_;
};

}  // namespace mk
