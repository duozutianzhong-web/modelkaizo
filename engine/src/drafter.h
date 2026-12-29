// The small model that the makers of some models publish beside them, only for guessing what comes next. It has no memory of its own: its
// layers look at the keys and values of the main model, always from the place behind the last token that was checked.
#pragma once
#include <memory>
#include <string>
#include <vector>

#include "model.h"

namespace mk {

struct Drafter {
    struct Layer { QMat q, o, gate, up, down; std::vector<float> an, pan, fn, pfn, qn; float scale = 1; int heads = 0, key = 0; bool local = false; };
    explicit Drafter(const std::string& file, int main);  // main: length of the main model's vectors
    std::vector<Layer> layers; int dim = 0; QMat in, out, groups, head; std::vector<float> norm;
    std::vector<int32_t> order;                 // groups: the tokens in the order of the rows of head, `run` of them for each group
    int run = 0;
    static constexpr int kGroups = 32;          // so many of them are looked through
    uint64_t bytes = 0;

private:
    std::vector<std::unique_ptr<Buffer>> own_;
};

}  // namespace mk
