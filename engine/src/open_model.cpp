// Picks the implementation that fits a model file.
#include "qwen4.h"
#include "transformer.h"

namespace mk {

const std::vector<std::string>& known_architectures() {
    static const auto v = [] { auto r = Transformer::architectures(); r.insert(r.begin(), "qwen4exp"); return r; }(); return v;
}
std::unique_ptr<Model> open_model(const Options& o) {
    std::string arch; { File f; f.open(o.path); arch = read_pack_dir(f).text("architecture"); }
    if (arch == "qwen4exp") return std::make_unique<Qwen4>(o);
    return std::make_unique<Transformer>(o);
}

}  // namespace mk
