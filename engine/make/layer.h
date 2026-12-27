// All experts of a layer in our own format.
#pragma once
#include <array>
#include <string>
#include <vector>

#include "groups.h"
#include "original.h"
#include "pack.h"
#include "search.h"

namespace mk {

// Today's model file. rows(): of a matrix, as the engine reads them; for several threads.
struct Today { File f; PackDir dir; explicit Today(const std::string& path); std::vector<float> rows(const std::string& name, int first, int n, int expert = 0) const; };

const RingTable& ring_table(Fmt f);  // one for each kind, for all matrices
using Kinds = std::array<Fmt, 3>;  // of gate, up, down; the first two are searched together and have the same

GroupHead group_head(const std::string& name, int expert, Fmt f, int rows, int nc, const std::vector<uint8_t>& groups);
// The groups of one part of an expert from a layer's file; empty if they are not there or not whole.
std::vector<uint8_t> read_part(const File& f, const Kinds& kinds, int layer, int expert, int part);
std::string layer_file(const std::string& folder, int layer);

// The inputs of a layer's experts, by expert: from FOLDER/blk.N.ffn_gate_inp.weight.f16
constexpr int kStarts = 500, kStart = 32;  // of the beginnings in FOLDER/starts, recorded with 32 tokens each, those that are not kept for the test
struct Routed { int dim = 2048, passages = 0; std::vector<float> x; std::vector<std::vector<int>> by; };  // by: tokens of each expert
Routed routed(Original& from, const std::string& folder, int layer, int first, int passages, ThreadPool& pool, int starts = 0);
std::vector<float> middle(const std::vector<float>& gate, const std::vector<float>& up, const std::vector<float>& x, int dim, ThreadPool& pool);  // what `down` multiplies

// Writes the file of a layer, which has another name until it is whole, and goes on with what an earlier run has left. One thread works on one expert.
// FOLDER/layer-N.log names the experts that are farther from the original than today's on words that were held back.
void make_layer(Original& from, const Today& today, const std::string& inputs, int passages, const std::string& folder, int layer, const Kinds& kinds, ThreadPool& pool);
// Then, if that file is larger than the layer is today: `down` of all experts once more, in a smaller kind, as layer-N.downBITS.groups. In its .notes for
// each expert the errors on words that were held back: gate and up, down as in the layer's file, down in the smaller kind, and all of today's.
void make_down(Original& from, const Today& today, const std::string& inputs, int passages, const std::string& folder, int layer, const Kinds& kinds, Fmt smaller, ThreadPool& pool);

}  // namespace mk
