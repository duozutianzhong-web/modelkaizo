// The floats of gpu/float.glsl against those of the processor, bit for bit. Without a driver there is nothing to test (77).
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>

#include "gpu.h"
#include "kernels.h"
#include "model.h"
using namespace mk;
#include "gpu/words.inl"

int main() {
    std::string why; auto g = Gpu::open(0, 0, why); if (!g) { std::printf("%s\n", why.c_str()); return 77; }
    const int n = 1 << 18; int bad = 0; std::mt19937 rng(3); std::vector<float> x(n), y(n), want(n); const Kernels& K = *kernels_by_name("scalar"); g->work(size_t(n) * 16); const int shader = g->shader(k_try_float, sizeof k_try_float); const Gpu::Block own = g->room(4);
    const char* name[] = {"divide", "root", "vsigmoid", "vsilu", "exact_exp", "sigmoid", "halves", "put_part"};
    for (uint32_t what = 0; what < 8; what++) {
        const bool any = what < 2 || what == 6; const int low = what < 2 ? 70 : 100, span = what < 2 ? 114 : 50;
        for (int i = 0; i < n; i++) { uint32_t u[2]; for (auto& v : u) v = (rng() & 0x807fffffu) | uint32_t(low + rng() % span) << 23; std::memcpy(&x[i], &u[0], 4); std::memcpy(&y[i], &u[1], 4); if (!any) x[i] = std::ldexp(float(int(rng() % 2000001) - 1000000), -int(rng() % 12) - (what == 7 ? 0 : 13)); }
        for (int i = 0; i < 64; i++) x[i] = i < 32 ? 0.0f : float(i - 32) * (i & 1 ? 1.0f : -1.0f);
        if (what < 2) for (int i = 64; i < 4096; i++) { x[i] = float(1 + rng() % 4096); y[i] = float(1 + rng() % 64); if (what) x[i] *= x[i]; }  // exact results and near them
        size_t bytes = size_t(n) * 4;
        if (what < 6) for (int i = 0; i < n; i++) want[i] = what == 0 ? x[i] / std::fabs(y[i]) : what == 1 ? std::sqrt(std::fabs(x[i])) : what == 4 ? float(std::exp(double(x[i]))) : what == 5 ? 1.0f / (1.0f + float(std::exp(-double(x[i])))) : x[i];
        if (what == 2) { std::fill(want.begin(), want.end(), 1.0f); K.sigmoid_mul(want.data(), x.data(), n); }
        if (what == 3) K.silu(want.data(), n);
        if (what == 6) for (int i = 0; i < n; i++) want[i] = half_to_float(float_to_half(std::fabs(x[i])));
        if (what == 7) {
            std::vector<float> a(n), sc(n / 32); std::vector<int8_t> q(n), qp(n); std::vector<int32_t> su(n / 16); K.quantize(x.data(), n, q.data(), qp.data(), sc.data(), su.data());
            bytes = Gpu::input_bytes(Fmt::K6, n); Gpu::put_input(Fmt::K6, n, {x.data(), q.data(), qp.data(), sc.data(), su.data()}, reinterpret_cast<uint8_t*>(want.data()));
        }
        std::memcpy(g->there(), x.data(), size_t(n) * 4); std::memcpy(g->there() + size_t(n) * 4, y.data(), size_t(n) * 4);
        const uint32_t push[4] = {0, uint32_t(n), uint32_t(2 * n), uint32_t(n)};
        g->begin(); g->up(0, size_t(n) * 8); g->then(); g->step(shader, {what}, own.arena, push, sizeof push, n / 64); g->then(); g->down(size_t(n) * 8, bytes); g->run();
        const uint8_t* got = g->back() + size_t(n) * 8; size_t off = 0, first = 0;
        for (size_t i = 0; i < bytes / 4; i++) { float a; std::memcpy(&a, got + i * 4, 4); if (std::memcmp(&a, &want[i], 4) && (what == 7 || std::fabs(want[i]) >= 0x1p-118f || std::fabs(a) >= 0x1p-118f || std::signbit(a) != std::signbit(want[i]))) { if (!off) first = i; off++; } }
        std::printf("%-10s %s\n", name[what], off ? "" : "same bits"); if (off) { float a; std::memcpy(&a, got + first * 4, 4); std::printf("  %zu of %zu differ, first %zu: %a %a gives %a instead of %a\n", off, bytes / 4, first, x[first], y[first], a, want[first]); bad++; }
    }
    return bad != 0;
}
