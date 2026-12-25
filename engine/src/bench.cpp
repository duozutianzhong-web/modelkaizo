// Does a longer conversation cost more? Measures memory and time per token at growing lengths.
#include <algorithm>
#include <cstdio>

#include "decode.h"
#include "model.h"

namespace mk {

void bench_context(Model& m, const std::vector<int>& ids, const std::string& dir, const std::vector<int64_t>& sizes, int gen, bool keep) {
    auto s = m.new_state(dir + "/bench"); const int V = m.vocab_out(), n = (int)ids.size() / 16 * 16; std::vector<float> lg(V);
    for (int i = 0; i < n; i += m.opt.max_batch) m.forward(*s, &ids[i], std::min(m.opt.max_batch, n - i), lg.data(), 1);
    m.accept(*s, (int)s->fresh.size()); double first = 0, first_rss = 0;
    std::printf("%10s %10s %10s %8s | %9s %9s %9s %9s %9s | %7s\n", "tokens", "in memory", "ms/token", "change", "attention", "of which", "SSD wait", "blocks", "RAM GB", "change"); std::printf("%53s %9s %9s %9s\n", "", "index", "", "read");
    for (int64_t len : sizes) {
        if (len > s->len()) m.stretch(*s, len / 16 * 16, len);
        Sampling sp; sp.temperature = 0; Decoder d(m, sp, 1); bool ended = false; int k = ids[0]; d.most = 0; d.echo = false;
        auto run = [&](int count) { for (int i = 0; i < count; i++) k = d.step(*s, k, [](int) { return true; }, ended); };
        run(gen); m.time = {}; m.ws->stats = {}; if (s->disk()) *s->disk() = {}; const double t0 = now_s(); run(gen); const double ms = (now_s() - t0) * 1000 / gen, rss = rss_bytes() / 1e9;
        const auto disk = s->disk() ? *s->disk() : KvStore::Stats{};
        if (!first) { first = ms; first_rss = rss; }
        std::printf("%10lld %10lld %10.1f %+7.1f%% | %9.2f %9.2f %9.2f %9.1f %9.3f | %+6.1f%%\n", (long long)s->len(), (long long)s->mem_len, ms, (ms / first - 1) * 100, m.time.attn * 1000 / gen, m.time.index * 1000 / gen, disk.wait_s * 1000 / gen, double(disk.misses) / gen, rss, (rss / first_rss - 1) * 100); std::fflush(stdout);
        while (s->len() % 16) run(1);
    }
    if (keep) m.save(*s, dir + "/bench.state");
}

}  // namespace mk
