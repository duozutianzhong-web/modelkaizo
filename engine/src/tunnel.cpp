#include "tunnel.h"

#include <cstring>
#include <stdexcept>

#include "json.h"

namespace mk {
namespace {
// Numbers modulo 2^255 - 19 as 16 digits of 16 bits, which may be negative or too large in between. No branch and no place in memory depends on them.
struct Num { int64_t d[16]; };
void carry(Num& a) {
    for (int i = 0; i < 16; i++) { const int64_t c = a.d[i] >> 16; a.d[i] -= c * 65536; if (i < 15) a.d[i + 1] += c; else a.d[0] += 38 * c; }  // 2^256 = 38
}
Num add(const Num& a, const Num& b) { Num r; for (int i = 0; i < 16; i++) r.d[i] = a.d[i] + b.d[i]; return r; }
Num sub(const Num& a, const Num& b) { Num r; for (int i = 0; i < 16; i++) r.d[i] = a.d[i] - b.d[i]; return r; }
Num mul(const Num& a, const Num& b) {
    int64_t t[31] = {}; for (int i = 0; i < 16; i++) for (int j = 0; j < 16; j++) t[i + j] += a.d[i] * b.d[j];
    Num r; for (int i = 0; i < 16; i++) r.d[i] = t[i] + (i < 15 ? 38 * t[i + 16] : 0);
    carry(r); carry(r); return r;
}
void swap(Num& a, Num& b, int64_t yes) { for (int i = 0; i < 16; i++) { const int64_t x = -yes & (a.d[i] ^ b.d[i]); a.d[i] ^= x; b.d[i] ^= x; } }
Num inverse(const Num& a) { Num r = a; for (int i = 253; i >= 0; i--) { r = mul(r, r); if (i != 2 && i != 4) r = mul(r, a); } return r; }  // a^(p-2)
void write(Num a, uint8_t out[32]) {
    carry(a); carry(a); carry(a);
    for (int k = 0; k < 2; k++) {  // minus p, if it is not less
        Num m; int64_t borrow = 0; for (int i = 0; i < 16; i++) { const int64_t x = a.d[i] - (i == 0 ? 0xffed : i == 15 ? 0x7fff : 0xffff) - borrow; borrow = x >> 16 & 1; m.d[i] = x & 0xffff; }
        swap(a, m, 1 - borrow);
    }
    for (int i = 0; i < 16; i++) { out[2 * i] = uint8_t(a.d[i]); out[2 * i + 1] = uint8_t(a.d[i] >> 8); }
}

Secret agreed(const Secret& mine, const uint8_t theirs[32]) {
    Secret s; x25519(mine.b, theirs, s.b); const Secret none{}; if (same(s.b, none.b, 32)) throw std::runtime_error("not a key"); return s;
}
Secret derived(const std::string& salt, const std::string& key, const char* what) {
    Secret s; hkdf(salt.data(), salt.size(), key.data(), key.size(), std::string("modelkaizo tunnel 1 ") + what, s.b, sizeof s.b); return s;
}
const uint8_t* bytes(const std::string& s) { return reinterpret_cast<const uint8_t*>(s.data()); }
struct Wiped { std::string s; ~Wiped() { wipe(s.data(), s.size()); } };
}  // namespace

void x25519(const uint8_t scalar[32], const uint8_t point[32], uint8_t out[32]) {
    Secret k; std::memcpy(k.b, scalar, 32); k.b[0] &= 248; k.b[31] = uint8_t((k.b[31] & 127) | 64);
    Num x; for (int i = 0; i < 16; i++) x.d[i] = point[2 * i] | int64_t(point[2 * i + 1]) << 8;
    x.d[15] &= 0x7fff; Num a{{1}}, b = x, c{}, d{{1}}; const Num k24{{0xdb41, 1}};  // 121665
    for (int i = 254; i >= 0; i--) {  // (a : c) and (b : d) are neighbouring multiples of the point
        const int64_t bit = k.b[i >> 3] >> (i & 7) & 1; swap(a, b, bit); swap(c, d, bit);
        const Num s = add(a, c), t = sub(a, c), ss = mul(s, s), tt = mul(t, t), e = sub(ss, tt), u = mul(t, add(b, d)), v = mul(s, sub(b, d)), p = add(u, v), m = sub(u, v);
        a = mul(ss, tt); c = mul(e, add(ss, mul(k24, e))); b = mul(p, p); d = mul(x, mul(m, m));
        swap(a, b, bit); swap(c, d, bit);
    }
    write(mul(a, inverse(c)), out); for (Num* n : {&a, &b, &c, &d}) wipe(n, sizeof *n);
}
Point public_key(const Secret& s) { const uint8_t nine[32] = {9}; Point p; x25519(s.b, nine, p.data()); return p; }

std::string base64(const std::string& s) {
    static const char* const k = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string r; r.reserve(s.size() / 3 * 4 + 4); uint32_t v = 0; int bits = 0; for (const char c : s) { v = v << 8 | (uint8_t)c; bits += 8; while (bits >= 6) r += k[v >> (bits -= 6) & 63]; }
    if (bits) r += k[v << (6 - bits) & 63];
    while (r.size() % 4) r += '=';
    return r;
}
bool from_base64(const std::string& s, std::string& out) {
    out.clear(); out.reserve(s.size() / 4 * 3); uint32_t v = 0; int bits = 0; size_t n = s.size(); while (n && s.size() - n < 2 && s[n - 1] == '=') n--;
    for (size_t i = 0; i < n; i++) {
        const char c = s[i]; const int d = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' ? 62 : c == '/' ? 63 : -1; if (d < 0) return false;
        v = v << 6 | (uint32_t)d; if ((bits += 6) >= 8) out += (char)(v >> (bits -= 8));
    }
    return true;
}

// Filled up with 0x80 and zeros: how long a word is would tell much about it.
std::string Tunnel::Answer::frame(char kind, const char* p, size_t n) {
    const size_t all = (n + 2 + Gcm::kTag + 127) / 128 * 128; std::string s; s.reserve(all); s += kind; s.append(p, n); s += char(0x80); s.resize(all - Gcm::kTag);  // never moves, so that nothing open stays behind
    uint8_t nonce[Gcm::kNonce] = {}, tag[Gcm::kTag]; for (int i = 0; i < 8; i++) nonce[11 - i] = uint8_t(n_ >> 8 * i);
    n_++; box_.seal(nonce, nullptr, 0, s.data(), s.size(), s.data(), tag); return base64(s.append((const char*)tag, sizeof tag)) + "\n";
}
std::string Tunnel::Answer::head(int status, const std::string& type) {
    const std::string s = Json::object({{"status", status}, {"type", type}, {"now", double(now)}, {"key", key}}).dump(); return frame(0, s.data(), s.size());
}
std::string Tunnel::Answer::data(const std::string& d) {
    constexpr size_t most = 1 << 16; std::string r; for (size_t i = 0; i < d.size(); i += most) r += frame(1, d.data() + i, std::min(most, d.size() - i)); return r;
}

bool Tunnel::ready() {
    std::lock_guard<std::mutex> l(m_); if (!key_) return true;
    const auto k = key_(); if (k) { lasting_ = *k; known_ = public_key(*k); key_ = nullptr; } return !!k;
}
void Tunnel::turn(int64_t now) {
    std::lock_guard<std::mutex> l(m_); std::erase_if(passing_, [&](auto& p) { return now - p.since >= 2 * kTurn || now < p.since; });
    if (!passing_.empty() && now - passing_[0].since < kTurn && passing_[0].seen.size() < kMost) return;
    Passing p{}; random_bytes(p.secret.b, sizeof p.secret.b); p.known = public_key(p.secret); p.since = now; passing_.insert(passing_.begin(), std::move(p)); if (passing_.size() > 2) passing_.resize(2);
}
std::unique_ptr<Tunnel::Answer> Tunnel::open(const std::string& sealed, int64_t now, std::optional<Question>& q, std::string& again) {
    const auto wrong = [] { return std::runtime_error("cannot be opened"); }; q.reset(); again.clear(); if (!ready()) throw wrong();
    std::string s; if (!from_base64(sealed, s) || (s.size() != 32 && s.size() < 64 + Gcm::kTag)) throw wrong();
    Point browser; std::memcpy(browser.data(), s.data(), 32); turn(now); Secret passing{}; std::string keys; bool found = false, first = true;
    { std::lock_guard<std::mutex> l(m_); keys = hex(passing_[0].known.data(), 32); for (const Passing& p : passing_) if (s.size() > 32 && !std::memcmp(p.known.data(), s.data() + 32, 32)) { passing = p.secret; found = true; } }
    const Secret one = agreed(lasting_, browser.data()); Wiped both; both.s.reserve(64); both.s.assign((const char*)one.b, 32); std::string salt((const char*)known_.data(), 32); salt.append(s, 0, 32);
    if (s.size() > 32) salt.append(s, 32, 32);
    // Under the key that lasts alone, which the relay does not know either: nothing but this is ever said that way. For this passing key only, or a
    // relay could ask for it without one, after the question was done; and with random bytes, as the same may be asked twice.
    const auto ask_again = [&] { std::string r(32, 0); random_bytes(r.data(), r.size()); Answer a(derived(salt + r, both.s, "again")); a.now = now; a.key = keys; again = base64(r) + "\n" + a.whole(409, "", ""); return nullptr; };
    if (!found) return ask_again();
    { const Secret two = agreed(passing, browser.data()); both.s.append((const char*)two.b, 32); }
    Wiped text{std::string(s.size() - 64 - Gcm::kTag, 0)}; const uint8_t nonce[Gcm::kNonce] = {};
    if (!Gcm(derived(salt, both.s, "question")).open(nonce, nullptr, 0, s.data() + 64, text.s.size(), text.s.data(), bytes(s) + s.size() - Gcm::kTag)) throw wrong();
    { std::lock_guard<std::mutex> l(m_); found = false; for (Passing& p : passing_) if (!std::memcmp(p.known.data(), s.data() + 32, 32)) { found = true; first = p.seen.insert(browser).second; } }
    if (!found) { both.s.resize(32); return ask_again(); }  // its time was over just now
    if (!first) throw std::runtime_error("has come before");
    size_t n = text.s.size(); while (n && !text.s[n - 1]) n--; const size_t line = text.s.find('\n', std::min<size_t>(32, text.s.size())); if (!n || text.s[n - 1] != char(0x80) || line >= n) throw wrong();
    const Json j = Json::parse(text.s.substr(32, line - 32)); if (const double t = j.num("now"); !(t > double(now - kLate) && t < double(now + kLate))) { both.s.resize(32); return ask_again(); }
    q.emplace(); q->method = j.str("method"); q->path = j.str("path"); q->type = j.str("type"); std::memcpy(q->secret.b, text.s.data(), 32); q->body = text.s.substr(line + 1, n - line - 2);
    auto a = std::make_unique<Answer>(derived(salt, both.s, "answer")); a->now = now; a->key = keys; return a;
}
}  // namespace mk
