#include "gpu_moe.h"

#include <algorithm>
#include <numeric>

namespace mk {

GpuMoe::GpuMoe(Gpu& g, WeightStore& ws, const Config& c, uint64_t bytes, ThreadPool* pool, uint64_t ground, uint64_t besides) : store(g, ws, int(ws.dir.experts.size()), bytes, pool, ground, besides), g_(g), ws_(ws), ff_(c.ff), products_(g), mix_(g, {c.dim, c.experts, c.top_k, 0}, 1) {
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

int GpuMoe::bring(int layer, const uint32_t* picks, int n) {
    const int all = ws_.experts(), R = ExpertProducts::kRanks; const size_t room = size_t(store.places(layer)); std::vector<char> in(all, 0); size_t have = 0; int t = 0;
    for (; t < n; t++) {
        size_t more = 0; for (int r = 0; r < R; r++) { const uint32_t id = picks[t * 2 * R + r]; if (id >= uint32_t(all)) throw GpuError("the graphics card failed: an expert that does not exist"); more += !in[id]; }
        if (have + more > room) break;
        have += more; for (int r = 0; r < R; r++) in[picks[t * 2 * R + r]] = 1;
    }
    // As if look() had found out: which ones the layer needs stands where it leaves that.
    const auto report = std::make_unique<GpuRun::Report>(); auto* words = &report->stage; const uint32_t bits = CardExperts::kTable - uint32_t(int(ws_.dir.experts.size()) - layer) * CardExperts::kEach / 32;
    for (int id = 0; id < all; id++) if (in[id]) { words[bits + id / 32] |= 1u << id % 32; if (!store.holds(layer, id)) report->missing[report->count++] = uint32_t(id); }
    if (report->count) store.supply(layer, *report);
    needed_ = have; return t;
}
// In a long text nearly every expert is used, and what the answer needs are those that are used often. While the text is read the uses before it decide what stays, which are the same
// for all layers; afterwards its own count, slice by slice. Replay of three texts of 1,000 tokens: RESEARCH.md, section 10.
void GpuMoe::count(int layer, const uint32_t* picks, int n) {
    constexpr int R = ExpertProducts::kRanks, S = ExpertProducts::kTokens;
    for (int a = 0; a < n; a += S) {
        auto& ids = uses_.emplace_back(Uses{layer, {}}).ids; for (int i = a * R; i < std::min(n, a + S) * R; i++) ids.push_back(int(picks[i / R * 2 * R + i % R]));
        std::sort(ids.begin(), ids.end()); ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    }
}
void GpuMoe::done(int tokens, bool whole) {
    if (whole) store.used();
    store.done(); if (uses_.empty()) return;
    for (int t = 0; t < tokens; t++) ws_.tick();
    for (auto& u : uses_) ws_.used(u.layer, u.ids.data(), int(u.ids.size()));
    uses_.clear();
}
void GpuMoe::expect(int layer) {  // as many as the layer before needed, those that were used most
    std::vector<int> ids(ws_.experts()); std::iota(ids.begin(), ids.end(), 0); std::vector<double> w(ids.size()); for (int id : ids) w[id] = ws_.worth(layer, id, layer);
    std::stable_sort(ids.begin(), ids.end(), [&](int a, int b) { return w[a] > w[b]; }); ids.resize(std::min(ids.size(), needed_)); std::erase_if(ids, [&](int id) { return store.holds(layer, id) || ws_.resident(layer, id); });
    if (!ids.empty()) ws_.prefetch(layer, ids.data(), int(ids.size()));
}

}  // namespace mk
