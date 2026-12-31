// OS layer: positioned file reads (optionally bypassing the page cache), aligned memory, timing, RSS.
#pragma once
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <vector>

namespace mk {

// Paths are UTF-8 everywhere in the engine.
inline std::filesystem::path fs_path(const std::string& s) { return std::filesystem::path(std::u8string(s.begin(), s.end())); }
// A text as UTF-8. One in Shift-JIS, as older programs on Japanese PCs write it, is converted if the system knows how; any other stays as it is.
std::string readable(std::string s);
inline std::string utf8(const std::filesystem::path& p) { const auto s = p.u8string(); return std::string(s.begin(), s.end()); }

// Windows makes an uncached read wait for the ones before it if the file is open through the cache as well. There such a file is opened
// uncached only: open(path, kOneWay).
#ifdef _WIN32
constexpr bool kOneWay = true;
#else
constexpr bool kOneWay = false;
#endif

// What people get to read when there is no room left to write.
constexpr const char* kDiskFull = "ディスクの空きがなくなりました。いらないファイルを消してから、もう一度お試しください。";
// Of a file. what() names it, which is only for whoever runs the program; `told` is for the others.
struct FileError : std::runtime_error { const char* told; explicit FileError(const std::string& what, const char* t = "ファイルを読み書きできませんでした。くわしいことは、modelkaizoを動かしているPCの窓に出ています") : std::runtime_error(what), told(t) {} };
std::string for_guests(const std::exception& e);  // what() without the names of files

class File {
public:
    File() = default;
    ~File() { close(); }
    File(const File&) = delete;
    File& operator=(const File&) = delete;

    // direct=true asks the OS to bypass its cache; offset, size and buffer must then be 4096-aligned (not on Windows, but it is faster).
    // Falls back to buffered reads where the filesystem refuses direct access.
    void open(const std::string& path, bool direct = false);
    void create(const std::string& path);   // truncates, read-write
    void open_rw(const std::string& path, bool direct = false);  // creates if missing, keeps contents; direct: Windows only
    // A new file that is gone once it is closed or the program ends, in whatever way. Past the cache of the OS if the filesystem allows
    // it (is_direct): then offsets, sizes and buffers are 4096-aligned for writing too.
    void create_temporary(const std::string& folder);
    void close();
    bool is_open() const;
    bool is_direct() const { return direct_; }
    uint64_t size() const;
    void read_at(void* dst, size_t n, uint64_t off) const;
    void write_at(const void* src, size_t n, uint64_t off);
    void resize(uint64_t n);  // without writing what is between
    void sync();
    const std::string& path() const { return path_; }
#ifdef _WIN32
    // Begins a read, the end of which the completion port reports with the address `overlapped`. False if it did not begin.
    bool begin_read(void* dst, size_t n, uint64_t off, void* port, void* overlapped) const;
#else
    int fd() const { return fd_; }
#endif

private:
#ifdef _WIN32
    size_t load(void* dst, size_t n, uint64_t off) const;  // less than n only at the end of the file
    void* h_ = nullptr;
    mutable std::atomic<void*> port_{nullptr};  // where the ends of its reads are reported
#else
    int fd_ = -1;
#endif
    bool direct_ = false;
    std::string path_;
    friend class MappedFile;
};

// A file as memory that the system fills from its cache, and takes back when others need it. Nothing of it counts in rss_bytes(). A page that cannot be read
// (the disk fails, the file has become shorter) is full of zeros from then on, and failed() says so: whoever computed with it must ask before the result is used.
class MappedFile {
public:
    static std::unique_ptr<MappedFile> of(const File& f);  // null if the system does not do it
    ~MappedFile();
    MappedFile(const MappedFile&) = delete;
    MappedFile& operator=(const MappedFile&) = delete;
    const uint8_t* at(uint64_t off) const { return p_ + off; }
    uint64_t size() const { return n_; }
    bool failed() const { return failed_.load(std::memory_order_acquire); }
    bool there(uint64_t off, uint64_t bytes) const;  // whether it can be read without waiting for the disk, as far as a few pages tell
    static bool mend(uintptr_t at, bool unread = true);  // for the handler of such an error: whether the address was in one, and can be read now. unread: the system said that it could not read

private:
    MappedFile() = default;
    uint8_t* p_ = nullptr; uint64_t n_ = 0; std::atomic<bool> failed_{false}; std::atomic_flag busy_ = ATOMIC_FLAG_INIT;
};

// Puts a complete, synced file in the place of another. Whenever the power fails, one of the two is there; once this returns, the new one.
// `patience`: how often Windows is asked again, every 20 ms, while anyone holds one of them open.
void replace_file(const std::string& from, const std::string& to, int patience = 100);

constexpr size_t kPage = 4096;
inline uint64_t align_up(uint64_t v, uint64_t a) { return (v + a - 1) / a * a; }

// Zero-initialised, 2MB-aligned when large (huge pages requested where available).
void* big_alloc(size_t n);
void big_free(void* p, size_t n);
void big_forget(void* p, size_t n);  // gives the RAM of the whole pages in it back to the system; what stood there is lost, and it can be used again at any time

struct Buffer {
    uint8_t* p = nullptr;
    size_t n = 0;
    Buffer() = default;
    explicit Buffer(size_t bytes) { reset(bytes); }
    ~Buffer();  // not inline: the linker could take the copy from a file made for a newer CPU
    Buffer(const Buffer&) = delete;
    Buffer& operator=(const Buffer&) = delete;
    Buffer(Buffer&& o) noexcept : p(o.p), n(o.n) { o.p = nullptr; o.n = 0; }
    Buffer& operator=(Buffer&& o) noexcept { if (this != &o) { reset(0); p = o.p; n = o.n; o.p = nullptr; o.n = 0; } return *this; }
    void reset(size_t bytes);
    template <class T> T* as() const { return reinterpret_cast<T*>(p); }
};

// Runs a program with `input` as its standard input and collects its standard output. The program is looked for where the system keeps
// its programs, unless it is given with its folder. Returns its exit code, or -1 if it cannot be started; stops it when cancel() holds, which is asked many times a second.
int run_program(const std::vector<std::string>& args, const std::string& input, std::string& output, const std::function<bool()>& cancel = {});

// Another program in the same window and with the same input. It ends when this one ends, in whatever way that happens.
class Child {
public:
    Child(const std::string& file, const std::vector<std::string>& args);  // throws if it cannot be started
    ~Child() { stop(); }
    Child(const Child&) = delete;
    Child& operator=(const Child&) = delete;
    bool ended(int& code, double seconds = 1e9);  // waits so long for its end
    void stop();
private:
#ifdef _WIN32
    void* h_ = nullptr;
#else
    int pid_ = -1;
#endif
};
// A program that is talked to while it runs: write() goes to its standard input, read() comes from its standard output, both wait. It has no window, gets
// nothing else of this program, and ends when this one ends. most: bytes of memory that it may take, 0 for any number; it can start no others.
class Piped {
public:
    Piped(const std::string& file, const std::vector<std::string>& args, uint64_t most = 0);  // throws if it cannot be started
    ~Piped();
    Piped(const Piped&) = delete;
    Piped& operator=(const Piped&) = delete;
    bool write(const void* data, size_t n);  // false: it is gone
    size_t read(void* to, size_t n);         // 0: it is gone
    void end_input();
    void stop();                             // from any thread; write() and read() then return
    int code();                              // waits for its end
private:
#ifdef _WIN32
    void *h_ = nullptr, *job_ = nullptr, *in_ = nullptr, *out_ = nullptr;
#else
    int pid_ = -1, in_ = -1, out_ = -1, code_ = 0; std::mutex m_;
#endif
};
std::string program_file();         // of this program, where it lay when it was asked for first
std::string this_process();         // its number
void end_with(const std::string& process);  // to be called by a Child, with the number of the one that started it

// To be called first of all. Windows: text on the console is UTF-8, and the program keeps its full speed when its window is hidden.
// Linux: large blocks that are freed go back to the system at once.
void start_program();
// While a Working exists, the PC does not go to sleep for lack of input. The priority stays normal: below it, Windows gives nothing to a
// program as long as others want all processors, and an answer would stand still.
#ifdef _WIN32
class Working { public: Working(); ~Working(); private: unsigned long before_; };
#else
class Working { public: Working() {} };
#endif

double now_s();
double cpu_seconds();  // of processors that this program has used so far
uint64_t rss_bytes();
uint64_t held_bytes();  // of it, without what the system can take back at any time, like the pages of the program itself, where it says so
void return_free_memory();  // to the system, where the C library would keep it
// The whole path in the form that Windows opens however long it is; without it 260 characters are the end on most PCs.
std::filesystem::path long_path(const std::string& path);
// Whether a file is only a name here, and reading it would download it: OneDrive and the like.
bool in_cloud(const std::filesystem::path& p);
bool file_times(const std::filesystem::path& p, int64_t& made, int64_t& changed);  // in seconds since 1970
uint64_t disk_bytes(const std::string& file);  // what it takes there: less than its size if parts of it were never written
uint64_t peak_rss_bytes();
uint64_t total_ram_bytes();
// What the program takes when nobody says how much: 5 GB, so that other programs have room; more only for a model that needs it to run at all.
inline uint64_t usual_ram_bytes(uint64_t least = 0) { return std::min<uint64_t>(total_ram_bytes() * 6 / 10, std::max<uint64_t>(5000000000, least + least / 20)); }
uint64_t available_ram_bytes();  // what can be had without pushing other programs out
constexpr uint64_t for_files(uint64_t free) { const uint64_t least = uint64_t(2) << 30, rest = free / 10 > least ? free / 10 : least; return free > rest ? free - rest : 0; }  // of it, for files that the system keeps there: 2 GB or a tenth stay free. The engine goes by it, and so does what is said of a model before
int physical_cores();
int usable_processors();  // logical ones, as far as this program is allowed on them
std::string system_name();  // such as "Windows 10.0.26100" or "Linux 6.8"; nothing about this computer in particular

std::vector<std::string> utf8_args(int argc, char** argv);
void before_closing();                                      // waits for Enter if the window was opened for this program alone and closes with it
bool read_line(std::string& line);                          // from the keyboard; false at the end of the input
void open_browser(const std::string& url);                  // does nothing where there is no desktop
std::vector<std::string> drives();                         // the built-in ones of Windows, as C:\; elsewhere none, as there everything lies in one tree
// Tells other programs of ours that this one works in a folder, until it is destroyed or the program ends in whatever way.
class Claim {
public:
    explicit Claim(const std::string& folder);
    ~Claim();
    Claim(const Claim&) = delete;
    Claim& operator=(const Claim&) = delete;
    explicit operator bool() const { return mine_; }  // false if another one does
private:
    bool mine_; void* handle_ = nullptr;
};
inline bool claim_folder(const std::string& path) { return bool(*new Claim(path)); }  // for as long as the program runs

}  // namespace mk
