// What a 4 KB write to a new attention memory costs on Windows: 40 layers write a block each, 70 times, in extents of 64 blocks for each layer.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>
#include "platform.h"
#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#include <winioctl.h>
#endif
using namespace mk;
using Clock = std::chrono::steady_clock;
static double us(Clock::time_point t) { return std::chrono::duration<double, std::micro>(Clock::now() - t).count(); }
static double on_disk() {
#ifdef _WIN32
    DWORD hi = 0, lo = GetCompressedFileSizeA("w.kv", &hi); return ((uint64_t(hi) << 32) + lo) / 1e6;
#else
    return 0;
#endif
}
static void prepare([[maybe_unused]] bool sparse, [[maybe_unused]] uint64_t reserve) {
#ifdef _WIN32
    HANDLE h = CreateFileA("w.kv", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, 0, nullptr); DWORD n;
    if (sparse && !DeviceIoControl(h, FSCTL_SET_SPARSE, nullptr, 0, nullptr, 0, &n, nullptr)) std::printf("not sparse\n");
    if (reserve) { LARGE_INTEGER to; to.QuadPart = reserve; if (!SetFilePointerEx(h, to, nullptr, FILE_BEGIN) || !SetEndOfFile(h)) std::printf("not reserved\n"); }
    CloseHandle(h);
#endif
}
int main(int argc, char** argv) {
    const size_t P = 4096; const int layers = 40, slots = 70; Buffer b(P), zero(size_t(layers) * 64 * P); std::memset(b.p, 7, b.n);
    const auto at = [&](int slot, int layer) { return ((uint64_t(slot) / 64 * layers + layer) * 64 + slot % 64) * P; };
    struct Way { const char* name; bool direct, sparse, reserve, fill; int gap; bool sleep; };
    for (int k = 1; k < argc; k++) for (const Way& w : {Way{"past", 1, 0, 0, 0, 1, 0}, {"past, sparse", 1, 1, 0, 0, 1, 0}, {"past, end of file set", 1, 0, 1, 0, 1, 0}, {"past, filled extent by extent", 1, 0, 0, 1, 1, 0}, {"through the cache", 0, 0, 0, 0, 1, 0}}) {
        std::filesystem::current_path(argv[k]); if (!std::strcmp(w.name, "past")) std::printf("WRITES in %s, with 1 ms of computing between two writes\n", argv[k]);
        std::remove("w.kv"); prepare(w.sparse, w.reserve ? uint64_t(2) * layers * 64 * P : 0); File f, r; f.open_rw("w.kv", w.direct); r.open("w.kv", true);
        for (int time = 0; time < 2; time++) {
            std::vector<double> open, other; double fill = 0;
            for (int s = 0; s < slots; s++) {
                if (w.fill && !time && s % 64 == 0) { const auto t = Clock::now(); f.write_at(zero.p, zero.n, at(s, 0)); fill += us(t); }
                for (int l = 0; l < layers; l++) {
                    if (w.sleep) std::this_thread::sleep_for(std::chrono::milliseconds(w.gap)); else for (const auto t = Clock::now(); us(t) < w.gap * 1000;) {}
                    const auto t = Clock::now(); f.write_at(b.p, P, at(s, l)); (s % 64 ? other : open).push_back(us(t));
                }
            }
            const auto mid = [](std::vector<double>& v) { std::sort(v.begin(), v.end()); return v[v.size() / 2]; }; double sum = 0; for (auto* v : {&open, &other}) for (double x : *v) sum += x;
            const double first = mid(open), usual = mid(other);
            std::printf("WRITES %-30s %s: first of an extent %7.1f, others median %7.1f, 99%% %7.1f, mean of all %7.1f us; filling %6.1f ms; size %5.1f, on disk %5.1f MB\n", w.name, time ? "again" : "new  ", first, usual, other[other.size() * 99 / 100], sum / (slots * layers), fill / 1000, std::filesystem::file_size("w.kv") / 1e6, on_disk()); std::fflush(stdout);
        }
        f.close(); r.close();
    }
    std::remove("w.kv");
#ifdef _WIN32
    const auto memory = [](const char* when) { MEMORYSTATUSEX m; m.dwLength = sizeof m; GlobalMemoryStatusEx(&m); PERFORMANCE_INFORMATION p; GetPerformanceInfo(&p, sizeof p); std::printf("WRITES %s: available %.0f MB, system cache %.0f MB\n", when, m.ullAvailPhys / 1e6, double(p.SystemCache) * p.PageSize / 1e6); };
    for (bool direct : {true, false}) {
        memory(direct ? "before 1 GB past the cache" : "before 1 GB through the cache"); File f; f.open_rw("w.kv", direct); const auto t = Clock::now(); for (int i = 0; i < 262144; i++) f.write_at(b.p, P, i * P);
        std::printf("WRITES 1 GB in %.1f s\n", us(t) / 1e6); memory("after it"); std::this_thread::sleep_for(std::chrono::seconds(3)); memory("3 s later"); f.close(); memory("closed"); std::remove("w.kv"); memory("deleted");
    }
#endif
}
