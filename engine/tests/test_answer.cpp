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
    check(!repeated({}) && !repeated(times({}, {1, 2, 3, 4, 5, 6, 7, 8, 9}, 200)), "nothing, and a piece of 9 tokens that fills 200, do not count as repeated");
    for (int p = 1; p <= 8; p++) { std::vector<int> piece; for (int i = 0; i < p; i++) piece.push_back(i + 1); const std::string what = "a piece of " + std::to_string(p); check(!repeated(times({50, 51}, piece, 100)), (what + " may fill 100 tokens").c_str()); check(repeated(times({50, 51}, piece, kRepeated)) == kRepeated - p, (what + " may not go on, and stays once").c_str()); }
    check(!repeated(times(times({}, {7}, 1000), {8}, 1)), "only the end counts");
    {   // a story that tells its last scene once more
        std::string scene, start = "波が岩を叩いた。\n\n老人は灯台の階段をゆっくりと昇った。\n\n"; for (int i = 0; i < 9; i++) scene += "「" + std::string(1, char('a' + i)) + "の刻に船が来ると、あの人は言っていたのだ」\n\n";
        {   // a plan before the story
            std::string tale; for (int i = 0; i < 8; i++) tale += "美咲は階段をのぼり、沖を行く船のために灯りをともした。\n\n"; const auto at = [&](const std::string& x, bool asked) { return preface(x + tale, asked); };
            const std::string plan = "つまらない、という指摘は、美咲が見ているだけの受動的な物語だったから。だから、舟の主を父にして、美咲に選ばせる。場面は四つ。一つ、階段で足音を聞く。二つ、舟を引き上げる。秘密は父だけが知っている。前の版の「小さな灯り」を父の告白に使う。\n\n", one = "美咲がただ見ているだけで山場がなかったので、舟の主と対立する話に変えた。\n\n";
            const std::string three = "つまらない、という指摘は、老人が茶をいれて黙って座るだけの受動的な物語で、娘が来た理由も葛藤もなかった点だと受け取った。だから、探す相手を母にし、老人がその兄であることを秘密として持たせ、二人の対立に据え直す。\n\n場面は四つ。一つ、冬の夕方、駅の待合室で老人がストーブに火を入れ、濡れた娘が扉を開ける。二つ、娘が母のことを話す。三つ、老人が若かった頃のことを話す。四つ、朝の汽車で娘が発つ。\n\n秘密は老人だけが知っている。娘の前では老人は口にしない。前の版の「古い切符」を老人の告白に使う。\n\n";
            const std::string sheet = "駅の老人が主人公、300字程度の物語を新規に書く。人称は一人称「私」。場面は三つに絞る。\n\n一、冬の駅。老人と娘。\n二、汽車が来ない。\n三、朝、娘が発つ。\n\n秘密（切符のこと）は老人だけのもの。娘は知らない。\n\n";
            for (const char* gap : {"\n\n", "\n"}) for (bool asked : {false, true}) {
                const std::string g = gap, who = "駅長の孫の「私」が語り手。サチは姉として駅を手伝い、駅長とは口でぶつかる。前より静かに始める。" + g, end = "二人の争点は時計の扱い。サチは進めたい、駅長は止めたい。ここで最後の場面に持っていく。\n\n";
                for (const std::string& x : {who + "場面は四つ。一つ、冬の駅、雪の朝。二つ、待合室。三つ、二月の時刻表。四つ、灯を点す夜。" + g + end, who.substr(0, who.size() - g.size()) + "場面は三つ。" + g + "1. 冬の駅\n2. 待合室\n3. 灯を点す夜" + g + end}) check(at(x, asked) == x.size(), "scenes that are counted are a plan");
            }
            for (const char* x : {"これは芝居だ。場面は三つ。海と、小屋と、もう一度海。語り手は私がやる。\n\n", "この物語の語り手は、もう生きていない。それでも読者のみなさんには、結末まで聞いてほしい。\n\n", "思い出す場面は二つある。どちらも冬だった。\n\n", "「場面は二つ。一つ、海。二つ、小屋」と座長は言った。\n\n", "座長は言った。「場面は二つ。一つ、海。二つ、小屋」\n\n"}) for (bool asked : {false, true}) check(at(x, asked) == 0, (std::string("it speaks of its scenes and stays: ") + x).c_str());
            for (bool asked : {false, true}) check(at(sheet, asked) == sheet.size(), "a plan like a sheet");
            for (bool asked : {false, true}) check(at(three, asked) == three.size(), "a plan of three paragraphs");
            for (bool asked : {false, true}) check(at(plan, asked) == plan.size() && at(plan + "1. 階段\n2. 舟\n\n---\n\n", asked) > plan.size() + 20, "a plan is known");
            check(at(plan.substr(0, plan.size() - 1), true) == plan.size() - 1, "with no empty line behind it, too"); check(at(one, true) == one.size(), "one sentence that was asked for"); check(preface(plan + "美咲は階段をのぼった。", true) == 0, "nothing is taken away as long as no story follows");
            for (const char* x : {"これは、祖父から聞いた話だ。\n\n", "拝啓　父上様\n\n前の手紙は書き直した。今度は本当のことを書くことにした。\n\n", "その秘密は、美咲だけが知っていた。あの場面を、彼女は何度も思い出した。\n\n", "「つまらない、という指摘は正しい。場面は四つ、結末は書き直します」と編集者は言った。\n\n", "編集者は原稿を置いた。結末が弱い、と言った。\n\n", "老人は少年に粥を出すことにした。今度は冷めていなかった。\n\n", ""}) for (bool asked : {false, true}) check(at(x, asked) == 0, (std::string("the story begins so: ") + x).c_str());
        }
        const std::string on = "朝になって霧が晴れた。\n\n"; check(told_twice(start + scene + on) == std::string::npos, "told once"); check(told_twice(start + scene + on + scene) == (start + scene + on).size(), "told twice it is cut where it begins again");
        check(told_twice(start + scene + on + "老人は、また階段を昇った。\n" + scene) != std::string::npos && told_twice(start + scene + on + scene.substr(0, scene.size() / 3)) == std::string::npos, "a few lines may come back"); check(told_twice("") == std::string::npos && told_twice("はい\nはい\nはい\nはい\nはい\nはい\nはい\nはい\nはい\n") == std::string::npos, "nor do short ones count");
    }
    { const std::vector<int> end{60, 61, 62, 63}; check(repeated(times({50, 51}, end, 32 * 4)) == 31 * 4, "of 32 times （了） one is left"); }
    {   // a list that goes round counts on; counting does not go round, and a form has more lines
        const std::vector<int> three = times({}, {kNumber, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, kNumber, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, kNumber, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56}, 51 * 6);
        check(repeated(three) == 51 * 5 && !repeated(times({}, {kNumber, 1}, 3000)) && !repeated(times({}, {kNumber, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11}, 1000)), "three numbered points in turn are noticed, counting and a form are not");
        const auto at = [](const std::string& s, const char* piece) { return numbers_line(s, s.size(), piece); };
        check(at("a\n**", "8") && at("a\n**8", "5") && at("", "1") && at("a\n\n### ", "3") && !at("a\n**85. ", "ゼ") && !at("a\n**85. 塩", "3") && !at("| ", "1"), "the number of a line is the one it begins with");
    }
    for (int p : {9, 16, 60, 700}) {  // a sentence, or a whole scene: the first stays, and nothing before it is lost
        std::vector<int> piece, some; for (int i = 0; i < p; i++) piece.push_back(1000 + i); for (int i = 0; i < 400; i++) some.push_back(i); int at = 0, gone = 0;
        for (int n = 1; n < 40 * p + 300 && !at; n++) if ((gone = repeated(times(some, piece, n)))) at = n;
        check(at == std::max(256, 6 * p) && 400 + at - gone == 400 + p, ("a piece of " + std::to_string(p) + " that goes round is noticed, and stays once").c_str());
        check(!repeated(times(some, piece, 5 * p)) && !repeated(times(some, piece, 20 * p), 20) && repeated(times(some, piece, std::max(256, 26 * p)), 20), "a refrain and what was asked for 20 times stay");
    }
    for (auto& [q, n] : std::vector<std::pair<std::string, int>>{{"「今日もよい一日でした」と20回書いて", 20}, {"同じ文を３０行書いて", 30}, {"ありがとうを百二十回", 120}, {"Write it 25 times", 25}, {"「がんばれ」 x30", 30}, {"このxは5と等しい", 0}, {"この文を繰り返して", 50}, {"雪の夜の短い物語を書いて", 0}, {"2025年の売上は？", 0}, {"3000文字で書いて", 0}}) check(times_asked(q) == n, ("how often it is wanted: " + q + " " + std::to_string(times_asked(q))).c_str());
    check(in_rows("a\n```c\nx = 1;\nx = 1;\n") && in_rows("| a |\n|---|\n| | |\n") && !in_rows("```\nx\n```\nThen") && !in_rows("雪が降る。") && !in_rows("| a |\n\nund"), "in a program or a table equal lines are left longer");
    const std::string tale = "雪だ。\n\n彼は「寒い。」と言った。\n\n彼は「寒い。」と言った。"; const size_t mid = tale.find("と言った") + 3;
    check(tale.substr(0, sentence_end(tale, mid)) == "雪だ。\n\n彼は「寒い。」と言った。" && sentence_end(tale, 11) == 11 && sentence_end(tale, 9) == 9 && sentence_end("One. Two is. Two is.", 7) == 12 && sentence_end("abc", 2) == 2, "what is left ends with its sentence");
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
