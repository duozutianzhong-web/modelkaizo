// The original model's weights, under the names and in the shapes that our model files have. Read in ranges from the hub and kept in a folder.
#pragma once
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "gguf.h"
#include "json.h"

namespace mk {

class Original {
public:
    explicit Original(const std::string& folder);  // what has been read stays there; clear() removes it
    // Rows [first, first + n) of a matrix, the public change of rank 2 included. expert: of ffn_gate_exps, ffn_up_exps and ffn_down_exps
    std::vector<float> rows(const std::string& name, int64_t first, int64_t n, int expert = 0);
    void whole(int layer);  // reads all experts of a layer at once; rows() is then for several threads
    void clear();

private:
    struct Tensor { std::string file; uint64_t off; std::vector<int64_t> shape; };
    std::string file(const std::string& name) const { return folder_ + "/" + name + ".bf16"; }
    void fetch(const std::string& name, int64_t first, int64_t n, const std::string& to);
    std::string get(const std::string& url, uint64_t off, uint64_t n);
    const Tensor& tensor(const std::string& name);
    std::vector<float> read(const std::string& name, int64_t first, int64_t n);  // of the original, rows of the last dimension
    void change(const std::string& name, int64_t first, int64_t n, int expert, std::vector<float>& w);
    std::string folder_;
    std::map<std::string, std::string> where_;  // tensor -> file
    std::map<std::string, Tensor> tensors_;
    std::unique_ptr<Gguf> change_;
};

}  // namespace mk
