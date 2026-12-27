// The products of experts on the graphics card against those of the scalar kernel, bit for bit. Without a driver there is nothing to test (77).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>

#include "gpu_products.h"
#include "kernels.h"
using namespace mk;

int main() {
    constexpr int kT = ExpertProducts::kRanks, kIn = 2048, kMid = 512, kPlaces = 10, kLayer = 2; constexpr uint32_t kUntouched = 0x7fc12345;
    std::string why; const Kernels& K = *kernels_by_name("scalar"); std::mt19937 rng(5); int bad = 0;
    struct Kind { const char* name; Fmt fmt; uint32_t lut; }; const Kind kinds[] = {{"D3", Fmt::D3, LUT_IQ3XXS}, {"Y3", Fmt::Y3, LUT_IQ3S}, {"N4", Fmt::N4, LUT_IQ4}, {"N4 of IQ3_S", Fmt::N4, LUT_IQ3S}};
    for (const bool plain : {false, true}) {
        auto g = Gpu::open(0, 0, why, plain); if (!g) { std::printf("%s\n", why.c_str()); return 77; }
        if (!plain && !g->info().dot) continue;
        std::printf("%s fast integer products\n", plain ? "without" : "with"); ExpertProducts P(*g);
        for (const Kind& a : kinds) for (const Kind& b : kinds) {
            if (a.fmt != Fmt::D3 && &a != &b) continue;
            PackExperts e; size_t size = 0; const int before = bad;
            for (int p = 0; p < 3; p++) { const Kind& k = p == 2 ? b : a; PackMat& m = e.part[p]; m = {k.fmt, uint16_t(k.lut), 0, p == 2 ? kIn : kMid, p == 2 ? kMid : kIn, p == 2 ? kIn : kMid, size, 0}; m.bytes = qmat_bytes(m.fmt, m.nr, m.nc); size += align_up(m.bytes, 64); }
            size = align_up(size, 4096); if (!ExpertProducts::takes(e)) { std::printf("not taken\n"); return 1; }
            // Places 0 to 2 are extreme: all bits 0, all 1, and random ones, with the largest and the smallest sizes.
            std::vector<uint8_t> w(size * kPlaces); for (size_t i = 0; i < w.size(); i += 4) { const uint32_t v = i < size ? 0 : i < 2 * size ? ~0u : uint32_t(rng()); std::memcpy(&w[i], &v, 4); }
            for (int x = 0; x < kPlaces; x++) for (auto& m : e.part) { const auto L = group_layout(m.fmt, m.nc); for (int q = 0; q < m.nr / kRows; q++) for (size_t i = L.d; i < L.d + size_t(m.nc) / kSuper * 32; i += 2) {
                const uint16_t h = uint16_t((rng() & 0x8000) | (x < 3 ? (rng() & 1 ? 0x7bff : rng() % 3) : rng() % 40 == 0 ? rng() % 1024 : (8 + rng() % 12) << 10 | rng() % 1024)); std::memcpy(&w[size * x + m.off + L.stride * q + i], &h, 2);
            } }
            // Two arenas: the room for the second does not fit into what is left of the first.
            const Gpu::Block one = g->room(size * 4), two = g->room(size * 6); if (one.arena == two.arena) { std::printf("not two arenas\n"); return 1; }
            g->write(one, w.data(), size * 4); g->write(two, w.data() + size * 4, size * 6); P.lie({{one, 0, 4}, {two, 4, kPlaces}}, size);
            for (const int n : {1, 3, 6, 16}) for (const bool stop : {false, true}) {
                if (stop && n != 3) continue;
                const int pairs = n * kT; const uint32_t in = uint32_t(Gpu::input_bytes(e.part[0].fmt, kIn) / 4), mid = uint32_t(Gpu::input_bytes(e.part[2].fmt, kMid) / 4) + 16;  // with a gap
                const uint32_t table = 16, ids = table + (kLayer + 1) * 256, x = ids + 2 * pairs, y = x + n * in, gate = y + pairs * mid, up = gate + pairs * kMid, out = up + pairs * kMid, all = out + pairs * kIn;
                g->work(size_t(all) * 4); auto* t = reinterpret_cast<uint32_t*>(g->there()); std::fill(t, t + all, kUntouched); t[0] = stop;
                // Expert id 7 * place + 3 lies at the place, ids from 250 on lie nowhere. All tokens choose place 5, only the last one place 9.
                std::fill(t + table, t + ids, 0u); for (uint32_t i = 0; i < kPlaces; i++) t[table + kLayer * 256 + 7 * i + 3] = i + 1;
                std::vector<int> place(pairs);
                for (int i = 0; i < n; i++) {
                    int c[12] = {5, i == n - 1 ? 9 : -4, 0, 1, 2, 3, 4, 6, 7, 8, -1, -2}; std::shuffle(c + 2, c + 12, rng); std::shuffle(c, c + kT, rng);
                    for (int r = 0; r < kT; r++) { place[i * kT + r] = c[r]; t[ids + i * 2 * kT + r] = c[r] < 0 ? 255 + c[r] : 7 * c[r] + 3; }
                }
                std::vector<QInput> q(n + pairs); std::vector<float> f(size_t(n) * kIn + size_t(pairs) * kMid); std::normal_distribution<float> d(0, 1); const size_t each = align_up(qinput_bytes(kIn), 64); Buffer room(each * q.size());
                for (int i = 0; i < n + pairs; i++) {
                    const int nc = i < n ? kIn : kMid; float* v = &f[i < n ? size_t(i) * kIn : size_t(n) * kIn + size_t(i - n) * kMid]; const float s = std::exp(4 * d(rng));
                    for (int j = 0; j < nc; j++) v[j] = i % 5 == 1 ? (rng() & 1 ? s : -s) : i % 5 == 2 ? s : j / 32 % 9 == 8 ? 0 : s * d(rng);  // some only of the largest numbers
                    uint8_t* u = room.p + each * i; auto *a8 = reinterpret_cast<int8_t*>(u), *b8 = a8 + align_up(nc, 64); auto* sc = reinterpret_cast<float*>(b8 + align_up(nc, 64)); auto* su = reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(sc) + align_up(nc / 32 * 4, 64));
                    K.quantize(v, nc, a8, b8, sc, su); q[i] = {v, a8, b8, sc, su}; Gpu::put_input(Fmt::D3, nc, q[i], reinterpret_cast<uint8_t*>(t + (i < n ? x + i * in : y + (i - n) * mid)));
                }
                const ExpertProducts::Which which{ids, table, kLayer, e};
                g->begin(); g->up(0, size_t(all) * 4); g->then(); P.gate_up(which, n, x, in, gate, up); P.down(which, n, y, mid, out); g->then(); g->down(0, size_t(all) * 4); g->run();
                std::vector<uint32_t> want(t, t + all);  // everything else must stay as it was
                if (!stop) for (int i = 0; i < pairs; i++) if (place[i] >= 0) for (int p = 0; p < 3; p++) {
                    const PackMat& s = e.part[p]; QMat m; m.fmt = s.fmt; m.lut = s.lut; m.nr = s.nr; m.nc = s.nc; m.data = &w[size * place[i] + s.off];
                    K.matmul(m, &q[p == 2 ? n + i : i / kT], 1, reinterpret_cast<float*>(&want[(p == 0 ? gate : p == 1 ? up : out) + i * s.nr]), s.nr, 0, m.groups());
                }
                size_t off = 0, first = 0; const auto* got = reinterpret_cast<const uint32_t*>(g->back()); if (std::memcmp(got, want.data(), size_t(all) * 4)) for (size_t i = all; i-- > 0;) if (got[i] != want[i]) { off++; first = i; }
                if (off) { std::printf("%s, %s, %d tokens%s: %zu of %u words differ, first %zu (gate %u, up %u, down %u): %08x instead of %08x\n", a.name, b.name, n, stop ? ", stopped" : "", off, all, first, gate, up, out, got[first], want[first]); bad++; }
            }
            std::printf("  gate and up %s, down %s: %s\n", a.name, b.name, bad > before ? "WRONG" : "same bits"); std::fflush(stdout);
        }
    }
    return bad != 0;
}
