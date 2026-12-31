// Whether the compiler has made fast code of the kernels: each layout and instruction set against a loop so plain that no compiler can spoil it.
// Good code takes about half of what is allowed here. A kernel that calls its small functions instead of containing them takes several
// times as long, which no other test would notice. The best of many short runs counts, so that a busy computer does not matter.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <random>
#include <string>
#include <vector>

#include <immintrin.h>

#include "kernels.h"

using namespace mk;
#ifdef _MSC_VER
#define NOINLINE __declspec(noinline)
#else
#define NOINLINE __attribute__((noinline))
#endif
#if defined(__GNUC__) || defined(__clang__)
#define FOR_AVX2 __attribute__((target("avx2")))
#else
#define FOR_AVX2
#endif
static double now() { return std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

// n bytes times one input.
FOR_AVX2 NOINLINE static int plain(const uint8_t* w, size_t n, const int8_t* q) {
    const __m256i one = _mm256_set1_epi16(1); __m256i a = _mm256_setzero_si256(), b = a, c = a, d = a;
    for (size_t i = 0; i < n; i += 128) {
        const __m256i x = _mm256_loadu_si256((const __m256i*)(q + i / 128 % 4 * 32));
        a = _mm256_add_epi32(a, _mm256_madd_epi16(_mm256_maddubs_epi16(_mm256_loadu_si256((const __m256i*)(w + i)), x), one));
        b = _mm256_add_epi32(b, _mm256_madd_epi16(_mm256_maddubs_epi16(_mm256_loadu_si256((const __m256i*)(w + i + 32)), x), one));
        c = _mm256_add_epi32(c, _mm256_madd_epi16(_mm256_maddubs_epi16(_mm256_loadu_si256((const __m256i*)(w + i + 64)), x), one));
        d = _mm256_add_epi32(d, _mm256_madd_epi16(_mm256_maddubs_epi16(_mm256_loadu_si256((const __m256i*)(w + i + 96)), x), one));
    }
    alignas(32) int s[8]; _mm256_store_si256((__m256i*)s, _mm256_add_epi32(_mm256_add_epi32(a, b), _mm256_add_epi32(c, d)));
    return s[0] + s[1] + s[2] + s[3] + s[4] + s[5] + s[6] + s[7];
}

struct Kind { std::string name; const Kernels* K; QMat m; Buffer data; std::vector<double> best; };

int main() {
    std::mt19937 rng(7); const int nr = 32, nc = 512, counts[] = {1, 2, 3, 4, 8}, most = 8;
    static const char* const names[] = {"X3", "N4", "K5", "K6", "B8", "BF", "FF", "T6", "X2", "S4", "K2", "D3", "Y3", "R2", "R3", "R4", "Q4", "K4", "M4", "X1", "K3", "Y2", "P8", "H8"}; static_assert(std::size(names) == kFmts);
    std::vector<FmtChoice> kinds; for (uint32_t t : {G_IQ3_XXS, G_IQ4_XS, G_Q4_K, G_Q5_K, G_Q6_K, G_Q8_0, G_IQ2_XS, G_IQ2_XXS, G_Q4_0, G_MXFP4, G_Q2_K, G_BF16}) kinds.push_back(choose_format(t));
    kinds.insert(kinds.begin() + 1, {choose_format(G_IQ3_XXS, Dense::ALL), choose_format(G_IQ3_S, Dense::ALL), choose_format(G_Q3_K, Dense::ALL), choose_format(G_IQ2_S, Dense::ALL)}); for (Fmt f : {Fmt::R2, Fmt::R3, Fmt::R4}) kinds.push_back({f, 0});
    RingTable ring; for (int i = 0; i < 32; i++) ring.value[i] = int8_t(4 * i - 63); std::fill(ring.step, ring.step + 16, 1.f);
    std::vector<float> x(size_t(most) * nc), out(size_t(most) * nr); for (auto& v : x) v = float(int(rng() % 2001) - 1000) / 500;
    std::vector<int8_t> q(x.size()), qp(x.size()); std::vector<float> sc(x.size() / 32); std::vector<int32_t> su(x.size() / 16); std::vector<QInput> in(most);
    for (int i = 0; i < most; i++) { kernels().quantize(&x[i * nc], nc, &q[i * nc], &qp[i * nc], &sc[i * nc / 32], &su[i * nc / 16]); in[i] = {&x[i * nc], &q[i * nc], &qp[i * nc], &sc[i * nc / 32], &su[i * nc / 16]}; }
    std::vector<std::unique_ptr<Kind>> all;
    for (auto* K : supported_kernels()) for (auto& ch : kinds) {
        const Fmt f = ch.fmt; const std::string name = std::string(K->name) + " " + names[int(f)] + (f == Fmt::N4 ? " table " + std::to_string(ch.lut) : "");
        if (!std::strcmp(K->name, "scalar") || std::any_of(all.begin(), all.end(), [&](auto& k) { return k->name == name; })) continue;
        auto k = std::make_unique<Kind>(); k->name = name; k->K = K; k->m.fmt = f; k->m.lut = ch.lut; k->m.nr = nr; k->m.nc = nc; k->data.reset(qmat_bytes(f, nr, nc)); k->m.data = k->data.p; k->m.ring = &ring; k->best.assign(std::size(counts), 1e30);
        for (size_t i = 0; i < k->data.n; i++) k->data.p[i] = uint8_t(f == Fmt::BF ? (i % 2 ? 0x3f : 0x80) : i * 37 % 64);
        if (const auto L = group_layout(f, nc); f == Fmt::M4) for (int g = 0; g < nr / kRows; g++) std::memset(k->data.p + L.stride * g + L.scales, 120, L.d - L.scales);  // ordinary powers of two
        all.push_back(std::move(k));
    }
    if (all.empty()) { std::printf("no AVX2 here\n"); return 0; }
    const std::vector<uint8_t> bytes(size_t(nr) * nc, 3); const uint8_t* volatile at = bytes.data(); volatile int sink = 0; double base = 1e30;
    // What a product takes at most, for each input: a layout has to be unpacked once for all of them.
    const auto allowed = [](const Kind& k, int n) {
        const Fmt f = k.m.fmt; const double once = f == Fmt::BF ? 12 : two_bit_book(f) || f == Fmt::X3 || f == Fmt::D3 || f == Fmt::Y3 ? 7 : ring_layout(f) ? 3 : 2, each = f == Fmt::BF ? 3 : 2.2;
        return (once + each * n) / n * (std::strcmp(k.K->name, "avx512") ? 2 : 1.5) * (n > 4 ? 1.3 : 1);
    };
    const double start = now(); bool good = false;
    for (int round = 1; !good && (round <= 100 || now() - start < 5e9); round++) {  // longer only if something looks slow
        for (int i = 0; i < 8; i++) { const double t = now(); for (int j = 0; j < 8; j++) sink = sink + plain(at, bytes.size(), q.data()); base = std::min(base, (now() - t) / 8); }
        for (auto& k : all) for (size_t c = 0; c < std::size(counts); c++) { const double t = now(); for (int j = 0; j < 4; j++) k->K->matmul(k->m, in.data(), counts[c], out.data(), nr, 0, nr / kRows); k->best[c] = std::min(k->best[c], (now() - t) / 4); }
        good = round >= 100; for (auto& k : all) for (size_t c = 0; c < std::size(counts); c++) good = good && k->best[c] <= base * counts[c] * allowed(*k, counts[c]);
    }
    std::printf("times the plain loop (%.0f ns), for each of 1, 2, 3, 4 and 8 inputs; ! = more than allowed\n", base);
    for (auto& k : all) {
        std::printf("%-17s", k->name.c_str());
        for (size_t c = 0; c < std::size(counts); c++) { const double x = k->best[c] / (base * counts[c]); std::printf(" %6.2f%c", x, x > allowed(*k, counts[c]) ? '!' : ' '); }
        std::printf("\n");
    }
    std::printf(good ? "all passed\n" : "FAILED: the compiler has made slow code of a kernel\n"); return good ? 0 : 1;
}
