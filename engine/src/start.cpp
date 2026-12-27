#include "start.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <future>
#include <sstream>
#include <vector>

#include "door.h"
#include "hub.h"
#include "kernels.h"
#include "models_here.h"
#include "other_model.h"
#include "pc_limits.h"
#include "places.h"
#include "platform.h"
#include "server.h"
#include "update.h"

namespace fs = std::filesystem;
namespace mk {
namespace {
std::string size_text(uint64_t n) { char b[32]; std::snprintf(b, sizeof b, n < 999500000 ? "%.0fMB" : "%.1fGB", n / (n < 999500000 ? 1e6 : 1e9)); return b; }
std::string time_text(double s) { const int m = std::max(1, (int)(s / 60 + 0.99)); return m < 60 ? std::to_string(m) + "分" : std::to_string(m / 60) + "時間" + std::to_string(m % 60) + "分"; }
bool ends_with(const std::string& s, const std::string& e) { return s.size() >= e.size() && s.compare(s.size() - e.size(), e.size(), e) == 0; }

std::string ask(const std::string& question) {
    std::printf("%s", question.c_str()); std::fflush(stdout); std::string s; if (!read_line(s)) throw Stopped("\n入力がないので、ここで終わります。");
    const size_t a = s.find_first_not_of(" \t"), z = s.find_last_not_of(" \t"); return a == std::string::npos ? "" : s.substr(a, z - a + 1);
}
// For short answers: full-width letters, which Japanese keyboards may give, count as well.
std::string ask_short(const std::string& question) {
    std::string s = ask(question), r;
    for (size_t i = 0; i < s.size(); i++) {
        const auto c = [&](size_t k) { return i + k < s.size() ? (unsigned char)s[i + k] : 0; }; const int u = (c(1) & 63) << 6 | (c(2) & 63);
        if (c(0) == 0xEF && u >= 0xF01 && u <= 0xF5E) { r += (char)(u - 0xF01 + '!'); i += 2; } else r += s[i];
    }
    return r;
}
bool yes(const std::string& question) { const std::string s = ask_short(question + "\n  はい → y、いいえ → n を入力してEnter: "); return s == "y" || s == "Y" || s == "yes" || s == "はい"; }
bool agreed(const std::string& question) {  // to what is nearly always right
    for (;;) { const std::string s = ask_short(question + "\n  はい → そのままEnter、いいえ → n を入力してEnter: "); if (s.empty() || s == "y" || s == "Y" || s == "yes" || s == "はい") return true; if (s == "n" || s == "N" || s == "no" || s == "いいえ") return false; }
}
size_t ask_number(const std::string& question, size_t most) {
    for (;;) { const std::string s = ask_short(question); if (s.empty()) return 1; const int n = std::atoi(s.c_str()); if (n >= 1 && (size_t)n <= most) return (size_t)n; std::printf("  1から%dまでの数字を入力してください。\n", (int)most); }
}
// What people type, paste or drop on the window: perhaps with quotes, perhaps beginning with their home folder.
fs::path typed_path(std::string s) {
    if (s.size() > 1 && (s[0] == '"' || s[0] == '\'') && s.back() == s[0]) s = s.substr(1, s.size() - 2);
    if (const char* home = std::getenv("HOME"); home && s.rfind("~/", 0) == 0) s = home + s.substr(1);
    return fs::absolute(fs_path(s)).lexically_normal();
}

// One line for each step, written over as it goes on.
void show(const Progress& p) {
    static int step = -1; if (step >= 0 && step != p.step) std::printf("\n"); step = p.step;
    const double part = 100.0 * p.done / std::max<uint64_t>(1, p.all);
    if (p.step == Progress::Loading) {
        char speed[96] = "届きました"; if (p.done < p.all) std::snprintf(speed, sizeof speed, "毎秒%.1fMB  残り%s", p.rate / 1e6, p.rate > 1e4 ? ("約" + time_text((p.all - p.done) / p.rate)).c_str() : "不明");
        std::printf("\r  %5.1f%%  %s / %s  %s          ", part, size_text(p.done).c_str(), size_text(p.all).c_str(), speed);
    } else if (p.step == Progress::Waiting) std::printf("\r  接続が切れました。自動で続きから再開します…");
    else if (p.step == Progress::Changed) std::printf("  配布元のファイルが新しくなったので、最初からダウンロードします。");
    else if (p.step == Progress::Broken) std::printf("  届いたファイルが壊れていたので消しました。もう一度ダウンロードします。");
    else std::printf("\r  %s %3.0f%%   ", p.step == Progress::Checking ? "届いたファイルが正しいか確かめています" : "使える形に変換しています", part);
    std::fflush(stdout);
}

// What is still to be loaded of the file with which it sees pictures.
uint64_t eyes_to_load(const Source& s, const std::string& dir) { const std::string at = utf8(fs_path(dir) / "vision.gguf"); return fs::exists(fs_path(at)) ? 0 : s.eyes.size - std::min(s.eyes.size, size_of(at + ".part")); }
std::string ask_folder(const Source& s) {
    std::string dir = places::models();
    for (;;) {  // nothing is created before he says that the download may begin
        const std::string other = ask("\nモデルを置く場所(SSDをおすすめします): " + dir + "\n  ここでよければ、そのままEnter。変えるときは、フォルダを入力してEnter: "); if (!other.empty()) dir = utf8(typed_path(other));
        const std::string at = places::existing(dir); std::error_code ec; if (!fs::is_directory(fs_path(at), ec) || !places::writable(at)) { std::printf("  このフォルダには書き込めません。\n"); dir = places::models(); continue; }
        if (fs::exists(fs_path(dir) / fs_path(s.name() + ".mkp"))) return dir;
        const uint64_t need = space_needed(s, dir) + eyes_to_load(s, dir), room = fs::space(fs_path(at), ec).available;
        if (ec || room < need) { std::printf("  空きが足りません。あと%s必要ですが、いまの空きは%sです。\n  ファイルを整理するか、別のドライブのフォルダを入力してください。\n", size_text(need).c_str(), size_text(ec ? 0 : room).c_str()); continue; }
        if (need > uint64_t(5) << 30 && !takes_large_files(at)) { std::printf("  ここには大きなファイルを置けません(書き込めないフォルダか、FAT32形式のドライブです)。\n"); continue; }
        std::printf("  空きは%sあります。\n", size_text(room).c_str()); return dir;
    }
}

std::string from_hub(const Source& s) {
    for (;;) {
        const std::string dir = ask_folder(s), done = utf8(fs_path(dir) / fs_path(s.name() + ".mkp")); if (fs::exists(fs_path(done))) return done;
        const uint64_t all = s.bytes() + s.eyes.size, have = loaded_before(s, dir) + s.eyes.size - eyes_to_load(s, dir), rest = all - have;
        std::printf("\nこれからダウンロードするもの\n  モデル      %s\n  配布元      https://huggingface.co/%s\n  ライセンス  %s\n  大きさ      %s", s.name().c_str(), s.repo.c_str(), s.licence.empty() ? "記載なし(配布元のページを確かめてください)" : s.licence.c_str(), size_text(all).c_str());
        if (s.eyes.size) std::printf("(画像を見るためのファイル%sを含む)", size_text(s.eyes.size).c_str());
        if (have) std::printf("(うち%sは届いています)", size_text(have).c_str());
        std::printf("\n  時間の目安  毎秒10MBの回線で%s、毎秒50MBの回線で%s\n  ディスク    約%s使います\n", time_text(rest / 10e6).c_str(), time_text(rest / 50e6).c_str(), size_text(all).c_str());
        if (s.repo == kQwen4.repo) std::printf("  注意        研究用に、質問を断りにくくしたモデルです。危険な内容や誤った内容でも答えることがあります。\n              配布元は、ほかの人に使わせるなら別の安全策を加えるよう求めています。\n");
        std::printf("  届いた分から順に、使える形に変換して置きます。変換前のファイルのうち、いらないものは残しません。\n  途中で窓を閉じても、次は続きから始まります。\n");
        if (!yes("ダウンロードを始めますか?")) throw Stopped("やめました。何もダウンロードしていません。");
        std::error_code ec; const bool made = fs::create_directories(fs_path(dir), ec); if (ec) throw Stopped("このフォルダを作れませんでした: " + dir);
        std::vector<std::string> fresh; for (auto& f : s.files) if (const fs::path p = fs_path(f.path).filename(); !fs::exists(fs_path(dir) / p)) fresh.push_back(utf8(p));
        places::loading(dir, s.name() + ".mkp", fresh); models_here::loading(s, dir); std::printf("\n"); try { const std::string m = fetch(s, dir, show); std::printf("\n");
            if (eyes_to_load(s, dir)) try { std::printf("\n画像を見るためのファイル\n"); fetch_eyes(dir, show); std::printf("\n"); } catch (const std::exception& e) { std::printf("\n%s\n画像を見るためのファイルは、まだ届いていません。チャットはこのまま使えます。画面で画像を添付すると、続きからダウンロードできます。\n", e.what()); }
            return m; }
        catch (const NoSpace& e) { std::printf("\n\n%s\nファイルを整理するか、別のドライブのフォルダを選んでください。\n", e.what()); if (made) fs::remove(fs_path(dir), ec); }  // nothing large has been loaded yet
    }
}
std::string from_disk(const fs::path& path) {
    const std::string p = utf8(path); if (!fs::is_regular_file(path)) throw Stopped("ファイルが見つかりませんでした: " + p);
    if (ends_with(p, ".mkp")) return p;
    if (!ends_with(p, ".gguf")) throw Stopped("使えるのは、.gguf か .mkp で終わる名前のファイルです。");
    const auto files = pieces(p); for (auto& f : files) if (!fs::exists(fs_path(f))) throw Stopped("次のファイルも必要です: " + f);
    if (const std::string done = packed_name(files[0]); fs::exists(fs_path(done))) return done;
    uint64_t need = 0; for (auto& f : files) need += size_of(f) * 3 / 2;
    if (const uint64_t room = fs::space(path.parent_path()).available; room < need) throw Stopped("空きが足りません。変換に約" + size_text(need) + "必要ですが、いまの空きは" + size_text(room) + "です。");
    if (!yes("\n使える形に変換したものを、同じフォルダに作ります。元のファイルは消しません。始めますか?")) throw Stopped("やめました。");
    const std::string m = convert(files, false, show); std::printf("\n"); return m;
}

std::string choose() {
    std::vector<fs::path> ready; std::error_code ec; for (auto& e : fs::directory_iterator(fs_path(places::models()), ec)) if (e.path().extension() == ".mkp") ready.push_back(e.path());
    std::printf("\nどのモデルを使いますか?\n"); size_t n = 0; for (auto& p : ready) std::printf("  %d  %s(すぐに使えます)\n", (int)++n, utf8(p.stem()).c_str());
    std::printf("  %d  Qwen4-35B-A3B 無検閲版(標準のモデル。ダウンロード%s)\n  %d  ほかのモデル(Hugging Faceのページのアドレスか、このPCにあるファイルを指定します)\n", (int)n + 1, size_text(kQwen4.bytes() + kQwen4.eyes.size).c_str(), (int)n + 2);
    const size_t k = ask_number("番号を入力してEnter(そのままEnterなら1): ", n + 2);
    if (k <= n) return utf8(ready[k - 1]);
    if (k == n + 1) return from_hub(other_model::for_new(places::models()));
    const std::string s = ask("\nモデルのページのアドレス(https://huggingface.co/…)か、ファイルの場所(.gguf、.mkp)を入力してEnter: ");
    if (s.rfind("http", 0) != 0 && s.rfind("huggingface.co/", 0) != 0) return from_disk(typed_path(s));
    const auto found = look_up(s); if (found.size() == 1) return from_hub(found[0]);
    std::printf("\nこのページには%d種類のファイルがあります。大きいほど正確ですが、遅くなります。\n", (int)found.size());
    for (size_t i = 0; i < found.size(); i++) std::printf("  %2d  %7s  %s\n", (int)i + 1, size_text(found[i].bytes()).c_str(), found[i].name().c_str());
    return from_hub(found[ask_number("番号を入力してEnter: ", found.size()) - 1]);
}

}  // namespace

std::string chat_at(const std::string& url) { uint8_t r[32]; random_bytes(r, sizeof r); const std::string nobody = "X-Secret: " + hex(r, sizeof r); std::string s; if (run_program({"curl", "--disable", "-s", "--noproxy", "*", "--max-time", "2", "-H", nobody, url + "/api/status"}, "", s) == -1) run_program({"wget", "--no-hsts", "-q", "--no-proxy", "-T", "2", "-t", "1", "--header", nobody, "-O", "-", url + "/api/status"}, "", s); return s; }

std::string model_to_start(std::map<std::string, std::string>& options) {
    const places::Data at = places::data(); std::error_code ec; fs::create_directories(fs_path(at.folder), ec); if (ec) throw Stopped("データのフォルダを作れませんでした: " + at.folder);
    std::printf("データの場所  %s%s\n", at.folder.c_str(), at.why.empty() ? "" : ("\n              (" + at.why + "、ここに置きます)").c_str());
    static const auto before = at.old.empty() ? nullptr : std::make_unique<Claim>(at.old); const bool alone = places::claim() && (!before || *before);  // before: an earlier version may be running there
    if (alone) places::take_over();
    auto o = places::settings(); options.insert(o.begin(), o.end()); const int port = options.count("port") ? std::atoi(options["port"].c_str()) : 8080;
    if (!alone) {
        std::vector<std::future<std::string>> all; for (int p = port; p < port + kPorts; p++) all.push_back(std::async(std::launch::async, [p] { const std::string url = "http://127.0.0.1:" + std::to_string(p); return chat_at(url).find("\"kernels\"") != std::string::npos ? url : ""; }));  // at once, as one that does not answer takes 2 seconds
        for (auto& x : all) if (const std::string url = x.get(); !url.empty()) {
            const auto link = [&] { return url + "/#code=" + Door::leave(Door::profile(), Door::Own); }; open_browser(link()); std::printf("もう動いています。ブラウザで開いてください(1時間以内に1回だけ使えます)\n  %s\n", link().c_str()); return "";
        }
        throw Stopped("別の窓で準備をしているところです。その窓をご覧ください。");
    }
    if (places::fresh()) for (auto& e : places::earlier(Door::profile())) {
        update::asking(); const std::string what = e.model.empty() ? "会話" : e.chats.empty() ? "モデル" : "モデルと会話"; if (!agreed("\n前に使っていた" + what + "が見つかりました: " + e.at + "。これを使いますか?")) continue;
        while (!Claim(e.folder)) ask("  そのフォルダのmodelkaizoが動いています。その窓を閉じてからEnter: ");
        places::use(e); o = places::settings(); options.insert(o.begin(), o.end());
        std::printf("  元の場所に置いたまま使います。次のものは消さないでください。\n%s%s\n", e.model.empty() ? "" : ("    モデル  " + e.model + "\n").c_str(), e.chats.empty() ? "" : ("    会話    " + e.chats + "\n").c_str()); break;
    }
    limits::begin(options); const double total = total_ram_bytes() / 1e9, ram = options.count("ram") ? std::atof(options["ram"].c_str()) : usual_ram_bytes() / 1e9, room = available_ram_bytes() / 1e9; const std::string cpu = kernels().name;
    std::printf("CPU  %s(%s、%dコア)\nRAM  %.1fGB(空き%.1fGB)。最大で約%.1fGBを使います\n", cpu == "scalar" ? "動きますが、古い種類なのでとても遅くなります" : "問題ありません", cpu.c_str(), physical_cores(), total, room, ram);
    if (total < 7) std::printf("     RAMが少ないため、標準のモデルはとても遅いか、動かないことがあります。\n");
    if (room < ram) std::printf("     空きが少なめです。ほかのアプリを閉じると速くなります。\n");
    if (!models_here::settle()) { options["none"] = "1"; std::printf("モデルがありません。ブラウザの画面からダウンロードできます。\n"); return ""; }
    o = places::settings(); if (const std::string m = o["model"]; !m.empty()) { if (const std::string now = other_model::to_open(m); fs::exists(fs_path(now))) return now; std::printf("前に使ったモデルが見つかりません: %s\n", m.c_str()); }

    update::asking(); return choose();
}
std::string chats_to_open(const std::string& model, const std::map<std::string, std::string>& options) {
    const auto i = options.find("dir"); if (i == options.end()) return places::chats(model, false);
    const auto o = places::settings(); if (const auto k = o.find("dir"); k != o.end() && k->second == i->second && !fs::exists(fs_path(i->second))) throw Stopped("会話のフォルダが見つかりません: " + i->second + "\nドライブをつないでから、もう一度開いてください。新しい場所で始めるときは、" + places::settings_file() + " の dir= の行を消します。");
    return i->second;
}

void remember(const std::string& model, const std::string& chats) try {
    const auto o = places::settings(); const auto k = o.find("model"); const bool add = !chats.empty() && !o.count("dir"); const std::string m = utf8(fs::absolute(fs_path(model)).lexically_normal()); if (k != o.end() && k->second == m && !add) return;
    std::string kept, line; for (std::istringstream f(places::settings_text()); std::getline(f, line);) { while (!line.empty() && line.back() == '\r') line.pop_back(); if (line.rfind("model=", 0) != 0) kept += line + "\n"; }
    if (kept.empty()) kept = "# modelkaizoの設定です。このファイルを消すと、次に開いたときにモデルを選び直せます。\n# 使うRAMの上限(GB)を決めるときは、次の行の先頭の # を消して、数字を書き換えてください。\n#ram=5\n";
    if (add) kept += "dir=" + chats + "\n";
    kept += "model=" + (places::inside(m) ? utf8(fs_path(m).lexically_relative(fs_path(places::data().folder))) : m) + "\n";  // so that the folder can be moved with all that is in it
    places::keep_settings(kept);
} catch (const std::exception&) { std::printf("設定を保存できませんでした。次に開いたときも、同じことを聞きます。\n"); }
}  // namespace mk
