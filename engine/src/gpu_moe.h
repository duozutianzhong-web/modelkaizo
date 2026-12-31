// The experts of a pass on the graphics card: those that lie there (gpu_experts.h) and their products (gpu_products.h), as GpuPass wants them.
#pragma once
#include "gpu_long.h"
#include "gpu_pass.h"
#include "gpu_products.h"

namespace mk {

class GpuMoe final : public GpuExperts {
public:
    // With at most `bytes` of the card's memory, and `ground`, `besides` and `instead` more, see CardExperts
    GpuMoe(Gpu& g, WeightStore& ws, const Config& c, uint64_t bytes, ThreadPool* pool = nullptr, uint64_t ground = 0, uint64_t besides = 0, uint64_t instead = 0);
    static uint32_t words(const Config& c, int layers) { return CardExperts::kTable + uint32_t(layers) * CardExperts::kEach + room(c); }  // GpuPass::Size::words
    void look(int layer, uint32_t stage, uint32_t picks, int n, uint32_t x, uint32_t record) override { store.look(layer, stage, picks, n, x, record); }
    void supply(int layer, const GpuRun::Report& r) override { store.supply(layer, r); }
    void compute(int layer, uint32_t picks, uint32_t record, int n, uint32_t outs) override;
    int bring(int layer, const uint32_t* picks, int n) override { return many_.bring(layer, picks, n); }
    void count(int layer, const uint32_t* picks, int n) override { many_.count(layer, picks, n); }
    void expect(int layer) override { many_.expect(layer); }
    void done(int tokens, bool whole) override { if (whole) store.used(); store.done(); many_.done(tokens); }
    void lend(const GpuAttention::Used& used) override { store.need(used); }
    CardExperts store;

private:
    static constexpr int kPairs = ExpertProducts::kTokens * ExpertProducts::kRanks;
    static uint32_t room(const Config& c) { return uint32_t(kPairs * (2 * align_up(c.ff, kRows) + Gpu::input_bytes(Fmt::K5, int(align_up(c.ff, kSuper))) / 4)); }
    Gpu& g_; WeightStore& ws_; const int ff_; ExpertProducts products_; GpuMix mix_;  // of mix_ only act()
    LongExperts many_;
};

}  // namespace mk
