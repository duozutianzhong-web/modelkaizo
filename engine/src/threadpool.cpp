#include "threadpool.h"

namespace mk {

ThreadPool::ThreadPool(int n, int spin) : n_(n < 1 ? 1 : n), spin_(spin), part_(new Part[n < 1 ? 1 : n]) {
    for (int t = 1; t < n_; t++) th_.emplace_back([this, t] { worker(t); });
}
ThreadPool::~ThreadPool() {
    { std::lock_guard<std::mutex> l(m_); stop_ = true; epoch_.fetch_add(1); }
    cv_.notify_all();
    for (auto& t : th_) t.join();
}
void ThreadPool::dispatch(Raw fn, void* arg) {
    if (n_ == 1) { fn(arg, 0); return; }
    fn_ = fn; arg_ = arg;
    left_.store(n_ - 1, std::memory_order_relaxed);
    epoch_.fetch_add(1, std::memory_order_seq_cst);
    if (sleeping_.load(std::memory_order_seq_cst)) { std::lock_guard<std::mutex> l(m_); cv_.notify_all(); }
    fn(arg, 0);
    wait_until([&] { return !left_.load(std::memory_order_acquire); });
}
void ThreadPool::worker(int t) {
    uint32_t seen = 0;
    for (;;) {
        for (int i = 0; epoch_.load(std::memory_order_acquire) == seen; i++) {
            if (i < spin_) { MK_PAUSE(); continue; }
            std::unique_lock<std::mutex> l(m_);
            sleeping_.fetch_add(1, std::memory_order_seq_cst);
            cv_.wait(l, [&] { return epoch_.load(std::memory_order_seq_cst) != seen; });
            sleeping_.fetch_sub(1);
        }
        seen++;
        if (stop_) return;
        fn_(arg_, t);
        left_.fetch_sub(1, std::memory_order_acq_rel);
    }
}

}  // namespace mk
