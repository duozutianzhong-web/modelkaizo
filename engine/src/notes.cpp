#include "notes.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <stdexcept>

#include "platform.h"

namespace fs = std::filesystem;
namespace mk {
namespace {
constexpr size_t kLongest = 150;  // bytes of a name: 50 Japanese characters, so that Windows can still open it some folders down
std::string all_of(const fs::path& p) { std::ifstream f(p, std::ios::binary); std::ostringstream s; s << f.rdbuf(); return s.str(); }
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
    FILE* f = _wfopen(p.c_str(), L"wbx");
#else
    FILE* f = std::fopen(p.c_str(), "wbx");
#endif
    if (!f) { if (errno == EEXIST) return false; const int e = errno; if (e == ENOSPC) throw std::runtime_error(kDiskFull); throw FileError("cannot create: " + utf8(p) + ": " + std::strerror(e), "ノートを書けませんでした。保管庫のフォルダに書き込めるか確かめてください。"); }
    const bool all = std::fwrite(text.data(), 1, text.size(), f) == text.size(), done = std::fclose(f) == 0; if (all && done) return true;
    std::error_code ec; fs::remove(p, ec); throw std::runtime_error(kDiskFull);  // half a note is none
}
}  // namespace

std::vector<Notes::Place> Notes::vaults() {
    struct Known { Place at; double used; }; std::vector<Known> r; std::error_code ec;
    for (auto& f : lists()) if (fs::exists(f, ec)) try {
        const Json j = Json::parse(all_of(f)); const Json* v = j.find("vaults"); if (!v) continue;
        for (auto& [id, x] : v->o) if (const std::string p = x.str("path"); !p.empty() && fs::is_directory(fs_path(p), ec) && std::none_of(r.begin(), r.end(), [&](auto& y) { return y.at.path == p; })) { const Json* open = x.find("open"); r.push_back({{name_of(p), p}, x.num("ts") + (open && open->b ? 1e15 : 0)}); }
    } catch (const std::exception&) {}  // not as expected: then the folder can still be typed
    std::sort(r.begin(), r.end(), [](auto& a, auto& b) { return a.used > b.used; }); std::vector<Place> all; for (auto& x : r) all.push_back(x.at);
    return all;
}

Notes::Notes(const std::string& home, const Secret& owner) : file_(home + "/.notes"), key_(owner, ".notes") {
    std::error_code ec; if (!fs::exists(fs_path(file_), ec)) return;
    try { const Json j = Json::parse(read_sealed(file_, key_)); path_ = j.str("path"); folder_ = folder_name(j.str("folder")); } catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); }  // it is chosen again
}
Json Notes::settings() const { std::lock_guard<std::mutex> l(m_); return Json::object({{"vault", path_.empty() ? "" : name_of(path_)}, {"path", path_}, {"folder", folder_}}); }

void Notes::choose(const std::string& typed, const std::string& to) {
    std::string path = typed; for (const char* s : {" ", "\"", "'"}) { path.erase(0, std::min(path.size(), path.find_first_not_of(s))); path.erase(path.find_last_not_of(s) + 1); }  // as Windows copies a path
    const std::string folder = folder_name(to);
    if (!path.empty()) {
        const fs::path p = fs_path(path).lexically_normal(); std::error_code ec;
        if (!p.is_absolute()) throw std::runtime_error("フォルダの場所を、最初から全部入力してください。例: C:\\Users\\名前\\Documents\\ノート");
        if (!fs::is_directory(p, ec)) throw std::runtime_error("このフォルダが見つかりません: " + path);
        if (p.relative_path().empty()) throw std::runtime_error("ドライブ全体は選べません。保管庫のフォルダを選んでください。");
        path = utf8(p);
    }
    if (path.empty()) { std::error_code ec; fs::remove(fs_path(file_), ec); }  // nothing is kept of what is not used
    else { fs::create_directories(fs_path(file_).parent_path()); write_sealed(file_, key_, Json::object({{"path", path}, {"folder", folder}}).dump()); }
    std::lock_guard<std::mutex> l(m_); path_ = path; folder_ = folder;
}

fs::path Notes::inside(const fs::path& root, const fs::path& p) {
    const fs::path r = fs::canonical(root), c = fs::canonical(p); if (std::mismatch(r.begin(), r.end(), c.begin(), c.end()).first != r.end()) throw std::runtime_error("保管庫の外にあるフォルダは使えません。");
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
    const fs::path root = fs_path(path); fs::path dir = root; std::error_code ec; if (!fs::is_directory(root, ec)) throw std::runtime_error("保管庫のフォルダが見つかりません: " + path);
    std::istringstream parts(folder); for (std::string p; std::getline(parts, p, '/');) { dir /= fs_path(p); fs::create_directory(dir, ec); inside(root, dir); }  // one after the other: nothing is made behind a link that leads elsewhere
    const std::string name = file_name(title);
    for (int i = 1; i < 10000; i++) if (const std::string n = i == 1 ? name : name + " " + std::to_string(i); write_new(dir / fs_path(n + ".md"), text)) { const std::string file = (folder.empty() ? "" : folder + "/") + n; return Json::object({{"file", file + ".md"}, {"url", link(name_of(path), file)}}); }
    throw std::runtime_error("同じ名前のノートが多すぎます。");
}

}  // namespace mk
