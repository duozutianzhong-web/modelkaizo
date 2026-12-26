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
struct StateOut {
    File f; uint64_t at = 0; std::vector<uint8_t> buf; std::string path;
    explicit StateOut(const std::string& p) : path(p) { f.create(p + ".tmp"); }
    ~StateOut() { if (f.is_open()) { f.close(); std::error_code ec; std::filesystem::remove(fs_path(path + ".tmp"), ec); } }  // it failed
    void raw(const void* p, size_t n) { auto* b = (const uint8_t*)p; buf.insert(buf.end(), b, b + n); if (buf.size() > (size_t(4) << 20)) flush(); }
    void flush() { if (!buf.empty()) f.write_at(buf.data(), buf.size(), at); at += buf.size(); buf.clear(); }
    template <class T> void one(const T& v) { raw(&v, sizeof v); }
    template <class T> void same(const T& v) { one(v); }  // what StateIn reads with the same call
    template <class T> void vec(const std::vector<T>& v) { one<uint64_t>(v.size()); raw(v.data(), v.size() * sizeof(T)); }
    void floats(const float* p, size_t n) { PackedFloats z; for (; n >= z.kCount; p += z.kCount, n -= z.kCount) { z.pack(p); raw(&z, z.size()); } raw(p, n * 4); }
    void done() { flush(); f.sync(); f.close(); replace_file(path + ".tmp", path); }
};
struct StateIn {
    File f; uint64_t at = 0; std::vector<uint8_t> buf; size_t used = 0;
    explicit StateIn(const std::string& p) { f.open(p); }
    void raw(void* p, size_t n) {
        for (auto* d = (uint8_t*)p; n;) {
            if (used == buf.size()) { buf.resize((size_t)std::min<uint64_t>(size_t(4) << 20, f.size() - at)); if (buf.empty()) throw std::runtime_error("saved conversation is damaged"); f.read_at(buf.data(), buf.size(), at); at += buf.size(); used = 0; }
            const size_t k = std::min(n, buf.size() - used); std::memcpy(d, &buf[used], k); d += k; n -= k; used += k;
        }
    }
    template <class T> T one() { T v; raw(&v, sizeof v); return v; }
    template <class T> void same(T& v) { v = one<T>(); }
    template <class T> void vec(std::vector<T>& v) { const uint64_t n = one<uint64_t>(); if (n > f.size() / sizeof(T)) throw std::runtime_error("saved conversation is damaged"); v.resize(n); raw(v.data(), n * sizeof(T)); }
    void floats(float* p, size_t n) { PackedFloats z; for (; n >= z.kCount; p += z.kCount, n -= z.kCount) { raw(&z, offsetof(PackedFloats, rare)); if (z.more > z.kCount) throw std::runtime_error("saved conversation is damaged"); raw(z.rare, z.more); z.unpack(p); } raw(p, n * 4); }
};

// The gated delta rule folds its updates into its matrix 16 tokens at a time. Of the updates [head][group & 1][token][width] only
// those of the tokens in the unfinished group are still needed.
template <class F> void open_group(F& f, float* p, int heads, int width, int64_t group, int64_t len) {
    const int64_t n = len - group * kGroup; if (n < 0 || n > kGroup) throw std::runtime_error("saved conversation is damaged");
    for (int h = 0; h < heads; h++) f.floats(p + (size_t(h) * 2 + size_t(group & 1)) * kGroup * width, size_t(n) * width);
}

}  // namespace mk
