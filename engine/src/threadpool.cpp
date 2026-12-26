#include "threadpool.h"

namespace mk {

ThreadPool::ThreadPool(int n, int spin) : spin_(spin) { start(n); }
ThreadPool::~ThreadPool() { stop(); }
void ThreadPool::resize(int n) { n = std::max(1, n); if (n == most()) use(n); else { stop(); start(n); } }
void ThreadPool::start(int n) {
    n_ = n = std::max(1, n); part_.reset(new Part[kSteps * (n + 1)]); gate_ = kClosed; stop_ = false;
    for (int t = 1; t < n; t++) th_.emplace_back([this, t] { worker(t); });
}
void ThreadPool::stop() {
    { std::lock_guard<std::mutex> l(m_); stop_ = true; n_ = most(); gate_.fetch_add(kRegion); }
    cv_.notify_all(); rest_.notify_all();
    for (auto& t : th_) t.join();
    th_.clear();
}
void ThreadPool::use(int n) {
    n = std::clamp(n, 1, most()); if (n == n_) return;
    { std::lock_guard<std::mutex> l(m_); n_ = n; }
    rest_.notify_all();
}
void ThreadPool::dispatch(Raw fn, void* arg) {
    if (n_ == 1) { fn(arg, 0); return; }
    fn_ = fn; arg_ = arg;
    gate_.store((gate_.load(std::memory_order_relaxed) / kRegion + 1) * kRegion, std::memory_order_seq_cst);
    if (sleeping_.load(std::memory_order_seq_cst)) { std::lock_guard<std::mutex> l(m_); cv_.notify_all(); }
    std::exception_ptr error; try { fn(arg, 0); } catch (...) { error = std::current_exception(); }  // the others may still be at work on the caller's data
    gate_.fetch_or(kClosed, std::memory_order_acq_rel);
    wait_until([&] { return gate_.load(std::memory_order_acquire) % kClosed == 0; });
    if (error) std::rethrow_exception(error);
}
void ThreadPool::worker(int t) {
    uint64_t seen = 0, g;
    for (;;) {
        for (int i = 0; (g = gate_.load(std::memory_order_acquire)) / kRegion == seen; i++) {
            if (i < spin_) { MK_PAUSE(); continue; }
            std::unique_lock<std::mutex> l(m_);
            sleeping_.fetch_add(1, std::memory_order_seq_cst);
            cv_.wait(l, [&] { return gate_.load(std::memory_order_seq_cst) / kRegion != seen; });
            sleeping_.fetch_sub(1);
        }
        if (t >= n_) { std::unique_lock<std::mutex> l(m_); rest_.wait(l, [&] { return t < n_; }); continue; }
        while (!(g & kClosed) && !gate_.compare_exchange_weak(g, g + 1, std::memory_order_acq_rel, std::memory_order_acquire)) {}
        seen = g / kRegion; if (g & kClosed) { if (stop_) return; continue; }  // the end is a closed region; asked only now, as it may have come while this thread was late for the last one
        fn_(arg_, t);
        gate_.fetch_sub(1, std::memory_order_release);
    }
}

}  // namespace mk
