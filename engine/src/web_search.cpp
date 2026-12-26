#include "web_search.h"

#include <regex>
#include <set>
#include <sstream>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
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

// Said to the user, who can do something about it.
static std::string refused(double seconds, bool key) {
    const int m = (int)std::ceil(seconds / 60);
    return "検索サービスに断られました(使える量の上限)。あと約" + (m < 120 ? std::to_string(m) + "分" : std::to_string((m + 59) / 60) + "時間") + "は検索できません" + (key ? "" : "。--search-key-file で鍵を指定すると、上限が上がります");
}

std::vector<WebSource> WebSearch::call(const std::string& body, const Cancel& cancel, const Wait& wait) const {
    bool waited = false;
    const auto opens = [&] {
        for (double left; (left = *closed_ - now_s()) > 0; waited = true)
            if (waited || left > kPatience || !wait || !wait(left)) throw std::runtime_error(refused(left, !key_.empty()));
    };
    opens();
    // Everything goes through standard input, where other programs cannot see it.
    std::string c = "url = " + quoted(url_) + "\nproto = \"=https\"\nsilent\nmax-time = 25\nconnect-timeout = 8\nmax-filesize = 8000000\nuser-agent = \"modelkaizo\"\nwrite-out = \"\\n%{http_code} %header{retry-after}\"\n"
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
std::vector<WebSource> WebSearch::open(const std::string& url, const std::string& goal, const Cancel& cancel, const Wait& wait) const {
    Json u = Json::array(); u.a.push_back(url); Json a = Json::object({{"urls", u}}); if (!goal.empty()) a.set("objective", cut(goal, 200));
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
    int source, order; std::string heading, table, text; int tokens = 0;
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
// Whether one of them says all that the other says.
static bool alike(const std::string& a, const std::string& b) { auto bare = [](std::string s) { s = folded(s); std::erase_if(s, [](char c) { return c == ' ' || c == '\n' || c == '\t'; }); return s; }; const std::string x = bare(a), y = bare(b); return x.find(y) != std::string::npos || y.find(x) != std::string::npos; }
std::string condense(const Tokenizer& tok, std::vector<WebSource>& sources, const std::string& question, int most, int first, const std::string& shown) {
    constexpr size_t kPiece = 300, kTitle = 110;  // bytes
    const std::string asked = folded(question); const int kinds = kinds_asked(asked); std::vector<Piece> all;
    // Pieces of a few lines, and every row of a table by itself. The heading they stand under and the first row of the table go with each.
    for (int s = 0; s < (int)sources.size(); s++) {
        const bool note = !sources[s].place.empty(); const size_t least = note ? 1 : 8;  // in a note every line was written on purpose
        int order = 0; std::unordered_set<std::string> before; bool text = false; std::string links;  // lines that are only links: menus, unless the page has nothing else
        for (const std::string& excerpt : sources[s].excerpts) {
            const std::string x = plain(excerpt); std::string heading, table, now; bool in_table = false, bare = false;  // bare: nothing has followed the heading yet
            auto done = [&] { while (!now.empty() && (now.back() == '\n' || now.back() == ' ')) now.pop_back(); no_heads(now); if (now.size() > least) text = true; if (now.size() > least && shown.find(now) == std::string::npos && before.insert(now).second) all.push_back({s, order++, heading, in_table ? table : "", now}); now.clear(); };
            for (size_t p = 0; p < x.size();) {
                const size_t e = std::min(x.find('\n', p), x.size()); std::string l; size_t linked = 0; int depth = 0;
                for (; p < e; p++) if (x[p] == kLink) depth++; else if (x[p] == kLinked) depth -= depth > 0; else { l += x[p]; linked += depth > 0; }
                p = e + 1; const size_t a = l.find_first_not_of(" \t\r");
                if (a == std::string::npos || l == "...") { if (in_table || now.size() > kPiece / 2) done(); if (a != std::string::npos) in_table = false; continue; }
                l = l.substr(a, l.find_last_not_of(" \t\r") + 1 - a); if (l.find_first_not_of("|-: ") == std::string::npos) continue;  // a rule
                if (l[0] == '#') {
                    // In some documents every line is a heading: those that nothing follows are text.
                    l.erase(0, std::min(l.size(), l.find_first_not_of("# "))); if (bare) now += heading + "\n"; else done();
                    if (now.size() > kPiece) { heading.clear(); done(); }
                    heading = l; bare = true; in_table = false; continue;
                }
                if (bare && !now.empty()) { std::string h; h.swap(heading); done(); heading = h; }
                bare = false;
                if (l[0] == '|') { if (!in_table) { done(); in_table = true; table = l.size() < 300 ? l : ""; if (!table.empty()) continue; } } else if (in_table) { done(); in_table = false; }
                // Bare addresses, what is only a link, and what belongs to the site instead of the page.
                if (const size_t u = l.find("https://"); !note && u < 40 && l.find(' ', u) == std::string::npos) continue;
                if (!note && !in_table && linked + 4 >= l.size() && l.size() < 60 && l.find_first_of("0123456789") == std::string::npos) { if (links.size() < kPiece) links += l + "\n"; continue; }
                if (!note && !in_table && l.size() < 120 && has_any(folded(l), {"cookie", "javascript", "copyright", "all rights reserved", "privacy policy", "sign in", "sign up", "log in", "subscribe", "newsletter", "advertisement", "ログイン", "シェア", "リンクをコピー", "ブックマーク", "会員登録", "無料登録", "スポンサーリンク", "プライバシーポリシー", "目次", "広告"})) continue;
                // A long paragraph is cut after a sentence.
                std::string_view v = l;
                while (v.size() > kPiece) {
                    size_t end = std::string::npos; for (const char* z : {"。", ". ", "! ", "? ", "！", "？", "、", ", ", " "}) { const size_t q = v.rfind(z, kPiece); if (q != std::string::npos && q > kPiece / 3) { end = q + std::char_traits<char>::length(z); break; } }
                    if (end == std::string::npos && !(end = cut(std::string(v.substr(0, kPiece + 1)), kPiece).size())) break;
                    now += v.substr(0, end); v.remove_prefix(end); done();
                }
                l.erase(0, l.size() - v.size());
                if (now.size() + l.size() > kPiece && now.size() > kPiece / 3) done();
                if (l.size() < 20 || shown.find(l) == std::string::npos) now += l + "\n"; else text = true;
                if (in_table) done();
            }
            if (bare) { now += heading + "\n"; heading.clear(); }
            done();
        }
        if (!text && !links.empty() && shown.find(links) == std::string::npos) { links.pop_back(); no_heads(links); all.push_back({s, order++, "", "", links}); }
    }
    // How well a piece fits the question: by the terms they share, rare ones counting more. What the title says holds a little for every piece of its page.
    auto terms = [](std::unordered_map<uint64_t, float>& to, const std::string& s, float weight) { for_terms(folded(s), [&](uint64_t h, float) { to[h] += weight; }); };
    std::vector<std::unordered_map<uint64_t, float>> title(sources.size()); for (size_t s = 0; s < sources.size(); s++) terms(title[s], sources[s].title, 0.4f);
    std::unordered_map<uint64_t, int> in; double length = 0;
    for (Piece& p : all) {
        terms(p.has, p.text, 1); terms(p.has, p.heading, 0.6f); terms(p.has, p.table, 0.6f); length += double(p.text.size()) / double(all.size()); for (auto& [h, n] : p.has) in[h]++;
        figures(folded(p.text + "\n" + p.heading), [&](int k, const std::string& n) { if (k & kinds) p.figures.insert(std::hash<std::string>()(n)); }); p.tokens = (int)tok.encode(p.text).size() + 1;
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
    std::vector<int> taken(sources.size()), opening(sources.size()); std::vector<const Piece*> keep; std::vector<char> used(all.size()); int spent = 0; double most_worth = 0;
    for (size_t s = 0; s < sources.size(); s++) opening[s] = (int)tok.encode(cut(sources[s].title, kTitle)).size() + 25;
    // The best note is known by its name, its tags and its day, too: it comes first, and whole if it is short.
    int first_left = 0, first_long = 0; if (!sources.empty() && !sources[0].place.empty()) for (const Piece& p : all) if (!p.source) first_left++, first_long += p.tokens;
    if (first_long > most / 2) first_left = 1;
    for (;; first_left--) {
        int best = -1, price = 0; double worth = 0;
        for (size_t i = 0; i < all.size(); i++) if (!used[i] && (first_left <= 0 || !all[i].source)) {
            const Piece& p = all[i]; bool heading = p.heading.empty(), table = p.table.empty(); for (const Piece* k : keep) if (k->source == p.source) { heading = heading || k->heading == p.heading; table = table || k->table == p.table; }
            const int cost = p.tokens + (taken[p.source] ? 0 : opening[p.source]) + (heading ? 0 : (int)p.heading.size() / 4 + 2) + (table ? 0 : (int)p.table.size() / 3); if (spent + cost > most) continue;
            const bool note = !sources[p.source].place.empty(); double v = note ? 0.05 * wanted / (1 + 0.1 * p.order) + 0.01 : 0.01; for (auto& [h, t] : p.fit) v += t * left_of[h];  // never nothing: question and page may be in different languages
            for (uint64_t f : p.figures) v += vote[f];
            v *= rank(p) * std::pow(0.7, taken[p.source]) / std::pow(cost + 20, 0.6); if (v > worth) { worth = v; best = (int)i; price = cost; }
        }
        if (best < 0) { if (first_left > 0) continue; break; }
        most_worth = std::max(most_worth, worth); if (first_left <= 0 && spent > most / 3 && worth < 0.1 * most_worth && !sources[all[best].source].place.empty()) break;  // notes have few words in common with what they do not speak of
        const Piece& p = all[best]; used[best] = 1; keep.push_back(&p); taken[p.source]++; spent += price;
        for (auto& [h, t] : p.fit) if (p.has.count(h)) left_of[h] *= 0.6;
        for (uint64_t f : p.figures) vote[f] *= 0.5;
    }
    std::vector<WebSource> left; std::string r;
    for (size_t s = 0; s < sources.size(); s++) {
        if (!taken[s]) continue;
        WebSource& x = sources[s]; if (!x.number) x.number = first++; std::string host = x.url.substr(x.url.find("//") + 2); host = cut(host.substr(0, host.find_first_of("/?#")), 100); if (host.rfind("www.", 0) == 0) host.erase(0, 4);
        if (!x.place.empty()) { const size_t e = x.place.rfind('/'); host = e == std::string::npos ? "note" : "note in " + cut(x.place.substr(0, e), 100); }
        host = one_line(host); x.date = one_line(x.date); x.title = one_line(x.title); if (x.title.empty()) x.title = host;
        std::string title = unnumbered(x.title); if (title.size() > kTitle) title = cut(title, kTitle) + "…";
        r += (r.empty() ? "[" : "\n\n[") + std::to_string(x.number) + "] " + title + " | " + host + (x.date.empty() ? "" : (x.place.empty() ? ", published " : ", ") + x.date);
        std::vector<const Piece*> mine; for (const Piece* k : keep) if (k->source == (int)s) mine.push_back(k); std::sort(mine.begin(), mine.end(), [](auto* a, auto* b) { return a->order < b->order; });
        std::string heading = title, table;  // each is written once
        for (const Piece* k : mine) {
            if (k->heading != heading && !k->heading.empty() && !alike(k->heading, x.title)) r += "\n# " + k->heading;
            if (k->table != table && !k->table.empty()) r += "\n" + k->table;
            heading = k->heading; table = k->table; r += "\n" + k->text;
        }
        left.push_back(std::move(x));
    }
    sources = std::move(left); return r;
}

}  // namespace mk
