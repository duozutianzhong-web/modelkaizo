// Fork-join pool. Workers spin briefly between regions, then sleep.
#pragma once
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <thread>
#include <type_traits>
#include <vector>

#if defined(__x86_64__) || defined(_M_X64)
#include <immintrin.h>
#define MK_PAUSE() _mm_pause()
#elif defined(__aarch64__)
#define MK_PAUSE() __asm__ __volatile__("yield")
#else
#define MK_PAUSE() ((void)0)
#endif

namespace mk {

// For waits that are over in microseconds.
template <class F> void wait_until(F&& over) { for (int i = 0; !over(); i++) { if (i < 20000) MK_PAUSE(); else std::this_thread::yield(); } }

class ThreadPool {
public:
    // spin: how long idle workers poll before sleeping; 0 for threads that mostly wait on the disk.
    explicit ThreadPool(int n, int spin = 30000);
    ~ThreadPool();
    int size() const { return n_; }
    void resize(int n);  // while nothing runs
    // Runs f(thread_index) on every thread, including the caller.
    template <class F> void run(F&& f) {
        using Fn = std::remove_reference_t<F>;
        dispatch([](void* p, int t) { (*static_cast<Fn*>(p))(t); }, const_cast<void*>(static_cast<const void*>(&f)));
    }
    // Splits [0, n) into contiguous, near-equal ranges: f(begin, end).
    template <class F> void split(int n, F&& f) {
        if (n <= 1) { if (n) f(0, 1); return; }
        run([&](int t) { int a = int(int64_t(n) * t / n_), b = int(int64_t(n) * (t + 1) / n_); if (a < b) f(a, b); });
    }
    // Every thread works through a range of its own, `grain` items at a time, and then helps the others from the ends of theirs:
    // f(begin, end, next), where the thread will most likely go on up to `next`. Neighbours stay on one thread, so fetching ahead pays.
    template <class F> void spread(int n, int grain, F&& f) {
        if (n <= grain || n_ == 1) { if (n) f(0, n, n); return; }
        auto pack = [](int a, int e) { return uint64_t(uint32_t(a)) << 32 | uint32_t(e); };
        for (int t = 0; t < n_; t++) part_[t].at.store(pack(int(int64_t(n) * t / n_), int(int64_t(n) * (t + 1) / n_)), std::memory_order_relaxed);
        run([&](int t) {
            for (int k = 0; k < n_; k++) {
                auto& p = part_[(t + k) % n_].at;
                for (uint64_t v = p.load(std::memory_order_relaxed);;) {
                    const int a = int(v >> 32), e = int(uint32_t(v)); if (a >= e) break;
                    const int m = std::min(grain, e - a);
                    if (!p.compare_exchange_weak(v, k ? pack(a, e - m) : pack(a + m, e), std::memory_order_relaxed)) continue;
                    if (k) f(e - m, e, e); else f(a, a + m, e);
                    v = p.load(std::memory_order_relaxed);
                }
            }
        });
    }
    // Hands out chunks of `grain` items on demand: f(begin, end).
    template <class F> void dynamic(int n, int grain, F&& f) {
        if (n <= grain) { if (n) f(0, n); return; }
        std::atomic<int> next{0};
        run([&](int) { for (int a; (a = next.fetch_add(grain, std::memory_order_relaxed)) < n;) f(a, a + grain < n ? a + grain : n); });
    }

private:
    using Raw = void (*)(void*, int);
    void dispatch(Raw fn, void* arg);
    void worker(int t);
    void start(int n);
    void stop();
    int n_ = 0, spin_;
    struct alignas(64) Part { std::atomic<uint64_t> at{0}; };
    std::unique_ptr<Part[]> part_;
    std::vector<std::thread> th_;
    Raw fn_ = nullptr;
    void* arg_ = nullptr;
    alignas(64) std::atomic<uint32_t> epoch_{0};
    alignas(64) std::atomic<int> left_{0};
    alignas(64) std::atomic<int> sleeping_{0};
    std::atomic<bool> stop_{false};
    std::mutex m_;
    std::condition_variable cv_;
};

}  // namespace mk
