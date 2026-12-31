// The products of experts on the graphics card against those of the scalar kernel, bit for bit. Without a driver there is nothing to test (77).
// test_gpu_products [MODEL]: with a model file also some of its experts, two of each kind of layer.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>

#include "gpu_products.h"
#include "kernels.h"
#include "pack.h"
using namespace mk;

constexpr int kT = ExpertProducts::kRanks, kIn = 2048, kMid = 512, kPlaces = 10, kLayers = 6; constexpr uint32_t kUntouched = 0x7fc12345;
std::mt19937 rng(5); const Kernels& K = *kernels_by_name("scalar");
struct Kind { const char* name; Fmt fmt; uint32_t lut; };
struct Layer { std::string name; int number, places; PackExperts e; size_t size; std::vector<uint8_t> w; };  // w: `places` experts of `size` bytes

Layer random_layer(const Kind& a, const Kind& b, int number) {
    Layer l{std::string("gate and up ") + a.name + ", down " + b.name, number, kPlaces, {}, 0, {}}; size_t size = 0;
    for (int p = 0; p < 3; p++) { const Kind& k = p == 2 ? b : a; PackMat& m = l.e.part[p]; m = {k.fmt, uint16_t(k.lut), 0, p == 2 ? kIn : kMid, p == 2 ? kMid : kIn, p == 2 ? kIn : kMid, size, 0}; m.bytes = qmat_bytes(m.fmt, m.nr, m.nc); size += align_up(m.bytes, 64); }
    size = align_up(size, 4096); if (!ExpertProducts::takes(l.e)) throw std::runtime_error(l.name + " is not taken");
    // Places 0 to 2 are extreme: all bits 0, all 1, and random ones, with the largest and the smallest sizes.
    std::vector<uint8_t> w(size * kPlaces); for (size_t i = 0; i < w.size(); i += 4) { const uint32_t v = i < size ? 0 : i < 2 * size ? ~0u : uint32_t(rng()); std::memcpy(&w[i], &v, 4); }
    for (int x = 0; x < kPlaces; x++) for (auto& m : l.e.part) { const auto L = group_layout(m.fmt, m.nc); if (m.fmt == Fmt::M4) { for (int q = 0; q < m.nr / kRows; q++) for (size_t i = L.scales; i < L.d; i++) { uint8_t& e = w[size * x + m.off + L.stride * q + i]; e = uint8_t(100 + e % 40); } continue; } for (int q = 0; q < m.nr / kRows; q++) for (size_t at = m.fmt == Fmt::B8 || m.fmt == Fmt::Q4 ? L.scales : L.d, i = at; i < L.stride && i < at + size_t(m.nc) / kSuper * (m.fmt == Fmt::B8 || m.fmt == Fmt::Q4 ? 256 : m.fmt == Fmt::K5 || m.fmt == Fmt::K4 ? 64 : 32); i += 2) {
        const uint16_t h = uint16_t((rng() & 0x8000) | (x < 3 ? (rng() & 1 ? 0x7bff : rng() % 3) : rng() % 40 == 0 ? rng() % 1024 : (8 + rng() % 12) << 10 | rng() % 1024)); std::memcpy(&w[size * x + m.off + L.stride * q + i], &h, 2);
    } }
    l.size = size; l.w = std::move(w); return l;
}
// The first layer of each kind that the model has, and of it expert 0 and one from the middle.
std::vector<Layer> real_layers(const char* path) {
    File f; f.open(path); const PackDir d = read_pack_dir(f); std::vector<Layer> all; const int half = int(d.i("expert_count")) / 2;
    for (int i = 0; i < int(d.experts.size()); i++) {
        const PackExperts& e = d.experts[i]; if (!e.part[0].nr || d.mixed.count(i)) continue;
        Layer l{"layer " + std::to_string(i), int(all.size()), 2, e, size_t(d.expert_size(i)), {}};
        if (std::any_of(all.begin(), all.end(), [&](const Layer& o) { return o.e.part[0].fmt == e.part[0].fmt && o.e.part[2].fmt == e.part[2].fmt; })) continue;
        if (!ExpertProducts::takes(e) || e.part[0].nr != kMid || e.part[0].nc != kIn || e.part[2].nr != kIn || e.part[2].nc != kMid || all.size() == kLayers) throw std::runtime_error(l.name + " cannot be tested");
        for (int p : {0, 2}) l.name += " " + std::to_string(int(e.part[p].fmt)); l.name += ", " + std::to_string(l.size) + " bytes";
        l.w.resize(2 * l.size); for (int k : {0, 1}) f.read_at(&l.w[k * l.size], l.size, d.expert_off(i, k * half)); all.push_back(std::move(l));
    }
    return all;
}
// All these layers lie in the same two arenas, one behind the other in each: the room for the second does not fit into what is left of the first.
int wrong(Gpu& g, ExpertProducts& P, const std::vector<Layer>& all_layers) {
    size_t bytes[2] = {}; auto first = [](const Layer& l) { return l.places * 2 / 5 + (l.places == 2); };
    for (auto& l : all_layers) { bytes[0] += l.size * first(l); bytes[1] += l.size * (l.places - first(l)); }
    Gpu::Block one = g.room(bytes[0]), two = g.room(bytes[1]); if (one.arena == two.arena) { std::printf("not two arenas\n"); return 1; }
    for (auto& l : all_layers) {
        const int n = first(l); const size_t a = l.size * n, b = l.size * (l.places - n); g.write(one, l.w.data(), a); g.write(two, l.w.data() + a, b);
        P.lie(l.number, {{one, 0, uint32_t(n)}, {two, uint32_t(n), uint32_t(l.places)}}, l.size); one.at += uint32_t(a / 4); two.at += uint32_t(b / 4);
    }
    int bad = 0;
    for (const Layer& l : all_layers) {
        const PackExperts& e = l.e; const int before = bad;
        for (const int n : {1, 3, 6, 16, 17, 64}) for (const bool stop : {false, true}) {
            if (stop && n != 3) continue;
            const int pairs = n * kT; const uint32_t in = uint32_t(Gpu::input_bytes(e.part[0].fmt, kIn) / 4), mid = uint32_t(Gpu::input_bytes(e.part[2].fmt, kMid) / 4) + 16;  // with a gap
            const uint32_t table = 16, ids = table + kLayers * 256, x = ids + 2 * pairs, y = x + n * in, gate = y + pairs * mid, up = gate + pairs * kMid, out = up + pairs * kMid, all = out + pairs * kIn;
            g.work(size_t(all) * 4); auto* t = reinterpret_cast<uint32_t*>(g.there()); std::fill(t, t + all, kUntouched); t[0] = stop;
            // Expert id 7 * place + 3 lies at the place, ids from 248 on lie nowhere. All tokens choose one place, only the last one another.
            std::fill(t + table, t + ids, 0u); for (const Layer& o : all_layers) for (int i = 0; i < o.places; i++) t[table + o.number * 256 + 7 * i + 3] = uint32_t(i) + 1;
            std::vector<int> place(pairs);
            for (int i = 0; i < n; i++) {
                const int all_have = l.places / 2, one_has = l.places - 1 == all_have ? 0 : l.places - 1; std::vector<int> c{all_have, i == n - 1 ? one_has : -4};
                for (int k = 0; k < l.places; k++) if (k != all_have && k != one_has) c.push_back(k);
                for (int k : {-1, -2, -3, -5, -6, -7}) if (k > -3 || c.size() < size_t(kT)) c.push_back(k);
                std::shuffle(c.begin() + 2, c.end(), rng); std::shuffle(c.begin(), c.begin() + kT, rng);
                for (int r = 0; r < kT; r++) { place[i * kT + r] = c[r]; t[ids + i * 2 * kT + r] = c[r] < 0 ? 255 + c[r] : 7 * c[r] + 3; }
            }
            std::vector<QInput> q(n + pairs); std::vector<float> f(size_t(n) * kIn + size_t(pairs) * kMid); std::normal_distribution<float> d(0, 1); const size_t each = align_up(qinput_bytes(kIn), 64); Buffer room(each * q.size());
            for (int i = 0; i < n + pairs; i++) {
                const int nc = i < n ? kIn : kMid; float* v = &f[i < n ? size_t(i) * kIn : size_t(n) * kIn + size_t(i - n) * kMid]; const float s = std::exp(4 * d(rng));
                for (int j = 0; j < nc; j++) v[j] = i % 5 == 1 ? (rng() & 1 ? s : -s) : i % 5 == 2 ? s : j / 32 % 9 == 8 ? 0 : s * d(rng);  // some only of the largest numbers
                uint8_t* u = room.p + each * i; auto *a8 = reinterpret_cast<int8_t*>(u), *b8 = a8 + align_up(nc, 64); auto* sc = reinterpret_cast<float*>(b8 + align_up(nc, 64)); auto* su = reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(sc) + align_up(nc / 32 * 4, 64));
                K.quantize(v, nc, a8, b8, sc, su); q[i] = {v, a8, b8, sc, su}; Gpu::put_input(Fmt::K5, nc, q[i], reinterpret_cast<uint8_t*>(t + (i < n ? x + i * in : y + (i - n) * mid)));
            }
            const ExpertProducts::Which which{ids, table, l.number, e};
            g.begin(); g.up(0, size_t(all) * 4); g.then(); P.gate_up(which, n, x, in, gate, up); P.down(which, n, y, mid, out); g.then(); g.down(0, size_t(all) * 4); g.run();
            std::vector<uint32_t> want(t, t + all);  // everything else must stay as it was
            if (!stop) for (int i = 0; i < pairs; i++) if (place[i] >= 0) for (int p = 0; p < 3; p++) {
                const PackMat& s = e.part[p]; QMat m; m.fmt = s.fmt; m.lut = s.lut; m.nr = s.nr; m.nc = s.nc; m.data = &l.w[l.size * place[i] + s.off];
                K.matmul(m, &q[p == 2 ? n + i : i / kT], 1, reinterpret_cast<float*>(&want[(p == 0 ? gate : p == 1 ? up : out) + i * s.nr]), s.nr, 0, m.groups());
            }
            size_t off = 0, first = 0; const auto* got = reinterpret_cast<const uint32_t*>(g.back()); if (std::memcmp(got, want.data(), size_t(all) * 4)) for (size_t i = all; i-- > 0;) if (got[i] != want[i]) { off++; first = i; }
            if (off) { std::printf("%s, %d tokens%s: %zu of %u words differ, first %zu (gate %u, up %u, down %u): %08x instead of %08x\n", l.name.c_str(), n, stop ? ", stopped" : "", off, all, first, gate, up, out, got[first], want[first]); bad++; }
        }
        std::printf("  %s: %s\n", l.name.c_str(), bad > before ? "WRONG" : "same bits"); std::fflush(stdout);
    }
    return bad;
}
int main(int argc, char** argv) {
    const Kind D3{"D3", Fmt::D3, LUT_IQ3XXS}, Y3{"Y3", Fmt::Y3, LUT_IQ3S}, N4{"N4", Fmt::N4, LUT_IQ4}, N4S{"N4 of IQ3_S", Fmt::N4, LUT_IQ3S}, K5{"K5", Fmt::K5, 0}, B8{"B8", Fmt::B8, 0}, K4{"K4", Fmt::K4, 0}, Q4{"Q4", Fmt::Q4, 0}, K6{"K6", Fmt::K6, 0}, M4{"M4", Fmt::M4, LUT_MX};
    std::string why; int bad = 0; std::vector<Layer> real; if (argc > 1) real = real_layers(argv[1]);
    for (const bool plain : {false, true}) {
        auto g = Gpu::open(0, 0, why, plain); if (!g) { std::printf("%s\n", why.c_str()); return 77; }
        if (!plain && !g->info().dot) continue;
        std::printf("%s fast integer products\n", plain ? "without" : "with"); ExpertProducts P(*g);
        // Two layers of different size at a time.
        const Kind* const pairs[][4] = {{&D3, &Y3, &K5, &K5}, {&D3, &N4, &D3, &D3}, {&D3, &N4S, &D3, &K5}, {&Y3, &Y3, &N4, &N4}, {&K5, &D3, &N4S, &N4S}, {&B8, &B8, &K5, &B8}, {&K4, &K4, &Q4, &Q4}, {&Q4, &B8, &K4, &K5}, {&K6, &K6, &K4, &K6}, {&M4, &M4, &M4, &B8}};
        for (auto& k : pairs) { const std::vector<Layer> two{random_layer(*k[0], *k[1], 2), random_layer(*k[2], *k[3], 5)}; if (two[0].size == two[1].size) { std::printf("of the same size\n"); return 1; } bad += wrong(*g, P, two); }
        if (!real.empty()) { std::printf("  of the model:\n"); bad += wrong(*g, P, real); }
    }
    return bad != 0;
}
