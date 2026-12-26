// repack MODEL.mkp NEW.mkp FILE...: a new model file with the matrices of the FILEs, see ../groups.h, instead of the old ones.
#include <cmath>
#include <cstdio>
#include <stdexcept>

#include "../repack.h"
#include "platform.h"

int main(int argc, char** argv) try {
    mk::start_program(); const auto a = mk::utf8_args(argc, argv); if (a.size() < 4) { std::fprintf(stderr, "repack MODEL.mkp NEW.mkp FILE_OF_MATRICES...\n"); return 2; }
    const double t = mk::now_s(); int last = -1; std::string now;
    const auto r = mk::repack(a[1], {a.begin() + 3, a.end()}, a[2], [&](const char* what, double x) { const int p = int(std::floor(x * 100)); if (what == now && p == last) return; if (!now.empty() && what != now) std::fprintf(stderr, "\n"); now = what; last = p; std::fprintf(stderr, "\r%s: %d%%", what, p); });
    std::fprintf(stderr, "\n"); for (auto& x : r.replaced) std::printf("%s\n", x.c_str());
    std::printf("%s: %.2f GB, before %.2f GB; %zu tables; mark %016llx; %.0f s, at most %.2f GB of RAM\n", a[2].c_str(), r.is / 1e9, r.was / 1e9, r.tables, (unsigned long long)r.mark, mk::now_s() - t, mk::peak_rss_bytes() / 1e9);
    return 0;
} catch (const std::exception& e) { std::fprintf(stderr, "\n%s\n", e.what()); return 1; }
