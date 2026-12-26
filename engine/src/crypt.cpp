#include "crypt.h"

#include <algorithm>
#include <cstring>
#include <stdexcept>

#include "kernels.h"

#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#else
#include <cerrno>
#include <sys/random.h>
#endif

namespace mk {

void wipe(void* p, size_t n) { static void* (*volatile const set)(void*, int, size_t) = std::memset; set(p, 0, n); }
bool same(const void* a, const void* b, size_t n) { volatile uint8_t d = 0; for (size_t i = 0; i < n; i++) d = d | (((const uint8_t*)a)[i] ^ ((const uint8_t*)b)[i]); return !d; }
void random_bytes(void* p, size_t n) {
    for (auto* b = (uint8_t*)p; n;) {
#ifdef _WIN32
        const size_t k = std::min<size_t>(n, 1 << 20); if (BCryptGenRandom(nullptr, b, (ULONG)k, BCRYPT_USE_SYSTEM_PREFERRED_RNG)) throw std::runtime_error("the system gives no random numbers");
#else
        const ssize_t k = getrandom(b, n, 0); if (k < 0 && errno == EINTR) continue;
        if (k <= 0) throw std::runtime_error("the system gives no random numbers");
#endif
        b += k; n -= (size_t)k;
    }
}

// --- SHA-256 and what is made of it
static uint32_t turn(uint32_t x, int n) { return x >> n | x << (32 - n); }
static uint32_t be32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }
static void put32(uint8_t* p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = uint8_t(v >> (24 - 8 * i)); }
static uint64_t be64(const uint8_t* p) { return uint64_t(be32(p)) << 32 | be32(p + 4); }
static void put64(uint8_t* p, uint64_t v) { put32(p, uint32_t(v >> 32)); put32(p + 4, uint32_t(v)); }

void Sha256::block(const uint8_t* p) {
    static const uint32_t k[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
        0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
        0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
    uint32_t w[64], s[8]; for (int i = 0; i < 16; i++) w[i] = be32(p + 4 * i);
    for (int i = 16; i < 64; i++) w[i] = w[i - 16] + (turn(w[i - 15], 7) ^ turn(w[i - 15], 18) ^ w[i - 15] >> 3) + w[i - 7] + (turn(w[i - 2], 17) ^ turn(w[i - 2], 19) ^ w[i - 2] >> 10);
    std::copy_n(h_, 8, s);
    for (int i = 0; i < 64; i++) {
        const uint32_t a = s[7] + (turn(s[4], 6) ^ turn(s[4], 11) ^ turn(s[4], 25)) + ((s[4] & s[5]) ^ (~s[4] & s[6])) + k[i] + w[i], b = (turn(s[0], 2) ^ turn(s[0], 13) ^ turn(s[0], 22)) + ((s[0] & s[1]) ^ (s[0] & s[2]) ^ (s[1] & s[2]));
        for (int j = 7; j > 0; j--) s[j] = s[j - 1];
        s[4] += a; s[0] = a + b;
    }
    for (int i = 0; i < 8; i++) h_[i] += s[i];
}
void Sha256::add(const void* p, size_t n) {
    auto* b = (const uint8_t*)p;
    if (const size_t have = n_ % 64; have) { const size_t k = std::min(n, 64 - have); std::memcpy(rest_ + have, b, k); n_ += k; b += k; n -= k; if (n_ % 64) return; block(rest_); }
    for (n_ += n; n >= 64; b += 64, n -= 64) block(b);
    if (n) std::memcpy(rest_, b, n);
}
Hash Sha256::done() {
    const uint64_t bits = n_ * 8; const uint8_t one = 0x80, zero[64] = {}; uint8_t end[8]; put64(end, bits);
    add(&one, 1); add(zero, (120 - n_ % 64) % 64); add(end, 8); Hash r; for (int i = 0; i < 8; i++) put32(&r[4 * i], h_[i]);
    return r;
}
void Sha256::save(uint8_t* to) const { std::memset(to, 0, kState); std::memcpy(to, &n_, 8); std::memcpy(to + 8, h_, 32); std::memcpy(to + 40, rest_, n_ % 64); }
void Sha256::load(const uint8_t* from) { std::memcpy(&n_, from, 8); std::memcpy(h_, from + 8, 32); std::memcpy(rest_, from + 40, 64); }
std::string hex(const void* p, size_t n) { std::string r; for (size_t i = 0; i < n; i++) for (int s : {4, 0}) r += "0123456789abcdef"[((const uint8_t*)p)[i] >> s & 15]; return r; }

namespace {
struct Hmac {
    uint8_t pad[64] = {}; Sha256 in;
    Hmac(const void* key, size_t n) {
        if (n > 64) { Sha256 s; s.add(key, n); Hash h = s.done(); std::memcpy(pad, h.data(), 32); wipe(h.data(), 32); } else if (n) std::memcpy(pad, key, n);
        for (auto& b : pad) b ^= 0x36;
        in.add(pad, 64);
    }
    ~Hmac() { wipe(pad, sizeof pad); }
    Hash done() { Hash h = in.done(); for (auto& b : pad) b ^= 0x36 ^ 0x5c; Sha256 out; out.add(pad, 64); out.add(h.data(), 32); return out.done(); }
};
}  // namespace
Hash hmac(const void* key, size_t nk, const void* p, size_t n) { Hmac h(key, nk); h.in.add(p, n); return h.done(); }
void hkdf(const void* salt, size_t ns, const void* key, size_t nk, const std::string& info, void* out, size_t n) {
    if (n > 255 * 32) throw std::runtime_error("hkdf: too long");
    Hash k = hmac(salt, ns, key, nk), t{};
    for (size_t at = 0; at < n; at += 32) { Hmac h(k.data(), 32); if (at) h.in.add(t.data(), 32); h.in.add(info.data(), info.size()); const uint8_t i = uint8_t(at / 32 + 1); h.in.add(&i, 1); t = h.done(); std::memcpy((uint8_t*)out + at, t.data(), std::min<size_t>(32, n - at)); }
    wipe(k.data(), 32); wipe(t.data(), 32);
}
std::string owner_id(const Secret& s) { static const char what[] = "modelkaizo owner"; const Hash h = hmac(s.b, 32, what, sizeof what - 1); return hex(h.data(), 16); }
Secret chat_key(const Secret& s, const std::string& chat, const std::string& purpose) {  // the length keeps apart "a" + "bc" and "ab" + "c"
    static const char salt[] = "modelkaizo chat"; Secret r; hkdf(salt, sizeof salt - 1, s.b, 32, std::to_string(chat.size()) + ":" + chat + purpose, r.b, 32); return r;
}

// --- AES in plain C++: 4 blocks at once, bit by bit
// Number b holds bit b of all 64 bytes: byte r + 4 c of block k is at 16 k + 4 c + r.
namespace {
using W = uint64_t;
constexpr W every(uint64_t x) { return x * 0x0001000100010001ull; }
struct Planes { W q[8]; };

void across(uint64_t& x) {  // row i, column j of 8 x 8 bits becomes row j, column i
    uint64_t t = (x ^ x >> 7) & 0x00AA00AA00AA00AAull; x ^= t ^ t << 7; t = (x ^ x >> 14) & 0x0000CCCC0000CCCCull; x ^= t ^ t << 14; t = (x ^ x >> 28) & 0x00000000F0F0F0F0ull; x ^= t ^ t << 28;
}
Planes slice(const uint8_t* p) {
    Planes r{}; for (int i = 0; i < 8; i++) { uint64_t x = 0; for (int j = 0; j < 8; j++) x |= uint64_t(p[8 * i + j]) << 8 * j; across(x); for (int b = 0; b < 8; b++) r.q[b] |= (x >> 8 * b & 255) << 8 * i; } return r;
}
void unslice(const Planes& s, uint8_t* p) {
    for (int i = 0; i < 8; i++) { uint64_t x = 0; for (int b = 0; b < 8; b++) x |= (s.q[b] >> 8 * i & 255) << 8 * b; across(x); for (int j = 0; j < 8; j++) p[8 * i + j] = uint8_t(x >> 8 * j); }
}
// The S-box as the circuit of Boyar and Peralta ("A depth-16 circuit for the AES S-box", 2011).
void sub(Planes& s) {
    auto& q = s.q; const W x0 = q[7], x1 = q[6], x2 = q[5], x3 = q[4], x4 = q[3], x5 = q[2], x6 = q[1], x7 = q[0];
    const W y14 = x3 ^ x5, y13 = x0 ^ x6, y9 = x0 ^ x3, y8 = x0 ^ x5, t0 = x1 ^ x2, y1 = t0 ^ x7, y4 = y1 ^ x3, y12 = y13 ^ y14, y2 = y1 ^ x0, y5 = y1 ^ x6, y3 = y5 ^ y8, t1 = x4 ^ y12;
    const W y15 = t1 ^ x5, y20 = t1 ^ x1, y6 = y15 ^ x7, y10 = y15 ^ t0, y11 = y20 ^ y9, y7 = x7 ^ y11, y17 = y10 ^ y11, y19 = y10 ^ y8, y16 = t0 ^ y11, y21 = y13 ^ y16, y18 = x0 ^ y16;
    const W t2 = y12 & y15, t4 = (y3 & y6) ^ t2, t6 = (y4 & x7) ^ t2, t7 = y13 & y16, t9 = (y5 & y1) ^ t7, t11 = (y2 & y7) ^ t7, t12 = y9 & y11, t14 = (y14 & y17) ^ t12, t16 = (y8 & y10) ^ t12;
    const W t21 = t4 ^ t14 ^ y20, t22 = t6 ^ t16 ^ y19, t23 = t9 ^ t14 ^ y21, t24 = t11 ^ t16 ^ y18, t25 = t21 ^ t22, t26 = t21 & t23, t27 = t24 ^ t26, t29 = (t25 & t27) ^ t22, t33 = ((t22 ^ t26) & (t23 ^ t24)) ^ t24;
    const W t36 = t24 & (t27 ^ t33), t37 = t36 ^ t23 ^ t33, t40 = t25 ^ (t29 & (t27 ^ t36)), t41 = t40 ^ t37, t42 = t29 ^ t33, t43 = t29 ^ t40, t44 = t33 ^ t37, t45 = t42 ^ t41;
    const W z0 = t44 & y15, z1 = t37 & y6, z2 = t33 & x7, z3 = t43 & y16, z4 = t40 & y1, z5 = t29 & y7, z6 = t42 & y11, z7 = t45 & y17, z8 = t41 & y10;
    const W z9 = t44 & y12, z10 = t37 & y3, z11 = t33 & y4, z12 = t43 & y13, z13 = t40 & y5, z14 = t29 & y2, z15 = t42 & y9, z16 = t45 & y14, z17 = t41 & y8;
    const W t46 = z15 ^ z16, t48 = z5 ^ z13, t53 = z0 ^ z3, t57 = z2 ^ z12 ^ t53, t58 = z4 ^ t46, t59 = z3 ^ z6 ^ z7, t62 = z7 ^ z8 ^ t58, t63 = z9 ^ z10 ^ t58, t64 = z4 ^ t59, t65 = z14 ^ t57 ^ t62, t66 = z1 ^ t63, s3 = t53 ^ t66;
    q[7] = t59 ^ t63; q[6] = ~(t64 ^ s3); q[5] = ~(z16 ^ z17 ^ t64 ^ t65); q[4] = s3; q[3] = z2 ^ z5 ^ t66; q[2] = z10 ^ z11 ^ t65; q[1] = ~(z12 ^ t48 ^ t62); q[0] = ~(t48 ^ t46 ^ t57);
}
// S is an inversion followed by a sum of turned bits. Undoing the sum before S and again after it leaves the way back.
void unsum(Planes& s) { const Planes a = s; for (int i = 0; i < 8; i++) s.q[i] = a.q[(i + 2) % 8] ^ a.q[(i + 5) % 8] ^ a.q[(i + 7) % 8] ^ (0x05 >> i & 1 ? ~W(0) : 0); }
void unsub(Planes& s) { unsum(s); sub(s); unsum(s); }
void rows(Planes& s, bool back) {  // row r turns by r columns
    for (W& x : s.q) { W y = x & every(0x1111); for (int r = 1; r < 4; r++) { const int n = 4 * (back ? 4 - r : r); const W m = x & every(0x1111u << r); y |= (m >> n & every(0xFFFFu >> n)) | (m & every((1u << n) - 1)) << (16 - n); } x = y; }
}
W down(W x, int n) { return (x >> n & every(0x1111u * ((1u << (4 - n)) - 1))) | (x & every(0x1111u * ((1u << n) - 1))) << (4 - n); }  // what is n rows below
Planes twice(const Planes& a) { Planes r; for (int i = 0; i < 8; i++) r.q[i] = (i ? a.q[i - 1] : 0) ^ (0x1B >> i & 1 ? a.q[7] : 0); return r; }
void mix(Planes& s) { const Planes t = twice(s); for (int i = 0; i < 8; i++) { const W x = s.q[i], d = down(x, 1); s.q[i] = t.q[i] ^ down(t.q[i], 1) ^ d ^ down(x, 2) ^ down(x, 3); } }
void unmix(Planes& s) { Planes t; for (int i = 0; i < 8; i++) t.q[i] = s.q[i] ^ down(s.q[i], 2); t = twice(twice(t)); for (int i = 0; i < 8; i++) s.q[i] ^= t.q[i]; mix(s); }

struct Sliced { Planes k[15]; explicit Sliced(const uint8_t round[15][16]) { for (int r = 0; r < 15; r++) { uint8_t b[64]; for (int i = 0; i < 4; i++) std::memcpy(b + 16 * i, round[r], 16); k[r] = slice(b); wipe(b, 64); } } ~Sliced() { wipe(this, sizeof *this); } };
void add(Planes& s, const Planes& k) { for (int i = 0; i < 8; i++) s.q[i] ^= k.q[i]; }
void four(const Sliced& k, bool back, uint8_t* b) {
    Planes s = slice(b); add(s, k.k[back ? 14 : 0]);
    for (int r = 1; r < 15; r++) { if (back) { unsub(s); rows(s, true); if (r < 14) unmix(s); add(s, k.k[14 - r]); } else { sub(s); rows(s, false); if (r < 14) mix(s); add(s, k.k[r]); } }
    unslice(s, b);
}
void plain_ctr(const AesKey& key, uint8_t counter[16], const uint8_t* in, uint8_t* out, size_t n) {
    const Sliced k(key.round); uint32_t c = be32(counter + 12); uint8_t b[64];
    for (; n; ) { const size_t m = std::min<size_t>(n, 4); for (int i = 0; i < 4; i++) { std::memcpy(b + 16 * i, counter, 12); put32(b + 16 * i + 12, c + i); } four(k, false, b); for (size_t i = 0; i < 16 * m; i++) out[i] = in[i] ^ b[i]; c += (uint32_t)m; n -= m; in += 16 * m; out += 16 * m; }
    put32(counter + 12, c); wipe(b, 64);
}
void next(uint8_t t[16]) { unsigned over = 0; for (int i = 0; i < 16; i++) { over |= unsigned(t[i]) << 1; t[i] = uint8_t(over); over >>= 8; } t[0] ^= uint8_t(0x87 & (0 - over)); }  // the tweak of the next block
void plain_xts(const AesKey& key, bool back, uint8_t tweak[16], const uint8_t* in, uint8_t* out, size_t n) {
    const Sliced k(back ? key.turned : key.round); uint8_t b[64] = {}, t[64];
    for (; n; ) {
        const size_t m = std::min<size_t>(n, 4);
        for (size_t i = 0; i < m; i++) { std::memcpy(t + 16 * i, tweak, 16); next(tweak); }
        for (size_t i = 0; i < 16 * m; i++) b[i] = in[i] ^ t[i];
        four(k, back, b); for (size_t i = 0; i < 16 * m; i++) out[i] = b[i] ^ t[i];
        n -= m; in += 16 * m; out += 16 * m;
    }
    wipe(b, 64); wipe(t, 64);
}

// The product of polynomials over bits, from ordinary products of every fourth bit, whose sums cannot reach the next one that counts.
uint64_t low(uint64_t x, uint64_t y) {
    constexpr uint64_t m = 0x1111111111111111ull; uint64_t r = 0;
    for (int i = 0; i < 4; i++) { uint64_t s = 0; for (int j = 0; j < 4; j++) s ^= (x & m << j) * (y & m << ((i - j) & 3)); r |= s & m << i; }
    return r;
}
uint64_t mirror(uint64_t x) {
    x = (x & 0x5555555555555555ull) << 1 | (x >> 1 & 0x5555555555555555ull); x = (x & 0x3333333333333333ull) << 2 | (x >> 2 & 0x3333333333333333ull); x = (x & 0x0F0F0F0F0F0F0F0Full) << 4 | (x >> 4 & 0x0F0F0F0F0F0F0F0Full);
    x = (x & 0x00FF00FF00FF00FFull) << 8 | (x >> 8 & 0x00FF00FF00FF00FFull); x = (x & 0x0000FFFF0000FFFFull) << 16 | (x >> 16 & 0x0000FFFF0000FFFFull); return x << 32 | x >> 32;
}
void times(uint64_t x[2], const uint64_t h[2]) {
    uint64_t z[4] = {}; auto put = [&](int at, uint64_t a, uint64_t b) { z[at] ^= low(a, b); z[at + 1] ^= mirror(low(mirror(a), mirror(b))) >> 1; };
    put(0, x[0], h[0]); put(2, x[1], h[1]); put(1, x[0], h[1]); put(1, x[1], h[0]);
    for (int i = 3; i >= 0; i--) z[i] = z[i] << 1 | (i ? z[i - 1] >> 63 : 0);  // the first bit is the highest one, so the product is one place too low
    for (int i = 0; i < 2; i++) { z[i + 2] ^= z[i] ^ z[i] >> 1 ^ z[i] >> 2 ^ z[i] >> 7; z[i + 1] ^= z[i] << 63 ^ z[i] << 62 ^ z[i] << 57; }
    x[0] = z[2]; x[1] = z[3];
}
void plain_ghash(const GhashKey& h, uint64_t x[2], const uint8_t* p, size_t n) { for (; n; p += 16, n--) { x[1] ^= be64(p); x[0] ^= be64(p + 8); times(x, h.power[0]); } }
const Ciphers kPlain = {"plain", plain_ctr, plain_ghash, plain_xts};
}  // namespace

AesKey::AesKey(const uint8_t key[32]) {
    uint8_t w[60][4]; std::memcpy(w, key, 32);
    for (int i = 8, r = 1; i < 60; i++) {
        uint8_t b[64] = {}; std::memcpy(b, w[i - 1], 4);
        if (i % 4 == 0) { Planes s = slice(b); sub(s); unslice(s, b); }
        if (i % 8 == 0) { const uint8_t f = b[0]; b[0] = uint8_t(b[1] ^ r); b[1] = b[2]; b[2] = b[3]; b[3] = f; r *= 2; }
        for (int j = 0; j < 4; j++) w[i][j] = w[i - 8][j] ^ b[j];
        wipe(b, 4);
    }
    std::memcpy(round, w, 240); std::memcpy(turned, w, 240); wipe(w, sizeof w);
    for (int r = 1; r < 14; r++) { uint8_t b[64] = {}; std::memcpy(b, round[r], 16); Planes s = slice(b); unmix(s); unslice(s, b); std::memcpy(turned[r], b, 16); wipe(b, 16); }
}

#if defined(__x86_64__) || defined(_M_X64)
extern const Ciphers kAesNi, kVaes;
#endif
std::vector<const Ciphers*> supported_ciphers() {
    std::vector<const Ciphers*> v;
#if defined(__x86_64__) || defined(_M_X64)
    const CpuCrypto c = cpu_crypto(); if (c.vaes) v.push_back(&kVaes);
    if (c.aes) v.push_back(&kAesNi);
#endif
    v.push_back(&kPlain); return v;
}
const Ciphers& ciphers() { static const Ciphers& c = *supported_ciphers()[0]; return c; }

// --- GCM
Gcm::Gcm(const Secret& key, const Ciphers& c) : c_(c), k_(key.b) {
    uint8_t zero[16] = {}, h[16] = {}; c_.ctr(k_, zero, h, h, 1); auto& p = h_.power; p[0][1] = be64(h); p[0][0] = be64(h + 8); wipe(h, 16);
    for (int i = 1; i < 8; i++) { std::copy_n(p[i - 1], 2, p[i]); times(p[i], p[0]); }
}
void Gcm::crypt(const uint8_t nonce[kNonce], const uint8_t* in, size_t n, uint8_t* out) const {
    uint8_t c[16] = {}, b[16] = {}; std::memcpy(c, nonce, kNonce); c[15] = 2; const size_t whole = n / 16; c_.ctr(k_, c, in, out, whole);
    if (const size_t r = n % 16; r) { std::memcpy(b, in + 16 * whole, r); c_.ctr(k_, c, b, b, 1); std::memcpy(out + 16 * whole, b, r); wipe(b, 16); }
}
void Gcm::tag(const uint8_t nonce[kNonce], const void* with, size_t nw, const uint8_t* s, size_t n, uint8_t out[kTag]) const {
    uint64_t x[2] = {}; uint8_t b[16]; auto put = [&](const uint8_t* p, size_t k) { c_.ghash(h_, x, p, k / 16); if (k % 16) { std::memset(b, 0, 16); std::memcpy(b, p + k / 16 * 16, k % 16); c_.ghash(h_, x, b, 1); } };
    put((const uint8_t*)with, nw); put(s, n); put64(b, uint64_t(nw) * 8); put64(b + 8, uint64_t(n) * 8); put(b, 16);
    uint8_t c[16] = {}; std::memcpy(c, nonce, kNonce); c[15] = 1; put64(b, x[1]); put64(b + 8, x[0]); c_.ctr(k_, c, b, out, 1);
}
void Gcm::seal(const uint8_t nonce[kNonce], const void* with, size_t nw, const void* in, size_t n, void* out, uint8_t t[kTag]) const { crypt(nonce, (const uint8_t*)in, n, (uint8_t*)out); tag(nonce, with, nw, (const uint8_t*)out, n, t); }
bool Gcm::open(const uint8_t nonce[kNonce], const void* with, size_t nw, const void* in, size_t n, void* out, const uint8_t t[kTag]) const {
    uint8_t is[kTag]; tag(nonce, with, nw, (const uint8_t*)in, n, is); if (!same(is, t, kTag)) { if (n) std::memset(out, 0, n); return false; }
    crypt(nonce, (const uint8_t*)in, n, (uint8_t*)out); return true;
}

// --- XTS
Xts::Xts(const Secret& data, const Secret& tweak, const Ciphers& c) : c_(c), k_(data.b), tweak_(tweak.b) {}
void Xts::run(bool back, uint64_t unit, const uint8_t* in, uint8_t* out, size_t n) const {
    if (n < 16) throw std::runtime_error("xts: too short");
    uint8_t c[16] = {}, t[16] = {}; for (int i = 0; i < 8; i++) c[i] = uint8_t(unit >> 8 * i);
    c_.ctr(tweak_, c, t, t, 1);
    const size_t rest = n % 16, whole = n / 16 - (rest != 0); c_.xts(k_, back, t, in, out, whole); if (!rest) return;
    // The last whole block lends its end to the rest. On the way back their tweaks come in the other order.
    in += 16 * whole; out += 16 * whole; uint8_t a[16], b[16], after[16]; std::memcpy(after, t, 16); next(after); std::memcpy(b, in + 16, rest);
    c_.xts(k_, back, back ? after : t, in, a, 1); std::memcpy(b + rest, a + rest, 16 - rest); std::memcpy(out + 16, a, rest);
    c_.xts(k_, back, t, b, out, 1); wipe(a, 16); wipe(b, 16);
}

}  // namespace mk
