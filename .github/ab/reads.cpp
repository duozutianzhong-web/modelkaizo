// reads FILE make | reads FILE NAME: experts of 512 KB with 32 on the way, and bursts of 64 pages, as the engine opens its files
#include <windows.h>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "async_read.h"
#ifdef NEW
#define ONE_WAY , mk::kOneWay
#else
#define ONE_WAY
#endif
using namespace mk;
static double cpu_s() { FILETIME a, b, k, u; GetProcessTimes(GetCurrentProcess(), &a, &b, &k, &u); auto s = [](const FILETIME& f) { return double(uint64_t(f.dwHighDateTime) << 32 | f.dwLowDateTime) / 1e7; }; return s(k) + s(u); }
int main(int, char** v) {
    const std::string path = v[1]; constexpr size_t kMb = 512, kPiece = 512 << 10, kRoom = 32, kCount = 4096;
    if (!std::strcmp(v[2], "make")) { Buffer b(1 << 20); for (size_t i = 0; i < b.n; i++) b.p[i] = uint8_t(i * 7 + i / 251); File f; f.open_rw(path ONE_WAY); for (size_t i = 0; i < kMb; i++) f.write_at(b.p, b.n, i << 20); f.sync(); return 0; }
    File other, direct; other.open(path ONE_WAY); direct.open(path, true); Buffer b(kRoom * kPiece); other.read_at(b.p, 1 << 20, 0);
    AsyncReader io(256, 8); std::atomic<int> state[64]; double t0 = now_s(), c0 = cpu_s(), ask = 0;
    for (size_t i = 0; i < kCount + kRoom; i++) {
        auto& s = state[i % kRoom]; if (i >= kRoom) io.wait(s, 0);
        if (i < kCount) { s = 0; const double a = now_s(); io.read(direct, b.p + i % kRoom * kPiece, kPiece, i * 389 % (kMb * 2) * kPiece, &s, 1, 2); io.flush(); ask += now_s() - a; }
    }
    const double wall = (now_s() - t0) / 2, cpu = (cpu_s() - c0) / 2; t0 = now_s(); c0 = cpu_s();
    for (int r = 0; r < 200; r++) { for (size_t i = 0; i < 64; i++) { state[i] = 0; io.read(direct, b.p + i * kPage, kPage, (r * 64 + i) * 7919 % (kMb * 256) * kPage, &state[i], 1, 2); } io.flush(); for (auto& s : state) io.wait(s, 0); }
    std::printf("AB %s: experts %.3f s per GB, CPU %.3f s per GB, asking %.3f s per GB; 64 pages %.2f ms, CPU %.3f ms\n", v[2], wall, cpu, ask / 2, (now_s() - t0) * 5, (cpu_s() - c0) * 5); return 0;
}
