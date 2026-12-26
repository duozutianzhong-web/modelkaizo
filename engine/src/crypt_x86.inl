// AES and the hash of GCM with the instructions made for them, eight registers under way at a time.
#include <cstring>

#include "crypt.h"

namespace mk {
namespace {
inline __m128i load1(const void* p) { return _mm_loadu_si128((const __m128i*)p); }
inline void store1(void* p, __m128i v) { _mm_storeu_si128((__m128i*)p, v); }
template <int N, bool kBack> inline void rounds(V* s, const AesKey& k) {
    auto key = [&](int r) { return both(load1(kBack ? k.turned[14 - r] : k.round[r])); };
    V x = key(0); for (int i = 0; i < N; i++) s[i] = exor(s[i], x);
    for (int r = 1; r < 14; r++) { x = key(r); for (int i = 0; i < N; i++) s[i] = kBack ? dec(s[i], x) : enc(s[i], x); }
    x = key(14); for (int i = 0; i < N; i++) s[i] = kBack ? dec_last(s[i], x) : enc_last(s[i], x);
}
template <bool kBack> inline __m128i one(__m128i s, const AesKey& k) {
    auto key = [&](int r) { return load1(kBack ? k.turned[14 - r] : k.round[r]); }; s = _mm_xor_si128(s, key(0));
    for (int r = 1; r < 14; r++) s = kBack ? _mm_aesdec_si128(s, key(r)) : _mm_aesenc_si128(s, key(r));
    return kBack ? _mm_aesdeclast_si128(s, key(14)) : _mm_aesenclast_si128(s, key(14));
}

struct Counter {  // its last 4 bytes in the order of this processor
    __m128i c;
    static __m128i turn(__m128i x) { return _mm_shuffle_epi8(x, _mm_setr_epi8(0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 15, 14, 13, 12)); }
    __m128i next() { const __m128i r = turn(c); c = _mm_add_epi32(c, _mm_set_epi32(1, 0, 0, 0)); return r; }
};
struct Tweak {
    __m128i c;
    __m128i next() { const __m128i r = c; c = _mm_xor_si128(_mm_slli_epi64(c, 1), _mm_and_si128(_mm_shuffle_epi32(_mm_srai_epi32(c, 31), 0x13), _mm_set_epi32(0, 1, 0, 0x87))); return r; }
};
template <class T> inline V some(T& t) { const __m128i a = t.next(); if (kIn == 1) return join(a, a); return join(a, t.next()); }

template <int N> inline void ctr_step(const AesKey& k, Counter& c, const uint8_t*& in, uint8_t*& out, size_t& n) {
    for (; n >= N * kIn; n -= N * kIn, in += sizeof(V) * N, out += sizeof(V) * N) { V s[N]; for (V& x : s) x = some(c); rounds<N, false>(s, k); for (int i = 0; i < N; i++) store(out + sizeof(V) * i, exor(s[i], load(in + sizeof(V) * i))); }
}
void ctr(const AesKey& k, uint8_t counter[16], const uint8_t* in, uint8_t* out, size_t n) {
    Counter c{Counter::turn(load1(counter))}; ctr_step<8>(k, c, in, out, n); ctr_step<1>(k, c, in, out, n);
    if (n) store1(out, _mm_xor_si128(one<false>(c.next(), k), load1(in)));
    store1(counter, Counter::turn(c.c));
}

template <int N, bool kBack> inline void xts_step(const AesKey& k, Tweak& t, const uint8_t*& in, uint8_t*& out, size_t& n) {
    for (; n >= N * kIn; n -= N * kIn, in += sizeof(V) * N, out += sizeof(V) * N) {
        V s[N], w[N]; for (int i = 0; i < N; i++) { w[i] = some(t); s[i] = exor(load(in + sizeof(V) * i), w[i]); }
        rounds<N, kBack>(s, k); for (int i = 0; i < N; i++) store(out + sizeof(V) * i, exor(s[i], w[i]));
    }
}
template <bool kBack> void xts_way(const AesKey& k, uint8_t tweak[16], const uint8_t* in, uint8_t* out, size_t n) {
    Tweak t{load1(tweak)}; xts_step<8, kBack>(k, t, in, out, n); xts_step<2, kBack>(k, t, in, out, n); xts_step<1, kBack>(k, t, in, out, n);
    if (n) { const __m128i w = t.next(); store1(out, _mm_xor_si128(one<kBack>(_mm_xor_si128(load1(in), w), k), w)); }
    store1(tweak, t.c);
}
void xts(const AesKey& k, bool back, uint8_t tweak[16], const uint8_t* in, uint8_t* out, size_t n) { back ? xts_way<true>(k, tweak, in, out, n) : xts_way<false>(k, tweak, in, out, n); }

// Up to eight products are added up before they are brought back to 128 bits.
void ghash(const GhashKey& h, uint64_t x[2], const uint8_t* p, size_t n) {
    const __m128i turned = _mm_setr_epi8(15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0); __m128i s = load1(x);
    while (n) {
        const size_t m = n < 8 ? n : 8; __m128i lo = _mm_setzero_si128(), mid = lo, hi = lo;
        for (size_t i = 0; i < m; i++, p += 16) {
            __m128i b = _mm_shuffle_epi8(load1(p), turned); if (!i) b = _mm_xor_si128(b, s);
            const __m128i k = load1(h.power[m - 1 - i]); lo = _mm_xor_si128(lo, _mm_clmulepi64_si128(b, k, 0x00)); hi = _mm_xor_si128(hi, _mm_clmulepi64_si128(b, k, 0x11));
            mid = _mm_xor_si128(mid, _mm_xor_si128(_mm_clmulepi64_si128(b, k, 0x01), _mm_clmulepi64_si128(b, k, 0x10)));
        }
        lo = _mm_xor_si128(lo, _mm_slli_si128(mid, 8)); hi = _mm_xor_si128(hi, _mm_srli_si128(mid, 8)); n -= m;
        uint64_t z[4]; store1(z, lo); store1(z + 2, hi); for (int i = 3; i >= 0; i--) z[i] = z[i] << 1 | (i ? z[i - 1] >> 63 : 0);  // as in crypt.cpp
        for (int i = 0; i < 2; i++) { z[i + 2] ^= z[i] ^ z[i] >> 1 ^ z[i] >> 2 ^ z[i] >> 7; z[i + 1] ^= z[i] << 63 ^ z[i] << 62 ^ z[i] << 57; }
        s = load1(z + 2);
    }
    store1(x, s);
}
}  // namespace
extern const Ciphers MK_CIPHERS;
const Ciphers MK_CIPHERS = {MK_NAME, ctr, ghash, xts};
}  // namespace mk
