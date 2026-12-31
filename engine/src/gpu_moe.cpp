#include "gpu_moe.h"

namespace mk {

GpuMoe::GpuMoe(Gpu& g, WeightStore& ws, const Config& c, uint64_t bytes, ThreadPool* pool, uint64_t ground, uint64_t besides, uint64_t instead) : store(g, ws, int(ws.dir.experts.size()), bytes, pool, ground, besides, instead), g_(g), ws_(ws), ff_(c.ff), products_(g), mix_(g, {c.dim, c.experts, c.top_k, 0}, 1), many_(store, ws, int(ws.dir.experts.size())) {
    if (c.top_k != ExpertProducts::kRanks) throw GpuError("a model of a size the card's programs do not know");
    for (int l = 0; l < int(ws.dir.experts.size()); l++) {
        const PackExperts& e = ws.dir.experts[l]; if (ws.dir.mixed.count(l) || !ExpertProducts::takes(e)) throw GpuError("experts in a layout that the card's programs do not know");
        std::vector<ExpertProducts::Shelf> s; for (auto& x : store.shelves(l)) s.push_back({x.at, x.first, x.end}); products_.lie(l, std::move(s), ws.dir.expert_size(l));
    }
}
void GpuMoe::compute(int layer, uint32_t picks, uint32_t record, int n, uint32_t outs) {
    const PackExperts& e = ws_.dir.experts[layer]; const PackMat &up = e.part[1], &down = e.part[2]; const int pairs = n * ExpertProducts::kRanks; const ExpertProducts::Which w{picks, CardExperts::kTable, layer, e};
    const uint32_t F = uint32_t(up.nr), gate_at = store.end(), up_at = gate_at + kPairs * F, in = up_at + kPairs * F, step = uint32_t(Gpu::input_bytes(down.fmt, down.nc) / 4);
    store.head(); products_.gate_up(w, n, record, uint32_t(Gpu::input_bytes(up.fmt, up.nc) / 4), gate_at, up_at); g_.then();
    mix_.act(gate_at, up_at, F, pairs, ff_, down.fmt, down.nc, in); g_.then(); products_.down(w, n, in, step, outs);
}

}  // namespace mk
