// Weights under a RAM budget: matrices used by every token stay resident, experts are cached and streamed from SSD.
#pragma once
#include <atomic>
#include <memory>

#include "async_read.h"
#include "pack.h"

namespace mk {

struct Expert { QMat gate, up, down; };

class WeightStore {
public:
    struct Stats { uint64_t hits = 0, misses = 0, prefetched = 0, prefetch_used = 0, bytes_read = 0; double wait_s = 0; };

    // expert_ram: bytes for the expert cache. native_books: keep the compact codebook layout in RAM.
    WeightStore(const std::string& path, bool native_books, int io_threads);
    ~WeightStore();
    void init_cache(uint64_t expert_ram);

    QMat mat(const std::string& name) const;
    const float* vec(const std::string& name) const;
    uint64_t vec_len(const std::string& name) const { return dir.vecs.at(name).n; }

    // Pins the experts and starts loading the missing ones. Resident ones are moved to the front of ids.
    void acquire(int layer, int* ids, int n);
    const Expert& wait(int layer, int id);  // blocks until loaded
    void release(int layer, const int* ids, int n);
    void prefetch(int layer, const int* ids, int n);  // best effort, never blocks
    bool resident(int layer, int id) const { int s = where_[key(layer, id)]; if (s < 0) return false; s = slots_[s].state.load(std::memory_order_acquire); return s >= RAW && s <= READY; }
    void tick() { clock_ += 1; }  // once per token: ages the usage statistics

    // Fetches rows of the embedding / n-gram tables, dequantised.
    void read_rows(const PackRows& t, const File& f, const uint64_t* rows, int n, float* out, size_t stride) const;
    AsyncReader& io() { return io_; }
    const File& file() const { return buffered_; }
    const File& ngram_file() const { return ngram_; }

    int slots() const { return (int)nslots_; }
    uint64_t cache_bytes() const { return arena_.n; }
    uint64_t resident_bytes() const { return resident_bytes_; }
    Stats stats;
    PackDir dir;

private:
    // RAW: loaded in the compact layout, still to be expanded by whichever thread needs it first.
    enum State : int { FREE, LOADING, RAW, EXPANDING, READY, FAILED };
    struct Pool { uint64_t bytes; int first, count; };  // experts of the same size share slots
    struct Slot { std::atomic<int> state{FREE}; int key = -1; uint8_t* p = nullptr; int pins = 0; bool speculative = false; Expert e; };
    int key(int l, int id) const { return l * per_layer_ + id; }
    int find_victim(const Pool& pool, double max_score);
    int start_load(int k, bool urgent, double max_score);
    void bind(Slot& s, int layer, uint8_t* p) const;
    uint64_t loaded_bytes(int layer) const;
    void expand(Slot& s);
    double weight_now() const;

    File buffered_, direct_, ngram_;
    bool native_books_;
    std::vector<Buffer> hold_;
    std::map<std::string, const uint8_t*> mat_, vec_;
    uint64_t resident_bytes_ = 0;
    int per_layer_ = 0;
    std::vector<Pool> pools_;
    std::vector<int> pool_of_;  // by layer
    size_t nslots_ = 0;
    Buffer arena_;
    std::unique_ptr<Slot[]> slots_;
    std::vector<int> where_;      // expert -> slot or -1
    std::vector<double> score_;   // usage with exponential ageing
    double clock_ = 0;
    AsyncReader io_;
};

}  // namespace mk
