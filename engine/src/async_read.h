// Reads that run while the CPU keeps computing. Linux: io_uring, Windows: a completion port, so no extra thread ever interrupts the
// compute threads. Where io_uring is not allowed: a few helper threads. Also for a file that the system keeps in RAM: neither of them hands such a read
// to anybody else, so one thread alone would copy it all, at 5 GB/s where eight have four times as much.
#pragma once
#include <array>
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
    AsyncReader(int depth, int threads, bool cached = false);  // threads: only where they are needed. cached: the files are kept in RAM
    ~AsyncReader();
    // `state` becomes `ok` once the data is there, `failed` if it cannot be read. Queued until flush(); others may already wait for it.
    void read(const File& f, void* dst, size_t n, uint64_t off, std::atomic<int>* state, int ok, int failed);
    void flush();
    void poll();  // collects finished reads; any thread, never blocks
    // Waits until the state is something else than `while_`; the thread sleeps unless it is over at once.
    void wait(const std::atomic<int>& state, int while_);

private:
    bool threadless() const { return ring_ >= 0 || port_; }
    struct Req { const File* f = nullptr; void* dst = nullptr; size_t n = 0; uint64_t off = 0; std::atomic<int>* state = nullptr; int ok = 0, failed = 0; };
    void finish(const Req& r, int64_t got);
    void loop();
    void harvest(bool wait);  // only for the one that is reaping
    void beat() { beat_.fetch_add(1, std::memory_order_acq_rel); beat_.notify_all(); }
    std::atomic<bool> reaping_{false};  // one thread at a time collects; whoever sleeps in the kernel for a read must be the one that gets it
    std::atomic<uint32_t> beat_{0};     // goes up whenever reads were sent or have finished, or nobody collects any more; the others sleep on it
    std::atomic<int> open_{0};          // reads the system has, up to when they are collected
    std::mutex m_;
    std::vector<Req> req_; std::vector<int> free_;
    int ring_ = -1; unsigned queued_ = 0;
    void* port_ = nullptr; std::vector<std::array<uint64_t, 4>> overlapped_;  // Windows: the OVERLAPPED of each request
    void *rings_ = nullptr, *sqes_ = nullptr; size_t rings_n_ = 0, sqes_n_ = 0;
    unsigned *sq_tail_ = nullptr, *sq_mask_ = nullptr, *sq_array_ = nullptr, *cq_head_ = nullptr, *cq_tail_ = nullptr, *cq_mask_ = nullptr; void* cqes_ = nullptr;
    std::condition_variable cv_; std::deque<Req> queue_; bool stop_ = false; std::vector<std::thread> th_;
};

}  // namespace mk
