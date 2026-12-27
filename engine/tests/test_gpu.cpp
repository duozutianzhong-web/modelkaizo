// The products of the graphics card against those of the scalar kernels, on any driver, also one that only acts as a card. Without a
// driver there is nothing to test (77).
#include <cstdio>

#include "gpu.h"
#include "gpu_check.h"
using namespace mk;

int main(int argc, char** argv) {
    bool none = false, good = check_gpu(argc > 1 ? argv[1] : "", &none); if (none) return 77;
    std::string why; auto g = Gpu::open(0, 3 << 20, why); if (!g) { std::printf("%s\n", why.c_str()); return 1; }
    QMat m; m.fmt = Fmt::B8; m.nr = m.nc = 2048; std::vector<uint8_t> w(qmat_bytes(m.fmt, m.nr, m.nc)); m.data = w.data(); bool full = false;
    try { g->put(m); } catch (const GpuError&) { full = true; }
    std::printf("a card that is full says so: %s\n", full ? "ok" : "NO"); return good && full ? 0 : 1;
}
