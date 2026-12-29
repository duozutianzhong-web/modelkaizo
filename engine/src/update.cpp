#include "update.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <stdexcept>
#include <thread>

#include "crypt.h"
#include "door.h"
#include "places.h"
#include "platform.h"
#include "server.h"
#include "start.h"
#include "unpack.h"

namespace fs = std::filesystem;
namespace mk::update {
namespace {
#ifdef MK_UPDATE_TRIAL
// Only in the program for tests, which is never published: its version, where it looks for others, what is wrong with it, and after which
// step the power fails. tests/start/update.py writes that into the file of the program.
volatile const char trial_[256] = "MK-TRIAL|version=1.0.0|from=http://127.0.0.1:1|";
std::string trial(const std::string& key) {
    std::string all; for (size_t i = 0; trial_[i]; i++) all += trial_[i];
    const size_t a = all.find("|" + key + "="); if (a == std::string::npos) return "";
    return all.substr(a + key.size() + 2, all.find('|', a + 1) - a - key.size() - 2);
}
void step(const char* name) { if (trial("cut") == name) std::_Exit(99); }
bool old_keeper() { return trial("keeper") == "old"; }  // plays one that knows nothing of kAgain
const std::string kList = trial("from") + "/releases", kFiles = trial("from") + "/download/", kProto = "=http";
const double kPatience = trial("patience").empty() ? 300 : std::atof(trial("patience").c_str());
#else
inline void step(const char*) {}
inline bool old_keeper() { return false; }
const std::string kList = "https://api.github.com/repos/duozutianzhong-web/modelkaizo/releases?per_page=30", kFiles = "https://github.com/duozutianzhong-web/modelkaizo/releases/download/", kProto = "=https";
constexpr double kPatience = 300;  // seconds until a new version answers: a large model on a slow disk
#endif
#ifdef _WIN32
const char *const kArchive = "modelkaizo-windows.zip", *const kInside = "modelkaizo/modelkaizo.exe";
#else
const char *const kArchive = "modelkaizo-linux.tar.gz", *const kInside = "modelkaizo/modelkaizo";
#endif
constexpr size_t kMost = size_t(200) << 20;  // bytes of an archive

struct Failed : std::runtime_error { using std::runtime_error::runtime_error; };  // what() is for the person

struct {
    std::mutex m; std::condition_variable wake; std::shared_mutex asking;  // m guards what follows
    bool kept = false, again = false, page = false, wanted = false, check = true, by_itself = false;
    std::string step = "none", why, last; double done = 0; std::optional<Release> next; int64_t due = 0;  // last: the version it changed to, or tried to; due: when to look again
    int port = 0; std::function<bool()> idle;
} s;

fs::path folder() { return fs_path(program_file()).parent_path() / "updates"; }
std::string named(const char* what) { return utf8(folder() / fs_path(what + utf8(fs_path(program_file()).filename()))); }
void drop(const std::string& path) {
    std::error_code ec; fs::remove(fs_path(path), ec);
#ifdef _WIN32
    for (int i = 0; ec && i < 50; i++) std::this_thread::sleep_for(std::chrono::milliseconds(100)), fs::remove(fs_path(path), ec);  // it has only just run, or somebody is looking through it
#endif
}
std::string read(const std::string& path) { File f; f.open(path); std::string r(f.size(), 0); f.read_at(r.data(), r.size(), 0); return r; }
void write(const std::string& path, const std::string& text) { try { File f; f.create(path); f.write_at(text.data(), text.size(), 0); f.sync(); } catch (...) { drop(path); throw; } }

#ifdef _WIN32
void mark_like(const std::string& old, const std::string& next) {  // if Windows has been told that a file came from the internet, that holds for the new one as well
    std::ifstream in(fs_path(old + ":Zone.Identifier"), std::ios::binary); const std::string mark((std::istreambuf_iterator<char>(in)), {}); if (!mark.empty()) std::ofstream(fs_path(next + ":Zone.Identifier"), std::ios::binary) << mark;
}
#endif
void load() {
    std::ifstream f(folder() / "settings"); if (!f && !places::missing(folder() / "settings")) s.check = false;  // it may say so
    for (std::string line; std::getline(f, line);) if (line == "check=off") s.check = false; else if (line == "auto=on") s.by_itself = true; else if (line.rfind("last=", 0) == 0) s.last = line.substr(5);
}
void save() {  // m is held
    const std::string to = utf8(folder() / "settings"); try { write(to + ".new", std::string("check=") + (s.check ? "on" : "off") + "\nauto=" + (s.by_itself ? "on" : "off") + "\nlast=" + s.last + "\n"); replace_file(to + ".new", to); } catch (const std::exception& e) { drop(to + ".new"); std::fprintf(stderr, "%s\n", e.what()); }
}

// Sends nothing but the question itself. curl's exit code, or -1: there is no curl.
int fetch(const std::string& url, std::string& got, const std::function<void()>& tell = {}) {
    got.clear(); return run_program({"curl", "--disable", "-fsSL", "--proto", kProto, "--connect-timeout", "10", "--speed-limit", "1", "--speed-time", "30", "--max-filesize", std::to_string(kMost), "-A", "modelkaizo", url}, "", got, [&] { if (tell) tell(); return got.size() > kMost; });
}
std::vector<std::string> lines(const std::string& text) {  // the points of a list, as our releases describe themselves
    std::vector<std::string> r; for (size_t a = 0; a < text.size() && r.size() < 50;) {
        size_t e = std::min(text.find('\n', a), text.size()); std::string l = text.substr(a, e - a); a = e + 1;
        while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.pop_back();
        if (l.rfind("- ", 0) == 0 || l.rfind("* ", 0) == 0) r.push_back(l.substr(2));
    }
    return r;
}
void wish() { if (s.step == "offered") { s.wanted = true; s.step = "loading"; s.done = 0; s.why.clear(); } }  // m is held
void wish_itself() { if (s.by_itself && s.next && s.next->version != s.last) wish(); }                    // but not again what has failed
bool look() {  // false: no network, or not now
    std::string got; if (fetch(kList, got)) return false;
    try {
        auto next = newest(Json::parse(got), version(), kArchive); std::lock_guard<std::mutex> l(s.m);
        if (s.check && s.step != "loading" && s.step != "waiting") { s.step = next ? "offered" : "none"; s.next = std::move(next); wish_itself(); }
        return true;
    } catch (const std::exception&) { return false; }
}

std::string downloaded(const Release& r) {
    std::string got; bool broken = false; double told = 0;
    for (int i = 0; i < 3; i++) {
        if (i) std::this_thread::sleep_for(std::chrono::seconds(i));
        const int code = fetch(kFiles + r.tag + "/" + kArchive, got, [&] { if (now_s() - told < 0.3) return; told = now_s(); std::lock_guard<std::mutex> l(s.m); s.done = std::min(1.0, double(got.size()) / double(r.size)); });
        if (code == -1) throw Failed("更新には curl が必要ですが、見つかりませんでした。");
        if ((broken = !code)) { Sha256 h; h.add(got.data(), got.size()); const Hash is = h.done(); if (got.size() == r.size && hex(is.data(), is.size()) == r.sha256) return got; }
    }
    throw Failed(broken ? "届いたファイルが壊れていたので、使わずに捨てました。時間をおいて、もう一度お試しください。" : "ダウンロードできませんでした。インターネットのつながりを確かめて、もう一度お試しください。");
}
// Puts it next to the program, and lets it say its version: whether it runs on this PC at all is better known before.
void lay_down(const Release& r) {
    const std::string me = program_file(), part = named("part-"), next = named("new-"); drop(next);
    try { fs::create_directories(folder()); write(part, ""); } catch (const std::exception&) { throw Failed("modelkaizoのあるフォルダに書き込めないので、更新できません。「ドキュメント」など自分のフォルダの中へ、フォルダごと移してから開き直してください。"); }
    std::string program; { const std::string archive = downloaded(r); step("loaded"); try { program = unpack(archive, kInside); } catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); throw Failed("新しい版のファイルを開けませんでした。配布元の間違いかもしれません。時間をおいて、もう一度お試しください。"); } }
    { File f; f.create(part); f.write_at(program.data(), program.size() / 2, 0); step("half"); f.write_at(program.data() + program.size() / 2, program.size() - program.size() / 2, program.size() / 2); f.sync(); }
    fs::permissions(fs_path(part), fs::status(fs_path(me)).permissions());
#ifdef _WIN32
    mark_like(me, part);
#endif
    step("written"); replace_file(part, next); step("complete");
    for (int i = 0;; i++) {
        std::string said; const int code = run_program({next, "version"}, "", said, [t = now_s()] { return now_s() - t > 60; }); if (!code && said.rfind(r.version, 0) == 0) break;
        if (i == 3) throw Failed("新しい版はこのPCでは動かなかったので、入れ替えていません。ウイルス対策ソフトなどが止めていないか、確かめてください。");
        std::this_thread::sleep_for(std::chrono::seconds(1));  // somebody may be looking through the new file
    }
    step("tried");
}
// Ends the program for the keeper, between two answers.
void leave(int code, const std::string& why, const std::function<void()>& before) {
    for (;;) {
        while (!s.idle()) std::this_thread::sleep_for(std::chrono::milliseconds(200));
        std::unique_lock<std::shared_mutex> none(s.asking); if (!s.idle()) continue;
        before(); std::printf("\n%s\n", why.c_str()); std::fflush(stdout); std::_Exit(code);
    }
}
void install(const Release& r) try {
    { std::lock_guard<std::mutex> l(s.m); s.step = "loading"; s.done = 0; s.why.clear(); }
    lay_down(r); { std::lock_guard<std::mutex> l(s.m); s.step = "waiting"; }
    leave(kExchange, "新しい版(" + r.version + ")に入れ替えます。", [&] { std::lock_guard<std::mutex> l(s.m); s.last = r.version; save(); });
} catch (const std::exception& e) {
    for (const char* x : {"part-", "new-"}) drop(named(x));
    const std::string why = for_guests(e); if (why != e.what()) std::fprintf(stderr, "%s\n", e.what()); std::lock_guard<std::mutex> l(s.m); s.step = "offered"; s.why = why;
}
void run() {
    for (;;) {
        std::optional<Release> now; {
            std::unique_lock<std::mutex> l(s.m); const auto ready = [&] { return s.wanted || (s.check && Door::clock() >= s.due); };
            while (!ready()) s.wake.wait_for(l, std::chrono::minutes(1), ready);  // in pieces: a PC that sleeps counts no time
            if (s.wanted) now = s.next;
            s.wanted = false;
        }
        if (now) install(*now); else { const int64_t next = Door::clock() + (look() ? 86400 : 3600); std::lock_guard<std::mutex> l(s.m); s.due = next; }
    }
}

// --- The keeper
// Whether the new version answers. code: that it has ended with, if it has.
bool answers(Child& c, const std::string& ready, std::optional<int>& code) {
    for (const double until = now_s() + kPatience; now_s() < until;) {
        int is; if (c.ended(is, 0.1)) { code = is; return is == 0 || is == kExchange || is == kAgain; }  // 0: another window has it running already
        std::ifstream f(fs_path(ready)); std::string port; if (!std::getline(f, port)) continue;
        if (port == "0") return true;
        try { if (!Json::parse(chat_at("http://127.0.0.1:" + port)).str("version").empty()) return true; } catch (const std::exception&) {}
    }
    return false;
}
void exchange() {
    const std::string me = program_file(), next = named("new-"), old = named("old-"); step("ended");
#ifdef _WIN32
    replace_file(me, old); step("away");  // while it runs, a program can get another name, but nothing can take its place
    try { replace_file(next, me); } catch (...) { replace_file(old, me); throw; }
#else
    const std::string part = named("part-"); write(part, read(me)); fs::permissions(fs_path(part), fs::status(fs_path(me)).permissions()); replace_file(part, old); step("away");
    replace_file(next, me);
#endif
    step("placed");
}
// Also where the file `to` is this very program, which Windows lets have another name, but not go.
void put(const std::string& from, const std::string& to) {
    std::error_code ec; const bool taken = fs::exists(fs_path(to), ec); try { replace_file(from, to, taken ? 0 : 100); } catch (const std::exception&) {
        if (!taken || !fs::exists(fs_path(from), ec)) throw;
        const std::string gone = named("gone-"); replace_file(to, gone); try { replace_file(from, to); } catch (const std::exception&) { replace_file(gone, to); throw; }
    }
}
void take_back() { step("silent"); put(named("old-"), program_file()); step("back"); }
void settle() { step("answered"); try { put(named("old-"), named("previous-")); } catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); } }
}  // namespace

#ifdef MK_UPDATE_TRIAL
std::string version() { return trial("version"); }
#else
std::string version() { return kVersion; }
#endif

std::optional<Numbers> numbers(const std::string& v) {
    Numbers r{}; size_t p = 0;
    for (size_t i = 0; i < 3; i++) {
        const size_t from = p; while (p < v.size() && v[p] >= '0' && v[p] <= '9' && p - from < 7) r[i] = r[i] * 10 + (v[p++] - '0');
        if (p == from || (i < 2 && (p == v.size() || v[p++] != '.'))) return {};
    }
    return p == v.size() ? std::optional<Numbers>(r) : std::nullopt;
}

std::optional<Release> newest(const Json& releases, const std::string& than, const std::string& archive) {
    const auto ours = numbers(than); std::vector<std::pair<Numbers, Release>> found; if (!ours) return {};
    const auto is = [](const Json& r, const char* k) { const Json* j = r.find(k); return j && j->b; };
    for (const Json& r : releases.a) {
        Release x; x.tag = r.str("tag_name"); if (x.tag.empty() || x.tag[0] != 'v') continue;
        x.version = x.tag.substr(1); const auto n = numbers(x.version); if (!n || *n <= *ours || is(r, "draft") || is(r, "prerelease")) continue;
        if (const Json* files = r.find("assets")) for (const Json& f : files->a) if (const std::string sum = f.str("digest"); f.str("name") == archive && f.str("state", "uploaded") == "uploaded" && sum.size() == 71 && sum.rfind("sha256:", 0) == 0 && f.num("size") >= 1 && f.num("size") <= double(kMost)) { x.sha256 = sum.substr(7); x.size = (uint64_t)f.num("size"); }
        if (x.sha256.empty()) continue;  // not for this system
        Json what = Json::array(); for (auto& l : lines(r.str("body"))) what.a.push_back(l);
        x.changes.a.push_back(Json::object({{"version", x.version}, {"date", r.str("published_at").substr(0, 10)}, {"changes", what}})); found.emplace_back(*n, x);
    }
    if (found.empty()) return {};
    std::sort(found.begin(), found.end(), [](auto& a, auto& b) { return a.first > b.first; });
    Release r = found[0].second; for (size_t i = 1; i < found.size(); i++) r.changes.a.push_back(found[i].second.changes.a[0]);
    return r;
}

std::optional<int> keep(const std::vector<std::string>& args) {
    if (!numbers(version())) return {};
    const std::string me = program_file(), ready = utf8(folder() / "ready"); std::error_code ec; fs::create_directories(folder(), ec); if (!ec && !claim_folder(utf8(folder()))) return {};  // where nothing can be written it is still told that there is a new version
    for (const char* x : {"part-", "new-", "gone-"}) drop(named(x));
    drop(utf8(folder() / "settings.new"));
    std::vector<std::string> given(args.begin() + 1, args.end()), more; if (given.empty()) given = {"start"};
    given.push_back("--kept=" + this_process()); if (!old_keeper()) given.push_back("--again=1");
    for (bool fresh = fs::exists(fs_path(named("old-")), ec), anew = false;;) {  // fresh: the one before is still there, as nobody has seen yet whether this one answers; anew: the same one, once more
        drop(ready); std::vector<std::string> a = given; a.insert(a.end(), more.begin(), more.end()); std::optional<int> code; bool good = true;
        try {
            Child c(me, a); if (fresh) step("started"); if (fresh || anew) good = answers(c, ready, code);
            if (good) { if (fresh) settle(); if (int is; !code) { c.ended(is); code = is; } }
        } catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); if (!fresh) return {}; good = false; }
        std::string port; { std::ifstream f(fs_path(ready)); std::getline(f, port); } drop(ready); if (!port.empty() && port != "0") more = {"--at=" + port};
        if (good ? *code == kAgain : anew) { anew = good; fresh = false; continue; }  // if it does not answer, it goes back to how it was started before, see pc_limits.h
        if (good && *code != kExchange) return code;
        anew = false;
        fresh = false;
        try { if (good) { exchange(); fresh = true; } else take_back(); } catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); good = false; }
        if (!good) { std::printf("\n新しい版が動かなかったので、前の版に戻しました。\n"); std::fflush(stdout); more.erase(std::remove(more.begin(), more.end(), "--after=failed"), more.end()); more.push_back("--after=failed"); }
    }
}

void begin(const std::map<std::string, std::string>& options) {
    const auto kept = options.find("kept"); if (kept == options.end()) return;
    end_with(kept->second); s.kept = true; s.again = options.count("again"); s.page = options.count("at"); load();
#ifdef MK_UPDATE_TRIAL
    if (trial("does") == "ends") std::_Exit(1);
    if (trial("does") == "hangs") std::this_thread::sleep_for(std::chrono::hours(1));
#endif
    if (options.count("after")) s.why = "新しい版" + (s.last.empty() ? "" : "(" + s.last + ")") + "が動かなかったので、前の版に戻しました。会話と設定はそのままです。";
}
#ifdef _WIN32
// An update changes only the program. The start.bat of 1.1.0 fails where Windows begins with a Japanese code page, so that very file is changed as
// well, and none that somebody has written in. cmd may be in the middle of it: what the new one has at that byte is meant for this.
static void mend_start() try {
    const std::string file = utf8(fs_path(program_file()).parent_path() / "start.bat"), next = utf8(folder() / "part-start.bat"); if (!fs::exists(fs_path(file))) return;
    const std::string is = read(file); Sha256 h; h.add(is.data(), is.size()); const Hash sum = h.done(); if (hex(sum.data(), sum.size()) != "c6356a94f1af1661ad72ebb950226e860a7f224efd0f4e34840052630426b533") return;
    write(next, std::string((const char*)kStartBat.text, kStartBat.size)); mark_like(file, next); replace_file(next, file);
} catch (const std::exception& e) { drop(utf8(folder() / "part-start.bat")); std::fprintf(stderr, "%s\n", e.what()); }
#else
static void mend_start() {}
#endif
static void tell(int port) { try { write(utf8(folder() / "ready"), std::to_string(port) + "\n"); } catch (const std::exception&) {} }  // a folder nobody can write into: then there is no update either
void asking() { if (s.kept) tell(0); }
void serving(int port, const std::function<bool()>& idle) { if (!s.kept) return; s.idle = idle; tell(port); mend_start(); std::thread(run).detach(); }
bool page_is_open() { return s.page; }

std::optional<Json> state() {
    if (!s.kept) return {};
    std::lock_guard<std::mutex> l(s.m); Json j = Json::object({{"step", s.step}, {"check", s.check}, {"auto", s.by_itself}}); if (!s.why.empty()) j.set("why", s.why);
    if (s.next) { j.set("version", s.next->version); j.set("changes", s.next->changes); }
    if (s.step == "loading") j.set("done", s.done);
    return j;
}
void change(const Json& wish) {
    std::lock_guard<std::mutex> l(s.m); if (!s.kept) return;
    if (const Json* on = wish.find("check"); on && on->type == Json::Bool) { s.check = on->b; if (!s.check && s.step == "offered") { s.step = "none"; s.next.reset(); s.why.clear(); } s.due = 0; save(); }
    if (const Json* on = wish.find("auto"); on && on->type == Json::Bool) { s.by_itself = on->b; save(); wish_itself(); }
    if (const Json* now = wish.find("install"); now && now->b) update::wish();
    s.wake.notify_all();
}
bool again(const std::string& why) {
    if (!s.kept) return false;
    if (!s.again) try { const std::string part = named("part-"), next = named("new-"); fs::create_directories(folder()); fs::copy_file(fs_path(program_file()), fs_path(part), fs::copy_options::overwrite_existing); { File f; f.open_rw(part); f.sync(); } replace_file(part, next); }
        catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); drop(named("part-")); return false; }
    std::thread([why] { leave(s.again ? kAgain : kExchange, why, [] {}); }).detach(); return true;
}
void same_version() { std::lock_guard<std::mutex> l(s.m); s.why.clear(); }
std::shared_lock<std::shared_mutex> question() { return std::shared_lock<std::shared_mutex>(s.asking); }
}  // namespace mk::update
