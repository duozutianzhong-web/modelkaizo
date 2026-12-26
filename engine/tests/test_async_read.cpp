// Threads wait for reads while another one collects finished reads for a moment and then goes away. Every wait must end, also when
// that collector was in the way just as a waiting thread wanted to collect, and then found nothing.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <random>

#include "async_read.h"
#include "threadpool.h"

using namespace mk;
using Clock = std::chrono::steady_clock;

int main(int argc, char** argv) {
    const double seconds = argc > 1 ? std::atof(argv[1]) : 3; const std::string path = (std::filesystem::temp_directory_path() / ("mk_async_" + std::to_string((unsigned long long)Clock::now().time_since_epoch().count()))).string();
    constexpr size_t kPiece = 4096; std::vector<uint8_t> want(kPiece * 2); for (size_t i = 0; i < want.size(); i++) want[i] = uint8_t(i * 7 + i / 251);
    { std::FILE* f = std::fopen(path.c_str(), "wb"); if (!f || std::fwrite(want.data(), 1, want.size(), f) != want.size()) { std::puts("cannot write the test file"); return 1; } std::fclose(f); }
    std::atomic<int64_t> rounds{0}; std::atomic<bool> bad{false}, over{false};
    std::thread guard([&] { int64_t last = -1; for (int still = 0; !over;) { std::this_thread::sleep_for(std::chrono::milliseconds(50)); const int64_t r = rounds; still = r == last ? still + 1 : 0; last = r; if (still >= 200 && !over) { std::printf("FAILED: a wait never ended, after %lld rounds\n", (long long)r); std::fflush(stdout); std::_Exit(1); } } });
    {
        File f; f.open(path); AsyncReader io(64, 2); std::vector<uint8_t> got(want.size()); std::atomic<int> state[2], turn{0}, done{0}; std::atomic<bool> stop{false};
        auto role = [&](auto work) { return std::thread([&, work] { for (int seen = 0;; seen++) { while (turn.load(std::memory_order_acquire) == seen) { if (stop) return; std::this_thread::yield(); } work(); done.fetch_add(1, std::memory_order_release); } }); };
        std::thread t[] = {role([&] { io.wait(state[0], 1); }), role([&] { io.wait(state[1], 1); }), role([&] { while (state[0].load(std::memory_order_acquire) == 1) io.poll(); })};
        std::mt19937 rng(1); auto pause = [&](int most) { const auto end = Clock::now() + std::chrono::nanoseconds(rng() % most); while (Clock::now() < end) MK_PAUSE(); };
        for (const auto end = Clock::now() + std::chrono::duration<double>(seconds); Clock::now() < end && !bad; rounds++) {
            std::memset(got.data(), 0, got.size()); state[0] = state[1] = 1; done = 0; turn.fetch_add(1, std::memory_order_release);
            for (int i = 0; i < 2; i++) { pause(40000); io.read(f, &got[i * kPiece], kPiece, i * kPiece, &state[i], 2, 3); io.flush(); }
            while (done.load(std::memory_order_acquire) < 3) std::this_thread::yield();
            bad = state[0] != 2 || state[1] != 2 || got != want;
        }
        stop = true; for (auto& x : t) x.join();
    }
    over = true; guard.join(); std::error_code e; std::filesystem::remove(path, e); std::printf("%lld rounds, %s\n", (long long)rounds, bad ? "FAILED: wrong data" : "ok"); return bad;
}
