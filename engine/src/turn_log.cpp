#include "turn_log.h"

#include <cstdio>
#include <cstring>
#include <filesystem>

#include "platform.h"

namespace mk {
// After a mark of 8 bytes come records: number of ints, 12 random bytes, the ints, the seal of all this and of the records before it.
// The ints: the mark of the model, from, number of tokens, the tokens, the notes.
static constexpr char kMark[] = "MKturn1\n"; static constexpr size_t kHead = 4 + Gcm::kNonce;

TurnLog::TurnLog(std::string file, uint64_t mark, const Vault& v) : file_(std::move(file)), label_(v.label("tokens")), mark_(mark), key_(v.of("tokens")) {}
static std::string with(const std::string& label, const uint8_t* last, uint32_t n) { return label + std::string((const char*)last, Gcm::kTag) + std::string((const char*)&n, 4); }
static void put_in(std::vector<Turn>& r, Turn t) { while (!r.empty() && r.back().from >= t.from) r.pop_back(); r.push_back(std::move(t)); }

std::vector<Turn> TurnLog::read() {
    std::vector<Turn> r; end_ = 0; std::memset(last_, 0, sizeof last_); if (!std::filesystem::exists(fs_path(file_))) return r;  // an error if the system cannot tell: add() would begin anew over it
    File f; f.open(file_); std::vector<uint8_t> b(f.size()); if (b.size() < 8) return r;
    f.read_at(b.data(), b.size(), 0); if (std::memcmp(b.data(), kMark, 8)) { std::fprintf(stderr, "%s: is damaged\n", file_.c_str()); return r; }
    const Gcm gcm(key_); end_ = 8;
    for (uint32_t n; b.size() - end_ >= kHead + Gcm::kTag; end_ += kHead + size_t(n) * 4 + Gcm::kTag) {
        uint8_t* p = &b[end_]; std::memcpy(&n, p, 4); if (n < 4 || (b.size() - end_ - kHead - Gcm::kTag) / 4 < n) break;
        const std::string w = with(label_, last_, n); const uint8_t* seal = p + kHead + size_t(n) * 4; std::vector<int> v(n);
        if (!gcm.open(p + 4, w.data(), w.size(), p + kHead, size_t(n) * 4, v.data(), seal)) break;
        uint64_t mark; std::memcpy(&mark, v.data(), 8); if (mark != mark_) { r.clear(); end_ = 0; std::memset(last_, 0, sizeof last_); return r; }
        if (v[2] < 0 || v[3] < 0 || size_t(v[3]) > n - 4) break;
        put_in(r, {v[2], {v.begin() + 4, v.begin() + 4 + v[3]}, {v.begin() + 4 + v[3], v.end()}}); std::memcpy(last_, seal, sizeof last_);
    }
    if (end_ < b.size()) std::fprintf(stderr, "%s: from byte %llu on it cannot be decrypted: not written completely, damaged, or its key is another one\n", file_.c_str(), (unsigned long long)end_);
    return r;
}
void TurnLog::add(const Turn& t) {
    std::vector<int> v(2); std::memcpy(v.data(), &mark_, 8); v.push_back(int(t.from)); v.push_back(int(t.tokens.size())); v.insert(v.end(), t.tokens.begin(), t.tokens.end()); v.insert(v.end(), t.notes.begin(), t.notes.end());
    const uint32_t n = (uint32_t)v.size(); const size_t at = end_ ? 0 : 8; std::vector<uint8_t> b(at + kHead + v.size() * 4 + Gcm::kTag); std::memcpy(b.data(), kMark, at);
    uint8_t *p = &b[at], *seal = p + kHead + v.size() * 4; std::memcpy(p, &n, 4); random_bytes(p + 4, Gcm::kNonce);
    const std::string w = with(label_, last_, n); Gcm(key_).seal(p + 4, w.data(), w.size(), v.data(), v.size() * 4, p + kHead, seal);
    File f; f.open_rw(file_); f.write_at(b.data(), b.size(), end_); f.sync(); end_ += b.size(); std::memcpy(last_, seal, sizeof last_);
}

// A record: from, number of tokens, number of notes, the tokens, the notes, and a checksum of all this and of the records before it.
static uint64_t checksum(uint64_t h, const int* p, size_t n) { for (size_t i = 0; i < n; i++) h = (h ^ uint32_t(p[i])) * 1099511628211ull; return h; }
std::vector<Turn> TurnLog::read_plain(const std::string& file, uint64_t mark) {
    std::vector<Turn> r; if (!std::filesystem::exists(fs_path(file))) return r;
    File f; f.open(file); std::vector<int> v(f.size() / 4); if (!v.empty()) f.read_at(v.data(), v.size() * 4, 0);
    for (size_t at = 0; v.size() - at >= 5;) {
        const int* p = &v[at]; const size_t left = v.size() - at - 5; if (p[0] < 0 || p[1] < 0 || p[2] < 0 || size_t(p[1]) > left || size_t(p[2]) > left - p[1]) break;
        const size_t n = 3 + size_t(p[1]) + p[2]; mark = checksum(mark, p, n); if (p[n] != int(uint32_t(mark)) || p[n + 1] != int(uint32_t(mark >> 32))) break;
        put_in(r, {p[0], {p + 3, p + 3 + p[1]}, {p + 3 + p[1], p + n}}); at += n + 2;
    }
    return r;
}

}  // namespace mk
