// Where a long text is read: on the card, layer by layer if there is room for that, else in slices, for which experts that have no place there may come again and
// again; or here all at once with only the matrices there. Both are timed, the slower way again after kAgain tokens. Both compute right, but in their last
// bits they can differ, as the instruction sets of processors do; so they can within one conversation, which goes on from either.
#pragma once
#include <cstdint>

namespace mk {

struct Reading {
    static constexpr int kLong = 256, kWarm = 64, kAgain = 32768;
    struct Way { double seconds = 0; int64_t tokens = 0; double each() const { return seconds / double(tokens); } } way[2]; int64_t warm = 0, since = 0;  // way: there, here
    bool here(int left) const { return left >= kLong && way[0].tokens >= kLong && (!way[1].tokens || way[1].each() < way[0].each()); }
    bool slower() const { return way[0].tokens && way[1].tokens && way[1].each() < way[0].each(); }  // it is there, as far as is known
    void add(bool here, int n, double seconds) {
        const bool first = warm < kWarm; warm += n; if (first) return;  // they wait for programs to be made, be it one long text
        auto& w = way[here]; if (w.tokens >= 4 * kLong) { w.tokens /= 2; w.seconds /= 2; }
        w.tokens += n; w.seconds += seconds; if (way[0].tokens && way[1].tokens && (since += n) >= kAgain) { since = 0; way[way[0].each() < way[1].each()] = {}; }
    }
};

}  // namespace mk
