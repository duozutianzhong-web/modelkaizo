// OS layer: positioned file reads (optionally bypassing the page cache), aligned memory, timing, RSS.
#pragma once
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>

namespace mk {

// Paths are UTF-8 everywhere in the engine.
inline std::filesystem::path fs_path(const std::string& s) { return std::filesystem::path(std::u8string(s.begin(), s.end())); }

class File {
public:
    File() = default;
    ~File() { close(); }
    File(const File&) = delete;
    File& operator=(const File&) = delete;

    // direct=true asks the OS to bypass its cache; offset, size and buffer must then be 4096-aligned.
    // Falls back to buffered reads where the filesystem refuses direct access.
    void open(const std::string& path, bool direct = false);
    void create(const std::string& path);   // truncates, read-write
    void open_rw(const std::string& path);  // creates if missing, keeps contents
    void close();
    bool is_open() const;
    bool is_direct() const { return direct_; }
    uint64_t size() const;
    void read_at(void* dst, size_t n, uint64_t off) const;
    void write_at(const void* src, size_t n, uint64_t off);
    void sync();
    const std::string& path() const { return path_; }
#ifndef _WIN32
    int fd() const { return fd_; }
#endif

private:
#ifdef _WIN32
    void* h_ = nullptr;
#else
    int fd_ = -1;
#endif
    bool direct_ = false;
    std::string path_;
};

constexpr size_t kPage = 4096;
inline uint64_t align_up(uint64_t v, uint64_t a) { return (v + a - 1) / a * a; }

// Zero-initialised, 2MB-aligned when large (huge pages requested where available).
void* big_alloc(size_t n);
void big_free(void* p, size_t n);

struct Buffer {
    uint8_t* p = nullptr;
    size_t n = 0;
    Buffer() = default;
    explicit Buffer(size_t bytes) { reset(bytes); }
    ~Buffer() { reset(0); }
    Buffer(const Buffer&) = delete;
    Buffer& operator=(const Buffer&) = delete;
    Buffer(Buffer&& o) noexcept : p(o.p), n(o.n) { o.p = nullptr; o.n = 0; }
    Buffer& operator=(Buffer&& o) noexcept { if (this != &o) { reset(0); p = o.p; n = o.n; o.p = nullptr; o.n = 0; } return *this; }
    void reset(size_t bytes) {
        if (p) big_free(p, n);
        p = nullptr; n = bytes;
        if (bytes) p = static_cast<uint8_t*>(big_alloc(bytes));
    }
    template <class T> T* as() const { return reinterpret_cast<T*>(p); }
};

double now_s();
uint64_t rss_bytes();
uint64_t peak_rss_bytes();
uint64_t total_ram_bytes();
int physical_cores();

}  // namespace mk
