// Fork-join pool. Workers spin briefly between regions, then sleep.
#pragma once
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <exception>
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
    int most() const { return (int)th_.size() + 1; }
    void resize(int n);  // while nothing runs
    // So many threads work from now on, the others sleep. Not while a region runs.
    void use(int n);
    // Runs f(thread_index) on the caller and on the threads that come before it is through, for work that anyone can take piece by
    // piece: a thread the system has put aside holds nobody up. f returns when no piece is left to take.
    template <class F> void share(F&& f) {
        using Fn = std::remove_reference_t<F>;
        dispatch([](void* p, int t) { (*static_cast<Fn*>(p))(t); }, const_cast<void*>(static_cast<const void*>(&f)));
    }
    // Splits [0, n) into contiguous, near-equal ranges: f(begin, end).
    template <class F> void split(int n, F&& f) { if (n <= 1) { if (n) f(0, 1); return; } steps(nullptr, step(n, n, [&](int a, int e) { f(a, e); })); }
    // Every thread works through a range of its own, `grain` items at a time, and then helps the others from the ends of theirs:
    // f(begin, end). Neighbours stay on one thread, so fetching ahead pays.
    // Towards the end of a range the pieces get smaller, so that all threads finish together.
    template <class F> void spread(int n, int grain, F&& f) {
        if (n <= grain || n_ == 1) { if (n) f(0, n); return; }
        steps(nullptr, step(n, grain, [&](int a, int e) { f(a, e); }));
    }
    // Hands out chunks of `grain` items on demand: f(begin, end).
    template <class F> void dynamic(int n, int grain, F&& f) {
        if (n <= grain) { if (n) f(0, n); return; }
        std::atomic<int> next{0};
        share([&](int) { for (int a; (a = next.fetch_add(grain, std::memory_order_relaxed)) < n;) f(a, a + grain < n ? a + grain : n); });
    }

    // Several of them in one region: each step starts as soon as the one before is done. The calling thread runs `own` first, if
    // given, while the others begin.
    template <class F> struct Step { int n, grain; F f; };
    template <class F> static Step<F> step(int n, int grain, F f) { return {n, grain, std::move(f)}; }
    template <class Own, class... F> void steps(const Own& own, const Step<F>&... s) {
        static_assert(sizeof...(F) <= kSteps); constexpr bool has = !std::is_null_pointer_v<Own>; int i = 0;
        if (n_ == 1) { if constexpr (has) own(); ((s.n ? s.f(0, s.n) : void()), ...); return; }
        ((cut(&part_[i * (n_ + 1)], s.n), part_[i * (n_ + 1) + n_].at.store(uint64_t(s.n), std::memory_order_relaxed), i++), ...);
        std::exception_ptr error;
        share([&](int t) {
            if constexpr (has) if (!t) try { own(); } catch (...) { error = std::current_exception(); }
            Part* p = part_.get(); ((walk(p, t, s, p[n_].at), p += n_ + 1), ...);
        });
        if (error) std::rethrow_exception(error);
    }

private:
    static constexpr int kSteps = 8;
    using Raw = void (*)(void*, int);
    struct alignas(64) Part { std::atomic<uint64_t> at{0}; };  // the rest of a range: first item | end
    static uint64_t pack(int a, int e) { return uint64_t(uint32_t(a)) << 32 | uint32_t(e); }
    void cut(Part* p, int n) { for (int t = 0; t < n_; t++) p[t].at.store(pack(int(int64_t(n) * t / n_), int(int64_t(n) * (t + 1) / n_)), std::memory_order_relaxed); }
    template <class F> void walk(Part* parts, int t, const Step<F>& s, std::atomic<uint64_t>& left) {
        for (int k = 0; k < n_; k++) {
            auto& p = parts[(t + k) % n_].at;
            for (uint64_t v = p.load(std::memory_order_relaxed);;) {
                const int a = int(v >> 32), e = int(uint32_t(v)); if (a >= e) break;
                const int m = std::min({s.grain, e - a, std::max(std::max(1, s.grain / 32), (e - a + 1) / 2)});
                if (!p.compare_exchange_weak(v, k ? pack(a, e - m) : pack(a + m, e), std::memory_order_relaxed)) continue;
                if (k) s.f(e - m, e); else s.f(a, a + m);
                if (left.fetch_sub(uint64_t(m), std::memory_order_acq_rel) == uint64_t(m)) left.notify_all();
                v = p.load(std::memory_order_relaxed);
            }
        }
        int i = 0; for (uint64_t v; (v = left.load(std::memory_order_acquire)); i++) if (i < 2000) MK_PAUSE(); else left.wait(v, std::memory_order_acquire);  // that long only for the disk, or a thread put aside
    }
    void dispatch(Raw fn, void* arg);
    void worker(int t);
    void start(int n);
    void stop();
    std::atomic<int> n_{0}; int spin_;  // n_: threads at work
    std::unique_ptr<Part[]> part_;
    std::vector<std::thread> th_;
    Raw fn_ = nullptr;
    void* arg_ = nullptr;
    // The current region: its number (upper half), whether it is closed to threads that come late, and how many of the others are inside.
    static constexpr uint64_t kRegion = uint64_t(1) << 32, kClosed = uint64_t(1) << 31;
    alignas(64) std::atomic<uint64_t> gate_{kClosed};
    alignas(64) std::atomic<int> sleeping_{0};
    std::atomic<bool> stop_{false};
    std::mutex m_;
    std::condition_variable cv_, rest_;
};

}  // namespace mk
