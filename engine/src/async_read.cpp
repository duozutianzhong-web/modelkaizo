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
#elif defined(_WIN32)
#include <windows.h>
#endif

namespace mk {

AsyncReader::AsyncReader(int depth, int threads, bool cached) {
#ifdef MK_URING
    io_uring_params q{}; const char* off = std::getenv("MK_NO_URING");
    ring_ = cached || (off && *off == '1') ? -1 : (int)syscall(__NR_io_uring_setup, (unsigned)depth, &q);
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
#elif defined(_WIN32)
    static_assert(sizeof(OVERLAPPED) == sizeof overlapped_[0] && alignof(OVERLAPPED) == alignof(uint64_t));
    if (!cached && (port_ = CreateIoCompletionPort(INVALID_HANDLE_VALUE, nullptr, 0, 0))) { req_.resize(depth); overlapped_.resize(depth); for (int i = depth; i--;) free_.push_back(i); }
#endif
    if (!threadless()) for (int t = 0; t < threads; t++) th_.emplace_back([this] { loop(); });
}
AsyncReader::~AsyncReader() {
    if (threadless()) { flush(); while (free_.size() < req_.size()) { poll(); std::this_thread::yield(); } }  // the kernel may still be writing into our memory
#ifdef MK_URING
    if (ring_ >= 0) { munmap(rings_, rings_n_); munmap(sqes_, sqes_n_); ::close(ring_); }
#elif defined(_WIN32)
    if (port_) CloseHandle(port_);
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
#elif defined(_WIN32)
    if (port_) {
        int id = -1;
        while (id < 0) { { std::lock_guard<std::mutex> l(m_); if (!free_.empty()) { id = free_.back(); free_.pop_back(); req_[id] = r; } } if (id < 0) { poll(); std::this_thread::yield(); } }
        open_.fetch_add(1, std::memory_order_relaxed); auto* o = reinterpret_cast<OVERLAPPED*>(&overlapped_[id]);
        // One that cannot begin is reported as empty, so that whoever collects it tries again and a thread that waits for it wakes up.
        if (!f.begin_read(dst, n, off, port_, o)) while (!PostQueuedCompletionStatus(port_, 0, 0, o)) std::this_thread::yield();
        return;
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
            if (k > 0) { queued_ -= (unsigned)k; open_.fetch_add((int)k, std::memory_order_acq_rel); }
            else if (k < 0 && errno != EINTR && errno != EAGAIN && errno != EBUSY) {  // refused: read them the plain way
                unsigned tail = *sq_tail_; for (; queued_; queued_--) { const int id = (int)static_cast<io_uring_sqe*>(sqes_)[--tail & *sq_mask_].user_data; finish(req_[id], -1); free_.push_back(id); }
                __atomic_store_n(sq_tail_, tail, __ATOMIC_RELEASE); break;
            }
            else { l.unlock(); poll(); std::this_thread::yield(); l.lock(); }  // finished ones have to be collected first
        }
        l.unlock(); beat(); return;
    }
#endif
    cv_.notify_all(); beat();
}
void AsyncReader::harvest([[maybe_unused]] bool wait) {
#ifdef MK_URING
    if (wait) syscall(__NR_io_uring_enter, ring_, 0, 1, IORING_ENTER_GETEVENTS, nullptr, 0);
    unsigned h = *cq_head_; const unsigned t = __atomic_load_n(cq_tail_, __ATOMIC_ACQUIRE); if (h == t) return;
    std::lock_guard<std::mutex> l(m_);
    for (; h != t; h++) { const auto& c = static_cast<io_uring_cqe*>(cqes_)[h & *cq_mask_]; const int id = (int)c.user_data; finish(req_[id], c.res); free_.push_back(id); open_.fetch_sub(1, std::memory_order_acq_rel); }
    __atomic_store_n(cq_head_, h, __ATOMIC_RELEASE);
#elif defined(_WIN32)
    OVERLAPPED_ENTRY e[64]; ULONG n = 0; if (!GetQueuedCompletionStatusEx(port_, e, 64, &n, wait ? INFINITE : 0, FALSE)) return;
    for (ULONG i = 0; i < n; i++) {
        const int id = int(reinterpret_cast<std::array<uint64_t, 4>*>(e[i].lpOverlapped) - overlapped_.data()); finish(req_[id], e[i].dwNumberOfBytesTransferred);
        open_.fetch_sub(1, std::memory_order_relaxed); std::lock_guard<std::mutex> l(m_); free_.push_back(id);
    }
#endif
}
void AsyncReader::poll() {
#ifdef MK_URING
    if (ring_ < 0 || __atomic_load_n(cq_head_, __ATOMIC_RELAXED) == __atomic_load_n(cq_tail_, __ATOMIC_ACQUIRE)) return;
#endif
    if (!threadless() || (port_ && !open_.load(std::memory_order_relaxed)) || reaping_.exchange(true, std::memory_order_acquire)) return;
    harvest(false); reaping_.store(false, std::memory_order_release); beat();  // even if there was nothing: a thread in wait() may have found the place taken meanwhile and gone to sleep
}
void AsyncReader::wait(const std::atomic<int>& s, int while_) {
    // Looking into the ring costs nothing; looking into the port is a system call, so there the thread soon goes to sleep.
    for (int i = port_ ? 299 : 0; i < 300; i++) { if (s.load(std::memory_order_acquire) != while_) return; poll(); MK_PAUSE(); }
    for (;;) {
        const uint32_t b = beat_.load(std::memory_order_acquire); if (s.load(std::memory_order_acquire) != while_) return;
        if (threadless() && !reaping_.exchange(true, std::memory_order_acquire)) {
            // Nobody else collects now, so if the read is still open here, its end is yet to be seen in the ring or port, or it has not been sent.
            const bool sent = open_.load(std::memory_order_acquire) != 0; if (s.load(std::memory_order_acquire) == while_ && sent) harvest(true);
            reaping_.store(false, std::memory_order_release); if (sent) { beat(); continue; }
        }
        beat_.wait(b, std::memory_order_acquire);
    }
}

}  // namespace mk
