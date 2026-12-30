#include "workshop.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <fstream>
#include <mutex>
#include <thread>

#include "crypt.h"
#include "gateway.h"
#include "hub.h"
#include "places.h"
#include "platform.h"
#include "unicode.h"
#include "unpack.h"

namespace fs = std::filesystem;
namespace mk {
namespace {
const char* const kUse[] = {"free", "ask", "never"}; const char* const kNet[] = {"none", "some", "all"}; const char* const kFolder[] = {"none", "read", "write"};
template <size_t N> int one_of(const char* const (&names)[N], const std::string& s, const char* what) {
    for (size_t i = 0; i < N; i++) if (s == names[i]) return int(i);
    throw std::runtime_error(std::string("仮想PCの設定「") + what + "」がわかりません: " + s);
}
// "name" or "name:port", of a host out in the network: a name with a dot, no address.
bool is_host(const std::string& s) {
    const size_t c = s.find(':'); const std::string name = s.substr(0, c), port = c == std::string::npos ? "443" : s.substr(c + 1);
    if (name.empty() || name.size() > 253 || name.front() == '.' || name.front() == '-' || name.back() == '.' || name.find('.') == std::string::npos || name.find("..") != std::string::npos) return false;
    if (name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789.-") != std::string::npos || name.find_first_not_of("0123456789.", name.rfind('.')) == std::string::npos) return false;
    return !port.empty() && port.size() < 6 && port.find_first_not_of("0123456789") == std::string::npos && std::stoi(port) > 0 && std::stoi(port) < 65536;
}
int within(double v, int least, int most, const char* what) {
    if (!(v >= least && v <= most)) throw std::runtime_error(std::string("仮想PCの設定「") + what + "」は" + std::to_string(least) + "から" + std::to_string(most) + "までです。");
    return int(v);
}
WorkshopRules changed(WorkshopRules r, const Json& to) {
    if (auto* x = to.find("use")) r.use = WorkshopRules::Use(one_of(kUse, x->s, "AIが仮想PCを使う"));
    if (auto* x = to.find("net")) r.net = WorkshopRules::Net(one_of(kNet, x->s, "インターネット"));
    if (auto* x = to.find("hosts")) {
        r.hosts.clear(); if (x->a.size() > 100) throw std::runtime_error("相手は100か所までです。");
        for (auto& h : x->a) { std::string s = h.s; for (char& c : s) if (c >= 'A' && c <= 'Z') c += 32; if (!is_host(s)) throw std::runtime_error("相手は「pypi.org」のような名前で入れてください: " + h.s); if (std::find(r.hosts.begin(), r.hosts.end(), s) == r.hosts.end()) r.hosts.push_back(s); }
    }
    if (auto* x = to.find("at")) r.at = x->s;
    if (auto* x = to.find("folder")) r.folder = WorkshopRules::Folder(one_of(kFolder, x->s, "PCのフォルダ"));
    std::error_code ec; if (r.folder != WorkshopRules::No && (r.at.empty() || !std::filesystem::is_directory(long_path(r.at), ec))) throw std::runtime_error("PCのフォルダが見つかりません: " + r.at);
    if (auto* x = to.find("memory")) r.memory = within(x->n, 128, 1024, "メモリ");
    if (auto* x = to.find("seconds")) r.seconds = within(x->n, 10, 600, "1回の実行時間");
    return r;
}
Json told_of(const WorkshopRules& r) {
    Json h = Json::array(); for (auto& x : r.hosts) h.a.push_back(x);
    return Json::object({{"use", kUse[r.use]}, {"net", kNet[r.net]}, {"hosts", h}, {"folder", kFolder[r.folder]}, {"at", r.at}, {"memory", r.memory}, {"seconds", r.seconds}});
}
WorkshopRules kept() {  // what cannot be read counts as not said
    const auto s = places::settings(); Json j = Json::object(); const auto of = [&](const char* k) { const auto i = s.find(k); return i == s.end() ? std::string() : i->second; };
    WorkshopRules r; const auto take = [&](const char* name, Json v) { try { r = changed(r, Json::object({{name, std::move(v)}})); } catch (const std::exception&) {} };
    if (const auto v = of("pc_use"); !v.empty()) take("use", v);
    Json h = Json::array(); std::string at = of("pc_hosts") + " "; for (size_t i = 0, k; (k = at.find(' ', i)) != std::string::npos; i = k + 1) if (k > i) h.a.push_back(at.substr(i, k - i));
    take("hosts", h); if (const auto v = of("pc_net"); !v.empty()) take("net", v);
    r.at = of("pc_folder_at"); if (const auto v = of("pc_folder"); !v.empty()) take("folder", v);
    if (const auto v = of("pc_memory"); !v.empty()) take("memory", std::atof(v.c_str()));
    if (const auto v = of("pc_seconds"); !v.empty()) take("seconds", std::atof(v.c_str()));
    return r;
}
void keep(const WorkshopRules& r) {
    const WorkshopRules usual; std::string h; for (auto& x : r.hosts) h += (h.empty() ? "" : " ") + x;
    places::change_settings({{"pc_use", r.use == usual.use ? "" : kUse[r.use]}, {"pc_net", r.net == usual.net ? "" : kNet[r.net]}, {"pc_hosts", h}, {"pc_folder", r.folder == usual.folder ? "" : kFolder[r.folder]}, {"pc_folder_at", r.at},
        {"pc_memory", r.memory == usual.memory ? "" : std::to_string(r.memory)}, {"pc_seconds", r.seconds == usual.seconds ? "" : std::to_string(r.seconds)}});
}
}  // namespace

WorkshopTrial kWorkshopTrial;

namespace {
constexpr size_t kOne = 16 << 20, kAll = 64 << 20, kFiles = 2000, kOutput = 1 << 20;
const char kRoot[] = "https://dl-cdn.alpinelinux.org/alpine/v3.25/releases/riscv64/alpine-minirootfs-3.25.1-riscv64.tar.gz", kRootIs[] = "a063c755016f21902d3fee36674737e9dffd2008b610eeefe59221512c93cd72", kStore[] = "dl-cdn.alpinelinux.org";
constexpr uint64_t kRootBytes = 3469762;  // as the hash says
const char kUsual[] = "python3 py3-pytest quickjs tcc musl-dev sqlite make";
constexpr int kRecipe = 2;  // how a disk is made, below. disk.txt says by which one its disk was. since: from when on a part is as it is now
struct Known { const char *id, *title, *about, *names; uint64_t bytes; int since = 1; } const kParts[] = {
    {"cpp", "C++", "g++ でC++のプログラムを作って動かします。", "g++", 250000000}, {"node", "Node.js", "JavaScriptのプログラムを、ブラウザの外で動かします。", "nodejs npm", 90000000},
    {"science", "計算とグラフ", "Pythonの numpy、matplotlib、scipy、sympy です。グラフの文字は日本語も使えます。", "py3-numpy py3-matplotlib py3-scipy py3-sympy font-ipaex", 300000000, 2},
    {"data", "表とデータ", "Pythonの pandas、openpyxl(Excel)、Pillow(画像)、requests、BeautifulSoup です。", "py3-pandas py3-openpyxl py3-pillow py3-requests py3-beautifulsoup4 py3-lxml", 200000000}, {"git", "git", "変更の記録を扱います。", "git", 20000000}};
// Runs in the PC as root, in a root folder that lies in memory: puts the programs $PARTS there and writes all of it to the last disk. Not compressed,
// as unpacking would take the slow processor longer than reading does.
const char kDiskScript[] = R"sh(set -e
echo 'nameserver 127.0.0.1' > /etc/resolv.conf
printf 'http://dl-cdn.alpinelinux.org/alpine/v3.25/%s\n' main community > /etc/apk/repositories
apk add --no-cache --no-progress $PARTS
echo 'int main(int, char **, char **); int _runmain(int c, char **v, char **e) { return main(c, v, e); }' > /tmp/r.c
tcc -c /tmp/r.c -o /usr/lib/tcc/runmain.o  # for tcc -run; the package forgets it
# What people and models type out of habit. An addition that brings the real one has done so by now, and then it stays that.
habit() { for n in $1; do if ! command -v $n > /dev/null; then { echo '#!/bin/sh'; echo "$2"; } > /usr/local/bin/$n; chmod 755 /usr/local/bin/$n; fi; done; }
habit 'gcc cc' 'case " $*" in *" -fsanitize"*) echo "gcc: this is tcc, which checks nothing with -fsanitize" >&2;; esac; exec tcc "$@"'
habit ar 'exec tcc -ar "$@"'
habit 'g++ c++' 'echo "$(basename "$0"): there is no C++ here, only C (tcc). The user can add C++ in the settings." >&2; exit 127'
habit python 'exec python3 "$@"'
habit 'pip pip3 apt apt-get' 'echo "$(basename "$0"): nothing can be installed from here. There are Python with its standard library and pytest, QuickJS, C (tcc), SQLite and make. The user can add C++, Node.js, NumPy with Matplotlib, SciPy and SymPy, pandas with openpyxl, Pillow, Requests and Beautiful Soup, and Git in the settings." >&2; exit 1'
habit node 'case "$1" in -e|--eval|-p) o=-e; [ "$1" = -p ] && set -- -e "console.log($2)";; -*|"") echo "node: not here. A plain script runs with QuickJS: node FILE. The user can add Node.js in the settings." >&2; exit 127;; esac
if [ "$o" ]; then shift; qjs --std -I /usr/local/lib/node.js -e "$@"; else qjs --std -I /usr/local/lib/node.js "$@"; fi; r=$?
[ $r = 0 ] || echo "node: this ran with QuickJS, which has none of the modules of Node.js. The user can add Node.js in the settings." >&2; exit $r'
cat > /usr/local/lib/node.js <<'END'
globalThis.setTimeout = (f, ms, ...a) => os.setTimeout(() => f(...a), ms || 0); globalThis.clearTimeout = t => t && os.clearTimeout(t);
console.info = console.debug = console.log;
console.error = console.warn = (...a) => { std.out.flush(); std.err.puts(a.map(x => typeof x === "string" ? x : x instanceof Error ? String(x) + "\n" + x.stack : JSON.stringify(x) ?? String(x)).join(" ") + "\n"); std.err.flush(); };
globalThis.process = { argv: ["node", ...scriptArgs], env: std.getenviron(), platform: "linux", exit: c => std.exit(c ?? 0), cwd: () => os.getcwd()[0], stdout: { write: s => { std.out.puts(s); return true; } }, stderr: { write: s => { std.err.puts(s); return true; } } };
globalThis.require = m => { throw new Error("no module " + m + ": this is QuickJS, not Node.js. Files: std.loadFile(name), std.open(name, mode)"); };
END
cat > /tmp/charts.py <<'END'  # charts: a font with Japanese comes after whichever a program asks for; and no search for fonts at each start, which takes long
import glob, importlib.util, os, py_compile, shutil
if importlib.util.find_spec("matplotlib"):
    os.environ["MPLCONFIGDIR"] = "/tmp/charts"; os.mkdir("/tmp/charts")
    import matplotlib.font_manager as fonts
    at = os.path.dirname(fonts.__file__); shutil.copy(glob.glob("/tmp/charts/fontlist-*.json")[0], at + "/fontlist.json"); text = open(fonts.__file__).read()
    for old, new in (("\nfontManager = _load_fontmanager()\n", "\nfontManager = json_load(os.path.join(os.path.dirname(__file__), 'fontlist.json'))\n"),
                     ("\n        return fpaths\n", "\n        if fontext == 'ttf' and (last := self.findfont('IPAexGothic')) not in fpaths: fpaths.append(last)\n        return fpaths\n")):
        assert text.count(old) == 1, old; text = text.replace(old, new)
    more = os.path.dirname(at) + "/japanize_matplotlib.py"; open(fonts.__file__, "w").write(text); open(more, "w").write("def japanize(): pass  # nothing to do: charts show Japanese as they are\n")
    for f in fonts.__file__, more: py_compile.compile(f, doraise=True)
END
python3 /tmp/charts.py
addgroup -g 1000 user; adduser -D -H -u 1000 -G user -h /home/user user
apk add -q --no-cache --no-progress -p /tmp/tools --initdb --keys-dir /etc/apk/keys --repositories-file /etc/apk/repositories squashfs-tools
LD_LIBRARY_PATH=/tmp/tools/usr/lib:/tmp/tools/lib /tmp/tools/usr/bin/mksquashfs / /dev/vda -noappend -one-file-system -noI -noD -noF -noX -no-progress -quiet -mem 96M
sync; du -sxk / | cut -f1
)sh";
struct Stop {};  // the program ends, or the person has changed their mind

void put_file(const std::string& path, std::string_view data) {
    std::ofstream f(long_path(path), std::ios::binary | std::ios::trunc); f.write(data.data(), std::streamsize(data.size())); f.close(); if (!f) throw std::runtime_error("書き込めませんでした。ディスクの空きを確かめてください: " + path);
}
// A virus scanner that looks at a file just written holds this up for a moment.
void set_size(const std::string& path, uint64_t n) {
    for (int i = 0;; i++) { std::error_code no; fs::resize_file(long_path(path), n, no); if (!no) return; if (i == 250) throw std::runtime_error("ディスクの空きを確かめてください: " + path); std::this_thread::sleep_for(std::chrono::milliseconds(20)); }
}
std::string get_file(const std::string& path) { std::ifstream f(long_path(path), std::ios::binary); return {std::istreambuf_iterator<char>(f), {}}; }
// A path of the guest that is good as one below a folder here, too, also in Windows, where some names are no files.
bool good_path(const std::string& p) {
    if (p.empty() || p.size() > 1000) return false;
    for (size_t i = 0, e; i <= p.size(); i = e + 1) {
        e = std::min(p.find('/', i), p.size()); const std::string x = p.substr(i, e - i); if (x.empty() || x == "." || x == ".." || x.size() > 255) return false;
#ifdef _WIN32
        if (x.back() == '.' || x.back() == ' ' || std::any_of(x.begin(), x.end(), [](unsigned char c) { return c < 32 || std::strchr("\\:*?\"<>|", c); })) return false;
        std::string n = x.substr(0, x.find('.')); while (!n.empty() && n.back() == ' ') n.pop_back(); for (char& c : n) if (c >= 'a' && c <= 'z') c -= 32;
        if (n == "CON" || n == "PRN" || n == "AUX" || n == "NUL" || n == "CONIN$" || n == "CONOUT$" || (n.size() >= 4 && (n.starts_with("COM") || n.starts_with("LPT")) && n.size() <= 5)) return false;
#endif
    }
    return p.find('\0') == std::string::npos;
}
bool plain_folder(const fs::path& p) { std::error_code no; const auto s = fs::symlink_status(p, no); return !no && fs::is_directory(s); }
bool read_whole(const fs::path& p, uint64_t n, std::string& to) { std::ifstream f(p, std::ios::binary); to.assign(std::istreambuf_iterator<char>(f), {}); return f.is_open() && !f.bad() && to.size() == n; }
std::vector<Workshop::File> folder_files(const std::string& at, int& unread) {  // no links: they could lead out of it; and nothing that cannot be read: it would look empty
    std::vector<Workshop::File> r; size_t sum = 0; const fs::path root = long_path(at);
    const std::function<void(const fs::path&, const std::string&, int)> walk = [&](const fs::path& p, const std::string& name, int deep) {
        std::error_code bad; fs::directory_iterator i(p, bad); unread += bool(bad); if (bad && name.empty()) throw std::runtime_error("PCのフォルダを読めません: " + at);
        for (; !bad && i != fs::directory_iterator(); i.increment(bad)) {
            const auto& e = *i; const std::string is = name + utf8(e.path().filename()); std::error_code no; const auto s = e.symlink_status(no); if (no || !good_path(is)) { unread++; continue; }
            if (fs::is_directory(s)) { if (deep < 32) walk(e.path(), is + "/", deep + 1); continue; }
            if (!fs::is_regular_file(s)) continue;
            if (in_cloud(e.path())) { unread++; continue; }
            const uint64_t n = e.file_size(no); if (no) { unread++; continue; }
            if (n > kOne || (sum += n) > kAll || r.size() >= kFiles) throw std::runtime_error("選んだフォルダが大きすぎます。1つ16MB、合わせて64MB、2,000個までです。");
            if (std::string data; read_whole(e.path(), n, data)) r.push_back({is, std::move(data)}); else unread++;
        }
    };
    walk(root, "", 0); return r;
}
// theirs: what the PC was given. A file that is there is replaced only if it still is that: else its owner has changed it meanwhile, or the PC never saw it,
// and what the PC made of it goes beside it. The name that it got, or nothing.
std::string put_in_folder(const std::string& at, const Workshop::File& f, const std::vector<Workshop::File>& theirs) {
    if (!good_path(f.path)) return {};
    fs::path p = long_path(at); std::error_code no;
    for (size_t i = 0, e; (e = f.path.find('/', i)) != std::string::npos; i = e + 1) { p /= fs_path(f.path.substr(i, e - i)); if (fs::symlink_status(p, no).type() == fs::file_type::not_found) fs::create_directory(p, no); if (!plain_folder(p)) return {}; }
    p /= fs_path(f.path.substr(f.path.rfind('/') + 1)); const auto s = fs::symlink_status(p, no); const bool there = s.type() != fs::file_type::not_found;
    if (there && !fs::is_regular_file(s)) return {};
    std::string name = f.path; if (there) {
        const auto had = std::find_if(theirs.begin(), theirs.end(), [&](auto& x) { return x.path == f.path; }); std::string now;
        if (had == theirs.end() || in_cloud(p) || !read_whole(p, had->data.size(), now) || now != had->data) {
            const std::string own = utf8(p.filename()); const size_t dot = std::min(own.rfind('.'), own.size()), at_dot = dot ? dot : own.size(); fs::path q; int n = 1;
            do { const std::string x = own.substr(0, at_dot) + " (仮想PC" + (n > 1 ? " " + std::to_string(n) : "") + ")" + own.substr(at_dot); q = p.parent_path() / fs_path(x); name = f.path.substr(0, f.path.size() - own.size()) + x; } while (fs::symlink_status(q, no).type() != fs::file_type::not_found && ++n < 100);
            if (n == 100) return {}; p = q;
        }
    }
    char b[8]; random_bytes(b, sizeof b); const fs::path part = p.parent_path() / (".modelkaizo-" + hex(reinterpret_cast<const uint8_t*>(b), sizeof b));  // a name that no file of theirs has
    try { put_file(utf8(part), f.data); if (there) fs::permissions(part, s.permissions(), no); replace_file(utf8(part), utf8(p)); return name; } catch (const std::exception&) { fs::remove(part, no); return {}; }  // another program has it open, or it is not to be written to
}

// The program that is the PC, and the frames that go to it and come from it; what they are says engine/machine/guest.c.
class Machine {
public:
    struct Frame { char kind = 0; std::string body; };
    Machine(const std::vector<std::string>& call, uint64_t memory) : p_(call[0], {call.begin() + 1, call.end()}, memory), out_(std::make_shared<Out>()) {
        reader_ = std::thread([this] {
            std::string b(1 << 16, 0), all;
            for (size_t n, at = 0; (n = p_.read(b.data(), b.size())); all.erase(0, at), at = 0) for (all.append(b, 0, n); all.size() - at >= 5;) {
                uint32_t size = 0; for (int i = 4; i; i--) size = size << 8 | (unsigned char)all[at + size_t(i)];
                if (size > kOne + 8192) { p_.stop(); at = all.size(); break; }
                if (all.size() - at < 5 + size_t(size)) break;
                std::unique_lock l(m_); news_.wait(l, [&] { return waiting_ < (8u << 20) || leave_; }); if (!leave_) { in_.push_back({all[at], all.substr(at + 5, size)}); waiting_ += size; news_.notify_all(); } at += 5 + size;
            }
            std::lock_guard l(m_); gone_ = true; news_.notify_all();
        });
        writer_ = std::thread([this] {
            for (;;) { std::string b; { std::unique_lock l(out_->m); out_->news.wait(l, [&] { return out_->over || !out_->all.empty(); }); if (out_->all.empty()) return; b = std::move(out_->all.front()); out_->all.pop_front(); } if (!p_.write(b.data(), b.size())) return; }
        });
    }
    ~Machine() { { std::lock_guard l(m_); leave_ = true; news_.notify_all(); } p_.stop(); { std::lock_guard l(out_->m); out_->over = true; out_->all.clear(); out_->news.notify_all(); } reader_.join(); writer_.join(); }
    void send(char kind, std::string body = {}) { out_->put(kind, std::move(body)); }
    Gateway::Send sender() { return [o = out_](char kind, std::string body) { o->put(kind, std::move(body)); }; }  // good for longer than this
    enum Came { Something, Nothing, Gone };
    Came next(Frame& f, double seconds) {
        std::unique_lock l(m_); if (!news_.wait_for(l, std::chrono::duration<double>(std::max(0.0, seconds)), [&] { return gone_ || !in_.empty(); })) return Nothing;
        if (in_.empty()) return Gone;
        f = std::move(in_.front()); in_.pop_front(); waiting_ -= f.body.size(); news_.notify_all(); return Something;
    }
    int ended() { return p_.code(); }
private:
    struct Out {
        std::mutex m; std::condition_variable news; std::deque<std::string> all; bool over = false;
        void put(char kind, std::string body) { const uint32_t n = uint32_t(body.size()); const char h[5] = {kind, char(n), char(n >> 8), char(n >> 16), char(n >> 24)}; body.insert(0, h, 5); std::lock_guard l(m); if (!over) all.push_back(std::move(body)); news.notify_all(); }
    };
    Piped p_; std::shared_ptr<Out> out_; std::mutex m_; std::condition_variable news_; std::deque<Frame> in_; size_t waiting_ = 0; bool gone_ = false, leave_ = false; std::thread reader_, writer_;
};
std::string run_frame(double seconds, int memory, int rows, int columns, bool root, bool net, const std::string& ports, const std::string& command) {
    const long long ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    return std::to_string(int(seconds)) + " " + std::to_string(memory) + " " + std::to_string(ms) + " " + std::to_string(rows) + " " + std::to_string(columns) + (root ? " 1" : " 0") + (net ? " 1" : " 0") + ports + "\n" + command;
}
std::string chance() { std::string b(64, 0); random_bytes(b.data(), b.size()); return b; }
}  // namespace

struct Workshop::Inside {
    std::string at; std::function<void(uint64_t)> lend;
    mutable std::mutex m; State s;                       // m: for all of this line and the next, never held for long
    std::string typed; bool typing = false, ended = false; int rows = 0, columns = 0; Machine* now = nullptr; double used = 0;
    std::mutex one; std::unique_ptr<Machine> machine; int has = 0;  // one: whoever uses the machine. has: its MB
    std::thread making, resting; std::condition_variable news; std::atomic<bool> leave{false}, drop{false}; std::atomic<int> resets{0};  // drop: what is being made is no longer wanted

    std::string disk() const { return at + "/disk.img"; }
    std::vector<std::string> parts() const { std::vector<std::string> r; std::ifstream f(long_path(at + "/disk.txt")); for (std::string l; std::getline(f, l);) if (std::any_of(std::begin(kParts), std::end(kParts), [&](auto& k) { return l == k.id; })) r.push_back(l); return r; }
    void look() {  // m is held
        const auto p = parts(); std::error_code no; const auto n = fs::file_size(long_path(disk()), no); s.is = no ? "none" : "ready"; s.what.clear(); s.disk = 0; s.parts.clear(); s.old = false;
        int by = 1; { std::ifstream f(long_path(at + "/disk.txt")); for (std::string l; std::getline(f, l);) std::sscanf(l.c_str(), "recipe %d", &by); }
        for (auto& k : kParts) s.parts.push_back({k.id, k.title, k.about, k.bytes, !no && std::find(p.begin(), p.end(), k.id) != p.end()}), s.old |= s.parts.back().there && by < k.since;
        if (!no) { s.disk = n; for (auto& e : fs::directory_iterator(long_path(at), no)) if (e.path() != long_path(disk())) s.disk += disk_bytes(utf8(e.path())); }
    }
    std::vector<std::string> call(int mb, const std::vector<std::string>& more) const {
        std::vector<std::string> c = kWorkshopTrial.machine; if (c.empty()) c = {program_file(), "machine"};
        for (auto& x : std::vector<std::string>{"--memory", std::to_string(mb), "--append", "console=hvc0 quiet panic=-1"}) c.push_back(x); c.insert(c.end(), more.begin(), more.end()); return c;
    }
    // The state that a PC has right after it came up, with nothing of anybody in it. Good only for the same program, disk and memory.
    std::string state_file(int mb) const {
        std::string s = std::to_string(mb); std::error_code no; for (const std::string& f : {program_file(), disk()}) s += " " + std::to_string(fs::file_size(long_path(f), no)) + " " + std::to_string(fs::last_write_time(long_path(f), no).time_since_epoch().count());
        Sha256 h; h.add(s.data(), s.size()); const Hash is = h.done(); return at + "/state-" + hex(is.data(), 8);
    }
    std::string kernel() const {  // it is a part of this program, but the PC reads files
        const std::string f = at + "/kernel"; std::error_code no; if (!kKernel.size) { if (fs::exists(long_path(f), no)) return f; throw std::runtime_error("この版のプログラムには、仮想PCの部品が入っていません。"); }
        if (fs::file_size(long_path(f), no) != kKernel.size || no || get_file(f) != std::string_view(reinterpret_cast<const char*>(kKernel.data), kKernel.size)) { put_file(f + ".new", {reinterpret_cast<const char*>(kKernel.data), kKernel.size}); replace_file(f + ".new", f); }
        return f;
    }
    // For runs. From a kept state a PC answers within 0.1 s; one that has not after 3 s never will, or this computer is very busy: then once more, with 10 s.
    std::unique_ptr<Machine> begin(int mb) {
        const std::string state = state_file(mb), part = at + "/state.new"; std::error_code no;
        const auto kept = [&]() -> std::unique_ptr<Machine> {
            for (double seconds : {3.0, 10.0}) if (fs::exists(long_path(state), no)) try { return begin(mb, {"--from", state, "--disk", disk()}, seconds); } catch (const Stop&) { throw; } catch (const std::exception&) {}
            fs::remove(long_path(state), no); return nullptr;
        };
        if (auto r = kept()) return r;
        for (auto& e : fs::directory_iterator(long_path(at), no)) if (utf8(e.path().filename()).starts_with("state-")) fs::remove(e.path(), no);
        auto r = begin(mb, {"--kernel", kernel(), "--disk", disk(), "--save", part}); Machine::Frame f; bool quiet = false, gone = false;
        // It says H when it is up, and again to our N. Kept before all of that is through, the state would begin with the end of a frame, and nobody would understand it any more.
        for (const double until = now_s() + 30; !gone && now_s() < until;) {
            if (leave || drop) throw Stop{}; const auto c = r->next(f, 0.1); gone = c == Machine::Gone;
            if (c == Machine::Something && f.kind == 'H' && !quiet) { quiet = true; r->send('S'); }  // it ends once that is written
        }
        const bool good = quiet && gone && !r->ended(); r.reset();
        if (good) try { replace_file(part, state); if ((r = kept())) return r; } catch (const Stop&) { throw; } catch (const std::exception&) {}
        fs::remove(long_path(part), no); return begin(mb, {"--kernel", kernel(), "--disk", disk()});  // without one, then
    }
    std::unique_ptr<Machine> begin(int mb, const std::vector<std::string>& more, double seconds = 60) {  // up and ready, or an error
        if (lend) lend((uint64_t(mb) + 64) << 20);
        try {
            auto r = std::make_unique<Machine>(call(mb, more), kWorkshopTrial.machine.empty() ? (uint64_t(mb) * 2 + 512) << 20 : 0); Machine::Frame f; r->send('N', chance());  // which it answers, too, if it starts from a kept state
            for (const double until = now_s() + seconds; now_s() < until;) {
                const auto c = r->next(f, 0.1); if (leave || drop) throw Stop{};
                if (c == Machine::Something && f.kind == 'H') return r;
                if (c == Machine::Gone) break;
            }
            throw std::runtime_error("仮想PCが起動しませんでした。");
        } catch (...) { if (lend) lend(0); throw; }
    }
    void end() { machine.reset(); has = 0; if (lend) lend(0); }  // one is held
    void clear() {  // all of it. one is held
        std::error_code no;
        for (auto& e : fs::directory_iterator(long_path(at), no)) { const std::string n = utf8(e.path().filename()); if (n == "disk.img" || n == "disk.txt" || n == "disk.new" || n == "kernel" || n == "kernel.new" || n == "state.new" || n == "root.part" || n.starts_with("state-")) fs::remove(e.path(), no); }
        fs::remove(long_path(at), no);
    }
    void make(std::vector<std::string> want);
};

// one and nothing else is held. Loads the beginning, has the PC make its own disk from it, and puts that in the place of the one before.
void Workshop::Inside::make(std::vector<std::string> want) {
    const auto tell = [&](const std::string& what, double done) { std::lock_guard l(m); if (drop) throw Stop{}; s.what = what; s.done = done; };
    std::error_code no; fs::create_directories(long_path(at), no); const std::string out = at + "/disk.new"; struct Away { std::string a; ~Away() { std::error_code e; fs::remove(long_path(a), e); } } away{out};
    if (room(at) < (want.empty() ? 400u : 1800u) * 1000000ull) throw std::runtime_error(std::string("ディスクの空きが足りません。") + (want.empty() ? "400MB" : "1.8GB") + "ほど必要です。");
    tell("はじめの部分を読み込んでいます", 0.02);
    { std::string z(kRootBytes, 0); WebFile f; f.url = kRoot; f.size = kRootBytes; f.read(z.data(), z.size(), 0, at + "/root.part", [&](uint64_t, bool) { if (leave || drop) throw Stop{}; }); Sha256 h; h.add(z.data(), z.size()); const Hash is = h.done(); if (hex(is.data(), is.size()) != kRootIs) throw std::runtime_error("読み込んだファイルが、決められたものと違います。時間をおいて、もう一度お試しください。"); put_file(out, expand(z)); }  // the PC takes it from its disk into its memory, and writes the new one over it
    set_size(out, uint64_t(want.empty() ? 300 : 1024) << 20);  // Windows takes this room at once
    std::string names = kUsual; for (auto& w : want) for (auto& k : kParts) if (w == k.id) names += std::string(" ") + k.names;
    tell("仮想PCを起動しています", 0.05); end(); const int mb = want.empty() ? 768 : 1536; auto pc = begin(mb, {"--kernel", kernel(), "--out", out}); const struct Back { std::function<void(uint64_t)>& f; ~Back() { if (f) f(0); } } back{lend};
    WorkshopRules only; only.net = WorkshopRules::Some; only.hosts = {kStore}; Gateway net(only, pc->sender());
    pc->send('N', chance()); pc->send('R', run_frame(3000, 0, 0, 0, true, true, "", "PARTS='" + names + "'\n" + kDiskScript)); pc->send('C');
    std::string log; Machine::Frame f;
    for (const double until = now_s() + 3100;;) {
        const auto c = pc->next(f, 0.2); if (leave || drop) throw Stop{};
        if (c == Machine::Gone || now_s() > until) throw std::runtime_error("仮想PCが途中で止まりました。もう一度お試しください。");
        if (c == Machine::Nothing || net.take(f.kind, f.body)) continue;
        if (f.kind == 'O' || f.kind == 'E') {
            log += f.body; if (log.size() > 100000) log.erase(0, 50000);
            int i = 0, n = 0; if (const size_t p = log.rfind("\n("); p != std::string::npos && std::sscanf(log.c_str() + p, "\n(%d/%d)", &i, &n) == 2 && n > 0) { const bool done = log.find("\nOK: ", p) != std::string::npos; tell(done ? "ディスクに書いています" : "プログラムを入れています (" + std::to_string(i) + "/" + std::to_string(n) + ")", done ? 0.85 : 0.1 + 0.7 * i / n); }
        }
        if (f.kind == 'D') { if (f.body.rfind("0 ", 0)) { std::fprintf(stderr, "%s\n", log.c_str()); throw std::runtime_error("プログラムを入れられませんでした。インターネットのつながりを確かめて、もう一度お試しください。"); } break; }
    }
    pc.reset(); uint8_t h[48]; { mk::File d; d.open(out); d.read_at(h, sizeof h, 0); } uint64_t n = 0; for (int i = 8; i--;) n = n << 8 | h[40 + i];
    if (std::memcmp(h, "hsqs", 4) || n < 1000000 || n > uint64_t(1) << 30) throw std::runtime_error("仮想PCのディスクができませんでした。もう一度お試しください。");
    set_size(out, align_up(n, kPage)); std::string l = "recipe " + std::to_string(kRecipe) + "\n"; for (auto& w : want) l += w + "\n";
    for (auto& e : fs::directory_iterator(long_path(at), no)) if (utf8(e.path().filename()).starts_with("state-")) fs::remove(e.path(), no);
    put_file(at + "/disk.txt", l); replace_file(out, disk());
}

Workshop::Workshop(std::string folder, std::function<void(uint64_t)> lend) : in_(std::make_unique<Inside>()) {
    auto& i = *in_; i.at = std::move(folder); i.lend = std::move(lend); i.s.rules = kept(); i.look();
    i.resting = std::thread([&i] {  // a PC that nobody has used for two minutes gives its RAM back
        for (std::unique_lock l(i.m); !i.leave;) { i.news.wait_for(l, std::chrono::seconds(5)); const bool old = i.used > 0 && now_s() - i.used > 120; l.unlock(); if (old) if (std::unique_lock o(i.one, std::try_to_lock); o) { i.end(); std::lock_guard k(i.m); i.used = 0; } l.lock(); }
    });
}
Workshop::~Workshop() { { std::lock_guard l(in_->m); in_->leave = true; in_->news.notify_all(); } if (in_->making.joinable()) in_->making.join(); in_->resting.join(); }
Workshop::State Workshop::state() const { std::lock_guard l(in_->m); return in_->s; }
Json Workshop::told() const {
    const State s = state(); Json p = Json::array(); for (auto& x : s.parts) p.a.push_back(Json::object({{"id", x.id}, {"title", x.title}, {"about", x.about}, {"bytes", double(x.bytes)}, {"there", x.there}}));
    return Json::object({{"is", s.is}, {"what", s.what}, {"done", s.done}, {"disk", double(s.disk)}, {"old", s.old}, {"parts", p}, {"rules", told_of(s.rules)}});
}
void Workshop::change(const Json& rules) { std::lock_guard l(in_->m); const auto r = changed(in_->s.rules, rules); keep(r); in_->s.rules = r; }
void Workshop::make(const std::string& part) {
    auto& i = *in_; std::lock_guard l(i.m); if (i.s.is == "making") return;
    if (!part.empty() && std::none_of(std::begin(kParts), std::end(kParts), [&](auto& k) { return part == k.id; })) throw std::runtime_error("この追加はありません: " + part);
    if (i.making.joinable()) i.making.join();
    i.s.is = "making"; i.s.what = "仮想PCを用意しています"; i.s.done = 0; auto want = i.parts(); if (!part.empty() && std::find(want.begin(), want.end(), part) == want.end()) want.push_back(part);
    i.making = std::thread([&i, want] {
        std::string why; {
            std::unique_lock one(i.one, std::defer_lock); while (!i.leave && !i.drop && !one.try_lock()) std::this_thread::sleep_for(std::chrono::milliseconds(10));
            try { if (one) i.make(want); } catch (const Stop&) {} catch (const std::exception& e) { why = for_guests(e); }
            if (std::error_code no; one && i.drop) { why.clear(); fs::remove(long_path(i.at + "/root.part"), no); if (!fs::exists(long_path(i.disk()), no)) i.clear(); }
        }
        std::lock_guard k(i.m); i.drop = false; i.look(); i.s.done = why.empty() ? 1 : 0; if (!why.empty()) { if (i.s.is == "none") i.s.is = "broken"; i.s.what = why; }
    });
}
void Workshop::quit() { auto& i = *in_; std::lock_guard l(i.m); if (i.s.is == "making") i.drop = true, i.s.what = "やめています"; }
void Workshop::reset() { in_->resets++; std::lock_guard one(in_->one); in_->end(); }
void Workshop::remove() {
    auto& i = *in_; { std::lock_guard l(i.m); if (i.s.is == "making") throw std::runtime_error("用意が終わるまでお待ちください。"); } reset(); std::lock_guard one(i.one); i.clear(); std::lock_guard l(i.m); i.look(); if (i.s.is != "none") throw std::runtime_error("仮想PCを消せませんでした。ほかのプログラムがファイルを開いていないか、確かめてください。");
}
void Workshop::rest() { if (std::unique_lock one(in_->one, std::try_to_lock); one) in_->end(); }
void Workshop::type(std::string_view t) { auto& i = *in_; std::lock_guard l(i.m); if (i.now) i.now->send('I', std::string(t)); else if (i.typing) i.typed += t; }
void Workshop::end_input() { auto& i = *in_; std::lock_guard l(i.m); if (i.now) i.now->send('C'); else if (i.typing) i.ended = true; }
void Workshop::resize(int r, int c) { auto& i = *in_; std::lock_guard l(i.m); if (i.now) i.now->send('T', std::to_string(r) + " " + std::to_string(c)); else if (i.typing) { i.rows = r; i.columns = c; } }

Workshop::Outcome Workshop::run(const Job& job, const Live& live, const std::atomic<bool>& stop) {
    auto& i = *in_; Outcome r; const auto refuse = [&](const std::string& why) { r.why = why; return r; };
    std::unique_lock one(i.one, std::defer_lock); while (!one.try_lock()) { if (stop) { r.stopped = true; return refuse("始まる前に止めました。"); } std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
    WorkshopRules rules; {
        std::lock_guard l(i.m); if (i.s.is != "ready") return refuse(i.s.is == "making" ? "仮想PCを用意しているところです。" : "仮想PCはまだ用意されていません。");
        i.s.is = "running"; i.typing = true; rules = i.s.rules;
    }
    if (job.far) rules.folder = WorkshopRules::No, rules.net = WorkshopRules::None;  // whatever the PC then says
    if (job.apart) rules.net = WorkshopRules::None;
    struct Over { Inside& i; ~Over() { std::lock_guard l(i.m); if (i.s.is == "running") i.s.is = "ready"; i.now = nullptr; i.typing = i.ended = false; i.typed.clear(); i.rows = i.columns = 0; i.used = now_s(); } } over{i};
    const bool folder = rules.folder != WorkshopRules::No, net = rules.net != WorkshopRules::None; const int resets = i.resets;
    try {
        size_t sum = 0; if (job.files.size() > kFiles) return refuse("ファイルが多すぎます。2,000個までです。");
        for (auto& f : job.files) { if (!good_path(f.path)) return refuse("この名前のファイルは使えません: " + f.path); if (f.data.size() > kOne || (sum += f.data.size()) > kAll) return refuse("ファイルが大きすぎます。1つ16MB、合わせて64MBまでです。"); }
        if (job.command.size() + job.input.size() > (3u << 20) || job.command.find('\0') != std::string::npos) return refuse("コマンドか入力が長すぎます。");
        int unread = 0; const std::vector<File> theirs = folder ? folder_files(rules.at, unread) : std::vector<File>();
        if (i.machine && i.has != rules.memory) i.end();
        if (!i.machine) { i.machine = i.begin(rules.memory); i.has = rules.memory; }
        Machine& pc = *i.machine; Gateway way(rules, pc.sender()); pc.send('N', chance());
        for (auto& f : job.files) pc.send('F', "/work/" + f.path + '\0' + f.data);
        for (auto& f : theirs) pc.send(rules.folder == WorkshopRules::Write ? 'F' : 'f', "/folder/" + f.path + '\0' + f.data);
        const double seconds = job.seconds > 0 ? std::min(job.seconds, rules.seconds) : rules.seconds; const bool screen = job.rows > 0 && job.columns > 0;
        {
            std::lock_guard l(i.m); const int rows = screen && i.rows > 0 ? i.rows : job.rows, columns = screen && i.columns > 0 ? i.columns : job.columns;
            pc.send('R', run_frame(seconds, rules.memory - 48, screen ? rows : 0, screen ? columns : 0, false, net, ports_of(rules), job.command));
            if (!job.input.empty()) pc.send('I', job.input);
            if (!i.typed.empty()) pc.send('I', i.typed);
            if (i.ended || (!job.open && !screen)) pc.send('C');
            i.now = &pc;
        }
        const double from = now_s(); double killed = 0; size_t came = 0; Machine::Frame f; std::vector<File> back; bool left = false;
        for (;;) {
            const auto c = pc.next(f, 0.02);
            if ((stop || resets != i.resets || i.leave) && !killed) { killed = now_s(); r.stopped = true; pc.send('K'); }
            if (c == Machine::Gone || (killed && now_s() - killed > 5) || now_s() - from > seconds + 20) {  // it does not answer any more: then it goes, and the next run gets a new one
                { std::lock_guard l(i.m); i.now = nullptr; } i.end(); r.code = 137; r.late = !r.stopped && c != Machine::Gone; r.seconds = now_s() - from; if (!r.stopped && !r.late) r.err += "\n仮想PCが止まりました。\n"; return r;
            }
            if (c == Machine::Nothing || way.take(f.kind, f.body)) continue;
            if (f.kind == 'O' || f.kind == 'E') {
                const size_t n = std::min(f.body.size(), kOutput - came); came += n; if (n < f.body.size()) r.cut = true;
                if (n) { (f.kind == 'O' ? r.out : r.err).append(f.body, 0, n); if (live) live(f.kind == 'E', std::string_view(f.body).substr(0, n)); }
            } else if (f.kind == 'M') {
                const size_t z = f.body.find('\0'); if (z == std::string::npos) continue;
                std::string path = f.body.substr(0, z); f.body.erase(0, z + 1);
                if (path.starts_with("/work/") && good_path(path = path.substr(6))) r.made.push_back({path, std::move(f.body)}); else if (path.starts_with("/folder/")) back.push_back({path.substr(8), std::move(f.body)}); else r.cut = true;
            } else if (f.kind == 'G') { if (f.body.starts_with("/work/")) r.gone.push_back(f.body.substr(6)); else left = true; }
            else if (f.kind == 'D') {
                int code = -1, late = 0, cut = 0, starved = 0; long long ms = 0; std::sscanf(f.body.c_str(), "%d %d %d %d %lld", &code, &late, &cut, &starved, &ms);
                r.code = code; r.late = late && !r.stopped; r.cut = r.cut || cut; r.seconds = double(ms) / 1000; if (starved) r.err += "\nメモリが足りず、止められました。「設定」の「仮想PC」で増やせます(いまは" + std::to_string(rules.memory) + "MB)。\n"; break;
            }
        }
        { std::lock_guard l(i.m); i.now = nullptr; }
        if (rules.folder == WorkshopRules::Write) for (auto& b : back) {
            const std::string to = put_in_folder(rules.at, b, theirs);
            if (to.empty()) r.err += "\nフォルダに書けませんでした: " + b.path + "\n"; else if (to != b.path) r.err += "\nフォルダの「" + b.path + "」は、その間に変わったか、仮想PCから読めないファイルなので、そのままにしました。新しいものは「" + to + "」にあります。\n";
        } else if (!back.empty()) r.err += "\n/folder に書いたものは、PCのフォルダには入っていません。\n";
        if (unread) r.err += "\nPCのフォルダのうち" + std::to_string(unread) + "件は、読めないので仮想PCにはありません。\n";
        if (left && rules.folder == WorkshopRules::Write) r.err += "\nPCのフォルダにあるファイルは、消さずに残しました。\n";
        return r;
    } catch (const Stop&) { return refuse("始まる前に止めました。"); } catch (const std::exception& e) { { std::lock_guard l(i.m); i.now = nullptr; } i.end(); r.code = -1; return refuse(for_guests(e)); }
}

}  // namespace mk
