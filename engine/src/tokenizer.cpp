#include "tokenizer.h"

#include <algorithm>
#include <cstdio>
#include <initializer_list>
#include <queue>
#include <stdexcept>

#include "pack.h"
#include "unicode_tables.h"

namespace mk {

namespace {
const std::string kSpace = "\xE2\x96\x81";  // how SentencePiece writes a space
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

void Tokenizer::init(const PackDir& d) {
    const auto& tokens = d.tokens; const auto& types = d.token_types; const std::string model = d.text("tokenizer"), pre = d.text("splitting");
    enum { NORMAL = 1, UNKNOWN = 2, CONTROL = 3, ADDED = 4, UNUSED = 5, BYTE = 6 };
    spm_ = model == "llama"; space_first_ = d.i("add_space_prefix", 1) != 0; score_ = d.token_scores;
    if (!spm_ && !model.empty() && model != "gpt2" && model != "gemma4") throw std::runtime_error("unsupported tokenizer: " + model);
    auto is = [&](std::initializer_list<const char*> l) { return std::find(l.begin(), l.end(), pre) != l.end(); };
    if (!spm_) {
        if (is({"gemma4"}) || model == "gemma4") raw_ = true;
        else if (pre.empty() || pre == "qwen4") rule_.marks = rule_.whole = true;  // empty: packed when Qwen4 was the only kind of model
        else if (pre == "qwen35") rule_.marks = true;
        else if (is({"qwen2", "deepseek-r1-qwen", "megrez", "stablelm2", "hunyuan", "solar-open", "grok-2"})) {}
        else if (is({"llama3", "llama-v3", "llama-bpe", "falcon3", "falcon-h1", "lfm2", "glm4", "glm5", "minicpm5"})) { rule_.digits = 3; rule_.whole = true; }
        else if (is({"chatglm-bpe", "dbrx", "smaug-bpe"})) rule_.digits = 3;
        else if (is({"tekken", "pixtral"})) { rule_.marks = rule_.by_case = rule_.slash = rule_.whole = true; rule_.contractions = false; }
        else if (is({"gpt-4o", "llama4", "kanana2", "inkling2"})) { rule_.digits = 3; rule_.marks = rule_.by_case = rule_.slash = rule_.suffix = true; rule_.contractions = false; rule_.whole = pre == "inkling2"; }
        else if (is({"gpt-2", "phi-2", "olmo", "mpt", "exaone4", "trillion", "granite-docling", "gigachat", "a.x-4.0", "mellum"})) { rule_.kind = Rule::GPT2; rule_.digits = 0; }
        else if (is({"starcoder", "refact", "command-r", "smollm", "codeshell", "exaone", "minerva-7b"})) rule_.kind = Rule::GPT2;
        else if (is({"deepseek-v3", "hunyuan-dense", "joyai-llm"})) { rule_.kind = Rule::DEEPSEEK; rule_.digits = 3; rule_.marks = true; }
        else if (pre == "spark2_5") { rule_.kind = Rule::DEEPSEEK; rule_.marks = true; rule_.lines = false; }
        else throw std::runtime_error("unsupported tokenizer rule: " + pre);
    }
    // GPT-2 maps every byte to a printable character; undo it.
    std::unordered_map<uint32_t, uint8_t> back; uint32_t extra = 256;
    std::string esc[256];
    for (int b = 0; b < 256; b++) {
        bool printable = (b >= 33 && b <= 126) || (b >= 161 && b <= 172) || b >= 174;
        uint32_t c = printable ? (uint32_t)b : extra++;
        back[c] = (uint8_t)b; put_utf8(esc[b], c);
    }
    auto open_spaces = [](const std::string& t) { std::string r; for (size_t p = 0; p < t.size();) if (!t.compare(p, 3, kSpace)) { r += ' '; p += 3; } else r += t[p++]; return r; };
    id_.reserve(tokens.size() * 2);
    bytes_.assign(tokens.size(), {}); control_.assign(tokens.size(), 0); added_len_.assign(256, {});
    for (size_t i = 0; i < tokens.size(); i++) {
        const auto& t = tokens[i]; const int type = i < types.size() ? (int)types[i] : NORMAL;
        if (type == ADDED && !t.empty()) {  // always one token wherever it appears in the text
            special_[t] = added_[t] = (int)i; bytes_[i] = spm_ || raw_ ? open_spaces(t) : t; auto& l = added_len_[(uint8_t)t[0]]; if (std::find(l.begin(), l.end(), (int)t.size()) == l.end()) l.push_back((int)t.size());
            if (spm_ || raw_) id_[t] = (int)i;
            continue;
        }
        if (type == BYTE) { const int b = std::stoi(t.substr(3, 2), nullptr, 16); bytes_[i] = std::string(1, (char)b); byte_id_[b] = (int)i; continue; }
        if (type != NORMAL) { control_[i] = 1; if (type == CONTROL) special_[t] = (int)i; continue; }
        id_[t] = (int)i;
        if (spm_ || raw_) { bytes_[i] = open_spaces(t); continue; }
        for (size_t p = 0; p < t.size();) {
            int n = utf8_len(t[p]); uint32_t c = (unsigned char)t[p];
            if (n == 2 && p + 1 < t.size()) c = ((c & 31) << 6) | (t[p + 1] & 63);
            auto it = back.find(c);
            if (n > 2 || it == back.end()) throw std::runtime_error("unexpected character in vocabulary");
            bytes_[i] += (char)it->second; p += n;
        }
    }
    for (auto& l : added_len_) std::sort(l.rbegin(), l.rend());
    for (auto& e : special_) longest_special_ = std::max(longest_special_, e.first.size());
    const std::string how = d.text("splitting"); bos_first_ = d.i("add_bos_token", spm_ || how.rfind("llama", 0) == 0 || how == "tekken") != 0;
    if (spm_) return;
    if (raw_) for (int b = 0; b < 256; b++) { char h[8]; std::snprintf(h, sizeof h, "<0x%02X>", b); auto it = id_.find(h); if (it != id_.end()) { byte_id_[b] = it->second; bytes_[it->second] = std::string(1, (char)b); } }
    else for (int b = 0; b < 256; b++) {
        auto it = id_.find(esc[b]); if (it == id_.end() && b < 128) throw std::runtime_error("vocabulary lacks a byte token");
        byte_id_[b] = it == id_.end() ? -1 : it->second;  // some leave out bytes that never occur in valid text
    }
    merge_.reserve(d.merges.size() * 2);
    for (size_t r = 0; r < d.merges.size(); r++) {
        const auto& m = d.merges[r]; auto sp = m.find(' ', 1); if (sp == std::string::npos) continue;
        auto a = id_.find(m.substr(0, sp)), b = id_.find(m.substr(sp + 1)); if (a == id_.end() || b == id_.end()) continue;
        auto c = id_.find(a->first + b->first);
        if (c != id_.end()) merge_.emplace(uint64_t(a->second) << 32 | (uint32_t)b->second, std::make_pair((int)r, c->second));
    }
    if (rule_.whole) { std::unordered_map<std::string, int> t; for (auto& [k, v] : id_) t[bytes_[v]] = v; id_ = std::move(t); } else if (!raw_) id_.clear();
}

int Tokenizer::special_at(std::string_view s, size_t& len) const {
    for (len = std::min(s.size(), longest_special_); len > 0; len--) if (auto i = special_.find(std::string(s.substr(0, len))); i != special_.end()) return i->second;
    return -1;
}
std::string Tokenizer::name(int id) const { for (auto& [n, i] : special_) if (i == id) return n; return ""; }
int Tokenizer::special(const std::string& n) const { auto i = special_.find(n); return i == special_.end() ? -1 : i->second; }

void Tokenizer::bpe(std::string_view s, std::vector<int>& out) const {
    struct Node { int prev, next, id; };
    struct Cand { int rank, left, lid, rid, merged; bool operator<(const Cand& o) const { return rank != o.rank ? rank > o.rank : left > o.left; } };
    if (rule_.whole) { auto it = id_.find(std::string(s)); if (it != id_.end()) { out.push_back(it->second); return; } }
    std::vector<int> at; at.reserve(s.size());  // starting pieces: bytes, or whole characters where the vocabulary is written that way
    if (!raw_) { for (char c : s) if (byte_id_[(uint8_t)c] >= 0) at.push_back(byte_id_[(uint8_t)c]); }
    else for (size_t p = 0; p < s.size();) { const size_t l = std::min<size_t>(utf8_len(s[p]), s.size() - p); auto it = id_.find(std::string(s.substr(p, l))); if (it != id_.end()) at.push_back(it->second); else for (size_t i = 0; i < l; i++) at.push_back(byte_id_[(uint8_t)s[p + i]]); p += l; }
    int n = (int)at.size();
    std::vector<Node> v(n);
    std::priority_queue<Cand> q;
    auto push = [&](int l) {
        if (l < 0 || v[l].next < 0) return;
        int r = v[l].next; auto it = merge_.find(uint64_t(v[l].id) << 32 | (uint32_t)v[r].id);
        if (it != merge_.end()) q.push({it->second.first, l, v[l].id, v[r].id, it->second.second});
    };
    for (int i = 0; i < n; i++) v[i] = {i - 1, i + 1 < n ? i + 1 : -1, at[i]};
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

// Merges neighbouring pieces, best score first, until nothing in the vocabulary fits any more.
void Tokenizer::spm(std::string_view s, std::vector<int>& out) const {
    struct Node { int prev, next; size_t at, len; }; struct Cand { float score; int left, right; size_t len; int id; bool operator<(const Cand& o) const { return score != o.score ? score < o.score : left > o.left; } };
    std::vector<Node> v; std::priority_queue<Cand> q;
    for (size_t p = 0; p < s.size();) { const size_t l = std::min<size_t>(utf8_len(s[p]), s.size() - p); v.push_back({(int)v.size() - 1, (int)v.size() + 1, p, l}); p += l; }
    if (v.empty()) return;
    v.back().next = -1;
    auto push = [&](int l, int r) { if (l < 0 || r < 0) return; const size_t n = v[l].len + v[r].len; auto it = id_.find(std::string(s.substr(v[l].at, n))); if (it != id_.end()) q.push({score_[it->second], l, r, n, it->second}); };
    for (int i = 0; i + 1 < (int)v.size(); i++) push(i, i + 1);
    while (!q.empty()) {
        const Cand c = q.top(); q.pop(); auto &a = v[c.left], &b = v[c.right]; if (!a.len || !b.len || a.len + b.len != c.len || a.next != c.right) continue;  // stale
        a.len += b.len; b.len = 0; a.next = b.next; if (b.next >= 0) v[b.next].prev = c.left;
        push(a.prev, c.left); push(c.left, a.next);
    }
    for (int i = 0; i >= 0; i = v[i].next) {
        auto it = id_.find(std::string(s.substr(v[i].at, v[i].len))); if (it != id_.end()) out.push_back(it->second);
        else for (size_t k = 0; k < v[i].len; k++) out.push_back(byte_id_[(uint8_t)s[v[i].at + k]]);
    }
}

std::vector<int> Tokenizer::encode(std::string_view text) const {
    std::vector<int> out; size_t from = 0;
    if (!added_.empty()) for (size_t p = 0; p < text.size();) {
        int hit = -1, len = 0; for (int l : added_len_[(uint8_t)text[p]]) if (p + l <= text.size()) { auto it = added_.find(std::string(text.substr(p, l))); if (it != added_.end()) { hit = it->second; len = l; break; } }
        if (hit < 0) { p++; continue; }
        plain(text.substr(from, p - from), out); out.push_back(hit); from = p += len;
    }
    plain(text.substr(from), out); return out;
}
void Tokenizer::plain(std::string_view text, std::vector<int>& out) const {
    if (text.empty()) return;
    if (!spm_ && !raw_) { split(text, out); return; }
    std::string s; if (spm_ && space_first_ && out.empty()) s = kSpace;
    for (char c : text) if (c == ' ') s += kSpace; else s += c;
    if (spm_) { spm(s, out); return; }
    for (size_t i = 0; i < s.size();) { size_t e = i; const bool nl = s[i] == '\n'; while (e < s.size() && (s[e] == '\n') == nl) e++; bpe(std::string_view(s).substr(i, e - i), out); i = e; }
}

void Tokenizer::split(std::string_view text, std::vector<int>& out) const {
    // The reference patterns' alternatives, tried in order at every position:
    //  MODERN    (?i:'s|'t|'re|'ve|'m|'ll|'d) | [^\r\n\p{L}\p{N}]?\p{L}+ | \p{N}{1,digits} | ?[^\s\p{L}\p{N}]+[\r\n]* | \s*[\r\n]+ | \s+(?!\S) | \s+
    //  GPT2      's|'t|'re|'ve|'m|'ll|'d | ?\p{L}+ | ?\p{N}+ | ?[^\s\p{L}\p{N}]+ | \s+(?!\S) | \s+
    //  DEEPSEEK  \p{N}{1,digits} and runs of kana and kanji first, then [!-~ punctuation][A-Za-z]+ | [^\r\n\p{L}\p{P}\p{S}]?[\p{L}\p{M}]+ | ?[\p{P}\p{S}]+[\r\n]* | white space as above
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
    const size_t n = cp.size(); const Rule R = rule_;
    auto word = [&](size_t i) { return i < n && (k[i] == LETTER || (R.marks && k[i] == MARK)); };
    auto sign = [&](size_t i) { return i < n && (k[i] == OTHER || (!R.marks && k[i] == MARK)); };
    auto ws = [&](size_t i) { return i < n && (k[i] == SPACE || k[i] == NEWLINE); };
    auto low = [&](size_t i) -> uint32_t { return i < n ? (cp[i] >= 'A' && cp[i] <= 'Z' && R.kind != Rule::GPT2 ? cp[i] | 32 : cp[i] == 0x17F && R.kind != Rule::GPT2 ? 's' : cp[i]) : 0; };
    auto contraction = [&](size_t i) -> size_t {
        if (i >= n || cp[i] != '\'') return 0;
        const uint32_t a = low(i + 1), b = low(i + 2);
        return a == 's' || a == 't' || a == 'm' || a == 'd' ? 2 : (a == 'r' && b == 'e') || (a == 'v' && b == 'e') || (a == 'l' && b == 'l') ? 3 : 0;
    };
    auto word_end = [&](size_t i) -> size_t {  // end of the word starting at i, or i
        size_t e = i; if (!R.by_case) { while (word(e)) e++; return e; }
        auto upper = [&](size_t j) { return cp[j] < 128 ? cp[j] >= 'A' && cp[j] <= 'Z' : in_table(kUpper, cp[j]); };
        auto lower = [&](size_t j) { return cp[j] < 128 ? cp[j] >= 'a' && cp[j] <= 'z' : in_table(kLower, cp[j]); };
        size_t a = i; while (word(a) && !lower(a)) a++;          // upper case and scripts without case
        e = a; while (word(e) && !upper(e)) e++;
        if (e == a) { size_t z = a; while (z > i && upper(z - 1)) z--; e = z > i ? z : a; }  // back up to the last character that may end a word
        if (R.suffix && e > i) e += contraction(e);
        return e;
    };
    auto blank_end = [&](size_t i) {
        size_t w = i, nl = 0; while (ws(w)) { w++; if (k[w - 1] == NEWLINE) nl = w; }
        if (R.kind == Rule::GPT2) nl = 0;
        const bool cut = w == n || (R.kind == Rule::GPT2 && R.digits && k[w] == NUMBER);  // these rules cut out the digits beforehand
        return nl ? nl : cut || w - i == 1 ? w : w - 1;
    };
    auto cjk = [&](size_t i) { return i < n && ((cp[i] >= 0x4E00 && cp[i] <= 0x9FA5) || (cp[i] >= 0x3040 && cp[i] <= 0x309F) || (cp[i] >= 0x30A0 && cp[i] <= 0x30FF)); };
    for (size_t i = 0; i < n;) {
        size_t e = i;
        if (R.kind == Rule::GPT2) {
            e = i + contraction(i); const size_t j = cp[i] == ' ' ? i + 1 : i;
            if (e == i && j < n) {
                if (word(j)) { e = j; while (word(e)) e++; }
                else if (k[j] == NUMBER) { if (R.digits) e = j > i ? j : i + 1; else { e = j; while (e < n && k[e] == NUMBER) e++; } }
                else if (sign(j)) { e = j; while (sign(e)) e++; }
            }
            if (e == i) e = blank_end(i);
        } else if (R.kind == Rule::DEEPSEEK) {
            auto punct = [&](size_t j) { return j < n && !cjk(j) && (cp[j] < 128 ? cp[j] > 32 && cp[j] < 127 && k[j] == OTHER : in_table(kPunct, cp[j])); };
            auto letter = [&](size_t j) { return word(j) && !cjk(j); };
            auto latin = [&](size_t j) { return j < n && (cp[j] | 32) >= 'a' && (cp[j] | 32) <= 'z'; };
            size_t stop = i; while (stop < n && k[stop] != NUMBER && !cjk(stop)) stop++;  // the first two rules cut the text beforehand
            if (k[i] == NUMBER) { while (e < n && k[e] == NUMBER && e - i < (size_t)R.digits) e++; }
            else if (cjk(i)) { while (cjk(e)) e++; }
            else if (cp[i] < 128 && punct(i) && latin(i + 1)) { e = i + 1; while (latin(e)) e++; }
            else if (k[i] != NEWLINE && !punct(i) && !letter(i) && letter(i + 1)) { e = i + 1; while (letter(e)) e++; }
            else if (letter(i)) { while (letter(e)) e++; }
            else {
                const size_t j = cp[i] == ' ' ? i + 1 : i;
                if (punct(j)) { e = j; while (punct(e)) e++; while (R.lines && e < n && k[e] == NEWLINE) e++; }
                else if (!R.lines && k[i] == NEWLINE) e = i + 1;
                else if (ws(i)) {
                    size_t w = i, nl = 0; while (w < stop && ws(w)) { w++; if (R.lines && k[w - 1] == NEWLINE) nl = w; }
                    e = nl ? nl : w == stop || w - i == 1 ? w : w - 1;
                } else e = i + 1;
            }
        } else {
            if (R.contractions) e = i + contraction(i);
            if (e == i && k[i] != NEWLINE && k[i] != LETTER && k[i] != NUMBER && word(i + 1)) { e = word_end(i + 1); if (e == i + 1) e = i; }
            if (e == i && word(i)) e = word_end(i);
            if (e == i) {
                if (k[i] == NUMBER) { while (e < n && k[e] == NUMBER && e - i < (size_t)R.digits) e++; }
                else {
                    const size_t j = cp[i] == ' ' ? i + 1 : i;
                    if (sign(j)) { e = j; while (sign(e)) e++; while (e < n && (k[e] == NEWLINE || (R.slash && cp[e] == '/'))) e++; }
                    else e = blank_end(i);
                }
            }
        }
        if (e <= i) e = i + 1;
        bpe(text.substr(at[i], at[e] - at[i]), out);
        i = e;
    }
}

std::string Tokenizer::decode(const std::vector<int>& ids) const { std::string s; for (int i : ids) s += bytes_[i]; return s; }

std::string Utf8Stream::push(const std::string& b) {
    pend_ += b; std::string r; size_t p = 0;
    while (p < pend_.size()) {
        const unsigned char c = (unsigned char)pend_[p]; const size_t n = c < 0x80 ? 1 : c >= 0xC2 && c < 0xE0 ? 2 : c >= 0xE0 && c < 0xF0 ? 3 : c >= 0xF0 && c < 0xF5 ? 4 : 0;
        size_t k = n ? 1 : 0;  // bytes that fit together; the second one must not make an overlong form, a surrogate or a number beyond Unicode
        for (; k && k < n && p + k < pend_.size(); k++) { const unsigned char x = (unsigned char)pend_[p + k]; if (x < (k > 1 ? 0x80 : c == 0xE0 ? 0xA0 : c == 0xF0 ? 0x90 : 0x80) || x > (k > 1 ? 0xBF : c == 0xED ? 0x9F : c == 0xF4 ? 0x8F : 0xBF)) break; }
        if (n && k == n) { r.append(pend_, p, n); p += n; continue; }
        if (n && p + k == pend_.size()) break;  // more may come
        r += "\xEF\xBF\xBD"; p += std::max<size_t>(k, 1);
    }
    pend_.erase(0, p); return r;
}
std::string Utf8Stream::flush() { const bool cut = !pend_.empty(); pend_.clear(); return cut ? "\xEF\xBF\xBD" : ""; }

}  // namespace mk
