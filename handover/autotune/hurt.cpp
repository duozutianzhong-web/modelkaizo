// How a program with T spinning threads notices others: involuntary switches, run delay (schedstat), others' use of the CPU, and how long a fork-join of 4 short parts takes
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>
#include <sys/resource.h>
#include <unistd.h>
#include <immintrin.h>
static double now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
static double delay() { double s = 0; for (auto& d : std::filesystem::directory_iterator("/proc/self/task")) { std::ifstream f(d.path() / "schedstat"); double a = 0, b = 0; f >> a >> b; s += b; } return s * 1e-9; }
static double busy() { std::ifstream f("/proc/stat"); std::string s; double u, n, y; f >> s >> u >> n >> y; return (u + n + y) / 100; }
int main(int c, char** v) {
    const int T = atoi(v[1]); nice(5); std::atomic<unsigned> epoch{0}; std::atomic<int> left{0}; std::atomic<bool> stop{false}; std::vector<std::thread> th;
    auto work = [] { unsigned x = 1; for (int i = 0; i < 20000; i++) x = x * 1664525u + 1013904223u; asm volatile("" :: "r"(x)); };
    for (int t = 1; t < T; t++) th.emplace_back([&] { for (unsigned seen = 0;; seen++) { while (epoch.load() == seen) _mm_pause(); if (stop) return; work(); left.fetch_sub(1); } });
    for (int r = 0; r < 3; r++) {
        rusage a, b; getrusage(RUSAGE_SELF, &a); const double t0 = now(), d0 = delay(), b0 = busy(); long n = 0;
        while (now() - t0 < 0.6) { left = T - 1; epoch.fetch_add(1); work(); while (left.load()) _mm_pause(); n++; }
        const double dt = now() - t0; getrusage(RUSAGE_SELF, &b); const double own = (b.ru_utime.tv_sec + b.ru_stime.tv_sec - a.ru_utime.tv_sec - a.ru_stime.tv_sec) + 1e-6 * (b.ru_utime.tv_usec + b.ru_stime.tv_usec - a.ru_utime.tv_usec - a.ru_stime.tv_usec);
        printf("%s T=%d: %6.0f rounds/s x T = %6.0f | involuntary %5.0f/s | delay %.3f of a thread's time | others %.2f processors\n", v[2], T, n / dt, n * T / dt, (b.ru_nivcsw - a.ru_nivcsw) / dt, (delay() - d0) / dt / T, (busy() - b0 - own) / dt);
    }
    stop = true; epoch.fetch_add(1); for (auto& t : th) t.join();
}
