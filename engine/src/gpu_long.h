// What a long text needs of the experts on the graphics card when a layer takes all of its tokens before the next one begins: they come between two lists, each once for all tokens.
#pragma once
#include <vector>

#include "gpu_experts.h"

namespace mk {

class LongExperts {
public:
    LongExperts(CardExperts& store, WeightStore& ws, int layers) : store_(store), ws_(ws), layers_(layers) {}  // layers: as many as the store has
    // picks: [n][2 * 8], of each token the numbers of its experts and then 8 weights. All experts that the first of these n tokens chose will be there; returns how many tokens that are, 0: there is no room.
    int bring(int layer, const uint32_t* picks, int n);
    void count(int layer, const uint32_t* picks, int n);  // that is what all tokens chose; done() makes use of it
    void expect(int layer);                               // this layer is next, so what it is likely to need can be read while the card computes
    void done(int tokens);                                // after CardExperts::done(), also if the pass was broken off. If count() was called, the pass must not count its tokens itself

private:
    CardExperts& store_; WeightStore& ws_; const int layers_;
    size_t needed_ = 0;  // experts of the latest layer in bring()
    struct Uses { int layer; std::vector<int> ids; }; std::vector<Uses> uses_;  // by 16 tokens
};

}  // namespace mk
