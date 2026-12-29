// A whole pass as one list for the graphics card. What a list needs is known only while it runs: which experts, which blocks of the
// attention memory. If something is not on the card, the program that finds out says so in the report, and all the programs after it do
// nothing. Then the engine brings it, and a second list goes on behind that place. So a pass takes one list, and one more for each stop;
// on a slow card more, see GpuShare, and more where stops are frequent, as the card has to go through all that comes after one.
#pragma once
#include <functional>

#include "gpu.h"

namespace mk {

class GpuRun {
public:
    static constexpr uint32_t kReport = 8256;  // words at the beginning of the room for vectors: number of the stage that stopped (0: none), how many are missing, which. As many as 16 tokens can miss
    struct Report { uint32_t stage, count; uint32_t missing[kReport - 2]; };
    // Stages in the order of the pass. record: adds the steps, the last of which must be finished by a then() of its own. `stage` is what a program writes
    // into word 0 when it stops. supply: brings what the report names; null if the stage never stops. What it reads from back() besides, the
    // stage itself has to send with down(). The next list begins with the stage after it. The first stage only sends what the pass starts with: its
    // time says nothing about the others.
    struct Stage { std::function<void(uint32_t stage)> record; std::function<void(const Report&)> supply; };
    explicit GpuRun(Gpu& g) : g_(g) {}
    void add(Stage s) { stages_.push_back(std::move(s)); }
    GpuShare share{4};  // stages
    void clear() { stages_.clear(); }
    int run();  // all of them; returns how many lists it took. Results that a stage sends with down() are in back() afterwards
private:
    Gpu& g_; std::vector<Stage> stages_; double done_ = 0, stops_ = 0;  // stages and stops of the latest lists
};

}  // namespace mk
