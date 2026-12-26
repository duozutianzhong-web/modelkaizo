// What it costs that reads through one synchronous Windows handle go one after the other: the same batches of reads with and without a lock.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <mutex>
#include <random>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <vector>
int main(int, char** v) {
    const int f = open(v[1], O_RDONLY | O_DIRECT); struct stat st; fstat(f, &st); std::mt19937_64 rng(std::random_device{}()); using C = std::chrono::steady_clock;
    for (auto [size, batch, threads] : {std::tuple<size_t, int, int>{512 << 10, 8, 8}, {4096, 32, 32}}) {
        std::vector<double> t[2]; char* buf = (char*)aligned_alloc(4096, size * batch);
        const auto end = C::now() + std::chrono::seconds(6);
        for (int k = 0; C::now() < end; k++) {
            std::vector<off_t> at; for (int i = 0; i < batch; i++) at.push_back(rng() % (st.st_size / size) * size);
            std::mutex m; std::atomic<int> next{0}; const auto a = C::now(); std::vector<std::thread> th;
            for (int j = 0; j < threads; j++) th.emplace_back([&] { for (int i; (i = next++) < batch;) { std::unique_lock<std::mutex> l(m, std::defer_lock); if (k % 2) l.lock(); if (pread(f, buf + i * size, size, at[i]) != (ssize_t)size) abort(); } });
            for (auto& x : th) x.join();
            t[k % 2].push_back(std::chrono::duration<double, std::milli>(C::now() - a).count());
        }
        for (auto& x : t) std::sort(x.begin(), x.end());
        printf("%d reads of %zu KB: together %.2f ms, one after the other %.2f ms (medians of %zu)\n", batch, size >> 10, t[0][t[0].size() / 2], t[1][t[1].size() / 2], t[1].size());
    }
}
