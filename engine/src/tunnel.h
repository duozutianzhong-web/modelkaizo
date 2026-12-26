// A way through a relay that may read, change, repeat or hold back everything: only a browser that has our public key from the link, and we, know
// what is said. A question is sealed for a key that lasts and one that passes, from a new key of the browser each time; what was recorded
// cannot be opened later, even with the key that lasts. X25519 (RFC 7748), HKDF, AES-256-GCM. web/tunnel.js is the other end.
//
// Question: B | P | sealed(the secret of the person, 32 bytes, then JSON on a line, then the body), or only B to be told the passing keys. Answer: lines, each a sealed frame with the next
// number: a kind (0 = {status,type,now,key}, 1 = data, 2 = the end), then its content. Keys: HKDF(salt = L|B|P, DH(L,B)|DH(P,B)). All of it in base64.
// When nothing was done: 32 random bytes R on a line, then such frames with HKDF(salt = L|B|P|R, DH(L,B)); P as the question had it, if it did.
// Besides times and lengths the relay learns one thing, from the path: that a question may lapse when the page has left (/lapse).
#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "crypt.h"

namespace mk {

using Point = std::array<uint8_t, 32>;
void x25519(const uint8_t scalar[32], const uint8_t point[32], uint8_t out[32]);
Point public_key(const Secret& s);
std::string base64(const std::string& s);
bool from_base64(const std::string& s, std::string& out);  // false: something else is in it

class Tunnel {
public:
    static constexpr int kTurn = 3600, kLate = 600;  // seconds: until there is a new passing key, the one before lasts as long again; and how old a question may be
    static constexpr size_t kMost = 100000;          // questions for one passing key
    struct Question { Secret secret; std::string method, path, type, body; };
    class Answer {  // the lines to send, in this order
    public:
        explicit Answer(const Secret& key) : box_(key) {}
        std::string head(int status, const std::string& type), data(const std::string& d);
        std::string end() { return frame(2, "", 0); }
        std::string whole(int status, const std::string& type, const std::string& d) { std::string r = head(status, type); r += data(d); return r += end(); }  // not in one expression: the numbers must follow the order
        int64_t now = 0; std::string key;  // the passing key to use from here on
    private:
        std::string frame(char kind, const char* p, size_t n);
        Gcm box_; uint64_t n_ = 0;
    };
    Tunnel(const Secret& lasting, int64_t now) : lasting_(lasting), known_(public_key(lasting)) { turn(now); }
    using Key = std::function<std::optional<Secret>()>;
    explicit Tunnel(Key key) : key_(std::move(key)) { ready(); }  // asked for with every question until it is there: a PC that nobody has made a link to a relay for has none
    std::string address() const { return hex(known_.data(), known_.size()); }  // for the link
    void turn(int64_t now);  // from time to time, so that old keys go even when nobody asks
    // Fills q, and returns what seals the answer. Null: nothing is to be done with it, and `again` is what to say: which keys there are. Throws for
    // what is not from a browser that knows us, was changed, or has come before.
    std::unique_ptr<Answer> open(const std::string& sealed, int64_t now, std::optional<Question>& q, std::string& again);

private:
    bool ready();
    Key key_;
    struct Passing { Secret secret; Point known; int64_t since; std::set<Point> seen; };
    Secret lasting_{}; Point known_{};
    std::mutex m_; std::vector<Passing> passing_;  // the newest one first
};

}  // namespace mk
