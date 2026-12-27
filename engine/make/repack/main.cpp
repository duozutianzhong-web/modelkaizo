// repack MODEL.mkp NEW.mkp [--limit LIMIT] FILE...: a new model file with the matrices of the FILEs, see ../../src/groups.h, instead of the old ones.
// If FILEs are called NAME.down3.groups, see ../repack.h: LIMIT is how much of today's error an expert may have with the small `down`, 1 if not given.
// repack --merge MODEL.mkp LAYER.groups [--limit LIMIT] [--keep KEEP] FILE...: writes LAYER.groups, for each expert of a layer the best of the FILEs or what the
// MODEL has today, by the notes beside them. It serves instead of the FILEs. KEEP: a text with a line LAYER EXPERT for each that has to stay as today.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

#include "../repack.h"
#include "platform.h"

int main(int argc, char** argv) try {
    mk::start_program(); auto a = mk::utf8_args(argc, argv); double limit = 1; bool ok = true;
    if (const auto i = std::find(a.begin(), a.end(), "--limit"); i != a.end()) { char* end = nullptr; ok = i + 1 != a.end() && !(i + 1)->empty(); if (ok) { limit = std::strtod((i + 1)->c_str(), &end); ok = !*end && limit >= 0 && std::isfinite(limit); a.erase(i, i + 2); } }
    std::string keep; if (const auto i = std::find(a.begin(), a.end(), "--keep"); i != a.end()) { ok = ok && a[1] == "--merge" && i + 1 != a.end() && !(i + 1)->empty(); if (ok) { keep = *(i + 1); a.erase(i, i + 2); } }
    if (!ok || a.size() < 4) { std::fprintf(stderr, "repack MODEL.mkp NEW.mkp [--limit LIMIT] FILE_OF_MATRICES...\nrepack --merge MODEL.mkp LAYER.groups [--limit LIMIT] [--keep KEEP] FILE_OF_MATRICES...\n"); return 2; }
    if (a[1] == "--merge") { if (a.size() < 5) return 2; std::printf("%s\n", mk::merge(a[2], {a.begin() + 4, a.end()}, a[3], limit, keep).c_str()); return 0; }
    const double t = mk::now_s(); int last = -1; std::string now;
    const auto r = mk::repack(a[1], {a.begin() + 3, a.end()}, a[2], [&](const char* what, double x) { const int p = int(std::floor(x * 100)); if (what == now && p == last) return; if (!now.empty() && what != now) std::fprintf(stderr, "\n"); now = what; last = p; std::fprintf(stderr, "\r%s: %d%%", what, p); }, limit);
    std::fprintf(stderr, "\n"); for (auto* v : {&r.replaced, &r.chosen}) for (auto& x : *v) std::printf("%s\n", x.c_str());
    std::printf("%s: %.2f GB, before %.2f GB; %zu tables; mark %016llx; %.0f s, at most %.2f GB of RAM\n", a[2].c_str(), r.is / 1e9, r.was / 1e9, r.tables, (unsigned long long)r.mark, mk::now_s() - t, mk::peak_rss_bytes() / 1e9);
    return 0;
} catch (const std::exception& e) { std::fprintf(stderr, "\n%s\n", e.what()); return 1; }
