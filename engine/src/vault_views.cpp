#include "vault_views.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <map>
#include <optional>
#include <stdexcept>
#include <tuple>
#include <unordered_map>

#include "json.h"
#include "notes.h"
#include "platform.h"
#include "text_find.h"
#include "unicode.h"

namespace fs = std::filesystem;
namespace mk {
namespace {
constexpr size_t kValues = 200000, kYaml = 200000, kShown = 16000, kCell = 200, kColumns = 20;  // values in a file, which take 100 bytes each; bytes of a base, of all rows and of one cell
constexpr double kDay = 86400000;  // ms

std::string trimmed(const std::string& s, const char* what = " \t\r\n") { const size_t a = s.find_first_not_of(what); return a == s.npos ? "" : s.substr(a, s.find_last_not_of(what) + 1 - a); }
std::string lower(std::string s) { for (char& c : s) if (c >= 'A' && c <= 'Z') c += 32; return s; }
std::string alike(const std::string& s) { return lower(composed(s)); }
std::string clean(const std::string& s) { std::string r; if (valid_utf8(s)) r = s; else { Utf8Stream u; r = u.push(s); r += u.flush(); } if (r.starts_with("\xEF\xBB\xBF")) r.erase(0, 3); std::erase(r, '\r'); std::erase(r, '\0'); return r; }
std::string cut(const std::string& s, size_t most) { if (s.size() <= most) return s; while (most && ((unsigned char)s[most] & 0xC0) == 0x80) most--; return s.substr(0, most) + "…"; }
std::string one_line(std::string s, size_t most) { for (char& c : s) if ((unsigned char)c < 32) c = ' '; return cut(trimmed(s), most); }
std::string file_of(const std::string& path) { return path.substr(path.rfind('/') + 1); }
std::string folder_of(const std::string& path) { const size_t a = path.rfind('/'); return a == path.npos ? "" : path.substr(0, a); }
std::string bare(const std::string& path) { return vault_kind(path) == Vault_kind::NOTE ? path.substr(0, path.size() - 3) : path; }
std::string count(size_t n, const char* what) { return std::to_string(n) + " " + what + (n == 1 ? "" : "s"); }

Json checked(const std::string& typed) {  // throws, too, if it would fill the memory
    const std::string s = clean(typed); size_t n = 0; bool in = false; for (size_t i = 0; i < s.size(); i++) { if (in && s[i] == '\\') i++; else if (s[i] == '"') in = !in; else if (!in && (s[i] == ',' || s[i] == '[' || s[i] == '{')) n++; }
    if (n > kValues) throw std::runtime_error("too large");
    return trimmed(s).empty() ? Json::object() : Json::parse(s);
}
}  // namespace

Vault_kind vault_kind(const std::string& path) { const std::string e = lower(path.substr(path.size() - std::min<size_t>(path.size(), 7))); return e.ends_with(".md") ? Vault_kind::NOTE : e == ".canvas" ? Vault_kind::CANVAS : e.ends_with(".base") ? Vault_kind::BASE : Vault_kind::NONE; }

// --- Canvas
std::string canvas_text(const std::string& json) {
    Json j; try { j = checked(json); if (j.type != Json::Object) throw 0; } catch (...) { return "(This canvas cannot be read: the file is broken or too large.)\n"; }
    struct Node { std::string text, name; double x, y, w, h; bool group; int in = -1; }; std::vector<Node> l; std::unordered_map<std::string, int> by; std::vector<int> groups, order; size_t cards = 0;
    if (const Json* a = j.find("nodes")) for (const Json& n : a->a) {
        const std::string type = n.str("type"), id = clean(n.str("id")); Node x{"", "", n.num("x"), n.num("y"), n.num("width"), n.num("height"), type == "group"};
        if (type == "file") { const std::string f = n.str("file"); x.text = "[[" + one_line(bare(f), 1000) + one_line(n.str("subpath"), 300) + "]]"; x.name = one_line(bare(file_of(f)), 80); }
        else { x.text = trimmed(clean(n.str(type == "group" ? "label" : type == "link" ? "url" : "text"))); if (type != "text") x.text = one_line(x.text, 2000); x.name = one_line(x.text.substr(0, x.text.find('\n')), 80); }
        if (x.text.empty()) x.text = x.name = x.group ? "(group without a name)" : "(empty card)";
        by.emplace(id, (int)l.size()); order.push_back((int)l.size()); if (!x.group) cards++; else if (groups.size() < 1000) groups.push_back((int)l.size()); l.push_back(std::move(x));
    }
    const auto room = [&](int i) { return l[i].w * l[i].h; }; for (size_t i = 0; i < l.size(); i++) for (const int g : groups) {  // the smallest group that has its middle
        const double x = l[i].x + l[i].w / 2, y = l[i].y + l[i].h / 2; if (g == (int)i || x < l[g].x || y < l[g].y || x > l[g].x + l[g].w || y > l[g].y + l[g].h || (l[i].group && room(g) <= room((int)i))) continue;
        if (l[i].in < 0 || room(g) < room(l[i].in)) l[i].in = g;
    }
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return l[a].y != l[b].y ? l[a].y < l[b].y : l[a].x < l[b].x; }); std::map<int, std::string> in; std::string arrows; size_t n = 0;
    for (const int i : order) if (!l[i].group) { std::string t = l[i].text; for (size_t p = 0; (p = t.find('\n', p)) != t.npos; p += 3) t.insert(p + 1, "  "); in[l[i].in] += "- " + t + "\n"; }
    if (const Json* a = j.find("edges")) for (const Json& e : a->a) {
        const auto f = by.find(clean(e.str("fromNode"))), t = by.find(clean(e.str("toNode"))); if (f == by.end() || t == by.end()) continue;
        const bool back = e.str("fromEnd") == "arrow", on = e.str("toEnd", "arrow") == "arrow"; const std::string label = one_line(clean(e.str("label")), 500); n++;
        arrows += "- " + l[f->second].name + (back ? on ? " <-> " : " <- " : on ? " -> " : " -- ") + l[t->second].name + (label.empty() ? "" : " (" + label + ")") + "\n";
    }
    std::string r = "(Canvas: " + count(cards, "card") + ", " + count(l.size() - cards, "group") + ", " + count(n, "arrow") + ".)\n" + in[-1];
    for (const int i : order) if (l[i].group) { std::string name = l[i].text; for (int g = l[i].in, k = 0; g >= 0 && k < 3; g = l[g].in, k++) name = l[g].text + " / " + name; r += "\n## " + name + "\n" + (in.count(i) ? in[i] : ""); }
    return r + (arrows.empty() ? "" : "\nArrows:\n" + arrows);
}

// --- Bookmarks
std::string bookmarks_text(const std::string& json) {
    Json j; try { j = checked(json); } catch (const std::exception&) { return "(The bookmarks cannot be read: the file is broken or too large.)\n"; }
    std::string r; const std::function<void(const Json&, const std::string&)> put = [&](const Json& l, const std::string& in) { if (const Json* a = l.find("items")) for (const Json& x : a->a) {
        const std::string type = x.str("type"), title = one_line(clean(x.str("title")), 200), what = one_line(clean(type == "file" ? x.str("path") + x.str("subpath") : type == "folder" ? x.str("path") + "/" : type == "search" ? "search: " + x.str("query") : type == "url" ? x.str("url") : ""), 500);
        r += in + "- " + (type == "group" ? "Group " + (title.empty() ? "without a name" : title) + ":" : what.empty() ? (title.empty() ? "" : title + " ") + "(" + one_line(clean(type), 40) + ")" : title.empty() ? what : title + " | " + what) + "\n"; if (type == "group") put(x, in + "  ");
    } };
    put(j, ""); return r;
}
std::string bookmarks_of(const fs::path& vault) {
    std::error_code ec; const fs::path root = fs::canonical(vault, ec); if (ec) throw std::runtime_error("The folder of the vault cannot be found."); const fs::path p = long_path(utf8(root / ".obsidian" / "bookmarks.json"));
    const auto type = fs::symlink_status(p, ec).type(); if (type == fs::file_type::not_found) return ""; if (type != fs::file_type::regular || fs::canonical(p, ec) != fs::canonical(root, ec) / ".obsidian" / "bookmarks.json" || in_cloud(p)) throw std::runtime_error("The bookmarks cannot be read: they lie outside the vault or only online.");
    if (fs::file_size(p, ec) > 2000000 || ec) throw std::runtime_error("The bookmarks cannot be read: the file is too large.");
    File f; f.open(utf8(p)); std::string s(size_t(f.size()), 0); f.read_at(s.data(), s.size(), 0); return bookmarks_text(s);
}

// --- YAML, as far as Obsidian writes it: no anchors and no types. What is between quotes stays text, even "3".
namespace {
struct Yaml {
    struct Line { size_t in; std::string s; }; std::vector<Line> l; size_t i = 0, made = 0;
    [[noreturn]] void bad() const { throw std::runtime_error("line " + std::to_string(std::min(i + 1, l.size()))); }
    explicit Yaml(const std::string& s) { if (s.size() > kYaml) throw std::runtime_error("it is too large"); for (size_t a = 0; a < s.size();) { const size_t e = std::min(s.find('\n', a), s.size()); std::string x = s.substr(a, e - a); const size_t in = std::min(x.find_first_not_of(' '), x.size()); l.push_back({in, x.substr(in)}); a = e + 1; } }
    static bool none(const std::string& s) { const size_t a = s.find_first_not_of(" \t"); return a == s.npos || s[a] == '#'; }
    static bool item(const std::string& s) { return s == "-" || s.starts_with("- "); }
    bool more() { while (i < l.size() && none(l[i].s)) i++; return i < l.size(); }
    Json all() { if (more() && !l[i].in && trimmed(l[i].s) == "---") i++; if (!more()) return {}; Json j = block(-1, 0); if (more()) bad(); return j; }
    size_t key(const std::string& s) const {  // where the : behind it is
        if (s.empty() || std::strchr("[{", s[0])) return s.npos;
        if (s[0] == '"' || s[0] == '\'') { size_t p = closing(s, 0); if (p == s.npos) return p; p = s.find_first_not_of(' ', p + 1); return p != s.npos && s[p] == ':' && (p + 1 == s.size() || s[p + 1] == ' ') ? p : s.npos; }
        for (size_t p = 0; p < s.size(); p++) { if (s[p] == ':' && (p + 1 == s.size() || s[p + 1] == ' ' || s[p + 1] == '\t')) return p; if (s[p] == '#' && p && s[p - 1] == ' ') break; } return s.npos;
    }
    static size_t closing(const std::string& s, size_t a) { for (size_t p = a + 1; p < s.size(); p++) if (s[a] == '"' && s[p] == '\\') p++; else if (s[p] == s[a]) { if (s[a] == '\'' && p + 1 < s.size() && s[p + 1] == '\'') p++; else return p; } return s.npos; }
    std::string quoted(const std::string& s) const { if (s[0] == '"') { try { return Json::parse(s).s; } catch (const std::exception&) { bad(); } } std::string r; for (size_t p = 1; p + 1 < s.size(); p++) { r += s[p]; if (s[p] == '\'') p++; } return r; }
    Json plain(const std::string& typed) const {
        const std::string s = trimmed(typed); if (s.empty() || s == "~" || s == "null" || s == "Null" || s == "NULL") return {}; const std::string x = lower(s); if (x == "true" || x == "false") return x == "true"; if (std::strchr("&*!%@`|>", s[0]) || s.find(": ") != s.npos) bad();
        double v; const auto [e, error] = std::from_chars(s.data(), s.data() + s.size(), v); if (error == std::errc() && e == s.data() + s.size() && std::isfinite(v)) return v; return s;
    }
    Json flow(const std::string& s, size_t& p, int deep) {
        const auto skip = [&] { while (p < s.size() && (s[p] == ' ' || s[p] == '\t')) p++; if (p >= s.size()) bad(); }; skip(); if (deep > 40 || ++made > kValues) bad(); const char c = s[p];
        if (c == '"' || c == '\'') { const size_t e = closing(s, p); if (e == s.npos) bad(); const std::string x = quoted(s.substr(p, e + 1 - p)); p = e + 1; return x; }
        if (c == '[') { Json j = Json::array(); for (p++;;) { skip(); if (s[p] == ']') { p++; return j; } j.a.push_back(flow(s, p, deep + 1)); skip(); if (s[p] == ',') p++; else if (s[p] != ']') bad(); } }
        if (c == '{') { Json j = Json::object(); for (p++;;) { skip(); if (s[p] == '}') { p++; return j; } const Json k = flow(s, p, deep + 1); skip(); Json v; if (s[p] == ':') { p++; v = flow(s, p, deep + 1); skip(); } add(j, k.type == Json::String ? k.s : k.dump(), std::move(v)); if (s[p] == ',') p++; else if (s[p] != '}') bad(); } }
        const size_t a = p; while (p < s.size() && !std::strchr(",[]{}", s[p]) && !(s[p] == ':' && (p + 1 == s.size() || s[p + 1] == ' '))) p++; return plain(s.substr(a, p - a));
    }
    void add(Json& j, const std::string& k, Json v) const { if (j.o.size() > 2000 || j.find(k)) bad(); j.o.emplace_back(k, std::move(v)); }
    // What begins at `s` in line i and may go on in the lines that stand further in than `up`.
    Json scalar(std::string s, long up, int deep) {
        const auto next = [&] { size_t k = i + 1; while (k < l.size() && trimmed(l[k].s).empty()) k++; if (k >= l.size() || long(l[k].in) <= up) return false; i = k; return true; }; s = trimmed(s); const char c = s[0]; int lines = 0;
        if (c == '|' || c == '>') {
            const std::string how = trimmed(s.substr(1, s.find('#') - 1)); if (how.size() > 1 || (how.size() == 1 && how != "-" && how != "+")) bad(); std::string r; size_t in = 0; bool first = true;
            for (i++; i < l.size() && (trimmed(l[i].s).empty() || long(l[i].in) > up); i++) { if (trimmed(l[i].s).empty()) { r += '\n'; first = true; continue; } if (!in) in = l[i].in; if (l[i].in < in) bad(); if (!first) r += c == '|' ? '\n' : ' '; r += std::string(l[i].in - in, ' ') + l[i].s; first = false; }
            return trimmed(r, "\n") + (how == "-" ? "" : "\n");
        }
        if (c == '"' || c == '\'') { size_t e; while ((e = closing(s, 0)) == s.npos) { if (++lines > 200 || !next()) bad(); if (c == '"' && s.back() == '\\') s.pop_back(); else s += ' '; s += trimmed(l[i].s); } if (!none(s.substr(e + 1))) bad(); i++; return quoted(s.substr(0, e + 1)); }
        if (c == '[' || c == '{') for (;;) { int open = 0; size_t p = 0; for (; p < s.size(); p++) { if (s[p] == '"' || s[p] == '\'') { if (const char b = p ? s[s.find_last_not_of(' ', p - 1)] : ' '; std::strchr("[{,:", b)) { p = closing(s, p); if (p == s.npos) break; } } else open += s[p] == '[' || s[p] == '{' ? 1 : s[p] == ']' || s[p] == '}' ? -1 : 0; if (!open) break; } if (p < s.size()) { size_t at = 0; Json j = flow(s, at, deep); if (!none(s.substr(at))) bad(); i++; return j; } if (++lines > 200 || !next()) bad(); s += " " + trimmed(l[i].s); }
        const auto end = [](const std::string& x) { size_t p = 0; while ((p = x.find('#', p)) != x.npos && p && x[p - 1] != ' ' && x[p - 1] != '\t') p++; return p; }; for (;;) { const size_t e = end(s); if (e != s.npos) { s.resize(e); break; } if (++lines > 200) bad(); if (!next()) break; s += " " + trimmed(l[i].s); } i++; return plain(s);
    }
    Json block(long up, int deep) {  // from line i, whose place says how far in all of it stands
        if (deep > 40 || ++made > kValues) bad();
        const size_t in = l[i].in; if (l[i].s[0] == '\t') bad();
        if (item(l[i].s)) {
            Json j = Json::array(); while (more() && l[i].in == in && item(l[i].s)) {
                const std::string x = l[i].s; const size_t a = x.find_first_not_of(' ', 1); if (a == x.npos || x[a] == '#') { i++; j.a.push_back(more() && l[i].in > in ? block((long)in, deep + 1) : Json()); continue; }
                l[i] = {in + a, x.substr(a)}; j.a.push_back(block((long)in, deep + 1));
            }
            if (more() && l[i].in > in) bad();
            return j;
        }
        if (key(l[i].s) == std::string::npos) return scalar(l[i].s, up, deep);
        Json j = Json::object(); while (more() && l[i].in == in && !item(l[i].s)) {
            const std::string x = l[i].s; const size_t c = key(x); if (c == x.npos) bad(); std::string k = trimmed(x.substr(0, c)); if (k.empty() || k[0] == '?' || std::strchr("&*!", k[0])) bad(); if (k[0] == '"' || k[0] == '\'') k = quoted(k);
            if (const std::string v = x.substr(c + 1); !none(v)) { add(j, k, scalar(v, (long)in, deep)); if (++made > kValues) bad(); continue; }
            i++; add(j, k, more() && (l[i].in > in || (l[i].in == in && item(l[i].s))) ? block((long)in, deep + 1) : Json());
        }
        if (more() && l[i].in > in) bad();
        return j;
    }
};

// --- Bases: values and expressions
struct Value {
    enum Type { NONE, UNKNOWN, BOOL, NUMBER, TEXT, DATE, SPAN, LIST, LINK, FILE } t = NONE;  // UNKNOWN: nobody could look, or it depends on rules of Obsidian that are not certain. LINK: s is what stands in [[ ]]
    double n = 0, months = 0; std::string s; std::vector<Value> l; bool time = false;         // DATE: ms since 1970 by the clock on the wall. SPAN: ms, and months beside them
    static Value of(bool b) { Value v; v.t = BOOL; v.n = b; return v; } static Value num(double n) { Value v; v.t = std::isfinite(n) ? NUMBER : NONE; v.n = n; return v; } static Value text(std::string s) { Value v; v.t = TEXT; v.s = std::move(s); return v; }
    static Value date(double n, bool time) { Value v; v.t = DATE; v.n = n; v.time = time; return v; } static Value span(double n, double months = 0) { Value v; v.t = SPAN; v.n = n; v.months = months; return v; } static Value a(Type t, std::string s = "") { Value v; v.t = t; v.s = std::move(s); return v; }
};
struct Strange : std::runtime_error { using std::runtime_error::runtime_error; };  // not understood here

std::chrono::sys_days day_of(double n) { return std::chrono::sys_days(std::chrono::days((int)std::floor(n / kDay))); }
std::string shown(double n, bool time) { const std::chrono::year_month_day d(day_of(n)); const int m = int((n - std::floor(n / kDay) * kDay) / 60000); char b[60]; std::snprintf(b, sizeof b, time ? "%04d-%02u-%02u %02d:%02d" : "%04d-%02u-%02u", int(d.year()), unsigned(d.month()), unsigned(d.day()), m / 60, m % 60); return b; }
std::optional<Value> date_in(const std::string& s) {  // 2026-12-27, also with 13:05 or 13:05:10 behind it
    int f[6] = {}; size_t p = 0; for (int k = 0; k < 6; k++) {
        const size_t want = k ? 2 : 4; if (p + want > s.size()) return {}; for (size_t e = p + want; p < e; p++) { if (!std::isdigit((unsigned char)s[p])) return {}; f[k] = f[k] * 10 + s[p] - '0'; }
        if (p == s.size()) { if (k < 2 || k == 3) return {}; break; } if (k == 5) { if (s[p] != '.' || s.find_first_not_of("0123456789", p + 1) != s.npos) return {}; break; } if (s[p] != (k < 2 ? '-' : k == 2 ? 'T' : ':') && !(k == 2 && s[p] == ' ')) return {}; p++;
    }
    const std::chrono::year_month_day d{std::chrono::year(f[0]), std::chrono::month((unsigned)f[1]), std::chrono::day((unsigned)f[2])}; if (!d.ok() || f[3] > 23 || f[4] > 59 || f[5] > 59) return {};
    return Value::date(double(std::chrono::sys_days(d).time_since_epoch().count()) * kDay + ((f[3] * 60.0 + f[4]) * 60 + f[5]) * 1000, s.size() > 10);
}
Value local(int64_t seconds) {
    const std::time_t t = (std::time_t)seconds; std::tm l{};
#ifdef _WIN32
    localtime_s(&l, &t);
#else
    localtime_r(&t, &l);
#endif
    const std::chrono::year_month_day d{std::chrono::year(l.tm_year + 1900), std::chrono::month(unsigned(l.tm_mon + 1)), std::chrono::day(unsigned(l.tm_mday))}; return Value::date(double(std::chrono::sys_days(d).time_since_epoch().count()) * kDay + ((l.tm_hour * 60.0 + l.tm_min) * 60 + std::min(l.tm_sec, 59)) * 1000, true);
}
std::optional<Value> span_in(const std::string& s) {  // 1 week, 3d, 1y 2M
    Value v = Value::span(0); bool any = false; for (size_t p = 0;;) {
        while (p < s.size() && (s[p] == ' ' || s[p] == ',')) p++;
        if (p == s.size()) break;
        double x; const auto [e, error] = std::from_chars(s.data() + p, s.data() + s.size(), x); if (error != std::errc() || !(std::fabs(x) < 1e6)) return {};
        p = size_t(e - s.data()); while (p < s.size() && s[p] == ' ') p++; const size_t a = p; while (p < s.size() && std::isalpha((unsigned char)s[p])) p++; std::string u = s.substr(a, p - a); if (u != "M") { u = lower(u); if (u.size() > 3 && u.back() == 's') u.pop_back(); }
        if (u == "y" || u == "year") v.months += 12 * x; else if (u == "M" || u == "month") v.months += x; else if (u == "w" || u == "week") v.n += 7 * kDay * x; else if (u == "d" || u == "day") v.n += kDay * x; else if (u == "h" || u == "hour") v.n += 3600000 * x; else if (u == "m" || u == "minute") v.n += 60000 * x; else if (u == "s" || u == "second") v.n += 1000 * x; else return {}; any = true;
    }
    return any ? std::optional<Value>(v) : std::nullopt;
}
Value moved(const Value& d, const Value& by, double way) {
    double n = d.n; if (by.months != std::floor(by.months)) return Value::a(Value::UNKNOWN); if (by.months) { std::chrono::year_month_day x(day_of(n)); const double rest = n - std::floor(n / kDay) * kDay; x += std::chrono::months(int(by.months * way)); if (!x.ok()) x = x.year() / x.month() / std::chrono::last; n = double(std::chrono::sys_days(x).time_since_epoch().count()) * kDay + rest; }
    n += way * by.n; return std::fabs(n) < 1e14 ? Value::date(n, d.time || std::fmod(by.n, kDay) != 0) : Value();
}
std::string shown(const Value& v) {
    switch (v.t) {
        case Value::NONE: return ""; case Value::UNKNOWN: return "?"; case Value::BOOL: return v.n ? "true" : "false"; case Value::DATE: return shown(v.n, v.time); case Value::LINK: return "[[" + v.s + "]]";
        case Value::NUMBER: { char b[40]; std::snprintf(b, sizeof b, "%.10g", v.n); return b; }
        case Value::SPAN: { const double n = v.n + v.months * 30 * kDay; char b[60]; std::snprintf(b, sizeof b, "%.4g %s", std::fabs(n) >= kDay ? n / kDay : n / 3600000, std::fabs(n) >= kDay ? "days" : "hours"); return b; }
        case Value::LIST: { std::string r; for (auto& x : v.l) { if (r.size() > 2 * kCell) break; r += (r.empty() ? "" : ", ") + shown(x); } return r; }
        default: return v.s;
    }
}
Value value_of(const Json& j) {
    switch (j.type) {
        case Json::Null: return {}; case Json::Bool: return Value::of(j.b); case Json::Number: return Value::num(j.n); case Json::Object: return Value::a(Value::UNKNOWN); case Json::Array: { Value v = Value::a(Value::LIST); for (auto& x : j.a) v.l.push_back(value_of(x)); return v; }
        default: if (j.s.starts_with("[[") && j.s.find("]]") == j.s.size() - 2 && j.s.size() > 4) return Value::a(Value::LINK, j.s.substr(2, j.s.size() - 4)); if (auto d = date_in(j.s)) return *d; return Value::text(j.s);
    }
}

struct Expr { enum Kind { VALUE, NAME, FIELD, CALL, NOT, MINUS, BINARY, LIST } k = VALUE; std::string s; Value v; std::vector<Expr> a; };  // CALL: a[0] is what it is called on, NAME "" if on nothing
struct Reader {
    const std::string& s; size_t p = 0; int deep = 0, made = 0;
    [[noreturn]] void bad() const { throw Strange(p < s.size() ? "at \"" + one_line(s.substr(p), 40) + "\"" : "its end is missing"); }
    void skip() { while (p < s.size() && (unsigned char)s[p] <= ' ') p++; }
    bool eat(const char* x) { skip(); if (s.compare(p, std::strlen(x), x) != 0) return false; p += std::strlen(x); return true; }
    Expr node(Expr::Kind k, std::string t = "", std::vector<Expr> a = {}) { if (++made > 400) throw Strange("it is too long"); return {k, std::move(t), {}, std::move(a)}; }
    Expr all() { Expr e = binary(0); skip(); if (p < s.size()) bad(); return e; }
    Expr binary(int level) {
        static const std::vector<std::vector<const char*>> kOf = {{"||"}, {"&&"}, {"==", "!="}, {"<=", ">=", "<", ">"}, {"+", "-"}, {"*", "/", "%"}}; if (level == 6) return unary();
        Expr l = binary(level + 1); for (;;) { const char* is = nullptr; for (const char* o : kOf[level]) if (eat(o)) { is = o; break; } if (!is) return l; std::vector<Expr> a; a.push_back(std::move(l)); a.push_back(binary(level + 1)); l = node(Expr::BINARY, is, std::move(a)); }
    }
    Expr unary() {
        if (++deep > 60) throw Strange("it is too deep");
        struct Up { int& d; ~Up() { d--; } } up{deep}; skip(); for (const auto& [sign, kind] : {std::pair{"!", Expr::NOT}, std::pair{"-", Expr::MINUS}}) if (eat(sign)) { std::vector<Expr> a; a.push_back(unary()); return node(kind, "", std::move(a)); }
        Expr e = first(); for (;;) {
            if (eat(".")) { std::string n = name(); if (n.empty()) bad(); std::vector<Expr> a; a.push_back(std::move(e)); if (eat("(")) { arguments(a, ")"); e = node(Expr::CALL, n, std::move(a)); } else e = node(Expr::FIELD, n, std::move(a)); }
            else if (eat("[")) { std::vector<Expr> a; a.push_back(std::move(e)); Expr x = binary(0); if (!eat("]") || x.k != Expr::VALUE || x.v.t != Value::TEXT) bad(); e = node(Expr::FIELD, x.v.s, std::move(a)); }
            else return e;
        }
    }
    void arguments(std::vector<Expr>& a, const char* end) { if (eat(end)) return; do a.push_back(binary(0)); while (eat(",")); if (!eat(end)) bad(); }
    std::string name() { skip(); const size_t a = p; while (p < s.size() && ((unsigned char)s[p] >= 128 || std::isalnum((unsigned char)s[p]) || s[p] == '_' || s[p] == '$')) p++; return s.substr(a, p - a); }
    Expr first() {
        skip(); if (p >= s.size()) bad(); const char c = s[p]; if (eat("(")) { Expr e = binary(0); if (!eat(")")) bad(); return e; } if (eat("[")) { std::vector<Expr> a; arguments(a, "]"); return node(Expr::LIST, "", std::move(a)); }
        if (c == '"' || c == '\'') { std::string r; for (p++; p < s.size() && s[p] != c; p++) { if (s[p] == '\\' && p + 1 < s.size()) { p++; r += s[p] == 'n' ? '\n' : s[p] == 't' ? '\t' : s[p]; } else r += s[p]; } if (p >= s.size()) bad(); p++; Expr e = node(Expr::VALUE); e.v = Value::text(r); return e; }
        if (std::isdigit((unsigned char)c)) { double v; const auto [e, error] = std::from_chars(s.data() + p, s.data() + s.size(), v); if (error != std::errc()) bad(); p = size_t(e - s.data()); if (p < s.size() && (std::isalnum((unsigned char)s[p]) || (unsigned char)s[p] >= 128)) bad(); Expr x = node(Expr::VALUE); x.v = Value::num(v); return x; }
        const std::string n = name(); if (n.empty()) bad(); if (n == "true" || n == "false" || n == "null") { Expr e = node(Expr::VALUE); if (n != "null") e.v = Value::of(n == "true"); return e; }
        if (eat("(")) { std::vector<Expr> a; a.push_back(node(Expr::NAME)); arguments(a, ")"); return node(Expr::CALL, n, std::move(a)); } return node(Expr::NAME, n);
    }
};

struct Row {  // a file and what has been looked up of it
    std::string path; std::optional<std::string> text = {}; bool unread = false; std::optional<std::set<std::string>> tags = {}; std::optional<std::vector<std::string>> links = {}; std::optional<Json> head = {}; bool strange = false; std::map<std::string, Value> formulas = {}; int steps = 0;
};
struct Base {
    const fs::path root; const Read_note& read; const double end; const std::string path; Json j; std::vector<std::string> files; bool whole = true; Link_finder find = {}; std::map<std::string, Expr> formulas = {}; std::set<std::string> within = {}; int deep = 0;

    void look() {  // for all files of the vault, as Obsidian does: not only its notes
        for (std::vector<std::string> todo{""}; !todo.empty();) {
            const std::string in = todo.back(); todo.pop_back(); std::error_code ec; fs::directory_iterator i(long_path(utf8(root / fs_path(in))), ec), none; if (ec) { whole = false; continue; }
            for (; i != none; i.increment(ec)) try {
                const std::string name = utf8(i->path().filename()); if (name.empty() || name[0] == '.' || !valid_utf8(name)) continue; if (files.size() >= 1000000 || now_s() > end) { whole = false; return; }
                std::error_code e; const auto kind = i->symlink_status(e).type(); if (kind == fs::file_type::directory) { Notes::inside(root, i->path()); todo.push_back(in + name + "/"); } else if (kind == fs::file_type::regular) files.push_back(in + name);  // a link leads somewhere else
            } catch (const std::exception&) {}  // not in the vault, or a name that cannot be written
            if (ec) whole = false;
        }
        std::sort(files.begin(), files.end());
    }
    const std::string* text(Row& r) const {  // none if it cannot be read
        if (!r.text && !r.unread) { if (vault_kind(r.path) != Vault_kind::NOTE) r.text = ""; else try { if (now_s() > end) throw 0; r.text = clean(read(r.path)); } catch (...) { r.unread = true; } }
        return r.text ? &*r.text : nullptr;
    }
    const Json* head(Row& r) const {
        if (!r.head && !r.strange) { const std::string* s = text(r); if (!s) return nullptr; r.head = Json::object(); if (s->starts_with("---\n")) if (const size_t e = s->find("\n---", 3); e != s->npos && (e + 4 == s->size() || (*s)[e + 4] == '\n' || (*s)[e + 4] == ' ')) try { r.head = Yaml(s->substr(4, e - 3)).all(); } catch (const std::exception&) { r.head.reset(); r.strange = true; } }
        return r.head ? &*r.head : nullptr;
    }
    Value property(Row& r, const std::string& name) const { const Json* h = head(r); if (!h) return Value::a(Value::UNKNOWN); const std::string n = alike(name); for (auto& [k, v] : h->o) if (alike(k) == n) return value_of(v); return {}; }
    std::string target(const Value& v) { std::string s = v.s; if (v.t == Value::FILE) return s; if (s.starts_with("[[") && s.ends_with("]]") && s.size() > 4) s = s.substr(2, s.size() - 4); s = trimmed(s.substr(0, s.find_first_of("|#"))); return s; }
    std::string meant(const std::string& link, const std::string& from) { if (!find) find = link_finder(files); const std::string f = link.empty() ? "" : find(link, from); return f.empty() ? "?" + alike(bare(link)) : f; }  // one that leads nowhere still has a name
    const std::vector<std::string>* links(Row& r) { if (!r.links) { const std::string* s = text(r); if (!s) return nullptr; r.links = link_targets(*s); } return &*r.links; }

    Value formula(Row& r, const std::string& name) {
        if (const auto i = r.formulas.find(name); i != r.formulas.end()) return i->second;
        const Json* all = j.find("formulas"), *f = all ? all->find(name) : nullptr; if (!f) throw Strange("there is no formula \"" + one_line(name, 60) + "\"");
        if (!formulas.count(name)) { const std::string s = f->type == Json::String ? f->s : f->dump(); formulas.emplace(name, Reader{s}.all()); } if (!within.insert(name).second) throw Strange("the formula \"" + one_line(name, 60) + "\" needs itself");
        struct Out { std::set<std::string>& s; const std::string& n; ~Out() { s.erase(n); } } out{within, name}; const Value v = eval(formulas.at(name), r); r.formulas[name] = v; return v;
    }
    Value field_of_file(Row& r, const std::string& f) {
        const std::string name = file_of(r.path); const size_t dot = name.rfind('.'); const bool ends = dot != name.npos && dot; if (f == "file") return Value::a(Value::FILE, r.path); if (f == "name") return Value::text(name); if (f == "basename") return Value::text(ends ? name.substr(0, dot) : name); if (f == "ext") return Value::text(ends ? name.substr(dot + 1) : ""); if (f == "path") return Value::text(r.path); if (f == "folder") return Value::text(folder_of(r.path).empty() ? "/" : folder_of(r.path));
        if (f == "size") { std::error_code ec; const auto n = fs::file_size(long_path(utf8(root / fs_path(r.path))), ec); return ec ? Value::a(Value::UNKNOWN) : Value::num(double(n)); }
        if (f == "ctime" || f == "mtime") { int64_t made, changed; return file_times(long_path(utf8(root / fs_path(r.path))), made, changed) ? local(f == "ctime" ? made : changed) : Value::a(Value::UNKNOWN); }
        if (f == "tags") { const auto* t = tags(r); if (!t) return Value::a(Value::UNKNOWN); Value v = Value::a(Value::LIST); for (auto& x : *t) v.l.push_back(Value::text("#" + x)); return v; }
        if (f == "links") { const auto* l = links(r); if (!l) return Value::a(Value::UNKNOWN); Value v = Value::a(Value::LIST); for (auto& x : *l) v.l.push_back(Value::a(Value::LINK, x)); return v; }
        throw Strange("file." + one_line(f, 60));
    }
    const std::set<std::string>* tags(Row& r) const { if (!r.tags) { const std::string* s = text(r); if (!s) return nullptr; r.tags = tags_of(*s); } return &*r.tags; }

    static Value truth(const Value& v) { return v.t == Value::UNKNOWN ? v : Value::of(v.t == Value::NONE ? false : v.t == Value::TEXT ? !v.s.empty() : v.t == Value::LIST ? !v.l.empty() : v.t == Value::BOOL || v.t == Value::NUMBER ? v.n != 0 : true); }
    static std::optional<double> number(const Value& v, const Value& beside) {  // to be compared with `beside`
        if (v.t == Value::NUMBER || v.t == Value::DATE) return v.n;
        if (v.t == Value::SPAN) return v.n + v.months * 30.436875 * kDay;
        if (v.t != Value::TEXT) return {};
        if (beside.t == Value::DATE) { const auto d = date_in(v.s); return d ? std::optional<double>(d->n) : std::nullopt; } if (beside.t == Value::SPAN) { const auto d = span_in(v.s); return d ? number(*d, *d) : std::nullopt; }
        const std::string s = trimmed(v.s); double x; const auto [e, error] = std::from_chars(s.data(), s.data() + s.size(), x); return error == std::errc() && e == s.data() + s.size() ? std::optional<double>(x) : std::nullopt;
    }
    Value same(const Value& a, const Value& b, const Row& r) {
        const Value open = Value::a(Value::UNKNOWN); if (a.t == Value::UNKNOWN || b.t == Value::UNKNOWN) return open; if (a.t == Value::NONE || b.t == Value::NONE) return Value::of(a.t == b.t);
        if (a.t == Value::LIST && b.t == Value::LIST) { if (a.l.size() != b.l.size()) return Value::of(false); for (size_t i = 0; i < a.l.size(); i++) if (const Value v = same(a.l[i], b.l[i], r); v.t == Value::UNKNOWN || !v.n) return v; return Value::of(true); } if (a.t == Value::LIST || b.t == Value::LIST) return open;
        const auto leads = [](const Value& v) { return v.t == Value::LINK || v.t == Value::FILE; }; if (leads(a) || leads(b)) return (leads(a) || a.t == Value::TEXT) && (leads(b) || b.t == Value::TEXT) ? Value::of(meant(target(a), r.path) == meant(target(b), r.path)) : Value::of(false);
        if (a.t == Value::TEXT && b.t == Value::TEXT) return Value::of(composed(a.s) == composed(b.s));
        if (a.t == Value::BOOL || b.t == Value::BOOL) return a.t == b.t ? Value::of(a.n == b.n) : open;
        const auto x = number(a, b), y = number(b, a); return Value::of(x && y && *x == *y);
    }
    Value has(const Value& in, const Value& x, const Row& r) {
        if (in.t == Value::UNKNOWN || x.t == Value::UNKNOWN) return Value::a(Value::UNKNOWN);
        if (in.t == Value::NONE) return Value::of(false);
        if (in.t == Value::TEXT) return Value::of(composed(in.s).find(composed(shown(x))) != std::string::npos);
        if (in.t == Value::LINK) return Value::of(composed(in.s).find(composed(shown(x))) != std::string::npos);
        if (in.t != Value::LIST) return Value::a(Value::UNKNOWN);
        bool open = false; for (auto& y : in.l) { const Value v = same(y, x, r); if (v.t == Value::UNKNOWN) open = true; else if (v.n) return v; } return open ? Value::a(Value::UNKNOWN) : Value::of(false);
    }
    // Whether one of them holds, or all.
    template<class F> static Value several(size_t n, bool all, F f) { bool open = false; for (size_t i = 0; i < n; i++) { const Value v = truth(f(i)); if (v.t == Value::UNKNOWN) open = true; else if (bool(v.n) != all) return v; } return open ? Value::a(Value::UNKNOWN) : Value::of(all); }

    Value eval(const Expr& e, Row& r) {
        if (++r.steps > 20000) throw Strange("it takes too long");
        if (++deep > 150) { deep = 0; throw Strange("it is too deep"); } struct Up { int& d; ~Up() { if (d) d--; } } up{deep}; const Value open = Value::a(Value::UNKNOWN);
        switch (e.k) {
            case Expr::VALUE: return e.v; case Expr::LIST: { Value v = Value::a(Value::LIST); for (auto& x : e.a) v.l.push_back(eval(x, r)); return v; } case Expr::NAME: if (e.s == "file") return Value::a(Value::FILE, r.path); if (e.s == "this") return Value::a(Value::FILE, path); if (e.s == "note" || e.s == "formula") throw Strange(e.s); return property(r, e.s);
            case Expr::NOT: { const Value v = truth(eval(e.a[0], r)); return v.t == Value::UNKNOWN ? v : Value::of(!v.n); } case Expr::MINUS: { const Value v = eval(e.a[0], r); return v.t == Value::NUMBER ? Value::num(-v.n) : v.t == Value::NONE ? v : open; }
            case Expr::BINARY: return binary(e, r); case Expr::CALL: return e.a[0].k == Expr::NAME && e.a[0].s.empty() ? function(e, r) : method(e, r); case Expr::FIELD: break;
        }
        if (e.a[0].k == Expr::NAME) { if (e.a[0].s == "note") return property(r, e.s); if (e.a[0].s == "formula") return formula(r, e.s); if (e.a[0].s == "this" && e.s != "file") throw Strange("this." + one_line(e.s, 60)); }
        const Value v = eval(e.a[0], r); if (v.t == Value::FILE) { if (v.s == r.path) return field_of_file(r, e.s); Row other{v.s}; return field_of_file(other, e.s); } if (v.t == Value::NONE || v.t == Value::UNKNOWN) return v;
        if (e.s == "length" && (v.t == Value::TEXT || v.t == Value::LIST)) return Value::num(v.t == Value::LIST ? (double)v.l.size() : (double)std::count_if(v.s.begin(), v.s.end(), [](char c) { return ((unsigned char)c & 0xC0) != 0x80; }));
        if (v.t == Value::DATE) { const std::chrono::year_month_day d(day_of(v.n)); const double s = std::floor((v.n - std::floor(v.n / kDay) * kDay) / 1000); if (e.s == "year") return Value::num(int(d.year())); if (e.s == "month") return Value::num(unsigned(d.month())); if (e.s == "day") return Value::num(unsigned(d.day())); if (e.s == "hour") return Value::num(std::floor(s / 3600)); if (e.s == "minute") return Value::num(std::fmod(std::floor(s / 60), 60)); if (e.s == "second") return Value::num(std::fmod(s, 60)); }
        if (v.t == Value::SPAN) for (const auto& [n, ms] : {std::pair{"days", kDay}, std::pair{"hours", 3600000.0}, std::pair{"minutes", 60000.0}, std::pair{"seconds", 1000.0}, std::pair{"milliseconds", 1.0}}) if (e.s == n) return Value::num(*number(v, v) / ms);
        throw Strange("." + one_line(e.s, 60));
    }
    Value binary(const Expr& e, Row& r) {
        const std::string& o = e.s; if (o == "&&" || o == "||") return several(2, o == "&&", [&](size_t i) { return eval(e.a[i], r); });
        const Value a = eval(e.a[0], r), b = eval(e.a[1], r), open = Value::a(Value::UNKNOWN); if (o == "==" || o == "!=") { const Value v = same(a, b, r); return v.t == Value::UNKNOWN || o == "==" ? v : Value::of(!v.n); } if (a.t == Value::UNKNOWN || b.t == Value::UNKNOWN) return open;
        if (o[0] == '<' || o[0] == '>') {
            if (a.t == Value::NONE || b.t == Value::NONE) return Value::of(false);
            int way; if (a.t == Value::TEXT && b.t == Value::TEXT) way = a.s.compare(b.s); else { const auto x = number(a, b), y = number(b, a); if (!x || !y) return open; way = *x < *y ? -1 : *x > *y; }
            return Value::of(o == "<" ? way < 0 : o == "<=" ? way <= 0 : o == ">" ? way > 0 : way >= 0);
        }
        if (o == "+" && (a.t == Value::TEXT || b.t == Value::TEXT) && a.t != Value::DATE) { std::string s = shown(a) + shown(b); if (s.size() > 100000) throw Strange("it becomes too long"); return Value::text(std::move(s)); }
        if (a.t == Value::NONE || b.t == Value::NONE) return {};
        if (a.t == Value::DATE && (o == "+" || o == "-")) { if (b.t == Value::DATE) return o == "-" ? Value::span(a.n - b.n) : open; const auto by = b.t == Value::SPAN ? std::optional<Value>(b) : b.t == Value::TEXT ? span_in(b.s) : b.t == Value::NUMBER ? std::optional<Value>(Value::span(b.n)) : std::nullopt; if (!by) { if (o == "+" && b.t == Value::TEXT) return Value::text(shown(a) + b.s); return open; } return moved(a, *by, o == "+" ? 1 : -1); }
        if (a.t == Value::SPAN && b.t == Value::SPAN && (o == "+" || o == "-")) { const int w = o == "+" ? 1 : -1; return Value::span(a.n + w * b.n, a.months + w * b.months); }
        const auto n = [](const Value& v) { return v.t == Value::NUMBER ? std::optional<double>(v.n) : v.t == Value::SPAN && !v.months ? std::optional<double>(v.n) : std::nullopt; }; const auto x = n(a), y = n(b); if (!x || !y) return open; return Value::num(o == "+" ? *x + *y : o == "-" ? *x - *y : o == "*" ? *x * *y : o == "/" ? *x / *y : std::fmod(*x, *y));
    }
    Value function(const Expr& e, Row& r) {
        const size_t n = e.a.size() - 1; const std::string& f = e.s; if (f == "if" && (n == 2 || n == 3)) { const Value c = truth(eval(e.a[1], r)); return c.t == Value::UNKNOWN ? c : c.n ? eval(e.a[2], r) : n == 3 ? eval(e.a[3], r) : Value(); }
        if ((f == "now" || f == "today") && !n) { Value v = local((int64_t)std::time(nullptr)); if (f == "today") v = Value::date(std::floor(v.n / kDay) * kDay, false); return v; }
        std::vector<Value> a; for (size_t i = 1; i <= n; i++) { a.push_back(eval(e.a[i], r)); if (a.back().t == Value::UNKNOWN) return a.back(); }
        if (f == "date" && n == 1) { if (a[0].t != Value::TEXT) return a[0].t == Value::DATE || a[0].t == Value::NONE ? a[0] : Value::a(Value::UNKNOWN); const auto d = date_in(a[0].s); return d ? *d : Value::a(Value::UNKNOWN); }
        if (f == "duration" && n == 1 && a[0].t == Value::TEXT) { if (const auto d = span_in(a[0].s)) return *d; throw Strange("duration(\"" + one_line(a[0].s, 60) + "\")"); }
        if (f == "number" && n == 1) { const auto x = a[0].t == Value::BOOL ? std::optional<double>(a[0].n) : number(a[0], Value::num(0)); return x ? Value::num(*x) : Value(); } if (f == "list" && n == 1) { if (a[0].t == Value::LIST) return a[0]; Value v = Value::a(Value::LIST); if (a[0].t != Value::NONE) v.l.push_back(a[0]); return v; }
        if (f == "link" && (n == 1 || n == 2) && (a[0].t == Value::TEXT || a[0].t == Value::FILE)) return Value::a(Value::LINK, target(a[0]) + (n == 2 ? "|" + shown(a[1]) : ""));
        if ((f == "min" || f == "max") && n) { double x = a[0].n; for (auto& v : a) { if (v.t != Value::NUMBER) return Value::a(Value::UNKNOWN); x = f == "min" ? std::min(x, v.n) : std::max(x, v.n); } return Value::num(x); }
        throw Strange(one_line(f, 60) + "()");
    }
    Value method(const Expr& e, Row& r) {
        const std::string& f = e.s; const Value v = eval(e.a[0], r), open = Value::a(Value::UNKNOWN); std::vector<Value> a; for (size_t i = 1; i < e.a.size(); i++) a.push_back(eval(e.a[i], r)); const size_t n = a.size(); const bool gone = v.t == Value::NONE;
        if (v.t == Value::FILE) {
            Row other{v.s}; Row& of = v.s == r.path ? r : other; for (auto& x : a) if (x.t == Value::UNKNOWN) return open;
            if (f == "hasTag" && n) { const auto* t = tags(of); return !t ? open : Value::of(std::any_of(a.begin(), a.end(), [&](auto& x) { const std::string w = alike(trimmed(shown(x), " #/")); return std::any_of(t->begin(), t->end(), [&](auto& y) { return y == w || y.starts_with(w + "/"); }); })); }
            if (f == "inFolder" && n == 1) { const std::string w = alike(trimmed(shown(a[0]), " /")); return Value::of(w.empty() || (alike(folder_of(of.path)) + "/").starts_with(w + "/")); }
            if (f == "hasProperty" && n == 1) { const Json* h = head(of); if (!h) return open; const std::string w = alike(shown(a[0])); return Value::of(std::any_of(h->o.begin(), h->o.end(), [&](auto& x) { return alike(x.first) == w; })); }
            if (f == "hasLink" && n == 1) { if (a[0].t != Value::TEXT && a[0].t != Value::LINK && a[0].t != Value::FILE) return a[0].t == Value::NONE ? Value::of(false) : open; const auto* l = links(of); if (!l) return open; if (l->empty()) return Value::of(false); const std::string w = meant(target(a[0]), path); return Value::of(std::any_of(l->begin(), l->end(), [&](auto& x) { return meant(x, of.path) == w; })); }
            if (f == "asLink" && !n) return Value::a(Value::LINK, bare(of.path));
            throw Strange("file." + one_line(f, 60) + "()");
        }
        static const std::set<std::string> kKnown{"isEmpty", "isTruthy", "toString", "contains", "containsAny", "containsAll", "startsWith", "endsWith", "lower", "upper", "trim", "join", "round", "floor", "ceil", "abs", "toFixed", "date", "format"}; if (!kKnown.count(f)) throw Strange("." + one_line(f, 60) + "()"); if (v.t == Value::UNKNOWN) return v; for (auto& x : a) if (x.t == Value::UNKNOWN) return open;
        if (f == "isEmpty" && !n) return Value::of(gone || (v.t == Value::TEXT && v.s.empty()) || (v.t == Value::LIST && v.l.empty()));
        if (f == "isTruthy" && !n) return truth(v);
        if (f == "toString" && !n) return Value::text(shown(v));
        if (f.starts_with("contains") && (n == 1 || (n && f != "contains"))) return several(n, f == "containsAll", [&](size_t i) { return has(v, a[i], r); });
        if ((f == "startsWith" || f == "endsWith") && n == 1) return gone ? Value::of(false) : v.t == Value::TEXT ? Value::of(f[0] == 's' ? v.s.starts_with(shown(a[0])) : v.s.ends_with(shown(a[0]))) : open;
        if (gone) return v;
        if (v.t == Value::TEXT && !n) { if (f == "lower") return Value::text(lower(v.s)); if (f == "trim") return Value::text(trimmed(v.s)); if (f == "upper") { std::string s = v.s; for (char& c : s) if (c >= 'a' && c <= 'z') c -= 32; return Value::text(s); } }
        if (v.t == Value::LIST && f == "join" && n == 1) { std::string s; for (size_t i = 0; i < v.l.size(); i++) { s += (i ? shown(a[0]) : "") + shown(v.l[i]); if (s.size() > 100000) throw Strange("it becomes too long"); } return Value::text(s); }
        if (v.t == Value::NUMBER && n <= 1 && (!n || a[0].t == Value::NUMBER)) { const int d = n ? int(std::clamp(a[0].n, 0.0, 15.0)) : 0; const double p = std::pow(10, d); if (f == "round") return Value::num(std::floor(v.n * p + 0.5) / p); if (f == "floor" && !n) return Value::num(std::floor(v.n)); if (f == "ceil" && !n) return Value::num(std::ceil(v.n)); if (f == "abs" && !n) return Value::num(std::fabs(v.n)); if (f == "toFixed") { char b[400]; std::snprintf(b, sizeof b, "%.*f", d, v.n); return Value::text(b); } }
        if (v.t == Value::DATE && f == "date" && !n) return Value::date(std::floor(v.n / kDay) * kDay, false);
        if (v.t == Value::DATE && f == "format" && n == 1) {  // only what is sure: any other letter could be a sign of Moment.js
            const std::string how = shown(a[0]), s = shown(v.n, true); std::string x; for (size_t i = 0; i < how.size();) { bool is = false; for (const auto& [sign, at, size] : {std::tuple{"YYYY", 0, 4}, std::tuple{"MM", 5, 2}, std::tuple{"DD", 8, 2}, std::tuple{"HH", 11, 2}, std::tuple{"mm", 14, 2}}) if (!is && how.compare(i, std::strlen(sign), sign) == 0 && how[i + std::strlen(sign)] != sign[0]) { x += s.substr((size_t)at, (size_t)size); i += std::strlen(sign); is = true; } if (is) continue; if (std::isalpha((unsigned char)how[i]) || how[i] == '[') throw Strange("format(\"" + one_line(how, 60) + "\")"); x += how[i++]; }
            return Value::text(x);
        }
        return open;  // of a kind it is not for
    }

    // --- Filters, columns
    struct Filter { enum { AND, OR, NOT, IS } k = AND; std::string s; Expr e; std::vector<Filter> l; };
    static Filter filter(const Json* j) {
        Filter r; if (!j || j->type == Json::Null) return r; if (j->type != Json::Object) { r.k = Filter::IS; r.s = j->type == Json::String ? j->s : j->dump(); try { r.e = Reader{r.s}.all(); } catch (const Strange& e) { throw refused(r.s, e); } return r; }
        if (j->o.empty()) return r;
        const auto& [k, l] = j->o[0]; if (j->o.size() > 1 || (k != "and" && k != "or" && k != "not") || (l.type != Json::Array && l.type != Json::Null)) throw refused(j->dump(), Strange("only one of and, or, not with a list is known")); r.k = k == "and" ? Filter::AND : k == "or" ? Filter::OR : Filter::NOT; for (auto& x : l.a) r.l.push_back(filter(&x)); return r;
    }
    static Strange refused(const std::string& filter, const Strange& why) { return Strange(one_line(filter, 300) + "  (" + why.what() + ")"); }
    Value holds(const Filter& f, Row& r) {
        if (f.k == Filter::IS) try { return truth(eval(f.e, r)); } catch (const Strange& e) { deep = 0; throw refused(f.s, e); }
        if (f.l.empty()) return Value::of(true);
        const Value v = several(f.l.size(), f.k == Filter::AND, [&](size_t i) { return holds(f.l[i], r); }); return f.k != Filter::NOT || v.t == Value::UNKNOWN ? v : Value::of(!v.n);  // not: none of them
    }
    Value cell(const std::string& id, Row& r) { return id.starts_with("file.") ? field_of_file(r, id.substr(5)) : id.starts_with("formula.") ? formula(r, id.substr(8)) : property(r, id.starts_with("note.") ? id.substr(5) : id); }
};
std::vector<std::pair<std::string, const Json*>> views_of(const Json& j) { std::vector<std::pair<std::string, const Json*>> r; if (const Json* v = j.find("views")) for (auto& x : v->a) { std::string n = one_line(x.str("name"), 100); r.push_back({n.empty() ? "without a name" : n, &x}); if (r.size() == 100) break; } return r; }
std::string property_in(const Json& x) { return x.type == Json::String ? x.s : x.str("property"); }
}  // namespace

std::string base_names(const std::string& yaml) { std::string r; try { for (auto& [n, v] : views_of(Yaml(clean(yaml)).all())) r += (r.empty() ? "" : ", ") + n; } catch (const std::exception&) {} return "(Views: " + r + ")\n"; }

std::string base_text(const std::string& yaml, const std::string& path, const std::string& about, const fs::path& root, const Read_note& read, double seconds) {
    Base b{root, read, now_s() + seconds, path, {}, {}}; try { b.j = Yaml(clean(yaml)).all(); if (b.j.type != Json::Object && b.j.type != Json::Null) throw std::runtime_error("it is no map"); } catch (const std::exception& e) { return std::string("(This base cannot be read: its YAML is broken or not understood here, ") + e.what() + ". So nobody knows which notes it selects; say that to the user.)\n"; }
    const auto views = views_of(b.j); const Json none = Json::object(); const Json* view = views.empty() ? &none : views[0].second; std::string name = views.empty() ? "Table" : views[0].first, others; const std::string asked = folded(about); size_t best = asked.npos, length = 0;
    for (auto& [n, v] : views) { const std::string f = folded(n); if (const size_t p = v->str("name").empty() || f.empty() ? asked.npos : asked.find(f); p < best || (p != asked.npos && p == best && f.size() > length)) { best = p; length = f.size(); view = v; name = n; } }
    for (auto& [n, v] : views) if (v != view && others.size() < 500) others += (others.empty() ? "" : ", ") + n;
    if (!others.empty()) others = "(Its other views: " + others + ". To see one of them, open the base with the name of the view as the goal.)\n";
    const std::string top = "(Base, view " + name + ": "; std::vector<Base::Filter> filters; std::vector<std::string> open; size_t undecided = 0; const auto no_list = [&](const Strange& e) { return top + "no list, because this filter is not understood here: " + e.what() + ". So nobody knows which notes it selects; say that to the user, who can open it in Obsidian.)\n" + others; };
    try { filters.push_back(Base::filter(b.j.find("filters"))); filters.push_back(Base::filter(view->find("filters"))); } catch (const Strange& e) { return no_list(e); }

    struct Key { int rank = 2; double n = 0; std::string s; }; struct Hit { size_t file; std::vector<Key> keys; }; std::vector<Hit> hits; std::vector<std::pair<std::string, bool>> by; std::vector<std::string> columns; std::map<std::string, std::string> strange;  // strange: columns that are not understood, and why
    if (const Json* g = view->find("groupBy")) if (const std::string p = property_in(*g); !p.empty()) { by.push_back({p, lower(g->str("direction")) == "desc"}); columns.push_back(p); }
    const std::string group = by.empty() ? "" : by[0].first; if (const Json* s = view->find("sort")) for (auto& x : s->a) if (const std::string p = property_in(x); !p.empty() && by.size() < 10) by.push_back({p, lower(x.str("direction")) == "desc"});
    if (const Json* o = view->find("order")) for (auto& x : o->a) if (std::string p = property_in(x); !p.empty() && p != "file.name" && p != "file.path" && p != "file.file" && columns.size() < kColumns && std::find(columns.begin(), columns.end(), p) == columns.end()) columns.push_back(p);
    const auto look = [&](const std::string& id, Row& r) { if (strange.count(id)) return Value::a(Value::UNKNOWN); try { return b.cell(id, r); } catch (const Strange& e) { b.deep = 0; strange[id] = e.what(); return Value::a(Value::UNKNOWN); } };
    b.look(); for (size_t i = 0; i < b.files.size(); i++) {
        Row r{b.files[i]}; Value v; try { v = Base::several(2, true, [&](size_t k) { return b.holds(filters[k], r); }); } catch (const Strange& e) { return no_list(e); }
        if (v.t == Value::UNKNOWN) { undecided++; if (open.size() < 5) open.push_back(r.path); continue; } if (!v.n) continue;
        Hit h{i, {}}; for (auto& [id, down] : by) { const Value x = look(id, r); Key k; if (x.t == Value::NUMBER || x.t == Value::DATE || x.t == Value::SPAN || x.t == Value::BOOL) k = {0, x.n, ""}; else if (x.t != Value::NONE && x.t != Value::UNKNOWN) k = {1, 0, folded(cut(shown(x), kCell))}; h.keys.push_back(std::move(k)); } hits.push_back(std::move(h));
    }
    for (size_t k = 0; k < by.size(); k++) if (strange.count(by[k].first)) for (auto& h : hits) h.keys[k] = {};
    std::stable_sort(hits.begin(), hits.end(), [&](const Hit& x, const Hit& y) { for (size_t k = 0; k < by.size(); k++) { const Key &p = x.keys[k], &q = y.keys[k]; if (p.rank == 2 || q.rank == 2) { if (p.rank != q.rank) return p.rank < q.rank; continue; } const int way = p.rank != q.rank ? p.rank - q.rank : p.rank ? p.s.compare(q.s) : p.n < q.n ? -1 : p.n > q.n; if (way) return by[k].second ? way > 0 : way < 0; } return false; });  // what is empty comes last
    const size_t all = hits.size(); const bool sorted = std::none_of(by.begin(), by.end(), [&](auto& x) { return strange.count(x.first); }); const double limit = view->num("limit"); if (limit >= 1 && limit < double(all) && sorted) hits.resize((size_t)limit);

    const Json* names = b.j.find("properties"); std::string table = "| File |", line = "|---|"; const auto in_cell = [](const std::string& s) { std::string r; for (const char c : one_line(s, kCell)) { if (c == '|') r += '\\'; r += c; } return r; };
    for (auto& c : columns) { std::string n; if (names) for (const std::string& id : {c, c.starts_with("note.") ? c.substr(5) : "note." + c}) if (const Json* p = names->find(id); p && n.empty()) n = p->str("displayName"); table += " " + in_cell(n.empty() ? c.starts_with("note.") ? c.substr(5) : c.starts_with("formula.") ? c.substr(8) : c : n) + " |"; line += "---|"; }
    table += "\n" + line + "\n"; size_t rows = 0; for (auto& h : hits) { if (table.size() > kShown) break; Row r{b.files[h.file]}; table += "| " + in_cell(r.path) + " |"; for (auto& c : columns) table += " " + in_cell(shown(look(c, r))) + " |"; table += "\n"; rows++; }
    std::string r = top + count(all, "file") + (rows < all ? ", the first " + std::to_string(rows) + " are shown" : "") + (group.empty() ? "" : ", grouped by " + one_line(group, 60)) + ".)\n"; if (rows) r += table;
    if (undecided) { std::string l; for (auto& x : open) l += (l.empty() ? "" : ", ") + x; r += "(The list may lack " + count(undecided, "file") + ", which could not be read or whose properties are of a kind that the filter does not fit: " + cut(l, 600) + (undecided > open.size() ? ", …" : "") + ".)\n"; }
    if (!b.whole) r += "(Not all of the vault could be looked at, so the list may lack some.)\n";
    for (auto& y : strange) r += "(Not understood here, " + std::string(std::any_of(by.begin(), by.end(), [&](auto& x) { return x.first == y.first; }) ? "so the order is another one than in Obsidian" : "so shown as ?") + ": " + one_line(y.first, 80) + ", " + y.second + ".)\n";
    if (const Json* s = view->find("summaries"); s && !s->o.empty()) r += "(Its summaries are not shown.)\n";
    return r + others;
}

}  // namespace mk
