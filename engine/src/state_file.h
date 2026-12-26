// Reading and writing the file that holds a saved conversation.
#pragma once
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

#include "kernels.h"
#include "platform.h"

namespace mk {

struct StateOut {
    File f; uint64_t at = 0; std::vector<uint8_t> buf; std::string path;
    explicit StateOut(const std::string& p) : path(p) { f.create(p + ".tmp"); }
    ~StateOut() { if (f.is_open()) { f.close(); std::error_code ec; std::filesystem::remove(fs_path(path + ".tmp"), ec); } }  // it failed
    void raw(const void* p, size_t n) { auto* b = (const uint8_t*)p; buf.insert(buf.end(), b, b + n); if (buf.size() > (size_t(4) << 20)) flush(); }
    void flush() { if (!buf.empty()) f.write_at(buf.data(), buf.size(), at); at += buf.size(); buf.clear(); }
    template <class T> void one(const T& v) { raw(&v, sizeof v); }
    template <class T> void same(const T& v) { one(v); }  // what StateIn reads with the same call
    template <class T> void vec(const std::vector<T>& v) { one<uint64_t>(v.size()); raw(v.data(), v.size() * sizeof(T)); }
    void floats(const float* p, size_t n) { raw(p, n * 4); }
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
    void floats(float* p, size_t n) { raw(p, n * 4); }
};

// The gated delta rule folds its updates into its matrix 16 tokens at a time. Of the updates [head][group & 1][token][width] only
// those of the tokens in the unfinished group are still needed.
template <class F> void open_group(F& f, float* p, int heads, int width, int64_t group, int64_t len) {
    const int64_t n = len - group * kGroup; if (n < 0 || n > kGroup) throw std::runtime_error("saved conversation is damaged");
    for (int h = 0; h < heads; h++) f.floats(p + (size_t(h) * 2 + size_t(group & 1)) * kGroup * width, size_t(n) * width);
}

}  // namespace mk
