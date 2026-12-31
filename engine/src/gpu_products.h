// The matrix products of the experts of a layer on the graphics card, bit for bit as the scalar kernels make them. The card itself knows
// which experts: a program before these leaves their ids in the room for vectors, and stops the list if one is missing (gpu_run.h).
// Places are in words of the room for vectors. What a step reads must be finished: the caller puts then() before it and after it.
// Each call is one dispatch for each shelf, without a then() inside. The weights of an expert are read once for every kShare tokens that chose it.
#pragma once
#include "gpu.h"
#include "pack.h"

namespace mk {

class ExpertProducts {
public:
    static constexpr int kRanks = 8, kIds = 256, kTokens = 64, kShare = 16;  // experts of a token, all different; entries of a layer in the table of places; tokens at most; of these, how many share a reading of an expert's weights
    struct Shelf { Gpu::Block at; uint32_t first, end; };  // the places [first, end) lie there, one behind the other
    // ids: [n][2 * kRanks], of each token its experts and then their weights (GpuMix::Places::picks). table: at layer * kIds + id 1 + the place where the expert lies, as in the file, 0: nowhere, nothing is computed for it.
    struct Which { uint32_t ids, table; int layer; const PackExperts& expert; };
    explicit ExpertProducts(Gpu& g);
    static bool takes(const PackExperts& e);
    void lie(int layer, std::vector<Shelf> shelves, size_t place_bytes);  // where the experts of a layer are, before its first product; places count from 0 in each layer
    // x: inputs as put_input() leaves them for K5, K4, K6 and Q4 (the others do not read the sums), `step` words apart: one for each token here, for each of its experts in down(). gate, up, to: [n][kRanks][rows]
    void gate_up(const Which& e, int n, uint32_t x, uint32_t step, uint32_t gate, uint32_t up);
    void down(const Which& e, int n, uint32_t x, uint32_t step, uint32_t to);

private:
    void add(const Which& e, int part, int parts, int n, uint32_t x, uint32_t step, uint32_t to, uint32_t to2);
    Gpu& g_; int shader_; struct Lies { std::vector<Shelf> shelves; uint32_t size = 0; }; std::map<int, Lies> layers_;
};

}  // namespace mk
