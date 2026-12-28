// What a model makes up about a name does not go into the words for a search.
#include <cstdio>
#include "said_names.h"

using namespace mk;
int bad = 0;
void check(const std::string& question, std::string goal, std::vector<std::string> queries, const std::string& want, const std::string& what, const std::string& read = "", const std::string& said = "") {
    only_said(goal, queries, question, said, read); std::string is = goal; for (auto& q : queries) is += " | " + q; std::printf("%s %s%s\n", is == want ? "ok  " : "FAIL", what.c_str(), is == want ? "" : (": " + is).c_str()); bad += is != want;
}
int main() {
    const std::string q = "話変わるけど、鬼滅のカナヲってどんな子？";
    check(q, "鬼滅の刃 我妻善逸の妹・カナヲ（栗花落カナヲ）のプロフィールと性格", {"鬼滅の刃 我妻善逸 妹 性格 設定"}, "鬼滅の刃 カナヲのプロフィールと性格", "a relation and a surname that nobody named, and a query about somebody else");
    check(q, "鬼滅の刃 カナヲの性格", {"鬼滅の刃 カナヲ 峰岸カナヲ 性格 設定", "鬼滅の刃 我妻カナヲ 善逸 妹"}, "鬼滅の刃 カナヲの性格 | 鬼滅の刃 カナヲ 性格 設定 | 鬼滅の刃 カナヲ", "in the queries, too");
    check(q, "鬼滅の刃 栗花落カナヲの性格", {"栗花落カナヲ 性格"}, "鬼滅の刃 栗花落カナヲの性格 | 栗花落カナヲ 性格", "what was read stays", "栗花落カナヲ（つゆり カナヲ）");
    check(q, "鬼滅の刃 カナヲ（我妻灯子）の設定と性格", {"我妻灯子 カナヲ 性格 設定 鬼滅の刃"}, "鬼滅の刃 カナヲの設定と性格 | カナヲ 性格 設定 鬼滅の刃", "another name in brackets");
    check(q, "鬼滅の刃・我妻カナヲの性格と特徴", {"鬼滅の刃 カナヲ 性格 特徴", "我妻カナヲ 時透無一郎 関係"}, "鬼滅の刃・カナヲの性格と特徴 | 鬼滅の刃 カナヲ 性格 特徴 | カナヲ", "names of others that were read do not become hers", "我妻善逸 時透無一郎 妹 関係");
    check(q, "鬼滅の刃 カナエの妹・カナヲの性格", {}, "鬼滅の刃 カナエの妹・カナヲの性格", "a relation that was read stays", "カナエの妹・カナヲ");
    check(q, "カナヲと甘露寺の関係", {"カナヲ 恋人"}, "カナヲと甘露寺の関係 | カナヲ 恋人", "what the user said before stays", "", "甘露寺との関係とか恋人とか");
    check("カナヲの妹は誰？", "鬼滅の刃 カナヲの妹・プロフィール", {"カナヲ 妹"}, "鬼滅の刃 カナヲの妹・プロフィール | カナヲ 妹", "what is asked stays");
    check("カナヲの家族を教えて", "カナヲの姉の名前", {"カナヲ 姉 カナエ"}, "カナヲの姉の名前 | カナヲ カナエ", "a relation of the one who is asked about stays in the goal");
    check("近くの歯医者のおすすめ", "歯医者のおすすめと選び方", {"歯医者 選び方"}, "歯医者のおすすめと選び方 | 歯医者 選び方", "other words stay");
    check("What is Rust?", "Rust programming language", {"Rust language"}, "Rust programming language | Rust language", "and other languages");
    std::printf(bad ? "%d FAILED\n" : "all right\n", bad); return bad != 0;
}
