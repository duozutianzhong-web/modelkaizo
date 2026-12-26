// Finds out while writing how many threads are worth it: fewer than all when other programs keep cores busy, or when the RAM is the
// limit. A thread the system puts aside in the middle of its piece makes the others wait, so one less can be faster by a third.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace mk {

class Crew {
public:
    static constexpr int kTokens = 16;  // longer passes take all threads and tell nothing
    explicit Crew(int most) : known_(size_t(most) + 1) {}
    // How many threads the next pass gets: the fewest that take at most 3% longer than the best number. Its neighbours are tried again
    // from time to time, one more soon after a change to fewer, because a short disturbance may have caused that, then ever later.
    // Where the threads got fewer processors than they are, as many threads as processors come first.
    int next() {
        if (trial_ && trials_-- > 0) return trial_;
        const int most = (int)known_.size() - 1; trial_ = 0; if (pass_ < (got_ < most - 0.7 ? 3 : 8)) return most;
        double best = 1e30; for (auto& k : known_) if (k.at >= 0) best = std::min(best, k.cost);
        int now = 1; while (known_[now].at < 0 || known_[now].cost > 1.03 * best) now++;
        if (now != now_) { wait_ = now < now_ ? 4 : 32; now_ = now; }
        if (now < most && pass_ - known_[now + 1].at > wait_) { trial_ = now + 1; wait_ = std::min(2 * wait_, 64); }
        else if (now > 1 && (known_[now - 1].at < 0 || pass_ - known_[now - 1].at > 150)) { trial_ = std::clamp((int)std::lround(got_), 1, now - 1); if (known_[trial_].at >= 0 && pass_ - known_[trial_].at <= 150) trial_ = now - 1; }
        if (!trial_) return now;
        trials_ = 1; return trial_;
    }
    // What a pass of `tokens` on `threads` took, without the waiting for the SSD, and the processor time of all threads. A single slow
    // one does not count: other programs often disturb for a moment.
    void done(int threads, int tokens, double seconds, double cpu) {
        Known& k = known_[threads]; Usual& u = usual_[tokens]; pass_++;
        if (pass_ == 1) for (int n = 1; n <= kTokens; n++) usual_[n].time = seconds * (2.5 + n) / (2.5 + tokens);  // a first guess
        const double x = seconds / u.time, had = cpu / seconds;
        if (k.at < 0 || pass_ - k.at > 3) { k.cost = k.last = x; k.seen = 1; }
        else { const double y = std::min(x, std::max(k.last, k.cost)); k.cost = ++k.seen == 2 ? std::min(k.cost, x) : k.cost + (y - k.cost) * 0.25; k.last = x; }
        u.time += (seconds / k.cost - u.time) / std::min(++u.seen, 20); k.at = pass_;
        got_ = pass_ == 1 || threads != at_ ? had : got_ + (had - got_) * 0.3; at_ = threads;
    }

private:
    struct Known { double cost = 0, last = 0; int64_t at = -1; int seen = 0; };  // of a pass, compared to what is usual for its tokens; when last seen
    std::vector<Known> known_; struct Usual { double time = 0; int seen = 0; } usual_[kTokens + 1];
    int64_t pass_ = 0; int trial_ = 0, trials_ = 0, now_ = 0, wait_ = 32, at_ = 0; double got_ = 0;  // got_: processors that at_ threads had
};

}  // namespace mk
