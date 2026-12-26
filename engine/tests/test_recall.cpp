// Finding what has dropped out of the attention memory, without a model: every byte is a token.
#include <cstdio>

#include "pack.h"
#include "recall.h"

using namespace mk;
static int bad = 0;
static void check(bool ok, const char* what) { std::printf("%s %s\n", ok ? "ok  " : "FAIL", what); bad += !ok; }

int main() {
    PackDir d; d.texts["tokenizer"] = "llama"; for (int i = 0; i < 256; i++) { char h[8]; std::snprintf(h, sizeof h, "<0x%02X>", i); d.tokens.push_back(h); d.token_types.push_back(6); d.token_scores.push_back(0); }
    d.tokens.push_back("<end>"); d.token_types.push_back(3); d.token_scores.push_back(0);
    Tokenizer tok; tok.init(d); ThreadPool pool(2); std::vector<int> t; size_t forgotten = 0;
    auto say = [&](const std::string& s) { for (unsigned char c : s) t.push_back(c); t.push_back(256); };
    auto ask = [&](const std::string& q, int most = 768) { std::vector<char> gone(t.size() / 4); std::fill(gone.begin(), gone.begin() + forgotten / 4, 1); std::string r; int64_t n = 0; for (auto& p : find_passages(tok, pool, t, gone, [](int64_t, int64_t) { return false; }, q, most)) { r += p.text + "\n"; n += p.end - p.at; } return n > most ? "too much" : r; };
    auto fill = [&](int from, int to) { for (int i = from; i < to; i++) { std::string s; for (int k = 0; k < 12; k++) s += "w" + std::to_string((i * 91 + k * k * 7) % 997) + (k % 4 == 3 ? ". " : " "); say(s + (i % 3 ? "The harbour was quiet and the lamps were lit." : "港は静かで、灯りがともっていた。")); } };
    auto has = [](const std::string& s, const char* x) { return s.find(x) != std::string::npos; };

    check(ask("What is my cat called?").empty(), "an empty conversation holds nothing");
    fill(0, 150); say("My cat is called Mugiwara."); fill(150, 300); say("倉庫の暗証番号は7351に変えました。"); fill(300, 450); say("The new desk costs 900 dollars."); fill(450, 600); forgotten = t.size();
    fill(600, 640); say("The boat trip leaves from pier 7."); say("The parcel for the boat trip arrives at pier 9."); fill(640, 660);
    check(has(ask("What is my cat called?"), "Mugiwara") && has(ask("倉庫の暗証番号はいくつでしたか？"), "7351") && has(ask("How much does the new desk cost?"), "900 dollars"), "what was said is found");
    check(!has(ask("What is my cat called?"), "7351"), "and nothing else");
    check(has(ask("What is my cat called?", 100), "Mugiwara") && ask("What is my cat called?", 8).empty(), "little room");
    for (const char* q : {"Hello, how are you?", "Thanks, that was perfect.", "Go on", "こんにちは", "続けて", "ありがとうございます", "Write a haiku about a harbour", "What is the capital of Australia?", "?", ""}) check(ask(q).empty(), q);
    check(ask("Which pier does the boat trip leave from?").empty(), "what is still in memory is not brought up");
    say("What is my cat called?"); say("I do not know."); say("倉庫の暗証番号はいくつでしたか"); say("わかりません。");
    check(has(ask("What is my cat called?"), "Mugiwara") && has(ask("倉庫の暗証番号はいくつでしたか"), "7351"), "a question in memory is no answer");
    std::printf(bad ? "%d FAILED\n" : "all passed\n", bad); return bad != 0;
}
