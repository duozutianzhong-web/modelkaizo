#include "hub.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <thread>

#include "crypt.h"
#include "json.h"
#include "pack.h"
#include "platform.h"

namespace fs = std::filesystem;
namespace mk {

// The commit, the sizes and the checksums are fixed here, so that nobody can put another file in its place later.
Source kQwen4 = {"SC117/Qwen4-35B-A3B-abliterated-UD-GGUF", "f0341d188c5a9b7b1189705216afc071a94646c7", "apache-2.0", {
    {"UD-Q2_K_XL/Qwen4-35B-A3B-abliterated-UD-Q2_K_XL-00001-of-00002.gguf", 16161538144, "d0ddbf1635bbb9fc23172aeb1d9782d3634bab620a6869268a13f3fe01218339"},
    {"UD-Q2_K_XL/Qwen4-35B-A3B-abliterated-UD-Q2_K_XL-00002-of-00002.gguf", 11520258240, "419b93856e79a6f2338160d98d3b6b75042c57786af92c3010405b7b808dc4b4"}}, 16296669795, 1, "", "",
    {"mmproj-BF16.gguf", 902822144, "db3ccef727493272bd338ca87a3e186caaf5fe442118de1c561f7e07ac15a70e"}};
Source kQwen8 = {kQwen4.repo, kQwen4.commit, kQwen4.licence, {
    {"UD-Q8_K_XL/Qwen4-35B-A3B-abliterated-UD-Q8_K_XL-00001-of-00002.gguf", 40530169952, "547cc05a95fef0ba62db3e4fb516025509f27e09ee9f6f86fd031a3841ecd967"},
    {"UD-Q8_K_XL/Qwen4-35B-A3B-abliterated-UD-Q8_K_XL-00002-of-00002.gguf", 21760487616, "537fac733dd303202d4d13e517fd27eb0726b4e6452a45ae6540fa5db067ba0e"}}, 38186627683, 1, "", "", kQwen4.eyes};

double kWaits = 1;
namespace {

bool ends_with(const std::string& s, const std::string& e) { return s.size() >= e.size() && s.compare(s.size() - e.size(), e.size(), e) == 0; }
std::string from_address(const std::string& s) { std::string r; for (size_t i = 0; i < s.size(); i++) if (s[i] == '%' && i + 2 < s.size()) { r += (char)std::strtol(s.substr(i + 1, 2).c_str(), nullptr, 16); i += 2; } else r += s[i]; return r; }
std::string in_address(const std::string& s) { std::string r; for (unsigned char c : s) { char b[4]; std::snprintf(b, sizeof b, std::isalnum(c) || std::strchr("/-._~", c) ? "%c" : "%%%02X", c); r += b; } return r; }
// The name a file of a repository gets here.
std::string file_name(const std::string& path) { std::string r = path.substr(path.rfind('/') + 1); for (char& c : r) if (!c || (!std::isalnum((unsigned char)c) && !std::strchr("._-+() ", c))) c = '_'; return r; }
// HF_ENDPOINT names a mirror, as in the hub's own programs.
std::string hub() { const char* e = std::getenv("HF_ENDPOINT"); return e && *e ? e : "https://huggingface.co"; }
}  // namespace
std::string in_folder(const std::string& folder, const Remote& f) { return utf8(fs_path(folder) / fs_path(file_name(f.path))); }
std::string url_of(const Source& s, const Remote& f) { return f.layer >= 0 ? s.base + in_address(f.path) : hub() + "/" + in_address(s.repo + "/resolve/" + s.commit + "/" + f.path); }
namespace {

std::string sha256(const std::string& path, const std::function<void(uint64_t)>& tell) {
    File f; f.open(path); const uint64_t n = f.size(); Sha256 s; std::vector<uint8_t> b(4 << 20);
    for (uint64_t at = 0; at < n; tell(at)) { const size_t k = (size_t)std::min<uint64_t>(b.size(), n - at); f.read_at(b.data(), k, at); s.add(b.data(), k); at += k; }
    const Hash h = s.done(); return hex(h.data(), h.size());
}

std::string only_safe() { return hub().rfind("https://", 0) == 0 ? "=https" : "=http,https"; }  // no way from https to anything else
bool has_curl() { static const bool is = [] { std::string o; return run_program({"curl", "--version"}, "", o) == 0; }(); return is; }

[[noreturn]] void no_loader() { throw Stopped("ダウンロードには curl か wget が必要ですが、見つかりませんでした。\nUbuntuなどでは、端末で「sudo apt install curl」と入力すると入ります。"); }
// Runs curl or wget until it ends or tell() throws. Exit codes are those of curl.
int run_loader(const std::string& url, const std::string& part, std::string& said, const std::function<void()>& tell) {
    std::exception_ptr thrown; const auto stop = [&] { if (!thrown) try { tell(); } catch (...) { thrown = std::current_exception(); } return !!thrown; };
    int code = has_curl() ? run_program(part.empty() ? std::vector<std::string>{"curl", "--disable", "-fsSL", "--proto", only_safe(), "--connect-timeout", "10", "--max-time", "60", "-A", "modelkaizo", url}
                                                      : std::vector<std::string>{"curl", "--disable", "-fsSL", "--proto", only_safe(), "--connect-timeout", "30", "--speed-limit", "1", "--speed-time", "60", "-A", "modelkaizo", "-C", "-", "-o", part, "-w", "%{http_code}", url}, "", said, stop)
                          : run_program(part.empty() ? std::vector<std::string>{"wget", "--no-hsts", "-q", "-O", "-", "--timeout=60", "--tries=2", "-U", "modelkaizo", url} : std::vector<std::string>{"wget", "--no-hsts", "-q", "-c", "-O", part, "--timeout=60", "--tries=1", "-U", "modelkaizo", url}, "", said, stop);
    if (thrown) std::rethrow_exception(thrown);
    if (code == -1) no_loader();
    if (!has_curl()) code = code == 3 ? 23 : code == 5 ? 60 : code == 8 ? 22 : code;
    return code;
}

[[noreturn]] void refused(const std::string& status, const std::string& url) { throw Stopped("配布元に断られました(" + status + ")。公開が終わったか、配布元のページで手続きが必要です。\n  " + url); }
void check_loader(int code) {
    if (code == 23) throw Stopped("ディスクに書き込めませんでした。空きを増やしてからもう一度始めると、続きから進みます。");
    if (code == 60) throw Stopped("配布元が本物かどうかを確かめられなかったので、やめました。PCの日付と時刻が正しいか見てください。");
}
// What the hub answers to a question about its models.
Json ask_hub(const std::string& question, const std::string& failed) {
    std::string got, status; const std::string url = hub() + "/api/models" + question; int code = 0;
    if (has_curl()) { code = run_program({"curl", "--disable", "-sSL", "--proto", only_safe(), "--connect-timeout", "10", "--max-time", "60", "--max-filesize", "50000000", "-A", "modelkaizo", "-w", "\n%{http_code}", url}, "", got); const size_t e = got.rfind('\n'); if (e != std::string::npos) { status = got.substr(e + 1); got.resize(e); } }
    else code = run_loader(url, "", got, [] {});
    if (code == 60) check_loader(code); if (status == "429") throw Stopped("Hugging Faceへの問い合わせが続いたため、少し待つように言われました。1分ほどしてから、もう一度お試しください。");
    if (code || (!status.empty() && status != "200")) throw Stopped(code && code != 22 ? "Hugging Faceにつながりませんでした。インターネットのつながりを確かめて、もう一度お試しください。" : failed);
    try { return Json::parse(got); } catch (const std::exception&) { throw Stopped("Hugging Faceの返事を読めませんでした。時間をおいて、もう一度お試しください。"); }
}
HubPage page_in(const Json& j) {
    HubPage p; p.repo = j.str("id"); p.commit = j.str("sha"); p.changed = j.str("lastModified").substr(0, 10); p.loads = j.num("downloads"); p.likes = j.num("likes");
    if (const Json* g = j.find("gated")) p.locked = g->b || g->type == Json::String; if (const Json* c = j.find("cardData")) { p.licence = c->str("license"); if (const std::string own = c->str("license_name"); p.licence == "other" && !own.empty()) p.licence = own; }  // "other" has a name of its own
    if (const Json* g = j.find("gguf")) { p.family = g->str("architecture"); p.weights = g->num("total"); p.layout = g->str("chat_template"); p.begins = g->str("bos_token"); p.ends = g->str("eos_token"); }
    return p;
}
bool is_repo(const std::string& s) { const size_t n = s.find('/'); return n && n != std::string::npos && n + 1 < s.size() && s.find('/', n + 1) == std::string::npos && s.size() < 200 && std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isalnum(c) || std::strchr("/-._", c); }); }
[[noreturn]] void gave_up() { throw Offline("ダウンロードを続けられませんでした。インターネットにつながるときにもう一度始めると、続きから進みます。"); }
template <class F> void wait_after(int failed, F&& tell) { for (const double until = now_s() + kWaits * std::min(30, 2 << failed); now_s() < until;) { tell(); std::this_thread::sleep_for(std::chrono::milliseconds(500)); } }

// Downloads into f's place in the folder. A part that is there already is continued. tell: the step, the bytes of this file, the speed
void download_file(const std::string& url, const Remote& f, const std::string& to, const std::function<void(Progress::Step, uint64_t, double)>& tell) {
    const std::string part = to + ".part"; if (size_of(to) == f.size) return;  // it got this name after it had been checked
    for (int broken = 0;; broken++) {
        uint64_t have = size_of(part), last = have; double told = now_s(), rate = 0; int failed = 0;
        const auto watch = [&] { const double t = now_s() - told; if (t < 0.5) return; const uint64_t n = size_of(part); const double r = double(n - std::min(n, last)) / t; rate = rate ? rate + (r - rate) * std::min(1.0, t / 8) : r; last = n; told = now_s(); tell(Progress::Loading, n, rate); };
        while (have < f.size) {
            std::string status; const int code = run_loader(url, part, status, watch); const uint64_t now = size_of(part); if (now > have) failed = 0;
            have = now; if (have >= f.size || !code) break;
            check_loader(code); if (status == "401" || status == "403" || status == "404") refused(status, url);
            if (status == "416" || code == 33) { fs::remove(fs_path(part)); have = 0; }  // cannot be continued
            if (++failed == 12) gave_up();
            wait_after(failed, [&] { tell(Progress::Waiting, have, 0); });
        }
        tell(Progress::Loading, have, rate); double shown = 0;
        if (have == f.size && (f.sha256.empty() || sha256(part, [&](uint64_t at) { if (at < f.size && now_s() - shown < 0.5) return; shown = now_s(); tell(Progress::Checking, at, 0); }) == f.sha256)) { replace_file(part, to, 1500); return; }  // patience: a virus scanner looks into it first
        fs::remove(fs_path(part)); if (broken) throw Stopped("届いたファイルが、配布元が示すものと2回とも違っていました。使わずに消しました。時間をおいて、もう一度試してください。");
        tell(Progress::Broken, 0, 0);
    }
}
// What a server said about a range: the headers of the last answer, but as mark the one that the hub gives the file itself before it sends us on to its stores.
struct Answer {
    std::string status, tag, mark, store; uint64_t from = 0, all = 0;
    explicit Answer(const std::string& said, const std::string& url) {
        std::istringstream in(said); for (std::string l; std::getline(in, l);) {
            l.erase(0, l.find_first_not_of(' ')); while (!l.empty() && std::strchr("\r ", l.back())) l.pop_back();
            if (l.rfind("HTTP/", 0) == 0) { const size_t at = l.find(' '); status = at == std::string::npos ? "" : l.substr(at + 1, 3); tag.clear(); from = all = 0; continue; }
            const size_t at = l.find(':'); if (at == std::string::npos) continue;
            std::string k = l.substr(0, at), v = l.substr(std::min(l.size(), l.find_first_not_of(' ', at + 1))); for (char& c : k) c = (char)std::tolower((unsigned char)c);
            if (k == "content-range") { unsigned long long a = 0, n = 0; if (std::sscanf(v.c_str(), "bytes %llu-%*u/%llu", &a, &n) == 2) { from = a; all = n; } }
            if (k == "etag" || k == "x-linked-etag") { if (v.rfind("W/", 0) == 0) v.erase(0, 2); std::erase(v, '"'); (k == "etag" ? tag : mark) = v; }
            if (k == "location") store = v.rfind("/", 0) == 0 ? url.substr(0, url.find('/', url.find("://") + 3)) + v : v.rfind("http", 0) == 0 && v.find_first_of("\"\\ ") == std::string::npos ? v : "";
        }
        if (mark.empty()) mark = tag;
    }
};
// Loads one range into the file `way`. Exit codes are those of curl.
int run_range(const std::string& url, uint64_t from, uint64_t n, const std::string& way, std::string& said, const std::function<void()>& tell) {
    std::exception_ptr thrown; const auto stop = [&] { if (!thrown) try { tell(); } catch (...) { thrown = std::current_exception(); } return !!thrown; };
    const std::string a = std::to_string(from), many = std::to_string(n), most = std::to_string(std::max<uint64_t>(n, 1 << 16)); std::error_code no; fs::remove(fs_path(way), no);  // most: also for the page that sends us on
    const int code = run_program(has_curl() ? std::vector<std::string>{"curl", "--disable", "-fsSL", "--proto", only_safe(), "--connect-timeout", "30", "--speed-limit", "1", "--speed-time", "60", "-A", "modelkaizo", "-r", a + "-" + std::to_string(from + n - 1), "--max-filesize", most, "-D", "-", "-o", way, url}
                                            : std::vector<std::string>{"sh", "-c", "exec 3>&1; wget --no-hsts -nv -S --timeout=60 --tries=1 -U modelkaizo \"$1\" -O - \"$0\" 2>&3 3>&- | head -c \"$2\" > \"$3\"", url, from ? "--start-pos=" + a : "--header=Range: bytes=0-" + std::to_string(n - 1), many, way}, "", said, stop);  // wget takes 0 for the whole file
    if (thrown) std::rethrow_exception(thrown);
    if (code == -1) no_loader();
    return code;
}
}  // namespace

WebChanged::WebChanged() : Stopped("ダウンロードしている間に、配布元のファイルが変わりました。もう一度始めると、新しいファイルを使います。") {}
WebWhole::WebWhole() : Stopped("この配布元からは、ファイルの一部だけを読むことができません。") {}

void WebFile::read(void* dst, uint64_t n, uint64_t off, const std::string& way, const std::function<void(uint64_t, bool)>& tell) {
    if (!beside.empty() && size_of(beside) >= off + n) { File f; f.open(beside); f.read_at(dst, n, off); return; }
    uint64_t got = 0; std::error_code no; struct Gone { const std::string& way; ~Gone() { std::error_code no; fs::remove(fs_path(way), no); } } gone{way};
    static std::mutex m;  // for what the loaders of a file share
    for (int failed = 0; got < n;) {
        std::string at, tag; { std::lock_guard<std::mutex> l(m); at = store; tag = store_tag; }
        std::string said; const int code = run_range(at.empty() ? url : at, off + got, n - got, way, said, [&] { const uint64_t k = size_of(way); if (k > n - got) throw WebWhole(); if (tell) tell(got + k, false); }); const Answer a(said, url); check_loader(code); std::unique_lock<std::mutex> l(m);
        if (!at.empty() && (a.status == "206" ? a.tag != tag : a.status.rfind("4", 0) == 0)) { if (store == at) store.clear(); continue; }  // such an address is good for a while only
        if (a.status == "401" || a.status == "403" || a.status == "404") refused(a.status, url);
        if (a.status == "200" && (!code || code == 63)) throw WebWhole();  // 63: more than was asked for. Otherwise it may be the answer of a proxy
        if (a.status == "416") throw WebChanged();
        if (a.status == "206") {
            if (a.from != off + got || (size && a.all && a.all != size) || (at.empty() && !mark.empty() && !a.mark.empty() && a.mark != mark)) throw WebChanged();
            if (at.empty()) { size = a.all; if (!a.mark.empty()) mark = a.mark; store = a.store; store_tag = a.tag; }
            l.unlock();
            if (const uint64_t k = std::min(n - got, size_of(way))) { File f; f.open(way); f.read_at(static_cast<uint8_t*>(dst) + got, k, 0); got += k; failed = 0; if (got == n) break; }
        }
        if (l.owns_lock()) l.unlock();
        if (++failed == 12) gave_up();
        wait_after(failed - 1, [&] { if (tell) tell(got, true); });
    }
}

void read_ranges(std::vector<WebFile>& files, const std::vector<WebRange>& ranges, const std::string& way, const std::function<void(const WebRange&, const std::vector<uint8_t>&)>& use, const std::function<void(Progress::Step, uint64_t, double)>& tell) {
    constexpr size_t kAtOnce = 3, kAhead = 4; struct Place { std::vector<uint8_t> data; uint64_t got = 0; bool lost = false, there = false; };
    std::vector<Place> place(kAhead); std::mutex m; std::condition_variable cv; size_t next = 0, used = 0; bool stop = false; std::exception_ptr bad; std::vector<std::thread> loaders;
    const auto load = [&](size_t me) {
        const std::string own = way + std::to_string(me);
        for (std::unique_lock<std::mutex> l(m);;) {
            cv.wait(l, [&] { return stop || next == ranges.size() || next < used + kAhead; }); if (stop || next == ranges.size()) return;
            const WebRange& r = ranges[next]; Place& p = place[next++ % kAhead]; p.got = 0; p.lost = p.there = false; l.unlock();
            try { p.data.resize(r.n); files[r.file].read(p.data.data(), r.n, r.from, own, [&](uint64_t got, bool lost) { std::lock_guard<std::mutex> k(m); if (stop) throw Stopped(""); p.got = got; p.lost = lost; }); l.lock(); p.got = r.n; p.lost = false; p.there = true; }
            catch (...) { if (!l.owns_lock()) l.lock(); if (!stop) bad = std::current_exception(); stop = true; }
            cv.notify_all();
        }
    };
    struct End { std::function<void()> f; ~End() { f(); } } end{[&] { { std::lock_guard<std::mutex> l(m); stop = true; } cv.notify_all(); for (auto& t : loaders) t.join(); }};
    for (size_t i = 0; i < std::min(kAtOnce, ranges.size()); i++) loaders.emplace_back(load, i);
    uint64_t before = 0, last = 0; double told = now_s(), rate = 0;
    const auto look = [&](std::unique_lock<std::mutex>& l) {  // about twice a second
        const double t = now_s() - told; if (t < 0.5) return;
        uint64_t n = before; bool lost = next > used; for (size_t k = used; k < next; k++) { const Place& p = place[k % kAhead]; n += p.got; lost &= p.lost; } l.unlock();
        const double r = double(n - std::min(n, last)) / t; rate = rate ? rate + (r - rate) * std::min(1.0, t / 8) : r; last = n; told = now_s(); tell(lost ? Progress::Waiting : Progress::Loading, n, lost ? 0 : rate); l.lock();
    };
    for (const WebRange& r : ranges) {
        Place& p = place[used % kAhead];
        { std::unique_lock<std::mutex> l(m); do look(l); while (!cv.wait_for(l, std::chrono::milliseconds(100), [&] { return bad || (next > used && p.there); })); if (bad) std::rethrow_exception(bad); }
        use(r, p.data);
        { std::lock_guard<std::mutex> l(m); before += r.n; used++; } cv.notify_all();
    }
    if (!ranges.empty()) tell(Progress::Loading, before, rate);
}

uint64_t size_of(const std::string& path) { try { File f; f.open(path); return f.size(); } catch (const std::exception&) { return 0; } }  // of an open file, too, which a look into the folder would not give on Windows
std::string packed_name(const std::string& path) { const std::string s = path.substr(0, path.size() - 5); return s.substr(0, s.rfind("-00001-of-")) + ".mkp"; }
std::vector<std::string> pieces(const std::string& path) {
    const size_t p = path.rfind("-of-"); const int n = p == std::string::npos || p < 6 || path.size() != p + 14 || path[p - 6] != '-' ? 0 : std::atoi(path.c_str() + p + 4); if (n < 1 || n > 999) return {path};
    std::vector<std::string> r; for (int i = 1; i <= n; i++) { char b[16]; std::snprintf(b, sizeof b, "%05d", i); r.push_back(path.substr(0, p - 5) + b + path.substr(p)); }
    return r;
}
std::string Source::name() const { if (!title.empty()) return title; const std::string s = packed_name(file_name(files.at(0).path)); return s.substr(0, s.size() - 4); }

static Source look_up_list(const std::string& url) {
    std::string got; if (run_loader(url, "", got, [] {})) throw Stopped("モデルの一覧を読めませんでした。アドレスと、インターネットのつながりを確かめてください。\n  " + url);
    const auto wrong = [&]() { return Stopped("モデルの一覧の内容が正しくありません。\n  " + url); }; Json j; try { j = Json::parse(got); } catch (const std::exception&) { throw wrong(); }
    if (const Json* f = j.find("format"); f && f->s != kPackMagic && f->s != kMixedMagic) throw Stopped("このモデルを使うには、modelkaizoの新しい版が必要です。更新してから、もう一度始めてください。\n  " + url);
    const auto size = [&](const Json& x) { const double n = x.num("size"); if (!(n >= 1 && n < 1e15)) throw wrong(); return (uint64_t)n; };
    const auto sum = [&](const Json& x) { const std::string h = x.str("sha256"); if (h.size() != 64 || h.find_first_not_of("0123456789abcdef") != std::string::npos) throw wrong(); return h; };
    const Json *o = j.find("original"), *files = o ? o->find("files") : nullptr, *layers = j.find("layers"); if (!files || files->a.empty() || !layers) throw wrong();
    Source s; s.repo = o->str("repo"); s.commit = o->str("commit"); s.licence = o->str("licence"); s.base = url.substr(0, url.rfind('/') + 1); if (s.repo.empty() || s.commit.empty()) throw wrong();
    for (const Json& x : files->a) { s.files.push_back({x.str("path"), size(x), sum(x)}); if (!ends_with(s.files.back().path, ".gguf")) throw wrong(); if (const Json* r = x.find("rest")) { s.files.back().loads = size(*r); s.files.back().rest = sum(*r); } }
    s.title = j.str("name"); const std::string plain = packed_name(file_name(s.files[0].path)); if (s.title.empty() || s.title != file_name(s.title) || s.title[0] == '.' || s.title + ".mkp" == plain) throw wrong();  // the model without our experts keeps its name
    for (const Json& x : layers->a) {
        const double l = x.num("layer", -1); const std::string name = x.str("name"); if (!(l >= 0 && l < 4096) || name.empty() || name != file_name(name)) throw wrong();
        for (auto& f : s.files) if (f.layer == (int)l) throw wrong();
        std::vector<int> ways; int next = 0; if (const Json* w = x.find("ways")) for (const Json& k : w->a) { if (k.type != Json::Number || !(k.n >= 0 && k.n <= next && k.n < 256) || k.n != (int)k.n) throw wrong(); ways.push_back((int)k.n); next += k.n == next; }
        s.files.push_back({name, size(x), sum(x), 0, "", (int)l, ways});
    }
    s.packed = s.bytes() * 3 / 2; return s;
}

std::string HubPage::title() const {
    std::string s = repo.substr(repo.find('/') + 1), l = s; for (char& c : l) c = (char)std::tolower((unsigned char)c);
    for (const char* e : {"-gguf", "_gguf", ".gguf"}) if (l.size() > 5 && ends_with(l, e)) s.resize(s.size() - 5); return s;
}
bool HubPage::known() const { const auto& k = known_architectures(); return std::find(k.begin(), k.end(), family) != k.end(); }
std::vector<HubPage> search_hub(const std::string& words) {
    std::string q = "?search="; for (unsigned char c : words) { char b[4]; std::snprintf(b, sizeof b, std::isalnum(c) ? "%c" : "%%%02X", c); q += b; }
    q += "&filter=gguf&sort=downloads&limit=30"; for (const char* e : {"gguf", "downloads", "likes", "gated", "lastModified", "cardData"}) q += std::string("&expand[]=") + e;
    std::vector<HubPage> r; for (const Json& x : ask_hub(q, "いまは探せませんでした。時間をおいて、もう一度お試しください。").a) if (HubPage p = page_in(x); is_repo(p.repo)) r.push_back(p); return r;
}
HubPage page_of(const std::string& address) {
    std::string url = address; for (const std::string& h : {hub(), std::string("https://huggingface.co"), std::string("huggingface.co")}) if (url.rfind(h + "/", 0) == 0) { url = url.substr(h.size() + 1); break; }
    url = from_address(url.substr(0, url.find_first_of("?#"))); std::vector<std::string> w; for (size_t a = 0; a < url.size();) { size_t e = std::min(url.find('/', a), url.size()); if (e > a) w.push_back(url.substr(a, e - a)); a = e + 1; }
    if (w.size() < 2 || url.find(':') != std::string::npos) throw Stopped("https://huggingface.co/ で始まる、モデルのページのアドレスを入力してください。");
    std::string path; for (size_t i = 4; i < w.size(); i++) path += (i > 4 ? "/" : "") + w[i];
    const std::string repo = w[0] + "/" + w[1]; if (!is_repo(repo)) throw Stopped("https://huggingface.co/ で始まる、モデルのページのアドレスを入力してください。"); const Json j = ask_hub("/" + in_address(repo + "/revision/" + (w.size() > 3 ? w[3] : "main")) + "?blobs=true", "モデルのページを読めませんでした。アドレスと、インターネットのつながりを確かめてください。");
    HubPage p = page_in(j); p.repo = repo; Source s; s.repo = repo; s.commit = p.commit; s.licence = p.licence;
    std::vector<Remote> all; if (const Json* l = j.find("siblings")) for (const Json& x : l->a) { const Json* h = x.find("lfs"); const double n = x.num("size"); all.push_back({x.str("rfilename"), n >= 1 && n < 1e15 ? (uint64_t)n : 0, h ? h->str("sha256") : ""}); }
    for (auto& f : all) {
        const auto of = pieces(f.path); if (!ends_with(f.path, ".gguf") || of[0] != f.path || f.path.find("mmproj") != std::string::npos || (!path.empty() && std::find(of.begin(), of.end(), path) == of.end() && f.path.rfind(path + "/", 0) != 0)) continue;
        Source c = s; for (auto& x : of) for (auto& y : all) if (y.path == x) c.files.push_back(y);
        if (c.files.size() == of.size() && c.bytes() && double(c.bytes()) * 8 >= p.weights) { c.packed = c.bytes() * 3 / 2; p.files.push_back(c); }  // seldom more than a third is added. Less than a bit for a weight: it is only a part of the model, as what guesses for it
    }
    std::sort(p.files.begin(), p.files.end(), [](auto& a, auto& b) { return a.bytes() < b.bytes(); }); return p;
}
std::vector<Source> look_up(std::string url) {
    if (const std::string u = url.substr(0, url.find_first_of("?#")); u.rfind("http", 0) == 0 && ends_with(u, ".json")) return {look_up_list(u)};
    const HubPage p = page_of(url); if (p.locked) throw Stopped("このモデルは、配布元のページでの手続きが必要なため、ここからはダウンロードできません。");
    if (!p.family.empty() && !p.known()) throw Stopped("この種類のモデル(" + p.family + ")は、まだ使えません。"); if (p.files.empty()) throw Stopped("GGUF形式のファイルが見つかりませんでした。");
    return p.files;
}

std::vector<std::string> download(const Source& s, const std::string& folder, const Tell& tell) {
    Working working;
    std::vector<std::string> r; uint64_t before = 0; const uint64_t all = s.bytes();
    for (auto& f : s.files) {
        r.push_back(in_folder(folder, f));
        download_file(url_of(s, f), f, r.back(), [&](Progress::Step step, uint64_t n, double rate) { if (step == Progress::Checking) tell({step, n, f.size, 0}); else tell({step, before + n, all, rate}); });
        before += f.size;
    }
    return r;
}

void fetch_guess(const Source& s, const std::string& folder, const Tell& tell) {
    const std::string to = folder + "/" + s.name() + ".mkp.guess"; if (!s.guess.size || fs::exists(fs_path(to))) return;
    Working working; Source from; from.repo = s.guess_repo; from.commit = s.guess_commit; download_file(url_of(from, s.guess), s.guess, to, [&](Progress::Step step, uint64_t n, double rate) { tell({step, n, s.guess.size, rate}); });
}
void fetch_eyes(const std::string& folder, const Tell& tell) { Working working; const Remote& f = kQwen4.eyes; download_file(url_of(kQwen4, f), f, folder + "/vision.gguf", [&](Progress::Step step, uint64_t n, double rate) { tell({step, n, f.size, rate}); }); }

std::string convert(const std::vector<std::string>& files, bool ours, const Tell& tell) {
    Working working;
    const std::string out = packed_name(files.at(0)); double told = 0; uint64_t all = 0; for (auto& f : files) all += size_of(f);
    write_pack(files, out, (int)std::thread::hardware_concurrency(), [&](double x) { if (x < 1 && now_s() - told < 0.5) return; told = now_s(); tell({Progress::Converting, uint64_t(x * all), all, 0}); });
    if (!ours) return out;
    std::string needed; { File f; f.open(out); needed = read_pack_dir(f).ngram_file; }
    for (auto& f : files) if (utf8(fs_path(f).filename()) != needed) fs::remove(fs_path(f));
    return out;
}

bool takes_large_files(const std::string& folder) { try { File f; f.create_temporary(folder); f.resize(uint64_t(5) << 30); return true; } catch (const std::exception&) { return false; } }

}  // namespace mk
