#include "places.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <mutex>
#include <set>
#include <sstream>
#include <system_error>

#include "crypt.h"
#include "hub.h"
#include "json.h"
#include "pack.h"
#include "platform.h"
#ifdef _WIN32
#include <windows.h>
#endif

namespace fs = std::filesystem;
namespace mk::places {
namespace {
constexpr auto kWriting = std::chrono::hours(1), kWaiting = std::chrono::hours(48), kLoading = std::chrono::hours(24 * 14);

struct Entry { fs::path path; std::string name; bool folder; };
// All at once, as some of it is removed meanwhile. A link is no folder: what lies behind it is not ours. whole: false if the system did not
// tell all of it, as too many files are open or the disk has a fault. What is missing in the list can be there all the same then.
std::vector<Entry> list(const fs::path& p, bool* whole = nullptr) {
    std::vector<Entry> r; std::error_code ec, no; for (fs::directory_iterator e(p, ec), end; !ec && e != end; e.increment(ec)) r.push_back({e->path(), utf8(e->path().filename()), e->is_directory(no) && !e->is_symlink(no)});
    if (whole && ec) *whole = false;
    return r;
}
bool cut(std::string& s, const char* end) { const std::string e = end; if (!s.ends_with(e)) return false; s.resize(s.size() - e.size()); return true; }
bool before(const fs::path& p, Time t) { std::error_code ec; const Time at = fs::last_write_time(p, ec); return !ec && at < t; }
bool older(const fs::path& p, std::chrono::hours h) { return before(p, Time::clock::now() - h); }
void drop(const fs::path& p) { std::error_code ec; fs::remove(p, ec); }  // of folders only empty ones

bool of_files(std::string n) { cut(n, ".tmp"); cut(n, ".seen"); return is_id(n); }
bool lost(const Entry& e) { std::string p = utf8(e.path); return cut(p, ".seen") && missing(fs_path(p)); }  // what was seen of a file that is gone
bool of_new_chat(const std::string& n) { const size_t m = n.find('-'); return m && m != std::string::npos && m + 1 < n.size() && n.find_first_not_of("0123456789", m + 1) == std::string::npos && n.find_first_not_of("0123456789") == m; }  // as new_id() makes them. An empty folder with another name is somebody else's
bool of_chat(std::string n) {
    cut(n, ".tmp"); if (n.starts_with("state-")) return n.size() > 6 && n.size() < 26 && n.find_first_not_of("0123456789", 6) == std::string::npos;
    for (const char* x : {"chat.json", "tokens", "state", "state.prev", "memory.kv", "memory.rec", "work", "agent"}) if (n == x) return true;
    return false;
}

fs::path said(const char* name) {  // by the system, in a variable
#ifdef _WIN32
    const wchar_t* v = _wgetenv(fs::path(name).c_str()); return v ? fs::path(v) : fs::path();
#else
    const char* v = std::getenv(name); return v ? fs::path(v) : fs::path();
#endif
}
bool within(const fs::path& p, const fs::path& in) { std::error_code a, b; const auto r = fs::weakly_canonical(p, a).lexically_relative(fs::weakly_canonical(in, b)); return !a && !b && !r.empty() && *r.begin() != ".."; }
bool there(const fs::path& p) { std::error_code ec; return fs::exists(p, ec); }
std::string text_of(const fs::path& p) {  // empty if there is none; an error if it cannot be read, as whoever takes that for none writes over it
    if (missing(p)) return "";
    try { File f; f.open(utf8(p)); std::string s((size_t)f.size(), 0); if (!s.empty()) f.read_at(s.data(), s.size(), 0); return s; }
    catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); throw std::runtime_error("ファイルを読めません: " + utf8(p) + "\nほかのアプリが開いているときは、閉じてからもう一度お試しください。"); }
}
void write_whole(const std::string& path, const std::string& text) {
    try { { File f; f.create(path + ".tmp"); f.write_at(text.data(), text.size(), 0); f.sync(); } replace_file(path + ".tmp", path); } catch (...) { drop(fs_path(path + ".tmp")); throw; }
}
bool has_start(const fs::path& p) { return there(p / "start.sh") || there(p / "start.bat"); }
fs::path beside() { return fs_path(program_file()).parent_path(); }
fs::path program() {  // the folder it was unpacked into, or built in
    const fs::path p = beside(); fs::path q = p; if (q.filename() == "Release") q = q.parent_path(); if (q.filename() == "build") q = q.parent_path(); return has_start(q) ? q : p;
}
fs::path of_user() {
#ifdef _WIN32
    const fs::path p = said("LOCALAPPDATA");
#else
    fs::path p = said("XDG_DATA_HOME"); if (!p.is_absolute()) if ((p = said("HOME")).is_absolute()) p = p / ".local" / "share";
#endif
    return p.is_absolute() ? p / "modelkaizo" : fs::path();
}
bool has_settings(const fs::path& d) { const std::string s = "\n" + text_of(d / "settings.txt"); return s.find("\nmodel=") != std::string::npos || s.find("\nmodel-none=1") != std::string::npos; }  // ours, and not those of something else; the second: it is there without a model
std::string unfit(const fs::path& d) {
    if (!writable(utf8(d))) return "プログラムのフォルダに書き込めないため";
    for (const char* k : {"OneDrive", "OneDriveConsumer", "OneDriveCommercial"}) if (const auto o = said(k); !o.empty() && within(d, o)) return "プログラムのフォルダはOneDriveがコピーするため";
    std::error_code ec; if (within(d, fs::temp_directory_path(ec))) for (auto& x : d) if (utf8(x).find(".zip") != std::string::npos) return "ZIPファイルの中から開いているため";  // Explorer unpacks it there, and Windows deletes it
    return "";
}
bool has_chats(const fs::path& d) {
    bool whole = true; const auto all = list(d, &whole); if (!whole && !missing(d)) throw std::runtime_error("会話のフォルダを読めません: " + utf8(d));  // else new ones would begin elsewhere
    for (auto& e : all) if (e.name == ".rules") return true; else if (e.folder && is_id(e.name)) {
        if (there(e.path / "chat.json")) return true;
        if (is_owner(e.name)) for (auto& x : list(e.path)) if (x.name == ".rules" || x.name == ".notes" || (x.folder && is_id(x.name) && there(x.path / "chat.json"))) return true;
    }
    return false;
}
const char* const kPaths[] = {"model", "dir", "vision", "search-key-file"};
std::pair<std::string, std::string> setting(std::string line, const fs::path& at) {  // name and value; no name: something else
    while (!line.empty() && std::strchr("\r ", line.back())) line.pop_back();
    if (line.starts_with("\xEF\xBB\xBF")) line.erase(0, 3);
    const size_t e = line.find('='); if (e == std::string::npos || line[0] == '#') return {};
    std::string k = line.substr(0, e), v = line.substr(e + 1); if (!v.empty() && std::count(std::begin(kPaths), std::end(kPaths), k)) v = utf8((at / fs_path(v)).lexically_normal()); return {k, v};
}
std::map<std::string, std::string> settings_in(const fs::path& d) {
    std::map<std::string, std::string> r; std::stringstream s(text_of(d / "settings.txt")); for (std::string l; std::getline(s, l);) if (const auto [k, v] = setting(l, d); !k.empty()) r[k] = v;
    return r;
}
bool held = false;
std::string downloads() { return data().folder + "/downloads.json"; }
bool of_making(const std::string& n, const std::string& model) {  // see fetch.cpp
    if (!n.starts_with(model)) return false;
    const std::string r = n.substr(model.size()); return r == ".part" || r == ".part.plan" || r == ".part.plan.new" || r == ".guess.part" || r.starts_with(".piece-");
}
bool of_making(const std::string& n) { const size_t e = n.rfind(".mkp."); return e != std::string::npos && of_making(n, n.substr(0, e + 4)); }
std::vector<fs::path> loaded(const Json& j, const std::string& needed) {  // what there is of a download
    std::vector<fs::path> r; const fs::path at = fs_path(j.str("folder"));
    if (const Json* f = j.find("files")) for (auto& x : f->a) if (x.s != needed && x.s.find_first_of("/\\") == std::string::npos && x.s.ends_with(".gguf")) for (auto& p : {at / fs_path(x.s), at / fs_path(x.s + ".part")}) if (there(p)) r.push_back(p);
    for (auto& e : list(at)) if (!e.folder && of_making(e.name, j.str("model"))) r.push_back(e.path);
    return r;
}
Json array_in(const std::string& file) { const std::string s = text_of(fs_path(file)); try { const Json j = Json::parse(s); if (j.type == Json::Array) return j; } catch (const std::exception&) {} return Json::array(); }
Json unfinished() { return array_in(downloads()); }

const std::string kFolders = "folders.json";
std::string chats_of(const fs::path& d, const std::map<std::string, std::string>& o, const std::string& model) {  // where the program that lies there finds them
    if (const auto i = o.find("dir"); i != o.end()) return has_chats(fs_path(i->second)) ? i->second : "";
    std::vector<fs::path> at{d / "chats", d / "models" / "chats"}; if (!model.empty()) at.insert(at.begin(), fs_path(model).parent_path() / "chats");
    for (auto& p : at) if (has_chats(p)) return utf8(p.lexically_normal());
    return "";
}
// Versions before 1.1 left no word of where they are. So what lies beside the folder of this program is looked at, and one level further in, and
// nothing else. The archive for Windows is unpacked into a folder around ours, modelkaizo-windows, and then the other one lies beside that.
std::vector<fs::path> beside_us() {
    const auto ours = [](const fs::path& p) { std::string n = utf8(p.filename()); for (char& c : n) if (c >= 'A' && c <= 'Z') c += 32; return n.starts_with("modelkaizo"); };
    std::vector<fs::path> r; const auto add = [&](const fs::path& p) { try { if (has_settings(p)) r.push_back(p); } catch (const std::exception&) {} };
    for (fs::path p = program(), up = p.parent_path(); up != p; p = up, up = p.parent_path()) {
        for (auto& e : list(up)) if (e.folder && e.path != p && ours(e.path)) { add(e.path); for (auto& x : list(e.path)) if (x.folder) add(x.path); }
        if (!ours(up)) break;
    }
    return r;
}
Time last_used(const Earlier& e) {  // by the settings and the folders of people, which change with every new conversation
    std::error_code ec; Time t = fs::last_write_time(fs_path(e.folder) / "settings.txt", ec); if (ec) t = Time::min();
    if (!e.chats.empty()) for (auto& x : list(fs_path(e.chats))) if (is_owner(x.name)) if (const Time a = fs::last_write_time(x.path, ec); !ec) t = std::max(t, a);
    return t;
}
}  // namespace

const Data& data(const std::string& asked) {
    static const Data d = [&] {
        if (!asked.empty()) { const fs::path p = fs::absolute(fs_path(asked)).lexically_normal(); return Data{utf8(p.has_filename() ? p : p.parent_path()), "", ""}; }  // "." ends in a slash
        std::error_code ec; const fs::path at = program(), here = fs::current_path(ec), own = of_user(); std::string no = unfit(at);
        if (no.empty() && has_settings(at)) return Data{utf8(at), "", ""};
        if (no.empty() && !has_start(at)) no = "プログラムが専用のフォルダに入っていないため";
        if (!own.empty() && has_settings(own)) return Data{utf8(own), no, ""};
        const auto other = [&] { try { return has_settings(here); } catch (const std::exception&) { return false; } }();  // it can be anybody's
        if (other && unfit(here).empty()) return Data{utf8(here), "", ""};
        const bool stay = no.empty() || own.empty(); Data r{utf8(stay ? at : own), stay ? "" : no, ""}; if (has_settings(at)) r.old = utf8(at); else if (other) r.old = utf8(here);
        return r;
    }();
    return d;
}
std::string settings_file() { return data().folder + "/settings.txt"; }
std::string models() { return utf8((fs_path(data().folder) / "models").make_preferred()); }
std::string temp() { const std::string t = data().folder + "/temp"; fs::create_directories(fs_path(t)); return t; }
bool inside(const std::string& p) { return within(fs_path(p), fs_path(data().folder)); }
bool writable(const std::string& folder) { try { File f; f.create_temporary(folder); return true; } catch (const std::exception&) { return false; } }
std::string existing(const std::string& folder) { fs::path p = fs::absolute(fs_path(folder)); while (!there(p) && p.has_relative_path()) p = p.parent_path(); return utf8(p); }
std::map<std::string, std::string> settings() { return settings_in(fs_path(data().folder)); }
std::string settings_text() { return text_of(fs_path(settings_file())); }
static std::mutex& keeping() { static std::mutex m; return m; }  // the settings are being written: the clean-up of what is left half written waits
void keep_settings(const std::string& text) { std::lock_guard<std::mutex> l(keeping()); write_whole(settings_file(), text); }
void change_settings(const std::map<std::string, std::string>& to) {
    std::lock_guard<std::mutex> g(keeping()); std::string r; auto more = to; std::stringstream s(settings_text());
    for (std::string l; std::getline(s, l);) if (const auto i = to.find(setting(l, {}).first); i == to.end()) r += l + "\n"; else if (more.erase(i->first) && !i->second.empty()) r += i->first + "=" + i->second + "\n";
    for (auto& [k, v] : more) if (!v.empty()) r += k + "=" + v + "\n";
    write_whole(settings_file(), r);
}
void take_over() {
    const std::string& old = data().old; if (old.empty() || there(fs_path(settings_file()))) return;
    const fs::path from = fs_path(old) / "settings.txt"; std::string text; std::stringstream s(text_of(from));
    for (std::string l; std::getline(s, l);) { if (const auto [k, v] = setting(l, fs_path(old)); !k.empty()) l = k + "=" + v; text += l + "\n"; }
    write_whole(settings_file(), text); if (text_of(fs_path(settings_file())) == text) drop(from);
    if (std::error_code ec; !fs::equivalent(fs_path(old), fs_path(data().folder), ec)) drop(fs_path(old) / "models");  // made there for nothing: empty
}
bool fresh() {
    const fs::path d = fs_path(data().folder); if (!missing(d / "settings.txt") || !missing(d / "downloads.json") || has_chats(d / "chats") || has_chats(d / "models" / "chats")) return false;
    const auto m = list(d / "models"); return std::none_of(m.begin(), m.end(), [](auto& e) { return e.name.ends_with(".mkp"); });
}
std::vector<Earlier> earlier(const std::string& profile) try {
    std::vector<Earlier> all, r; const auto add = [&](const fs::path& d, std::string model) {
        try {
            const auto o = settings_in(d); if (const auto m = o.find("model"); m != o.end()) model = m->second;
            try { File f; f.open(model); } catch (const std::exception&) { model = ""; }
            const Earlier e{utf8(d), "", model, chats_of(d, o, model)}; if (e.model.empty() && e.chats.empty()) return false;
            if (e.folder != data().folder) all.push_back(e);
            return true;
        } catch (const std::exception&) { return false; }
    };
    const std::string file = profile + "/" + kFolders; const Json had = array_in(file); Json left = Json::array(); for (auto& x : had.a) if (add(fs_path(x.str("folder")), x.str("model"))) left.a.push_back(x);
    if (left.a.empty()) drop(fs_path(file)); else if (left.a.size() != had.a.size()) write_whole(file, left.dump());
    for (auto& d : beside_us()) add(d, "");
    std::stable_sort(all.begin(), all.end(), [](auto& a, auto& b) { return last_used(a) > last_used(b); });
    for (auto& e : all) if (std::none_of(r.begin(), r.end(), [&](auto& x) { return e.chats.empty() ? x.model == e.model : x.chats == e.chats; })) {  // a folder that uses what lies in another one is the same again
        const std::string& in = e.chats.empty() ? e.model : e.chats; e.at = within(fs_path(in), fs_path(e.folder)) ? e.folder : in; r.push_back(e);
    }
    return r;
} catch (const std::exception&) { return {}; }  // then a model is asked for as ever
void use(const Earlier& e) {
    const fs::path from = fs_path(e.folder); std::string text; bool dir = false; std::stringstream s(text_of(from / "settings.txt"));
    for (std::string l; std::getline(s, l);) { const auto [k, v] = setting(l, from); if (k == "model" || (k == "model-none" && !e.model.empty())) continue; dir |= k == "dir"; text += (k.empty() ? l : k + "=" + v) + "\n"; }
    if (!dir && !e.chats.empty()) text += "dir=" + e.chats + "\n";
    if (!e.model.empty()) text += "model=" + e.model + "\n";
    if (there(from / "models")) text += "model-in-0=" + utf8(from / "models") + "\n";
    keep_settings(text);
}
void used(const std::string& profile, const std::string& model) try {
    const std::string file = profile + "/" + kFolders, &at = data().folder, m = utf8(fs::absolute(fs_path(model)).lexically_normal()); const Json had = array_in(file); if (!had.a.empty() && had.a[0].str("folder") == at && had.a[0].str("model") == m) return;
    Json all = Json::array(); all.a.push_back(Json::object({{"folder", at}, {"model", m}, {"time", double(std::time(nullptr))}})); for (auto& x : had.a) if (x.str("folder") != at && all.a.size() < 8) all.a.push_back(x);
    write_whole(file, all.dump());
} catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); }  // the next one asks for a model then
std::string chats(const std::string& model, bool here) {
    std::vector<fs::path> at; std::error_code ec; const fs::path mine = fs_path(data().folder), usual = mine / "chats"; if (here) at.push_back(fs::current_path(ec) / "chats");
    if (!model.empty()) at.push_back(fs::absolute(fs_path(model)).parent_path() / "chats");
    at.push_back(usual); at.push_back(mine / "models" / "chats"); std::string r;
    for (auto& p : at) if (const std::string n = utf8(p.lexically_normal()); n != r && has_chats(p)) { if (r.empty()) r = n; else std::printf("ほかの場所にも会話があります: %s\n  開くには、modelkaizoを --dir その場所 を付けて起動します。\n", n.c_str()); }
    return r.empty() ? utf8(usual) : r;
}
static std::mutex listing;  // the list of downloads is being read and written: one that begins while what is left of others is cleared away
static std::set<std::string> started;  // those that began in this run
void loading(const std::string& folder, const std::string& model, const std::vector<std::string>& files) {
    std::lock_guard<std::mutex> l(listing); started.insert(folder + "/" + model); Json all = unfinished(); for (auto& j : all.a) if (j.str("folder") == folder && j.str("model") == model) return;  // it goes on
    Json f = Json::array(); for (auto& x : files) f.a.push_back(Json(x)); all.a.push_back(Json::object({{"folder", folder}, {"model", model}, {"files", f}})); write_whole(downloads(), all.dump());
}
std::vector<std::string> begun() { std::lock_guard<std::mutex> l(listing); const Json all = unfinished(); std::vector<std::string> r; for (auto& j : all.a) r.insert(r.begin(), utf8(fs_path(j.str("folder")) / fs_path(j.str("model")))); return r; }
std::atomic<int> arriving = 0;
bool claim() { static std::unique_ptr<Claim> c; if (!held) c.reset(), c = std::make_unique<Claim>(data().folder), held = bool(*c); return held; }
void clean_data(bool all_of_them) try {
    if (!held) return;
    all_of_them = all_of_them && !arriving; const fs::path d = fs_path(data().folder); { std::lock_guard<std::mutex> l(keeping()); drop(d / "settings.txt.tmp"); }
    // What File::create_temporary makes has no name on Linux and goes by itself on Windows, but for a power cut.
    for (const char* n : {".", "models", "temp"}) for (auto& e : list(d / n)) if (!e.folder && e.name.starts_with("modelkaizo-") && e.name.ends_with(".tmp") && e.name.find_first_not_of("0123456789", 11) == e.name.size() - 4 && older(e.path, std::chrono::hours(24))) drop(e.path);
    for (auto& e : list(d / "temp")) if (e.name.starts_with("bench.") && older(e.path, std::chrono::hours(24))) drop(e.path);
    std::unique_lock<std::mutex> l(listing); drop(d / "downloads.json.tmp");
    if (Json all = unfinished(), left = Json::array(); !all.a.empty()) {
        for (auto& j : all.a) {
            const fs::path at = fs_path(j.str("folder")), model = at / fs_path(j.str("model")); if (!there(at)) { left.a.push_back(j); continue; }  // a drive that is not connected now
            std::string needed; const bool made = there(model); if (made) try { File p; p.open(utf8(model)); needed = read_pack_dir(p).ngram_file; } catch (const std::exception&) { left.a.push_back(j); continue; }
            const auto files = loaded(j, needed); if (!made && !all_of_them && std::any_of(files.begin(), files.end(), [](auto& p) { return !older(p, kLoading); })) { left.a.push_back(j); continue; }
            if (!made && !all_of_them && files.empty() && started.count(j.str("folder") + "/" + j.str("model"))) { left.a.push_back(j); continue; }  // its first piece is still to come
            for (auto& p : files) { drop(p); if (there(p)) { left.a.push_back(j); break; } }
        }
        if (left.a.empty()) drop(fs_path(downloads())); else if (left.a.size() != all.a.size()) write_whole(downloads(), left.dump());
    }
    l.unlock();
    if (all_of_them) for (auto& e : list(d / "models")) if (!e.folder && (of_making(e.name) || e.name == "vision.gguf.part")) drop(e.path);
    for (const char* n : {"temp", "models"}) drop(d / n);  // if empty
} catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); }

Taken taken(const std::string& folder, const std::string& owner, const std::string& model) {
    Taken t; const auto size = [](const Entry& e) { return disk_bytes(utf8(e.path)); };
    const auto files = [&](const fs::path& p) { for (auto& f : list(p)) (f.name.ends_with(".seen") ? t.again : t.chats) += size(f); };
    const auto person = [&](const fs::path& p) {
        for (auto& e : list(p)) {
            const bool start = e.name.starts_with(kStart); if (!e.folder) t.chats += size(e); else if (e.name == ".files" || e.name == ".notes-index" || e.name == ".notes-undo") files(e.path); else if (!start && (!is_id(e.name) || is_owner(e.name))) continue;
            else for (auto& x : list(e.path)) { if (x.folder) files(x.path); else (start || x.name.starts_with("state") || x.name.starts_with("memory.") ? t.again : t.chats) += size(x); }
        }
    };
    if (!owner.empty()) { person(fs_path(folder) / owner); return t; }
    person(fs_path(folder)); for (auto& e : list(fs_path(folder))) if (e.folder && is_owner(e.name)) person(e.path);
    std::set<fs::path> half; if (held) { const Json all = unfinished(); for (auto& j : all.a) for (auto& p : loaded(j, "")) half.insert(p); }
    for (auto& e : list(fs_path(models()))) if (of_making(e.name) || e.name == "vision.gguf.part") half.insert(e.path); else if (!half.count(e.path) && (e.name.ends_with(".mkp") || e.name.ends_with(".mkp.guess") || e.name.ends_with(".gguf"))) t.models += size(e);
    for (auto& p : half) t.again += disk_bytes(utf8(p));
    if (const fs::path m = fs::absolute(fs_path(model)); !within(m, fs_path(models()))) { t.models += disk_bytes(utf8(m)); try { File f; f.open(utf8(m)); if (const std::string n = read_pack_dir(f).ngram_file; !n.empty()) t.models += disk_bytes(utf8(m.parent_path() / fs_path(n))); } catch (const std::exception&) {} }
    for (auto& e : list(beside() / "updates")) t.updates += size(e);
    return t;
}
std::vector<std::string> spots(const std::string& folder, const std::string& model) {
    std::vector<std::string> r; const auto add = [&](const fs::path& p) { const std::string n = utf8(fs::absolute(p).lexically_normal().make_preferred()); if (there(p) && std::none_of(r.begin(), r.end(), [&](auto& x) { return within(p, fs_path(x)); })) r.push_back(n); };
    if (held || inside(folder) || inside(model)) add(fs_path(data().folder));
    add(fs_path(folder)); add(fs::absolute(fs_path(model)).parent_path()); return r;
}
void clear_again(const std::string& folder, Bin& bin, const std::string& owner, const std::string& open, int64_t most) {
    const auto files = [&](const fs::path& p) { for (auto& f : list(p)) if (!f.folder && f.name.ends_with(".seen") && of_files(f.name)) drop(f.path); };
    const auto person = [&](const fs::path& p) {
        for (auto& e : list(p)) if (!e.folder || e.path == fs_path(open)) continue; else if (e.name.starts_with(kStart)) bin.take(e.path); else if (e.name == ".files") files(e.path); else if (is_id(e.name) && there(e.path / "chat.json")) {
            files(e.path / "files"); std::error_code ec; const uint64_t log = fs::file_size(e.path / "tokens", ec); if (ec || log / 4 > uint64_t(most)) continue;
            for (auto& x : list(e.path)) if (!x.folder && (x.name.starts_with("state") || x.name.starts_with("memory.")) && of_chat(x.name) && !x.name.ends_with(".tmp")) drop(x.path);  // as taken() counts them; nothing else can be made again
        }
    };
    if (owner.empty()) { person(fs_path(folder)); for (auto& e : list(fs_path(folder))) if (e.folder && is_owner(e.name)) person(e.path); } else person(fs_path(folder) / owner);
    bin.empty();
}

bool missing(const fs::path& p) { std::error_code ec; return !fs::exists(p, ec) && !ec; }
bool is_id(const std::string& s) { return !s.empty() && s.size() <= 40 && std::all_of(s.begin(), s.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || c == '-'; }); }
bool is_owner(const std::string& s) { return s.size() == 32 && s.find_first_not_of("0123456789abcdef") == std::string::npos; }

bool Bin::take(const fs::path& p) {
    std::lock_guard<std::mutex> l(m_); uint8_t r[8]; random_bytes(r, sizeof r); std::error_code ec; fs::create_directories(fs_path(at_), ec);
    fs::rename(p, fs_path(at_) / hex(r, sizeof r), ec); return !ec;
}
void Bin::empty() {
    std::lock_guard<std::mutex> l(one_); if (thread_.joinable()) thread_.join();
    std::error_code ec; if (!fs::exists(fs_path(at_), ec)) return;
    try { thread_ = std::thread([this] { std::error_code ec; for (auto& e : list(fs_path(at_))) fs::remove_all(e.path, ec); std::lock_guard<std::mutex> l(m_); drop(fs_path(at_)); }); } catch (const std::system_error&) {}  // another time
}

void remove_files(const std::string& folder) { for (auto& e : list(fs_path(folder))) if (!e.folder && of_files(e.name)) drop(e.path); drop(fs_path(folder)); }
void clean_waiting(const std::string& files, bool alone) {
    for (auto& e : list(fs_path(files))) if (!e.folder && of_files(e.name) && (older(e.path, kWaiting) || (e.name.ends_with(".tmp") && (alone || older(e.path, kWriting))) || (alone && lost(e)))) drop(e.path);
    if (alone) drop(fs_path(files));
}
void clean_seen(const std::string& folder) {  // of everybody's, only when they were used and how large they are
    struct Old { Time used; uint64_t bytes; fs::path path; }; std::vector<Old> old; uint64_t sum = 0; const auto now = Time::clock::now();
    const auto look = [&](const fs::path& files) { for (auto& e : list(files)) if (!e.folder && e.name.ends_with(".seen") && of_files(e.name)) { std::error_code a, b; Old o{fs::last_write_time(e.path, a), fs::file_size(e.path, b), e.path}; if (!a && !b) { sum += o.bytes; old.push_back(std::move(o)); } } };
    const fs::path top = fs_path(folder); look(top / ".files"); for (auto& a : list(top)) if (a.folder && is_id(a.name)) { look(a.path / ".files"); look(a.path / "files"); for (auto& b : list(a.path)) if (b.folder && is_id(b.name)) look(b.path / "files"); }
    std::sort(old.begin(), old.end(), [](auto& a, auto& b) { return a.used < b.used; });
    for (auto& o : old) { if (sum <= kSeenRoom && o.used > now - std::chrono::hours(24 * kSeenDays)) break; drop(o.path); sum -= o.bytes; }
}
void clean_chats(const std::string& folder, Bin& bin, bool alone, const std::string& open, Time starts) {
    const auto half = [&](const Entry& e) { return !e.folder && e.name.ends_with(".tmp") && (alone || older(e.path, kWriting)); };
    const auto conversation = [&](const Entry& c) {
        if (c.path == fs_path(open)) return;
        bool there = false, whole = true, ours = of_new_chat(c.name); const auto all = list(c.path, &whole);
        for (auto& e : all) { there |= e.name == "chat.json"; ours &= e.folder ? e.name == "files" : of_chat(e.name); if (e.folder && e.name == "files") for (auto& f : list(e.path, &whole)) ours &= !f.folder && of_files(f.name); }
        if (!there && ours && whole && missing(c.path / "chat.json")) bin.take(c.path);
        if (there) for (auto& e : all) { if (half(e) && of_chat(e.name)) drop(e.path); if (e.folder && e.name == "files") for (auto& f : list(e.path)) if (of_files(f.name) && !f.folder && (half(f) || (alone && lost(f)))) drop(f.path); }
    };
    const auto common = [&](const Entry& e) {  // what lies in the folder of a person, or for nobody in particular beside these
        std::error_code ec; const fs::path state = e.path / "state";
        if (e.folder && e.name.starts_with(kStart)) { if (fs::exists(state, ec) ? before(state, starts) : alone || older(e.path, kWriting)) bin.take(e.path); }
        else if (e.folder && e.name == ".files") clean_waiting(utf8(e.path), alone);
        else if (e.folder && is_id(e.name)) conversation(e);
        else if (half(e) && (e.name == ".rules.tmp" || e.name == ".notes.tmp" || e.name == ".need.json.tmp" || e.name == ".need-own.json.tmp" || e.name == ".need-order.json.tmp" || e.name == ".need-matters.json.tmp")) drop(e.path);
        else if (!e.folder && alone && (e.name == ".need.kv" || e.name == ".need.rec")) drop(e.path);
    };
    for (auto& e : list(fs_path(folder))) if (e.folder && is_owner(e.name)) { for (auto& x : list(e.path)) common(x); if (alone) drop(e.path); } else common(e);
    clean_seen(folder);
}

void clean_models(const std::string& folder) {
    for (auto& e : list(fs_path(folder))) if (!e.folder) {
        std::string n = e.name; std::error_code ec; const uint64_t size = fs::file_size(e.path, ec); if (ec) continue;
        if (of_making(n)) {  // with a plan it can go on
            const std::string model = utf8(e.path.parent_path() / fs_path(n.substr(0, n.rfind(".mkp.") + 4))); const fs::path part = fs_path(model + ".part"), plan = fs_path(model + ".part.plan"); const auto old = [](const fs::path& p) { return missing(p) || older(p, kLoading); };
            if ((e.path == part || e.path == plan) && !missing(plan) && !there(fs_path(model)) ? old(part) && old(plan) : older(e.path, kWriting)) drop(e.path);
        }
        else if (n == "size-test" && (!size || size == uint64_t(5) << 30)) drop(e.path);  // versions before this one found out with it whether large files can lie here
        else if (cut(n, ".part") && older(e.path, kLoading) && (n == "vision.gguf" || [&] { for (auto* m : {&kQwen4, &kQwen8}) for (auto& f : m->files) if (f.path.ends_with("/" + n)) return true; return false; }())) drop(e.path);
    }
}
void clean_profile(const std::string& folder) {
    const auto numbered = [](const std::string& n, const char* what, size_t digits) { const std::string w = what; return n.starts_with(w) && n.size() == w.size() + digits && n.find_first_not_of("0123456789abcdef", w.size()) == std::string::npos; };
    for (auto& e : list(fs_path(folder))) if (!e.folder && (numbered(e.name, "part-", 16) || numbered(e.name, "code-", 64) || e.name == kFolders + ".tmp") && older(e.path, kWriting)) drop(e.path);
}

}  // namespace mk::places
