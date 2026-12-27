#include "gpu_run.h"

#include <cstring>

namespace mk {

int GpuRun::run() {
    int lists = 0; const size_t head = offsetof(Report, missing); static_assert(sizeof(Report) == size_t(kReport) * 4);
    for (size_t from = 0; from < stages_.size();) {
        g_.begin(true); std::memset(g_.there(), 0, head); g_.up(0, head); g_.then();
        for (size_t i = from; i < stages_.size(); i++) stages_[i].record(uint32_t(i) + 1);
        g_.down(0, sizeof(Report)); g_.run(); lists++;
        Report r; std::memcpy(&r, g_.back(), sizeof r); if (!r.stage) break;
        if (r.stage <= from || r.stage > stages_.size() || !stages_[r.stage - 1].supply || r.count > std::size(r.missing)) throw GpuError("the graphics card failed: a report that makes no sense");
        stages_[r.stage - 1].supply(r); from = r.stage;
    }
    return lists;
}

}  // namespace mk
