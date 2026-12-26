// The parts of the web search that need no network: reading answers, choosing passages, running programs. With an argument: a real search.
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

#include "pack.h"
#include "platform.h"
#include "search_need.h"
#include "web_search.h"

using namespace mk;
static int bad = 0;
static void check(bool ok, const char* what) { std::printf("%s %s\n", ok ? "ok  " : "FAIL", what); bad += !ok; }
static bool throws(const std::string& s) { try { WebSearch::parse(s); return false; } catch (const std::runtime_error&) { return true; } }

int main(int n, char** v) {
    const std::string answer = R"J({"jsonrpc":"2.0","id":1,"result":{"content":[{"type":"text","text":"{}"}],"structuredContent":{"results":[{"url":"https://a.example/x","title":"A","publish_date":"2026-01-02","excerpts":["one\ntwo"]},{"url":"javascript:alert(1)","title":"B","excerpts":["bad"]},{"url":"https://c.example/","title":null,"publish_date":null,"excerpts":[]}]}}})J";
    for (const std::string& s : {answer, "event: message\ndata: " + answer + "\n\n"}) { const auto r = WebSearch::parse(s); check(r.size() == 1 && r[0].url == "https://a.example/x" && r[0].date == "2026-01-02" && r[0].excerpts.at(0) == "one\ntwo", "an answer is read, other addresses than web pages are left out"); }
    check(throws("<html>") && throws(R"({"jsonrpc":"2.0","id":1,"error":{"code":-32000,"message":"no"}})") && throws(R"({"result":{"isError":true,"content":[{"type":"text","text":"no"}]}})"), "errors are reported");
    { const auto r = WebSearch::parse(R"({"result":{"structuredContent":{"results":[{"url":"https://a.example/)" + std::string(3000, 'x') + R"(","title":"A","excerpts":["one"]},{"url":"https://b.example/","title":")" + [] { std::string s; for (int i = 0; i < 100; i++) s += "東"; return s; }() + R"(","excerpts":["two"]}]}}})"); check(r.size() == 1 && r[0].url == "https://b.example/" && r[0].title.size() == 198, "endless addresses are left out, long titles cut between two characters"); }
    int wrong = 0;
    for (const char* q : {"任天堂の次の新作ゲームはいつ発売？", "東海道新幹線の東京-新大阪の料金は？", "トヨタの社長は誰ですか", "Rustの最新安定版のバージョンを教えて", "What's the population of Lagos?", "確定申告の期限はいつまで？", "アメリカの大統領って今誰だっけ", "箱根駅伝の前回の優勝校は？"}) wrong += !SearchNeed::by_words(q);
    for (const char* q : {"おはよう", "12×34を計算して", "俳句を3つ作って", "JavaScriptで配列をシャッフルする関数を書いて", "友達の誕生日メッセージを考えて", "Translate \"good night\" into Japanese", "英語で自己紹介文を書いて", "関数と方程式の違いは？"}) wrong += SearchNeed::by_words(q);
    check(!wrong, "the words of a question tell whether to search");
#ifndef _WIN32
    std::string out; check(run_program({"cat"}, std::string(300000, 'x') , out) == 0 && out.size() == 300000, "a program gets its input and its output comes back");
    out.clear(); check(run_program({"no-such-program-here"}, "", out) == -1, "a missing program is noticed");
    out.clear(); const double t = now_s(); check(run_program({"sleep", "20"}, "", out, [] { return true; }) != 0 && now_s() - t < 5, "a program can be stopped");
#endif
    if (n > 2) {  // MODEL.mkp QUESTION
        File f; f.open(v[1]); const PackDir d = read_pack_dir(f); Tokenizer tok; tok.init(d); double t0 = now_s(); auto r = WebSearch().search(v[2], {v[2]}, {}); const double a = now_s() - t0; size_t all = 0; for (auto& s : r) for (auto& e : s.excerpts) all += tok.encode(e).size();
        t0 = now_s(); const int most = n > 3 ? std::atoi(v[3]) : 1200; const std::string s = condense(tok, r, v[2], most, 1); std::printf("%s\n--- search %.2f s, choosing %.4f s, %zu tokens found, %zu kept\n", s.c_str(), a, now_s() - t0, all, tok.encode(s).size());
    }
    std::printf(bad ? "%d FAILED\n" : "all passed\n", bad); return bad != 0;
}
