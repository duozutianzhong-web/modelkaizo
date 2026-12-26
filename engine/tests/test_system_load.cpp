// The measurements must agree with what the test itself does: keep one processor busy, take memory, read a file, count tokens.
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <thread>
#include <vector>

#include "platform.h"
#include "system_load.h"

using namespace mk;
static int bad = 0;
static void check(bool ok, const char* what, double got) { std::printf("%s %s: %.4g\n", ok ? "ok  " : "FAIL", what, got); bad += !ok; }
static void nap(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

int main() {
    const std::string folder = std::filesystem::temp_directory_path().string(); SystemLoad s(folder); const Machine& m = s.machine();
    std::printf("%s, %d cores, %d threads, %.1f GB, limits %.2f processors %.1f GB, up %.0f s\n", m.cpu.c_str(), m.cores, m.threads, m.ram / 1e9, m.cpu_limit, m.ram_limit / 1e9, m.up);
    check(!m.cpu.empty() && m.cores >= 1 && m.threads >= m.cores, "processors are found", m.threads); check(m.ram > 1e8 && m.up > 0, "memory is found", m.ram / 1e9);

    std::vector<char> held(300000000); std::memset(held.data(), 1, held.size()); s.measure(); std::atomic<bool> over{false}; std::thread busy([&] { while (!over) {} }); nap(700); const Load l = s.measure(); over = true; busy.join();
    const double one = 100.0 / m.threads;  // on a crowded machine less is possible, more is not
    check(l.own_cpu > 0.2 * one && l.own_cpu < 1.3 * one + 1, "one busy processor, per cent of all", l.own_cpu); check(l.cpu >= 0.15 * one && l.cpu <= 100, "the whole computer is at least as busy", l.cpu);
    check((int)l.each.size() == m.threads, "every processor is measured", (double)l.each.size()); double sum = 0; for (float x : l.each) { sum += x; if (x < 0 || x > 100) bad++; } check(std::abs(sum / double(l.each.size()) - l.cpu) < 15, "together they are the whole", sum / double(l.each.size()));
    check(l.own_ram > 2.9e8 && l.own_ram < m.ram, "own memory", l.own_ram / 1e9); check(l.ram_free > 0 && l.ram_free < m.ram, "free memory", l.ram_free / 1e9); check(l.disk_free > 0 && l.disk_free <= l.disk, "free space", l.disk_free / 1e9);

    {   // The monitor: history, rates, and an answer that only holds what is new.
        Activity a; Monitor w(a, [] { return Json::object({{"name", "x"}, {"budget", 5e9}}); }, folder, 0.05); a.now(Activity::WRITING); for (int i = 0; i < 20; i++) { a.written += 10; nap(50); }
        const Json j = w.json(); const Json &h = *j.find("history"), &c = *j.find("cpu"); const int64_t next = (int64_t)h.num("next"); double tokens = 0; for (const Json& x : h.find("speed")->a) tokens += x.n;
        check(next >= 5 && h.num("from") == 0 && h.find("cpu")->a.size() == size_t(next) && h.find("doing")->a.back().n == int(Activity::WRITING), "history", (double)next); check(tokens / double(next) > 60 && tokens / double(next) < 400, "tokens per second", tokens / double(next));
        check(j.find("model")->str("doing") == "writing" && j.find("ram")->num("budget") == 5e9 && c.find("each"), "what is going on", j.find("model")->num("seconds"));
        const Json n = w.json(next); check(n.find("history")->num("from") == double(next) && n.find("history")->find("doing")->a.size() < 5, "only what is new", (double)n.find("history")->find("doing")->a.size());
        check(w.json(1000000).find("history")->find("doing")->a.empty() && !w.json(-5).find("history")->find("doing")->a.empty(), "numbers out of range", 0);
        std::printf("%s\n", n.dump().c_str()); const double t = now_s(); for (int i = 0; i < 100; i++) w.json(0).dump(); std::printf("%.3f ms per answer\n", (now_s() - t) * 10);
    }
    { const double t = now_s(); for (int i = 0; i < 100; i++) s.measure(); std::printf("%.3f ms per measurement\n", (now_s() - t) * 10); }
    std::printf(bad ? "%d FAILED\n" : "all passed\n", bad); return bad != 0;
}
