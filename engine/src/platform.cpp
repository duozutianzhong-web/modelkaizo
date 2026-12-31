#include "platform.h"
#include "unicode.h"

#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <future>
#include <iostream>
#include <new>
#include <set>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <utility>

#ifdef _WIN32
#include <windows.h>
#include <malloc.h>
#include <psapi.h>
#include <shellapi.h>
#else
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <iconv.h>
#include <poll.h>
#include <spawn.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sched.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __GLIBC__
#include <malloc.h>
#endif
extern char** environ;
#endif

namespace mk {

// The files that lie in memory, for a handler that interrupts any thread anywhere: no locks, nothing that moves.
static constexpr size_t kMaps = 32; static constexpr int kLooks = 64;
static std::atomic<MappedFile*> all_maps[kMaps]; static std::atomic<uintptr_t> map_from[kMaps], map_to[kMaps]; static std::atomic<int> maps{0}; static std::atomic<bool> maps_made{false};
static size_t map_at(uintptr_t at) { size_t i = 0; while (i < kMaps && !(at >= map_from[i] && at < map_to[i])) i++; return i; }
static bool enter(MappedFile* m, const uint8_t* p, uint64_t n) {
    for (size_t i = 0; i < kMaps; i++) if (MappedFile* none = nullptr; all_maps[i].compare_exchange_strong(none, m)) { map_from[i] = reinterpret_cast<uintptr_t>(p); map_to[i] = align_up(reinterpret_cast<uintptr_t>(p) + n, kPage); maps++; maps_made = true; return true; }
    return false;
}
static void leave(MappedFile* m) { for (size_t i = 0; i < kMaps; i++) if (all_maps[i] == m) { map_to[i] = 0; map_from[i] = 0; all_maps[i] = nullptr; maps--; } }

Buffer::~Buffer() { reset(0); }
void Buffer::reset(size_t bytes) {
    if (p) big_free(p, n);
    p = nullptr; n = bytes;
    if (bytes) p = static_cast<uint8_t*>(big_alloc(bytes));
}

std::string for_guests(const std::exception& e) {
    if (const auto* f = dynamic_cast<const FileError*>(&e)) return f->told;
    if (const auto* f = dynamic_cast<const std::filesystem::filesystem_error*>(&e)) return f->code() == std::errc::no_space_on_device ? kDiskFull : FileError("").told;
    return e.what();
}
[[noreturn]] static void fail(const char* what, const std::string& path) {
#ifdef _WIN32
    const DWORD e = GetLastError(); if (e == ERROR_DISK_FULL || e == ERROR_HANDLE_DISK_FULL || e == ERROR_DISK_QUOTA_EXCEEDED) throw std::runtime_error(kDiskFull);
    throw FileError(std::string(what) + ": " + path + " (error " + std::to_string(e) + ")");
#else
    const int e = errno; if (e == ENOSPC || e == EDQUOT) throw std::runtime_error(kDiskFull);
    throw FileError(std::string(what) + ": " + path + ": " + std::strerror(e));
#endif
}

static std::string from_shift_jis(const std::string& s) {
#ifdef _WIN32
    const int n = MultiByteToWideChar(932, MB_ERR_INVALID_CHARS, s.data(), (int)s.size(), nullptr, 0); if (n <= 0) return ""; std::wstring w(n, 0); MultiByteToWideChar(932, MB_ERR_INVALID_CHARS, s.data(), (int)s.size(), w.data(), n);
    std::string r(WideCharToMultiByte(CP_UTF8, 0, w.data(), n, nullptr, 0, nullptr, nullptr), 0); WideCharToMultiByte(CP_UTF8, 0, w.data(), n, r.data(), (int)r.size(), nullptr, nullptr); return r;
#else
    const iconv_t c = iconv_open("UTF-8", "CP932"); if (c == (iconv_t)-1) return ""; std::string r(s.size() * 3, 0); char* from = const_cast<char*>(s.data()), * to = r.data(); size_t in = s.size(), room = r.size();
    const bool good = iconv(c, &from, &in, &to, &room) != (size_t)-1; iconv_close(c); r.resize(good ? r.size() - room : 0); return r;
#endif
}
std::string readable(std::string s) {
    if (valid_utf8(s)) return s;
    // Bytes that break UTF-8 now and then are damage. And what makes sense as Shift-JIS has kana or kanji of two bytes, and none of the signs that everybody makes for himself.
    Utf8Stream u; const std::string mended = u.push(s) + u.flush(); size_t broken = 0, signs = 0; for (size_t i = 0; i < mended.size(); i += utf8_length(mended[i])) if (utf8_length(mended[i]) > 1) (mended.compare(i, 3, "\xEF\xBF\xBD") ? signs : broken)++;
    if (broken * 4 < signs) return s;
    std::string r = from_shift_jis(s); bool japanese = false; for (size_t i = 0; i < r.size(); i += utf8_length(r[i])) { const char32_t c = utf8_char(&r[i]); if (c >= 0xE000 && c <= 0xF8FF) return s; japanese = japanese || (c >= 0x3041 && c <= 0x9FFF); }
    return japanese ? r : s;
}

#ifdef _WIN32
static std::wstring widen(const std::string& s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
    return w;
}
static std::string narrow(const std::wstring& w) {
    std::string s(WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr), 0);
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), (int)s.size(), nullptr, nullptr);
    return s;
}
// Always overlapped: on any other handle, reads and writes wait for each other, whichever threads they come from.
static void* open_win(const std::string& p, DWORD access, DWORD disp, bool direct) {
    // Another thread may remove a file while this one reads it, as elsewhere: what somebody has taken back must not stay for that.
    HANDLE h = CreateFileW(widen(p).c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, disp, FILE_FLAG_OVERLAPPED | (direct ? FILE_FLAG_NO_BUFFERING : 0), nullptr);
    return h == INVALID_HANDLE_VALUE ? nullptr : h;
}
void File::open(const std::string& path, bool direct) {
    close(); path_ = path; direct_ = direct;
    if (direct) h_ = open_win(path, GENERIC_READ, OPEN_EXISTING, true);
    if (!h_) { direct_ = false; h_ = open_win(path, GENERIC_READ, OPEN_EXISTING, false); }
    if (!h_) fail("cannot open", path);
}
void File::create(const std::string& path) {
    close(); path_ = path; direct_ = false;
    h_ = open_win(path, GENERIC_READ | GENERIC_WRITE, CREATE_ALWAYS, false);
    if (!h_) fail("cannot create", path);
}
void File::open_rw(const std::string& path, bool direct) {
    close(); path_ = path; direct_ = direct;
    if (direct) h_ = open_win(path, GENERIC_READ | GENERIC_WRITE, OPEN_ALWAYS, true);
    if (!h_) { direct_ = false; h_ = open_win(path, GENERIC_READ | GENERIC_WRITE, OPEN_ALWAYS, false); }
    if (!h_) fail("cannot open", path);
}
void File::create_temporary(const std::string& folder) {
    close(); path_ = "temporary file"; const std::wstring name = widen(utf8(fs_path(folder) / fs_path("modelkaizo-" + std::to_string(GetCurrentProcessId()) + ".tmp")));
    for (bool direct : {true, false}) {  // the system removes it together with the last handle
        const HANDLE h = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_FLAG_OVERLAPPED | FILE_FLAG_DELETE_ON_CLOSE | (direct ? FILE_FLAG_NO_BUFFERING : 0), nullptr);
        if (h != INVALID_HANDLE_VALUE) { h_ = h; direct_ = direct; return; }
    }
    fail("cannot create", path_);
}
void File::close() { if (h_) CloseHandle(h_); h_ = nullptr; port_ = nullptr; }
static LONG CALLBACK on_page_error(EXCEPTION_POINTERS* e) {
    const auto& r = *e->ExceptionRecord; if ((r.ExceptionCode != EXCEPTION_IN_PAGE_ERROR && r.ExceptionCode != EXCEPTION_ACCESS_VIOLATION) || r.NumberParameters < 2) return EXCEPTION_CONTINUE_SEARCH;
    return MappedFile::mend(uintptr_t(r.ExceptionInformation[1]), r.ExceptionCode == EXCEPTION_IN_PAGE_ERROR) ? EXCEPTION_CONTINUE_EXECUTION : EXCEPTION_CONTINUE_SEARCH;
}
// No single page of a view can be replaced: all of it becomes empty memory, whose pages come one by one as they are asked for.
bool MappedFile::mend(uintptr_t at, bool unread) {
    const size_t i = map_at(at); if (i == kMaps) return false;
    MappedFile& m = *all_maps[i]; while (m.busy_.test_and_set(std::memory_order_acquire)) Sleep(0);
    bool good = unread || m.failed(); if (good && !m.failed()) { UnmapViewOfFile(m.p_); good = VirtualAlloc(m.p_, align_up(m.n_, kPage), MEM_RESERVE, PAGE_READWRITE) == m.p_; m.failed_.store(good, std::memory_order_release); }
    good = good && VirtualAlloc(reinterpret_cast<void*>(at / kPage * kPage), kPage, MEM_COMMIT, PAGE_READWRITE); m.busy_.clear(std::memory_order_release); return good;
}
std::unique_ptr<MappedFile> MappedFile::of(const File& f) {
    static void* const handler = AddVectoredExceptionHandler(1, on_page_error); if (!handler) return nullptr;
    const HANDLE h = CreateFileMappingW(f.h_, nullptr, PAGE_READONLY, 0, 0, nullptr); if (!h) return nullptr;
    std::unique_ptr<MappedFile> m(new MappedFile); m->p_ = static_cast<uint8_t*>(MapViewOfFile(h, FILE_MAP_READ, 0, 0, 0)); CloseHandle(h); if (!m->p_) return nullptr;
    m->n_ = f.size(); if (!enter(m.get(), m->p_, m->n_)) { UnmapViewOfFile(m->p_); m->p_ = nullptr; return nullptr; }
    return m;
}
MappedFile::~MappedFile() { if (!p_) return; leave(this); if (failed()) VirtualFree(p_, 0, MEM_RELEASE); else UnmapViewOfFile(p_); }
bool MappedFile::there(uint64_t off, uint64_t bytes) const {
    PSAPI_WORKING_SET_EX_INFORMATION x[kLooks]{}; for (int i = 0; i < kLooks; i++) x[i].VirtualAddress = p_ + off + bytes / kLooks * i;
    if (!QueryWorkingSetEx(GetCurrentProcess(), x, sizeof x)) return true;
    for (auto& i : x) if (!i.VirtualAttributes.Valid) return false;
    return true;
}
bool File::is_open() const { return h_ != nullptr; }
uint64_t File::size() const { LARGE_INTEGER s; if (!GetFileSizeEx(h_, &s)) fail("size", path_); return s.QuadPart; }
static void place(OVERLAPPED& o, uint64_t off) { o = {}; o.Offset = (DWORD)off; o.OffsetHigh = (DWORD)(off >> 32); }
// Reads or writes and waits for the end.
static bool transfer(HANDLE f, bool write, void* p, size_t n, uint64_t off, DWORD& got) {
    struct Event { HANDLE h = CreateEventW(nullptr, TRUE, FALSE, nullptr); ~Event() { CloseHandle(h); } }; static thread_local Event e;
    OVERLAPPED o; place(o, off); o.hEvent = reinterpret_cast<HANDLE>(reinterpret_cast<uintptr_t>(e.h) | 1);  // the lowest bit: a completion port is not told
    const DWORD want = (DWORD)std::min<size_t>(n, 1u << 30); got = 0;
    if (!(write ? WriteFile(f, p, want, nullptr, &o) : ReadFile(f, p, want, nullptr, &o)) && GetLastError() != ERROR_IO_PENDING) return false;
    return GetOverlappedResult(f, &o, &got, TRUE);
}
size_t File::load(void* dst, size_t n, uint64_t off) const {
    for (size_t done = 0;;) {
        DWORD got; if (!transfer(h_, false, static_cast<char*>(dst) + done, n - done, off + done, got)) { if (GetLastError() == ERROR_HANDLE_EOF) return done; fail("read", path_); }
        done += got; if (done == n || !got || (direct_ && got % kPage)) return done;
    }
}
void File::read_at(void* dst, size_t n, uint64_t off) const {
    const auto end = [&] { throw FileError("unexpected end of file: " + path_); };
    if (direct_ && (off | n | reinterpret_cast<uintptr_t>(dst)) % kPage) {  // by way of whole pages
        const uint64_t a = off / kPage * kPage; const size_t want = size_t(off - a) + n; Buffer b(align_up(want, kPage));
        if (load(b.p, b.n, a) < want) end();
        std::memcpy(dst, b.p + (off - a), n);
    } else if (load(dst, n, off) < n && !direct_) end();  // an aligned direct read may legitimately run past the last byte of the file
}
bool File::begin_read(void* dst, size_t n, uint64_t off, void* port, void* overlapped) const {
    if (port_ != port) { if (!CreateIoCompletionPort(h_, port, 0, 0)) return false; port_ = port; }
    auto* o = new (overlapped) OVERLAPPED; place(*o, off); return ReadFile(h_, dst, (DWORD)n, nullptr, o) || GetLastError() == ERROR_IO_PENDING;
}
void File::write_at(const void* src, size_t n, uint64_t off) {
    if (direct_ && reinterpret_cast<uintptr_t>(src) % kPage) { Buffer b(n); std::memcpy(b.p, src, n); return write_at(b.p, n, off); }
    for (size_t done = 0; done < n;) { DWORD got; if (!transfer(h_, true, static_cast<char*>(const_cast<void*>(src)) + done, n - done, off + done, got)) fail("write", path_); done += got; }
}
void File::resize(uint64_t n) { FILE_END_OF_FILE_INFO i; i.EndOfFile.QuadPart = (LONGLONG)n; if (!SetFileInformationByHandle(h_, FileEndOfFileInfo, &i, sizeof i)) fail("write", path_); }
void File::sync() { if (!FlushFileBuffers(h_)) fail("write", path_); }
void* big_alloc(size_t n) {
    void* p = VirtualAlloc(nullptr, n, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!p) throw std::bad_alloc();
    return p;
}
void big_free(void* p, size_t) { VirtualFree(p, 0, MEM_RELEASE); }
void big_forget(void* p, size_t n) {  // of memory that is not locked VirtualUnlock() takes the pages out of the working set; reset, they need not be written to the page file
    const uintptr_t a = align_up((uintptr_t)p, kPage), e = ((uintptr_t)p + n) / kPage * kPage; if (e > a && VirtualAlloc((void*)a, e - a, MEM_RESET, PAGE_READWRITE)) VirtualUnlock((void*)a, e - a);
}
void replace_file(const std::string& from, const std::string& to, int patience) {
    // Anyone who has one of them open holds this up for a moment: a virus scanner, or another thread that reads the old one.
    for (int i = 0; !MoveFileExW(widen(from).c_str(), widen(to).c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH); i++) {
        if (const DWORD e = GetLastError(); i >= patience || (e != ERROR_ACCESS_DENIED && e != ERROR_SHARING_VIOLATION)) fail("cannot replace", to);
        Sleep(20);
    }
}
static UINT old_page = 0;
static void restore_page() { if (old_page) SetConsoleOutputCP(old_page); }  // the console outlives the program
void start_program() {
    old_page = GetConsoleOutputCP(); SetConsoleOutputCP(CP_UTF8); std::atexit(restore_page); SetConsoleCtrlHandler([](DWORD) -> BOOL { restore_page(); return FALSE; }, TRUE);
    // Without this, a program behind other windows counts as unimportant: low clock rate and, where there are any, efficiency cores.
    PROCESS_POWER_THROTTLING_STATE p{}; p.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION; p.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED;
    SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &p, sizeof p);
}
Working::Working() : before_(SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED)) {}
Working::~Working() { SetThreadExecutionState(before_ | ES_CONTINUOUS); }
void return_free_memory() { _heapmin(); }
uint64_t rss_bytes() { PROCESS_MEMORY_COUNTERS_EX c{}; GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&c), sizeof c); return maps ? c.PrivateUsage : c.WorkingSetSize; }
double cpu_seconds() { FILETIME a, b, k, u; auto s = [](const FILETIME& f) { return double(uint64_t(f.dwHighDateTime) << 32 | f.dwLowDateTime) / 1e7; }; return GetProcessTimes(GetCurrentProcess(), &a, &b, &k, &u) ? s(k) + s(u) : 0; }
uint64_t held_bytes() { return rss_bytes(); }
uint64_t peak_rss_bytes() { PROCESS_MEMORY_COUNTERS c{}; GetProcessMemoryInfo(GetCurrentProcess(), &c, sizeof c); return maps_made ? c.PeakPagefileUsage : c.PeakWorkingSetSize; }
uint64_t total_ram_bytes() { MEMORYSTATUSEX m{}; m.dwLength = sizeof m; GlobalMemoryStatusEx(&m); return m.ullTotalPhys; }
uint64_t available_ram_bytes() { MEMORYSTATUSEX m{}; m.dwLength = sizeof m; GlobalMemoryStatusEx(&m); return m.ullAvailPhys; }
int usable_processors() { return std::max(1, (int)std::thread::hardware_concurrency()); }
std::string system_name() {
    using Version = LONG(WINAPI*)(OSVERSIONINFOW*); OSVERSIONINFOW v{}; v.dwOSVersionInfoSize = sizeof v; const HMODULE h = GetModuleHandleW(L"ntdll.dll");
    const auto get = h ? reinterpret_cast<Version>(reinterpret_cast<void*>(GetProcAddress(h, "RtlGetVersion"))) : nullptr; if (!get || get(&v)) return "Windows";
    return "Windows " + std::to_string(v.dwMajorVersion) + "." + std::to_string(v.dwMinorVersion) + "." + std::to_string(v.dwBuildNumber);
}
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
}
void File::create(const std::string& path) {
    close(); path_ = path; direct_ = false;
    fd_ = ::open(path.c_str(), O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd_ < 0) fail("cannot create", path);
}
void File::open_rw(const std::string& path, bool) {
    close(); path_ = path; direct_ = false;
    fd_ = ::open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (fd_ < 0) fail("cannot open", path);
}
void File::create_temporary(const std::string& folder) {
    close(); path_ = "temporary file"; direct_ = false;
#ifdef O_TMPFILE  // without a name nothing can stay behind, not even if the power fails. Some file systems do not have it
    if (fd_ = ::open(folder.c_str(), O_RDWR | O_TMPFILE | O_CLOEXEC, 0600); fd_ >= 0) {
        if (const int d = ::open(("/proc/self/fd/" + std::to_string(fd_)).c_str(), O_RDWR | O_DIRECT | O_CLOEXEC); d >= 0) { ::close(fd_); fd_ = d; direct_ = true; }
        return;
    }
#endif
    const std::string name = utf8(fs_path(folder) / fs_path("modelkaizo-" + std::to_string(getpid()) + ".tmp"));
    fd_ = ::open(name.c_str(), O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC, 0600); if (fd_ < 0) fail("cannot create", path_);
#ifdef O_DIRECT
    if (const int d = ::open(name.c_str(), O_RDWR | O_DIRECT | O_CLOEXEC); d >= 0) { ::close(fd_); fd_ = d; direct_ = true; }
#endif
    ::unlink(name.c_str());  // the system keeps it as long as it is open
}
void File::close() { if (fd_ >= 0) ::close(fd_); fd_ = -1; }
static struct sigaction before_us; static std::atomic<uint64_t> own_peak{0};  // without the pages of such files
static void on_page_error(int, siginfo_t* i, void*) { const int e = errno; if (!MappedFile::mend(reinterpret_cast<uintptr_t>(i->si_addr))) sigaction(SIGBUS, &before_us, nullptr); errno = e; }  // it comes again, for who was there before
bool MappedFile::mend(uintptr_t at, bool) {
    const size_t i = map_at(at); if (i == kMaps) return false;
    all_maps[i].load()->failed_.store(true, std::memory_order_release); const uintptr_t page = at / kPage * kPage;
    // Two threads may do this for the same page, and one of them may read it already: the system puts the empty page there in one piece, so whoever reads finds
    // zeros. The checker for races takes a call of mmap() for a write of all its bytes, so the system is asked directly.
    return uintptr_t(syscall(SYS_mmap, page, size_t(kPage), PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, off_t(0))) == page;
}
std::unique_ptr<MappedFile> MappedFile::of(const File& f) {
    static const bool ready = [] { struct sigaction a{}; a.sa_sigaction = on_page_error; a.sa_flags = SA_SIGINFO; return !sigaction(SIGBUS, &a, &before_us); }(); if (!ready || !f.size()) return nullptr;
    void* const p = mmap(nullptr, f.size(), PROT_READ, MAP_SHARED, f.fd(), 0); if (p == MAP_FAILED) return nullptr;
    if (!maps_made) own_peak = peak_rss_bytes();
    std::unique_ptr<MappedFile> m(new MappedFile); m->p_ = static_cast<uint8_t*>(p); m->n_ = f.size(); if (!enter(m.get(), m->p_, m->n_)) { munmap(p, m->n_); m->p_ = nullptr; return nullptr; }
    return m;
}
MappedFile::~MappedFile() { if (!p_) return; leave(this); munmap(p_, n_); }
bool MappedFile::there(uint64_t off, uint64_t bytes) const {
    for (int i = 0; i < kLooks; i++) { unsigned char in = 1; if (!mincore(p_ + (off + bytes / kLooks * i) / kPage * kPage, kPage, &in) && !(in & 1)) return false; }
    return true;
}
bool File::is_open() const { return fd_ >= 0; }
uint64_t File::size() const { struct stat s; if (fstat(fd_, &s)) fail("size", path_); return s.st_size; }
void File::read_at(void* dst, size_t n, uint64_t off) const {
    auto* d = static_cast<char*>(dst);
    while (n) {
        ssize_t got = ::pread(fd_, d, n, (off_t)off);
        if (got < 0 && errno == EINTR) continue;
        if (got < 0) fail("read", path_);
        if (got == 0) { if (direct_) return; throw FileError("unexpected end of file: " + path_); }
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
void File::resize(uint64_t n) { if (ftruncate(fd_, (off_t)n)) fail("write", path_); }
void File::sync() { if (fsync(fd_)) fail("write", path_); }
void replace_file(const std::string& from, const std::string& to, int) {
    if (std::rename(from.c_str(), to.c_str())) fail("cannot replace", to);
    const std::string dir = fs_path(to).parent_path().string();
    if (const int fd = ::open(dir.empty() ? "." : dir.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC); fd >= 0) { fsync(fd); ::close(fd); }  // the names are kept in the directory
}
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
void big_forget(void* p, size_t n) { const uintptr_t a = align_up((uintptr_t)p, kPage), e = ((uintptr_t)p + n) / kPage * kPage; if (e > a) madvise((void*)a, e - a, MADV_DONTNEED); }
double cpu_seconds() { struct rusage u; getrusage(RUSAGE_SELF, &u); return double(u.ru_utime.tv_sec + u.ru_stime.tv_sec) + double(u.ru_utime.tv_usec + u.ru_stime.tv_usec) * 1e-6; }
// Left alone, the C library soon keeps blocks of up to 32 MB in its heap, which grows with every conversation as others lie between the free ones.
void start_program() {
#ifdef __GLIBC__
    mallopt(M_MMAP_THRESHOLD, 512 << 10);
#endif
}
void return_free_memory() {
#ifdef __GLIBC__
    malloc_trim(0);
#endif
}
uint64_t peak_rss_bytes() {
    if (maps_made) { rss_bytes(); return own_peak; }  // as far as anybody looked: the system only knows the peak of all pages
    struct rusage u; getrusage(RUSAGE_SELF, &u);
    return uint64_t(u.ru_maxrss) * 1024;
}
static uint64_t of_status(std::initializer_list<const char*> what) {
    std::ifstream f("/proc/self/status"); uint64_t n = 0, v; for (std::string l; std::getline(f, l);) for (const char* x : what) if (l.rfind(x, 0) == 0) { std::istringstream(l.substr(l.find(':') + 1)) >> v; n += v * 1024; }
    return n;
}
uint64_t rss_bytes() {
    if (!maps) { std::ifstream f("/proc/self/statm"); uint64_t a = 0, b = 0; f >> a >> b; return b * sysconf(_SC_PAGESIZE); }
    const uint64_t n = of_status({"RssAnon:"}); uint64_t most = own_peak; while (n > most && !own_peak.compare_exchange_weak(most, n)) {} return n;
}
uint64_t held_bytes() { const uint64_t n = of_status({"RssAnon:", "RssShmem:"}); return n ? n : rss_bytes(); }
int physical_cores() {
    std::ifstream f("/proc/cpuinfo"); std::string l; std::set<std::pair<int, int>> s; int phys = 0;
    while (std::getline(f, l)) {
        auto c = l.find(':'); if (c == std::string::npos) continue;
        if (l.rfind("physical id", 0) == 0) phys = atoi(l.c_str() + c + 1);
        if (l.rfind("core id", 0) == 0) s.insert({phys, atoi(l.c_str() + c + 1)});
    }
    return s.empty() ? usable_processors() : std::min((int)s.size(), usable_processors());
}
int usable_processors() { cpu_set_t c; const int n = sched_getaffinity(0, sizeof c, &c) ? 0 : CPU_COUNT(&c); return n ? n : std::max(1, (int)std::thread::hardware_concurrency()); }
std::string system_name() {
    struct utsname u; if (uname(&u)) return "Linux"; const std::string r = u.release;  // only its number: who builds a kernel can call it what he likes
    return std::string(u.sysname) + " " + r.substr(0, r.find_first_not_of("0123456789.")) + (r.find("icrosoft") != std::string::npos ? " (WSL)" : "");
}
uint64_t total_ram_bytes() { return uint64_t(sysconf(_SC_PHYS_PAGES)) * sysconf(_SC_PAGESIZE); }
uint64_t available_ram_bytes() {
    std::ifstream f("/proc/meminfo"); std::string k; uint64_t v = 0;
    while (f >> k) if (k == "MemAvailable:") { f >> v; break; }
    return v * 1024;
}
#endif

static bool next_line(std::string& line) { if (!std::getline(std::cin, line)) return false; if (!line.empty() && line.back() == '\r') line.pop_back(); return true; }
#ifdef _WIN32
std::vector<std::string> utf8_args(int, char**) {
    int n = 0; wchar_t** w = CommandLineToArgvW(GetCommandLineW(), &n);
    std::vector<std::string> r; for (int i = 0; i < n; i++) r.push_back(narrow(w[i]));
    LocalFree(w); return r;
}
bool read_line(std::string& line) {
    const HANDLE h = GetStdHandle(STD_INPUT_HANDLE); DWORD mode, n; if (!GetConsoleMode(h, &mode)) return next_line(line);
    std::wstring w; wchar_t b[512]; do { if (!ReadConsoleW(h, b, 512, &n, nullptr) || !n) return false; w.append(b, n); } while (w.back() != L'\n');
    while (!w.empty() && (w.back() == L'\n' || w.back() == L'\r')) w.pop_back();
    line = narrow(w); return true;
}
void before_closing() { DWORD id; std::string line; if (GetConsoleProcessList(&id, 1) == 1) { std::printf("Enterを押すと閉じます。"); std::fflush(stdout); read_line(line); } }
void open_browser(const std::string& url) { ShellExecuteW(nullptr, L"open", widen(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL); }
std::filesystem::path long_path(const std::string& path) {
    std::error_code ec; auto p = std::filesystem::absolute(fs_path(path), ec).lexically_normal(); if (ec) p = fs_path(path); const std::wstring w = p.make_preferred().wstring();
    return w.starts_with(LR"(\\?\)") || w.starts_with(LR"(\\.\)") ? p : std::filesystem::path(w.starts_with(LR"(\\)") ? LR"(\\?\UNC)" + w.substr(1) : LR"(\\?\)" + w);
}
bool in_cloud(const std::filesystem::path& p) { const DWORD a = GetFileAttributesW(p.c_str()); return a != INVALID_FILE_ATTRIBUTES && (a & (FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS | FILE_ATTRIBUTE_RECALL_ON_OPEN | FILE_ATTRIBUTE_OFFLINE)); }
bool file_times(const std::filesystem::path& p, int64_t& made, int64_t& changed) {
    WIN32_FILE_ATTRIBUTE_DATA d; if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &d)) return false;
    const auto s = [](const FILETIME& t) { return int64_t((uint64_t(t.dwHighDateTime) << 32 | t.dwLowDateTime) / 10000000) - 11644473600; }; made = s(d.ftCreationTime); changed = s(d.ftLastWriteTime); return true;
}
uint64_t disk_bytes(const std::string& file) { DWORD high = 0; const DWORD low = GetCompressedFileSizeW(widen(file).c_str(), &high); return low == INVALID_FILE_SIZE && GetLastError() != NO_ERROR ? 0 : uint64_t(high) << 32 | low; }
std::vector<std::string> drives() { std::vector<std::string> r; const DWORD all = GetLogicalDrives(); for (int i = 0; i < 26; i++) if (const std::string d{char('A' + i), ':', '\\'}; all >> i & 1 && GetDriveTypeA(d.c_str()) == DRIVE_FIXED) r.push_back(d); return r; }
Claim::Claim(const std::string& folder) {  // a name that the system keeps, and no file
    std::error_code ec; auto p = std::filesystem::canonical(fs_path(folder), ec); if (ec) p = std::filesystem::absolute(fs_path(folder), ec);
    const std::wstring name = L"Global\\modelkaizo " + std::to_wstring(std::hash<std::wstring>()(p.wstring())); handle_ = CreateMutexW(nullptr, FALSE, name.c_str()); const DWORD e = GetLastError();
    mine_ = handle_ ? e != ERROR_ALREADY_EXISTS : e != ERROR_ACCESS_DENIED; if (handle_ && !mine_) { CloseHandle(handle_); handle_ = nullptr; }  // denied: somebody else's
    if (mine_) if (const HANDLE h = CreateFileW((p / L"running").c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr); h != INVALID_HANDLE_VALUE) CloseHandle(h); else mine_ = GetLastError() != ERROR_SHARING_VIOLATION;  // versions before 1.1 held such a file open instead
}
Claim::~Claim() { if (handle_) CloseHandle(handle_); }
#else
std::vector<std::string> utf8_args(int argc, char** argv) { return {argv, argv + argc}; }
bool read_line(std::string& line) { return next_line(line); }
std::filesystem::path long_path(const std::string& path) { return fs_path(path); }
bool in_cloud(const std::filesystem::path&) { return false; }
bool file_times(const std::filesystem::path& p, int64_t& made, int64_t& changed) {
#ifdef STATX_BTIME
    if (struct statx x; !::statx(AT_FDCWD, p.c_str(), AT_SYMLINK_NOFOLLOW, STATX_BASIC_STATS | STATX_BTIME, &x)) { changed = x.stx_mtime.tv_sec; made = x.stx_mask & STATX_BTIME ? x.stx_btime.tv_sec : std::min<int64_t>(x.stx_ctime.tv_sec, changed); return true; }
#endif
    struct stat s; if (::lstat(p.c_str(), &s)) return false; changed = s.st_mtime; made = std::min<int64_t>(s.st_ctime, changed); return true;
}
uint64_t disk_bytes(const std::string& file) { struct stat s; return ::stat(file.c_str(), &s) ? 0 : uint64_t(s.st_blocks) * 512; }
void before_closing() {}
void open_browser(const std::string& url) {
    std::string none; if (std::getenv("DISPLAY") || std::getenv("WAYLAND_DISPLAY")) run_program({"sh", "-c", "setsid -f xdg-open \"$0\" > /dev/null", url}, "", none);  // in a session of its own: Ctrl+C is not meant for it
}
std::vector<std::string> drives() { return {}; }
Claim::Claim(const std::string& folder) { const int f = ::open(folder.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC); mine_ = f < 0 || !::flock(f, LOCK_EX | LOCK_NB) || errno != EWOULDBLOCK; handle_ = reinterpret_cast<void*>(intptr_t(f)); }
Claim::~Claim() { if (const int f = int(reinterpret_cast<intptr_t>(handle_)); f >= 0) ::close(f); }
#endif

#ifdef _WIN32
// What is put in there does not outlive this program.
static HANDLE until_the_end(DWORD more = 0) {
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION l{}; l.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | more;
    const HANDLE j = CreateJobObjectW(nullptr, nullptr); SetInformationJobObject(j, JobObjectExtendedLimitInformation, &l, sizeof l); return j;
}
int run_program(const std::vector<std::string>& args, const std::string& input, std::string& output, const std::function<bool()>& cancel) {
    wchar_t dir[MAX_PATH]; const UINT n = GetSystemDirectoryW(dir, MAX_PATH); if (!n || n >= MAX_PATH) return -1;
    const std::wstring file = args.at(0).find_first_of("/\\") != std::string::npos ? std::wstring(widen(args[0]).c_str()) : std::wstring(dir, n) + L"\\" + widen(args[0]).c_str() + L".exe"; std::wstring line = L"\"" + file + L"\"";
    for (size_t i = 1; i < args.size(); i++) line += L" \"" + std::wstring(widen(args[i]).c_str()) + L"\"";  // only plain words are passed this way
    HANDLE in[2] = {}, out[2] = {}; PROCESS_INFORMATION p{}; SECURITY_ATTRIBUTES a{sizeof a, nullptr, TRUE};
    if (!CreatePipe(&in[0], &in[1], &a, 0)) return -1;
    if (!CreatePipe(&out[0], &out[1], &a, 1 << 20)) { CloseHandle(in[0]); CloseHandle(in[1]); return -1; }
    // The program gets its two ends and nothing else: sockets are inherited unless told otherwise, and would stay open as long as it runs.
    HANDLE ends[2] = {in[0], out[1]}; SIZE_T size = 0; InitializeProcThreadAttributeList(nullptr, 1, 0, &size); std::vector<char> room(size); const auto list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(room.data());
    STARTUPINFOEXW s{}; s.StartupInfo.cb = sizeof s; s.StartupInfo.dwFlags = STARTF_USESTDHANDLES; s.StartupInfo.hStdInput = in[0]; s.StartupInfo.hStdOutput = out[1]; s.lpAttributeList = list;
    BOOL ok = InitializeProcThreadAttributeList(list, 1, 0, &size);
    if (ok) { ok = UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, ends, sizeof ends, nullptr, nullptr) && CreateProcessW(file.c_str(), line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT, nullptr, nullptr, &s.StartupInfo, &p); DeleteProcThreadAttributeList(list); }
    CloseHandle(in[0]); CloseHandle(out[1]); if (!ok) { CloseHandle(in[1]); CloseHandle(out[0]); return -1; }
    // The program must not outlive this one, whichever way that ends.
    static const HANDLE job = until_the_end();
    AssignProcessToJobObject(job, p.hProcess);
    // Both directions at once: the program may write before it has read everything.
    std::thread sender([&] { for (size_t i = 0; i < input.size();) { DWORD w = 0; if (!WriteFile(in[1], input.data() + i, (DWORD)(input.size() - i), &w, nullptr) || !w) break; i += w; } CloseHandle(in[1]); }); char b[16384];
    for (;;) {
        DWORD ready = 0, r = 0; if (!PeekNamedPipe(out[0], nullptr, 0, nullptr, &ready, nullptr)) break;  // the other end is closed
        if (ready) { if (!ReadFile(out[0], b, sizeof b, &r, nullptr) || !r) break; output.append(b, r); continue; }
        if (cancel && cancel()) { TerminateProcess(p.hProcess, 1); break; }
        Sleep(10);
    }
    WaitForSingleObject(p.hProcess, INFINITE); sender.join(); DWORD code = 1; GetExitCodeProcess(p.hProcess, &code); CloseHandle(out[0]); CloseHandle(p.hThread); CloseHandle(p.hProcess); return (int)code;
}
#else
int run_program(const std::vector<std::string>& args, const std::string& input, std::string& output, const std::function<bool()>& cancel) {
    int in[2], out[2]; if (::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, in)) return -1;  // a socket: writing to it never raises a signal
    if (::pipe2(out, O_CLOEXEC)) { ::close(in[0]); ::close(in[1]); return -1; }
    std::vector<char*> v; for (auto& a : args) v.push_back(const_cast<char*>(a.c_str())); v.push_back(nullptr);
    const pid_t me = ::getpid(), pid = ::vfork();  // which copies nothing of this program, however much memory it has
    if (!pid) {  // It does not outlive this program: a download would go on, and the next start would write into the same file.
        ::prctl(PR_SET_PDEATHSIG, SIGKILL); if (::getppid() != me) ::_exit(127);
        ::dup2(in[0], 0); ::dup2(out[1], 1); ::dup2(::open("/dev/null", O_WRONLY | O_CLOEXEC), 2); ::execvp(v[0], v.data()); ::_exit(127);
    }
    ::close(in[0]); ::close(out[1]);
    if (pid < 0) { ::close(in[1]); ::close(out[0]); return -1; }
    // Both directions at once: the program may write before it has read everything.
    size_t sent = 0; bool sending = true; auto end_input = [&] { ::close(in[1]); sending = false; }; if (input.empty()) end_input(); char b[16384];
    for (;;) {
        pollfd p[2] = {{out[0], POLLIN, 0}, {sending ? in[1] : -1, POLLOUT, 0}}; const int r = ::poll(p, 2, 50);
        if (r > 0 && p[1].revents) { const ssize_t n = ::send(in[1], input.data() + sent, input.size() - sent, MSG_NOSIGNAL | MSG_DONTWAIT); if (n > 0) sent += size_t(n); if ((n <= 0 && errno != EINTR && errno != EAGAIN) || sent == input.size()) end_input(); }
        if (r > 0 && p[0].revents) { const ssize_t n = ::read(out[0], b, sizeof b); if (n < 0 && errno == EINTR) continue; if (n <= 0) break; output.append(b, size_t(n)); }
        else if (cancel && cancel()) { ::kill(pid, SIGKILL); break; }
    }
    if (sending) end_input();
    ::close(out[0]); int st = 0; while (::waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
    return WIFEXITED(st) ? (WEXITSTATUS(st) == 127 ? -1 : WEXITSTATUS(st)) : 1;
}
#endif

#ifdef _WIN32
static std::wstring quoted(const std::string& s) {  // so that the program finds the same argument again
    std::wstring r = L"\""; size_t back = 0;
    for (const wchar_t c : std::wstring(widen(s).c_str())) { if (c == L'\\') { back++; continue; } r.append(c == L'"' ? 2 * back + 1 : back, L'\\'); r += c; back = 0; }
    return r.append(2 * back, L'\\') + L"\"";
}
Child::Child(const std::string& file, const std::vector<std::string>& args) {
    std::wstring line = quoted(file); for (auto& a : args) line += L" " + quoted(a);
    STARTUPINFOW s{}; s.cb = sizeof s; PROCESS_INFORMATION p{};
    if (!CreateProcessW(widen(file).c_str(), line.data(), nullptr, nullptr, TRUE, CREATE_SUSPENDED, nullptr, nullptr, &s, &p)) fail("cannot start", file);
    static const HANDLE job = until_the_end(JOB_OBJECT_LIMIT_SILENT_BREAKAWAY_OK);  // but not the browser, which it may start
    AssignProcessToJobObject(job, p.hProcess); ResumeThread(p.hThread); CloseHandle(p.hThread); h_ = p.hProcess;
}
bool Child::ended(int& code, double seconds) {
    if (WaitForSingleObject(h_, seconds > 1e6 ? INFINITE : (DWORD)(seconds * 1000)) != WAIT_OBJECT_0) return false;
    DWORD c = 1; GetExitCodeProcess(h_, &c); code = (int)c; return true;
}
void Child::stop() { if (!h_) return; TerminateProcess(h_, 1); WaitForSingleObject(h_, INFINITE); CloseHandle(h_); h_ = nullptr; }
Piped::Piped(const std::string& file, const std::vector<std::string>& args, uint64_t most) {
    std::wstring line = quoted(file); for (auto& a : args) line += L" " + quoted(a);
    HANDLE in[2] = {}, out[2] = {}; SECURITY_ATTRIBUTES a{sizeof a, nullptr, TRUE}; if (!CreatePipe(&in[0], &in[1], &a, 1 << 18)) fail("cannot start", file);
    if (!CreatePipe(&out[0], &out[1], &a, 1 << 18)) { CloseHandle(in[0]); CloseHandle(in[1]); fail("cannot start", file); }
    for (HANDLE h : {in[1], out[0]}) SetHandleInformation(h, HANDLE_FLAG_INHERIT, 0);  // our ends: in another program they would keep the pipe open
    HANDLE ends[2] = {in[0], out[1]}; SIZE_T size = 0; InitializeProcThreadAttributeList(nullptr, 1, 0, &size); std::vector<char> room(size); const auto list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(room.data());
    STARTUPINFOEXW s{}; s.StartupInfo.cb = sizeof s; s.StartupInfo.dwFlags = STARTF_USESTDHANDLES; s.StartupInfo.hStdInput = in[0]; s.StartupInfo.hStdOutput = out[1]; s.lpAttributeList = list; PROCESS_INFORMATION p{};
    BOOL ok = InitializeProcThreadAttributeList(list, 1, 0, &size);  // detached: even a console without a window is a process more, and it may have only one
    if (ok) { ok = UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, ends, sizeof ends, nullptr, nullptr) && CreateProcessW(widen(file).c_str(), line.data(), nullptr, nullptr, TRUE, DETACHED_PROCESS | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT, nullptr, nullptr, &s.StartupInfo, &p); DeleteProcThreadAttributeList(list); }
    CloseHandle(in[0]); CloseHandle(out[1]); if (!ok) { const DWORD why = GetLastError(); CloseHandle(in[1]); CloseHandle(out[0]); SetLastError(why); fail("cannot start", file); }
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION l{}; l.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_ACTIVE_PROCESS | JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION | (most ? JOB_OBJECT_LIMIT_PROCESS_MEMORY : 0); l.BasicLimitInformation.ActiveProcessLimit = 1; l.ProcessMemoryLimit = (SIZE_T)most;
    JOBOBJECT_BASIC_UI_RESTRICTIONS u{JOB_OBJECT_UILIMIT_DESKTOP | JOB_OBJECT_UILIMIT_DISPLAYSETTINGS | JOB_OBJECT_UILIMIT_EXITWINDOWS | JOB_OBJECT_UILIMIT_GLOBALATOMS | JOB_OBJECT_UILIMIT_HANDLES | JOB_OBJECT_UILIMIT_READCLIPBOARD | JOB_OBJECT_UILIMIT_SYSTEMPARAMETERS | JOB_OBJECT_UILIMIT_WRITECLIPBOARD};
    h_ = p.hProcess; in_ = in[1]; out_ = out[0];
    // Where this program is in a job itself (some terminals, services), Windows takes no job with limits for the screen inside that one: then without those. It has no window anyway.
    const auto shut_in = [&](bool screen) { job_ = CreateJobObjectW(nullptr, nullptr); if (SetInformationJobObject(job_, JobObjectExtendedLimitInformation, &l, sizeof l) && (!screen || SetInformationJobObject(job_, JobObjectBasicUIRestrictions, &u, sizeof u)) && AssignProcessToJobObject(job_, h_)) return true; if (screen) CloseHandle(job_); return false; };
    if (!shut_in(true) && !shut_in(false)) {  // without its limits it does not run
        TerminateProcess(h_, 1); CloseHandle(p.hThread); CloseHandle(in_); CloseHandle(out_); CloseHandle(h_); CloseHandle(job_); throw std::runtime_error("cannot limit " + file);
    }
    ResumeThread(p.hThread); CloseHandle(p.hThread);
}
Piped::~Piped() { stop(); code(); end_input(); CloseHandle(out_); CloseHandle(h_); CloseHandle(job_); }
bool Piped::write(const void* data, size_t n) { for (auto* p = static_cast<const char*>(data); n;) { DWORD w = 0; if (!in_ || !WriteFile(in_, p, (DWORD)std::min<size_t>(n, 1 << 20), &w, nullptr) || !w) return false; p += w; n -= w; } return true; }
size_t Piped::read(void* to, size_t n) { DWORD r = 0; return ReadFile(out_, to, (DWORD)std::min<size_t>(n, 1 << 20), &r, nullptr) ? r : 0; }
void Piped::end_input() { if (in_) CloseHandle(in_); in_ = nullptr; }
void Piped::stop() { TerminateJobObject(job_, 1); }
int Piped::code() { DWORD c = 1; WaitForSingleObject(h_, INFINITE); GetExitCodeProcess(h_, &c); return (int)c; }
std::string program_file() {
    static const std::string is = [] { std::wstring w(32768, 0); w.resize(GetModuleFileNameW(nullptr, w.data(), (DWORD)w.size())); return narrow(w); }(); return is;
}
std::string this_process() { return std::to_string(GetCurrentProcessId()); }
void end_with(const std::string&) {}  // the other one has seen to it
#else
Child::Child(const std::string& file, const std::vector<std::string>& args) {
    std::vector<char*> v{const_cast<char*>(file.c_str())}; for (auto& a : args) v.push_back(const_cast<char*>(a.c_str())); v.push_back(nullptr);
    if ((errno = ::posix_spawn(&pid_, file.c_str(), nullptr, nullptr, v.data(), environ))) { pid_ = -1; fail("cannot start", file); }
}
bool Child::ended(int& code, double seconds) {
    for (const double until = now_s() + seconds;;) {
        int st = 0; const pid_t p = ::waitpid(pid_, &st, seconds > 1e6 ? 0 : WNOHANG); if (p < 0 && errno == EINTR) continue;
        if (p) { pid_ = -1; code = p < 0 ? 1 : WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st); return true; }
        if (now_s() >= until) return false;
        ::usleep(20000);
    }
}
void Child::stop() { if (pid_ < 0) return; ::kill(pid_, SIGKILL); int code; ended(code); }
// PR_SET_PDEATHSIG goes by the thread that started the program, not by its process: what a thread starts that answers one question would end with it. So one that
// never ends starts them all.
static void on_lasting_thread(const std::function<void()>& f) {
    struct Lasting { std::mutex m; std::condition_variable news; std::vector<std::packaged_task<void()>> todo; };
    static Lasting& l = *[] {
        auto* n = new Lasting; std::thread([n] { for (;;) { std::vector<std::packaged_task<void()>> now; { std::unique_lock k(n->m); n->news.wait(k, [&] { return !n->todo.empty(); }); now.swap(n->todo); } for (auto& t : now) t(); } }).detach(); return n;
    }();
    std::packaged_task<void()> t(f); auto done = t.get_future(); { std::lock_guard k(l.m); l.todo.push_back(std::move(t)); l.news.notify_one(); } done.get();
}
Piped::Piped(const std::string& file, const std::vector<std::string>& args, uint64_t most) {
    int in[2], out[2]; if (::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, in)) fail("cannot start", file);  // a socket: writing to it never raises a signal
    if (::pipe2(out, O_CLOEXEC)) { ::close(in[0]); ::close(in[1]); fail("cannot start", file); }
    std::vector<char*> v{const_cast<char*>(file.c_str())}; for (auto& a : args) v.push_back(const_cast<char*>(a.c_str())); v.push_back(nullptr);
    const rlimit memory{most, most}, none{0, 0}; const pid_t me = ::getpid(); on_lasting_thread([&] {
        const pid_t p = ::vfork(); if (p) { pid_ = p; return; }
        ::prctl(PR_SET_PDEATHSIG, SIGKILL); if (::getppid() != me) ::_exit(127);
        ::setpgid(0, 0); ::setrlimit(RLIMIT_CORE, &none); if (most) ::setrlimit(RLIMIT_AS, &memory);
        ::dup2(in[0], 0); ::dup2(out[1], 1); ::execv(v[0], v.data()); ::_exit(127);
    });
    ::close(in[0]); ::close(out[1]); in_ = in[1]; out_ = out[0]; if (pid_ < 0) { ::close(in_); ::close(out_); fail("cannot start", file); }
}
Piped::~Piped() { stop(); code(); end_input(); ::close(out_); }
bool Piped::write(const void* data, size_t n) { for (auto* p = static_cast<const char*>(data); n;) { const ssize_t w = ::send(in_, p, n, MSG_NOSIGNAL); if (w < 0 && errno == EINTR) continue; if (w <= 0) return false; p += w; n -= size_t(w); } return true; }
size_t Piped::read(void* to, size_t n) { for (;;) { const ssize_t r = ::read(out_, to, n); if (r < 0 && errno == EINTR) continue; return r > 0 ? size_t(r) : 0; } }
void Piped::end_input() { if (in_ >= 0) ::close(in_); in_ = -1; }
void Piped::stop() { std::lock_guard l(m_); if (pid_ > 0) ::kill(-pid_, SIGKILL), ::kill(pid_, SIGKILL); }
int Piped::code() {
    for (;;) {
        { std::lock_guard l(m_); int s = 0; const pid_t p = pid_ > 0 ? ::waitpid(pid_, &s, WNOHANG) : -1; if (pid_ <= 0) return code_; if (p) { code_ = p < 0 ? 1 : WIFEXITED(s) ? WEXITSTATUS(s) : 128 + WTERMSIG(s); pid_ = -1; return code_; } }
        ::usleep(2000);
    }
}
std::string program_file() { static const std::string is = std::filesystem::read_symlink("/proc/self/exe").string(); return is; }
std::string this_process() { return std::to_string(::getpid()); }
void end_with(const std::string& process) { ::prctl(PR_SET_PDEATHSIG, SIGKILL); if (std::to_string(::getppid()) != process) std::_Exit(1); }  // it has ended before
#endif

double now_s() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

}  // namespace mk
