// Cuts texts the way the reference tokenizers do, with a small vocabulary in which a missing cut and one too many both show.
// The expected pieces come from the tokenizers library (Qwen4: from the pattern in its tokenizer).
#include <cstdio>
#include <map>
#include <random>

#include "pack.h"
#include "tokenizer.h"

using namespace mk;

namespace {
int bad = 0;
void check(const std::string& what, bool ok) { if (!ok) { std::printf("FAILED: %s\n", what.c_str()); bad++; } }

std::string escaped(std::string_view bytes) {  // the way GPT-2 writes bytes
    static const auto table = [] { std::vector<std::string> t; int extra = 256; for (int b = 0; b < 256; b++) { const int c = (b >= 33 && b <= 126) || (b >= 161 && b <= 172) || b >= 174 ? b : extra++; t.push_back(c < 128 ? std::string(1, (char)c) : std::string{char(0xC0 | c >> 6), char(0x80 | (c & 63))}); } return t; }();
    std::string r; for (char c : bytes) r += table[(uint8_t)c]; return r;
}
std::vector<std::string> cut(const std::string& s) { std::vector<std::string> r(1); for (char c : s) if (c == '|') r.emplace_back(); else r.back() += c; return r; }

struct Vocabulary {
    PackDir d; std::map<std::string, int> id; std::vector<std::pair<std::string, std::string>> merges; std::map<std::pair<std::string, std::string>, int> rank;
    explicit Vocabulary(const std::string& rule) { d.texts = {{"tokenizer", "gpt2"}, {"splitting", rule}}; for (int b = 0; b < 256; b++) add(std::string(1, (char)b)); }
    void add(const std::string& s) { if (id.emplace(s, (int)d.tokens.size()).second) { d.tokens.push_back(escaped(s)); d.token_types.push_back(1); } }
    void merge(const std::string& a, const std::string& b) { if (rank.emplace(std::pair(a, b), (int)merges.size()).second) { merges.push_back({a, b}); d.merges.push_back(escaped(a) + " " + escaped(b)); add(a + b); } }
    std::vector<int> encode(const std::string& piece) const {  // slowly and by definition
        std::vector<std::string> v; for (char c : piece) v.emplace_back(1, c);
        for (;;) {
            int best = 1 << 30; size_t at = 0; for (size_t i = 0; i + 1 < v.size(); i++) if (auto r = rank.find({v[i], v[i + 1]}); r != rank.end() && r->second < best) { best = r->second; at = i; }
            if (best == 1 << 30) break;
            v[at] += v[at + 1]; v.erase(v.begin() + at + 1);
        }
        std::vector<int> r; for (auto& s : v) r.push_back(id.at(s)); return r;
    }
};
void pieces(const std::string& rule, const std::string& text, const std::string& want) {
    const auto p = cut(want); Vocabulary v(rule); for (size_t i = 1; i < p.size(); i++) v.merge({p[i - 1].back()}, {p[i][0]});  // what must not happen comes first
    std::vector<int> ids; for (auto& s : p) for (size_t i = 1; i < s.size(); i++) v.merge(s.substr(0, i), {s[i]});
    std::vector<int> whole; for (auto& s : p) { for (int i : v.encode(s)) ids.push_back(i); whole.push_back(v.id.at(s)); }  // some rules take a piece that is a token as it is
    Tokenizer t; t.init(v.d); const auto got = t.encode(text); if (got == ids || got == whole) return;
    std::string g; for (int i : got) g += (g.empty() ? "" : "|") + std::string(t.bytes(i)); check(rule + ": want " + want + "\n   got tokens " + g, false);
}
}  // namespace

int main() {
    struct Case { std::string text; std::vector<std::pair<std::vector<std::string>, std::string>> want; };
    const std::vector<Case> cases = {
        {"I'M it's DON'T 'll he'ſ ''s x'sy", {
            {{"falcon-h1"}, "I|'|M| it|'|s| DON|'|T| |'|ll| he|'|ſ| |''|s| x|'|sy"},
            {{"qwen4", "qwen35", "qwen2", "llama-bpe", "seed-coder", "minicpm5"}, "I|'M| it|'s| DON|'T| '|ll| he|'ſ| ''|s| x|'s|y"},
            {{"tekken"}, "I|'M| it|'s| DON|'T| '|ll| he|'ſ| ''|s| x|'sy"},
            {{"gpt-4o"}, "I'M| it's| DON'T| '|ll| he'ſ| ''|s| x's|y"},
            {{"gpt-2", "olmo", "smollm"}, "I|'|M| it|'s| DON|'|T| '|ll| he|'|ſ| ''|s| x|'s|y"},
            {{"falcon3"}, "I|'|M| it|'|s| DON|'|T| |'|ll| he|'|ſ| |''|s| x|'|sy"},
            {{"deepseek-v3"}, "I|'M| it|'s| DON|'T| '|ll| he|'|ſ| ''|s| x|'sy"},
            {{"deepseek-llm", "deepseek-coder"}, "I|'|M| it|'|s| DON|'|T| '|ll| he|'|ſ| ''|s| x|'|sy"}}},
        {"a  b \n c\n\n  d \t\r\n\u3000\u3000e   ", {
            {{"falcon-h1"}, "a| | b| \n| c|\n\n| | d| \t\r\n|\u3000|\u3000e|   "},
            {{"qwen4", "qwen35", "qwen2", "llama-bpe", "tekken", "gpt-4o", "seed-coder", "minicpm5", "deepseek-v3"}, "a| | b| \n| c|\n\n| | d| \t\r\n|\u3000|\u3000e|   "},
            {{"gpt-2", "olmo", "smollm", "falcon3"}, "a| | b| \n| c|\n\n | d| \t\r\n\u3000|\u3000|e|   "},
            {{"deepseek-llm", "deepseek-coder"}, "a| | b| |\n| c|\n|\n| | d| \t|\r|\n|\u3000|\u3000|e|   "}}},
        {"x 12345  67 ٣٤٥½ v2.0", {
            {{"falcon-h1"}, "x| |1|2|3|4|5| | |6|7| |٣|٤|٥|½| v|2|.|0"},
            {{"qwen4", "qwen35", "qwen2", "tekken", "seed-coder"}, "x| |1|2|3|4|5| | |6|7| |٣|٤|٥|½| v|2|.|0"},
            {{"llama-bpe", "gpt-4o"}, "x| |123|45| | |67| |٣٤٥|½| v|2|.|0"},
            {{"minicpm5", "deepseek-v3"}, "x| |123|45|  |67| |٣٤٥|½| v|2|.|0"},
            {{"gpt-2", "olmo"}, "x| 12345| | 67| ٣٤٥½| v|2|.|0"},
            {{"smollm", "deepseek-llm", "deepseek-coder"}, "x| |1|2|3|4|5|  |6|7| |٣|٤|٥|½| v|2|.|0"},
            {{"falcon3"}, "x| |1|2|3|4|5| | |6|7| \331\243\331\244\331\245\302|\275| v|2|.|0"}}},
        {"getURLForID ABc Éa ǅx A\u0345B \u0301C o\u0301K's", {
            {{"falcon-h1"}, "get|URLFor|ID| ABc| Éa| ǅx| A\u0345|B| \u0301|C| o\u0301|K|'|s"},
            {{"qwen4", "deepseek-v3"}, "getURLForID| ABc| Éa| ǅx| A\u0345B| \u0301C| o\u0301K|'s"},
            {{"qwen35"}, "getURLForID| ABc| Éa| ǅx| A\u0345B| \u0301C| óK|'s"},
            {{"qwen2", "seed-coder"}, "getURLForID| ABc| Éa| ǅx| A|\u0345B| \u0301|C| óK|'s"},
            {{"llama-bpe", "minicpm5"}, "getURLForID| ABc| Éa| ǅx| A|\u0345B| \u0301|C| o|\u0301K|'s"},
            {{"tekken"}, "get|URLFor|ID| ABc| Éa| ǅx| A\u0345|B| \u0301|C| o\u0301|K|'s"},
            {{"gpt-4o"}, "get|URLFor|ID| ABc| Éa| ǅx| A\u0345|B| \u0301|C| o\u0301|K's"},
            {{"gpt-2", "smollm"}, "getURLForID| ABc| Éa| ǅx| A|\u0345|B| \u0301|C| o|\u0301|K|'s"},
            {{"olmo"}, "getURLForID| ABc| Éa| ǅx| A|\u0345|B| \u0301|C| óK|'s"},
            {{"falcon3", "deepseek-coder"}, "getURLForID| ABc| Éa| ǅx| A|\u0345|B| \u0301|C| o|\u0301|K|'|s"},
            {{"deepseek-llm"}, "getURLForID| ABc| É|a| ǅ|x| A|\u0345|B| \u0301|C| o|\u0301|K|'|s"}}},
        {"か\u3099き ア・イ漢字ー、 。です㌔ｶﾞ", {
            {{"falcon-h1"}, "か\u3099き| ア|・|イ漢字ー|、| |。|です|㌔ｶﾞ"},
            {{"qwen4", "tekken", "gpt-4o"}, "か\u3099き| ア|・イ漢字ー|、| 。|です|㌔ｶﾞ"},
            {{"qwen35", "qwen2", "seed-coder"}, "がき| ア|・イ漢字ー|、| 。|です|㌔ｶﾞ"},
            {{"llama-bpe", "minicpm5"}, "か|\u3099き| ア|・イ漢字ー|、| 。|です|㌔ｶﾞ"},
            {{"gpt-2", "smollm"}, "か|\u3099|き| ア|・|イ漢字ー|、| 。|です|㌔|ｶﾞ"},
            {{"olmo"}, "がき| ア|・|イ漢字ー|、| 。|です|㌔|ｶﾞ"},
            {{"falcon3"}, "か|\u3099|き| ア|・|\343\202\244\346|\274|\242\345\255\227\343\203|\274|、| |。|です|㌔|\357|\275|\266\357|\276|\236"},
            {{"deepseek-v3"}, "か\u3099き| |ア|・|イ漢字ー|、| 。|です|㌔|ｶﾞ"},
            {{"deepseek-llm"}, "か\u3099き| |ア・イ漢字ー|、| |。|です㌔|ｶﾞ"},
            {{"deepseek-coder"}, "か|\u3099|き| |ア|・|イ漢字ー|、| |。|です|㌔|ｶﾞ"}}},
        {"!!\u0301a --\r\n //\n/ #tag $$$ (x) ¿é", {
            {{"falcon-h1"}, "!!|\u0301a| |--|\r\n| |//|\n|/| |#|tag| |$$$| |(|x|)| |¿|é"},
            {{"qwen4", "qwen35", "deepseek-v3"}, "!!|\u0301a| --\r\n| //\n|/| #|tag| $$$| (|x|)| ¿|é"},
            {{"qwen2", "llama-bpe", "minicpm5"}, "!!\u0301|a| --\r\n| //\n|/| #|tag| $$$| (|x|)| ¿|é"},
            {{"tekken", "gpt-4o"}, "!!\u0301|a| --\r\n| //\n/| #|tag| $$$| (|x|)| ¿|é"},
            {{"seed-coder", "gpt-2", "olmo", "smollm"}, "!!\u0301|a| --|\r\n| //|\n|/| #|tag| $$$| (|x|)| ¿|é"},
            {{"falcon3"}, "!!|\u0301|a| |--|\r\n |//|\n|/| |#|tag| |$$$| |(|x|)| |¿|é"},
            {{"deepseek-llm", "deepseek-coder"}, "!!|\u0301|a| --|\r|\n| //|\n|/| #|tag| $$$| (|x|)| ¿|é"}}},
        {"\001\001a\u200b\u200b! 👍🏽\u200d👩 \ufe0f1", {
            {{"falcon-h1"}, "\001\001|a|\u200b\u200b|!| 👍🏽\u200d👩| \ufe0f|1"},
            {{"qwen4", "qwen35", "qwen2", "llama-bpe", "tekken", "gpt-4o", "seed-coder", "minicpm5", "gpt-2", "olmo", "smollm"}, "\001\001|a|\u200b\u200b!| 👍🏽\u200d👩| \ufe0f|1"},
            {{"falcon3"}, "\001\001|a|\u200b\u200b|!| \360\237\221\215\360\237\217|\275|\u200d👩| \ufe0f|1"},
            {{"deepseek-v3"}, "\001|\001a|\u200b\u200b|!| 👍🏽|\u200d|👩| \ufe0f|1"},
            {{"deepseek-llm", "deepseek-coder"}, "\001\001|a|\u200b\u200b|!| 👍🏽|\u200d|👩 \ufe0f|1"}}}
    };
    for (auto& c : cases) for (auto& [rules, want] : c.want) for (auto& r : rules) pieces(r, c.text, want);

    // Bytes that are not UTF-8 become U+FFFD, the same number of times as everywhere else; also when they come one by one.
    const std::string broken = "a\xFF\xE3\x81z\xED\xA0\x80\xF0\x9F\x98\xC0\x80\xE3\x81", mended = "a\uFFFD\uFFFDz\uFFFD\uFFFD\uFFFD\uFFFD\uFFFD\uFFFD\uFFFD";
    { Vocabulary v("gpt-2"); Tokenizer t; t.init(v.d); check("invalid text", t.decode(t.encode(broken)) == mended); }
    std::mt19937 rng(1); const std::string mixed = broken + "日本語 か\u3099 👨\u200d👩\u200d👧 é\n" + broken;
    for (int k = 0; k < 200; k++) { Utf8Stream u; std::string r; for (size_t p = 0; p < mixed.size();) { const size_t n = 1 + rng() % (k % 5 + 1); const std::string x = u.push(std::string_view(mixed).substr(p, n)); p += n; check("whole characters only", valid_utf8(x)); r += x; } check("text in parts", r + u.flush() == Utf8Stream().push(mixed) + "\uFFFD"); }

    // Merging, against the definition: random vocabularies whose merges begin and end anywhere in a character.
    for (int k = 0; k < 300; k++) {
        const char* const letters[] = {"a", "é", "か", "が", "漢", "𠮷", "ß", "한"}; const auto word = [&](int n) { std::string s; for (int i = 0; i < n; i++) s += letters[rng() % (k % 8 + 1)]; return s; };
        Vocabulary v("gpt-2"); for (int i = 0; i < 400; i++) { const std::string s = word(4); const size_t p = rng() % s.size(), n = 2 + rng() % 6, m = 1 + rng() % (n - 1); if (p + n <= s.size() && v.id.count(s.substr(p, m)) && v.id.count(s.substr(p + m, n - m))) v.merge(s.substr(p, m), s.substr(p + m, n - m)); }
        Tokenizer t; t.init(v.d); for (int i = 0; i < 20; i++) { const std::string s = word(1 + rng() % 12); if (t.encode(s) != v.encode(s)) { check("merging " + s, false); break; } }
    }

    // Damaged vocabularies: what makes no sense is never used, but does no harm.
    for (const char* kind : {"gpt2", "llama", "gemma4"}) {
        PackDir d; d.texts["tokenizer"] = kind; const auto add = [&](const std::string& s, int type) { d.tokens.push_back(s); d.token_types.push_back(type); };
        for (const char* s : {"", "a", "b", "ab", "\xE3", "\xF0\x9F", "漢", "a"}) for (int type : {1, 3, 4, 77}) add(s, type);
        for (const char* s : {"<0x", "", "<0xZZ>", "<0x-1>", "<0x412>", "<0x41>"}) add(s, 6);
        d.merges = {"", " ", "a", "a b", "a ", " b", "a zzz", "\xE3 \xFF", "漢 a"}; d.token_scores = {-1, -2.5f};
        Tokenizer t; t.init(d); for (const std::string s : {"", "ab", "Aab漢", "\xE3", "\n"}) for (int i : t.encode(s)) check("ids of a damaged vocabulary", i >= 0 && i < t.size());
        check("a byte", t.bytes(t.size() - 1) == (kind == std::string("gpt2") ? "<0x41>" : "A") && t.name(1 << 20).empty());
    }

    // What marks the parts of a conversation is found in the layout only, also if the vocabulary holds it as a mere addition.
    {
        Vocabulary v("qwen2"); v.d.texts["chat_template"] = "{{ '<answer>' }}"; std::string all; std::vector<int> seen;
        for (const char* s : {"<think>", "<answer>", "<|x|>", "<b>", "   ", "<|end|>"}) { v.d.tokens.push_back(s); v.d.token_types.push_back(s == std::string("<|end|>") ? 3 : 4); all += s; }
        Tokenizer t; t.init(v.d); const auto ids = t.encode(all); for (int i : ids) if (i > 255) seen.push_back(i - 256);
        check("marks in a text", seen == std::vector<int>{3, 4} && t.decode(ids) == all); size_t n = 0; for (int i = 256; i < t.size(); i++) check("marks in the layout", t.special_at(v.d.tokens[i] + "a", n) == i && t.name(i) == v.d.tokens[i] && t.is_mark(i) == (i != 259 && i != 260));
        check("marks that can be seen", t.bytes(256) == "<think>" && t.bytes(261).empty());
    }

    // The composed form.
    for (auto [from, to] : {std::pair{"e\u0301", "é"}, {"か\u3099ハ\u309A", "がパ"}, {"a\u0323\u0302 a\u0302\u0323", "ậ ậ"}, {"\u1112\u1161\u11AB", "한"}, {"\uFA19\u2126", "神Ω"}, {"\u0958", "\u0915\u093C"}, {"\u0301\u0301a", "\u0301\u0301a"}, {"q\u0307\u0323", "q\u0323\u0307"}, {"\u0616\u08D3", "\u0616\u08D3"}, {"\u0344", "\u0308\u0301"}, {"漢字", "漢字"}}) check(std::string("composed ") + from, composed(from) == to && is_composed(from) == (std::string(from) == to && std::string(from) != "\u0301\u0301a" && std::string(from) != "\u0616\u08D3"));

    // SentencePiece: by rank and by likelihood.
    { PackDir d; d.texts["tokenizer"] = "llama"; const auto add = [&](const std::string& s, float score, int type = 1) { d.tokens.push_back(s); d.token_scores.push_back(score); d.token_types.push_back(type); return (int)d.tokens.size() - 1; };
      const int s = add("<s>", 0, 3); int byte[256]; for (int b = 0; b < 256; b++) { char x[8]; std::snprintf(x, sizeof x, "<0x%02X>", b); byte[b] = add(x, 0, 6); }
      const int a = add("a", -9), b = add("b", -8), gap = add("▁", -7), ab = add("ab", -2), gap_a = add("▁a", -1), aa = add("aa", -3), tag = add("<t>", 0, 4), many = add("aaaa", -4); Tokenizer t; t.init(d);
      check("ranks", t.encode("ab aab") == std::vector<int>{gap_a, b, gap_a, ab} && t.encode("aaaa▁") == std::vector<int>{gap_a, aa, a, gap}); check("unknown characters and forged tokens", t.encode("é<s>") == std::vector<int>{gap, byte[0xC3], byte[0xA9], byte['<'], byte['s'], byte['>']});
      check("added tokens", t.encode("<t>ab<t>") == std::vector<int>{tag, gap_a, b, tag} && t.special("<s>") == s && t.name(s) == "<s>" && t.bytes(s).empty() && t.decode({gap_a, tag, byte[10]}) == " a<t>\n");
      d.token_scores[ab] = -2.5f; d.ints["add_space_prefix"] = {0}; Tokenizer u; u.init(d); check("likelihood", u.encode("aaaab") == std::vector<int>{many, b}); check("likelihood, unknown", u.encode("aaaaé") == std::vector<int>{many, byte[0xC3], byte[0xA9]}); }
    std::printf(bad ? "%d failed\n" : "all passed\n", bad); return bad != 0;
}
