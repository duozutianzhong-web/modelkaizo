// All experts of a layer in our own format: gate and up in R3, down in R4.
#pragma once
#include <string>
#include <vector>

#include "original.h"
#include "pack.h"
#include "search.h"

namespace mk {

const RingTable& ring_table(Fmt f);  // one for each kind, for all matrices
constexpr Fmt kExpertKinds[3] = {Fmt::R3, Fmt::R3, Fmt::R4};

// A file with finished matrices: any number of records, one after the other, each this head and then the groups.
struct GroupHead {
    char magic[8]; uint32_t fmt, rows, nc, pad; int32_t expert; uint32_t zero; uint64_t bytes, sum; float table[48]; char name[80];  // expert: -1 for a fixed matrix; sum: digest() of the groups
};
static_assert(sizeof(GroupHead) == 320);
GroupHead group_head(const std::string& name, int expert, Fmt f, int rows, int nc, const std::vector<uint8_t>& groups);
// The groups of one part of an expert from a layer's file; empty if they are not there or not whole.
std::vector<uint8_t> read_part(const File& f, int layer, int expert, int part);
std::string layer_file(const std::string& folder, int layer);

// The inputs of a layer's experts, by expert: from FOLDER/blk.N.ffn_gate_inp.weight.f16
struct Routed { int dim = 2048; std::vector<float> x; std::vector<std::vector<int>> by; };  // by: tokens of each expert
Routed routed(Original& from, const std::string& folder, int layer, int first, int passages, ThreadPool& pool);
std::vector<float> middle(const std::vector<float>& gate, const std::vector<float>& up, const std::vector<float>& x, int dim, ThreadPool& pool);  // what `down` multiplies

// Writes the file of a layer, which has another name until it is whole, and goes on with what an earlier run has left. One thread works on one expert.
void make_layer(Original& from, const std::string& inputs, int passages, const std::string& folder, int layer, ThreadPool& pool);

}  // namespace mk
