// Weights under a RAM budget. Matrices that every token uses stay in RAM as far as they fit; the layers that do not are read from
// SSD on every pass, a step ahead of the computation. Experts are cached.
#pragma once
#include <atomic>
#include <deque>
#include <memory>
#include <set>

#include "async_read.h"
#include "gpu.h"
#include "pack.h"

namespace mk {

struct Expert { QMat gate, up, down; };

class WeightStore {
public:
    struct Stats { uint64_t there = 0, moved = 0, hits = 0, misses = 0, prefetched = 0, prefetch_used = 0, bytes_read = 0; double wait_s = 0; };

    // Only reads the directory. compact_below: see Kernels.
    WeightStore(const std::string& path, float compact_below, int io_threads);
    WeightStore(PackDir d, float compact_below);  // without a file: every weight is zero. Shows whether a model with this directory could run
    ~WeightStore();
    // Loads the weights of the first `layers` layers and everything outside the layers. ram: for all weights, experts included.
    // lend: how much borrow() must be able to give; without experts that much stays free.
    void load(uint64_t ram, int layers, uint64_t lend = 0, uint64_t cache = ~uint64_t(0));
    // Before load(): puts the matrices that the graphics card knows and has room for there, those outside the layers first.
    void fill_card(Gpu& card, int layers);
    // After load(): the rest of the card's memory holds experts, each either there or in RAM. offer(): those that were just computed go over
    // while there are free places. exchange(): after that the most used ones in RAM and the least used ones there change places.
    void open_card(Gpu& card);
    int card_place(int layer, int id) const { const int s = there_.empty() ? -1 : there_[key(layer, id)]; return s < 0 ? -1 : card_slots_[s].place; }
    void used_there(int layer, const int* ids, int n);
    void offer(int layer, const int* ids, int n);  // when nothing uses them any more, and nothing is under way on the card
    void exchange();  // between passes
    Expert shape(int layer) const { Slot s; bind(s, layer, nullptr); return s.e; }  // `data` is where the parts are in a slot, counted from 0
    int card_slots() const { return (int)card_slots_.size(); }
    bool on_card(int layer) const { return on_card_.count(layer) != 0; }  // all that fill_card() can put there

    QMat mat(const std::string& name) const;  // of a streamed layer only filled between use(layer) and the next use()
    // Every pass calls this for the layers from the first to the last, each before it is computed. Blocks until it is there.
    void use(int layer);
    const float* vec(const std::string& name) const;
    std::vector<float> read_vec(const std::string& name) const;  // needs no load()
    uint64_t vec_len(const std::string& name) const { return dir.vecs.at(name).n; }

    // Pins the experts and asks for the missing ones, which send() lets go. Resident ones are moved to the front of ids.
    void acquire(int layer, int* ids, int n);
    void send() { io_.flush(); }
    const Expert& wait(int layer, int id);  // blocks until loaded
    void release(int layer, const int* ids, int n);
    void prefetch(int layer, const int* ids, int n);  // best effort, never blocks; the most important first
    double missing(int layer) const { return missing_[layer]; }  // how many experts a pass finds missing lately
    bool resident(int layer, int id) const { int s = where_[key(layer, id)]; if (s < 0) return false; s = slots_[s].state.load(std::memory_order_acquire); return s >= RAW && s <= READY; }
    // Lends memory of the expert cache as work space until give_back(): neighbouring slots with the least useful experts are emptied.
    // Null if there are none to spare; `bytes` becomes what was given.
    uint8_t* borrow(size_t& bytes);
    void give_back();
    // Memory that others will need only later holds experts until then: move_in() returns the slots put there, in the order of their
    // addresses. move_out() empties one of them; an expert that is worth more than another one takes its place. Only between the uses
    // of experts, on the thread that runs the pass. over: the memory goes away, whatever a broken pass has left behind.
    std::vector<int> move_in(uint8_t* p, uint64_t bytes);
    void move_out(int slot, bool over);
    int guests() const { int n = 0; for (auto& p : pools_) n += (int)p.guests.size(); return n; }
    const uint8_t* slot_memory(int slot) const { return slots_[slot].p; }
    void tick();  // once per token: ages the usage statistics
    void new_subject();  // what was used so far says little about what comes now

    // Fetches rows of the embedding / n-gram tables, dequantised.
    void read_rows(const PackRows& t, const File& f, const uint64_t* rows, int n, float* out, size_t stride) const;
    AsyncReader& io() { return io_; }
    const File& file() const { return buffered_; }
    uint64_t mark() { return mark_ ? mark_ : mark_ = pack_mark(buffered_); }  // see there
    const File& ngram_file() const { return ngram_; }

    int experts() const { return per_layer_; }  // of one layer
    int slots() const { return (int)nslots_; }
    int slots_for(int layer) const { const auto& p = pools_[pool_of_[layer]]; return p.count - p.lent; }  // how many experts of a layer can be held at once
    int streamed() const { return (int)stream_.size(); }  // layers read on every pass
    uint64_t streamed_bytes() const { uint64_t n = 0; for (auto& s : stream_) n += s.bytes; return n; }
    uint64_t cache_bytes() const { return arena_.n; }
    uint64_t card_bytes() const { return card_bytes_; }  // on the graphics card
    uint64_t resident_bytes() const { return resident_bytes_; }
    struct Need { uint64_t least = 0, whole = 0; };  // RAM for the weights: without which load() fails, and with which nothing is read from the SSD while computing
    Need need() const { return need_; }
    bool asked(const std::string& name) const { return asked_.count(name) != 0; }  // whether the model has looked at this matrix or vector
    Stats stats;
    PackDir dir;

private:
    // RAW: loaded in the compact layout, still to be expanded by whichever thread needs it first.
    enum State : int { FREE, LOADING, RAW, EXPANDING, READY, FAILED };
    struct Pool { uint64_t bytes; int first, count, few = 0, lent = 0; std::vector<int> guests = {}; };  // experts of the same size share slots; few: how many borrow() leaves; guests: more slots, from move_in()
    struct Slot { std::atomic<int> state{FREE}; int key = -1; uint8_t* p = nullptr; int pins = 0; bool speculative = false; Expert e; };
    struct Streamed { int layer; uint64_t off, bytes; int place; };  // place: which of the kPlaces buffers it is read into
    struct Place { uint8_t* p = nullptr; int64_t turn = -1; std::vector<std::atomic<int>> got; };  // turn: which use it was read for
    static constexpr int kPlaces = 2;
    uint64_t least_cache(int layers, uint64_t lend) const;
    void init_cache(uint64_t ram, int layers);
    void read_ahead();
    void settle(Place& p);
    void restart(int64_t turn);  // forgets what has been read ahead
    void meet(int layer);
    int key(int l, int id) const { return l * per_layer_ + id; }
    void find_victims(int layer, int n, double max_score, std::vector<int>& out);
    void start_load(int k, int s, bool urgent);
    void bind(Slot& s, int layer, uint8_t* p) const;
    uint64_t loaded_bytes(int layer) const;
    const RingTable* ring(const PackMat& m) const { return ring_layout(m.fmt) ? &dir.rings[m.lut] : nullptr; }
    Fmt held(Fmt f) const { return compact_ && (f != Fmt::X2 || compact_below_ >= 1) ? f : expanded(f); }  // in RAM. X2 is slow without a fast lookup
    bool as_stored(int layer) const { for (auto& p : dir.experts[layer].part) if (held(p.fmt) != p.fmt) return false; return true; }
    void expand(Slot& s);
    double worth(int key) const;

    File buffered_, direct_, ngram_;
    float compact_below_; bool compact_ = false;  // experts keep their codebook layouts
    bool hollow_ = false; Need need_; mutable std::set<std::string> asked_{"ring.tables"};
    uint64_t mark_ = 0;  // 0: not worked out yet
    Buffer hold_;
    std::map<std::string, const uint8_t*> mat_, vec_;
    uint64_t resident_bytes_ = 0, card_bytes_ = 0; std::map<std::string, int> card_; std::set<int> on_card_;  // numbers there; layers
    std::vector<Streamed> stream_; Place place_[kPlaces];
    int64_t turn_ = 0, ahead_ = 0;  // uses of streamed layers so far, counting over all passes, and up to where they are being read
    bool in_use_ = false;           // the layer of turn_ is being computed
    int per_layer_ = 0;
    std::vector<Pool> pools_;
    std::vector<int> pool_of_;  // by layer
    std::vector<int> lent_;     // slots
    size_t nslots_ = 0;
    Buffer arena_;
    std::deque<Slot> slots_; std::vector<int> unused_;  // unused_: left by move_out()
    std::vector<int> where_;      // expert -> slot or -1
    struct Uses { double lately = 0, often = 0; };
    std::vector<Uses> uses_; Uses now_{1, 1};  // sums over the uses, fading with every token: instead of them the weight of a new use grows
    std::vector<double> missing_;  // by layer
    struct CardSlot { int key = -1, place = -1; }; struct CardPool { int first = 0, count = 0, used = 0; };
    Gpu* gpu_ = nullptr; std::vector<CardSlot> card_slots_; std::vector<CardPool> card_pools_; std::vector<int> there_;  // card_pools_: as pools_; there_: expert -> card slot or -1
    std::vector<char> old_;        // by layer: its uses are still those of another subject
    AsyncReader io_;
};

}  // namespace mk
