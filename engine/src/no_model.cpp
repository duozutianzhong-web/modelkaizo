// What stands in the place of the model while there is none: conversations, notes and settings need only somebody to ask what it is called.
#include "model.h"

namespace mk {
namespace {
struct NoModel : Model {
    explicit NoModel(const Options& o) : Model(o) { opt.context = 1048576; }
    [[noreturn]] static void none() { throw std::runtime_error("モデルがありません。「設定」からダウンロードしてください。"); }
    std::unique_ptr<State> new_state(const std::string&, const Vault&) override { none(); }
    std::vector<Memory> memory_files(uint64_t) const override { return {}; }
    uint64_t state_bytes() const override { return 0; }
    void forward(State&, const int*, int, float*, int) override { none(); }
    void accept(State&, int) override { none(); }
    void save(State&, const std::string&, const Vault&) override { none(); }
    void load(State&, const std::string&, const Vault&) override { none(); }
};
}  // namespace
std::unique_ptr<Model> no_model(Options o) { auto d = std::make_shared<PackDir>(); d->texts["splitting"] = "gpt-2"; o.path.clear(); o.hollow = d; o.threads = 1; return std::make_unique<NoModel>(o); }
}  // namespace mk
