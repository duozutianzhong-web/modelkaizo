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
    check(q, "鬼滅の刃 我妻善逸の妹・カナヲ（栗花落カナヲ）のプロフィールと性格", {"鬼滅の刃 我妻善逸 妹 性格 設定"}, "鬼滅の刃 カナヲ（栗花落カナヲ）のプロフィールと性格", "a made-up brother goes, and a query about him; the surname may be right");
    check(q, "鬼滅の刃 我妻善逸の妹・カナヲ（我妻カナヲ）と峰岸カナヲの違い", {"鬼滅の刃 カナヲ 峰岸カナヲ 性格 設定", "鬼滅の刃 我妻カナヲ 善逸 妹"}, "鬼滅の刃 カナヲと峰岸カナヲの違い | 鬼滅の刃 カナヲ 峰岸カナヲ 性格 設定 | 鬼滅の刃 カナヲ", "and what was borrowed from him");
    check(q, "鬼滅の刃 我妻善逸の妹・カナヲ（我妻灯子）の設定と性格", {"我妻灯子 カナヲ 性格 設定 鬼滅の刃"}, "鬼滅の刃 カナヲの設定と性格 | カナヲ 性格 設定 鬼滅の刃", "in brackets, too");
    check(q, "鬼滅の刃 カナエの妹・カナヲの性格", {"カナヲ カナエ 妹"}, "鬼滅の刃 カナエの妹・カナヲの性格 | カナヲ カナエ 妹", "a relation that was read stays", "カナエの妹・カナヲ");
    const auto stays = [&](const std::string& question, const std::string& goal, std::vector<std::string> queries) { std::string all = goal; for (auto& x : queries) all += " | " + x; check(question, goal, queries, all, "stays: " + goal); };
    stays("サッカー選手権の結果は？", "全国高校サッカー選手権の結果", {"全国高校サッカー選手権 2026 結果"});
    stays("オリンピックの開催地は？", "冬季オリンピックと夏季オリンピックの開催地", {"冬季オリンピック 開催地 2026", "夏季オリンピック 開催地 2028"});
    stays("ワクチンの副作用は？", "帯状疱疹ワクチンの副作用", {"帯状疱疹ワクチン 副作用", "帯状疱疹 ワクチン"});
    stays("スカイツリーの高さは？", "東京スカイツリーの高さ", {"東京スカイツリー 高さ", "東京タワー 高さ"});
    stays("炭治郎の誕生日は？", "鬼滅の刃 竈門炭治郎の誕生日", {"竈門炭治郎 誕生日", "竈門禰豆子 兄"});
    stays("アインシュタインの家族について", "アインシュタインの妻と息子", {"アインシュタイン 妻 息子", "アインシュタインの妻 ミレヴァ"});
    stays("カナヲの妹は誰？", "鬼滅の刃 カナヲの妹・プロフィール", {"カナヲ 妹"});
    stays(q, "鬼滅の刃 カナヲ（我妻灯子）の設定", {"我妻カナヲ 時透無一郎 関係"});  // nothing tells that it is wrong
    stays("近くの歯医者のおすすめ", "歯医者のおすすめと選び方", {"歯医者 選び方"});
    stays("What is Rust?", "Rust programming language", {"Rust language"});
    std::printf(bad ? "%d FAILED\n" : "all right\n", bad); return bad != 0;
}
