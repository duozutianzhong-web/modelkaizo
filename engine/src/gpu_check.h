#pragma once
#include <string>

namespace mk {

// Tells what graphics cards there are, compares their matrix products with those of the scalar kernels, bit for bit, and measures them.
// With a model also on its own matrices. False if one computes something else. none: set if there is no card at all.
bool check_gpu(const std::string& model, bool* none = nullptr);

}  // namespace mk
