// Answers whose parts are written side by side: for which questions, from which results, and where a part ends.
#include <cstdio>

#include "parts.h"

using namespace mk;
static int bad = 0;
static void check(const std::string& is, const std::string& should, const std::string& what) { const bool ok = is == should; std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str()); if (!ok) std::printf("     is     %s\n     should %s\n", is.c_str(), should.c_str()); bad += !ok; }

int main() {
    for (const char* q : {"胡蝶しのぶ、冨岡義勇、竈門炭治郎の性格と口調を教えて", "Tell me the age and the job of Goku, Vegeta and Frieza"}) check(std::to_string(asks_alike(q)), "1", q);
    for (const char* q : {"胡蝶しのぶ、冨岡義勇、竈門炭治郎を比較して", "のぞみ、はやぶさ、かがやきの最高速度を表にして", "AとBとCの違いは？", "Compare Python, Java and Rust", "Write a story with Goku, Vegeta and Frieza in it", "Python、Java、Rustで同じコードを書いて"}) check(std::to_string(asks_alike(q)), "0", q);

    const auto under = [](const std::string& n, const std::string& s) { return "===== " + n + " =====\n" + s + "\n===== /" + n + " ====="; }; const auto each = [](const std::string& s) { std::string r; for (auto& x : each_found(s, {"A", "B"})) r += "<" + x + ">"; return r; };
    const std::string a = under("A", "[1] a page about both | https://x.example\nA likes apples most of all."), b = under("B", "[1] a page about both | https://x.example\nB likes pears most of all."), again = under("A", "A is fourteen years old.");
    check(each(a + "\n\n" + b + "\n\n" + again + "\n\n(rules)"), "<" + a + "\n\n" + again + "><" + b + ">", "the results of each"); check(each(a), "<" + a + "><>", "nothing was found for one"); check(each("===== A =====\nno end"), "", "no end");
    check(each(a + "\n\n" + b + "\n\n" + under("Not clear about whom", "One of them is tall.")), "", "a passage about nobody knows whom"); check(each(a + "\n\n" + under("B", "[1] a page about both | https://x.example\nA likes apples most of all.")), "", "a passage under two names"); check(std::to_string(each(a + "\n\n" + under("B", "[2] another | https://y.example\nA likes apples most of all.")).empty()), "0", "the same said of another by another page"); check(each(a + "\n\n" + under("C", "C is somebody else.")), "", "somebody else");
    const std::string ja = part_words({"A", "B", "C"}, 1, 7, true), en = part_words({"A", "B", "C"}, 1, 7, false);
    check(std::to_string(ja.find("### B") != ja.npos && ja.find("A、C") != ja.npos && ja.find("[7]") != ja.npos && ja.find('{') == ja.npos), "1", "words in Japanese"); check(std::to_string(en.find("### B") != en.npos && en.find("A, C") != en.npos && en.find("[7]") != en.npos && en.find('{') == en.npos), "1", "words in English");

    const std::string two = "- **Age**: 14 [1]\n- **Job**: none [1]"; struct Cut { const char* what; std::string written, is; bool over; };
    for (const Cut& c : std::vector<Cut>{{"all of it", two + "\n", two, false}, {"another heading", two + "\n\n### C\n- **Age**: 3", two, true}, {"a rule", two + "\n\n---\nIn short", two, true}, {"stars are no rule", "x\n**Job**: none", "x\n**Job**: none", false}, {"a hash is no heading", "x\n#1 in Japan", "x\n#1 in Japan", false},
        {"a call and what announced it", two + "\n\nI look it up again. <function=web_search>", two, true}, {"a call within a point", two + "\n- **Home**: web_search", two + "\n- **Home**:", true}, {"nothing but a call", "<function=web_search>", "", true}}) {
        const auto r = cut_part(c.written, true); check(r.text, c.is, c.what); check(std::to_string(r.over), std::to_string(c.over), std::string("  over: ") + c.what);
        std::string shown; bool grows = true;  // what has been shown is never taken back
        for (size_t n = 1; n <= c.written.size(); n++) { const std::string s = cut_part(c.written.substr(0, n), false).text; grows = grows && s.starts_with(shown) && r.text.starts_with(s); shown = s; }
        check(std::to_string(grows), "1", std::string("  while it is written: ") + c.what);
    }

    PartsInOrder l({"A", "B", "C", "D"}); std::string all = l.more(); check(all, "", "nothing yet");
    l.push(1, "two\n"); check(l.more(), "", "the second waits"); l.push(0, "one"); check(all += l.more(), "### A\n", "the heading of the first"); l.push(0, "\n- more"); check(all += l.more(), "### A\none", "what no later word takes back");
    check(std::to_string(l.push(0, "\n### X")), "0", "the first is over"); check(all += l.more(), "### A\none\n- more\n\n### B\n", "and the second follows"); l.push(3, "four"); check(all += l.the_rest(), "### A\none\n- more\n\n### B\ntwo\n\n### D\nfour", "stopped before the third was begun");
    return bad != 0;
}
