#include "gpu_long.h"

#include <algorithm>
#include <memory>
#include <numeric>

#include "gpu_products.h"

namespace mk {

int LongExperts::bring(int layer, const uint32_t* picks, int n) {
    const int all = ws_.experts(), R = ExpertProducts::kRanks; const size_t room = size_t(store_.places(layer)); std::vector<char> in(all, 0); size_t have = 0; int t = 0;
    for (; t < n; t++) {
        size_t more = 0; for (int r = 0; r < R; r++) { const uint32_t id = picks[t * 2 * R + r]; if (id >= uint32_t(all)) throw GpuError("the graphics card failed: an expert that does not exist"); more += !in[id]; }
        if (have + more > room) break;
        have += more; for (int r = 0; r < R; r++) in[picks[t * 2 * R + r]] = 1;
    }
    // As if look() had found out: which ones the layer needs stands where it leaves that.
    const auto report = std::make_unique<GpuRun::Report>(); auto* words = &report->stage; const uint32_t bits = CardExperts::kTable - uint32_t(layers_ - layer) * CardExperts::kEach / 32;
    for (int id = 0; id < all; id++) if (in[id]) { words[bits + id / 32] |= 1u << id % 32; if (!store_.holds(layer, id)) report->missing[report->count++] = uint32_t(id); }
    if (report->count) store_.supply(layer, *report);
    needed_ = have; return t;
}
// In a long text nearly every expert is used, and what the answer needs are those that are used often. While the text is read the uses before it decide what stays, which are the same
// for all layers; afterwards its own count, slice by slice. Replay of three texts of 1,000 tokens: RESEARCH.md, section 10.
void LongExperts::count(int layer, const uint32_t* picks, int n) {
    constexpr int R = ExpertProducts::kRanks, S = 16;
    for (int a = 0; a < n; a += S) {
        auto& ids = uses_.emplace_back(Uses{layer, {}}).ids; for (int i = a * R; i < std::min(n, a + S) * R; i++) ids.push_back(int(picks[i / R * 2 * R + i % R]));
        std::sort(ids.begin(), ids.end()); ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    }
}
void LongExperts::done(int tokens) {
    if (uses_.empty()) return;
    for (int t = 0; t < tokens; t++) ws_.tick();
    for (auto& u : uses_) ws_.used(u.layer, u.ids.data(), int(u.ids.size()));
    uses_.clear();
}
void LongExperts::expect(int layer) {  // as many as the layer before needed, those that were used most
    std::vector<int> ids(ws_.experts()); std::iota(ids.begin(), ids.end(), 0); std::vector<double> w(ids.size()); for (int id : ids) w[id] = ws_.worth(layer, id, layer);
    std::stable_sort(ids.begin(), ids.end(), [&](int a, int b) { return w[a] > w[b]; }); ids.resize(std::min(ids.size(), needed_)); std::erase_if(ids, [&](int id) { return store_.holds(layer, id) || ws_.resident(layer, id); });
    if (!ids.empty()) ws_.prefetch(layer, ids.data(), int(ids.size()));
}

}  // namespace mk
