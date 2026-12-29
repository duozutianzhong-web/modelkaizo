// A guesser that the makers of some models publish beside them (DFlash2): it writes a whole block of tokens at once. It reads what the main
// model thinks in a few of its layers, remembers it as keys and values of its own, and fills a row of blanks behind the last known token.
// Which of the likeliest words go together is decided word by word.
#pragma once
#include <memory>
#include <string>
#include <vector>

#include "gguf.h"
#include "model.h"

namespace mk {

struct BlockDrafter {
    struct Layer { QMat q, k, v, o, gate, up, down, around, beside; std::vector<float> an, fn, qn, kn, base, base2; };  // around, beside: how much of the token before is mixed in at the attention and at the feed-forward part
    BlockDrafter(const std::string& file, int main, int layers, int64_t rows);  // what the main model has: length of its vectors, layers, words
    static bool is(const std::string& file);
    std::vector<Layer> layers; std::vector<int> at;     // before which layers of the main model it reads
    std::vector<QMat> in; std::vector<float> in_norm, norm; QMat hidden; std::vector<uint16_t> before, after;  // the last two: [word][rank], which words go together
    int dim = 0, heads = 0, kv_heads = 0, key = 0, block = 0, blank = 0, group = 0, rank = 0; int64_t window = 0; float eps = 0, scale = 1, cap = 0; std::vector<double> freq;
    static constexpr int kTop = 16;                     // words considered for each blank
    uint64_t bytes = 0;
    void mix(const Layer& L, bool attention, int side, const float* by, float* x) const;  // [block][dim], in place

private:
    std::vector<std::unique_ptr<Buffer>> own_;
};

// What it knows about one conversation, beside its keys and values.
struct BlockGuess { int64_t from = 0, place = -1; std::vector<int> ids; std::vector<float> share, rest, gate; };  // from: the first token it has seen; the others belong to the block behind token number `place`: [blank][kTop], their shares of the total, that of all others, [blank][rank]

}  // namespace mk
