// The cryptography against published values, and every way it can run on this processor against the plain one.
#include <cstdio>
#include <cstring>
#include <random>
#include <stdexcept>
#include <vector>

#include "crypt.h"
#include "platform.h"

using namespace mk;
using Bytes = std::vector<uint8_t>;
static int bad = 0;
static void check(bool ok, const std::string& what) { std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str()); bad += !ok; }
static Bytes bytes(const std::string& s) { Bytes r; for (size_t i = 0; i + 1 < s.size(); i += 2) r.push_back((uint8_t)std::stoi(s.substr(i, 2), nullptr, 16)); return r; }
static std::string hex(const Bytes& b) { return mk::hex(b.data(), b.size()); }
static std::string sha(const std::string& s, size_t piece = SIZE_MAX) { Sha256 h; for (size_t i = 0; i < s.size(); i += std::min(piece, s.size() - i)) h.add(&s[i], std::min(piece, s.size() - i)); const Hash r = h.done(); return mk::hex(r.data(), 32); }
static std::string mac(const Bytes& k, const Bytes& p) { const Hash r = hmac(k.data(), k.size(), p.data(), p.size()); return mk::hex(r.data(), 32); }
static Bytes text(const char* s) { return Bytes(s, s + std::strlen(s)); }
static std::string derived(const std::string& key, const std::string& salt, const std::string& info, size_t n) { const Bytes k = bytes(key), s = bytes(salt), i = bytes(info); Bytes o(n); hkdf(s.data(), s.size(), k.data(), k.size(), std::string(i.begin(), i.end()), o.data(), n); return hex(o); }
static Secret secret(const Bytes& b) { Secret s; std::memcpy(s.b, b.data(), 32); return s; }
static Bytes count(size_t from, size_t n) { Bytes r(n); for (size_t i = 0; i < n; i++) r[i] = uint8_t(from + i); return r; }

static void hashes() {
    check(sha("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855" && sha("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "SHA-256, FIPS 180-4: short texts");
    check(sha("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") == "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1", "SHA-256: two blocks");
    const std::string a(1000000, 'a'); bool ok = true; for (size_t n : {size_t(1), size_t(63), size_t(64), size_t(65), size_t(4096), a.size()}) ok &= sha(a, n) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0";
    check(ok, "SHA-256: a million letters in pieces of any size");
    check(mac(Bytes(20, 0x0b), text("Hi There")) == "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7" && mac(text("Jefe"), text("what do ya want for nothing?")) == "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843" &&
          mac(Bytes(131, 0xaa), text("Test Using Larger Than Block-Size Key - Hash Key First")) == "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54", "HMAC, RFC 4231");
    std::string ikm; for (int i = 0; i < 22; i++) ikm += "0b";
    check(derived(ikm, "000102030405060708090a0b0c", "f0f1f2f3f4f5f6f7f8f9", 42) == "3cb25f25faacd57a90434f64d0362f2a2d2d0a90cf1a5a4c5db02d56ecc4c5bf34007208d5b887185865", "HKDF, RFC 5869: case 1");
    check(derived(hex(count(0, 80)), hex(count(0x60, 80)), hex(count(0xb0, 80)), 82) == "b11e398dc80327a1c8e7f78c596a49344f012eda2d4efad8a050cc4c19afa97c59045a99cac7827271cb41c65e590e09da3275600c2f09b8367793a9aca3db71cc30c58179ec3e87c14c01d5c1f3434f1d87", "HKDF: case 2");
    check(derived(ikm, "", "", 42) == "8da4e775a563c18f715f802a063c5a31b8a11f5c5ee1879ec3454e5f3c738d2d9d201395faa4b61a96c8", "HKDF: case 3");
}
static void published(const Ciphers& c) {
    const std::string name = std::string(c.name) + ": ";
    { const Bytes k = count(0, 32), p = bytes("00112233445566778899aabbccddeeff"), want = bytes("8ea2b7ca516745bfeafc49904b496089"); const AesKey key(k.data()); uint8_t zero[16] = {}, x[16], n[16]; std::memcpy(n, p.data(), 16); c.ctr(key, n, zero, x, 1); check(!std::memcmp(x, want.data(), 16), name + "AES-256, FIPS 197 C.3"); }
    { const Bytes k = bytes("603deb1015ca71be2b73aef0857d77811f352c073b6108d72d9810a30914dff4"), p = bytes("6bc1bee22e409f96e93d7e117393172aae2d8a571e03ac9c9eb76fac45af8e5130c81c46a35ce411e5fbc1191a0a52eff69f2445df4f9b17ad2b417be66c3710");
      const AesKey key(k.data()); Bytes n = count(0xf0, 16), o(64); c.ctr(key, n.data(), p.data(), o.data(), 4);
      check(hex(o) == "601ec313775789a5b7a7f504bbf3d228f443e3ca4d62b59aca84e990cacaf5c52b0930daa23de94ce87017ba2d84988ddfc9c58db67aada613c2dd08457941a6", name + "AES-256-CTR, SP 800-38A F.5.5"); }
    // The cases 13 to 16 of McGrew and Viega, which NIST took over.
    struct Case { const char *key, *nonce, *with, *in, *out, *tag; }; const char* const k = "feffe9928665731c6d6a8f9467308308feffe9928665731c6d6a8f9467308308";
    const std::string zero(64, '0'), p = "d9313225f88406e5a55909c5aff5269a86a7a9531534f7da2e4c303d8a318a721c3c0c95956809532fcf0e2449a6b525b16aedf5aa0de657ba637b391aafd255", s = "522dc1f099567d07f47f37a32a84427d643a8cdcbfe5c0c97598a2bd2555d1aa8cb08e48590dbb3da7b08b1056828838c5f61e6393ba7a0abcc9f662898015ad";
    const std::string p60 = p.substr(0, 120), s60 = s.substr(0, 120);
    const Case cases[] = {{zero.c_str(), "000000000000000000000000", "", "", "", "530f8afbc74536b9a963b4f1c4cb738b"}, {zero.c_str(), "000000000000000000000000", "", "00000000000000000000000000000000", "cea7403d4d606b6e074ec5d3baf39d18", "d0d1c8a799996bf0265b98b5d48ab919"},
                          {k, "cafebabefacedbaddecaf888", "", p.c_str(), s.c_str(), "b094dac5d93471bdec1a502270e3cc6c"}, {k, "cafebabefacedbaddecaf888", "feedfacedeadbeeffeedfacedeadbeefabaddad2", p60.c_str(), s60.c_str(), "76fc6ece0f4e1768cddf8853bb2d551b"}};
    bool ok = true, back = true, refused = true;
    for (const Case& x : cases) {
        const Gcm g(secret(bytes(x.key)), c); const Bytes n = bytes(x.nonce), w = bytes(x.with), in = bytes(x.in); Bytes o(in.size()), b(in.size()), t(16); g.seal(n.data(), w.data(), w.size(), in.data(), in.size(), o.data(), t.data());
        ok &= hex(o) == x.out && hex(t) == x.tag; back &= g.open(n.data(), w.data(), w.size(), o.data(), o.size(), b.data(), t.data()) && b == in;
        for (int i = 0; i < 128; i++) { Bytes no = t; no[i / 8] ^= 1 << i % 8; b = in; refused &= !g.open(n.data(), w.data(), w.size(), o.data(), o.size(), b.data(), no.data()) && b == Bytes(in.size()); }
        for (size_t i = 0; i < o.size(); i++) { Bytes no = o; no[i] ^= 0x10; refused &= !g.open(n.data(), w.data(), w.size(), no.data(), no.size(), b.data(), t.data()); }
        for (size_t i = 0; i < w.size(); i++) { Bytes no = w; no[i] ^= 1; refused &= !g.open(n.data(), no.data(), no.size(), o.data(), o.size(), b.data(), t.data()); }
    }
    check(ok, name + "AES-256-GCM, cases 13 to 16"); check(back, name + "and back"); check(refused, name + "any changed bit is noticed, and nothing comes out");
    // Vector 10 of IEEE 1619: 512 bytes, the hash instead of all of them. The standard has units that do not end with a block only for the shorter key, so these come from OpenSSL.
    const Bytes both = bytes("27182818284590452353602874713526624977572470936999595749669676273141592653589793238462643383279502884197169399375105820974944592"); const Xts x(secret(both), secret(Bytes(both.begin() + 32, both.end())), c);
    Bytes in = count(0, 512), o(512), b(512); x.seal(0xff, in.data(), o.data(), 512); x.open(0xff, o.data(), b.data(), 512);
    check(hex(o).substr(0, 64) == "1c3b3a102f770386e4836c99e370cf9bea00803f5e482357a4ae12d414a3e63b" && sha(std::string(o.begin(), o.end())) == "e97e974fa393af794f7a4684395814cf820de60a01eaec677d87b452e316b364" && b == in, name + "AES-256-XTS, IEEE 1619 vector 10");
    Bytes q(164), r(17); x.seal(5, in.data(), q.data(), 164); x.seal(5, in.data(), r.data(), 17); check(hex(r) == "466e14449eefe939da4b195e75e06c70ae" && sha(std::string(q.begin(), q.end())) == "45f7e33dfd6da65f6e385008740a941a6f4da0d27593145f19acac9a72124612", name + "AES-256-XTS, units of any length");
}
static void equal(const Ciphers& c, const Ciphers& plain) {
    std::mt19937_64 rng(7); auto some = [&](size_t n) { Bytes r(n); for (auto& b : r) b = (uint8_t)rng(); return r; }; bool ctr = true, gcm = true, xts = true, place = true;
    for (int i = 0; i < 400; i++) {
        const Secret k = secret(some(32)), k2 = secret(some(32)); const size_t n = i < 300 ? i : rng() % 5000, nw = rng() % 70; const Bytes in = some(n), w = some(nw), no = some(12); Bytes a(n), b(n), ta(16), tb(16), z(n);
        const Gcm g(k, c), h(k, plain); g.seal(no.data(), w.data(), nw, in.data(), n, a.data(), ta.data()); h.seal(no.data(), w.data(), nw, in.data(), n, b.data(), tb.data()); gcm &= a == b && ta == tb;
        z = in; g.seal(no.data(), w.data(), nw, z.data(), n, z.data(), ta.data()); place &= z == a && g.open(no.data(), w.data(), nw, z.data(), n, z.data(), ta.data()) && z == in;
        { const AesKey key(k.b); Bytes n1 = some(16); std::memset(&n1[12], 0xff, 3); Bytes n2 = n1, x(n / 16 * 16), y = x; c.ctr(key, n1.data(), in.data(), x.data(), n / 16); plain.ctr(key, n2.data(), in.data(), y.data(), n / 16); ctr &= x == y && n1 == n2; }  // the counter runs over
        if (n < 16) continue;
        const uint64_t unit = rng(); const Xts s(k, k2, c), t(k, k2, plain); s.seal(unit, in.data(), a.data(), n); t.seal(unit, in.data(), b.data(), n); s.open(unit, b.data(), z.data(), n); xts &= a == b && z == in; t.open(unit, a.data(), z.data(), n); xts &= z == in;
        z = in; s.seal(unit, z.data(), z.data(), n); place &= z == a; s.open(unit, z.data(), z.data(), n); place &= z == in;
    }
    const std::string name = std::string(c.name) + ": "; check(ctr, name + "counters as the plain way"); check(gcm, name + "GCM as the plain way"); check(xts, name + "XTS as the plain way, there and back"); check(place, name + "in place");
}
static void speed(const Ciphers& c) {
    const Secret k = secret(count(1, 32)), k2 = secret(count(2, 32)); const Xts x(k, k2, c); const Gcm g(k, c); Bytes b(1 << 20); uint8_t n[12] = {}, t[16]; double s[3]; const int turns = c.name[0] == 'p' ? 4 : 200;
    double t0 = now_s(); for (int i = 0; i < turns; i++) for (size_t o = 0; o < b.size(); o += 4096) x.seal(o, &b[o], &b[o], 4096);
    s[0] = now_s() - t0; t0 = now_s(); for (int i = 0; i < turns; i++) for (size_t o = 0; o < b.size(); o += 4096) x.open(o, &b[o], &b[o], 4096);
    s[1] = now_s() - t0; t0 = now_s(); for (int i = 0; i < turns; i++) g.seal(n, "", 0, b.data(), b.size(), b.data(), t);
    s[2] = now_s() - t0; for (double& v : s) v = turns * (double)b.size() / v / 1e9;
    std::printf("     %s: XTS %.2f GB/s there, %.2f back; GCM %.2f\n", c.name, s[0], s[1], s[2]);
}

int main() {
    hashes(); const auto all = supported_ciphers(); check(&ciphers() == all[0], std::string("the fastest one is used: ") + all[0]->name);
    for (auto* c : all) { published(*c); if (c != all.back()) equal(*c, *all.back()); }
    for (auto* c : all) speed(*c);
    const Secret a = secret(count(1, 32)), b = secret(count(2, 32)); const auto key = [](const Secret& s, const char* chat, const char* what) { const Secret k = chat_key(s, chat, what); return mk::hex(k.b, 32); };
    check(owner_id(a).size() == 32 && owner_id(a) == owner_id(a) && owner_id(a) != owner_id(b), "every secret has its own name");
    check(key(a, "1", "x") == key(a, "1", "x") && key(a, "1", "x") != key(b, "1", "x") && key(a, "1", "x") != key(a, "2", "x") && key(a, "1", "x") != key(a, "1", "y") && key(a, "ab", "c") != key(a, "a", "bc"), "every use has its own key");
    uint8_t r[64] = {}, s[64] = {}, none[64] = {}; random_bytes(r, 64); random_bytes(s, 64); check(!same(r, s, 64) && !same(r, none, 64) && same(r, r, 64), "random numbers"); wipe(r, 64); check(same(r, none, 64), "wiping");
    try { hkdf("", 0, "", 0, "", nullptr, 9000); check(false, "HKDF has a limit"); } catch (const std::exception&) { check(true, "HKDF has a limit"); }
    std::printf(bad ? "%d checks failed\n" : "all passed\n", bad); return bad != 0;
}
