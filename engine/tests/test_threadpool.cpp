// The threads of the engine: every piece is done once, also with more threads than cores, and a pool ends whatever its threads are doing.
#include <chrono>
#include <cstdio>
#include <cstdlib>

#include "threadpool.h"

using namespace mk;

int main() {
    std::atomic<bool> through{false}; std::atomic<int> made{0};
    std::thread watch([&] { for (int i = 0; i < 600 && !through; i++) std::this_thread::sleep_for(std::chrono::milliseconds(100)); if (!through) { std::printf("FAILED: standing still at pool %d\n", made.load()); std::fflush(stdout); std::_Exit(1); } });
    int wrong = 0; const int pools = 10000;
    for (int k = 0; k < pools; k++, made++) {
        ThreadPool pool(2 + k % 11, k % 3 ? k % 3 * 200 : 0); std::vector<std::atomic<int>> did(97); auto mark = [&](int a, int e) { for (; a < e; a++) did[a]++; };
        for (int r = 0; r <= k % 4; r++) { for (auto& d : did) d = 0; if (r % 2) pool.dynamic(97, 3, mark); else pool.spread(97, 8, mark); for (auto& d : did) wrong += d != 1; }
        if (k % 5 == 0) { pool.resize(1 + k % 7); for (auto& d : did) d = 0; if (k % 2) pool.dynamic(97, 3, mark); for (auto& d : did) wrong += d != k % 2; }  // also one that ends without having worked
    }
    through = true; watch.join(); std::printf(wrong ? "%d FAILED\n" : "all passed\n", wrong); return wrong != 0;
}
