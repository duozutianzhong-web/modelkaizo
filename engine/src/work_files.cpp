#include "work_files.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <mutex>

#include "platform.h"

namespace mk {
namespace {
constexpr uint64_t kOne = 16 << 20, kAll = 64 << 20; constexpr size_t kMost = 2000;
std::mutex open_;  // while a file is read, or read and replaced
std::string read_of(const std::string& path, const Vault& v) { std::error_code ec; return std::filesystem::exists(fs_path(path), ec) ? read_sealed(path, v) : ""; }
void write_of(const std::string& path, const Vault& v, const std::string& s) {
    if (!s.empty()) return write_sealed(path, v, s);
    std::error_code ec; std::filesystem::remove(fs_path(path), ec); if (ec) throw std::runtime_error("ほかのプログラムが会話のファイルを開いているため、変えられませんでした。もう一度お試しください。");
}
// One after the other: the length of the path, that of the data (8 bytes each), the path, the data.
std::vector<Workshop::File> opened(const std::string& s) {
    std::vector<Workshop::File> r; for (size_t p = 0; p < s.size();) {
        uint64_t n[2]; if (s.size() - p < sizeof n) throw std::runtime_error("この会話のファイルは壊れています"); std::memcpy(n, &s[p], sizeof n); p += sizeof n;
        if (n[0] > s.size() - p || n[1] > s.size() - p - n[0]) throw std::runtime_error("この会話のファイルは壊れています");
        r.push_back({s.substr(p, n[0]), s.substr(p + n[0], n[1])}); p += n[0] + n[1];
    }
    return r;
}
}  // namespace

WorkFiles::WorkFiles(std::string folder, const Vault& vault) : folder_(std::move(folder)), vault_(vault) {}
std::vector<Workshop::File> WorkFiles::all() const { std::lock_guard<std::mutex> l(open_); return opened(read_of(folder_ + "/work", vault_)); }
std::vector<WorkFiles::Entry> WorkFiles::list() const { std::vector<Entry> r; for (auto& f : all()) r.push_back({f.path, f.data.size()}); return r; }
std::string WorkFiles::read(const std::string& path) const { const std::string p = proper(path); for (auto& f : all()) if (f.path == p) return std::move(f.data); throw std::runtime_error("no such file"); }
void WorkFiles::change(const std::vector<Workshop::File>& made, const std::vector<std::string>& gone) const {
    std::lock_guard<std::mutex> l(open_); auto r = opened(read_of(folder_ + "/work", vault_)); const auto drop = [&](const std::string& p) { std::erase_if(r, [&](auto& f) { return f.path == p; }); };
    for (auto& g : gone) drop(proper(g));
    for (auto& f : made) { if (f.data.size() > kOne) throw std::runtime_error("16 MBより大きいファイルは置けません: " + f.path); const std::string p = proper(f.path); drop(p); r.push_back({p, f.data}); }
    uint64_t n = 0; for (auto& f : r) n += f.data.size();
    if (n > kAll) throw std::runtime_error("この会話のファイルが、合わせて64 MBを超えます。"); if (r.size() > kMost) throw std::runtime_error("この会話のファイルが2000個を超えます。");
    std::sort(r.begin(), r.end(), [](auto& a, auto& b) { return a.path < b.path; });
    std::string s; for (auto& f : r) { const uint64_t k[2] = {f.path.size(), f.data.size()}; s.append((const char*)k, sizeof k); s += f.path; s += f.data; } write_of(folder_ + "/work", vault_, s);
}
std::string WorkFiles::proper(const std::string& path) {
    const auto wrong = [&](const char* why) { return std::runtime_error("この名前のファイルは作れません(" + std::string(why) + "): " + path.substr(0, 200)); };
    std::string s = path, r; if (s == "/work" || s.starts_with("/work/")) s.erase(0, 6); else if (s.starts_with("/")) throw wrong("/work の外です");
    for (size_t p = 0, e; p <= s.size(); p = e + 1) { e = std::min(s.find('/', p), s.size()); const std::string one = s.substr(p, e - p); if (one == "..") throw wrong("/work の外です"); if (!one.empty() && one != ".") r += (r.empty() ? "" : "/") + one; }
    if (r.empty()) throw wrong("名前がありません"); if (r.size() > 200) throw wrong("長すぎます"); if (std::any_of(r.begin(), r.end(), [](unsigned char c) { return c < 32 || c == 127; })) throw wrong("使えない文字があります");
    return r;
}
std::string WorkFiles::agent() const { std::lock_guard<std::mutex> l(open_); return read_of(folder_ + "/agent", vault_); }
void WorkFiles::keep_agent(const std::string& state) const { std::lock_guard<std::mutex> l(open_); write_of(folder_ + "/agent", vault_, state); }

}  // namespace mk
