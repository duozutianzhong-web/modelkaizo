#include "platform.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <new>
#include <set>
#include <stdexcept>
#include <thread>
#include <utility>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <psapi.h>
#include <vector>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach/mach.h>
#include <sys/sysctl.h>
#endif
#endif

namespace mk {

[[noreturn]] static void fail(const char* what, const std::string& path) {
#ifdef _WIN32
    throw std::runtime_error(std::string(what) + ": " + path + " (error " + std::to_string(GetLastError()) + ")");
#else
    throw std::runtime_error(std::string(what) + ": " + path + ": " + std::strerror(errno));
#endif
}

#ifdef _WIN32
static std::wstring widen(const std::string& s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
    return w;
}
static void* open_win(const std::string& p, DWORD access, DWORD disp, DWORD flags) {
    HANDLE h = CreateFileW(widen(p).c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, disp, flags, nullptr);
    return h == INVALID_HANDLE_VALUE ? nullptr : h;
}
void File::open(const std::string& path, bool direct) {
    close(); path_ = path; direct_ = direct;
    if (direct) h_ = open_win(path, GENERIC_READ, OPEN_EXISTING, FILE_FLAG_NO_BUFFERING);
    if (!h_) { direct_ = false; h_ = open_win(path, GENERIC_READ, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL); }
    if (!h_) fail("cannot open", path);
}
void File::create(const std::string& path) {
    close(); path_ = path; direct_ = false;
    h_ = open_win(path, GENERIC_READ | GENERIC_WRITE, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL);
    if (!h_) fail("cannot create", path);
}
void File::open_rw(const std::string& path) {
    close(); path_ = path; direct_ = false;
    h_ = open_win(path, GENERIC_READ | GENERIC_WRITE, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL);
    if (!h_) fail("cannot open", path);
}
void File::close() { if (h_) CloseHandle(h_); h_ = nullptr; }
bool File::is_open() const { return h_ != nullptr; }
uint64_t File::size() const { LARGE_INTEGER s; if (!GetFileSizeEx(h_, &s)) fail("size", path_); return s.QuadPart; }
void File::read_at(void* dst, size_t n, uint64_t off) const {
    auto* d = static_cast<char*>(dst);
    while (n) {
        OVERLAPPED o{}; o.Offset = (DWORD)off; o.OffsetHigh = (DWORD)(off >> 32);
        DWORD want = (DWORD)std::min<size_t>(n, 1u << 30), got = 0;
        if (!ReadFile(h_, d, want, &got, &o) || !got) {
            if (direct_ && GetLastError() == ERROR_HANDLE_EOF) return;
            fail("read", path_);
        }
        if (direct_ && off + got >= size()) return;
        d += got; off += got; n -= got;
    }
}
void File::write_at(const void* src, size_t n, uint64_t off) {
    auto* s = static_cast<const char*>(src);
    while (n) {
        OVERLAPPED o{}; o.Offset = (DWORD)off; o.OffsetHigh = (DWORD)(off >> 32);
        DWORD want = (DWORD)std::min<size_t>(n, 1u << 30), got = 0;
        if (!WriteFile(h_, s, want, &got, &o)) fail("write", path_);
        s += got; off += got; n -= got;
    }
}
void File::sync() { FlushFileBuffers(h_); }
void* big_alloc(size_t n) {
    void* p = VirtualAlloc(nullptr, n, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!p) throw std::bad_alloc();
    return p;
}
void big_free(void* p, size_t) { VirtualFree(p, 0, MEM_RELEASE); }
uint64_t rss_bytes() { PROCESS_MEMORY_COUNTERS c{}; GetProcessMemoryInfo(GetCurrentProcess(), &c, sizeof c); return c.WorkingSetSize; }
uint64_t peak_rss_bytes() { PROCESS_MEMORY_COUNTERS c{}; GetProcessMemoryInfo(GetCurrentProcess(), &c, sizeof c); return c.PeakWorkingSetSize; }
uint64_t total_ram_bytes() { MEMORYSTATUSEX m{}; m.dwLength = sizeof m; GlobalMemoryStatusEx(&m); return m.ullTotalPhys; }
int physical_cores() {
    DWORD len = 0; GetLogicalProcessorInformation(nullptr, &len);
    std::vector<SYSTEM_LOGICAL_PROCESSOR_INFORMATION> v(len / sizeof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION));
    int n = 0;
    if (!v.empty() && GetLogicalProcessorInformation(v.data(), &len))
        for (auto& i : v) n += i.Relationship == RelationProcessorCore;
    return n ? n : (int)std::thread::hardware_concurrency();
}
#else
void File::open(const std::string& path, bool direct) {
    close(); path_ = path; direct_ = false;
#ifdef O_DIRECT
    if (direct) { fd_ = ::open(path.c_str(), O_RDONLY | O_DIRECT | O_CLOEXEC); direct_ = fd_ >= 0; }
#endif
    if (fd_ < 0) fd_ = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd_ < 0) fail("cannot open", path);
#ifdef __APPLE__
    if (direct && fcntl(fd_, F_NOCACHE, 1) == 0) direct_ = true;
#endif
}
void File::create(const std::string& path) {
    close(); path_ = path; direct_ = false;
    fd_ = ::open(path.c_str(), O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd_ < 0) fail("cannot create", path);
}
void File::open_rw(const std::string& path) {
    close(); path_ = path; direct_ = false;
    fd_ = ::open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (fd_ < 0) fail("cannot open", path);
}
void File::close() { if (fd_ >= 0) ::close(fd_); fd_ = -1; }
bool File::is_open() const { return fd_ >= 0; }
uint64_t File::size() const { struct stat s; if (fstat(fd_, &s)) fail("size", path_); return s.st_size; }
void File::read_at(void* dst, size_t n, uint64_t off) const {
    auto* d = static_cast<char*>(dst);
    while (n) {
        ssize_t got = ::pread(fd_, d, n, (off_t)off);
        if (got < 0 && errno == EINTR) continue;
        if (got < 0) fail("read", path_);
        if (got == 0) { if (direct_) return; throw std::runtime_error("unexpected end of file: " + path_); }
        // An aligned direct read may legitimately run past the last byte of the file.
        if (direct_ && got % (ssize_t)kPage) return;
        d += got; off += got; n -= got;
    }
}
void File::write_at(const void* src, size_t n, uint64_t off) {
    auto* s = static_cast<const char*>(src);
    while (n) {
        ssize_t got = ::pwrite(fd_, s, n, (off_t)off);
        if (got < 0 && errno == EINTR) continue;
        if (got <= 0) fail("write", path_);
        s += got; off += got; n -= got;
    }
}
void File::sync() { fsync(fd_); }
static constexpr size_t kHuge = size_t(2) << 20;
// Large blocks come straight from the kernel: zeroed, and only counted as used once touched.
void* big_alloc(size_t n) {
    if (n < kHuge) {
        void* p = nullptr;
        if (posix_memalign(&p, kPage, align_up(n, kPage))) throw std::bad_alloc();
        std::memset(p, 0, n);
        return p;
    }
    n = align_up(n, kHuge);
    char* m = static_cast<char*>(mmap(nullptr, n + kHuge, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    if (m == MAP_FAILED) throw std::bad_alloc();
    char* p = reinterpret_cast<char*>(align_up(reinterpret_cast<uintptr_t>(m), kHuge));
    if (p > m) munmap(m, p - m);
    if (size_t tail = (m + n + kHuge) - (p + n)) munmap(p + n, tail);
#ifdef MADV_HUGEPAGE
    madvise(p, n, MADV_HUGEPAGE);
#endif
    return p;
}
void big_free(void* p, size_t n) { if (n < kHuge) free(p); else munmap(p, align_up(n, kHuge)); }
uint64_t peak_rss_bytes() {
    struct rusage u; getrusage(RUSAGE_SELF, &u);
#ifdef __APPLE__
    return u.ru_maxrss;
#else
    return uint64_t(u.ru_maxrss) * 1024;
#endif
}
#ifdef __APPLE__
uint64_t rss_bytes() {
    mach_task_basic_info i; mach_msg_type_number_t c = MACH_TASK_BASIC_INFO_COUNT;
    return task_info(mach_task_self(), MACH_TASK_BASIC_INFO, (task_info_t)&i, &c) == KERN_SUCCESS ? i.resident_size : 0;
}
int physical_cores() { int n = 0; size_t l = sizeof n; sysctlbyname("hw.physicalcpu", &n, &l, nullptr, 0); return n ? n : 1; }
#else
uint64_t rss_bytes() {
    std::ifstream f("/proc/self/statm"); uint64_t a = 0, b = 0; f >> a >> b; return b * sysconf(_SC_PAGESIZE);
}
int physical_cores() {
    std::ifstream f("/proc/cpuinfo"); std::string l; std::set<std::pair<int, int>> s; int phys = 0;
    while (std::getline(f, l)) {
        auto c = l.find(':'); if (c == std::string::npos) continue;
        if (l.rfind("physical id", 0) == 0) phys = atoi(l.c_str() + c + 1);
        if (l.rfind("core id", 0) == 0) s.insert({phys, atoi(l.c_str() + c + 1)});
    }
    int hw = (int)std::thread::hardware_concurrency();
    return s.empty() ? (hw ? hw : 1) : (int)s.size();
}
#endif
uint64_t total_ram_bytes() { return uint64_t(sysconf(_SC_PHYS_PAGES)) * sysconf(_SC_PAGESIZE); }
#endif

double now_s() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

}  // namespace mk
