#include "unicode.h"

#include <algorithm>
#include <cstring>
#include <unordered_map>

#include "unicode_tables.h"

namespace mk {
namespace {
// Number of bytes at p that fit together as the beginning of a character, and how many it needs; 0 if none begins here.
// The second byte must not make an overlong form, a surrogate or a number beyond Unicode.
size_t fitting(std::string_view s, size_t p, size_t& need) {
    const auto c = (uint8_t)s[p]; need = c < 0x80 ? 1 : c < 0xC2 ? 0 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : c < 0xF5 ? 4 : 0;
    if (need < 2) return need;
    const int lo = c == 0xE0 ? 0xA0 : c == 0xF0 ? 0x90 : 0x80, hi = c == 0xED ? 0x9F : c == 0xF4 ? 0x8F : 0xBF; size_t k = 1;
    for (; k < need && p + k < s.size(); k++) if (const auto x = (uint8_t)s[p + k]; x < (k > 1 ? 0x80 : lo) || x > (k > 1 ? 0xBF : hi)) break;
    return k;
}
void put_utf8(std::string& s, uint32_t c) {
    if (c < 0x80) { s += (char)c; return; }
    if (c < 0x800) s += char(0xC0 | c >> 6); else { if (c < 0x10000) s += char(0xE0 | c >> 12); else { s += char(0xF0 | c >> 18); s += char(0x80 | (c >> 12 & 63)); } s += char(0x80 | (c >> 6 & 63)); }
    s += char(0x80 | (c & 63));
}

// Hangul syllables are composed by calculation: a leading consonant, a vowel and perhaps a trailing consonant.
constexpr uint32_t kSyllable = 0xAC00, kLead = 0x1100, kVowel = 0x1161, kTrail = 0x11A7, kVowels = 21, kTrails = 28, kSyllables = 19 * kVowels * kTrails;
struct Composer {
    std::unordered_map<uint32_t, CpParts> parts; std::unordered_map<uint64_t, uint32_t> whole; std::unordered_map<uint32_t, int> order;
    std::vector<bool> loose = std::vector<bool>(0x30000);  // characters that may change, or move, or join the one before them
    Composer() {
        for (auto& r : kOrder) for (uint32_t c = r.lo; c <= r.hi; c++) { order[c] = r.order; loose[c] = true; }
        for (auto& p : kParts) { const uint32_t c = p.whole & 0x7FFFFFFF; parts[c] = p; if (c != p.whole) loose[c] = true; else { whole[uint64_t(p.first) << 32 | p.second] = c; loose[p.second] = true; } }
        for (uint32_t i = 0; i < kVowels; i++) loose[kVowel + i] = true;
        for (uint32_t i = 1; i < kTrails; i++) loose[kTrail + i] = true;
    }
    static const Composer& get() { static const Composer c; return c; }
    bool is_loose(uint32_t c) const { return c >= 0x300 && c < 0x30000 && loose[c]; }
    int order_of(uint32_t c) const { const auto i = order.find(c); return i == order.end() ? 0 : i->second; }
    void take_apart(uint32_t c, std::vector<uint32_t>& to) const {
        if (c - kSyllable < kSyllables) { c -= kSyllable; to.push_back(kLead + c / kTrails / kVowels); to.push_back(kVowel + c / kTrails % kVowels); if (c % kTrails) to.push_back(kTrail + c % kTrails); return; }
        const auto i = parts.find(c); if (i == parts.end()) { to.push_back(c); return; }
        take_apart(i->second.first, to); if (i->second.second) take_apart(i->second.second, to);
    }
    uint32_t together(uint32_t a, uint32_t b) const {  // 0 if they stay apart
        if (a - kLead < 19 && b - kVowel < kVowels) return kSyllable + ((a - kLead) * kVowels + b - kVowel) * kTrails;
        if (a - kSyllable < kSyllables && (a - kSyllable) % kTrails == 0 && b - kTrail - 1 < kTrails - 1) return a + b - kTrail;
        const auto i = whole.find(uint64_t(a) << 32 | b); return i == whole.end() ? 0 : i->second;
    }
};
}  // namespace

CharKinds::CharKinds() {
    std::vector<uint8_t> all(0x110000);
    const auto mark = [&](const auto& table, int kind) { for (auto& r : table) for (uint32_t c = r.lo; c <= r.hi; c++) all[c] |= (uint8_t)kind; };
    mark(kLetter, LETTER); mark(kMark, MARK); mark(kNumber, NUMBER); mark(kPunctuation, PUNCTUATION); mark(kSymbol, SYMBOL); mark(kUpper, UPPER); mark(kLower, LOWER); mark(kSpace, SPACE);
    std::unordered_map<std::string, int> known;
    for (size_t p = 0; p < std::size(page_); p++) {
        const auto [i, fresh] = known.emplace(std::string(all.begin() + p * 256, all.begin() + (p + 1) * 256), (int)known.size()); page_[p] = (uint16_t)i->second;
        if (fresh) kind_.insert(kind_.end(), all.begin() + p * 256, all.begin() + (p + 1) * 256);
    }
}
const CharKinds& CharKinds::get() { static const CharKinds k; return k; }

bool valid_utf8(std::string_view s) {
    for (size_t p = 0, need; p < s.size(); p += need) {
        for (uint64_t x; p + 8 <= s.size() && (std::memcpy(&x, s.data() + p, 8), !(x & 0x8080808080808080));) p += 8;
        if (p == s.size()) break;
        if (fitting(s, p, need) != need || !need) return false;
    }
    return true;
}

bool is_composed(std::string_view s) {
    const Composer& C = Composer::get();
    for (const char *p = s.data(), *end = p + s.size(); p < end; p += utf8_length(*p)) if ((uint8_t)*p >= 0xCC && C.is_loose(utf8_char(p))) return false;
    return true;
}
std::string composed(std::string_view s) {
    const Composer& C = Composer::get(); std::string r; std::vector<uint32_t> v; std::vector<std::pair<int, uint32_t>> marks;
    for (const char *p = s.data(), *end = p + s.size(); p < end;) {  // a character and the loose ones after it at a time
        const char* q = p + utf8_length(*p); while (q < end && (uint8_t)*q >= 0xCC && C.is_loose(utf8_char(q))) q += utf8_length(*q);
        if (q - p == utf8_length(*p) && !((uint8_t)*p >= 0xCC && C.is_loose(utf8_char(p)))) { r.append(p, q - p); p = q; continue; }
        v.clear(); for (; p < q; p += utf8_length(*p)) C.take_apart(utf8_char(p), v);
        for (size_t i = 0; i < v.size();) {  // marks in their order
            marks.clear(); size_t e = i; for (int o; e < v.size() && (o = C.order_of(v[e])); e++) marks.push_back({o, v[e]});
            std::stable_sort(marks.begin(), marks.end(), [](auto& a, auto& b) { return a.first < b.first; }); for (auto& m : marks) v[i++] = m.second;
            i = e + 1;
        }
        size_t n = 0, base = 0; int before = 0;  // v[base] takes in what follows unless a mark of the same or a higher order, or another base, stands between them
        for (size_t i = 0; i < v.size(); i++) {
            const int o = C.order_of(v[i]); const bool free = n && !C.order_of(v[base]) && (n == base + 1 || before < o);
            if (const uint32_t c = free ? C.together(v[base], v[i]) : 0) { v[base] = c; continue; }
            if (!o) base = n;
            before = o; v[n++] = v[i];
        }
        for (size_t i = 0; i < n; i++) put_utf8(r, v[i]);
    }
    return r;
}

std::string Utf8Stream::push(std::string_view b) {
    pend_ += b; std::string r; size_t p = 0;
    while (p < pend_.size()) {
        size_t need; const size_t k = fitting(pend_, p, need);
        if (need && k == need) { r.append(pend_, p, k); p += k; continue; }
        if (need && p + k == pend_.size()) break;  // more may come
        r += "\xEF\xBF\xBD"; p += std::max<size_t>(k, 1);
    }
    pend_.erase(0, p); return r;
}
std::string Utf8Stream::flush() { const bool cut = !pend_.empty(); pend_.clear(); return cut ? "\xEF\xBF\xBD" : ""; }

}  // namespace mk
