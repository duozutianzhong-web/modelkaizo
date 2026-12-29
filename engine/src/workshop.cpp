#include "workshop.h"

#include <algorithm>
#include <chrono>
#include <mutex>
#include <thread>

#include "places.h"
#include "platform.h"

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

// STAND-IN until the machine is there, so that the chat and the page can be built: it computes nothing and says so in its output.
struct Workshop::Inside {
    mutable std::mutex m; std::mutex one; State s; std::function<void(uint64_t)> lend; std::string typed; bool ended = false; std::thread making; std::atomic<bool> leave{false};
};
Workshop::Workshop(std::string, std::function<void(uint64_t)> lend) : in_(std::make_unique<Inside>()) {
    in_->lend = std::move(lend); in_->s.is = "none"; in_->s.rules = kept();
    in_->s.parts = {{"cpp", "C++", "g++ でC++のプログラムを作って動かします。", 200000000, false}, {"node", "Node.js", "JavaScriptのプログラムを動かします。", 60000000, false}, {"science", "計算とグラフ", "Pythonの numpy と matplotlib。", 150000000, false}, {"git", "git", "変更の記録を扱います。", 15000000, false}};
}
Workshop::~Workshop() { in_->leave = true; if (in_->making.joinable()) in_->making.join(); }
Workshop::State Workshop::state() const { std::lock_guard l(in_->m); return in_->s; }
Json Workshop::told() const {
    const State s = state(); Json p = Json::array(); for (auto& x : s.parts) p.a.push_back(Json::object({{"id", x.id}, {"title", x.title}, {"about", x.about}, {"bytes", double(x.bytes)}, {"there", x.there}}));
    return Json::object({{"is", s.is}, {"what", s.what}, {"done", s.done}, {"disk", double(s.disk)}, {"parts", p}, {"rules", told_of(s.rules)}});
}
void Workshop::change(const Json& rules) { std::lock_guard l(in_->m); const auto r = changed(in_->s.rules, rules); keep(r); in_->s.rules = r; }
void Workshop::make(const std::string& part) {
    std::lock_guard l(in_->m); if (in_->s.is == "making") return; if (in_->making.joinable()) in_->making.join();
    in_->s.is = "making"; in_->s.what = "仮想PCを用意しています"; in_->s.done = 0;
    in_->making = std::thread([this, part] {
        for (int i = 1; i <= 20 && !in_->leave; i++) { std::this_thread::sleep_for(std::chrono::milliseconds(150)); std::lock_guard k(in_->m); in_->s.done = i / 20.0; }
        std::lock_guard k(in_->m); in_->s.is = "ready"; in_->s.what.clear(); in_->s.disk = 60000000; for (auto& p : in_->s.parts) if (p.id == part) p.there = true;
    });
}
void Workshop::reset() {}
void Workshop::remove() { std::lock_guard l(in_->m); if (in_->s.is == "making") throw std::runtime_error("用意が終わるまでお待ちください。"); in_->s.is = "none"; in_->s.disk = 0; for (auto& p : in_->s.parts) p.there = false; }
Workshop::Outcome Workshop::run(const Job& job, const Live& live, const std::atomic<bool>& stop) {
    std::lock_guard one(in_->one); Outcome r; { std::lock_guard l(in_->m); if (in_->s.is != "ready") { r.why = "仮想PCはまだ用意されていません。"; return r; } in_->s.is = "running"; }
    const double from = now_s(); const auto say = [&](const std::string& s) { r.out += s; if (live) live(false, s); };
    say("(代用品です。何も実行していません)\n" + job.command + "\n"); for (int i = 0; i < 10 && !stop; i++) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    r.stopped = stop; r.code = stop ? 137 : 0; r.seconds = now_s() - from; std::lock_guard l(in_->m); in_->s.is = "ready"; return r;
}
void Workshop::type(std::string_view) {}
void Workshop::end_input() {}
void Workshop::resize(int, int) {}
void Workshop::rest() {}

}  // namespace mk
