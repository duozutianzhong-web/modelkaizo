#include <immintrin.h>
#define MK_CIPHERS kVaes
#define MK_NAME "vaes"
namespace {
using V = __m256i; constexpr int kIn = 2;  // blocks in one register
inline V load(const void* p) { return _mm256_loadu_si256((const __m256i*)p); }
inline void store(void* p, V v) { _mm256_storeu_si256((__m256i*)p, v); }
inline V both(__m128i x) { return _mm256_broadcastsi128_si256(x); }
inline V join(__m128i a, __m128i b) { return _mm256_inserti128_si256(_mm256_castsi128_si256(a), b, 1); }
inline V exor(V a, V b) { return _mm256_xor_si256(a, b); }
inline V enc(V a, V k) { return _mm256_aesenc_epi128(a, k); }
inline V enc_last(V a, V k) { return _mm256_aesenclast_epi128(a, k); }
inline V dec(V a, V k) { return _mm256_aesdec_epi128(a, k); }
inline V dec_last(V a, V k) { return _mm256_aesdeclast_epi128(a, k); }
}  // namespace
#include "crypt_x86.inl"
