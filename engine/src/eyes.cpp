#include "eyes.h"

#include <cstdio>
#include <filesystem>
#include <mutex>
#include <stdexcept>
#include <thread>

#include "hub.h"
#include "places.h"
#include "platform.h"
#include "update.h"
#include "way.h"

namespace fs = std::filesystem;
namespace mk::eyes {
namespace {
struct { std::mutex m; std::string folder, step, why; double done = 0, left = 0; uint64_t got = 0; bool stop = false; } s;

bool known(const std::string& model) { const std::string n = utf8(fs_path(model).filename()); return kQwen4.eyes.size && (n == kQwen4.name() + ".mkp" || n.starts_with("Qwen4-35B-A3B")); }  // the same for all forms of it
void run() {
    try {
        Way way(kQwen4.eyes.size, kQwen4.eyes.size, 0); fetch_eyes(s.folder, [&](const Progress& p) { std::lock_guard<std::mutex> l(s.m); if (s.stop) throw Stopped(""); s.step = p.step == Progress::Checking ? "checking" : "loading"; way.at(p, now_s()); s.done = way.done; s.left = way.left; s.got = way.got; });
        std::lock_guard<std::mutex> l(s.m); s.step = update::again("画像を見られるようにして、始め直します。") ? "waiting" : "later";
    } catch (const std::exception& e) { std::lock_guard<std::mutex> l(s.m); s.step = "offered"; s.why = s.stop ? "" : why_not(e); }
    places::arriving--;
}
}  // namespace

void opened(const std::string& model, bool missing, const std::string& why) {
    std::lock_guard<std::mutex> l(s.m); s.why = why; if (!why.empty()) s.step = "unfit"; else if (missing && known(model)) { s.step = "offered"; s.folder = utf8(fs::absolute(fs_path(model)).parent_path()); }
}
std::optional<Json> state() {
    std::lock_guard<std::mutex> l(s.m); if (s.step.empty()) return {};
    Json j = Json::object({{"step", s.step}, {"size", double(kQwen4.eyes.size)}}); if (s.step == "loading" || s.step == "checking") { j.set("done", s.done); j.set("got", double(s.got)); if (s.left > 0) j.set("left", s.left); } if (!s.why.empty()) j.set("why", s.why); return j;
}
void change(const Json& wish) {
    const Json* load = wish.find("load"); std::lock_guard<std::mutex> l(s.m); if (!load || load->type != Json::Bool || s.step.empty() || s.step == "unfit") throw std::runtime_error("いまは、画像を見るためのファイルをダウンロードできません。");
    if (!load->b) { s.stop = true; return; }
    if (s.step != "offered") { if (s.step != "waiting" && s.step != "later") s.stop = false; return; }
    std::error_code ec; const uint64_t have = size_of(s.folder + "/vision.gguf.part"), need = kQwen4.eyes.size - std::min(have, kQwen4.eyes.size) + (uint64_t(200) << 20), room = fs::space(fs_path(s.folder), ec).available;  // some is left for the conversations
    if (!ec && room < need) { char b[64]; std::snprintf(b, sizeof b, "あと%.1fGB必要ですが、いまの空きは%.1fGBです。", need / 1e9, room / 1e9); throw std::runtime_error(std::string("ディスクの空きが足りません。") + b); }
    s.step = "loading"; s.done = s.left = 0; s.got = have; s.why.clear(); s.stop = false; places::arriving++; std::thread(run).detach();
}
}  // namespace mk::eyes
