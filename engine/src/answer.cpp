#include "answer.h"

#include <algorithm>
#include <chrono>

#include "platform.h"

namespace mk {

int repeated(const std::vector<int>& t) {
    for (size_t p = 1; p <= 8; p++) { size_t n = std::min(p, t.size()); while (n < t.size() && t[t.size() - 1 - n] == t[t.size() - 1 - n + p]) n++; if (n >= kRepeated) return (int)n; }
    return 0;
}

bool Rounds::push(int token) {
    if (round_) return true;
    last_.push_back(token); if (last_.size() < 6) return false;
    if (last_.size() > 6) last_.erase(last_.begin());
    uint64_t h = 1469598103934665603ull; for (int x : last_) h = (h ^ (uint64_t)(uint32_t)x) * 1099511628211ull, h ^= h >> 29;
    old_.push_back(seen_[h]++ >= 2); olds_ += old_.back(); if ((int)old_.size() > kRound) olds_ -= old_.front(), old_.pop_front();
    return round_ = olds_ >= kRound * 15 / 16;
}

Answer::Answer(const Owner& who, std::string i, int question, bool a, Json o) : owner(who), id(std::move(i)), at(question), added(a), options(std::move(o)), since_(now_s()) {}

void Answer::begin() { { std::lock_guard<std::mutex> l(m_); since_ = now_s(); } tell(Json::object({{"type", "begins"}})); }
void Answer::tell(const Json& e) { { std::lock_guard<std::mutex> l(m_); if (over_) return; add(e); } changed_.notify_all(); }
void Answer::end(const Json& e) { { std::lock_guard<std::mutex> l(m_); if (over_) return; add(e); over_ = true; } changed_.notify_all(); }

void Answer::add(const Json& e) {
    const std::string type = e.str("type");
    if (type == "waiting" || type == "search_waits" || type == "seeing" || type == "reading" || type == "speed") { now_ = line(e); passing_ = type != "speed"; count_++; return; }
    if (passing_) now_.clear();  // waiting, searching later, seeing and reading are over once anything else happens
    if (type != "text" && type != "think") { pieces_.push_back({"", line(e)}); return; }
    if (pieces_.empty() || pieces_.back().type != type) pieces_.push_back({type, ""});
    pieces_.back().text += e.str("delta");
}

void Answer::follow(const std::function<bool(const std::string&)>& send) {
    size_t i = 0, from = 0, seen = 0; std::unique_lock<std::mutex> l(m_);
    std::string out = line(Json::object({{"type", "chat"}, {"id", id}, {"at", at}, {"seconds", now_s() - since_}}));
    for (;;) {
        for (; i < pieces_.size(); i++, from = 0) {
            const Piece& p = pieces_[i]; if (p.type.empty()) { out += p.text; continue; }
            if (from < p.text.size()) out += line(Json::object({{"type", p.type}, {"delta", p.text.substr(from)}}));
            from = p.text.size(); if (i + 1 == pieces_.size()) break;  // it may still grow
        }
        if (seen != count_) { out += now_; seen = count_; }
        if (out.empty()) {
            if (over_) return;
            if (changed_.wait_for(l, std::chrono::seconds(kQuiet)) != std::cv_status::timeout) continue;
            out = line(Json::object({{"type", "alive"}}));
        }
        l.unlock(); const bool here = send(out); l.lock(); if (!here) return; out.clear();
    }
}

}  // namespace mk
