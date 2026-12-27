#include "kernels.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#if defined(__x86_64__) || defined(_M_X64)
#define MK_X86 1
#ifdef _MSC_VER
#include <intrin.h>
#else
#include <cpuid.h>
#endif
#endif

namespace mk {

extern const Kernels kScalar, kExact, kLikeCard;
#ifdef MK_X86
extern const Kernels kAvx2, kAvxVnni, kAvx512;

static void cpuid(unsigned leaf, unsigned sub, unsigned r[4]) {
#ifdef _MSC_VER
    __cpuidex((int*)r, (int)leaf, (int)sub);
#else
    if (!__get_cpuid_count(leaf, sub, r, r + 1, r + 2, r + 3)) r[0] = r[1] = r[2] = r[3] = 0;
#endif
}
static uint64_t xcr0() {
#ifdef _MSC_VER
    return _xgetbv(0);
#else
    unsigned a, d; __asm__ volatile("xgetbv" : "=a"(a), "=d"(d) : "c"(0)); return uint64_t(d) << 32 | a;
#endif
}
#endif

std::vector<const Kernels*> supported_kernels() {
    std::vector<const Kernels*> v;
#ifdef MK_X86
    unsigned a[4], b[4], c[4];
    cpuid(1, 0, a); cpuid(7, 0, b); cpuid(7, 1, c);
    auto bit = [](unsigned r, int i) { return (r >> i) & 1; };
    if (bit(a[2], 27)) {  // the OS saves extended registers
        uint64_t x = xcr0();
        bool ymm = (x & 6) == 6, zmm = (x & 0xE6) == 0xE6;
        bool avx2 = ymm && bit(a[2], 12) && bit(a[2], 29) && bit(b[1], 5);  // FMA, F16C, AVX2
        bool f512 = zmm && avx2 && bit(b[1], 16) && bit(b[1], 17) && bit(b[1], 30) && bit(b[1], 31) && bit(b[2], 1) && bit(b[2], 11);  // F DQ BW VL VBMI VNNI
        if (f512) v.push_back(&kAvx512);
        if (avx2 && bit(c[0], 4)) v.push_back(&kAvxVnni);
        if (avx2) v.push_back(&kAvx2);
    }
#endif
    v.push_back(&kScalar);
    return v;
}
CpuCrypto cpu_crypto() {
    CpuCrypto r;
#ifdef MK_X86
    unsigned a[4], b[4]; cpuid(1, 0, a); cpuid(7, 0, b); auto bit = [](unsigned r, int i) { return (r >> i) & 1; };
    r.aes = bit(a[2], 25) && bit(a[2], 1) && bit(a[2], 9);  // AES, PCLMULQDQ, SSSE3
    r.vaes = r.aes && bit(a[2], 27) && (xcr0() & 6) == 6 && bit(b[1], 5) && bit(b[2], 9);  // AVX2, VAES
#endif
    return r;
}
const Kernels* kernels_by_name(const char* n) {
    if (!std::strcmp(n, "exact")) return &kExact;
    if (!std::strcmp(n, "card")) return &kLikeCard;
    for (auto* k : supported_kernels()) if (!std::strcmp(k->name, n)) return k;
    return nullptr;
}
const Kernels& kernels() {
    static const Kernels* k = [] {
        if (const char* e = std::getenv("MK_ISA")) {
            if (auto* f = kernels_by_name(e)) return f;
            std::fprintf(stderr, "MK_ISA=%s is not available on this CPU, ignoring it\n", e);
        }
        return supported_kernels()[0];
    }();
    return *k;
}

}  // namespace mk
