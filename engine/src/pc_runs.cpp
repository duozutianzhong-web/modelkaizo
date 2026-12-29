#include "pc_runs.h"

#include <algorithm>
#include <chrono>
#include <map>
#include <stdexcept>
#include <thread>
#include <tuple>

#include "platform.h"
#include "tunnel.h"
#include "unicode.h"

namespace mk {
namespace {
constexpr size_t kTyped = 1 << 20, kWaiting = 16; constexpr double kQuiet = 15;  // seconds until a sign of life: a relay gives up what says nothing
std::string name_of(const Json& q) { const Json* r = q.find("run"); return !r ? "" : r->type == Json::Number ? std::to_string(int64_t(r->n)) : r->s; }
bool is_on(const Json& q, const char* k) { const Json* j = q.find(k); return j && j->b; }
std::pair<int, int> size_of(const Json& q) { const auto in = [&](const char* k) { return int(std::clamp(q.num(k), 0.0, 1000.0)); }; const int r = in("rows"), c = in("columns"); return r && c ? std::pair(r, c) : std::pair(0, 0); }
std::string line(const char* k, Json v) { return Json::object({{k, std::move(v)}}).dump() + "\n"; }
}  // namespace

Start start_of(const std::string& language, const std::vector<Workshop::Part>& parts, const std::string& file) {
    std::string l = language; for (char& c : l) if (c >= 'A' && c <= 'Z') c += 32;
    static const std::map<std::string, int> known{{"python", 0}, {"python3", 0}, {"py", 0}, {"javascript", 1}, {"js", 1}, {"mjs", 1}, {"node", 1}, {"c", 2}, {"cpp", 3}, {"c++", 3}, {"cc", 3}, {"cxx", 3}, {"sh", 4}, {"shell", 4}, {"bash", 4}, {"zsh", 4}, {"console", 4}};
    const auto k = known.find(l); if (k == known.end()) throw std::runtime_error("仮想PCで動かせるのは、Python、JavaScript、C、C++、シェルです。" + (l.empty() ? "" : "「" + language + "」は動かせません。"));
    const auto there = [&](const char* id) { return std::any_of(parts.begin(), parts.end(), [&](auto& p) { return p.id == id && p.there; }); };
    static const char* const names[] = {"main.py", "main.js", "main.c", "main.cpp", "main.sh"}; const std::string f = file.empty() ? names[k->second] : file;
    std::string in = f; if (f.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._/") != f.npos) { in = "'./"; for (char c : f) in += c == '\'' ? std::string("'\\''") : std::string(1, c); in += '\''; }
    switch (k->second) {
        case 0: return {f, "python3 " + in};
        case 1: return {f, (there("node") ? "node " : "qjs --std ") + in};
        case 2: return {f, "tcc -o /tmp/main " + in + " -lm && /tmp/main"};  // tcc -run needs a file that Alpine has in another package
        case 3: if (!there("cpp")) throw std::runtime_error("C++を動かすには、「設定」の「仮想PC」で「C++」を足してください。"); return {f, "g++ -std=c++20 -O1 -o /tmp/main " + in + " && /tmp/main"};
        default: return {f, "sh " + in};
    }
}

struct Runs::One { std::string whose, name, typed; std::atomic<bool> stop{false}; bool on = false, ended = false, open = true; int rows = 0, columns = 0; };  // on: it is in the small PC; until then what is typed waits here
std::shared_ptr<Runs::One> Runs::find(const std::string& whose, const Json& q) const {
    const std::string name = name_of(q); for (auto& o : all_) if (o->whose == whose && (name.empty() || o->name == name)) return o;
    throw std::runtime_error("no such run");
}
void Runs::input(Workshop& pc, const std::string& whose, const Json& q) {
    const std::string text = q.str("text"); const bool end = is_on(q, "end"); if (text.size() > kTyped) throw std::runtime_error("長すぎます");
    std::lock_guard l(m_); const auto o = find(whose, q); if (!o->open || o->ended) throw std::runtime_error("このプログラムには、もう入力できません。");
    if (o->on) { if (!text.empty()) pc.type(text); if (end) pc.end_input(); } else if ((o->typed += text).size() > kTyped) throw std::runtime_error("長すぎます");
    o->ended = end;
}
void Runs::resize(Workshop& pc, const std::string& whose, const Json& q) {
    const auto [r, c] = size_of(q); std::lock_guard l(m_); const auto o = find(whose, q); if (!r || !o->rows) throw std::runtime_error("端末の大きさがわかりません。");
    o->rows = r; o->columns = c; if (o->on) pc.resize(r, c);
}
void Runs::stop(const std::string& whose, const std::string& run) { std::lock_guard l(m_); for (auto& o : all_) if (o->whose == whose && (run.empty() || o->name == run)) o->stop = true; turn_.notify_all(); }

void Runs::run(Workshop& pc, const WorkFiles& files, const std::string& whose, const Json& q, bool far, const std::function<bool()>& begin, const std::function<bool(const std::string&)>& send, const std::function<bool()>& alive) {
    Workshop::Job job; job.far = far; job.command = q.str("command"); job.input = q.str("input"); const auto me = std::make_shared<One>(); me->whose = whose; me->name = name_of(q); std::tie(me->rows, me->columns) = size_of(q);
    // The files that come along are for this run alone, in the place of those with the same names.
    if (const Json* l = q.find("files")) for (const Json& x : l->a) { std::string b; if (const Json* d = x.find("base64"); d && !from_base64(d->s, b)) throw std::runtime_error("ファイルの中身を読めません。"); else if (!d) b = x.str("text"); job.files.push_back({WorkFiles::proper(x.str("path")), std::move(b)}); }
    if (job.command.empty()) {
        const Json* code = q.find("code"); if (!code && job.files.size() != 1) throw std::runtime_error("実行するコマンドがありません。");
        const Start s = start_of(q.str("language"), pc.state().parts, code ? "" : job.files[0].path); job.command = s.command; if (code) { std::erase_if(job.files, [&](auto& f) { return f.path == s.file; }); job.files.push_back({s.file, code->s}); }
    }
    if (const Json* o = q.find("open")) me->open = o->b || me->rows;  // the page shows a field, so there may always be more; who has nothing to say afterwards says so
    if (const auto s = pc.state(); s.is != "ready" && s.is != "running") throw std::runtime_error(s.is == "making" ? "仮想PCを用意しているところです。終わるまでお待ちください。" : "仮想PCがまだ用意されていません。「設定」の「仮想PC」で用意してください。");
    {
        std::lock_guard l(m_); if (all_.size() >= kWaiting) throw std::runtime_error("実行を待っているプログラムが多すぎます。少し待ってからもう一度お試しください。");
        for (auto& o : all_) if (!me->name.empty() && o->whose == whose && o->name == me->name) throw std::runtime_error("このプログラムは、もう動いています。");
        all_.push_back(me);
    }
    struct Leaves { Runs& r; const std::shared_ptr<One>& me; ~Leaves() { std::lock_guard l(r.m_); r.all_.remove(me); r.turn_.notify_all(); } } leaves{*this, me};
    if (!begin()) return;

    // It runs on a thread of its own, so that this one sees at once when the connection breaks, and a slow one does not hold it up.
    std::mutex m; std::condition_variable news; std::vector<std::pair<char, std::string>> said; bool over = false;  // kind: o, e, or 0 for a whole line
    const auto tell = [&](char kind, std::string s) { std::lock_guard l(m); if (kind && !said.empty() && said.back().first == kind) said.back().second += s; else said.push_back({kind, std::move(s)}); news.notify_one(); };
    std::thread work([&] {
        Json done; const auto end = [&](int code, bool stopped, const std::string& why) { return Json::object({{"code", code}, {"late", false}, {"stopped", stopped}, {"cut", false}, {"seconds", 0}, {"why", why}}); };
        try {
            bool waits = false; const auto wait = [&] { if (!waits) tell(0, line("step", "waiting")); waits = true; };
            { std::unique_lock l(m_); if (all_.front() != me) wait(), turn_.wait(l, [&] { return me->stop || all_.front() == me; }); }
            while (!me->stop && pc.state().is == "running") { wait(); std::this_thread::sleep_for(std::chrono::milliseconds(50)); }  // the AI runs something there, and may change the files that this one gets
            if (me->stop) done = end(-1, true, "");
            else {
                auto all = files.all(); std::erase_if(all, [&](auto& f) { return std::any_of(job.files.begin(), job.files.end(), [&](auto& x) { return x.path == f.path; }); });
                std::move(all.begin(), all.end(), std::back_inserter(job.files)); tell(0, line("step", "running"));
                { std::lock_guard l(m_); job.input += me->typed; job.open = me->open && !me->ended; job.rows = me->rows; job.columns = me->columns; me->on = true; }
                Utf8Stream o, e; size_t errors = 0; const auto r = pc.run(job, [&](bool error, std::string_view b) { if (error) errors += b.size(); if (std::string s = (error ? e : o).push(b); !s.empty()) tell(error ? 'e' : 'o', std::move(s)); }, me->stop);
                { std::lock_guard l(m_); me->on = false; me->ended = true; }  // at once: what is typed now must not reach the run after this one
                for (auto [kind, from] : {std::pair('o', &o), std::pair('e', &e)}) if (std::string s = from->flush(); !s.empty()) tell(kind, std::move(s));
                if (r.err.size() > errors) tell('e', r.err.substr(errors));  // what the small PC itself has to say about it comes only at the end
                const auto left = files.keep(r); const auto kept = [&](const std::string& p) { return std::find(left.begin(), left.end(), p) == left.end(); };
                for (auto& f : r.made) if (kept(f.path)) tell(0, line("file", Json::object({{"path", WorkFiles::proper(f.path)}, {"size", double(f.data.size())}})));
                for (auto& p : r.gone) tell(0, line("gone", p));
                done = Json::object({{"code", r.code}, {"late", r.late}, {"stopped", r.stopped}, {"cut", r.cut}, {"seconds", r.seconds}, {"why", r.why}});
                if (!left.empty()) { Json l = Json::array(); for (auto& p : left) { Utf8Stream u; std::string s = u.push(p); l.a.push_back(s + u.flush()); } done.set("left", l); }
            }
        } catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); done = end(-1, false, for_guests(e)); }
        { std::lock_guard l(m_); me->on = false; me->ended = true; }
        std::lock_guard l(m); said.push_back({0, line("done", done)}); over = true; news.notify_one();
    });
    struct Joins { std::thread& t; std::atomic<bool>& stop; ~Joins() { stop = true; t.join(); } } joins{work, me->stop};
    double last = now_s(); bool broken = false, all = false;
    while (!all) {
        std::vector<std::pair<char, std::string>> v; { std::unique_lock l(m); news.wait_for(l, std::chrono::milliseconds(100), [&] { return !said.empty(); }); v.swap(said); all = over; }
        if (broken) continue;
        std::string d; for (auto& [kind, s] : v) d += kind ? line(kind == 'o' ? "o" : "e", std::move(s)) : s;
        if (d.empty() && now_s() - last > kQuiet) d = "{}\n";
        if (!d.empty()) last = now_s();
        if ((!d.empty() && !send(d)) || !alive()) { broken = true; std::lock_guard l(m_); me->stop = true; turn_.notify_all(); }
    }
}

}  // namespace mk
