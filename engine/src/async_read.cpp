#include "async_read.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

#include "threadpool.h"

#if defined(__linux__) && __has_include(<linux/io_uring.h>)
#define MK_URING 1
#include <linux/io_uring.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

namespace mk {

AsyncReader::AsyncReader(int depth, int threads) {
#ifdef MK_URING
    io_uring_params q{}; const char* off = std::getenv("MK_NO_URING");
    ring_ = off && *off == '1' ? -1 : (int)syscall(__NR_io_uring_setup, (unsigned)depth, &q);
    if (ring_ >= 0) {
        rings_n_ = std::max<size_t>(q.sq_off.array + q.sq_entries * 4, q.cq_off.cqes + q.cq_entries * sizeof(io_uring_cqe)); sqes_n_ = q.sq_entries * sizeof(io_uring_sqe);
        rings_ = (q.features & IORING_FEAT_SINGLE_MMAP) ? mmap(nullptr, rings_n_, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_POPULATE, ring_, IORING_OFF_SQ_RING) : MAP_FAILED;
        sqes_ = mmap(nullptr, sqes_n_, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_POPULATE, ring_, IORING_OFF_SQES);
        if (rings_ == MAP_FAILED || sqes_ == MAP_FAILED) { if (rings_ != MAP_FAILED) munmap(rings_, rings_n_); if (sqes_ != MAP_FAILED) munmap(sqes_, sqes_n_); ::close(ring_); ring_ = -1; }
        else {
            auto at = [&](unsigned o) { return reinterpret_cast<unsigned*>(static_cast<char*>(rings_) + o); };
            sq_tail_ = at(q.sq_off.tail); sq_mask_ = at(q.sq_off.ring_mask); sq_array_ = at(q.sq_off.array); cq_head_ = at(q.cq_off.head); cq_tail_ = at(q.cq_off.tail); cq_mask_ = at(q.cq_off.ring_mask); cqes_ = at(q.cq_off.cqes);
            req_.resize(q.sq_entries); for (int i = (int)q.sq_entries; i--;) free_.push_back(i);
        }
    }
#endif
    if (ring_ < 0) for (int t = 0; t < threads; t++) th_.emplace_back([this] { loop(); });
}
AsyncReader::~AsyncReader() {
#ifdef MK_URING
    if (ring_ >= 0) {
        flush(); while (free_.size() < req_.size()) { poll(); std::this_thread::yield(); }  // the kernel may still be writing into our memory
        munmap(rings_, rings_n_); munmap(sqes_, sqes_n_); ::close(ring_);
    }
#endif
    { std::lock_guard<std::mutex> l(m_); stop_ = true; }
    cv_.notify_all(); for (auto& t : th_) t.join();
}

// Completes short reads and retries failed ones the plain way.
void AsyncReader::finish(const Req& r, int64_t got) {
    int st = r.ok;
    if (got != (int64_t)r.n) try { r.f->read_at(r.dst, r.n, r.off); } catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); st = r.failed; }
    r.state->store(st, std::memory_order_release);
}
void AsyncReader::loop() {
    for (;;) {
        Req r;
        { std::unique_lock<std::mutex> l(m_); cv_.wait(l, [&] { return stop_ || !queue_.empty(); }); if (queue_.empty()) return; r = queue_.front(); queue_.pop_front(); }
        finish(r, -1); beat();
    }
}
void AsyncReader::read(const File& f, void* dst, size_t n, uint64_t off, std::atomic<int>* state, int ok, int failed) {
    const Req r{&f, dst, n, off, state, ok, failed};
#ifdef MK_URING
    if (ring_ >= 0) {
        for (;;) {
            {
                std::lock_guard<std::mutex> l(m_);
                if (!free_.empty()) {
                    const int id = free_.back(); free_.pop_back(); req_[id] = r;
                    const unsigned tail = *sq_tail_, at = tail & *sq_mask_; auto& s = static_cast<io_uring_sqe*>(sqes_)[at]; std::memset(&s, 0, sizeof s);
                    s.opcode = IORING_OP_READ; s.fd = f.fd(); s.addr = reinterpret_cast<uint64_t>(dst); s.len = (unsigned)n; s.off = off; s.user_data = (uint64_t)id;
                    sq_array_[at] = at; __atomic_store_n(sq_tail_, tail + 1, __ATOMIC_RELEASE); queued_++; return;
                }
            }
            flush(); poll(); std::this_thread::yield();
        }
    }
#endif
    std::lock_guard<std::mutex> l(m_); queue_.push_back(r);
}
void AsyncReader::flush() {
#ifdef MK_URING
    if (ring_ >= 0) {
        std::unique_lock<std::mutex> l(m_); if (!queued_) return;
        while (queued_) {
            const long k = syscall(__NR_io_uring_enter, ring_, queued_, 0, 0, nullptr, 0);
            if (k > 0) { queued_ -= (unsigned)k; under_way_.fetch_add((int)k, std::memory_order_acq_rel); }
            else if (k < 0 && errno != EINTR && errno != EAGAIN && errno != EBUSY) {  // refused: read them the plain way
                unsigned tail = *sq_tail_; for (; queued_; queued_--) { const int id = (int)static_cast<io_uring_sqe*>(sqes_)[--tail & *sq_mask_].user_data; finish(req_[id], -1); free_.push_back(id); }
                __atomic_store_n(sq_tail_, tail, __ATOMIC_RELEASE); break;
            }
            else { l.unlock(); poll(); std::this_thread::yield(); l.lock(); }  // finished ones have to be collected first
        }
        l.unlock(); beat(); return;
    }
#endif
    cv_.notify_all();
}
void AsyncReader::harvest() {
#ifdef MK_URING
    unsigned h = *cq_head_; const unsigned t = __atomic_load_n(cq_tail_, __ATOMIC_ACQUIRE); if (h == t) return;
    std::lock_guard<std::mutex> l(m_);
    for (; h != t; h++) { const auto& c = static_cast<io_uring_cqe*>(cqes_)[h & *cq_mask_]; const int id = (int)c.user_data; finish(req_[id], c.res); free_.push_back(id); under_way_.fetch_sub(1, std::memory_order_acq_rel); }
    __atomic_store_n(cq_head_, h, __ATOMIC_RELEASE);
#endif
}
void AsyncReader::poll() {
#ifdef MK_URING
    if (ring_ < 0 || __atomic_load_n(cq_head_, __ATOMIC_RELAXED) == __atomic_load_n(cq_tail_, __ATOMIC_ACQUIRE)) return;
    if (reaping_.exchange(true, std::memory_order_acquire)) return;
    harvest(); reaping_.store(false, std::memory_order_release); beat();  // even if there was nothing: a thread in wait() may have found the place taken meanwhile and gone to sleep
#endif
}
void AsyncReader::wait(const std::atomic<int>& s, int while_) {
    for (int i = 0; i < 300; i++) { if (s.load(std::memory_order_acquire) != while_) return; poll(); MK_PAUSE(); }
    for (;;) {
        const uint32_t b = beat_.load(std::memory_order_acquire); if (s.load(std::memory_order_acquire) != while_) return;
#ifdef MK_URING
        if (ring_ >= 0 && !reaping_.exchange(true, std::memory_order_acquire)) {
            // Nobody else collects now, so if the read is still open here, its end is yet to be seen in the ring, or it has not been sent.
            if (s.load(std::memory_order_acquire) == while_ && !under_way_.load(std::memory_order_acquire)) { reaping_.store(false, std::memory_order_release); beat_.wait(b, std::memory_order_acquire); continue; }
            if (s.load(std::memory_order_acquire) == while_) { syscall(__NR_io_uring_enter, ring_, 0, 1, IORING_ENTER_GETEVENTS, nullptr, 0); harvest(); }
            reaping_.store(false, std::memory_order_release); beat(); continue;
        }
#endif
        beat_.wait(b, std::memory_order_acquire);
    }
}

}  // namespace mk
