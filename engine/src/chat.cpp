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

namespace fs = std::filesystem;
namespace mk {

static const char* kEffort[] = {"off", "low", "high", "xhigh"};

int sample(const float* l, int n, const Sampling& s, std::mt19937_64& rng) {
    if (s.temperature <= 0 || s.top_k == 1) return int(std::max_element(l, l + n) - l);
    const int k = std::clamp(s.top_k > 0 ? s.top_k : 1000, 1, std::min(n, 1000));
    std::vector<std::pair<float, int>> top; top.reserve(k + 1); auto worse = [](auto& a, auto& b) { return a.first != b.first ? a.first > b.first : a.second < b.second; };
    for (int i = 0; i < n; i++) {
        if ((int)top.size() == k && l[i] <= top.front().first) continue;
        top.push_back({l[i], i}); std::push_heap(top.begin(), top.end(), worse); if ((int)top.size() > k) { std::pop_heap(top.begin(), top.end(), worse); top.pop_back(); }
    }
    std::sort(top.begin(), top.end(), worse);
    std::vector<double> p; double sum = 0; for (auto& t : top) { p.push_back(std::exp((t.first - top[0].first) / s.temperature)); sum += p.back(); }
    double cut = 0; size_t m = 0; while (m < p.size() && cut < s.top_p * sum) cut += p[m++];
    double r = std::uniform_real_distribution<double>(0, cut)(rng); for (size_t i = 0; i < m; i++) if ((r -= p[i]) <= 0) return top[i].second;
    return top[0].second;
}

ChatEngine::ChatEngine(Model& m, const std::string& dir) : m_(m), dir_(dir) {
    fs::create_directories(fs_path(dir_)); auto& t = m.tok;
    im_start_ = t.special("<|im_start|>"); im_end_ = t.special("<|im_end|>"); eos_ = t.special("<|endoftext|>"); think_ = t.special("<think>"); unthink_ = t.special("</think>");
    if (im_start_ < 0 || im_end_ < 0 || think_ < 0 || unthink_ < 0) throw std::runtime_error("the model lacks the chat control tokens");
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

void ChatEngine::put_text(std::vector<int>& t, const std::string& role, const std::string& text) const {
    auto add = [&](const std::string& s) { auto v = m_.tok.encode(s); t.insert(t.end(), v.begin(), v.end()); };
    t.push_back(im_start_); add(role + "\n" + text); t.push_back(im_end_); add("\n");
}
// Only needed when the saved state is missing: rebuilds the conversation's tokens from its text.
std::vector<int> ChatEngine::render(const Json& msgs, size_t from) const {
    std::vector<int> t; auto add = [&](const std::string& s) { auto v = m_.tok.encode(s); t.insert(t.end(), v.begin(), v.end()); };
    for (size_t i = from; i < msgs.a.size(); i++) {
        const Json& x = msgs.a[i]; if (x.str("role") == "user") { put_text(t, "user", x.str("text")); continue; }
        t.push_back(im_start_); add("assistant\n"); t.push_back(think_); add(x.str("think")); t.push_back(unthink_); add(x.str("text")); t.push_back(im_end_); add("\n");
    }
    return t;
}

// Makes `id` the conversation in memory. state_file empty: whichever saved state is usable, newest first.
void ChatEngine::open(const std::string& id, const std::string& state_file) {
    const std::string p = path(id); if (open_id_ == id && st_ && state_file.empty()) return;
    st_.reset(); open_id_.clear(); pending_.clear(); effort_ = -1; covered_ = 0;
    std::vector<std::string> tries; if (state_file.empty()) tries = {p + "/state", p + "/state.prev"}; else if (state_file != "-") tries = {state_file};
    for (auto& f : tries) if (fs::exists(fs_path(f))) try {
        st_ = m_.new_state(p + "/memory"); m_.load(*st_, f); if (st_->meta.size() < 2) throw std::runtime_error("incomplete");
        covered_ = st_->meta[0]; effort_ = st_->meta[1]; pending_.assign(st_->meta.begin() + 2, st_->meta.end()); break;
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

std::string ChatEngine::recall(const std::string&) const { return ""; }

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
        if (covered_ < msgs.a.size()) { auto t = render(msgs, covered_); pending_.insert(pending_.end(), t.begin(), t.end()); covered_ = msgs.a.size(); }

        int effort = 0; for (int i = 0; i < 4; i++) if (opt.str("effort", "off") == kEffort[i]) effort = i;
        std::vector<int> t = pending_; std::string head; auto add = [&](const std::string& s) { auto v = m_.tok.encode(s); t.insert(t.end(), v.begin(), v.end()); };
        if (effort != effort_) head = std::string("Reasoning effort is set to ") + kEffort[effort] + ".";
        const std::string past = recall(text); if (!past.empty()) head += (head.empty() ? "" : "\n\n") + past;
        if (!head.empty()) put_text(t, "system", head);
        effort_ = effort; put_text(t, "user", text);
        t.push_back(im_start_); add("assistant\n"); t.push_back(think_); if (!effort) t.push_back(unthink_);

        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
        if (chat.str("title").empty()) { std::string s = text.substr(0, 90); while (!s.empty() && (s.back() & 0xC0) == 0x80) s.pop_back(); if (s.size() < text.size() && !s.empty() && (s.back() & 0x80)) s.pop_back(); std::replace(s.begin(), s.end(), '\n', ' '); chat.set("title", s); }
        chat.set("updated", (double)ms); msgs.a.push_back(Json::object({{"role", "user"}, {"text", text}}));
        write_file(p + "/chat.json", chat.dump());

        Sampling sp; sp.temperature = std::clamp(opt.num("temperature", 1.0), 0.0, 2.0); sp.top_p = std::clamp(opt.num("top_p", 0.95), 0.01, 1.0); sp.top_k = (int)std::clamp(opt.num("top_k", 20), 0.0, 1000.0);
        std::mt19937_64 rng(opt.find("seed") ? (uint64_t)opt.num("seed") : ((uint64_t)std::random_device{}() << 32 | std::random_device{}()));
        const int limit = (int)std::clamp(opt.num("max_tokens", 32768), 1.0, 1e6);

        std::vector<float> lg(m_.vocab_out()); const double t0 = now_s(); const int read_n = (int)t.size(); run(t, lg.data(), emit); const double read_s = now_s() - t0;
        std::string said, thought; bool thinking = effort > 0, natural = false; int made = 0; const double t1 = now_s(); double told = t1; Utf8Stream u8; std::string batch;
        auto flush = [&](bool all) { if (all) batch += u8.flush(); if (batch.empty()) return; (thinking ? thought : said) += batch; if (!emit(Json::object({{"type", thinking ? "think" : "text"}, {"delta", batch}}))) stop_ = true; batch.clear(); };
        if (pending_.empty()) while (!stop_ && made < limit) {
            const int k = sample(lg.data(), m_.c.vocab, sp, rng); made++;
            if (k == im_end_ || k == eos_) { natural = true; made--; break; }
            if (k == unthink_ && thinking) { flush(true); thinking = false; } else if (!m_.tok.is_control(k)) { batch += u8.push(m_.tok.bytes(k)); flush(false); }
            m_.forward(*st_, &k, 1, lg.data(), 1); m_.accept(*st_, 1);
            if (now_s() - told > 0.5) { told = now_s(); emit(Json::object({{"type", "speed"}, {"tokens", made}, {"seconds", told - t1}, {"used", st_->mem_len}, {"total", st_->len()}})); }
        }
        flush(true); const double gen_s = now_s() - t1;
        if (thinking) pending_.push_back(unthink_);
        pending_.push_back(im_end_); { auto v = m_.tok.encode("\n"); pending_.insert(pending_.end(), v.begin(), v.end()); }

        Json a = Json::object({{"role", "assistant"}, {"think", thought}, {"text", said}, {"tokens", made}, {"seconds", gen_s}}); if (!natural) a.set("stopped", true);
        msgs.a.push_back(a); covered_ = msgs.a.size(); write_file(p + "/chat.json", chat.dump());
        st_->meta = {(int)covered_, effort_}; st_->meta.insert(st_->meta.end(), pending_.begin(), pending_.end());
        if (!again) { std::error_code ec; fs::rename(fs_path(p + "/state"), fs_path(p + "/state.prev"), ec); }
        m_.save(*st_, p + "/state");
        emit(Json::object({{"type", "done"}, {"stopped", !natural}, {"tokens", made}, {"seconds", gen_s}, {"read_tokens", read_n}, {"read_seconds", read_s}, {"used", st_->mem_len}, {"total", st_->len()}, {"ram", (double)rss_bytes()}}));
    } catch (...) { st_.reset(); open_id_.clear(); throw; }
}

Json ChatEngine::status() const {
    return Json::object({{"model", "Qwen4-35B-A3B"}, {"capacity", m_.opt.context}, {"ram", (double)rss_bytes()}, {"kernels", m_.K.name}, {"threads", m_.pool.size()}});
}
}  // namespace mk
