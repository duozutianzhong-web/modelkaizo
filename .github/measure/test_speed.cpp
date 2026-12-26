// Whether the compiler has made fast code of the kernels.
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

// n bytes times one input after another, written so plainly that no compiler can spoil it.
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

struct Kind { std::string name; const Kernels* K; QMat m; Buffer data; std::vector<QInput> in; std::vector<double> best; };

int main() {
    std::mt19937 rng(7); const int nr = 32, nc = 512, counts[] = {1, 2, 3, 4, 8}, most = 8;
    static const char* const names[] = {"X3", "N4", "K5", "K6", "B8", "BF", "FF", "T6", "X2", "S4", "K2", "D3", "Y3"};
    const struct { uint32_t type; bool dense; } types[] = {{G_IQ3_XXS, false}, {G_IQ3_XXS, true}, {G_IQ3_S, true}, {G_IQ4_XS, false}, {G_Q5_K, false}, {G_Q6_K, false}, {G_Q8_0, false}, {G_IQ2_XS, false}, {G_Q4_0, false}, {G_Q2_K, false}, {G_BF16, false}};
    std::vector<float> x(size_t(most) * nc), out(size_t(most) * nr); for (auto& v : x) v = float(int(rng() % 2001) - 1000) / 500;
    std::vector<int8_t> q(x.size()), qp(x.size()); std::vector<float> sc(x.size() / 32); std::vector<int32_t> su(x.size() / 16); std::vector<QInput> in(most);
    for (int i = 0; i < most; i++) { kernels().quantize(&x[i * nc], nc, &q[i * nc], &qp[i * nc], &sc[i * nc / 32], &su[i * nc / 16]); in[i] = {&x[i * nc], &q[i * nc], &qp[i * nc], &sc[i * nc / 32], &su[i * nc / 16]}; }
    std::vector<std::unique_ptr<Kind>> all;
    for (auto* K : supported_kernels()) for (auto& t : types) {
        const FmtChoice ch = choose_format(t.type, t.dense); const Fmt f = K->native_books ? ch.fmt : expanded(ch.fmt); const std::string name = std::string(K->name) + " " + names[int(f)] + (f == Fmt::N4 ? " table " + std::to_string(ch.lut) : "");
        if (!std::strcmp(K->name, "scalar") || std::any_of(all.begin(), all.end(), [&](auto& k) { return k->name == name; })) continue;
        auto k = std::make_unique<Kind>(); k->name = name; k->K = K; k->m.fmt = f; k->m.lut = ch.lut; k->m.nr = nr; k->m.nc = nc; k->data.reset(qmat_bytes(f, nr, nc)); k->m.data = k->data.p; k->best.assign(std::size(counts), 1e30);
        for (size_t i = 0; i < k->data.n; i++) k->data.p[i] = uint8_t(f == Fmt::BF ? (i % 2 ? 0x3f : 0x80) : i * 37 % 64);
        all.push_back(std::move(k));
    }
    const std::vector<uint8_t> bytes(size_t(nr) * nc, 3); const uint8_t* volatile at = bytes.data(); volatile int sink = 0; double base = 1e30;
    const int rounds = 200;
    for (int round = 0; round < rounds; round++) {
        for (int i = 0; i < 8; i++) { const double t = now(); for (int j = 0; j < 8; j++) sink = sink + plain(at, bytes.size(), q.data()); base = std::min(base, (now() - t) / 8); }
        for (auto& k : all) for (size_t c = 0; c < std::size(counts); c++) { const double t = now(); for (int j = 0; j < 4; j++) k->K->matmul(k->m, in.data(), counts[c], out.data(), nr, 0, nr / kRows); k->best[c] = std::min(k->best[c], (now() - t) / 4); }
    }
    std::printf("plain: %.0f ns\n", base);
    for (auto& k : all) { std::printf("%-16s", k->name.c_str()); for (size_t c = 0; c < std::size(counts); c++) std::printf(" %6.2f", k->best[c] / (base * counts[c])); std::printf("\n"); }
}
