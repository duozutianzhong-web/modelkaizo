// Experts in the memory of the graphics card. A table that the programs of a list read says which ones are there. Where a layer needs one
// that is not, the list stops (see gpu_run.h), supply() brings all that are missing, and the next list goes on behind that place.
//   run.add({[&](uint32_t stage) { experts.look(layer, stage, picks, n, x, record); }, [&](const GpuRun::Report& r) { experts.supply(layer, r); }});
//   run.add({[&](uint32_t) { experts.head(); the products of the layer }, {}}); ...; run.run(); experts.used(); experts.done();
#pragma once
#include <algorithm>
#include <optional>

#include "gpu_run.h"
#include "threadpool.h"
#include "weight_store.h"

namespace mk {

// How many experts may go back from the card to RAM while the SSD reads others: as many as are through before it is, or all, if that pays even when it is waited
// for. Never none, or it would not be measured again: so a wrong time is forgotten after some stops.
struct WayBack {
    static constexpr double kAgain = 0.4; static constexpr size_t kAll = 128;  // kAgain: so many of them are needed again before they leave RAM, see RESEARCH.md, section 10
    double bus = 0, ssd = 0;  // seconds for one expert as measured lately, 0: not yet
    size_t most(size_t reads, size_t up) const {  // up: so many go to the card in the same list
        if (!bus || !ssd || kAgain * (ssd - bus) > bus) return kAll;
        return size_t(std::clamp(double(reads) * ssd / bus - double(up), 1.0, double(kAll)));
    }
    void moved(double seconds, size_t n) { near(bus, seconds / double(n)); }
    // late: the SSD was through before the list. When is not known then, only that it was faster; if the list was as long as most() allowed, that was too much.
    void read(double seconds, size_t n, bool late, bool full) { const double each = seconds / double(n); if (!late) near(ssd, each); else ssd = (full ? 0.9 : 1.0) * std::min(ssd ? ssd : each, each); }
private:
    static void near(double& x, double now) { x = x ? 0.8 * x + 0.2 * now : now; }
};

class CardExperts {
public:
    // The table: word kTable + layer * kEach + id of the room for vectors is the number of the expert's place + 1, or 0 if it is not on the card.
    // Layers whose experts have the same size share a pool of places, which are numbered from 0 on in each pool.
    static constexpr uint32_t kTable = GpuRun::kReport, kEach = 256;
    struct Shelf { Gpu::Block at; uint32_t first, end; };  // the places [first, end) lie there, one behind the other, each with an expert as it is in the file
    // For the experts of the first `layers` layers, with at most `bytes` of the card's memory. Throws GpuError if a pass of 16 tokens with 8 experts
    // each would not fit in every layer. pool: helps to copy what comes from RAM, if the card cannot fetch it there. ground: so many bytes more are
    // for something else, which gets them bit by bit, and until then they hold experts too. besides: the same for
    // whoever asks Gpu::lends(), one at a time; if that cannot be, so much of `bytes` stays free `instead`.
    CardExperts(Gpu& g, WeightStore& ws, int layers, uint64_t bytes, ThreadPool* pool = nullptr, uint64_t ground = 0, uint64_t besides = 0, uint64_t instead = 0);
    ~CardExperts();
    CardExperts(const CardExperts&) = delete;
    uint32_t end() const { return kTable + uint32_t(layers_) * kEach; }  // the first word behind the table; Gpu::work() must give more than that
    const std::vector<Shelf>& shelves(int layer) const { return sizes_[size_of_[layer]].shelves; }  // where experts of this layer can lie, one for each arena
    int places(int layer) const { return sizes_[size_of_[layer]].places; }
    std::vector<int> pools() const { std::vector<int> r; for (auto& s : sizes_) r.push_back(s.places); return r; }  // the places of each
    std::optional<Gpu::Block> ground() const { return ground_; }  // where they lie; none: they were not taken, as nothing would lie there or it cannot be done
    int lent() const { int n = 0; for (int p = 0; p < int(closed_.size()); p++) n += over(p, 0, ground_bytes_); return n; }  // places that have some of it
    int open() const { return int(std::count(closed_.begin(), closed_.end(), 0)); }  // places that can be used now
    int open(int layer) const { const auto& s = sizes_[size_of_[layer]]; const auto from = closed_.begin() + s.from; return int(std::count(from, from + s.places, 0)); }  // of these, those for experts of this layer
    void need(const std::vector<std::pair<uint64_t, uint64_t>>& used);  // the bytes [first, second) of it are needed from now on, the others not. Between passes
    bool holds(int layer, int id) const { return table_[key(layer, id)] != 0; }

    // Sends what is new, experts and table, and a then(); if nothing is, it adds nothing. The products of a layer must begin with it, as they are the
    // first in the list after a stop; look() does so by itself.
    void head();
    // Stops the list if an expert is missing. picks: the word where [n][2 * 8] begin, of each token the numbers of its experts and then 8 weights.
    void look(int layer, uint32_t stage, uint32_t picks, int n, uint32_t x = 0, uint32_t record = 0);
    // Brings what is missing, from the expert cache or the SSD, in place of what is worth least, see WeightStore::worth(). What the running pass has needed in the layers
    // before goes only if there is nothing else, as the pass is through with them; what this layer needs never goes. 
    void supply(int layer, const GpuRun::Report& r);
    void used(int layer, const uint32_t* picks, int n);  // after a pass: the experts of its tokens
    void used();  // or, before anything else is read from the card, for all layers what look() has seen: each expert counts once
    void done();  // the pass is over, also if it was broken off: nothing is needed any more
    struct Stats { uint64_t ram = 0, disk = 0, dropped = 0, copied = 0, back = 0, back_copied = 0; } stats;  // experts; copied: those that did not go straight from the cache in RAM; back: those dropped that went there, back_copied: not straight

private:
    static constexpr uint32_t kBits = kEach / 32;
    struct Size { uint64_t bytes; int users = 0, places = 0; uint32_t from = 0; std::vector<Shelf> shelves = {}; };  // a pool; from: its place 0 in lies_
    struct Sent { Gpu::Block to; size_t from, bytes; const uint8_t* ram; int key; };  // ram: where the card fetches it itself, or null: in the stage
    void landed();  // the list that brought them has run
    struct Back { WeightStore::Return r; Gpu::Block from; size_t bytes; int at; };  // at: which part of the stage, -1: straight into the cache
    Gpu::Block block(int layer, uint32_t place) const;
    void call_back(int layer, const int* gone, const uint32_t* places, int n, size_t most, std::vector<int> spots);
    void came_back();
    static constexpr uint64_t kStage = uint64_t(64) << 20;  // RAM for the way there, unless 128 experts take less; Model::open_weights() counts it
    uint32_t bits_at(int layer) const { return kTable - uint32_t(layers_ - layer) * kBits; }  // the end of the report, where others can write only if they stop the list: look() says there what a layer needs
    std::vector<int> needs(const uint32_t* report, int layer) const;
    int key(int layer, int id) const { return layer * int(kEach) + id; }
    std::optional<Gpu::Block> aside(uint64_t bytes);  // so many of `besides` are needed until the next call
    void make_places(uint64_t bytes, uint64_t ground, uint64_t instead);
    bool over(int place, uint64_t from, uint64_t to) const;  // whether it has some of these bytes of the ground
    void drop(uint32_t place);
    std::vector<uint32_t> make_room(int layer, uint32_t n, std::vector<int>& gone);  // gone: the expert that lay in each, or -1
    void bring(int layer, const uint32_t* ids, const uint32_t* places, const int* gone, int n);
    void copy(const std::vector<std::pair<uint8_t*, const uint8_t*>>& what, size_t bytes);
    void flush();
    Gpu& g_; WeightStore& ws_; ThreadPool* pool_; int layers_, shader_ = 0;
    std::vector<Size> sizes_; std::vector<int> size_of_;  // by layer, -1: no experts
    std::vector<uint32_t> table_; std::vector<char> changed_; int works_ = -1;  // changed_: layers whose part of the table is still to be sent
    std::vector<int> lies_; std::vector<char> needed_;  // by place, one pool after the other: the expert or -1, and whether the running pass needs it: 1 in an earlier layer, 2 in this one
    std::optional<Gpu::Block> ground_; uint64_t ground_bytes_ = 0, besides_ = 0, aside_ = 0; std::vector<std::pair<uint64_t, uint64_t>> used_; std::vector<char> closed_;  // ground_bytes_: with besides_, which are the last ones; used_: by the latest need(); closed_: by place: no expert may lie there
    uint8_t* stage_ = nullptr; size_t stage_at_ = 0, stage_bytes_ = 0; Buffer detour_;  // detour_: if the system cannot read into the memory of the driver
    std::vector<Sent> sent_;    // for the next list
    static constexpr int kProven = 8; int proven_ = 0;  // so many of those that the card fetches itself are compared before they are used
    std::vector<Back> back_; int way_ = 0, proven_back_ = 0;  // for the next list; way_: 0 straight, 1 over the stage, 2 not at all, as something else came
    WayBack pace_;
    std::vector<int> flying_;   // what the card fetches from the cache: it stays there until then
};

}  // namespace mk
