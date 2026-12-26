// The way through a relay: X25519 against published values, and everything a relay might do to a question.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <chrono>
#include <stdexcept>

#include "door.h"
#include "json.h"
#include "tunnel.h"

using namespace mk;
static int bad = 0;
static void check(bool ok, const char* what) { std::printf("%s %s\n", ok ? "ok  " : "FAIL", what); bad += !ok; }
static Secret key(const std::string& h) { Secret s; if (!read_secret(h, s)) std::abort(); return s; }
static std::string times(const std::string& k, const std::string& p) { uint8_t o[32]; x25519(key(k).b, key(p).b, o); return hex(o, 32); }
static std::string sealed(const Secret& k, const std::string& text, size_t to = 256) {
    std::string s = text + char(0x80); s.resize((s.size() + 16 + to - 1) / to * to - 16); uint8_t nonce[12] = {}, tag[16]; Gcm(k).seal(nonce, nullptr, 0, s.data(), s.size(), s.data(), tag); return s.append((const char*)tag, 16);
}
struct Browser {  // written after the description, not after tunnel.cpp
    Secret e; Point known; std::string engine, passing, salt, agreed;
    Browser(const std::string& engine_, const std::string& passing_) : engine((const char*)key(engine_).b, 32), passing(passing_.empty() ? "" : std::string((const char*)key(passing_).b, 32)) {
        random_bytes(e.b, 32); known = public_key(e); salt = engine + std::string((const char*)known.data(), 32) + passing; for (const std::string& p : {engine, passing}) if (!p.empty()) { char o[32]; x25519(e.b, (const uint8_t*)p.data(), (uint8_t*)o); agreed.append(o, 32); }
    }
    Secret derived(const char* what, bool lasting = false, const std::string& with = "") const { Secret s; const size_t n = lasting ? 32 : 64; hkdf((salt + with).data(), salt.size() + with.size(), agreed.data(), n, std::string("modelkaizo tunnel 1 ") + what, s.b, 32); return s; }
    std::string raw(const std::string& text) const { return std::string((const char*)known.data(), 32) + passing + (passing.empty() ? "" : sealed(derived("question"), text)); }
    static std::string text(int64_t now, const std::string& body = "{}") { return std::string(32, 's') + "{\"method\":\"POST\",\"path\":\"/api/x\",\"type\":\"t\",\"now\":" + std::to_string(now) + "}\n" + body; }
    // What is said when nothing was done: 32 random bytes on a line, which make its key another one each time, then frames
    std::string told(const std::string& again, bool& right) const { std::string r; const size_t n = again.find('\n'); right = n != std::string::npos && from_base64(again.substr(0, n), r) && r.size() == 32; return right ? opened(derived("again", true, r), again.substr(n + 1), right) : ""; }
    // The frames of an answer, kinds first
    static std::string opened(const Secret& k, std::string lines, bool& right) {
        std::string r; right = true; uint64_t n = 0;
        for (size_t at; (at = lines.find('\n')) != std::string::npos; lines.erase(0, at + 1)) {
            std::string b; uint8_t nonce[12] = {}; nonce[11] = uint8_t(n); nonce[10] = uint8_t(n >> 8); n++; if (!from_base64(lines.substr(0, at), b) || b.size() % 128 || !Gcm(k).open(nonce, nullptr, 0, b.data(), b.size() - 16, b.data(), (const uint8_t*)b.data() + b.size() - 16)) { right = false; return r; }
            b.resize(b.size() - 16); b.resize(b.find_last_not_of('\0')); r += char('0' + b[0]) + b.substr(1);
        }
        return r;
    }
};

int main() {
    check(times("a546e36bf0527c9d3b16154b82465edd62144c0ac1fc5a18506a2244ba449ac4", "e6db6867583030db3594c1a424b15f7c726624ec26b3353b10a903a6d0ab1c4c") == "c3da55379de9c6908e94ea4df28d084f32eccf03491c71f754b4075577a28552" &&
          times("4b66e9d4d1b4673c5ad22691957d6af5c11b6421e0ea01d42ca4169e7918ba0d", "e5210f12786811d3f4b7959d0538ae2c31dbe7106fc03c3efc4cd549c715a493") == "95cbde9476e8907d7aade45cb4b873f88b595a68799fa152e6f8f7647aac7957", "X25519: RFC 7748, both examples");
    { std::string k = "0900000000000000000000000000000000000000000000000000000000000000", u = k, one; for (int i = 0; i < 1000; i++) { const std::string r = times(k, u); u = k; k = r; if (!i) one = r; }
      check(one == "422c8e7a6227d7bca1350b3e2bb7279f7897b87bb6854b783c60e80311ae3079" && k == "684cf59ba83309552800ef566f2f4d3c1c3887c49360e3875f2eb94d99532c51", "X25519: RFC 7748, a thousand times"); }
    { const std::string a = "77076d0a7318a57d3c16c17251b26645f4c5f6f5f5a0a3b0b0b0b0b0b0b0b0b0", b = "5dab087e624a8a4b79e17f8b83800ee66f3bb1292618b6fd1c2f8b27ff88e0eb"; const Point pa = public_key(key(a)), pb = public_key(key(b)); check(times(a, hex(pb.data(), 32)) == times(b, hex(pa.data(), 32)), "X25519: both sides agree"); }
    { bool ok = true; std::string b; for (size_t n = 0; n < 200; n++) { std::string s(n, 0); random_bytes(s.data(), n); ok &= from_base64(base64(s), b) && b == s; } check(ok && base64("foobar") == "Zm9vYmFy" && base64("fooba") == "Zm9vYmE=" && base64("foob") == "Zm9vYg==" && !from_base64("Zm9v YmFy", b) && !from_base64("Zg===", b), "base64"); }

    int64_t t = 1000000; Secret lasting; random_bytes(lasting.b, 32); auto engine = std::make_unique<Tunnel>(lasting, t); const std::string L = engine->address(); std::optional<Tunnel::Question> q; std::string again; bool right;
    const auto ask = [&](const std::string& raw) { try { auto a = engine->open(base64(raw), t, q, again); return std::string(a ? "yes" : "again"); } catch (const std::exception&) { return std::string("no"); } };
    const auto passing = [&] { const Browser b(L, ""); if (ask(b.raw("")) != "again") return std::string(); const std::string s = b.told(again, right); if (!right || s.size() < 2 || s.back() != '2') return std::string(); return Json::parse(s.substr(1, s.size() - 2)).str("key"); };
    const std::string p = passing(); check(p.size() == 64 && p != L, "a browser that comes first is told the passing key");
    { const Browser b(L, p); auto a = engine->open(base64(b.raw(Browser::text(t, "body \x80\0\0" + std::string(3, 0)))), t, q, again);
      check(a && q && q->method == "POST" && q->path == "/api/x" && q->secret.b[0] == 's' && q->secret.b[31] == 's' && q->type == "t" && q->body == "body \x80\0\0" + std::string(3, 0), "a question arrives whole"); std::string lines = a->head(200, "x/y"); for (const std::string& d : {std::string(100000, 'x'), std::string(), std::string("ab")}) lines += a->data(d);
      lines += a->end();
      const std::string s = Browser::opened(b.derived("answer"), lines, right), want = "1" + std::string(65536, 'x') + "1" + std::string(34464, 'x') + "1ab2"; check(right && s.size() > want.size() && s[0] == '0' && s.substr(s.size() - want.size()) == want && Json::parse(s.substr(1, s.size() - want.size() - 1)).num("status") == 200, "so does the answer");
      const size_t one = lines.find('\n') + 1, two = lines.find('\n', one) + 1; Browser::opened(b.derived("answer"), lines.substr(0, one) + lines.substr(two), right); check(!right, "a missing frame is noticed"); Browser::opened(b.derived("answer"), lines.substr(one, two - one) + lines.substr(0, one) + lines.substr(two), right); check(!right, "a swapped one");
      Browser::opened(b.derived("answer"), lines.substr(0, two) + lines.substr(one), right); check(!right, "and one that comes twice"); }
    { const Browser b(L, p); const std::string r = b.raw(Browser::text(t)); bool ok = true; for (size_t i = 0; i < r.size(); i++) { std::string x = r; x[i] ^= 1; const std::string got = ask(x); ok &= i >= 32 && i < 64 ? got == "again" && !q : got == "no"; } check(ok, "a question that was changed anywhere is not done");
      ok = true; for (size_t n = 0; n < r.size(); n++) ok &= ask(r.substr(0, n)) == (n == 32 ? "again" : "no"); check(ok, "nor one that was cut"); check(ask(r) == "yes" && ask(r) == "no" && ask(r) == "no", "each is done once"); }
    { const Browser b(L, p), hello(L, ""); const std::string r = b.raw(Browser::text(t)); bool ok = ask(r) == "yes" && ask(r.substr(0, 32)) == "again"; b.told(again, right); check(ok && !right, "that nothing was done is not to be had for a question that was");
      const auto end = [](const std::string& s) { return s.substr(s.rfind('\n', s.size() - 2)); }; ok = ask(hello.raw("")) == "again"; const std::string one = again; t++; ok &= ask(hello.raw("")) == "again"; check(ok && end(one) != end(again), "no key seals two things with one number"); }
    check(ask(std::string(32, 0)) == "no" && ask("\1" + std::string(31, 0)) == "no", "points that give everybody the same key are refused");
    { Secret x; random_bytes(x.b, 32); const Point other = public_key(x); check(ask(Browser(hex(other.data(), 32), p).raw(Browser::text(t))) == "no", "a question for another engine"); }
    check(ask(Browser(L, p).raw(Browser::text(t - Tunnel::kLate))) == "again" && !q && ask(Browser(L, p).raw(Browser::text(t + Tunnel::kLate))) == "again" && ask(Browser(L, p).raw(Browser::text(t - Tunnel::kLate + 1))) == "yes" && ask(Browser(L, p).raw(std::string(32, 's') + "{}\n")) == "again", "one that was held back is not done");
    const Browser old(L, p); check(ask(old.raw(Browser::text(t))) == "yes", "before the key changes"); t += Tunnel::kTurn; const std::string p2 = passing(); check(p2 != p && ask(Browser(L, p).raw(Browser::text(t))) == "yes" && ask(Browser(L, p2).raw(Browser::text(t))) == "yes", "for a while two passing keys are good");
    check(ask(old.raw(Browser::text(t))) == "no", "what has come before is known as long as its key"); t += Tunnel::kTurn; engine->turn(t); check(ask(Browser(L, p).raw(Browser::text(t))) == "again" && !q && ask(Browser(L, p2).raw(Browser::text(t))) == "yes", "then the old one is gone");
    const std::string now = passing(); engine = std::make_unique<Tunnel>(lasting, t); check(ask(Browser(L, now).raw(Browser::text(t))) == "again" && ask(Browser(L, passing()).raw(Browser::text(t))) == "yes", "after a new start the same link is good, with other passing keys");
    { const std::string m = passing(); std::string raw = Browser(L, m).raw(Browser::text(t)); const auto a = std::chrono::steady_clock::now(); ask(raw); const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count(); std::printf("     opening a question: %.2f ms\n", ms); }
    std::printf(bad ? "%d failed\n" : "all passed\n", bad); return bad != 0;
}
