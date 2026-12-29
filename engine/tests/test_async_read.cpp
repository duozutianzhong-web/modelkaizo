// Threads wait for reads while another one collects finished reads for a moment and then goes away. Every wait must end, also when
// that collector was in the way just as a waiting thread wanted to collect, and then found nothing.
// Reads that fail must end every wait too, and say so.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <random>
#include <thread>
#include <vector>

#include "async_read.h"
#include "threadpool.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <ctime>
#endif

using namespace mk;
using Clock = std::chrono::steady_clock;

static bool tells_failure() {
    File closed; AsyncReader io(16, 2); ThreadPool pool(4); std::vector<uint8_t> to(4096); bool told = true;
    for (int round = 0; round < 20 && told; round++) {
        std::vector<std::atomic<int>> state(8); std::atomic<bool> asked{false}; std::atomic<int> failed{0}; for (auto& s : state) s = 1;
        pool.steps([&] { for (auto& s : state) io.read(closed, to.data(), to.size(), 0, &s, 2, 3); io.flush(); asked = true; },
            pool.step(8, 1, [&](int a, int e) { if (round % 2) wait_until([&] { return asked.load(); }); for (; a < e; a++) { io.wait(state[a], 1); failed += state[a] == 3; } }));
        told = failed == 8;
    }
    return told;
}

// More reads at once than there is room for, the last of them, past the cache, longer than what is left; and one that cannot succeed.
static bool many(const std::string& path, bool cached) {
    constexpr size_t kReads = 300; std::vector<uint8_t> want(kReads * kPage - 3000); std::mt19937 rng(2); for (auto& x : want) x = uint8_t(rng());
    { File f; f.create(path); f.write_at(want.data(), want.size(), 0); }
    File direct, plain; direct.open(path, !cached); plain.open(path, kOneWay); AsyncReader io(64, 2, cached); Buffer got(kReads * kPage); bool ok = true;
    for (int round = 0; round < 20; round++) {
        std::memset(got.p, 0, got.n); std::vector<std::atomic<int>> state(kReads + 1); for (auto& s : state) s = 1; char c[16];
        for (size_t i = 0; i < kReads; i++) io.read(direct, got.p + i * kPage, cached ? std::min(kPage, want.size() - i * kPage) : kPage, i * kPage, &state[i], 2, 3);
        if (!round) io.read(plain, c, sizeof c, want.size() - 5, &state[kReads], 2, 3); else state[kReads] = 3;
        io.flush(); for (size_t i = 0; i <= kReads; i++) { io.wait(state[i], 1); ok = ok && state[i] == (i < kReads ? 2 : 3); }
        ok = ok && !std::memcmp(got.p, want.data(), want.size());
    }
    return ok;
}

static double cpu_s() {  // of the whole program
#ifdef _WIN32
    FILETIME a, b, k, u; GetProcessTimes(GetCurrentProcess(), &a, &b, &k, &u); const auto s = [](const FILETIME& f) { return double(uint64_t(f.dwHighDateTime) << 32 | f.dwLowDateTime) / 1e7; }; return s(k) + s(u);
#else
    return double(std::clock()) / CLOCKS_PER_SEC;
#endif
}
// What it is good for: a few pages from all over a file, one after the other and at once, the latter also while the file is written through
// the cache; and what single writes cost either way. Medians of short bursts, because rented disks limit the reads per second,
// and in the folder it is started in, which in CI is on the faster disk.
static void compare(const std::string& path) {
    constexpr size_t kPages = 16384, kReads = 64; Buffer b(kReads * kPage), all(kPages * kPage); std::mt19937 rng(3); for (size_t i = 0; i < all.n; i++) all.p[i] = uint8_t(i / 5);
    { File f; f.open_rw(path, kOneWay); f.write_at(all.p, all.n, 0); f.sync(); }
    double ms[7]; const auto since = [](Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); };
    const auto median = [](std::vector<double>& v) { std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end()); return v[v.size() / 2]; };
    for (int kind = 0; kind < 3; kind++) {
        File direct, rw; direct.open(path, true); rw.open_rw(path, kind < 2 && kOneWay); AsyncReader io(256, 8); std::vector<double> t, begun, written;
        for (int round = 0; round < 41; round++) {
            uint64_t at[kReads]; std::atomic<int> state[kReads]; for (size_t i = 0; i < kReads; i++) { at[i] = rng() % kPages * kPage; state[i] = 0; }
            auto t0 = Clock::now(); for (int i = 0; i < 8; i++) rw.write_at(all.p, kPage, rng() % kPages * kPage); written.push_back(since(t0) / 8);
            t0 = Clock::now();
            if (!kind) for (size_t i = 0; i < kReads; i++) direct.read_at(b.p + i * kPage, kPage, at[i]);
            else { for (size_t i = 0; i < kReads; i++) io.read(direct, b.p + i * kPage, kPage, at[i], &state[i], 1, 2); io.flush(); begun.push_back(since(t0)); for (auto& s : state) io.wait(s, 0); }
            t.push_back(since(t0));
        }
        ms[kind] = median(t); if (kind) { ms[2 + kind] = median(written); ms[4 + kind] = median(begun); }
    }
    std::printf("%zu pages: %.2f ms one by one, %.2f ms at once (%.2f ms to begin), %.2f ms (%.2f) with writes through the cache; a write %.3f ms, through the cache %.3f ms\n", kReads, ms[0], ms[1], ms[5], ms[2], ms[6], ms[3], ms[4]);
    {   // Pieces as large as an expert, 2 GB of them.
        constexpr size_t kPiece = 128 * kPage, kCount = 4096, kRoom = 32; Buffer room(kRoom * kPiece); File direct; direct.open(path, true); AsyncReader io(256, 8); std::atomic<int> state[kRoom];
        const auto t0 = Clock::now(); const double c0 = cpu_s();
        for (size_t i = 0; i < kCount + kRoom; i++) {
            auto& s = state[i % kRoom]; if (i >= kRoom) io.wait(s, 0);
            if (i < kCount) { s = 0; io.read(direct, room.p + i % kRoom * kPiece, kPiece, i * 7 % (kPages / 128) * kPiece, &s, 1, 2); io.flush(); }
        }
        std::printf("pieces of 512 KB: %.2f s per GB, CPU %.3f s per GB\n", since(t0) / 2000, (cpu_s() - c0) / 2);
    }
    std::error_code e; std::filesystem::remove(fs_path(path), e);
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
    bad = bad || !many(path, false) || !many(path, true) || !tells_failure(); over = true; guard.join(); std::error_code e; std::filesystem::remove(fs_path(path), e); compare(utf8(fs_path(path).filename())); std::printf("%lld rounds, %s\n", (long long)rounds, bad ? "FAILED" : "ok"); return bad;
}
