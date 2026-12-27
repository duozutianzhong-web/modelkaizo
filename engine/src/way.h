// How far a model has come on its whole way, as one figure: loading its files, checking the table by itself, and in the end what was made of the rest.
#pragma once
#include <algorithm>
#include "hub.h"

namespace mk {

class Way {
public:
    double done = 0, left = 0;  // 0..1, which never falls unless a file has to come again; seconds, 0 if nobody can tell yet
    uint64_t got = 0;           // bytes that have arrived
    // files: all that is loaded; alone: what of it stays as it is and is checked by itself; made: the size of what comes out of the rest
    Way(uint64_t files, uint64_t alone, uint64_t made) : files_(files), alone_(alone), made_(made) {}
    explicit Way(const Source& s) : Way(s.bytes(), s.table < 0 ? 0 : s.files[(size_t)s.table].bytes(), s.packed) {}
    void at(const Progress& p, double now) {  // now: in seconds
        const double dt = now - then_; const bool on = last_ == p.step && dt > 0; then_ = now; last_ = p.step;
        if (p.step == Progress::Broken || p.step == Progress::Changed) { got = checked_ = ready_ = 0; done = left = 0; return; }
        if (p.step == Progress::Loading || p.step == Progress::Waiting) {
            if (p.done >= got) { if (on && p.step == Progress::Loading) loads_.add(double(p.done - got), dt); got = p.done; }
            if (got > alone_) { checked_ = alone_; if (!rest_) rest_ = true, loads_.age = std::min(loads_.age, 10.0); }  // the rest is converted while it comes, at another speed
        } else if (uint64_t& n = p.all == alone_ ? checked_ : ready_; &n == &checked_ || got >= files_) {
            const uint64_t is = &n == &checked_ ? p.done : uint64_t(double(p.done) / double(std::max<uint64_t>(1, p.all)) * double(made_)); if (on && is >= n) (&n == &checked_ ? checks_ : reads_).add(double(is - n), dt); n = is;
        }
        done = std::max(done, std::min(1.0, (double(got) + kAlone * double(checked_) + kMade * double(ready_)) / std::max(1.0, double(files_) + kAlone * double(alone_) + kMade * double(made_))));
        left = p.step == Progress::Waiting || (got < files_ && loads_.is < 1e4) ? 0 : double(files_ - std::min(files_, got)) / std::max(1.0, loads_.is) + double(alone_ - std::min(alone_, checked_)) / std::max(1e6, checks_.is) + double(made_ - std::min(made_, ready_)) / std::max(1e6, reads_.is);
    }
private:
    static constexpr double kAlone = 0.4, kMade = 0.2;  // of the time that loading as many bytes takes, on the machines of GitHub, whose net is fast: at home it is less
    struct Rate { double is, age = 0; void add(double n, double dt) { age += dt; is += (n / dt - is) * std::min(1.0, dt / std::min(60.0, age)); } } loads_{0}, checks_{120e6}, reads_{400e6};  // over about a minute: what is converted meanwhile holds the loading up again and again
    uint64_t files_, alone_, made_, checked_ = 0, ready_ = 0; double then_ = 0; int last_ = -1; bool rest_ = false;
};

}  // namespace mk
