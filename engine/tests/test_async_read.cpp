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

// More reads at once than there is room for, past the cache, the last of them longer than what is left; and one that cannot succeed.
static bool many(const std::string& path) {
    constexpr size_t kReads = 300; std::vector<uint8_t> want(kReads * kPage - 3000); std::mt19937 rng(2); for (auto& x : want) x = uint8_t(rng());
    { File f; f.create(path); f.write_at(want.data(), want.size(), 0); }
    File direct, plain; direct.open(path, true); plain.open(path); AsyncReader io(64, 2); Buffer got(kReads * kPage); bool ok = true;
    for (int round = 0; round < 20; round++) {
        std::memset(got.p, 0, got.n); std::vector<std::atomic<int>> state(kReads + 1); for (auto& s : state) s = 1; char c[16];
        for (size_t i = 0; i < kReads; i++) io.read(direct, got.p + i * kPage, kPage, i * kPage, &state[i], 2, 3);
        if (!round) io.read(plain, c, sizeof c, want.size() - 5, &state[kReads], 2, 3); else state[kReads] = 3;
        io.flush(); for (size_t i = 0; i <= kReads; i++) { io.wait(state[i], 1); ok = ok && state[i] == (i < kReads ? 2 : 3); }
        ok = ok && !std::memcmp(got.p, want.data(), want.size());
    }
    return ok;
}

// What it is good for: pages from all over a file, one after the other and many at once, the latter also while the file is open through the cache.
static void compare(const std::string& path) {
    constexpr size_t kPages = 16384, kReads = 2048; std::vector<uint64_t> at(kReads); std::mt19937 rng(3); Buffer b(kReads * kPage), all(kPages * kPage); double ms[3] = {};
    for (size_t i = 0; i < all.n; i++) all.p[i] = uint8_t(i / 5);
    { File f; f.create(path); f.write_at(all.p, all.n, 0); f.sync(); }
    const auto time = [](auto&& f) { const auto t = Clock::now(); f(); return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); };
    for (int kind = 0; kind < 3; kind++) {
        File cached, direct; if (kind == 2) { cached.open(path); cached.read_at(b.p, 1 << 20, 0); } direct.open(path, true); AsyncReader io(256, 8); std::vector<std::atomic<int>> state(kReads); for (auto& x : at) x = rng() % kPages * kPage;
        ms[kind] = time([&] {
            if (!kind) { for (size_t i = 0; i < kReads; i++) direct.read_at(b.p + i * kPage, kPage, at[i]); return; }
            for (size_t i = 0; i < kReads; i++) io.read(direct, b.p + i * kPage, kPage, at[i], &state[i], 1, 2);
            io.flush(); for (auto& s : state) io.wait(s, 0);
        });
    }
    std::printf("%zu pages: %.0f ms one by one, %.0f ms at once, %.0f ms at once with the cache in use\n", kReads, ms[0], ms[1], ms[2]);
}

int main(int argc, char** argv) {
    const double seconds = argc > 1 ? std::atof(argv[1]) : 3; const std::string path = utf8(std::filesystem::temp_directory_path() / ("mk_async_" + std::to_string((unsigned long long)Clock::now().time_since_epoch().count())));
    constexpr size_t kPiece = 4096; std::vector<uint8_t> want(kPiece * 2); for (size_t i = 0; i < want.size(); i++) want[i] = uint8_t(i * 7 + i / 251);
    { File f; f.create(path); f.write_at(want.data(), want.size(), 0); }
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
    bad = bad || !many(path); over = true; guard.join(); compare(path); std::error_code e; std::filesystem::remove(fs_path(path), e); std::printf("%lld rounds, %s\n", (long long)rounds, bad ? "FAILED: wrong data" : "ok"); return bad;
}
