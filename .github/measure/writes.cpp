// What a small write or read of a file costs in each way of opening it, in microseconds: as the attention memory is used (a block per layer, extents of 64).
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <random>
#include <vector>
#include "platform.h"
using namespace mk;
static double us(std::chrono::steady_clock::time_point t) { return std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t).count(); }
template <class F> void timed(const char* what, int n, F&& f) {
    std::vector<double> v; for (int i = 0; i < n; i++) { const auto t = std::chrono::steady_clock::now(); f(i); v.push_back(us(t)); }
    double sum = 0; for (double x : v) sum += x; std::sort(v.begin(), v.end()); std::printf("WRITES %-52s mean %8.1f  median %8.1f  slowest %8.1f\n", what, sum / n, v[n / 2], v[n - 1]); std::fflush(stdout);
}
int main() {
    const size_t P = 4096; Buffer b(256 * P); std::memset(b.p, 7, b.n); const uint64_t layers = 8;
    const auto at = [&](int i) { const uint64_t slot = i / layers, layer = i % layers; return ((slot / 64 * layers + layer) * 64 + slot % 64) * P; };
    for (bool direct : {true, false}) for (int round = 0; round < 2; round++) {
        const std::string way = direct ? "past the cache: " : "through the cache: ";
        std::remove("w.kv"); File f, r; f.open_rw("w.kv", direct); r.open("w.kv", true);
        timed((way + "4 KB, each after the last, grows").c_str(), 300, [&](int i) { f.write_at(b.p, P, i * P); });
        timed((way + "4 KB, over what is there").c_str(), 300, [&](int i) { f.write_at(b.p, P, i * P); });
        timed((way + "read 4 KB past the cache").c_str(), 300, [&](int i) { r.read_at(b.p, P, i * P); });
        f.close(); r.close(); std::remove("w.kv"); f.open_rw("w.kv", direct); r.open("w.kv", true);
        timed((way + "4 KB, a block for each of 8 layers").c_str(), 1024, [&](int i) { f.write_at(b.p, P, at(i)); });
        timed((way + "sync").c_str(), 1, [&](int) { f.sync(); });
        timed((way + "read 4 KB past the cache").c_str(), 300, [&](int i) { r.read_at(b.p, P, at(i)); });
        timed((way + "both in turn").c_str(), 300, [&](int i) { f.write_at(b.p, P, at(1023 - i)); r.read_at(b.p, P, at(i)); });
        f.close(); r.close(); std::remove("w.kv"); f.open_rw("w.kv", direct);
        timed((way + "1 MB, grows").c_str(), 32, [&](int i) { f.write_at(b.p, b.n, i * b.n); });
        timed((way + "4 KB, over what is there, anywhere").c_str(), 300, [&](int i) { f.write_at(b.p, P, uint64_t(i * 7919 % 8192) * P); });
        timed((way + "read 4 KB with the same").c_str(), 300, [&](int i) { f.read_at(b.p, P, uint64_t(i * 104729 % 8192) * P); });
        timed((way + "read 256 bytes with the same").c_str(), 300, [&](int i) { f.read_at(b.p, 256, uint64_t(i * 104729 % 8192) * P + 512); });
        f.close();
    }
    std::remove("w.kv");
}
