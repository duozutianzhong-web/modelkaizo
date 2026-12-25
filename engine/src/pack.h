// The engine's model file: matrices already interleaved, and every expert stored as one contiguous page-aligned read.
#pragma once
#include <map>
#include <string>
#include <vector>

#include "qmat.h"

namespace mk {

struct PackMat { Fmt fmt; uint32_t lut; int nr, nc, rows; uint64_t off, bytes; };  // rows = before padding
struct PackVec { uint64_t off, n; };                                                  // float32
struct PackRows { uint32_t type = 0; int dim = 0; uint64_t rows = 0, off = 0, row_bytes = 0; };
struct PackExperts { uint64_t off = 0; PackMat part[3]; };  // gate, up, down; part[i].off is relative to the expert

struct PackDir {
    std::map<std::string, std::vector<int64_t>> ints;
    std::map<std::string, double> reals;
    std::vector<std::string> tokens, merges;
    std::vector<int64_t> token_types;
    std::map<std::string, PackMat> mats;
    std::map<std::string, PackVec> vecs;
    std::vector<PackExperts> experts;  // per layer
    uint64_t expert_bytes = 0;         // size of the largest expert
    uint64_t expert_size(int layer) const { const auto& p = experts[layer].part[2]; return align_up(p.off + p.bytes, kPage); }  // on disk
    PackRows embed, ngram;
    std::string ngram_file;            // file holding the n-gram table, next to the pack
    int64_t i(const std::string& k) const;
};

void write_pack(const std::vector<std::string>& gguf_paths, const std::string& out_path, int threads);
PackDir read_pack_dir(const File& f);

}  // namespace mk
