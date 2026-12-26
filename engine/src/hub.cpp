#include "hub.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <thread>

#include "json.h"
#include "pack.h"
#include "platform.h"

namespace fs = std::filesystem;
namespace mk {

// The commit, the sizes and the checksums are fixed here, so that nobody can put another file in its place later.
const Source kQwen4 = {"SC117/Qwen4-35B-A3B-abliterated-UD-GGUF", "f0341d188c5a9b7b1189705216afc071a94646c7", "apache-2.0", {
    {"UD-Q2_K_XL/Qwen4-35B-A3B-abliterated-UD-Q2_K_XL-00001-of-00002.gguf", 16161538144, "d0ddbf1635bbb9fc23172aeb1d9782d3634bab620a6869268a13f3fe01218339"},
    {"UD-Q2_K_XL/Qwen4-35B-A3B-abliterated-UD-Q2_K_XL-00002-of-00002.gguf", 11520258240, "419b93856e79a6f2338160d98d3b6b75042c57786af92c3010405b7b808dc4b4"}}, 16300000000};

namespace {
constexpr uint64_t kSpare = 1000000000;  // left for conversations and the system

bool ends_with(const std::string& s, const std::string& e) { return s.size() >= e.size() && s.compare(s.size() - e.size(), e.size(), e) == 0; }
std::string from_address(const std::string& s) { std::string r; for (size_t i = 0; i < s.size(); i++) if (s[i] == '%' && i + 2 < s.size()) { r += (char)std::strtol(s.substr(i + 1, 2).c_str(), nullptr, 16); i += 2; } else r += s[i]; return r; }
std::string in_address(const std::string& s) { std::string r; for (unsigned char c : s) { char b[4]; std::snprintf(b, sizeof b, std::isalnum(c) || std::strchr("/-._~", c) ? "%c" : "%%%02X", c); r += b; } return r; }
// The name a file of a repository gets here.
std::string file_name(const std::string& path) { std::string r = path.substr(path.rfind('/') + 1); for (char& c : r) if (!c || (!std::isalnum((unsigned char)c) && !std::strchr("._-+() ", c))) c = '_'; return r; }
std::string in_folder(const std::string& folder, const Remote& f) { return utf8(fs_path(folder) / fs_path(file_name(f.path))); }

struct Sha256 {
    uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    static uint32_t turn(uint32_t x, int n) { return x >> n | x << (32 - n); }
    void block(const uint8_t* p) {
        static const uint32_t k[64] = {
            0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
            0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
            0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
            0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
        uint32_t w[64], s[8]; for (int i = 0; i < 16; i++) w[i] = uint32_t(p[4 * i]) << 24 | uint32_t(p[4 * i + 1]) << 16 | uint32_t(p[4 * i + 2]) << 8 | p[4 * i + 3];
        for (int i = 16; i < 64; i++) w[i] = w[i - 16] + (turn(w[i - 15], 7) ^ turn(w[i - 15], 18) ^ w[i - 15] >> 3) + w[i - 7] + (turn(w[i - 2], 17) ^ turn(w[i - 2], 19) ^ w[i - 2] >> 10);
        std::copy_n(h, 8, s);
        for (int i = 0; i < 64; i++) {
            const uint32_t a = s[7] + (turn(s[4], 6) ^ turn(s[4], 11) ^ turn(s[4], 25)) + ((s[4] & s[5]) ^ (~s[4] & s[6])) + k[i] + w[i], b = (turn(s[0], 2) ^ turn(s[0], 13) ^ turn(s[0], 22)) + ((s[0] & s[1]) ^ (s[0] & s[2]) ^ (s[1] & s[2]));
            for (int j = 7; j > 0; j--) s[j] = s[j - 1];
            s[4] += a; s[0] = a + b;
        }
        for (int i = 0; i < 8; i++) h[i] += s[i];
    }
};
std::string sha256(const std::string& path, const std::function<void(uint64_t)>& tell) {
    File f; f.open(path); const uint64_t n = f.size(); Sha256 s; std::vector<uint8_t> b((4 << 20) + 128);
    for (uint64_t at = 0;;) {
        size_t k = (size_t)std::min<uint64_t>(4 << 20, n - at); f.read_at(b.data(), k, at); at += k; const bool last = at == n;
        if (last) { b[k++] = 0x80; while (k % 64 != 56) b[k++] = 0; for (int i = 56; i >= 0; i -= 8) b[k++] = uint8_t(n * 8 >> i); }
        for (size_t i = 0; i < k; i += 64) s.block(&b[i]);
        tell(at); if (last) break;
    }
    std::string r; for (uint32_t x : s.h) { char t[9]; std::snprintf(t, sizeof t, "%08x", x); r += t; }
    return r;
}

// HF_ENDPOINT names a mirror, as in the hub's own programs.
std::string hub() { const char* e = std::getenv("HF_ENDPOINT"); return e && *e ? e : "https://huggingface.co"; }
std::string only_safe() { return hub().rfind("https://", 0) == 0 ? "=https" : "=http,https"; }  // no way from https to anything else
bool has_curl() { static const bool is = [] { std::string o; return run_program({"curl", "--version"}, "", o) == 0; }(); return is; }

// Runs curl or wget until it ends or tell() throws. Exit codes are those of curl.
int run_loader(const std::string& url, const std::string& part, std::string& said, const std::function<void()>& tell) {
    std::exception_ptr thrown; const auto stop = [&] { if (!thrown) try { tell(); } catch (...) { thrown = std::current_exception(); } return !!thrown; };
    int code = has_curl() ? run_program(part.empty() ? std::vector<std::string>{"curl", "--disable", "-fsSL", "--proto", only_safe(), "--connect-timeout", "10", "--max-time", "60", "-A", "modelkaizo", url}
                                                      : std::vector<std::string>{"curl", "--disable", "-fsSL", "--proto", only_safe(), "--connect-timeout", "30", "--speed-limit", "1", "--speed-time", "60", "-A", "modelkaizo", "-C", "-", "-o", part, "-w", "%{http_code}", url}, "", said, stop)
                          : run_program(part.empty() ? std::vector<std::string>{"wget", "-q", "-O", "-", "--timeout=60", "--tries=2", "-U", "modelkaizo", url} : std::vector<std::string>{"wget", "-q", "-c", "-O", part, "--timeout=60", "--tries=1", "-U", "modelkaizo", url}, "", said, stop);
    if (thrown) std::rethrow_exception(thrown);
    if (code == -1) throw Stopped("ダウンロードには curl か wget が必要ですが、見つかりませんでした。\nUbuntuなどでは、端末で「sudo apt install curl」と入力すると入ります。");
    if (!has_curl()) code = code == 3 ? 23 : code == 5 ? 60 : code == 8 ? 22 : code;
    return code;
}

// Downloads into f's place in the folder. A part that is there already is continued. tell: the step, the bytes of this file, the speed
void download_file(const std::string& url, const Remote& f, const std::string& to, const std::function<void(Progress::Step, uint64_t, double)>& tell) {
    const std::string part = to + ".part"; if (size_of(to) == f.size) return;  // it got this name after it had been checked
    for (int broken = 0;; broken++) {
        uint64_t have = size_of(part), last = have; double told = now_s(), rate = 0; int failed = 0;
        const auto watch = [&] { const double t = now_s() - told; if (t < 0.5) return; const uint64_t n = size_of(part); const double r = double(n - std::min(n, last)) / t; rate = rate ? rate + (r - rate) * std::min(1.0, t / 8) : r; last = n; told = now_s(); tell(Progress::Loading, n, rate); };
        while (have < f.size) {
            std::string status; const int code = run_loader(url, part, status, watch); const uint64_t now = size_of(part); if (now > have) failed = 0;
            have = now; if (have >= f.size || !code) break;
            if (code == 23) throw Stopped("ディスクに書き込めませんでした。空きを増やしてからもう一度始めると、続きから進みます。");
            if (code == 60) throw Stopped("配布元が本物かどうかを確かめられなかったので、やめました。PCの日付と時刻が正しいか見てください。");
            if (status == "401" || status == "403" || status == "404") throw Stopped("配布元に断られました(" + status + ")。公開が終わったか、配布元のページで手続きが必要です。\n  " + url);
            if (status == "416" || code == 33) { fs::remove(fs_path(part)); have = 0; }  // cannot be continued
            if (++failed == 12) throw Stopped("ダウンロードを続けられませんでした。インターネットにつながるときにもう一度始めると、続きから進みます。");
            for (const double until = now_s() + std::min(30, 2 << failed); now_s() < until;) { tell(Progress::Waiting, have, 0); std::this_thread::sleep_for(std::chrono::milliseconds(500)); }
        }
        tell(Progress::Loading, have, rate); double shown = 0;
        if (have == f.size && (f.sha256.empty() || sha256(part, [&](uint64_t at) { if (at < f.size && now_s() - shown < 0.5) return; shown = now_s(); tell(Progress::Checking, at, 0); }) == f.sha256)) { fs::rename(fs_path(part), fs_path(to)); return; }
        fs::remove(fs_path(part)); if (broken) throw Stopped("届いたファイルが、配布元が示すものと2回とも違っていました。使わずに消しました。時間をおいて、もう一度試してください。");
        tell(Progress::Broken, 0, 0);
    }
}
}  // namespace

uint64_t size_of(const std::string& path) { try { File f; f.open(path); return f.size(); } catch (const std::exception&) { return 0; } }  // of an open file, too, which a look into the folder would not give on Windows
std::string packed_name(const std::string& path) { const std::string s = path.substr(0, path.size() - 5); return s.substr(0, s.rfind("-00001-of-")) + ".mkp"; }
std::vector<std::string> pieces(const std::string& path) {
    const size_t p = path.rfind("-of-"); const int n = p == std::string::npos || p < 6 || path.size() != p + 14 || path[p - 6] != '-' ? 0 : std::atoi(path.c_str() + p + 4); if (n < 1 || n > 999) return {path};
    std::vector<std::string> r; for (int i = 1; i <= n; i++) { char b[16]; std::snprintf(b, sizeof b, "%05d", i); r.push_back(path.substr(0, p - 5) + b + path.substr(p)); }
    return r;
}
std::string Source::name() const { const std::string s = packed_name(file_name(files.at(0).path)); return s.substr(0, s.size() - 4); }

std::vector<Source> look_up(std::string url) {
    for (const std::string& h : {hub(), std::string("https://huggingface.co"), std::string("huggingface.co")}) if (url.rfind(h + "/", 0) == 0) { url = url.substr(h.size() + 1); break; }
    url = from_address(url.substr(0, url.find_first_of("?#"))); std::vector<std::string> w; for (size_t a = 0; a < url.size();) { size_t e = std::min(url.find('/', a), url.size()); if (e > a) w.push_back(url.substr(a, e - a)); a = e + 1; }
    if (w.size() < 2 || url.find(':') != std::string::npos) throw Stopped("https://huggingface.co/ で始まる、モデルのページのアドレスを入力してください。");
    std::string path; for (size_t i = 4; i < w.size(); i++) path += (i > 4 ? "/" : "") + w[i];
    Source s; s.repo = w[0] + "/" + w[1]; std::string got; if (run_loader(hub() + "/api/models/" + in_address(s.repo + "/revision/" + (w.size() > 3 ? w[3] : "main")) + "?blobs=true", "", got, [] {})) throw Stopped("モデルのページを読めませんでした。アドレスと、インターネットのつながりを確かめてください。");
    const Json j = Json::parse(got); s.commit = j.str("sha"); if (const Json* g = j.find("gated"); g && (g->b || g->type == Json::String)) throw Stopped("このモデルは、配布元のページでの手続きが必要なため、ここからはダウンロードできません。");
    if (const Json* c = j.find("cardData")) s.licence = c->str("license");
    if (const Json* g = j.find("gguf")) if (const std::string a = g->str("architecture"); !a.empty()) { const auto& k = known_architectures(); if (std::find(k.begin(), k.end(), a) == k.end()) throw Stopped("この種類のモデル(" + a + ")は、まだ使えません。"); }
    std::vector<Remote> all; if (const Json* l = j.find("siblings")) for (const Json& x : l->a) { const Json* h = x.find("lfs"); all.push_back({x.str("rfilename"), (uint64_t)x.num("size"), h ? h->str("sha256") : ""}); }
    std::vector<Source> found;
    for (auto& f : all) {
        const auto p = pieces(f.path); if (!ends_with(f.path, ".gguf") || p[0] != f.path || f.path.find("mmproj") != std::string::npos || (!path.empty() && std::find(p.begin(), p.end(), path) == p.end() && f.path.rfind(path + "/", 0) != 0)) continue;
        Source c = s; for (auto& x : p) for (auto& y : all) if (y.path == x) c.files.push_back(y);
        if (c.files.size() == p.size() && c.bytes()) { c.packed = c.bytes() * 3 / 2; found.push_back(c); }  // seldom more than a third is added
    }
    if (found.empty()) throw Stopped("GGUF形式のファイルが見つかりませんでした。");
    std::sort(found.begin(), found.end(), [](auto& a, auto& b) { return a.bytes() < b.bytes(); }); return found;
}

uint64_t loaded_before(const Source& s, const std::string& folder) { uint64_t n = 0; for (auto& f : s.files) { const std::string p = in_folder(folder, f); n += std::min(f.size, std::max(size_of(p), size_of(p + ".part"))); } return n; }
uint64_t space_needed(const Source& s, const std::string& folder) { return s.bytes() + s.packed + kSpare - loaded_before(s, folder) - std::min(s.packed, size_of(utf8(fs_path(folder) / fs_path(s.name() + ".mkp.part")))); }
std::vector<std::string> download(const Source& s, const std::string& folder, const Tell& tell) {
    std::vector<std::string> r; uint64_t before = 0; const uint64_t all = s.bytes();
    for (auto& f : s.files) {
        r.push_back(in_folder(folder, f));
        download_file(hub() + "/" + in_address(s.repo + "/resolve/" + s.commit + "/" + f.path), f, r.back(), [&](Progress::Step step, uint64_t n, double rate) { if (step == Progress::Checking) tell({step, n, f.size, 0}); else tell({step, before + n, all, rate}); });
        before += f.size;
    }
    return r;
}

std::string convert(const std::vector<std::string>& files, bool ours, const Tell& tell) {
    const std::string out = packed_name(files.at(0)), part = out + ".part"; double told = 0; uint64_t all = 0; for (auto& f : files) all += size_of(f);
    try {
        write_pack(files, part, (int)std::thread::hardware_concurrency(), [&](double x) { if (x < 1 && now_s() - told < 0.5) return; told = now_s(); tell({Progress::Converting, uint64_t(x * all), all, 0}); });
    } catch (...) { std::error_code ec; fs::remove(fs_path(part), ec); throw; }
    fs::rename(fs_path(part), fs_path(out)); if (!ours) return out;
    std::string needed; { File f; f.open(out); needed = read_pack_dir(f).ngram_file; }
    for (auto& f : files) if (utf8(fs_path(f).filename()) != needed) fs::remove(fs_path(f));
    return out;
}

bool takes_large_files(const std::string& folder) {
    const fs::path t = fs_path(folder) / "size-test"; std::error_code ec, gone; std::ofstream(t).close(); fs::resize_file(t, uint64_t(5) << 30, ec); fs::remove(t, gone); return !ec;
}
std::string default_folder() {
    const fs::path here = fs::current_path(); std::error_code ec; fs::create_directories(here / "models", ec); bool elsewhere = !!ec;  // folders that OneDrive copies are no place for models: it would send them to its servers
    for (const char* k : {"OneDrive", "OneDriveConsumer", "OneDriveCommercial"}) if (const char* v = std::getenv(k)) { const auto r = here.lexically_relative(v); elsewhere |= !r.empty() && *r.begin() != ".."; }
    const char *local = std::getenv("LOCALAPPDATA"), *home = std::getenv("HOME"); if (!elsewhere || (!local && !home)) return utf8(here / "models");
    return utf8((local ? fs::path(local) : fs::path(home) / ".local" / "share") / "modelkaizo" / "models");
}

}  // namespace mk
