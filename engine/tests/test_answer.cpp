// Whoever follows an answer hears all of it once, no matter when they begin, how slow they are, and who leaves.
#include <atomic>
#include <cstdio>
#include <thread>

#include "answer.h"
#include "platform.h"

using namespace mk;
static int bad = 0;
static void check(bool ok, const char* what) { std::printf("%s %s\n", ok ? "ok  " : "FAIL", what); bad += !ok; }
static void wait(double s) { std::this_thread::sleep_for(std::chrono::duration<double>(s)); }

struct Heard {
    std::string think, text, order; int waiting = 0, at = -1;
    bool operator()(const std::string& s) {
        for (size_t p = 0, e; (e = s.find("\n\n", p)) != std::string::npos; p = e + 2) {
            const Json j = Json::parse(s.substr(p + 6, e - p - 6)); const std::string t = j.str("type");
            if (t == "text") text += j.str("delta"); else if (t == "think") think += j.str("delta");
            if (t == "waiting") waiting++; else if (t == "chat") at = (int)j.num("at");
            if (t != "speed" && t != "alive" && (order.empty() || order.back() != t[0])) order += t[0];
        }
        return true;
    }
};

static std::vector<int> times(std::vector<int> before, const std::vector<int>& piece, int n) { for (int i = 0; i < n; i++) before.push_back(piece[i % piece.size()]); return before; }

int main() {
    check(!repeated({}) && !repeated(times({}, {1, 2, 3, 4, 5, 6, 7, 8, 9}, 1000)), "nothing, and a piece of 9 tokens, do not count as repeated");
    for (int p = 1; p <= 8; p++) { std::vector<int> piece; for (int i = 0; i < p; i++) piece.push_back(i + 1); const std::string what = "a piece of " + std::to_string(p); check(!repeated(times({50, 51}, piece, 100)), (what + " may fill 100 tokens").c_str()); check(repeated(times({50, 51}, piece, kRepeated)) == kRepeated, (what + " may not go on").c_str()); }
    check(!repeated(times(times({}, {7}, 1000), {8}, 1)), "only the end counts");
    const auto when = [](const std::vector<int>& t) { Rounds r; for (size_t i = 0; i < t.size(); i++) if (r.push(t[i])) return (int)i + 1; return 0; };
    std::vector<int> part, fresh; for (int i = 0; i < 300; i++) part.push_back(i * 7919 % 1009); for (int i = 0; i < 20000; i++) fresh.push_back(int(uint32_t(i) * 2654435761u >> 18));
    check(!when(fresh) && !when(times({}, part, 600)) && !when(times(fresh, part, 700)), "thoughts that go on, or say a thing twice, are not cut short");
    for (int p : {1, 8, 50, 300}) { const int n = when(times({5, 6}, std::vector<int>(part.begin(), part.begin() + p), 5000)); check(n >= 240 && n < 3 * p + 300, ("thoughts that go round after " + std::to_string(p) + " tokens are noticed").c_str()); }
    std::vector<int> mixed; uint32_t x = 1; for (int i = 0; i < 600; i++) { x = x * 1103515245 + 12345; const int s = x >> 16 & 7; for (int j = 0; j < 11; j++) mixed.push_back(s * 20 + j); }
    check(when(mixed) > 250 && when(mixed) < 3000, "and those that say the same few sentences in any order");
    Answer a(Secret{}, "1-1", 4, true, Json::object()); std::string think, text; std::vector<Heard> all(24); std::vector<std::thread> threads; std::atomic<bool> written{false};
    a.tell(Json::object({{"type", "waiting"}, {"before", 1}}));
    for (size_t i = 0; i < all.size(); i++) threads.emplace_back([&, i] {
        if (i) wait(0.02 * i); a.follow([&, i](const std::string& s) { if (i % 6 == 1) wait(0.05); return all[i](s); });  // the last ones begin after the end
    });
    std::thread stuck([&] { a.follow([&](const std::string&) { while (!written) wait(0.01); return false; }); }), gone([&] { int n = 3; a.follow([&](const std::string&) { return --n > 0; }); });
    wait(0.05); a.begin(); a.tell(Json::object({{"type", "reading"}, {"done", 1}})); const double t0 = now_s();
    auto say = [&](const char* type, std::string& to, int n) { for (int i = 0; i < n; i++) { const std::string d = std::to_string(i) + "、\n"; to += d; a.tell(Json::object({{"type", type}, {"delta", d}})); if (i % 50 == 0) { a.tell(Json::object({{"type", "speed"}, {"tokens", i}})); wait(0.002); } } };
    say("think", think, 2000); a.tell(Json::object({{"type", "search"}, {"goal", "x"}})); say("text", text, 5000); const double took = now_s() - t0; written = true;
    a.end(Json::object({{"type", "done"}})); a.tell(Json::object({{"type", "text"}, {"delta", "too late"}})); a.end(Json::object({{"type", "error"}}));
    for (auto& t : threads) t.join(); stuck.join(); gone.join(); bool same = true, order = true;
    for (auto& h : all) { same = same && h.think == think && h.text == text && h.at == 4; order = order && (h.order == "cwbtstd" || h.order == "cbtstd" || h.order == "cbrtstd" || h.order == "cwbrtstd"); if (!order) std::printf("%s\n", h.order.c_str()); }
    check(same, "all of it, once"); check(order, "in order"); check(all[0].waiting == 1 && !all.back().waiting, "waiting is forgotten once it is over"); check(took < 5, "nobody holds up the writing");
    return bad;
}
