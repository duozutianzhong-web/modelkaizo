#include "chat.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>

#include "platform.h"
#include "server.h"
#include "recall.h"

namespace fs = std::filesystem;
namespace mk {

static const char* kEffort[] = {"off", "low", "high", "xhigh"};

ChatEngine::ChatEngine(Model& m, const std::string& dir) : m_(m), dir_(dir) {
    fs::create_directories(fs_path(dir_)); auto& t = m.tok; const auto& d = m.ws->dir;
    fmt_ = ChatFormat::of(d, t); think_ = t.special("<think>"); unthink_ = t.special("</think>"); if (unthink_ < 0) fmt_.thinking = ChatFormat::NEVER;
    for (const char* k : {"eos_token_id", "eot_token_id"}) if (d.i(k, -1) >= 0) stops_.push_back((int)d.i(k));
    for (auto& n : fmt_.stops) if (const int i = t.special(n); i >= 0) stops_.push_back(i);
}
std::string ChatEngine::path(const std::string& id) const {
    if (id.empty() || id.size() > 40 || !std::all_of(id.begin(), id.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || c == '-'; })) throw std::runtime_error("no such conversation");
    return dir_ + "/" + id;
}
void ChatEngine::write_file(const std::string& file, const std::string& data) const {
    { std::ofstream f(fs_path(file + ".tmp"), std::ios::binary); f << data; f.flush(); if (!f) throw std::runtime_error("cannot write " + file); }
    fs::rename(fs_path(file + ".tmp"), fs_path(file));
}
Json ChatEngine::read(const std::string& id) const {
    std::ifstream f(fs_path(path(id) + "/chat.json"), std::ios::binary); if (!f) throw std::runtime_error("no such conversation");
    std::stringstream s; s << f.rdbuf(); return Json::parse(s.str());
}
std::string ChatEngine::create() {
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    const std::string id = std::to_string(ms) + "-" + std::to_string(std::random_device{}() % 10000); fs::create_directories(fs_path(path(id)));
    write_file(path(id) + "/chat.json", Json::object({{"id", id}, {"title", ""}, {"updated", (double)ms}, {"messages", Json::array()}}).dump()); return id;
}
Json ChatEngine::list() const {
    Json r = Json::array(); std::error_code ec;
    for (auto& e : fs::directory_iterator(fs_path(dir_), ec)) try { Json c = read(e.path().filename().string()); if (c.find("messages")->a.empty()) continue; r.a.push_back(Json::object({{"id", c.str("id")}, {"title", c.str("title")}, {"updated", c.num("updated")}})); } catch (const std::exception&) {}
    std::sort(r.a.begin(), r.a.end(), [](auto& a, auto& b) { return a.num("updated") > b.num("updated"); }); return r;
}
void ChatEngine::remove(const std::string& id) {
    std::unique_lock<std::mutex> l(busy_, std::try_to_lock); if (!l) throw std::runtime_error("busy");
    if (open_id_ == id) { st_.reset(); open_id_.clear(); }
    for (const char* f : {"/chat.json", "/chat.json.tmp", "/state", "/state.tmp", "/state.prev", "/memory.kv", "/memory.rec"}) fs::remove(fs_path(path(id) + f));
    std::error_code ec; fs::remove(fs_path(path(id)), ec);
}

// Only needed when the saved state is missing: rebuilds the conversation's tokens from its text.
void ChatEngine::render(ChatWriter& w, const Json& msgs, size_t from, bool think) const {
    for (size_t i = from; i < msgs.a.size(); i++) {
        const Json& x = msgs.a[i];
        if (x.str("role") == "user") { const bool thought = i + 1 < msgs.a.size() ? !msgs.a[i + 1].str("think").empty() : think; w.add(fmt_.question(x.str("text"), thought, i == 0)); continue; }
        w.add(fmt_.answered(x.str("think"), x.str("text"))); w.layout(fmt_.reply_b);
    }
}

// Makes `id` the conversation in memory. state_file empty: whichever saved state is usable, newest first.
void ChatEngine::open(const std::string& id, const std::string& state_file) {
    const std::string p = path(id); if (open_id_ == id && st_ && state_file.empty()) return;
    st_.reset(); open_id_.clear(); pending_.clear(); reminders_.clear(); effort_ = -1; covered_ = 0;
    std::vector<std::string> tries; if (state_file.empty()) tries = {p + "/state", p + "/state.prev"}; else if (state_file != "-") tries = {state_file};
    for (auto& f : tries) if (fs::exists(fs_path(f))) try {
        st_ = m_.new_state(p + "/memory"); m_.load(*st_, f); if (st_->meta.size() < 2) throw std::runtime_error("incomplete");
        auto& t = st_->meta; covered_ = t[0]; effort_ = t[1]; size_t i = 2;
        if (i < t.size() && t[i] < 0) for (int k = -t[i++]; k > 0; k--, i += 3) reminders_.push_back({t.at(i), t.at(i + 1), t.at(i + 2)});  // tokens are never negative
        pending_.assign(t.begin() + i, t.end()); break;
    } catch (const std::exception& e) { std::fprintf(stderr, "%s: %s\n", f.c_str(), e.what()); st_.reset(); }
    if (!st_) st_ = m_.new_state(p + "/memory");
    // Blocks that saved states refer to are about to be reused: those states must not be loaded any more.
    st_->before_eviction = [p] { std::error_code ec; fs::remove(fs_path(p + "/state"), ec); fs::remove(fs_path(p + "/state.prev"), ec); };
    open_id_ = id;
}

void ChatEngine::run(const std::vector<int>& t, float* logits, const Emit& emit) {
    const int n = (int)t.size(); double told = 0;
    for (int i = 0; i < n;) {
        const int k = std::min(n - i, m_.opt.max_batch); m_.forward(*st_, &t[i], k, logits, i + k == n); i += k;
        if (i < n && now_s() - told > 0.2) { told = now_s(); if (!emit(Json::object({{"type", "reading"}, {"done", i}, {"total", n}}))) stop_ = true; }
        if (i < n && stop_) { m_.accept(*st_, (int)st_->fresh.size()); pending_.assign(t.begin() + i, t.end()); return; }
    }
    m_.accept(*st_, (int)st_->fresh.size()); pending_.clear();
}

// What the model has forgotten and may need for this question. A limited amount, however long the conversation is.
std::string ChatEngine::recall(const std::string& text, Json& shown) {
    const int64_t n = st_->len(), most = std::min<int64_t>(768, st_->capacity / 8); if (st_->mem_len >= n) return "";
    std::erase_if(reminders_, [&](auto& r) { return n - r.at > st_->capacity / 2; });  // may be forgotten again by now
    auto known = [&](int64_t a, int64_t e) { for (auto& r : reminders_) if ((a < r.to && r.from < e) || (a < r.at + most * 2 && r.at < e)) return true; return false; };
    std::string s; int i = 0;
    for (auto& p : find_passages(m_.tok, m_.pool, st_->tokens, st_->forgotten(), known, text, (int)most)) {
        if (p.text.empty()) continue;
        s += (s.empty() ? "" : "\n\n") + ("[" + std::to_string(++i) + "]\n") + p.text; shown.a.push_back(p.text); reminders_.push_back({(int)p.at, (int)p.end, (int)n});
    }
    return s.empty() ? s : "この会話のずっと前の部分からの抜粋(古い順)。次の発言に関係があれば使ってください。\n\n" + s;
}

void ChatEngine::send(const std::string& id, std::string text, const Json& opt, bool again, const Emit& emit) {
    std::unique_lock<std::mutex> l(busy_, std::try_to_lock); if (!l) throw std::runtime_error("まだ前の返答を作成中です");
    stop_ = false; Json chat = read(id); Json& msgs = *const_cast<Json*>(chat.find("messages")); const std::string p = path(id);
    try {
        if (again) {
            if (msgs.a.size() < 2 || msgs.a[msgs.a.size() - 2].str("role") != "user") throw std::runtime_error("やり直せる発言がありません");
            text = msgs.a[msgs.a.size() - 2].str("text"); msgs.a.resize(msgs.a.size() - 2);
            open(id, msgs.a.empty() ? "-" : p + "/state.prev"); std::error_code ec; fs::remove(fs_path(p + "/state"), ec);
            if (covered_ > msgs.a.size()) open(id, "-");  // the older state is not older after all: start over from the text
        } else open(id, "");
        int effort = 0; for (int i = 0; i < 4; i++) if (opt.str("effort", "off") == kEffort[i]) effort = i;
        if (fmt_.thinking == ChatFormat::NEVER) effort = 0;
        const bool think = effort > 0, fresh = pending_.empty() && !st_->len(); ChatWriter w(m_.tok); w.tokens = pending_;
        if (fresh) w.add(fmt_.open(think)); else { ChatWriter e(m_.tok); e.layout(fmt_.reply_b); w.text(e.take_tail()); }
        render(w, msgs, covered_, think); covered_ = msgs.a.size();
        Json recalled = Json::array(); std::string note = recall(text, recalled); if (!recalled.a.empty()) emit(Json::object({{"type", "recalled"}, {"texts", recalled}}));
        if (fmt_.thinking == ChatFormat::LEVELS && effort != effort_) {
            const std::string& told = fmt_.efforts[effort];
            if (fmt_.effort_alone) w.add(fmt_.note(told)); else note = told + (note.empty() ? "" : "\n\n") + note;
        }
        if (!note.empty() && !fmt_.system_in_user) { w.add(fmt_.note(note)); note.clear(); }
        effort_ = effort; w.add(fmt_.question(note.empty() ? text : note + "\n\n" + text, think, msgs.a.empty())); w.add(fmt_.answer(think)); w.flush(); const std::vector<int> t = std::move(w.tokens);

        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
        if (chat.str("title").empty()) { std::string s = text.substr(0, 90); while (!s.empty() && (s.back() & 0xC0) == 0x80) s.pop_back(); if (s.size() < text.size() && !s.empty() && (s.back() & 0x80)) s.pop_back(); std::replace(s.begin(), s.end(), '\n', ' '); chat.set("title", s); }
        chat.set("updated", (double)ms); msgs.a.push_back(Json::object({{"role", "user"}, {"text", text}}));
        write_file(p + "/chat.json", chat.dump());

        Sampling sp; sp.temperature = std::clamp(opt.num("temperature", 1.0), 0.0, 2.0); sp.top_p = std::clamp(opt.num("top_p", 0.95), 0.01, 1.0); sp.top_k = (int)std::clamp(opt.num("top_k", 20), 0.0, 1000.0);
        const int limit = (int)std::clamp(opt.num("max_tokens", 32768), 1.0, 1e6);

        std::vector<float> lg(m_.vocab_out()); const double t0 = now_s(); const int read_n = (int)t.size(); run(t, lg.data(), emit); const double read_s = now_s() - t0;
        std::string said, thought; bool thinking = think && !fmt_.think_on.empty(), natural = false; int made = 0; const double t1 = now_s(); double told = t1; Utf8Stream u8; std::string batch;
        auto flush = [&](bool all) { if (all) batch += u8.flush(); std::string& to = thinking ? thought : said; if (to.empty()) batch.erase(0, batch.find_first_not_of(" \n")); if (batch.empty()) return; to += batch; if (!emit(Json::object({{"type", thinking ? "think" : "text"}, {"delta", batch}}))) stop_ = true; batch.clear(); };
        auto take = [&](int k) {
            if (std::find(stops_.begin(), stops_.end(), k) != stops_.end()) { natural = true; return false; }
            if (stop_ || made >= limit) return false;
            made++;
            if (k == unthink_ && thinking) { flush(true); thinking = false; } else if (k == think_ && said.empty()) thinking = true; else if (!m_.tok.is_control(k)) { batch += u8.push(m_.tok.bytes(k)); flush(false); }
            return true;
        };
        Decoder dec(m_, sp, opt.find("seed") ? (uint64_t)opt.num("seed") : ((uint64_t)std::random_device{}() << 32 | std::random_device{}()));
        bool ended = !pending_.empty(); int last = 0; if (!ended) { last = dec.pick(lg.data()); ended = !take(last); }
        while (!ended) {
            last = dec.step(*st_, last, take, ended);
            if (now_s() - told > 0.5) { told = now_s(); emit(Json::object({{"type", "speed"}, {"tokens", made}, {"seconds", told - t1}, {"used", st_->mem_len}, {"total", st_->len()}})); }
        }
        flush(true); const double gen_s = now_s() - t1;
        if (thinking) pending_.push_back(unthink_);
        { ChatWriter e(m_.tok); e.layout(fmt_.reply_b); pending_.insert(pending_.end(), e.tokens.begin(), e.tokens.end()); }  // plain text at its end is put in front of the next question

        Json a = Json::object({{"role", "assistant"}, {"think", thought}, {"text", said}, {"tokens", made}, {"seconds", gen_s}}); if (!natural) a.set("stopped", true);
        if (!recalled.a.empty()) a.set("recalled", recalled);
        msgs.a.push_back(a); covered_ = msgs.a.size(); write_file(p + "/chat.json", chat.dump());
        st_->meta = {(int)covered_, effort_};
        if (!reminders_.empty()) { st_->meta.push_back(-(int)reminders_.size()); for (auto& r : reminders_) for (int x : {r.from, r.to, r.at}) st_->meta.push_back(x); }
        st_->meta.insert(st_->meta.end(), pending_.begin(), pending_.end());
        if (!again) { std::error_code ec; fs::rename(fs_path(p + "/state"), fs_path(p + "/state.prev"), ec); }
        m_.save(*st_, p + "/state");
        emit(Json::object({{"type", "done"}, {"stopped", !natural}, {"tokens", made}, {"seconds", gen_s}, {"read_tokens", read_n}, {"read_seconds", read_s}, {"used", st_->mem_len}, {"total", st_->len()}, {"ram", (double)rss_bytes()}}));
    } catch (...) { st_.reset(); open_id_.clear(); throw; }
}

Json ChatEngine::status() const {
    std::unique_lock<std::mutex> l(busy_, std::try_to_lock);
    return Json::object({{"version", kVersion}, {"busy", !l}, {"model", m_.name}, {"thinking", fmt_.thinking == ChatFormat::LEVELS ? "levels" : fmt_.thinking == ChatFormat::SWITCH ? "switch" : "none"}, {"capacity", m_.opt.context}, {"ram", (double)rss_bytes()}, {"kernels", m_.K.name}, {"threads", m_.pool.size()}});
}
}  // namespace mk
