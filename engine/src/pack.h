// The engine's model file: matrices already interleaved, and every expert stored as one contiguous page-aligned read.
#pragma once
#include <functional>
#include <initializer_list>
#include <map>
#include <string>
#include <vector>

#include "qmat.h"

namespace mk {

struct PackMat { Fmt fmt; uint16_t lut, pad; int nr, nc, rows; uint64_t off, bytes; };  // rows = before padding; pad = added inputs
struct PackVec { uint64_t off, n; };                                                  // float32
struct PackRows { uint32_t type = 0; int dim = 0; uint64_t rows = 0, off = 0, row_bytes = 0; };
struct PackExperts { uint64_t off = 0; PackMat part[3]; };  // gate, up, down; part[i].off is relative to the expert

inline constexpr const char* kExpertParts[3] = {"ffn_gate_exps", "ffn_up_exps", "ffn_down_exps"};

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
    std::map<std::string, std::string> texts;  // architecture, chat template and other settings that are not numbers
    std::vector<float> token_scores;
    std::vector<RingTable> rings;  // from the vector ring.tables, 48 numbers each: 32 values, 16 steps. A matrix in R2, R3 or R4 has the number of its table in `lut`
    int64_t i(const std::string& k) const;
    int64_t i(const std::string& k, int64_t otherwise) const { auto it = ints.find(k); return it == ints.end() || it->second.empty() ? otherwise : it->second[0]; }
    double r(const std::string& k, double otherwise) const { auto it = reals.find(k); return it == reals.end() ? otherwise : it->second; }
    const std::vector<int64_t>& list(const std::string& k) const;
    double real(const std::string& k) const;
    int count(const std::string& k, int64_t otherwise = 0) const;  // a number of things; throws if it cannot be one
    struct Shape { const char* name; int64_t rows, inputs = 0; };  // without inputs: a vector
    void check(const std::string& prefix, std::initializer_list<Shape> shapes) const;  // throws if one of them is there in another shape
    void check_experts(int layer, int dim, int ff) const;
    int rows(const std::string& k) const { auto it = mats.find(k); return it == mats.end() ? 0 : it->second.rows; }
    std::string text(const std::string& k) const { auto it = texts.find(k); return it == texts.end() ? "" : it->second; }
};

const std::vector<std::string>& known_architectures();  // see open_model.cpp
void check_supported(const std::string& arch);
void check_settings(const PackDir& d);  // throws if the model has a setting the engine does not follow; see open_model.cpp
void write_pack(const std::vector<std::string>& gguf_paths, const std::string& out_path, int threads, const std::function<void(double)>& progress = {});  // told the finished share instead of printing
// Compares a model file with its checksums and throws if something has changed. False: it has none, being from an earlier version.
bool verify_pack(const std::string& path);
PackDir plan_pack(const Gguf& g);  // the directory that the model file would get; float32 matrices may turn out smaller
PackDir read_pack_dir(const File& f);
std::string pack_dir_bytes(const PackDir& d);  // as it stands in the file
uint64_t digest(const void* p, uint64_t n);  // the checksum that model files have, of anything
uint64_t pack_mark(const File& f);  // tells this model from others, even if their files are of the same size

}  // namespace mk
