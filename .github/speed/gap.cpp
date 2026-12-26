// Can a thread that waits for the SSD use the time to bring the next weights from RAM into the caches?
// Linux:   g++ -O2 -std=c++17 gap_ci.cpp -o gap_ci -pthread && ./gap_ci
// Windows: cl /O2 /EHsc /std:c++17 gap_ci.cpp && gap_ci.exe
// Needs AVX2 and 1 GB of free RAM and runs for about half a minute. Nothing else should run meanwhile.
//
// Table 1: every thread reads its own piece twice, all at the same time. While the second time is much faster, the piece fits into the caches.
// Table 2: a "layer" is 40 MB of weights from RAM. Before each one all threads wait 0.25 or 1 ms (as for the SSD). In that time they do
// nothing, or fetch the first 8, 16 or 27 MB of the layer, each thread the part it will compute; they stop when the wait is over.
// "work" is how long the layer takes afterwards; "busy" is what all threads together spend on fetching and computing, that is the load.
// The machine counts as useful for this when 8 or 16 MB save at least half of the wait and "busy" does not grow by more than "work" shrinks.
// The variants take turns from layer to layer, and the median counts, so that other programs on the machine disturb all alike.
#include <immintrin.h>
#ifdef _MSC_VER
#include <intrin.h>
#define AVX2
static void cpuid(int leaf, int sub, int* r) { __cpuidex(r, leaf, sub); }
#else
#include <cpuid.h>
#include <sys/mman.h>
#define AVX2 __attribute__((target("avx2")))
static void cpuid(int leaf, int sub, int* r) { unsigned a = 0, b = 0, c = 0, d = 0; __cpuid_count(leaf, sub, a, b, c, d); r[0] = int(a); r[1] = int(b); r[2] = int(c); r[3] = int(d); }
#endif
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <thread>
#include <vector>

using Clock = std::chrono::steady_clock;
static double now() { return std::chrono::duration<double>(Clock::now().time_since_epoch()).count(); }
static double median(std::vector<double> x) { std::sort(x.begin(), x.end()); return x.empty() ? 0 : x[x.size() / 2]; }

// Multiplies n bytes (a multiple of 256) with so many inputs and adds up, like a product with 8-bit weights.
AVX2 static int64_t work(const uint8_t* p, size_t n, int inputs) {
    const __m256i q = _mm256_set1_epi8(3), one = _mm256_set1_epi16(1); __m256i s[8]; for (auto& x : s) x = _mm256_setzero_si256();
    for (size_t o = 0; o < n; o += 256) {
        for (int k = 0; k < 256; k += 64) _mm_prefetch((const char*)p + o + k + 4096, _MM_HINT_T0);
        for (int k = 0; k < 8; k++) { const __m256i x = _mm256_loadu_si256((const __m256i*)(p + o + size_t(k) * 32)); for (int i = 0; i < inputs; i++) s[(k + i) & 7] = _mm256_add_epi32(s[(k + i) & 7], _mm256_madd_epi16(_mm256_maddubs_epi16(x, q), one)); }
    }
    for (int k = 1; k < 8; k++) s[0] = _mm256_add_epi32(s[0], s[k]);
    alignas(32) int32_t r[8]; _mm256_store_si256((__m256i*)r, s[0]); int64_t sum = 0; for (int x : r) sum += x; return sum;
}

struct Meet {  // all threads go on together
    int n; std::atomic<int64_t> in{0}; explicit Meet(int threads) : n(threads) {}
    void operator()() { const int64_t t = in.fetch_add(1) / n; for (int i = 0; in.load() < (t + 1) * n; i++) if (i < 20000) _mm_pause(); else std::this_thread::yield(); }
};
static std::atomic<int64_t> sink{0};
static void together(int threads, const std::function<void(int)>& f) { std::vector<std::thread> t; for (int i = 0; i < threads; i++) t.emplace_back(f, i); for (auto& x : t) x.join(); }

static void describe() {
    int r[4]; char name[49] = {}; cpuid(int(0x80000000), 0, r); const unsigned last = unsigned(r[0]);
    if (last >= 0x80000004u) for (int i = 0; i < 3; i++) { cpuid(int(0x80000002u + unsigned(i)), 0, r); std::memcpy(name + i * 16, r, 16); }
    std::printf("CPU: %s\nlogical processors: %u\n", name, std::thread::hardware_concurrency());
    cpuid(0, 0, r); const bool amd = r[1] == 0x68747541;  // "Auth"
    for (int i = 0; i < 8; i++) {
        cpuid(amd ? int(0x8000001Du) : 4, i, r); const int type = r[0] & 31, level = (r[0] >> 5) & 7; if (!type) break; if (type == 2) continue;
        const double size = double(((unsigned(r[1]) >> 22) + 1)) * (((r[1] >> 12) & 1023) + 1) * ((r[1] & 4095) + 1) * (double(unsigned(r[2])) + 1);
        std::printf("L%d: %.0f KB, shared by up to %d logical processors\n", level, size / 1024, ((r[0] >> 14) & 4095) + 1);
    }
}

int main() {
    describe(); { int r[4]; cpuid(7, 0, r); if (!(r[1] >> 5 & 1)) { std::printf("no AVX2\n"); return 1; } }
    const size_t MB = 1048576, layer = 40 * MB; const int layers = 25; const size_t all = layer * layers + 2 * MB; const int most = std::max(1, int(std::thread::hardware_concurrency()));
    uint8_t* raw = (uint8_t*)std::malloc(all + 2 * MB); if (!raw) { std::printf("not enough RAM\n"); return 1; }
    uint8_t* w = (uint8_t*)((uintptr_t(raw) + 2 * MB - 1) & ~uintptr_t(2 * MB - 1));
#ifdef __linux__
    madvise(w, all, MADV_HUGEPAGE);
#endif
    together(most, [&](int t) { for (size_t i = all / most * t, e = t + 1 == most ? all : all / most * (t + 1); i < e; i++) w[i] = uint8_t(i * 7 >> 3); });
    std::vector<int> crews{most}; if (most >= 4) crews.push_back(most / 2);

    for (int T : crews) {
        std::printf("\n1. %d threads: GB/s of all threads, first and second time\n", T);
        size_t at = 0;
        for (size_t kb : {256, 512, 1024, 2048, 4096, 8192}) {
            const size_t n = kb << 10; std::vector<double> cold, warm; Meet meet(T); if (n * T * 2 > all) break;
            for (int r = 0; r < 9; r++) {
                if (at + n * T > all - 2 * MB) at = 0;
                together(T, [&](int t) { const uint8_t* p = w + at + n * t; int64_t s = 0; meet(); const double t0 = now(); s += work(p, n, 1); meet(); const double t1 = now(); s += work(p, n, 1); meet(); if (!t) { cold.push_back(t1 - t0); warm.push_back(now() - t1); } sink += s; });
                at += n * T;
            }
            std::printf("  %5.2f MB per thread: %6.1f -> %6.1f\n", double(n) / double(MB), double(n) * T / median(cold) / 1e9, double(n) * T / median(warm) / 1e9);
        }
    }

    struct Variant { double gap; size_t mb; }; std::vector<Variant> v; for (double g : {0.25e-3, 1e-3}) for (size_t m : {0, 8, 16, 27}) v.push_back({g, m});
    for (int T : crews) for (int inputs : {1, 3}) {
        const int turns = 60 * int(v.size()); const size_t per = layer / T & ~size_t(255); std::vector<std::vector<double>> took(v.size()); std::vector<std::vector<double>> busy(v.size() * T), got(v.size() * T); Meet meet(T);
        for (auto& x : took) x.reserve(turns);
        together(T, [&](int t) {
            int64_t s = 0;
            for (int k = 0; k < turns; k++) {
                const size_t i = size_t(k + k / layers) % v.size(); const uint8_t* p = w + layer * size_t(k % layers) + per * t; const size_t ahead = std::min(per, v[i].mb * MB / T); size_t f = 0;
                meet(); const double t0 = now(), end = t0 + v[i].gap;
                while (f < ahead && now() < end) for (int j = 0; j < 64 && f < ahead; j++, f += 64) _mm_prefetch((const char*)p + f, _MM_HINT_T0);
                const double t1 = now(); while (now() < end) _mm_pause();
                meet(); const double t2 = now(); s += work(p, per, inputs); const double t3 = now(); meet();
                if (!t) took[i].push_back(now() - t2);
                busy[i * T + t].push_back((f ? t1 - t0 : 0) + t3 - t2); got[i * T + t].push_back(double(f));
            }
            sink += s;
        });
        std::printf("\n2. %d threads, %d input%s per weight, 40 MB a layer\n  %7s %9s %9s %9s %12s %9s %9s\n", T, inputs, inputs > 1 ? "s" : "", "wait ms", "fetch MB", "done MB", "work ms", "saved ms", "of work", "busy ms");
        for (size_t i = 0; i < v.size(); i++) {
            double b = 0, g = 0; for (int t = 0; t < T; t++) { b += median(busy[i * T + t]); g += median(got[i * T + t]); }
            const double x = median(took[i]) * 1e3, idle = median(took[i / 4 * 4]) * 1e3;
            std::printf("  %7.2f %9d %9.1f %9.3f %12.3f %8.1f%% %9.3f\n", v[i].gap * 1e3, int(v[i].mb), g / double(MB), x, idle - x, 100 * (idle - x) / idle, b * 1e3);
        }
        std::fflush(stdout);
    }
    std::printf("\n(%lld)\n", (long long)sink.load()); std::free(raw); return 0;
}
