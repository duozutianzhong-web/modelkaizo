#include "web_search.h"

#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <climits>
#include <cstring>
#include <ctime>
#include <initializer_list>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <unordered_set>

#include "json.h"
#include "platform.h"
#include "recall.h"

namespace mk {

static std::string quoted(const std::string& s) { std::string r = "\""; for (char c : s) { if (c == '\\' || c == '"') r += '\\'; if (c == '\n' || c == '\r') continue; r += c; } return r + "\""; }
static std::string cut(std::string s, size_t most) { if (s.size() > most) { while (most && (s[most] & 0xC0) == 0x80) most--; s.resize(most); } return s; }  // between two characters

// On the page 「カナの名言まとめ」 the heading 「名言3：…」 does not say whose words these are, and below it another one is named: 「カナの名言3：…」.
static std::string with_speaker(const std::string& title, const std::string& text) {
    static const char* const said[] = {"名言", "迷言", "セリフ", "台詞"}; size_t p = title.npos; for (const char* w : said) p = std::min(p, title.find(std::string("の") + w)); if (p == title.npos) return text;
    size_t b = p; for (size_t i = 0; i < p; i += (size_t)utf8_length(title[i])) for (const char* x : {"】", "」", "』", "）", ")", "|", "｜", "、", "・", ":", "：", "!", "！", "?", "？", " ", "　", "【", "「", "『"}) if (title.compare(i, std::strlen(x), x) == 0) b = i + std::strlen(x);
    if (b >= p) b = 0; const std::string who = title.substr(b, p - b); if (who.size() < 4 || who.size() > 45 || who.find_first_of("\n#[]") != who.npos) return text;
    std::string r; std::stringstream in(text); for (std::string l; std::getline(in, l);) {
        if (const size_t k = l.find_first_not_of('#'), t = k == l.npos ? k : l.find_first_not_of(' ', k); k && k <= 6 && t != l.npos) for (const char* w : said) if (l.compare(t, std::strlen(w), w) == 0 && l.size() > t + std::strlen(w) && (unsigned char)l[t + std::strlen(w)] < 0x80) { l.insert(t, who + "の"); break; }
        r += l + "\n";
    }
    if (!text.ends_with('\n') && !r.empty()) r.pop_back();
    return r;
}

// On the page 「桜木カナ | 星の船 Wiki」 the heading 「性格」 does not say whose: 「桜木カナの性格」.
static std::string with_subject(const std::string& title, const std::string& text) {
    static const char* const parts[] = {"性格", "人物", "人物像", "外見", "容姿", "能力", "経歴", "過去", "来歴", "生い立ち", "プロフィール", "人間関係", "関係", "口調", "話し方", "戦闘能力", "身体能力", "概要", "生涯", "名言", "最期"};
    size_t e = title.npos; for (const char* x : {"|", "｜", " - ", " – ", "(", "（", "【", "「", "『"}) e = std::min(e, title.find(x)); if (e == title.npos) return text;
    std::string who = title.substr(0, e); while (who.ends_with(' ')) who.pop_back(); while (who.starts_with(' ')) who.erase(0, 1);
    if (who.size() < 6 || who.size() > 45 || (unsigned char)who[0] < 0x80) return text; for (const char* x : {"の", "と", "、", "・・", "!", "！", "?", "？", "[", "#", "\n", "一覧", "まとめ", "キャラ", "登場", "ランキング", "解説", "紹介", "考察", "アニメ", "漫画", "声優"}) if (who.find(x) != who.npos) return text;
    std::string r; std::stringstream in(text); for (std::string l; std::getline(in, l);) {
        if (const size_t k = l.find_first_not_of('#'), t = k == l.npos ? k : l.find_first_not_of(' ', k); k && k <= 6 && t != l.npos) { std::string h = l.substr(t); while (h.ends_with(' ') || h.ends_with('\r')) h.pop_back(); if (std::any_of(std::begin(parts), std::end(parts), [&](const char* x) { return h == x; })) l.insert(t, who + "の"); }
        r += l + "\n";
    }
    if (!text.ends_with('\n') && !r.empty()) r.pop_back();
    return r;
}

std::vector<WebSource> WebSearch::parse(const std::string& answer) {
    Json j; std::string text = answer;
    // The answer comes as it is or as a stream of events, the last of which has the result.
    if (const size_t p = text.rfind("\ndata: "); p != std::string::npos) text = text.substr(p + 7); else if (text.rfind("data: ", 0) == 0) text.erase(0, 6);
    try { j = Json::parse(text.substr(0, text.find('\n'))); } catch (const std::exception&) { throw std::runtime_error("検索サービスの返事を読めませんでした"); }
    if (const Json* e = j.find("error")) throw std::runtime_error("検索サービスのエラー: " + cut(e->str("message"), 300));
    const Json* r = j.find("result"); if (!r) throw std::runtime_error("検索サービスの返事を読めませんでした");
    const Json* content = r->find("content"); const std::string said = content && !content->a.empty() ? content->a[0].str("text") : "";
    if (const Json* e = r->find("isError"); e && e->b) throw std::runtime_error("検索サービスのエラー: " + cut(said, 300));
    Json inner; const Json* d = r->find("structuredContent"); if (!d || !d->find("results")) { try { inner = Json::parse(said); } catch (const std::exception&) { throw std::runtime_error("検索サービスの返事を読めませんでした"); } d = &inner; }
    std::vector<WebSource> out; const Json* list = d->find("results"); if (!list) return out;
    for (const Json& x : list->a) {
        WebSource s; s.url = x.str("url"); s.title = cut(x.str("title"), 200); s.date = cut(x.str("publish_date"), 30); if (s.url.size() > 2000 || (s.url.rfind("https://", 0) != 0 && s.url.rfind("http://", 0) != 0)) continue;
        if (const Json* e = x.find("excerpts")) for (const Json& t : e->a) if (t.type == Json::String) s.excerpts.push_back(t.s);
        if (std::string t = x.str("full_content"); !t.empty()) s.excerpts = {cut(std::move(t), 600000)};  // the parts are in it
        for (auto& e : s.excerpts) e = with_subject(s.title, with_speaker(s.title, e));
        if (!s.excerpts.empty()) out.push_back(std::move(s));
    }
    return out;
}

double WebSearch::retry_after(const std::string& h, int64_t now) {
    double s = 60; char month[4] = {}; int d = 0, y = 0, hour = 0, minute = 0, second = 0; static const std::string months = "JanFebMarAprMayJunJulAugSepOctNovDec";
    if (!h.empty() && h.find_first_not_of("0123456789") == std::string::npos) s = std::atof(h.c_str());
    else if (std::sscanf(h.c_str(), "%*3s, %d %3s %d %d:%d:%d GMT", &d, month, &y, &hour, &minute, &second) == 6)
        if (const size_t m = months.find(month); m != std::string::npos && m % 3 == 0) s = double((std::chrono::sys_days(std::chrono::year(y) / (unsigned(m) / 3 + 1) / d).time_since_epoch().count() * 86400LL + hour * 3600 + minute * 60 + second) - now);
    return std::clamp(s, 1.0, 86400.0);
}

int WebSearch::minutes() const { return (int)std::ceil(std::max(0.0, *closed_ - now_s()) / 60); }
// Said to the user, who can do something about it.
static std::string refused(double seconds, bool key) {
    const int m = (int)std::ceil(seconds / 60);
    return "検索サービスに断られました(使える量の上限)。あと約" + (m < 120 ? std::to_string(m) + "分" : std::to_string((m + 59) / 60) + "時間") + "は検索できません" + (key ? "" : "。--search-key-file で鍵を指定すると、上限が上がります");
}

std::vector<WebSource> WebSearch::call(const std::string& body, const Cancel& cancel, const Wait& wait, size_t most) const {
    bool waited = false;
    const auto opens = [&] {
        for (double left; (left = *closed_ - now_s()) > 0; waited = true)
            if (waited || left > kPatience || !wait || !wait(left)) throw std::runtime_error(refused(left, !key_.empty()));
    };
    opens();
    // Everything goes through standard input, where other programs cannot see it.
    std::string c = "url = " + quoted(url_) + "\nproto = \"=https\"\nsilent\nmax-time = 25\nconnect-timeout = 8\nmax-filesize = " + std::to_string(most) + "\nuser-agent = \"modelkaizo\"\nwrite-out = \"\\n%{http_code} %header{retry-after}\"\n"
        "header = \"Content-Type: application/json\"\nheader = \"Accept: application/json, text/event-stream\"\nheader = \"MCP-Protocol-Version: 2025-06-18\"\n";
    if (!key_.empty()) c += "header = " + quoted("Authorization: Bearer " + key_) + "\n";
    c += "data-raw = " + quoted(body) + "\n";
    // Tried again here if need be: curl would wait for as long as the service says, up to hours, and put the answers of both attempts one after the other.
    std::string out, after; int code = 0, status = 0; const double start = now_s();
    for (bool again = false;; again = true) {
        out.clear(); code = run_program({"curl", "--disable", "--config", "-"}, c, out, cancel);
        if (cancel && cancel()) return {};
        if (code == -1) throw std::runtime_error("ネット検索にはcurlが必要です。見つかりませんでした");
        const size_t p = out.rfind('\n'); status = p == std::string::npos ? 0 : std::atoi(out.c_str() + p + 1); after = p == std::string::npos || p + 5 > out.size() ? "" : out.substr(p + 5); if (p != std::string::npos) out.resize(p);
        if (!code && status == 429) { *closed_ = now_s() + retry_after(after, (int64_t)std::time(nullptr)); opens(); continue; }
        if (again || (!code && status < 500) || now_s() - start > 10) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
    }
    if (code == 63) throw TooLong("検索サービスの返事が長すぎます");
    if (code) throw std::runtime_error(code == 28 ? "検索サービスの返事が間に合いませんでした" : "検索サービスにつながりませんでした(curl " + std::to_string(code) + ")");
    if (status != 200) throw std::runtime_error("検索サービスのエラー(" + std::to_string(status) + ")");
    return parse(out);
}
static std::string request(const char* tool, Json arguments) {
    return Json::object({{"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/call"}, {"params", Json::object({{"name", tool}, {"arguments", std::move(arguments)}})}}).dump();
}
std::vector<WebSource> WebSearch::search(const std::string& goal, const std::vector<std::string>& queries, const Cancel& cancel, const Wait& wait) const {
    Json q = Json::array(); for (auto& s : queries) if (!s.empty() && q.a.size() < 5) q.a.push_back(s); if (q.a.empty()) q.a.push_back(goal);
    return call(request("web_search", Json::object({{"objective", goal}, {"search_queries", q}})), cancel, wait);
}
std::vector<WebSource> WebSearch::open(const std::string& url, const std::string& goal, const Cancel& cancel, const Wait& wait, bool whole) const {
    Json u = Json::array(); u.a.push_back(url); Json a = Json::object({{"urls", u}}); if (!goal.empty()) a.set("objective", cut(goal, 200));
    if (whole) { Json b = a; b.set("full_content", true); try { return call(request("web_fetch", std::move(b)), cancel, wait, 3000000); } catch (const TooLong&) {} }
    return call(request("web_fetch", std::move(a)), cancel, wait);
}

// [12] and [3, 5] are notes and literature in a page, but would be sources here: they become (12) and (3, 5), except in code.
static std::string unnumbered(std::string r) {
    bool code = false;
    for (size_t i = 0; i < r.size(); i++) {
        if (r[i] == '`') code = !code;
        if (r[i] != '[' || code || i + 1 == r.size() || !std::isdigit((unsigned char)r[i + 1])) continue;
        if (const size_t e = r.find_first_not_of("0123456789,;- ", i + 1); e != std::string::npos && r[e] == ']') { r[i] = '('; r[e] = ')'; }
    }
    return r;
}
// Links and emphasis cost tokens and say nothing: [text](address) becomes text. Pages can hold anything, however deep and unfinished,
// so this takes one pass.
constexpr char kLink = 1, kLinked = 2;
static std::string plain(const std::string& s) {
    std::string r; std::vector<uint32_t> end(s.size()), open;  // end: where the bracket opened here is closed on the same line, 0: nowhere
    for (size_t i = 0; i < s.size(); i++) if (s[i] == '(') open.push_back((uint32_t)i); else if (s[i] == '\n') open.clear(); else if (s[i] == ')' && !open.empty()) { end[open.back()] = (uint32_t)i; open.pop_back(); }
    open.clear();  // from here on: where in r the text of a link may have begun
    for (size_t i = 0; i < s.size(); i++) {
        if (s.compare(i, 2, "**") == 0 || s.compare(i, 2, "__") == 0) { i++; continue; }
        if (s[i] == '!' && i + 1 < s.size() && s[i + 1] == '[') continue;
        if (s[i] == '<') { const size_t z = s.substr(i, 12).find('>'); if (z != std::string::npos && (std::isalpha((unsigned char)s[i + 1]) || s[i + 1] == '/')) { i += z; continue; } }
        if (s[i] == '[') open.push_back((uint32_t)r.size());
        if (s[i] == ']' && !open.empty()) {
            const uint32_t from = open.back(); open.pop_back();
            if (i + 1 < s.size() && s[i + 1] == '(' && end[i + 1]) { r[from] = kLink; r += kLinked; i = end[i + 1]; continue; }
        }
        if (s[i] != kLink && s[i] != kLinked) r += s[i];
    }
    return unnumbered(std::move(r));
}
// A line of a page that begins like the head of a source, "[3] Title | host", would be taken for one, also in code.
static void no_heads(std::string& s) {
    for (size_t i = 0, e; i < s.size(); i++) if (s[i] == '[' && (!i || s[i - 1] == '\n') && (e = s.find_first_not_of("0123456789", i + 1)) != std::string::npos && e > i + 1 && s[e] == ']') { s[i] = '('; s[e] = ')'; }
}
static std::string one_line(const std::string& s) { std::string r; for (char c : s) { if ((unsigned char)c < ' ') c = ' '; if (c != ' ' || (!r.empty() && r.back() != ' ')) r += c; } return r; }

std::string letters(const std::string& s) {
    static constexpr std::string_view kMarks = "。、？！「」・　，．：；（）『』【】…～〜";  // three bytes each
    std::string r; for (size_t i = 0; i < s.size(); i++) { const unsigned char c = s[i]; if (c >= 0xe0 && kMarks.find(std::string_view(s).substr(i, 3)) != kMarks.npos) i += 2; else if (c >= 0x80 || std::isalnum(c)) r += char(std::tolower(c)); }
    return r;
}
bool one_word(const std::string& s) {
    enum { MARK, ANY, LATIN, KATAKANA, HIRAGANA, KANJI, OTHER }; int kind = ANY; size_t bytes = 0; bool ended = false;
    for (size_t i = 0; i < s.size();) {
        const unsigned char b = (unsigned char)s[i]; const int n = b < 0x80 ? 1 : b < 0xE0 ? 2 : b < 0xF0 ? 3 : 4; uint32_t c = n == 1 ? b : b & (0x7F >> n); for (int j = 1; j < n; j++) c = c << 6 | (i + j < s.size() ? (unsigned char)s[i + j] & 0x3F : 0);
        i += n; if (c >= 0xFF01 && c <= 0xFF5E) c -= 0xFEE0;  // full-width forms of ASCII
        const int k = c < 0x80 ? std::isdigit((int)c) ? ANY : std::isalpha((int)c) ? LATIN : MARK : c < 0xC0 ? MARK : c < 0x600 ? LATIN : c < 0x2000 ? OTHER : c < 0x3005 ? MARK : c == 0x3005 ? KANJI : c < 0x3041 ? MARK : c < 0x3097 ? HIRAGANA
            : c == 0x30FC ? ANY : c >= 0x30A1 && c <= 0x30FA ? KATAKANA : c < 0x3400 ? MARK : c < 0xA000 || (c >= 0xF900 && c < 0xFB00) || c >= 0x20000 ? KANJI : c < 0xE000 ? OTHER : MARK;
        if (k == MARK) { ended = bytes; continue; }
        if (ended || (k != ANY && kind != ANY && k != kind)) return false;
        bytes += n; if (k != ANY) kind = k;
    }
    // Hiragana, kanji and others may be a whole sentence without any space.
    return bytes && (kind <= KATAKANA || bytes < 24);
}
// Full-width forms and other dashes as ASCII, without dates.
static std::string plain_marks(const std::string& words) {
    std::string t; for (size_t i = 0; i < words.size(); i++) {
        const unsigned char a = words[i], b = i + 2 < words.size() ? words[i + 1] : 0, c = i + 2 < words.size() ? words[i + 2] : 0;
        if (a == 0xEF && (b == 0xBC || b == 0xBD) && (b == 0xBC ? c >= 0x81 : c <= 0x9E && c >= 0x80)) { t += char(b == 0xBC ? c - 0x81 + 0x21 : c - 0x80 + 0x60); i += 2; }
        else if ((a == 0xE2 && b == 0x80 && c >= 0x90 && c <= 0x95) || (a == 0xE2 && b == 0x88 && c == 0x92) || (a == 0xE3 && b == 0x83 && c == 0xBC && !t.empty() && std::isdigit((unsigned char)t.back()))) { t += '-'; i += 2; }
        else t += char(a);
    }
    static const std::regex date("(^|[^0-9-])(19|20)[0-9][0-9]([-/.](0?[1-9]|1[0-2])([-/.](0?[1-9]|[12][0-9]|3[01]))?|[-/.~](19|20)[0-9][0-9])?(?![-0-9])( ?\u5e74)?"), day("(^|[^0-9-])[0-9]{1,2}\u6708( ?[0-9]{1,2}\u65e5)?|(^|[^0-9-])[0-9]{1,2}\u65e5");
    return std::regex_replace(std::regex_replace(t, date, "$1 "), day, "$1$3 ");
}
static const std::regex& of_persons() {
    static const std::regex any("[A-Za-z0-9._%+-]{1,64}@[A-Za-z0-9.-]{1,99}\\.[A-Za-z]{2,20}|[0-9]([-().]?[0-9]){6,30}|(^|[^0-9.])[+0][0-9]?[-() ]*([0-9][-(). ]{0,3}){5,30}[0-9]|[0-9]{3} [0-9]{3} [0-9]{4}|[0-9] ?(\u4e01\u76ee|\u756a\u5730)|(^|[^0-9-])[0-9]{1,4}-[0-9]{1,4}-[0-9]{1,4}(?![0-9])"
        "|(\u90fd|\u9053|\u5e9c|\u770c|\u5e02|\u533a|\u753a|\u6751|\u90e1)[^0-9]{0,40}[0-9]{1,4}(-|\u756a)[0-9]{1,4}|[0-9]{1,5}[A-Za-z]? ([A-Z][a-z]+ ){1,3}(Street|St|Road|Rd|Avenue|Ave|Lane|Ln|Drive|Dr|Boulevard|Blvd)(?![a-z])|(stra\u00dfe|strasse|str\\.) ?[0-9]");
    return any;
}
bool personal(const std::string& words) { return words.size() > 4000 || std::regex_search(plain_marks(words), of_persons()); }
std::vector<std::string> personal_in(const std::string& text) {
    std::set<std::string> r; std::istringstream lines(text); std::string l;
    while (std::getline(lines, l)) if (l.find_first_of("0123456789@") != l.npos || l.find("\xEF\xBC") != l.npos) { const std::string t = plain_marks(l); for (std::sregex_iterator i(t.begin(), t.end(), of_persons()), end; i != end; ++i) r.insert(i->str()); }
    return {r.begin(), r.end()};
}
std::string without_personal(const std::string& text) { return personal_in(text).empty() ? text : std::regex_replace(plain_marks(text), of_persons(), " "); }
bool reveals(const std::string& words, const std::vector<std::string>& things, const std::string& spared) {
    if (things.empty()) return false;
    auto digit = [](unsigned char c) { return c < 0x80 && std::isdigit(c) != 0; }; auto sign = [](unsigned char c) { return c < 0x80 && std::isalnum(c) != 0; };
    auto runs = [](const std::string& s, auto in) { std::set<std::string> r; std::string at; for (const char c : s + " ") { if (in((unsigned char)c)) at += char(std::tolower((unsigned char)c)); else if (!at.empty()) r.insert(at), at.clear(); } return r; };
    auto only = [](const std::string& s, auto in) { std::string r; for (const char c : s) if (in((unsigned char)c)) r += char(std::tolower((unsigned char)c)); return r; };
    const std::string w = plain_marks(words); auto have = runs(w, sign), numbers = runs(w, digit); for (auto& x : runs(plain_marks(spared), digit)) have.erase(x), numbers.erase(x);
    const std::string joined = only(w, sign); have.insert(numbers.begin(), numbers.end());
    return std::any_of(things.begin(), things.end(), [&](const std::string& m) {
        const std::string all = only(m, digit), back(all.rbegin(), all.rend()); size_t n = 0; for (auto& x : numbers) if (all.find(x) != all.npos || back.find(x) != back.npos) n += x.size();
        const size_t at = m.find('@'); const std::string name = at == m.npos ? "" : only(m.substr(0, at), sign);
        if (n > 3 || (name.size() > 3 && joined.find(name) != joined.npos)) return true;
        n = 0; for (auto& x : runs(m, sign)) n += have.count(x); return n > 1;
    });
}
std::vector<std::string> nouns(const std::string& s, size_t least) {
    std::vector<std::string> r; std::string at; size_t signs = 0; auto end = [&] { if (signs >= least && std::find(r.begin(), r.end(), at) == r.end()) r.push_back(at); at.clear(); signs = 0; };
    for (size_t i = 0; i < s.size();) {
        const unsigned char b = (unsigned char)s[i]; const int n = b < 0x80 ? 1 : b < 0xE0 ? 2 : b < 0xF0 ? 3 : 4; uint32_t c = n == 1 ? b : b & (0x7F >> n); for (int j = 1; j < n; j++) c = c << 6 | (i + j < s.size() ? (unsigned char)s[i + j] & 0x3F : 0);
        if (c < 0x80 ? std::isalnum((int)c) || (c == '.' && signs && i + 1 < s.size() && std::isdigit((unsigned char)s[i + 1])) : c < 0x2000 ? c >= 0xC0 : c == 0x3005 || (c >= 0x30A1 && c <= 0x30FC && c != 0x30FB) || (c >= 0x3400 && !(c >= 0xFF00 && c < 0xFF10) && !(c >= 0xFF1A && c < 0xFF21) && c != 0xFF3B)) at += s.substr(i, n), signs++; else end();
        i += n;
    }
    end(); return r;
}
std::vector<std::string> left_out(const std::string& question, const std::string& words) {
    auto l = nouns(question.size() > 600 ? "" : question); if (l.size() < 3) return {};
    const std::string w = letters(words); auto held = [&](const std::string& x) { return w.find(letters(x)) != w.npos; }; if (held(l[0]) || std::count_if(l.begin(), l.end(), held) > 1) return {};
    std::erase_if(l, held); return l;
}
bool copied(const std::string& words, const std::string& written) {
    constexpr size_t kLong = 72;  // 24 Japanese characters, a dozen English words
    if (words == written) return true;
    std::unordered_set<std::string_view> pieces; const std::string_view a = words, b = written;
    for (size_t i = 0; i + kLong <= a.size(); i++) pieces.insert(a.substr(i, kLong));
    if (!pieces.empty()) for (size_t i = 0; i + kLong <= b.size(); i++) if (pieces.count(b.substr(i, kLong))) return true;
    return false;
}

namespace {
// Kinds of figures that a text has or a question asks for.
enum : int { MONEY = 1, SHARE = 2, DATE = 4, TIME = 8, COUNT = 16, VERSION = 32, SIZE = 64, AGE = 128 };
struct Piece {
    int source, order; std::string heading, text, who{}; int tokens = 0, about = 0; bool brief = false;  // brief: what everybody gets first where all are asked for
    std::unordered_map<uint64_t, float> has{};              // how often each term is in it
    std::unordered_set<uint64_t> figures{};                 // of the kinds asked for
    std::vector<std::pair<uint64_t, double>> fit{}; double score = 0;  // what it has of the terms that count, and how much that is
};
}  // namespace
static bool starts(const std::string& s, size_t i, std::initializer_list<const char*> l) { for (const char* w : l) if (s.compare(i, std::strlen(w), w) == 0) return true; return false; }
static bool has_any(const std::string& s, std::initializer_list<const char*> l) { for (const char* w : l) if (s.find(w) != std::string::npos) return true; return false; }
static bool digit(const std::string& s, size_t i) { return i < s.size() && s[i] >= '0' && s[i] <= '9'; }
// Small letters, ASCII digits and signs, no commas in numbers: 1，280円 and 1,280 円 become 1280円.
static std::string folded(const std::string& s) {
    std::string r;
    for (size_t i = 0; i < s.size(); i++) {
        unsigned char c = (unsigned char)s[i];
        if (c == 0xEF && i + 2 < s.size() && ((unsigned char)s[i + 1] == 0xBC || (unsigned char)s[i + 1] == 0xBD)) { const int u = ((s[i + 1] & 0x3F) << 6 | (s[i + 2] & 0x3F)) + 0xF000; if (u >= 0xFF01 && u <= 0xFF5E) { c = (unsigned char)(u - 0xFEE0); i += 2; } }
        if (c == ',' && !r.empty() && r.back() >= '0' && r.back() <= '9') { size_t k = i + 1; while (k < s.size() && s[k] == ' ') k++; if (digit(s, k) && digit(s, k + 1) && digit(s, k + 2) && !digit(s, k + 3)) { i = k - 1; continue; } }
        r += c >= 'A' && c <= 'Z' ? char(c + 32) : (char)c;
    }
    return r;
}
// Calls f(kind, number) for each number.
template <class F> static void figures(const std::string& s, F&& f) {
    for (size_t i = 0; i < s.size();) {
        if (!digit(s, i)) { i++; continue; }
        const size_t from = i; int dots = 0, k = 0; while (digit(s, i) || (i < s.size() && s[i] == '.' && digit(s, i + 1))) dots += s[i++] == '.';
        if (i + 2 < s.size() && s[i] == ':' && digit(s, i + 1) && digit(s, i + 2)) k |= TIME;
        if (i + 2 < s.size() && (s[i] == '-' || s[i] == '/') && i - from == 4 && digit(s, i + 1)) k |= DATE;
        size_t b = from; while (b && s[b - 1] == ' ') b--;
        if (b && (s[b - 1] == '$' || (b > 1 && starts(s, b - 2, {"£", "¥"})) || (b > 2 && starts(s, b - 3, {"€", "￥"})))) k |= MONEY;
        const size_t w = s.find_last_of(" \n(|,", b ? b - 1 : 0), word = w == std::string::npos ? 0 : w + 1; if (word < b && starts(s, word, {"jan", "feb", "mar", "apr", "may", "jun", "jul", "aug", "sep", "oct", "nov", "dec"})) k |= DATE;
        while (starts(s, i, {"万", "億", "千", "兆"})) { i += 3; k |= COUNT; while (digit(s, i)) i++; }
        const size_t to = i;
        while (i < s.size() && s[i] == ' ') i++;
        if (starts(s, i, {"円", "ドル", "ユーロ", "yen", "usd", "dollar"})) k |= MONEY;
        else if (starts(s, i, {"%", "パーセント", "percent", "割", "ポイント"})) k |= SHARE;
        else if (starts(s, i, {"年", "月", "日", "jan", "feb", "march", "apr", "may ", "june", "july", "aug", "sep", "oct", "nov", "dec"})) k |= DATE;
        else if (starts(s, i, {"時", "am", "pm", "a.m", "p.m"})) k |= TIME;
        else if (starts(s, i, {"人", "名", "件", "本", "枚", "勝", "点", "million", "billion", "people", "passenger"})) k |= COUNT;
        else if (starts(s, i, {"m ", "m)", "km", "cm", "メートル", "metre", "meter", "ft", "feet", "ha", "kg"})) k |= SIZE;
        else if (starts(s, i, {"歳", "才", "-year-old", "years old", "years of age"})) k |= AGE;
        else if (dots) k |= VERSION;
        f(k, s.substr(from, to - from));
    }
}
static int kinds_asked(const std::string& q) {
    int k = 0; auto has = [&](std::initializer_list<const char*> l) { return has_any(q, l); };
    if (has({"いくら", "料金", "値段", "価格", "費用", "賃金", "金額", "入場料", "入園料", "入浴料", "観覧料", "拝観料", "保険料", "何円", "安い", "高い", "price", "cost", "how much", "fee", "cheap", "expensive"})) k |= MONEY;
    if (has({"パーセント", "%", "割合", "率は", "何割", "金利", "percent", " rate", "share"})) k |= SHARE;
    if (has({"いつ", "何月", "何年", "何日", "日程", "期限", "期間", "when", "what date", "what day", "which year", "what year", "deadline", "how long"})) k |= DATE;
    if (has({"何時", "時間", "営業", "hours", "what time", "open"})) k |= TIME;
    if (has({"何人", "人口", "人数", "者数", "生数", "何件", "何個", "何本", "何勝", "population", "how many", "number of"})) k |= COUNT;
    if (has({"バージョン", "最新版", "安定版", "version", "release"})) k |= VERSION | DATE;
    if (has({"高さ", "長さ", "広さ", "距離", "メートル", "height", "tall", "metre", "meter", "how far", "long is"})) k |= SIZE;
    if (has({"何歳", "年齢", "how old", " age"})) k |= AGE;
    return k;
}
static bool ends(const std::string& s, std::initializer_list<const char*> l) { const std::string_view v = s; for (const char* w : l) if (v.ends_with(w)) return true; return false; }
// Whom or what a paragraph is about, if it begins with that: "Name: ...", "Name（reading）...", "- Name - ...".
static std::string subject(const std::string& l) {
    size_t e = std::string::npos; for (const char* z : {":", "：", "（", " (", " - ", " – ", " — ", "…"}) e = std::min(e, l.find(z)); size_t a = 0; while (a < l.size() && (l[a] == ' ' || l[a] == '-' || l[a] == '*' || starts(l, a, {"・", "•", "●", "■", "◆", "○"}))) a += (unsigned char)l[a] < 0x80 ? 1 : 3;
    return e == std::string::npos || e <= a || e - a > 60 || std::count(l.begin() + (long)a, l.begin() + (long)e, ' ') > 4 || l.substr(a, e - a).find("。") != std::string::npos || l.substr(a, e - a).find(". ") != std::string::npos ? "" : l.substr(a, e - a);
}
// Lines that are only bold are headings, below the marked ones.
static std::string bold_headings(const std::string& s) {
    std::string r; for (size_t p = 0; p < s.size();) {
        const size_t e = std::min(s.find('\n', p), s.size()); std::string l = s.substr(p, e - p); p = e + 1; while (!l.empty() && (l.back() == ' ' || l.back() == '\r')) l.pop_back();
        if (l.size() > 5 && l.size() < 90 && l.rfind("**", 0) == 0 && l.find("**", 2) == l.size() - 2 && !has_any(l.substr(0, 12), {"CV", "声優", "声："})) l = "####### " + l.substr(2, l.size() - 4);
        r += l + "\n";
    }
    return r;
}
// Whether one of them says all that the other says.
static bool alike(const std::string& a, const std::string& b) { auto bare = [](std::string s) { s = folded(s); std::erase_if(s, [](char c) { return c == ' ' || c == '\n' || c == '\t'; }); return s; }; const std::string x = bare(a), y = bare(b); return x.find(y) != std::string::npos || y.find(x) != std::string::npos; }
// Rows of tables in excerpts, each to be read alone. A wrong name is worse than none: what is not certain stays as it is.
struct Row { std::string text, who; };
static std::vector<std::string> cells(const std::string& row) {
    std::vector<std::string> r; const size_t last = row.find_last_not_of(" \t\r\n"), n = last == std::string::npos ? 0 : last + 1;
    for (size_t i = row[0] == '|', e; i < n; i = e + 1) {
        for (e = i; e < n && !(row[e] == '|' && !(e && row[e - 1] == '\\')); e++) {}
        size_t a = i, z = e; while (a < z && (row[a] == ' ' || row[a] == '\t')) a++; while (z > a && (row[z - 1] == ' ' || row[z - 1] == '\t')) z--;
        r.push_back(row.substr(a, z - a));
    }
    return r;
}
namespace {
enum Word : int { NO_WORD, NAMES, TRAIT, LABEL, OTHER_HEAD };  // a column of names; what one has only as an attribute; "item", "content"; dates, ranks and the like
struct Head { std::vector<std::string> h; bool sure = false; };  // sure: a rule stood under it, or it is from before the gap
}  // namespace
static bool table_rule(const std::string& l) { return l.find('-') != l.npos && l.find_first_not_of("|-: \t\r\n") == l.npos; }
// What a cell says as the head of a column or as an attribute, without "(2026)" and what follows "・" or "/".
static Word word_of(const std::string& cell) {
    static const std::unordered_map<std::string_view, Word> known = [] {
        std::unordered_map<std::string_view, Word> m;
        for (const char* w : {"名前", "氏名", "名称", "キャラクター", "キャラクター名", "キャラ", "キャラ名", "登場人物", "人物", "人物名", "役名", "選手", "選手名", "メンバー", "メンバー名", "候補者", "候補者名", "作品名", "name", "names", "full name", "character", "characters", "character name", "player", "member", "candidate", "person", "driver", "rider"}) m[w] = NAMES;
        for (const char* w : {"年齢", "性別", "身長", "体重", "誕生日", "生年月日", "血液型", "出身", "出身地", "性格", "能力", "口調", "一人称", "二人称", "声優", "cv", "声", "演", "声の出演", "吹替", "吹き替え", "日本語吹替", "日本語吹き替え", "キャスト", "俳優", "職業", "所属", "階級", "呼吸", "武器", "好きなもの", "嫌いなもの", "好きな食べ物", "嫌いな食べ物", "趣味", "特技", "種族", "家族", "家族構成", "役割", "担当", "担当楽器", "パート", "楽器", "学年", "学校", "クラス", "髪色", "髪型", "髪の色", "目の色", "瞳の色", "星座", "スリーサイズ", "本名", "異名", "別名", "愛称", "肩書き", "役職", "国籍", "特徴", "外見", "必殺技", "技", "得意技", "魔法", "得意魔法", "初登場", "好物", "苦手なもの", "身分", "称号", "立場", "使用武器", "使用楽器", "読み方", "ふりがな", "ポジション",
            "age", "gender", "sex", "height", "weight", "birthday", "born", "date of birth", "birth", "died", "blood type", "personality", "abilities", "ability", "skills", "powers", "occupation", "affiliation", "species", "race", "family", "nationality", "ethnicity", "hair", "hair color", "hair colour", "eyes", "eye color", "eye colour", "house", "patronus", "wand", "bending", "bending style", "voice actor", "voiced by", "actor", "portrayed by", "played by", "role", "strengths", "weaknesses", "traits", "weapon", "weapons", "likes", "dislikes", "hobbies", "status", "alias", "aliases", "first appearance", "blood status", "parents", "siblings", "party", "since"}) m[w] = TRAIT;
        for (const char* w : {"項目", "項目名", "分野", "種類", "種別", "カテゴリ", "カテゴリー", "分類", "側面", "条件", "理由", "目的", "場面", "aspect", "type", "topic", "field", "metric", "criteria", "specification", "spec", "区分", "内容", "詳細", "備考", "概要", "説明", "プロフィール", "データ", "基本情報", "情報", "設定", "比較", "比較項目", "原作", "アニメ", "漫画", "映画", "合計", "総計", "小計", "計", "平均", "男性", "女性", "通算", "その他", "共通点", "違い", "相違点", "要素", "観点", "ポイント", "公式", "画像", "what", "item", "figure", "attribute", "feature", "details", "detail", "value", "description", "notes", "note", "profile", "category", "trait", "characteristic", "comparison", "difference", "differences", "similarities", "information", "total", "average", "other", "others", "manga", "anime", "book", "books", "film", "films", "movie", "image"}) m[w] = LABEL;
        for (const char* w : {"順位", "回", "年", "月", "日", "年度", "日付", "日時", "時点", "時間", "曜日", "話", "巻", "話数", "#", "no", "no.", "rank", "date", "year", "season", "episode", "episodes", "職名", "都道府県", "受賞者", "対象期", "人口", "世帯数", "金額", "価格", "料金"}) m[w] = OTHER_HEAD;
        return m;
    }();
    if (cell.empty() || cell.size() > 90) return NO_WORD;
    size_t e = cell.size(); for (const char* z : {"（", "(", "・", "/", "／", "："}) e = std::min(e, cell.find(z)); while (e && (cell[e - 1] == ' ' || cell[e - 1] == ':')) e--;
    std::string k = cell.substr(0, e); for (char& c : k) if (c >= 'A' && c <= 'Z') c = char(c + 32);
    if (const auto i = known.find(k); i != known.end()) return i->second;
    if (k.rfind("name and ", 0) == 0) return NAMES;
    for (const char* w : {"年月日", "期間", "金額", "日付"}) if (std::string_view(k).ends_with(w)) return OTHER_HEAD;
    return NO_WORD;
}
// The name in a cell, without its reading, or "" if it is hardly one. Pictures leave the name twice: "奥田 碩 奥田 碩 1932年～".
static std::string name_in(const std::string& cell, bool headed) {
    if (cell.empty() || (!headed && cell.size() > 300)) return "";
    std::string n = cell.substr(0, headed ? std::min(cell.find(": "), cell.find("：")) : cell.size()); if (n.size() > 300) return "";  // "Name: what he is like" under "Character"
    for (size_t p = n.find(' ', 4); p != n.npos && 2 * p < n.size(); p = n.find(' ', p + 1)) if (n.compare(p + 1, p, n, 0, p) == 0 && (2 * p + 1 == n.size() || n[2 * p + 1] == ' ')) { n.resize(p); break; }
    size_t e = n.size(); for (const char* z : {"（", "(", "【", "["}) if (const size_t p = n.find(z); p) e = std::min(e, p); n.resize(e); while (!n.empty() && n.back() == ' ') n.pop_back();
    if (n.size() < 2 || n.size() > 60 || word_of(n) != NO_WORD || (!headed && digit(n, 0))) return "";
    for (const char* z : {"。", "、", "！", "？", "：", ": ", "|", "不明", "http"}) if (n.find(z) != n.npos) return "";
    bool letter = false; for (size_t i = 0; i < n.size(); i++) {
        const unsigned char c = n[i], d = i + 1 < n.size() ? n[i + 1] : 0, z3 = i + 2 < n.size() ? n[i + 2] : 0; const bool wide = c == 0xEF && d == 0xBC && z3 < 0xA1;  // full-width signs and digits
        letter |= (c < 0x80 && std::isalpha(c)) || (c >= 0xC3 && c != 0xE2 && !(c == 0xE3 && d == 0x80) && !wide);
        if (!i && !headed && wide && z3 >= 0x90 && z3 <= 0x99) return "";
        if (digit(n, i)) for (const char* z : {"年", "月", "日", "円", "回", "位", "歳", "人", "%", "％", "cm", "kg"}) if (n.compare(i + 1, std::strlen(z), z) == 0) return "";
    }
    for (const char* z : {"—", "–", "―", "ー", "－", "…"}) if (n == z) return "";
    return letter ? n : "";
}
static size_t filled(const std::vector<std::string>& c) { return size_t(std::count_if(c.begin(), c.end(), [](const std::string& s) { return !s.empty(); })); }
// "29,840円" and "8,910円" have one shape: a "head" of the shape of the cells below it is a row like them. Pages without a head get their first row as one from the service.
static std::string shape(const std::string& s) { std::string r; for (size_t i = 0; i < s.size(); i++) if (!digit(s, i) && !(s[i] == ',' && digit(s, i + 1))) r += s[i]; else if (r.empty() || r.back() != '0') r += '0'; return r; }
static bool is_head(const Head& head, const std::vector<std::vector<std::string>>& rows) {
    const auto& h = head.h; if (h.size() < 2 || filled(h) < 2) return false;
    size_t known = 0, traits = 0, among = 0; for (const auto& x : h) { if (x.size() > 90) return false; const Word w = word_of(x); known += w != NO_WORD; }
    if (h.size() == 2 ? !known : !head.sure && !known) return false;
    std::vector<std::string> as(h.size()); for (size_t i = 0; i < h.size(); i++) if (h[i].find_first_of("0123456789") != std::string::npos) as[i] = shape(h[i]);
    for (const auto& c : rows) if (c.size() == h.size() && c != h) {
        if (!c[0].empty()) among++, traits += word_of(c[0]) == TRAIT;
        for (size_t i = 0; i < h.size(); i++) if (!c[i].empty() && c[i].size() <= 90 && (c[i] == h[i] || (!as[i].empty() && shape(c[i]) == as[i]))) return false;
    }
    // Attributes all the way down, the first row included: no head, whoever the columns are.
    const Word first = word_of(h[0]); if (first == TRAIT && (h.size() == 2 && !among ? true : traits * 3 >= among && traits)) return false;
    return h.size() > 2 || first == LABEL || h[1].find_first_of("0123456789") == std::string::npos;
}
// Names in the first row and their attributes below: one column for each person. Gives the names, or nothing.
static std::vector<std::string> persons(const Head& head, const std::vector<std::vector<std::string>>& rows) {
    const auto& h = head.h; if (h.size() < 2) return {};
    const Word w = word_of(h[0]); if (w != NAMES && (h.size() < 3 || !(w == LABEL || (h[0].empty() && head.sure)))) return {};
    std::vector<std::string> r{""}; std::unordered_set<std::string> seen; size_t traits = 0, among = 0;
    for (size_t i = 1; i < h.size(); i++) { r.push_back(name_in(h[i], false)); if (r.back().empty() || !seen.insert(r.back()).second) return {}; }
    for (const auto& c : rows) if (c.size() == h.size() && !c[0].empty()) among++, traits += word_of(c[0]) == TRAIT;
    return traits && traits * 3 >= among ? r : std::vector<std::string>{};
}
static void put(std::string& to, const std::string& label, const std::string& cell) {
    if (cell.empty()) return;
    if (!to.empty()) to += " | ";
    size_t e = label.size(); while (e && (label[e - 1] == ' ' || label[e - 1] == ':')) e--;
    if (e) to.append(label, 0, e) += ": ";
    to += cell;
}
// One table: lines[from, to), of which the second may be a rule.
static void table_rows(std::vector<Row>& out, const std::vector<std::string>& lines, size_t from, size_t to, const std::string& kept) {
    std::vector<std::vector<std::string>> rows; std::vector<size_t> at; bool ruled = false; std::string title;
    for (size_t i = from; i < to; i++) if (table_rule(lines[i])) ruled |= rows.size() == 1; else if (auto c = cells(lines[i]); filled(c)) { rows.push_back(std::move(c)); at.push_back(i); }
    if (rows.empty()) return;
    auto raw = [&](size_t i) { out.push_back({lines[at[i]], ""}); };
    // A title over the table: one cell, or the same in all of them. Without a rule or a third column it may as well be an attribute without a value.
    size_t first = 0; if (const auto& c = rows[0]; rows.size() > 1 && rows[1].size() > 1 && (ruled || c.size() > 2) && !c[0].empty() && c[0].size() <= 90 && word_of(c[0]) == NO_WORD && (filled(c) == 1 || (c.size() > 2 && std::count(c.begin(), c.end(), c[0]) == (std::ptrdiff_t)c.size()))) title = c[0], first = 1;
    const bool outer = first && filled(rows[1]) == 1;  // with other titles right below it, it stands over all of them; else the next one may be its equal
    Head head; std::vector<std::string> who; bool headed = false, over = false;  // over: the head is that from before the gap
    auto fits = [&](size_t skip) { std::vector<std::vector<std::string>> below(rows.begin() + std::ptrdiff_t(skip), rows.end()); who = persons(head, below); return headed = !who.empty() || is_head(head, below); };
    if (!ruled && !first && !kept.empty()) if (head = {cells(kept), true}; head.h.size() == rows[0].size() && head.h != rows[0]) {
        size_t known = 0; for (const auto& x : rows[0]) known += word_of(x) != NO_WORD;
        over = !(known > 1 && known * 2 > head.h.size()) && fits(0);  // else another table begins here
    }
    if (!over && first + 1 < rows.size()) { head = {rows[first], ruled && !first}; fits(first + 1); }
    const auto& h = head.h; const size_t start = first + (headed && !over);
    if (!who.empty()) {
        // A row for each person, in parts if it is long.
        const std::string label = word_of(h[0]) == NAMES ? h[0] : ""; std::vector<size_t> good, rest;
        for (size_t k = start; k < rows.size(); k++) if (const auto& c = rows[k]; c != h) (c.size() == h.size() && !c[0].empty() && filled(c) > 1 ? good : rest).push_back(k);
        for (size_t i = 1; i < h.size(); i++) {
            std::string begin = title, t; put(begin, label, h[i]); t = begin;
            for (const size_t k : good) if (const auto& c = rows[k]; !c[i].empty()) { if (t != begin && t.size() + c[0].size() + c[i].size() > 300) { out.push_back({t, who[i]}); t = begin; } put(t, c[0], c[i]); }
            if (t != begin) out.push_back({t, who[i]});
        }
        for (const size_t k : rest) raw(k);
        return;
    }
    if (!headed) {
        // Attributes and values, of someone: the title or the page says of whom, if anything does.
        size_t traits = 0, two = 0; for (size_t k = first; k < rows.size(); k++) if (rows[k].size() == 2) two++, traits += word_of(rows[k][0]) == TRAIT;
        const bool box = traits && traits * 3 >= two && word_of(rows[first][0]) != NO_WORD;
        if (first && !box && rows.size() == 2) raw(0);
        for (size_t k = first; k < rows.size(); k++) if (const auto& c = rows[k]; c.size() == 2 && filled(c) == 2 && (box || !title.empty())) { std::string t = title; put(t, c[0], c[1]); out.push_back({t, ""}); } else { if (!outer && filled(c) == 1) title.clear(); raw(k); }
        return;
    }
    // The column of names: the one that says so, else the first if all in it are names and no two the same.
    size_t name = h.size(); for (size_t i = 0; i < h.size() && name == h.size(); i++) if (word_of(h[i]) == NAMES) name = i;
    const bool said = name < h.size();
    if (!said && word_of(h[0]) == NO_WORD && !(h.size() == 2 && word_of(h[1]) == LABEL)) {
        name = 0; std::unordered_set<std::string> seen;
        for (size_t k = start; k < rows.size() && !name; k++) if (const auto& c = rows[k]; c.size() == h.size() && c != h && (c[0].empty() || name_in(c[0], false).empty() || !seen.insert(c[0]).second)) name = h.size();
    }
    const bool bare = word_of(h[0]) == LABEL; const bool pair = bare && h.size() == 2 && word_of(h[1]) == LABEL && h[1] != "通算" && h[1] != "合計" && h[1] != "平均";
    std::vector<bool> once(h.size()); for (size_t i = 0; i < h.size(); i++) for (const char* w : {"年齢", "性別", "身長", "体重", "誕生日", "生年月日", "血液型", "出身", "声優", "Age", "Gender", "Sex", "Height", "Weight", "Born", "Birthday", "Date of birth"}) once[i] = once[i] || h[i].rfind(w, 0) == 0;
    size_t above = rows.size();  // the last row with a name that may span those below
    for (size_t k = start; k < rows.size(); k++) {
        auto& c = rows[k]; if (c == h) continue;
        if (c.size() != h.size() || filled(c) < 2) { above = rows.size(); title.clear(); raw(k); continue; }
        if (said && c[name].empty()) {
            // Empty because the cell above spans this row? Not if something stands left of it, in a sum, or if one person would have two ages.
            bool ok = above < rows.size(); for (size_t i = 0; ok && i < h.size(); i++) ok = i < name ? c[i].empty() : !(once[i] && !c[i].empty() && c[i] != rows[above][i]) && !(word_of(c[i]) == LABEL);
            if (ok) c[name] = rows[above][name]; else above = rows.size();
        } else above = k;
        std::string t = title; if (pair) put(t, c[0], c[1]); else for (size_t i = 0; i < h.size(); i++) put(t, i || !bare ? h[i] : "", c[i]);
        out.push_back({t, name < h.size() ? name_in(c[name], said) : ""});
    }
}
static std::vector<Row> rows(const std::vector<std::string>& lines, const std::string& kept_header) {
    std::vector<Row> out; size_t from = 0, seen = 0;  // seen: rows of this table so far
    for (size_t i = 0; i < lines.size(); i++) {
        if (!table_rule(lines[i])) { seen++; continue; }
        // The row above a rule is the first of its table, whatever came before.
        if (seen > 1 && !table_rule(lines[i - 1])) { table_rows(out, lines, from, i - 1, from ? "" : kept_header); from = i - 1; seen = 1; }
    }
    table_rows(out, lines, from, lines.size(), from ? "" : kept_header); return out;
}
// Whether a heading or the beginning of an entry can be somebody's name.
static bool name_like(const std::string& n) {
    if (n.size() > 30 && has_any(n, {"は", "を", "いつも"})) return false;
    if (n.size() < 3 || n.size() > 60 || std::isdigit((unsigned char)n[0]) || has_any(n, {"。", "、", " = ", "上弦の", "下弦の", "ノ型", "の型", "の呼吸", "高校", "学園", "学校", "その他", "余談", "死亡", "[", "画像", "引用", "目次", "担当", "引き", "による", "ため", "違い", "家族構成", "動画", "順位", "ページ", "＜", "<", "？", "?", "！", "「", "http", ", ", "とは", "について", "一覧", "まとめ", "する", "した", "です"}) || std::count(n.begin(), n.end(), ' ') > 4) return false;
    return !has_any(" " + folded(n) + " ", {"性格", "能力", "経歴", "生い立ち", "概要", "外見", "容姿", "来歴", "関係", "特徴", "プロフィール", "登場", "キャラ", "人物", "あらすじ", "ストーリー", "作品", "誕生日", "身長", "年齢", "出典", "脚注", "関連", "情報", "紹介", "解説", "評価", "受賞", "声優", "体重", "血液型", "趣味", "好き", "一人称",
        " life ", " career", "personality", "abilit", "history", "appearance", "background", "relationship", "plot", "trivia", "character", " cast", "biograph", "education", "award", "overview", "summary", "family", "reference", "see also", "skills", "powers", "traits", "early ", "season", "episode", "chapter", " and ", " the ", " in ", " age ", " height ", " voice", " role", "main ", "support", "quotes", "note", "gender", "species", "status", "occupation", " born ", " name ", " by ", " via ", " his ", " her "});
}
static bool of_someone(const std::string& s) { return has_any(" " + folded(s) + " ", {"歳", "声優", "年齢", "声 -", "声：", "声:", "cv", "演 -", "演：", "身長", "誕生日", "性格", "一人称", "少年", "少女", "彼女", "彼は", "彼の", "の娘", "の息子", "の兄", "の姉", "の妹", "の弟", " he ", " she ", " his ", " her ", "voiced by", "played by", "portrayed", "years old", "-year-old", " son of", "daughter of", "sister", "brother", "主人公"}); }
static std::string without_reading(std::string n) {
    if (const size_t q = n.find("："); q <= 27 && has_any(n.substr(0, q), {"弦の", "柱", "隊長", "主人公", "ヒロイン", "リーダー", "ボーカル", "ギター", "ベース", "ドラム"})) n.erase(0, q + 3);  // the name comes after the rank
    for (const char* z : {"【", "◆", "■", "●", "▼", "○", "★", "☆"}) if (n.rfind(z, 0) == 0) n.erase(0, 3);
    if (n.ends_with("】")) n.erase(n.size() - 3);
    if (const size_t q = n.find_first_not_of("0123456789#.) "); q && q != std::string::npos && q < 5 && !std::isdigit((unsigned char)n[q - 1])) n.erase(0, q);
    if (n.rfind("名前 ", 0) == 0) n.erase(0, 7);
    for (const char* z : {"（", "(", "【", "：", "…", " ― ", " CV", " voiced by", " played by", " portrayed by"}) if (const size_t q = n.find(z); q != std::string::npos && q) n.erase(q);
    while (!n.empty() && (n.back() == ' ' || n.back() == ':')) n.pop_back();
    return n;
}
// The same name with or without blanks and dots between its parts.
static std::string same_name(const std::string& n) { std::string r = folded(n); for (const char* z : {" ", "・", "　", "=", "＝"}) for (size_t q; (q = r.find(z)) != std::string::npos;) r.erase(q, std::strlen(z)); return r; }
// Who begins with a line: the name in a heading, before a reading or a long description, or alone on the line (weak).
// "* Name （なまえ）" alone on its line: an entry of a list of persons.
static bool with_reading(const std::string& l) {
    const size_t q = l.find("（") != l.npos ? l.find("（") + 3 : l.find('(') != l.npos ? l.find('(') + 1 : l.size(); if (l[0] == '|' || q >= l.size() || q < 6) return false;
    std::string in = l.substr(q); const bool closed = in.ends_with("）") || in.ends_with(")"); in.erase(in.size() - std::min<size_t>(in.size(), in.ends_with("）") ? 3 : 1)); if (!closed || in.size() < 6) return false;
    for (size_t i = 0; i < in.size(); i += in[i] == ' ' ? 1 : 3) if (in[i] != ' ' && !(starts(in, i, {"・", "ー", "　"}) || (in.compare(i, 3, "ぁ") >= 0 && in.compare(i, 3, "ゖ") <= 0))) return false;
    return true;
}
static std::string who_begins(const std::string& l, bool& weak) {
    std::string n; weak = false; if (l[0] == '#') n = l.substr(std::min(l.size(), l.find_first_not_of("# "))); else if (l[0] == '|') return "";
    else {
        n = subject(l); if (n.empty() && l.size() <= (l.starts_with("* ") ? 60 : 45)) { n = l.substr(std::min(l.find_first_not_of("*- "), l.size())), weak = true; for (const char* z : {" 、 ", " ・ "}) for (size_t q; (q = n.find(z)) != n.npos;) n.replace(q, 5, "・"); }  // two in one entry
        if (const size_t q = l.find(n) + n.size(); !weak && q < l.size() && (l[q] == ':' || starts(l, q, {"：", "…"})) && l.size() - q < 45) return "";  // a field like "Age: 17"
    }
    n = without_reading(n); return name_like(n) && word_of(n) != TRAIT ? n : "";  // "声 - ..." is what is told of somebody
}
// The persons that the pages treat one after the other: at least three, each with something said of them or asked for.
static std::unordered_map<std::string, std::string> cast_of(const std::vector<std::vector<std::string>>& pages, std::unordered_set<std::string>& entries) {
    std::unordered_map<std::string, std::string> r; for (auto& page : pages) {
        std::unordered_map<std::string, std::pair<std::string, bool>> found; std::unordered_map<std::string, int> fields; std::unordered_set<std::string> loose, alone; std::map<size_t, std::vector<std::string>> headed; int read = 0; for (const std::string& x : page) {
            std::string who, maybe; int lines = 0, few = 0; std::istringstream in(x); std::string l;
            while (std::getline(in, l)) {
                std::erase_if(l, [](char c) { return c == kLink || c == kLinked; });  // a name is often a link
                const size_t a = l.find_first_not_of(" \t\r"); if (a == std::string::npos) continue; l = l.substr(a, l.find_last_not_of(" \t\r") + 1 - a); if (l == "...") { who.clear(); maybe.clear(); continue; }
                bool weak; const std::string n = who_begins(l, weak); if (!n.empty()) { if (const size_t q = l.find(n) + n.size(); l[0] != '#' && q < l.size() && (l[q] == ':' || starts(l, q, {"："}))) fields[same_name(n)]++;
                    if (l[0] == '#') headed[l.find_first_not_of('#')].push_back(same_name(n));
                    found.insert({same_name(n), {n, false}}); if (weak) maybe = n, few = 0; else who = n, maybe.clear(), lines = 0; } else if (l[0] == '#') continue;
                if (!n.empty()) { if (with_reading(l)) found[same_name(n)].second = true, read += l[0] == '*'; else if (weak && l.starts_with("* ")) alone.insert(same_name(n)); }
                if (l == n || !of_someone(l)) { lines++; few++; continue; }
                if (!who.empty() && lines++ < 8) found[same_name(who)].second = true;
                if (!maybe.empty() && few++ < 3 && !found[same_name(maybe)].second) found[same_name(maybe)].second = true, loose.insert(same_name(maybe));
            }
        }
        // Where most headings of a rank are persons, the others are, too, whatever words are used of them.
        for (auto& [rank, k] : headed) {
            while (!k.empty() && !found[k.back()].second) k.pop_back();  // comments, who wrote it
            if (const auto sure = std::count_if(k.begin(), k.end(), [&](auto& x) { return found[x].second; }); sure > 4 && 4 * sure >= 3 * (long)k.size()) for (auto& x : k) if (!x.ends_with("は")) found[x].second = true;
        }
        std::erase_if(found, [&](auto& x) { const size_t q = x.first.find("と"); return !x.second.second || (q != std::string::npos && found.count(x.first.substr(0, q)) && found.count(x.first.substr(q + 3))); });
        if (read > 4) for (auto& k : alone) found[k].second = true, entries.insert(k), loose.erase(k);  // in a list of persons with their readings one without
        for (auto& [k, n] : fields) if (n > 1) found.erase(k);  // "Age:" stands with everybody
        const bool many = found.size() >= 3 + loose.size(); for (auto& [k, v] : found) if (!loose.count(k) || many) r.insert({k, v.first});
    }
    if (r.size() < 3) r.clear();
    return r;
}
// How much of a piece is a person's profile: birthday, height, character, way of speaking.
static int profile(const std::string& s) { const std::string f = folded(s); int n = 0; for (const char* w : {"誕生日", "年齢", "身長", "体重", "性格", "一人称", "口調", "趣味", "好き", "好物", "cv", "声優", "職業", "出身", "能力", "age", "height", "birthday", "born", "personality", "species", "gender", "voiced", "occupation", "abilit"}) n += f.find(w) != std::string::npos; return n; }

// All choices of a form instead of the one that holds: "あなた、君、お前、名字、様など".
static bool all_choices(const std::string& l) {
    if (l.size() > 240) return false;
    int parts = 1, words = 0; for (const char* z : {"、", "/", "／", "|", ", "}) for (size_t p = 0; (p = l.find(z, p)) != std::string::npos; p += std::strlen(z)) parts++;
    for (const char* w : {"あなた", "あんた", "君", "きみ", "お前", "貴様", "名前", "名字", "呼び捨て", "様", "さん", "ちゃん", "くん"}) words += l.find(w) != std::string::npos;
    return parts > 4 && words > 3;
}

bool wants_all(const std::string& question) {
    return has_any(" " + folded(question) + " ", {"全員", "全部", "すべて", "全て", "一覧", "それぞれ", "まとめ", "要約", "リスト", "メンバー", "登場人物", "主要キャラ", "各キャラ", "人ずつ", " all ", " each ", " every", " list", "summar", "overview", "members", "characters"});
}
// Takes the captions of pictures out: a title written twice and "by" its painter. They would pass for what is said of somebody.
static void without_captions(std::string& text) {
    std::vector<std::string> l; std::istringstream in(text); for (std::string x; std::getline(in, x);) { std::string t; for (char c : x) if (c != kLink && c != kLinked) t += c; while (!t.empty() && (t.back() == ' ' || t.back() == '\r')) t.pop_back(); if (!t.empty()) l.push_back(x); else if (!l.empty() && !l.back().empty()) l.push_back(""); }
    const auto bare = [&](size_t i) { std::string t; for (char c : l[i]) if (c != kLink && c != kLinked) t += c; const size_t a = t.find_first_not_of(' '); return a == t.npos ? "" : t.substr(a, t.find_last_not_of(" \r") + 1 - a); };
    std::vector<size_t> full; for (size_t i = 0; i < l.size(); i++) if (!l[i].empty()) full.push_back(i);
    std::vector<char> out(l.size()); for (size_t k = 0; k + 1 < full.size(); k++) if (const std::string by = bare(full[k + 1]); by.starts_with("by ") && by.size() < 60 && k && bare(full[k]) == bare(full[k - 1])) out[full[k]] = out[full[k - 1]] = out[full[k + 1]] = 1;
    if (std::count(out.begin(), out.end(), 1) < 6) return;
    for (size_t i : full) if (const std::string by = bare(i); by.starts_with("by ") && by.size() < 40 && by.find_first_of(".!?,", 3) == by.npos) out[i] = 1;  // its title may be behind a gap
    text.clear(); for (size_t i = 0; i < l.size(); i++) if (!out[i]) text += l[i] + "\n";
}

// Takes a page's list of contents out ("* 12 Name"): it says nothing of anybody, and what it announces may be missing. Returns the names
// in it that have no heading in the page. A ranking stays: its lines are not the headings of the page.
static std::vector<std::string> without_contents(std::string& text) {
    std::vector<std::pair<std::string, std::string>> lines; std::string heads, l; std::istringstream in(text); int n = 0, known = 0;
    std::unordered_set<std::string> own; while (std::getline(in, l)) if (l[0] == '#') heads += same_name(l) + "\n", own.insert(same_name(without_reading(l.substr(std::min(l.size(), l.find_first_not_of("# "))))));
    in.clear(); in.seekg(0); while (std::getline(in, l)) {
        std::string t; std::erase_if(l, [](char c) { return c == kLink || c == kLinked; }); size_t a = l.find_first_not_of("*+- \t"), e = l.find_first_not_of("0123456789.", a == l.npos ? 0 : a); if (a != l.npos && a && e != l.npos && e > a && e < a + 7 && l[e] == ' ' && l.size() < 160) t = l.substr(e + 1);
        if (!t.empty()) n++, known += heads.find(same_name(t)) != heads.npos, t = l.substr(a, e - a).find('.') != l.npos ? " " : t;  // 9.1: a part of somebody's entry
        lines.push_back({l, t});
    }
    // The same without numbers: eight names in a row, most of them headings.
    for (size_t b = 0, e; b < lines.size(); b = e + 1) {
        int k = 0; for (e = b; e < lines.size() && lines[e].second.empty() && lines[e].first.starts_with("* ") && lines[e].first.size() < 160; e++) k += own.count(same_name(without_reading(lines[e].first.substr(2))));
        if (e - b >= 8 && 2 * k >= int(e - b)) for (n += int(e - b), known += int(e - b); b < e; b++) lines[b].second = lines[b].first.starts_with("* 【") ? " " : lines[b].first.substr(2);
    }
    std::vector<std::string> only; if (n < 8 || 2 * known < n) return only;
    text.clear(); for (auto& [line, t] : lines) if (t.empty()) text += line + "\n"; else if (const std::string k = without_reading(t); name_like(k) && !own.count(same_name(k))) only.push_back(k);
    return only;
}

// The first sentences of what the pieces say, or their first lines if there is none, up to so many tokens. They are taken out of the pieces.
static std::string first_words(const Tokenizer& tok, const std::vector<Piece*>& of, int most, bool facts) {
    std::string r; int spent = 0; bool left = false;
    for (const bool sentences : {true, false}) {
        if (sentences ? facts : !r.empty()) continue;
        for (Piece* p : of) { std::string rest, l; std::istringstream in(p->text); while (std::getline(in, l)) for (size_t b = 0, e; b < l.size(); b = e) {
            e = l.size(); if (sentences) for (const char* z : {"。", ". "}) if (const size_t q = l.find(z, b); q != l.npos) e = std::min(e, q + std::strlen(z));
            const std::string x = l.substr(b, e - b); const bool fits = !sentences || x.find("。") != x.npos || x.ends_with(". ") || x.ends_with('.');
            const int n = fits && !left ? (int)tok.encode(x).size() : 0; if (fits && !left && (r.empty() || (r.size() < 45 && r.find(of[0]->who) != r.npos && !has_any(r, {"は", "が", "の", "で", " "})) || spent + n <= most)) r += x + (e == l.size() ? "\n" : ""), spent += n; else { left = left || fits; rest += x + (e == l.size() ? "\n" : ""); }
        } while (!rest.empty() && rest.back() == '\n') rest.pop_back(); p->text = rest; }
    }
    while (!r.empty() && (r.back() == '\n' || r.back() == ' ')) r.pop_back();
    return r + (left ? " …" : "");
}

// Nothing but short lines like "Age: 17".
static bool only_facts(const std::string& text, const std::string& who) {
    std::istringstream in(text); std::string l; while (std::getline(in, l)) if (same_name(without_reading(l.substr(std::min(l.size(), l.find_first_not_of("*- "))))) != same_name(who) && (l.size() > 90 || l.find("。") != l.npos || (l.find(": ") == l.npos && l.find("：") == l.npos))) return false;
    return true;
}

std::string condense(const Tokenizer& tok, std::vector<WebSource>& sources, const std::string& question, int most, int first, const std::string& shown, const std::string& person) {
    constexpr size_t kPiece = 300, kTitle = 60;  // bytes
    const std::string asked = folded(question); const int kinds = kinds_asked(asked); std::vector<Piece> all;
    std::vector<std::vector<std::string>> texts(sources.size()); std::vector<std::vector<std::string>> announced(sources.size());
    const auto told_of = [&](const std::string& who) { return shown.find("【" + who + "】") != std::string::npos; };  // what stands above is not in the pieces, so they do not tell what the page lacks
    for (size_t p = 0; p < sources.size(); p++) { for (const std::string& e : sources[p].excerpts) { texts[p].push_back(plain(bold_headings(e))); if (sources[p].place.empty()) without_captions(texts[p].back()); if (sources[p].place.empty()) for (auto& n : without_contents(texts[p].back())) if (!told_of(n)) announced[p].push_back(n); } }
    const bool of_user = !sources.empty() && !sources[0].place.empty();  // notes: nothing in them is left out because of whom it seems to be about
    std::unordered_set<std::string> entries; const auto cast = of_user ? decltype(cast_of(texts, entries))() : cast_of(texts, entries);
    // Pieces of a few lines, and every row of a table by itself. The heading they stand under and the first row of the table go with each.
    for (int s = 0; s < (int)sources.size(); s++) {
        const size_t least = of_user ? 1 : 8;  // in a note every line was written on purpose
        int order = 0; std::unordered_set<std::string> before; bool text = false; std::string links;  // lines that are only links: menus, unless the page has nothing else
        for (const std::string& x : texts[s]) {
            bool loose = true; std::string who, heading, last_table, now; bool bare = false; std::vector<std::pair<size_t, std::string>> path;  // bare: nothing has followed the heading yet
            auto done = [&] { while (!now.empty() && (now.back() == '\n' || now.back() == ' ')) now.pop_back(); no_heads(now); if (now.size() > least) text = true; if (now.size() > least && shown.find(now) == std::string::npos && before.insert(who + "\n" + now).second) all.push_back({s, order++, heading, now, who}); else if (!now.empty()) order++; now.clear(); };
            // A question or a label stays with what follows it.
            auto rest = [&] { if (!ends(now, {":\n", "：\n", "?\n", "？\n"})) done(); };
            // With all headings above it: the year or the person is often in an outer one.
            auto above = [&] { heading.clear(); for (auto& [level, h] : path) if (&h == &path.back().second || (h.size() < 100 && !alike(h, sources[s].title))) heading += (heading.empty() ? "" : " > ") + h; };
            for (size_t p = 0; p < x.size();) {
                const size_t e = std::min(x.find('\n', p), x.size()); std::string l; size_t linked = 0; int depth = 0;
                for (; p < e; p++) if (x[p] == kLink) depth++; else if (x[p] == kLinked) depth -= depth > 0; else { l += x[p]; linked += depth > 0; }
                p = e + 1; const size_t a = l.find_first_not_of(" \t\r");
                if (a != std::string::npos && (l.substr(a) == "..." || l.substr(a) == "…")) { done(); bare = false; path.clear(); heading.clear(); who.clear(); loose = true; order++; continue; }  // something is missing here, perhaps a heading, too
                if (a == std::string::npos) { if (now.size() > (who.empty() ? kPiece / 2 : kPiece)) rest(); continue; }
                l = l.substr(a, l.find_last_not_of(" \t\r") + 1 - a); if (l.find_first_not_of("|-: ") == std::string::npos) continue;  // a rule
                if (l[0] == '#') {
                    // In some documents every line is a heading: those that nothing follows are text.
                    const size_t level = std::min(l.size(), l.find_first_not_of('#')); l.erase(0, std::min(l.size(), l.find_first_not_of("# "))); if (l.empty()) continue;
                    if (!bare) done(); else if (level <= path.back().first) now += path.back().second + "\n";
                    if (now.size() > kPiece) { path.clear(); heading.clear(); done(); }
                    while (!path.empty() && path.back().first >= level) path.pop_back();
                    path.push_back({level, l}); above(); bare = true;
                    who.clear(); for (auto& [n, h] : path) if (const std::string w = without_reading(h); cast.count(same_name(w))) who = w; loose = who.empty(); last_table.clear(); continue;
                }
                if (bare && !now.empty()) { std::string h; h.swap(heading); done(); heading = h; }
                bare = false;
                if (l[0] == '|') {
                    // The whole table at once, then every row by itself; the lines of somebody's box stay together.
                    done(); std::vector<std::string> lines{l}; while (p < x.size() && x[p] == '|') { const size_t z = std::min(x.find('\n', p), x.size()); std::string n = x.substr(p, z - p); std::erase_if(n, [](char c) { return c == kLink || c == kLinked || c == '\r'; }); lines.push_back(std::move(n)); p = z + 1; }
                    const std::string whose = who; for (Row& row : rows(lines, last_table)) {
                        const auto w = cast.find(same_name(row.who)); if (w != cast.end()) { if (w->second != who) done(), who = w->second; } else if (who != whose) done(), who = whose;
                        if (cast.empty() || !all_choices(row.text)) now += row.text + "\n";
                        if (who.empty() || w != cast.end() || now.size() > 2 * kPiece) done();
                    }
                    done(); who = whose; if (lines.size() > 1 && table_rule(lines[1])) last_table = lines[0];
                    continue;
                }
                if (bool weak; !cast.empty()) if (const std::string n = who_begins(l, weak); !n.empty() && (!weak || loose || (l.starts_with("* ") && entries.count(same_name(n)))) && same_name(n) != same_name(who) && cast.count(same_name(n))) { done(); who = n; loose = weak; }  // no short line inside of somebody's part begins another
                // Bare addresses, what is only a link, and what belongs to the site instead of the page.
                if (const size_t u = l.find("https://"); !of_user && u < 40 && l.find(' ', u) == std::string::npos) continue;
                if (!of_user && linked + 4 >= l.size() && l.size() < 60 && l.find_first_of("0123456789") == std::string::npos) { if (links.size() < kPiece) links += l + "\n"; continue; }
                if (!of_user && l.size() < 120 && has_any(folded(l), {"cookie", "javascript", "copyright", "all rights reserved", "privacy policy", "sign in", "sign up", "log in", "subscribe", "newsletter", "advertisement", "ログイン", "シェア", "リンクをコピー", "ブックマーク", "会員登録", "無料登録", "スポンサーリンク", "出典：", "出典:", "引用元", "画像引用", "画像：", "【コミック】", "購入はこちら", "通販", "pic.twitter.com", "(@", "文字サイズ", "関連記事", "amazon", "楽天", "プライバシーポリシー", "目次", "広告"})) continue;
                // Of a long address inside a line only the host: the rest costs more than all the figures beside it.
                if (!of_user) for (size_t u = 0; (u = l.find("https://", u)) != std::string::npos; u += 8) { const size_t z = std::min(l.find_first_of(" \"'<>)|,", u), l.size()), h = l.find('/', u + 8); if (z > u + 48 && h < z) l.replace(h, z - h, "/…"); }
                if (!cast.empty() && all_choices(l)) continue;
                // A long paragraph is cut after a sentence, and inside one only if it does not end for long.
                std::string_view v = l; const std::string whole = heading, about = subject(l); bool parted = false;
                while (v.size() > kPiece) {
                    size_t end = std::string::npos; auto after = [&](size_t q, const char* z) { return q == std::string::npos ? q : q + std::strlen(z); };
                    for (const char* z : {"。", ". ", "! ", "? ", "！", "？"}) if (const size_t q = v.rfind(z, kPiece); q != std::string::npos && q > kPiece / 3) end = end == std::string::npos ? after(q, z) : std::max(end, after(q, z));
                    if (end == std::string::npos) for (const char* z : {"。", ". ", "! ", "? ", "！", "？"}) end = std::min(end, after(v.find(z, kPiece), z));
                    if (end > 3 * kPiece) {
                        if (v.size() <= 3 * kPiece) break;
                        end = cut(std::string(v.substr(0, 3 * kPiece + 1)), 3 * kPiece).size(); if (!end) break;
                        for (const char* z : {"、", ", ", " "}) if (const size_t q = v.rfind(z, end); q != std::string::npos && q > kPiece) { end = after(q, z); break; }
                    }
                    if (end >= v.size()) break;
                    now += v.substr(0, end); v.remove_prefix(end); done();
                    if (!parted && !about.empty() && heading.find(about) == std::string::npos) heading += (heading.empty() ? "" : " > ") + about;
                    parted = true;
                }
                l.erase(0, l.size() - v.size());
                if (now.size() + l.size() > (who.empty() ? kPiece : 2 * kPiece) && now.size() > kPiece / 3) rest();  // what is said of a person stays together
                if (l.size() < 20 || shown.find(l) == std::string::npos) now += l + "\n"; else text = true, order++;
                if (parted) done();
                heading = whole;
            }
            if (bare) { now += path.back().second + "\n"; heading.clear(); }
            done(); order++;
        }
        if (!text && !links.empty() && shown.find(links) == std::string::npos) { links.pop_back(); no_heads(links); all.push_back({s, order++, "", links}); }
    }
    const auto last_of = [](const std::string& h) { const size_t q = h.rfind(" > "); return h.substr(q == std::string::npos ? 0 : q + 3); };
    const auto only_name = [&](const Piece& p) {
        const std::string n = !p.who.empty() ? p.who : sources[p.source].place.empty() ? without_reading(last_of(p.heading)) : ""; std::string t = p.text; if (n.empty()) return false;
        for (size_t q; (q = t.find(n)) != t.npos;) t.erase(q, n.size());
        return letters(t).size() < (p.who.empty() ? 1 : 16) + (p.text.size() - t.size() ? letters(last_of(p.heading)).size() - std::min(letters(last_of(p.heading)).size(), letters(n).size()) : 0) && t.find_first_of("0123456789") == t.npos;
    };
    std::vector<std::vector<std::string>> named_only(sources.size()); for (const Piece& p : all) if (only_name(p) && !p.who.empty() && !told_of(p.who)) named_only[p.source].push_back(p.who);
    std::erase_if(all, only_name);
    for (size_t p = 0; p < sources.size(); p++) for (auto& n : named_only[p]) if (std::none_of(all.begin(), all.end(), [&](const Piece& x) { return x.source == (int)p && x.who == n; }) && std::find(announced[p].begin(), announced[p].end(), n) == announced[p].end()) announced[p].push_back(n);
    // On a page of several persons what is said of somebody unknown is marked: it would be taken for the one before.
    std::vector<std::unordered_set<std::string>> own(sources.size()); for (const Piece& p : all) if (!p.who.empty()) own[p.source].insert(p.who);
    std::vector<std::string> called; for (auto& [k, n] : cast) { called.push_back(k); for (const char* z : {" ", "・"}) for (size_t b = 0, e; b < n.size(); b = e + std::strlen(z)) { e = std::min(n.find(z, b), n.size()); if (e - b > 3) called.push_back(folded(n.substr(b, e - b))); } }
    // A page about one person may name nobody inside: "Zuko | Avatar Wiki".
    if (!cast.empty()) for (auto& x : sources) { std::string n = x.title; for (const char* z : {"|", " - ", " – ", "｜", "("}) n = n.substr(0, n.find(z)); n = name_like(n = without_reading(n)) ? same_name(n) : ""; if (n.size() > 3 && same_name(question).find(n) != std::string::npos && std::find(called.begin(), called.end(), n) == called.end()) called.push_back(n); }
    if (!cast.empty()) {
        auto names = [&](const std::string& t) { const std::string f = same_name(t); return std::any_of(called.begin(), called.end(), [&](const std::string& n) { return f.find(n) != std::string::npos; }); };
        std::vector<char> titled; for (auto& x : sources) titled.push_back(names(x.title));
        std::erase_if(all, [&](const Piece& p) { return p.who.empty() && p.heading.empty() && !titled[p.source] && (of_someone(p.text) || profile(p.text)) && !names(p.text); });
        std::vector<int> from(sources.size(), INT_MAX); for (const Piece& p : all) if (!p.who.empty()) from[p.source] = std::min(from[p.source], p.order);
        for (Piece& p : all) if (p.who.empty() && p.heading.empty() && own[p.source].size() > 1 && (of_someone(p.text) || profile(p.text) || (p.order > from[p.source] && own[p.source].size() > 5))) p.who = "?";  // among many, whatever follows a gap
    }
    // If the question names persons of a page, what the page says of others is left out: they would be taken for each other. A name counts
    // only where no longer one is meant, and not if it is part of the page's title, which may be that of the work.
    if (!cast.empty()) {
        const auto bare = same_name;
        const std::string q = bare(question); std::vector<std::unordered_map<std::string, std::pair<size_t, size_t>>> named(sources.size());
        for (const Piece& p : all) if (!p.who.empty() && p.who != "?") {
            auto [at, fresh] = named[p.source].insert({p.who, {0, 0}}); if (!fresh) continue;
            // The whole name or one of its parts, at least two kanji, three kana or three letters.
            std::vector<std::string> parts{p.who}; std::string part; for (const char* z : {" ", "・", "　", "＝"}) for (size_t b = 0, e; b < p.who.size(); b = e + std::strlen(z)) { e = std::min(p.who.find(z, b), p.who.size()); parts.push_back(p.who.substr(b, e - b)); }
            if ((unsigned char)p.who[0] >= 0xe3) { const std::string w = bare(p.who); for (size_t n = 9; n + 3 <= w.size(); n += 3) if ((unsigned char)w[w.size() - n] >= 0xe0) parts.push_back(w.substr(w.size() - n)); if (w.size() >= 12) parts.push_back(w.substr(w.size() - 6)); }
            for (auto& c : called) if (same_name(p.who).find(c) != std::string::npos) parts.push_back(c);
            for (auto& x : parts) if (const std::string w = bare(x); w.size() > 2 && ((unsigned char)w[0] < 0x80 || w.size() > 5) && w.size() > at->second.second) if (const size_t f = q.find(w); f != std::string::npos) at->second = {f, w.size()};
        }
        std::vector<std::unordered_set<std::string>> meant(sources.size());
        for (size_t s = 0; s < sources.size(); s++) { const std::string t = bare(sources[s].title); bool sure = false; for (auto& [n, a] : named[s]) {
            bool inner = !a.second; for (auto& [m, b] : named[s]) inner = inner || (b.second > a.second && b.first <= a.first && b.first + b.second >= a.first + a.second);
            if (!inner) { meant[s].insert(n); sure = sure || t.find(q.substr(a.first, a.second)) == std::string::npos; } }
            if (!sure) meant[s].clear(); }
        std::erase_if(all, [&](const Piece& p) { return !p.who.empty() && p.who != "?" && !meant[p.source].empty() && !meant[p.source].count(p.who); });
    }
    // Whom the question names, and what speaks of whom: nobody may be left without anything.
    std::vector<std::pair<std::string, bool>> asked_for; { const std::string q = same_name(question); for (auto& n : called) if (q.find(n) != std::string::npos && std::none_of(called.begin(), called.end(), [&](const std::string& m) { return m.size() > n.size() && m.find(n) != std::string::npos && q.find(m) != std::string::npos; }) && std::none_of(asked_for.begin(), asked_for.end(), [&](auto& x) { return x.first == n; })) asked_for.push_back({n, false}); }
    std::vector<std::string> only(sources.size()); for (size_t s = 0; s < sources.size(); s++) { const std::string t = same_name(sources[s].title); int n = 0; for (auto& x : asked_for) if (t.find(x.first) != std::string::npos) only[s] = x.first, n++; if (n != 1) only[s].clear(); }  // a page about one of them
    auto of = [&](const Piece& p, const std::string& n) { return same_name(p.who).find(n) != std::string::npos || (p.who.empty() && (same_name(p.heading).find(n) != std::string::npos || only[p.source] == n)); };
    auto ours = [&](const Piece& p) { return std::any_of(asked_for.begin(), asked_for.end(), [&](auto& x) { return of(p, x.first); }); };
    // What stands under his own heading or on a page about him alone comes before what is said of him in passing.
    std::vector<char> his(all.size()); if (const std::string n = same_name(person); n.size() > 2 && !of_user) {
        const auto about = [&](const std::string& t) { const std::string h = same_name(t); const size_t q = h.find(n); return q != h.npos && !starts(h, q + n.size(), {"と", "に", "を", "へ", "vs"}); };
        // 「【星の船】桜木カナを徹底解説」 is about カナ, 「ユウの名言・カナに言った言葉」 is not: before the name stands at most the work, which the question names.
        std::vector<char> page; const std::string q = same_name(question); for (auto& x : sources) {
            std::string t = x.title; for (auto [o, z] : {std::pair("【", "】"), {"「", "」"}, {"『", "』"}, {"[", "]"}}) for (size_t b, e; (b = t.find(o)) != t.npos && (e = t.find(z, b)) != t.npos;) if (t.substr(b, e - b).find(person) != t.npos) t.erase(e, std::strlen(z)), t.erase(b, std::strlen(o)); else t.erase(b, e + std::strlen(z) - b);
            t = same_name(t); const size_t at = t.find(n); std::string lead = t.substr(0, at == t.npos ? 0 : at); if (lead.ends_with("の")) lead.resize(lead.size() - 3);
            page.push_back(about(t) && (lead.size() < 13 || q.find(lead) != q.npos) && (q.find(lead) != q.npos || !has_any(lead, {"の", "と", "・", "、", "vs"})));
        }
        for (size_t i = 0; i < all.size(); i++) his[i] = !all[i].who.empty() ? about(all[i].who) : about(all[i].heading) || page[all[i].source];
    }
    // How well a piece fits the question: by the terms they share, rare ones counting more. What the title says holds a little for every piece of its page.
    auto terms = [](std::unordered_map<uint64_t, float>& to, const std::string& s, float weight) { for_terms(folded(s), [&](uint64_t h, float) { to[h] += weight; }); };
    std::vector<std::unordered_map<uint64_t, float>> title(sources.size()); for (size_t s = 0; s < sources.size(); s++) terms(title[s], sources[s].title, 0.4f);
    // Everybody of a long page: a few sentences for each come before more about anyone.
    int step = 1; if (!of_user && sources.size() == 1 && cast.size() > 5 && wants_all(question)) {
        std::vector<std::string> names; std::unordered_map<std::string, std::vector<Piece*>> by; int whole = 0; for (Piece& p : all) { whole += (int)tok.encode(p.text).size() + 8; if (!p.who.empty() && p.who != "?") { if (by[p.who].empty()) names.push_back(p.who); by[p.who].push_back(&p); } }
        for (auto& [n, of_him] : by) std::stable_partition(of_him.begin(), of_him.end(), [&](const Piece* p) { return same_name(without_reading(last_of(p->heading))) == same_name(n) || p->heading.empty(); });  // the own entry before the part of another's that names him
        if (whole > most && names.size() > 5) {
            const int share = std::max(25, (most * 9 / 10 - 60) / (int)names.size() - 10); const bool facts = has_any(asked, {"誕生日", "年齢", "何歳", "身長", "体重", "声優", "cv", "血液型", "birthday", "how old", " age", "height", "voice"});
            step = 2; for (Piece& p : all) p.order = 2 * p.order + 1;
            std::vector<Piece> heads; for (auto& n : names) { const Piece& p = *by[n][0]; Piece h{p.source, p.order - 1, p.heading, "", n}; h.text = first_words(tok, by[n], share, facts); h.brief = true; heads.push_back(std::move(h)); }
            std::erase_if(all, [](const Piece& p) { return p.text.empty(); }); all.insert(all.end(), heads.begin(), heads.end());
        }
    }
    std::unordered_map<uint64_t, int> in; double length = 0;
    for (Piece& p : all) {
        terms(p.has, p.text, 1); terms(p.has, p.heading, 0.6f); if (p.heading.find(p.who) == std::string::npos) terms(p.has, p.who, 0.6f); length += double(p.text.size()) / double(all.size()); for (auto& [h, n] : p.has) in[h]++;
        figures(folded(p.text + "\n" + p.heading), [&](int k, const std::string& n) { if (k & kinds) p.figures.insert(std::hash<std::string>()(n)); }); p.tokens = (int)tok.encode(p.text).size() + 1; p.about = p.who.empty() && !ours(p) ? 0 : p.who == "?" ? -1 : p.text.size() > 120 && of_someone(p.text) ? 9 : profile(p.text);
    }
    auto rare = [&](uint64_t h) { return std::log(1 + (double(all.size()) - in[h] + 0.5) / (in[h] + 0.5)); };
    std::unordered_map<uint64_t, double> weight, left_of; for_terms(asked, [&](uint64_t h, float w) { if (in.count(h)) weight.insert({h, w * rare(h)}); });
    double wanted = 0, top = 1e-9; for (auto& [h, w] : weight) wanted += w;
    auto fit = [&](Piece& p) {
        p.fit.clear(); p.score = 0;
        for (auto& [h, w] : weight) {
            double t = 0; if (auto i = p.has.find(h); i != p.has.end()) t = i->second; if (auto i = title[p.source].find(h); i != title[p.source].end()) t += i->second;
            if (t) { t *= w * 2 / (t + 0.5 + 0.5 * double(p.text.size()) / length); p.fit.push_back({h, t}); p.score += t; }
        }
    };
    auto rank = [](const Piece& p) { return 1 + 0.6 / (1 + 0.5 * p.source); };  // the service puts the best sources first
    for (Piece& p : all) { fit(p); p.score *= rank(p); top = std::max(top, p.score); }
    // What the best pieces of several sources say, too, is probably the answer. The 20 strongest of such terms count as well, and among
    // the figures of the kind asked for every source has a vote.
    std::unordered_map<uint64_t, std::unordered_map<int, double>> said, votes; auto raise = [](double& x, double v) { x = std::max(x, v); };
    for (Piece& p : all) { const double good = p.score / top; if (good > 0.5) for (auto& [h, n] : p.has) if (!weight.count(h)) raise(said[h][p.source], good); for (uint64_t f : p.figures) raise(votes[f][p.source], good); }
    std::vector<std::pair<double, uint64_t>> facts; for (auto& [h, by] : said) if (by.size() > 1) { double v = 0; for (auto& [s, x] : by) v += x; facts.push_back({v * rare(h), h}); }
    std::sort(facts.rbegin(), facts.rend()); if (facts.size() > 20) facts.resize(20);
    double sum = 0, strongest = 1e-9; for (auto& [v, h] : facts) sum += v;
    for (auto& [v, h] : facts) weight[h] = 0.6 * wanted * v / sum;
    std::unordered_map<uint64_t, double> vote; for (auto& [f, by] : votes) { double& v = vote[f]; for (auto& [s, x] : by) v += x * x; strongest = std::max(strongest, v); }
    for (auto& [f, v] : vote) v *= 0.5 * wanted / strongest;
    for (Piece& p : all) fit(p);
    // Again and again the piece that adds most for the time it takes to read. What has been said counts less when it is said again.
    for (auto& [h, w] : weight) left_of[h] = 1;
    std::vector<int> taken(sources.size()), opening(sources.size()); std::unordered_map<std::string, int> told; std::vector<const Piece*> keep; std::vector<char> used(all.size()), stale(all.size()); int spent = 0; double most_worth = 0;
    // Where everything is wanted, or one page is read, each person or heading has a say before one has a second.
    const bool one = !of_user && sources.size() == 1, each = !of_user && (one || wants_all(question)); const auto part = [&](const Piece& p) { return !p.who.empty() ? same_name(p.who) : one ? p.heading : std::string(); };
    bool top_first = !of_user;  // the page the service puts first always has its say, and the piece that says most, not the shortest
    for (size_t s = 0; s < sources.size(); s++) opening[s] = (int)tok.encode(cut(sources[s].title, kTitle)).size() + 25;
    // The best note is known by its name, its tags and its day, too: it comes first, and whole if it is short.
    int first_left = 0, first_long = 0; if (of_user) for (const Piece& p : all) if (!p.source) first_left++, first_long += p.tokens;
    if (first_long > most / 2) first_left = 1;
    for (;; first_left--) {
        int best = -1, price = 0; double worth = 0;
        for (size_t i = 0; i < all.size(); i++) if (!used[i] && ((!top_first && first_left <= 0) || !all[i].source)) {
            const Piece& p = all[i]; bool heading = p.heading.empty(); for (const Piece* k : keep) if (k->source == p.source) { heading = heading || k->heading == p.heading; }
            const int cost = p.tokens + (taken[p.source] ? 0 : opening[p.source]) + (heading ? 0 : (int)p.heading.size() / 4 + 2); if (spent + cost > most) continue;
            const std::string whose = each ? part(p) : ""; const bool fresh = !whose.empty() && whose != "?" && !told[whose];  // what was said of one is not yet said of the next: the ninth pillar comes before who is none
            if (step > 1 && fresh && !p.brief && !p.who.empty()) continue;  // no age of somebody who has not been introduced
            double v = of_user ? 0.05 * wanted / (1 + 0.1 * p.order) + 0.01 : 0.01; for (auto& [h, t] : p.fit) v += t * (fresh ? 1 : left_of[h]);  // never nothing: question and page may be in different languages
            if (fresh && each) v = (v + 0.3 * wanted) * (p.brief ? 30 : 1);  // somebody of whom nothing has been said, whatever the words
            for (uint64_t f : p.figures) v += vote[f];
            v *= stale[i] ? 0.2 : 1; if (asked_for.size() > 1) for (auto& [n, had] : asked_for) if (!had && of(p, n)) { v *= 3; break; }
            if (fresh) v *= 3 * (p.about < 2 || p.about == 9 ? std::min(1.0, 0.4 + double(p.text.size()) / 200) : 0.4);  // who it is before the box with age and size
            v *= p.about == 9 ? 2.5 : p.about > 1 ? 2 : p.about < 0 ? 0.3 : 1;  // what a person is like, then the profile, before all else
            v *= rank(p) * std::pow(0.7, p.who.empty() ? taken[p.source] : told[part(p)]) / std::pow(cost + 20, top_first ? 0.2 : 0.6); if (v > worth) { worth = v; best = (int)i; price = cost; }
        }
        if (best < 0 && (top_first || first_left > 0)) { top_first = false; continue; }
        if (best < 0) break;
        most_worth = std::max(most_worth, worth); if (of_user && first_left <= 0 && spent > most / 3 && worth < 0.1 * most_worth) break;  // notes have few words in common with what they do not speak of
        top_first = top_first && spent + price < 300;
        const Piece& p = all[best]; used[best] = 1; keep.push_back(&p); if (!p.who.empty()) for (size_t i = 0; i < all.size(); i++) if (!used[i] && !stale[i] && !all[i].who.empty() && (all[i].source != p.source || all[i].who == p.who) && copied(all[i].text, p.text)) stale[i] = 1;  // pages copy the official words
        for (auto& [n, had] : asked_for) had = had || (p.tokens > 40 && of(p, n));
        taken[p.source]++; told[part(p)]++; spent += price;
        for (auto& [h, t] : p.fit) if (p.has.count(h)) left_of[h] *= 0.6;
        for (uint64_t f : p.figures) vote[f] *= 0.5;
    }
    // What is said of him in passing makes room for what is about him and had none, the least useful first; a part of the room stays for it.
    if (std::find(his.begin(), his.end(), 1) != his.end()) {
        const auto cost = [&](const std::vector<const Piece*>& k) { int n = 0; std::set<int> page; std::set<std::pair<int, std::string>> under; for (const Piece* p : k) n += p->tokens + (page.insert(p->source).second ? opening[p->source] : 0) + (p->heading.empty() || !under.insert({p->source, p->heading}).second ? 0 : (int)p->heading.size() / 4 + 2); return n; };
        const auto is_his = [&](const Piece* p) { return his[size_t(p - all.data())] != 0; };
        const auto good = [&](const Piece& p) { return (p.score + 0.1 * wanted) * (p.about == 9 ? 2.5 : p.about > 1 ? 2 : 1) * rank(p) * std::min(1.0, 0.2 + double(p.text.size()) / 200) / std::pow(p.tokens + 20, 0.2); };  // what tells most, not a caption
        std::vector<size_t> more; for (size_t i = 0; i < all.size(); i++) if (his[i] && !used[i] && !stale[i]) more.push_back(i);
        std::stable_sort(more.begin(), more.end(), [&](size_t a, size_t b) { return good(all[a]) > good(all[b]); });
        for (size_t i : more) {
            auto k = keep; k.push_back(&all[i]); int passing = 0; for (const Piece* p : k) if (!is_his(p)) passing += p->tokens;
            while (cost(k) > most) { auto p = std::find_if(k.rbegin(), k.rend(), [&](const Piece* x) { return !is_his(x); }); if (p == k.rend() || (passing -= (*p)->tokens) < most / 6) break; k.erase(std::next(p).base()); }
            if (cost(k) <= most) keep = std::move(k);
        }
        std::fill(taken.begin(), taken.end(), 0); for (const Piece* p : keep) taken[p->source]++;
    }
    std::vector<WebSource> left; std::string r;
    for (size_t s = 0; s < sources.size(); s++) {
        if (!taken[s]) continue;
        WebSource& x = sources[s]; if (!x.number) x.number = first++; std::string host = x.url.substr(x.url.find("//") + 2); host = cut(host.substr(0, host.find_first_of("/?#")), 100); if (host.rfind("www.", 0) == 0) host.erase(0, 4);
        if (!x.place.empty()) { const size_t e = x.place.rfind('/'); host = e == std::string::npos ? "note" : "note in " + cut(x.place.substr(0, e), 100); }
        host = one_line(host); x.date = one_line(x.date); x.title = one_line(x.title); if (x.title.empty()) x.title = host;
        std::string title = unnumbered(x.title); if (title.size() > kTitle) title = cut(title, kTitle) + "…";
        r += (r.empty() ? "[" : "\n\n[") + std::to_string(x.number) + "] " + title + " | " + host + (!x.place.empty() ? (x.date.empty() ? "" : ", " + x.date) : x.date.empty() ? ", date unknown" : ", published " + x.date);
        std::vector<const Piece*> mine; for (const Piece* k : keep) if (k->source == (int)s) mine.push_back(k); std::sort(mine.begin(), mine.end(), [](auto* a, auto* b) { return a->order < b->order; });
        std::string heading = title, who;  // each is written once
        for (int last = -1; const Piece* k : mine) {
            if (last >= 0 && k->order > last + step && k->who == who) r += "\n…";  // something is left out here
            last = k->order;
            std::string under = k->heading.empty() || alike(k->heading, x.title) ? title : k->heading;  // under none that is known: the page's
            if (!k->who.empty()) under = "【" + (k->who == "?" ? std::string("? (the name was cut off, not the one above)") : k->who) + "】" + (under == title || (last_of(under).find(k->who) < 7 && without_reading(last_of(under)) == k->who) ? "" : " " + under);
            if (under != heading) r += k->who != who ? "\n\n" : "\n", r += k->who.empty() ? "# " + under : under;
            who = k->who;
            heading = under; r += "\n" + k->text;
        }
        // Never a silent gap: whom or what of the page the text does not show.
        if (each) {
            // Who is only mentioned in the text about another one is not shown. The persons first, then the headings.
            std::vector<std::string> gone; std::set<std::string> known{"?"}; for (const Piece* k : keep) known.insert(same_name(k->who)), known.insert(same_name(without_reading(last_of(k->heading))));
            for (const bool person : {true, false}) for (const Piece& p : all) if (p.source == (int)s && p.who.empty() != person && (person || one)) {
                const std::string n = person ? p.who : last_of(p.heading), k = same_name(without_reading(n)); if ((person || step == 1) && k.size() > 2 && n.size() <= 60 && !has_any(n, {"CV"}) && known.insert(k).second) gone.push_back(n);
            }
            const size_t most_names = one ? 30 : 8;
            if (one && cast.size() > 2 && !announced[s].empty()) { r += "\n\n(Only the name stands on the page, nothing about them: "; for (auto& n : announced[s]) r += (&n == &announced[s][0] ? "" : ", ") + n; r += ". Write just that.)"; }
            // The box of facts alone tempts to guess the rest: a role, a job.
            std::vector<std::string> bare; if (one) for (const Piece* k : mine) if (!k->who.empty() && k->who != "?" && !told_of(k->who) && std::find(bare.begin(), bare.end(), k->who) == bare.end() && std::none_of(all.begin(), all.end(), [&](const Piece& p) { return p.who == k->who && !only_facts(p.text, p.who); })) bare.push_back(k->who);
            if (!bare.empty()) { r += "\n\n(Only these facts are known of: "; for (auto& n : bare) r += (&n == &bare[0] ? "" : ", ") + n; r += ". Give just them, and no role or relation that is not written there.)"; }
            if (one && gone.empty() && known.size() > 5) r += step > 1 ? "\n\n(Everybody who was found on this page is above.)" : "\n\n(Every person and heading that was found on this page is above.)";  // or it is opened again and again
            if (!gone.empty()) { r += "\n\n(Left out here for want of room: "; for (size_t i = 0; i < std::min(gone.size(), most_names); i++) r += (i ? ", " : "") + gone[i]; if (gone.size() > most_names) r += " and " + std::to_string(gone.size() - most_names) + " more"; r += ". The page describes them. To tell of them, call open_page with their names as the goal; never write that the page says nothing of them.)"; }
        }
        left.push_back(std::move(x));
    }
    sources = std::move(left); return r;
}

}  // namespace mk
