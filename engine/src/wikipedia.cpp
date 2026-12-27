#include "wikipedia.h"

#include <algorithm>
#include <cstring>
#include <initializer_list>
#include <sstream>
#include <stdexcept>

#include "json.h"

namespace mk::wikipedia {
namespace {
std::string encoded(const std::string& s) { std::string r; for (unsigned char c : s) if (std::isalnum(c) || std::strchr("-_.~", c)) r += char(c); else { static const char* d = "0123456789ABCDEF"; r += '%'; r += d[c >> 4]; r += d[c & 15]; } return r; }
std::string decoded(const std::string& s) { std::string r; for (size_t i = 0; i < s.size(); i++) if (s[i] == '%' && i + 2 < s.size() && std::isxdigit((unsigned char)s[i + 1]) && std::isxdigit((unsigned char)s[i + 2])) { r += char(std::stoi(s.substr(i + 1, 2), nullptr, 16)); i += 2; } else r += s[i]; return r; }
std::string trimmed(const std::string& s) { const size_t a = s.find_first_not_of(" \t\r\n"); return a == s.npos ? "" : s.substr(a, s.find_last_not_of(" \t\r\n") + 1 - a); }
std::string small(std::string s) { for (char& c : s) if (c >= 'A' && c <= 'Z') c += 32; return s; }
bool any_of(const std::string& s, std::initializer_list<const char*> l) { return std::any_of(l.begin(), l.end(), [&](const char* w) { return s == w; }); }
bool begins(const std::string& s, std::initializer_list<const char*> l) { return std::any_of(l.begin(), l.end(), [&](const char* w) { return s.starts_with(w); }); }
std::string at(std::string place, const char* language) { if (const size_t p = place.find("{}"); p != place.npos) place.replace(p, 2, language); return place; }
constexpr const char* kAsked = "?action=query&format=json&formatversion=2&redirects=1&prop=revisions%7Cinfo&rvprop=content&rvslots=main&inprop=url";

// The end of what begins with `open` at p, behind its `close`; all of the rest if it does not end.
size_t behind(const std::string& s, size_t p, const char* open, const char* close) {
    for (int deep = 0; p + 1 < s.size();) { if (!s.compare(p, 2, open)) deep++, p += 2; else if (!s.compare(p, 2, close)) { p += 2; if (!--deep) return p; } else p++; }
    return s.size();
}
std::vector<std::string> parts(const std::string& s, const std::string& at) {
    std::vector<std::string> r(1);
    for (size_t p = 0; p < s.size();) {
        size_t e = p; if (!s.compare(p, 2, "{{")) e = behind(s, p, "{{", "}}"); else if (!s.compare(p, 2, "[[")) e = behind(s, p, "[[", "]]");
        if (e > p) { r.back().append(s, p, e - p); p = e; } else if (!s.compare(p, at.size(), at)) r.emplace_back(), p += at.size(); else r.back() += s[p++];
    }
    return r;
}
std::string words_of(const std::string& s, int deep);

std::string filled(const std::string& inner, int deep) {
    const auto p = parts(inner, "|"); const std::string name = small(trimmed(p[0])); std::vector<std::string> v; std::string r; const bool box = name.find("infobox") != name.npos || name.find("基礎情報") != name.npos;
    for (size_t i = 1; i < p.size(); i++) {
        const size_t e = p[i].find('='); const bool named = e != p[i].npos && p[i].find_first_of("[{<") >= e;
        if (!named) v.push_back(trimmed(words_of(p[i], deep))); else if (const std::string n = trimmed(p[i].substr(0, e)); n == "1" || n == "2") v.push_back(trimmed(words_of(p[i].substr(e + 1), deep)));
        else if (box) { std::string x = trimmed(words_of(p[i].substr(e + 1), deep)); std::replace(x.begin(), x.end(), '\n', ' '); if (!x.empty() && x.size() < 300 && !begins(small(n), {"image", "画像", "caption", "file", "color", "width", "ファイル"})) r += n + ": " + x + "\n"; }
    }
    if (box) return "\n" + r;
    const auto n = [&](size_t i) { return i < v.size() ? v[i] : std::string(); };
    if (any_of(name, {"lang", "color", "font color", "colored"})) return n(1);
    if (begins(name, {"lang-", "仮リンク", "interlang", "ill"})) return n(0);
    if (begins(name, {"読み仮名", "ruby", "ルビ", "ふりがな", "nihongo"})) return n(0) + (n(1).empty() ? "" : "（" + n(1) + "）");
    if (any_of(name, {"nowrap", "small", "big", "bold", "vanchor", "visible anchor", "val", "quote", "quotation", "cquote", "要出典範囲"})) return n(0);
    if (any_of(name, {"convert", "cvt"})) return n(0) + " " + n(1);
    if (begins(name, {"birth date", "death date", "start date", "end date", "生年月日", "没年月日", "死亡年月日"})) { for (auto& x : v) if (!x.empty() && x.find_first_not_of("0123456789") == x.npos && std::count(r.begin(), r.end(), '-') < 2) r += (r.empty() ? "" : "-") + x; return r; }
    if (any_of(name, {"plainlist", "flatlist", "hlist", "ubl", "unbulleted list", "plain list"})) { for (auto& x : v) r += (r.empty() ? "" : ", ") + x; return r; }
    return "";
}
int spans(const std::string& marks, const char* what) { const size_t p = marks.find(what); if (p == marks.npos) return 1; const size_t d = marks.find_first_of("0123456789", p); return d == marks.npos || d > p + 12 ? 1 : std::clamp(std::atoi(marks.c_str() + d), 1, 100); }
// A cell over several rows stands in each of them: a line has to be right by itself.
std::string table(const std::string& s, int deep) {
    struct Down { int left = 0; std::string text; }; std::vector<Down> down; std::string r, l, cell; std::istringstream in(s); std::vector<std::pair<bool, std::string>> cells; bool open = false, first = true; int braces = 0; std::getline(in, l);
    const auto row = [&] {
        std::vector<std::string> line; bool head = !cells.empty(); const auto from_above = [&] { while (line.size() < down.size() && down[line.size()].left > 0) { Down& d = down[line.size()]; d.left--; line.push_back(d.text); } };
        for (auto& [h, c] : cells) {
            from_above(); head = head && h; auto p = parts(c, "|"); std::string marks; if (p.size() > 1 && p[0].find("[[") == c.npos && p[0].find('=') != c.npos) marks = p[0], p.erase(p.begin());
            std::string t; for (auto& x : p) t += (t.empty() ? "" : " ") + trimmed(words_of(x, deep)); std::replace(t.begin(), t.end(), '\n', ' '); std::replace(t.begin(), t.end(), '|', '/');
            const int below = spans(marks, "rowspan") - 1; for (int k = spans(marks, "colspan"); k > 0; k--) { if (down.size() <= line.size()) down.resize(line.size() + 1); down[line.size()] = {below, t}; line.push_back(t); }
        }
        if (!cells.empty()) from_above();
        if (!line.empty()) { r += "|"; for (auto& x : line) r += " " + x + " |"; r += "\n"; if (first && head) { r += "|"; for (size_t i = 0; i < line.size(); i++) r += "---|"; r += "\n"; } first = false; }
        cells.clear(); open = false;
    };
    while (std::getline(in, l)) {
        const std::string t = trimmed(l);
        if (!braces && t.starts_with("|}")) break;
        if (!braces && t.starts_with("|-")) row(); else if (!braces && t.starts_with("|+")) open = false;
        else if (!braces && (t.starts_with("|") || t.starts_with("!"))) { const bool h = t[0] == '!'; for (auto& a : parts(t.substr(1), "||")) for (auto& x : h ? parts(a, "!!") : std::vector<std::string>{a}) cells.push_back({h, x}); open = true; }
        else if (open) cells.back().second += "\n" + l;
        for (size_t i = 0; i + 1 < l.size(); i++) if (!l.compare(i, 2, "{{")) braces++, i++; else if (!l.compare(i, 2, "}}")) braces = std::max(0, braces - 1), i++;
    }
    row(); return "\n" + r + "\n";
}
std::string words_of(const std::string& s, int deep) {
    std::string r; if (deep > 12) return r;
    for (size_t p = 0; p < s.size();) {
        const auto is = [&](const char* w) { return !s.compare(p, std::strlen(w), w); }; const auto past = [&](const char* w) { const size_t e = s.find(w, p); return e == s.npos ? s.size() : e + std::strlen(w); };
        if (is("<!--")) p = past("-->");
        else if (is("{|") && (!p || s[p - 1] == '\n' || s[p - 1] == ':')) { const size_t e = behind(s, p, "{|", "|}"); r += table(s.substr(p, e - p), deep + 1); p = e; }
        else if (is("{{")) { const size_t e = behind(s, p, "{{", "}}"); if (e >= p + 4) r += filled(s.substr(p + 2, e - p - 4), deep + 1); p = e; }
        else if (is("[[")) {
            const size_t e = behind(s, p, "[[", "]]"); const std::string in = e >= p + 4 ? s.substr(p + 2, e - p - 4) : ""; p = e;
            if (!begins(small(in), {"file:", "image:", "category:", "ファイル:", "画像:"}) && !in.starts_with("カテゴリ:")) { std::string t = parts(in, "|").back(); if (t.starts_with(":")) t.erase(0, 1); r += words_of(t, deep + 1); }
        } else if (is("[http")) { const size_t e = s.find_first_of("]\n", p), b = s.find(' ', p); if (e == s.npos || s[e] == '\n') r += s[p++]; else { if (b < e) r += words_of(s.substr(b + 1, e - b - 1), deep + 1); p = e + 1; } }
        else if (is("''")) while (p < s.size() && s[p] == '\'') p++;
        else if (s[p] == '<' && p + 1 < s.size() && (std::isalpha((unsigned char)s[p + 1]) || s[p + 1] == '/')) {
            const size_t e = past(">"); const std::string tag = small(s.substr(p, e - p)); const bool closed = tag.ends_with("/>"); p = e;
            for (const char* w : {"ref", "gallery", "timeline", "score", "math", "syntaxhighlight"}) if (!closed && tag.starts_with(std::string("<") + w) && !std::isalpha((unsigned char)tag[std::strlen(w) + 1])) p = past((std::string("</") + w + ">").c_str());
            if (tag.starts_with("<br")) r += "\n";
        } else if (s[p] == '&') {
            bool known = false; for (auto& [w, t] : {std::pair<const char*, const char*>{"&nbsp;", " "}, {"&amp;", "&"}, {"&lt;", "<"}, {"&gt;", ">"}, {"&quot;", "\""}, {"&ndash;", "–"}, {"&mdash;", "—"}, {"&thinsp;", ""}}) if (!known && is(w)) r += t, p += std::strlen(w), known = true;
            if (!known) r += s[p++];
        } else r += s[p++];
    }
    return r;
}
}  // namespace

std::string plain(const std::string& wikitext) {
    std::string r, l; std::istringstream in(words_of(wikitext, 0)); size_t level = 1, left_out = 0;
    while (std::getline(in, l)) {
        l = trimmed(l); if (l.starts_with("__")) continue;
        if (size_t n = l.find_first_not_of('='); n != l.npos && n && n < 7 && l.size() > 2 * n && l.ends_with(std::string(n, '='))) {
            const std::string t = trimmed(l.substr(n, l.size() - 2 * n)); if (left_out && n > left_out) continue;
            left_out = any_of(small(t), {"脚注", "注釈", "出典", "参考文献", "外部リンク", "関連項目", "references", "external links", "see also", "notes", "further reading", "bibliography", "citations"}) ? n : 0; level = n; if (!left_out) r += "\n" + std::string(n, '#') + " " + t + "\n"; continue;
        }
        if (left_out) continue;
        // A term with its explanation is how the persons of a story are listed: each under a heading.
        if (l.starts_with(";")) { l = trimmed(l.substr(1)); if (!l.empty()) r += "\n" + std::string(std::min<size_t>(level + 1, 6), '#') + " " + l + "\n"; continue; }
        const size_t n = l.find_first_not_of("*#:"); if (n && n != l.npos) l = (l.find_first_of("*#") < n ? "* " : "") + trimmed(l.substr(n)); else if (n == l.npos && !l.empty()) continue;
        r += l + "\n";
    }
    return r;
}

std::string fewer_words(const std::string& query) {
    std::string r; std::istringstream in(query); std::vector<std::string> w; for (std::string x; in >> x;) w.push_back(x);
    for (auto& x : w) if (const std::string s = small(x); !any_of(s, {"性格", "口調", "一人称", "二人称", "年齢", "身長", "体重", "誕生日", "能力", "外見", "設定", "プロフィール", "キャラ", "キャラクター", "紹介", "解説", "まとめ", "とは", "最新", "現在", "公式", "詳細", "情報", "話し方", "家族", "personality", "age", "height", "birthday", "abilities", "family", "traits", "latest", "current", "official", "wiki", "wikipedia", "profile"})) r += (r.empty() ? "" : " ") + x;
    return r.empty() ? query : r;
}
std::string search_address(const std::string& place, const std::string& words) {
    const bool japanese = std::any_of(words.begin(), words.end(), [](char c) { return (unsigned char)c >= 0xe3; });
    return at(place, japanese ? "ja" : "en") + kAsked + "&generator=search&gsrnamespace=0&gsrlimit=3&gsrsearch=" + encoded(words.substr(0, 250));
}
std::string page_address(const std::string& place, const std::string& url) {
    for (const char* language : {"ja", "en"}) for (const char* host : {".wikipedia.org/wiki/", ".m.wikipedia.org/wiki/"}) if (const std::string h = std::string("https://") + language + host; url.starts_with(h) && url.size() > h.size()) return at(place, language) + kAsked + "&titles=" + encoded(decoded(url.substr(h.size(), url.find_first_of("#?") - h.size())));
    return "";
}
std::vector<WebSource> parse(const std::string& answer) {
    const Json j = Json::parse(answer); if (const Json* e = j.find("error")) throw std::runtime_error(e->str("code")); std::vector<std::pair<double, WebSource>> found; const Json *q = j.find("query"), *pages = q ? q->find("pages") : nullptr;
    if (pages) for (const Json& p : pages->a) {
        const Json *v = p.find("revisions"), *slots = v && !v->a.empty() ? v->a[0].find("slots") : nullptr, *main = slots ? slots->find("main") : nullptr; std::string text = main ? plain(main->str("content").substr(0, 1500000)) : ""; if (text.empty()) continue;
        if (text.size() > 600000) { size_t n = 600000; while (n && (text[n] & 0xC0) == 0x80) n--; text.resize(n); }
        const std::string url = p.str("fullurl"); if (!url.starts_with("https://")) continue; WebSource w; w.url = url; w.title = p.str("title") + " - Wikipedia"; w.excerpts.push_back(std::move(text)); found.push_back({p.num("index", 1e9), std::move(w)});
    }
    std::stable_sort(found.begin(), found.end(), [](auto& a, auto& b) { return a.first < b.first; }); std::vector<WebSource> r; for (auto& x : found) r.push_back(std::move(x.second)); return r;
}
}  // namespace mk::wikipedia
