// Everything that keeps conversations secret: SHA-256 (FIPS 180-4), HMAC, HKDF (RFC 5869), AES-256-GCM (SP 800-38D) and AES-256-XTS
// (IEEE 1619). How long it takes never depends on what is secret: no branch and no place in memory is chosen by it.
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace mk {

void wipe(void* p, size_t n);                         // the compiler cannot leave it out
bool same(const void* a, const void* b, size_t n);
void random_bytes(void* p, size_t n);                 // from the system

struct Secret { uint8_t b[32]; ~Secret() { wipe(b, sizeof b); } };  // of a person, or a key made from it

using Hash = std::array<uint8_t, 32>;
class Sha256 {
public:
    ~Sha256() { wipe(this, sizeof *this); }
    void add(const void* p, size_t n);
    Hash done();
    static constexpr size_t kState = 8 + 32 + 64;  // for what goes on another day; of nothing secret
    void save(uint8_t* to) const;
    void load(const uint8_t* from);
private:
    void block(const uint8_t* p);
    uint32_t h_[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    uint64_t n_ = 0; uint8_t rest_[64];
};
std::string hex(const void* p, size_t n);
Hash hmac(const void* key, size_t nk, const void* p, size_t n);
void hkdf(const void* salt, size_t ns, const void* key, size_t nk, const std::string& info, void* out, size_t n);

std::string owner_id(const Secret& s);  // a name for whose secret this is, from which nobody learns the secret
Secret chat_key(const Secret& s, const std::string& chat, const std::string& purpose);  // chat, purpose: any text, together they name the key

// What the instruction sets do differently. Round keys are for AES-256; turned: for the way back, as aesdec wants them.
struct AesKey { alignas(16) uint8_t round[15][16], turned[15][16]; explicit AesKey(const uint8_t key[32]); ~AesKey() { wipe(this, sizeof *this); } };
struct GhashKey { alignas(16) uint64_t power[8][2]; ~GhashKey() { wipe(this, sizeof *this); } };  // H^1.. as two numbers, the lower one first
struct Ciphers {
    const char* name;
    void (*ctr)(const AesKey& k, uint8_t counter[16], const uint8_t* in, uint8_t* out, size_t blocks);  // the last 4 bytes of the counter count
    void (*ghash)(const GhashKey& h, uint64_t x[2], const uint8_t* p, size_t blocks);
    void (*xts)(const AesKey& k, bool back, uint8_t tweak[16], const uint8_t* in, uint8_t* out, size_t blocks);  // leaves the next tweak
};
std::vector<const Ciphers*> supported_ciphers();  // the fastest one first
const Ciphers& ciphers();

// in and out may be the same everywhere.
class Gcm {
public:
    static constexpr size_t kNonce = 12, kTag = 16;
    explicit Gcm(const Secret& key, const Ciphers& c = ciphers());
    void seal(const uint8_t nonce[kNonce], const void* with, size_t nw, const void* in, size_t n, void* out, uint8_t tag[kTag]) const;
    // False, and `out` is all zero: another key, nonce or `with`, or not a bit of it is to be trusted.
    bool open(const uint8_t nonce[kNonce], const void* with, size_t nw, const void* in, size_t n, void* out, const uint8_t tag[kTag]) const;
private:
    void crypt(const uint8_t nonce[kNonce], const uint8_t* in, size_t n, uint8_t* out) const;
    void tag(const uint8_t nonce[kNonce], const void* with, size_t nw, const uint8_t* sealed, size_t n, uint8_t out[kTag]) const;
    const Ciphers& c_; AesKey k_; GhashKey h_;
};
// For what is changed in place: every unit has a number, n >= 16 bytes, and stays as long as it is. Says nothing about whether it was damaged.
class Xts {
public:
    Xts(const Secret& data, const Secret& tweak, const Ciphers& c = ciphers());
    void seal(uint64_t unit, const void* in, void* out, size_t n) const { run(false, unit, (const uint8_t*)in, (uint8_t*)out, n); }
    void open(uint64_t unit, const void* in, void* out, size_t n) const { run(true, unit, (const uint8_t*)in, (uint8_t*)out, n); }
private:
    void run(bool back, uint64_t unit, const uint8_t* in, uint8_t* out, size_t n) const;
    const Ciphers& c_; AesKey k_, tweak_;
};

}  // namespace mk
