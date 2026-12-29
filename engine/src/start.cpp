#include "start.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <future>
#include <sstream>
#include <thread>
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
constexpr double kEnds = 10;  // seconds
std::string chat_at(const std::string& url) { uint8_t r[32]; random_bytes(r, sizeof r); const std::string nobody = "X-Secret: " + hex(r, sizeof r); std::string s; if (run_program({"curl", "--disable", "-s", "--noproxy", "*", "--max-time", "2", "-H", nobody, url + "/api/status"}, "", s) == -1) run_program({"wget", "--no-hsts", "-q", "--no-proxy", "-T", "2", "-t", "1", "--header", nobody, "-O", "-", url + "/api/status"}, "", s); return s; }

std::string model_to_start(std::map<std::string, std::string>& options) {
    const places::Data at = places::data(); std::error_code ec; fs::create_directories(fs_path(at.folder), ec); if (ec) throw Stopped("データのフォルダを作れませんでした: " + at.folder);
    std::printf("データの場所  %s%s\n", at.folder.c_str(), at.why.empty() ? "" : ("\n              (" + at.why + "、ここに置きます)").c_str());
    static std::unique_ptr<Claim> before;  // an earlier version may be running there
    const auto mine = [&] { if (!at.old.empty() && !(before && *before)) before.reset(), before = std::make_unique<Claim>(at.old); return places::claim() && (!before || *before); };
    bool alone = mine();
    for (const double end = now_s() + kEnds; !alone; alone = mine()) {  // a program that runs there leads to its page; one that has just been closed can take a moment to end
        auto o = options; { const auto kept = places::settings(); o.insert(kept.begin(), kept.end()); } const int port = o.count("port") ? std::atoi(o["port"].c_str()) : 8080;
        std::vector<std::future<std::string>> all; for (int p = port; p < port + kPorts; p++) all.push_back(std::async(std::launch::async, [p] { const std::string url = "http://127.0.0.1:" + std::to_string(p); return chat_at(url).find("\"kernels\"") != std::string::npos ? url : ""; }));  // at once, as one that does not answer takes 2 seconds
        for (auto& x : all) if (const std::string url = x.get(); !url.empty()) {
            const auto link = [&] { return url + "/#code=" + Door::leave(Door::profile(), Door::Own); }; open_browser(link()); std::printf("もう動いています。ブラウザで開いてください(1時間以内に1回だけ使えます)\n  %s\n", link().c_str()); return "";
        }
        if (now_s() > end) throw Stopped("別の窓で準備をしているところです。その窓をご覧ください。");
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }
    places::take_over(); auto o = places::settings(); options.insert(o.begin(), o.end());
    if (const auto all = places::fresh() && !options.count("new") ? places::earlier(Door::profile()) : std::vector<places::Earlier>(); !all.empty()) {
        const auto& e = all[0]; std::printf("\n前に使っていた%sを、続けて使います: %s\n", e.model.empty() ? "会話" : e.chats.empty() ? "モデル" : "モデルと会話", e.at.c_str());
        for (bool said = false; !Claim(e.folder); std::this_thread::sleep_for(std::chrono::milliseconds(500))) if (!said) { said = true; update::asking(); std::printf("  そのフォルダのmodelkaizoが動いています。その窓を閉じると、ここで始まります。\n"); std::fflush(stdout); }
        places::use(e); o = places::settings(); options.insert(o.begin(), o.end());
        std::printf("  元の場所に置いたまま使います。次のものは消さないでください。\n%s%s\n", e.model.empty() ? "" : ("    モデル  " + e.model + "\n").c_str(), e.chats.empty() ? "" : ("    会話    " + e.chats + "\n").c_str());
    }
    limits::begin(options); const double total = total_ram_bytes() / 1e9, ram = options.count("ram") ? std::atof(options["ram"].c_str()) : usual_ram_bytes() / 1e9, room = available_ram_bytes() / 1e9; const std::string cpu = kernels().name;
    std::printf("CPU  %s(%s、%dコア)\nRAM  %.1fGB(空き%.1fGB)。最大で約%.1fGBを使います\n", cpu == "scalar" ? "動きますが、古い種類なのでとても遅くなります" : "問題ありません", cpu.c_str(), physical_cores(), total, room, ram);
    if (total < 7) std::printf("     RAMが少ないため、標準のモデルはとても遅いか、動かないことがあります。\n");
    if (room < ram) std::printf("     空きが少なめです。ほかのアプリを閉じると速くなります。\n");
    if (models_here::settle()) { o = places::settings(); if (const std::string now = other_model::to_open(o["model"]); fs::exists(fs_path(now))) return now; }
    options["none"] = "1"; std::printf("モデルがありません。ブラウザの画面で選んで、ダウンロードできます。\n"); return "";
}
std::string chats_to_open(const std::string& model, const std::map<std::string, std::string>& options) {
    const auto i = options.find("dir"); if (i == options.end()) return places::chats(model, false);
    const auto o = places::settings(); if (const auto k = o.find("dir"); k != o.end() && k->second == i->second && !fs::exists(fs_path(i->second))) throw Stopped("会話のフォルダが見つかりません: " + i->second + "\nドライブをつないでから、もう一度開いてください。新しい場所で始めるときは、" + places::settings_file() + " の dir= の行を消します。");
    return i->second;
}

void remember(const std::string& model, const std::string& chats) try {
    const auto o = places::settings(); const auto k = o.find("model"); const bool add = !chats.empty() && !o.count("dir"); const std::string m = utf8(fs::absolute(fs_path(model)).lexically_normal()); if (k != o.end() && k->second == m && !add) return;
    std::string kept, line; for (std::istringstream f(places::settings_text()); std::getline(f, line);) { while (!line.empty() && line.back() == '\r') line.pop_back(); if (line.rfind("model=", 0) != 0) kept += line + "\n"; }
    if (kept.empty()) kept = "# modelkaizoの設定です。このファイルを消すと、設定が最初の状態に戻ります。モデルは画面で替えられます。\n# 使うRAMの上限(GB)を決めるときは、次の行の先頭の # を消して、数字を書き換えてください。\n#ram=5\n";
    if (add) kept += "dir=" + chats + "\n";
    kept += "model=" + (places::inside(m) ? utf8(fs_path(m).lexically_relative(fs_path(places::data().folder))) : m) + "\n";  // so that the folder can be moved with all that is in it
    places::keep_settings(kept);
} catch (const std::exception&) { std::printf("設定を保存できませんでした。\n"); }
}  // namespace mk
