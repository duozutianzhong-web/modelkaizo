#include "gpu_moe.h"

namespace mk {

bool GpuMoe::takes(const WeightStore& ws, const Config& c) {
    if (c.top_k != ExpertProducts::kRanks || c.experts > ExpertProducts::kIds || !ws.dir.mixed.empty()) return false;
    for (auto& e : ws.dir.experts) if (!ExpertProducts::takes(e)) return false;
    return true;
}
GpuMoe::GpuMoe(Gpu& g, WeightStore& ws, const Config& c, ThreadPool* pool, std::function<void(int)> before)
    : g_(g), ws_(ws), c_(c), pool_(pool), before_(std::move(before)), layers_(int(ws.dir.experts.size())), products_(g), mix_(g, {c.dim, c.experts, c.top_k, 0}, 1) {
    if (!takes(ws, c)) throw GpuError("experts of a kind that the card's programs do not know");
}
void GpuMoe::open(uint64_t bytes) {
    store.emplace(g_, ws_, layers_, bytes, pool_);
    for (int l = 0; l < layers_; l++) { std::vector<ExpertProducts::Shelf> s; for (auto& x : store->shelves(l)) s.push_back({x.at, x.first, x.end}); products_.lie(l, std::move(s), ws_.dir.expert_size(l)); }
}
void GpuMoe::compute(int layer, uint32_t picks, uint32_t record, int n, uint32_t outs) {
    const PackExperts& e = ws_.dir.experts[layer]; const PackMat &up = e.part[1], &down = e.part[2]; const int pairs = n * ExpertProducts::kRanks; const ExpertProducts::Which w{picks, CardExperts::kTable, layer, e};
    const uint32_t F = uint32_t(up.nr), gate_at = store->end(), up_at = gate_at + kPairs * F, in = up_at + kPairs * F, step = uint32_t(Gpu::input_bytes(down.fmt, down.nc) / 4);
    store->head(); products_.gate_up(w, n, record, uint32_t(Gpu::input_bytes(up.fmt, up.nc) / 4), gate_at, up_at); g_.then();
    mix_.act(gate_at, up_at, F, pairs, c_.ff, down.fmt, down.nc, in); g_.then(); products_.down(w, n, in, step, outs);
}

}  // namespace mk
