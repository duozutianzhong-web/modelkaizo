#include "gpu_run.h"

#include <cstring>

namespace mk {

int GpuRun::run() {
    int lists = 0; const double all = double(stages_.size()); const size_t head = offsetof(Report, missing); static_assert(sizeof(Report) == size_t(kReport) * 4);
    for (size_t from = 0; from < stages_.size();) {
        g_.begin(true); std::memset(g_.there(), 0, head); g_.up(0, head); g_.then();
        const size_t end = from + size_t(std::clamp(share.most, 1.0, all - double(from))); for (size_t i = from; i < end; i++) stages_[i].record(uint32_t(i) + 1);
        g_.down(0, sizeof(Report)); g_.run(); lists++;
        Report r; std::memcpy(&r, g_.back(), sizeof r); share.ran(double((r.stage ? r.stage : end) - std::max<size_t>(from, 1)), g_.took()); if (!r.stage) { from = end; continue; }
        if (r.stage <= from || r.stage > end || !stages_[r.stage - 1].supply || r.count > std::size(r.missing)) throw GpuError("the graphics card failed: a report that makes no sense");
        stages_[r.stage - 1].supply(r); from = r.stage;
    }
    return lists;
}

}  // namespace mk
