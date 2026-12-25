#include "tokenizer.h"

#include <algorithm>
#include <queue>
#include <stdexcept>

#include "unicode_tables.h"

namespace mk {

namespace {
template <size_t N> bool in_table(const CpRange (&t)[N], uint32_t c) {
    size_t lo = 0, hi = N;
    while (lo < hi) { size_t m = (lo + hi) / 2; if (t[m].hi < c) lo = m + 1; else hi = m; }
    return lo < N && t[lo].lo <= c;
}
enum Cls : uint8_t { LETTER, MARK, NUMBER, SPACE, NEWLINE, OTHER };  // NEWLINE = \r \n, also whitespace
Cls classify(uint32_t c) {
    if (c < 128) {
        if ((c | 32) >= 'a' && (c | 32) <= 'z') return LETTER;
        if (c >= '0' && c <= '9') return NUMBER;
        if (c == '\r' || c == '\n') return NEWLINE;
        return c == ' ' || (c >= 9 && c <= 12) ? SPACE : OTHER;
    }
    if (c == 0x85 || c == 0xA0 || c == 0x1680 || (c >= 0x2000 && c <= 0x200A) || c == 0x2028 || c == 0x2029 || c == 0x202F ||
        c == 0x205F || c == 0x3000) return SPACE;
    if (in_table(kLetter, c)) return LETTER;
    if (in_table(kMark, c)) return MARK;
    return in_table(kNumber, c) ? NUMBER : OTHER;
}
int utf8_len(unsigned char c) { return c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 1; }
void put_utf8(std::string& s, uint32_t c) {
    if (c < 0x80) s += (char)c;
    else { s += (char)(0xC0 | (c >> 6)); s += (char)(0x80 | (c & 63)); }
}
}  // namespace

void Tokenizer::init(const std::vector<std::string>& tokens, const std::vector<int64_t>& types, const std::vector<std::string>& merges) {
    // GPT-2 maps every byte to a printable character; undo it.
    std::unordered_map<uint32_t, uint8_t> back; uint32_t extra = 256;
    std::string esc[256];
    for (int b = 0; b < 256; b++) {
        bool printable = (b >= 33 && b <= 126) || (b >= 161 && b <= 172) || b >= 174;
        uint32_t c = printable ? (uint32_t)b : extra++;
        back[c] = (uint8_t)b; put_utf8(esc[b], c);
    }
    std::unordered_map<std::string, int> id;
    id.reserve(tokens.size() * 2);
    bytes_.assign(tokens.size(), {}); control_.assign(tokens.size(), 0);
    for (size_t i = 0; i < tokens.size(); i++) {
        const auto& t = tokens[i];
        if (i < types.size() && types[i] != 1) { control_[i] = 1; if (types[i] == 3) special_[t] = (int)i; continue; }
        id[t] = (int)i;
        for (size_t p = 0; p < t.size();) {
            int n = utf8_len(t[p]); uint32_t c = (unsigned char)t[p];
            if (n == 2 && p + 1 < t.size()) c = ((c & 31) << 6) | (t[p + 1] & 63);
            auto it = back.find(c);
            if (n > 2 || it == back.end()) throw std::runtime_error("unexpected character in vocabulary");
            bytes_[i] += (char)it->second; p += n;
        }
    }
    for (int b = 0; b < 256; b++) {
        auto it = id.find(esc[b]); if (it == id.end()) throw std::runtime_error("vocabulary lacks a byte token");
        byte_id_[b] = it->second;
    }
    merge_.reserve(merges.size() * 2);
    for (size_t r = 0; r < merges.size(); r++) {
        auto sp = merges[r].find(' ', 1);
        auto a = id.find(merges[r].substr(0, sp)), b = id.find(merges[r].substr(sp + 1));
        if (sp == std::string::npos || a == id.end() || b == id.end()) continue;
        auto m = id.find(a->first + b->first);
        if (m != id.end()) merge_.emplace(uint64_t(a->second) << 32 | (uint32_t)b->second, std::make_pair((int)r, m->second));
    }
}

int Tokenizer::special(const std::string& n) const { auto i = special_.find(n); return i == special_.end() ? -1 : i->second; }

void Tokenizer::bpe(std::string_view s, std::vector<int>& out) const {
    struct Node { int prev, next, id; };
    struct Cand { int rank, left, lid, rid, merged; bool operator<(const Cand& o) const { return rank != o.rank ? rank > o.rank : left > o.left; } };
    int n = (int)s.size();
    std::vector<Node> v(n);
    std::priority_queue<Cand> q;
    auto push = [&](int l) {
        if (l < 0 || v[l].next < 0) return;
        int r = v[l].next; auto it = merge_.find(uint64_t(v[l].id) << 32 | (uint32_t)v[r].id);
        if (it != merge_.end()) q.push({it->second.first, l, v[l].id, v[r].id, it->second.second});
    };
    for (int i = 0; i < n; i++) v[i] = {i - 1, i + 1 < n ? i + 1 : -1, byte_id_[(uint8_t)s[i]]};
    for (int i = 0; i + 1 < n; i++) push(i);
    while (!q.empty()) {
        Cand c = q.top(); q.pop();
        int r = v[c.left].id == c.lid ? v[c.left].next : -1;
        if (r < 0 || v[r].id != c.rid) continue;  // stale
        v[c.left].id = c.merged; v[c.left].next = v[r].next; v[r].id = -1;
        if (v[r].next >= 0) v[v[r].next].prev = c.left;
        push(v[c.left].prev); push(c.left);
    }
    for (int i = 0; i >= 0 && n; i = v[i].next) out.push_back(v[i].id);
}

std::vector<int> Tokenizer::encode(std::string_view text) const {
    // Decode once, then apply the reference pattern's alternatives in order:
    //  (?i:'s|'t|'re|'ve|'m|'ll|'d) | [^\r\n\p{L}\p{N}]?[\p{L}\p{M}]+ | \p{N} | ?[^\s\p{L}\p{M}\p{N}]+[\r\n]* | \s*[\r\n]+ | \s+(?!\S) | \s+
    std::vector<uint32_t> cp; std::vector<size_t> at; std::vector<Cls> k;
    for (size_t p = 0; p < text.size();) {
        int n = utf8_len(text[p]); unsigned char b = text[p];
        bool ok = p + n <= text.size() && (b < 0x80 || n > 1);
        uint32_t c = n == 1 ? b : b & (0xFF >> (n + 1));
        for (int i = 1; ok && i < n; i++) { ok = (text[p + i] & 0xC0) == 0x80; c = c << 6 | (text[p + i] & 63); }
        if (!ok) { n = 1; c = 0xFFFD; }
        cp.push_back(c); at.push_back(p); k.push_back(classify(c)); p += n;
    }
    at.push_back(text.size());
    size_t n = cp.size();
    auto lm = [&](size_t i) { return i < n && (k[i] == LETTER || k[i] == MARK); };
    auto ws = [&](size_t i) { return i < n && (k[i] == SPACE || k[i] == NEWLINE); };
    auto low = [&](size_t i) -> uint32_t { return i < n ? (cp[i] >= 'A' && cp[i] <= 'Z' ? cp[i] | 32 : cp[i] == 0x17F ? 's' : cp[i]) : 0; };
    std::vector<int> out;
    for (size_t i = 0; i < n;) {
        size_t e = i;
        if (cp[i] == '\'') {
            uint32_t a = low(i + 1), b = low(i + 2);
            if (a == 's' || a == 't' || a == 'm' || a == 'd') e = i + 2;
            else if ((a == 'r' && b == 'e') || (a == 'v' && b == 'e') || (a == 'l' && b == 'l')) e = i + 3;
        }
        if (e == i) {
            if (k[i] != NEWLINE && k[i] != LETTER && k[i] != NUMBER && lm(i + 1)) { e = i + 1; while (lm(e)) e++; }
            else if (lm(i)) { e = i; while (lm(e)) e++; }
            else if (k[i] == NUMBER) e = i + 1;
            else {
                size_t j = cp[i] == ' ' ? i + 1 : i;
                if (j < n && k[j] == OTHER) { while (j < n && k[j] == OTHER) j++; while (j < n && k[j] == NEWLINE) j++; e = j; }
                else {
                    size_t w = i, nl = 0; while (ws(w)) { w++; if (k[w - 1] == NEWLINE) nl = w; }
                    e = nl ? nl : w == n || w - i == 1 ? w : w - 1;
                }
            }
        }
        bpe(text.substr(at[i], at[e] - at[i]), out);
        i = e;
    }
    return out;
}

std::string Tokenizer::decode(const std::vector<int>& ids) const { std::string s; for (int i : ids) s += bytes_[i]; return s; }

std::string Utf8Stream::push(const std::string& b) {
    pend_ += b; size_t p = 0;
    while (p < pend_.size()) { size_t n = utf8_len(pend_[p]); if (p + n > pend_.size()) break; p += n; }
    std::string r = pend_.substr(0, p); pend_.erase(0, p); return r;
}
std::string Utf8Stream::flush() { std::string r; r.swap(pend_); return r; }

}  // namespace mk
