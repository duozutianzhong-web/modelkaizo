// Reading and writing the file that holds a saved conversation.
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

#include "kernels.h"
#include "platform.h"

namespace mk {

// 128 floats in 450 bytes instead of 512, without loss: the largest exponent, by how much the others are below it in 4 bits each,
// and the other 24 bits of every number. Where 4 bits are not enough, the exponent itself follows at the end.
struct PackedFloats {
    static constexpr int kCount = 128;
    uint8_t top, more, below[kCount / 2], bits[kCount][3], rare[kCount];
    size_t size() const { return offsetof(PackedFloats, rare) + more; }
    void pack(const float* p) {
        uint32_t u[kCount]; uint8_t e[kCount], d[kCount]; std::memcpy(u, p, sizeof u); top = more = 0;
        for (int i = 0; i < kCount; i++) { e[i] = uint8_t(u[i] >> 23); top = std::max(top, e[i]); u[i] = (u[i] & 0x7fffff) | (u[i] >> 31 << 23); }
        for (int i = 0; i < kCount; i++) d[i] = std::min<uint8_t>(uint8_t(top - e[i]), 15);
        for (int i = 0; i < kCount / 2; i++) below[i] = uint8_t(d[2 * i] | d[2 * i + 1] << 4);
        for (int i = 0; i < kCount; i++) { for (int b = 0; b < 3; b++) bits[i][b] = uint8_t(u[i] >> 8 * b); if (d[i] == 15) rare[more++] = e[i]; }
    }
    void unpack(float* p) const {
        uint32_t u[kCount]; int r = 0;
        for (int i = 0; i < kCount; i++) { const int d = below[i / 2] >> i % 2 * 4 & 15, e = d == 15 ? rare[r++ % kCount] : top - d; const uint32_t m = bits[i][0] | bits[i][1] << 8 | bits[i][2] << 16; u[i] = m >> 23 << 31 | uint32_t(uint8_t(e)) << 23 | (m & 0x7fffff); }
        std::memcpy(p, u, sizeof u);
    }
};
// Both sides add up all they are given, numbers before packing and after unpacking. So what is loaded is exactly what was saved.
struct StateSum {
    uint64_t sum = 1469598103934665603ull;
    void add(const void* p, size_t n) {
        const auto* b = (const uint8_t*)p; uint64_t x = 0; for (; n >= 8; b += 8, n -= 8) { std::memcpy(&x, b, 8); next(x); }
        if (n) { x = 0; std::memcpy(&x, b, n); next(x); }
    }
private:
    void next(uint64_t x) { sum = (sum ^ x) * 0x9e3779b97f4a7c15ull; sum ^= sum >> 32; }
};
struct StateOut : StateSum {
    File f; uint64_t at = 0; std::vector<uint8_t> buf; std::string path;
    explicit StateOut(const std::string& p) : path(p) { f.create(p + ".tmp"); }
    ~StateOut() { if (f.is_open()) { f.close(); std::error_code ec; std::filesystem::remove(fs_path(path + ".tmp"), ec); } }  // it failed
    void raw(const void* p, size_t n) { add(p, n); put(p, n); }
    void put(const void* p, size_t n) { auto* b = (const uint8_t*)p; buf.insert(buf.end(), b, b + n); if (buf.size() > (size_t(4) << 20)) flush(); }
    void flush() { if (!buf.empty()) f.write_at(buf.data(), buf.size(), at); at += buf.size(); buf.clear(); }
    template <class T> void one(const T& v) { raw(&v, sizeof v); }
    template <class T> void same(const T& v) { one(v); }  // what StateIn reads with the same call
    template <class T> void vec(const std::vector<T>& v) { one<uint64_t>(v.size()); raw(v.data(), v.size() * sizeof(T)); }
    void floats(const float* p, size_t n) { add(p, n * 4); PackedFloats z; for (; n >= z.kCount; p += z.kCount, n -= z.kCount) { z.pack(p); put(&z, z.size()); } put(p, n * 4); }
    bool whole(const float*, size_t, bool) { return false; }  // see StateIn
    void done() { put(&sum, sizeof sum); flush(); f.sync(); f.close(); replace_file(path + ".tmp", path); }
};
struct StateIn : StateSum {
    File f; uint64_t at = 0; std::vector<uint8_t> buf; size_t used = 0, older = 0;  // older: the number that begins and ends a file of the older form, in which nothing is packed or left out; 0: this is not one
    // The number a file begins with tells its form, the next one the model: mark, or before that the size of its file.
    StateIn(const std::string& p, uint64_t magic, uint64_t mark, uint64_t older_magic, uint64_t size) {
        f.open(p); const uint64_t m = one<uint64_t>(), w = one<uint64_t>(); if (m == older_magic) older = m;
        if (older ? w != size : m != magic || w != mark) throw std::runtime_error("the conversation was saved with a different model or version");
    }
    void raw(void* p, size_t n) { get(p, n); add(p, n); }
    void get(void* p, size_t n) {
        for (auto* d = (uint8_t*)p; n;) {
            if (used == buf.size()) { buf.resize((size_t)std::min<uint64_t>(size_t(4) << 20, f.size() - at)); if (buf.empty()) throw std::runtime_error("saved conversation is damaged"); f.read_at(buf.data(), buf.size(), at); at += buf.size(); used = 0; }
            const size_t k = std::min(n, buf.size() - used); std::memcpy(d, &buf[used], k); d += k; n -= k; used += k;
        }
    }
    template <class T> T one() { T v; raw(&v, sizeof v); return v; }
    template <class T> void same(T& v) { v = one<T>(); }
    template <class T> void vec(std::vector<T>& v) { vec(v, one<uint64_t>()); }
    template <class T> void vec(std::vector<T>& v, uint64_t n) { if (n > f.size() / sizeof(T)) throw std::runtime_error("saved conversation is damaged"); v.resize(n); raw(v.data(), n * sizeof(T)); }
    void floats(float* p, size_t n) {
        if (older) return raw(p, n * 4);
        float* const to = p; const size_t all = n; PackedFloats z; for (; n >= z.kCount; p += z.kCount, n -= z.kCount) { get(&z, offsetof(PackedFloats, rare)); if (z.more > z.kCount) throw std::runtime_error("saved conversation is damaged"); get(z.rare, z.more); z.unpack(p); } get(p, n * 4); add(to, all * 4);
    }
    bool whole(float* p, size_t n, bool counted) { if (older) { if (counted) one<uint64_t>(); raw(p, n * 4); } return older; }
    void done() { const uint64_t is = older ? older : sum; if (uint64_t was; get(&was, sizeof was), was != is) throw std::runtime_error("saved conversation is damaged"); }
};

// The gated delta rule folds its updates into its matrix 16 tokens at a time. Of the updates [head][group & 1][token][width] only
// those of the tokens in the unfinished group are still needed. counted: the older form has their number before them.
template <class F> void open_group(F& f, float* p, int heads, int width, int64_t group, int64_t len, bool counted = false) {
    if (f.whole(p, size_t(heads) * 2 * kGroup * width, counted)) return;
    const int64_t n = len - group * kGroup; if (n < 0 || n > kGroup) throw std::runtime_error("saved conversation is damaged");
    for (int h = 0; h < heads; h++) f.floats(p + (size_t(h) * 2 + size_t(group & 1)) * kGroup * width, size_t(n) * width);
}

}  // namespace mk
