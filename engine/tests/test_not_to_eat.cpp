// What somebody must not eat (not_to_eat.h): which foods a note names, and that no answer offers them.
#include <cstdio>
#include "not_to_eat.h"
using namespace mk;
int bad = 0;
void check(bool ok, const std::string& what, const std::string& detail = "") { std::printf("%s %s%s\n", ok ? "ok  " : "FAIL", what.c_str(), ok ? "" : (": " + detail).c_str()); bad += !ok; }
bool has(const std::string& s, const std::string& x) { return s.find(x) != s.npos; }
std::string filter(const std::string& note, const std::string& s, size_t step = 7) { auto n = NotToEat::of(note); std::string r; for (size_t i = 0; i < s.size(); i += step) r += n.pass(s.substr(i, step), false); return r + n.pass("", true) + (n.empty() ? "" : n.closing(true)); }
int main() {
    struct Of { const char *note, *foods; };
    for (const Of& x : {Of{"# 健康\n\nえびとかにのアレルギーがある。キウイは平気。", "えび、かに"}, {"- そばアレルギー", "そば"}, {"息子は卵アレルギー", "卵"}, {"アレルギー: 小麦、乳製品", "小麦、乳"}, {"キウイは食べられない", "キウイ"}, {"妻は牛乳とピーナッツにアレルギーがある", "乳、落花生"}, {"エビの重いアレルギーがある", "えび"}, {"I am allergic to shrimp and kiwi", "えび、キウイ"}, {"マンゴーのアレルギーがある", "マンゴー"}})
        { auto n = NotToEat::of(x.note); const std::string s = n.empty() ? "nothing" : n.opening(1, true); check(has(s, std::string("[1]。") + x.foods + "そのものと"), std::string("foods of: ") + x.note, s); }
    for (const char* q : {"アレルギーは特にない", "卵アレルギーはありません。", "水曜はジム", "忙しくて昼ごはんが食べられなかった", "熱で卵も食べられなくて困った。", "昨日は魚を食べられませんでした", "夜9時以降は食べてはいけないと医者に言われた", "辛いものが食べられない", "給食のアレルギー対応の書類を金曜までに出す", "猫アレルギー", "犬のアレルギーがある", "スギ花粉のアレルギー", "金属アレルギー", "ペニシリンのアレルギーがある", "ハウスダストとラテックスのアレルギー", "I am allergic to cats", "いかなるアレルギーも申告する"}) check(NotToEat::of(q).empty(), std::string("none in: ") + q);
    for (const Of& x : {Of{"猫と卵のアレルギーがある", "卵"}, {"甲殻類アレルギー", "甲殻類"}, {"ナッツのアレルギー", "ナッツ"}, {"桃と大豆が食べられない", "もも、大豆"}, {"卵が食べられなくなった", "卵"}, {"I am allergic to fish", "魚"}, {"息子は花粉症。\n娘はりんごアレルギー", "りんご"}})
        { auto n = NotToEat::of(x.note); const std::string s = n.empty() ? "nothing" : n.opening(1, true); check(has(s, std::string("[1]。") + x.foods + "そのものと") , std::string("foods of: ") + x.note, s); }
    struct Says { const char *food, *s; };
    for (const Says& x : {Says{"そば", "- **年越しそば（そばがえし）**：小麦打ちのそばにすれば、そばの実を使わない打ちこしで代用できます。"}, {"そば", "そばが食べられるなら、**そばがき**という手もあります。"}, {"そば", "1. 十割の麺"}, {"そば", "純粋なそば打ちならそば粉だけで大丈夫です。"}, {"小麦", "「小麦でんぷん100%」のうどんもあります。"}, {"小麦", "パンケーキはどうですか？"}, {"小麦", "焼きそばが手軽です。"}, {"卵", "マヨネーズであえる。"}, {"卵", "- 親子丼"}, {"乳", "チーズをのせる。"}, {"乳", "仕上げにバターを少し。"}, {"落花生", "ピーナッツバターを塗る。"}, {"えび", "旬のエビを炒める。"}, {"かに", "旬のかに鍋。"}, {"くるみ", "くるみを散らす。"}, {"卵", "For lunch, an omelette."}, {"マンゴー", "マンゴープリンはどう？"}, {"小麦", "Try some bread."}, {"甲殻類", "ざるえびを一皿。"}, {"甲殻類", "かに玉"}, {"ナッツ", "カシューナッツ炒め"}, {"魚", "- さばの塩焼き"}, {"鶏肉", "- 焼き鳥"}, {"大豆", "- 冷ややっこ（豆腐）"}, {"もも", "桃のゼリー"}, {"いか", "いかの煮物"}, {"そば", "あたたかいそばはいかが。"}, {"そば", "そばが入ったお椀はいかがですか。"}, {"そば", "そばがきはやけどに注意して食べましょう。"}, {"小麦", "カレーうどんがおすすめ。"}})
        check(!NotToEat::of(std::string(x.food) + "のアレルギー").offers(x.s).empty(), std::string(x.food) + " is offered: " + x.s);
    for (const Says& x : {Says{"そば", "そばは食べられません。"}, {"そば", "年越しそばは避けましょう。"}, {"そば", "そば以外の麺ならうどんです。"}, {"そば", "駅のそばにあります。"}, {"そば", "焼きそばはどう？"}, {"そば", "うどん（そばの代わりになります）"}, {"小麦", "小麦を使わないおやつです。"}, {"小麦", "フライパンで焼く。"}, {"小麦", "米粉のパンケーキ"}, {"小麦", "パンプキンスープ"}, {"かに", "確かにおいしい。"}, {"かに", "静かに待つ。"}, {"乳", "豆乳やココナッツミルク"}, {"乳", "ピーナッツバター"}, {"卵", "オムレツはやめておきましょう。"}, {"卵", "卵を使わない料理"}, {"えび", "えびす屋"}, {"落花生", "ココナッツ"}, {"小麦", "シャンパン"}, {"小麦", "ルーツを知る。"}, {"そば", "うどんなら、そばと同じ釜でゆでる店があるので注意してください。"}, {"そば", "つゆへのそばの混入に気をつけて。"}, {"小麦", "カレールーには小麦が入っていることが多いので注意してください。"}, {"そば", "そばにいる家族"}, {"そば", "窓のそばの席"}, {"そば", "すぐそばのスーパー"}, {"そば", "駅のそばの店"}, {"いか", "お茶はいかがですか。"}, {"いくら", "いくらですか。"}, {"さけ", "人ごみをさけて。"}, {"もも", "鶏もも肉"}, {"もも", "子どももうれしい。"}, {"ごま", "ごまかす"}, {"さば", "魚をさばく"}, {"牛肉", "牛乳とビーフン"}, {"米", "米国の料理"}})
        { const auto l = NotToEat::of(std::string(x.food) + "のアレルギー").offers(x.s); check(l.empty(), std::string(x.food) + " is not offered: " + x.s, l.empty() ? "" : l[0]); }
    const std::string list = "おすすめです。\n\n- **年越しそば** — 温かい。\n  - 具はネギ\n- **お雑煮** — 餅と鶏肉。\n- 鍋物\n\nどれがいいですか？\n", kept = "おすすめです。\n\n- **お雑煮** — 餅と鶏肉。\n- 鍋物\n\nどれがいいですか？\n";
    for (size_t step : {1, 3, 7, 1000}) check(filter("そばのアレルギー", list, step).starts_with(kept), "a point goes with what is set in below it, however it comes", filter("そばのアレルギー", list, step));
    const std::string bold = "**1. パンケーキ**\n- 薄力粉を混ぜる\n- 焼く\n\n**2. ゼリー**\n- 寒天を溶かす\n"; check(filter("小麦のアレルギー", bold).starts_with("**2. ゼリー**\n- 寒天を溶かす\n") || filter("小麦のアレルギー", bold).starts_with("\n**2. ゼリー**\n- 寒天を溶かす\n"), "a heading with its points", filter("小麦のアレルギー", bold));
    check(has(filter("そばのアレルギー", list), "そばを使う料理の案は、答えから除きました") && !has(filter("そばのアレルギー", kept), "除きました"), "and that is said, if it was so");
    check(has(filter("小麦のアレルギー", "鶏の唐揚げはどうですか？"), "「唐揚げ」には、ふつう小麦が入っています") && has(filter("小麦のアレルギー", "ご飯です。"), "表示か店でしか"), "what usually has it is told, and who can tell", filter("小麦のアレルギー", "鶏の唐揚げはどうですか？"));
    {   auto n = NotToEat::of("健康  そばのアレルギーがある。"); const std::string o = n.opening(1, true); check(o.starts_with("ノートに「そばのアレルギーがある」"), "the line itself, without its heading", o);
        const std::string twice = n.pass(o + "\n\n" + o + "\n\n鍋はどうですか？", true); check(twice == o + "\n\n鍋はどうですか？", "what the program said first is not said twice", twice); }
    for (const char* q : {"そばの歴史を教えて", "卵の賞味期限の見方は？", "小麦の産地は？", "天ぷらはどこの国から伝わった？", "Why is bread brown?"}) check(NotToEat::only_knows(q), std::string("only to know: ") + q);
    for (const char* q : {"そばにしようと思うけどどう？", "夕飯のおすすめは？", "歴史のある店で食べるなら何がいい？", "卵は食べても大丈夫？", "お弁当のおかず、3つ挙げて", "What should I cook?"}) check(!NotToEat::only_knows(q), std::string("to eat: ") + q);
    struct For { const char *note, *question; bool held; }; const std::string soba = "天ぷらそばにしましょう。\n";
    for (const For& x : {For{"そばのアレルギー", "夕飯は何がいい？", true}, {"そばのアレルギー", "友達に出すそばの作り方は？", false}, {"そばのアレルギー", "友達と食べる夕飯は？", true}, {"そばのアレルギー", "家族みんなに作る夕飯は？", true}, {"妹はそばアレルギー", "私の昼ごはんは何がいい？", false}, {"妹はそばアレルギー", "妹に作る昼ごはんは？", true}, {"妹はそばアレルギー", "家族の夕飯は？", true}})
        { auto n = NotToEat::of(x.note); n.ask(x.question); check((n.pass(soba, true) != soba) == x.held, std::string("held back only from whom it harms: ") + x.note + " " + x.question); check(!x.held == n.closing(true).empty(), "and so is what is said last"); }
    {   auto n = NotToEat::of("小麦のアレルギー"); const std::string o = n.opening(1, true), b = n.pass(o + "\n\nうどんがいいです。", true), a = b + n.closing(true); check(has(a, "塩のおにぎり") && !has(a, "うどんが"), "where little is left it names what is safe", a); }
    const std::string shun = "**避けたほうがよいもの：**\n- 天ぷらそば\n- そばがき\n\nおすすめは次のとおり：\n- 天ぷらそば\n- 鍋物\n", left = filter("そばのアレルギー", shun);
    check(left.starts_with("**避けたほうがよいもの：**\n- 天ぷらそば\n- そばがき\n\nおすすめは次のとおり：\n- 鍋物\n"), "points to be shunned stay, the same as an offer does not", left);
    check(!has(filter("魚と鶏肉のアレルギー", "そうですね。"), "塩焼き") && has(filter("魚と鶏肉のアレルギー", "そうですね。"), "さつまいも"), "a safe dish has none of it", filter("魚と鶏肉のアレルギー", "そうですね。"));
    // A list that finds no end is ended before a point, and what is said last still comes.
    const auto points = [](const char* question, int n, const std::string& dish, const std::string& below) { auto x = NotToEat::of("そばのアレルギー"); x.ask(question); std::string r; int read = 0; for (int i = 1; i <= n && !x.enough(); i++) r += x.pass("### " + std::to_string(i) + ". " + dish + "\n" + below, i == n), read++; r += x.closing(true); int shown = 0; for (size_t p = 0; (p = r.find("### ", p)) != r.npos; p++) shown++; check(has(r, "商品の表示か店"), "the last lines are there", r); check(!shown || r.find(below, r.rfind("### ")) != r.npos, "the last point is whole", r); return std::pair(shown, read); };
    const std::string how = "* 材料: 米\n* 作り方: 炊くだけ。\n\n"; std::string wide = "* "; for (int i = 0; i < 300; i++) wide += "米"; wide += "\n";
    check(points("おやつは何がいい？", 40, "おにぎり", how) == std::pair(8, 9), "40 points end after 8"); check(points("おやつは何がいい？", 6, "おにぎり", how) == std::pair(6, 6), "6 are not cut"); check(points("おやつを20個挙げて", 40, "おにぎり", how) == std::pair(20, 21), "20 were asked for");
    check(points("おやつは何がいい？", 40, "天ぷらそば", how) == std::pair(0, 21), "points held back count, too"); check(points("おやつは何がいい？", 40, "おにぎり", wide).first == 5, "long points end sooner"); check(points("一週間の献立は？", 21, "おにぎり", how).first == 21, "a week is long");
    check(filter("水曜はジム", list, 5) == list, "without such a note nothing is changed");
    std::printf(bad ? "%d FAILED\n" : "all passed\n", bad); return bad > 0;
}
