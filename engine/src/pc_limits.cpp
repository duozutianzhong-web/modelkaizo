#include "pc_limits.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <vector>

#include "graphics.h"
#include "places.h"
#include "platform.h"
#include "update.h"

namespace mk::limits {
namespace {
struct Limit { std::string name, called, unit; double least = 0, most = 0, usual = 0, now = 0; bool whole = false, given = false, again = false; };  // whole: only whole numbers; again: a change needs a new start
constexpr int kReads = 4; int reads(int tokens) { return tokens < 512 ? 0 : tokens < 1024 ? 1 : tokens < 2048 ? 2 : 3; }  // the longer a text, the faster each token of it: like is compared with like
struct Speeds { double writing = 0, tokens[kReads] = {}, seconds[kReads] = {}; double reading(int i) const { return seconds[i] > 0 ? tokens[i] / seconds[i] : 0; } };
struct {
    std::mutex m; bool fixed = true; std::string step, why; std::map<std::string, std::string> tried; std::function<void(int)> threads;
    std::vector<Limit> all{{.name = "ram", .called = "メモリ", .unit = "GB", .again = true}, {.name = "threads", .called = "CPU", .unit = "コア", .whole = true}, {.name = "gpu", .called = "GPU", .unit = "GB", .least = graphics::kLeast, .again = true}, {.name = "spare", .called = "空いているメモリの利用", .unit = "", .again = true}};  // named as in the settings
    bool spare = false; double file = 0;  // whether the model was opened so, and how large its file is
    bool left = false;  // the next start is without the card
    bool on = false, ready = false, looked = false, offered = false; double used = 0; std::string no_card, was, say, view; graphics::Card card; int number = -1;  // on: the model is there; no_card: why there is none; was: gpu= before what is tried now; view: how far the model sees if that is not far. say: what there is to say while it is being left
    bool judged = false, first = false;  // judged: this card, as it is used now, is not slower. first: it is wanted, but the speed without it has to be known before
    double before = 0, seconds = 0; int warm = 0, tokens = 0;  // speed without the card, and what has been written since the start
    Speeds without, now; double would = 0, took = 0; int read = 0;  // the same with reading; with the card: seconds that all of it would have taken without, that it took, and tokens read of these
} s;
Limit& gpu() { return s.all[2]; }
bool counts(const Limit& l) { return &l < &gpu(); }  // a number from least to most
constexpr const char *kUsual = "auto", *kWay = "2";  // kWay: goes up when so much else is computed on the card that old comparisons count no more
constexpr int kWarm = 100, kCompared = 200, kRead = 2048;  // tokens: until the experts that are needed have come in, which would count against the card; to be judged by

double tenths(double v) { return std::round(v * 10) / 10; }
std::string text(const Limit& l, double v) { char b[32]; std::snprintf(b, sizeof b, l.whole ? "%.0f" : "%.1f", v); return b; }
// The speeds without the card, as the start with it wants them.
void keep_speeds(std::map<std::string, std::string>& to) {
    char b[32]; std::snprintf(b, sizeof b, "%.2f", s.tokens / s.seconds); to["gpu-before"] = b;
    std::string all = b; bool any = false; for (int k = 0; k < kReads; k++) { any |= s.now.reading(k) > 0; std::snprintf(b, sizeof b, " %.2f", s.now.reading(k)); all += b; } if (any) to["gpu-read"] = all;
}
double free_ram() { return std::floor(double(available_ram_bytes() + rss_bytes()) / 1e8) / 10; }
}  // namespace

void given(const std::map<std::string, std::string>& options, bool guided) { s.fixed = !guided; for (auto& l : s.all) l.given = options.count(l.name) != 0; if (const auto i = options.find("gpu-card"); i != options.end()) s.number = std::atoi(i->second.c_str()); }

void begin(std::map<std::string, std::string>& options) try {
    const auto o = places::settings(); std::map<std::string, std::string> to, tried; std::string failed; bool bad = false, was_on = false;  // was_on: the last start was with the card, as before
    for (auto& l : s.all) {
        if (const auto i = o.find("tried-" + l.name); i != o.end()) { to["tried-" + l.name] = ""; if (&l == &gpu() && o.count("gpu") && o.at("gpu") == i->second) { was_on = true; continue; } bad = true; if (i->second != kUsual) failed += (failed.empty() ? "" : "、") + l.called + (i->second == "on" ? "" : " " + i->second + l.unit); }
        if (const auto i = o.find("new-" + l.name); i != o.end()) { to["new-" + l.name] = ""; if (!l.given) tried[l.name] = to["tried-" + l.name] = i->second; }
    }
    if (const auto i = o.find("gpu-before"); i != o.end()) s.before = std::atof(i->second.c_str());
    if (const auto i = o.find("gpu-good"); i != o.end()) s.judged = i->second == kWay;
    if (const auto i = o.find("gpu-read"); i != o.end()) { std::istringstream f(i->second); f >> s.without.writing; for (int k = 0; k < kReads; k++) if (double v; f >> v && v > 0) s.without.tokens[k] = v, s.without.seconds[k] = 1; }
    if (const auto i = o.find("gpu-why"); i != o.end()) { s.why = i->second; to["gpu-why"] = ""; }
    if (const auto i = o.find("gpu"); i != o.end() && !gpu().given) {
        s.was = i->second; if (was_on && !bad) { to["gpu"] = to["gpu-before"] = to["gpu-read"] = to["gpu-good"] = s.was = ""; options.erase("gpu"); s.before = 0; s.without = {}; s.why = "GPUを使って始められなかったので、GPUを使わずに始めました。"; std::printf("%s\n", s.why.c_str()); }
        else if (i->second != "off" && !tried.count("gpu") && s.before <= 0 && !s.judged) { s.first = true; options.erase("gpu"); s.why = "GPUを使うと速くなるかを比べるため、まずGPUを使わずに速さを測っています。測り終わると、GPUを使って始め直します。"; }
        else if (i->second != "off" && !tried.count("gpu")) tried["gpu"] = to["tried-gpu"] = i->second;
    }
    if (to.empty()) return;
    places::change_settings(to); s.tried = tried; for (auto& [k, v] : tried) if (v == kUsual) options.erase(k); else options[k] = v;
    if (bad) { s.why = "新しい上限" + (failed.empty() ? "" : "(" + failed + ")") + "では始められなかったので、元の値に戻しました。"; update::same_version(); std::printf("%s\n", s.why.c_str()); }
} catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); }  // then nothing is tried

bool card_given() { return gpu().given; }
void without_card(const std::string& why) {
    std::lock_guard<std::mutex> g(s.m); std::fprintf(stderr, "%s\n", why.c_str()); s.why = "GPUを使わずに始めました。" + graphics::in_words(why); std::printf("%s\n", s.why.c_str());
    if (const auto i = s.tried.find("gpu"); i != s.tried.end()) i->second = s.was.empty() ? kUsual : s.was;  // what was wished for is not kept, what was there before is: its memory can be free again next time
}
void opened(Model& m, const std::function<void(int)>& threads) {
    std::lock_guard<std::mutex> g(s.m); s.threads = threads; const uint64_t least = m.need().least, usual = usual_ram_bytes(); Limit &ram = s.all[0], &cpu = s.all[1];
    ram.now = tenths(m.opt.ram / 1e9); ram.least = std::ceil(least / 1e8) / 10; ram.usual = tenths((usual < least ? usual_ram_bytes(least) : usual) / 1e9);
    ram.most = std::max({std::floor(total_ram_bytes() * 0.75 / 1e8) / 10, ram.usual, ram.least});  // the rest is for the system and other programs
    s.spare = m.opt.spare; s.file = m.ws && m.ws->file().is_open() ? tenths(double(m.ws->file().size()) / 1e9) : 0; cpu.now = m.pool.most(); cpu.least = 1; cpu.usual = physical_cores(); cpu.most = std::max(cpu.usual, cpu.now);
    if (m.opt.hollow && m.opt.path.empty()) {  // no model: what the next one will get, not what the stand-in for it takes
        const auto o = places::settings(); const auto i = o.find("threads"); const int own = i == o.end() ? 0 : std::atoi(i->second.c_str()); if (ram.now <= 0) ram.now = ram.usual;
        ram.least = std::min(1.0, ram.usual); cpu.now = own > 0 ? own : cpu.usual; cpu.most = std::max(cpu.usual, cpu.now);
    }
    s.on = m.card != nullptr; if (s.on) { const auto& i = m.card->info(); s.card = {i.name, double(i.memory) / 1e9, double(i.free) / 1e9}; s.ready = s.looked = true; s.used = double(m.ws->card_bytes()) / 1e9; gpu().now = m.opt.card_memory ? double(m.opt.card_memory) / 1e9 : std::floor(s.card.free * 8) / 10; }
    s.view.clear(); if (m.shortened && m.opt.context < 32768) {
        const int64_t k = std::max<int64_t>(1, m.opt.context / 1000); const std::string many = k >= 10 ? std::to_string(k / 10) + "万" + (k % 10 ? std::to_string(k % 10) + "千" : "") : std::to_string(k) + "千";
        s.view = "メモリの上限が" + text(ram, ram.now) + "GBなので、一度に見渡せる長さを約" + many + "トークンにしました。" + (ram.now > ram.most - 0.05 ? "" : s.fixed || ram.given ? "起動するときの --ram を増やすと長くなります。" : "「設定」の「速さと使う量」でメモリの上限を上げると長くなります。"); std::printf("%s\n", s.view.c_str());
    }
    if (!s.fixed && !cpu.given && m.opt.threads > 0) m.set_threads(m.opt.threads, true);  // the most it may take, not how many it has to
}
void works() {
    std::lock_guard<std::mutex> g(s.m); if (s.tried.empty()) return;
    std::map<std::string, std::string> to; for (auto& [k, v] : s.tried) { to["tried-" + k] = ""; to[k] = v == kUsual ? "" : v; }
    try { places::change_settings(to); s.tried.clear(); } catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); }
}

Json state(bool look) {
    if (!look) { std::lock_guard<std::mutex> g(s.m); if (!s.offered && !s.looked && !s.on && !s.fixed && !gpu().given && s.tokens >= kCompared / 2) look = s.offered = true; }  // once, for the page to offer a card that is there
    if (bool on; look) { { std::lock_guard<std::mutex> g(s.m); on = s.on; } if (!on) { graphics::Card c; std::string why; const bool ready = graphics::look(s.number, c, why); std::lock_guard<std::mutex> g(s.m); s.card = c; s.ready = ready; s.no_card = why; s.looked = true; } }
    std::lock_guard<std::mutex> g(s.m); Json j = Json::object({{"free", free_ram()}}); if (s.fixed) j.set("fixed", true); if (!s.step.empty()) j.set("step", s.step); if (!s.why.empty()) j.set("why", s.why); if (!s.view.empty()) j.set("view", s.view);
    for (auto& l : s.all) if (counts(l)) { Json x = Json::object({{"now", l.now}, {"least", l.least}, {"most", l.most}, {"usual", l.usual}}); if (l.given) x.set("given", true); j.set(l.name.c_str(), x); }
#ifdef _WIN32
    const char* const system = "Windows";
#else
    const char* const system = "Linux";
#endif
    { Json x = Json::object({{"on", s.spare}, {"file", s.file}, {"system", system}}); if (s.all[3].given) x.set("given", true); j.set("spare", x); }
    Limit& l = gpu(); l.usual = std::max(l.least, std::floor(s.card.free * 8) / 10); l.most = std::max(l.usual, std::floor(s.card.memory * 10) / 10); Json x = Json::object({{"on", s.on}, {"ready", s.ready}, {"compared", s.on ? s.before > 0 : s.tokens >= kCompared / 2}});
    if (s.ready) for (auto& [k, v] : {std::pair<const char*, double>{"memory", s.card.memory}, {"free", s.card.free}, {"least", l.least}, {"most", l.most}, {"usual", l.usual}, {"now", s.on ? tenths(l.now) : l.usual}, {"used", s.used}}) x.set(k, v);
    if (s.ready) x.set("name", s.card.name); else if (s.looked) x.set("why", s.no_card); if (l.given) x.set("given", true); else if (s.ready && !s.on && !s.fixed && !s.first && s.step.empty() && s.tokens >= kCompared / 2) x.set("offer", true); j.set("gpu", x); return j;
}
void change(const Json& wish) {
    if (wish.find("gpu")) { std::unique_lock<std::mutex> g(s.m); const bool looked = s.looked; g.unlock(); if (!looked) state(true); }
    std::lock_guard<std::mutex> g(s.m); std::map<std::string, std::string> to, next; bool again = false; int threads = 0;
    if (s.fixed) throw std::runtime_error("serveで動かしているときは、起動するときの --ram と --threads で決めます。");
    if (s.step == "waiting") throw std::runtime_error("前の変更で、始め直すのを待っているところです。");
    for (auto& l : s.all) if (const Json* j = wish.find(l.name); j && counts(l)) {
        const bool usual = j->type == Json::Null; const double v = usual ? l.usual : j->type == Json::Number ? j->n : NAN;
        if (l.given) throw std::runtime_error(l.called + "の上限は、起動するときの --" + l.name + " で決まっています。変えるときは、それを外して開き直してください。");
        if (!usual && (!(v >= l.least - 1e-6 && v <= l.most + 1e-6) || (l.whole && v != std::floor(v)))) throw std::runtime_error(l.called + "の上限は、" + text(l, l.least) + "から" + text(l, l.most) + l.unit + "までの数字で選んでください。");
        const bool other = std::fabs(v - l.now) > 0.04; if (const double free = free_ram(); other && l.again && !usual && v > l.now && v > free) throw std::runtime_error("いま使えるメモリは約" + text(l, free) + "GBです。ほかのアプリを閉じるか、もっと少なくしてください。");
        next["new-" + l.name] = usual ? kUsual : text(l, v); to[l.name] = usual ? "" : text(l, v); to["new-" + l.name] = ""; if (other && l.again) again = true; else if (other) threads = (int)v;
    }
    if (const Json* j = wish.find("spare")) {
        const bool on = j->type == Json::Bool && j->b; if (s.all[3].given) throw std::runtime_error("空いているメモリの利用は、起動するときの --spare で決まっています。変えるときは、それを外して開き直してください。");
        if (j->type != Json::Bool && j->type != Json::Null) throw std::runtime_error("空いているメモリの利用は、オンかオフで選んでください。");
        next["new-spare"] = on ? "on" : kUsual; to["spare"] = on ? "on" : ""; to["new-spare"] = ""; again |= on != s.spare;
    }
    if (const Json* j = wish.find("gpu")) {
        Limit& l = gpu(); const bool off = j->type == Json::Null || (j->type == Json::Bool && !j->b), any = j->type == Json::Bool && j->b; const double v = j->type == Json::Number ? j->n : NAN;
        if (l.given) throw std::runtime_error("GPUは、起動するときの --gpu で決まっています。変えるときは、それを外して開き直してください。");
        if (!off && !s.ready) throw std::runtime_error(s.no_card.empty() ? "使えるGPUが見つかっていません。" : s.no_card);
        if (!off && !any && !(v >= l.least - 1e-6 && v <= l.most + 1e-6)) throw std::runtime_error("GPUのメモリの上限は、" + text(l, l.least) + "から" + text(l, l.most) + "GBまでの数字で選んでください。");
        if (!off && !any && v > s.card.free + 0.05) throw std::runtime_error("いま使えるGPUのメモリは約" + text(l, s.card.free) + "GBです。GPUを使っているほかのアプリを閉じるか、もっと少なくしてください。");
        const std::string to_be = off ? kUsual : any ? "on" : text(l, v); if (off ? s.on : !s.on || std::fabs((any ? l.usual : v) - l.now) > 0.04) again = true;
        next["new-gpu"] = to_be; to["gpu"] = off ? "" : to_be; to["new-gpu"] = "";
        if (off) next["gpu-before"] = to["gpu-before"] = next["gpu-read"] = to["gpu-read"] = "";
        else if (!s.on && s.tokens >= kCompared / 2) keep_speeds(next);
        s.first = false; next["gpu-good"] = to["gpu-good"] = "";
    }
    if (next.empty()) throw std::runtime_error("変えるものがありません。");
    s.why.clear(); if (again) { places::change_settings(next); s.step = update::again("使う量の上限を変えて、始め直します。") ? "waiting" : "later"; return; }
    places::change_settings(to); if (wish.find("ram") || wish.find("spare") || wish.find("gpu")) s.step.clear();
    if (threads) { s.threads(threads); s.all[1].now = threads; }
}
// With the lock held.
static std::string leave_card(const std::string& why) {
    if (gpu().given || s.fixed) return s.say = why + "GPUを使わないときは、--gpu を外して開き直してください。";
    try { places::change_settings({{"gpu", ""}, {"tried-gpu", ""}, {"gpu-before", ""}, {"gpu-read", ""}, {"gpu-good", ""}, {"gpu-why", why + "GPUを使わずに始め直しました。"}}); } catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); return why; }
    s.left = true; s.tried.erase("gpu"); s.why = why; s.step = update::again(why + "GPUを使わずに始め直します。") ? "waiting" : "later"; return s.say = s.step == "waiting" ? "" : why + "modelkaizoを開き直すと、GPUを使わずに始まります。";
}
void answered(int tokens, double seconds) {
    std::lock_guard<std::mutex> g(s.m); if (tokens < 8 || seconds <= 0 || !s.step.empty()) return;
    if (s.warm < kWarm) { s.warm += tokens; return; }
    if (s.on && s.without.writing > 0) s.would += tokens / s.without.writing, s.took += seconds;
    if (s.tokens > 4 * kCompared) s.tokens /= 2, s.seconds /= 2;  // rather what was lately
    s.tokens += tokens; s.seconds += seconds; if (s.tokens < kCompared) return;
    if (s.first) {
        std::map<std::string, std::string> to; keep_speeds(to); try { places::change_settings(to); } catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); return; }
        s.first = false; s.why.clear(); s.step = update::again("GPUを使わないときの速さを測ったので、GPUを使って始め直します。") ? "waiting" : "later"; return;
    }
    if (!s.on) return;
    if (s.before <= 0) {  // switched on before anything was measured: the next start does that
        if (!s.judged && !s.fixed && !gpu().given) s.judged = true, s.step = update::again("GPUを使うと速くなるかを比べるため、いちどGPUを使わずに始め直します。") ? "waiting" : "later";
        return;
    }
    const double before = s.before, now = s.tokens / s.seconds; s.before = 0; char b[160]; std::snprintf(b, sizeof b, "GPUを使うと遅くなりました(毎秒%.1fトークンから%.1fトークン)。", before, now);
    if (now < before * 0.95) leave_card(b); else try { s.judged = true; places::change_settings({{"gpu-before", ""}, {"gpu-good", kWay}}); } catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); }
}
// A card with room for few experts can write faster and yet read slower: a long text brings nearly all of them there. What counts is the time for both.
void has_read(int tokens, double seconds) {
    std::lock_guard<std::mutex> g(s.m); if (tokens < 256 || seconds <= 0 || !s.step.empty() || s.warm < kWarm) return;
    const int k = reads(tokens); if (!s.on) { s.now.tokens[k] += tokens; s.now.seconds[k] += seconds; return; }
    const double before = s.without.reading(k); if (before <= 0) return;
    s.would += tokens / before; s.took += seconds; if ((s.read += tokens) < kRead) return;
    s.without = {}; if (s.would < s.took * 0.95) { char b[200]; std::snprintf(b, sizeof b, "GPUを使うと、長い文章を読む時間も入れて%.0f秒かかりました。使わなければ約%.0f秒です。", s.took, s.would); leave_card(b); }
    else try { places::change_settings({{"gpu-read", ""}}); } catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); }
}
std::string card_failed(const std::string& why) { std::lock_guard<std::mutex> g(s.m); std::fprintf(stderr, "%s\n", why.c_str()); return s.left || !s.say.empty() ? s.say : leave_card("GPUでエラーが起きました。"); }
}  // namespace mk::limits
