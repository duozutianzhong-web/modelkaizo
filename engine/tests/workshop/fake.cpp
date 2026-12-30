// Takes the place of src/workshop.cpp in modelkaizo_trial, which is never published: a small PC that runs nothing. A command is a list of words, each
// line does one thing, so that a test decides what comes when. A program that begins with #fake is a list of such lines, too. What it does not know it
// says back, with the files that it was given.
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <map>
#include <mutex>
#include <sstream>
#include <thread>

#include "platform.h"
#include "workshop.h"

namespace mk {
struct Workshop::Inside { mutable std::mutex m; std::mutex one; std::condition_variable news; State s; Json rules = Json::object({{"use", "free"}, {"net", "none"}, {"hosts", Json::array()}, {"folder", "none"}, {"at", ""}, {"memory", 256}, {"seconds", 60}}); std::string typed, sizes, before; int makes = 0; bool ended = false; };
Workshop::Workshop(std::string, std::function<void(uint64_t)>) : in_(std::make_unique<Inside>()) { in_->s.is = "none"; in_->s.parts = {{"cpp", "C++", "", 5, false}, {"node", "Node.js", "", 6, false}}; }
Workshop::~Workshop() = default;
Workshop::State Workshop::state() const { std::lock_guard l(in_->m); return in_->s; }
Json Workshop::told() const {
    std::lock_guard l(in_->m); Json p = Json::array(); for (auto& x : in_->s.parts) p.a.push_back(Json::object({{"id", x.id}, {"title", x.title}, {"about", x.about}, {"bytes", double(x.bytes)}, {"there", x.there}}));
    return Json::object({{"is", in_->s.is}, {"what", in_->s.what}, {"done", in_->s.done}, {"disk", 5e7}, {"parts", p}, {"rules", in_->rules}});
}
void Workshop::change(const Json& rules) { std::lock_guard l(in_->m); if (rules.find("bad")) throw std::runtime_error("だめです"); for (auto& [k, v] : rules.o) in_->rules.set(k, v); }
void Workshop::make(const std::string& part) {
    int n; { std::lock_guard l(in_->m); in_->before = in_->s.is; n = ++in_->makes; in_->s.is = "making"; in_->s.what = "用意しています"; in_->s.done = 0.5; }
    std::thread([this, part, n] { std::this_thread::sleep_for(std::chrono::milliseconds(300)); std::lock_guard l(in_->m); if (n != in_->makes) return; in_->s.is = "ready"; in_->s.what.clear(); for (auto& p : in_->s.parts) if (p.id == part) p.there = true; }).detach();
}
void Workshop::quit() { std::lock_guard l(in_->m); if (in_->s.is == "making") in_->s.is = in_->before, in_->s.what.clear(), in_->makes++; }
void Workshop::reset() { std::lock_guard l(in_->m); for (auto& p : in_->s.parts) p.there = false; }
void Workshop::remove() { std::lock_guard l(in_->m); in_->s.is = "none"; }
Workshop::Outcome Workshop::run(const Job& job, const Live& live, const std::atomic<bool>& stop) {
    std::lock_guard one(in_->one); { std::lock_guard l(in_->m); in_->s.is = "running"; in_->typed = job.input; in_->ended = !job.open; in_->sizes = std::to_string(job.rows) + "x" + std::to_string(job.columns); }
    struct Ready { Inside& in; ~Ready() { std::lock_guard l(in.m); in.s.is = "ready"; } } ready{*in_};
    Outcome r; r.code = 0; const double from = now_s(); std::map<std::string, std::string> files; for (auto& f : job.files) files[f.path] = f.data; const auto before = files; const auto put = [&](bool e, const std::string& s) { (e ? r.err : r.out) += s; live(e, s); }; const auto say = [&](const std::string& s) { put(false, s); };
    const auto bytes = [](const std::string& hex) { std::string b; for (size_t i = 0; i + 1 < hex.size(); i += 2) b += char(std::stoi(hex.substr(i, 2), nullptr, 16)); return b; };
    std::stringstream lines(job.command); for (std::string l; !stop && std::getline(lines, l);) {
        std::stringstream w(l); std::string does, a, b; w >> does >> a; std::getline(w >> std::ws, b);
        if (does == "out" || does == "err") put(does == "err", bytes(a));  // in hexadecimal, so that a letter can break anywhere
        else if (does == "write") files[a] = b;
        else if (does == "fill") files[a] = std::string(std::stoul(b), 'x');
        else if (does == "many") for (int i = std::stoi(b); i--;) files[a + std::to_string(i)] = "x";
        else if (does == "delete") files.erase(a);
        else if (does == "cat") say(files.count(a) ? files[a] : "none\n");
        else if (does == "ls") for (auto& [p, d] : files) say(p + " " + std::to_string(d.size()) + "\n");
        else if (does == "far") say(job.far ? "far\n" : "near\n");
        else if (does == "size") { std::lock_guard g(in_->m); say(in_->sizes + "\n"); }
        else if (does == "sleep") { for (double t = now_s() + std::stod(a); !stop && now_s() < t;) std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
        else if (does == "read") {  // all of its input, as it comes
            for (std::unique_lock g(in_->m); !stop;) { std::string t; t.swap(in_->typed); if (!t.empty()) { g.unlock(); say("<" + t + ">"); g.lock(); continue; } if (in_->ended) break; in_->news.wait_for(g, std::chrono::milliseconds(10)); }
            say("end\n");
        } else if (does == "exit") { r.code = std::stoi(a); break; }
        else if (does == "hint") r.err += "\n" + a + "\n";  // as the real one: said at the end, and never live
        else if (does == "breaks") throw std::runtime_error("こわれました");
        else if (does.starts_with("#")) {}
        else if (const auto f = files.find(l.substr(l.rfind(' ') + 1)); f != files.end() && f->second.starts_with("#fake")) { std::string rest((std::istreambuf_iterator<char>(lines)), {}); lines = std::stringstream(f->second + "\n" + rest); }  // a program of such lines
        else { say("$ " + l + "\n"); for (auto& [p, d] : files) say(p + "=" + d + "\n"); }
    }
    for (auto& [p, d] : files) if (!before.count(p) || before.at(p) != d) r.made.push_back({p, d});
    for (auto& [p, d] : before) if (!files.count(p)) r.gone.push_back(p);
    if (stop) r.stopped = true, r.code = 137;
    r.seconds = now_s() - from; return r;
}
void Workshop::type(std::string_view text) { std::lock_guard l(in_->m); in_->typed += text; in_->news.notify_all(); }
void Workshop::end_input() { std::lock_guard l(in_->m); in_->ended = true; in_->news.notify_all(); }
void Workshop::resize(int rows, int columns) { std::lock_guard l(in_->m); in_->sizes = std::to_string(rows) + "x" + std::to_string(columns); }
void Workshop::rest() {}
}  // namespace mk
