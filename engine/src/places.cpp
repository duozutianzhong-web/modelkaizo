#include "places.h"

#include <algorithm>
#include <system_error>
#include <vector>

#include "crypt.h"
#include "hub.h"
#include "platform.h"

namespace fs = std::filesystem;
namespace mk::places {
namespace {
constexpr auto kWriting = std::chrono::hours(1), kWaiting = std::chrono::hours(48), kLoading = std::chrono::hours(24 * 14);

struct Entry { fs::path path; std::string name; bool folder; };
std::vector<Entry> list(const fs::path& p) {  // all at once, as some of it is removed meanwhile. A link is no folder: what lies behind it is not ours
    std::vector<Entry> r; std::error_code ec, no; for (auto& e : fs::directory_iterator(p, ec)) r.push_back({e.path(), utf8(e.path().filename()), e.is_directory(no) && !e.is_symlink(no)}); return r;
}
bool cut(std::string& s, const char* end) { const std::string e = end; if (!s.ends_with(e)) return false; s.resize(s.size() - e.size()); return true; }
bool before(const fs::path& p, Time t) { std::error_code ec; const Time at = fs::last_write_time(p, ec); return !ec && at < t; }
bool older(const fs::path& p, std::chrono::hours h) { return before(p, Time::clock::now() - h); }
void drop(const fs::path& p) { std::error_code ec; fs::remove(p, ec); }  // of folders only empty ones

bool of_files(std::string n) { cut(n, ".tmp"); cut(n, ".seen"); return is_id(n); }
bool lost(const Entry& e) { std::string p = utf8(e.path); std::error_code ec; return cut(p, ".seen") && !fs::exists(fs_path(p), ec) && !ec; }  // what was seen of a file that is gone
bool of_chat(std::string n) {
    cut(n, ".tmp"); if (n.starts_with("state-")) return n.size() > 6 && n.size() < 26 && n.find_first_not_of("0123456789", 6) == std::string::npos;
    for (const char* x : {"chat.json", "tokens", "state", "state.prev", "memory.kv", "memory.rec"}) if (n == x) return true;
    return false;
}
}  // namespace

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
        const auto all = list(c.path);
        bool there = false, ours = true; for (auto& e : all) { there |= e.name == "chat.json"; ours &= e.folder ? e.name == "files" : of_chat(e.name); if (e.folder && e.name == "files") for (auto& f : list(e.path)) ours &= !f.folder && of_files(f.name); }
        if (!there && ours) bin.take(c.path);
        if (there) for (auto& e : all) { if (half(e) && of_chat(e.name)) drop(e.path); if (e.folder && e.name == "files") for (auto& f : list(e.path)) if (of_files(f.name) && !f.folder && (half(f) || (alone && lost(f)))) drop(f.path); }
    };
    const auto common = [&](const Entry& e) {  // what lies in the folder of a person, or for nobody in particular beside these
        std::error_code ec; const fs::path state = e.path / "state";
        if (e.folder && e.name.starts_with(kStart)) { if (fs::exists(state, ec) ? before(state, starts) : alone || older(e.path, kWriting)) bin.take(e.path); }
        else if (e.folder && e.name == ".files") clean_waiting(utf8(e.path), alone);
        else if (e.folder && is_id(e.name)) conversation(e);
        else if (half(e) && (e.name == ".rules.tmp" || e.name == ".notes.tmp" || e.name == ".need.json.tmp")) drop(e.path);
        else if (!e.folder && alone && (e.name == ".need.kv" || e.name == ".need.rec")) drop(e.path);
    };
    for (auto& e : list(fs_path(folder))) if (e.folder && is_owner(e.name)) { for (auto& x : list(e.path)) common(x); if (alone) drop(e.path); } else common(e);
    clean_seen(folder);
}

void clean_models(const std::string& folder) {
    for (auto& e : list(fs_path(folder))) if (!e.folder) {
        std::string n = e.name; std::error_code ec; const uint64_t size = fs::file_size(e.path, ec); if (ec) continue;
        if (n.ends_with(".mkp.part") && older(e.path, kWriting)) drop(e.path);
        else if (n == "size-test" && (!size || size == uint64_t(5) << 30)) drop(e.path);  // versions before this one found out with it whether large files can lie here
        else if (cut(n, ".part") && older(e.path, kLoading) && std::any_of(kQwen4.files.begin(), kQwen4.files.end(), [&](auto& f) { return f.path.ends_with("/" + n); })) drop(e.path);
    }
}
void clean_profile(const std::string& folder) {
    const auto numbered = [](const std::string& n, const char* what, size_t digits) { const std::string w = what; return n.starts_with(w) && n.size() == w.size() + digits && n.find_first_not_of("0123456789abcdef", w.size()) == std::string::npos; };
    for (auto& e : list(fs_path(folder))) if (!e.folder && (numbered(e.name, "part-", 16) || numbered(e.name, "code-", 64)) && older(e.path, kWriting)) drop(e.path);
}

}  // namespace mk::places
