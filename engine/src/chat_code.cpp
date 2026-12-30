// The small PC in a conversation: what the functions of code_tools.h do in it, and the question to the person before a run.
#include <chrono>
#include <regex>

#include "chat.h"
#include "platform.h"

namespace mk {

constexpr double kAnswers = 120;  // seconds that a run waits for a yes

CodeTools ChatEngine::code_tools(const Answer& a, const Room& here, std::vector<Copies::File> brought, int shown, const Emit& emit, std::function<bool()> read_notes, bool bounded) {
    const Json stored = read(here); const WorkFiles mine(here.dir, here.vault); CodeTools::Host h; const Json* far = a.options.find("far"); h.far = far && far->b; h.shown = shown; h.bounded = bounded; h.net = pc->state().rules.net != WorkshopRules::None && !h.far; static const std::regex built("\\bexe\\b|\\.exe|実行ファイル|バイナリ|\\bbinary\\b|\\bexecutable\\b|compiled file", std::regex::icase); if (const Json* m = stored.find("messages"); m && size_t(a.at) < m->a.size()) { const std::string text = m->a[a.at].str("text"); static const std::regex many("([2-9]\\d\\d|[1-9]\\d{3,})\\s*(個|枚|ファイル|files)"); h.built = std::regex_search(text, built); h.many = std::regex_search(text, many); } { const auto s = pc->state(); h.asks = s.rules.use == WorkshopRules::Ask; h.tries = s.rules.use == WorkshopRules::Free && (s.is == "ready" || s.is == "running"); } h.tell = emit;
    h.apart = std::move(read_notes); h.run = [this, apart = h.apart](const Workshop::Job& j, const Workshop::Live& live) { Workshop::Job k = j; k.apart = k.apart || apart(); return pc->run(k, live, stop_); };
    h.files = [mine, brought] {
        auto r = mine.all(); for (auto& f : brought) try {  // what the person has put into the conversation
            const std::string path = WorkFiles::proper(f.first); if (std::any_of(r.begin(), r.end(), [&](auto& x) { return x.path == path; })) continue; r.push_back({path, f.second()});
        } catch (const std::exception&) {}  // it is gone, or cannot be called so there
        return r; };
    h.change = [this, mine, &a](const std::vector<Workshop::File>& made, const std::vector<std::string>& gone) { std::lock_guard<std::mutex> l(queue_); if (!a.gone) mine.change(made, gone); };  // nothing is written into what has been deleted
    h.keep = [this, mine, &a](const Workshop::Outcome& r) { std::lock_guard<std::mutex> l(queue_); return a.gone ? std::vector<std::string>() : mine.keep(r); };
    h.allowed = [this, &a, emit, always = stored.str("runs") == "always"](const Json& what) -> std::optional<bool> { return pc->state().rules.use != WorkshopRules::Ask ? std::optional<bool>(true) : may_run(a, what.str("tool"), what, always, emit); };
    return CodeTools(std::move(h));
}

std::optional<bool> ChatEngine::may_run(const Answer& a, const std::string& tool, const Json& what, bool allowed, const Emit& emit) {
    { std::lock_guard<std::mutex> l(queue_); if (a.always.value_or(allowed)) return true; }
    unsigned char b[16]; random_bytes(b, sizeof b); const std::string id = hex(b, sizeof b); { std::lock_guard<std::mutex> l(ask_m_); ask_id_ = id; ask_said_.reset(); }
    Json q = Json::object({{"type", "ask"}, {"id", id}, {"tool", tool}, {"text", what.str("text")}}); if (const Json* f = what.find("files")) q.set("files", *f); if (!what.str("language").empty()) q.set("language", what.str("language")); emit(q);
    const double until = now_s() + kAnswers; std::unique_lock<std::mutex> l(ask_m_); while (!ask_said_ && now_s() < until && !stop_) asked_now_.wait_for(l, std::chrono::milliseconds(100));
    const bool nobody = !ask_said_ && !stop_, yes = ask_said_.value_or(false) && !stop_; ask_id_.clear(); pause_ = pause_ || (nobody && steps_); l.unlock();  // an agent waits for him with what it has
    Json said = Json::object({{"type", "asked"}, {"id", id}, {"yes", yes}}); if (nobody) said.set("nobody", true); emit(said); if (nobody) return {}; return yes;
}
void ChatEngine::allow(const Secret& who, const std::string& chat, const std::string& id, bool yes, bool always) {
    const Owner o(who); std::lock_guard<std::mutex> l(queue_); const bool live = now_ && now_->owner.id == o.id && now_->id == chat;
    if (id.empty() && !yes) {
        if (live) { now_->always = false; return; }
        const Room r = room(o, chat); Json j = read(r); if (j.str("runs") == "always") j.set("runs", "ask"), write_file(r, "chat.json", j.dump()); return;
    }
    if (!live) throw std::runtime_error("no such question");
    { std::lock_guard<std::mutex> g(ask_m_); if (ask_id_.empty() || id != ask_id_ || ask_said_) throw std::runtime_error("no such question"); ask_said_ = yes; } if (yes && always) now_->always = true; asked_now_.notify_all();
}
WorkFiles ChatEngine::files(const Secret& who, const std::string& chat) const {
    const Room r = room(Owner(who), chat); if (std::error_code ec; !std::filesystem::exists(fs_path(r.dir + "/chat.json"), ec)) throw std::runtime_error("no such conversation"); return WorkFiles(r.dir, r.vault);
}

}  // namespace mk
