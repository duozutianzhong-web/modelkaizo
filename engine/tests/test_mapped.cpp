// A file that lies in memory: what is read there, and what happens if a page of it cannot be read.
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#endif
#include "platform.h"

using namespace mk;
static int bad = 0;
static void check(bool ok, const char* what) { std::printf("%s %s\n", ok ? "ok  " : "FAIL", what); bad += !ok; }
constexpr uint64_t kStep = 61;  // every page is read at 67 places, always at others; all of it takes minutes with the checker for races
static uint8_t value(uint64_t i) { return uint8_t(i * 2654435761u >> 13 | 1); }

int main() {
    const std::string path = "mapped.tmp"; const uint64_t n = 64 * 1048576 + 100;
    { std::vector<uint8_t> x(n); for (uint64_t i = 0; i < n; i++) x[i] = value(i); File f; f.create(path); f.write_at(x.data(), n, 0); f.sync(); }
    {
        [[maybe_unused]] const uint64_t before = rss_bytes(); File f; f.open(path); auto m = MappedFile::of(f), other = MappedFile::of(f); if (!m || !other) { std::printf("the system does not do it\n"); return 1; }
        bool same = true; for (uint64_t i = 0; i < n; i += kStep) same = same && *m->at(i) == value(i);
        check(same, "the same bytes"); check(!m->failed(), "nothing failed"); check(m->there(0, n), "all of it is there");
#ifndef __SANITIZE_THREAD__  // which needs memory of its own for all that is read; the other runs of this test measure it
        check(rss_bytes() < before + 32 * 1048576, "it does not count as memory of our own");
#endif
        check(!MappedFile::mend(1000), "an address elsewhere is nobody's");
        // Several threads run into pages that cannot be read.
        std::vector<std::thread> t; std::atomic<int> odd{0};
#ifdef _WIN32
        ULONG_PTR what[3] = {0, ULONG_PTR(m->at(n / 2)), 0xC000000E}; RaiseException(EXCEPTION_IN_PAGE_ERROR, 0, 3, what);  // as the system does it
        const uint64_t from = 0;
#else
        File w; w.open_rw(path); w.resize(n / 2); const uint64_t from = align_up(n / 2, kPage);
#endif
        for (int k = 0; k < 8; k++) t.emplace_back([&, k] { for (uint64_t i = from + k; i < n; i += kStep) if (*m->at(i)) odd++; });
        for (auto& x : t) x.join();
        check(odd == 0, "zeros instead of what cannot be read"); check(m->failed(), "and it says so");
#ifdef _WIN32
        bool still = true; for (uint64_t i = 0; i < n; i += kStep) still = still && *other->at(i) == value(i); check(still && !other->failed(), "another view goes on");
#else
        bool still = true; for (uint64_t i = 0; i < n / 2; i += kStep) still = still && *m->at(i) == value(i) && *other->at(i) == value(i); check(still && !other->failed(), "what can be read stays");
#endif
    }
    std::filesystem::remove(path); return bad != 0;
}
