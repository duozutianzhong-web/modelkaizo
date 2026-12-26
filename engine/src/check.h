// `modelkaizo check FILE`: what a model is, whether the engine can run it, and what it needs. Reads only the description at the
// beginning of the file, never the weights.
#pragma once
#include <string>
#include <vector>

#include "json.h"

namespace mk {
// Problems are listed under "problems", each with its kind and a sentence for the user; without any the model can run.
Json check_model(const std::vector<std::string>& files, uint64_t ram);
std::string describe(const Json& checked);  // the same for people
}  // namespace mk
