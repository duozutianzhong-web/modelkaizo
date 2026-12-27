// The experts of a pass on the graphics card: those that lie there (gpu_experts.h) and their products (gpu_products.h), as GpuPass wants them.
#pragma once
#include <optional>

#include "gpu_experts.h"
#include "gpu_pass.h"
#include "gpu_products.h"

namespace mk {

class GpuMoe final : public GpuExperts {
public:
    static bool takes(const WeightStore& ws, const Config& c);
    // before: called with the layer whenever a pass waits for experts, may break it off
    GpuMoe(Gpu& g, WeightStore& ws, const Config& c, ThreadPool* pool = nullptr, std::function<void(int)> before = {});
    void open(uint64_t bytes);  // takes at most so much of the card's memory for them. Before the first pass, once everything else has its place there; throws GpuError if a pass would not fit
    static uint32_t words(const Config& c, int layers) { return CardExperts::kTable + uint32_t(layers) * CardExperts::kEach + room(c); }  // GpuPass::Size::words
    void look(int layer, uint32_t stage, uint32_t picks, int n, uint32_t x, uint32_t record) override { store->look(layer, stage, picks, n, x, record); }
    void supply(int layer, const GpuRun::Report& r) override { if (before_) before_(layer); store->supply(layer, r); }
    void compute(int layer, uint32_t picks, uint32_t record, int n, uint32_t outs) override;
    void done(int tokens, bool whole) override { if (whole) store->used(); store->done(tokens); }
    std::optional<CardExperts> store;

private:
    static constexpr int kPairs = ExpertProducts::kTokens * ExpertProducts::kRanks;
    static uint32_t room(const Config& c) { return uint32_t(kPairs * (2 * align_up(c.ff, kRows) + Gpu::input_bytes(Fmt::K5, int(align_up(c.ff, kSuper))) / 4)); }
    Gpu& g_; WeightStore& ws_; const Config c_; ThreadPool* pool_; std::function<void(int)> before_; const int layers_; ExpertProducts products_; GpuMix mix_;  // of mix_ only act()
};

}  // namespace mk
