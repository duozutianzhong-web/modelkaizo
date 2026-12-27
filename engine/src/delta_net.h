// Gated delta nets: attention of constant cost. What a layer remembers of a conversation is one square matrix per head;
// every token first replaces what the matrix holds for its key, then reads what it holds for its query.
#pragma once
#include <cstring>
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
    template <class F> void file(F& f) { settle(0); f.floats(rows.as<float>(), kept() / 4); }  // writes or reads them
};
// What a layer makes of its n input tokens; each with the distance between tokens.
struct DeltaInput { const float* qkv; size_t qkv_step; const float* beta; size_t beta_step; const float* pace; size_t pace_step; const float* gate; size_t gate_step; };

// The matrices take in the updates of kGroup tokens at a time; until then these are kept as they are. So the results do not
// depend on batching, and tokens can be taken back.
struct DeltaState {
    Buffer S; int64_t base = 0;                  // S: before token group `base`, which no step back can undo
    Buffer k, delta, decay;                      // the updates of the latest two groups: [head][group & 1][token][dim or 1]
    Recent conv;
    explicit DeltaState(const DeltaRule& r);
    static uint64_t bytes(const DeltaRule& r);
    void fold(const Kernels& K, const DeltaRule& r, int h, int64_t len);  // takes the groups that are complete within `len` tokens into the matrix of head h; then base is len / kGroup
    void close(const Kernels& K, const DeltaRule& r, int64_t len) { for (int h = 0; h < r.heads; h++) fold(K, r, h, len); base = len / kGroup; }  // before file() writes
    template <class F> void file(F& f, const DeltaRule& r, int64_t len) {  // writes or reads all of it
        f.floats(S.as<float>(), S.n / 4); f.same(base); conv.file(f);
        open_group(f, k.as<float>(), r.key_heads, r.key_dim(), base, len); open_group(f, delta.as<float>(), r.heads, r.dim, base, len); open_group(f, decay.as<float>(), r.heads, r.paces(), base, len, true);
    }
};

}  // namespace mk
