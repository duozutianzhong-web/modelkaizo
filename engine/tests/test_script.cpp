// Recognising scripts, and keeping an answer in the script of its question.
#include <cstdio>

#include "script.h"

using namespace mk;

int main() {
    int bad = 0; auto check = [&](const char* what, bool ok) { std::printf("%-44s %s\n", what, ok ? "ok" : "FAILED"); bad += !ok; };
    using S = Script; auto is = [&](const char* t, S want) { check(t, script_of(t) == want); };
    is("the", S::LATIN); is(" été", S::LATIN); is("です", S::JAPANESE); is("カー", S::JAPANESE); is("時間", S::JAPANESE); is("剝", S::JAPANESE); is("々", S::JAPANESE);
    is("变为", S::OTHER); is("关键", S::OTHER); is("한국", S::OTHER); is("привет", S::OTHER); is("時间", S::OTHER);
    for (const char* t : {"个", "增", "黑", "从", "娜", "找", "它", "吁"}) is(t, S::OTHER); for (const char* t : {"國", "龍", "嘗", "迴", "頰", "髙", "條"}) is(t, S::JAPANESE);
    is("123", S::NONE); is("、。「", S::NONE); is(" \n", S::NONE); is("\xE5\xA4", S::NONE); is("\x89", S::NONE); is("😀", S::NONE); is("×", S::NONE); is("", S::NONE);
    check("question in Japanese", script_of_question("琵琶湖について説明してください。") == S::JAPANESE); for (const char* t : {"GitHub の役割は？", "日本語の手紙を日本語に直して", "申し訳ない気持ちを伝える文", "物語の続き"}) check(t, script_of_question(t) == S::JAPANESE);
    for (const char* t : {"次の文を英語に訳して", "Python で書いて", "中国の簡体字を5つ", "プログラムを直して", "フランス語で挨拶", "Translate this into Korean."}) check(t, script_of_question(t) == S::NONE);
    check("question in English", script_of_question("Write a letter.") == S::LATIN);
    check("question in Chinese", script_of_question("写一封信") == S::NONE); check("question without words", script_of_question("1 + 1 = ?") == S::NONE);
    std::printf(bad ? "%d failed\n" : "all passed\n", bad); return bad != 0;
}
