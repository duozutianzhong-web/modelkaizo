// Passes that stop because something is not on the card, and go on once it is. Without a driver there is nothing to test (77).
#include <cmath>
#include <cstdio>
#include <cstring>

#include "gpu_run.h"
using namespace mk;
#include "gpu/words.inl"

int main() {
    std::string why; auto g = Gpu::open(0, 0, why); if (!g) { std::printf("%s\n", why.c_str()); return 77; }
    constexpr uint32_t kStages = 200, kAt = GpuRun::kReport; int bad = 0; auto expect = [&](bool ok, const char* what) { std::printf("%s: %s\n", what, ok ? "ok" : "NO"); bad += !ok; };
    g->work((kAt + 1) * 4); const int shader = g->shader(k_try_stop, sizeof k_try_stop); const Gpu::Block table = g->room(kStages * 4); GpuRun run(*g); std::vector<uint32_t> brought; int steps = 0;
    const auto value = [](uint32_t i) { return i * i + 7; }; const auto all = [&] {
        run.clear(); run.add({[&](uint32_t) { std::memset(g->there() + kAt * 4, 0, 4); g->up(kAt * 4, 4); g->then(); }, {}});
        for (uint32_t i = 0; i < kStages; i++) run.add({[&, i](uint32_t stage) { steps++; const uint32_t push[4] = {stage, i, table.at, kAt}; g->step(shader, {}, table.arena, push, sizeof push, 1); g->then(); g->down(kAt * 4, 4); }, [&](const GpuRun::Report& r) {
            // What was missing is done for the pass by the engine itself: the next list begins behind it.
            const uint32_t i = r.missing[0], x = value(i); brought.push_back(i); g->write({table.arena, table.at + i}, &x, 4); uint32_t y; std::memcpy(&y, g->back() + kAt * 4, 4);
            std::memcpy(g->there() + kAt * 4, &(y = y * 31 + x), 4); g->begin(); g->up(kAt * 4, 4); g->then(); g->run();
        }});
        run.add({[&](uint32_t) { g->then(); g->down(kAt * 4, 4); }, {}}); const int lists = run.run(); uint32_t got, want = 0; std::memcpy(&got, g->back() + kAt * 4, 4); for (uint32_t i = 0; i < kStages; i++) want = want * 31 + value(i);
        expect(got == want, "result"); return lists;
    };
    for (uint32_t i = 0; i < kStages; i++) if (i % 9 != 4) { const uint32_t x = value(i); g->write({table.arena, table.at + i}, &x, 4); }
    GpuShare share{4}; share.ran(4, 1e-4); bool ok = share.most == 32; share.ran(32, 1e-4); ok &= share.most == 256; share.ran(256, 0.8); ok &= std::abs(share.most - 32) < 1e-9; share.ran(0, 5); share.ran(1, 5); expect(ok && share.most < 1, "a slow card gets less at once, a fast one more");
    run.add({[&](uint32_t) { g->up(kAt * 4, 4); g->then(); }, {}}); run.run(); expect(run.share.most == 4, "nothing learned from what is only sent");
    const int first = all(); expect(first >= 23 && first <= 50 && brought.size() == 22 && brought[1] == 13, "stops once for each that is missing"); expect(steps <= int(kStages) * 3 / 2, "little is recorded behind a stop");
    for (int i = 0; i < 10; i++) all();
    expect(all() == 1 && brought.size() == 22, "soon one list if everything is there");
    return bad != 0;
}
