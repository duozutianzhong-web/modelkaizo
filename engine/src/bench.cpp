// What limits the speed on this computer, and does a longer conversation cost more?
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <random>
#include <thread>

#include "decode.h"
#include "kernels.h"
#include "model.h"
#include "server.h"
#include "system_load.h"

namespace mk {

// Reads far more than the caches hold, one word of every line, a little ahead of itself as the kernels do. Returns the best rate in GB/s.
static double bench_memory() {
    const size_t kSize = size_t(3) << 28, kPart = size_t(1) << 20; const int all = std::max(1, (int)std::thread::hardware_concurrency()), cores = physical_cores();
    Buffer b(kSize); std::memset(b.p, 1, kSize); std::printf("%d cores, %d threads\n\nreading from RAM\n%8s %8s\n", cores, all, "threads", "GB/s");
    std::vector<int> counts; for (int t = 1; t < all; t += t < 4 ? 1 : t < 16 ? 2 : 8) counts.push_back(t); counts.push_back(all); if (cores < all) counts.push_back(cores);
    std::sort(counts.begin(), counts.end()); counts.erase(std::unique(counts.begin(), counts.end()), counts.end()); double top = 0;
    for (int t : counts) {
        ThreadPool pool(t); std::atomic<uint64_t> sum{0}; double best = 1e9;
        for (int round = 0; round < 7; round++) {
            const double t0 = now_s();
            pool.dynamic(int(kSize / kPart), 1, [&](int a, int e) {
                const auto* p = b.as<const uint64_t>(); uint64_t s = 0;
                for (size_t i = a * kPart / 8, end = e * kPart / 8; i < end; i += 32) { for (int k = 0; k < 32; k += 8) MK_PREFETCH(p + i + k + 256); s += p[i] + p[i + 8] + p[i + 16] + p[i + 24]; }
                sum.fetch_add(s, std::memory_order_relaxed);
            });
            best = std::min(best, now_s() - t0);
        }
        top = std::max(top, kSize / best / 1e9); if (sum.load() != 7 * (kSize / 64) * 0x0101010101010101u) throw std::runtime_error("the RAM returned something else than was written");
        std::printf("%8d %8.1f%s\n", t, kSize / best / 1e9, t == cores ? "  <- as many as cores, used for writing" : ""); std::fflush(stdout);
    }
    return top;
}

// Bytes per second from the SSD, in pieces as large as an expert, with so many threads.
static double bench_reads(const std::string& path, int n) {
    constexpr size_t kRead = 1300000 / kPage * kPage; File f; f.open(path, true); if (f.size() < 64 * kRead) return 0;
    const uint64_t places = (f.size() - kRead) / kPage; Buffer b(kRead * n); std::atomic<uint64_t> got{0}; std::atomic<bool> bad{false}; const double t = now_s(); std::vector<std::thread> th;
    for (int i = 0; i < n; i++) th.emplace_back([&, i] { std::mt19937_64 at(uint64_t(n * 100 + i)); try { while (now_s() < t + 0.4) { f.read_at(b.p + i * kRead, kRead, at() % places * kPage); got += kRead; } } catch (...) { bad = true; } });
    for (auto& x : th) x.join();
    if (bad) throw std::runtime_error("reading the model failed");
    return double(got) / (now_s() - t);
}

// How long one pass takes that works on several tokens at once, as when guesses are checked.
static void bench_passes(Model& m) {
    static const char* const kText =
        "A lighthouse keeper once wrote down everything that passed his window: ships, storms, birds, and the slow change of the light. After thirty years the books filled a whole wall. "
        "昔、小さな港町に時計を直す職人がいました。毎朝六時に店を開け、窓を拭き、湯を沸かしてから、預かった時計を一つずつ机に並べます。町の人は、遅れた時計よりも職人の話を楽しみに通っていました。\n"
        "def moving_average(values, width):\n    total, result = 0.0, []\n    for i, v in enumerate(values):\n        total += v\n        if i >= width:\n            total -= values[i - width]\n"
        "        if i >= width - 1:\n            result.append(total / width)\n    return result\n\n"
        "Water boils at a lower temperature on a mountain, because the air above it presses less. A cook in the Andes therefore waits longer for potatoes than one at the coast, unless the pot has a tight lid. "
        "光合成では、植物が光の力を使って水と二酸化炭素から糖を作り、酸素を外に出します。葉が緑に見えるのは、葉緑素が赤と青の光をよく吸い、緑の光をあまり吸わないからです。\n"
        "The committee met on Tuesday to discuss the new bridge. Costs had risen by twelve per cent since spring, mostly for steel, and two of the five members asked for a second offer before the vote. ";
    m.set_threads(m.pool.most(), false); const auto ids = m.tok.encode(kText); auto s = m.new_state(); const int V = m.vocab_out(), sizes[] = {1, 2, 4, 8, 16, 64}, times[] = {4, 2, 1, 1, 1, 1}; constexpr int kRounds = 6; size_t at = 0;
    struct Row { std::vector<double> ms; double wait = 0, read = 0; } rows[6]; std::vector<float> lg(size_t(64) * V); std::vector<int> in;
    for (int round = 0; round < kRounds; round++) for (int k = 0; k < 6; k++) for (int j = 0; j < times[k]; j++) {
        in.clear(); while ((int)in.size() < sizes[k]) in.push_back(ids[at++ % ids.size()]);
        m.time = {}; m.ws->stats = {}; const double t0 = now_s(); m.forward(*s, in.data(), sizes[k], lg.data(), sizes[k]); const double ms = (now_s() - t0) * 1000; m.accept(*s, sizes[k]);
        if (round) { rows[k].ms.push_back(ms); rows[k].wait += m.time.io_wait * 1000; rows[k].read += m.ws->stats.bytes_read / 1e6; }  // the first round only fills the cache
    }
    std::printf("\none pass, %s, %d threads\n%8s %8s %10s %12s %12s\n", m.K.name, m.pool.size(), "tokens", "ms", "ms/token", "SSD wait ms", "SSD read MB");
    for (int k = 0; k < 6; k++) { auto& r = rows[k]; std::sort(r.ms.begin(), r.ms.end()); const double n = (double)r.ms.size(), mid = r.ms[r.ms.size() / 2]; std::printf("%8d %8.1f %10.1f %12.1f %12.1f\n", sizes[k], mid, mid / sizes[k], r.wait / n, r.read / n); }
}

// What limits the speed here, and the speed that comes of it.
void bench_computer(const Options& o) {
    const double ram = bench_memory(), one = bench_reads(o.path, 1), many = bench_reads(o.path, 16); auto mp = open_model(o); Model& m = *mp;
    bench_passes(m); m.set_threads(m.pool.most(), true); SystemLoad load("."); load.measure();

    static const char* const kStart[] = {
        "The history of the lighthouse begins long before electricity. On rocky coasts, people lit fires on hills so that ships could find the harbour at night. In the following essay I describe how these fires became towers, who kept them burning, and why most of them stand empty today.\n\n",
        "# A small LRU cache in Python with tests\nimport time\nfrom collections import OrderedDict\n\nclass LRUCache:\n    \"\"\"Keeps the most recently used items.\"\"\"\n    def __init__(self, capacity):\n        self.capacity = capacity\n        self.items = OrderedDict()\n\n    def get(self, key, default=None):\n"};
    constexpr int kWrite = 128; double speed[2], wall = 0, cpu = 0, read = 0; std::vector<float> lg(m.vocab_out());
    for (int k = 0; k < 2; k++) {
        auto s = m.new_state(); const auto ids = m.tok.encode(kStart[k]); m.forward(*s, ids.data(), (int)ids.size(), lg.data(), 1); m.accept(*s, (int)ids.size());
        Sampling sp; sp.temperature = 0; Decoder d(m, sp, 1); bool ended = false; int at = d.pick(lg.data()); m.ws->stats = {}; const double t0 = now_s(), c0 = cpu_seconds();
        while (d.stats.tokens < kWrite) at = d.step(*s, at, [](int) { return true; }, ended);
        const double dt = now_s() - t0; speed[k] = d.stats.tokens / dt; wall += dt; cpu += cpu_seconds() - c0; read += double(m.ws->stats.bytes_read) / d.stats.tokens / 2;
    }
    const Machine c = load.machine(); const Load l = load.measure(); const bool busy = l.cpu >= 0 && l.own_cpu >= 0 && (l.cpu - l.own_cpu) * c.threads > 25;  // others used more than a quarter of a processor
    std::printf("\n---- modelkaizo bench: ここから下をコピーしてください ----\nversion    %s, %s\nmodel      %s\nCPU        %s, %d cores, %d threads\nRAM        %.1f GB, %.1f GB/s\n", kVersion, m.K.name, m.name.c_str(), c.cpu.c_str(), c.cores, c.threads, c.ram / 1e9, ram);
    if (one > 0) std::printf("SSD        %.0f MB/s one by one, %.0f MB/s at best\n", one / 1e6, many / 1e6);
    std::printf("settings   up to %d threads, %.1f GB RAM%s\nspeed      text %.2f tokens/s, code %.2f tokens/s\nCPU load   %.0f%% of all processors\nSSD reads  %.1f GB per 1000 tokens\npeak RSS   %.2f GB\n---- ここまで ----\n", m.pool.most(), m.opt.ram / 1e9, busy ? " (other programs were busy)" : "", speed[0], speed[1], 100 * cpu / wall / std::max(1, c.threads), read / 1e6, peak_rss_bytes() / 1e9);
}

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
