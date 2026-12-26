// Finds out while writing how many threads are worth it: fewer than all when other programs keep cores busy, or when the RAM is the
// limit. A thread the system puts aside in the middle of its piece makes the others wait, so one less can be faster by a third.
#pragma once
#include <algorithm>
#include <cstdint>
#include <vector>

namespace mk {

class Crew {
public:
    static constexpr int kTokens = 16;  // longer passes take all threads and tell nothing
    explicit Crew(int most) : known_(size_t(most) + 1) {}
    // How many threads the next pass gets: the fewest that take at most 3% longer than the best number. Its neighbours are tried again
    // from time to time, more of them more often, because fewer get their turn as soon as the present number becomes slow.
    int next() {
        if (trial_ && trials_-- > 0) return trial_;
        const int most = (int)known_.size() - 1; trial_ = 0; if (pass_ < 8) return most;
        double best = 1e30; for (auto& k : known_) if (k.at >= 0) best = std::min(best, k.cost);
        int now = 1; while (known_[now].at < 0 || known_[now].cost > 1.03 * best) now++;
        if (now < most && pass_ - known_[now + 1].at > 32) trial_ = now + 1; else if (now > 1 && (known_[now - 1].at < 0 || pass_ - known_[now - 1].at > 150)) trial_ = now - 1;
        if (!trial_) return now;
        trials_ = 1; return trial_;
    }
    // What a pass of `tokens` on `threads` took, without the waiting for the SSD.
    void done(int threads, int tokens, double seconds) {
        Known& k = known_[threads]; Usual& u = usual_[tokens]; pass_++;
        if (pass_ == 1) { k = {1, 1}; for (int n = 1; n <= kTokens; n++) usual_[n].time = seconds * (2.5 + n) / (2.5 + tokens); }  // a first guess
        const double x = seconds / u.time;
        if (k.at < 0) k.cost = x; else k.cost += (std::min(x, 2 * k.cost) - k.cost) * (pass_ - k.at > 8 ? 1 : 0.25);
        u.time += (seconds / k.cost - u.time) / std::min(++u.seen, 20); k.at = pass_;
    }

private:
    struct Known { double cost = 0; int64_t at = -1; };  // of a pass, compared to what is usual for its tokens; when last seen
    std::vector<Known> known_; struct Usual { double time = 0; int seen = 0; } usual_[kTokens + 1];
    int64_t pass_ = 0; int trial_ = 0, trials_ = 0;
};

}  // namespace mk
