#include <wmmintrin.h>
#include <tmmintrin.h>
#define MK_CIPHERS kAesNi
#define MK_NAME "aes-ni"
namespace {
using V = __m128i; constexpr int kIn = 1;  // blocks in one register
inline V load(const void* p) { return _mm_loadu_si128((const __m128i*)p); }
inline void store(void* p, V v) { _mm_storeu_si128((__m128i*)p, v); }
inline V both(__m128i x) { return x; }
inline V join(__m128i a, __m128i) { return a; }
inline V exor(V a, V b) { return _mm_xor_si128(a, b); }
inline V enc(V a, V k) { return _mm_aesenc_si128(a, k); }
inline V enc_last(V a, V k) { return _mm_aesenclast_si128(a, k); }
inline V dec(V a, V k) { return _mm_aesdec_si128(a, k); }
inline V dec_last(V a, V k) { return _mm_aesdeclast_si128(a, k); }
}  // namespace
#include "crypt_x86.inl"
