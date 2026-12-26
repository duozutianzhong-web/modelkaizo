// Matrices that every token uses, in our own format: all but the experts.
#pragma once
#include <string>
#include <vector>

#include "layer.h"

namespace mk {

// The second moments of their inputs in FOLDER/NAME.moments, so that the inputs themselves (0.1 GB for a layer and passage) need not stay on the disk.
// gather() adds the inputs that `record` has left in FOLDER and deletes them. Every fifth passage is added up apart, to choose on it how far the words are trusted.
struct Gathered { int n = 0, passages = 0; std::vector<float> seen, held; };
void gather(Original& from, const Today& today, const std::string& folder, ThreadPool& pool);
Gathered gathered(const std::string& folder, const std::string& name);  // of a matrix, which may have the inputs of another one

// Writes FOLDER/NAME.groups, one record as in a layer's file with the expert -1.
void make_fixed(Original& from, const Today& today, const std::string& moments, const std::string& folder, const std::string& name, Fmt f, ThreadPool& pool);
// How far today's matrix and the one in FOLDER are from the original on the inputs of `moments`: squared, as a share of the output.
struct Distance { double today, ours; uint64_t before, after; Fmt fmt; };  // before, after: bytes
Distance distance(Original& from, const Today& today, const std::string& moments, const std::string& folder, const std::string& name, ThreadPool& pool);

}  // namespace mk
