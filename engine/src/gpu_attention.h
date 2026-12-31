// The block-sparse attention of Qwen4 on the graphics card, bit for bit as the scalar kernels compute it. The index over all blocks lies
// there whole; of the blocks themselves as many as there are places for. Rules as in gpu_float.h: what a step reads must be finished, the
// caller puts then() before it, and steps that need one inside set it themselves. A choice that meets a block which is not on the card
// stops the pass (gpu_run.h); bring() supplies it, and the stage after the choice goes on.
#pragma once
#include <functional>
#include <optional>
#include <vector>

#include "gpu.h"
#include "gpu_run.h"

namespace mk {

class GpuAttention {
public:
    static constexpr int kTokens = 16, kKeyHeads = 2, kHeadDim = 256, kRot = 32, kIxDim = 128;  // most tokens at once
    static constexpr size_t kBlock = 4096 + 32, kRecord = 132;  // a block with its 16 scales as half floats; a record: key, scale as half float, two bytes of nothing
    struct Shape { int heads, ix_heads, top, layers, slots, places; float eps; bool pictures = false; };  // top: blocks to look at; places: for blocks, by layer, all that one pass looks at must fit: at most top * tokens + 12; pictures: positions are not just counts
    struct Where { uint32_t time; uint16_t row, col; };  // of a token: what is added to its time in a picture, for every third pair of numbers each
    static uint64_t bytes(const Shape& s, uint64_t widest = UINT64_MAX);  // of the card's memory; widest: the most that it gives at once
    static size_t work(const Shape& s);     // of the room for vectors
    // `own`: a free place of work() bytes there. low, high: the angles as Qwen4 has them: [1024 or 2048 positions][cosine, sine][kRot].
    GpuAttention(Gpu& g, const Shape& s, uint32_t own, const float* low, const float* high);
    // Then norms() for each layer, and settle(): only now it takes its memory, bytes() at `at` or, without that, of its own. Throws GpuError if there is no room. Of what lies at `at` it uses no more than the
    // conversation needs: before that changes `use` is told all bytes [first, second) that are in use from then on, and what the others hold does not matter.
    using Used = std::vector<std::pair<uint64_t, uint64_t>>;
    void settle(std::optional<Gpu::Block> at = {}, std::function<void(const Used&)> use = {});
    void norms(int layer, const float* key, const float* query, const float* ix_query, const float* ix_key);

    // Between lists. A conversation: its blocks by age, the last one maybe unfinished; where: of all its tokens. index: by layer, as in BlockState::Attn: keys in groups
    // of 16 blocks. same: only the ranks have changed and some blocks are gone; those that were on the card stay there.
    struct Index { const uint8_t* keys; const float* scales; };
    void open(const std::vector<int32_t>& slots, const std::vector<Index>& index, bool same = false, const Where* where = nullptr);
    void reach(int64_t P, int n, const int32_t* slots);  // before the list or lists with these tokens, as in start()
    void put_raw(int layer, int64_t from, int n, const float* x);  // raw index keys of the latest tokens, at least those of the unfinished block
    void get_raw(int layer, int64_t from, int n, float* x);        // and back, as far as put_raw() keeps them
    void get(int layer, int slot, uint8_t* to) { g_.read(block_at(layer, where_[layer][slot]), to, kBlock); }  // a block that is on the card, as the unfinished one always is
    using Read = std::function<void(int slot, uint8_t* to)>;       // kBlock bytes
    void put(int layer, const std::vector<int>& slots, const Read& read);  // the unfinished block has to be there before start()
    void bring(int layer, const GpuRun::Report& r, const Read& read);      // supplies what choose() missed

    // In a list. The next n tokens after P: slots: those of the blocks they go to, from P / 4 on. Blocks after these are free again.
    void start(int64_t P, int n, const int32_t* slots, const Where* where = nullptr);
    // Or many tokens, layer by layer: begin() for all of them, not in a list; then for each layer start() for up to kTokens after the other, from P on, before the same steps as else.
    // from: a place in there() of its own, kNews bytes. back_to(): the list has stopped in this layer at the tokens from P on, and what was added for later ones is forgotten.
    static constexpr size_t kNews = 1024;
    void begin(int64_t P, int n, const int32_t* slots);
    void start(int layer, int64_t P, int n, size_t from);
    void back_to(int layer, int64_t P, int n);
    // Places are in words of the room for vectors, the vectors as product() leaves them, without gaps. remember() and query() can overlap.
    void remember(int layer, uint32_t k, uint32_t v, uint32_t ix_k);  // [n][2][256] twice, [n][128]
    void follow(int layer);  // instead of remember(), for a layer that these tokens are not for: it learns which blocks there are
    void query(int layer, uint32_t q, uint32_t ix_q);  // [n][heads][query, gate][256], [n][ix_heads][128]
    void choose(int layer, uint32_t stage);
    void attend(int layer, uint32_t to, uint32_t step, bool floats = false);  // [n][heads * 256] as put_input() makes them, `step` apart
    // What the PC wants to know, with their places in back(): after run()
    void down_choices(); std::vector<int> choice(int layer, int token) { return choice(layer, P_ + token, g_.back() + (lists_ + (size_t(layer) * kTokens + token) * s_.top) * 4); }  // slots by rank. Also tells which blocks to keep on the card: call it for each token
    void down_choices(int layer, size_t to) { g_.down((lists_ + size_t(layer) * kTokens * s_.top) * 4, size_t(n_) * s_.top * 4, to); } std::vector<int> choice(int layer, int64_t P, const uint8_t* at);  // of the token after P, whose row lies there
    void down_records(int layer) { down_records(layer, (records_ + size_t(layer) * 4 * 33) * 4); } void down_records(int layer, size_t to); const uint8_t* record(int layer, int i) const;  // of the i-th block that these tokens complete
    void down_block(int layer, int slot, size_t to) { g_.down_from(block_at(layer, where_[layer][slot]), to, kBlock); }  // one that is on the card, such as those just completed

private:
    struct Push { uint32_t at, P, n, layer, high, stage, x, y, z; };
    void step(int shader, uint32_t mode, int layer, uint32_t x, uint32_t y = 1, uint32_t a = 0, uint32_t b = 0, uint32_t c = 0, uint32_t stage = 0);
    Gpu::Block in(int layer, uint32_t at) const { return {at_[layer].arena, at_[layer].at + at}; }
    Gpu::Block block_at(int layer, int place) const { return in(layer, blocks_ + uint32_t((place / 16 * step_ + layer % step_) * 16 + place % 16) * uint32_t(kBlock / 4)); }
    Gpu::Block raw_at(int layer, int64_t token) const;
    enum Table { SCALE = 32, RANK, SLOT, PLACE, WHERE };
    uint32_t in_table(Table what, int slot) const { return tables_ + uint32_t(slot / 1024 * step_) * table_ + uint32_t(what) * 1024 + uint32_t(slot % 1024); }  // of the first layer there; for the others the program adds the rest
    void fill(int first, int last, const std::vector<Index>& index = {}, const Where* where = nullptr);  // writes these tables of all layers
    void use(int tables, int places);  // so many from now on
    struct Pairs; void table(Pairs& all, int first, int last) const; void places(int layer, uint32_t* at, int first, int last);  // what start() sends for all layers, and for one
    int take(int layer, int slot, int& gone);  // a place for the block; gone: the one it takes it from, or -1
    void leave(int layer, int slot);

    Gpu& g_; Shape s_;
    int step_ = 1; uint32_t tables_ = 0, table_ = 0, blocks_ = 0;                        // so many layers share a room; places there, as in gpu/attention/attn.glsl
    std::vector<float> first_, norms_; std::function<void(const Used&)> use_; int used_ = 0, open_ = 0;  // first_, norms_: until settle(); used_, open_: tables and places in use
    uint32_t news_, own_, lists_, records_, keys_;                                       // and in the room for vectors
    struct { int news, vector, scan, count, limit, mark, list, score, softmax, mix; } run_;  // programs
    std::vector<Gpu::Block> at_; std::vector<int> held_; std::vector<int32_t> slots_, ranks_; int high_ = 0;     // by layer: its room, blocks on the card; by age; by slot
    std::vector<std::vector<int32_t>> where_, holds_; std::vector<std::vector<char>> kept_; std::vector<int> hand_;  // by layer: place of a slot, slot in a place, 1: looked at lately, 2: needed now; where to look for a free place next
    uint32_t common_ = 0; std::vector<uint32_t> alone_; int64_t P_ = 0; int n_ = 0;     // changes of the tables for all layers and for each
    std::vector<int32_t> popped_; int had_ = 0, now_ = 0; int64_t from_ = 0;             // by the latest begin(): blocks taken back, and how many were left; how many there are at the tokens at hand; its P
    struct Took { int64_t P; int slot, place, gone; }; std::vector<Took> took_;          // by the layer at hand since then
};

}  // namespace mk
