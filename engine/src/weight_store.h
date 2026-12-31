// Weights under a RAM budget. Matrices that every token uses stay in RAM as far as they fit; the layers that do not are read from
// SSD on every pass, a step ahead of the computation. Experts are cached.
#pragma once
#include <atomic>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <set>

#include "async_read.h"
#include "gpu.h"
#include "pack.h"

namespace mk {

struct Expert { QMat gate, up, down; };

class WeightStore {
public:
    struct Stats { uint64_t hits = 0, misses = 0, prefetched = 0, prefetch_used = 0, bytes_read = 0, lying = 0; double wait_s = 0; };

    // Only reads the directory. compact_below: see Kernels.
    WeightStore(const std::string& path, float compact_below, int io_threads, uint64_t spare = 0);  // spare: so many bytes of what is read again the system may keep in free memory, see from()
    WeightStore(PackDir d, float compact_below);  // without a file: every weight is zero. Shows whether a model with this directory could run
    ~WeightStore();
    // Loads the weights of the first `layers` layers and everything outside the layers. ram: for all weights, experts included.
    // lend: how much borrow() must be able to give; without experts that much stays free.
    void load(uint64_t ram, int layers, uint64_t lend = 0, uint64_t cache = ~uint64_t(0), Gpu* card = nullptr, const std::vector<uint64_t>& beside = {});  // card: takes what it knows and has room for, the head first; beside: bytes it needs besides for anything at all, then for each layer

    // What does not fit on the card can still be computed there: layers that lie in RAM and come to it for their turn, while it computes others and the processor computes the rest.
    struct Paces { double card = 0, bus = 0, here = 0, disk = 0; };  // seconds a byte takes in a pass of few tokens: on the card, on its way there, on the processor, from the SSD
    struct Carry { int layers = 0; Paces paces; std::function<uint64_t(uint64_t)> room; uint64_t own = ~uint64_t(0); };  // layers: so many, -1: as many as are worth it; room: RAM for weights if there are so many bytes of them; own: at most so many of those that come, which the card fetches out of our own memory only
    enum Side : char { HERE, THERE, COMES };
    static std::vector<Side> shares(const std::vector<uint64_t>& bytes, const std::vector<uint64_t>& beside, uint64_t free, const Carry& carry);  // of layers with these matrices, which need so much besides on the card; empty: none comes
    void fill_card(Gpu& card, int layers, const std::vector<uint64_t>& beside, const Carry& carry);  // load() does it, unless it is done already
    const std::vector<int>& carried() const { return carried_; }  // these come, an even number
    std::pair<uint8_t*, uint64_t> weights() const { return {hold_.p, resident_bytes_ + kSeen}; }  // where they lie
    double read(uint64_t off, uint8_t* to, uint64_t bytes);  // seconds, as streamed layers are read. to: aligned to kPage, and whole pages
    uint64_t here(int layers) const;  // RAM for all of these weights that are not on the card, without experts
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
    // For experts that also lie elsewhere, see gpu_experts.h: they come from here as they are in the file, and leave the cache first.
    bool hold(int layer, int id);  // pins it if it is in the cache in that form, or on its way there. release() as after acquire()
    std::vector<int> take(int layer, std::vector<int> ids);  // reads those that hold() does not have into the cache, as far as there is room, and pins them; returns which. send(), release()
    const uint8_t* stored(int layer, int id);  // of one that is held; blocks until loaded
    void settle(int layer, int id) { io_.wait(slots_[where_[key(layer, id)]].state, LOADING); }  // until its read has ended, well or not
    void fetch(int layer, int id, uint8_t* to, std::atomic<int>* state);  // reads it past the cache, once send() lets it go: state becomes 1, or 2 if that fails. to: aligned to kPage
    bool reads_to(uint8_t* page) const;  // whether fetch() can write there: the system may refuse memory that belongs to a driver
    void elsewhere(int layer, int id, bool yes);
    // What leaves the other place and has no copy here can come back instead of being read again. expect() keeps those of `some` that are worth more than what lies here,
    // at most `most` of them, and gives each a slot, pinned and on its way until arrived(). Bytes that are not whole are never seen: the slot is empty then.
    struct Return { int layer, id; uint8_t* to = nullptr; };  // to: as in the file
    void expect(std::vector<Return>& some, int now, size_t most);
    void arrived(const Return& r, bool whole);
    void used(int layer, const int* ids, int n);  // counts as acquire() does
    // Lends memory of the expert cache as work space until give_back(): neighbouring slots with the least useful experts are emptied.
    // Null if there are none to spare; `bytes` becomes what was given.
    uint8_t* borrow(size_t& bytes);
    void give_back();
    // Empties about so much of the cache and gives its RAM back to the system, until take_back(): room for something that is needed for a short
    // time beside all else. Gives less if there is not that much to spare. Between passes only.
    void set_aside(uint64_t bytes);
    void take_back();
    // For another program that runs within our limit: from now on this one holds so much less, until make_room(0). Called on any thread, also while
    // the model computes; returns once that is so, with how much it could be. What lay there is read again whenever a pass needs it.
    uint64_t make_room(uint64_t bytes);
    // Whoever uses the cache or the weights holds one of these for as long as he does. pass(): nothing is in use yet, so that it can do what make_room() asks for.
    using Busy = std::unique_lock<std::recursive_mutex>;
    Busy pass() { Busy l(busy_); follow(); return l; }
    Busy busy() { return Busy(busy_); }
    // Memory that others will need only later holds experts until then: move_in() returns the slots put there, in the order of their
    // addresses. move_out() empties one of them; an expert that is worth more than another one takes its place. Only between the uses
    // of experts, on the thread that runs the pass. over: the memory goes away, whatever a broken pass has left behind.
    std::vector<int> move_in(uint8_t* p, uint64_t bytes);
    void move_out(int slot, bool over);
    int guests() const { int n = 0; for (auto& p : pools_) n += (int)p.guests.size(); return n; }
    const uint8_t* slot_memory(int slot) const { return slots_[slot].p; }
    void tick();  // once per token: ages the usage statistics
    double worth(int layer, int id, int now) const { return worth(key(layer, id)) * near(layer, now); }  // how much an expert deserves its place, here or on the card, when layer `now` needs one
    void new_subject();  // what was used so far says little about what comes now

    // Fetches rows of the embedding / n-gram tables, dequantised.
    void read_rows(const PackRows& t, const File& f, const uint64_t* rows, int n, float* out, size_t stride) const;
    AsyncReader& io() { return io_; }
    const File& file() const { return buffered_; }
    uint64_t mark() { return mark_ ? mark_ : mark_ = pack_mark(buffered_); }  // see there
    const File& ngram_file() const { return ngram_; }

    int experts() const { return per_layer_; }  // of one layer
    int slots() const { return (int)nslots_; }
    bool holds(int layer) const { for (auto& [p, n] : sizes_[layer]) if (n > pools_[p].count - pools_[p].lent) return false; return true; }  // all experts of a layer at once
    // Where to divide ids so that the cache always holds two parts that follow each other; one part if it holds all. Begins with 0 and ends with their number.
    std::vector<size_t> turns(int layer, const std::vector<int>& ids) const;
    int streamed() const { return (int)stream_.size(); }  // layers read on every pass
    // With `spare`, layers for which `ram` has no room are computed from the memory in which the system keeps the file, instead of being read on every pass.
    int mapped() const { return (int)mapped_.size(); }
    bool maps() const { return map_ != nullptr; }
    // Whether experts have to be computed there: more of those that can be than there are places of their size. On older processors most are held in another form and cannot be.
    bool lies_there() const {
        std::vector<int> n(pools_.size()); for (size_t l = 0; l < sizes_.size(); l++) for (int x = 0; x < per_layer_ && !sizes_[l].empty(); x++) if (as_stored(dir.expert((int)l, x))) n[pool_of_[l * per_layer_ + x]]++;
        for (size_t p = 0; p < n.size(); p++) if (map_ && !card_bytes_ && n[p] > pools_[p].count) return true; return false; }
    uint64_t spare_room(uint64_t ram) const;  // what free memory can hold for that once `ram` is taken out of it; 0 without `spare`
    void sound() const { if (map_ && map_->failed()) throw std::runtime_error("reading weights from disk failed"); }  // at the end of a pass: before anybody uses what came of it
    uint64_t streamed_bytes() const { uint64_t n = 0; for (auto& s : stream_) n += s.bytes; return n; }
    uint64_t cache_bytes() const { return arena_.n; }
    uint8_t* cache() const { return arena_.p; }
    bool whole() const { return aside_.empty() && away_.empty(); }  // no part of it is set aside
    std::function<void(const uint8_t*, size_t)> leaves;  // told before the system gets a part of it back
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
    struct Pool { uint64_t bytes; int first, count, few = 0, lent = 0, aside = 0; int64_t experts = 0; std::vector<int> guests = {}; };  // experts of the same size share slots, whichever layers they are of; few: how many borrow() leaves; aside: those of the lent that set_aside() has; guests: more slots, from move_in()
    struct Slot { std::atomic<int> state{FREE}; int key = -1; uint8_t* p = nullptr; int pins = 0; bool speculative = false, copy = false, lies = false; Expert e; };
    struct Streamed { int layer; uint64_t off, bytes; int place; uint64_t upto = 0; };  // place: which of the kPlaces buffers it is read into
    struct Place { uint8_t* p = nullptr; int64_t turn = -1; std::vector<std::atomic<int>> got; };  // turn: which use it was read for
    static constexpr int kPlaces = 2;
    uint64_t least_cache(int layers, uint64_t lend) const;
    void init_cache(uint64_t ram, int layers);
    void read_ahead();
    void fetch_mapped(int layer);  // and those that come after it, if the system has given them up
    void settle(Place& p);
    void empty_out(uint64_t bytes, std::vector<int>& to);
    void fill_again(std::vector<int>& from);
    void follow();  // does what make_room() has asked for
    void bring(int layer), let_go(int layer);  // one of out_
    void restart(int64_t turn);  // forgets what has been read ahead
    int key(int l, int id) const { return l * per_layer_ + id; }
    void find_victims(int layer, int pool, int n, double max_score, std::vector<int>& out);
    std::vector<std::pair<int, int>> find_room(int layer, std::vector<int>& ids, int part);  // expert, slot
    void lend(size_t slot);
    const File& by_use(int k); bool kept(int layer, int id), again(int layer, int id); int lie(int layer, int id);  // the place that stands for it, or -1
    uint8_t* assign(int k, int s);  // from now on the slot is on its way to hold it; returns where the bytes of the file go
    void start_load(int k, int s, bool urgent);
    void bind(Slot& s, int key, uint8_t* p) const;
    uint64_t loaded_bytes(int layer, int id) const;
    std::vector<std::pair<uint64_t, int>> loaded_sizes(int layer) const;  // each size with the number of its experts
    const RingTable* ring(const PackMat& m) const { return ring_layout(m.fmt) ? &dir.rings[m.lut] : nullptr; }
    Fmt held(Fmt f) const { return compact_ && (!small_book(f) || compact_below_ >= 1) ? f : expanded(f); }  // in RAM. X2 and X1 are slow without a fast lookup
    bool as_stored(const PackExperts& e) const { for (auto& p : e.part) if (held(p.fmt) != p.fmt) return false; return true; }
    void expand(Slot& s);
    double worth(int key) const;
    double near(int of, int layer) const;  // the layers that were just computed have the longest time until they are needed again
    double value(const Slot& s, double near) const;  // of what lies there

    // Layers that are read in turns push themselves out of a cache that is a little too small, and then all of them are copied for nothing. So only as many go
    // through the cache of the system as fit into memory that nobody uses, the same ones each time, and leave 2 GB for other programs; the rest is read past it.
    // Experts are needed now and then, some far more often: all of them go through it as long as kPays is free beyond that. Replay of the main model in 8 bits, --ram 5
    // without a card, MB a token from the SSD: 311 without it; with 5 / 10 / 19 GB free 94 / 32 / 7, where whole layers gave 265 / 220 / 138.
    static constexpr uint64_t kPays = uint64_t(3) << 30;
    const File& from(uint64_t upto);  // upto: bytes that are read again, up to the end of this layer
    File buffered_, direct_, kept_, ngram_; uint64_t experts_from_ = 0; std::atomic<uint64_t> room_{0}; std::atomic<double> looked_{0};  // experts_from_: with less room experts are read past it, too
    float compact_below_; const uint64_t spare_ = 0; bool compact_ = false;  // experts keep their codebook layouts
    bool hollow_ = false; Need need_; mutable std::set<std::string> asked_{"ring.tables"};
    uint64_t mark_ = 0;  // 0: not worked out yet
    Buffer hold_;
    std::vector<int> carried_; static constexpr uint64_t kSeen = 65536;  // graphics cards look at RAM in steps of that size
    std::map<std::string, const uint8_t*> mat_, vec_;
    uint64_t resident_bytes_ = 0, card_bytes_ = 0; std::map<std::string, int> card_;  // numbers there
    std::vector<Streamed> stream_, mapped_; Place place_[kPlaces], fetched_[kPlaces]; std::unique_ptr<MappedFile> map_; Buffer nowhere_;  // nowhere_: for reads that only have the system fetch what is missing
    int64_t turn_ = 0, ahead_ = 0;  // uses of streamed layers so far, counting over all passes, and up to where they are being read
    bool in_use_ = false;           // the layer of turn_ is being computed
    int per_layer_ = 0;
    std::vector<Pool> pools_;
    std::vector<int> pool_of_;  // by expert
    std::vector<std::vector<std::pair<int, int>>> sizes_;  // by layer: its pools, and how many of its experts belong to each
    std::vector<int> lent_, aside_, away_;  // slots; away_: for make_room()
    struct Home { uint8_t* p; uint64_t off, bytes; }; std::vector<std::vector<Home>> homes_; std::vector<char> out_; int back_ = -1;  // by layer: where its large matrices lie if they stay in RAM, whether make_room() has them out, and the one that is back for now
    std::recursive_mutex busy_; std::atomic<uint64_t> wish_{0}, done_{0}; uint64_t made_ = 0;  // of make_room(): asked for, done, and how much that gave
    std::vector<int> lying_; std::vector<double> sure_; std::vector<char> seen_; std::atomic<int> nobody_{0};  // free places without memory, for experts that are computed in the memory of the system; by expert: until when it is surely there, whether it came through there. nobody_: the state of reads that nobody waits for
    size_t nslots_ = 0;
    Buffer arena_;
    std::deque<Slot> slots_; std::vector<int> unused_;  // unused_: left by move_out()
    std::vector<int> where_;      // expert -> slot or -1
    struct Uses { double lately = 0, often = 0; };
    std::vector<Uses> uses_; Uses now_{1, 1};  // sums over the uses, fading with every token: instead of them the weight of a new use grows
    std::vector<double> missing_;  // by layer
    std::vector<char> old_;        // by layer: its uses are still those of another subject
    AsyncReader io_;
};

// Memory that is filled from its beginning, and holds experts where it is not needed yet.
struct Lent {
    std::weak_ptr<WeightStore> store; std::vector<int> in; size_t next = 0;  // weak: the model may be gone before its last conversation
    void lend(const std::shared_ptr<WeightStore>& ws, uint8_t* p, uint64_t bytes) { store = ws; in = ws->move_in(p, bytes); }
    void claim(const uint8_t* end, bool over) { if (next < in.size()) if (auto w = store.lock()) for (; next < in.size() && w->slot_memory(in[next]) < end; next++) w->move_out(in[next], over); }
};
// RAM that is counted for something that does not need it now, and holds experts until claim(). Only between the uses of the cache.
class Idle {
public:
    ~Idle() { back(true); }
    void lend(const std::shared_ptr<WeightStore>& ws, uint64_t bytes) { if (room_.n || !bytes) return; room_.reset(bytes); in_ = {}; in_.lend(ws, room_.p, bytes); }
    void claim() { back(false); }
    uint64_t bytes() const { return room_.n; }
private:
    void back(bool over) { if (room_.n) in_.claim(room_.p + room_.n, over), room_.reset(0); }
    Buffer room_; Lent in_;
};

}  // namespace mk
