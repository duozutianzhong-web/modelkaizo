#include "web_search.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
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

std::vector<WebSource> WebSearch::call(const std::string& body, const Cancel& cancel) const {
    // Everything goes through standard input, where other programs cannot see it.
    std::string c = "url = " + quoted(url_) + "\nproto = \"=https\"\nsilent\nmax-time = 25\nconnect-timeout = 8\nmax-filesize = 8000000\nuser-agent = \"modelkaizo\"\nwrite-out = \"\\n%{http_code}\"\n"
        "header = \"Content-Type: application/json\"\nheader = \"Accept: application/json, text/event-stream\"\nheader = \"MCP-Protocol-Version: 2025-06-18\"\n";
    if (!key_.empty()) c += "header = " + quoted("Authorization: Bearer " + key_) + "\n";
    c += "data-raw = " + quoted(body) + "\n";
    // Tried again here if need be: curl would wait for as long as the service says, up to hours, and put the answers of both attempts one after the other.
    std::string out; int code = 0, status = 0; const double start = now_s();
    for (bool again = false;; again = true) {
        out.clear(); code = run_program({"curl", "--disable", "--config", "-"}, c, out, cancel);
        if (cancel && cancel()) return {};
        if (code == -1) throw std::runtime_error("ネット検索にはcurlが必要です。見つかりませんでした");
        const size_t p = out.rfind('\n'); status = p == std::string::npos ? 0 : std::atoi(out.c_str() + p + 1); if (p != std::string::npos) out.resize(p);
        if (again || (!code && status < 500) || now_s() - start > 10) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
    }
    if (code) throw std::runtime_error(code == 28 ? "検索サービスの返事が間に合いませんでした" : "検索サービスにつながりませんでした(curl " + std::to_string(code) + ")");
    if (status == 429) throw std::runtime_error("検索サービスの無料枠を使い切りました。しばらく待つか、--search-key-file で鍵を指定してください");
    if (status != 200) throw std::runtime_error("検索サービスのエラー(" + std::to_string(status) + ")");
    return parse(out);
}
static std::string request(const char* tool, Json arguments) {
    return Json::object({{"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/call"}, {"params", Json::object({{"name", tool}, {"arguments", std::move(arguments)}})}}).dump();
}
std::vector<WebSource> WebSearch::search(const std::string& goal, const std::vector<std::string>& queries, const Cancel& cancel) const {
    Json q = Json::array(); for (auto& s : queries) if (!s.empty() && q.a.size() < 5) q.a.push_back(s); if (q.a.empty()) q.a.push_back(goal);
    return call(request("web_search", Json::object({{"objective", goal}, {"search_queries", q}})), cancel);
}
std::vector<WebSource> WebSearch::open(const std::string& url, const std::string& goal, const Cancel& cancel) const {
    Json u = Json::array(); u.a.push_back(url); Json a = Json::object({{"urls", u}}); if (!goal.empty()) a.set("objective", cut(goal, 200));
    return call(request("web_fetch", std::move(a)), cancel);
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
            if (i + 1 < s.size() && s[i + 1] == '(' && end[i + 1]) { r[from] = '\0'; i = end[i + 1]; continue; }
        }
        r += s[i];
    }
    std::erase(r, '\0'); return unnumbered(std::move(r));
}
// A line of a page that begins like the head of a source, "[3] Title | host", would be taken for one, also in code.
static void no_heads(std::string& s) {
    for (size_t i = 0, e; i < s.size(); i++) if (s[i] == '[' && (!i || s[i - 1] == '\n') && (e = s.find_first_not_of("0123456789", i + 1)) != std::string::npos && e > i + 1 && s[e] == ']') { s[i] = '('; s[e] = ')'; }
}
static std::string one_line(const std::string& s) { std::string r; for (char c : s) { if ((unsigned char)c < ' ') c = ' '; if (c != ' ' || (!r.empty() && r.back() != ' ')) r += c; } return r; }

std::string letters(const std::string& s) {
    static constexpr std::string_view kMarks = "。、？！「」・　";  // three bytes each
    std::string r; for (size_t i = 0; i < s.size(); i++) { const unsigned char c = s[i]; if (c >= 0xe0 && kMarks.find(std::string_view(s).substr(i, 3)) != kMarks.npos) i += 2; else if (c >= 0x80 || std::isalnum(c)) r += char(std::tolower(c)); }
    return r;
}
bool copied(const std::string& words, const std::string& written) {
    constexpr size_t kLong = 72;  // 24 Japanese characters, a dozen English words
    if (words == written) return true;
    std::unordered_set<std::string_view> pieces; const std::string_view a = words, b = written;
    for (size_t i = 0; i + kLong <= a.size(); i++) pieces.insert(a.substr(i, kLong));
    if (!pieces.empty()) for (size_t i = 0; i + kLong <= b.size(); i++) if (pieces.count(b.substr(i, kLong))) return true;
    return false;
}

namespace { struct Piece { int source, order; std::string heading, table, text; std::unordered_map<uint64_t, int> has; double score = 0; int tokens = 0; }; }

std::string condense(const Tokenizer& tok, std::vector<WebSource>& sources, const std::string& question, int most, int first) {
    std::unordered_map<uint64_t, float> want; for_terms(question, [&](uint64_t h, float w) { want.insert({h, w}); });
    // Pieces of a few lines. The heading they stand under and the first row of a table go with each.
    constexpr size_t kPiece = 420; std::vector<Piece> all;
    for (int s = 0; s < (int)sources.size(); s++) {
        int order = 0;
        for (const std::string& excerpt : sources[s].excerpts) {
            const std::string x = plain(excerpt); std::string heading, table, now; bool in_table = false;
            auto done = [&] { while (!now.empty() && (now.back() == '\n' || now.back() == ' ')) now.pop_back(); no_heads(now); if (now.size() > 8) all.push_back({s, order++, heading, in_table ? table : "", now, {}}); now.clear(); };
            for (size_t p = 0; p < x.size();) {
                size_t e = x.find('\n', p); if (e == std::string::npos) e = x.size(); std::string_view l = std::string_view(x).substr(p, e - p); p = e + 1;
                const size_t a = l.find_first_not_of(" \t"); if (a == std::string::npos || l == "...") { if (in_table || now.size() > kPiece / 2) done(); in_table = false; continue; }
                l = l.substr(a, l.find_last_not_of(" \t\r") + 1 - a); if (l.find_first_not_of("|-: ") == std::string::npos) continue;  // a rule
                if (l[0] == '#') { done(); l.remove_prefix(std::min(l.find_first_not_of("# "), l.size())); heading = l.size() < 160 ? l : ""; in_table = false; if (heading.empty()) (now = l) += '\n'; continue; }
                if (l[0] == '|' && !in_table) { done(); in_table = true; table = l.size() < 200 ? l : ""; if (!table.empty()) continue; }
                else if (l[0] != '|' && in_table) { done(); in_table = false; }
                // A long paragraph is cut after a sentence.
                while (l.size() > kPiece) {
                    size_t cut = std::string::npos; for (const char* end : {"。", ". ", "! ", "? ", "！", "？", "、", ", ", " "}) { const size_t q = l.rfind(end, kPiece); if (q != std::string::npos && q > kPiece / 3) { cut = q + std::char_traits<char>::length(end); break; } }
                    if (cut == std::string::npos) { cut = kPiece; while (cut && (l[cut] & 0xC0) == 0x80) cut--; if (!cut) break; }
                    now += l.substr(0, cut); l.remove_prefix(cut); done();
                }
                if (now.size() + l.size() > kPiece && now.size() > kPiece / 3) done();
                now += l; now += '\n';
            }
            done();
        }
    }
    std::unordered_map<uint64_t, int> in; double length = 0; for (Piece& p : all) { for_terms(p.heading + "\n" + p.table + "\n" + p.text, [&](uint64_t h, float) { p.has[h]++; }); length += double(p.text.size()); for (auto& [h, n] : p.has) if (want.count(h)) in[h]++; }
    const double N = double(all.size()); length /= std::max(1.0, N);
    for (Piece& p : all) {
        for (auto& [h, w] : want) if (auto i = p.has.find(h); i != p.has.end()) { const double k = in[h], t = i->second; p.score += w * std::log(1 + (N - k + 0.5) / (k + 0.5)) * t * 2.2 / (t + 1.2 * (0.4 + 0.6 * double(p.text.size()) / length)); }
        // The service puts the best sources first, and pages say what matters most at their beginning.
        p.score = (p.score + 0.5) * (1 + 0.6 / (1 + 0.5 * p.source)) * (p.order ? 1 : 1.25); p.tokens = (int)tok.encode(p.heading + p.table + p.text).size();
    }
    std::vector<int> taken(sources.size()); std::vector<const Piece*> keep; std::vector<char> used(all.size()); int spent = 0; std::unordered_set<int> seen;
    for (;;) {
        int best = -1; double top = 0;
        for (size_t i = 0; i < all.size(); i++) if (!used[i]) { const double v = all[i].score * std::pow(0.75, taken[all[i].source]); if (v > top) { top = v; best = (int)i; } }
        if (best < 0) break;
        used[best] = 1; const Piece& p = all[best]; const int cost = p.tokens + (taken[p.source] ? 2 : 40); if (spent + cost > most) { if (spent > most * 3 / 4) break; continue; }
        // What another source has said almost word for word is not worth reading again.
        bool again = false; for (const Piece* k : keep) { int same = 0; for (auto& [h, n] : p.has) same += (int)k->has.count(h); if (same > 0.8 * double(p.has.size())) { again = true; break; } }
        if (again) continue;
        keep.push_back(&p); taken[p.source]++; spent += cost;
    }
    std::vector<WebSource> left; std::string r;
    for (size_t s = 0; s < sources.size(); s++) {
        if (!taken[s]) continue;
        WebSource& x = sources[s]; x.number = first + (int)left.size(); std::string host = x.url.substr(x.url.find("//") + 2); host = cut(host.substr(0, host.find_first_of("/?#")), 100); if (host.rfind("www.", 0) == 0) host.erase(0, 4);
        host = one_line(host); x.date = one_line(x.date); x.title = one_line(x.title); if (x.title.empty()) x.title = host; const std::string title = unnumbered(x.title);
        r += (r.empty() ? "[" : "\n\n[") + std::to_string(x.number) + "] " + title + " | " + host + (x.date.empty() ? "" : ", published " + x.date);
        std::vector<const Piece*> mine; for (const Piece* k : keep) if (k->source == (int)s) mine.push_back(k); std::sort(mine.begin(), mine.end(), [](auto* a, auto* b) { return a->order < b->order; });
        std::string heading = title, table;  // each is written once
        for (const Piece* k : mine) {
            if (k->heading != heading && !k->heading.empty()) r += "\n# " + k->heading;
            if (k->table != table && !k->table.empty()) r += "\n" + k->table;
            heading = k->heading; table = k->table; r += "\n" + k->text;
        }
        left.push_back(std::move(x));
    }
    sources = std::move(left); return r;
}

}  // namespace mk
