// The agent at work: the rounds of the model through a plan (agent.h), with the functions of an answer. Each step is done in a memory of its own, which holds
// the goal, the plan and what came out of the steps before, so that a long work needs no more of it than a short one. One answer holds all of it; it can end at
// any round and go on later, also after a new start of the program.
#include <algorithm>
#include <filesystem>
#include <random>

#include "agent.h"
#include "chat.h"
#include "chat_parts.h"
#include "decode.h"
#include "platform.h"
#include "source_numbers.h"

namespace mk {
namespace {
constexpr int kLong = 20;  // rounds after which a work that was checked once and whose last run was good is not checked again
constexpr int kAhead = 6;             // how many rounds a step has once it was told to come to an end
constexpr int kReply = 12000;                       // tokens in one round
constexpr double kFull = 0.6, kEnough = 0.3;        // of the memory: when what was read in this step is told anew, shorter; and when a new step begins without what was read before
constexpr int64_t kMuch = 12000;                    // tokens, for the latter
std::string text_of(const std::vector<std::pair<bool, std::string>>& l) { std::string s; for (auto& [mark, x] : l) s += x; return s; }
}  // namespace

// Whether the next thing in a call that is being written is this name of a function.
bool ChatEngine::names_next(const std::string& asked, int number, const std::string& name) const {
    if (name.empty()) return false;
    std::string s; for (auto& [mark, x] : fmt_.call(name, number, "goal", "")) s += x; return s.starts_with(asked) && s.compare(asked.size(), name.size(), name) == 0;
}
// Lets the model write one reply behind t. call: it begins with this one. The end of its layout is left in pending_, with `tail`, plain text that goes in front of what comes next.
ChatEngine::Spoken ChatEngine::speak(const std::vector<int>& t, bool think, const std::vector<Function>& known, const ChatFormat::Pieces& begin, const Json& opt, const char* as, int number, const Emit& emit, const std::function<bool(const std::string&)>& enough, const std::function<std::string(const std::string&)>& vain, const std::string& barred) {
    Spoken r; bool unnamed = false; std::vector<float> lg(m_.vocab_out()); double t0 = now_s(); run(t, lg.data(), emit); r.read = (int)t.size(); r.read_s = now_s() - t0; if (stop_ || !pending_.empty()) return r;
    if (has_read) has_read((int)t.size(), r.read_s - seeing_);
    bool asking = !begin.empty(), thinking = think && !asking; std::string asked, batch, rest; ChatFormat::Pieces call; const auto add_call = [&](bool mark, const std::string& s) { asking = true; asked += s; if (!call.empty() && call.back().first == mark) call.back().second += s; else call.push_back({mark, s}); };
    for (auto& [mark, s] : begin) add_call(mark, s);
    ReplyReader reader(fmt_, asking ? ReplyReader::CALL : thinking ? ReplyReader::THOUGHT : ReplyReader::TEXT, known); Utf8Stream u8; int thoughts = 0; const double t1 = now_s(); double told = t1; std::vector<int> shown; Rounds circle; CallRounds in_call; bool round = false; bool& over = r.over;
    SourceNumbers cited([&](int n) { return std::any_of(cited_.begin(), cited_.end(), [&](int x) { return x == n; }); });
    const auto flush = [&](bool all) {
        if (all) batch += u8.flush(); if (!thinking) { batch = cited.push(batch); if (all) batch += cited.flush(); } std::string& to = thinking ? r.think : r.text; if (to.empty()) batch.erase(0, batch.find_first_not_of(" \n"));
        if (batch.empty()) return; to += batch; emit(Json::object({{"type", thinking ? "think" : as}, {"delta", batch}})); batch.clear(); };
    const auto turn = [&](ReplyReader::Part p) { if (const bool c = p == ReplyReader::CALL, th = p == ReplyReader::THOUGHT; asking != c || thinking != th) flush(true), asking = c, thinking = th; };
    Sampling sp = recommended(m_.ws->dir, think); sp.temperature = std::min(opt.num("temperature", sp.temperature), kFromPages); const double cool = sp.temperature;
    Decoder dec(m_, sp, opt.find("seed") ? (uint64_t)(int64_t)std::clamp(opt.num("seed"), -9e18, 9e18) + (uint64_t)number : ((uint64_t)std::random_device{}() << 32 | std::random_device{}())); dec.temperature(cool);
    if (known.empty()) for (auto& x : fmt_.call("", number, "", "")) if (x.first) { ChatWriter c(m_.tok); c.add({x}); c.flush(); if (!c.tokens.empty() && m_.tok.is_mark(c.tokens[0])) dec.never({c.tokens[0]}); break; }  // nothing is called now
    const auto take = [&](int k) {
        if (std::find(stops_.begin(), stops_.end(), k) != stops_.end()) { r.natural = true; return false; }
        if (stop_ || r.made >= kReply) return false;
        r.made++; wrote_.push_back(k); thoughts += thinking; if (asking && fmt_.complete(asked, known, number, rest)) { r.natural = true; return false; }
        for (auto& b : reader.push(std::string(m_.tok.bytes(k)), m_.tok.is_mark(k) ? m_.tok.name(k) : "")) { turn(b.part); if (asking) add_call(b.mark, b.s); else { batch += u8.push(b.s); flush(false); } }
        turn(reader.part()); if (reader.over()) { r.natural = true; return false; }
        if (asking) { shown.clear(); if (in_call.push(k, m_.tok.bytes(k), asked.find("edit_file") != asked.npos)) { r.natural = over = true; return false; } if (vain && m_.tok.bytes(k).find('\n') != std::string::npos && !(r.vain = vain(asked)).empty()) { r.natural = over = true; return false; } } else { shown.push_back(k); if (const int n = repeated(shown); n && (n >= kInRows || !in_rows(r.text))) { r.natural = over = true; return false; } }
        if (!asking && !thinking && m_.tok.bytes(k).find('\n') != std::string::npos && goes_round(r.text + batch) != std::string::npos) { r.natural = over = true; return false; }
        if (enough && !asking && !thinking && m_.tok.bytes(k).find('\n') != std::string::npos && enough(r.text + batch)) { r.natural = true; return false; }
        if (thinking && circle.push(k)) round = true;
        if (asking) if (const std::string due = CodeTools::next_name(asked); !due.empty()) dec.only(m_.tok.encode(due)[0]);
        if (const bool now = asking && !known.empty() && names_next(asked, number, barred); now || unnamed) dec.never(now ? std::vector<int>{m_.tok.encode(barred)[0]} : std::vector<int>{}), unnamed = now;
        return !(thinking && (hurry_ || round || thoughts >= kLight) && reader.within() && u8.whole());
    };
    doing_.writing(m_); int last = dec.pick(lg.data()); wrote_.clear(); bool ended = !take(last);
    for (;;) {
        if (thinking && !r.natural && !stop_ && r.made < kReply && reader.within() && (hurry_ || round || thoughts >= kLight)) {  // on with the reply
            flush(false); ChatWriter x(m_.tok); x.tokens.push_back(last); x.add(fmt_.enough()); x.flush(); reader.answer(); thinking = false; run(x.tokens, lg.data(), emit); doing_.writing(m_); if (!pending_.empty()) break; last = dec.pick(lg.data()); ended = !take(last);
        }
        if (ended) break;
        wrote_.clear(); try { last = dec.step(*st_, last, take, ended); }
        catch (const Spoiled& e) { std::vector<int> all = st_->tokens; if (!wrote_.empty()) { all.push_back(last); all.insert(all.end(), wrote_.begin(), wrote_.end() - 1); last = wrote_.back(); } read_again(e, all, lg.data(), emit); doing_.writing(m_); if (!pending_.empty()) break; }
        doing_.wrote(m_, *st_, r.made, now_s() - t1); if (now_s() - told > 0.5) { told = now_s(); Json e = Json::object({{"type", "speed"}, {"tokens", r.made}, {"seconds", told - t1}, {"used", st_->mem_len}, {"total", st_->len()}}); if (const auto x = asking ? CodeTools::being_written(asked) : std::pair<std::string, int>(); !x.first.empty()) e.set("writes", x.first), e.set("lines", x.second); emit(e); }
    }
    r.seconds = now_s() - t1; if (stop_) r.natural = false; batch += u8.push(reader.held()); flush(true); if (over) r.text = r.text.substr(0, sentence_end(r.text, r.text.size())); if (asking && !rest.empty()) add_call(true, rest);
    ChatWriter e(m_.tok); e.layout(rest + fmt_.end(reader.part() == ReplyReader::THOUGHT, asking)); pending_ = std::move(e.tokens); r.tail = e.take_tail(); r.call = std::move(call); return r;
}

Json ChatEngine::work_as_agent(Answer& a) {
    const AtWork at_work(doing_); const Room here = room(a.owner, a.id); const Json& opt = a.options; const Emit emit = [&](const Json& j) { a.tell(j); }; if (fmt_.list_at == ChatFormat::NOWHERE) throw std::runtime_error("このモデルは道具を使えないので、エージェントになれません。「設定」でほかのモデルを選んでください。");
    Json chat = read(here); chat.o.reserve(chat.o.size() + 2); Json& msgs = *const_cast<Json*>(chat.find("messages")); const size_t at = (size_t)a.at; if (at >= msgs.a.size()) throw std::runtime_error("no such question");
    const Json question = msgs.a[at], old = a.more ? msgs.a.back() : Json(); const WorkFiles files(here.dir, here.vault); const AgentRules may = AgentRules::kept(); const std::string rules = this->rules(a.owner.secret); std::string goal = question.str("text"), before; {  // 「進めろ」 is the order before; and what was said until now tells what "it" means
        const auto cut = [](const std::string& s, size_t n) { return CodeTools::middle_cut(s, n); }; std::vector<size_t> his; for (size_t i = 0; i < at; i++) if (msgs.a[i].str("role") == "user" && !msgs.a[i].str("text").empty()) his.push_back(i);
        if (Notes::only_on(goal)) for (size_t k = his.size(); k-- > 0;) if (const std::string s = msgs.a[his[k]].str("text"); !Notes::only_on(s)) { goal = s + "\n(" + goal + ")"; his.resize(k); break; }
        for (size_t k = his.size() > 4 ? his.size() - 4 : 0; k < his.size(); k++) before += "- " + cut(msgs.a[his[k]].str("text"), 600) + "\n"; if (at && msgs.a[at - 1].str("role") == "assistant") if (const std::string s = msgs.a[at - 1].str("text"); !s.empty()) before += "What was answered last:\n" + cut(s, 1500) + "\n"; }
    AgentWork w(goal); w.before = before;
    if (!a.more) { take_back(a.owner, a.id, &chat, at); files.keep_agent(""); } else try { w = AgentWork::from(files.agent()); } catch (const std::exception&) {}  // what is not known any more is begun anew
    std::vector<Copies::File> brought; for (size_t i = 0; i <= at; i++) if (const Json* l = msgs.a[i].find("files")) for (const Json& f : l->a) if (f.str("kind") != "image") brought.push_back({f.str("name"), [this, here, id = f.str("id")] { return file(here, id); }});
    msgs.a.resize(at + 1); if (w.goal.empty()) w.goal = "(See the files of the user in /work.)"; w.wait.clear(); if (w.over) w.over = false, w.rounds = 0, w.seconds = 0;  // he wants it to go on
    const bool pc_too = may.pc && codes(opt); const int wished = wishes(opt, a.owner), web = may.web ? wished & WEB : 0, own = may.notes || may.write ? wished & NOTES : 0;
    { bool given = false; for (size_t i = 0; i <= at; i++) if (const Json* l = msgs.a[i].find("files")) given = given || !l->a.empty(); const bool folder = pc_too && !(opt.find("far") && opt.find("far")->b) && pc->state().rules.folder != WorkshopRules::No; w.away = !given && !folder && AgentWork::of_his(w.goal); }
    std::vector<Function> known = AgentWork::kFunctions; std::string told = AgentWork::kUse; const auto add = [&](const std::vector<Function>& l) { known.insert(known.end(), l.begin(), l.end()); };
    if (pc_too) add(CodeTools::kFunctions), told += "\n\nThe PC of run_code and run_command is a small Linux with the folder /work. " + CodeTools::has(pc->state(), opt.find("far") && opt.find("far")->b) + " No window, and nobody types into it. Test what you write there.";
    else add({CodeTools::kFunctions[1], CodeTools::kFunctions[2], CodeTools::kFunctions[4]}), told += "\n\nCode cannot be run now. Say so where it matters.";
    if (web) add(functions(WEB)), told += "\n\nFor facts of the world use web_search, not your memory. Put the number of the source behind what is taken from it, like [1]."; else told += "\n\nThe web cannot be searched now.";
    if (own) add(functions(may.write ? NOTES : READ)), told += may.write ? "\n\nThe user's own notes can be searched and changed. Change them only as far as the goal asks for it." : "\n\nThe user's own notes can be searched and read, not changed.";
    int day = 0; const std::tm date = local_day(day); told += (told.empty() ? "" : "\n\n") + today(date) + in_force(rules);
    const int effort = fmt_.thinking == ChatFormat::NEVER ? 0 : std::max(effort_of(opt), int(fmt_.thinking == ChatFormat::ALWAYS)); const bool think = effort > 0;
    if (own) { Json kept = Json::array(); if (const Json* l = old.find("changes")) kept = *l; vault->begin(a.id, w.goal, msgs, kept, {}, 0); notes->refresh(); }
    int last_n = -1; CodeTools lab(code_tools(a, here, brought, (int)w.log.a.size(), [&](const Json& j) { if (j.str("type") == "run") last_n = (int)j.num("n"); emit(j); }, [&w, before = chat.str("notes") == "read"] { return before || w.guard == "read"; }, false)); const double begun = now_s(), had = w.seconds; int made = (int)old.num("tokens"), read_n = 0, number = 0; double gen_s = old.num("seconds"), read_s = 0; std::string report; bool finished = false;
    lab.cites(w.sources); lab.knows(w.goal); lab.wants(w.goal); for (auto& p : w.plan) lab.own(p.result); for (const Json& m : msgs.a) { if (m.str("role") == "user") lab.knows(m.str("text")); else lab.own(m.str("text")); if (const Json* l = m.find("sources")) for (const Json& x : l->a) lab.knows(x.str("url")); }

    // The conversation's own memory makes room: one of the two at a time. What was said in it is read again with its next question.
    close(); forget(here.dir); { std::error_code ec; std::filesystem::remove(fs_path(here.dir + "/tokens"), ec); }
    const auto fresh = [&](const std::string& what, bool thinks, const std::vector<Function>& calls) {  // a memory with nothing in it but this
        close(); open_ = here; pending_.clear(); ChatWriter x = first(what, thinks ? std::max(effort, 1) : 0, tidy(calls.empty() ? today(date) + in_force(rules) : told), calls); number = 0; return x; };
    const auto start = [&](std::vector<int> t, const std::vector<Function>& calls) {  // what all steps have in common is read once
        std::error_code ec; std::filesystem::create_directories(fs_path(here.dir), ec); if (!calls.empty()) {
            const ChatWriter b = first("\x01", think ? std::max(effort, 1) : 0, tidy(told), calls); size_t n = std::mismatch(b.tokens.begin(), b.tokens.end(), t.begin(), t.end()).first - b.tokens.begin(); n -= std::min<size_t>(n, 4);
            if (n > 100) { const Room kept = his_starts(a.owner); const std::vector<int> k(t.begin(), t.begin() + n); begin(k, kept); if (st_ && st_->len() == (int64_t)n) t.erase(t.begin(), t.begin() + n); }
        }
        if (!st_) st_ = m_.new_state(here.dir + "/memory", here.vault); return t; };
    const auto shape = [&] { Json r = Json::object({{"state", w.wait.empty() ? std::string(w.phase == AgentWork::PLAN ? "plan" : w.phase == AgentWork::WORK ? "work" : w.phase == AgentWork::CHECK ? "check" : w.phase == AgentWork::REPORT ? "report" : "done") : w.wait}, {"plan", w.shown()}, {"log", w.log}, {"rounds", w.rounds}, {"seconds", w.seconds}}); return r; };
    const auto reply = [&](bool broken) {
        Json r = Json::object({{"role", "assistant"}, {"think", ""}, {"text", report}, {"tokens", made}, {"seconds", gen_s}, {"agent", shape()}}); if (broken) r.set("broken", true); if (!finished) r.set("stopped", true), r.set("more", true);
        if (!w.sources.a.empty()) r.set("sources", w.sources); if (!w.searches.a.empty()) r.set("searches", w.searches); if (own) if (Json c = vault->changes(); !c.a.empty()) r.set("changes", c);
        if (!w.of_notes.a.empty()) { Json l = w.of_notes; l.a.push_back(Json::object({{"think", ""}, {"text", report.empty() ? AgentWork::summary(shape()) : report}})); r.set("steps", l); }  // so that nothing of the notes goes out later
        return r; };
    const auto save = [&](bool broken) { w.seconds = had + now_s() - begun; if (!w.guard.empty()) chat.set("notes", w.guard); { std::lock_guard<std::mutex> l(queue_); if (!a.gone) files.keep_agent(finished ? "" : w.kept()); } msgs.a.resize(at + 1); msgs.a.push_back(reply(broken)); return keep(a, chat); };
    bool first_plan = true, sent_out = false, search_now = false, call_now = false; const auto tell_plan = [&] { Json j = Json::object({{"type", "plan"}, {"steps", w.shown()}}); if (std::exchange(first_plan, false)) j.set("log", w.log), j.set("sources", w.sources), j.set("searches", w.searches); emit(j);  // the first one tells what was done before
        std::lock_guard<std::mutex> l(queue_); at_step_ = w.open() + 1; steps_ = (int)w.plan.size(); };
    const auto phase = [&](const char* p) { emit(Json::object({{"type", "phase"}, {"phase", p}, {"round", w.rounds}, {"rounds", may.rounds}, {"seconds", had + now_s() - begun}, {"limit", may.minutes * 60}})); };
    const auto count = [&](const Spoken& s) { made += s.made; gen_s += s.seconds; read_n += s.read; read_s += s.read_s; };
    const auto paths = [&] { std::vector<std::string> r; for (auto& f : lab.files()) r.push_back(f.path); return r; };
    const auto contents = [&](size_t each, size_t all) {  // of /work, and what the last run of a program showed
        std::string s; size_t left = all, n_files = 0; for (auto& f : lab.files()) { if (++n_files > 40) { s += "And more files.\n"; break; } const auto shown = [&](const std::string& data, size_t most) { const bool text = valid_utf8(data) && data.find('\0') == data.npos; const std::string x = text ? CodeTools::middle_cut(data, std::min(most, left)) : ""; left -= std::min(left, x.size()); return text && !x.empty() ? ":\n```\n" + x + (x.ends_with('\n') ? "" : "\n") + "```\n" : std::string("\n"); };
            const auto b = std::find_if(brought.rbegin(), brought.rend(), [&](auto& b) { return b.first == f.path; }); std::string was; if (b != brought.rend()) try { was = b->second(); } catch (const std::exception&) { was = f.data; }  // its last state in the conversation
            const bool his = b != brought.rend(), other = his && was != f.data; if (other) s += "The user gave the file " + f.path + ", and this work has changed it. Its lines that are different now (- was there before and is gone, + is there now)" + shown(CodeTools::changes(was, f.data), each / 2);  // the whole of the old one as well, and the real Qwen4 found the old fault in the new file
            s += (!his ? "Made: " : other ? "The whole file as it is now: " : "Attached by the user: ") + f.path + " (" + std::to_string(f.data.size()) + " bytes" + (!his ? "" : !other ? ", unchanged" : w.changed(f.path) == ", unchanged" ? "" : w.changed(f.path)) + ")" + shown(f.data, each); }
        if (s.empty()) s = "No files.\n"; int n = !w.ran; for (size_t i = w.log.a.size(); i-- > 0 && n < 1;) if (const Json* r = w.log.a[i].find("run"); r && CodeTools::runs(r->str("tool"))) { n++; s += "\nThe last run, exit code " + std::to_string((int)r->num("code")) + ", of: " + CodeTools::middle_cut(r->str("text"), 300) + "\nIt showed:\n" + CodeTools::middle_cut(r->str("out") + r->str("err"), 1500) + "\n"; }
        std::string before; int k = -1; for (size_t i = w.log.a.size(); w.ran && i-- > 0 && k < 6;) if (const Json* r = w.log.a[i].find("run"); r && CodeTools::runs(r->str("tool")) && r->num("code", -1) >= 0) if (++k) before = "- exit code " + std::to_string((int)r->num("code")) + ": " + CodeTools::middle_cut(r->str("text"), 200) + "\n  showed: " + CodeTools::middle_cut(r->str("out") + r->str("err"), 200) + "\n" + before;
        if (!before.empty()) s += "\nRuns before it, also of earlier states of the files:\n" + before;
        std::string from; for (const Json& x : w.sources.a) from += "[" + std::to_string((int)x.num("n")) + "] " + x.str("title") + " " + x.str("url") + "\n"; if (from.empty()) return s;
        return s + "\nSources that were found and read during the work. Their text is not repeated here, and that is no fault of the work:\n" + from; };
    Json last_run; cited_.clear(); const auto cite = [&] { cited_.clear(); for (const Json& x : w.sources.a) cited_.push_back((int)x.num("n")); }; cite();
    const Emit tell = [&](const Json& j) { if (j.str("type") == "search") { std::string s = j.str("goal"), q; if (const Json* l = j.find("queries")) for (const Json& x : l->a) q += (q.empty() ? "" : " / ") + x.s; s += q.empty() ? "" : " (" + q + ")"; w.searches.a.push_back(j.find("notes") ? "ノート: " + s : s); w.went(w.searches.a.back().s, true); } if (j.str("type") == "search_failed" && !w.searches.a.empty()) w.went(w.searches.a.back().s, false); emit(j); };
    { std::lock_guard<std::mutex> l(ask_m_); pause_ = false; } if (!w.plan.empty()) tell_plan(); std::string hint; int idle = 0, asked_again = 0, looked = 0, waits = 0, circles = 0, endless = 0; bool finish_now = false, make_now = false; bool told_more = false, anew = true;  // anew: the memory has to be filled for this step

    while (w.phase != AgentWork::DONE) {
        w.web = web; w.shut = web ? web_.minutes() : 0;
        { std::lock_guard<std::mutex> l(ask_m_); for (auto& s : steer_[a.id]) { w.wish(s); if (w.open() >= 0 && !w.over) w.phase = AgentWork::WORK; anew = told_more = true; emit(Json::object({{"type", "steered"}, {"text", s}})); } steer_.erase(a.id); if (std::exchange(pause_, false)) w.wait = "paused"; }
        if (std::exchange(told_more, false) && !w.plan.empty()) tell_plan();
        if (w.phase == AgentWork::WORK && w.pass_looking()) { while (w.pass_looking()) {} w.now.a.clear(); anew = true; tell_plan(); }
        if (stop_) w.wait = "stopped"; if (!w.wait.empty()) break;
        if (w.phase == AgentWork::WORK && (w.rounds >= may.rounds || had + now_s() - begun > may.minutes * 60)) w.over = true, w.phase = AgentWork::REPORT;
        if (w.phase == AgentWork::PLAN && w.away) { w.lay_away(); w.phase = AgentWork::WORK; phase("plan"); tell_plan(); if (may.show) w.wait = "ask"; anew = true; if (!save(true)) return {}; continue; }
        if (w.phase == AgentWork::PLAN) {
            phase("plan"); const std::string first = in_japanese(w.goal) ? "頼まれたこと:\n" : "What is asked for:\n"; ChatWriter x = fresh(w.to_plan(lab.there()) + AgentWork::to_mean(w.goal), false, known); x.add(fmt_.answer(false)); x.text(first); x.flush(); emit(Json::object({{"type", "say"}, {"step", 0}, {"delta", first}}));
            const Spoken m = speak(start(std::move(x.tokens), known), false, {}, {}, opt, "say", 0, emit, [](const std::string& x) { return x.find_first_not_of(" \n") != x.npos; }); count(m); if (stop_) continue; w.mean(m.text); if (!m.text.empty()) w.log.a.push_back(Json::object({{"step", 0}, {"say", first + m.text}}));
            ChatWriter y(m_.tok, fmt_.cut); y.tokens = std::exchange(pending_, {}); y.text(m.tail); y.add(fmt_.question(AgentWork::then_plan(w.goal), think, false)); const auto open = think ? ChatFormat::Pieces() : fmt_.call("plan", 0, "steps", ""); if (think) y.add(fmt_.answer(true)); else y.add(fmt_.answered("", "", true)), y.add(open, true); y.flush();
            const Spoken s = speak(y.tokens, think, known, open, opt, "say", 0, emit); count(s); if (stop_) continue; std::string steps; for (auto& c : fmt_.calls(text_of(s.call))) if (c.name == "plan") steps = c.args["steps"];
            if (!w.lay(steps.empty() ? s.text : steps)) w.lay(CodeTools::middle_cut(w.goal, 300)); w.phase = AgentWork::WORK; tell_plan(); if (may.show) w.wait = "ask"; anew = true; if (!save(true)) return {}; continue;
        }
        if (w.phase == AgentWork::CHECK) {
            if (w.checks > 1) { w.phase = AgentWork::REPORT; continue; }  // what the second one has found is mended, and then it is good: a small model finds something every time
            const auto holes = [&] { std::string all; std::vector<std::pair<std::string, std::string>> each; for (auto& f : lab.files()) all += f.path + "\n" + f.data + "\n", each.emplace_back(f.path, f.data); auto more = w.gaps(all); if (const std::string x = w.missing(all); !x.empty()) more = {x}; else if (const std::string y = w.unwritten(each); !y.empty()) more.push_back(y); return more; };
            if (w.checks) if (const auto l = holes(); !l.empty()) { w.checks++; w.mend(l); w.phase = AgentWork::WORK; tell_plan(); anew = true; save(true); continue; }  // what the program itself can see is looked for once more after the mending, and costs nothing
            if (w.checks && w.good && w.rounds > kLong) { w.phase = AgentWork::REPORT; continue; }  // nor a second one after long work that ended well: it took nine minutes for a setting that nobody had asked for
            if (std::string l; pc_too && !w.over && !std::exchange(w.urged, true)) { for (auto& x : w.to_try()) l += (l.empty() ? "" : ", ") + x; if (!l.empty()) { w.add((in_japanese(w.goal) ? "書いただけでまだ一度も実行していないものを実行し、間違いがあれば直す: " : "Run what was written and never run, and mend what is wrong: ") + l); w.phase = AgentWork::WORK; tell_plan(); anew = true; save(true); continue; } }
            phase("check"); ChatWriter x = fresh(w.to_check(contents(8000, 24000)), think, {}); x.add(fmt_.answer(think)); const std::string first = think ? "" : "- "; if (!think) x.text(first), emit(Json::object({{"type", "say"}, {"delta", first}}));  // the first line is begun for it: otherwise the real Qwen4 now and then thinks aloud for minutes instead
            x.flush(); const Spoken s = speak(start(std::move(x.tokens), {}), think, {}, {}, opt, "say", 1000 + w.checks, emit, [&](const std::string& x) { return w.enough(first + x); }); count(s); if (stop_) continue;
            const std::string said = first + s.text; auto l = w.lacks(said); w.log.a.push_back(Json::object({{"step", 0}, {"say", said}})); w.checks++; w.rounds++;
            if (w.checks == 1) { const auto more = holes(); l.insert(l.begin(), more.begin(), more.end()); }
            if (l.empty()) { w.phase = AgentWork::REPORT; continue; }
            w.mend(l); w.phase = AgentWork::WORK; tell_plan(); anew = true; save(true); continue;
        }
        if (w.phase == AgentWork::REPORT) {
            if (const auto l = w.tidy(paths()); !l.empty()) { { std::lock_guard<std::mutex> k(queue_); if (!a.gone) files.change({}, l); } Json gone = Json::array(); for (const Json& x : w.log.a) if (const Json* r = x.find("run")) if (const Json* g = r->find("gone")) gone = *g; if (last_n >= 0) emit(Json::object({{"type", "outcome"}, {"n", last_n}, {"gone", gone}})); }
            phase("report"); ChatWriter x = fresh(w.to_report(contents(4000, 12000)), false, {}); x.add(fmt_.answer(false)); x.flush(); const Spoken s = speak(start(std::move(x.tokens), {}), false, {}, {}, opt, "text", 2000, emit); count(s); report = s.text; if (stop_) { report.clear(); continue; }
            if (report.empty()) { report = AgentWork::summary(shape()); emit(Json::object({{"type", "text"}, {"delta", report}})); }
            const bool jp = in_japanese(w.goal); if (std::string c = w.closing(report, paths()) + lab.unknown(report, jp) + lab.agreed(report, jp); !(c = c.substr(std::min(c.find_first_not_of('\n'), c.size()))).empty()) { report += "\n\n" + c; emit(Json::object({{"type", "text"}, {"delta", "\n\n" + c}})); }
            w.phase = AgentWork::DONE; if (w.over) w.wait = "limit"; continue;
        }
        // --- One round of the open step
        int step = w.open(); if (step < 0) { w.phase = w.nothing() ? AgentWork::REPORT : AgentWork::CHECK; continue; }
        phase("work"); std::vector<int> t; ChatFormat::Pieces open; if (st_ && st_->len() + (int64_t)pending_.size() > kFull * m_.opt.context) anew = true;
        if (search_now) anew = true, open = fmt_.call("web_search", number, "goal", "");  // it only says what for
        if (std::exchange(call_now, false)) anew = search_now = true, open = fmt_.call("", number, "", "");  // it says which one
        if (std::exchange(make_now, false)) anew = search_now = true, open = fmt_.call("write_file", number, "path", "");  // it has looked for enough
        if (std::exchange(finish_now, false)) anew = search_now = true, open = fmt_.call("step_done", number, "result", "");  // it only says what came out
        if (anew) {
            ChatWriter x = fresh(w.to_work(lab.there()), think, known); bool after = false;
            for (size_t i = 0; i < w.now.a.size(); i++) {
                const Json& r = w.now.a[i]; ChatFormat::Pieces c; std::string said; if (const Json* l = r.find("call")) for (const Json& y : l->a) c.push_back({y.a.at(0).b, y.a.at(1).s}), said += y.a[1].s;
                x.add(fmt_.answered("", r.str("say"), !c.empty(), after)); x.add(c, true); x.layout(fmt_.end(false, !c.empty())); const auto l = fmt_.calls(said); if (after = !c.empty(); after) x.add(fmt_.result(AgentWork::shorter(w.now, i), l.empty() ? ChatFormat::Call{known[0].name, "", {}, 0} : l[0], number++)); else x.add(fmt_.question(r.str("result"), think, false));
            }
            if (std::exchange(search_now, false)) x.add(fmt_.answered("", "", true, after)), x.add(open, true); else x.add(fmt_.answer(think, after));
            x.flush(); t = start(std::move(x.tokens), known); anew = false;
        } else t = std::exchange(next_, {});
        Spoken s = speak(t, think, known, open, opt, "say", number + 10 * w.rounds, emit, [](const std::string& x) { return AgentWork::like_call(x) != x.npos; }, [&lab](const std::string& x) { return lab.vain(x); }, lab.barred()); count(s); if (stop_) { anew = true; continue; }
        bool torn = false; if (const size_t n = AgentWork::like_call(s.text); s.call.empty() && n != s.text.npos) torn = true, emit(Json::object({{"type", "cut"}, {"step", step + 1}, {"text", s.text.substr(n)}})), s.text.resize(n);
        w.rounds++; w.plan[step].rounds++; const std::string asked = text_of(s.call); std::vector<ChatFormat::Call> l; if (!s.call.empty() && s.natural && !s.over) for (auto& c : fmt_.calls(asked)) l.push_back(CodeTools::fit(c)); if (l.size() > 4) l.resize(4);
        Json entry = Json::object({{"step", step + 1}}); if (!s.text.empty()) entry.set("say", s.text); std::string found; const auto put = [&](const std::string& x) { found += (found.empty() ? "" : "\n\n") + x; }; bool moved = false, lab_ran = false; std::vector<Call> looks; const size_t searched = w.searches.a.size(), sourced = w.sources.a.size();
        for (auto& c : l) {
            const auto arg = [&](const char* k) { const auto i = c.args.find(k); return i == c.args.end() ? std::string() : i->second; };
            if (c.name == "plan") { if (w.checks && w.open() >= 0 && !w.plan[w.open()].said) put("Nothing is planned any more: all steps are done, and only what the check has found is left. Mend these points and nothing else, with as little as they need, then call step_done."); else if (w.lay(arg("steps"))) put("The plan is laid down."), moved = true; else put("There was no step in it. One step per line."); }
            else if (c.name == "step_done" && web && !w.no_web() && w.searches.a.empty() && !std::exchange(sent_out, true) && AgentWork::of_web(w.goal)) put("Not yet: this asks for the web, and nothing was searched so far. Call web_search now, with the words to look for."), search_now = !think;
            else if (std::string x; c.name == "step_done" && !(x = lab.unmended()).empty()) put("Not yet. This was found when the files were written, and it is still so:\n" + x + "\nMend it in the files themselves, with edit_file or a new file, then call step_done.");
            else if (c.name == "step_done") { put(w.step_done(arg("result"))); moved = true; }
            else if (CodeTools::mine(c.name)) { if (!pc_too && CodeTools::needs_pc(c)) { put("Code cannot be run now."); continue; } Json d; const std::string r = lab.call(c, d); w.log.a.push_back(entry); w.log.a.back().set("run", d); entry.o.resize(1); if (lab.ran()) w.ran = true, w.good = lab.good(); lab_ran = CodeTools::runs(c.name); put(r);
                looked = c.name == "run_command" && CodeTools::only_looks(arg("command")) ? looked + 1 : 0; if (looked > 3) put("You have only looked around " + std::to_string(looked) + " times in a row. What was not found is not here and cannot be had. Do not look any more: write what is asked for with write_file, or call step_done with what is known."); if (looked > 5 && !think) finish_now = true, looked = 0; }
            else looks.push_back({c, "", "", {}, "", {}});
            if (stop_ || moved) break;
        }
        if (moved) looked = 0;
        if (!looks.empty() && !stop_ && !moved) {
            const auto of = calls(fmt_, asked); std::vector<Call> c; for (auto& x : of) if (!CodeTools::mine(x.name) && x.name != "plan" && x.name != "step_done") c.push_back(x);
            const bool of_web = std::all_of(c.begin(), c.end(), [](const Call& x) { return x.name == "web_search" || x.name == "open_page"; });
            if (waits < 5 && waited_.exchange(false)) waits++;  // an answer waits for the service once, a work of many steps several times
            const std::string r = agent_looks(w, std::move(c), msgs, brought, (web && !w.no_web() ? WEB : 0) | (own ? NOTES : 0), may.write, tell); put(r); lab.knows(r); lab.cites(w.sources); const int refused = web && of_web && w.sources.a.size() == sourced ? web_.minutes() : 0;
            asked_again = r.starts_with(AgentWork::kAsked) || refused || (of_web && w.searches.a.size() == searched && w.sources.a.size() == sourced) ? asked_again + 1 : 0;  // nothing went out, whatever the reason was
            // Refused, the real Qwen4 sent the same search twelve times, and made nothing of what it was asked for.
            if (refused) put("The search service refuses more for about " + std::to_string(refused) + " minutes, however often it is asked. Do not search again. Go on with what was found and what you know, and " + (w.to_make(step) ? "make the files now with write_file; what could not be looked up is marked in them as not checked." : "call step_done with it; say what could not be looked up."));
            if ((asked_again > 1 || (refused && (w.to_make(step) || w.to_look(step)))) && !think) (w.to_make(step) ? make_now : finish_now) = true, asked_again = 0;
            if (r.find("From the user's notes.") != r.npos || r.find("Done: ") != r.npos) { Json call = Json::array(); for (auto& [mark, x] : s.call) { Json y = Json::array(); y.a = {mark, x}; call.a.push_back(y); } w.of_notes.a.push_back(Json::object({{"think", ""}, {"text", ""}, {"call", call}, {"result", r}, {"notes", true}})); }
            Json q = Json::array(); q.a.assign(w.searches.a.begin() + searched, w.searches.a.end()); entry.set("search", q); if (w.sources.a.size() != sourced) cite();
            if (const int m = web ? web_.minutes() : 0; m && w.needs_web()) {  // it went on trying for twenty minutes, and wrote from memory in the end
                const std::string x = in_japanese(w.goal) ? "検索サービスの使える量の上限になりました。約" + std::to_string(m) + "分後に、また使えます。" : "The search service refuses more for now. It can be used again in about " + std::to_string(m) + " minutes.";
                w.log.a.push_back(entry); w.log.a.push_back(Json::object({{"step", step + 1}, {"say", x}})); emit(Json::object({{"type", "say"}, {"step", step + 1}, {"delta", x}})); w.wait = "search"; continue; } }
        if (entry.o.size() > 1) w.log.a.push_back(entry);
        if (const int n = looks.empty() || moved ? 0 : w.looked_up(step); n) {
            put("Enough was looked up for this step. What is still not known, such as the name of a file to download, goes into the instructions as the address of the official page, and the user is told that it was not checked. " + std::string(w.to_make(step) ? "Write the files now with write_file." : "Call step_done now with what is known."));
            if (n > 1 && !think) (w.to_make(step) ? make_now : finish_now) = true; }
        if (w.log.a.size() > 400) w.log.a.erase(w.log.a.begin());
        if (stop_) { anew = true; continue; }
        const auto next_step = [&] {  // whether it goes on in the same memory
            idle = 0; tell_plan(); if (w.open() < 0) { w.now.a.clear(); anew = true; w.phase = w.nothing() ? AgentWork::REPORT : AgentWork::CHECK; return false; }
            if (st_ && s.natural && st_->len() < std::min<int64_t>(kMuch, int64_t(kEnough * m_.opt.context))) return true;
            w.now.a.clear(); anew = true; return false; };
        if (moved && !next_step()) { if (!save(true)) return {}; continue; }
        const bool ja = in_japanese(w.goal); Json call = Json::array(); for (auto& [mark, x] : s.call) { Json y = Json::array(); y.a = {mark, x}; call.a.push_back(y); }
        if (l.empty()) {  // it only talks
            // Nothing was done in this step yet: what it says is no result. It took the words of a search that never went out for what was found.
            const bool to_do = !think && std::none_of(w.log.a.begin(), w.log.a.end(), [&](const Json& x) { return (int)x.num("step") == step + 1 && (x.find("run") || x.find("search")); }) && (w.to_make(step) || (w.to_look(step) && web && !w.no_web() && !w.shut));
            if (!s.vain.empty()) found = s.vain; else if (s.over && !asked.empty()) { if (++endless < 3) found = kEndless; else { endless = 0, found = w.step_done(ja ? "同じ行を書き続けて進まなかった" : "It wrote the same lines over and over", true), moved = true; if (!next_step()) { save(true); continue; } } }
            else if (++idle < 5 && !think && (torn || (to_do && !s.over))) call_now = true, found = "That was only text, and nothing was done. Call the function now.";
            else if (idle > 1 && !s.text.empty()) { found = s.over ? w.step_done(ja ? "同じ文の繰り返しになって進まなかった" : "It went round in circles", true) : w.step_done(CodeTools::middle_cut(s.text, 600)); moved = true; if (!next_step()) { save(true); continue; } } else if (idle > 3) { found = w.step_done(ja ? "モデルから何も返ってこなかった" : "Nothing came from the model", true); moved = true; if (!next_step()) { save(true); continue; } } else
            call_now = !think && s.text.empty(), found = !asked.empty() ? "That call was not complete, and nothing was done. Call the function again, with less in it if it was long." : "Step " + std::to_string(step + 1) + " is still open: " + w.plan[step].text + "\nGo on with a function. If the step is finished, call step_done with its result.";
        } else if (!moved) {
            idle = 0; const int times = w.same(asked, found); if (times >= (circles ? 3 : 5)) {  // one step that leads nowhere is not the end of the others
                w.step_done(ja ? "同じことを繰り返して進まなかった" : "It went round in circles", true); const bool on = !circles++ && w.open() >= 0; if (!on) w.phase = AgentWork::REPORT; else w.now.a.clear(), anew = true;
                w.log.a.push_back(Json::object({{"step", step + 1}, {"say", on ? ja ? "同じ操作を繰り返したので、この段はやめて次へ進みます。" : "It repeated itself, so this step was left, and the next one begins." : ja ? "同じ操作を繰り返したので、ここで止めました。" : "It repeated itself, so it was ended here."}})); tell_plan(); save(true); continue; }
            if (times >= 3) found += "\n\nThis is the same call with the same result for the " + std::to_string(times) + "th time. Do something else: another way, a smaller piece, or step_done with failed: and why.";
            else if (times == 2) found += "\n\nThis call has come out just the same before. If nothing was changed since, you know it already: go on with what comes next, or call step_done. If something was changed, it has made no difference here.";
            const int good = lab_ran && lab.good() ? w.went_well(step) : 0; if (good > 3) found += "\n\n" + std::to_string(good) + " runs in a row have ended well, and no file was changed in between: that is checked. Call step_done now, or mend what these runs have shown to be wrong.";
            if (const int n = lab_ran && lab.good() ? w.nothing_new(step) : 0; (n > 1 || good > 5) && !think) finish_now = true; else if (n && times < 2 && good < 4) found += "\n\nAn earlier run has shown just the same, and no file was changed since: this is known. Go on with what comes next, or call step_done.";
            found += w.strewn(); const int had = w.plan[step].rounds; if (had >= w.room(step) + kAhead) { w.step_done(ja ? "手数がかかりすぎたので打ち切った" : "It took too many rounds and was ended", true); w.now.a.clear(); anew = true; tell_plan(); if (w.open() < 0) w.phase = AgentWork::CHECK; save(true); continue; }
            found += w.little_left(may.rounds); if (had >= w.room(step)) found += "\n\nThis step has taken " + std::to_string(had) + " rounds. Bring it to an end within " + std::to_string(w.room(step) + kAhead - had) + ": call step_done with what there is.";
        }
        w.now.a.push_back(Json::object({{"say", s.over ? CodeTools::middle_cut(s.text, 200) : s.text}, {"result", found}})); if (!s.call.empty() && !s.over) w.now.a.back().set("call", call); else if (!s.call.empty() && s.text.empty()) w.now.a.back().set("say", s.vain.empty() ? "(A call that wrote the same lines over and over.)" : "(A call that was broken off.)"); if (s.over && s.vain.empty()) anew = true;  // what goes round in the memory is written again
        ChatWriter x(m_.tok, fmt_.cut); x.tokens = std::exchange(pending_, {}); x.text(s.tail); if (s.call.empty()) x.add(fmt_.question(found, think, false)), x.add(fmt_.answer(think)); else x.add(fmt_.result(found, l.empty() ? ChatFormat::Call{known[0].name, "", {}, 0} : l[0], number++)), x.add(fmt_.answer(think, true)); x.flush(); next_ = std::move(x.tokens);
        if (!save(true)) return {};
    }
    finished = w.phase == AgentWork::DONE && w.wait.empty(); if (w.phase == AgentWork::DONE && w.wait == "limit") w.phase = w.open() < 0 ? AgentWork::CHECK : AgentWork::WORK;  // if he wants it to go on, there it does
    const bool there = save(false); { std::lock_guard<std::mutex> l(queue_); steps_ = 0; } close(); forget(here.dir); if (!there) return {};
    return Json::object({{"type", "done"}, {"agent", finished ? "done" : w.wait}, {"stopped", !finished}, {"more", !finished}, {"tokens", made}, {"seconds", gen_s}, {"read_tokens", read_n}, {"read_seconds", read_s}, {"ram", (double)rss_bytes()}});
}

std::shared_ptr<Answer> ChatEngine::agent(const Secret& who, const std::string& chat, const std::string& what, const std::string& text) {
    const Owner o(who); const Room r = room(o, chat); if (std::error_code ec; !std::filesystem::exists(fs_path(r.dir + "/chat.json"), ec)) throw std::runtime_error("no such conversation"); const auto live = this->live(who, chat);
    if (what == "pause") { std::lock_guard<std::mutex> l(ask_m_); pause_ = live != nullptr; return live; }
    if (what != "steer") throw std::runtime_error("no such order"); if (text.find_first_not_of(" \n\r\t") == text.npos || text.size() > 20000) throw std::runtime_error("伝えることを入力してください。");
    if (live) { std::lock_guard<std::mutex> l(ask_m_); steer_[chat].push_back(text); return live; }
    const WorkFiles f(r.dir, r.vault); AgentWork w; try { w = AgentWork::from(f.agent()); } catch (const std::exception&) { throw std::runtime_error("この会話に、途中の仕事はありません。"); } w.wish(text); if (w.open() >= 0 && !w.over) w.phase = AgentWork::WORK; f.keep_agent(w.kept()); return nullptr;
}

}  // namespace mk
