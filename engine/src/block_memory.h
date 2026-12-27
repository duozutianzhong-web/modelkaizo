// Attention memory for models that look at a limited number of blocks of 4 tokens. The blocks lie on SSD; an index in RAM
// finds the ones worth looking at. What is stored of a token, and how keys and queries are formed, is up to the model.
#pragma once
#include <algorithm>
#include "model.h"

namespace mk {

struct StateOut; struct StateIn;  // state_file.h
struct Seen { const int8_t* data; const uint16_t* scale; int64_t pos; int r, slot; bool late; };  // one token of attention memory: the r-th of its block; late: not yet read from disk

// Blocks lie in fixed slots. A block's position is its rank by age, so the positions the model sees stay within the
// capacity however long the conversation gets.
struct BlockState : State {
    // Memory that is filled from its beginning, and holds experts where it is not needed yet.
    struct Lent {
        std::weak_ptr<WeightStore> store; std::vector<int> in; size_t next = 0;  // weak: the model may be gone before its last conversation
        void lend(const std::shared_ptr<WeightStore>& ws, uint8_t* p, uint64_t bytes) { store = ws; in = ws->move_in(p, bytes); }
        void claim(const uint8_t* end, bool over) { if (next < in.size()) if (auto w = store.lock()) for (; next < in.size() && w->slot_memory(in[next]) < end; next++) w->move_out(in[next], over); }
    };
    struct Attn { Buffer scale, index, index_scale; Lent of_scale, of_index; std::vector<float> raw; int64_t open_from = 0; };  // raw: what the index keys of recent tokens are made from
    std::vector<Attn> attn;             // by attention layer
    std::vector<int32_t> slots;         // by age
    std::vector<int32_t> pos, origin;   // by slot: rank (-1 = free), and which 4 tokens of the conversation it holds
    std::vector<float> use;             // by slot: how often recent tokens looked at it
    std::vector<int32_t> free_slots;    // smallest last
    std::vector<int32_t> evicted;       // origins of the blocks that were dropped
    int high = 0, key = 0;              // slots ever used; bytes of an index key
    void reach(int slots, bool over = false);  // these many will be in use: takes back the memory of their scales and index keys
    ~BlockState() override { reach((int)pos.size(), true); }
    std::unique_ptr<KvStore> kv;
    int batch = 0;                                     // size of the latest forward()
    std::vector<std::pair<int64_t, int32_t>> looked;   // which slots its last tokens looked at: counted once they are accepted
    int64_t room() const override { return int64_t(slots.size() + free_slots.size()) * 4 - mem_len; }
    int64_t choices() const override { return (int64_t)evicted.size(); }
    std::vector<char> forgotten() const override { std::vector<char> r(size_t(len()) / 4); for (int o : evicted) if (size_t(o) < r.size()) r[o] = 1; return r; }
    KvStore::Stats* disk() override { return &kv->stats; }
    bool sound() const override;
};

class BlockModel : public Model {
public:
    void stretch(State& s, int64_t len, uint64_t seed) override;
    std::vector<Memory> memory_files(uint64_t form) const override { return {{".kv", KvStore::kBlock}, {".rec", form && form != form_.now ? kOlderRecord : sizeof(BlockRecord)}}; }

protected:
    explicit BlockModel(const Options& o) : Model(o) { if (opt.context <= 0) opt.context = 1048576; opt.max_batch = (int)std::min<int64_t>(opt.max_batch, std::max<int64_t>(64, opt.context / 4)); }  // so that there is always room for one more
    enum { S_THREAD = S_FIRST, S_BLOCK_FIRST };
    struct Forms { uint64_t now, unchecked, older; } form_{};  // what saved states begin with; unchecked: those that belong to records without checksums
    struct Index { int heads, dim, top, raw; } ix_{};  // query heads, key length, blocks to look at, floats kept per token to make keys from
    // scores: attention scores of heads x tokens [a, e) into p[head * seen_max() + token]; mix: softmax and weighted sum for heads [h0, h0 + nh)
    // together: both for the tokens [t, t + n), at most kTogether, with a list and a p of its own for each; optional, for tokens that share blocks
    static constexpr int kTogether = 8;
    struct Look { int heads; std::function<void(int t, const Seen* z, int a, int e, float* p, bool skip_late)> scores; std::function<void(int t, const Seen* z, int m, float* p, int h0, int nh)> mix; std::function<void(int t, const std::vector<Seen>* z, int n, float* p)> together = {}; };
    int seen_max() const { return (int)align_up(ix_.top * 4 + 3 + kUndo, 16); }
    virtual void place(float* /*key*/, int64_t /*block*/) const {}  // adapts an index key to the block's position
    uint64_t block_bytes(int layers) const;
    void init_blocks(BlockState& s, int layers, const std::string& kv_path, const Vault& v) const;
    void add_blocks(BlockState& s, int n);
    void make_room(BlockState& s, int blocks);
    int wanted(const BlockState& s, int n) const { return int((s.mem_len + n + 3) / 4 - (int64_t)s.slots.size()); }  // slots that n new tokens need
    void accept_blocks(BlockState& s, int n);
    void step_back(BlockState& s, int al, int64_t len);  // one layer forgets what it has of the tokens from `len` on, within a pass
    void open_blocks(BlockState& s, int al, int64_t P, int n, const int8_t** at, std::vector<int8_t*>& fresh);
    void close_blocks(BlockState& s, int al, int64_t P, int n, const std::function<void(int64_t, float*)>& key);
    // Picks the best blocks for each of n tokens. Queries are given in 8 bits, [token][head][dim], with a factor per head.
    void select(BlockState& s, int al, int64_t P, const int8_t* qi, const float* qs, int n, std::vector<std::vector<int>>& out, int64_t limit = INT64_MAX);
    void gather(BlockState& s, int al, int64_t P, int n, const std::vector<std::vector<int>>& picked, const std::vector<int8_t*>& fresh, const int8_t** at, const Look& f);
    // The same for the i-th guess, which also sees the guesses before it: their data and scales are laid out like stored blocks.
    void gather_guess(BlockState& s, int al, int i, const int8_t* qi, const float* qs, const uint8_t* own, const uint16_t* own_scale, const Look& f);
    void look(int t, const std::vector<Seen>& z, const Look& f, float* p, KvStore* reading, int al);
    void rebuild_index(BlockState& s);
    virtual void settle_all(State&, int64_t /*was*/) {}  // stretch(): the rest of the state just carries on from the `was` tokens it has seen
    void save_head(StateOut& o, const BlockState& s) const;
    void save_slots(StateOut& o, const BlockState& s) const; void load_slots(StateIn& i, BlockState& s) const;
    void save_tail(StateOut& o, BlockState& s, int al) const; void load_tail(StateIn& i, BlockState& s, int al) const;
    void index_put(BlockState::Attn& a, int slot, const BlockRecord& r, int64_t block) const;
};

}  // namespace mk
