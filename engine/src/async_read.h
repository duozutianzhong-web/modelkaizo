// Reads that run while the CPU keeps computing. Linux: io_uring, so no extra thread ever interrupts the compute threads.
// Elsewhere, or where io_uring is not allowed: a few helper threads.
#pragma once
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

#include "platform.h"

namespace mk {

class AsyncReader {
public:
    AsyncReader(int depth, int fallback_threads);
    ~AsyncReader();
    // `state` becomes `ok` once the data is there, `failed` if it cannot be read. Queued until flush().
    void read(const File& f, void* dst, size_t n, uint64_t off, std::atomic<int>* state, int ok, int failed);
    void flush();
    void poll();  // collects finished reads; any thread, never blocks
    // Waits until the state is something else than `while_`.
    void wait(const std::atomic<int>& state, int while_);
    bool threadless() const { return ring_ >= 0; }

private:
    struct Req { const File* f = nullptr; void* dst = nullptr; size_t n = 0; uint64_t off = 0; std::atomic<int>* state = nullptr; int ok = 0, failed = 0; };
    void finish(const Req& r, int64_t got);
    void loop();
    void harvest();
    std::mutex m_;
    std::vector<Req> req_; std::vector<int> free_;
    int ring_ = -1; unsigned queued_ = 0;
    void *rings_ = nullptr, *sqes_ = nullptr; size_t rings_n_ = 0, sqes_n_ = 0;
    unsigned *sq_tail_ = nullptr, *sq_mask_ = nullptr, *sq_array_ = nullptr, *cq_head_ = nullptr, *cq_tail_ = nullptr, *cq_mask_ = nullptr; void* cqes_ = nullptr;
    std::condition_variable cv_; std::deque<Req> queue_; bool stop_ = false; std::vector<std::thread> th_;
};

}  // namespace mk
