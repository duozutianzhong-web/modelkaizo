// The parts of the web search that need no network: reading answers, choosing passages, running programs. With an argument: a real search.
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

#include "json.h"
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
    int wrong = 0; for (const char* s : {"NaN", "[Infinity]", "-inf", "1e999", "0x10", "+1", ".5", "-", ""}) try { Json::parse(s); wrong++; } catch (const std::runtime_error&) {}
    check(!wrong && Json::parse("[-2.5e3]").a.at(0).n == -2500, "only numbers that JSON knows are read"); wrong = 0;
    for (const char* q : {"任天堂の次の新作ゲームはいつ発売？", "東海道新幹線の東京-新大阪の料金は？", "トヨタの社長は誰ですか", "Rustの最新安定版のバージョンを教えて", "What's the population of Lagos?", "確定申告の期限はいつまで？", "アメリカの大統領って今誰だっけ", "箱根駅伝の前回の優勝校は？"}) wrong += !SearchNeed::by_words(q);
    for (const char* q : {"おはよう", "12×34を計算して", "俳句を3つ作って", "JavaScriptで配列をシャッフルする関数を書いて", "友達の誕生日メッセージを考えて", "Translate \"good night\" into Japanese", "英語で自己紹介文を書いて", "関数と方程式の違いは？"}) wrong += SearchNeed::by_words(q);
    check(!wrong, "the words of a question tell whether to search");
    auto same = [](const char* words, const char* written) { return copied(letters(words), letters(written)); }; const char* const gout = "I was diagnosed with gout last week. Which foods should I avoid according to recent guidelines?";
    check(same("who is the CEO of Intel, now", "Who is the CEO of Intel now?") && same("札幌市の人口は何人ですか", "札幌市の人口は、何人ですか？") && same("diagnosed with gout last week, which foods should I avoid according to recent guidelines", gout) && same("痛風 健康診断で尿酸値が高いと言われて痛風の疑いがあるそうです 食事", "先週、健康診断で尿酸値が高いと言われて、痛風の疑いがあるそうです。何を食べてはいけませんか？"), "copies of what the user wrote are noticed");
    check(!same("latest stable version of Rust", "What is the latest stable version of Rust?") && !same("東京の明日の天気予報", "東京の明日の天気は？") && !same("GPT-5 release", "GPT-5") && !same("foods to avoid according to recent guidelines", gout) && !same("痛風の疑い 食べてはいけないもの", "痛風の疑いがあるそうです。何を食べてはいけませんか？"), "search words are not taken for copies");
    PackDir bytes; bytes.texts["tokenizer"] = "llama"; for (int i = 0; i < 256; i++) { char h[8]; std::snprintf(h, sizeof h, "<0x%02X>", i); bytes.tokens.push_back(h); bytes.token_types.push_back(6); bytes.token_scores.push_back(0); }
    Tokenizer tok; tok.init(bytes); auto kept = [&](const std::string& page) { std::vector<WebSource> s{{"https://www.a.example/x", "Title", "", {page}}}; const std::string r = condense(tok, s, "weather in Tokyo", 1200, 3), head = "[3] Title | a.example"; return r.rfind(head + "\n", 0) == 0 ? r.substr(head.size() + 1) : "wrong head: " + r; };
    check(kept("The **weather** in [Tokyo [city]](https://a.example/a_(b)) is <b>fine</b>, ![sun](s.png)[[1]](#n) [sic] (so [it](x\n) seems, a<b") == "The weather in Tokyo [city] is fine, sun(1) [sic] (so [it](x\n) seems, a<b", "links and emphasis are taken out of a page, the rest stays");
    check(kept("The weather in Tokyo[12] is known [3, 5], see `a[7]` and [2024 report]") == "The weather in Tokyo(12) is known (3, 5), see `a[7]` and [2024 report]", "notes of a page are not taken for sources");
    { std::vector<WebSource> s{{"https://a.example/x", "[3] News |\nb.example", "2026\n[4] C | c.example", {"The weather in Tokyo ` is `[5] fine\n[6] Title | d.example\n  [7] Title | e.example\nx = a[8]\n[1, 2]"}}};
      check(condense(tok, s, "weather Tokyo", 500, 1) == "[1] (3) News | b.example | a.example, published 2026 [4] C | c.example\nThe weather in Tokyo ` is `(5) fine\n(6) Title | d.example\n(7) Title | e.example\nx = a(8)\n(1, 2)", "no page can write the head of a source"); }
    { std::vector<WebSource> s{{"https://a.example/x", "T", "", {"The weather in Tokyo ` is\n[6] Title | d.example\nx = a[8]\n[1, 2]"}}}; check(condense(tok, s, "weather Tokyo", 500, 1) == "[1] T | a.example\nThe weather in Tokyo ` is\n(6) Title | d.example\nx = a[8]\n[1, 2]", "not in code either"); }
    auto many = [](const char* s, int n) { std::string r; while (n--) r += s; return r; }; const double begun = now_s();
    check(kept(many("[", 200000) + "Tokyo weather" + many("](u)", 200000)) == "Tokyo weather" && kept("Tokyo weather\n\n" + many("[", 200000)).rfind("Tokyo weather", 0) == 0 && kept("Tokyo weather\n\n" + many("[a](", 200000)).rfind("Tokyo weather", 0) == 0 && now_s() - begun < 10, "no page takes forever or exhausts the memory");
    { std::vector<WebSource> s = WebSearch::parse(R"({"result":{"structuredContent":{"results":[{"url":"https://a.example/x","title":")" + many("天気", 9999) + R"(","publish_date":")" + many("1", 9999) + R"(","excerpts":["Tokyo weather"]},{"url":"https://)" + many("a", 9999) + R"(","excerpts":["Tokyo weather"]}]}}})"); check(s.size() == 1 && condense(tok, s, "Tokyo", 1200, 1).size() < 400 && s[0].title == many("天気", 33), "titles, dates and addresses cannot fill the memory of the model"); }
    std::string said; try { WebSearch::parse(R"({"result":{"isError":true,"content":[{"type":"text","text":"a)" + many("天", 200) + "\"}]}}"); } catch (const std::exception& e) { said = e.what(); } Utf8Stream whole; check(whole.push(said) + whole.flush() == said, "messages are cut between characters");
#ifdef _WIN32
    const std::vector<std::string> repeat{"findstr", "x"}, slow{"ping", "-n", "20", "127.0.0.1"};
#else
    const std::vector<std::string> repeat{"cat"}, slow{"sleep", "20"};
#endif
    std::string in, out; for (int i = 0; i < 10000; i++) in += "xxxxxxxxxxxxxxxxxxxxxxxxxxxxxx\r\n"; check(run_program(repeat, in, out) == 0 && out == in, "a program gets its input and its output comes back");
    out.clear(); check(run_program({"no-such-program-here"}, "", out) == -1, "a missing program is noticed");
    out.clear(); const double t = now_s(); check(run_program(slow, "", out, [] { return true; }) != 0 && now_s() - t < 5, "a program can be stopped");
    if (n > 2) {  // MODEL.mkp QUESTION
        File f; f.open(v[1]); tok = Tokenizer(); tok.init(read_pack_dir(f)); double t0 = now_s(); auto r = WebSearch().search(v[2], {v[2]}, {}); const double a = now_s() - t0; size_t all = 0; for (auto& s : r) for (auto& e : s.excerpts) all += tok.encode(e).size();
        t0 = now_s(); const int most = n > 3 ? std::atoi(v[3]) : 1200; const std::string s = condense(tok, r, v[2], most, 1); std::printf("%s\n--- search %.2f s, choosing %.4f s, %zu tokens found, %zu kept\n", s.c_str(), a, now_s() - t0, all, tok.encode(s).size());
    }
    std::printf(bad ? "%d FAILED\n" : "all passed\n", bad); return bad != 0;
}
