// Reading and writing the file that holds a saved conversation.
#pragma once
#include <filesystem>
#include <stdexcept>
#include <vector>

#include "block_memory.h"

namespace mk {

struct BlockModel::Out {
    File f; uint64_t at = 0; std::vector<uint8_t> buf; std::string path;
    explicit Out(const std::string& p) : path(p) { f.create(p + ".tmp"); }
    void raw(const void* p, size_t n) { auto* b = (const uint8_t*)p; buf.insert(buf.end(), b, b + n); if (buf.size() > (size_t(4) << 20)) flush(); }
    void flush() { if (!buf.empty()) f.write_at(buf.data(), buf.size(), at); at += buf.size(); buf.clear(); }
    template <class T> void one(const T& v) { raw(&v, sizeof v); }
    template <class T> void vec(const std::vector<T>& v) { one<uint64_t>(v.size()); raw(v.data(), v.size() * sizeof(T)); }
    void done() { flush(); f.sync(); f.close(); std::filesystem::rename(fs_path(path + ".tmp"), fs_path(path)); }  // the old file stays until the new one is complete
};
struct BlockModel::In {
    File f; uint64_t at = 0;
    explicit In(const std::string& p) { f.open(p); }
    void raw(void* p, size_t n) { if (at + n > f.size()) throw std::runtime_error("saved conversation is damaged"); if (n) f.read_at(p, n, at); at += n; }
    template <class T> T one() { T v; raw(&v, sizeof v); return v; }
    template <class T> void vec(std::vector<T>& v) { const uint64_t n = one<uint64_t>(); if (n * sizeof(T) > f.size()) throw std::runtime_error("saved conversation is damaged"); v.resize(n); raw(v.data(), n * sizeof(T)); }
};

}  // namespace mk
