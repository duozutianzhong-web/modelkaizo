#include "qwen4.h"

namespace mk {

std::unique_ptr<Model> open_model(const Options& o) { return std::make_unique<Qwen4>(o); }

}  // namespace mk
