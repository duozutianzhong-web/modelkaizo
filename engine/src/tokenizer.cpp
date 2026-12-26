#include "tokenizer.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <deque>
#include <functional>
#include <initializer_list>
#include <stdexcept>
#include <unordered_map>

#include "pack.h"

namespace mk {

namespace {
constexpr uint32_t kNever = 0xFFFFFFFF; constexpr int kEnd = 256;  // kEnd: besides the kinds of characters
uint64_t mix(uint64_t h) { h *= 0x9E3779B97F4A7C15ull; return h ^ h >> 32; }
uint64_t hash_of(std::string_view s) {
    const char* p = s.data(); const size_t n = s.size(); uint64_t h = n, x = 0;
    if (n >= 8) { for (size_t i = 0; i + 8 < n; i += 8) { std::memcpy(&x, p + i, 8); h = mix(h ^ x); } std::memcpy(&x, p + n - 8, 8); }
    else if (n >= 4) { uint32_t a, b; std::memcpy(&a, p, 4); std::memcpy(&b, p + n - 4, 4); x = uint64_t(a) << 32 | b; }
    else if (n) x = uint64_t((uint8_t)p[0]) << 16 | uint64_t((uint8_t)p[n / 2]) << 8 | (uint8_t)p[n - 1];
    return mix(h ^ x);
}
size_t slot_of(uint64_t hash, size_t slots) { return size_t((hash & 0xFFFFFFFF) * slots >> 32); }
uint64_t pair_of(int a, int b) { return mix(uint64_t(uint32_t(a)) << 32 | uint32_t(b)); }
size_t pair_bit(const char* before, const char* p) { return size_t(mix(uint64_t(utf8_char(before)) << 32 | utf8_char(p)) & 0xFFFFF); }  // two neighbouring characters
void plain_spaces(std::string_view s, std::string& to) { for (size_t p = 0, q; p < s.size(); p = q + 3) { q = std::min(s.find("\u2581", p), s.size()); to.append(s, p, q - p); if (q < s.size()) to += ' '; } }  // SentencePiece writes a space as U+2581
bool line_break(char c) { return c == '\r' || c == '\n'; }
// Many vocabularies hold such tokens as mere additions: HTML and runs of spaces, which are part of the text, but also marks of the chat layout.
bool marks_layout(const std::string& t, const std::string& chat_template) {
    if (t.size() < 3 || (t[0] != '<' && t[0] != '[')) return false;
    for (const char* a : {"<|", "<\uFF5C", "<think>", "</think>", "<tool_call>", "</tool_call>", "<tool_response>", "</tool_response>"}) if (t.starts_with(a)) return true;
    return chat_template.find(t) != t.npos;
}

struct Scan {
    const CharKinds& K; const char* end;
    int kind(const char* p) const { return p >= end ? kEnd : K[utf8_char(p)]; }
    static const char* next(const char* p) { return p + utf8_length(*p); }
    const char* run(const char* p, int any) const { while (kind(p) & any) p = next(p); return p; }
    const char* run_without(const char* p, int any) const { while (!(kind(p) & (any | kEnd))) p = next(p); return p; }
    const char* line_breaks(const char* p) const { while (p < end && line_break(*p)) p++; return p; }
    template <class F> const char* run_of(const char* p, F&& is) const { while (p < end && is(utf8_char(p))) p = next(p); return p; }
    // The end of 's, 't, 'm, 'd, 're, 've or 'll at p, or p. Regardless of case, the long s counts as an s.
    const char* contraction(const char* p, bool any_case) const {
        if (end - p < 2 || *p != '\'') return p;
        const char f = any_case ? 32 : 0, a = p[1] | f, b = end - p > 2 ? p[2] | f : 0;
        if (a == 's' || a == 't' || a == 'm' || a == 'd') return p + 2;
        if ((a == 'r' && b == 'e') || (a == 'v' && b == 'e') || (a == 'l' && b == 'l')) return p + 3;
        return any_case && end - p > 2 && !std::memcmp(p + 1, "\xC5\xBF", 2) ? p + 3 : p;
    }
    // White space: up to its last line break, or else without its last character, which goes with what follows.
    const char* blank(const char* p, bool to_break) const {
        const char *last = p, *q = p, *line = nullptr; while (kind(q) & SPACE) { if (line_break(*q)) line = q + 1; last = q; q = next(q); }
        return to_break && line ? line : q == end || last == p ? q : last;
    }
    // Words that also end where upper case follows lower case: [upper]*[lower]+ or else [upper]+[lower]*; letters without case and marks are both.
    const char* cased_word(const char* p, bool strict) const {
        const char *a = p, *back = nullptr;
        for (int k; (k = kind(a)) & (LETTER | MARK) && !(k & LOWER); ) { a = next(a); if (!(k & UPPER)) back = a; }
        if (!strict) return a;
        const char* e = a; for (int k; (k = kind(e)) & (LETTER | MARK) && !(k & UPPER); ) e = next(e);
        return e > a ? e : back ? back : p;
    }
};
bool kana_or_kanji(uint32_t c) { return (c >= 0x4E00 && c <= 0x9FA5) || (c >= 0x3040 && c <= 0x30FF); }
// DeepSeek's older rules name their characters one by one. The cased letters they leave out, and what they take for a sign:
bool left_out(uint32_t c) {
    for (const auto& [lo, hi] : {std::pair{0x560u, 0x588u}, {0x10C7u, 0x10FFu}, {0x1C80u, 0x1C8Fu}, {0x2D00u, 0x2D2Fu}, {0xA790u, 0xAB6Fu}, {0x10570u, 0x105BFu}, {0x10D50u, 0x10D8Fu}, {0x16E40u, 0x1DFFFu}}) if (c >= lo && c <= hi) return true;
    return false;
}
bool sign(uint32_t c) { return (c > 32 && c < 127 && (c < '0' || c > '9')) || (c >= 0xFF01 && c <= 0xFF5E && (c < 0xFF10 || c > 0xFF19)) || (c >= 0x2018 && c <= 0x201F) || (c >= 0x3000 && c <= 0x3002); }
}  // namespace

// The end of the piece that starts at p, or p if none does. The patterns' alternatives are tried in order:
//  WORDS     (?i:'s|'t|'re|'ve|'m|'ll|'d) | [^\r\n\p{L}\p{N}]?\p{L}+ | \p{N}{1,digits} | ?[^\s\p{L}\p{N}]+[\r\n]* | \s*[\r\n]+ | \s+(?!\S) | \s+
//  GPT2      's|'t|'re|'ve|'m|'ll|'d | ?\p{L}+ | ?\p{N}+ | ?[^\s\p{L}\p{N}]+ | \s+(?!\S) | \s+
//  DEEPSEEK  [ASCII punctuation][A-Za-z]+ | [^\r\n\p{L}\p{P}\p{S}]?[\p{L}\p{M}]+ | ?[\p{P}\p{S}]+[\r\n]* | \s*[\r\n]+ | \s+(?!\S) | \s+
const char* Tokenizer::match(const Step& s, const char* p, const char* end) const {
    if (s.kind == Step::DIGIT_BYTES) return (*p >= '0' && *p <= '9') || (*p && std::strchr("\xB2\xB3\xB9\xBC\xBD\xBE", *p)) ? p + 1 : p;  // the reference looks for digits after writing bytes as characters, ² and ½ among them
    const Scan c{CharKinds::get(), end}; const int k = c.kind(p); const char* e = p;
    const char* const after = *p == ' ' ? p + 1 : p;            // " ?"
    const char* const spaced = k & SPACE ? Scan::next(p) : p;   // "\s?"
    const auto found = [&](const char* from, const char* to) { return to > from ? to : p; };
    switch (s.kind) {
        case Step::WORDS: {
            const int word = s.marks || s.by_case ? LETTER | MARK : LETTER; const bool lead = !(k & (LETTER | NUMBER)) && !line_break(*p); const char* const q = Scan::next(p);
            if (s.contractions && (e = c.contraction(p, true)) > p) return e;
            if (!s.by_case) {
                if (lead && c.kind(q) & word) return c.run(q, word);
                if (k & word) return c.run(p, word);
            } else {
                for (const bool strict : {true, false}) for (const char* from : {lead ? q : p, p}) if (e == p) e = found(from, c.cased_word(from, strict));
                if (e > p) return s.suffix ? c.contraction(e, true) : e;
            }
            if (k & NUMBER) { for (int i = 0; i < s.digits && c.kind(e) & NUMBER; i++) e = Scan::next(e); return e; }
            if (e = c.run_without(after, SPACE | NUMBER | (s.marks ? word : LETTER)); e > after) { if (s.breaks) while (e < end && (line_break(*e) || (s.slash && *e == '/'))) e++; return e; }
            return c.blank(p, true);
        }
        case Step::GPT2:
            if (e = c.contraction(p, false); e > p) return e;
            for (const int kind : {LETTER, NUMBER}) if (e = c.run(after, kind); e > after) return e;
            if (e = c.run_without(after, SPACE | LETTER | NUMBER); e > after) return e;
            return c.blank(p, false);
        case Step::DEEPSEEK: {
            const auto latin = [](uint32_t x) { return (x | 32) >= 'a' && (x | 32) <= 'z'; }; const char* const q = Scan::next(p);
            if (k & (PUNCTUATION | SYMBOL) && (uint8_t)*p < 128) if (e = c.run_of(q, latin); e > q) return e;
            if (!(k & (LETTER | PUNCTUATION | SYMBOL)) && !line_break(*p) && c.kind(q) & (LETTER | MARK)) return c.run(q, LETTER | MARK);
            if (k & (LETTER | MARK)) return c.run(p, LETTER | MARK);
            if (e = c.run(after, PUNCTUATION | SYMBOL); e > after) return s.breaks ? c.line_breaks(e) : e;
            return !s.breaks && line_break(*p) ? p + 1 : c.blank(p, s.breaks);
        }
        case Step::NUMBERS: for (int i = 0; i < s.digits && c.kind(e) & NUMBER; i++) e = Scan::next(e); return e;
        case Step::KANA_KANJI: return c.run_of(p, kana_or_kanji);
        case Step::PUNCTUATION_RUN: while (c.kind(e) & (PUNCTUATION | SYMBOL) && (c.kind(e) & PUNCTUATION || (uint8_t)*e < 128)) e = Scan::next(e); return e;
        case Step::BREAK: return line_break(*p) ? p + 1 : p;
        case Step::SPACED_CASED: return found(spaced, c.run_of(spaced, [&](uint32_t x) { return c.K[x] & (UPPER | LOWER) && !left_out(x); }));
        case Step::SPACED_LETTERS: return found(spaced, c.run(spaced, LETTER));
        case Step::SPACED_PUNCTUATION: return found(spaced, c.run(spaced, PUNCTUATION));
        case Step::SPACED_SIGNS: if (e = c.run_of(spaced, sign); e > spaced) return e; return c.run_of(p, sign);
        case Step::TRAILING_SPACE: return end;  // split() begins there
        case Step::EAST: return c.run_of(p, [](uint32_t x) { return (x >= 0x800 && x <= 0x9FA5) || (x >= 0xAC00 && x <= 0xD7FF); });
        case Step::DIGIT_BYTES: break;
    }
    return e;
}

void Tokenizer::set_rule(const std::string& name) {
    const auto is = [&](std::initializer_list<const char*> l) { return std::find(l.begin(), l.end(), name) != l.end(); };
    Step words, digits; digits.kind = Step::NUMBERS; const auto runs = [&](std::initializer_list<Step::Kind> l) { steps_.clear(); for (auto k : l) { Step s = digits; s.kind = k; steps_.push_back(s); } };
    if (name.empty() || name == "qwen4") words.marks = whole_ = true;  // empty: packed when Qwen4 was the only kind of model
    else if (name == "qwen35") words.marks = compose_ = true;
    else if (is({"qwen2", "deepseek-r1-qwen", "megrez", "kormo", "f2llmv2"})) compose_ = true;
    else if (is({"hunyuan", "grok-2", "domyn-edge"})) whole_ = true;
    else if (is({"stablelm2", "solar-open"})) {}
    else if (name == "ufakzeka") words.contractions = false;
    else if (name == "seed-coder") { compose_ = true; words.breaks = false; }
    else if (is({"llama3", "llama-v3", "llama-bpe", "smaug-bpe", "lfm2", "glm4", "glm5", "chatglm-bpe"})) { words.digits = 3; whole_ = true; }
    else if (is({"dbrx", "midm-2.0"})) words.digits = 3;
    else if (is({"tekken", "pixtral"})) { words.by_case = words.slash = whole_ = true; words.contractions = false; }
    else if (is({"gpt-4o", "llama4", "kanana2", "gigachat", "inkling2"})) { words.digits = 3; words.by_case = words.slash = words.suffix = true; words.contractions = false; whole_ = name == "inkling2"; }
    else if (name == "minicpm5") { digits.digits = words.digits = 3; steps_ = {digits, words}; }
    else if (is({"deepseek-v3", "hunyuan-dense", "joyai-llm"})) { digits.digits = 3; runs({Step::NUMBERS, Step::KANA_KANJI, Step::DEEPSEEK}); }
    else if (name == "spark2_5") { digits.breaks = false; runs({Step::NUMBERS, Step::KANA_KANJI, Step::DEEPSEEK}); }
    else if (name == "deepseek-llm") runs({Step::BREAK, Step::SPACED_CASED, Step::SPACED_SIGNS, Step::TRAILING_SPACE, Step::EAST, Step::NUMBERS});
    else if (name == "deepseek-coder") runs({Step::BREAK, Step::SPACED_LETTERS, Step::SPACED_PUNCTUATION, Step::EAST, Step::NUMBERS});
    else if (name == "falcon-h1") { words.by_case = words.slash = true; words.contractions = false; digits.kind = Step::PUNCTUATION_RUN; steps_ = {digits, words}; }
    else if (name == "falcon3") runs({Step::PUNCTUATION_RUN, Step::GPT2, Step::DIGIT_BYTES});
    else if (is({"starcoder", "smollm", "codeshell", "exaone", "command-r"})) { runs({Step::NUMBERS, Step::GPT2}); compose_ = name == "command-r"; }
    else if (is({"refact", "gpt-2", "phi-2", "olmo", "mpt", "exaone4", "trillion", "granite-docling", "a.x-4.0", "mellum", "minerva-7b"})) { runs({Step::GPT2}); compose_ = name == "olmo" || name == "mpt"; }  // refact: what converters call Granite's
    else throw std::runtime_error("unsupported tokenizer rule: " + name);
    if (steps_.empty()) steps_ = {words};
}

void Tokenizer::init(const PackDir& d) {
    const auto& tokens = d.tokens; const std::string model = d.text("tokenizer"), rule = d.text("splitting"), chat = d.text("chat_template"); const int n = (int)tokens.size();
    enum { NORMAL = 1, CONTROL_TOKEN = 3, USER_DEFINED = 4, BYTE = 6 };
    if (model == "llama") {  // scores of pieces are their rank, or the logarithm of how likely they are
        method_ = SCORES; for (int i = 0; i < n && i < (int)d.token_scores.size(); i++) if (i < (int)d.token_types.size() && d.token_types[i] == NORMAL && d.token_scores[i] != std::floor(d.token_scores[i])) method_ = LIKELIEST;
        space_first_ = d.i("add_space_prefix", 1) != 0;
    } else if (model == "gemma4" || rule == "gemma4") method_ = CHARACTERS;
    else if (model.empty() || model == "gpt2") set_rule(rule);
    else throw std::runtime_error("unsupported tokenizer: " + model);

    // GPT-2 writes every byte as a printable character.
    int16_t back[0x144]; std::fill_n(back, 0x144, int16_t(-1)); for (int b = 0, extra = 256; b < 256; b++) back[(b >= 33 && b <= 126) || (b >= 161 && b <= 172) || b >= 174 ? b : extra++] = (int16_t)b;
    const auto plain_bytes = [&](std::string_view t, std::string& to) {  // false if t is not written that way
        const size_t before = to.size(); bool good = valid_utf8(t);
        for (size_t p = 0; good && p < t.size(); p += utf8_length(t[p])) { const uint32_t c = utf8_char(&t[p]); if ((good = c < std::size(back) && back[c] >= 0)) to += (char)back[c]; }
        if (!good) to.resize(before);
        return good;
    };
    const auto hex = [](char c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; };
    std::vector<int> pieces, added, special; at_.assign(1, 0); role_.assign(n, UNUSED); std::fill_n(byte_id_, 256, -1);
    for (int i = 0; i < n; i++, at_.push_back((uint32_t)text_.size())) {
        const std::string& t = tokens[i]; const int type = i < (int)d.token_types.size() ? (int)d.token_types[i] : NORMAL; int byte = -1;
        if (method_ != BYTES && (type == BYTE || method_ == CHARACTERS) && t.size() == 6 && !t.compare(0, 3, "<0x") && t[5] == '>' && hex(t[3]) >= 0 && hex(t[4]) >= 0) byte = hex(t[3]) * 16 + hex(t[4]);
        if (type == USER_DEFINED && !t.empty()) role_[i] = marks_layout(t, chat) ? LAYOUT : ADDED; else if (type == NORMAL || type == BYTE) role_[i] = PIECE; else if (type == CONTROL_TOKEN) role_[i] = CONTROL; else continue;
        if (byte >= 0) { text_ += (char)byte; byte_id_[byte] = i; continue; }
        const bool escaped = method_ == BYTES && role_[i] == PIECE, good = escaped ? plain_bytes(t, text_) : valid_utf8(t);
        if (method_ != BYTES) plain_spaces(t, text_); else if (!escaped || !good) text_ += t;
        if (t.empty() || !good) continue;  // can be written, but never found in a text
        if (role_[i] == PIECE || (role_[i] == ADDED && method_ != BYTES)) pieces.push_back(i);
        if (role_[i] == ADDED) added.push_back(i);
        if (role_[i] != PIECE) special.push_back(i);
    }
    index(pieces_, pieces); index(added_, added); index(special_, special);
    bos_first_ = d.i("add_bos_token", model == "llama" || rule.rfind("llama", 0) == 0 || rule == "tekken") != 0;
    if (method_ == BYTES) for (int b = 0; b < 256; b++) { const char c = (char)b; byte_id_[b] = find(pieces_, {&c, 1}, hash_of({&c, 1})); }  // some vocabularies lack a few, which are dropped
    else { inside_.assign(1 << 14, 0); for (int i : pieces) { const std::string_view t = text(i); for (size_t p = 0, q; q = p + utf8_length(t[p]), q < t.size(); p = q) { const size_t b = pair_bit(&t[p], &t[q]); inside_[b >> 6] |= uint64_t(1) << (b & 63); } } }
    if (method_ == LIKELIEST || method_ == SCORES) { score_ = d.token_scores; score_.resize(n); for (float& x : score_) if (std::isnan(x)) throw std::runtime_error("damaged scores in vocabulary"); }
    if (method_ == LIKELIEST) { for (int i : pieces) worst_ = std::min(worst_, score_[i]); return; }
    if (method_ == SCORES) {
        std::sort(pieces.begin(), pieces.end(), [&](int a, int b) { return score_[a] > score_[b]; });
        rank_.assign(n, 0); for (size_t i = 1; i < pieces.size(); i++) rank_[pieces[i]] = rank_[pieces[i - 1]] + (score_[pieces[i]] < score_[pieces[i - 1]]);
        return;
    }
    merges_.assign(d.merges.size() * 3 / 2 + 1, {}); std::string both; size_t bits = 1 << 16; while (bits < merges_.size() * 5) bits *= 2;
    joins_.assign(bits >> 6, 0); std::vector<uint32_t> as_left(n, kNever), as_right(n, kNever);  // the best rank with which a token joins the character after or before it
    for (size_t r = 0; r < d.merges.size(); r++) {
        const std::string& m = d.merges[r]; const size_t gap = m.find(' ', 1); if (gap == std::string::npos) continue;
        both.clear(); const std::string_view a = std::string_view(m).substr(0, gap), b = std::string_view(m).substr(gap + 1); size_t mid;
        if (method_ == BYTES) { if (!plain_bytes(a, both)) continue; mid = both.size(); if (!plain_bytes(b, both)) continue; } else { plain_spaces(a, both); mid = both.size(); plain_spaces(b, both); }
        const auto id = [&](std::string_view s) { return find(pieces_, s, hash_of(s)); }; const std::string_view t = both;
        const int left = id(t.substr(0, mid)), right = id(t.substr(mid)), made = id(t); if (left < 0 || right < 0 || made < 0) continue;
        const uint64_t h = pair_of(left, right); joins_[(h >> 32 & (bits - 1)) >> 6] |= uint64_t(1) << (h >> 32 & 63);
        size_t i = slot_of(h, merges_.size()); while (merges_[i].left >= 0 && (merges_[i].left != left || merges_[i].right != right)) i = i + 1 == merges_.size() ? 0 : i + 1;
        merges_[i] = {left, right, (int)r, made}; if ((both[mid] & 0xC0) != 0x80) for (auto* x : {&as_left[left], &as_right[right]}) *x = std::min(*x, (uint32_t)r);
    }
    if (method_ != BYTES) return;
    // Characters whose bytes always join each other before any of them can join a neighbour: merge() starts from these.
    character_.assign(1 << 16, -1); const auto join = [&](int a, int b) { static const Merge none{-1, -1, -1, -1}; const Merge* m = a < 0 || b < 0 ? nullptr : merge_of(a, b); return m ? *m : none; };
    for (uint32_t x = 0x80; x < 1 << 16; x++) {
        if (x >= 0xD800 && x < 0xE000) continue;
        const bool two = x < 0x800; const int a = byte_id_[two ? 0xC0 | x >> 6 : 0xE0 | x >> 12], b = byte_id_[0x80 | (two ? x & 63 : x >> 6 & 63)], c = two ? -1 : byte_id_[0x80 | (x & 63)]; if (a < 0 || b < 0 || (!two && c < 0)) continue;
        Merge m = join(a, b); uint32_t first = std::min(as_right[a], as_left[two ? b : c]), rank = (uint32_t)m.rank;
        if (!two) {
            const Merge n = join(b, c); const bool front = m.made >= 0 && (n.made < 0 || m.rank < n.rank); const Merge part = front ? m : n; if (part.made < 0) continue;
            m = front ? join(m.made, c) : join(a, n.made); first = std::min(first, front ? as_right[part.made] : as_left[part.made]); rank = (uint32_t)std::max(part.rank, m.rank);
        }
        if (m.made >= 0 && rank < first) character_[x] = m.made;
    }
}

void Tokenizer::index(Index& x, const std::vector<int>& ids) const {
    std::vector<char> has(1); x.starts.assign(1024, 0); x.slots.assign(ids.size() * 2 + 1, {});
    for (int id : ids) {
        const std::string_view t = text(id); const uint64_t h = hash_of(t); size_t i = slot_of(h, x.slots.size()); while (x.slots[i].id >= 0 && text(x.slots[i].id) != t) i = i + 1 == x.slots.size() ? 0 : i + 1;
        x.slots[i] = {uint32_t(h >> 32), id}; if (has.size() <= t.size()) has.resize(t.size() + 1); has[t.size()] = 1;
        for (int c = t.size() > 1 ? (uint8_t)t[1] : 0, e = t.size() > 1 ? c : 255; c <= e; c++) { const size_t k = size_t((uint8_t)t[0]) << 8 | c; x.starts[k >> 6] |= uint64_t(1) << (k & 63); }
    }
    for (size_t l = has.size(); --l > 0;) if (has[l]) x.lengths.push_back((int)l);
}
int Tokenizer::find(const Index& x, std::string_view s, uint64_t hash) const {
    for (size_t i = slot_of(hash, x.slots.size()); x.slots[i].id >= 0; i = i + 1 == x.slots.size() ? 0 : i + 1) if (x.slots[i].tag == uint32_t(hash >> 32) && text(x.slots[i].id) == s) return x.slots[i].id;
    return -1;
}
int Tokenizer::longest(const Index& x, std::string_view s, size_t& length) const {
    if (s.empty() || !x.may_start(s)) return -1;
    for (int l : x.lengths) if (size_t(l) <= s.size()) if (const int id = find(x, s.substr(0, l), hash_of(s.substr(0, l))); id >= 0) { length = l; return id; }
    return -1;
}
int Tokenizer::special_at(std::string_view s, size_t& length) const { return longest(special_, s, length); }
int Tokenizer::special(std::string_view n) const { return find(special_, n, hash_of(n)); }
const Tokenizer::Merge* Tokenizer::merge_of(int left, int right) const {
    const uint64_t h = pair_of(left, right); if (!(joins_[(h >> 32 & (joins_.size() * 64 - 1)) >> 6] >> (h >> 32 & 63) & 1)) return nullptr;
    for (size_t i = slot_of(h, merges_.size()); merges_[i].left >= 0; i = i + 1 == merges_.size() ? 0 : i + 1) if (merges_[i].left == left && merges_[i].right == right) return &merges_[i];
    return nullptr;
}

struct Tokenizer::Work {
    struct Symbol { int id; uint32_t at; int prev, next; uint32_t rank; int made; };  // rank and made: of joining it with the next one
    struct Path { float score; uint32_t from; int id; };
    struct Seen { const char* p = nullptr; uint32_t length = 0, count = 0; size_t out = 0; };
    std::vector<Symbol> v; std::vector<uint64_t> heap; std::vector<Path> best;
    std::vector<Seen> seen;            // pieces met before and where their tokens are in the output
    std::deque<std::string> changed;  // text that had to be rewritten first
    float score = 0;                   // likeliest(): of the text so far
};

std::vector<int> Tokenizer::encode(std::string_view text) const {
    Work w; size_t slots = 64; while (slots < text.size() / 16 && slots < 8192) slots *= 2;
    w.seen.resize(slots); std::vector<int> out; size_t from = 0;
    if (!valid_utf8(text)) { Utf8Stream u; std::string t = u.push(text); text = w.changed.emplace_back(t + u.flush()); }
    if (method_ != BYTES && text.find("\u2581") != text.npos) { std::string t; plain_spaces(text, t); text = w.changed.emplace_back(std::move(t)); }
    out.reserve(text.size() / 4 + 8);
    if (!added_.lengths.empty()) for (size_t p = 0, length; p < text.size();) {
        const int id = longest(added_, text.substr(p), length); if (id < 0) { p++; continue; }
        plain(text.substr(from, p - from), w, out); out.push_back(id); from = p += length;
    }
    plain(text.substr(from), w, out); return out;
}
void Tokenizer::plain(std::string_view s, Work& w, std::vector<int>& out) const {
    if (s.empty()) return;
    if (compose_ && !is_composed(s)) s = w.changed.emplace_back(composed(s));
    if (method_ == BYTES) { split(s.data(), s.data() + s.size(), 0, w, out); return; }
    if (space_first_) s = w.changed.emplace_back(" " + std::string(s));
    w.score = 0; const char *p = s.data(), *end = p + s.size();  // cut wherever no token could reach across
    for (const char *q = p, *next; q < end; q = next) {
        next = q + utf8_length(*q); if (next < end) { const size_t b = pair_bit(q, next); if (inside_[b >> 6] >> (b & 63) & 1) continue; }
        piece({p, size_t(next - p)}, w, out); p = next;
    }
}
void Tokenizer::split(const char* p, const char* end, size_t step, Work& w, std::vector<int>& out) const {
    if (step == steps_.size()) { piece({p, size_t(end - p)}, w, out); return; }
    const char* from = p; const Step& s = steps_[step];
    if (s.kind == Step::TRAILING_SPACE) for (p = end; p > from;) { const char* q = p - 1; while ((*q & 0xC0) == 0x80) q--; if (!(CharKinds::get()[utf8_char(q)] & SPACE)) break; p = q; }
    while (p < end) {
        const char* q = match(s, p, end); if (q == p) { p += s.kind == Step::DIGIT_BYTES ? 1 : utf8_length(*p); continue; }
        if (p > from) split(from, p, step + 1, w, out);
        split(p, q, step + 1, w, out); from = p = q;
    }
    if (from < end) split(from, end, step + 1, w, out);
}
void Tokenizer::piece(std::string_view s, Work& w, std::vector<int>& out) const {
    if (method_ == LIKELIEST) { likeliest(s, w, out); return; }
    const uint64_t h = hash_of(s); auto& e = w.seen[h & (w.seen.size() - 1)];
    if (e.length == s.size() && !std::memcmp(e.p, s.data(), s.size())) { for (uint32_t i = 0; i < e.count; i++) { const int id = out[e.out + i]; out.push_back(id); } return; }
    const size_t before = out.size(); const int id = whole_ ? find(pieces_, s, h) : -1;
    if (id >= 0) out.push_back(id); else merge(s, w, out);
    if (s.size() <= 64) e = {s.data(), (uint32_t)s.size(), uint32_t(out.size() - before), before};
}

// Joins neighbouring symbols, best rank first and from the left, until nothing fits any more. BYTES starts from bytes (or the characters they surely make) and
// knows which pairs may join; CHARACTERS starts from whole characters; SCORES does too and joins whatever is in the vocabulary.
void Tokenizer::merge(std::string_view s, Work& w, std::vector<int>& out) const {
    auto& v = w.v; auto& q = w.heap; v.clear(); q.clear();
    if (method_ == BYTES) for (size_t p = 0, l; p < s.size(); p += l) {
        l = utf8_length(s[p]); int id = (uint8_t)s[p] >= 0xC0 && l <= 3 && p + l <= s.size() ? character_[utf8_char(&s[p])] : -1;
        if (id < 0) { l = 1; id = byte_id_[(uint8_t)s[p]]; }
        if (id >= 0) v.push_back({id, 0, 0, 0, 0, 0});
    }
    else for (size_t p = 0, l; p < s.size(); p += l) {
        l = utf8_length(s[p]); const int id = method_ == SCORES && l == s.size() ? -1 : find(pieces_, s.substr(p, l), hash_of(s.substr(p, l)));
        if (id >= 0 || method_ == SCORES) v.push_back({id, (uint32_t)p, 0, 0, 0, 0}); else for (size_t i = 0; i < l; i++) if (const int b = byte_id_[(uint8_t)s[p + i]]; b >= 0) v.push_back({b, 0, 0, 0, 0, 0});
    }
    const int n = (int)v.size(); const auto start = [&](int i) { return i < n ? v[i].at : s.size(); };
    const auto look = [&](int i) {
        auto& a = v[i]; a.rank = kNever; if (a.next >= n) return;
        if (method_ == SCORES) { const auto t = s.substr(a.at, start(v[a.next].next) - a.at); a.made = find(pieces_, t, hash_of(t)); if (a.made >= 0) a.rank = (uint32_t)rank_[a.made]; }
        else if (const Merge* m = merge_of(a.id, v[a.next].id)) { a.rank = (uint32_t)m->rank; a.made = m->made; }
    };
    for (int i = 0; i < n; i++) { v[i].prev = i - 1; v[i].next = i + 1; }
    for (int i = 0; i < n; i++) { look(i); if (v[i].rank != kNever) q.push_back(uint64_t(v[i].rank) << 32 | (uint32_t)i); }
    std::make_heap(q.begin(), q.end(), std::greater<>());
    const auto push = [&](int i) { look(i); if (v[i].rank != kNever) { q.push_back(uint64_t(v[i].rank) << 32 | (uint32_t)i); std::push_heap(q.begin(), q.end(), std::greater<>()); } };
    while (!q.empty()) {
        std::pop_heap(q.begin(), q.end(), std::greater<>()); const uint64_t top = q.back(); q.pop_back(); const int i = (int)(uint32_t)top; auto& a = v[i];
        if (a.rank != uint32_t(top >> 32)) continue;  // no longer true
        a.id = a.made; const int r = a.next; v[r].rank = kNever; a.next = v[r].next; if (a.next < n) v[a.next].prev = i;
        push(i); if (a.prev >= 0) push(a.prev);
    }
    for (int i = 0; i < n; i = v[i].next) {
        if (v[i].id < 0) { const auto t = s.substr(v[i].at, start(v[i].next) - v[i].at); v[i].id = find(pieces_, t, hash_of(t)); if (v[i].id < 0) { for (char c : t) if (const int b = byte_id_[(uint8_t)c]; b >= 0) out.push_back(b); continue; } }
        out.push_back(v[i].id);
    }
}

// The division with the highest sum of scores. A character that is not in the vocabulary costs more than any piece.
// Sums are rounded as SentencePiece does, from the beginning of the text: that decides between divisions that are equally good.
void Tokenizer::likeliest(std::string_view s, Work& w, std::vector<int>& out) const {
    const size_t most = pieces_.lengths.empty() ? 0 : (size_t)pieces_.lengths[0]; auto& best = w.best; best.assign(s.size() + 1, {-INFINITY, 0, -1}); best[0].score = w.score;
    for (size_t p = 0, l; p < s.size(); p += l) {
        l = utf8_length(s[p]); bool alone = false;
        for (size_t e = p; e < s.size() && e - p < most;) {
            e += utf8_length(s[e]); const auto t = s.substr(p, e - p); const int id = find(pieces_, t, hash_of(t)); if (id < 0) continue;
            alone |= e == p + l; if (const float x = best[p].score + score_[id]; x > best[e].score) best[e] = {x, (uint32_t)p, id};
        }
        if (const float x = best[p].score + (worst_ - 10); !alone && x > best[p + l].score) best[p + l] = {x, (uint32_t)p, -1};
    }
    w.score = best[s.size()].score; const size_t from = out.size();
    for (size_t e = s.size(); e > 0; e = best[e].from) if (best[e].id >= 0) out.push_back(best[e].id); else for (size_t i = e; i-- > best[e].from;) if (const int b = byte_id_[(uint8_t)s[i]]; b >= 0) out.push_back(b);
    std::reverse(out.begin() + from, out.end());
}

std::string Tokenizer::decode(const std::vector<int>& ids) const { std::string s; for (int i : ids) s += bytes(i); return s; }

}  // namespace mk
