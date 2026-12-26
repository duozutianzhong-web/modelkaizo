// All experts of a layer in our own format.
#pragma once
#include <array>
#include <string>
#include <vector>

#include "original.h"
#include "pack.h"
#include "search.h"

namespace mk {

// Today's model file. rows(): of a matrix, as the engine reads them; for several threads.
struct Today { File f; PackDir dir; explicit Today(const std::string& path); std::vector<float> rows(const std::string& name, int first, int n, int expert = 0) const; };

const RingTable& ring_table(Fmt f);  // one for each kind, for all matrices
using Kinds = std::array<Fmt, 3>;  // of gate, up, down; the first two are searched together and have the same

// A file with finished matrices: any number of records, one after the other, each this head and then the groups.
struct GroupHead {
    char magic[8]; uint32_t fmt, rows, nc, pad; int32_t expert; uint32_t zero; uint64_t bytes, sum; float table[48]; char name[80];  // expert: -1 for a fixed matrix; sum: digest() of the groups
};
static_assert(sizeof(GroupHead) == 320);
GroupHead group_head(const std::string& name, int expert, Fmt f, int rows, int nc, const std::vector<uint8_t>& groups);
// The groups of one part of an expert from a layer's file; empty if they are not there or not whole.
std::vector<uint8_t> read_part(const File& f, const Kinds& kinds, int layer, int expert, int part);
std::string layer_file(const std::string& folder, int layer);

// The inputs of a layer's experts, by expert: from FOLDER/blk.N.ffn_gate_inp.weight.f16
struct Routed { int dim = 2048; std::vector<float> x; std::vector<std::vector<int>> by; };  // by: tokens of each expert
Routed routed(Original& from, const std::string& folder, int layer, int first, int passages, ThreadPool& pool);
std::vector<float> middle(const std::vector<float>& gate, const std::vector<float>& up, const std::vector<float>& x, int dim, ThreadPool& pool);  // what `down` multiplies

// Writes the file of a layer, which has another name until it is whole, and goes on with what an earlier run has left. One thread works on one expert.
// FOLDER/layer-N.log names the experts that are farther from the original than today's on words that were held back.
void make_layer(Original& from, const Today& today, const std::string& inputs, int passages, const std::string& folder, int layer, const Kinds& kinds, ThreadPool& pool);

}  // namespace mk
