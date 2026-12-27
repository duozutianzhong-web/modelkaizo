// Fetches a model as `start` does, for fetch.py: fetch ADDRESS FOLDER [PIECE]. Says what it did in lines, and at the end its largest use of RAM.
// fetch make PACK LAYER FILE [small]: writes experts of any weights in our own layouts, as make/run.sh leaves them, for a layer of this model; or only `down`, in a smaller kind.
#include <algorithm>
#include <cstdio>
#include <random>

#include "groups.h"
#include "hub.h"
#include "platform.h"

using namespace mk;

static int make(const std::string& pack, int layer, const std::string& to, bool small) {
    File f, o; f.open(pack); const PackDir d = read_pack_dir(f); o.create(to); std::mt19937 r(unsigned(layer + 100 * small)); uint64_t at = 0;
    const Fmt kinds[4][3] = {{Fmt::R2, Fmt::R2, Fmt::R3}, {Fmt::R3, Fmt::R2, Fmt::R4}, {Fmt::N4, Fmt::R3, Fmt::R4}, {Fmt::R3, Fmt::R3, Fmt::R4}};
    RingTable t[3]; for (int p = 0; p < 3; p++) { for (int i = 0; i < 32; i++) t[p].value[i] = int8_t((i * 37 + layer * 5 + p + 60 * small) % 128 * 2 - 127); for (int i = 0; i < 16; i++) t[p].step[i] = i / 32.f; }
    for (int x = 0; x < d.count("expert_count"); x++) for (int p = small || layer % 4 == 3 ? 2 : 0; p < 3; p++) {  // some layers get only new downs
        const PackMat& m = d.experts.at(layer).part[p]; const int in = m.nc - m.pad; QMat q{}; q.fmt = !small ? kinds[layer % 4][p] : layer % 4 ? Fmt::R3 : Fmt::R2; q.nr = m.nr; q.nc = (int)align_up(in, kSuper); q.pad = q.nc - in; q.lut = ring_layout(q.fmt) ? 0 : 2; q.ring = &t[p];
        std::vector<uint8_t> g(qmat_bytes(q.fmt, m.rows, q.nc)); for (auto& b : g) b = uint8_t(r()); q.data = g.data(); put_groups(o, at, "blk." + std::to_string(layer) + "." + kExpertParts[p], x, m.rows, q);
    }
    return 0;
}

int main(int argc, char** argv) try {
    start_program(); const auto a = utf8_args(argc, argv); if (a.size() < 3) return 2;
    if (a[1] == "make") return make(a.at(2), std::stoi(a.at(3)), a.at(4), a.size() > 5);
    const Source s = look_up(a[1]).at(0); const char* const names[] = {"loading", "waiting", "checking", "broken", "converting", "changed"}; int step = -1; uint64_t most = 0;
    std::printf("before %llu of %llu\n", (unsigned long long)loaded_before(s, a[2]), (unsigned long long)s.bytes()); std::fflush(stdout);
    const std::string m = fetch(s, a[2], [&](const Progress& p) {
        if (p.done > p.all) throw std::runtime_error("more than all");
        if (p.step == Progress::Loading) most = std::max(most, p.done);
        if (p.step != step) { step = p.step; std::printf("%s %llu\n", names[step], (unsigned long long)p.done); std::fflush(stdout); }
    }, a.size() > 3 ? std::stoull(a[3]) : 32 << 20);
    std::printf("loaded %llu\nram %llu\nmodel %s\n", (unsigned long long)most, (unsigned long long)peak_rss_bytes(), m.c_str()); return 0;
} catch (const std::exception& e) { std::printf("failed %s\n", e.what()); return 1; }
