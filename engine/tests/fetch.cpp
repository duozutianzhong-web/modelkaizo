// Fetches a model as `start` does, for fetch.py: fetch ADDRESS FOLDER [PIECE]. Says what it did in lines, and at the end its largest use of RAM.
#include <algorithm>
#include <cstdio>

#include "hub.h"
#include "platform.h"

using namespace mk;

int main(int argc, char** argv) try {
    start_program(); const auto a = utf8_args(argc, argv); if (a.size() < 3) return 2;
    const Source s = look_up(a[1]).at(0); const char* const names[] = {"loading", "waiting", "checking", "broken", "converting", "changed"}; int step = -1; uint64_t most = 0;
    std::printf("before %llu of %llu\n", (unsigned long long)loaded_before(s, a[2]), (unsigned long long)s.bytes()); std::fflush(stdout);
    const std::string m = fetch(s, a[2], [&](const Progress& p) {
        if (p.done > p.all) throw std::runtime_error("more than all");
        if (p.step == Progress::Loading) most = std::max(most, p.done);
        if (p.step != step) { step = p.step; std::printf("%s %llu\n", names[step], (unsigned long long)p.done); std::fflush(stdout); }
    }, a.size() > 3 ? std::stoull(a[3]) : 32 << 20);
    std::printf("loaded %llu\nram %llu\nmodel %s\n", (unsigned long long)most, (unsigned long long)peak_rss_bytes(), m.c_str()); return 0;
} catch (const std::exception& e) { std::printf("failed %s\n", e.what()); return 1; }
