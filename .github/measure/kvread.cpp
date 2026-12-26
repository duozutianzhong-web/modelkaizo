// The attention memory with a quarter of it in RAM: per pass each of 24 layers asks for some blocks, computes for 2 ms, waits for the blocks and
// writes one. Prints the time of a pass, and how long asking, waiting and writing held the thread, in ms.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <numeric>
#include <random>
#include "kv_store.h"
using namespace mk;
int main(int argc, char** argv) {
    const int layers = 24, slots = 1024, many = argc > 2 ? std::atoi(argv[2]) : 48; std::mt19937 rng(5);
    const auto now = [] { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); };
    for (const char* e : {".kv", ".rec"}) std::remove((std::string("w") + e).c_str());
    KvStore s(layers, slots, layers * slots / 4, "w", 32); std::vector<const int8_t*> at(slots);
    for (int i = 0; i < slots; i += 64) for (int l = 0; l < layers; l++) { std::vector<int> v(64); std::iota(v.begin(), v.end(), i); for (int x : v) std::memset(s.create(l, x), x % 127, KvStore::kBlock); s.finish(l, v.data(), 64); }
    s.sync(); double ask = 0, wait = 0, write = 0; const int passes = 60; long wrong = 0; const double t0 = now();
    for (int p = 0; p < passes; p++) for (int l = 0; l < layers; l++) {
        std::vector<int> v(slots); std::iota(v.begin(), v.end(), 0); std::shuffle(v.begin(), v.end(), rng); v.resize(many); std::sort(v.begin(), v.end());
        double t = now(); const bool late = s.start(l, v.data(), many, at.data()); if (late) s.submit(); ask += now() - t;
        for (t = now(); now() - t < 2;) {}
        t = now(); if (late) { for (int x : v) if (s.late(l, x)) s.await(l, x); s.finish_reads(); } wait += now() - t;
        for (int x : v) wrong += at[x][77] != x % 127;
        t = now(); std::memset(const_cast<int8_t*>(at[v[0]]), v[0] % 127, KvStore::kBlock); s.write(l, v[0]); write += now() - t; s.unpin(l, v.data(), many);
    }
    std::printf("KVREAD %-8s %3d blocks: pass %7.1f ms (%d of them computing), asking %6.1f, waiting %6.1f, writing %6.1f, wrong %ld\n", argc > 1 ? argv[1] : "", many, (now() - t0) / passes, layers * 2, ask / passes, wait / passes, write / passes, wrong);
}
