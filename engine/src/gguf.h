// Reader for (possibly split) GGUF files.
#pragma once
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "platform.h"

namespace mk {

enum GType : uint32_t {
    G_F32 = 0, G_F16 = 1, G_Q4_0 = 2, G_Q5_0 = 6, G_Q8_0 = 8, G_Q3_K = 11, G_Q4_K = 12, G_Q5_K = 13, G_Q6_K = 14,
    G_Q2_K = 10, G_IQ2_XXS = 16, G_IQ2_XS = 17, G_IQ2_S = 22, G_IQ3_XXS = 18, G_IQ4_NL = 20, G_IQ3_S = 21, G_IQ4_XS = 23, G_BF16 = 30,
    // Known by name and size, but not computed yet:
    G_Q4_1 = 3, G_Q5_1 = 7, G_IQ1_S = 19, G_I8 = 24, G_I16 = 25, G_I32 = 26, G_I64 = 27, G_F64 = 28, G_IQ1_M = 29, G_TQ1_0 = 34, G_TQ2_0 = 35, G_MXFP4 = 39, G_NVFP4 = 40, G_Q1_0 = 41, G_Q2_0 = 42, G_F8_E4M3 = 43,
};
const char* gtype_name(uint32_t t);
struct GTypeInfo { int block; int bytes; };  // block = weights per block
GTypeInfo gtype_info(uint32_t t);            // throws on types it does not know; see also choose_format()

struct GValue {
    int64_t i = 0;
    double f = 0;
    std::string s;
    std::vector<int64_t> ai;
    std::vector<double> af;
    std::vector<std::string> as;
};

struct GTensor {
    std::string name;
    std::vector<uint64_t> ne;  // ne[0] is the contiguous (input) dimension
    uint32_t type = 0;
    int file = 0;
    uint64_t offset = 0;  // absolute
    uint64_t row_bytes() const { auto t = gtype_info(type); return ne[0] / t.block * t.bytes; }
    uint64_t rows() const { uint64_t r = 1; for (size_t k = 1; k < ne.size(); k++) r *= ne[k]; return r; }
    uint64_t bytes() const { return row_bytes() * rows(); }
};

// Where the bytes of a file come from; path is what it is called.
struct GFile { std::string path; uint64_t size; std::function<void(void* dst, size_t n, uint64_t off)> read; };

// Adds the other files of a model split as NAME-00001-of-00003.gguf; throws if one is not there.
std::vector<std::string> gguf_parts(const std::vector<std::string>& paths);

class Gguf {
public:
    explicit Gguf(const std::vector<std::string>& paths);
    explicit Gguf(std::vector<GFile> from);  // need not lie on this computer: the headers are read, and weights when they are asked for
    const GTensor* find(const std::string& name) const;
    const GTensor& get(const std::string& name) const;
    bool has(const std::string& key) const { return kv.count(key) != 0; }
    const GValue& meta(const std::string& key) const;
    // Dequantises rows [r0, r0+n) to float.
    void read_rows_f32(const GTensor& t, uint64_t r0, uint64_t n, float* out) const;
    std::vector<float> read_f32(const GTensor& t) const;

    std::vector<std::unique_ptr<File>> files;  // none if they were given in another way
    std::vector<GFile> from;
    std::map<std::string, GValue> kv;
    std::map<std::string, GTensor> tensors;
    int64_t extra = 0;  // how many of them come from files for look-ahead layers alone

private:
    void read_headers();
};

float half_to_float(uint16_t h);
uint16_t float_to_half(float f);
int q3k_scale(const uint8_t* block, int sixteen);  // the pieces of a Q3_K block of 256 weights
int q3k_code(const uint8_t* block, int i);
void iq2_codes(uint32_t type, const uint8_t* block, int* code, int* scale);  // any 2-bit codebook kind; 256 codes, 16 scales
// Scalar decoding that defines the correct value of every supported format.
void dequant_row(uint32_t type, const uint8_t* src, float* dst, int64_t n);

}  // namespace mk
