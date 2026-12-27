#include "vault_map.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>

#include "notes.h"
#include "platform.h"
#include "vault.h"

namespace mk {
namespace {
using Strings = std::vector<std::string>;
const std::string kBegin = "%% 目次 ", kFolder = "フォルダ: ", kTag = "タグ: ", kOurs = " ・ ここから「目次ここまで」の間は modelkaizo が書き換えます %%", kEnd = "%% 目次ここまで %%";
const char* const kBroken = "One of the two marks around the overview in this note is missing. Tell the user to take the other one out, too; then a new overview can be made.";

std::string trimmed(const std::string& s) { const size_t a = s.find_first_not_of(" \t\r\n"); return a == s.npos ? "" : s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1); }
Strings lines_of(const std::string& s) { Strings l; std::istringstream in(s); for (std::string x; std::getline(in, x);) { if (x.ends_with("\r")) x.pop_back(); l.push_back(x); } return l; }
std::string bare(const std::string& p) { return p.ends_with(".md") ? p.substr(0, p.size() - 3) : p; }
std::string title(const std::string& p) { return bare(p.substr(p.rfind('/') + 1)); }

struct Part { std::string theme; size_t from = 0, to = 0; bool there = false, broken = false; };  // from the first mark to the end of the last one
Part part_of(const std::string& s) {
    Part r; int begun = 0, ended = 0;
    for (size_t at = 0; at < s.size();) {
        size_t e = s.find('\n', at); if (e == s.npos) e = s.size(); const std::string x = trimmed(s.substr(at, e - at));
        if (x == kEnd) ended++, r.broken |= begun != 1, r.to = at + s.substr(at, e - at).find_last_not_of(" \t\r") + 1;
        else if (x.starts_with(kBegin) && x.ends_with(kOurs)) {
            begun++; r.from = at; const std::string t = x.substr(kBegin.size(), x.size() - kBegin.size() - kOurs.size());
            r.theme = t.starts_with(kFolder) ? t.substr(kFolder.size()) : t.starts_with(kTag) ? "#" + t.substr(kTag.size()) : "";
        }
        at = e + 1;
    }
    r.broken |= begun != ended || begun > 1 || (begun && r.theme.empty()); r.there = begun && !r.broken; return r;
}
// The first link of a line: where the name in it begins and ends. A name can have a place in the note and other words behind it.
std::pair<size_t, size_t> name_in(const std::string& x) { const size_t a = x.find("[["); if (a == x.npos || x.find("]]", a) == x.npos) return {0, 0}; return {a + 2, std::min(x.find_first_of("|#", a), x.find("]]", a))}; }
bool ours(const std::string& line) {  // nothing in it is the person's
    const std::string x = trimmed(line); if (x.empty()) return true; if (!x.starts_with("- ")) return false; if (x.ends_with("/") && x.find("[[") == x.npos) return true;
    const auto [a, e] = name_in(x); return a == 4 && e == x.size() - 2;
}
Strings inside(const std::string& s, const Part& p) { Strings l = lines_of(s.substr(p.from, p.to - p.from)); l.erase(l.begin()); l.pop_back(); return l; }
}  // namespace

std::string theme_of(const std::string& text) { const Part p = part_of(text); return p.there ? p.theme : ""; }

std::string with_map(const std::string& was, const std::string& theme, const std::vector<Listed>& notes) {
    const Part p = part_of(was); if (p.broken) throw std::runtime_error(kBroken);
    Strings old = p.there ? inside(was, p) : Strings(); std::vector<bool> used(old.size()); std::map<std::string, int> titles; for (auto& n : notes) titles[title(n.path)]++;
    std::map<std::string, Strings> groups; std::vector<const Listed*> l; for (auto& n : notes) l.push_back(&n); std::sort(l.begin(), l.end(), [](auto* a, auto* b) { return a->path < b->path; });
    for (auto* n : l) {
        const std::string to = n->link.substr(2, n->link.size() - 4); std::string line = "- " + n->link; bool there = false;
        for (const bool person : {true, false}) for (size_t i = 0; i < old.size() && !there; i++) if (!used[i] && ours(old[i]) != person) {
            const auto [a, e] = name_in(old[i]); const std::string name = bare(old[i].substr(a, e - a)); if (!a || !(name == to || name == bare(n->path) || (name == title(n->path) && titles[name] == 1))) continue;
            there = used[i] = true; if (person) line = trimmed(old[i].substr(0, a) + to + old[i].substr(e));
        }
        if (there || n->sure) groups[n->group].push_back(line);
    }
    std::string s = kBegin + (theme.starts_with("#") ? kTag + theme.substr(1) : kFolder + theme) + kOurs + "\n\n";
    for (auto& [name, of] : groups) { if (!name.empty()) s += "- " + name + "/\n"; for (auto& x : of) s += (name.empty() ? "" : "\t") + x + "\n"; }
    bool first = true; for (size_t i = 0; i < old.size(); i++) if (!used[i] && !ours(old[i])) s += (std::exchange(first, false) && !groups.empty() ? "\n" : "") + old[i] + "\n";
    s += (s.ends_with("\n\n") ? "" : "\n") + kEnd;
    if (p.there) return was.substr(0, p.from) + s + was.substr(p.to);
    std::string r = was; while (!r.empty() && !r.ends_with("\n\n")) r += "\n"; return r + s + "\n";
}

bool only_map(const std::string& was, const std::string& now) {
    const Part a = part_of(was), b = part_of(now); if (!a.there || !b.there || a.theme != b.theme || was.substr(0, a.from) != now.substr(0, b.from) || was.substr(a.to) != now.substr(b.to)) return false;
    const auto rest = [](const std::string& x) { const auto [at, e] = name_in(x); return trimmed(at ? x.substr(0, at) + x.substr(e) : x); }; std::multiset<std::string> l; for (auto& x : inside(now, b)) l.insert(rest(x));
    for (auto& x : inside(was, a)) if (!ours(x)) { const auto i = l.find(rest(x)); if (i == l.end()) return false; l.erase(i); }
    return true;
}

Change plan_map(Notes& notes, Vault_edit& vault, const std::string& asked) {
    std::string theme = trimmed(asked); while (theme.ends_with("/")) theme.pop_back(); while (theme.starts_with("/")) theme.erase(0, 1);
    const bool tag = theme.starts_with("#"); if (theme.size() <= size_t(tag) || theme.find("%%") != theme.npos || theme.find('\n') != theme.npos) throw std::runtime_error("Say which overview: the name of a folder, or a tag with # before it.");
    const Strings all = vault.files(); std::vector<Listed> l; std::set<std::string> online; const auto in = [](const std::string& p, const std::string& f) { return p.starts_with(f + "/"); };
    if (tag) {
        const Json j = vault.list("", theme, "", "", false, "", ~size_t(0)); std::set<std::string> with; for (auto& x : j.find("notes")->a) with.insert(x.str("file")); if (const Json* o = j.find("online")) for (auto& x : o->a) online.insert(x.s);
        for (auto& p : all) if (with.count(p) || online.count(p)) l.push_back({p, "", p.substr(0, p.rfind('/') == p.npos ? 0 : p.rfind('/')), !online.count(p)});
    } else {
        if (std::none_of(all.begin(), all.end(), [&](auto& p) { return in(p, theme); })) {  // as it is written in the vault, or an error that names the folders there are
            const Json j = vault.list(theme, "", "", "", false); if (const Json& n = *j.find("notes"); !n.a.empty()) { const std::string p = n.a[0].str("file"); size_t e = 0; for (auto k = std::count(theme.begin(), theme.end(), '/') + 1; k--;) e = p.find('/', e + 1); theme = p.substr(0, e); }
        }
        for (auto& p : all) if (in(p, theme)) { const size_t e = p.rfind('/'); l.push_back({p, "", e > theme.size() ? p.substr(theme.size() + 1, e - theme.size() - 1) : "", true}); }
    }
    const std::string own = notes.settings().str("folder"), talks = (own.empty() ? "" : own + "/") + "会話"; std::erase_if(l, [&](auto& x) { return title(x.path).ends_with(kMapName) || (in(x.path, talks) && theme != talks && !in(theme, talks)); });
    Strings paths; for (auto& x : l) paths.push_back(x.path); const Strings links = vault.links_to(paths); for (size_t i = 0; i < l.size(); i++) l[i].link = links[i];
    std::string at, was, now; const auto text = [&](const std::string& p) { std::ifstream f(fs_path(notes.settings().str("path") + "/" + p), std::ios::binary); std::ostringstream s; s << f.rdbuf(); return s.str(); };
    for (auto& p : vault.files(kMapName)) if (at.empty()) if (was = text(p); theme_of(was) == theme) at = p;
    if (at.empty()) {
        if (std::none_of(l.begin(), l.end(), [](auto& x) { return x.sure; })) throw std::runtime_error("There are no notes for this overview: " + theme + ".");
        std::string name = theme.substr(tag); std::replace(name.begin(), name.end(), '/', ' '); const std::string first = (own.empty() ? "" : own + "/") + "目次/" + Notes::file_name(name); at = first + kMapName + ".md";
        if (std::find(all.begin(), all.end(), at) != all.end()) at = first + (tag ? "（タグ）" : "（フォルダ）") + kMapName + ".md";
        return vault.create(at, with_map("", theme, l));
    }
    now = with_map(was, theme, l); if (std::erase(was, '\r')) std::erase(now, '\r'); if (now == was) { Change c; c.file = at; return c; }
    const Part a = part_of(was), b = part_of(now); return vault.replace(at, was.substr(a.from, a.to - a.from), now.substr(b.from, b.to - b.from));
}

Json keep_maps(Notes& notes, Vault_edit& vault, const std::string& chat) {
    Json done = Json::array(); if (!notes.on()) return done;
    for (auto& p : vault.files(kMapName)) try {
        std::ifstream f(fs_path(notes.settings().str("path") + "/" + p), std::ios::binary); std::ostringstream s; s << f.rdbuf(); f.close(); const std::string theme = theme_of(s.str()); if (theme.empty()) continue;
        const Change c = plan_map(notes, vault, theme); if (!c.id.empty()) done.a.push_back(vault.apply(c.id, false, chat));
    } catch (const std::exception& e) { std::fprintf(stderr, "an overview could not be renewed: %s\n", e.what()); }
    return done;
}

}  // namespace mk
