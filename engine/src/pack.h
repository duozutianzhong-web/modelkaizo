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
// A layer whose experts are not all stored alike: the ways there are, in the order of the first expert of each, which of them each expert has,
// and where each begins, relative to the layer. The last of `at` is the size of the layer.
struct PackMixed { std::vector<PackExperts> ways; std::vector<uint8_t> of; std::vector<uint64_t> at; };

inline constexpr const char* kExpertParts[3] = {"ffn_gate_exps", "ffn_up_exps", "ffn_down_exps"};

struct PackDir {
    std::map<std::string, std::vector<int64_t>> ints;
    std::map<std::string, double> reals;
    std::vector<std::string> tokens, merges;
    std::vector<int64_t> token_types;
    std::map<std::string, PackMat> mats;
    std::map<std::string, PackVec> vecs;
    std::vector<PackExperts> experts;  // per layer; in a mixed one, those that are stored like expert 0. The shapes are the same for all
    std::map<int, PackMixed> mixed;    // by layer
    uint64_t expert_bytes = 0;         // size of the largest expert
    const PackExperts& expert(int layer, int id) const { const auto m = mixed.find(layer); return m == mixed.end() ? experts[layer] : m->second.ways[m->second.of[id]]; }  // its parts; where it begins says expert_off()
    uint64_t expert_size(int layer, int id = 0) const { const auto& p = expert(layer, id).part[2]; return align_up(p.off + p.bytes, kPage); }  // on disk
    uint64_t expert_off(int layer, int id) const { const auto m = mixed.find(layer); return experts[layer].off + (m == mixed.end() ? uint64_t(id) * expert_size(layer) : m->second.at[id]); }
    uint64_t layer_bytes(int layer) const { const auto m = mixed.find(layer); return m == mixed.end() ? expert_size(layer) * i("expert_count") : m->second.at.back(); }  // of all its experts
    void set_experts(int layer, const std::vector<PackExperts>& each);  // describes every expert of a layer; the places of the parts are set here, that of the layer stays
    void place_mixed(int layer);                                        // works out `at`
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

// What a program needs that writes model files in its own way, like make/repack.cpp.
inline constexpr const char *kPackMagic = "MKPACK01", *kMixedMagic = "MKPACK02", *kPartMagic = "MKPART01";  // with mixed layers, which engines before them must not read; while it is being written
inline const char* pack_magic(const PackDir& d) { return d.mixed.empty() ? kPackMagic : kMixedMagic; }
// The first page of the file. Then come the checksums and the weights, and at the end the directory. Earlier versions had no checksums
// and wrote only the first three fields.
struct PackHead { char magic[8]; uint64_t dir, dir_bytes, dir_sum, pieces; };
struct PackPiece { uint64_t off, bytes, sum; };  // a part of the file and its checksum

struct Digest {  // XXH64, but the last 32 bytes are filled up with zeros
    static constexpr uint64_t a = 0x9E3779B185EBCA87u, b = 0xC2B2AE3D27D4EB4Fu, c = 0x165667B19E3779F9u, d = 0x85EBCA77C2B2AE63u;
    uint64_t v[4] = {a + b, b, 0, 0 - a}, n = 0;
    static uint64_t turn(uint64_t x, int k) { return x << k | x >> (64 - k); }
    static uint64_t mix(uint64_t h, uint64_t x) { return turn(h + x * b, 31) * a; }
    void add(const void* data, uint64_t more) {  // a multiple of 32 bytes, except the last time
        const auto* p = static_cast<const uint8_t*>(data); n += more;
        for (uint64_t i = 0; i < more; i += 32) { uint64_t x[4] = {}; if (more - i >= 32) std::memcpy(x, p + i, 32); else std::memcpy(x, p + i, more - i); for (int k = 0; k < 4; k++) v[k] = mix(v[k], x[k]); }
    }
    uint64_t sum() const {
        uint64_t h = turn(v[0], 1) + turn(v[1], 7) + turn(v[2], 12) + turn(v[3], 18); for (uint64_t x : v) h = (h ^ mix(0, x)) * a + d;
        h += n; h = (h ^ h >> 33) * b; h = (h ^ h >> 29) * c; return h ^ h >> 32;
    }
};
PackHead read_pack_head(const File& f);
std::vector<PackPiece> read_pack_pieces(const File& f);  // in the order of their places
void check_pack_target(const std::vector<std::string>& paths, const std::string& out_path);  // throws if writing there would cost anybody a file, such as one of `paths`

const std::vector<std::string>& known_architectures();  // see open_model.cpp
void check_supported(const std::string& arch);
void check_settings(const PackDir& d);  // throws if the model has a setting the engine does not follow; see open_model.cpp
void write_pack(const std::vector<std::string>& gguf_paths, const std::string& out_path, int threads, const std::function<void(double)>& progress = {});  // told the finished share instead of printing
// Compares a model file with its checksums and throws if something has changed. False: it has none, being from an earlier version.
bool verify_pack(const std::string& path);

// Gives everything its place in a model file. The order of the calls is the order in the file; settings and texts are put into dir directly.
class PackLayout {
public:
    PackDir dir; std::vector<PackPiece> pieces; uint64_t end = kPage;
    void mat(const std::string& name, PackMat m);  // m.off is set here
    void vec(const std::string& name, uint64_t n);
    void table(PackRows& to, uint32_t type, int width, uint64_t rows);  // to: dir.embed or dir.ngram
    void experts(int layer, const std::vector<PackExperts>& each);      // where expert x of the layer begins says dir.expert_off(layer, x)
    uint64_t settle();                                                  // to be called once, after the last one: only then the places are known. Returns by how much they have moved
    uint64_t size() const;                                              // of the whole file
private:
    uint64_t add(uint64_t bytes, uint64_t each);
};
// Writes that file, in any order and with pauses. It is called OUT.part and has no valid header until finish() has given it its name.
class PackWriter {
public:
    PackWriter(const std::string& out_path, PackLayout settled, uint64_t source);  // goes on with what an earlier one has left of the same layout and source, a number that tells one model from another
    const std::string& note() const { return note_; }  // of the last keep(), also of the earlier writer; empty: nothing is there yet
    void write(const void* p, uint64_t n, uint64_t off);  // from any thread. What is never written is zero
    void keep(const std::string& note);  // once it returns, all that has been written survives a power failure, together with this note of up to 996 bytes
    void finish(const std::function<void(double)>& progress = {});  // reads all of it once for the checksums
    static std::string kept(const std::string& out_path);  // the note, without going on
private:
    PackLayout L;
    File out_; std::string to_, note_; uint64_t whose_ = 0, turn_ = 0;
};
// Which weights of a GGUF file go where: `rows` rows from row `first` on to `off`. As a matrix if m has inputs, else as float32 if `floats`, else as they are.
struct PackTake { const GTensor* t; uint64_t first, rows; PackMat m; uint64_t off; bool floats = false; int layer = -1; };  // layer: of an expert
struct OwnExperts { std::map<int, std::vector<PackExperts>> layers; std::vector<float> tables; };  // layers: every expert; parts with inputs take the place of the file's, for all experts or none. tables: for ring.tables
struct PackPlan { PackLayout layout; std::vector<PackTake> takes; };  // settled; the takes in the order of the file
PackPlan plan_model(const Gguf& g, const std::function<bool(const GTensor&)>& fits16, const OwnExperts& own = {});  // fits16: whether a float matrix can be stored as bfloat16 without loss. There are no takes for what is our own
bool exact16(uint32_t type, const uint8_t* p, uint64_t bytes);  // the same of weights in F32, F16 or BF16
void pack_rows(const PackTake& k, const uint8_t* raw, int rows, uint8_t* dst);  // converts rows of a matrix, beginning with one whose number is a multiple of 16; dst is zero

class ThreadPool;
void on_all(ThreadPool& pool, int n, int grain, const std::function<void(int, int)>& f);  // f(first, end) for all of them; what one throws comes out here

PackDir plan_pack(const Gguf& g);  // the directory that the model file would get; float32 matrices may turn out smaller
PackDir read_pack_dir(const File& f);
std::string pack_dir_bytes(const PackDir& d);  // as it stands in the file
uint64_t digest(const void* p, uint64_t n);  // the checksum that model files have, of anything
uint64_t pack_mark(const File& f);  // tells this model from others, even if their files are of the same size

}  // namespace mk
