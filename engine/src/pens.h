// Parts of an answer that do not depend on each other, written side by side.
#pragma once
#include "decode.h"

namespace mk {

// Writes one text after `common` for each part, whose own beginning is parts[i] (at least one token). Up to `most` parts take turns token by
// token in the same passes, fewer if the RAM budget has no room for more conversations; a part that ends makes room for the next one, and the
// last one goes on with guesses. take(part, token) gets every token and returns false when that part is to end with it. What it throws ends all.
// Each part has random numbers of its own, so its text is the same however many are written at once. `common` stays as it is.
// reading(n) is told before so many tokens of a part's beginning are read, and may throw, too.
// Returns how many were written at once at most; 0: nothing was written, as there is no room for one. Only for models that can_share().
int write_parts(Model& m, State& common, const std::vector<std::vector<int>>& parts, int most, const Sampling& s, uint64_t seed, const std::function<bool(int, int)>& take, const std::function<void(int)>& reading = [](int) {});

}  // namespace mk
