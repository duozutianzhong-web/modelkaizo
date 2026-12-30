#include "notes.h"
#include "surnames.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <locale>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <unordered_map>

#include "platform.h"
#include "recall.h"
#include "request.h"
#include "text_find.h"
#include "unicode.h"
#include "vault_links.h"
#include "vault_views.h"

namespace fs = std::filesystem;
namespace mk {
namespace {
// Regular expressions fill a table of the standard library at their first use, without a lock, and that may be on two threads at once. So it is filled before there are any.
const bool kFilled = [] { const auto& f = std::use_facet<std::ctype<char>>(std::locale::classic()); for (int c = 0; c < 256; c++) f.narrow(char(c), c ? 0 : 1); return true; }();
constexpr size_t kLongest = 150;  // bytes of a name: 50 Japanese characters, so that Windows can still open it some folders down
std::string all_of(const fs::path& p) { File f; f.open(utf8(p)); std::string s(size_t(f.size()), 0); f.read_at(s.data(), s.size(), 0); return s; }  // throws if another program holds it
std::string name_of(const std::string& path) { const fs::path p = fs_path(path).lexically_normal(); return utf8(p.has_filename() ? p.filename() : p.parent_path().filename()); }

// Names that stand for devices on Windows, whatever follows behind a dot.
bool device(const std::string& name) {
    std::string s = name.substr(0, name.find('.')); while (!s.empty() && s.back() == ' ') s.pop_back();
    for (char& c : s) if (c >= 'a' && c <= 'z') c -= 32;
    for (const char* x : {"CON", "PRN", "AUX", "NUL", "CONIN$", "CONOUT$", "CLOCK$"}) if (s == x) return true;
    if (s.rfind("COM", 0) != 0 && s.rfind("LPT", 0) != 0) return false;
    const std::string n = s.substr(3); return (n.size() == 1 && n[0] >= '0' && n[0] <= '9') || n == "¹" || n == "²" || n == "³";
}
bool bad_sign(unsigned char c) { return c < 32 || c == 127 || std::strchr("\\/:*?\"<>|", c); }

std::vector<fs::path> lists() {  // where Obsidian keeps its own, by the ways to install it
    std::vector<fs::path> r;
#ifdef _WIN32
    if (const wchar_t* d = _wgetenv(L"APPDATA"); d && *d) r.push_back(fs::path(d) / "obsidian" / "obsidian.json");
#else
    const char *x = std::getenv("XDG_CONFIG_HOME"), *h = std::getenv("HOME"); const bool own = x && *x == '/', home = h && *h == '/';
    if (own) r.push_back(fs::path(x) / "obsidian/obsidian.json"); else if (home) r.push_back(fs::path(h) / ".config/obsidian/obsidian.json");
    if (home) for (const char* p : {".var/app/md.obsidian.Obsidian/config/obsidian/obsidian.json", "snap/obsidian/current/.config/obsidian/obsidian.json"}) r.push_back(fs::path(h) / p);
#endif
    return r;
}

bool write_new(const fs::path& p, const std::string& text) {  // false: there is something of this name
#ifdef _WIN32
    if (std::error_code e; fs::is_symlink(fs::symlink_status(p, e))) return false;  // here "x" makes the file that a link leads to, which may be anywhere
    FILE* f = _wfopen(p.c_str(), L"wbx");
#else
    FILE* f = std::fopen(p.c_str(), "wbx");
#endif
    if (!f) { if (errno == EEXIST) return false; const int e = errno; if (e == ENOSPC) throw std::runtime_error(kDiskFull); throw FileError(std::string("cannot write a note: ") + std::strerror(e), "ノートを書けませんでした。保管庫のフォルダに書き込めるか確かめてください。"); }
    const bool all = std::fwrite(text.data(), 1, text.size(), f) == text.size(), done = std::fclose(f) == 0; if (all && done) return true;
    std::error_code ec; fs::remove(p, ec); throw std::runtime_error(kDiskFull);  // half a note is none
}
}  // namespace

std::vector<Notes::Place> Notes::vaults() {
    struct Known { Place at; double used; }; std::vector<Known> r; std::error_code ec;
    for (auto& f : lists()) if (fs::exists(f, ec)) try {
        const Json j = Json::parse(all_of(f)); const Json* v = j.find("vaults"); if (!v) continue;
        for (auto& [id, x] : v->o) if (const std::string p = x.str("path"); !p.empty() && fs::is_directory(long_path(p), ec) && std::none_of(r.begin(), r.end(), [&](auto& y) { return y.at.path == p; })) { const Json* open = x.find("open"); r.push_back({{name_of(p), p}, x.num("ts") + (open && open->b ? 1e15 : 0)}); }
    } catch (const std::exception&) {}  // not as expected: then the folder can still be typed
    std::sort(r.begin(), r.end(), [](auto& a, auto& b) { return a.used > b.used; }); std::vector<Place> all; for (auto& x : r) all.push_back(x.at);
    return all;
}

Notes::Notes(const std::string& home, const Secret& owner, std::function<bool()> busy) : owner(owner_id(owner)), file_(home + "/.notes"), dir_(home + "/.notes-index"), key_(owner, ".notes"), busy_(std::move(busy)) {
    std::error_code ec; if (!fs::exists(fs_path(file_), ec)) return;
    std::lock_guard<std::mutex> l(m_); try { const Json j = Json::parse(read_sealed(file_, key_)); path_ = j.str("path"); folder_ = folder_name(j.str("folder")); if (!path_.empty()) start(); } catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); }  // it is chosen again
}
Json Notes::settings() const { std::lock_guard<std::mutex> l(m_); return Json::object({{"vault", path_.empty() ? "" : name_of(path_)}, {"path", path_}, {"folder", folder_}}); }

void Notes::choose(const std::string& typed, const std::string& to) {
    std::string path = typed; for (const char* s : {" ", "\"", "'"}) { path.erase(0, std::min(path.size(), path.find_first_not_of(s))); path.erase(path.find_last_not_of(s) + 1); }  // as Windows copies a path
    const std::string folder = folder_name(to);
    if (!path.empty()) {
        const fs::path p = fs_path(path).lexically_normal(); std::error_code ec;
        if (!p.is_absolute()) throw std::runtime_error("フォルダの場所を、最初から全部入力してください。例: C:\\Users\\名前\\Documents\\ノート");
        if (!fs::is_directory(long_path(utf8(p)), ec)) throw std::runtime_error("このフォルダが見つかりません: " + path);
        if (p.relative_path().empty()) throw std::runtime_error("ドライブ全体は選べません。保管庫のフォルダを選んでください。");
        path = utf8(p);
    }
    if (path.empty()) { std::error_code ec; fs::remove(fs_path(file_), ec); }  // nothing is kept of what is not used
    else { fs::create_directories(fs_path(file_).parent_path()); write_sealed(file_, key_, Json::object({{"path", path}, {"folder", folder}}).dump()); }
    std::lock_guard<std::mutex> l(m_); folder_ = folder; if (path == path_) return;
    drop(); path_ = path; choice_++; files_.clear(); listed_ = false; all_ = 0; since_ = 0; whole_ = false; loaded_ = true; if (!path.empty()) start(); else { std::error_code ec; fs::remove(fs_path(file_).parent_path(), ec); }  // if nothing else is in it
}

fs::path Notes::inside(const fs::path& root, const fs::path& p) {
    std::error_code ec; const fs::path r = fs::canonical(root, ec), c = ec ? fs::path() : fs::canonical(p, ec); if (ec) throw FileError("a folder of the vault cannot be reached: " + ec.message());  // without its name, which would stand in the window
    if (std::mismatch(r.begin(), r.end(), c.begin(), c.end()).first != r.end()) throw std::runtime_error("保管庫の外にあるフォルダは使えません。");
    return c;
}

std::string Notes::file_name(const std::string& title) {
    std::string r; auto trim = [&] { while (!r.empty() && (r.back() == ' ' || r.back() == '.')) r.pop_back(); r.erase(0, std::min(r.size(), r.find_first_not_of(" ."))); };
    for (size_t i = 0; i < title.size(); i++) {
        const unsigned char c = (unsigned char)title[i], b = i + 2 < title.size() ? (unsigned char)title[i + 1] : 0, a = b ? (unsigned char)title[i + 2] : 0;
        if (c == 0xE2 && ((b == 0x80 && ((a >= 0x8B && a <= 0x8F) || (a >= 0xA8 && a <= 0xAE))) || (b == 0x81 && a >= 0xA0 && a <= 0xAF))) { i += 2; continue; }  // signs that nobody sees, or that turn the rest around
        const char x = bad_sign(c) || std::strchr("#^[]", c) ? ' ' : char(c);  // the latter would end a link in Obsidian
        if (x != ' ' || (!r.empty() && r.back() != ' ')) r += x;
    }
    trim(); if (r.size() > kLongest) { size_t n = kLongest; while (n && ((unsigned char)r[n] & 0xC0) == 0x80) n--; r.resize(n); trim(); }
    return r.empty() ? "無題" : device(r) ? "_" + r : r;
}
std::string Notes::folder_name(const std::string& typed) {
    std::string s = typed, r; std::replace(s.begin(), s.end(), '\\', '/'); std::istringstream parts(s);
    for (std::string p; std::getline(parts, p, '/');) {
        if (p.empty()) continue;
        if (p[0] == '.' || p[0] == ' ' || p.back() == '.' || p.back() == ' ' || p.size() > 200 || device(p) || std::any_of(p.begin(), p.end(), [](char c) { return bad_sign((unsigned char)c); })) throw std::runtime_error("保存先のフォルダに、この名前は使えません: " + p);
        r += (r.empty() ? "" : "/") + p;
    }
    if (r.size() > 400) throw std::runtime_error("保存先のフォルダの名前が長すぎます。");
    return r;
}
std::string Notes::link(const std::string& vault, const std::string& file) {
    auto in = [](const std::string& s) { std::string r; for (const unsigned char c : s) { if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || std::strchr("-_.~", c)) { r += char(c); continue; } char b[4]; std::snprintf(b, sizeof b, "%%%02X", c); r += b; } return r; };
    return "obsidian://open?vault=" + in(vault) + "&file=" + in(file.ends_with(".md") ? file.substr(0, file.size() - 3) : file);
}

Json Notes::save(const std::string& title, const std::string& text) const {
    std::unique_lock<std::mutex> l(m_); const std::string path = path_, folder = folder_; l.unlock();
    if (path.empty()) throw std::runtime_error("先に、「設定」のObsidianで保管庫を選んでください。");
    if (text.size() > 8000000) throw std::runtime_error("長すぎます");
    const fs::path root = long_path(path); fs::path dir = root; std::error_code ec; if (!fs::is_directory(root, ec)) throw std::runtime_error("保管庫のフォルダが見つかりません: " + path);
    std::istringstream parts(folder); for (std::string p; std::getline(parts, p, '/');) { dir /= fs_path(p); fs::create_directory(dir, ec); inside(root, dir); }  // one after the other: nothing is made behind a link that leads elsewhere
    const std::string name = file_name(title);
    for (int i = 1; i < 10000; i++) if (const std::string n = i == 1 ? name : name + " " + std::to_string(i); write_new(dir / fs_path(n + ".md"), text)) { const std::string file = (folder.empty() ? "" : folder + "/") + n; return Json::object({{"file", file + ".md"}, {"url", link(name_of(path), file)}}); }
    throw std::runtime_error("同じ名前のノートが多すぎます。");
}

// --- Reading
namespace {
constexpr uintmax_t kLargest = 2000000;         // bytes of a note
constexpr size_t kPart = 2000000, kMost = 1000000, kText = 24000;  // numbers in a file of the index; notes; bytes of a note that are looked at closely
constexpr uint32_t kForm = 0x4B4E0004;          // of the table
using Days = std::chrono::sys_days;
int number_of(Days d) { return (int)d.time_since_epoch().count(); }
int number_of(int y, int m, int d) { const std::chrono::year_month_day x{std::chrono::year(y), std::chrono::month((unsigned)m), std::chrono::day((unsigned)d)}; return x.ok() ? number_of(Days(x)) : 0; }
std::string date_of(int day) { const std::chrono::year_month_day x{Days(std::chrono::days(day))}; char b[40]; std::snprintf(b, sizeof b, "%04d-%02u-%02u", int(x.year()), unsigned(x.month()), unsigned(x.day())); return b; }
int local_day(std::time_t t) {
    std::tm l{};
#ifdef _WIN32
    localtime_s(&l, &t);
#else
    localtime_r(&t, &l);
#endif
    return number_of(l.tm_year + 1900, l.tm_mon + 1, l.tm_mday);
}
int day_changed(int64_t changed) {
    using F = fs::file_time_type; const auto age = std::chrono::duration_cast<std::chrono::seconds>(F::clock::now() - F(F::duration(changed)));  // the epochs of the two clocks differ from system to system
    return local_day(std::time(nullptr) - (std::time_t)age.count());
}
std::string lower(std::string s) { for (char& c : s) if (c >= 'A' && c <= 'Z') c += 32; return s; }
bool has(const std::string& s, std::initializer_list<const char*> l) { return std::any_of(l.begin(), l.end(), [&](const char* x) { return s.find(x) != s.npos; }); }
size_t signs(const std::string& s) { return (size_t)std::count_if(s.begin(), s.end(), [](char c) { return ((unsigned char)c & 0xC0) != 0x80; }); }
std::string stem(const std::string& path) { const size_t a = path.rfind('/') + 1; return path.substr(a, path.rfind('.') - a); }  // a canvas and a base have a longer end
std::string folder(const std::string& path) { const size_t a = path.rfind('/'); return a == path.npos ? "" : path.substr(0, a); }
std::string trimmed(const std::string& s, const char* what = " \t\r\"'") { const size_t a = s.find_first_not_of(what); return a == s.npos ? "" : s.substr(a, s.find_last_not_of(what) + 1 - a); }
// As a word would be read: the title in a question, but not `art` in `start`.
bool stands_in(const std::string& s, const std::string& x) {
    auto sign = [](char c) { return std::isalnum((unsigned char)c) && (unsigned char)c < 128; };
    for (size_t p = 0; (p = s.find(x, p)) != s.npos; p++) if (!(p && sign(s[p - 1]) && sign(x[0])) && !(p + x.size() < s.size() && sign(s[p + x.size()]) && sign(x.back()))) return true;
    return false;
}
std::string without_date(const std::string& s) { static const std::regex date("^(19|20)[0-9]{2}[-/._ ]?[0-9]{2}([-/._ ]?[0-9]{2})?[-_ ]*"); return std::regex_replace(s, date, ""); }

// The sign that begins at `i`, 0 at the end; and where the one before it begins.
uint32_t sign_at(const std::string& s, size_t i) { if (i >= s.size()) return 0; const unsigned char b = (unsigned char)s[i]; const int n = b < 0x80 ? 1 : b < 0xE0 ? 2 : b < 0xF0 ? 3 : 4; uint32_t c = n == 1 ? b : b & (0x7F >> n); for (int k = 1; k < n && i + k < s.size(); k++) c = c << 6 | ((unsigned char)s[i + k] & 0x3F); return c; }
size_t begin_of(const std::string& s, size_t i) { while (i && ((unsigned char)s[--i] & 0xC0) == 0x80) {} return i; }
bool kanji(uint32_t c) { return c == 0x3005 || (c >= 0x3400 && c <= 0x9FFF); }
bool katakana(uint32_t c) { return c >= 0x30A1 && c <= 0x30FF && c != 0x30FB; }
bool latin(uint32_t c) { return c < 0x80 ? std::isalnum((int)c) : c >= 0xC0 && c < 0x2000; }
struct Text { std::string all, title, said; int day = 0; };  // all: without the marks around what stands in front; title: other names of it, said: its tags
Text parsed(std::string s) {
    if (s.starts_with("\xEF\xBB\xBF")) s.erase(0, 3);
    Utf8Stream u; Text t; t.all = u.push(s); t.all += u.flush(); std::erase(t.all, '\r'); std::erase(t.all, '\0'); if (!t.all.starts_with("---\n")) return t;
    const size_t e = t.all.find("\n---", 3); if (e == t.all.npos) return t;
    std::istringstream head(t.all.substr(4, e - 3)); std::string key; for (std::string l; std::getline(head, l);) {
        const size_t c = l.find(':'); if (c != l.npos && l[0] != ' ' && l[0] != '-') { key = lower(l.substr(0, c)); l.erase(0, c + 1); }
        if (key == "title" || key == "aliases" || key == "alias") t.title += trimmed(l, " \t-[]\"',") + "\n"; else if (key == "tags" || key == "tag") t.said += l + "\n"; else if (!t.day && (key == "date" || key == "created")) t.day = Notes::day_of(l);
    }
    t.all.erase(0, 4); t.all.erase(e - 4, 4); return t;  // it stays as text
}
// Nouns in hiragana, which only what stands around them tells: 今夜はえびの, むぎの薬.
static void add_plain(const std::string& q, std::vector<std::string>& r) {
    static const std::set<std::string> others{"これ", "それ", "あれ", "どれ", "ここ", "そこ", "あそこ", "どこ", "こちら", "そちら", "どちら", "いつ", "いつも", "なに", "なん", "だれ", "どなた", "もの", "こと", "ため", "よう", "とき", "ところ", "ほか", "ほう", "あと", "まえ", "うち", "まま", "つもり", "はず", "わけ", "たち", "ひと", "ひとつ", "ふたつ", "みんな", "みな", "すべて", "ぜんぶ", "たくさん", "いくつ", "いくら", "さっき", "このあいだ", "おすすめ", "やり", "まとめ", "はじめ", "おわり", "おなじ", "ふつう", "いろいろ", "さまざま", "それぞれ", "われわれ", "わたし", "あなた", "ぼく", "おれ", "しかた", "やつ", "いま", "きょう", "きのう", "あした", "これら", "それら", "から", "まで", "だけ", "ほど", "くらい", "ぐらい", "など", "より", "ばかり", "との", "への", "での", "ください"};
    static const char* const kEnds[] = {"って", "した", "する", "ない", "いい", "よい", "ます", "です", "いつま", "しよう", "ろう"}, * const kThis[] = {"この", "その", "あの", "どの"};
    const auto kana = [](uint32_t c) { return c >= 0x3041 && c <= 0x3096; }; const auto particle = [](uint32_t c) { return c == 0x306E || c == 0x3092 || c == 0x306F || c == 0x304C || c == 0x306B || c == 0x3068 || c == 0x3067 || c == 0x3082; };  // の を は が に と で も
    for (size_t i = 0; i < q.size();) {
        const uint32_t c = sign_at(q, i); if (!kana(c)) { size_t k = i + 1; while (k < q.size() && ((unsigned char)q[k] & 0xC0) == 0x80) k++; i = k; continue; }
        size_t e = i; while (e < q.size() && kana(sign_at(q, e))) e += 3;
        if (!i && e == q.size() && e <= 15) { r.push_back(q); return; }  // nothing else: a word that was found so
        size_t a = i; if (i && particle(c)) a += 3;  // behind another word its particle comes first; without one it is the end of a verb
        bool may = !i || a > i || !(kanji(sign_at(q, begin_of(q, i))) || katakana(sign_at(q, begin_of(q, i))));
        while (may && a < e) {  // えびとかにの: two of them
            size_t z = a; while (z < e && (z < a + 6 || !particle(sign_at(q, z)))) z += 3;
            const std::string w = q.substr(a, z - a); may = z < e && w.size() >= 6 && w.size() <= 15 && !others.count(w) && !std::any_of(std::begin(kEnds), std::end(kEnds), [&](const char* x) { return w.ends_with(x); }) && !std::any_of(std::begin(kThis), std::end(kThis), [&](const char* x) { return w.starts_with(x); });
            if (may && std::find(r.begin(), r.end(), w) == r.end()) r.push_back(w);
            a = z + 3;
        }
        i = e;
    }
}
// The words of a text, and every sign that is a word of its own, as in 母の.
void for_words(const std::string& s, const std::function<void(uint64_t, float)>& f) {
    for_terms(s, f); uint32_t before = 0, at = 0; auto joins = [](uint32_t c) { return c == 0x3005 || (c >= 0x30A1 && c <= 0x30FF) || (c >= 0x3400 && c <= 0x9FFF); };
    for (size_t i = 0; i <= s.size();) {
        const unsigned char b = i < s.size() ? (unsigned char)s[i] : 0; const int n = b < 0x80 ? 1 : b < 0xE0 ? 2 : b < 0xF0 ? 3 : 4; uint32_t c = n == 3 ? b & 15 : 0; for (int k = 1; n == 3 && k < 3; k++) c = c << 6 | (i + k < s.size() ? (unsigned char)s[i + k] & 0x3F : 0);
        if (at >= 0x3400 && at <= 0x9FFF && !joins(before) && !joins(c)) f(at * 0x9E3779B97F4A7C15ull & ~1ull, 1);
        before = at; at = c; i += n;
    }
    std::vector<std::string> plain; add_plain(s, plain); for (auto& w : plain) { uint64_t h = 14695981039346656037ull; for (unsigned char c : w) h = (h ^ c) * 1099511628211ull; f(h * 0x9E3779B97F4A7C15ull & ~1ull, 1); }
}
// Who is spoken of with a title: 田中さん, 山本部長. The index knows of these names that they are some.
std::vector<std::string> called_in(const std::string& s) {
    static const std::set<std::string> others{"患者", "業者", "店員", "医者", "大家", "読者", "看護師", "運転手"}; std::vector<std::string> r;
    for (const char* x : {"さん", "ちゃん", "くん", "君", "様", "部長", "課長", "係長", "先輩", "先生"}) for (size_t p = 0; (p = s.find(x, p)) != s.npos; p += 3) {
        size_t a = p; int n = 0; while (a && n < 12) { const size_t b = begin_of(s, a); const uint32_t c = sign_at(s, b); if (!kanji(c) && !katakana(c) && !(latin(c) && c >= 0xC0)) break; a = b; n++; }
        if (n > 1) if (std::string name = folded(s.substr(a, p - a)); !others.count(name)) r.push_back(std::move(name));
    }
    return r;
}
uint32_t mark_of(const std::string& name) { uint64_t h = 14695981039346656037ull; for (unsigned char c : "\1" + name) h = (h ^ c) * 1099511628211ull; return uint32_t(h * 0x9E3779B97F4A7C15ull >> 38); }
// The words of a note with their weights: those of its name, its headings and its tags count more than one that is only said.
std::vector<uint32_t> words_of(const std::string& path, const Text& t) {
    std::unordered_map<uint32_t, float> w; auto add = [&](const std::string& s, float weight) { for_words(s, [&](uint64_t h, float) { w[uint32_t(h >> 38)] += weight; }); };
    // A link to the note of a conversation (keeper.h) tells what was asked there, not what this note is about.
    std::string all; for (size_t p = 0; p < t.all.size();) { size_t e = t.all.find("[[", p); while (e != t.all.npos && !(e + 13 < t.all.size() && t.all[e + 6] == '-' && t.all[e + 9] == '-' && t.all[e + 12] == ' ' && std::isdigit((unsigned char)t.all[e + 2]))) e = t.all.find("[[", e + 2); all += t.all.substr(p, e == t.all.npos ? e : e - p); if (e == t.all.npos) break; p = std::min(t.all.find("]]", e), t.all.size()); }
    for (const std::string& of : {stem(path), all}) for (auto& x : called_in(of)) w[mark_of(x)] = 1;
    add(stem(path), 8); add(folder(path), 2); add(t.title, 8); add(t.said, 6); add(all, 1);
    for (size_t p = 0, e; p < t.all.size(); p = e + 1) {
        e = std::min(t.all.find('\n', p), t.all.size()); if (t.all[p] == '#') add(t.all.substr(p, e - p), t.all[p + 1] == '#' || t.all[p + 1] == ' ' ? 3 : 0);
        for (size_t a = p; (a = t.all.find('#', a)) < e; a++) if (a && (t.all[a - 1] == ' ' || t.all[a - 1] == '\n') && a + 1 < e && t.all[a + 1] != ' ' && t.all[a + 1] != '#') add(t.all.substr(a + 1, std::min(t.all.find(' ', a), e) - a - 1), 5);
    }
    std::vector<uint32_t> r; r.reserve(w.size()); for (auto& [h, x] : w) r.push_back(h << 6 | uint32_t(std::clamp(x * 2, 1.f, 63.f))); return r;
}
std::vector<std::string> links_in(const std::string& s) {
    std::vector<std::string> r; for (size_t p = 0; r.size() < 30 && (p = s.find("[[", p)) != s.npos; p += 2) if (const size_t e = s.find_first_of("]|#\n", p + 2); e != s.npos && e > p + 2 && s[e] != '\n') { std::string x = s.substr(p + 2, e - p - 2); r.push_back(folded(x.substr(x.rfind('/') + 1))); }
    return r;
}
}  // namespace

// A note as it is now. The index knows only what lies in the vault, but a link may have come into its place.
static std::string text_at(const fs::path& base, const std::string& path) {
    const fs::path p = long_path(utf8(base / fs_path(path))); std::error_code ec; Notes::inside(base, p.parent_path()); if (in_cloud(p) || fs::symlink_status(p, ec).type() != fs::file_type::regular || fs::file_size(p, ec) > kLargest || ec) throw std::runtime_error("no such note");
    return readable(all_of(p));
}
// The same as words: of a base only the names of its views, as finding its notes takes a while.
static std::string words_at(const fs::path& base, const std::string& path) { const Vault_kind k = vault_kind(path); const std::string s = text_at(base, path); return k == Vault_kind::CANVAS ? canvas_text(s) : k == Vault_kind::BASE ? base_names(s) : s; }
int Notes::today() { return local_day(std::time(nullptr)); }
static const std::regex& whole_date() { static const std::regex r("(^|[^0-9])((?:19|20)[0-9]{2})(?:[-/._]([0-9]{1,2})[-/._]([0-9]{1,2})|年 ?([0-9]{1,2})月 ?([0-9]{1,2})日|([0-9]{2})([0-9]{2}))(?![0-9])"); return r; }
static int day_in(const std::smatch& m) { for (int i : {3, 5, 7}) if (m[i].matched) return number_of(std::stoi(m[2]), std::stoi(m[i]), std::stoi(m[i + 1])); return 0; }
int Notes::day_of(const std::string& text) { std::smatch m; const std::string s = text.substr(0, 300); return std::regex_search(s, m, whole_date()) ? day_in(m) : 0; }
std::vector<std::pair<int, int>> Notes::days(const std::string& question, int today) {
    std::vector<std::pair<int, int>> r; std::string s = lower(folded(question.substr(0, 2000))); auto add = [&](int a, int e) { if (a && e >= a) r.push_back({a, e}); };
    for (std::smatch m; std::regex_search(s, m, whole_date());) { if (const int d = day_in(m)) add(d, d); s = m.prefix().str() + " " + m.suffix().str(); }
    const std::chrono::year_month_day now{Days(std::chrono::days(today))}; const int y = int(now.year()), mo = (int)unsigned(now.month()), week = today - (int)std::chrono::weekday(Days(std::chrono::days(today))).iso_encoding() + 1;
    auto month = [&](int year, int m) { while (m < 1) m += 12, year--; while (m > 12) m -= 12, year++; const int a = number_of(year, m, 1); add(a, number_of(year + m / 12, m % 12 + 1, 1) - 1); };
    static const std::regex of_year("((?:19|20)[0-9]{2})(?:年 ?([0-9]{1,2})月|[-/]([0-9]{1,2}))(?![-/0-9])"), of_month("(^|[^0-9/-])([0-9]{1,2})(?:月 ?([0-9]{1,2})日|/([0-9]{1,2}))(?![0-9/])"), only("(^|[^0-9])([0-9]{1,2})月(?!間)");
    for (std::smatch m; std::regex_search(s, m, of_year);) { month(std::stoi(m[1]), std::stoi(m[2].matched ? m[2] : m[3])); s = m.prefix().str() + " " + m.suffix().str(); }
    // Without a year it may be the last one or the next one.
    for (std::smatch m; std::regex_search(s, m, of_month);) { for (int k : {-1, 0, 1}) { const int d = number_of(y + k, std::stoi(m[2]), std::stoi(m[3].matched ? m[3] : m[4])); add(d, d); } s = m.prefix().str() + " " + m.suffix().str(); }
    for (std::smatch m; std::regex_search(s, m, only);) { if (const int x = std::stoi(m[2]); x > 0 && x < 13) for (int k : {-1, 0, 1}) month(y + k, x); s = m.prefix().str() + " " + m.suffix().str(); }
    if (has(s, {"一昨日", "おととい", "day before yesterday"})) add(today - 2, today - 2); else if (has(s, {"昨日", "きのう", "昨晩", "昨夜", "yesterday"})) add(today - 1, today - 1);
    if (has(s, {"今日", "きょう", "本日", "今朝", "今晩", "today", "tonight"})) add(today, today);
    if (has(s, {"明日", "あした", "tomorrow"})) add(today + 1, today + 1);
    if (has(s, {"明後日", "あさって"})) add(today + 2, today + 2);
    if (has(s, {"今週", "this week"})) add(week, week + 6);
    if (has(s, {"先週", "last week"})) add(week - 7, week - 1);
    if (has(s, {"来週", "next week"})) add(week + 7, week + 13);
    if (has(s, {"今月", "this month"})) month(y, mo);
    if (has(s, {"先月", "last month"})) month(y, mo - 1);
    if (has(s, {"来月", "next month"})) month(y, mo + 1);
    return r;
}
static const char* const kDone[] = {"り", "き", "ぎ", "け", "げ", "み", "び"};
std::vector<std::string> Notes::subjects(const std::string& question) {
    static const std::set<std::string> asks{"ノート", "メモ", "obsidian", "今日", "本日", "今朝", "今夜", "今晩", "昨日", "一昨日", "明日", "明後日", "今週", "先週", "来週", "今月", "先月", "来月", "今年", "去年", "昨年", "来年", "最近", "最新", "直近", "現在", "以前", "前回", "今回", "内容", "一覧", "要約", "説明", "情報", "全部", "全て", "結局", "質問", "回答", "場合", "自分", "必要", "教", "書", "見", "探", "調", "出", "言", "思", "話", "私", "僕", "俺", "君", "今", "人", "時", "中", "前", "後", "上", "下", "方", "事", "物", "所", "次", "他", "日", "月", "年", "回", "分", "点", "型", "気", "手", "目", "間",
        "a", "an", "the", "of", "to", "in", "on", "at", "for", "and", "or", "is", "are", "was", "were", "be", "do", "does", "did", "my", "your", "our", "what", "when", "where", "who", "which", "how", "why", "me", "you", "we", "it", "this", "that", "these", "with", "from", "by", "about", "tell", "please", "note", "notes", "any", "have", "has", "had", "can", "could", "should", "will", "there", "as", "if", "not", "so", "much", "many", "say", "says", "said", "write", "wrote", "written", "today", "yesterday", "tomorrow", "week", "month", "last", "next", "find", "show", "list", "in", "am", "i"};
    std::vector<std::string> r; for (auto& n : nouns(question.size() > 3000 ? question.substr(0, 1500) + "\n" + question.substr(question.size() - 1500) : question, 1)) {
        if (n.size() < 2 || (n.size() == 3 && (unsigned char)n[0] > 0xE2)) {  // one sign: a word only with a particle behind it, as in 母の
            bool word = false; for (size_t p = 0; !word && (p = question.find(n, p)) != question.npos;) { p += n.size(); word = p == question.size(); for (const char* x : {"の", "は", "が", "を", "に", "と", "で", "も", "、", "？", "?", "。", " "}) word = word || question.compare(p, std::strlen(x), x) == 0;
                word = word || (question.compare(p, 6, "って") == 0 && (std::string_view(kSurnames).find(" " + n + " ") != std::string_view::npos || std::string_view(kTownsToo).find(" " + n + " ") != std::string_view::npos)); }  // 森ってどうした？, but not 買って
            if (n.size() < 2 || !word) continue;
        }
        if (asks.count(lower(n)) || n.starts_with("何") || n.starts_with("誰")) continue;
        std::string rest = n; for (const char* x : {"年", "月", "日", "時", "分"}) for (size_t p; (p = rest.find(x)) != rest.npos;) rest.erase(p, std::strlen(x)); if (rest.find_first_not_of("0123456789.") == rest.npos) continue;  // a date
        r.push_back(n);
    }
    {   // One sign and what is done with it, as one word: 水やり, 窓ふき, 草むしり. A particle or the end stands behind it.
        static const std::set<std::string> none{"代わり", "変わり", "終わり", "始まり", "決まり", "集まり", "止まり"}; const std::string q = question.substr(0, 1500); const auto kana = [&](size_t i) { return !q.compare(i, 2, "\xE3\x81") || (!q.compare(i, 2, "\xE3\x82") && i + 2 < q.size() && (unsigned char)q[i + 2] < 0x97); }; const auto sign = [&](size_t i) { return i + 2 < q.size() && (unsigned char)q[i] >= 0xE4 && (unsigned char)q[i] <= 0xE9; };
        for (size_t i = 0; i + 9 <= q.size(); i++) if (sign(i) && !(i >= 3 && sign(i - 3)) && kana(i + 3)) for (size_t n = 9; n <= 15 && i + n <= q.size() && kana(i + n - 3); n += 3) {
            const std::string w = q.substr(i, n); if (std::none_of(std::begin(kDone), std::end(kDone), [&](const char* x) { return w.ends_with(x); }) || none.count(w) || w.starts_with("何") || w.starts_with("誰")) continue;
            bool word = i + n == q.size(); for (const char* x : {"の", "は", "が", "を", "も", "、", "？", "?", "。", " "}) word = word || q.compare(i + n, std::strlen(x), x) == 0; if (word) { r.push_back(w); break; }
        }
    }
    add_plain(question.substr(0, 1500), r); return r;
}
// Whether `word` stands in `s` with a sign before it that `before` allows, and one behind it that `behind` does. 0: the begin or the end.
template <class F> static bool stands(const std::string& s, std::initializer_list<const char*> words, F&& fits) {
    for (const char* w : words) for (size_t p = 0; (p = s.find(w, p)) != s.npos; p++) if (fits(p ? sign_at(s, begin_of(s, p)) : 0u, sign_at(s, p + std::strlen(w)))) return true;
    return false;
}
bool Notes::asks_web(const std::string& question) {
    static const std::regex also("(ネット|ウェブ|web|インターネット|オンライン)(上)?で(も|は)?(、)?(もう一度|一応|ちゃんと|詳しく|少し|ちょっと)?(調べ|検索|探|確認|見て)");
    return std::regex_search(lower(question.substr(0, 2000)), also) || has(lower(question), {"http://", "https://", "ネットで調べ", "ネットで検索", "ネットで探", "ネット検索", "ウェブで調べ", "ウェブで検索", "webで調べ", "webで検索", "web検索", "オンラインで調べ", "ググ", "search the web", "search online", "look up online", "on the web"});
}
bool Notes::only_web(const std::string& question) {
    static const std::set<std::string> how{"ネット", "ウェブ", "web", "インターネット", "オンライン", "検索", "確認", "一度", "一応", "少", "詳", "上", "願", "search", "look", "up", "online", "too", "also", "now", "internet"};
    if (question.size() > 90 || !asks_web(question) || question.find("://") != question.npos) return false; const auto l = subjects(question); return std::all_of(l.begin(), l.end(), [](auto& w) { return how.count(lower(w)) > 0; });
}
bool Notes::only_on(const std::string& question) {
    static const std::regex on("^((はい|うん|ええ|いいよ|いいです|わかった|了解|それで|では|じゃあ|ok|okay|yes|please|早く|はやく|急いで|そのまま|どんどん|もっと|全部|最後まで|お願い(します|する)?|頼む|頼みます|任せ(る|た|ます)|(進め|すすめ|続け|つづけ|始め|はじめ)(ろ|よ|て|る)?|やれ|やって|やろう|して|しろ|続き|つづき|続行|再開|作業|開始|実行|しといて|いって|いけ|くれ|ください|下さい|ね|よ|を|も|から|go on|go ahead|continue|proceed|do it|carry on)( |\\n|、|。|！|!|,|\\.|…|〜|ー)*)+$", std::regex::icase);
    return question.size() <= 90 && std::regex_search(question, on);
}
// It only knows words. What is likely to be in notes counts as own, and in doubt it is.
// What all the world talks about.
static bool of_all(const std::string& s) {
    static const std::regex world("(^|[^a-z])(weather|forecast|news|president|prime minister|election|population|stock|exchange rate|interest rate|inflation|olympics?|world cup|nobel|earthquake|typhoon|release|movies?|match|score)(?![a-z])");
    return has(s, {"天気", "気温", "降水", "台風", "地震", "ニュース", "首相", "総理", "大統領", "大臣", "国会", "選挙", "衆院選", "参院選", "知事選", "法律", "税率", "消費税", "人口", "株", "為替", "円安", "円高", "政策金利", "日銀", "日本銀行", "相場", "物価", "最低賃金", "オリンピック", "ワールドカップ", "ノーベル賞", "世界記録", "祝日", "何の日", "発売", "公開", "放送", "配信", "番組", "映画", "アニメ", "ゲーム", "ドラマ", "新作", "試合", "優勝", "事件", "裁判", "戦争", "情勢", "確定申告", "年末調整", "ふるさと納税", "共通テスト"}) || std::regex_search(s, world);
}
bool Notes::of_now(const std::string& question) {
    const std::string s = lower(question.substr(0, 4000)); static const std::regex now("(^|[^a-z])(today|tonight|tomorrow|now|latest|current|upcoming|next|this (week|weekend|month|year|season))(?![a-z])");
    return of_all(s) && (has(s, {"今日", "本日", "今夜", "今晩", "明日", "明後日", "今週", "来週", "今月", "来月", "今年", "来年", "今期", "今シーズン", "今の", "いまの", "今やって", "現在", "最新", "直近", "次の"}) || std::regex_search(s, now));
}
bool Notes::is_own(const std::string& question) {
    std::string s = lower(question.substr(0, 4000)); for (size_t a; (a = s.find("『")) != s.npos;) { const size_t e = s.find("』", a); s.erase(a, e == s.npos ? 3 : e + 3 - a); }  // the title of a work
    for (const char* x : {"たくさん", "皆さん", "みなさん", "赤ちゃん", "ちゃんと", "僕のヒーロー", "母の日", "父の日", "発売予定", "公開予定", "開催予定", "放送予定", "配信予定", "tell me", "give me", "show me", "let me", "help me", "how do i", "how can i", "can i", "do i need", "war ii", "war i"}) for (size_t p; (p = s.find(x)) != s.npos;) s.erase(p, std::strlen(x));
    if (about_notes(question)) return true;
    // The person and those around.
    static const std::regex mine("(^|[^a-z'])(my|mine|our|ours|i|i'm|i've|me|we|remind)(?![a-z])");
    if (has(s, {"わたし", "あたし", "自分の", "自分が", "自分は", "我が家", "我が社", "弊社", "当社", "自宅", "実家", "家族", "友達", "友人", "同僚", "上司", "部下", "社内", "部署", "取引先", "面接", "面談", "予約", "買った", "借りた", "貸した", "もらった", "あげた", "預けた", "頼んだ", "頼まれ", "言ってた", "言ってまし", "言っていた", "言われた", "決めた", "忘れ物", "落とし物", "失くした", "なくした", "荷物", "届いた", "つもり", "暗証番号", "内線", "議事録", "宿題"}) || std::regex_search(s, mine)) return true;
    const auto word = [](uint32_t a, uint32_t b) { return !kanji(a) && !kanji(b); }; const auto called = [](uint32_t a, uint32_t b) { return kanji(a) || katakana(a) || latin(a) || (a >= 0x3041 && a <= 0x3096 && b != 0x307E && b != 0x307D && b != 0x3059); };  // not さんま, さんぽ, さんすう
    if (stands(s, {"私", "僕", "俺"}, word) || stands(s, {"さん", "ちゃん", "くん"}, called) || stands(s, {"君"}, [](uint32_t a, uint32_t b) { return kanji(a) && !kanji(b); }) || stands(s, {"うち"}, [](uint32_t a, uint32_t b) { return a != 0x306E && a != 0x305D && b != 0x4E0A && !kanji(a) && !kanji(b); })) return true;  // not のうち, そのうち
    if (stands(s, {"母", "父", "妻", "夫", "息子", "娘", "兄", "姉", "弟", "妹", "祖父", "祖母", "嫁", "旦那", "家"}, [&](uint32_t a, uint32_t b) { return word(a, b) && a != 0x306E; }) || stands(s, {"部長", "課長", "係長", "店長", "先輩", "後輩"}, [](uint32_t a, uint32_t) { return a != 0x623F; })) return true;  // ゴッホの妻, 官房長 are others
    // Days, plans and appointments: but not those of the whole world.
    static const std::regex soon("(^|[^a-z])(today|yesterday|tomorrow|(last|next|this) (week|month)|(the|this|that) (meeting|project|appointment|deadline|trip))(?![a-z])");
    if (of_all(s)) return false;
    const auto plan = [](uint32_t a, uint32_t b) { return !katakana(a) && !latin(a) && !katakana(b); };  // マンハッタン計画, プロジェクトマネージャー are not
    static const std::regex wish("(読み|行き|見|やり|買い|食べ|作り|覚え|試し)たい(本|店|所|場所|国|映画|曲|物|もの|こと|事|料理|単語|順|リスト)");  // things he keeps a list of
    return std::regex_search(s, soon) || has(s, {"今日", "昨日", "明日", "一昨日", "おととい", "明後日", "あさって", "先週", "今週", "来週", "先月", "来月", "今度の", "この前", "この間", "さっき", "年末", "正月", "っけ", "予定", "打ち合わせ", "締め切り", "締切", "〆切", "案件", "進捗", "いくらだった", "どうなった", "どうなって", "会社の", "会社で", "会社に", "前回の", "次回の", "たはず"}) || std::regex_search(s, wish)
        || stands(s, {"計画", "プロジェクト"}, plan) || (!has(s, {"国際会議", "首脳会議", "閣僚会議", "平和会議", "軍縮会議"}) && stands(s, {"会議"}, plan));
}
bool Notes::in_story(const std::vector<std::string>& asked, const std::string& text) {
    static const std::regex story("(物語|小説|ストーリー|短編|昔話|童話|寸劇|シーン|場面|セリフ|台詞)(?:(?!。)[^\n]){0,60}(書い|書こ|作っ|作ろ|続け|始め|創作|考え)|ロールプレイ|なりきっ|(の役|を演じ)(?:(?!。)[^\n]){0,20}(て|で|しよ)|(write|tell|make up|continue|invent)[^\n.]{0,60}\\b(story|tale|novel|scene)\\b|role-?\\s?play", std::regex::icase);
    static const std::regex mine("ノート|メモ|日記|予定|っけ|覚えて|obsidian|\\bmy (notes?|diary|calendar|plans?)\\b|did i ", std::regex::icase);
    const auto l = wishes_in(text); const auto his = [](const std::string& s) { return about_notes(s) || std::regex_search(s, mine); }; const auto told = [](const std::string& s) { return std::regex_search(s, story) || tale(s); };
    if (std::any_of(l.begin(), l.end(), [&](auto& s) { return told(s) && !his(s); })) return l.size() < 2 || !his(l.back()) || told(l.front());
    return !l.empty() && !his(l.back()) && std::any_of(asked.begin(), asked.end(), [&](auto& x) { const auto l = wishes_in(x); return std::any_of(l.begin(), l.end(), told); });
}
bool Notes::to_be_done(const std::string& text) {
    static const std::regex to_do("(て|で|に)(くれ|もら|いただ|頂|ほし|欲し|おい)(?:(?!。)[^\n]){0,30}$|(に|を|は|変更|修正)(できる|できます|お願い)(?:(?!。)[^\n]){0,24}$"); return std::regex_search(text, to_do);
}
bool Notes::only_asks(const std::string& text) {
    static const std::regex tell("(教え|見せ|聞かせ|読ん|読み上げ|説明し)(て|で)(?:(?!。)[^\n]){0,24}$"), ask("(\\?|？|だった|でした|かな|っけ)(。|！|!|\\s)*$|^\\s*(what|when|where|who|which|how|is|are|do|does|did)\\b", std::regex::icase);
    return std::regex_search(text, tell) || (std::regex_search(text, ask) && !to_be_done(text));
}
bool Notes::leaves(const std::string& story, const std::string& text, bool after) {
    static const std::regex of_it("主人公|登場|人物|場面|結末|台詞|セリフ|文章|物語|小説|話の|題名|「|\"");
    static const std::regex wish("((て|で)(おいて|ください|下さい|くれ|くれる|くれない|ほしい|欲しい|もらえる|ね|よ)?|と[いっ]て|だった|でした|かな|っけ|お願い(します)?|\\?|？)(。|！|!|\\s)*$");  // it asks, or wants something done
    if (text.size() > 200 || !std::regex_search(text, wish) || (asks_for_text(text) && !has(text, {"書き換え", "書きかえ", "書き加え", "書き込", "書き足"})) || std::regex_search(text, of_it)) return false;
    const auto of = subjects(text); if (of.empty()) return after;
    const std::string told = lower(story); return told.find(of[0]) == told.npos && fit(text).any >= 0.3;  // the first word says of whom or what it is: his name, its colour
}
namespace {
// Whether a word is somebody the notes speak of by his surname, or by all of his name, and nothing more: 柏木の成績が上がった。 A leak weighs more than a search that has to be asked for with 調べて.
// What stands beside it tells the players and the actors from the friends, and the first lines tell the people of a story.
bool surname_alone(const std::string& text, const std::string& w) {
    const auto stands_in = [](const char* list, const std::string& x) { return x.size() >= 3 && std::string_view(list).find(" " + x + " ") != std::string_view::npos; };
    static const std::regex story("登場人物|キャラ|物語|小説|原作|アニメ|漫画|マンガ|ゲーム|調べたこと"), known("^(選手|投手|捕手|監督|首相|総理|大統領|大臣|議員|知事|市長|名人|九段|八冠|横綱|城|家(の|は)|駅|市|町|村|区|県|通り|川|山|湖|港|線|空港|温泉|神社|寺|屋|園|堂|社|製|組|銀行|工業|製作所|商店|書店|自動車|高校|大学|中学|小学)"),
        beside("選手|俳優|女優|歌手|声優|タレント|アイドル|芸人|戦国|武将|幕府|推し|(の(大)?ファン)"),
        near("歳|才(、|。|で)|誕生日|電話|連絡|住所|住んで|住む|暮ら|同級生|同期|同僚|幼なじみ|幼馴染|友人|友達|友だち|親友|隣の|クラス|取引先|患者|生徒|教え子|部活|サークル|バイト|ゼミ|飲み(に|会)|貸し|借り|返す|返した|面談|打ち合わせ|上司|部下|後輩|先輩|親戚|いとこ|従兄|従姉|保護者|会う|会った|来る|来た|転職|退職|入院|結婚|離婚|喧嘩|相談|紹介|送る|送った|担当|勤め|働"),
        towns("^(が|は|と|に|の)(?:(?!。)[^\\n]){0,24}(歳|誕生日|連絡|同級生|同期|同僚|友人|友達|後輩|先輩|上司|部下|飲み|貸し|借り|返|言|話し|怒|喜|泣|来た|来る|転職|退職|入院|結婚|離婚|喧嘩|相談|紹介|好き|成績|担当)|^(は|が|も)(?:(?!。)[^\\n]){1,24}を(書い|買っ|作っ|歌っ|食べ|飲ん|始め|辞め|やめ|見せ|くれ|もらっ|持っ|忘れ|頼ん|休ん|習っ|受け|引い)|^(、|と)[^\\n]{0,20}(飲み|打ち合わせ|面談|会食)");
    bool alone = stands_in(kSurnames, w), town = !alone && stands_in(kTownsToo, w), whole = false;
    for (size_t n = 6; !alone && !town && n <= 9 && n + 3 <= w.size() && w.size() <= 18; n += 3) whole |= stands_in(kSurnames, w.substr(0, n));  // 柏木健太
    if ((!alone && !town && !whole) || std::regex_search(text.substr(0, 600), story)) return false;
    const auto kanji = [&](size_t p) { return p + 2 < text.size() && ((unsigned char)text[p] >= 0xE4 && (unsigned char)text[p] <= 0xE9); };
    for (size_t p = 0; (p = text.find(w, p)) != text.npos; p += w.size()) {
        const size_t end = p + w.size(), a = p ? text.rfind('\n', p - 1) + 1 : 0, b = std::min(text.find('\n', p), text.size()); const std::string line = text.substr(a, std::min<size_t>(b - a, 600)), behind = text.substr(end, 120);
        if ((p >= 3 && kanji(p - 3)) || std::regex_search(behind, known) || std::regex_search(line, beside)) continue;
        if (town ? std::regex_search(behind, towns) && !kanji(end) : std::regex_search(line, near) || (alone && !kanji(end))) return true;
    }
    return false;
}
}  // namespace
Notes::Kind Notes::names(const std::string& text, const std::string& word) {
    static const std::string people = "主治医|担任|担当(?:者)?|責任者|先生|妹|弟|姉|兄|母|父|祖母|祖父|娘|息子|妻|夫|彼女|彼氏|友人|友達|上司|部下|同僚|社長|部長|課長|大家|税理士|弁護士", title = "さん|様|さま|氏|先生|医師|部長|課長|社長|店長";
    static const std::regex called("^( ?(?:(?!さん|様|氏|先生| |、|。|は|が|の|を|に|と)[^\\x00-\\x7f\\x80-\\xbf][\\x80-\\xbf]*){0,3} ?)(" + title + ")"), role("(" + people + ")(の| ?: ?|：)$"), ended("^(。|、|\\s|$|\\))"), of_life("^(は|が)(?:(?!。)[^\\n]){0,30}(住|暮ら|通|勤|歳|才|生まれ|働)"), project("^(プロジェクト|計画|案件)|^は(?:(?!。)[^\\n]){0,60}(計画|プロジェクト|案件)(の名前|。|$)"), first("(^|\\s|:|：|、|の)$"), famous("^(さん|様|氏|先生)の(大)?ファン"),
        trade("(師|士|員|者|官|客|患|隣|大工|" + people + "|" + title + ")$"), english("(\\b(my|our) (doctor|dentist|sister|brother|mother|father|wife|husband|son|daughter|boss|landlord|lawyer|accountant|client|friend|teacher)|\\b(mr|mrs|ms|dr)\\.?|\\b(doctor|dentist|client|landlord|teacher)( is|:)) (\\w+ )?$");
    if (word.size() < 4) return surname_alone(text, word) ? PERSON : WORLD; if (!std::regex_search(word, std::regex("[^0-9., ]"))) return WORLD;
    const std::string w = lower(word), s = lower(text); if (std::regex_search(w, trade) || (w.ends_with("屋") && w != "土屋" && w != "守屋" && w != "古屋" && w != "関屋")) return WORLD; const bool katakana = w.find("\xE3\x82") != w.npos || w.find("\xE3\x83") != w.npos; Kind r = WORLD;
    for (size_t p = 0; (p = s.find(w, p)) != s.npos; p += w.size()) {
        const std::string before = s.substr(p > 60 ? p - 60 : 0, p > 60 ? 60 : p), behind = s.substr(p + w.size(), 120);
        if ((unsigned char)w[0] < 0x80) { if ((p && std::isalnum((unsigned char)s[p - 1])) || (!behind.empty() && std::isalnum((unsigned char)behind[0]))) continue; if (std::regex_search(before, english)) return PERSON; }
        if (std::regex_search(behind, famous)) continue;  // all the world knows whom. A song, a match or marks say nothing: a friend sings, a pupil has marks
        std::smatch m; if (std::regex_search(behind, m, called) && (m[1].str().empty() || (m[1].str()[0] == ' ' && std::regex_search(before, first)))) return PERSON;
        if (!katakana && std::regex_search(before, m, role) && (m[2] == "の" ? std::regex_search(behind, of_life) : w.size() <= 15 && std::regex_search(behind, ended))) return PERSON;
        if (std::regex_search(behind, project)) r = PROJECT;
    }
    return r == WORLD && surname_alone(text, word) ? PERSON : r;
}
bool Notes::asks_of_own(const std::string& question) {
    if (asks_web(question) || has(question, {"検索して", "調べて"})) return false; if (asks_who(question)) return true;
    auto words = subjects(question.substr(0, 400)); if (words.empty()) return false; if (words.size() > 12) words.resize(12);
    static const std::regex world("天気|気温|料金|値段|価格|株価|相場|営業時間|行き方|アクセス|おすすめ|お勧め|ニュース|歴史|意味|とは|方法|やり方|作り方|例|違い|\\b(weather|price|cost|news|history|meaning|how to|recommend)");
    std::vector<std::string> which; std::unique_lock<std::mutex> l(m_); if (path_.empty() || !loaded_) return false; const std::string path = path_;
    try { for (auto& x : rank("", words, nullptr, 1e-6, false)) if (!of_web(notes_[x.note])) which.push_back(notes_[x.note].path); } catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); }
    l.unlock(); std::error_code ec; const fs::path base = long_path(utf8(fs::canonical(long_path(path), ec))); if (ec) return false; const bool of_world = std::regex_search(lower(question), world);
    for (auto& p : which) try { const std::string s = text_at(base, p).substr(0, 200000); for (auto& w : words) if (const Kind k = names(s, w); k == PERSON || (k == PROJECT && !of_world)) return true; } catch (const std::exception&) {}  // it has gone meanwhile
    return false;
}
static const char* const kOwnPeople = "妹|弟|姉|兄|母|父|祖母|祖父|おばあちゃん|おじいちゃん|娘|息子|孫|妻|夫|主治医|担任|上司|部下|同僚|大家";
bool Notes::where_he_lives(const std::string& question) {
    static const std::regex place("(" + std::string(kOwnPeople) + ")(さん|の先生)?(の|が)(今)?(住んでいる|住んでる|住む|暮らしている|暮らす|いる)?(町|街|市|村|県|地元|家の(近く|周り|まわり|あたり|辺り)|近所|ところ|所|辺り|あたり|住所)(の|は|で|に|から|まで|、)"), english("\\bmy (sister|brother|mother|father|wife|husband|son|daughter)('s (town|city|place|area|neighbou?rhood)| lives)\\b");
    const std::string s = lower(question.substr(0, 400)); static const std::regex told("(に|で)(住|暮ら)(?:(?!。)[^\\n]){0,12}(" + std::string(kOwnPeople) + ")"); return (std::regex_search(s, place) && !std::regex_search(s, told)) || std::regex_search(s, english);
}
bool Notes::points_at(const std::string& question) {
    static const std::regex it("(^|、|。| |　|に|は)(その|あの)(?!(日|時|頃|ころ|後|前|間|週|月|年|朝|夜|他|ほか|場|通り|とおり|まま|うち|代わり|かわり|ため|点|よう|くらい|ぐらい|中|上|辺|あた|近く))(?:(?!の|は|って|に|が|を|と|で|も|から|まで|、|。|？)[^\\n]){3,30}(の|は|って)|(^|、|。| |　|は)(そこ|あそこ)(の|は|って|に|で|へ|まで|から)"), english("\\bits\\b|\\b(that|the same) (car|shop|store|place|cafe|restaurant|hotel|clinic|hospital|book|phone|machine|school|company)\\b");
    const std::string s = lower(question.substr(0, 400)); return std::regex_search(s, it) || std::regex_search(s, english);
}
bool Notes::from_here(const std::string& question, bool& home) {
    static const std::regex way("(うち|家|自宅|我が家|ここ|現在地|今(いる|の)(ところ|所|場所))(から)(?:(?!。|？)[^\\n]){0,60}(まで|へ|への|行き方|行くには|どれくらい|どのくらい|何分|何時間|何キロ|距離|近い|近く|最寄)|(まで|への行き方)(?:(?!。|？)[^\\n]){0,12}(うち|家|自宅|ここ|現在地)から"),
        near("(うち|家|自宅|我が家|ここ|現在地)の(近く|近所|周辺|周り|まわり|最寄)|(^|、|。)(この(辺|あたり|近く|近所)|近所|近く|最寄り?)(の|に|で)(?!.*駅前の)"), at_home("(うち|家|自宅|我が家)(から|の)"),
        english("\\bfrom (my (home|house|place|flat|apartment)|here|home) to\\b|\\bnear (me|my (home|house|place)|here)\\b|\\bnearest\\b(?!.*\\b(to|from|in|near) )");
    const std::string s = lower(question.substr(0, 400)); home = std::regex_search(s, at_home) || std::regex_search(s, std::regex("\\bmy |\\bhome\\b")); return !std::regex_search(s, std::regex("(友達|友人|隣|彼|彼女|実|" + std::string(kOwnPeople) + ")の?家(から|の)")) && (std::regex_search(s, way) || std::regex_search(s, near) || std::regex_search(s, english));
}
bool Notes::points_there(const std::string& question) {
    static const std::regex there("(^|、|。|の|今|に|は|で)(そこ|あそこ)(の|で|に|は|から|まで|へ|って)|(その|あの|この)(近く|付近|周辺|周り|まわり|あたり|辺|へん|町|街|村|土地|場所|地域|地方)|\\b(around|near|over) there\\b|\\bnearby\\b|\\bthere (now|today|tomorrow)\\b");
    return std::regex_search(lower(question.substr(0, 400)), there);
}
bool Notes::asks_who(const std::string& question) {
    static const std::regex who("^(私の|僕の|俺の|うちの|わたしの|その|この)?(案件|プロジェクト|社内|主治医|担任|担当|責任者|先生|妹|弟|姉|兄|母|父|祖母|祖父|娘|息子|妻|夫|彼女|彼氏|友人|上司|部下|同僚|大家|税理士|弁護士|取引先|顧客|販売店|美容師|かかりつけ|車|宿|旅行|予約|保険証|免許証)(さん|の先生|の人|者)?(の|は|って)(?:(?!。)[^\\n]){0,60}(誰|名前|電話番号|番号|住所|誕生日|生年月日|出身(地|大学|校)?|連絡先|メールアドレス|ナンバー|(どこに|どこで)(住|暮ら))(?:(?!。)[^\\n]){0,30}(。|\\?|？|\\s)*$"),
        usual("^(行きつけ|かかりつけ|いつもの|いつも行く|よく行く)(?:(?!。)[^\\n]){1,60}(誰|名前|番号|連絡先)(?:(?!。)[^\\n]){0,30}(。|\\?|？|\\s)*$"), world("プレゼント|おすすめ|お勧め|選び方|変更|書き方|調べ方|取り方|決め方|相場|とは|意味"), english("^(what is|what's|who is|who's|where does|when is)( the)?( name| number| address| birthday| phone number)?( of)? (my|our) \\w+('s)?( (name|number|address|birthday|phone number|email|live))?\\??\\s*$");
    const std::string s = lower(question.substr(0, 400)); return !asks_web(question) && (((std::regex_search(s, who) || std::regex_search(s, usual)) && !std::regex_search(s, world)) || std::regex_search(s, english));
}
Notes::Where Notes::where(const std::string& question, const std::string& words, bool general, Pace pace) {
    if (asks_web(question)) return about_notes(question) ? FIRST : ANYWHERE;
    const Fit q = fit(question, pace), w = words.empty() ? Fit{0, 0, false, false, false, true} : fit(words, pace); if (is_own(question) || q.called || w.called || (!general && (q.named || w.named))) return FIRST;
    return !of_now(question) && std::max(q.any, w.any) >= 0.6 ? FIRST : ANYWHERE;  // no note tells today's news, whatever words stand in it
}
bool Notes::about_notes(const std::string& question) {
    std::string s = lower(question);
    for (const char* x : {"ノートpc", "ノートパソコン", "ノート型", "メモリ", "リリースノート", "release note"}) for (size_t p; (p = s.find(x)) != s.npos;) s.erase(p, std::strlen(x));
    static const std::regex english("(^|[^a-z])((my|our|the|this|that|daily|in|which) notes?|vault|diary|journal)(?![a-z])");
    return has(s, {"ノート", "メモ", "日記", "日誌", "議事録", "obsidian", "保管庫", "[["}) || std::regex_search(s, english);
}

Notes::~Notes() { { std::lock_guard<std::mutex> l(m_); end_ = true; } turn_.notify_all(); if (thread_.joinable()) thread_.join(); }
void Notes::start() { wanted_++; hurry_ = now_s() + 4; if (!since_) since_ = now_s(); if (!thread_.joinable()) thread_ = std::thread([this] { work(); }); turn_.notify_all(); }  // m_ is held
void Notes::refresh() { std::lock_guard<std::mutex> l(m_); if (!path_.empty()) start(); }
void Notes::work() {
    std::unique_lock<std::mutex> l(m_);
    for (;;) {
        turn_.wait_for(l, std::chrono::minutes(5), [&] { return end_ || wanted_ != done_; }); if (end_) return;
        const uint64_t w = wanted_, c = choice_; if (!path_.empty()) { l.unlock(); bool good = true; try { update(); } catch (const std::exception& e) { good = false; std::fprintf(stderr, "%s\n", e.what()); } l.lock(); if (good && c == choice_ && !end_) whole_ = true; } done_ = w; turn_.notify_all();
    }
}
// While the model works it has the processor, unless somebody waits for the notes.
void Notes::pause() { double until; { std::lock_guard<std::mutex> l(m_); until = hurry_; } if (busy_ && now_s() > until && busy_()) std::this_thread::sleep_for(std::chrono::milliseconds(20)); }

// The next six hold m_, or it is held for them.
void Notes::drop() { whole_ = false; out_.clear(); notes_.clear(); notes_.shrink_to_fit(); parts_.clear(); fresh_.clear(); next_ = 1; std::error_code ec; fs::remove_all(fs_path(dir_), ec); }
void Notes::flush() {
    if (fresh_.empty()) return;
    fs::create_directories(fs_path(dir_)); const uint32_t n = next_++; write_sealed(part_file(n), key_, {(const char*)fresh_.data(), fresh_.size() * 4}, {}, false);
    for (auto& x : notes_) if (!x.part) x.part = n;
    parts_.push_back(n); parts_.push_back((uint32_t)fresh_.size()); fresh_.clear(); fresh_.shrink_to_fit();
}
void Notes::write_table() {
    std::string s; auto put = [&](const void* p, size_t n) { s.append((const char*)p, n); }; auto text = [&](const std::string& x) { const uint32_t n = (uint32_t)x.size(); put(&n, 4); s += x; };
    const uint32_t head[] = {kForm, next_, (uint32_t)parts_.size(), (uint32_t)notes_.size()}; s.reserve(notes_.size() * 90); put(head, sizeof head); text(path_); put(parts_.data(), parts_.size() * 4);
    for (auto& n : notes_) { text(n.path); put(&n.changed, 8); for (uint32_t x : {n.id, n.size, n.terms, n.part, (uint32_t)n.day}) put(&x, 4); }
    fs::create_directories(fs_path(dir_)); write_sealed(dir_ + "/table", key_, s, {}, false);
}
void Notes::load() {
    loaded_ = true; std::error_code ec; if (!fs::exists(fs_path(dir_ + "/table"), ec)) return drop();
    try {
        SealedIn f(dir_ + "/table", key_); auto text = [&] { uint32_t n; f.get(&n, 4); if (n > f.left()) throw Locked(dir_); std::string s(n, 0); f.get(s.data(), n); return s; };
        uint32_t head[4]; f.get(head, sizeof head); if (head[0] != kForm || text() != path_ || head[2] % 2 || head[2] > 100000 || head[3] > kMost) return drop();
        next_ = head[1]; parts_.resize(head[2]); f.get(parts_.data(), parts_.size() * 4); notes_.resize(head[3]);
        for (auto& n : notes_) { n.path = text(); f.get(&n.changed, 8); uint32_t x[5]; f.get(x, sizeof x); n.id = x[0]; n.size = x[1]; n.terms = x[2]; n.part = x[3]; n.day = (int)x[4]; }
        for (auto& e : fs::directory_iterator(fs_path(dir_), ec)) { const std::string n = utf8(e.path().filename()); bool ours = n == "table"; for (size_t i = 0; i < parts_.size(); i += 2) ours = ours || n == std::to_string(parts_[i]); if (!ours) fs::remove(e.path(), ec); }  // left by a stop
        all_ = (int)notes_.size();
    } catch (const std::exception&) { drop(); }  // it is made anew
}
// Many small files become one, and what no note has any more goes.
void Notes::tidy() {
    std::unordered_map<uint32_t, size_t> live; for (auto& n : notes_) live[n.part] += n.terms + 2;
    std::vector<uint32_t> weak, left; bool waste = false; for (size_t i = 0; i < parts_.size(); i += 2) { const size_t have = live[parts_[i]], all = parts_[i + 1]; if (have < kPart / 2 || have < all / 2) { weak.push_back(parts_[i]); waste = waste || have < all / 2; } else { left.push_back(parts_[i]); left.push_back(parts_[i + 1]); } }
    if (weak.size() >= 8 || waste) {
        parts_ = left;
        for (uint32_t p : weak) {
            SealedIn f(part_file(p), key_); while (f.left()) {
                uint32_t h[2]; f.get(h, sizeof h); if (uint64_t(h[1]) * 4 > f.left()) throw Locked(part_file(p)); std::vector<uint32_t> w(h[1]); f.get(w.data(), w.size() * 4);
                const auto n = std::lower_bound(notes_.begin(), notes_.end(), h[0], [](auto& a, uint32_t id) { return a.id < id; }); if (n == notes_.end() || n->id != h[0]) continue;
                n->part = 0; fresh_.insert(fresh_.end(), h, h + 2); fresh_.insert(fresh_.end(), w.begin(), w.end()); if (fresh_.size() >= kPart) flush();
            }
        }
        flush();
    } else weak.clear();
    write_table(); std::error_code ec; for (uint32_t p : weak) fs::remove(fs_path(part_file(p)), ec);
}

void Notes::update() {
    std::unique_lock<std::mutex> l(m_); if (!loaded_) load(); const uint64_t choice = choice_; const fs::path root = long_path(path_); l.unlock();
    struct Seen { std::string path; int64_t changed; uint32_t size; }; std::vector<Seen> seen; std::vector<std::string> files, out; bool whole = true; std::error_code none; const fs::path base = long_path(utf8(fs::canonical(root, none))); if (none) throw std::runtime_error("the vault cannot be read: " + none.message());
    for (std::vector<std::string> folders{""}; !folders.empty();) {
        const std::string at = folders.back(); folders.pop_back(); std::error_code ec; const fs::path dir = long_path(utf8(root / fs_path(at))); fs::directory_iterator i(dir, ec), end; if (ec) { if (at.empty()) throw std::runtime_error("the vault cannot be read: " + ec.message()); whole = false; continue; }
        for (; i != end; i.increment(ec)) try {
            const std::string name = utf8(i->path().filename()), path = at + name; Utf8Stream u; if (name.empty() || name[0] == '.' || u.push(name) + u.flush() != name) continue;
            std::error_code e; const auto kind = i->symlink_status(e).type();  // a link leads somewhere else
            if (kind == fs::file_type::directory) { inside(base, i->path()); folders.push_back(path + "/"); }
            else if (bool picture; kind == fs::file_type::regular && of_kind(name, picture)) { if (files.size() < kMost) files.push_back(path); }
            else if (const uintmax_t n = kind == fs::file_type::regular && vault_kind(name) != Vault_kind::NONE ? i->file_size(e) : 0; e || !n) {}
            else if (n > kLargest || in_cloud(i->path())) { if (out.size() < kMost) out.push_back(path); }
            else if (seen.size() < kMost) { const auto t = i->last_write_time(e); if (!e) seen.push_back({path, (int64_t)t.time_since_epoch().count(), (uint32_t)n}); }
        } catch (const std::exception&) {}  // a name that cannot be written, or not in the vault
        if (ec) whole = false;
    }
    std::sort(seen.begin(), seen.end(), [](auto& a, auto& b) { return a.path < b.path; });
    l.lock(); if (choice != choice_ || end_) return;
    files_ = std::move(files); out_ = std::move(out); listed_ = true; turn_.notify_all(); all_ = (int)seen.size(); std::vector<uint32_t> by(notes_.size()); for (uint32_t i = 0; i < by.size(); i++) by[i] = i; std::sort(by.begin(), by.end(), [&](uint32_t a, uint32_t b) { return notes_[a].path < notes_[b].path; });
    std::vector<uint32_t> gone, fresh; size_t k = 0;  // gone: ids
    for (uint32_t i = 0; i < seen.size(); i++) {
        while (k < by.size() && notes_[by[k]].path < seen[i].path) { if (whole) gone.push_back(notes_[by[k]].id); k++; }
        if (k < by.size() && notes_[by[k]].path == seen[i].path) { const Note& n = notes_[by[k++]]; if (n.changed == seen[i].changed && n.size == seen[i].size) continue; gone.push_back(n.id); }
        fresh.push_back(i);
    }
    for (; whole && k < by.size(); k++) gone.push_back(notes_[by[k]].id);
    if (gone.empty() && fresh.empty()) return;
    std::sort(gone.begin(), gone.end()); std::erase_if(notes_, [&](auto& n) { return std::binary_search(gone.begin(), gone.end(), n.id); }); l.unlock();
    // The newest first: they are asked for first.
    std::sort(fresh.begin(), fresh.end(), [&](uint32_t a, uint32_t b) { return seen[a].changed > seen[b].changed; });
    for (uint32_t i : fresh) {
        pause(); const Seen& s = seen[i]; Text t; try { t = parsed(words_at(base, s.path)); } catch (const std::exception&) { continue; }  // it will be tried again
        const auto w = words_of(s.path, t); const int named = day_of(s.path.substr(s.path.rfind('/') + 1));
        l.lock(); if (choice != choice_ || end_) return;
        const uint32_t id = next_++; notes_.push_back({s.path, s.changed, id, s.size, (uint32_t)w.size(), 0, named ? named : t.day}); fresh_.push_back(id); fresh_.push_back((uint32_t)w.size()); fresh_.insert(fresh_.end(), w.begin(), w.end());
        if (fresh_.size() >= kPart) { flush(); write_table(); }
        l.unlock();
    }
    l.lock(); if (choice != choice_) return;
    notes_.shrink_to_fit(); flush(); tidy();
}

bool Notes::about_eating(const std::string& question) {
    static const std::regex eating("(^|[^a-z])(eat(ing)?|food|foods|dish(es)?|meals?|menu|recipes?|cook(ing)?|dinner|lunch|breakfast|supper|restaurants?|snacks?|bake|tapas|sushi|order)(?![a-z])");
    const std::string q = lower(question.substr(0, 1500)); return has(q, {"食べ", "食事", "食材", "食品", "朝食", "昼食", "夕食", "外食", "給食", "夕飯", "昼飯", "朝飯", "ごはん", "ご飯", "献立", "レシピ", "料理", "メニュー", "ランチ", "ディナー", "弁当", "おかず", "おやつ", "おつまみ", "居酒屋", "レストラン", "食堂", "寿司", "鮨", "刺身", "海鮮", "天ぷら", "鍋パ", "鍋の", "丼", "ラーメン", "パスタ", "カレー", "中華", "洋食", "和食", "バイキング", "ビュッフェ", "を作りたい", "飲み会", "具は", "麺", "うどん", "蕎麦", "パン", "ピザ", "餃子", "味噌汁", "スープ", "サラダ", "お菓子", "ケーキ", "クッキー", "チョコ", "アイス", "デザート", "おにぎり", "サンド", "グラタン", "シチュー", "オムレツ", "お好み焼", "たこ焼", "炒め", "揚げ", "煮物", "煮込", "屋台", "カフェ", "差し入れ", "手土産", "おいし", "美味し", "飲も", "飲む"}) || std::regex_search(q, eating);
}
// It shares no word with the dish, but leaving it out can do harm.
bool Notes::names_one_of(const std::string& question, const std::string& passage) {
    std::istringstream in(passage); for (std::string line; std::getline(in, line);) if (has(lower(line), {"アレルギ", "食べられな", "食べてはいけな", "食事制限", "allerg", "intoleran"})) for (auto& w : subjects(question.substr(0, 1500))) if (w.size() >= 3 && lower(line).find(lower(w)) != std::string::npos) return true;
    return false;
}
std::vector<WebSource> Notes::must_not_eat() {
    static const char* const about = "アレルギー 食べられない 食事制限 allergy"; std::unique_lock<std::mutex> l(m_); if (path_.empty() || !loaded_ || !whole_) return {};
    std::vector<Scored> best; try { best = rank("", {about}, nullptr, 0.05, false); } catch (const std::exception&) { drop(); start(); return {}; }
    if (best.size() > 5) best.resize(5); std::vector<Note> some; for (auto& x : best) some.push_back(notes_[x.note]); l.unlock(); std::vector<WebSource> r;
    for (auto& n : some) try { WebSource s = read(n, about); std::erase_if(s.excerpts, [](const std::string& e) { return !has(lower(e), {"アレルギ", "食べられな", "食べてはいけな", "食事制限", "allerg", "intoleran"}); }); if (!s.excerpts.empty()) r.push_back(std::move(s)); } catch (const std::exception&) {}
    return r;
}
std::vector<WebSource> Notes::hint(const std::string& question) {
    if (question.size() > 1500) return {};
    std::unique_lock<std::mutex> l(m_); if (path_.empty() || !loaded_ || !whole_) return {};
    std::vector<Scored> best; try { best = rank(question, {}, nullptr, 0.1, false); } catch (const std::exception&) { drop(); start(); return {}; }
    if (best.empty() || best[0].fit < 0.1) return {};
    const Note n = notes_[best[0].note]; l.unlock(); try { return {read(n, question)}; } catch (const std::exception&) { return {}; }  // it has gone meanwhile
}
bool Notes::of_web(const Note& n) {
    if (!folder_.empty() && !n.path.starts_with(folder_ + "/")) return false;
    return begins(n, "\ntags: [調べたこと]\n");
}
bool Notes::talk(const Note& n) {
    if (n.path.starts_with((folder_.empty() ? "" : folder_ + "/") + "会話/")) return true;
    return ("/" + n.path).find("/会話/") != std::string::npos && begins(n, "\n種類: 会話\n");
}
bool Notes::of_talk(const std::string& path) { std::lock_guard<std::mutex> l(m_); const auto i = std::find_if(notes_.begin(), notes_.end(), [&](auto& n) { return n.path == path; }); return i != notes_.end() && talk(*i); }
bool Notes::begins(const Note& n, const char* with) {
    auto& [when, is] = begins_[with + n.path]; if (when == n.changed) return is;
    is = false; try { std::ifstream f(fs_path(path_ + "/" + n.path), std::ios::binary); std::string s(2000, 0); f.read(s.data(), (std::streamsize)s.size()); s.resize((size_t)f.gcount()); is = s.starts_with("---") && s.find(with) != s.npos; } catch (const std::exception&) {}
    when = n.changed; return is;
}
std::vector<Notes::Scored> Notes::rank(const std::string& question, const std::vector<std::string>& queries, Fit* names, double least, bool talks) {
    const size_t N = notes_.size(); if (!N) return {};
    struct Want { uint32_t word; float weight; int noun; double part; int in = 0; double rare = 0; }; std::vector<Want> want;
    auto add = [&](const std::string& s, float weight, int noun) {
        int n = 0; for_words(s, [&](uint64_t, float) { n++; });
        for_words(s, [&](uint64_t h, float k) { const uint32_t x = uint32_t(h >> 38); auto i = std::find_if(want.begin(), want.end(), [&](auto& y) { return y.word == x; }); if (i != want.end()) i->weight = std::max(i->weight, weight * k); else if (want.size() < 60) want.push_back({x, weight * k, noun, 1.0 / n}); });
    };
    std::string all = question; for (auto& q : queries) all += "\n" + q;
    const auto things = subjects(all); if (names) for (size_t i = 0; i < std::min<size_t>(things.size(), 20); i++) want.push_back({mark_of(folded(things[i])), 0, -2, 0});
    for (size_t i = 0; i < things.size(); i++) add(things[i], 1, (int)i);
    add(all.substr(0, 2000), 0.2f, -1);
    // One pass over all notes. A hit: which note (20 bits), which word (6) and its weight there (6).
    std::vector<char> maybe(1 << 16); for (auto& w : want) maybe[w.word >> 10] = 1; std::vector<uint32_t> hits;
    auto look = [&](uint32_t id, const uint32_t* w, size_t n) {
        const auto i = std::lower_bound(notes_.begin(), notes_.end(), id, [](auto& a, uint32_t x) { return a.id < x; }); if (i == notes_.end() || i->id != id || std::find(left_out_.begin(), left_out_.end(), i->path) != left_out_.end() || (!talks && talk(*i)) || (names && of_web(*i))) return;
        for (size_t k = 0; k < n; k++) if (maybe[w[k] >> 16]) for (uint32_t t = 0; t < want.size(); t++) if (want[t].word == w[k] >> 6) { want[t].in++; hits.push_back(uint32_t(i - notes_.begin()) << 12 | t << 6 | (w[k] & 63)); }
    };
    if (!want.empty()) {
        for (size_t p = 0; p + 1 < fresh_.size(); p += 2 + fresh_[p + 1]) look(fresh_[p], &fresh_[p + 2], fresh_[p + 1]);
        std::vector<uint32_t> w; for (size_t i = 0; i < parts_.size(); i += 2) { SealedIn f(part_file(parts_[i]), key_); while (f.left()) { uint32_t h[2]; f.get(h, sizeof h); if (uint64_t(h[1]) * 4 > f.left()) throw Locked(part_file(parts_[i])); w.resize(h[1]); f.get(w.data(), w.size() * 4); look(h[0], w.data(), w.size()); } }
    }
    double length = 0, total = 0, about = 0; for (auto& n : notes_) length += double(n.terms) / double(N); const bool own = !talks && is_own(question);  // a word that no note has tells none from another: there it counts as one that stands in a single note
    for (auto& w : want) { const double in = own ? std::max(w.in, 1) : w.in; w.rare = w.weight * std::log(1 + (double(N) - in + 0.5) / (in + 0.5)); total += w.rare; if (w.noun >= 0) about += w.rare * w.part; }
    if (names) names->called = std::any_of(want.begin(), want.end(), [](auto& w) { return w.noun == -2 && w.in; });
    // The model adds words of its own to the search (柏木 仕事 for 柏木って最近どう？). A note that has only those does not push out one that tells of what was asked.
    const std::string mine = folded(question.substr(0, 2000)); const bool guessed = !queries.empty() && !subjects(question).empty(); double asked_for = 0;
    std::vector<char> own_thing(things.size()); if (guessed) for (size_t i = 0; i < things.size(); i++) own_thing[i] = mine.find(folded(things[i])) != mine.npos;
    const auto of_question = [&](const Want& w) { return w.noun >= 0 && own_thing[(size_t)w.noun]; }; for (auto& w : want) if (of_question(w)) asked_for += w.rare * w.part;
    std::vector<float> score(N), held(N), told(N); for (uint32_t h : hits) { const uint32_t i = h >> 12; const Want& w = want[h >> 6 & 63]; const double t = (h & 63) / 2.0; score[i] += float(w.rare * t * 2.2 / (t + 1.2 * (0.4 + 0.6 * notes_[i].terms / length))); if (w.noun >= 0) held[i] += float(w.rare * w.part); if (of_question(w)) told[i] += float(w.rare * w.part); }
    // A note whose name stands in the question, or whose day is meant, comes first whatever it says.
    const std::string asked = folded(all.substr(0, 2000)); const auto meant = days(question, today()); const double base = std::max(total, 2.0); std::vector<Scored> r; static const std::set<std::string> kinds{"のーと", "めも", "日記", "todo", "無題", "note", "notes", "memo", "untitled", "readme", "index"};
    for (size_t i = 0; i < N; i++) {
        const Note& n = notes_[i]; if (std::find(left_out_.begin(), left_out_.end(), n.path) != left_out_.end() || (!talks && talk(n)) || (names && of_web(n))) continue; double s = score[i] + (asked_for > 0 ? 0.5 * base * told[i] / asked_for : 0); const double fit = about > 0 ? held[i] / about : 0; bool sure = fit >= least; const std::string whole = folded(stem(n.path));
        for (const std::string& name : {whole, without_date(whole)}) if (const size_t k = signs(name); k > 1 && (k > 2 || (unsigned char)name[0] > 127) && name.find_first_not_of("0123456789-_/. ") != name.npos && !kinds.count(name) && stands_in(asked, name)) { s += base * std::min(1.5, 0.3 + 0.2 * double(k)) * (guessed && !stands_in(mine, name) ? 0.2 : 1); sure = true; if (names) names->named = true; break; }
        if (names && !names->named && signs(whole) < 9) names->named = std::any_of(things.begin(), things.end(), [&](auto& t) { const size_t k = signs(t); return k > 1 && 2 * k >= signs(whole) && whole.starts_with(folded(t)); });  // 佐藤 of 佐藤美咲
        if (!meant.empty()) { const int day = n.day ? n.day : day_changed(n.changed); if (std::any_of(meant.begin(), meant.end(), [&](auto& d) { return day >= d.first && day <= d.second; })) { s += base * (n.day ? 1 : 0.3); sure = true; } }
        if (sure) r.push_back({(int)i, talk(n) ? s / 2 : s, fit});  // what is known of a thing comes before when it was spoken of
    }
    std::sort(r.begin(), r.end(), [&](auto& a, auto& b) { return a.score != b.score ? a.score > b.score : notes_[a.note].changed > notes_[b.note].changed; }); if (r.size() > 40) r.resize(40);
    std::unordered_map<uint32_t, std::vector<double>> parts; for (auto& x : r) parts[(uint32_t)x.note].resize(things.size());
    for (uint32_t h : hits) if (const Want& w = want[h >> 6 & 63]; w.noun >= 0) if (auto i = parts.find(h >> 12); i != parts.end()) i->second[(size_t)w.noun] += w.part;
    for (auto& x : r) {
        const auto& p = parts[(uint32_t)x.note]; const std::string title = folded(stem(notes_[x.note].path));
        const bool two = std::count_if(p.begin(), p.end(), [](double y) { return y > 0.6; }) > 1, named = std::any_of(things.begin(), things.end(), [&](auto& t) { return title.find(folded(t)) != title.npos; });
        x.sure = two && named ? std::min(1.0, 1.5 * x.fit) : two || named ? x.fit : 0;
    }
    return r;
}
static constexpr double kSoon = 0.5;  // enough for a small vault
Notes::Fit Notes::fit(const std::string& question, Pace pace) {
    std::unique_lock<std::mutex> l(m_); Fit best; if (path_.empty()) return best; if (!whole_ && wanted_ == done_) start();
    if (!whole_) { if (!pace) hurry_ = now_s() + 3; for (int i = 0; i < 25 && !whole_ && !end_ && (!pace || now_s() < since_ + kSoon); i++) turn_.wait_for(l, std::chrono::milliseconds(100)); }
    best.whole = whole_; if (!loaded_) return best; const int now = today();
    if (subjects(question).empty()) { for (auto& d : days(question, now)) for (auto& n : notes_) best.past = best.past || (d.second < now && !talk(n) && n.day >= d.first && n.day <= d.second); return best; }
    try { for (auto& s : rank(question, {}, &best, 0.2, false)) { best.any = std::max(best.any, s.fit); best.sure = std::max(best.sure, s.sure); } } catch (const std::exception&) { drop(); start(); }
    return best;
}

WebSource Notes::read(const Note& n, const std::string& about) const {
    std::unique_lock<std::mutex> l(m_); const std::string path = path_; l.unlock(); WebSource r; r.url = link(name_of(path), n.path); r.title = vault_kind(n.path) == Vault_kind::NOTE ? stem(n.path) : n.path.substr(n.path.rfind('/') + 1); r.place = n.path; r.date = date_of(n.day ? n.day : day_changed(n.changed));
    const fs::path base = long_path(utf8(fs::canonical(long_path(path)))); const bool selects = vault_kind(n.path) == Vault_kind::BASE; const auto text = [&](const std::string& p) { return text_at(base, p); }; std::string s = selects ? base_text(text(n.path), n.path, about, base, text) : parsed(words_at(base, n.path)).all;
    if (!selects && s.find("![[") != s.npos) { std::vector<std::string> all; l.lock(); if (path == path_) for (auto& x : notes_) all.push_back(x.path); l.unlock(); s = with_embeds(s, n.path, all, [&](const std::string& p) { return words_at(base, p); }); }
    r.excerpts = cut(std::move(s), about); return r;
}
std::vector<std::string> Notes::cut(std::string s, const std::string& about) {
    std::vector<std::string> r;
    if (s.size() > kText) {  // the parts that have most of the words, in their order
        struct Cut { size_t at, n; double worth; }; std::vector<Cut> cuts; std::unordered_map<uint64_t, float> want; for_words(about, [&](uint64_t h, float w) { want.insert({h, w}); });
        for (size_t p = 0; p < s.size();) { size_t e = s.size() - p > 2000 ? s.rfind('\n', p + 2000) : s.size(); if (e == s.npos || e <= p) { e = p + 2000; while (e < s.size() && ((unsigned char)s[e] & 0xC0) == 0x80) e++; } auto left = want; double v = p ? 0 : 1e-3; for_words(s.substr(p, e - p), [&](uint64_t h, float) { if (auto i = left.find(h); i != left.end()) { v += i->second; i->second *= 0.5f; } }); cuts.push_back({p, e - p, v}); p = e; }
        std::stable_sort(cuts.begin(), cuts.end(), [](auto& a, auto& b) { return a.worth > b.worth; }); cuts.resize(std::min(cuts.size(), kText / 2000)); std::sort(cuts.begin(), cuts.end(), [](auto& a, auto& b) { return a.at < b.at; });
        for (auto& c : cuts) r.push_back(s.substr(c.at, c.n));
    } else r.push_back(std::move(s));
    return r;
}
std::vector<std::pair<std::string, std::string>> Notes::himself(const std::string& question) {
    std::unique_lock<std::mutex> l(m_); if (path_.empty()) return {}; const std::string in = (folder_.empty() ? "" : folder_ + "/") + "本人/", path = path_; std::vector<std::string> which{in + "本人.md"};
    const auto add = [&](const std::string& p) { if (p.starts_with(in) && which.size() < 5 && std::find(which.begin(), which.end(), p) == which.end()) which.push_back(p); }; const auto stem = [&](const std::string& p) { return p.substr(in.size(), p.size() - in.size() - 3); };
    const std::string q = folded(question); for (auto& n : notes_) if (n.path.starts_with(in) && q.find(folded(stem(n.path))) != q.npos) add(n.path);
    try { for (auto& x : rank(question, {})) add(notes_[x.note].path); } catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); }  // the index is put right by the next search
    l.unlock(); std::vector<std::pair<std::string, std::string>> r; std::error_code ec; const fs::path base = long_path(utf8(fs::canonical(long_path(path), ec))); if (ec) return r;
    for (auto& p : which) try { std::stringstream lines(parsed(text_at(base, p)).all); std::string s; for (std::string x; std::getline(lines, x);) { if (const size_t k = x.rfind(" ([["), e = x.find("]], ", k == x.npos ? 0 : k); k != x.npos && e != x.npos) x.erase(k + 2, e + 4 - k - 2); if (x.find("~~") == x.npos && !trimmed(x, " \t\r-").empty()) s += x + "\n"; } if (!s.empty()) r.push_back({stem(p), s}); } catch (const std::exception&) {}  // there is none
    return r;
}
static std::vector<std::unique_ptr<Note_query>> asked_exactly(const std::vector<std::string>& queries) {
    std::vector<std::unique_ptr<Note_query>> r; for (size_t i = 0; i < std::max<size_t>(queries.size(), 2) - 1 && i < std::min<size_t>(queries.size(), 10); i++) if (auto q = std::make_unique<Note_query>(queries[i]); q->any) r.push_back(std::move(q));
    return r;
}
Notes::Found Notes::search(const std::string& question, const std::vector<std::string>& queries, const Cancel& cancel, Pace pace) {
    constexpr size_t kBest = 8; std::unique_lock<std::mutex> l(m_); if (path_.empty()) throw std::runtime_error("no vault is chosen"); if (wanted_ == done_ && now_s() > hurry_ + 20) start();
    const uint64_t w = wanted_; const double until = pace && !whole_ ? since_ + kSoon : now_s() + (pace == ASIDE ? 0.3 : 2.5); if (!pace || whole_) hurry_ = now_s() + 3; while (now_s() < until && done_ < w && !end_ && !(cancel && cancel())) turn_.wait_for(l, std::chrono::milliseconds(100));
    Found r; r.read = (int)notes_.size(); r.all = std::max(all_, r.read); r.out = out_; std::vector<Scored> best; static const std::regex spoken("会話|話した|話して|話題|相談|前に聞|さっき|この前|この間|以前|前回|覚えて|\\b(talked?|spoke|conversations?|discuss(ed)?|earlier|last time)\\b", std::regex::icase);
    // The notes of conversations hold what was asked: they are looked at when that is meant, or nothing else tells of the user's own life.
    try { best = rank(question, queries, nullptr, 0.2, std::regex_search(question.substr(0, 2000), spoken)); if (best.empty() && (is_own(question) || about_notes(question))) best = rank(question, queries); if (best.empty() && !queries.empty() && pace != ASIDE) best = rank("", queries, nullptr, 0.2, false); }  // the model may want something else by now than the question says
    catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); drop(); start(); return r; }
    std::vector<uint32_t> order; for (auto& x : best) order.push_back(notes_[x.note].id);
    if (const auto meant = days(question, today()); !meant.empty()) {  // of notes with a date only those of the days that are meant
        auto of_them = [&](auto& x) { const int day = notes_[x.note].day; return std::any_of(meant.begin(), meant.end(), [&](auto& d) { return day >= d.first && day <= d.second; }); };
        if (std::any_of(best.begin(), best.end(), of_them)) std::erase_if(best, [&](auto& x) { return notes_[x.note].day && !of_them(x); });
    }
    std::string about = question; for (auto& q : queries) about += "\n" + q; if (!best.empty()) { const double least = 0.35 * best[0].score; std::erase_if(best, [&](auto& x) { return x.score < least; }); if (best.size() > kBest) best.resize(kBest); }
    std::vector<Note> take; for (auto& x : best) take.push_back(notes_[x.note]);
    const auto exact = asked_exactly(queries); if (!exact.empty()) {  // the best of those that fit, then the newest
        auto all = notes_; const fs::path root = long_path(path_); l.unlock(); std::error_code ec; const fs::path base = long_path(utf8(fs::canonical(root, ec))); std::stable_sort(all.begin(), all.end(), [](auto& a, auto& b) { return a.changed > b.changed; });
        std::vector<Note> fit; const double end = now_s() + 10; int looked = 0; for (auto& n : all) {
            if (now_s() > end || (cancel && cancel())) break;
            looked++; std::string s; bool have = false; const auto text = [&]() -> const std::string& { if (!std::exchange(have, true)) s = words_at(base, n.path); return s; };
            try { if (std::any_of(exact.begin(), exact.end(), [&](auto& q) { return q->fits(n.path, text); })) fit.push_back(n); } catch (const std::exception&) {}  // it has gone meanwhile
        }
        const bool strict = std::any_of(exact.begin(), exact.end(), [](auto& q) { return q->strict; }); if (strict || !fit.empty()) {
            std::unordered_map<uint32_t, size_t> place; for (size_t i = 0; i < order.size(); i++) place[order[i]] = i;
            auto of = [&](const Note& n) { const auto i = place.find(n.id); return i == place.end() ? order.size() : i->second; }; std::stable_sort(fit.begin(), fit.end(), [&](auto& a, auto& b) { return of(a) < of(b); });
            if (looked < (int)all.size()) r.read = std::min(r.read, looked);
            for (auto& n : fit) { if (r.notes.size() == kBest) break; try { r.notes.push_back(read(n, about)); } catch (const std::exception&) {} } return r;
        }
        l.lock();
    }
    // What the best one points to may hold the rest of the answer.
    l.unlock(); for (size_t i = 0; i < take.size(); i++) try {
        r.notes.push_back(read(take[i], about)); if (i || subjects(question).empty()) continue;
        std::set<std::string> to; for (auto& e : r.notes[0].excerpts) for (auto& x : links_in(e)) to.insert(x); if (to.empty()) continue;
        l.lock(); for (size_t k = 0, more = 0; k < notes_.size() && more < 3; k++) if (to.count(folded(stem(notes_[k].path))) && std::none_of(take.begin(), take.end(), [&](auto& x) { return x.id == notes_[k].id; })) { take.push_back(notes_[k]); more++; }
        l.unlock();
    } catch (const std::exception&) { if (l.owns_lock()) l.unlock(); }  // it has gone meanwhile
    return r;
}
Notes::Found Notes::open(const std::string& typed, const std::string& goal) {
    const size_t view = typed.find(".base#"); const std::string note = typed.substr(0, view == typed.npos ? view : view + 5);
    std::unique_lock<std::mutex> l(m_); std::string want = trimmed(note, " []\"'"); if (want.starts_with("「") && want.ends_with("」")) want = want.substr(3, want.size() - 6); want = folded(want); if (want.ends_with(".md")) want.resize(want.size() - 3); const Note* n = nullptr;
    for (auto& x : notes_) if (x.path == note) n = &x;
    for (const bool other : {false, true}) for (auto& x : notes_) if (!n && (vault_kind(x.path) != Vault_kind::NOTE) == other && (folded(stem(x.path)) == want || folded(x.path.substr(0, x.path.rfind('.'))) == want || (other && (folded(x.path) == want || folded(x.path.substr(x.path.rfind('/') + 1)) == want)))) n = &x;  // a note before a canvas of its name
    if (!n && signs(want) > 2) for (auto& x : notes_) if (folded(stem(x.path)).find(want) != want.npos && (!n || x.changed > n->changed)) n = &x;
    Found r; r.read = (int)notes_.size(); r.all = std::max(all_, r.read); if (!n) { for (auto& x : out_) if (folded(x).find(want) != x.npos) r.out.push_back(x); return r; }
    const Note x = *n; l.unlock(); try { r.notes.push_back(read(x, view == typed.npos ? goal : typed.substr(view + 6) + "\n" + goal)); } catch (const std::exception&) {}
    return r;
}

}  // namespace mk
