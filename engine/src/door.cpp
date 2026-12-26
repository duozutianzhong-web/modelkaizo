#include "door.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>

#include "places.h"
#include "platform.h"

#ifdef _WIN32
#include <windows.h>
#include <dpapi.h>
#else
#include <fcntl.h>
#include <pwd.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;
namespace mk {
namespace {
const std::string kCode = "code-";

int digit(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; }
bool read_hex(const std::string& s, uint8_t (&out)[32]) {
    if (s.size() != 64) return false;
    for (size_t i = 0; i < 32; i++) { const int a = digit(s[2 * i]), b = digit(s[2 * i + 1]); if (a < 0 || b < 0) return false; out[i] = uint8_t(a << 4 | b); }
    return true;
}
std::string all_of(const fs::path& p) { std::ifstream f(p, std::ios::binary); std::stringstream s; s << f.rdbuf(); return s.str(); }

// A file that only this user can read. False if there is one of this name, which then stays as it is; it is never there in part.
bool put(const fs::path& path, const std::string& data) {
    uint8_t r[8]; random_bytes(r, sizeof r); const fs::path part = path.parent_path() / ("part-" + hex(r, sizeof r)); std::error_code ec; bool done;
#ifdef _WIN32
    { std::ofstream f(part, std::ios::binary); f << data; f.flush(); done = bool(f); }
    const bool there = done && MoveFileExW(part.c_str(), path.c_str(), MOVEFILE_WRITE_THROUGH);
#else
    const int f = ::open(part.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600); done = f >= 0 && ::write(f, data.data(), data.size()) == (ssize_t)data.size() && !::fsync(f); if (f >= 0) ::close(f);
    const bool there = done && (!::link(part.c_str(), path.c_str()) || (errno != EEXIST && !fs::exists(path, ec) && !::rename(part.c_str(), path.c_str())));  // some disks know no links
#endif
    fs::remove(part, ec); if (!there && !fs::exists(path, ec)) throw std::runtime_error("鍵のファイルを書けません: " + utf8(path));
    return there;
}
void make_folder(const fs::path& p) {
    std::error_code ec; fs::create_directories(p, ec); if (!fs::is_directory(p, ec)) throw std::runtime_error("鍵を置くフォルダを作れません: " + utf8(p));
#ifndef _WIN32
    ::chmod(p.c_str(), 0700);
#endif
}

// On Windows the file itself is locked with the user's password.
#ifdef _WIN32
std::string lock(const Secret& s) {
    DATA_BLOB in{sizeof s.b, const_cast<BYTE*>(s.b)}, out{}; if (!CryptProtectData(&in, L"modelkaizo", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) throw std::runtime_error("Windowsで鍵を保護できませんでした");
    std::string r((const char*)out.pbData, out.cbData); LocalFree(out.pbData); return r;
}
bool unlock(const std::string& d, Secret& s) {
    DATA_BLOB in{(DWORD)d.size(), (BYTE*)d.data()}, out{}; if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return false;
    const bool right = out.cbData == sizeof s.b; if (right) std::memcpy(s.b, out.pbData, sizeof s.b);
    wipe(out.pbData, out.cbData); LocalFree(out.pbData); return right;
}
#else
std::string lock(const Secret& s) { return hex(s.b, sizeof s.b) + "\n"; }
bool unlock(const std::string& d, Secret& s) { return d.size() == 65 && d.back() == '\n' && read_hex(d.substr(0, 64), s.b); }
#endif

std::string new_code(Hash& hash) {
    uint8_t r[20]; random_bytes(r, sizeof r); std::string c; for (uint8_t x : r) c += "23456789abcdefghijkmnpqrstuvwxyz"[x & 31];
    Sha256 h; h.add(c.data(), c.size()); hash = h.done(); return c;
}
}  // namespace

bool read_secret(const std::string& s, Secret& out) { const Secret none{}; return read_hex(s, out.b) && !same(out.b, none.b, sizeof out.b); }
bool saved_secret(const std::string& from, Secret& out) {
    std::error_code ec; std::string s = fs::exists(fs_path(from), ec) ? all_of(fs_path(from)) : from; bool found = false;
    for (size_t i = 0, n; i < s.size() && !found; i += n + 1) { n = 0; while (i + n < s.size() && digit(s[i + n]) >= 0) n++; if (n == 64) { std::string k = s.substr(i, n); found = read_secret(k, out); wipe(k.data(), k.size()); } }
    wipe(s.data(), s.size()); return found;
}
int64_t Door::clock() { return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count(); }
std::string Door::profile() {
#ifdef _WIN32
    const wchar_t* d = _wgetenv(L"LOCALAPPDATA"); if (!d || !*d) throw std::runtime_error("ユーザーのフォルダが見つかりません(LOCALAPPDATA)");
    return utf8(fs::path(d) / "modelkaizo");
#else
    if (const char* x = std::getenv("XDG_CONFIG_HOME"); x && *x == '/') return std::string(x) + "/modelkaizo";
    const char* home = std::getenv("HOME"); if (!home || !*home) if (const passwd* p = ::getpwuid(::getuid())) home = p->pw_dir;
    if (!home || !*home) throw std::runtime_error("ホームフォルダが見つかりません");
    return std::string(home) + "/.config/modelkaizo";
#endif
}

Door::Door(const std::string& folder, bool alone) : folder_(folder) {
    places::clean_profile(folder);
    if (alone) own_ = kept(folder, "secret", "会話の鍵のファイルを読めません", "前の会話を開くには、前の鍵が要ります。");
}
Secret Door::kept(const std::string& folder, const char* name, const std::string& trouble, const std::string& loss) {
    make_folder(fs_path(folder)); const fs::path p = fs_path(folder) / name; Secret r; std::error_code ec;
    if (!fs::exists(p, ec)) { random_bytes(r.b, sizeof r.b); std::string s = lock(r); put(p, s); wipe(s.data(), s.size()); }  // or another program was faster
#ifndef _WIN32
    ::chmod(p.c_str(), 0600);
#endif
    std::string s = all_of(p); const bool right = unlock(s, r); wipe(s.data(), s.size());
    if (!right) throw std::runtime_error(trouble + ": " + utf8(p) + "\nこのファイルの名前を変えてから開くと、新しい鍵で始めます。" + loss);
    return r;
}
std::string Door::code(Kind k, const Secret* passed, int64_t now) {
    std::lock_guard<std::mutex> l(m_); Open o{}; o.kind = k; o.until = now + kSeconds; if (passed) o.secret = *passed;
    std::erase_if(open_, [&](auto& x) { return x.until <= now || (passed && x.kind == k && same(x.secret.b, passed->b, sizeof passed->b)); });  // only the latest of each person
    if (open_.size() >= kCodes) {  // the oldest makes room, but none of the person whose PC this is: anybody can make up others
        const auto i = std::find_if(open_.begin(), open_.end(), [&](auto& x) { return x.kind == Passed && !is_own(x.secret); }); open_.erase(i == open_.end() ? open_.begin() : i);
    }
    const std::string c = new_code(o.hash); open_.push_back(o); return c;
}
std::string Door::leave(const std::string& folder, Kind k, int64_t now) {
    make_folder(fs_path(folder)); Hash h; const std::string c = new_code(h);
    put(fs_path(folder) / (kCode + hex(h.data(), h.size())), std::to_string(int(k)) + " " + std::to_string(now + kSeconds) + "\n"); return c;
}
std::vector<Door::Open> Door::waiting(int64_t now) {
    std::erase_if(open_, [&](auto& x) { return x.until <= now; }); auto r = open_; std::error_code ec;
    for (auto& e : fs::directory_iterator(fs_path(folder_), ec)) {
        const std::string name = utf8(e.path().filename()); uint8_t h[32]; if (name.rfind(kCode, 0) != 0 || !read_hex(name.substr(kCode.size()), h)) continue;
        int kind = -1; int64_t until = 0; std::istringstream(all_of(e.path())) >> kind >> until; std::error_code no;
        if (until <= now || until > now + kSeconds) { fs::remove(e.path(), no); continue; }
        if (kind != Old && (kind != Own || !own_)) continue;
        Open o{}; std::memcpy(o.hash.data(), h, sizeof h); o.kind = Kind(kind); o.until = until; o.file = utf8(e.path()); r.push_back(o);
    }
    for (Open& o : r) if (o.kind == Own && own_) o.secret = *own_;
    return r;
}
std::optional<Door::Entry> Door::enter(const std::string& code, bool relayed, int64_t now) {
    std::string c; for (char x : code) if (x != ' ') c += x >= 'A' && x <= 'Z' ? char(x + 32) : x;
    Sha256 s; s.add(c.data(), c.size()); const Hash h = s.done(); std::lock_guard<std::mutex> l(m_); const auto all = waiting(now); const Open* hit = nullptr; std::error_code ec;
    for (const Open& o : all) if (same(o.hash.data(), h.data(), h.size()) && !(relayed && o.kind != Old && is_own(o.secret))) hit = &o;
    const auto drop = [&](const Open& o) { wrong_.erase(o.hash); if (!o.file.empty()) return fs::remove(fs_path(o.file), ec); return std::erase_if(open_, [&](auto& x) { return x.hash == o.hash; }) > 0; };
    if (hit) { if (!drop(*hit)) return {}; return Entry{hit->kind, hit->secret}; }  // {}: another program was faster
    if (relayed) return {};  // 100 random bits are not guessed, and nobody outside may end the codes of others
    std::map<Hash, int> left; for (const Open& o : all) if (const int n = wrong_[o.hash] + 1; n < kTries) left[o.hash] = n; else drop(o);
    wrong_ = std::move(left); return {};
}

}  // namespace mk
