#include "vault_pages.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <regex>
#include <set>
#include <stdexcept>

#include "json.h"

namespace mk {
namespace {
using Strings = std::vector<std::string>;
[[noreturn]] void say(const std::string& s) { throw std::runtime_error(s); }
std::string lower(std::string s) { for (char& c : s) if (c >= 'A' && c <= 'Z') c += 32; return s; }
std::string trimmed(const std::string& s, const char* what = " \t\r\n") { const size_t a = s.find_first_not_of(what); return a == s.npos ? "" : s.substr(a, s.find_last_not_of(what) + 1 - a); }
std::string cut(const std::string& s, size_t n) { if (s.size() <= n) return s; while (n && ((unsigned char)s[n] & 0xC0) == 0x80) n--; return s.substr(0, n) + "…"; }
Strings lines(const std::string& s) { Strings r; for (size_t p = 0; p <= s.size();) { const size_t e = std::min(s.find('\n', p), s.size()); r.push_back(s.substr(p, e - p)); if (!r.back().empty() && r.back().back() == '\r') r.back().pop_back(); p = e + 1; } return r; }
Strings split(const std::string& s, const Strings& by) { Strings r{""}; for (size_t i = 0; i < s.size();) { const auto b = std::find_if(by.begin(), by.end(), [&](auto& x) { return s.compare(i, x.size(), x) == 0; }); if (b != by.end()) { r.back() = trimmed(r.back()); r.push_back(""); i += b->size(); } else r.back() += s[i++]; } r.back() = trimmed(r.back()); std::erase(r, ""); return r; }
bool is_web(const std::string& s) { const std::string x = lower(s); return (x.starts_with("http://") || x.starts_with("https://")) && s.find_first_of(" \t\n") == s.npos; }

// --- Canvas
constexpr int kWide = 260, kGap = 60, kInside = 30;  // a card, between two, from the frame of a group to its cards
struct Box { double x = 0, y = 0, w = 0, h = 0; };
Box box(const Json& n) { return {n.num("x"), n.num("y"), n.num("width"), n.num("height")}; }
void place(Json& n, const Box& b) { n.set("x", std::round(b.x)); n.set("y", std::round(b.y)); n.set("width", std::round(b.w)); n.set("height", std::round(b.h)); }
bool inside(const Box& a, const Box& g) { return a.x >= g.x && a.y >= g.y && a.x + a.w <= g.x + g.w && a.y + a.h <= g.y + g.h; }
double height(const std::string& text) {  // of a card that shows it whole
    int rows = 0; for (auto& l : lines(text)) { int w = 0; for (size_t i = 0; i < l.size(); i++) if (((unsigned char)l[i] & 0xC0) != 0x80) w += (unsigned char)l[i] < 0x80 ? 9 : 16; rows += std::max(1, (w + kWide - 41) / (kWide - 40)); }
    return std::clamp(rows * 26 + 34, 60, 600);
}
std::string first_line(const std::string& s) { return trimmed(trimmed(lines(trimmed(s)).front()), "#*_ "); }
std::string name_of(const Json& n) {
    const std::string t = n.str("type"); if (t == "text") return first_line(n.str("text")); if (t == "group") return n.str("label"); if (t == "link") return n.str("url");
    std::string f = n.str("file"); f = f.substr(f.rfind('/') + 1); return (lower(f).ends_with(".md") ? f.substr(0, f.size() - 3) : f) + n.str("subpath");
}
std::string as_one(const std::string& s) { std::string r; for (char c : lower(s)) if (!std::strchr(" \t[]\"'*`", c)) r += c; return r; }  // names are compared by it
struct Canvas {
    Json all, nodes = Json::array(), edges = Json::array(); std::set<std::string> ids; int next = 1;
    explicit Canvas(const std::string& was) {
        if (trimmed(was).empty()) { all = Json::object(); return; }
        try { all = Json::parse(was); } catch (const std::exception&) { say("The canvas is broken: it is no JSON. Leave it as it is and tell the user."); }
        if (all.type != Json::Object) say("The canvas is broken. Leave it as it is and tell the user.");
        for (auto [k, to] : {std::pair{"nodes", &nodes}, std::pair{"edges", &edges}}) if (const Json* l = all.find(k)) { if (l->type != Json::Array) say("The canvas is broken. Leave it as it is and tell the user."); *to = *l; }
        for (const Json* l : {&nodes, &edges}) for (auto& x : l->a) ids.insert(x.str("id"));
    }
    std::string id() { char b[24]; do std::snprintf(b, sizeof b, "%016x", next++); while (!ids.insert(b).second); return b; }
    Json* node(const std::string& id) { for (auto& n : nodes.a) if (n.str("id") == id) return &n; return nullptr; }
    // As Obsidian writes it: one card in a line.
    std::string dump() {
        all.set("nodes", nodes); all.set("edges", edges); std::string r = "{"; bool first = true;
        for (auto& [k, v] : all.o) { r += std::string(first ? "" : ",") + "\n\t" + Json(k).dump() + ":"; first = false; if ((k == "nodes" || k == "edges") && !v.a.empty()) { r += "["; for (size_t i = 0; i < v.a.size(); i++) r += std::string(i ? "," : "") + "\n\t\t" + v.a[i].dump(); r += "\n\t]"; } else r += v.dump(); }
        return r + "\n}";
    }
};
const std::set<std::string> kSides{"top", "right", "bottom", "left"};
void check_canvas(Canvas& c) {
    std::set<std::string> seen, there; const auto fail = [](const std::string& s) { say("This is no valid canvas: " + s + ". Write lines instead: \"# Group\", \"- card\", \"- [[note]]\", \"A -> B: words\"."); };
    for (auto& n : c.nodes.a) {
        const std::string t = n.str("type"), id = n.str("id"); if (id.empty() || !seen.insert(id).second) fail("a card has no id of its own"); there.insert(id);
        if (t != "text" && t != "file" && t != "link" && t != "group") fail("there is no kind of card \"" + cut(t, 30) + "\"");
        for (const char* k : {"x", "y", "width", "height"}) if (const Json* v = n.find(k); !v || v->type != Json::Number || v->n != std::floor(v->n)) fail(std::string("a card has no whole number as ") + k);
        if (const char* k = t == "text" ? "text" : t == "file" ? "file" : t == "link" ? "url" : nullptr) if (const Json* v = n.find(k); !v || v->type != Json::String) fail(std::string("a card has no ") + k);
    }
    for (auto& e : c.edges.a) { if (e.str("id").empty() || !seen.insert(e.str("id")).second) fail("an arrow has no id of its own"); if (!there.count(e.str("fromNode")) || !there.count(e.str("toNode"))) fail("an arrow leads to a card that is not there"); for (const char* k : {"fromSide", "toSide"}) if (e.find(k) && !kSides.count(e.str(k))) fail("an arrow has no such side"); }
}
// Cards that belong together, beside and below each other so that the arrows go to the right. Returns the room they take, from 0, 0.
Box arrange(std::vector<Json*> l, const std::vector<std::pair<std::string, std::string>>& arrows) {
    std::map<std::string, size_t> at; for (size_t i = 0; i < l.size(); i++) at[l[i]->str("id")] = i;
    std::vector<std::pair<size_t, size_t>> own; std::vector<bool> tied(l.size()); for (auto& [a, b] : arrows) if (at.count(a) && at.count(b) && a != b) { own.push_back({at[a], at[b]}); tied[at[a]] = tied[at[b]] = true; }
    // An arrow that closes a circle does not count.
    std::vector<std::vector<size_t>> to(l.size()); for (auto& [a, b] : own) { std::vector<size_t> todo{b}; std::set<size_t> seen; bool circle = false; while (!todo.empty() && !circle) { const size_t k = todo.back(); todo.pop_back(); if (k == a) circle = true; else if (seen.insert(k).second) todo.insert(todo.end(), to[k].begin(), to[k].end()); } if (!circle) to[a].push_back(b); }
    std::vector<size_t> rank(l.size()); for (size_t round = 0; round < l.size(); round++) { bool same = true; for (size_t a = 0; a < l.size(); a++) for (size_t b : to[a]) if (rank[b] < rank[a] + 1) { rank[b] = rank[a] + 1; same = false; } if (same) break; }
    std::map<size_t, std::vector<size_t>> columns; std::vector<size_t> loose; for (size_t i = 0; i < l.size(); i++) if (tied[i]) columns[rank[i]].push_back(i); else loose.push_back(i);
    Box all; double x = 0, tallest = 0; const auto tall = [&](auto& c) { double h = -kGap; for (size_t i : c) h += box(*l[i]).h + kGap; return h; }; for (auto& [r, c] : columns) tallest = std::max(tallest, tall(c));
    for (auto& [r, c] : columns) { double y = (tallest - tall(c)) / 2, w = 0; for (size_t i : c) { Box b = box(*l[i]); b.x = x; b.y = y; place(*l[i], b); y += b.h + kGap; w = std::max(w, b.w); } x += w + 2 * kGap; all.w = x - 2 * kGap; }
    all.h = tallest; const size_t wide = std::max<size_t>(1, std::min<size_t>(5, (size_t)std::ceil(std::sqrt((double)loose.size())))); double y = columns.empty() ? 0 : tallest + kGap;
    for (size_t i = 0; i < loose.size(); i += wide) { double x2 = 0, h = 0; for (size_t k = i; k < std::min(i + wide, loose.size()); k++) { Box b = box(*l[loose[k]]); b.x = x2; b.y = y; place(*l[loose[k]], b); x2 += b.w + kGap / 2; h = std::max(h, b.h); } all.w = std::max(all.w, x2 - kGap / 2); all.h = y + h; y += h + kGap / 2; }
    return all;
}
void join(Canvas& c, Json& e) {  // from which side to which: the way that is shorter
    const Json *a = c.node(e.str("fromNode")), *b = c.node(e.str("toNode")); if (!a || !b) return; const Box p = box(*a), q = box(*b); const double dx = q.x + q.w / 2 - p.x - p.w / 2, dy = q.y + q.h / 2 - p.y - p.h / 2; const bool beside = std::abs(dx) >= (p.w + q.w) / 2 || std::abs(dx) >= std::abs(dy);
    if (!e.find("fromSide")) e.set("fromSide", beside ? dx >= 0 ? "right" : "left" : dy >= 0 ? "bottom" : "top"); if (!e.find("toSide")) e.set("toSide", beside ? dx >= 0 ? "left" : "right" : dy >= 0 ? "top" : "bottom");
}
Json card(Canvas& c, const std::string& typed, const Find& find) {
    std::string s = trimmed(typed); Json n = Json::object({{"id", c.id()}}); const std::string in = s.starts_with("![[") ? s.substr(1) : s;
    if (in.starts_with("[[") && in.find("]]") == in.size() - 2) {
        std::string f = in.substr(2, in.size() - 4); f = trimmed(f.substr(0, f.find('|'))); const size_t h = f.find('#'); const std::string part = h == f.npos ? "" : f.substr(h); const std::string path = find ? find(f.substr(0, h)) : "";
        if (!path.empty()) { n.set("type", "file"); n.set("file", path); if (!part.empty()) n.set("subpath", part); place(n, {0, 0, 300, 220}); return n; }
    }
    if (is_web(s)) { n.set("type", "link"); n.set("url", s); place(n, {0, 0, 360, 240}); return n; }
    n.set("type", "text"); n.set("text", s); place(n, {0, 0, kWide, height(s)}); return n;
}
void from_json(Canvas& c, const std::string& text) {
    Json j; try { j = Json::parse(text); } catch (const std::exception&) { say("This is no valid JSON. Write lines instead: \"# Group\", \"- card\", \"- [[note]]\", \"A -> B: words\"."); }
    const Json* nodes = j.find("nodes"), *edges = j.find("edges"); std::map<std::string, std::string> now; std::vector<Json> fresh; bool placed = true;
    if (nodes) for (Json n : nodes->a) {
        if (n.type != Json::Object) say("A card of a canvas is an object with id, type and text."); const std::string was = n.str("id"); std::string id = was.empty() || c.ids.count(was) ? c.id() : was; c.ids.insert(id); now[was] = id; n.set("id", id);
        if (n.str("type").empty()) n.set("type", n.find("file") ? "file" : n.find("url") ? "link" : n.find("text") ? "text" : "group");
        for (const char* k : {"x", "y"}) if (const Json* v = n.find(k); !v || v->type != Json::Number) placed = false; const std::string t = n.str("type"); const bool g = t == "group"; Box b = box(n); if (b.w < 40) b.w = g ? 2 * kWide : t == "text" ? kWide : 300; if (b.h < 30) b.h = t == "text" ? height(n.str("text")) : g ? kWide : 220; place(n, b); fresh.push_back(n);
    }
    std::vector<std::pair<std::string, std::string>> arrows; std::vector<Json> lines2; if (edges) for (Json e : edges->a) { if (e.type != Json::Object || !now.count(e.str("fromNode")) || !now.count(e.str("toNode"))) say("An arrow of a canvas needs fromNode and toNode with the ids of two cards."); const std::string id = e.str("id"); e.set("id", id.empty() || c.ids.count(id) ? c.id() : id); c.ids.insert(e.str("id")); e.set("fromNode", now[e.str("fromNode")]); e.set("toNode", now[e.str("toNode")]); arrows.push_back({e.str("fromNode"), e.str("toNode")}); lines2.push_back(e); }
    if (!placed) { std::vector<Json*> l; std::erase_if(fresh, [](auto& n) { return n.str("type") == "group"; }); for (auto& n : fresh) l.push_back(&n); arrange(l, arrows); }
    double down = 0, top = 1e18; for (auto& n : c.nodes.a) down = std::max(down, box(n).y + box(n).h + 2 * kGap); for (auto& n : fresh) top = std::min(top, box(n).y); if (!c.nodes.a.empty() && !fresh.empty()) for (auto& n : fresh) { Box b = box(n); b.y += down - top; place(n, b); }
    c.nodes.a.insert(c.nodes.a.end(), fresh.begin(), fresh.end()); for (auto& e : lines2) { if (c.node(e.str("fromNode")) && c.node(e.str("toNode"))) { join(c, e); c.edges.a.push_back(e); } }
}
struct Arrow { std::string from, to, label; bool both = false, none = false; };
// "A -> B: words", "A -> B -> C", "A -- B"; not a card that only has an arrow in it: that one begins with "- ".
bool arrows_of(const std::string& line, std::vector<Arrow>& to) {
    if (line.size() > 1000) return false;  // std::regex takes stack for each letter
    static const std::regex sign(R"(\s*(<-+>|<=+>|↔|-+>|=+>|→|\s--+\s)\s*)"); std::smatch m; std::string s = trimmed(line); Strings names, signs; while (std::regex_search(s, m, sign)) { names.push_back(trimmed(m.prefix())); signs.push_back(trimmed(m[1])); s = m.suffix(); }
    if (names.empty()) return false; std::string label; for (const char* x : {": ", "：", " | "}) if (const size_t p = s.rfind("]]") == s.npos ? s.find(x) : s.find(x, s.rfind("]]")); p != s.npos) { label = trimmed(s.substr(p + std::strlen(x))); s = trimmed(s.substr(0, p)); break; }
    names.push_back(trimmed(s)); for (auto& n : names) if (n.empty()) return false;
    for (size_t i = 0; i < signs.size(); i++) to.push_back({names[i], names[i + 1], i + 1 == signs.size() ? label : "", signs[i][0] == '<' || signs[i] == "↔", signs[i].starts_with("--") && signs[i].back() == '-'});
    return true;
}
}  // namespace

bool of_canvas(const std::string& p) { return p.size() > 7 && lower(p.substr(p.size() - 7)) == ".canvas"; }
bool of_base(const std::string& p) { return p.size() > 5 && lower(p.substr(p.size() - 5)) == ".base"; }
bool canvas_is_right(const std::string& json) { try { Canvas c(json); check_canvas(c); return true; } catch (const std::exception&) { return false; } }

std::string canvas_with(const std::string& was, const std::string& given, const Find& find) {
    Canvas c(was); std::string text = trimmed(given); if (text.starts_with("```")) { text = text.find('\n') == text.npos ? "" : text.substr(text.find('\n') + 1); text = trimmed(text.substr(0, text.rfind("```"))); } if (text.empty()) say("Say what is to stand in the canvas: lines like \"- card\", \"- [[note]]\", \"A -> B: words\", \"# Group\".");
    if (text[0] == '{') { from_json(c, text); check_canvas(c); return c.dump(); }
    struct Part { std::string label, id; std::vector<std::string> cards; }; std::vector<Part> parts{{}}; std::vector<Arrow> arrows; Strings raw; std::vector<size_t> in; bool open = false;
    for (const std::string& l : lines(text)) {
        const std::string s = trimmed(l); if (s.empty()) { open = false; continue; } const bool mark = s.size() > 2 && (s[0] == '-' || s[0] == '*') && s[1] == ' ', deep = std::strchr(" \t", l[0]) != nullptr;
        if (s[0] == '#' && s.find_first_not_of('#') != s.npos && s[s.find_first_not_of('#')] == ' ') { const std::string label = trimmed(s, "# "); parts.push_back({label, "", {}}); open = false; continue; }
        if (s == "#") { parts.push_back({}); open = false; continue; }
        if (deep && open && !raw.empty()) { raw.back() += "\n" + s; continue; }
        if (std::vector<Arrow> a; arrows_of(mark ? s.substr(2) : s, a) && (!mark || (a[0].from.size() <= 90 && a[0].to.size() <= 90 && s.find(" -> ") != s.npos) || s.find("[[") != s.npos || a.size() > 1 || std::any_of(raw.begin(), raw.end(), [&](auto& r) { return as_one(first_line(r)) == as_one(a[0].from); }))) { arrows.insert(arrows.end(), a.begin(), a.end()); open = false; continue; }
        raw.push_back(mark ? trimmed(s.substr(2)) : s); in.push_back(parts.size() - 1); open = true;
    }
    std::vector<Json> fresh; std::set<std::string> grown; std::map<std::string, std::string> by;  // names of all cards, the first one of a name
    const auto known = [&](const std::string& name) { by.emplace(as_one(name), ""); return by[as_one(name)]; }; for (auto& n : c.nodes.a) if (n.str("type") != "group") { auto& x = by[as_one(name_of(n))]; if (x.empty()) x = n.str("id"); } for (auto& n : c.nodes.a) if (n.str("type") == "group") { auto& x = by[as_one(name_of(n))]; if (x.empty()) x = n.str("id"); }
    const auto make = [&](const std::string& s, size_t part) { Json n = card(c, s, find); const std::string id = n.str("id"); for (const std::string& k : {as_one(name_of(n)), as_one(first_line(s))}) { auto& x = by[k]; if (x.empty()) x = id; } parts[part].cards.push_back(id); fresh.push_back(n); return id; };
    for (size_t i = 0; i < raw.size(); i++) { if ((raw[i].starts_with("[[") || !trimmed(was).empty()) && !known(raw[i]).empty() && raw[i].find('\n') == raw[i].npos) continue; make(raw[i], in[i]); }  // it is there
    // A group is a name for an arrow, too, and so are the first words of a card.
    for (auto& p : parts) if (!p.label.empty()) { auto& x = by[as_one(p.label)]; const Json* n = x.empty() ? nullptr : c.node(x); if (n && n->str("type") == "group") p.id = x; else { p.id = c.id(); if (x.empty()) x = p.id; } }
    const auto meant = [&](const std::string& name) { std::string s = name; if (s.starts_with("[[") && s.ends_with("]]")) { const size_t bar = s.find('|'); if (bar != s.npos) s = s.substr(0, bar) + "]]"; } if (const std::string id = known(s); !id.empty()) return id; const std::string f = as_one(s); std::string one; for (auto& [k, id] : by) if (!id.empty() && k.starts_with(f)) { if (!one.empty() && one != id) { one.clear(); break; } one = id; } return one.empty() ? make(name, 0) : one; };
    std::vector<std::pair<std::string, std::string>> ways; std::vector<Json> drawn;
    for (auto& a : arrows) {
        const std::string from = meant(a.from), to = meant(a.to); const bool there = std::any_of(c.edges.a.begin(), c.edges.a.end(), [&](auto& e) { return e.str("fromNode") == from && e.str("toNode") == to && e.str("label") == a.label; }); if (there) continue;
        Json e = Json::object({{"id", c.id()}, {"fromNode", from}, {"toNode", to}}); if (a.both) e.set("fromEnd", "arrow"); if (a.none) e.set("toEnd", "none"); if (!a.label.empty()) e.set("label", a.label); drawn.push_back(e); ways.push_back({from, to});
    }
    if (fresh.empty() && drawn.empty() && std::none_of(parts.begin(), parts.end(), [&](auto& p) { return !p.label.empty() && !c.node(p.id); })) say("Nothing would be different: all of this is in the canvas already.");
    double left = 0, down = 0; bool any = false; for (auto& n : c.nodes.a) { const Box b = box(n); left = any ? std::min(left, b.x) : b.x; down = any ? std::max(down, b.y + b.h) : b.y + b.h; any = true; } if (any) down += 2 * kGap;
    const auto pick = [&](const std::vector<std::string>& l) { std::vector<Json*> r; for (auto& id : l) for (auto& n : fresh) if (n.str("id") == id) r.push_back(&n); return r; };
    double x = left, y = down, row = 0; int beside = 0; std::vector<Json> groups;
    for (auto& p : parts) {
        const auto l = pick(p.cards); const Json* old = p.id.empty() ? nullptr : c.node(p.id); if (l.empty() && (p.label.empty() || old)) continue; const Box room = arrange(l, ways); Json* g = const_cast<Json*>(old);
        if (g) {  // below what is in it; the group grows, and what lay below it on the canvas makes room
            Box b = box(*g); double low = b.y + kInside; for (auto& n : c.nodes.a) if (&n != g && inside(box(n), b)) low = std::max(low, box(n).y + box(n).h + kGap / 2); const double end = low + room.h + kInside, more = std::max(0.0, end - b.y - b.h), was_end = b.y + b.h, side = b.x + b.w, wider = std::max(0.0, room.w + 2 * kInside - b.w);
            if (more > 0) for (auto& n : c.nodes.a) if (&n != g && box(n).y >= was_end) { Box q = box(n); q.y += more; place(n, q); } if (more > 0) y += more;
            if (wider > 0) for (auto& n : c.nodes.a) if (&n != g && box(n).x >= side) { Box q = box(n); q.x += wider; place(n, q); }
            for (Json* n : l) { Box q = box(*n); q.x += b.x + kInside; q.y += low; place(*n, q); } b.h += more; b.w = std::max(b.w, room.w + 2 * kInside); place(*g, b); continue;
        }
        const double pad = p.label.empty() ? 0 : kInside; for (Json* n : l) { Box q = box(*n); q.x += x + pad; q.y += y + pad; place(*n, q); }
        const double w = std::max(room.w, p.label.empty() ? 0.0 : (double)kWide) + 2 * pad, h = std::max(room.h, p.label.empty() ? 0.0 : 60.0) + 2 * pad; if (!p.label.empty()) { Json n = Json::object({{"id", p.id}, {"type", "group"}, {"label", p.label}}); place(n, {x, y, w, h}); groups.push_back(n); }
        row = std::max(row, h); x += w + 2 * kGap; if (++beside == 3) { beside = 0; x = left; y += row + 2 * kGap; row = 0; }
    }
    c.nodes.a.insert(c.nodes.a.begin(), groups.begin(), groups.end()); c.nodes.a.insert(c.nodes.a.end(), fresh.begin(), fresh.end()); for (auto& e : drawn) { join(c, e); c.edges.a.push_back(e); } check_canvas(c); return c.dump();
}

std::string canvas_replace(const std::string& was, const std::string& old_text, const std::string& new_text) {
    Canvas c(was); std::string old = trimmed(old_text); if (old.starts_with("- ") || old.starts_with("# ")) old = trimmed(old.substr(2)); if (old.empty()) say("Say which words of the canvas are to be replaced."); std::string to = trimmed(new_text); if (to.starts_with("- ") || to.starts_with("# ")) to = trimmed(to.substr(2));
    if (std::vector<Arrow> a; arrows_of(old, a) && a.size() == 1) {  // an arrow by its two ends
        const auto fits = [&](const std::string& id, const std::string& name) { const Json* n = c.node(id); return n && as_one(name_of(*n)) == as_one(name); }; std::vector<size_t> l; for (size_t i = 0; i < c.edges.a.size(); i++) if (fits(c.edges.a[i].str("fromNode"), a[0].from) && fits(c.edges.a[i].str("toNode"), a[0].to)) l.push_back(i);
        if (l.size() == 1) { std::vector<Arrow> b; if (to.empty()) c.edges.a.erase(c.edges.a.begin() + (long)l[0]); else if (Json& e = c.edges.a[l[0]]; arrows_of(to, b) && b.size() == 1 && as_one(b[0].from) == as_one(a[0].from) && as_one(b[0].to) == as_one(a[0].to)) e.set("label", b[0].label); else say("Take this arrow out with an empty text, and add the new one with append."); return c.dump(); }
    }
    struct Hit { Json* x; const char* key; }; std::vector<Hit> whole, some; for (Json* l : {&c.nodes, &c.edges}) for (auto& x : l->a) for (const char* k : {"text", "label", "url", "file"}) if (const std::string s = x.str(k); !s.empty()) { if (as_one(s) == as_one(old) || (k[0] == 'f' && as_one(name_of(x)) == as_one(old))) whole.push_back({&x, k}); else if (s.find(old) != s.npos) some.push_back({&x, k}); }
    const auto& l = whole.empty() ? some : whole; if (l.empty()) { std::string all; int n = 0; for (auto& x : c.nodes.a) if (n++ < 12) all += (all.empty() ? "" : ", ") + cut(name_of(x), 60); say("There is no card with these words in the canvas. Its cards are: " + all + "."); }
    if (l.size() > 1) say("These words stand in " + std::to_string(l.size()) + " places of the canvas. Give the whole text of the right card.");
    Json& x = *l[0].x; const std::string k = l[0].key; std::string s = x.str(k); if (whole.empty()) s.replace(s.find(old), old.size(), to); else { if (k == "file" && !to.empty()) say("A card shows a note: take it out with an empty text, and add the other one with append."); s = to; }
    if (trimmed(s).empty() && (x.find("fromNode") || x.str("type") == "group") && k == "label") { if (x.find("fromNode")) std::erase_if(x.o, [](auto& e) { return e.first == "label"; }); else { const std::string id = x.str("id"); std::erase_if(c.nodes.a, [&](auto& n) { return n.str("id") == id; }); std::erase_if(c.edges.a, [&](auto& e) { return e.str("fromNode") == id || e.str("toNode") == id; }); } }
    else if (trimmed(s).empty()) { const std::string id = x.str("id"); std::erase_if(c.nodes.a, [&](auto& n) { return n.str("id") == id; }); std::erase_if(c.edges.a, [&](auto& e) { return e.str("fromNode") == id || e.str("toNode") == id; }); }
    else { x.set(k, s); if (k == "text") { Box b = box(x); b.h = std::max(b.h, b.w >= kWide ? height(s) : b.h); place(x, b); } }
    check_canvas(c); return c.dump();
}

bool canvas_only_adds(const std::string& was, const std::string& now) {
    try {
        Canvas a(was), b(now); std::map<std::string, const Json*> by; for (const Json* l : {&b.nodes, &b.edges}) for (auto& x : l->a) by[x.str("id")] = &x;
        for (const Json* l : {&a.nodes, &a.edges}) for (auto& x : l->a) { const auto i = by.find(x.str("id")); if (i == by.end()) return false; for (auto& [k, v] : x.o) { const Json* w = i->second->find(k); if (!w) return false; if (k != "x" && k != "y" && !(x.str("type") == "group" && (k == "width" || k == "height")) && w->dump() != v.dump()) return false; } if (box(*i->second).w < box(x).w || box(*i->second).h < box(x).h) return false; }
        for (auto& [k, v] : a.all.o) if (k != "nodes" && k != "edges") { const Json* w = b.all.find(k); if (!w || w->dump() != v.dump()) return false; }
        return true;
    } catch (const std::exception&) { return false; }
}

std::string canvas_lines(const std::string& json) {
    Canvas c(json); std::string r; std::set<std::string> done; const auto line = [&](const Json& n) { const std::string t = n.str("type"); std::string s = t == "file" ? "[[" + n.str("file") + n.str("subpath") + "]]" : t == "link" ? n.str("url") : n.str("text"), x; for (auto& l : lines(s)) x += (x.empty() ? "- " : "\n  ") + l; done.insert(n.str("id")); return x + "\n"; };
    std::string in; for (auto& g : c.nodes.a) if (g.str("type") == "group") { in += "# " + g.str("label") + "\n"; for (auto& n : c.nodes.a) if (n.str("type") != "group" && !done.count(n.str("id")) && inside(box(n), box(g))) in += line(n); }
    for (auto& n : c.nodes.a) if (n.str("type") != "group" && !done.count(n.str("id"))) r += line(n);
    r += in; for (auto& e : c.edges.a) { const Json *a = c.node(e.str("fromNode")), *b = c.node(e.str("toNode")); if (a && b) r += name_of(*a) + (e.str("toEnd") == "none" ? " -- " : e.str("fromEnd") == "arrow" ? " <-> " : " -> ") + name_of(*b) + (e.str("label").empty() ? "" : ": " + e.str("label")) + "\n"; }
    return r;
}

// --- Bases
namespace {
std::string quoted(const std::string& s) { std::string r = "\""; for (char c : s) { if (c == '"' || c == '\\') r += '\\'; if (c != '\n') r += c; } return r + "\""; }  // text of an expression
std::string scalar(const std::string& s) {  // of YAML
    static const std::regex plain(R"([A-Za-z_\x80-\xFF][A-Za-z0-9_./()\x80-\xFF -]*[A-Za-z0-9_)\x80-\xFF]|[A-Za-z_])"); static const std::set<std::string> other{"true", "false", "null", "yes", "no", "on", "off", "y", "n"};
    if (std::regex_match(s, plain) && !other.count(lower(s))) return s; std::string r = "'"; for (char c : s) { if (c == '\'') r += '\''; r += c; } return r + "'";
}
const std::set<std::string> kFileParts{"name", "basename", "path", "folder", "ext", "size", "ctime", "mtime", "tags", "links", "backlinks", "embeds", "file", "properties"};
const std::set<std::string> kKnown{"date", "duration", "file", "html", "if", "image", "icon", "link", "list", "max", "min", "now", "number", "today", "random", "escapeHTML", "isTruthy", "isType", "toString", "format", "time", "relative", "isEmpty", "contains", "containsAll", "containsAny", "endsWith", "startsWith", "lower",
    "replace", "repeat", "reverse", "slice", "split", "title", "trim", "abs", "ceil", "floor", "round", "toFixed", "filter", "flat", "join", "map", "reduce", "sort", "unique", "asFile", "linksTo", "asLink", "hasLink", "hasProperty", "hasTag", "inFolder", "keys", "values", "matches", "mean", "sum"};
bool in_name(unsigned char c) { return std::isalnum(c) || c == '_' || c >= 128; }
std::string joined_quotes(std::string s) { for (const char* x : {"“", "”", "「", "」"}) for (size_t p; (p = s.find(x)) != s.npos;) s.replace(p, std::strlen(x), "\""); return s; }
// An expression as Obsidian reads it: names with other letters than English ones in note["..."], days in date("..."), = and "and" as signs.
std::string expression(const std::string& typed) {
    if (typed.size() > 1000) say("This condition is too long.");
    static const std::regex outside(R"(\b(contains|containsAny|containsAll|startsWith|endsWith)\(\s*([A-Za-z_\x80-\xFF][\w.\x80-\xFF]*)\s*,\s*)"), empty(R"(\bisEmpty\(\s*([A-Za-z_\x80-\xFF][\w.\x80-\xFF]*)\s*\))"), tagged(R"(\bfile\.tags\.contains(Any)?\()"), tag(R"re((hasTag|contains|containsAny)\(\s*["']?#([\w/\x80-\xFF-]+)["']?)re");
    std::string s = std::regex_replace(std::regex_replace(joined_quotes(trimmed(typed)), outside, "$2.$1("), empty, "$1.isEmpty()"); s = std::regex_replace(std::regex_replace(s, tag, "$1(\"$2\""), tagged, "file.hasTag("); std::string r; int deep = 0;
    if (s.find('#') < s.find('"')) say("In \"" + cut(typed, 120) + "\" write a tag as file.hasTag(\"name\").");
    for (size_t i = 0; i < s.size();) {
        const char c = s[i];
        if (c == '"' || c == '\'') { const size_t e = s.find(c, i + 1); if (e == s.npos) say("In \"" + cut(typed, 120) + "\" a quotation mark is not closed."); r += quoted(s.substr(i + 1, e - i - 1)); i = e + 1; continue; }
        if (std::isdigit((unsigned char)c) && (r.empty() || !in_name((unsigned char)r.back()))) { static const std::regex day(R"(^\d{4}-\d\d-\d\d( \d\d:\d\d(:\d\d)?)?)"); std::smatch m; const std::string rest = s.substr(i, 20); if (std::regex_search(rest, m, day)) { r += "date(\"" + m.str() + "\")"; i += m.str().size(); continue; } while (i < s.size() && (std::isdigit((unsigned char)s[i]) || s[i] == '.')) r += s[i++]; continue; }
        if (in_name((unsigned char)c)) {
            size_t e = i; while (e < s.size() && in_name((unsigned char)s[e])) e++; std::string w = s.substr(i, e - i); const bool part = !r.empty() && r.back() == '.', call = e < s.size() && s[e] == '('; i = e; const std::string l = lower(w);
            if (call) { if (!kKnown.count(w)) { const auto f = std::find_if(kKnown.begin(), kKnown.end(), [&](auto& x) { return lower(x) == l; }); if (f == kKnown.end()) say("A base has no function " + cut(w, 40) + "(). Use for example contains, startsWith, isEmpty, hasTag, inFolder, today."); w = *f; } r += w; continue; }
            if (!part && (l == "and" || l == "or" || l == "not")) { if (l == "not") while (i < s.size() && s[i] == ' ') i++; r += l == "and" ? "&&" : l == "or" ? "||" : "!"; continue; }
            if (!part && (l == "today" || l == "now")) { r += l + "()"; continue; }
            if (std::any_of(w.begin(), w.end(), [](unsigned char x) { return x >= 128; })) { if (part) { r.pop_back(); r += "[" + quoted(w) + "]"; } else r += "note[" + quoted(w) + "]"; } else r += w;
            continue;
        }
        if (c == '=' ) { const bool two = i + 1 < s.size() && s[i + 1] == '=', after = !r.empty() && std::strchr("!<>", r.back()); if (after) r += '='; else r += "=="; i += two ? 2 : 1; if (i < s.size() && s[i] == '=') i++; continue; }
        if (c == ',' && !deep) say("In \"" + cut(typed, 120) + "\" there is a comma too many. Join conditions with and, or."); if (c == '(' || c == '[') deep++; if (c == ')' || c == ']') deep--; if (deep < 0) break; r += c; i++;
    }
    if (deep) say("In \"" + cut(typed, 120) + "\" the brackets do not fit."); if (r.find("==") == r.npos && r.empty()) say("Say the condition, like: status != \"done\"."); return r;
}
std::string property_named(const std::string& typed) {  // of a column
    std::string s = trimmed(typed, " \t\"'`"); const std::string l = lower(s); static const std::map<std::string, std::string> also{{"name", "file.name"}, {"title", "file.name"}, {"file", "file.name"}, {"名前", "file.name"}, {"ファイル名", "file.name"}, {"ノート", "file.name"}, {"ノート名", "file.name"}, {"タイトル", "file.name"}, {"folder", "file.folder"}, {"フォルダ", "file.folder"}, {"modified", "file.mtime"}, {"mtime", "file.mtime"}, {"更新日", "file.mtime"}, {"更新日時", "file.mtime"}, {"created", "file.ctime"}, {"作成日", "file.ctime"}, {"作成日時", "file.ctime"}, {"タグ", "file.tags"}};
    if (const auto i = also.find(l); i != also.end()) return i->second; if (l.starts_with("file.") && !kFileParts.count(l.substr(5))) say("A base has no " + s + ". Use file.name, file.folder, file.mtime, file.ctime, file.size or file.tags, or the name of a property."); if (l.starts_with("file.")) return l; return s;
}
struct View { std::string type = "table", name, image, group, group_way; int limit = 0; Strings order, where; std::vector<std::pair<std::string, std::string>> sort; };
std::pair<std::string, std::string> with_way(std::string s) { std::string way = "ASC"; s = trimmed(s); const std::string l = lower(s); for (auto [x, w] : {std::pair{" desc", "DESC"}, {" descending", "DESC"}, {" asc", "ASC"}, {" ascending", "ASC"}, {" 降順", "DESC"}, {" 昇順", "ASC"}, {"の新しい順", "DESC"}, {" 新しい順", "DESC"}}) if (l.ends_with(x)) { way = w; s = trimmed(s.substr(0, s.size() - std::strlen(x))); break; } if (s.starts_with("-")) { way = "DESC"; s = s.substr(1); } return {property_named(s), way}; }
std::string any_of(const Strings& l) { std::string r; for (auto& x : l) r += (r.empty() ? "" : " || ") + x; return r; }
std::string written(const std::vector<View>& views) {
    std::string r; for (auto& v : views) {
        r += "  - type: " + v.type + "\n    name: " + scalar(v.name) + "\n"; if (!v.where.empty()) { r += "    filters:\n      and:\n"; for (auto& x : v.where) r += "        - " + scalar(x) + "\n"; }
        if (!v.group.empty()) r += "    groupBy:\n      property: " + scalar(v.group) + "\n      direction: " + v.group_way + "\n"; r += "    order:\n"; for (auto& x : v.order) r += "      - " + scalar(x) + "\n";
        if (!v.sort.empty()) { r += "    sort:\n"; for (auto& [p, w] : v.sort) r += "      - property: " + scalar(p) + "\n        direction: " + w + "\n"; } if (!v.image.empty()) r += "    image: " + scalar(v.image) + "\n"; if (v.limit) r += "    limit: " + std::to_string(v.limit) + "\n";
    }
    return r;
}
// YAML of the model: its conditions and directions as Obsidian reads them.
std::string with_right_words(const std::string& yaml) {
    std::string r; size_t in = std::string::npos; for (const std::string& l : lines(yaml)) {
        const size_t at = std::min(l.find_first_not_of(" -"), l.size()), first = std::min(l.find_first_not_of(' '), l.size()); std::string s = trimmed(l.substr(at)), out = l; if (s.empty()) { r += l + "\n"; continue; }
        if (in != std::string::npos && first <= in && !(first == in && l[first] == '-')) in = std::string::npos; const bool begins = s.starts_with("filters:"); if (begins) in = first;
        if (in != std::string::npos) {
            std::string v = begins ? trimmed(s.substr(8)) : s; if (!v.empty() && v != "and:" && v != "or:" && v != "not:" && (begins || l.find("- ") < at)) { std::string x = v; if (x.size() > 1 && (x[0] == '"' || x[0] == '\'') && x.back() == x[0]) { const char q = x[0]; std::string y; for (size_t i = 1; i + 1 < x.size(); i++) { if ((q == '"' && x[i] == '\\') || (q == '\'' && x[i] == q)) i++; y += x[i]; } x = y; } if (const std::string e = expression(x); e != x) out = l.substr(0, at) + (begins ? "filters: " : "") + scalar(e); }
        } else if (s.starts_with("direction:")) out = l.substr(0, at) + "direction: " + (lower(s).find("desc") != s.npos ? "DESC" : "ASC");
        r += out + "\n";
    }
    r.pop_back(); return r;
}
const std::set<std::string> kTop{"filters", "formulas", "properties", "summaries", "views"};
const char* const kBaseHelp = "Write lines like: folder: Work / tag: project / where: status != \"done\" / columns: file.name, status, due / sort: due desc / view: table";
}  // namespace

void check_base(const std::string& yaml) {
    const auto fail = [](size_t n, const std::string& s) { say("This is no valid base, line " + std::to_string(n) + ": " + s + ". " + kBaseHelp); }; bool views = false, in_views = false; size_t n = 0, last = 0; int types = 0; std::set<std::string> top;
    for (const std::string& l : lines(yaml)) {
        n++; if (trimmed(l).empty() || trimmed(l)[0] == '#') continue; if (l.find('\t') != l.npos) fail(n, "there is a tab"); const size_t in = l.find_first_not_of(' '); std::string s = l.substr(in); if (in > last + 6) fail(n, "it is indented too far"); last = in;
        if (!in && !s.starts_with("- ")) { const std::string k = s.substr(0, s.find(':')); if (!kTop.count(k)) fail(n, "there is no \"" + cut(k, 40) + "\""); if (!top.insert(k).second) fail(n, k + " stands there twice"); in_views = k == "views"; views = views || in_views; }
        while (s.starts_with("- ")) s = trimmed(s.substr(2)); if (in_views && s.starts_with("type:")) types++;
        size_t k = std::string::npos; if (s[0] != '"' && s[0] != '\'') { k = s.ends_with(":") ? s.size() - 1 : s.find(": "); } else { const size_t e = s.find(s[0], 1); if (e != s.npos && e + 1 < s.size() && s[e + 1] == ':') k = e + 1; }
        const std::string v = trimmed(k == s.npos ? s : s.substr(k + 1)); if (v.empty()) continue; if (k == s.npos && l[in] != '-') fail(n, "it is neither \"name: value\" nor \"- value\"");
        if (v[0] == '"' || v[0] == '\'') { size_t e = 1; for (; e < v.size(); e++) { if (v[0] == '"' && v[e] == '\\') e++; else if (v[e] == v[0]) { if (v[0] == '\'' && e + 1 < v.size() && v[e + 1] == '\'') e++; else break; } } if (e + 1 != v.size()) fail(n, "the quotation marks do not fit"); }
        else if (std::strchr("!&*%@`|>{}", v[0]) || v.find(": ") != v.npos || v.find(" #") != v.npos || (v[0] == '[' && v.back() != ']')) fail(n, "put the value into quotation marks");
    }
    if (!views || !types) fail(n, "it needs views, each with a type");
}

std::string base_with(const std::string& was, const std::string& given) {
    if (given.size() > 20000) say("This is too long for a base."); std::string text = trimmed(given, "\r\n"); std::erase(text, '\r'); if (trimmed(text).starts_with("```")) { text = trimmed(text); text = text.find('\n') == text.npos ? "" : text.substr(text.find('\n') + 1); text = trimmed(text.substr(0, text.rfind("```")), "\r\n"); } if (trimmed(text).empty()) say(std::string("Say what the base is to show. ") + kBaseHelp + ".");
    if (std::regex_search("\n" + text, std::regex(R"(\n(views|filters|formulas|properties):[ ]*(\n|$))"))) { if (!trimmed(was).empty()) say(std::string("Give only the lines of the new view. ") + kBaseHelp + "."); text = with_right_words(text); check_base(text); return text + "\n"; }
    Strings global, formulas; std::vector<View> views{{}}; bool begun = false; const bool add = !trimmed(was).empty();
    for (const std::string& l : lines(text)) {
        std::string s = trimmed(l); if (s.starts_with("- ")) s = trimmed(s.substr(2)); if (s.empty()) continue; size_t p = s.find(':'), wide = s.find("："); size_t skip = 1; if (wide != s.npos && (p == s.npos || wide < p)) { p = wide; skip = 3; } if (p == s.npos) say("\"" + cut(s, 60) + "\" is no line of a base. " + kBaseHelp + ".");
        const std::string k = lower(trimmed(s.substr(0, p))), v = trimmed(s.substr(p + skip)); if (v.empty()) continue; View& now = views.back(); Strings& where = begun || add ? now.where : global; const Strings l2 = split(v, {",", "、", "，"});
        if (k == "folder" || k == "from" || k == "tag" || k == "tags") { Strings any; const bool f = k[0] == 'f' && !v.starts_with("#"); for (auto& x : l2) any.push_back(f ? "file.inFolder(" + quoted(trimmed(x, " /\"'")) + ")" : "file.hasTag(" + quoted(trimmed(x, " #\"'")) + ")"); if (v != "/") where.push_back(any_of(any)); }
        else if (k == "where" || k == "filter" || k == "filters") where.push_back(expression(v));
        else if (k == "columns" || k == "order" || k == "show") for (auto& x : l2) { const std::string c = property_named(x); if (std::find(now.order.begin(), now.order.end(), c) == now.order.end()) now.order.push_back(c); }
        else if (k == "sort") for (auto& x : l2) now.sort.push_back(with_way(x));
        else if (k == "group") std::tie(now.group, now.group_way) = with_way(v);
        else if (k == "image") now.image = property_named(v);
        else if (k == "limit") now.limit = std::max(0, std::atoi(v.c_str()));
        else if (k == "formula" || k == "formulas") { const size_t e = v.find('='); if (e == v.npos || !e) say("A formula is written like: formula: days = (due - today()).days"); const std::string fn = trimmed(v.substr(0, e)); if (fn.empty() || fn.find_first_of(":#,'\"[]{}\\`") != fn.npos) say("The name of a formula is a plain word, like: formula: days = (due - today()).days"); formulas.push_back(scalar(fn) + ": " + scalar(expression(v.substr(e + 1)))); }
        else if (k == "name") now.name = v;
        else if (k == "view" || k == "type") {
            const std::string t = lower(split(v, {",", " ", "、", "|"})[0]); const std::string kind = t == "table" || t == "テーブル" || t == "表" ? "table" : t == "cards" || t == "card" || t == "カード" || t == "gallery" ? "cards" : t == "list" || t == "リスト" ? "list" : ""; if (kind.empty()) say("There is no view " + cut(t, 30) + ". The views are table, cards and list.");
            if (begun) views.push_back({}); begun = true; views.back().type = kind; if (const std::string rest = trimmed(v.substr(std::min(v.size(), t.size())), " ,|、"); !rest.empty()) views.back().name = rest;
        } else say("A base has no line \"" + cut(k, 40) + "\". " + kBaseHelp + ".");
    }
    if (add && !formulas.empty()) say("Formulas can only be written when the base is made. Add the view without them.");
    std::set<std::string> names; if (add) for (auto& l : lines(was)) if (const std::string s = trimmed(l, " -"); s.starts_with("name:")) names.insert(trimmed(s.substr(5), " \"'"));
    for (auto& v : views) { if (v.order.empty()) { v.order = views[0].order; if (v.order.empty()) v.order = {"file.name"}; } if (v.name.empty()) v.name = v.type == "table" ? "Table" : v.type == "cards" ? "Cards" : "List"; const std::string n = v.name; for (int i = 2; !names.insert(v.name).second; i++) v.name = n + " " + std::to_string(i); }
    std::string r; if (add) { const Strings l = lines(trimmed(was, "\r\n")); size_t at = l.size(), end = l.size(); for (size_t i = 0; i < l.size(); i++) if (l[i].starts_with("views:")) at = i; else if (at < i && end == l.size() && !l[i].empty() && l[i][0] != ' ' && l[i][0] != '-' && l[i][0] != '#') end = i; if (at == l.size()) say("The base has no views. Tell the user.");
        const bool flat = at + 1 < l.size() && l[at + 1].starts_with("- "); std::string more = written(views); if (flat) { std::string x; for (auto& y : lines(trimmed(more, "\n"))) x += (y.size() > 2 ? y.substr(2) : y) + "\n"; more = x; } for (size_t i = 0; i < end; i++) r += l[i] + "\n"; r += more; for (size_t i = end; i < l.size(); i++) r += l[i] + "\n"; }
    else { if (!global.empty()) { r += "filters:\n  and:\n"; for (auto& x : global) r += "    - " + scalar(x) + "\n"; } if (!formulas.empty()) { r += "formulas:\n"; for (auto& x : formulas) r += "  " + x + "\n"; } r += "views:\n" + written(views); }
    check_base(r); return r;
}

// --- What would be loaded from the web
bool is_canvas(const std::string& text) {
    if (trimmed(text).starts_with("{")) return text.find("\"nodes\"") != text.npos; bool any = false; for (auto& l : lines(text)) { const std::string s = trimmed(l); std::vector<Arrow> a; if (s.empty()) continue; any = true; if (!s.starts_with("- ") && !s.starts_with("# ") && !arrows_of(s, a)) return false; } return any;
}
bool is_base(const std::string& text) { try { base_with("", text); return true; } catch (const std::exception&) { return false; } }
std::string page_without_web(const std::string& path, const std::string& text, const std::string& words) {
    if (of_base(path)) { if (text.size() > 20000) say("This is too long for a base."); if (std::regex_search(text, std::regex(R"((image|html)\s*\(\s*["'][^"']*//)", std::regex::icase))) say("A base must not load a picture from the web."); return text; }
    const auto named = [&](const std::string& u) { return words.find(u) != words.npos; };
    if (trimmed(text).starts_with("{")) { Json j; try { j = Json::parse(text); } catch (const std::exception&) { return text; } if (Json* l = const_cast<Json*>(j.find("nodes"))) for (auto& n : l->a) if (const std::string u = n.str("url"); !u.empty() && !named(u)) { n.set("type", "text"); n.set("text", u); std::erase_if(n.o, [](auto& x) { return x.first == "url"; }); } return j.dump(); }
    std::string r; for (auto& l : lines(text)) { const std::string s = trimmed(l, " \t-*"); r += (is_web(s) && !named(s) ? "- [" + s + "](" + s + ")" : l) + "\n"; } r.pop_back(); return r;
}
size_t page_fetches(const std::string& path, const std::string& page) {
    if (!of_canvas(path)) { size_t n = 0; const std::string s = lower(page); for (const char* x : {"image(\"http", "image('http", "html("}) for (size_t p = 0; (p = s.find(x, p)) != s.npos; p++) n++; return n; }
    size_t n = 0; try { const Json j = Json::parse(page); if (const Json* l = j.find("nodes")) for (auto& x : l->a) { n += x.str("type") == "link"; const std::string s = lower(x.str("text")); for (const char* y : {"](http", "<img", "<iframe"}) for (size_t p = 0; (p = s.find(y, p)) != s.npos; p++) n += y[0] == '<' || (s.rfind("![", p) != s.npos && s.find(']', s.rfind("![", p)) == p); } } catch (const std::exception&) {} return n;
}

// --- Markdown
namespace {
std::string outside_ticks(const std::string& s, const std::function<std::string(const std::string&)>& f) {  // for each part that is not `code`
    std::string r; for (size_t i = 0; i < s.size();) { const size_t a = std::min(s.find('`', i), s.size()); r += f(s.substr(i, a - i)); if (a == s.size()) break; size_t n = 0; while (a + n < s.size() && s[a + n] == '`') n++; const size_t e = s.find(std::string(n, '`'), a + n); if (e == s.npos) { r += s.substr(a); break; } r += s.substr(a, e + n - a); i = e + n; } return r;
}
std::string math(const std::string& s) {
    std::string r; for (size_t i = 0; i < s.size();) {
        const bool in = s.compare(i, 2, "\\(") == 0, block = s.compare(i, 2, "\\[") == 0; if ((in || block) && (!i || s[i - 1] != '\\')) { const size_t e = s.find(in ? "\\)" : "\\]", i + 2); if (e != s.npos) { const std::string x = trimmed(s.substr(i + 2, e - i - 2)); if (!x.empty() && (x.size() <= 3 || x.find_first_of("\\^_=+<>") != x.npos) && (block || x.find('\n') == x.npos)) { r += (in ? "$" : "$$") + x + (in ? "$" : "$$"); i = e + 2; continue; } } }
        r += s[i++];
    }
    return r;
}
std::string drawing(const std::string& l) {
    if (l.size() > 1000) return l;  // A[words (more)] is not read by mermaid, A["words (more)"] is
    static const std::regex words(R"(([\w\x80-\xFF])\[([^\[\]"(/\\][^\[\]"]*[()][^\[\]"]*)\])"); return std::regex_replace(l, words, "$1[\"$2\"]");
}
}  // namespace
std::string mended(const std::string& text, const std::string& there) {
    // Blocks of math can go over several lines: they are looked for in what stands between two code blocks.
    std::string r, part; std::string fence; bool flow = false; const auto flush = [&] { r += outside_ticks(part, math); part.clear(); }; const Strings all = lines(text);
    for (size_t i = 0; i < all.size(); i++) {
        const std::string &l = all[i], s = trimmed(l, " \t>"), end = i + 1 < all.size() ? "\n" : ""; const size_t n = std::min(s.find_first_not_of(s.empty() ? ' ' : s[0]), s.size());
        if (fence.empty() && n >= 3 && (s[0] == '`' || s[0] == '~') && s.find('`', n) == s.npos) { flush(); fence = s.substr(0, n); flow = false; r += l + end; if (lower(trimmed(s.substr(n))) == "mermaid") { size_t k = i + 1; while (k < all.size() && trimmed(all[k]).empty()) k++; flow = k < all.size() && (trimmed(all[k]).starts_with("graph") || trimmed(all[k]).starts_with("flowchart")); } continue; }
        if (!fence.empty()) { if (n >= fence.size() && n == s.size() && s[0] == fence[0]) fence.clear(); r += (flow ? drawing(l) : l) + end; continue; }
        part += l + end;
    }
    flush(); if (!fence.empty()) r += (r.ends_with("\n") ? "" : "\n") + fence;
    // Callouts and footnotes, line by line and not in code.
    static const std::regex head(R"(^\s{0,3}(>\s*)?\[!\s*([A-Za-z\x80-\xFF][\w\x80-\xFF-]*)\s*\]([+-]?)(.*)$)"), mark(R"(\[\^([^\]\s]+)\])"), note(R"(^\s{0,3}\[\^([^\]\s]+)\]:)"); std::set<std::string> said, taken; bool code = false; const Strings now = lines(r);
    const auto look = [&](const Strings& l, std::set<std::string>& to) { bool c = false; std::smatch m; for (auto& x : l) { if (trimmed(x, " \t>").starts_with("```")) c = !c; if (!c && std::regex_search(x, m, note)) to.insert(m[1]); } }; look(now, said); look(lines(there), taken);
    std::map<std::string, std::string> name; { int next = 1; for (auto& x : said) if (taken.count(x)) { std::string y; do y = std::to_string(next++); while (taken.count(y) || said.count(y)); name[x] = y; said.count(y); taken.insert(y); } }
    std::string out; bool callout = false; for (size_t i = 0; i < now.size(); i++) {
        std::string l = now[i]; std::smatch m; const std::string s = trimmed(l); if (trimmed(l, " \t>").starts_with("```")) { if (callout && !s.starts_with(">")) l = "> " + l; code = !code; }
        else if (!code) {
            if (const size_t sign = l.find("[!"); sign < 8 && l.size() <= 1000 && std::regex_match(l, m, head) && (m[1].matched || !callout)) { 
                static const std::map<std::string, const char*> kinds{{"注意", "warning"}, {"警告", "warning"}, {"危険", "danger"}, {"ヒント", "tip"}, {"コツ", "tip"}, {"重要", "important"}, {"情報", "info"}, {"メモ", "note"}, {"ノート", "note"}, {"補足", "note"}, {"要約", "summary"}, {"まとめ", "summary"}, {"質問", "question"}, {"例", "example"}, {"引用", "quote"}, {"成功", "success"}, {"失敗", "failure"}, {"やること", "todo"}};
                const auto k = kinds.find(m[2]); std::string title = trimmed(m[4]); if (k != kinds.end() && title.empty()) title = m[2]; l = "> [!" + (k == kinds.end() ? m[2].str() : k->second) + "]" + m[3].str() + (title.empty() ? "" : " " + title); callout = true; }
            else if (s.empty()) callout = false; else if (callout && !s.starts_with(">")) { if (s[0] == '#') callout = false; else l = "> " + l; }
            l = outside_ticks(l, [&](const std::string& x) { std::string y; size_t at = 0; for (std::sregex_iterator k(x.begin(), x.end(), mark), end; k != end; ++k) { y.append(x, at, size_t(k->position()) - at); at = size_t(k->position()) + k->str().size(); const std::string id = (*k)[1]; if (said.count(id)) y += "[^" + (name.count(id) ? name[id] : id) + "]"; else if (taken.count(id)) y += k->str(); } return y + x.substr(at); });
        } else if (callout && !s.starts_with(">")) l = "> " + l;
        out += l + (i + 1 < now.size() ? "\n" : "");
    }
    return out;
}

}  // namespace mk
