// What `modelkaizo bench` without a model calculates, and that it leaves nothing on the disk.
#include <cmath>
#include <cstdio>
#include <cstring>

#include "bench_pc.h"

using namespace mk;

int main() {
    int bad = 0; auto check = [&](const char* what, bool ok) { std::printf("%-4s %s\n", ok ? "ok" : "BAD", what); bad += !ok; };
    const struct { double ram, ssd, work, text, code; } known[] = {{50.6, 0.55, 7, 5.7, 4.4}, {50.6, 6.5, 7, 21.4, 24.8}, {88.2, 13, 3.7, 37.9, 45.1}, {127.1, 6, 3, 37.2, 36.0}};  // with every single read of a recording followed through
    for (auto& k : known) for (bool code : {false, true}) {
        const Expected e = expected_speed(code, k.ram, k.ssd, k.work), more[] = {expected_speed(code, k.ram * 1.2, k.ssd, k.work), expected_speed(code, k.ram, k.ssd * 1.2, k.work), expected_speed(code, k.ram, k.ssd, k.work / 1.2)};
        check("the speed that was calculated with a recording", std::fabs(e.speed / (code ? k.code : k.text) - 1) < 0.04 && e.kept >= 1 && e.computed >= e.kept);
        for (auto& m : more) check("a better computer is not slower", m.speed >= e.speed);
    }

    const std::string dir = utf8(std::filesystem::temp_directory_path() / fs_path("mk 計測 " + std::to_string(uint64_t(now_s() * 1e6)))); std::filesystem::create_directories(fs_path(dir)); auto empty = [&] { return std::filesystem::is_empty(fs_path(dir)); };
    { File f; f.create_temporary(dir); Buffer a(8 * kPage), b(8 * kPage); for (size_t i = 0; i < a.n; i++) a.p[i] = uint8_t(i * 7 + i / 256); f.write_at(a.p, a.n, 0); f.write_at(a.p, a.n, a.n); f.sync(); f.read_at(b.p, b.n, b.n);
      check("a temporary file", f.size() == 2 * a.n && !std::memcmp(a.p, b.p, a.n)); f.close(); check("it is gone when it is closed", empty()); }
    bench_pc(dir, 100000000); check("the measurement leaves nothing behind", empty()); std::filesystem::remove_all(fs_path(dir));
    bool refused = false; try { bench_pc(dir, 100000000); } catch (const std::exception& e) { refused = std::string(e.what()).find(dir) == std::string::npos; } check("no such folder", refused);
    std::printf(bad ? "%d failed\n" : "all passed\n", bad); return bad != 0;
}
