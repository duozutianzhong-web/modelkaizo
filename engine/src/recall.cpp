#include "recall.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <initializer_list>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

namespace mk {

static constexpr int kUnit = 64;  // tokens: what is counted as one place

namespace {
// The next character of UTF-8 text; full-width, half-width and katakana forms become the usual ones, katakana becomes hiragana.
struct Reader {
    const std::string& s; size_t i = 0;
    uint32_t raw(size_t& p) const {
        const unsigned char b = (unsigned char)s[p]; const int n = b < 0xC0 ? 1 : b < 0xE0 ? 2 : b < 0xF0 ? 3 : 4; uint32_t c = b < 0x80 ? b : b < 0xC0 ? 0 : b & (0x7F >> n);
        for (int k = 1; k < n; k++) c = c << 6 | (p + k < s.size() ? (unsigned char)s[p + k] & 0x3F : 0);
        p += n; return c;
    }
    uint32_t next(bool& katakana) {
        uint32_t c = raw(i); katakana = false; if (c < 0x80) return c;
        if (c >= 0xFF01 && c <= 0xFF5E) return c - 0xFEE0;
        if (c >= 0xFF66 && c <= 0xFF9D) {
            static const char16_t kFull[] = u"ヲァィゥェォャュョッーアイウエオカキクケコサシスセソタチツテトナニヌネノハヒフヘホマミムメモヤユヨラリルレロワン"; c = kFull[c - 0xFF66]; size_t p = i;
            if (p < s.size()) { const uint32_t m = raw(p); if (m == 0xFF9E || m == 0xFF9F) { i = p; c = c == 0x30A6 ? 0x30F4 : c + (m == 0xFF9E ? 1 : 2); } }
        }
        if (c >= 0x30A1 && c <= 0x30F6) { katakana = true; c = c == 0x30F4 ? 0x3076 : c - 0x60; }
        return c;
    }
};
bool is_kanji(uint32_t c) { return c == 0x3005 || (c >= 0x3400 && c <= 0x9FFF) || (c >= 0xAC00 && c <= 0xD7AF) || (c >= 0xF900 && c <= 0xFAFF) || c >= 0x20000; }
bool is_kana(uint32_t c) { return c >= 0x3041 && c <= 0x3096; }

// Cuts off endings, roughly: both sides of a comparison lose the same.
void stem(std::string& w) {
    auto ends = [&](const char* e) { const size_t n = std::strlen(e); return w.size() > n + 2 && w.compare(w.size() - n, n, e) == 0; }; auto cut = [&](size_t n) { w.resize(w.size() - n); };
    auto vowel = [&](size_t from, size_t to) { for (size_t i = from; i < to; i++) if (std::strchr("aeiouy", w[i])) return true; return false; };
    if (w.size() < 4) return;
    if (ends("ies") || ends("ied")) { cut(3); w += 'y'; } else if (ends("sses")) cut(2); else if (ends("s") && !ends("ss") && !ends("us") && !ends("is")) cut(1);
    for (const char* e : {"ing", "ed"}) if (const size_t n = std::strlen(e); ends(e) && vowel(0, w.size() - n)) { cut(n); if (const size_t k = w.size(); k > 3 && w[k - 1] == w[k - 2] && !std::strchr("sz", w[k - 1])) cut(1); break; }
    if (ends("ly")) cut(2);
    if (w.size() > 4) { if (const size_t p = w.find("our", 2); p != std::string::npos) w.erase(p + 1, 1); if (ends("tre")) { cut(2); w += "er"; } if (ends("ise") || ends("yse")) w[w.size() - 2] = 'z'; }
    if (w.size() > 3 && w.back() == 'e') cut(1);
    if (w.size() > 3 && w.back() == 'y') w.back() = 'i';
}
uint64_t hash(const std::string& w) { uint64_t h = 1469598103934665603ull; for (unsigned char c : w) h = (h ^ c) * 1099511628211ull; return (h ^ h >> 29) * 0x9E3779B97F4A7C15ull; }
uint64_t hash(uint32_t a, uint32_t b) { uint64_t h = (uint64_t(a) << 32 | b) * 0x9E3779B97F4A7C15ull; return (h ^ h >> 29) * 0xBF58476D1CE4E5B9ull; }

// f(hash, weight): words, those joined to one name also by themselves (parse_ledger, parseLedger), and pairs of characters.
template <class F> void terms(const std::string& s, F&& f) {
    std::string part, whole; bool lower = false, plain = true, before_kata = false, kata = false; uint32_t before = 0; int parts = 0;
    auto end_part = [&] { if (part.empty()) return; parts++; if (part.size() > 1 || (part[0] >= '0' && part[0] <= '9')) { if (plain) stem(part); f(hash(part), 1.0f); } part.clear(); plain = true; };
    auto end_word = [&] { end_part(); if (parts > 1) f(hash(whole), 1.0f); whole.clear(); parts = 0; };
    for (Reader r{s}; r.i < s.size();) {
        uint32_t c = r.next(kata); const bool upper = c >= 'A' && c <= 'Z'; if (upper) c += 32;
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || (c >= 0xC0 && c < 0x2000)) {
            if (upper && lower) end_part();
            lower = !upper && c >= 'a'; before = 0; plain = plain && c >= 'a' && c <= 'z';
            if (c < 0x80) part += char(c), whole += char(c); else for (int k : {12, 6, 0}) { part += char(0x80 | (c >> k & 0x3F)); whole += part.back(); }
            continue;
        }
        lower = false; if (c == '_') { end_part(); before = 0; continue; }
        end_word(); const bool kana = is_kana(c);
        if (c == 0x30FC && before) continue;  // a long vowel: written or not
        if (!kana && !is_kanji(c)) { before = 0; continue; }
        if (!kana) f(hash(0, c), 0.5f);
        if (before) f(hash(before, c), kana && is_kana(before) ? (kata && before_kata ? 1.0f : 0.25f) : kana || is_kana(before) ? 0.5f : 1.0f);
        before = c; before_kata = kata;
    }
    end_word();
}
}  // namespace

void for_terms(const std::string& text, const std::function<void(uint64_t, float)>& f) { terms(text, f); }

// What only makes a sentence a question, or says nothing about its subject. Overwritten with spaces.
static std::string subject(const std::string& q) {
    static const std::unordered_set<std::string> kWords = [] { std::unordered_set<std::string> r; std::stringstream s(
        "a an the of to in on at for from with by and or but not no is are was were be been being am do does did done have has had having will would shall should can could may might must "
        "i me my mine we us our ours you your yours he him his she her hers it its they them their this that these those there here what which who whom whose when where why how much many "
        "some any all each every than then so if as about into out just also too very please tell say said told mention mentioned remember recall know give get got let s t d ll re ve m don didn "
        "doesn isn wasn aren weren whats wheres whos hows whens again first originally initially now currently latest finally still "
        "hello hi hey ok okay yes yeah thanks thank sorry sure good great perfect nice cool fine write make create show explain describe summarize translate continue go help need want think see look more less "
        "shorter longer simpler better another different mean meant night bye really earlier before ago previously remind suggest recommend ");
        for (std::string w; s >> w;) r.insert(w);
        return r; }();
    static const char* const kPhrases[] = {  // long ones first
        "と言っていましたか", "と言いましたか", "って言ったっけ", "教えてください", "と言ったっけ", "助かりました", "わかりました", "分かりました", "お願いします", "と言っていた", "でしたっけ", "ましたっけ",
        "だったっけ", "でしょうか", "どうすれば", "どうやって", "どうなって", "どれくらい", "どのくらい", "こんにちは", "こんばんは", "ありがとう", "ございます", "すみません", "してほしい", "さようなら",
        "言っていた", "を教えて", "覚えてる", "でしたか", "ましたか", "ください", "していた", "している", "について", "どうして", "どうなり", "もともと", "おはよう", "なるほど", "もう少し",
        "もう一度", "短くして", "長くして", "作成して", "説明して", "要約して", "翻訳して", "話をして", "手伝って", "くれます", "いただけ", "結構です", "どういう", "おやすみ", "教えて", "覚えて",
        "だっけ", "たっけ", "ですか", "ますか", "でした", "ました", "してる", "という", "どんな", "どちら", "いくら", "いくつ", "最終的", "ごめん", "お願い", "もっと", "詳しく", "簡単に",
        "続けて", "書いて", "作って", "訳して", "考えて", "直して", "見せて", "話して", "挙げて", "くれる", "もらえ", "したい", "はい、", "はい。", "いいえ", "すごい", "お疲れ", "さっき",
        "言った", "話した", "っけ", "どこ", "どれ", "なぜ", "いつ", "だれ", "最初", "元々", "当初", "結局", "最新", "今の", "今は", "現在", "了解", "本当", "意味", "以前", "何",
        "誰"};
    std::string r = q; for (size_t i = 0; i < r.size();) { if (!std::isalpha((unsigned char)r[i])) { i++; continue; } size_t e = i; std::string w; while (e < r.size() && std::isalpha((unsigned char)r[e])) w += char(r[e++] | 32); if (kWords.count(w)) std::fill(r.begin() + i, r.begin() + e, ' '); i = e; }
    for (const char* x : kPhrases) for (size_t p = 0, n = std::strlen(x); (p = r.find(x, p)) != std::string::npos; p += n) r.replace(p, n, n, ' ');
    return r;
}
static bool has_any(const std::string& s, std::initializer_list<const char*> l) { for (const char* x : l) if (s.find(x) != std::string::npos) return true; return false; }
// How well a passage has to fit. A question about what is one's own or was said before needs less for it; who wants something made or
// explained seldom means the conversation. Measured on conversations of 0.1 to 2 million tokens.
static double limit(const std::string& question) {
    std::string q = "| ";  // a sentence begins
    for (char c : question.size() <= 500 ? question : question.substr(0, 200) + "\n" + question.substr(question.size() - 200)) if (c && std::strchr(".!?\n", c)) q += " | "; else q += c >= 'A' && c <= 'Z' ? char(c + 32) : (unsigned char)c < 0x80 && !std::isalpha((unsigned char)c) ? ' ' : c;
    q += ' ';
    const bool back = has_any(q, {" my ", " mine ", " our ", " ours ", " we ", " us ", " did i ", " do i ", " am i ", " was i ", " i was ", " earlier ", " before ", " previously ", " ago ", " said ", " told ", " mentioned ", " remember ", " remind ", "っけ", "覚えて", "さっき", "以前", "この前", "言った", "言って", "話した"});
    bool task = has_any(q, {"書いて", "作って", "作成して", "説明して", "要約して", "訳して", "考えて", "にして", "をして", "お願い", "教えて", "励まして", "ください"});
    for (const char* w : {"write ", "make ", "create ", "give ", "show ", "explain ", "describe ", "summarize ", "translate ", "list ", "suggest ", "recommend ", "plan ", "fix ", "convert "}) for (const char* a : {"| ", " please ", " you "}) task = task || q.find(std::string(a) + w) != std::string::npos;
    return back == task ? 0.7 : back ? 0.2 : 2;
}

std::vector<Passage> find_passages(const Tokenizer& tok, ThreadPool& pool, const std::vector<int>& tokens, const std::vector<char>& gone, const std::function<bool(int64_t, int64_t)>& known, const std::string& question, int most) {
    // Of a very long question the beginning and the end count: that is where it is asked.
    std::unordered_map<uint64_t, std::pair<int, float>> want;
    terms(subject(question.size() <= 6000 ? question : question.substr(0, 3000) + "\n" + question.substr(question.size() - 3000)), [&](uint64_t h, float w) { want.insert({h, {(int)want.size(), w}}); });
    std::unordered_set<uint64_t> asked; terms(question, [&](uint64_t h, float) { asked.insert(h); });
    const int64_t n = (int64_t)tokens.size(); const int units = int((n + kUnit - 1) / kUnit), T = (int)want.size(); if (!T || !units) return {};
    auto text = [&](int64_t a, int64_t e) { std::string s; for (int64_t i = a; i < std::min(e, n); i++) { if (!tok.is_control(tokens[i])) s += tok.bytes(tokens[i]); else if (!s.empty() && s.back() != '\n') s += '\n'; } return s; };
    struct Hit { int term, times; }; std::vector<std::vector<Hit>> hits(units);
    pool.dynamic(units, 64, [&](int a, int e) {
        std::vector<int> times(T); for (int u = a; u < e; u++) {
            terms(text(int64_t(u) * kUnit, int64_t(u + 1) * kUnit + 2), [&](uint64_t h, float) { auto i = want.find(h); if (i != want.end()) times[i->second.first]++; });  // a word can reach into the next one
            for (int t = 0; t < T; t++) if (times[t]) { hits[u].push_back({t, times[t]}); times[t] = 0; }
        }
    });
    // Words that never occurred count too: a passage without them is about something else.
    std::vector<double> value(T), in(T); for (auto& h : hits) for (auto& x : h) in[x.term]++;
    double all = 0; for (auto& [h, x] : want) { const double k = in[x.first]; all += value[x.first] = x.second * std::log(1 + (units - k + 0.5) / (k + 0.5)); }
    // The units with the rarest words, with some regard to their neighbours. Those still in memory are looked at for comparison.
    std::vector<double> score(units + 2); for (int u = 0; u < units; u++) for (auto& x : hits[u]) score[u + 1] += value[x.term] * x.times * 2.2 / (x.times + 1.2);
    auto lost = [&](int64_t a, int64_t e) { int k = 0; for (int64_t g = a / 4; g < e / 4 && g < (int64_t)gone.size(); g++) k += gone[g]; return k * 4 * 8 >= e - a; };
    struct Spot { double score; int unit; }; std::vector<Spot> spots[2], look;
    for (int u = 0; u < units; u++) if (score[u + 1] > 0) spots[lost(int64_t(u) * kUnit, std::min(n, int64_t(u + 1) * kUnit))].push_back({score[u + 1] + 0.3 * std::max(score[u], score[u + 2]), u});
    for (int k : {0, 1}) { auto& s = spots[k]; const auto end = s.begin() + std::min<size_t>(s.size(), k ? 48 : 16); std::partial_sort(s.begin(), end, s.end(), [](auto& a, auto& b) { return a.score != b.score ? a.score > b.score : a.unit > b.unit; }); look.insert(look.end(), s.begin(), end); }
    // Of the text there the few sentences that share most with the question, and what stands around them.
    std::vector<Passage> found(look.size());
    pool.dynamic((int)look.size(), 1, [&](int from, int to) {
        for (int i = from; i < to; i++) {
            const int64_t a = std::max<int64_t>(0, int64_t(look[i].unit - 1) * kUnit), e = std::min(n, int64_t(look[i].unit + 2) * kUnit); std::vector<int64_t> cut{a}; std::vector<std::vector<char>> has;
            for (int64_t t = a; t < e; t++) { const std::string& b = tok.bytes(tokens[t]); if (t + 1 == e || t + 1 - cut.back() >= 48 || tok.is_control(tokens[t]) || (!b.empty() && std::strchr(".!?", b.back())) || has_any(b, {"\n", "。", "！", "？"})) cut.push_back(t + 1); }
            const int m = (int)cut.size() - 1; for (int k = 0; k < m; k++) { has.emplace_back(T); terms(text(cut[k], cut[k + 1]), [&](uint64_t h, float) { if (auto x = want.find(h); x != want.end()) has[k][x->second.first] = 1; }); }
            Passage& p = found[i]; p.score = -1; int b = 0, c = 0;
            for (int k = 0; k < m; k++) { std::vector<char> h(T); for (int l = k; l < m && (l == k || cut[l + 1] - cut[k] <= std::min(96, most)); l++) { double s = 0; for (int t = 0; t < T; t++) if (h[t] |= has[l][t]) s += value[t]; s *= 1 - 0.002 * double(cut[l + 1] - cut[k]); if (s > p.score) { p.score = s; b = k; c = l + 1; } } }
            // A question is no answer, nor is what says nothing but this one's words. In memory it does not count at all, else an answer may follow it.
            bool more = false; terms(text(cut[b], cut[c]), [&](uint64_t h, float) { more = more || !asked.count(h); }); if (!more || has_any(tok.bytes(tokens[cut[c] - 1]), {"?", "？"})) p.score *= lost(cut[b], cut[c]) ? 0.5 : 0;
            p.text = text(cut[b], cut[c]); const int64_t middle = (cut[b] + cut[c]) / 2;
            for (;;) {  // into another message only if there is little in this one
                const int64_t size = cut[c] - cut[b]; auto fits = [&](int64_t more, bool other) { return size + more <= std::min(other ? 128 : 192, most) && (size < 64 || !other); };
                const bool back = b && fits(cut[b] - cut[b - 1], tok.is_control(tokens[cut[b] - 1])), on = c < m && fits(cut[c + 1] - cut[c], tok.is_control(tokens[cut[c]]));
                if (back && (!on || middle - cut[b] <= cut[c] - middle)) b--; else if (on) c++; else break;
            }
            p.at = cut[b]; p.end = cut[c];
        }
    });
    std::sort(found.begin(), found.end(), [](auto& a, auto& b) { return a.score != b.score ? a.score > b.score : a.at > b.at; });
    double top = 0, here = 0; for (auto& f : found) { double& x = lost(f.at, f.end) ? top : here; x = std::max(x, f.score); }
    // The share of the question that a passage covers, and how rare that is compared with a word that occurs once. Less certain ones get little room.
    const double unit = all * std::log(1 + (units + 0.5) / 0.5), need = limit(question), sure = std::sqrt(need * unit), least = std::max({0.4 * top, here / 1.2, 0.2 * all, need > 1 ? sure : std::sqrt(std::min(need, 0.4) * unit)});
    std::vector<Passage> r; int64_t used = 0; std::unordered_set<std::string> said;
    for (Passage f : found) {
        if (f.score < least) break;
        if (!lost(f.at, f.end) || known(f.at, f.end)) continue;
        // Those that overlap are joined, unless that gets too long.
        const Passage it = f; std::vector<Passage> rest; int64_t size = f.end - f.at; for (auto& o : r) if (it.at < o.end && o.at < it.end) { f.at = std::min(f.at, o.at); f.end = std::max(f.end, o.end); size -= o.end - o.at; } else rest.push_back(o);
        size += f.end - f.at - (it.end - it.at); if (rest.size() < r.size() ? f.end - f.at > 256 : said.count(f.text) > 0) continue;  // or stands there word for word, like a file given twice
        if (used + size > (f.score >= sure ? most : std::min(most, 200))) break;
        used += size; said.insert(f.text); r = std::move(rest); r.push_back(f);
    }
    std::sort(r.begin(), r.end(), [](auto& a, auto& b) { return a.at < b.at; });
    for (auto& f : r) {
        f.text = Utf8Stream().push(text(f.at, f.end)); static const std::string kBad = "\xEF\xBF\xBD";  // characters cut in half
        while (f.text.rfind(kBad, 0) == 0) f.text.erase(0, kBad.size());
        f.text.erase(0, std::min(f.text.find_first_not_of("\n "), f.text.size())); while (!f.text.empty() && (f.text.back() == '\n' || f.text.back() == ' ')) f.text.pop_back();
    }
    return r;
}

}  // namespace mk
