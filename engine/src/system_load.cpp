#include "system_load.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <sstream>

#include "platform.h"

#ifdef _WIN32
#include <windows.h>
#include <intrin.h>
#else
#include <ctime>
#endif

namespace mk {

#ifdef _WIN32
struct SystemLoad::Places {
    struct Times { LARGE_INTEGER idle, kernel, user, dpc, interrupt; ULONG interrupts; };  // of one processor; kernel includes idle
    using Query = LONG(WINAPI*)(int, void*, ULONG, ULONG*); Query query = nullptr;
};
static double ticks(const FILETIME& f) { return double(uint64_t(f.dwHighDateTime) << 32 | f.dwLowDateTime); }  // of 100 ns

SystemLoad::SystemLoad(const std::string& folder) : places_(new Places), folder_(folder) {
    if (const HMODULE h = GetModuleHandleW(L"ntdll.dll")) places_->query = reinterpret_cast<Places::Query>(reinterpret_cast<void*>(GetProcAddress(h, "NtQuerySystemInformation")));
    int r[4]; __cpuid(r, 0x80000000); if ((unsigned)r[0] >= 0x80000004u) { char b[49] = {}; for (int i = 0; i < 3; i++) { __cpuid(r, 0x80000002 + i); std::memcpy(b + 16 * i, r, 16); } machine_.cpu = b; }
    MEMORYSTATUSEX m{}; m.dwLength = sizeof m; if (GlobalMemoryStatusEx(&m)) machine_.ram = double(m.ullTotalPhys);
    machine_.up = double(GetTickCount64()) / 1000; machine_.cores = physical_cores(); machine_.threads = (int)std::thread::hardware_concurrency(); count(last_);
}
void SystemLoad::count(Counters& c) const {
    c.at = now_s(); FILETIME a, b, k, u; if (GetSystemTimes(&a, &k, &u)) c.cpus.push_back({ticks(k) + ticks(u) - ticks(a), ticks(k) + ticks(u)});
    if (places_->query && !c.cpus.empty()) {
        std::vector<Places::Times> t(256); ULONG got = 0;
        if (places_->query(8, t.data(), ULONG(t.size() * sizeof t[0]), &got) >= 0) for (size_t i = 0; i < got / sizeof t[0]; i++) { const double all = double(t[i].kernel.QuadPart + t[i].user.QuadPart); c.cpus.push_back({all - double(t[i].idle.QuadPart), all}); }
    }
    if (GetProcessTimes(GetCurrentProcess(), &a, &b, &k, &u)) c.own = (ticks(k) + ticks(u)) / 1e7;
    IO_COUNTERS io{}; if (GetProcessIoCounters(GetCurrentProcess(), &io)) c.own_read = double(io.ReadTransferCount);  // all that was read, almost all of it weights
}
static void look(Load& l) { MEMORYSTATUSEX m{}; m.dwLength = sizeof m; if (GlobalMemoryStatusEx(&m)) l.ram_free = double(m.ullAvailPhys); }
#else
static std::string text_of(const std::string& path) { std::ifstream f(path); std::stringstream s; if (f) s << f.rdbuf(); return s.str(); }
static double field(const std::string& text, const char* name) {  // the number behind `name` at the start of a line
    for (size_t p = 0; (p = text.find(name, p)) != std::string::npos; p++) if (!p || text[p - 1] == '\n') return std::atof(text.c_str() + p + std::strlen(name));
    return -1;
}
struct SystemLoad::Places {
    std::vector<std::string> disks, clocks; std::string used, stat;  // used, stat: of the group whose memory limit counts
    double limit = -1, processors = -1;
    // The tightest limits of the control groups this program is in; both versions of the interface.
    void limits() {
        std::stringstream groups(text_of("/proc/self/cgroup")); const std::string root = "/sys/fs/cgroup";
        for (std::string l; std::getline(groups, l);) {
            const size_t a = l.find(':'), b = l.find(':', a + 1); if (b == std::string::npos) continue;
            const std::string kind = "," + l.substr(a + 1, b - a - 1) + ","; const bool v2 = kind == ",,", memory = kind.find(",memory,") != std::string::npos, cpu = kind.find(",cpu,") != std::string::npos; if (!v2 && !memory && !cpu) continue;
            for (const std::string& base : v2 ? std::vector<std::string>{root, root + "/unified"} : std::vector<std::string>{root + (memory ? "/memory" : "/cpu"), root + "/cpu,cpuacct"})
                for (std::string p = l.substr(b + 1);; p.erase(p.rfind('/'))) {  // from the program's own group up to the outermost one it can see
                    if (p == "/") p.clear();
                    const std::string d = base + p + "/";
                    if (v2 || memory) if (const double n = std::atof(text_of(d + (v2 ? "memory.max" : "memory.limit_in_bytes")).c_str()); n > 0 && n < 1e18 && (limit < 0 || n < limit)) { limit = n; used = d + (v2 ? "memory.current" : "memory.usage_in_bytes"); stat = d + "memory.stat"; }
                    double quota = -1, period = -1;
                    if (v2) { std::stringstream s(text_of(d + "cpu.max")); std::string q; if (s >> q >> period) quota = std::atof(q.c_str()); } else if (cpu) { quota = std::atof(text_of(d + "cpu.cfs_quota_us").c_str()); period = std::atof(text_of(d + "cpu.cfs_period_us").c_str()); }
                    if (quota > 0 && period > 0 && (processors < 0 || quota / period < processors)) processors = quota / period;
                    if (p.empty() || p[0] != '/') break;
                }
        }
    }
};

SystemLoad::SystemLoad(const std::string& folder) : places_(new Places), folder_(folder) {
    std::error_code e;
    { std::ifstream f("/proc/cpuinfo"); for (std::string l; std::getline(f, l);) if (l.rfind("model name", 0) == 0) { if (const size_t c = l.find(": "); c != std::string::npos) machine_.cpu = l.substr(c + 2); break; } }
    for (auto& d : std::filesystem::directory_iterator("/sys/block", e)) { const std::string n = d.path().filename().string(); bool real = true; for (const char* x : {"loop", "ram", "zram", "dm-", "md"}) real = real && n.rfind(x, 0) != 0; if (real) places_->disks.push_back(n); }
    const std::string stat = text_of("/proc/stat"); int n = 0; for (size_t p = 0; (p = stat.find("\ncpu", p)) != std::string::npos; p++) n++;
    for (int i = 0, step = std::max(1, n / 8); i < n; i += step) { const std::string f = "/sys/devices/system/cpu/cpu" + std::to_string(i) + "/cpufreq/scaling_cur_freq"; if (std::ifstream(f)) places_->clocks.push_back(f); }
    if (const double kb = field(text_of("/proc/meminfo"), "MemTotal:"); kb > 0) machine_.ram = kb * 1024;
    if (const std::string up = text_of("/proc/uptime"); !up.empty()) machine_.up = std::atof(up.c_str());
    places_->limits(); machine_.threads = n ? n : (int)std::thread::hardware_concurrency(); machine_.cores = std::min(physical_cores(), machine_.threads);
    if (places_->limit > 0 && (machine_.ram < 0 || places_->limit < machine_.ram)) machine_.ram_limit = places_->limit;
    if (places_->processors > 0 && places_->processors < machine_.threads) machine_.cpu_limit = places_->processors;
    count(last_);
}
void SystemLoad::count(Counters& c) const {
    c.at = now_s();
    { std::ifstream f("/proc/stat"); for (std::string l; std::getline(f, l) && l.rfind("cpu", 0) == 0;) { std::stringstream s(l); std::string name; double v, all = 0, idle = 0; s >> name; for (int i = 0; i < 8 && s >> v; i++) { all += v; if (i == 3 || i == 4) idle += v; } c.cpus.push_back({all - idle, all}); } }  // idle, and idle while a disk is awaited
    timespec t; if (!clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t)) c.own = double(t.tv_sec) + double(t.tv_nsec) / 1e9;
    c.own_read = field(text_of("/proc/self/io"), "read_bytes:");
    std::ifstream f("/proc/diskstats"); for (std::string l; std::getline(f, l);) { std::stringstream s(l); std::string major, minor, name; double reads, merged, sectors; if (s >> major >> minor >> name >> reads >> merged >> sectors && std::find(places_->disks.begin(), places_->disks.end(), name) != places_->disks.end()) c.all_read = std::max(0.0, c.all_read) + sectors * 512; }
}
#endif

SystemLoad::~SystemLoad() = default;

Load SystemLoad::measure() {
    Counters c; count(c); Load l; l.at = c.at; const double dt = c.at - last_.at;
    auto share = [&](size_t i) { const double all = c.cpus[i].second - last_.cpus[i].second; return all > 0 ? std::clamp(100 * (c.cpus[i].first - last_.cpus[i].first) / all, 0.0, 100.0) : i ? 0.0 : -1.0; };
    if (!c.cpus.empty() && c.cpus.size() == last_.cpus.size()) { l.cpu = share(0); for (size_t i = 1; i < c.cpus.size(); i++) l.each.push_back((float)share(i)); }
    if (dt > 0) {
        if (c.own >= 0 && last_.own >= 0 && machine_.threads) l.own_cpu = std::clamp(100 * (c.own - last_.own) / dt / machine_.threads, 0.0, 100.0);
        if (c.own_read >= 0 && last_.own_read >= 0) l.own_read = std::max(0.0, c.own_read - last_.own_read) / dt;
        if (c.all_read >= 0 && last_.all_read >= 0) l.all_read = std::max(0.0, c.all_read - last_.all_read) / dt;
    }
    last_ = std::move(c);
    if (turn_++ % 10 == 0) { std::error_code e; const auto s = std::filesystem::space(fs_path(folder_), e); disk_.disk = e ? -1 : double(s.capacity - s.free + s.available); disk_.disk_free = e ? -1 : double(s.available); }  // as df counts it
    l.disk = disk_.disk; l.disk_free = disk_.disk_free; if (const uint64_t r = rss_bytes()) l.own_ram = double(r);
#ifdef _WIN32
    look(l);
#else
    if (const double kb = field(text_of("/proc/meminfo"), "MemAvailable:"); kb >= 0) l.ram_free = kb * 1024;
    if (machine_.ram_limit > 0) if (const double used = std::atof(text_of(places_->used).c_str()); used > 0) { const std::string s = text_of(places_->stat); const bool deep = field(s, "total_active_file ") >= 0; const double cache = field(s, deep ? "total_active_file " : "active_file ") + field(s, deep ? "total_inactive_file " : "inactive_file "); l.limit_used = std::max(0.0, used - std::max(0.0, cache)); }  // what is only cached can be had back
    if (std::stringstream s(text_of("/proc/loadavg")); !(s >> l.waiting[0] >> l.waiting[1] >> l.waiting[2])) l.waiting[0] = l.waiting[1] = l.waiting[2] = -1;
    double sum = 0; int n = 0; for (auto& f : places_->clocks) if (const double khz = std::atof(text_of(f).c_str()); khz > 0) { sum += khz; n++; } if (n) l.mhz = sum / n / 1000;
#endif
    return l;
}

Monitor::Monitor(const Activity& a, Json facts, double budget, const std::string& folder, double every)
    : a_(a), facts_(std::move(facts)), budget_(budget), every_(every), run_(std::random_device{}() & 0x3fffffff), load_(folder), points_(kKeep), thread_([this] { watch(); }) {}
Monitor::~Monitor() { { std::lock_guard<std::mutex> l(m_); over_ = true; } wake_.notify_all(); thread_.join(); }

void Monitor::watch() {
    auto next = std::chrono::steady_clock::now(); int64_t written = a_.written; double at = now_s();
    for (;;) {
        next = std::max(next + std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(every_)), std::chrono::steady_clock::now());
        { std::unique_lock<std::mutex> l(m_); if (wake_.wait_until(l, next, [&] { return over_; })) return; }
        Load n = load_.measure(); const int64_t w = a_.written; const double speed = double(w - written) / std::max(1e-3, n.at - at); written = w; at = n.at;
        const double ram = load_.machine().ram; const Point p{(float)n.cpu, (float)n.own_cpu, float(load_.machine().ram_limit > 0 && n.limit_used >= 0 ? n.limit_used : ram > 0 && n.ram_free >= 0 ? ram - n.ram_free : -1), (float)n.own_ram, (float)n.own_read, (float)speed, a_.what};
        std::lock_guard<std::mutex> l(m_); now_ = std::move(n); points_[size_t(count_++ % kKeep)] = p;
    }
}

Json Monitor::json(int64_t from, Who who) const {
    // Rounded, as the page fetches this every second. per: steps in one unit.
    auto to = [](double v, double per) { return Json(std::round(v * per) / per); };
    auto put = [&](Json& j, const char* k, double v, double per) { if (v >= 0 && std::isfinite(v)) j.set(k, to(v, per)); };
    Load n; std::vector<Point> points; int64_t first, count;
    { std::lock_guard<std::mutex> l(m_); n = now_; count = count_; first = std::clamp<int64_t>(from, std::max<int64_t>(0, count - kKeep), count); for (int64_t i = first; i < count; i++) points.push_back(points_[size_t(i % kKeep)]); }
    const Machine& m = load_.machine(); const double t = now_s(); Json r = Json::object({{"run", run_}, {"every", every_}, {"up", to(t - started_, 1)}}); if (m.up >= 0) r.set("machine_up", to(m.up + t - started_, 1));

    Json cpu = Json::object(); if (!m.cpu.empty()) cpu.set("name", m.cpu); if (m.cores) cpu.set("cores", m.cores); if (m.threads) cpu.set("threads", m.threads);
    put(cpu, "limit", m.cpu_limit, 100); put(cpu, "used", n.cpu, 10); put(cpu, "own", n.own_cpu, 10); put(cpu, "mhz", n.mhz, 1);
    if (!n.each.empty()) { Json e = Json::array(); for (float x : n.each) e.a.push_back(to(x, 1)); cpu.set("each", e); }
    if (n.waiting[0] >= 0) cpu.set("load", [&] { Json e = Json::array(); for (double x : n.waiting) e.a.push_back(to(x, 100)); return e; }());

    Json ram = Json::object(); put(ram, "total", m.ram, 1); put(ram, "free", n.ram_free, 1); if (m.ram > 0 && n.ram_free >= 0) put(ram, "used", m.ram - n.ram_free, 1);
    put(ram, "own", n.own_ram, 1); if (budget_ > 0) put(ram, "budget", budget_, 1); put(ram, "limit", m.ram_limit, 1); put(ram, "limit_used", n.limit_used, 1);
    Json disk = Json::object(); put(disk, "own", n.own_read, 0.001); put(disk, "all", n.all_read, 0.001); put(disk, "free", n.disk_free, 1); put(disk, "total", n.disk, 1);

    static const char* const names[] = {"idle", "reading", "writing", "searching"}; const int what = a_.what; if (who == Asker && what == Activity::IDLE) who = Stranger;  // it has not begun
    const double told = who == Owner ? INFINITY : who == Asker ? t - a_.begun : 0; const bool wrote = who == Owner || a_.reply > 1;  // else the numbers are from the answer before
    Json x = facts_; if (who == Stranger) x.set("doing", what ? "busy" : "idle"); else { x.set("doing", names[what]); x.set("seconds", to(std::max(0.0, t - a_.since), 10)); if (what == Activity::READING && a_.total > 0) { x.set("done", a_.done.load()); x.set("total", a_.total.load()); }
    if (a_.reply > 0) x.set("reply", a_.reply.load());
    if (wrote && a_.speed > 0) { x.set("speed", to(a_.speed, 100)); x.set("read_bytes", to(a_.read_bytes, 0.001)); x.set("wait_ms", to(a_.wait_s * 1000, 10)); }
    if (wrote && a_.passes > 0) x.set("card", Json::object({{"ms", to(a_.pass_ms, 10)}, {"lists", to(a_.lists, 10)}, {"stops", to(a_.stops, 10)}, {"computed_ms", to(a_.card_ms, 10)}, {"lists_ms", to(a_.lists_ms, 10)}, {"ssd_ms", to(a_.ssd_ms, 10)}, {"from_ram", to(a_.from_ram, 10)}, {"from_ssd", to(a_.from_ssd, 10)}}));
    if (wrote && a_.all > 0) { x.set("held", a_.held.load()); x.set("all", a_.all.load()); } }

    Json h = Json::object({{"from", first}, {"next", count}}); constexpr int kBusy = 4; int64_t i = first;
    for (Point& p : points) if (double(count - i++) * every_ > told) { p.speed = -1; if (p.what) p.what = kBusy; }
    auto line = [&](const char* k, float Point::*f, double scale, double per) { Json l = Json::array(); bool any = false; for (const Point& p : points) { any = any || p.*f >= 0; l.a.push_back(p.*f >= 0 ? to(p.*f * scale, per) : Json()); } if (any) h.set(k, l); };
    line("cpu", &Point::cpu, 1, 1); line("own_cpu", &Point::own_cpu, 1, 1); line("ram", &Point::ram, 1e-6, 1); line("own_ram", &Point::own_ram, 1e-6, 1); line("read", &Point::read, 1e-6, 1); line("speed", &Point::speed, 1, 10);
    { Json l = Json::array(); for (const Point& p : points) l.a.push_back(p.what); h.set("doing", l); }
    r.set("cpu", cpu); r.set("ram", ram); r.set("disk", disk); r.set("model", x); r.set("history", h); return r;
}

}  // namespace mk
