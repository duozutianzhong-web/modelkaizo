// What the engine is doing right now, for whoever wants to look. Written by the thread that answers, read by others without waiting.
#pragma once
#include <atomic>
#include <cstdint>

#include "model.h"

namespace mk {

struct Activity {
    enum What : int { IDLE, READING, WRITING, SEARCHING };
    std::atomic<int> what{IDLE};
    std::atomic<double> since{now_s()}, begun{0};                // when that began, and the answer it belongs to
    std::atomic<int64_t> done{0}, total{0};                      // tokens of what is being read
    std::atomic<int64_t> written{0};                             // tokens since the program started
    std::atomic<int64_t> reply{0};                               // tokens of the latest reply
    std::atomic<double> speed{0}, read_bytes{0}, wait_s{0};      // of the latest reply: tokens per second; per token: weights read from SSD, waiting for them
    std::atomic<int64_t> held{0}, all{0};                        // tokens of the open conversation: in the attention memory, altogether

    void now(What w) { if (what.exchange(w) != w) since = now_s(); }
    void reading(int64_t n) { done = 0; total = n; now(READING); }
    // While a reply is written: `made` tokens in `seconds` so far.
    void writing(const Model& m) { base_bytes_ = m.ws->stats.bytes_read - bytes_; base_wait_ = m.time.io_wait - wait_; now(WRITING); }
    void wrote(const Model& m, const State& s, int made, double seconds) {
        written += made - reply; reply = made; held = s.mem_len; all = s.len(); if (made < 2 || seconds <= 0) return;
        bytes_ = m.ws->stats.bytes_read - base_bytes_; wait_ = m.time.io_wait - base_wait_; speed = made / seconds; read_bytes = double(bytes_) / made; wait_s = wait_ / made;
    }

private:
    friend struct AtWork;
    uint64_t base_bytes_ = 0, bytes_ = 0; double base_wait_ = 0, wait_ = 0;  // only for the thread that answers
};

// From a question to the end of its answer.
struct AtWork {
    Activity& a;
    explicit AtWork(Activity& x) : a(x) { a.begun = now_s(); a.reply = 0; a.bytes_ = 0; a.wait_ = 0; a.reading(0); }
    ~AtWork() { a.now(Activity::IDLE); }
    AtWork(const AtWork&) = delete;
};

}  // namespace mk
