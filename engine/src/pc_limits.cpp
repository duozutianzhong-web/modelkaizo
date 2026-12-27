#include "pc_limits.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <stdexcept>
#include <vector>

#include "places.h"
#include "platform.h"
#include "update.h"

namespace mk::limits {
namespace {
struct Limit { std::string name, called, unit; double least = 0, most = 0, usual = 0, now = 0; bool whole = false, given = false, again = false; };  // whole: only whole numbers; again: a change needs a new start
struct {
    std::mutex m; bool fixed = true; std::string step, why; std::map<std::string, std::string> tried; std::function<void(int)> threads;
    std::vector<Limit> all{{.name = "ram", .called = "メモリ", .unit = "GB", .again = true}, {.name = "threads", .called = "CPU", .unit = "コア", .whole = true}};  // named as in the settings
} s;
constexpr const char* kUsual = "auto";

double tenths(double v) { return std::round(v * 10) / 10; }
std::string text(const Limit& l, double v) { char b[32]; std::snprintf(b, sizeof b, l.whole ? "%.0f" : "%.1f", v); return b; }
double free_ram() { return std::floor(double(available_ram_bytes() + rss_bytes()) / 1e8) / 10; }
}  // namespace

void given(const std::map<std::string, std::string>& options, bool guided) { s.fixed = !guided; for (auto& l : s.all) l.given = options.count(l.name) != 0; }

void begin(std::map<std::string, std::string>& options) try {
    const auto o = places::settings(); std::map<std::string, std::string> to, tried; std::string failed; bool bad = false;
    for (auto& l : s.all) {
        if (const auto i = o.find("tried-" + l.name); i != o.end()) { bad = true; to["tried-" + l.name] = ""; if (i->second != kUsual) failed += (failed.empty() ? "" : "、") + l.called + " " + i->second + l.unit; }
        if (const auto i = o.find("new-" + l.name); i != o.end()) { to["new-" + l.name] = ""; if (!l.given) tried[l.name] = to["tried-" + l.name] = i->second; }
    }
    if (to.empty()) return;
    places::change_settings(to); s.tried = tried; for (auto& [k, v] : tried) if (v == kUsual) options.erase(k); else options[k] = v;
    if (bad) { s.why = "新しい上限" + (failed.empty() ? "" : "(" + failed + ")") + "では始められなかったので、元の値に戻しました。"; update::same_version(); std::printf("%s\n", s.why.c_str()); }
} catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); }  // then nothing is tried

void opened(Model& m, const std::function<void(int)>& threads) {
    std::lock_guard<std::mutex> g(s.m); s.threads = threads; const uint64_t least = m.need().least, usual = usual_ram_bytes(); Limit &ram = s.all[0], &cpu = s.all[1];
    ram.now = tenths(m.opt.ram / 1e9); ram.least = std::ceil(least / 1e8) / 10; ram.usual = tenths((usual < least ? usual_ram_bytes(least) : usual) / 1e9);
    ram.most = std::max({std::floor(total_ram_bytes() * 0.75 / 1e8) / 10, ram.usual, ram.least});  // the rest is for the system and other programs
    cpu.now = m.pool.most(); cpu.least = 1; cpu.usual = physical_cores(); cpu.most = std::max(cpu.usual, cpu.now);
    if (!s.fixed && !cpu.given && m.opt.threads > 0) m.set_threads(m.opt.threads, true);  // the most it may take, not how many it has to
}
void works() {
    std::lock_guard<std::mutex> g(s.m); if (s.tried.empty()) return;
    std::map<std::string, std::string> to; for (auto& [k, v] : s.tried) { to["tried-" + k] = ""; to[k] = v == kUsual ? "" : v; }
    try { places::change_settings(to); s.tried.clear(); } catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); }
}

Json state() {
    std::lock_guard<std::mutex> g(s.m); Json j = Json::object({{"free", free_ram()}}); if (s.fixed) j.set("fixed", true); if (!s.step.empty()) j.set("step", s.step); if (!s.why.empty()) j.set("why", s.why);
    for (auto& l : s.all) { Json x = Json::object({{"now", l.now}, {"least", l.least}, {"most", l.most}, {"usual", l.usual}}); if (l.given) x.set("given", true); j.set(l.name.c_str(), x); }
    return j;
}
void change(const Json& wish) {
    std::lock_guard<std::mutex> g(s.m); std::map<std::string, std::string> to, next; bool again = false; int threads = 0;
    if (s.fixed) throw std::runtime_error("serveで動かしているときは、起動するときの --ram と --threads で決めます。");
    if (s.step == "waiting") throw std::runtime_error("前の変更で、始め直すのを待っているところです。");
    for (auto& l : s.all) if (const Json* j = wish.find(l.name)) {
        const bool usual = j->type == Json::Null; const double v = usual ? l.usual : j->type == Json::Number ? j->n : NAN;
        if (l.given) throw std::runtime_error(l.called + "の上限は、起動するときの --" + l.name + " で決まっています。変えるときは、それを外して開き直してください。");
        if (!usual && (!(v >= l.least - 1e-6 && v <= l.most + 1e-6) || (l.whole && v != std::floor(v)))) throw std::runtime_error(l.called + "の上限は、" + text(l, l.least) + "から" + text(l, l.most) + l.unit + "までの数字で選んでください。");
        const bool other = std::fabs(v - l.now) > 0.04; if (const double free = free_ram(); other && l.again && !usual && v > l.now && v > free) throw std::runtime_error("いま使えるメモリは約" + text(l, free) + "GBです。ほかのアプリを閉じるか、もっと少なくしてください。");
        next["new-" + l.name] = usual ? kUsual : text(l, v); to[l.name] = usual ? "" : text(l, v); to["new-" + l.name] = ""; if (other && l.again) again = true; else if (other) threads = (int)v;
    }
    if (next.empty()) throw std::runtime_error("変えるものがありません。");
    s.why.clear(); if (again) { places::change_settings(next); s.step = update::again("使う量の上限を変えて、始め直します。") ? "waiting" : "later"; return; }
    places::change_settings(to); if (wish.find("ram")) s.step.clear();
    if (threads) { s.threads(threads); s.all[1].now = threads; }
}
}  // namespace mk::limits
