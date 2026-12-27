// What a long conversation has dropped from the attention memory comes back when it is asked for: also a name in code, whatever words the
// question has around it. tokens: one for each byte.
#include <cstdio>
#include <random>
#include <string>

#include "pack.h"
#include "recall.h"
#include "threadpool.h"
#include "tokenizer.h"

using namespace mk;

int main() {
    PackDir d; d.texts["tokenizer"] = "llama"; for (int i = 0; i < 256; i++) { char b[8]; std::snprintf(b, sizeof b, "<0x%02X>", i); d.tokens.push_back(b); d.token_types.push_back(6); d.token_scores.push_back(0); }
    Tokenizer tok; tok.init(d); ThreadPool pool(2); std::mt19937 rng(1); int bad = 0;
    const char *ja[] = {"雨が降って", "道を歩く", "彼は読んだ", "さっきの話", "古い家で", "本の中に", "それから", "教えてくれた", "何も言わず", "使われていた"},
               *en[] = {"the", "value", "of", "code", "this", "is", "read", "name", "in", "function", "answer", "only", "with", "what", "where", "used", "that", "return"};
    std::string all; auto fill = [&](int n) { for (int i = 0; i < n; i++) { const bool code = rng() % 5 == 0; for (int k = 0; k < 30; k++) all += code ? std::string(en[rng() % 18]) + " " : ja[rng() % 10]; all += "\n"; } };
    struct { const char *line, *questions[3]; } facts[] = {
        {"WELL_DEPTH = 47\n", {"In the code you have read, what is the value of WELL_DEPTH? Answer with the value only.", "さっきのコードにあったWELL_DEPTHの値を教えてください。", "Where is WELL_DEPTH used in this code, and what is that function for?"}},
        {"灯台守は鯨を三頭見た。\n", {"灯台守が見た鯨は何頭?", "さっき読んだ話の中で、灯台守は何を見ましたか? 教えてください。", "本の中で鯨を三頭も見たのは誰でしたか?"}}};
    size_t at[2]; for (int i = 0; i < 2; i++) { fill(300); at[i] = all.size(); all += facts[i].line; } fill(300);
    std::vector<int> ids; for (unsigned char c : all) ids.push_back(c);
    std::vector<char> gone(ids.size() / 4 + 1, 1);
    for (int i = 0; i < 2; i++) for (const char* q : facts[i].questions) {
        bool found = false; int64_t n = 0; for (auto& p : find_passages(tok, pool, ids, gone, [](int64_t, int64_t) { return false; }, q, 768)) { found = found || p.text.find(std::string(facts[i].line, std::string(facts[i].line).size() - 1)) != std::string::npos; n += p.end - p.at; }
        if (!found || n > 768) { std::printf("FAILED: %s\n", q); bad++; }
    }
    if (!find_passages(tok, pool, ids, std::vector<char>(gone.size(), 0), [](int64_t, int64_t) { return false; }, facts[0].questions[0], 768).empty()) { std::printf("FAILED: what the model still has is not repeated\n"); bad++; }
    if (!find_passages(tok, pool, ids, gone, [](int64_t, int64_t) { return false; }, "ありがとう!", 768).empty()) { std::printf("FAILED: nothing comes back for a word of thanks\n"); bad++; }
    // Once more in the conversation, as brought back and with a question behind it: the original comes, and what only stands behind the copy does, too.
    all += std::string(kExcerpts) + "\n\n---\n" + facts[0].line + "\n\nWELL_COVER = 5\n"; fill(300); ids.clear(); for (unsigned char c : all) ids.push_back(c); gone.assign(ids.size() / 4 + 1, 1);
    auto r = find_passages(tok, pool, ids, gone, [](int64_t, int64_t) { return false; }, facts[0].questions[0], 768); int64_t copy = (int64_t)all.find(kExcerpts); bool first = false, twice = false;
    for (auto& p : r) { first = first || (p.at <= (int64_t)at[0] && (int64_t)at[0] < p.end); twice = twice || (p.at >= copy - 192 && p.text.find("WELL_DEPTH") != std::string::npos) || p.text.find("抜粋") != std::string::npos; }
    if (!first || twice) { std::printf("FAILED: a copy does not take the place of the original\n"); bad++; }
    bool behind = false; for (auto& p : find_passages(tok, pool, ids, gone, [](int64_t, int64_t) { return false; }, "What is the value of WELL_COVER?", 768)) behind = behind || p.text.find("WELL_COVER = 5") != std::string::npos;
    if (!behind) { std::printf("FAILED: what stands behind a copy is found\n"); bad++; }
    // A passage that is lost ends just before the answer, and of the next one, which has it, only the answer is lost.
    while (all.size() % 96 != 60) all += '.'; const size_t cut = all.size() / 96; all += "\nthe beam above the oven came from HUT_NINE = 58\n"; fill(300); ids.clear(); for (unsigned char c : all) ids.push_back(c);
    gone.assign(ids.size() / 4 + 1, 0); std::fill(gone.begin() + (cut - 1) * 24, gone.begin() + cut * 24, 1); gone[all.find("58\n", cut * 96) / 4] = 1;
    bool whole = false; for (auto& p : find_passages(tok, pool, ids, gone, [](int64_t, int64_t) { return false; }, "The beam above the oven: what is HUT_NINE?", 768)) whole = whole || p.text.find("HUT_NINE = 58") != std::string::npos;
    if (!whole) { std::printf("FAILED: a passage does not end before what is asked for\n"); bad++; }
    std::printf(bad ? "%d failed\n" : "all passed\n", bad); return bad != 0;
}
