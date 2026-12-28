#include "vault.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <regex>
#include <set>
#include <stdexcept>
#include <thread>
#include <unordered_map>

#include "platform.h"
#include "text_find.h"
#include "unicode.h"
#include "vault_links.h"
#include "vault_map.h"
#include "vault_pages.h"

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;
namespace mk {
std::function<void()> before_rename;
namespace {
constexpr uintmax_t kLargest = 2000000, kRoom = 20000000;  // bytes of a note that is changed, as in notes.cpp; of all old states
constexpr int kDays = 30;
using Strings = std::vector<std::string>;
struct Told : std::runtime_error { using std::runtime_error::runtime_error; };  // what the model gets to read
[[noreturn]] void say(const std::string& s) { throw Told(s); }

std::string lower(std::string s) { for (char& c : s) if (c >= 'A' && c <= 'Z') c += 32; return s; }
std::string alike(const std::string& s) { return lower(composed(s)); }  // names that Obsidian takes for the same
std::string trimmed(const std::string& s, const char* what = " \t\r\n") { const size_t a = s.find_first_not_of(what); return a == s.npos ? "" : s.substr(a, s.find_last_not_of(what) + 1 - a); }
bool of_note(const std::string& name) { return name.size() > 3 && lower(name.substr(name.size() - 3)) == ".md"; }
std::string bare(const std::string& path) { return of_note(path) ? path.substr(0, path.size() - 3) : path; }
std::string file_of(const std::string& path) { return path.substr(path.rfind('/') + 1); }
std::string stem(const std::string& path) { return bare(file_of(path)); }
std::string folder(const std::string& path) { const size_t a = path.rfind('/'); return a == path.npos ? "" : path.substr(0, a); }
std::string joined(const std::string& a, const std::string& b) { return a.empty() ? b : a + "/" + b; }
std::string cut(const std::string& s, size_t n) { if (s.size() <= n) return s; while (n && ((unsigned char)s[n] & 0xC0) == 0x80) n--; return s.substr(0, n) + "…"; }
std::string clean(const std::string& s) { Utf8Stream u; std::string r = u.push(s); r += u.flush(); std::erase(r, '\0'); return r; }
std::string all_of(const fs::path& p) { File f; f.open(utf8(p)); std::string s(size_t(f.size()), 0); if (!s.empty()) f.read_at(s.data(), s.size(), 0); return s; }
std::string hash_of(const std::string& s) { Sha256 h; h.add(s.data(), s.size()); const Hash x = h.done(); return hex(x.data(), x.size()); }
std::string listed(const Strings& l, size_t most = 5) { std::string r; for (size_t i = 0; i < std::min(l.size(), most); i++) r += (i ? ", " : "") + l[i]; return r + (l.size() > most ? ", …" : ""); }

// --- The files of a vault
struct Seen { std::string path; int64_t changed = 0; uintmax_t size = 0; bool note = false, online = false; };
struct Tree {
    std::string vault; fs::path root; std::vector<Seen> files; std::set<std::string> folders;
    explicit Tree(const Notes& n) {
        vault = n.settings().str("path"); if (vault.empty()) say("No Obsidian vault is chosen. Tell the user to choose one in the settings.");
        std::error_code ec; root = fs::canonical(long_path(vault), ec); if (ec) say("The folder of the Obsidian vault cannot be found. Tell the user to check it in the settings.");
        root = long_path(utf8(root));
        for (Strings todo{""}; !todo.empty();) {
            const std::string in = todo.back(); todo.pop_back(); fs::directory_iterator i(long_path(utf8(root / fs_path(in))), ec), end; if (ec) continue;
            for (; i != end; i.increment(ec)) try {
                const std::string name = utf8(i->path().filename()); if (name.empty() || name[0] == '.' || !valid_utf8(name)) continue;
                std::error_code e; const auto kind = i->symlink_status(e).type(); Seen s; s.path = in + name;  // a link leads somewhere else
                if (kind == fs::file_type::directory) { Notes::inside(root, i->path()); folders.insert(s.path); todo.push_back(s.path + "/"); }
                else if (kind == fs::file_type::regular) {
                    if ((s.note = of_note(name)) || of_page(name)) { s.size = i->file_size(e); s.online = in_cloud(i->path()); const auto t = i->last_write_time(e); if (!e) s.changed = (int64_t)t.time_since_epoch().count(); }
                    files.push_back(std::move(s));
                }
            } catch (const std::exception&) {}  // not in the vault, or a name that cannot be written
        }
        std::sort(files.begin(), files.end(), [](auto& a, auto& b) { return a.path < b.path; });
    }
    fs::path at(const std::string& path) const { return long_path(utf8(root / fs_path(path))); }
    const Seen* find(const std::string& path, bool notes = true) const { const std::string want = alike(path); const Seen* r = nullptr; for (auto& f : files) if (f.note || !notes) { if (f.path == path) return &f; if (!r && alike(f.path) == want) r = &f; } return r; }
    std::string read(const Seen& f) const {
        if (f.online) say(f.path + " lies only online (OneDrive) and is not touched. Ask the user to open it once, then try again.");
        if (f.size > kLargest) say(f.path + " is too large to be changed here. Tell the user to do it in Obsidian.");
        std::string s; try { Notes::inside(root, at(f.path).parent_path()); s = all_of(at(f.path)); } catch (const std::exception&) { say(f.path + " cannot be read now, another program may hold it. Try again in a moment."); }
        if (!valid_utf8(s)) say(f.path + " is not written in UTF-8 and is not touched. Tell the user.");
        return s;
    }
};
Json setting(const Tree& t, const char* name) {  // what Obsidian keeps of its own, only read
    try { const fs::path p = t.at(std::string(".obsidian/") + name); std::error_code ec; Notes::inside(t.root, p); if (fs::file_size(p, ec) < 20000000 && !ec && !in_cloud(p)) return Json::parse(all_of(p)); } catch (const std::exception&) {}
    return Json::object();
}

// --- The text of a note
struct Line { size_t at, end, next; int level = 0; bool code = false, head = false; int shut = 0; bool last = false; };  // end: without the line end. level: of a heading. head: front matter. shut: of math (1) or a comment (2) over several lines; last: its last one
struct Lines { std::vector<Line> all; bool open = false; };  // open: a code block goes on at the end
size_t begin_of(const std::string& s) { return s.starts_with("\xEF\xBB\xBF") ? 3 : 0; }
Lines lines_of(const std::string& s) {
    Lines r; char fence = 0; size_t length = 0; static const std::tuple<int, const char*, const char*> kShut[] = {{1, "$$", "$$"}, {2, "%%", "%%"}, {2, "<!--", "-->"}}; bool open[3] = {};  // open: one of these goes on at the end, which hides nothing here
    for (size_t p = begin_of(s); p < s.size();) { Line l{p, s.find('\n', p), 0}; l.next = l.end == s.npos ? s.size() : l.end + 1; if (l.end == s.npos) l.end = s.size(); if (l.end > p && s[l.end - 1] == '\r') l.end--; p = l.next; r.all.push_back(l); }
    auto text = [&](const Line& l) { return s.substr(l.at, l.end - l.at); }; size_t first = 0;
    if (!r.all.empty() && trimmed(text(r.all[0])) == "---" && s[r.all[0].at] == '-') for (size_t i = 1; i < r.all.size(); i++) if (s[r.all[i].at] == '-' && trimmed(text(r.all[i])) == "---") { for (size_t k = 0; k <= i; k++) r.all[k].head = true; first = i + 1; break; }
    for (size_t i = first; i < r.all.size(); i++) {
        Line& l = r.all[i]; std::string x = text(l); size_t a = x.find_first_not_of(" \t>"); if (a == x.npos) a = x.size();
        if (!fence && a + 1 < x.size() && std::strchr("-*+", x[a]) && x[a + 1] == ' ') if (const size_t b = x.find_first_not_of(' ', a + 1); b != x.npos && (x[b] == '`' || x[b] == '~')) a = b;  // in a list
        size_t n = 0; if (a < x.size() && (x[a] == '`' || x[a] == '~')) while (a + n < x.size() && x[a + n] == x[a]) n++;
        if (fence) { l.code = true; if (n >= length && x[a] == fence && trimmed(x.substr(a + n)).empty()) fence = 0; continue; }
        if (n >= 3 && (x[a] == '~' || x.find('`', a + n) == x.npos)) { fence = x[a]; length = n; l.code = true; continue; }
        size_t to = i; for (size_t k = 0; k < 3 && to == i; k++) if (const auto& [kind, from, end] = kShut[k]; !open[k] && x.compare(a, std::strlen(from), from) == 0 && x.find(end, a + std::strlen(from)) == x.npos) {
            for (to = i + 1; to < r.all.size() && text(r.all[to]).find(end) == s.npos;) to++;
            if (to == r.all.size()) { open[k] = true; to = i; } else { for (size_t m = i; m <= to; m++) r.all[m].shut = kind; r.all[to].last = true; }
        }
        if (to > i) { i = to; continue; }
        const size_t b = x.find_first_not_of(' '); if (b == x.npos || b > 3) continue;
        if (size_t k = 0; x[b] == '#') { while (b + k < x.size() && x[b + k] == '#') k++; if (k < 7 && (b + k == x.size() || x[b + k] == ' ' || x[b + k] == '\t')) l.level = (int)k; }
        else if ((x[b] == '=' || x[b] == '-') && trimmed(x).find_first_not_of(x[b]) == x.npos && i > first) {  // a line under the text makes it one, too
            Line& o = r.all[i - 1]; const std::string y = text(o); const size_t c = y.find_first_not_of(' '); if (!o.code && !o.shut && !o.level && c != y.npos && c < 4 && !std::strchr("-*+>|=", y[c]) && !(y[c] >= '0' && y[c] <= '9')) { o.level = x[b] == '=' ? 1 : 2; }
        }
    }
    r.open = fence != 0; return r;
}
std::string text_of(const std::string& s, const Line& l) { return s.substr(l.at, l.end - l.at); }
std::string line_end(const std::string& s) { const size_t p = s.find('\n'); return p != s.npos && p && s[p - 1] == '\r' ? "\r\n" : "\n"; }
std::string as_in(const std::string& note, std::string text) { std::erase(text, '\r'); if (line_end(note) == "\n") return text; std::string r; for (char c : text) { if (c == '\n') r += '\r'; r += c; } return r; }
std::string heading_text(const std::string& line) { std::string s = trimmed(line); const size_t a = s.find_first_not_of('#'); s = a == s.npos ? "" : trimmed(s.substr(a)); if (const size_t b = s.find_last_not_of('#'); b != s.npos && b + 1 < s.size() && s[b] == ' ') s = trimmed(s.substr(0, b)); return s; }

// A text without what is forgiven when it is looked for: blanks and line ends are left out, and signs of half and full width and of one or
// two pieces are the same. from, to: where in `s` each of its bytes comes from.
std::string loosened(const std::string& s, std::vector<uint32_t>* from = nullptr, std::vector<uint32_t>* to = nullptr) {
    static const std::u32string half = U"。「」、・ヲァィゥェォャュョッーアイウエオカキクケコサシスセソタチツテトナニヌネノハヒフヘホマミムメモヤユヨラリルレロワン\u3099\u309A"; std::string r;
    auto sign = [&](size_t i) { uint32_t c = utf8_char(&s[i]); if (c >= 0xFF01 && c <= 0xFF5E) c -= 0xFEE0; else if (c >= 0xFF61 && c <= 0xFF9F) c = half[c - 0xFF61]; else if (c == 0x301C) c = '~'; else if (c == 0x2212) c = '-'; else if (c == 0x201C || c == 0x201D) c = '"'; else if (c == 0x2018 || c == 0x2019) c = '\''; return c; };
    auto put = [](std::string& x, uint32_t c) { if (c < 0x80) x += char(c); else if (c < 0x800) { x += char(0xC0 | c >> 6); x += char(0x80 | (c & 63)); } else if (c < 0x10000) { x += char(0xE0 | c >> 12); x += char(0x80 | (c >> 6 & 63)); x += char(0x80 | (c & 63)); } else { x += char(0xF0 | c >> 18); x += char(0x80 | (c >> 12 & 63)); x += char(0x80 | (c >> 6 & 63)); x += char(0x80 | (c & 63)); } };
    for (size_t i = 0; i < s.size();) {
        const size_t a = i; const uint32_t c = sign(i); i += utf8_length(s[i]); if (c <= 32 || c == 0xA0 || c == 0x3000 || c == 0x200B || c == 0xFEFF) continue;
        std::string x; put(x, c); while (i < s.size()) { const uint32_t m = sign(i); if (m != 0x3099 && m != 0x309A && !(m >= 0x300 && m < 0x370)) break; put(x, m); x = composed(x); i += utf8_length(s[i]); }
        r += x; if (from) from->insert(from->end(), x.size(), (uint32_t)a); if (to) to->insert(to->end(), x.size(), (uint32_t)i);
    }
    return r;
}
std::set<std::string> pairs_of(const std::string& s) { const std::string x = lower(loosened(s)); std::set<std::string> r; for (size_t i = 0; i < x.size();) { const size_t n = utf8_length(x[i]), m = i + n < x.size() ? utf8_length(x[i + n]) : 0; r.insert(x.substr(i, n + m)); i += n; } return r; }
double likeness(const std::set<std::string>& a, const std::set<std::string>& b) { if (a.empty() || b.empty()) return 0; size_t n = 0; for (auto& x : a) n += b.count(x); return 2.0 * double(n) / double(a.size() + b.size()); }
Strings nearest(const Strings& all, const std::string& wanted, size_t most, double least = 0.1) {  // the best first
    const auto want = pairs_of(wanted.substr(0, 4000)); std::vector<std::pair<double, size_t>> l; for (size_t i = 0; i < all.size(); i++) if (const double x = likeness(pairs_of(all[i].substr(0, 4000)), want); x >= least) l.push_back({-x, i});
    std::stable_sort(l.begin(), l.end(), [](auto& a, auto& b) { return a.first < b.first; }); Strings r; for (size_t i = 0; i < std::min(most, l.size()); i++) r.push_back(all[l[i].second]); return r;
}
std::string passages(const std::string& note, const std::string& wanted) {
    Strings all; size_t n = 0; for (auto& l : lines_of(note).all) { n++; if (const std::string x = trimmed(text_of(note, l)); !x.empty()) all.push_back("line " + std::to_string(n) + ": " + cut(x, 300)); }
    std::string r; for (auto& x : nearest(all, wanted, 3)) r += "\n" + x; return r;
}

// The lines that are different, and whether the new ones only add to the old ones: whole lines, links, tags, a tick, an entry of a list.
struct Different { Strings was, now; std::vector<int> was_kind, now_kind; bool head = false, turned = false; };  // turned: a line that was there has become code or front matter, or is none any more
Different different(const std::string& a, const std::string& b) {
    const Lines x = lines_of(a), y = lines_of(b); const size_t n = x.all.size(), m = y.all.size(); size_t p = 0, q = 0; auto same = [&](size_t i, size_t k) { return text_of(a, x.all[i]) == text_of(b, y.all[k]); };
    while (p < n && p < m && same(p, p)) p++;
    while (q < n - p && q < m - p && same(n - 1 - q, m - 1 - q)) q++;
    Different d; for (size_t i = p; i < n - q; i++) { d.was.push_back(text_of(a, x.all[i])); d.head = d.head || x.all[i].head; } for (size_t i = p; i < m - q; i++) d.now.push_back(text_of(b, y.all[i]));
    const auto kind = [](const Line& l) { return l.shut * 4 + l.code * 2 + l.head; }; for (size_t i = p; i < n - q; i++) d.was_kind.push_back(kind(x.all[i])); for (size_t i = p; i < m - q; i++) d.now_kind.push_back(kind(y.all[i])); for (size_t i = 0; i < n; i++) if (i < p || i >= n - q) d.turned = d.turned || kind(x.all[i]) != kind(y.all[i < p ? i : i + m - n]);
    return d;
}
std::string together(const Strings& l) { std::string r; for (auto& x : l) r += (r.empty() && &x == &l[0] ? "" : "\n") + x; return r; }
bool in_tag(const std::string& s, size_t i) { return (unsigned char)s[i] >= 128 ? s.compare(i, 3, "\u3000") != 0 : std::isalnum((unsigned char)s[i]) || std::strchr("_-/", s[i]); }
std::string id_of(const std::string& line);
bool carries(const std::string& a, const std::string& b, bool head) {
    size_t i = 0, k = 0; const std::string t = trimmed(a, " \t>"); const bool task = t.size() > 4 && a.find("[ ] ") != a.npos && (t[1] == ' ' || std::isdigit((unsigned char)t[0]));
    if (head) {  // `name:` gets a value, a list more entries
        const std::string x = trimmed(a), y = trimmed(b); if (x.ends_with(":") && y.starts_with(x + " ")) return true;
        return x.ends_with("]") && y.ends_with("]") && x.find(": [") != x.npos && y.starts_with(x.substr(0, x.size() - 1)) && (x.ends_with("[]") || y[x.size() - 1] == ',');
    }
    while (i < a.size()) {
        if (k < b.size() && task && a.compare(i, 4, "[ ] ") == 0 && (b.compare(k, 4, "[x] ") == 0) && a.find("[ ] ") == i) { i += 4; k += 4; continue; }
        if (k < b.size() && b[k] == '[' && a[i] != '[') {  // a word becomes a link
            const bool wiki = b.compare(k, 2, "[[") == 0; const size_t e = b.find(wiki ? "]]" : "](", k), f = wiki || e == b.npos ? e : b.find(')', e); if (f == b.npos) return false;
            std::string word = b.substr(k + (wiki ? 2 : 1), e - k - (wiki ? 2 : 1)); if (const size_t bar = word.find('|'); wiki && bar != word.npos) word.erase(0, bar + 1);
            if (word.empty() || a.compare(i, word.size(), word) != 0) return false;
            i += word.size(); k = f + (wiki ? 2 : 1); continue;
        }
        if (k >= b.size() || a[i] != b[k]) return false;
        i++; k++;
    }
    while (k < b.size()) {  // behind the line: links and tags
        if (std::strchr(" \t()", b[k])) { k++; continue; }
        if (b.compare(k, 2, "[[") == 0) { const size_t e = b.find("]]", k); if (e == b.npos) return false; k = e + 2; continue; }
        if (b[k] == '^' && k && std::strchr(" \t", b[k - 1]) && trimmed(b.substr(k)).find_first_of(" \t") == b.npos && !id_of(b.substr(k)).empty() && id_of(a).empty()) return true;  // the name of a line, for links to it
        if (b[k] != '#' || !k || !std::strchr(" \t", b[k - 1])) return false;
        const size_t s = ++k; while (k < b.size() && in_tag(b, k)) k++; if (k == s) return false;
    }
    return true;
}
bool only_adds(const std::string& was, const std::string& now) {
    const auto hides = [](const std::string& s) { size_t n = 0; for (const char* x : {"%%", "<!--"}) for (size_t p = 0; (p = s.find(x, p)) != s.npos; p += 2) n++; return n; };
    const Different d = different(was, now); if (d.turned || hides(now) > hides(was)) return false;
    size_t k = 0; for (size_t i = 0; i < d.was.size(); i++) { const std::string& x = d.was[i]; while (k < d.now.size() && x != d.now[k] && !carries(x, d.now[k], d.head)) k++; if (k == d.now.size() || d.was_kind[i] != d.now_kind[k++]) return false; }
    return was.starts_with("\xEF\xBB\xBF") == now.starts_with("\xEF\xBB\xBF");
}

// A note `is` that had been `was`, without the change that put the lines `after` in the place of `before`. What was there before the change is not
// taken for it. If the person has changed some of the new lines, the others go; of old ones that were replaced nothing comes back then.
std::string without(const std::string& was, const std::string& is, const std::string& before, const std::string& after) {
    const Lines x = lines_of(was), y = lines_of(is); const size_t n = x.all.size(), m = y.all.size(); if (n * m > 50000000) return is;
    std::vector<uint32_t> len((n + 1) * (m + 1)); auto at = [&](size_t i, size_t k) -> uint32_t& { return len[i * (m + 1) + k]; }; Strings a, b; for (auto& l : x.all) a.push_back(text_of(was, l)); for (auto& l : y.all) b.push_back(text_of(is, l));
    for (size_t i = n; i--;) for (size_t k = m; k--;) at(i, k) = a[i] == b[k] ? at(i + 1, k + 1) + 1 : std::max(at(i + 1, k), at(i, k + 1));
    std::vector<bool> old(m); for (size_t i = 0, k = 0; i < n && k < m;) if (a[i] == b[k]) { old[k++] = true; i++; } else if (at(i + 1, k) >= at(i, k + 1)) i++; else k++;
    Strings mine; { const std::string rest = after + "\n"; for (size_t e, p = 0; (e = rest.find('\n', p)) != rest.npos; p = e + 1) mine.push_back(rest.substr(p, e - p)); }
    const auto blank = [](const std::string& s) { return trimmed(s).empty(); }; const auto cut_out = [&](size_t from, size_t to) { return std::pair{y.all[from].at, to < m ? y.all[to].at : is.size()}; };
    // Somebody has written under a heading that would go.
    const auto held_up = [&](size_t from, size_t to) { bool under = false; for (size_t i = from; i < to; i++) under = under || y.all[i].level; for (size_t i = to; under && i < m && !y.all[i].level; i++) if (!blank(b[i])) return true; return false; };
    for (size_t k = m + 1 - std::min(m + 1, mine.size()); k--;) { bool same = true; for (size_t i = 0; same && i < mine.size(); i++) same = b[k + i] == mine[i] && (!old[k + i] || blank(mine[i])); if (!same || (before.empty() && held_up(k, k + mine.size()))) continue;
        const auto [p, e] = cut_out(k, k + mine.size()); return is.substr(0, p) + (before.empty() ? "" : as_in(is, before) + (e > p && is[e - 1] == '\n' ? line_end(is) : "")) + is.substr(e); }
    if (!before.empty()) return is;
    std::string r; size_t next = 0; for (size_t k = 0; k < m; k++) { bool gone = false; if (!old[k] && !blank(b[k])) for (size_t i = next; !gone && i < mine.size(); i++) if (mine[i] == b[k]) { gone = true; next = i + 1; }
        if (gone && y.all[k].level) for (size_t i = k + 1; i < m && !y.all[i].level; i++) if (!blank(b[i]) && (old[i] || std::find(mine.begin(), mine.end(), b[i]) == mine.end())) gone = false;
        if (!gone) { const auto [p, e] = cut_out(k, k + 1); r += is.substr(p, e - p); } }
    return r;
}

// What Obsidian fetches from the web as soon as it shows the note: its address could tell others what stands in the notes.
size_t fetches(const std::string& note) {
    const std::string s = lower(note); size_t n = 0; for (const char* x : {"<img", "<iframe", "<embed", "<object", "<video", "<audio", "<source", "<link", "<script", "url("}) for (size_t p = 0; (p = s.find(x, p)) != s.npos; p++) n++;
    for (size_t p = 0; (p = s.find("![", p)) != s.npos; p++) { size_t e = s.find(']', p); if (e == s.npos || s[p + 2] == '[') continue; while (e + 1 < s.size() && s[e + 1] == ']') e++; if (s.compare(e, 2, "][") == 0) n++; if (s.compare(e, 2, "](") != 0) continue; const size_t a = s.find_first_not_of(" <\t", e + 2); if (a != s.npos && (s.compare(a, 4, "http") == 0 || s.compare(a, 2, "//") == 0)) n++; }
    return n;
}

// The parts of a note that a link can lead to
bool of_item(const std::string& line) { const std::string x = trimmed(line); size_t d = 0; while (d < x.size() && std::isdigit((unsigned char)x[d])) d++; return x.size() > d + 1 && (d ? x[d] == '.' || x[d] == ')' : std::strchr("-*+", x[0]) != nullptr) && (x[d + 1] == ' ' || x[d + 1] == '\t'); }
std::string id_of(const std::string& line) {  // at its end: ^id
    const std::string x = trimmed(line); const size_t p = x.find_last_of(" \t") + 1; if (p + 1 >= x.size() || x[p] != '^') return "";
    return std::all_of(x.begin() + (ptrdiff_t)p + 1, x.end(), [](unsigned char c) { return c < 128 && (std::isalnum(c) || c == '-'); }) ? lower(x.substr(p + 1)) : "";
}
struct Block { size_t first, last; char kind; };  // lines. h: heading, p: text, i: item of a list without those below it, s: one whose ^id stands behind it on a line of its own, ^: that line, x: nothing to link to
std::vector<Block> blocks_of(const std::string& s, const Lines& l) {
    std::vector<Block> r; const size_t n = l.all.size(); const auto text = [&](size_t i) { return text_of(s, l.all[i]); }; const auto first = [&](size_t i) { return trimmed(text(i)); };
    const auto on = [&](size_t i) { return i < n && !l.all[i].code && !l.all[i].shut && !l.all[i].level && !first(i).empty() && !(first(i)[0] == '^' && !id_of(first(i)).empty()); };
    const auto table = [&](size_t i) { return first(i).find('|') != s.npos && on(i + 1) && first(i + 1).find_first_not_of("|-: \t") == s.npos && first(i + 1).find('-') != s.npos; };
    bool closed = true; for (size_t i = 0, k; i < n; i = k) {
        const bool within = !closed && i && l.all[i - 1].code; const std::string x = first(i); k = i + 1; if (x.empty() || l.all[i].head) continue;
        const bool in = text(i)[0] == ' ' || text(i)[0] == '\t'; char kind = 'p'; closed = false; const auto until = [&](const char* mark) { if (x.find(mark, 2) != x.npos) return true; while (k < n) if (first(k++).find(mark) != s.npos) return true; return false; };
        if (within && l.all[i].code) kind = 'x';
        else if (x[0] == '>') { kind = in ? 'x' : 's'; while (k < n && (on(k) || first(k).starts_with(">"))) k++; }
        else if (l.all[i].code) { const size_t a = x.find_first_of("`~"); size_t m = a; while (m < x.size() && x[m] == x[a]) m++; kind = 'x'; while (k < n && l.all[k].code) if (const std::string y = first(k++); y.size() >= m - a && y.find_first_not_of(x[a]) == y.npos) { if ((closed = !in && !a)) kind = 's'; break; } }  // x: also one that is never closed
        else if (l.all[i].level) { kind = 'h'; if (x[0] != '#') k++; }
        else if (x[0] == '^' && !id_of(x).empty()) kind = '^';
        else if (x.starts_with("$$")) kind = until("$$") && !in ? 's' : 'x';
        else if (x.starts_with("%%")) { until("%%"); kind = 'x'; }
        else if (x[0] == '<' && !x.starts_with("<http")) { kind = 'x'; while (on(k)) k++; }
        else if ((x[0] == '[' && x.find("]:") != x.npos && x.find("]:") == x.find(']')) || (x.size() > 2 && std::strchr("-*_", x[0]) && x.find_first_not_of(std::string(" ") + x[0]) == x.npos)) kind = 'x';  // where a link leads, a line across
        else if (table(i)) { kind = 's'; while (on(k)) k++; }
        else { if (of_item(x)) kind = 'i'; while (k < n && (on(k) || (!l.all[k].code && !id_of(first(k)).empty() && !l.all[k].level)) && !of_item(text(k)) && first(k)[0] != '>' && !table(k)) k++; }
        r.push_back({i, k - 1, kind == 's' && !closed && (k < n ? l.all[k].code : l.open) ? 'x' : kind});  // what comes behind it would stand in the code
    }
    return r;
}
// The lines of the one with this ^id, with what stands below an item of a list.
// The names of lines, for links to them: none is to stand there twice after a change, or be missing (all) while its line only gets other words.
void mind_ids(const std::string& was, const std::string& now, bool all) {
    const auto of = [](const std::string& s) { std::map<std::string, int> r; for (auto& l : lines_of(s).all) if (!l.code && !l.head && !l.shut) if (const std::string id = id_of(text_of(s, l)); !id.empty()) r[id]++; return r; }; auto a = of(was), b = of(now);
    for (auto& [id, n] : b) if (n > 1 && n > a[id]) say("^" + id + " would stand in this note twice, so that links to it lead nowhere. Leave it out of the new text.");
    if (all) for (auto& [id, n] : a) if (n && !b.count(id)) say("Other notes can link to this line by ^" + id + ". Write it at the end of the new text, too, behind a blank.");
}
Block with_id(const std::string& s, const Lines& l, const std::string& id, const std::string& path) {
    const auto all = blocks_of(s, l); std::vector<Block> fit; for (size_t i = 0; i < all.size(); i++) if (id_of(text_of(s, l.all[all[i].last])) == lower(id) && std::strchr("hpi^", all[i].kind)) { fit.push_back(all[i]); if (all[i].kind == '^' && i) fit.back().first = all[i - 1].first; }
    if (fit.size() != 1) say((fit.empty() ? "There is no ^" : "More than one place has ^") + id + " in " + path + ". Read the note again and give a heading or words that stand there.");
    Block b = fit[0]; const auto deep = [&](size_t i) { return text_of(s, l.all[i]).find_first_not_of(" \t"); }; const size_t in = deep(b.first); if (b.kind == 'i') for (size_t i = b.last + 1; i < l.all.size(); i++) if (const size_t x = deep(i); x != s.npos) { if (x <= in) break; b.last = i; }
    return b;
}
// The headings that a name means, the better way of fitting first. In a link some signs are left out.
std::vector<size_t> headings(const std::string& s, const Lines& l, const std::string& name, int level = 0, size_t from = 0, size_t to = SIZE_MAX) {
    const auto plain = [](const std::string& x) { std::string r = loosened(lower(x)); std::erase_if(r, [](char c) { return std::strchr("#^|[]:%\\", c); }); return r; };
    std::vector<size_t> fit; for (int round = 0; round < 3 && fit.empty(); round++) for (size_t i = from; i < std::min(to, l.all.size()); i++) if (l.all[i].level && (!level || l.all[i].level == level || round == 2)) { const std::string x = heading_text(text_of(s, l.all[i])); if (round == 0 ? x == name : round == 1 ? plain(x) == plain(name) : name.size() > 5 && folded(x).find(folded(name)) != std::string::npos) fit.push_back(i); }
    return fit;
}
size_t end_of(const Lines& l, size_t heading) { size_t i = heading + 1; while (i < l.all.size() && (!l.all[i].level || l.all[i].level > l.all[heading].level)) i++; return i; }
size_t heading_at(const std::string& s, const Lines& l, const std::string& part) {  // of Heading, or Heading#One below it; npos: there is none
    size_t at = s.npos, a = 0, e = l.all.size(); for (size_t p = 0; p <= part.size();) {
        const size_t q = std::min(part.find('#', p), part.size()); const std::string name = trimmed(part.substr(p, q - p)); p = q + 1; if (name.empty()) continue;
        const auto fit = headings(s, l, name, 0, a, e); if (fit.empty()) return s.npos;
        if (fit.size() > 1) { std::string where; for (size_t i : fit) where += (where.empty() ? "" : ", ") + std::to_string(i + 1); say("Several headings fit \"" + name + "\" (lines " + where + "). Give the one above it, too, like: note#Above#" + name); }
        at = fit[0]; a = at + 1; e = end_of(l, at);
    }
    return at;
}

struct Task { size_t at, size; std::string text; };  // the sign between the brackets
bool task_in(const std::string& s, const Line& l, Task& t) {
    if (l.code || l.head || l.shut) return false;
    size_t p = l.at; while (p < l.end && std::strchr(" \t>", s[p])) p++;
    if (p < l.end && std::strchr("-*+", s[p])) p++; else { const size_t d = p; while (p < l.end && s[p] >= '0' && s[p] <= '9') p++; if (p == d || p >= l.end || (s[p] != '.' && s[p] != ')')) return false; p++; }
    const size_t b = p; while (p < l.end && (s[p] == ' ' || s[p] == '\t')) p++; if (p == b || p + 2 >= l.end || s[p] != '[') return false;
    const size_t n = utf8_length(s[p + 1]), e = p + 1 + n; if (e >= l.end || s[e] != ']' || (e + 1 < l.end && s[e + 1] != ' ' && s[e + 1] != '\t')) return false;
    t = {p + 1, n, trimmed(s.substr(e + 1, l.end - e - 1))}; return true;
}
void tags_in(const std::string& x, std::set<std::string>& to, std::map<std::string, std::string>* spelled = nullptr) {  // spelled: as it is written where it comes first
    bool code = false; for (size_t i = 0; i < x.size(); i++) {
        if (x[i] == '`') code = !code;
        if (code || x[i] != '#' || (i && x[i - 1] != ' ' && x[i - 1] != '\t' && !(i > 2 && x.compare(i - 3, 3, "\u3000") == 0))) continue;
        size_t e = i + 1; while (e < x.size() && in_tag(x, e)) e++; if (const std::string t = x.substr(i + 1, e - i - 1); t.find_first_not_of("0123456789") != t.npos) { to.insert(alike(t)); if (spelled) spelled->emplace(alike(t), t); } i = e - 1;
    }
}

// --- Front matter
struct Property { size_t first, last; std::string name, value; Strings items; bool list = false; };  // lines, the last one included
std::string unquoted(std::string s) { s = trimmed(s); if (s.size() > 1 && (s[0] == '"' || s[0] == '\'') && s.back() == s[0]) { const char q = s[0]; std::string r; for (size_t i = 1; i + 1 < s.size(); i++) { if ((q == '"' && s[i] == '\\') || (q == '\'' && s[i] == '\'')) i++; r += s[i]; } return r; } return s; }
Strings entries(const std::string& typed) {  // of [a, "b, c"] or a, b
    std::string s = trimmed(typed); if (s.size() > 1 && s[0] == '[' && s.back() == ']' && !s.starts_with("[[")) s = s.substr(1, s.size() - 2); else if (s.starts_with("[[[") && s.ends_with("]]]")) s = s.substr(1, s.size() - 2);
    Strings r; std::string x; char q = 0; int deep = 0; for (char c : s + ",") { if (q) { if (c == q) q = 0; } else if ((c == '"' || c == '\'') && trimmed(x).empty()) q = c; else if (c == '[') deep++; else if (c == ']') deep--; if (c == ',' && !q && deep <= 0) { if (!trimmed(x).empty()) r.push_back(unquoted(x)); x.clear(); } else x += c; }
    return r;
}
std::vector<Property> properties(const std::string& s, const Lines& l) {
    std::vector<Property> r; for (size_t i = 1; i < l.all.size() && l.all[i].head && (i + 1 < l.all.size() ? l.all[i + 1].head : false); i++) {
        const std::string x = text_of(s, l.all[i]); const size_t c = x.find(':');
        if (!x.empty() && !std::strchr(" \t-#", x[0]) && c != x.npos && (c + 1 == x.size() || x[c + 1] == ' ' || x[c + 1] == '\t')) { Property p{i, i, unquoted(x.substr(0, c)), trimmed(x.substr(c + 1)), {}}; if (p.value.starts_with("[") && !p.value.starts_with("[[") && p.value.ends_with("]")) { p.list = true; p.items = entries(p.value); } r.push_back(p); }
        else if (!r.empty() && !x.empty() && x[0] != '#') { r.back().last = i; if (const std::string y = trimmed(x); y.starts_with("- ") && (r.back().list || r.back().value.empty())) { r.back().list = true; r.back().items.push_back(unquoted(y.substr(2))); } }
    }
    return r;
}
std::string in_quotes(const std::string& v) { std::string r = "\""; for (char c : v) { if (c == '\n') { r += "\\n"; continue; } if (c == '\t') { r += "\\t"; continue; } if (c == '"' || c == '\\') r += '\\'; r += c; } return r + "\""; }
std::string written(const std::string& v) {  // a value of YAML
    const bool plain = !v.empty() && v == trimmed(v) && !std::strchr("[]{}&*!|>'\"%@`#,?", v[0]) && !(v[0] == '-' && (v.size() == 1 || v[1] == ' ')) && v.find(": ") == v.npos && v.find(" #") == v.npos && v.back() != ':' && v.find_first_of("\n\t\\") == v.npos;
    return plain ? v : in_quotes(v);
}
std::string as_text(const std::string& v) { static const std::regex other(R"([-+]?(\.\d+|\d+(\.\d*)?)(e[-+]?\d+)?|0x[0-9a-f]+|0o[0-7]+|[-+]?\.(inf|nan)|~|null|true|false)", std::regex::icase); return v.size() < 40 && std::regex_match(v, other) ? in_quotes(v) : written(v); }  // YAML would take these for something else
std::map<std::string, std::string> types_of(const Tree& t) {  // what Obsidian has which property for: text, multitext, number, checkbox, date, datetime, tags, aliases
    std::map<std::string, std::string> r{{"tags", "tags"}, {"aliases", "aliases"}, {"cssclasses", "multitext"}}; const Json j = setting(t, "types.json"); if (const Json* a = j.find("types")) for (auto& [k, x] : a->o) if (!x.s.empty()) r.emplace(alike(k), x.s);
    return r;
}
const std::set<std::string> kTypes{"text", "multitext", "number", "checkbox", "date", "datetime", "tags", "aliases"};
std::string date_like(const std::string& s);
// The value as it is to be written in a property of this type, which holds one thing.
std::string fitting(const std::string& type, const std::string& name, const std::string& given) {
    static const std::regex number(R"([-+]?\d+(\.\d+)?([eE][-+]?\d+)?)"), date(R"((\d{4})-(\d\d)-(\d\d)(T([01]\d|2[0-3]):[0-5]\d(:[0-5]\d)?)?)"); const std::string v = unquoted(given); std::smatch m;
    if (type == "text") return as_text(given);
    if (type == "number") { if (v.size() > 40 || !std::regex_match(v, number)) say(name + " is a number in this vault. Give only the number, like 12 or 3.5."); return v; }
    if (type == "checkbox") { if (lower(v) != "true" && lower(v) != "false") say(name + " is a checkbox in this vault. Give true or false."); return lower(v); }
    if (type != "date" && type != "datetime") return written(given);
    const bool timed = type == "datetime"; if (!std::regex_match(v, m, date) || m[4].matched != timed || !std::chrono::year_month_day(std::chrono::year(std::stoi(m[1])), std::chrono::month(std::stoi(m[2])), std::chrono::day(std::stoi(m[3]))).ok()) say(name + " is a date" + (timed ? " with a time" : "") + " in this vault. Write it like " + date_like(v) + (timed ? "T15:30." : "."));
    return timed && !m[6].matched ? v + ":00" : v;
}

// --- The name of a daily note, in the notation of moment.js
struct Language { const char *code, *days, *days_short, *months, *months_short, *th; int first, rule; };  // th: behind a number. first, rule: which week is the first of a year
constexpr Language kLanguages[] = {
    {"en", "Sunday Monday Tuesday Wednesday Thursday Friday Saturday", "Sun Mon Tue Wed Thu Fri Sat", "January February March April May June July August September October November December", "Jan Feb Mar Apr May Jun Jul Aug Sep Oct Nov Dec", "", 0, 6},
    {"ja", "日曜日 月曜日 火曜日 水曜日 木曜日 金曜日 土曜日", "日 月 火 水 木 金 土", "一月 二月 三月 四月 五月 六月 七月 八月 九月 十月 十一月 十二月", "1月 2月 3月 4月 5月 6月 7月 8月 9月 10月 11月 12月", "日", 0, 6},
    {"zh", "星期日 星期一 星期二 星期三 星期四 星期五 星期六", "周日 周一 周二 周三 周四 周五 周六", "一月 二月 三月 四月 五月 六月 七月 八月 九月 十月 十一月 十二月", "1月 2月 3月 4月 5月 6月 7月 8月 9月 10月 11月 12月", "日", 1, 4},
    {"zh-tw", "星期日 星期一 星期二 星期三 星期四 星期五 星期六", "週日 週一 週二 週三 週四 週五 週六", "一月 二月 三月 四月 五月 六月 七月 八月 九月 十月 十一月 十二月", "1月 2月 3月 4月 5月 6月 7月 8月 9月 10月 11月 12月", "日", 0, 6},
    {"ko", "일요일 월요일 화요일 수요일 목요일 금요일 토요일", "일 월 화 수 목 금 토", "1월 2월 3월 4월 5월 6월 7월 8월 9월 10월 11월 12월", "1월 2월 3월 4월 5월 6월 7월 8월 9월 10월 11월 12월", "일", 0, 6},
    {"de", "Sonntag Montag Dienstag Mittwoch Donnerstag Freitag Samstag", "So. Mo. Di. Mi. Do. Fr. Sa.", "Januar Februar März April Mai Juni Juli August September Oktober November Dezember", "Jan. Feb. März Apr. Mai Juni Juli Aug. Sep. Okt. Nov. Dez.", ".", 1, 4},
    {"fr", "dimanche lundi mardi mercredi jeudi vendredi samedi", "dim. lun. mar. mer. jeu. ven. sam.", "janvier février mars avril mai juin juillet août septembre octobre novembre décembre", "janv. févr. mars avr. mai juin juil. août sept. oct. nov. déc.", "", 1, 4},
    {"es", "domingo lunes martes miércoles jueves viernes sábado", "dom. lun. mar. mié. jue. vie. sáb.", "enero febrero marzo abril mayo junio julio agosto septiembre octubre noviembre diciembre", "ene. feb. mar. abr. may. jun. jul. ago. sep. oct. nov. dic.", "º", 1, 4},
    {"it", "domenica lunedì martedì mercoledì giovedì venerdì sabato", "dom lun mar mer gio ven sab", "gennaio febbraio marzo aprile maggio giugno luglio agosto settembre ottobre novembre dicembre", "gen feb mar apr mag giu lug ago set ott nov dic", "º", 1, 4},
    {"pt", "domingo segunda-feira terça-feira quarta-feira quinta-feira sexta-feira sábado", "dom seg ter qua qui sex sáb", "janeiro fevereiro março abril maio junho julho agosto setembro outubro novembro dezembro", "jan fev mar abr mai jun jul ago set out nov dez", "º", 0, 6}};
std::string word(const char* all, int n) { const char* p = all; while (n--) p = std::strchr(p, ' ') + 1; const char* e = std::strchr(p, ' '); return e ? std::string(p, e) : p; }
std::string padded(int n, int digits) { std::string s = std::to_string(n); while ((int)s.size() < digits) s = "0" + s; return s; }
std::tm local_now() {
    const std::time_t t = std::time(nullptr); std::tm l{};
#ifdef _WIN32
    localtime_s(&l, &t);
#else
    localtime_r(&t, &l);
#endif
    return l;
}
std::string in_format(const std::string& format, int day, const Language& in) {
    using namespace std::chrono; const year_month_day x{sys_days(days(day))}; const int y = int(x.year()), m = (int)unsigned(x.month()), d = (int)unsigned(x.day()), week = (int)weekday(sys_days(days(day))).c_encoding(); const std::tm now = local_now();
    auto first = [](int year) { return (int)sys_days(std::chrono::year(year) / 1 / 1).time_since_epoch().count(); };
    auto week_of = [&](int from, int rule, int& year) {  // as moment.js counts
        auto begin = [&](int yy) { const int f = 7 + from - rule, w = (int)weekday(sys_days(days(first(yy) + f - 1))).c_encoding(); return first(yy) + f - 1 - (7 + w - from) % 7; };
        year = y; if (day < begin(y)) year--; else if (day >= begin(y + 1)) year++; return (day - begin(year)) / 7 + 1;
    };
    static const char* const tokens[] = {"YYYY", "GGGG", "gggg", "MMMM", "DDDD", "dddd", "MMM", "DDD", "ddd", "YY", "GG", "gg", "MM", "Do", "DD", "dd", "WW", "ww", "HH", "hh", "mm", "ss", "M", "D", "d", "E", "e", "W", "w", "Q", "H", "h", "m", "s", "A", "a"};
    std::string r; for (size_t i = 0; i < format.size();) {
        if (format[i] == '[') if (const size_t e = format.find(']', i); e != format.npos) { r += format.substr(i + 1, e - i - 1); i = e + 1; continue; }
        if (format[i] == '\\' && i + 1 < format.size()) { r += format[i + 1]; i += 2; continue; }
        std::string t; for (const char* k : tokens) if (format.compare(i, std::strlen(k), k) == 0) { t = k; break; }
        int year = y; const int h = now.tm_hour % 12 ? now.tm_hour % 12 : 12; const auto two = [&](int n) { return t.size() > 1 ? padded(n, 2) : std::to_string(n); }; if (t.empty()) { r += format[i++]; continue; }
        i += t.size();
        if (t == "YYYY") r += padded(y, 4); else if (t == "YY") r += padded(y % 100, 2); else if (t[0] == 'G') { week_of(1, 4, year); r += t.size() == 4 ? padded(year, 4) : padded(year % 100, 2); } else if (t[0] == 'g') { week_of(in.first, in.rule, year); r += t.size() == 4 ? padded(year, 4) : padded(year % 100, 2); }
        else if (t == "MMMM") r += word(in.months, m - 1); else if (t == "MMM") { std::string s = word(in.months_short, m - 1); if (std::string(in.code) == "es" && format.find("-MMM-") != format.npos) std::erase(s, '.'); r += s; } else if (t[0] == 'M') r += two(m);
        else if (t == "DDDD") r += padded(day - first(y) + 1, 3); else if (t == "DDD") r += std::to_string(day - first(y) + 1); else if (t == "Do") r += std::to_string(d) + (std::string(in.code) == "en" ? (d / 10 == 1 ? "th" : d % 10 == 1 ? "st" : d % 10 == 2 ? "nd" : d % 10 == 3 ? "rd" : "th") : std::string(in.code) == "fr" && d == 1 ? "er" : in.th); else if (t[0] == 'D') r += two(d);
        else if (t == "dddd") r += word(in.days, week); else if (t == "ddd") r += word(in.days_short, week); else if (t == "dd") { std::string s = word(in.days_short, week); if (std::string(in.code).starts_with("zh")) s.erase(0, 3); else std::erase(s, '.'); r += cut(s, std::max<size_t>(2, utf8_length(s[0]))).substr(0, std::max<size_t>(2, utf8_length(s[0]))); }
        else if (t == "d") r += std::to_string(week); else if (t == "E") r += std::to_string(week ? week : 7); else if (t == "e") r += std::to_string((7 + week - in.first) % 7); else if (t[0] == 'W') r += two(week_of(1, 4, year)); else if (t[0] == 'w') r += two(week_of(in.first, in.rule, year)); else if (t == "Q") r += std::to_string((m + 2) / 3);
        else if (t[0] == 'H') r += two(now.tm_hour); else if (t[0] == 'h') r += two(h); else if (t[0] == 'm') r += two(now.tm_min); else if (t[0] == 's') r += two(now.tm_sec); else r += std::string(in.code) == "ja" ? (now.tm_hour < 12 ? "午前" : "午後") : t == "A" ? (now.tm_hour < 12 ? "AM" : "PM") : (now.tm_hour < 12 ? "am" : "pm");
    }
    return r;
}
std::string date_like(const std::string& s) { const int day = Notes::day_of(s); return in_format("YYYY-MM-DD", day ? day : Notes::today(), kLanguages[0]); }  // the one that is meant, or today
const Language& own_language() {
    std::string s;
#ifdef _WIN32
    wchar_t b[LOCALE_NAME_MAX_LENGTH] = {}; GetUserDefaultLocaleName(b, LOCALE_NAME_MAX_LENGTH); for (const wchar_t* p = b; *p; p++) s += char(*p);
#else
    for (const char* n : {"LC_ALL", "LC_TIME", "LANG"}) if (const char* v = std::getenv(n); v && *v) { s = v; break; }
#endif
    s = lower(s); std::replace(s.begin(), s.end(), '_', '-'); if (s.starts_with("zh-tw") || s.starts_with("zh-hk") || s.starts_with("zh-hant")) return kLanguages[3];
    for (auto& l : kLanguages) if (s.starts_with(l.code)) return l;
    return kLanguages[0];
}
struct Daily { std::string path; const Language* in; };
Daily daily_of(const Tree& t, int day) {
    const Json j = setting(t, "daily-notes.json"); std::string format = trimmed(j.str("format")), in = trimmed(j.str("folder"), " /"); if (format.empty()) format = "YYYY-MM-DD";
    auto path = [&](int d, const Language& l) { std::string p = trimmed(in_format(format, d, l), " /"); return joined(in, of_note(p) ? p : p + ".md"); };
    // Nobody tells which language Obsidian speaks; the notes that are there do.
    const Language* use = &own_language(); if (path(day, kLanguages[0]) != path(day, kLanguages[1]) || path(day, kLanguages[0]) != path(day, kLanguages[5])) {
        std::set<std::string> there; for (auto& f : t.files) if (f.note) there.insert(alike(f.path)); int best = 0; std::vector<const Language*> l{use, &kLanguages[1], &kLanguages[0]}; for (auto& x : kLanguages) l.push_back(&x);
        for (auto* x : l) { int n = there.count(alike(path(day, *x))) ? 1000 : 0; for (int d = day - 400; d <= day + 7; d++) n += (int)there.count(alike(path(d, *x))); if (n > best) { best = n; use = x; } }
    }
    std::string p = path(day, *use); try { p = Notes::folder_name(p); } catch (const std::exception&) { say("The daily notes of this vault have a name that cannot be used. Give the title or the path of the note."); }
    const Seen* f = t.find(p); return {f ? f->path : p, use};
}
std::string filled(const Tree& t, const Seen& f, const Daily& d, int day) {  // a template, for the note d
    const Json j = setting(t, "templates.json"); const std::string s = t.read(f), date = j.str("dateFormat").empty() ? "YYYY-MM-DD" : j.str("dateFormat"), time = j.str("timeFormat").empty() ? "HH:mm" : j.str("timeFormat"); std::string r;
    for (size_t i = 0; i < s.size();) {
        const size_t e = s.compare(i, 2, "{{") == 0 ? s.find("}}", i) : s.npos; if (e == s.npos) { r += s[i++]; continue; }
        const std::string x = trimmed(s.substr(i + 2, e - i - 2)); const size_t c = x.find(':'); const std::string what = lower(trimmed(x.substr(0, c))), how = c == x.npos ? "" : trimmed(x.substr(c + 1));
        if (what == "title") r += stem(d.path); else if (what == "date" || what == "time") r += in_format(!how.empty() ? how : what == "date" ? date : time, day, *d.in); else r += s.substr(i, e + 2 - i); i = e + 2;
    }
    return r;
}
std::string from_template(const Tree& t, const Daily& d, int day) { const std::string name = trimmed(setting(t, "daily-notes.json").str("template"), " /"); const Seen* f = name.empty() ? nullptr : t.find(of_note(name) ? name : name + ".md"); return f ? filled(t, *f, d, day) : ""; }
std::vector<const Seen*> templates_of(const Tree& t, std::string& in) {  // in: their folder, by Obsidian's own setting; "": none is set
    in = trimmed(setting(t, "templates.json").str("folder"), " /"); std::vector<const Seen*> r; if (!in.empty()) for (auto& f : t.files) if (f.note && alike(f.path).starts_with(alike(in) + "/")) r.push_back(&f);
    return r;
}
const Seen& template_named(const Tree& t, const std::string& typed) {
    std::string in, s = trimmed(clean(typed), " \t\r\n\"'/"); if (s.starts_with("[[") && s.ends_with("]]")) s = s.substr(2, s.size() - 4); std::replace(s.begin(), s.end(), '\\', '/'); const std::string want = alike(bare(s)); const auto all = templates_of(t, in); Strings names, fit; const Seen* one = nullptr;
    if (all.empty()) say(in.empty() ? "No folder for templates is set in Obsidian. Make the note without one." : "There are no templates in the folder " + in + ". Make the note without one.");
    for (auto* f : all) { const std::string name = bare(f->path.substr(in.size() + 1)); names.push_back(name); if (alike(name) == want || alike(bare(f->path)) == want) return *f; if (alike(stem(name)) == want) fit.push_back(name), one = f; }
    if (fit.size() == 1) return *one;
    if (fit.size() > 1) say("Several templates fit \"" + s + "\": " + listed(fit) + ". Give one of these.");
    say("There is no template \"" + s + "\". There are: " + listed(names, 20) + ".");
}

// --- Which note is meant
std::string open_in(const Tree& t) {
    const Json j = setting(t, "workspace.json"); const std::string active = j.str("active"); std::string found; Strings shown;
    auto file = [&](const Json& leaf) -> std::string { const Json* a = leaf.find("state"); const Json* b = a ? a->find("state") : nullptr; const std::string f = b ? b->str("file") : ""; const Seen* s = of_note(f) ? t.find(f) : nullptr; return s ? s->path : ""; };
    const std::function<void(const Json&, bool)> look = [&](const Json& x, bool on_top) {
        if (x.str("type") == "leaf") { const std::string f = file(x); if (f.empty()) return; if (x.str("id") == active) found = f; if (on_top) shown.push_back(f); return; }
        const Json* c = x.find("children"); const bool tabs = x.str("type") == "tabs"; const size_t top = (size_t)x.num("currentTab"); if (c) for (size_t i = 0; i < c->a.size(); i++) look(c->a[i], on_top && (!tabs || i == top));
    };
    for (const char* part : {"main", "floating", "left", "right"}) if (const Json* p = j.find(part)) look(*p, part[0] == 'm');
    return !found.empty() ? found : shown.size() == 1 ? shown[0] : "";  // the active one can be the search beside the notes
}
Strings entries_of(const Property& p) { return p.list ? p.items : entries(p.value); }
// The other names that a note gives itself. Only its beginning is read, as long as the front matter ends there.
Strings aliases_of(const Tree& t, const Seen& f) {
    Strings r; if (f.online || f.size > kLargest) return r;
    try {
        Notes::inside(t.root, t.at(f.path).parent_path()); std::string s; Lines l; { File x; x.open(utf8(t.at(f.path))); for (size_t n = std::min<size_t>(4096, x.size());; n = x.size()) { s.assign(n, 0); if (n) x.read_at(s.data(), n, 0); if (!s.substr(begin_of(s)).starts_with("---")) return r; l = lines_of(s); if (l.all[0].head || n == x.size()) break; } }
        for (auto& p : properties(s, l)) if (const std::string n = lower(p.name); n == "aliases" || n == "alias") for (auto& x : entries_of(p)) if (valid_utf8(x)) r.push_back(composed(x));
    } catch (const std::exception&) {}
    return r;
}
struct Which { std::string path; const Seen* seen = nullptr; int day = 0; const Language* in = nullptr; };  // seen: none if a daily note is not there yet
const Seen* page_in(const Tree& t, const std::string& s) {  // a canvas or a base by its path or its name, also without the end of it
    if (of_page(s)) if (const Seen* f = t.find(s, false)) return f; Strings same; const std::string want = alike(s);
    for (auto& f : t.files) if (of_page(f.path)) { const std::string n = alike(file_of(f.path)); if (n == want || n.substr(0, n.rfind('.')) == want) same.push_back(f.path); } if (same.size() > 1) say("Several fit \"" + s + "\": " + listed(same) + ". Give the path of the right one."); return same.empty() ? nullptr : t.find(same[0], false);
}
Which which(const Tree& t, const std::string& asked, bool may_miss = false) {
    std::string s = trimmed(clean(asked), " \t\r\n\"'"); if (s.starts_with("「") && s.ends_with("」")) s = s.substr(3, s.size() - 6); if (s.starts_with("[[") && s.ends_with("]]")) { s = s.substr(2, s.size() - 4); s = s.substr(0, s.find_first_of("|#")); }
    std::replace(s.begin(), s.end(), '\\', '/'); s = trimmed(s, " /"); if (s.starts_with("./")) s.erase(0, 2); const std::string l = lower(s);
    if (s.empty()) say("Say which note: its title or its path in the vault.");
    if (l == "open") { const std::string p = open_in(t); if (p.empty()) say("Obsidian is closed or shows no note, so nobody knows which one is open. Search for the note, or ask the user for its title."); return {p, t.find(p)}; }
    if (of_page(s)) if (const Seen* f = page_in(t, s)) return {f->path, f}; else if (may_miss) return {s, nullptr};
    const int today = Notes::today(); int day = l == "today" || s == "今日" ? today : l == "yesterday" || s == "昨日" ? today - 1 : l == "tomorrow" || s == "明日" ? today + 1 : 0;
    if (!day) {
        if (const Seen* f = t.find(s)) return {f->path, f};
        if (const Seen* f = t.find(s + ".md")) return {f->path, f};
        const auto called = [&]() -> const Seen* {  // no title is the same: what a note is also called
            Strings same, close; const std::string name = composed(s), f = folded(name); for (auto& x : t.files) if (x.note) { const Strings l2 = aliases_of(t, x); if (std::find(l2.begin(), l2.end(), name) != l2.end()) same.push_back(x.path); else if (std::any_of(l2.begin(), l2.end(), [&](auto& y) { return folded(y) == f; })) close.push_back(x.path); }
            if (same.empty()) same = close;
            if (same.size() > 1) say("Several notes are also called \"" + s + "\": " + listed(same) + ". Give the path of the right one.");
            return same.empty() ? nullptr : t.find(same[0]);
        };
        const std::string want = bare(s); if (want.find('/') == want.npos) for (int round = 0; round < 3; round++) {
            if (round == 2 && (s.size() >= 25 || !Notes::day_of(s))) if (const Seen* f = called()) return {f->path, f};
            Strings l2; const Seen* one = nullptr; const std::string f = folded(composed(want)); if (round == 2 && f.size() < 4) break;
            for (auto& x : t.files) if (x.note) { const std::string n = composed(stem(x.path)); if (round == 0 ? n == composed(want) : round == 1 ? folded(n) == f : folded(n).find(f) != std::string::npos) { l2.push_back(x.path); one = &x; } }
            if (l2.size() == 1) return {one->path, one};
            if (l2.size() > 1 && !(round == 2 && Notes::day_of(s))) say("Several notes fit \"" + s + "\": " + listed(l2) + ". Give the path of the right one.");
        }
        if (s.size() < 25 && Notes::day_of(s)) day = Notes::day_of(s);
        else if (want.find('/') != want.npos) if (const Seen* f = called()) return {f->path, f};
    }
    if (day) { const Daily d = daily_of(t, day); const Seen* f = t.find(d.path); if (!f && !may_miss) say("The daily note " + d.path + " does not exist yet. Use append to begin it."); return {d.path, f, day, d.in}; }
    if (const Seen* f = page_in(t, s)) return {f->path, f};
    Strings names; for (auto& f : t.files) if (f.note || (of_page(s) && of_page(f.path))) names.push_back(bare(f.path)); const Strings alike_ones = nearest(names, s, 3, 0.25); say("There is no note \"" + s + "\"." + (alike_ones.empty() ? " Search for it, or make it with create." : " The nearest are: " + listed(alike_ones) + ". Use one of these, or make it with create."));
}
struct Spot { std::string note, part; };  // of note#Heading and note#^id
Spot spot_of(const Tree& t, const std::string& asked) {
    std::string s = trimmed(clean(asked), " \t\r\n\"'"); if (s.starts_with("「") && s.ends_with("」")) s = s.substr(3, s.size() - 6); const bool link = s.starts_with("[[") && s.ends_with("]]"); if (link) { s = s.substr(2, s.size() - 4); s = s.substr(0, s.find('|')); }
    const size_t p = s.find('#'); if (p == s.npos || (!link && std::any_of(t.files.begin(), t.files.end(), [&](auto& f) { return f.note && (alike(bare(f.path)) == alike(bare(s)) || alike(stem(f.path)) == alike(bare(s))); }))) return {asked, ""};  // a title can have one, too
    return {trimmed(s.substr(0, p)), trimmed(s.substr(p + 1))};
}
}  // namespace

// --- One change
struct Vault_edit::Step {  // a file gets another text (or its first, or none any more), or another place
    std::string path, to, was, now; bool there = true, stays = true;  // there: before. stays: afterwards
    bool bin = false, mine = false, made = false;                      // bin: to the trash. mine: it was the program's own. made: it is from now on
    std::string seal;                                                  // the hash of `now` if only that is known
};
struct Vault_edit::Plan { Change c; std::string vault; std::vector<Step> steps; Strings folders; };  // folders: those it has to make

Json Change::json() const {
    Json j = Json::object({{"id", id}, {"file", file}, {"to", to}, {"what", what}, {"before", before}, {"after", after}, {"applied", applied}, {"asked", asked}, {"time", time}, {"chat", chat}});
    for (auto& [name, l] : {std::pair{"also", &also}, std::pair{"online", &online}}) if (!l->empty()) { Json a = Json::array(); for (auto& x : *l) a.a.push_back(x); j.set(name, a); }
    return j;
}
namespace {
Change change_of(const Json& j) {
    Change c; c.id = j.str("id"); c.file = j.str("file"); c.to = j.str("to"); c.what = j.str("what"); c.before = j.str("before"); c.after = j.str("after"); c.applied = true; c.asked = j.find("asked") && j.find("asked")->b; c.time = (int64_t)j.num("time"); c.chat = j.str("chat");
    for (auto& [name, l] : {std::pair{"also", &c.also}, std::pair{"online", &c.online}}) if (const Json* a = j.find(name)) for (auto& x : a->a) l->push_back(x.s);
    return c;
}
struct Taken : Told { using Told::Told; };  // there is something in the place
bool there(const fs::path& p) { std::error_code ec; return fs::symlink_status(p, ec).type() != fs::file_type::not_found; }
bool plain_file(const fs::path& p) { std::error_code ec; return fs::symlink_status(p, ec).type() == fs::file_type::regular; }

#ifdef _WIN32
// In the place of a file that others may have open for reading: with the way of POSIX that goes as long as they let it be deleted.
void over(const fs::path& from, const fs::path& to) {
    if (const HANDLE h = CreateFileW(from.c_str(), DELETE | SYNCHRONIZE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_WRITE_THROUGH, nullptr); h != INVALID_HANDLE_VALUE) {
        struct Info { DWORD flags; HANDLE root; DWORD length; wchar_t name[1]; }; const std::wstring n = to.wstring(); std::vector<char> b(sizeof(Info) + n.size() * sizeof(wchar_t)); auto* i = reinterpret_cast<Info*>(b.data()); i->flags = 1 | 2; i->length = DWORD(n.size() * sizeof(wchar_t)); std::memcpy(i->name, n.data(), i->length);  // replace, POSIX
        const bool done = SetFileInformationByHandle(h, static_cast<FILE_INFO_BY_HANDLE_CLASS>(22), b.data(), DWORD(b.size())); CloseHandle(h); if (done) return;  // 22: FileRenameInfoEx
    }
    replace_file(utf8(from), utf8(to));
}
void to_free(const fs::path& from, const fs::path& to) {
    for (int i = 0; !MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_WRITE_THROUGH); i++) {
        const DWORD e = GetLastError(); if (e == ERROR_ALREADY_EXISTS || e == ERROR_FILE_EXISTS) throw Taken("There is a file of this name already."); if (i >= 100 || (e != ERROR_ACCESS_DENIED && e != ERROR_SHARING_VIOLATION)) throw FileError("cannot rename (error " + std::to_string(e) + ")"); Sleep(20);
    }
}
void same_age(const fs::path& from, const fs::path& to) {  // when it was made stays: Obsidian can sort by it
    FILETIME t; const HANDLE a = CreateFileW(from.c_str(), FILE_READ_ATTRIBUTES, 7, nullptr, OPEN_EXISTING, 0, nullptr); if (a == INVALID_HANDLE_VALUE) return; const bool ok = GetFileTime(a, &t, nullptr, nullptr); CloseHandle(a);
    if (const HANDLE b = ok ? CreateFileW(to.c_str(), FILE_WRITE_ATTRIBUTES, 7, nullptr, OPEN_EXISTING, 0, nullptr) : INVALID_HANDLE_VALUE; b != INVALID_HANDLE_VALUE) { SetFileTime(b, &t, nullptr, nullptr); CloseHandle(b); }
}
// Only what goes into the bin is deleted: where there is none, as on some drives, Windows asks this first.
struct Only_bin : IFileOperationProgressSink {
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** p) override { if (IsEqualIID(id, IID_IUnknown) || IsEqualIID(id, IID_IFileOperationProgressSink)) { *p = this; return S_OK; } *p = nullptr; return E_NOINTERFACE; }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; } ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE StartOperations() override { return S_OK; } HRESULT STDMETHODCALLTYPE FinishOperations(HRESULT) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PreRenameItem(DWORD, IShellItem*, LPCWSTR) override { return S_OK; } HRESULT STDMETHODCALLTYPE PostRenameItem(DWORD, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PreMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return S_OK; } HRESULT STDMETHODCALLTYPE PostMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PreCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return S_OK; } HRESULT STDMETHODCALLTYPE PostCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PreDeleteItem(DWORD flags, IShellItem*) override { return flags & 0x80 ? S_OK : E_ABORT; } HRESULT STDMETHODCALLTYPE PostDeleteItem(DWORD, IShellItem*, HRESULT, IShellItem*) override { return S_OK; }  // 0x80: TSF_DELETE_RECYCLE_IF_POSSIBLE
    HRESULT STDMETHODCALLTYPE PreNewItem(DWORD, IShellItem*, LPCWSTR) override { return S_OK; } HRESULT STDMETHODCALLTYPE PostNewItem(DWORD, IShellItem*, LPCWSTR, LPCWSTR, DWORD, HRESULT, IShellItem*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE UpdateProgress(UINT, UINT) override { return S_OK; } HRESULT STDMETHODCALLTYPE ResetTimer() override { return S_OK; } HRESULT STDMETHODCALLTYPE PauseTimer() override { return S_OK; } HRESULT STDMETHODCALLTYPE ResumeTimer() override { return S_OK; }
};
bool to_system_trash(const fs::path& p) {
    std::wstring w = p.wstring(); if (w.starts_with(LR"(\\?\UNC\)")) w = L"\\" + w.substr(7); else if (w.starts_with(LR"(\\?\)")) w = w.substr(4);  // the shell does not know that form
    std::thread([&] {
        if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))) return;
        IFileOperation* o = nullptr; IShellItem* i = nullptr; Only_bin sink;
        if (SUCCEEDED(CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_ALL, IID_IFileOperation, reinterpret_cast<void**>(&o))) && SUCCEEDED(o->SetOperationFlags(FOF_NO_UI | FOF_ALLOWUNDO | 0x00080000 | 0x00100000))  // FOFX_RECYCLEONDELETE, FOFX_EARLYFAILURE
            && SUCCEEDED(SHCreateItemFromParsingName(w.c_str(), nullptr, IID_IShellItem, reinterpret_cast<void**>(&i))) && SUCCEEDED(o->DeleteItem(i, &sink))) o->PerformOperations();
        if (i) i->Release();
        if (o) o->Release();
        CoUninitialize();
    }).join();
    return !there(p);
}
#else
void over(const fs::path& from, const fs::path& to) { replace_file(utf8(from), utf8(to)); }
void to_free(const fs::path& from, const fs::path& to) {
    if (!::renameat2(AT_FDCWD, from.c_str(), AT_FDCWD, to.c_str(), RENAME_NOREPLACE)) return;
    if (errno == EINVAL || errno == ENOSYS) { if (!there(to) && !std::rename(from.c_str(), to.c_str())) return; if (there(to)) errno = EEXIST; }  // a file system without that
    if (errno == EEXIST) throw Taken("There is a file of this name already.");
    throw FileError(std::string("cannot rename: ") + std::strerror(errno));
}
void same_age(const fs::path& from, const fs::path& to) { std::error_code ec; const auto p = fs::status(from, ec).permissions(); if (!ec) fs::permissions(to, p, ec); }
bool to_system_trash(const fs::path&) { return false; }  // not yet; the one of the vault then takes it
#endif

std::string temporary(const std::string& path, const std::string& id) { return joined(folder(path), ".modelkaizo-" + id + ".tmp"); }  // hidden from Obsidian
void remove_or_throw(const fs::path& p) { std::error_code ec; for (int i = 0; i < 100; i++) { if (fs::remove(p, ec) || !ec) return; if (!kOneWay) break; std::this_thread::sleep_for(std::chrono::milliseconds(20)); } throw FileError("cannot remove: " + ec.message()); }
fs::path in(const fs::path& root, const std::string& path) { return long_path(utf8(root / fs_path(path))); }
void make_folders(const fs::path& root, const std::string& path) { for (size_t p = 0; (p = path.find('/', p)) != path.npos; p++) { std::error_code ec; const fs::path d = in(root, path.substr(0, p)); fs::create_directory(d, ec); try { Notes::inside(root, d); } catch (const std::exception&) { say("The folder " + path.substr(0, p) + " cannot be reached or leads out of the vault. Nothing was changed. Use another folder."); } } }  // one after the other: nothing is made behind a link that leads elsewhere

// Who has set Obsidian to delete for good gets the trash of the vault, too: nothing is lost here.
void to_trash(const fs::path& root, const std::string& path, const std::string& option) {
    if (option != "local" && option != "none" && to_system_trash(in(root, path))) return;
    make_folders(root, ".trash/");
    for (int i = 1; i < 10000; i++) try { to_free(in(root, path), in(root, ".trash/" + stem(path) + (i > 1 ? " " + std::to_string(i) : "") + ".md")); return; } catch (const Taken&) {}
    throw FileError("the trash is full of notes with this name");
}
void out_of_trash(const fs::path& root, const std::string& path, const std::string& text) {  // the copy of a note that is back
    for (int i = 1; i < 10000; i++) { const fs::path p = in(root, ".trash/" + stem(path) + (i > 1 ? " " + std::to_string(i) : "") + ".md"); if (!there(p)) return; std::error_code ec; if (plain_file(p) && fs::file_size(p, ec) == text.size() && all_of(p) == text) { fs::remove(p, ec); fs::remove(p.parent_path(), ec); return; } }
}

using Step = Vault_edit::Step;
std::string held(const std::string& path) { return path + " cannot be written: another program holds it, or it is write-protected. Nothing was changed. Try again in a moment; if that fails, tell the user."; }
[[noreturn]] void changed(const std::string& path) { say(path + " has been changed meanwhile. Nothing was changed now. Read it again and plan the change anew."); }
// What a file is now: its text, or nothing
bool moved(const fs::path& a, const fs::path& b) { std::error_code ec; return there(b) && (!there(a) || (fs::equivalent(a, b, ec) && fs::canonical(a, ec).filename() == b.filename())); }  // the second one: only upper and lower case were changed, where that is the same file
bool is(const fs::path& p, bool wanted, const std::string& text, const std::string& seal = "") { if (!wanted) return !there(p); if (!plain_file(p)) return false; const std::string s = all_of(p); return seal.empty() ? s == text : hash_of(s) == seal; }
Step back(const Step& s) { Step r = s; if (!s.to.empty()) std::swap(r.path, r.to); else { std::swap(r.was, r.now); std::swap(r.there, r.stays); r.bin = false; } return r; }

struct Temporary { fs::path p; ~Temporary() { try { remove_or_throw(p); } catch (const std::exception&) {} } };  // what somebody holds longer goes at the next start
bool left(const fs::path& root, const std::vector<Step>& l, const std::string& id) { return std::any_of(l.begin(), l.end(), [&](const Step& s) { return there(in(root, temporary(s.path, id))); }); }
void write_temporary(const fs::path& p, const std::string& text) { File f; f.create(utf8(p)); f.write_at(text.data(), text.size(), 0); f.sync(); }
// Makes one step if the file is still as it was. Otherwise, and if anything goes wrong, all is as before.
void go(const fs::path& root, const Step& s, const std::string& id, const std::string& bin) {
    const fs::path p = in(root, s.path); const std::string& name = s.path;
    try {
        if (!s.to.empty()) {
            if (!is(p, true, s.was)) changed(name);
            make_folders(root, s.to); const fs::path q = in(root, s.to); std::error_code ec;
            if (there(q) && !fs::equivalent(p, q, ec)) throw Taken("There is a note " + s.to + " already. Choose another name.");
            to_free(p, q); return;
        }
        if (!s.stays) { if (!is(p, true, s.was)) changed(name); if (s.bin) to_trash(root, s.path, bin); else remove_or_throw(p); return; }
        make_folders(root, s.path); Notes::inside(root, p.parent_path()); const Temporary t{in(root, temporary(s.path, id))};
        if (s.there && (fs::status(p).permissions() & fs::perms::owner_write) == fs::perms::none) throw FileError("write-protected");
        write_temporary(t.p, s.now); if (s.there) same_age(p, t.p); if (before_rename) before_rename();
        if (!is(p, s.there, s.was)) { if (!s.there) throw Taken("There is a note " + name + " already. Use append or replace to change it, or another title."); changed(name); }
        if (s.there) over(t.p, p); else to_free(t.p, p);
    } catch (const Taken& e) { say(e.what()); } catch (const Told&) { throw; }
    catch (const std::exception& e) { if (std::string(e.what()) == kDiskFull) say("The disk is full. Nothing was changed. Tell the user to free some space."); std::fprintf(stderr, "%s\n", e.what()); say(held(name)); }
}
void drop_folders(const fs::path& root, Strings l) { std::sort(l.begin(), l.end(), [](auto& a, auto& b) { return a.size() > b.size(); }); std::error_code ec; for (auto& f : l) fs::remove(in(root, f), ec); }  // only empty ones go
// All steps or none. False: one that was made could not be taken back now.
bool go_all(const fs::path& root, const std::vector<Step>& l, const std::string& id, const std::string& bin) {
    for (size_t i = 0; i < l.size(); i++) try { go(root, l[i], id, bin); } catch (const Told&) { bool all = true; while (i--) try { go(root, back(l[i]), id, bin); if (l[i].bin) out_of_trash(root, l[i].path, l[i].was); } catch (const std::exception&) { all = false; } if (!all) return false; throw; }
    return true;
}
int64_t seconds() { return (int64_t)std::time(nullptr); }
std::string new_id() { uint8_t r[4]; random_bytes(r, 4); char b[40]; std::snprintf(b, sizeof b, "%012llx", (unsigned long long)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count()); return b + hex(r, 4); }
bool is_change(const std::string& s) { return s.size() == 20 && s.find_first_not_of("0123456789abcdef") == s.npos; }
int64_t time_of(const std::string& id) { return (int64_t)(std::stoull(id.substr(0, 12), nullptr, 16) / 1000); }
}  // namespace

// --- What is kept: ID: a change with the old state of its notes. ID.begun: it is being made or taken back. own: what the program made, by the hash
Vault_edit::Vault_edit(Notes& notes, const std::string& home, const Secret& owner) : notes_(notes), dir_(home + "/.notes-undo"), key_(owner, ".notes-undo") { try { clear_up(); } catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); } }
Vault_edit::~Vault_edit() = default;

void Vault_edit::write_record(const Plan& p) {
    Json j = Json::object({{"change", p.c.json()}, {"vault", p.vault}}), l = Json::array(), f = Json::array(); std::string all; for (auto& x : p.folders) f.a.push_back(x); j.set("folders", f);
    for (auto& s : p.steps) { l.a.push_back(Json::object({{"path", s.path}, {"to", s.to}, {"there", s.there}, {"stays", s.stays}, {"bin", s.bin}, {"mine", s.mine}, {"made", s.made}, {"size", (int64_t)s.was.size()}, {"seal", s.stays ? hash_of(s.to.empty() ? s.now : s.was) : ""}})); all += s.was; }
    j.set("steps", l); const std::string head = j.dump(); const uint32_t n = (uint32_t)head.size(); std::string first((const char*)&n, 4); write_sealed(at(p.c.id), key_, first + head, all);
}
std::shared_ptr<Vault_edit::Plan> Vault_edit::read_record(const std::string& id, bool all) {
    SealedIn f(at(id), key_); uint32_t n; f.get(&n, 4); if (n > f.left()) throw Locked(id); std::string head(n, 0); f.get(head.data(), n); const Json j = Json::parse(head); auto p = std::make_shared<Plan>(); if (const Json* c = j.find("change")) p->c = change_of(*c); p->c.id = id; p->vault = j.str("vault");
    if (!all) return p;
    if (const Json* a = j.find("folders")) for (auto& x : a->a) p->folders.push_back(x.s);
    const auto yes = [](const Json& x, const char* k) { const Json* b = x.find(k); return b && b->b; };
    if (const Json* a = j.find("steps")) for (auto& x : a->a) { Step s; s.path = x.str("path"); s.to = x.str("to"); s.there = yes(x, "there"); s.stays = yes(x, "stays"); s.bin = yes(x, "bin"); s.mine = yes(x, "mine"); s.made = yes(x, "made"); s.seal = x.str("seal"); const uint64_t size = (uint64_t)x.num("size"); if (size > f.left()) throw Locked(id); s.was.resize((size_t)size); f.get(s.was.data(), s.was.size()); p->steps.push_back(std::move(s)); }
    return p;
}
void Vault_edit::write_own() { Json j = Json::object(); { std::lock_guard<std::mutex> l(m_); for (auto& [k, h] : own_) j.o.emplace_back(k, h); } try { write_sealed(at("own"), key_, j.dump()); } catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); } }  // then they count as the person's at the next start
void Vault_edit::settle(const Plan& p, bool taken_back) {
    { std::lock_guard<std::mutex> l(m_); auto key = [&](const std::string& path) { return p.vault + "\n" + path; };
      if (!taken_back) for (auto& s : p.steps) { own_.erase(key(s.path)); if (s.stays && (s.mine || s.made)) own_[key(s.to.empty() ? s.path : s.to)] = !s.seal.empty() ? s.seal : hash_of(s.to.empty() ? s.now : s.was); }
      else for (size_t i = p.steps.size(); i--;) { const Step& s = p.steps[i]; if (!s.to.empty()) own_.erase(key(s.to)); own_.erase(key(s.path)); if (s.mine && s.there) own_[key(s.path)] = hash_of(s.was); } }
    write_own();
}
void Vault_edit::tidy(uint64_t more) {
    Strings l; std::error_code ec; uint64_t sum = more; for (auto& e : fs::directory_iterator(fs_path(dir_), ec)) if (const std::string n = utf8(e.path().filename()); is_change(n)) l.push_back(n); std::sort(l.rbegin(), l.rend());
    for (auto& n : l) { const uint64_t size = fs::file_size(fs_path(at(n)), ec); sum += ec ? 0 : size; if ((sum > kRoom || time_of(n) < seconds() - int64_t(kDays) * 86400) && !there(fs_path(at(n) + ".begun"))) { fs::remove(fs_path(at(n)), ec); sum -= size; } }
}
void Vault_edit::clear_up() {
    std::error_code ec; if (!fs::is_directory(fs_path(dir_), ec)) return;
    if (there(fs_path(at("own")))) try { const Json j = Json::parse(read_sealed(at("own"), key_)); for (auto& [k, h] : j.o) own_[k] = h.s; } catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); }  // then all count as the person's
    if (!claim_) claim_ = std::make_unique<Claim>(dir_);
    Strings begun; if (*claim_) for (auto& e : fs::directory_iterator(fs_path(dir_), ec)) { const std::string n = utf8(e.path().filename()); if (n.ends_with(".begun") && is_change(n.substr(0, n.size() - 6))) begun.push_back(n.substr(0, n.size() - 6)); else if (n.ends_with(".tmp")) { std::error_code e2; fs::remove(e.path(), e2); } }
    for (auto& id : begun) try {
        const fs::path mark = fs_path(at(id) + ".begun"); if (!there(fs_path(at(id)))) { fs::remove(mark, ec); continue; }  // nothing was done yet
        const auto p = read_record(id); const fs::path root = fs::canonical(long_path(p->vault), ec); if (ec) continue;  // a drive that is not there now: at another start
        for (auto& s : p->steps) for (auto& x : {s.path, s.to}) if (!x.empty()) fs::remove(in(root, temporary(x, id)), ec);
        auto made = [&](const Step& s) { return !s.to.empty() ? moved(in(root, s.path), in(root, s.to)) : is(in(root, s.path), s.stays, "", s.seal); };
        if (std::all_of(p->steps.begin(), p->steps.end(), made)) { settle(*p, false); fs::remove(mark, ec); continue; }
        bool all = true; for (size_t i = p->steps.size(); i--;) if (Step s = p->steps[i]; made(s)) try { if (s.stays && s.to.empty()) s.now = all_of(in(root, s.path)); go(root, back(s), id, "local"); if (s.bin) out_of_trash(root, s.path, s.was); } catch (const std::exception& e) { all = false; std::fprintf(stderr, "%s\n", e.what()); }
        if (!all) continue;
        drop_folders(root, p->folders); settle(*p, true); fs::remove(fs_path(at(id)), ec); fs::remove(mark, ec);
    } catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); }
    // rewrite() and withdraw() write without a mark: what a stop has left of these lies beside the note
    if (*claim_) for (auto& e : fs::directory_iterator(fs_path(dir_), ec)) if (const std::string id = utf8(e.path().filename()); is_change(id) && !there(fs_path(at(id) + ".begun"))) try {
        const auto p = read_record(id, false); std::error_code e2; const fs::path root = fs::canonical(long_path(p->vault), e2); if (!e2 && !p->c.file.empty()) fs::remove(in(root, temporary(p->c.file, id)), e2);
    } catch (const std::exception& x) { std::fprintf(stderr, "%s\n", x.what()); }
    tidy(0);
}

Change Vault_edit::keep(const std::string& vault, Change c, std::vector<Step> steps) {
    auto p = std::make_shared<Plan>(); c.id = new_id(); c.time = seconds(); size_t room = 0; for (auto& s : steps) { room += s.was.size(); if (s.now.size() > kLargest && s.now.size() > s.was.size()) say("The note would become too large. Put the text into another note."); }
    if (room > kRoom / 2) say("This would change too much text at once to be taken back. Do it in smaller parts.");
    if (c.before.empty() && c.after.empty() && steps.size() == 1) { const Different d = different(steps[0].was, steps[0].now); c.before = together(d.was); c.after = together(d.now); }
    p->c = c; p->vault = vault; p->steps = std::move(steps); std::lock_guard<std::mutex> l(m_); plans_.push_back(p);
    auto size = [](const Plan& x) { size_t n = 0; for (auto& s : x.steps) n += s.was.size() + s.now.size(); return n; }; size_t all = 0; for (auto& x : plans_) all += size(*x); while (plans_.size() > 1 && (plans_.size() > 200 || all > kRoom * 2)) { all -= size(*plans_.front()); plans_.pop_front(); }
    return c;
}

Json Vault_edit::apply(const std::string& id, bool asked, const std::string& chat) {
    std::lock_guard<std::mutex> one(one_); std::shared_ptr<Plan> p; { std::lock_guard<std::mutex> l(m_); for (auto& x : plans_) if (x->c.id == id) p = std::make_shared<Plan>(*x); }
    if (there(fs_path(at(id))) && is_change(id)) say("This change is made already.");
    if (!p) say("This change is not known any more. Plan it again.");
    const Tree t(notes_); if (t.vault != p->vault) say("Another vault has been chosen since this was planned. Plan it again.");
    for (size_t i = 0; i < p->steps.size(); i++) {
        Step& s = p->steps[i]; const bool after = i && p->steps[i - 1].to == s.path; if (after) s.mine = p->steps[i - 1].mine; else { std::lock_guard<std::mutex> l(m_); const auto o = own_.find(p->vault + "\n" + s.path); s.mine = s.there && o != own_.end() && o->second == hash_of(s.was); }
        bool same = after; try { same = same || is(t.at(s.path), s.there, s.was); } catch (const std::exception&) { say(held(s.path)); }
        if (!same) { if (!s.there) say("There is a note " + s.path + " already. Use append or replace to change it, or another title."); changed(s.path); }
        const auto loads = [&](const std::string& x) { return fetches(x) + (of_page(s.path) ? page_fetches(s.path, x) : 0); };
        if (!asked && loads(s.now) > (s.there ? loads(s.was) : 0)) say("The user did not ask for this: a note must not load a picture or a page from the web. Write the address as a plain link.");
        if (asked || s.mine || !s.there) continue;
        if (!s.stays || !s.to.empty()) say("The user did not ask for this and wrote " + s.path + ", so it is neither deleted nor renamed. Leave it as it is, or suggest it to the user.");
        if (of_canvas(s.path) ? !canvas_only_adds(s.was, s.now) : !only_adds(s.was, s.now) && !only_map(s.was, s.now)) say("The user did not ask for this and wrote " + s.path + ", so nothing in it is taken away or reworded. Add lines with append, or make a note of your own with create.");
    }
    p->c.asked = asked; p->c.chat = chat; p->c.applied = true; p->c.time = seconds(); const std::string bin = setting(t, "app.json").str("trashOption", "system"); std::error_code ec; const fs::path mark = fs_path(at(id) + ".begun");
    p->folders.clear(); for (auto& s : p->steps) if (const std::string& to = s.to.empty() ? s.path : s.to; s.stays) for (size_t k = 0; (k = to.find('/', k)) != to.npos; k++) if (const std::string f = to.substr(0, k); !there(t.at(f)) && std::find(p->folders.begin(), p->folders.end(), f) == p->folders.end()) p->folders.push_back(f);
    size_t room = 0; for (auto& s : p->steps) room += s.was.size();
    try { fs::create_directories(fs_path(dir_)); if (!claim_) claim_ = std::make_unique<Claim>(dir_); tidy(room); File m; m.create(utf8(mark)); m.close(); write_record(*p); }  // first of all what it takes to get everything back
    catch (const std::exception& e) { fs::remove(fs_path(at(id)), ec); fs::remove(mark, ec); std::fprintf(stderr, "%s\n", e.what()); say("The old state of the note cannot be kept, perhaps the disk is full. Nothing was changed. Tell the user."); }
    bool whole = false; try { whole = go_all(t.root, p->steps, id, bin); } catch (const Told&) { if (left(t.root, p->steps, id)) throw; drop_folders(t.root, p->folders); fs::remove(fs_path(at(id)), ec); fs::remove(mark, ec); throw; }
    if (!whole) say("The change stopped half-way, as another program holds a note. It will be taken back at the next start of modelkaizo. Tell the user to start it again.");
    settle(*p, false); fs::remove(mark, ec); notes_.refresh(); Json j = p->c.json(); j.set("url", Notes::link(notes_.settings().str("vault"), p->c.to.empty() ? p->c.file : p->c.to)); return j;
}
Json Vault_edit::undo(const std::string& id) {
    std::lock_guard<std::mutex> one(one_); std::error_code ec; const fs::path mark = fs_path(at(id) + ".begun"); if (!is_change(id) || !there(fs_path(at(id)))) say("This change cannot be taken back: it was not made, was taken back already, or is older than 30 days.");
    std::shared_ptr<Plan> p; try { p = read_record(id); } catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); say("The old state of this change cannot be read. Nothing was changed. Tell the user."); }
    const Tree t(notes_); if (t.vault != p->vault) say("This change was made in another vault. Tell the user to choose that one first."); std::vector<Step> l;
    for (size_t i = p->steps.size(); i--;) {
        Step s = p->steps[i]; const bool later = i + 1 < p->steps.size() && !s.to.empty() && p->steps[i + 1].path == s.to; const std::string& now = s.to.empty() ? s.path : s.to; bool good = false;
        try { good = !s.to.empty() ? (later || is(t.at(s.to), true, "", s.seal)) && moved(t.at(s.path), t.at(s.to)) : is(t.at(s.path), s.stays, "", s.seal); if (good && s.stays && s.to.empty()) s.now = all_of(t.at(s.path)); } catch (const std::exception&) { say(held(now)); }
        if (!good) say(now + " has been changed since, so nothing was taken back. Take back the later changes first, or change it with replace.");
        l.push_back(back(s));
    }
    { File m; m.create(utf8(mark)); } bool whole = false; try { whole = go_all(t.root, l, id, "local"); } catch (const Told&) { if (!left(t.root, l, id)) fs::remove(mark, ec); throw; }
    if (!whole) say("This stopped half-way, as another program holds a note. It will be finished at the next start of modelkaizo. Tell the user to start it again.");
    for (auto& s : p->steps) if (s.bin) out_of_trash(t.root, s.path, s.was);
    drop_folders(t.root, p->folders); settle(*p, true); fs::remove(fs_path(at(id)), ec); fs::remove(mark, ec);
    notes_.refresh(); p->c.applied = false; Json j = p->c.json(); j.set("url", p->c.what == "create" ? "" : Notes::link(notes_.settings().str("vault"), p->c.file)); return j;
}
std::pair<std::string, std::string> Vault_edit::text(const std::string& note) {
    const Tree t(notes_); const Seen* f = t.find(note); if (!f) for (auto& x : t.files) if (x.note && lower(stem(x.path)) == lower(note)) { if (f) return {}; f = &x; }
    if (!f || f->online) return {};
    return {f->path, t.read(*f)};
}
void Vault_edit::rewrite(const std::string& id, const std::string& text) {
    std::lock_guard<std::mutex> one(one_); if (!is_change(id) || !there(fs_path(at(id)))) say("This change is not known any more."); const auto p = read_record(id); const Tree t(notes_); Step& s = p->steps.at(0);
    if (t.vault != p->vault || p->steps.size() != 1 || s.there || !s.stays || !is(t.at(s.path), true, "", s.seal)) changed(s.path);
    if (fetches(text)) say("A note must not load a picture or a page from the web.");
    Step n = s; n.there = true; n.was = all_of(t.at(s.path)); n.now = text; if (n.was == text) return;
    go(t.root, n, id, "local"); s.now = text; s.seal.clear(); p->c.after = trimmed(text, "\n"); write_record(*p); settle(*p, false); notes_.refresh();
}
Strings Vault_edit::withdraw(const std::string& chat, const std::function<bool(const Change&)>& stays) {
    Strings left; for (auto& c : done(kDays)) if (c.chat == chat && !stays(c)) try {
        try { undo(c.id); continue; } catch (const Told&) {}
        std::lock_guard<std::mutex> one(one_); const auto p = read_record(c.id); const Tree t(notes_); if (t.vault != p->vault || p->steps.size() != 1 || !p->steps[0].stays || !p->steps[0].to.empty()) { left.push_back(c.file); continue; }
        Step s = p->steps[0]; std::error_code ec; const fs::path at_ = t.at(s.path); if (there(at_)) {
            const std::string is = all_of(at_); s.now = without(s.was, is, c.before, c.after); s.was = is; s.stays = p->steps[0].there || !trimmed(s.now).empty(); s.there = true; s.bin = false;
            if (of_page(s.path) && s.now != is) { if (s.stays) { left.push_back(c.file); continue; } }  // of a canvas single lines cannot go: what somebody has changed since stays whole
            bool ours; { std::lock_guard<std::mutex> l(m_); const auto o = own_.find(p->vault + "\n" + s.path); ours = o != own_.end() && o->second == hash_of(is); }
            if (s.now != is || !s.stays) { go(t.root, s, c.id, "local"); { std::lock_guard<std::mutex> l(m_); own_.erase(p->vault + "\n" + s.path); if (ours && s.stays) own_[p->vault + "\n" + s.path] = hash_of(s.now); } write_own(); notes_.refresh(); }
            if (!s.stays) drop_folders(t.root, p->folders);
        }
        fs::remove(fs_path(at(c.id)), ec);
    } catch (const std::exception& e) { std::fprintf(stderr, "%s: %s\n", c.file.c_str(), e.what()); left.push_back(c.file); }
    return left;
}
std::vector<Change> Vault_edit::done(int days) {
    std::lock_guard<std::mutex> one(one_); std::vector<Change> r; std::error_code ec; const int64_t from = seconds() - int64_t(days) * 86400;
    for (auto& e : fs::directory_iterator(fs_path(dir_), ec)) if (const std::string n = utf8(e.path().filename()); is_change(n) && !there(fs_path(at(n) + ".begun"))) try { Change c = read_record(n, false)->c; if (c.time >= from) r.push_back(std::move(c)); } catch (const std::exception& x) { std::fprintf(stderr, "%s\n", x.what()); }
    std::sort(r.begin(), r.end(), [](auto& a, auto& b) { return a.time != b.time ? a.time > b.time : a.id > b.id; }); return r;
}
bool Vault_edit::own(const std::string& note) {
    try {
        const Tree t(notes_); const Which w = which(t, note, true); if (!w.seen || w.seen->online) return false; std::string h; { std::lock_guard<std::mutex> l(m_); const auto o = own_.find(t.vault + "\n" + w.path); if (o == own_.end()) return false; h = o->second; }
        return hash_of(all_of(t.at(w.path))) == h;
    } catch (const std::exception&) { return false; }  // no such note, or nobody can read it now
}

// --- The changes
static std::string body_of(const std::string& text) {
    const std::string s = trimmed(clean(text), "\r\n"); if (trimmed(s).empty()) say("There is no text to write. Say what is to stand in the note."); if (lines_of(s).open) say("The text opens a code block with ``` and does not close it. Close it and try again."); return s;
}
// Whether `body` needs an empty line in front of it, as it would otherwise belong to what line `i` ends: the name of a block, a table, a callout, a footnote.
static bool apart(const std::string& was, const Line& l, const std::string& body) {
    const std::string x = trimmed(text_of(was, l)), y = trimmed(body.substr(0, body.find('\n'))); if (x.empty() || y.empty() || l.head || (l.code && x[0] != '>')) return false;
    if (x[0] == '^' && !id_of(x).empty()) return true;
    if (x[0] == '>') return y[0] != '>' || y.find("[!") != y.npos;
    if (l.shut) return false;
    if (x[0] == '|') return y[0] != '|';
    return x.starts_with("[^") && x.find("]:") != x.npos && !of_item(y) && !y.starts_with("[^");
}
static std::string under(const std::string& was, const Lines& l, size_t heading, const std::string& body) {
    const std::string nl = line_end(was);
    size_t last = heading; for (size_t i = heading + 1; i < l.all.size() && !l.all[i].level; i++) if (!trimmed(text_of(was, l.all[i])).empty()) last = i;  // up to the next heading, whichever it is: what stands below that belongs to that
    const Line& e = l.all[last]; const std::string front = was.substr(0, e.next), rest = was.substr(e.next); const std::string gap = last != heading && apart(was, e, body) ? nl : ""; return e.next == e.end ? front + nl + gap + body + rest : front + gap + body + nl + rest;
}
// The text with `body` at its end or under a heading.
static std::string with(const std::string& was, const std::string& heading, std::string body) {
    const std::string nl = line_end(was); body = as_in(was, body); const Lines l = lines_of(was); auto at_end = [&](const std::string& x) {
        if (was.size() == begin_of(was)) return was + x + nl;
        const bool closed = was.back() == '\n', gap = (x[0] == '#' && lines_of(x).all[0].level && !trimmed(text_of(was, l.all.back())).empty()) || apart(was, l.all.back(), x); return was + (closed ? "" : nl) + (gap ? nl : "") + x + (closed ? nl : ""); };
    std::string name = trimmed(clean(heading)); if (name.find('\n') != name.npos) say("A heading is one line. Give only the heading here and the rest as text."); size_t level = 0; while (level < name.size() && name[level] == '#') level++; name = heading_text(name); if (level > 6 || (level && heading.find("# ") == heading.npos)) level = 0; if (name.empty()) return at_end(body);
    const auto fit = headings(was, l, name, (int)level);
    if (fit.size() > 1) { std::string where; for (size_t i : fit) where += (where.empty() ? "" : ", ") + std::to_string(i + 1); say("Several headings fit \"" + name + "\" (lines " + where + "). Use replace on the last line under the right one, and add the text behind it."); }
    if (fit.empty()) return at_end(std::string(level ? level : 2, '#') + " " + name + nl + body);
    return under(was, l, fit[0], body);
}
// Behind a block: an item of a list among the others, anything else with an empty line around it, as it would become a part of the block.
static std::string behind(const std::string& was, const Lines& l, const Block& b, std::string body) {
    const std::string nl = line_end(was), x = text_of(was, l.all[b.first]), in = b.kind == 'i' ? x.substr(0, x.find_first_not_of(" \t")) : ""; const bool gap = b.kind != 'i' || !of_item(body), last = b.last + 1 == l.all.size(); const Line& e = l.all[b.last];
    if (!in.empty()) { std::string r; for (size_t p = 0; p < body.size();) { const size_t q = std::min(body.find('\n', p), body.size() - 1) + 1; r += (trimmed(body.substr(p, q - p)).empty() ? "" : in) + body.substr(p, q - p); p = q; } body = r; }
    return was.substr(0, e.next) + (e.next == e.end ? nl : "") + (gap ? nl : "") + as_in(was, body) + (e.next == e.end ? "" : nl) + (gap && !last && !trimmed(text_of(was, l.all[b.last + 1])).empty() ? nl : "") + was.substr(e.next);
}
static Step first_text(const Tree& t, const Which& w, const std::string& body, const std::string& heading) { Step s; s.path = w.path; s.there = false; const std::string start = from_template(t, {w.path, w.in}, w.day); s.now = with(start, heading, body); s.made = start.empty(); return s; }

// The page as it will be, and what of it is shown to the person: a canvas as lines.
static std::string page_with(const Tree& t, const std::string& path, const std::string& was, const std::string& text) {
    if (of_base(path)) return base_with(was, text);
    return canvas_with(was, text, [&](const std::string& name) -> std::string {
        const std::string s = trimmed(name, " /"), f = folded(composed(s)); if (s.empty()) return ""; for (const std::string& x : {s, s + ".md"}) if (const Seen* n = t.find(x, false)) return n->path; Strings l;
        for (auto& x : t.files) if (alike(file_of(x.path)) == alike(s) || (x.note && folded(composed(stem(x.path))) == f)) l.push_back(x.path); if (l.empty()) for (auto& x : t.files) if (x.note) { const Strings also = aliases_of(t, x); if (std::any_of(also.begin(), also.end(), [&](auto& y) { return folded(composed(y)) == f; })) l.push_back(x.path); }
        return l.size() == 1 ? l[0] : ""; });
}
static void shown(Change& c, const std::string& was, const std::string& now) { const bool canvas = of_canvas(c.file); const Different d = different(canvas && !was.empty() ? canvas_lines(was) : was, canvas ? canvas_lines(now) : now); c.before = together(d.was); c.after = together(d.now); }


Change Vault_edit::create(const std::string& typed, const std::string& text, const std::string& like) {
    const Tree t(notes_); std::string s = trimmed(clean(typed)); std::replace(s.begin(), s.end(), '\\', '/'); if (s.starts_with("[[") && s.ends_with("]]")) s = s.substr(2, s.size() - 4); if (trimmed(s, " /").empty()) say("Give the new note a title."); Change c; c.what = "create"; const std::string l = lower(s);
    const auto from = [&](const Daily& d, int day) { Step n; n.path = d.path; n.there = false; n.now = filled(t, template_named(t, like), d, day); if (!trimmed(clean(text)).empty()) n.now = with(n.now, "", body_of(text)); if (trimmed(n.now).empty()) say("The template is empty, and there is no text to write."); return n; };  // not the program's own: the person wrote the template
    if (l == "today" || l == "tomorrow" || l == "yesterday" || s == "今日") { const Which w = which(t, s, true); if (w.seen) say("The daily note " + w.path + " is there already. Use append to add to it."); c.file = w.path; return keep(t.vault, c, {like.empty() ? first_text(t, w, body_of(text), "") : from({w.path, w.in}, w.day)}); }
    const std::string end = of_canvas(s) ? ".canvas" : of_base(s) ? ".base" : ".md"; if (end != ".md") s.resize(s.size() - end.size());
    const size_t slash = s.rfind('/'); std::string path; try { path = joined(Notes::folder_name(slash == s.npos ? notes_.settings().str("folder") : s.substr(0, slash)), Notes::file_name(bare(s.substr(slash + 1))) + end); } catch (const std::exception&) { say("This folder has a name that cannot be used: " + folder(s) + ". Use plain names with / between them."); }
    if (const Seen* f = t.find(path, false)) say("There is a note " + f->path + " already. Use append or replace to change it, or another title.");
    if (end != ".md") { Step n; n.path = c.file = path; n.there = false; n.made = true; n.now = page_with(t, path, "", clean(text)); shown(c, "", n.now); return keep(t.vault, c, {n}); }
    if (!like.empty()) { const int day = Notes::today(); const Language* in = &own_language(); try { in = daily_of(t, day).in; } catch (const std::exception&) {} c.file = path; return keep(t.vault, c, {from({path, in}, day)}); }
    Step n; n.path = c.file = path; n.there = false; n.made = true; n.now = clean(text); std::erase(n.now, '\r'); if (trimmed(n.now).empty()) say("There is no text to write. Say what is to stand in the note."); return keep(t.vault, c, {n});
}
// The links to the day's conversations, which the program puts under a heading of their own at the end of the daily note, stay the end.
static size_t links_at_end(const std::string& s, const Lines& l) {
    const size_t h = heading_at(s, l, "会話"); if (h == s.npos || !h || end_of(l, h) != l.all.size()) return s.npos;
    bool any = false; for (size_t i = h + 1; i < l.all.size(); i++) { const std::string x = trimmed(s.substr(l.all[i].at, l.all[i].next - l.all[i].at)); if (x.empty()) continue; if (!x.starts_with("- [[") || !x.ends_with("]]")) return s.npos; any = true; }
    return any ? l.all[h].at : s.npos;
}
Change Vault_edit::append(const std::string& note, const std::string& heading, const std::string& text) {
    const Tree t(notes_); auto [name, part] = spot_of(t, note); const std::string place = trimmed(clean(heading)); if (place.starts_with("^") || place.starts_with("#^")) { if (part.empty()) part = place.substr(place.find('^')); else if (part != place.substr(place.find('^'))) say("Give one place: behind the note, or as the heading."); } else if (!part.empty() && !place.empty()) say("Give one place: behind the note, or as the heading.");
    const Which w = which(t, name, true); if (of_page(w.path)) { if (!w.seen) return create(w.path, text); Change c; c.what = "append"; Step s; s.path = c.file = w.path; s.was = t.read(*w.seen); const std::string under_it = trimmed(clean(heading.empty() ? part : heading), " #"); s.now = page_with(t, w.path, s.was, (of_canvas(w.path) && !under_it.empty() ? "# " + under_it + "\n" : "") + clean(text)); shown(c, s.was, s.now); return keep(t.vault, c, {s}); }
    Change c; c.what = "append"; c.file = w.path; const std::string body = body_of(text), under_it = part.empty() ? heading : part; if (!w.seen) { if (under_it.find('^') == 0 || (!part.empty() && part.find('#') != part.npos)) say(w.path + " does not exist yet, so there is no such place in it. Give a heading, or none."); return keep(t.vault, c, {first_text(t, w, body, under_it)}); }
    Step s; s.path = w.path; s.was = t.read(*w.seen); const Lines l = lines_of(s.was);
    if (part.starts_with("^")) { const Block b = with_id(s.was, l, part.substr(1), w.path); s.now = b.kind == 'h' ? under(s.was, l, b.first, as_in(s.was, body)) : behind(s.was, l, b, body); }
    else if (const size_t at = heading_at(s.was, l, part); at != s.was.npos) s.now = under(s.was, l, at, as_in(s.was, body));
    else if (part.find('#') != part.npos) say("There is no heading " + part + " in " + w.path + ". Give one that is there, or one alone to make it."); else if (const size_t at = under_it.empty() ? links_at_end(s.was, l) : s.was.npos; at != s.was.npos) {
        size_t e = at; while (e && (s.was[e - 1] == '\n' || s.was[e - 1] == '\r')) e--; while (e < at && s.was[e++] != '\n') {}  // the empty lines before the heading stay there
        s.now = with(s.was.substr(0, e), "", body) + (e == at ? line_end(s.was) : s.was.substr(e, at - e)) + s.was.substr(at);
    } else s.now = with(s.was, under_it, body);
    mind_ids(s.was, s.now, true); return keep(t.vault, c, {s});
}
Change Vault_edit::replace(const std::string& note, const std::string& old_text, const std::string& new_text) {
    const Tree t(notes_); const auto [name, part] = spot_of(t, note); const Which w = which(t, name); Step s; s.path = w.path; s.was = t.read(*w.seen); if (of_canvas(w.path)) { s.now = canvas_replace(s.was, clean(old_text), clean(new_text)); if (s.now == s.was) say("Nothing would be different."); Change c; c.what = "replace"; c.file = w.path; shown(c, s.was, s.now); return keep(t.vault, c, {s}); }
    const std::string old = clean(old_text); std::string text = as_in(s.was, clean(new_text)); if (trimmed(old).empty()) say("Say which text is to be replaced. To add text, use append.");
    size_t from_here = 0, to_here = s.was.size(); if (!part.empty()) {  // only there
        const Lines l = lines_of(s.was); Block b{0, 0, 'h'}; if (part[0] == '^') b = with_id(s.was, l, part.substr(1), w.path); else if ((b.first = heading_at(s.was, l, part)) == s.was.npos) say("There is no heading " + part + " in " + w.path + ". Give one that is there, or only the note."); if (b.kind == 'h') b.last = end_of(l, b.first) - 1;
        from_here = l.all[b.first].at; to_here = l.all[b.last].next; }
    size_t a = s.was.npos, b = 0, n = 0; auto exact = [&](const std::string& x) { for (size_t p = from_here; (p = s.was.find(x, p)) != s.was.npos && p + x.size() <= to_here; p++) { if (!n++) a = p, b = p + x.size(); } }; exact(old); if (!n) exact(as_in(s.was, old));
    if (!n) {
        std::vector<uint32_t> from, to; const std::string all = loosened(s.was, &from, &to), want = loosened(old); for (size_t p = 0; !want.empty() && (p = all.find(want, p)) != all.npos; p++) if (from[p] >= from_here && to[p + want.size() - 1] <= to_here && !n++) a = from[p], b = to[p + want.size() - 1];
        // The blanks around it were left out: the same ones are left out of the new text; a line that is to go goes whole.
        const std::string front = as_in(s.was, old.substr(0, old.find_first_not_of(" \t\r\n"))), tail = as_in(s.was, old.substr(old.find_last_not_of(" \t\r\n") + 1)); if (!front.empty() && text.starts_with(front)) text.erase(0, front.size());
        if (!tail.empty() && text.ends_with(tail)) text.resize(text.size() - tail.size()); else if (n == 1 && tail.find('\n') != tail.npos) { size_t e = b; while (e < s.was.size() && std::strchr(" \t\r", s.was[e])) e++; if (e == s.was.size() || s.was[e] == '\n') b = std::min(e + 1, s.was.size()); }
    }
    if (n > 1) say("This text stands " + std::to_string(n) + " times in " + w.path + ". Give more of the text around the right place, so that it fits only once.");
    if (!n) { const std::string l = passages(s.was, old); say("This text does not stand in " + w.path + (part.empty() ? "" : "#" + part) + "." + (l.empty() ? " Read the note again." : " The nearest passages are:" + l + "\nCopy the text from there exactly, without the number of the line.")); }
    s.now = s.was.substr(0, a) + text + s.was.substr(b); if (s.now == s.was) say("Nothing would be different. The text stands there as it is wanted."); if (of_base(w.path)) check_base(s.now); else mind_ids(s.was, s.now, !trimmed(text).empty()); Change c; c.what = "replace"; c.file = w.path; return keep(t.vault, c, {s});
}
Change Vault_edit::task(const std::string& note, const std::string& words, bool done) {
    const Tree t(notes_); const Which w = which(t, note);
    if (of_page(w.path)) say(w.path + " has no tasks. Only create, append, replace and delete can be used with it.");
    Step s; s.path = w.path; s.was = t.read(*w.seen); std::string want = trimmed(clean(words)); for (const char* x : {"- [ ]", "- [x]", "* [ ]", "- "}) if (want.starts_with(x)) want = trimmed(want.substr(std::strlen(x))); const std::string f = lower(loosened(want)); if (f.empty()) say("Say which task: some words of it.");
    std::vector<Task> all, fit; for (auto& l : lines_of(s.was).all) if (Task x; task_in(s.was, l, x)) all.push_back(x); if (all.empty()) say("There are no tasks in " + w.path + ". A task is a line like \"- [ ] text\"; add one with append.");
    auto is_done = [&](const Task& x) { return s.was[x.at] != ' '; }; for (int round = 0; round < 3 && fit.empty(); round++) for (auto& x : all) if (const std::string y = lower(loosened(x.text)); (round == 0 ? y == f : round == 1 ? y.find(f) != y.npos : folded(x.text).find(folded(want)) != std::string::npos)) fit.push_back(x);
    Strings texts; if (fit.empty()) { for (auto& x : all) texts.push_back("\"" + cut(x.text, 150) + "\""); const Strings l = nearest(texts, want, 3, 0.01); say("No task in " + w.path + " has these words. " + (l.empty() ? "The first are: " + listed(texts, 3) : "The nearest are: " + listed(l)) + "."); }
    std::vector<Task> open; for (auto& x : fit) if (is_done(x) != done) open.push_back(x); if (open.empty()) say("This task is " + std::string(done ? "done" : "open") + " already: " + cut(fit[0].text, 150)); if (open.size() > 1) { for (auto& x : open) texts.push_back("\"" + cut(x.text, 150) + "\""); say("Several tasks have these words: " + listed(texts) + ". Give more words of the right one."); }
    s.now = s.was; s.now.replace(open[0].at, open[0].size, done ? "x" : " "); Change c; c.what = "task"; c.file = w.path; return keep(t.vault, c, {s});
}
Change Vault_edit::property(const std::string& note, const std::string& typed, const std::string& given) {
    const Tree t(notes_); const Which w = which(t, note);
    if (of_page(w.path)) say(w.path + " has no properties. Only create, append, replace and delete can be used with it.");
    Step s; s.path = w.path; s.was = t.read(*w.seen); std::string name = trimmed(clean(typed)); const std::string value = trimmed(clean(given)); while (name.ends_with(":")) name.pop_back();
    if (name.empty() || name.size() > 200 || name.find_first_of(":#\n\r\"'[]{},") != name.npos || std::strchr("-?&*!|>%@`", name[0])) say("This cannot be the name of a property. Use a plain word, such as status.");
    const Lines l = lines_of(s.was); const auto all = properties(s.was, l); const std::string nl = line_end(s.was);
    const Property* p = nullptr; for (auto& x : all) if (x.name == name) p = &x; for (auto& x : all) if (!p && alike(x.name) == alike(name)) p = &x; const bool front = !l.all.empty() && l.all[0].head; size_t close = 0; while (front && close + 1 < l.all.size() && l.all[close + 1].head) close++;
    if (value.empty()) {
        Strings names; for (auto& x : all) names.push_back(x.name); if (!p) say(w.path + " has no property " + name + (names.empty() ? ", and no other either." : ". It has: " + listed(names, 20) + "."));
        const bool last = close == p->last - p->first + 2; s.now = s.was.substr(0, l.all[last ? 0 : p->first].at) + s.was.substr(l.all[last ? close : p->last].next);
    } else {
        const std::string low = lower(name), type = types_of(t)[alike(name)]; const bool some = type == "multitext" || type == "tags" || type == "aliases", list = type.empty() || !kTypes.count(type) ? (value.starts_with("[") && value.ends_with("]") && !(value.starts_with("[[") && value.find("]]") == value.size() - 2)) || (p && p->list) : some; std::string x = p ? text_of(s.was, l.all[p->first]) : ""; const std::string key = p ? x.substr(0, x.find(':')) : name; x = key + ":";
        if (list) { Strings items = entries(value); if (type == "tags") for (auto& i : items) { if (i.starts_with("#")) i.erase(0, 1); size_t k = 0; while (k < i.size() && in_tag(i, k)) k++; if (k < i.size() || i.find_first_not_of("0123456789") == i.npos) say("\"" + i + "\" cannot be a tag. Write tags with commas between them and without blanks, not only of digits, like: work, project/alpha."); }
            if (p && p->value.empty() && p->last > p->first) { const std::string y = text_of(s.was, l.all[p->first + 1]); const std::string in = y.substr(0, std::min(y.find('-'), y.size())); for (auto& i : items) x += nl + (trimmed(in).empty() ? in : "  ") + "- " + (some ? as_text(i) : written(i)); }
            else { x += " ["; for (auto& i : items) { const std::string v = i.find_first_of(",]") != i.npos ? in_quotes(i) : some ? as_text(i) : written(i); x += (x.back() == '[' ? "" : ", ") + v; } x += "]"; } }
        else x += " " + fitting(type, key, value);
        if (p) { const Line& e = l.all[p->last]; s.now = s.was.substr(0, l.all[p->first].at) + x + s.was.substr(e.end); }
        else if (front) s.now = s.was.substr(0, l.all[close].at) + x + nl + s.was.substr(l.all[close].at); else s.now = s.was.substr(0, begin_of(s.was)) + "---" + nl + x + nl + "---" + nl + s.was.substr(begin_of(s.was));
    }
    if (s.now == s.was) say("The property has this value already.");
    Change c; c.what = "property"; c.file = w.path; return keep(t.vault, c, {s});
}
Change Vault_edit::trash(const std::string& note) { const Tree t(notes_); const Which w = which(t, note); Step s; s.path = w.path; s.was = t.read(*w.seen); s.stays = false; s.bin = true; Change c; c.what = "trash"; c.file = w.path; c.before = s.was; return keep(t.vault, c, {s}); }
Change Vault_edit::reverse(const std::string& id) {
    if (!is_change(id) || !there(fs_path(at(id)))) say("This change is not known any more."); const auto p = read_record(id); const Tree t(notes_); const Step& s = p->steps.at(0); if (t.vault != p->vault || p->steps.size() != 1 || !s.to.empty() || !is(t.at(s.path), s.stays, "", s.seal)) changed(s.path);
    Step b = back(s); if (s.stays) b.was = all_of(t.at(s.path)); b.bin = !b.stays; b.made = s.mine; b.seal.clear(); Change c; c.what = !b.there ? "create" : b.stays ? "replace" : "trash"; c.file = s.path; return keep(t.vault, c, {b});
}

// --- Links
namespace {
// Which file a link means, as Obsidian finds it: the whole path; else a file whose path ends so, one in the folder of the note first, then the one highest up.
struct Finder {
    std::unordered_map<std::string, Strings> by;
    explicit Finder(const Strings& files) { for (auto& p : files) by[alike(file_of(p))].push_back(p); }
    explicit Finder(const Tree& t, const std::string& gone = "", const std::string& come = "") { for (auto& f : t.files) { const std::string& p = f.path == gone ? come : f.path; by[alike(file_of(p))].push_back(p); } }
    std::string of(std::string link, const std::string& from) const {
        const bool top = link.starts_with("/"), beside = link.starts_with("./") || link.starts_with("../"); if (top) link.erase(0, 1); if (link.empty()) return "";
        if (beside) { Strings in; std::string x = folder(from), part; auto add = [&](const std::string& s) { for (size_t a = 0; a <= s.size();) { const size_t e = std::min(s.find('/', a), s.size()); part = s.substr(a, e - a); a = e + 1; if (part == "..") { if (in.empty()) return false; in.pop_back(); } else if (!part.empty() && part != ".") in.push_back(part); } return true; }; if (!add(x) || !add(link)) return ""; link.clear(); for (auto& y : in) link = joined(link, y); }
        const std::string want = alike(link), in = alike(folder(from)); for (const std::string& w : {want, want + ".md"}) {
            const auto i = by.find(file_of(w)); if (i == by.end()) continue; const std::string* best = nullptr; bool close = false; for (auto& p : i->second) { const std::string x = alike(p); if (x == w) return p; if (top || beside || !x.ends_with("/" + w)) continue; const bool c = in.empty() || x.starts_with(in + "/"); if (!best || (c && !close) || (c == close && p.size() < best->size())) best = &p, close = c; }
            if (best) return *best;
        }
        return "";
    }
};
std::string relative(const std::string& from, const std::string& to) { const auto r = fs_path(to).lexically_relative(fs_path(folder(from).empty() ? "." : folder(from))).generic_u8string(); return std::string(r.begin(), r.end()); }  // a link has / on Windows, too
std::string plain_link(const std::string& s) { std::string r; for (size_t i = 0; i < s.size(); i++) if (s[i] == '%' && i + 2 < s.size() && std::isxdigit((unsigned char)s[i + 1]) && std::isxdigit((unsigned char)s[i + 2])) { r += char(std::stoi(s.substr(i + 1, 2), nullptr, 16)); i += 2; } else r += s[i]; return r; }
std::string web_link(const std::string& s, bool all) { std::string r; for (unsigned char c : s) if (std::strchr(" ()%<>\"\\", c) || (all && c >= 128)) { char b[4]; std::snprintf(b, sizeof b, "%%%02X", c); r += b; } else r += char(c); return r; }
// The text with every link as it must be so that it means the same file as before, when `gone` is now `come`.
std::string relinked(const std::string& s, const std::string& path, const Finder& was, const Finder& now, const std::string& gone, const std::string& come) {
    const std::string here = path == gone ? come : path; std::string r; size_t done = 0; auto put = [&](size_t a, size_t e, const std::string& x) { r += s.substr(done, a - done) + x; done = e; };
    auto fresh = [&](const std::string& link, bool md) -> std::string {  // "" if it can stay
        const std::string meant = was.of(link, path); if (meant.empty()) return ""; const std::string to = meant == gone ? come : meant; if (now.of(link, here) == to) return "";
        const bool ends = !of_note(to) || of_note(link); auto shape = [&](const std::string& p) { return ends ? p : bare(p); }; if (link.starts_with("./") || link.starts_with("../")) { const std::string x = relative(here, to); return shape((link[1] == '/' && !x.starts_with("../") ? "./" : "") + (link[1] != '/' && !x.starts_with("../") ? "./" + x : x)); }
        if (link.starts_with("/")) return "/" + shape(to);
        if (link.find('/') == link.npos) { if (now.of(shape(file_of(to)), here) == to) return shape(file_of(to)); } else if (md && !folder(path).empty() && alike(joined(folder(path), link)) == alike(meant)) return shape(relative(here, to)); return shape(to); };
    for (auto& l : lines_of(s).all) if (!l.code && l.shut != 1) for (size_t i = l.at; i < l.end; i++) {
        if (s[i] == '`' && !l.head) { size_t n = 1; while (i + n < l.end && s[i + n] == '`') n++; const size_t e = s.find(std::string(n, '`'), i + n); i = e != s.npos && e < l.end ? e + n - 1 : i + n - 1; continue; }
        if (s[i] == '\\') { i++; continue; } if (s.compare(i, 2, "[[") == 0) {
            const size_t e = s.find("]]", i); if (e == s.npos || e >= l.end) continue; const size_t a = i + 2; size_t b = std::min(s.find_first_of("|#", a), e); if (b > a && s[b] == '|' && s[b - 1] == '\\') b--; const std::string link = trimmed(s.substr(a, b - a)); if (std::string x = fresh(link, false); !x.empty()) { if (l.head && i > l.at && s[i - 1] == '\'') for (size_t q = 0; (q = x.find('\'', q)) != x.npos; q += 2) x.insert(q, "'"); put(a, b, x); } i = e + 1; continue; }
        if (l.head || s.compare(i, 2, "](") != 0) continue;
        size_t a = i + 2, b; const bool angle = a < l.end && s[a] == '<'; if (angle) b = std::min(s.find('>', ++a), l.end); else { int deep = 0; for (b = a; b < l.end && s[b] != ' ' && (s[b] != ')' || deep); b++) deep += s[b] == '(' ? 1 : s[b] == ')' ? -1 : 0; }
        const std::string raw = s.substr(a, b - a), head = raw.substr(0, raw.find('#')); if (head.empty() || head.find(':') != head.npos) continue; const std::string x = fresh(angle ? head : plain_link(head), true); if (!x.empty()) put(a, a + head.size(), angle ? x : web_link(x, head.find('%') != head.npos && !std::any_of(head.begin(), head.end(), [](char c) { return (unsigned char)c >= 128; }))); i = b;
    }
    return r + s.substr(done);
}
}  // namespace
Change Vault_edit::move(const std::string& note, const std::string& typed) {
    const Tree t(notes_); const Which w = which(t, note); if (of_page(w.path)) say(w.path + " cannot be renamed here. Tell the user to do it in Obsidian.");
    Step s; s.path = w.path; s.was = t.read(*w.seen); std::string to = trimmed(clean(typed)); std::replace(to.begin(), to.end(), '\\', '/'); if (trimmed(to, " /").empty() && to != "/") say("Say the new title, the new path, or a folder with / at its end.");
    const bool top = to.starts_with("/"); const std::string in = trimmed(to, " /"); const bool known = !of_note(in) && std::any_of(t.folders.begin(), t.folders.end(), [&](auto& f) { return alike(f) == alike(in); });
    try { if (to.ends_with("/") || known) to = joined(Notes::folder_name(in), file_of(s.path)); else { const size_t p = in.rfind('/'); to = joined(p != in.npos ? Notes::folder_name(in.substr(0, p)) : top ? "" : folder(s.path), Notes::file_name(bare(in.substr(p + 1))) + ".md"); } } catch (const Told&) { throw; } catch (const std::exception&) { say("This folder has a name that cannot be used: " + folder(to) + ". Use plain names with / between them."); }
    if (to == s.path) say("The note is there under this name already.");
    if (const Seen* f = t.find(to); f && f->path != s.path) say("There is a note " + f->path + " already. Choose another name.");
    s.to = to; s.now = s.was; Change c; c.what = "move"; c.file = s.path; c.to = to; c.before = s.path; c.after = to; std::vector<Step> l{s};
    const Finder was(t), now(t, s.path, to); auto show = [&](const std::string& p, const std::string& a, const std::string& b) { if (c.before.size() > 8000) return; const Different d = different(a, b); for (size_t i = 0; i < d.was.size() && i < d.now.size(); i++) if (d.was[i] != d.now[i]) { c.before += "\n" + p + ": " + cut(d.was[i], 300); c.after += "\n" + p + ": " + cut(d.now[i], 300); } };
    if (Step x; (x.now = relinked(s.was, s.path, was, now, s.path, to)) != s.was) { x.path = to; x.was = s.was; show(to, x.was, x.now); l.push_back(x); }
    for (auto& f : t.files) if (f.note && f.path != s.path) {
        if (f.online) { c.online.push_back(f.path); continue; } if (f.size > kRoom) continue; Step x; x.path = f.path; try { x.was = all_of(t.at(f.path)); } catch (const std::exception&) { say(held(f.path)); }
        if ((x.was.find("[[") == x.was.npos && x.was.find("](") == x.was.npos) || !valid_utf8(x.was) || (x.now = relinked(x.was, f.path, was, now, s.path, to)) == x.was) continue;
        c.also.push_back(f.path); show(f.path, x.was, x.now); l.push_back(std::move(x));
    }
    return keep(t.vault, c, l);
}
std::string Vault_edit::subject(const std::string& name) {
    const Tree t(notes_); const std::string f = folded(composed(trimmed(clean(name)))); Strings l; if (f.empty()) return "";
    for (auto& x : t.files) if (x.note && folded(composed(stem(x.path))) == f) l.push_back(x.path);
    if (l.empty()) for (auto& x : t.files) if (x.note) { const Strings also = aliases_of(t, x); if (std::any_of(also.begin(), also.end(), [&](auto& y) { return folded(composed(y)) == f; })) l.push_back(x.path); }
    return l.size() == 1 ? l[0] : "";
}
std::string Vault_edit::link_to(const std::string& path) { return links_to({path})[0]; }
Strings Vault_edit::links_to(const Strings& paths) {
    const Tree t(notes_); std::map<std::string, std::set<std::string>> by; for (auto& x : t.files) if (x.note) by[folded(composed(stem(x.path)))].insert(bare(x.path));
    Strings r; for (auto& x : paths) { const std::string p = bare(x), name = stem(x); const auto& of = by[folded(composed(name))]; r.push_back("[[" + (of.empty() || (of.size() == 1 && of.count(p)) ? name : p) + "]]"); }
    return r;
}
Strings Vault_edit::files(const std::string& end) {
    const Tree t(notes_); std::string in; const auto no = templates_of(t, in); Strings r; for (auto& x : t.files) if (x.note && (end.empty() || !x.online) && stem(x.path).ends_with(end) && std::find(no.begin(), no.end(), &x) == no.end()) r.push_back(x.path); return r;
}
std::pair<std::string, Change> Vault_edit::link_to(const std::string& note, const std::string& words) {
    int at = 0; { const Tree t(notes_); const Which w = which(t, spot_of(t, note).note); const std::string s = t.read(*w.seen), want = loosened(clean(words)); const Lines l = lines_of(s); if (want.empty()) say("Say which line: some words of it."); std::string found;
      for (size_t i = 0; i < l.all.size(); i++) if (!l.all[i].head && loosened(text_of(s, l.all[i])).find(want) != want.npos) { found += (found.empty() ? "" : ", ") + std::to_string(i + 1); at = at ? -1 : int(i + 1); }
      if (at < 0) say("These words stand in several lines of " + w.path + ": " + found + ". Give more of the right one.");
      if (!at) { const std::string alike_ones = passages(s, clean(words)); say("No line of " + w.path + " has these words." + (alike_ones.empty() ? " Read the note again." : " The nearest passages are:" + alike_ones)); } }
    return link_to(note, at);
}
std::pair<std::string, Change> Vault_edit::link_to(const std::string& note, int line) {
    const Tree t(notes_); const Which w = which(t, spot_of(t, note).note); if (of_page(w.path)) say("A link cannot lead to a line of " + w.path + "."); Step s; s.path = w.path; s.was = t.read(*w.seen); const Lines l = lines_of(s.was); const auto all = blocks_of(s.was, l); const std::string where = "Line " + std::to_string(line) + " of " + w.path;
    if (line < 1 || (size_t)line > l.all.size()) say(w.path + " has " + std::to_string(l.all.size()) + " lines. Give the number of one of them.");
    size_t i = 0; while (i < all.size() && all[i].last < (size_t)line - 1) i++; if (i < all.size() && all[i].kind == '^' && i) i--;
    if (i == all.size() || all[i].first > (size_t)line - 1 || all[i].kind == 'x' || all[i].kind == '^') say(where + " is nothing that a link can lead to. Give a line with text.");
    const Block& b = all[i];
    const std::string name = "[[" + (Finder(t).by.at(alike(file_of(w.path))).size() == 1 ? stem(w.path) : bare(w.path)) + "#"; std::string id = b.kind == 's' ? "" : id_of(text_of(s.was, l.all[b.last])); if (b.kind == 's' && i + 1 < all.size() && all[i + 1].kind == '^') id = id_of(text_of(s.was, l.all[all[i + 1].last]));
    if (!id.empty()) return {name + "^" + id + "]]", {}};
    if (b.kind == 'h') {  // by its words, with the headings above it if others have the same
        std::string part; int level = 7; for (size_t k = b.first + 1; k--;) if (l.all[k].level && l.all[k].level < level) {
            level = l.all[k].level; std::string x = heading_text(text_of(s.was, l.all[k])), y; for (char c : x) if (!std::strchr(" #^|[]:%\\", c)) y += c; else if (!y.empty() && y.back() != ' ') y += ' '; part = trimmed(y) + (part.empty() ? "" : "#" + part);
            try { if (heading_at(s.was, l, part) == b.first) return {name + part + "]]", {}}; } catch (const Told&) {}
        }
        say(where + " is a heading like others in this note. Give a line below it.");
    }
    do { uint8_t r[3]; random_bytes(r, 3); id = "^" + hex(r, 3); } while (s.was.find(id) != s.was.npos);
    const size_t end = l.all[b.last].end; s.now = b.kind == 's' ? behind(s.was, l, b, id) : s.was.substr(0, end) + (std::strchr(" \t", s.was[end - 1]) ? "" : " ") + id + s.was.substr(end); Change c; c.what = "append"; c.file = w.path; return {name + id + "]]", keep(t.vault, c, {s})};
}

// --- Looking
Json Vault_edit::list(const std::string& in_folder, const std::string& tag, const std::string& from, const std::string& to, bool open_tasks, const std::string& links, size_t most) {
    const Tree t(notes_); const int now = Notes::today(); const std::string in = alike(trimmed(clean(in_folder), " /")), want = alike(trimmed(clean(tag), " #")); int a = 0, b = 1 << 30;
    if (!in.empty() && std::none_of(t.folders.begin(), t.folders.end(), [&](auto& f) { return alike(f) == in; })) { const Strings alike_ones = nearest(Strings(t.folders.begin(), t.folders.end()), in_folder, 5, 0); say("There is no folder " + trimmed(in_folder) + " in the vault." + (alike_ones.empty() ? " It has no folders." : " There are: " + listed(alike_ones) + ".")); }
    for (const std::string* x : {&from, &to}) if (!trimmed(*x).empty()) { const auto d = Notes::days(*x, now); if (d.empty()) say("The day \"" + *x + "\" is not understood. Write it like 2026-12-27."); (x == &from ? a : b) = x == &from ? d[0].first : d[0].second; }
    Linked only; const bool by_links = !trimmed(clean(links)).empty(); if (by_links) {
        const Which w = lower(trimmed(links)) == "orphans" ? Which{} : which(t, links); Strings notes, files; std::unordered_map<std::string, const Seen*> by; for (auto& f : t.files) { files.push_back(f.path); if (f.note) { notes.push_back(f.path); by[f.path] = &f; } }
        only = linked(w.path, notes, files, [&](const std::string& p) { return t.read(*by.at(p)); });
    }
    struct Note { const Seen* f; int day; }; std::vector<Note> l; Json online = Json::array(), skipped = Json::array(); std::map<std::string, std::vector<std::pair<size_t, std::string>>> tasks; size_t all = 0;
    for (auto& f : t.files) if (f.note && (in.empty() || alike(f.path).starts_with(in + "/")) && (!by_links || only.notes.count(f.path))) {
        int day = Notes::day_of(stem(f.path)); std::string s; if (open_tasks || !want.empty() || !day) { if (f.online) { online.a.push_back(f.path); continue; } if (f.size > kLargest) { skipped.a.push_back(f.path); continue; } try { s = readable(all_of(t.at(f.path))); } catch (const std::exception&) { skipped.a.push_back(f.path); continue; } }
        const Lines lines = s.empty() ? Lines() : lines_of(s); std::set<std::string> tags; const auto fits = [&](const std::set<std::string>& x) { return want.empty() || std::any_of(x.begin(), x.end(), [&](auto& y) { return y == want || y.starts_with(want + "/"); }); };
        for (auto& p : properties(s, lines)) { const std::string n = lower(p.name); if (n == "tags" || n == "tag") for (auto x : entries_of(p)) { if (x.starts_with("#")) x.erase(0, 1); tags.insert(alike(x)); } if (!day && (n == "date" || n == "created")) day = Notes::day_of(p.value); }
        if (!day) { const auto age = std::chrono::duration_cast<std::chrono::seconds>(fs::file_time_type::clock::now() - fs::file_time_type(fs::file_time_type::duration(f.changed))).count(); std::time_t at = std::time(nullptr) - (std::time_t)age; std::tm x{};
#ifdef _WIN32
            localtime_s(&x, &at);
#else
            localtime_r(&at, &x);
#endif
            day = Notes::day_of(padded(x.tm_year + 1900, 4) + "-" + padded(x.tm_mon + 1, 2) + "-" + padded(x.tm_mday, 2)); }
        if (day < a || day > b) continue;
        if (!want.empty() || open_tasks) for (size_t i = 0; i < lines.all.size(); i++) { Task x; if (!lines.all[i].code && !lines.all[i].head && !task_in(s, lines.all[i], x)) tags_in(text_of(s, lines.all[i]), tags); }
        if (open_tasks) { auto& found = tasks[f.path]; for (size_t i = 0; i < lines.all.size(); i++) if (Task x; task_in(s, lines.all[i], x) && s[x.at] == ' ') { std::set<std::string> of = tags; tags_in(x.text, of); if (fits(of)) found.push_back({i + 1, x.text}); } if (found.empty()) continue; all += found.size(); }
        else { if (!want.empty()) for (auto& x : lines.all) if (!x.code && !x.head) tags_in(text_of(s, x), tags); if (!fits(tags)) continue; all++; } l.push_back({&f, day});
    }
    std::stable_sort(l.begin(), l.end(), [](auto& x, auto& y) { return x.day != y.day ? x.day > y.day : x.f->changed > y.f->changed; }); Json r = Json::array();
    for (auto& n : l) { if (!open_tasks) { if (r.a.size() < most) r.a.push_back(Json::object({{"file", n.f->path}, {"title", stem(n.f->path)}, {"day", in_format("YYYY-MM-DD", n.day, kLanguages[0])}})); } else for (auto& [line, text] : tasks[n.f->path]) if (r.a.size() < most) r.a.push_back(Json::object({{"file", n.f->path}, {"line", (int64_t)line}, {"text", text}})); }
    Json j = Json::object({{open_tasks ? "tasks" : "notes", r}, {"all", (int64_t)all}}); if (!online.a.empty()) j.set("online", online); if (!skipped.a.empty()) j.set("skipped", skipped); if (only.unread) j.set("unread", (int64_t)only.unread); return j;
}
Json Vault_edit::used() {
    const Tree t(notes_); Json online = Json::array(); int64_t all = 0; std::map<std::string, std::string> spelled, names; std::map<std::string, int64_t> tags, props; const auto types = types_of(t);
    for (auto& f : t.files) if (f.note) {
        if (f.online) { online.a.push_back(f.path); continue; }
        std::string s; if (f.size > kLargest) continue; try { s = readable(all_of(t.at(f.path))); } catch (const std::exception&) { continue; }
        const Lines lines = lines_of(s); std::set<std::string> in, has, whole; all++;
        for (auto& p : properties(s, lines)) { const std::string n = alike(p.name); names.emplace(n, p.name); has.insert(n); if (n == "tags" || n == "tag") for (auto x : entries_of(p)) { if (x.starts_with("#")) x.erase(0, 1); in.insert(alike(x)); spelled.emplace(alike(x), x); } }
        for (auto& l : lines.all) if (!l.code && !l.head) tags_in(text_of(s, l), in, &spelled);
        for (auto& x : in) for (size_t k = 0; k <= x.size(); k++) if (k == x.size() || x[k] == '/') if (const std::string above = x.substr(0, k); !above.empty() && above.back() != '/') { whole.insert(above); if (k < x.size() && spelled[x].size() == x.size()) spelled.emplace(above, spelled[x].substr(0, k)); }
        for (auto& x : whole) tags[x]++;
        for (auto& x : has) props[x]++;
    }
    const auto sorted = [](const std::map<std::string, int64_t>& m) { std::vector<std::pair<std::string, int64_t>> l(m.begin(), m.end()); std::stable_sort(l.begin(), l.end(), [](auto& a, auto& b) { return a.second > b.second; }); return l; };
    Json a = Json::array(), b = Json::array(); for (auto& [k, n] : sorted(tags)) a.a.push_back(Json::object({{"name", spelled.count(k) ? spelled[k] : k}, {"notes", n}})); for (auto& [k, n] : sorted(props)) { Json x = Json::object({{"name", names[k]}, {"notes", n}}); if (const auto i = types.find(k); i != types.end()) x.set("type", i->second); b.a.push_back(x); }
    Json j = Json::object({{"tags", a}, {"properties", b}, {"all", all}}); if (!online.a.empty()) j.set("online", online); return j;
}
Strings Vault_edit::templates() { const Tree t(notes_); std::string in; Strings r; for (auto* f : templates_of(t, in)) r.push_back(bare(f->path.substr(in.size() + 1))); return r; }
bool Vault_edit::keeps_days() {
    const Tree t(notes_); const Json j = setting(t, "daily-notes.json"); for (const char* x : {"format", "folder", "template"}) if (!trimmed(j.str(x)).empty()) return true;
    const int now = Notes::today(); for (int day = now - 60; day <= now; day++) if (t.find(daily_of(t, day).path)) return true;
    return false;
}
std::string Vault_edit::daily(int day) { return daily_of(Tree(notes_), day).path; }
std::string Vault_edit::open_now() { try { return open_in(Tree(notes_)); } catch (const std::exception&) { return ""; } }

// For vault_links.cpp
std::vector<Note_line> note_lines(const std::string& s) { std::vector<Note_line> r; for (auto& l : lines_of(s).all) r.push_back({l.at, l.end, l.level, l.code, l.head}); return r; }
std::set<std::string> tags_of(const std::string& s) {
    const Lines l = lines_of(s); std::set<std::string> r; for (auto& p : properties(s, l)) if (const std::string n = lower(p.name); n == "tags" || n == "tag") for (auto x : p.list ? p.items : entries(p.value)) r.insert(alike(x.starts_with("#") ? x.substr(1) : x));
    for (auto& x : l.all) if (!x.code && !x.head) tags_in(text_of(s, x), r);
    return r;
}
Link_finder link_finder(const Strings& files) { return [f = std::make_shared<Finder>(files)](const std::string& link, const std::string& from) { return f->of(link, from); }; }

}  // namespace mk
