// Gated delta nets: attention of constant cost. What a layer remembers of a conversation is one square matrix per head;
// every token first replaces what the matrix holds for its key, then reads what it holds for its query.
#pragma once
#include <cstring>
#include <stdexcept>
#include <vector>

#include "kernels.h"
#include "model.h"
#include "platform.h"

namespace mk {

struct DeltaRule {
    int key_heads, heads, dim;  // every query and key serves heads / key_heads value heads
    float eps;                  // of the output's norm
    bool channels = false;      // forgets at a pace of its own per key channel, not per head
    float low = 0;              // bounds that pace, see kda_decay
    bool silu = false;          // the output is multiplied by silu(gate), not sigmoid(gate)
    bool grouped = false;       // the value heads of a key stand side by side
    float key_eps = 1e-6f;      // of the norms of queries and keys
    int keys = 0;               // length of queries and keys, if it is not dim
    int key_dim() const { return keys ? keys : dim; }
    int width() const { return 2 * key_heads * key_dim() + heads * dim; }  // queries, keys, values: what the short convolution reads
    int paces() const { return channels ? dim : 1; }             // per head
};
struct DeltaLayer { std::vector<float> conv; const float *a, *dt, *norm; };  // conv: four planes of width()
// The latest inputs of a short convolution that reads `reach` tokens back, and up to kUndo more, so that tokens can be taken back.
struct Recent {
    int width, reach, held = 0; Buffer rows;
    Recent(int width, int reach) : width(width), reach(reach) { rows.reset(bytes(width, reach)); touch(rows); }
    static uint64_t bytes(int width, int reach) { return uint64_t(reach + kUndo) * width * 4; }
    const float* before(int t) const { return rows.as<float>() + size_t(reach - t) * width; }  // t tokens before the next one; only when settled
    void settle(int drop) { if (held) std::memmove(rows.p, rows.p + size_t(held - drop) * width * 4, kept()); held = 0; }
    void add(const float* x, size_t step, int n);  // the inputs of n more tokens
    size_t kept() const { return size_t(reach) * width * 4; }  // bytes, once settled
    template <class Out> void save(Out& o) { settle(0); o.raw(rows.p, kept()); }
    template <class In> void load(In& i) { held = 0; i.raw(rows.p, kept()); }
};
// What a layer makes of its n input tokens; each with the distance between tokens.
struct DeltaInput { const float* qkv; size_t qkv_step; const float* beta; size_t beta_step; const float* pace; size_t pace_step; const float* gate; size_t gate_step; };

// The matrices take in the updates of kGroup tokens at a time; until then these are kept as they are. So the results do not
// depend on batching, and tokens can be taken back.
struct DeltaState {
    Buffer S[2]; int cur = 0; int64_t base = 0;  // S[cur]: before token group `base`; the other one: a group earlier
    Buffer k, delta, decay;                      // the updates of the latest two groups: [head][group & 1][token][dim or 1]
    Recent conv;
    explicit DeltaState(const DeltaRule& r);
    static uint64_t bytes(const DeltaRule& r);
    void settle(int drop, int64_t len);  // drops the last `drop` tokens from the recent history, leaving `len` tokens processed
    template <class Out> void save(Out& o, int64_t len) { settle(0, len); o.raw(S[cur].p, S[cur].n); o.one(base); conv.save(o); o.raw(k.p, k.n); o.raw(delta.p, delta.n); o.template one<uint64_t>(decay.n / 4); o.raw(decay.p, decay.n); }
    template <class In> void load(In& i) {
        i.raw(S[0].p, S[0].n); cur = 0; base = i.template one<int64_t>(); conv.load(i); i.raw(k.p, k.n); i.raw(delta.p, delta.n);
        if (i.template one<uint64_t>() != decay.n / 4) throw std::runtime_error("saved conversation is damaged");
        i.raw(decay.p, decay.n);
    }
};

}  // namespace mk
