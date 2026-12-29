#include "work_files.h"

#include <algorithm>
#include <chrono>
#include <map>
#include <mutex>
#include <set>
#include <stdexcept>
#include <thread>

#include "json.h"
#include "places.h"
#include "unicode.h"

// work: a line of JSON, [[path, bytes]] in the order of the names, then what is in them, one behind the other. So a change is one stroke, and a list
// reads only the beginning. agent: a text of the chat.
namespace fs = std::filesystem;
namespace mk {
namespace {
constexpr uint64_t kOne = uint64_t(16) << 20, kAll = uint64_t(64) << 20; constexpr size_t kMost = 2000, kLongest = 200;
std::mutex one;  // of all conversations: a change reads and writes, and takes a moment
bool gone(const std::string& p) { return places::missing(fs_path(p)); }
void there(const std::string& folder) { if (gone(folder + "/chat.json")) throw std::runtime_error("no such conversation"); }
void drop(const std::string& p) {
    std::error_code ec; for (int i = 0; fs::remove(fs_path(p), ec), ec && i < 20; i++) std::this_thread::sleep_for(std::chrono::milliseconds(10));  // on Windows a virus scanner may have it open
    if (ec && !gone(p)) throw FileError(p + ": " + ec.message(), "ファイルを消せません。少し待ってからもう一度お試しください");
}
// It may have been deleted while this was written: then nothing of it stays.
void still_there(const std::string& folder, const std::string& file) { if (gone(folder + "/chat.json")) { drop(file); std::error_code ec; fs::remove(fs_path(folder), ec); there(folder); } }
std::vector<WorkFiles::Entry> begin(SealedIn& f) {
    std::string s; for (char c; f.get(&c, 1), c != '\n';) s += c;
    std::vector<WorkFiles::Entry> r; for (const Json& x : Json::parse(s).a) r.push_back({x.a.at(0).s, uint64_t(x.a.at(1).n)});
    return r;
}
std::string mb(uint64_t n) { return std::to_string(n >> 20) + " MB"; }
// Names that Windows keeps for devices, whatever ends them: CON, nul.txt, com1.
bool of_device(std::string s) {
    s.resize(std::min(s.size(), s.find('.'))); while (s.ends_with(' ')) s.pop_back(); for (char& c : s) if (c >= 'a' && c <= 'z') c -= 32;
    for (const char* x : {"CON", "PRN", "AUX", "NUL", "CONIN$", "CONOUT$"}) if (s == x) return true;
    return s.size() == 4 && (s.starts_with("COM") || s.starts_with("LPT")) && s[3] >= '0' && s[3] <= '9';
}
bool hidden(uint32_t c) { return c < 32 || (c >= 127 && c < 160) || (c >= 0x202A && c <= 0x202E) || (c >= 0x2066 && c <= 0x2069); }  // the last ones turn the direction, and one name can pass for another
}  // namespace

std::string WorkFiles::proper(const std::string& path) {
    const auto no = [&](const char* why) { return std::runtime_error("ファイル名「" + (valid_utf8(path) && path.size() <= kLongest ? path : "…") + "」は使えません。" + why); };
    if (!valid_utf8(path)) throw no("文字がこわれています。");
    std::string s = path, r; if (s.starts_with("/work/")) s.erase(0, 6); else if (s.starts_with("/")) throw no("/work の中のファイルだけです。");
    for (size_t i = 0; i < s.size(); i += utf8_length(s[i])) if (hidden(utf8_char(&s[i]))) throw no("見えない文字が入っています。");
    s += '/'; for (size_t i = 0, e; (e = s.find('/', i)) != s.npos; i = e + 1) {
        const std::string x = s.substr(i, e - i); if (x.empty() || x == ".") continue;
        if (x == "..") throw no("「..」は使えません。");
        if (x.find_first_of("<>:\"|?*\\") != x.npos || x.back() == '.' || x.back() == ' ' || of_device(x)) throw no("Windowsで使えない名前です。");
        r += (r.empty() ? "" : "/") + x;
    }
    if (r.empty()) throw no("名前がありません。"); if (r.size() > kLongest) throw no("長すぎます。");
    return r;
}

WorkFiles::WorkFiles(std::string folder, const Vault& vault) : folder_(std::move(folder)), vault_(vault) {}
std::vector<WorkFiles::Entry> WorkFiles::list() const { std::lock_guard l(one); const std::string p = folder_ + "/work"; if (gone(p)) return {}; SealedIn f(p, vault_); return begin(f); }
std::vector<Workshop::File> WorkFiles::open() const {
    const std::string p = folder_ + "/work"; if (gone(p)) return {};
    SealedIn f(p, vault_); std::vector<Workshop::File> r; for (auto& e : begin(f)) { if (e.bytes > f.left()) throw Locked(p); r.push_back({e.path, std::string(size_t(e.bytes), 0)}); f.get(r.back().data.data(), r.back().data.size()); }
    return r;
}
std::vector<Workshop::File> WorkFiles::all() const { std::lock_guard l(one); return open(); }
std::string WorkFiles::read(const std::string& path) const {
    const std::string want = proper(path), p = folder_ + "/work"; std::lock_guard l(one); if (gone(p)) throw std::runtime_error("no such file");
    SealedIn f(p, vault_); std::string s; for (auto& e : begin(f)) {
        if (e.bytes > f.left()) throw Locked(p);
        if (e.path == want) { s.resize(size_t(e.bytes)); f.get(s.data(), s.size()); return s; }
        for (uint64_t left = e.bytes; left;) { s.resize(size_t(std::min<uint64_t>(left, 65536))); f.get(s.data(), s.size()); left -= s.size(); }
    }
    throw std::runtime_error("no such file");
}
void WorkFiles::change(const std::vector<Workshop::File>& made, const std::vector<std::string>& gone_) const { put(made, gone_, nullptr); }
std::vector<std::string> WorkFiles::keep(const Workshop::Outcome& r) const { std::vector<std::string> left; put(r.made, r.gone, &left); return left; }
void WorkFiles::put(const std::vector<Workshop::File>& made, const std::vector<std::string>& gone_, std::vector<std::string>* left) const {
    if (made.empty() && gone_.empty()) return;
    std::lock_guard l(one); there(folder_); auto had = open(); std::map<std::string, const std::string*> now; for (auto& f : had) now[f.path] = &f.data;
    bool other = false; for (auto& p : gone_) try { other |= now.erase(proper(p)) > 0; } catch (const std::exception&) { if (!left) throw; }  // a name that cannot be was never kept
    uint64_t sum = 0; for (auto& [p, d] : now) sum += d->size();
    std::set<std::string> folders; const auto above = [](const std::string& p, const auto& f) { for (size_t i = 0; (i = p.find('/', i)) != p.npos; i++) f(p.substr(0, i)); };
    for (auto& [p, d] : now) above(p, [&](const std::string& x) { folders.insert(x); });
    for (auto& f : made) try {
        const std::string p = proper(f.path); const auto old = now.find(p); const uint64_t was = old == now.end() ? 0 : old->second->size();
        if (f.data.size() > kOne) throw std::runtime_error("ファイルは1つ" + mb(kOne) + "までです: " + p);
        if (sum - was + f.data.size() > kAll) throw std::runtime_error("会話のファイルは、合わせて" + mb(kAll) + "までです。いらないファイルを消してください。");
        if (old == now.end() && now.size() >= kMost) throw std::runtime_error("会話のファイルは" + std::to_string(kMost) + "個までです。いらないファイルを消してください。");
        if (folders.count(p)) throw std::runtime_error("同じ名前のフォルダがあります: " + p);
        above(p, [&](const std::string& x) { if (now.count(x)) throw std::runtime_error("「" + x + "」はフォルダではなくファイルです。"); });
        if (old != now.end() && *old->second == f.data) continue;
        above(p, [&](const std::string& x) { folders.insert(x); }); sum += f.data.size() - was; now[p] = &f.data; other = true;
    } catch (const std::exception&) { if (!left) throw; left->push_back(f.path); }
    const std::string p = folder_ + "/work"; if (!other) return;
    if (now.empty()) return drop(p);
    Json names = Json::array(); for (auto& [n, d] : now) { Json x = Json::array(); x.a = {Json(n), Json(double(d->size()))}; names.a.push_back(std::move(x)); }
    { SealedOut o(p, vault_); const std::string h = names.dump() + "\n"; o.put(h.data(), h.size()); for (auto& [n, d] : now) o.put(d->data(), d->size()); o.done(); }
    still_there(folder_, p);
}

std::string WorkFiles::agent() const { std::lock_guard l(one); const std::string p = folder_ + "/agent"; return gone(p) ? "" : read_sealed(p, vault_); }
void WorkFiles::keep_agent(const std::string& state) const {
    std::lock_guard l(one); const std::string p = folder_ + "/agent"; if (state.empty()) { if (!gone(p)) drop(p); return; }
    there(folder_); write_sealed(p, vault_, state); still_there(folder_, p);
}

}  // namespace mk
