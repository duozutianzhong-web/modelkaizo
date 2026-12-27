#include "vault_links.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <optional>

#include "platform.h"
#include "text_find.h"
#include "unicode.h"

namespace mk {
namespace {
constexpr size_t kOne = 4000, kAll = 16000, kShown = 16;  // bytes of a note that is shown in another, and of all in one; how many
constexpr size_t kQuery = 2000; constexpr int kDeep = 20;

std::string trimmed(const std::string& s, const char* what = " \t\r\n") { const size_t a = s.find_first_not_of(what); return a == s.npos ? "" : s.substr(a, s.find_last_not_of(what) + 1 - a); }
std::string alike(const std::string& s) { std::string r = composed(s); for (char& c : r) if (c >= 'A' && c <= 'Z') c += 32; return r; }
std::string clean(const std::string& s) { std::string r; if (valid_utf8(s)) r = s; else { Utf8Stream u; r = u.push(s); r += u.flush(); } std::erase(r, '\r'); std::erase(r, '\0'); return r; }
std::string name_of(const std::string& path) { return path.ends_with(".md") ? path.substr(0, path.size() - 3) : path; }
std::string decoded(const std::string& s) {  // %20
    std::string r; for (size_t i = 0; i < s.size(); i++) if (s[i] == '%' && i + 2 < s.size() && std::isxdigit((unsigned char)s[i + 1]) && std::isxdigit((unsigned char)s[i + 2])) { r += char(std::stoi(s.substr(i + 1, 2), nullptr, 16)); i += 2; } else r += s[i];
    return r;
}

struct Link { std::string to, part; size_t line; bool shown; };  // part: behind the #. shown: ![[ ]]
std::vector<Link> links_of(const std::string& s, const std::vector<Note_line>& lines) {
    std::vector<Link> r; for (size_t k = 0; k < lines.size(); k++) if (const Note_line& l = lines[k]; !l.code) { const std::string_view in = std::string_view(s).substr(0, l.end); bool closed = true; for (size_t i = l.at; i < l.end; i++) {  // every search ends with the line, and none is made twice in vain
        if (s[i] == '`' && !l.head) { size_t n = 1; while (i + n < l.end && s[i + n] == '`') n++; const size_t e = in.find(std::string(n, '`'), i + n); i = e != s.npos ? e + n - 1 : i + n - 1; continue; }
        if (s[i] == '\\') { i++; continue; }
        const auto add = [&](const std::string& x, bool shown) { const size_t h = std::min(x.find('#'), x.size()); r.push_back({trimmed(x.substr(0, h)), h < x.size() ? trimmed(x.substr(h + 1)) : "", k, shown}); };
        if (closed && s.compare(i, 2, "[[") == 0) {
            const size_t a = i + 2, e = in.find("]]", a); if (e == s.npos) { closed = false; continue; }
            size_t b = std::min(in.substr(0, e).find('|', a), e); if (b > a && s[b] == '|' && s[b - 1] == '\\') b--; add(s.substr(a, b - a), i > l.at && s[i - 1] == '!'); i = e + 1;
        } else if (!l.head && s.compare(i, 2, "](") == 0) {
            size_t a = i + 2, b; if (a < l.end && s[a] == '<') b = std::min(in.find('>', ++a), l.end); else { int deep = 0; for (b = a; b < l.end && s[b] != ' ' && (s[b] != ')' || deep); b++) deep += s[b] == '(' ? 1 : s[b] == ')' ? -1 : 0; }
            if (const std::string x = s.substr(a, b - a); x.substr(0, x.find('#')).find(':') == x.npos) add(decoded(x), false);
            i = b;
        }
    } }
    return r;
}

std::string plain(const std::string& s) {  // a heading as a link may write it: without marks
    std::string r; for (const char c : folded(composed(s))) { const char x = (unsigned char)c < 128 && !std::isalnum((unsigned char)c) ? ' ' : c; if (x != ' ' || (!r.empty() && r.back() != ' ')) r += x; }
    while (!r.empty() && r.back() == ' ') r.pop_back();
    return r;
}
// What `part` of a note means: "" all but the front matter, a heading with what is below it, or a ^block. Nothing if it is not there.
std::string part_of(const std::string& s, const std::string& part) {
    const auto l = note_lines(s); const size_t N = l.size(); size_t a = 0, e = N; while (a < N && l[a].head) a++;
    const auto text = [&](size_t i) { return s.substr(l[i].at, l[i].end - l[i].at); }; const auto empty = [&](size_t i) { return trimmed(text(i)).empty(); };
    if (const size_t up = part.rfind('^'); up != part.npos && (!up || part[up - 1] == '#')) {
        const std::string id = alike(part.substr(up)); while (a < N) { if (const std::string x = l[a].code ? "" : alike(trimmed(text(a))); x == id || x.ends_with(" " + id)) break; a++; }
        if (a == N || id.size() < 2) return "";
        e = a + 1; if (alike(trimmed(text(a))) == id) { while (a && empty(a - 1)) a--; e = a; if (!a) return ""; a--; }  // it stands below its block
        const auto item = [&](size_t i) { const std::string x = trimmed(text(i)); return x.size() > 1 && ((std::strchr("-*+", x[0]) && x[1] == ' ') || (std::isdigit((unsigned char)x[0]) && x.find_first_not_of("0123456789") < std::min(x.find(". "), x.find(") ")) + 1)); };
        const auto deep = [&](size_t i) { return text(i).find_first_not_of(" \t"); };
        if (e == a + 1 && item(a) && a + 1 < N && !empty(a)) { const size_t d = deep(a); while (e < N && !empty(e) && deep(e) > d) e++; }  // with what is under it
        else if (!l[a].level) while (a && !empty(a - 1) && !l[a - 1].level && !l[a - 1].head && !item(a)) a--;
    } else if (!part.empty()) {
        size_t at = a; for (size_t p = 0; p <= part.size();) {  // first#second
            const size_t h = std::min(part.find('#', p), part.size()); const std::string want = plain(part.substr(p, h - p)); p = h + 1; if (want.empty()) continue;
            while (at < N && !(l[at].level && plain(text(at)) == want)) at++;
            if (at == N) return "";
            a = at++;
        }
        if (!at || !l[a].level) return "";
        for (e = a + 1; e < N && !(l[e].level && l[e].level <= l[a].level);) e++;
    }
    return a < e ? trimmed(s.substr(l[a].at, l[e - 1].end - l[a].at), "\r\n") : "";
}
}  // namespace

std::string with_embeds(const std::string& s, const std::string& path, const std::vector<std::string>& notes, const Read_note& read) {
    if (s.find("![[") == s.npos) return s;
    const auto lines = note_lines(s); const auto links = links_of(s, lines); if (std::none_of(links.begin(), links.end(), [](auto& x) { return x.shown; })) return s;
    const auto find = link_finder(notes); std::set<std::string> done; std::string r; size_t at = 0, all = 0;
    for (auto& x : links) {
        if (!x.shown || done.size() >= kShown || all >= kAll) continue;
        const std::string file = x.to.empty() ? "" : find(x.to, path); if (file.empty() || file == path || !done.insert(file + "#" + alike(x.part)).second) continue;
        std::string t; try { t = part_of(clean(read(file)), x.part); } catch (const std::exception&) {} if (t.empty()) continue;
        if (size_t n = std::min(kOne, kAll - all); t.size() > n) { while (n && ((unsigned char)t[n] & 0xC0) == 0x80) n--; t = t.substr(0, n) + "…"; }
        all += t.size(); for (size_t p = 0; (p = t.find('\n', p)) != t.npos; p += 3) t.insert(p + 1, "> ");
        const size_t e = lines[x.line].end; r += s.substr(at, e - at) + "\n> (The text of " + name_of(file) + ":)\n> " + t; at = e;
    }
    return r + s.substr(at);
}

std::vector<Linked_file> files_in(const std::string& s, const std::string& path, const std::vector<std::string>& files) {
    std::vector<Linked_file> r; if (files.empty() || (s.find("[[") == s.npos && s.find("](") == s.npos)) return r;
    const auto links = links_of(s, note_lines(s)); const auto find = link_finder(files);
    for (const bool shown : {true, false}) for (auto& x : links) if (x.shown == shown && !x.to.empty()) if (const std::string to = find(x.to, path); !to.empty()) {
        const int page = x.part.starts_with("page=") ? std::atoi(x.part.c_str() + 5) : 0; if (std::none_of(r.begin(), r.end(), [&](auto& y) { return y.path == to && y.page == page; })) r.push_back({to, page});
    }
    return r;
}

Linked linked(const std::string& note, const std::vector<std::string>& notes, const std::vector<std::string>& files, const Read_note& read, double seconds) {
    Linked r; std::set<std::string> some; const std::set<std::string> known(notes.begin(), notes.end()); const auto find = link_finder(files); const double end = now_s() + seconds;
    for (auto& from : notes) {
        std::string s; try { if (now_s() > end) throw 0; s = read(from); } catch (...) { r.unread++; some.insert(from); continue; }  // nobody knows whether it has links
        if (s.find("[[") == s.npos && s.find("](") == s.npos) continue;
        s = clean(s); for (auto& x : links_of(s, note_lines(s))) if (const std::string to = x.to.empty() ? "" : find(x.to, from); !to.empty() && to != from && known.count(to)) { if (note.empty()) { some.insert(from); some.insert(to); } else if (to == note) { r.notes.insert(from); break; } }
    }
    if (note.empty()) for (auto& n : notes) if (!some.count(n)) r.notes.insert(n);
    return r;
}

std::vector<std::string> link_targets(const std::string& s) { std::vector<std::string> r; if (s.find("[[") != s.npos || s.find("](") != s.npos) for (auto& x : links_of(s, note_lines(s))) if (!x.to.empty()) r.push_back(x.to); return r; }

// --- Queries
struct Note_query::Part {
    enum Kind { ALL, ONE, NOT, LINE, WORD, PATH, NAME, TAG } kind = ALL; std::string word; std::vector<Part> parts;
    int cost() const { int c = kind == PATH || kind == NAME ? 0 : kind == WORD ? 1 : kind == LINE || kind == TAG ? 2 : 0; for (auto& p : parts) c = std::max(c, p.cost()); return c; }
};
namespace {
using Part = Note_query::Part;
struct Note_text {
    const std::string& path; const std::function<const std::string&()>& get; std::optional<std::string> flat, name = {}; std::optional<std::set<std::string>> tags = {};
    const std::string& all() { if (!flat) flat = folded(composed(clean(get()))); return *flat; }
};
bool holds(const Part& p, Note_text& n, const std::string* line) {
    switch (p.kind) {
        case Part::ALL: return std::all_of(p.parts.begin(), p.parts.end(), [&](auto& x) { return holds(x, n, line); });
        case Part::ONE: return std::any_of(p.parts.begin(), p.parts.end(), [&](auto& x) { return holds(x, n, line); });
        case Part::NOT: return !holds(p.parts[0], n, line);
        case Part::LINE: { const std::string s = clean(n.get()); for (size_t a = 0; a < s.size();) { const size_t e = std::min(s.find('\n', a), s.size()); const std::string l = folded(composed(s.substr(a, e - a))); if (holds(p.parts[0], n, &l)) return true; a = e + 1; } return false; }
        case Part::TAG: if (!n.tags) n.tags = tags_of(clean(n.get())); return std::any_of(n.tags->begin(), n.tags->end(), [&](auto& t) { return t == p.word || t.starts_with(p.word + "/"); });
        case Part::WORD: if (line) return line->find(p.word) != line->npos; [[fallthrough]];
        default: if (!n.name) n.name = folded(composed(n.path)); if (n.name->find(p.word, p.kind == Part::PATH ? 0 : n.name->rfind('/') + 1) != n.name->npos) return true; return p.kind == Part::WORD && n.all().find(p.word) != n.all().npos;
    }
}
struct Parser {
    const std::string s; Note_query& q; size_t i = 0; int deep = 0; bool line = false;  // line: within line:, where another one says nothing new
    bool blank(size_t k) const { return k >= s.size() || (unsigned char)s[k] <= ' ' || s.compare(k, 3, "\u3000") == 0; }
    bool closes() const { return deep && i < s.size() && s[i] == ')'; }
    void skip() { while (i < s.size() && blank(i)) i += (unsigned char)s[i] <= ' ' ? 1 : 3; }
    bool either() const { return s.compare(i, 2, "OR") == 0 && blank(i + 2); }
    Part choice(Part::Kind in) {
        Part r{Part::ONE, "", {}}, one; for (;;) {
            skip(); const bool end = i >= s.size() || closes(); if (!end && !either()) { one.parts.push_back(term(in)); if (one.parts.back().parts.empty() && one.parts.back().word.empty()) one.parts.pop_back(); continue; }
            std::stable_sort(one.parts.begin(), one.parts.end(), [](auto& a, auto& b) { return a.cost() < b.cost(); }); if (!one.parts.empty()) r.parts.push_back(std::move(one)); one = Part();
            if (end) break;
            i += 2; q.any = q.any || !r.parts.empty();
        }
        return r.parts.size() == 1 ? std::move(r.parts[0]) : r.parts.empty() ? Part() : r;
    }
    Part term(Part::Kind in) {  // in: which field the words are of
        if (s[i] == '-' && !blank(i + 1) && s[i + 1] != '-') { i++; Part p = term(in); if (p.parts.empty() && p.word.empty()) return p; q.any = q.strict = true; Part r{Part::NOT, "", {}}; r.parts.push_back(std::move(p)); return r; }
        if (in == Part::WORD) for (const auto& [name, kind] : {std::pair{"tag:", Part::TAG}, std::pair{"path:", Part::PATH}, std::pair{"file:", Part::NAME}, std::pair{"line:", Part::LINE}}) if (const size_t n = std::strlen(name); s.compare(i, n, name) == 0 && s.compare(i + n, 2, "//") != 0) {
            i += n; skip(); if (i >= s.size() || closes()) return {}; const bool was = line; line = line || kind == Part::LINE; Part p = term(kind == Part::LINE ? Part::WORD : kind); line = was; if (p.parts.empty() && p.word.empty()) return p;
            q.any = q.strict = true; if (kind != Part::LINE || line) return p; Part r{kind, "", {}}; r.parts.push_back(std::move(p)); return r;
        }
        if (s[i] == '(' && deep < kDeep) { i++; deep++; Part p = choice(in); if (i < s.size()) i++; deep--; return p; }
        std::string w; if (const size_t e = s[i] == '"' ? s.find('"', i + 1) : s.npos; e != s.npos) { w = s.substr(i + 1, e - i - 1); i = e + 1; q.any = q.any || !trimmed(w).empty(); }
        else { const size_t a = i; while (!blank(i) && !closes()) i++; if (i == a) i++; w = s.substr(a, i - a); if (w == "-" || w == "\"") w.clear(); }
        w = trimmed(in == Part::TAG ? trimmed(alike(w), " #/") : folded(composed(w)), " "); return {in, w, {}};
    }
};
std::string start(const std::string& s) { size_t n = std::min(s.size(), kQuery); while (n < s.size() && n && ((unsigned char)s[n] & 0xC0) == 0x80) n--; return clean(s.substr(0, n)); }
}  // namespace
Note_query::Note_query(const std::string& s) { Parser p{start(s), *this}; all_ = std::make_unique<Part>(p.choice(Part::WORD)); if (all_->parts.empty() && all_->word.empty()) any = strict = false; }
Note_query::~Note_query() = default;
bool Note_query::fits(const std::string& path, const std::function<const std::string&()>& text) const { Note_text n{path, text, {}}; return holds(*all_, n, nullptr); }

}  // namespace mk
