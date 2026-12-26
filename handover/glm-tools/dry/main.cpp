// dry OUT.mkp FILES... : the engine's own packing and opening without moving weights
#include <cstdio>
#include <cstdlib>
#include "glm5.h"
#include "pack.h"
#include "kernels.h"
using namespace mk;
int main(int c, char** v) {
    std::vector<std::string> in(v + 2, v + c);
    try { write_pack(in, v[1], 2); } catch (std::exception& e) { std::printf("PACK REFUSED: %s\n", e.what()); return 1; }
    { File f; f.open(v[1]); auto d = read_pack_dir(f); uint64_t em = 0, m = 0, big = 0; for (auto& [n, x] : d.mats) { m += x.bytes; big += x.fmt == Fmt::FF ? x.bytes : 0; } for (size_t l = 0; l < d.experts.size(); l++) if (d.experts[l].part[0].nc) em += d.expert_size((int)l) * d.i("expert_count");
      std::printf("layers %d of %d, matrices %.2f GB (float32 %.3f), table %.2f GB, experts %.2f GB\n", (int)d.i("layers"), (int)d.i("block_count"), m / 1e9, big / 1e9, d.embed.row_bytes * d.embed.rows / 1e9, em / 1e9); }
    for (const char* g : {"5", "6", "8", "16", "32"}) for (int draft : {1, 0}) {
        Options o; o.path = v[1]; o.ram = uint64_t(atof(g) * 1e9); o.draft = draft; o.threads = 2; if (atof(g) > 12) o.context = 32768;
        try { std::printf(" %sGB%s", g, draft ? "" : " no draft"); Glm5 m(o); std::printf("     state %.3f GB\n", m.state_bytes() / 1e9); } catch (std::exception& e) { std::printf("  REFUSED: %s\n", e.what()); }
    }
}
