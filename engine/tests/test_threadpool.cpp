// The threads of the engine: every piece is done once, also with more threads than cores and with changing numbers of them, and a
// pool ends whatever its threads are doing. And the number that writing is fastest with is found, also when it changes.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <random>

#include "crew.h"
#include "threadpool.h"

using namespace mk;

// Times of a pass, and of all processors in it, on 1 to 4 threads while 0, 1 and 2 of 4 cores are busy with something else, as measured; every pass is off by some percent.
static bool finds_number() {
    const double ms[3][5] = {{0, 190, 101, 74, 61}, {0, 190, 102, 75, 107}, {0, 192, 104, 145, 183}}, cpu[3][5] = {{0, 194, 205, 216, 227}, {0, 194, 206, 222, 304}, {0, 194, 207, 289, 361}}; std::mt19937 rng(1); Crew crew(4); bool ok = true;
    for (int busy : {0, 1, 2, 1, 0}) {
        int right = 0; const int best = 4 - busy;
        for (int i = 0; i < 300; i++) { const int n = rng() % 3 ? 1 : 1 + rng() % 16, k = crew.next(); const double x = (0.7 + 0.3 * n) * (0.92 + rng() % 17 * 0.01); crew.done(k, n, ms[busy][k] * x, cpu[busy][k] * x); right += i >= 100 && k == best; }
        if (right < 160) { std::printf("%d busy cores: %d threads in only %d of 200 passes\n", busy, best, right); ok = false; }
    }
    return ok;
}

int main() {
    std::atomic<bool> through{false}; std::atomic<int> made{0};
    std::thread watch([&] { for (int i = 0, last = 0; i < 600 && !through; i++) { std::this_thread::sleep_for(std::chrono::milliseconds(100)); if (made != last) last = made, i = 0; } if (!through) { std::printf("FAILED: standing still at pool %d\n", made.load()); std::fflush(stdout); std::_Exit(1); } });
    int wrong = !finds_number(); const int pools = 10000;
    for (int k = 0; k < pools; k++, made++) {
        ThreadPool pool(2 + k % 11, k % 3 ? k % 3 * 200 : 0); std::vector<std::atomic<int>> did(97); auto mark = [&](int a, int e) { for (; a < e; a++) did[a]++; };
        for (int r = 0; r <= k % 4; r++) { for (auto& d : did) d = 0; pool.use(1 + (k / 11 + r * 5) % 12); if (r % 2) pool.dynamic(97, 3, mark); else pool.spread(97, 8, mark); for (auto& d : did) wrong += d != 1; }
        if (k % 5 == 0) { pool.resize(1 + k % 7); for (auto& d : did) d = 0; if (k % 2) pool.dynamic(97, 3, mark); for (auto& d : did) wrong += d != k % 2; }  // also one that ends without having worked
    }
    through = true; watch.join(); std::printf(wrong ? "%d FAILED\n" : "all passed\n", wrong); return wrong != 0;
}
