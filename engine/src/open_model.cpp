// Picks the implementation that fits a model file.
#include "glm5.h"
#include "qwen4.h"
#include "transformer.h"

namespace mk {

const std::vector<std::string>& known_architectures() {
    static const auto v = [] { auto r = Transformer::architectures(); r.insert(r.begin(), {"qwen4exp", "glm5-next"}); return r; }(); return v;
}
std::unique_ptr<Model> open_model(const Options& o) {
    std::string arch; { PackDir own; if (!o.hollow) { File f; f.open(o.path, kOneWay); own = read_pack_dir(f); } const PackDir& d = o.hollow ? *o.hollow : own; arch = d.text("architecture"); const int64_t most = (int64_t)d.tokens.size(); if (most < 16 || d.rows("output.weight") < most || (int64_t)d.embed.rows < most || d.embed.dim != d.i("embedding_length")) throw std::runtime_error("the model file lacks a part of its vocabulary"); }
    if (arch == "qwen4exp") return std::make_unique<Qwen4>(o);
    if (arch == "glm5-next") return std::make_unique<Glm5>(o);
    return std::make_unique<Transformer>(o);
}

}  // namespace mk
