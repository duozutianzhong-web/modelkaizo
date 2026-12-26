// How long the threads of the engine take to begin and to wake up.
#include <algorithm>
#include <cstdio>
#include "platform.h"
#include "threadpool.h"
using namespace mk;
static double median(std::vector<double>& v) { std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end()); return v[v.size() / 2]; }
int main() {
    double t = now_s(); for (int i = 0; i < 1000000; i++) MK_PAUSE(); const double pause = (now_s() - t) * 1e3; t = now_s(); for (int i = 0; i < 100000; i++) std::this_thread::yield(); std::printf("POOL pause %.1f ns, yield %.0f ns\n", pause, (now_s() - t) * 1e4);
    for (int n : {2, 4}) {
        ThreadPool pool(n); std::vector<double> hot, cold; for (int i = 0; i < 1000; i++) pool.split(n, [](int, int) {});
        const auto all = [&] { std::atomic<int> here{0}; const double a = now_s(); pool.share([&](int) { here++; while (here < n) MK_PAUSE(); }); return (now_s() - a) * 1e6; };  // until every thread is there
        for (int i = 0; i < 20000; i++) hot.push_back(all());
        for (int i = 0; i < 200; i++) { std::this_thread::sleep_for(std::chrono::milliseconds(8)); cold.push_back(all()); }
        const double h = median(hot), c = median(cold); std::sort(cold.begin(), cold.end()); std::printf("POOL %d threads: all there after %.2f us, after a sleep %.1f us (9 of 10 within %.1f)\n", n, h, c, cold[180]);
    }
}
