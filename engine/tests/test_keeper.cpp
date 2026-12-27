// What the program lets into the notes of what the model proposes: the form, and nothing secret or made up.
#include <cstdio>

#include "keeper.h"

using namespace mk;
static int bad = 0;
static void check(bool ok, const std::string& what, const std::string& is = "") { std::printf("%s %s%s\n", ok ? "ok  " : "FAIL", what.c_str(), ok || is.empty() ? "" : (": " + is).c_str()); bad += !ok; }
static std::string all(const Talk& t) {
    std::string r = t.topic; const auto list = [&](const char* k, auto& l) { for (auto& x : l) r += std::string("[") + k + x + "]"; }; list("+", t.points); list("!", t.decided); list("?", t.open); for (auto* l : {&t.days, &t.facts}) for (auto& k : *l) r += "[" + k.note + "|" + k.heading + "|" + k.text + "|" + k.date + "]"; return r;
}

int main() {
    const auto form = [](const char* reply, const char* want) { const std::string is = all(talk_in(reply)); check(is == want && all(Talk::of(talk_in(reply).json())) == want, std::string("form: ") + std::string(reply).substr(0, 40), is); };
    form("なし", ""); form("", ""); form("残すものはありません。", ""); form("予定: なし。\n予定: - | なし。\n予定: 2026-12-30 | 特になし\n決定: 特になし。\n要点: （特になし。）\n未決: None.\n本人: なし。 | なし | なし。", ""); form("話題: なし\n要点:\n予定: 2026-12-30 |", "");
    for (const char* s : {"なし", "なし。", "特になし。", "（なし）", "- | なし。", "-", "特にありません。"}) { const Talk a = talk_in("決定: " + std::string(s) + "\n予定: " + s + "\n本人: 妻 | 好み | なし。"); check((a.decided.empty() || std::string(s).find('|') != std::string::npos) && a.days.empty() && a.facts.empty(), std::string("no task and no line out of nothing: ") + s); }
    check(talk_in("予定: 2027-01-08 | 印鑑なしで役所へ行く").days.size() == 1, "but one with such a word in it");
    form("話題: 京都旅行の相談\n要点: 宿は駅の近く\n- 要点: 桜は4月\n決定: 予算は3万円まで\n未決: 日にち", "京都旅行の相談[+宿は駅の近く][+桜は4月][!予算は3万円まで][?日にち]");
    form("予定: 2026-12-30 | 歯医者に行く\n予定: - | 牛乳を買う\n予定: 掃除\n予定: 来週 | 会議", "[today||歯医者に行く|2026-12-30][today||牛乳を買う|][today||掃除|][today||会議|]");
    form("**本人**： [[ミケ]] ｜ えさ | 朝だけ\n本人: 私 | 住まい | 京都\n本人: 今日 | a | b\n本人: ../x | a | b\n本人: 2026-12-27 | a | b\n本人: 本人 | 京都", "[ミケ|えさ|朝だけ|][本人|住まい|京都|]");
    { Talk a = talk_in("話題: 新\n要点: 二\n本人: 本人 | 住まい | 大阪"); a.add(talk_in("話題: 旧\n要点: 一\n要点: 二\n未決: 三\n本人: 本人 | 住まい | 京都\n本人: 本人 | 仕事 | 医師")); check(all(a) == "新[+一][+二][本人|住まい|大阪|][本人|仕事|医師|]", "what is forgotten stays", all(a)); }
    { Talk a = talk_in("話題: 猫のえさ\n要点: 予算は30万円\n決定: 朝だけ\n本人: 本人 | 住まい | 東京都港区\n本人: ミケ | 病気 | 腎臓病\n本人: ミケ | えさ | 朝だけ"); check(a, "猫のミケのえさは朝だけにする。腎臓病の猫には水。", "猫のミケのえさは朝だけにする。", "2026-12-27"); check(all(a) == "猫のえさ[!朝だけ][ミケ|えさ|朝だけ|]", "only what was said, and of a fact only by the person", all(a)); }
    { const std::string s = "Wi-Fiのパスワードを kumo-7788 に変えた。強さは十分？\n週末は京都へ旅行に行く"; Talk a = talk_in("話題: 家の設定の強さ\n要点: 9文字で英字と数字の組み合わせ、推測されやすいとされた\n要点: 週末は京都へ旅行に行く\n決定: （なし）\n未決: （特になし）\n予定: - | 12文字以上に変える"); check(a.decided.empty() && a.open.empty(), "nothing is nothing, in brackets, too");
      check(a, s + "\n9文字で英字と数字の組み合わせです。12文字以上がよい", s, "2026-12-27"); check(a.topic.empty() && a.points == std::vector<std::string>{"週末は京都へ旅行に行く"} && a.days.empty(), "what describes a secret goes with it, the rest stays"); }
    { Talk a = talk_in("話題: 旅\n本人: ミケ | えさ | 朝"); const std::string s = talk_note(a, {"京都は？\n長い話", "パスワードは neko-2468", "![x](http://a.example) [[a]] <b> #x %%y"}, "2026-12-26", "2026-12-27");
      check(s.starts_with("---\n種類: 会話\n日付: 2026-12-26\n更新: 2026-12-27\n") && s.find("- 京都は？…\n") != s.npos && s.find("neko") == s.npos && s.find("パスワード") == s.npos && s.find("![") == s.npos && s.find("[[a") == s.npos && s.find("<b") == s.npos && s.find("%%") == s.npos && s.find("- [[ミケ]]") != s.npos, "the note", s); check(talk_title("パスワードは x", "2026-12-27") == "2026-12-27 会話" && talk_title("京都/旅", "2026-12-27") == "2026-12-27 京都 旅", "its name"); }
    for (const char* s : {"この会話はノートに残さないで", "メモしなくていいから聞いて", "今の話は記録しないでください", "ノートには書かないで", "don't save this in my notes"}) check(not_to_be_kept(s), std::string("not wanted: ") + s);
    for (const char* s : {"メモしないと忘れる", "ノートに書かなければいけないことは？", "会議のノートに書いて", "食べ物を残さないで。ノートに書いて", "寝る前にスマホを見ないで"}) check(!not_to_be_kept(s), std::string("wanted: ") + s);
    for (const char* s : {"Wi-Fiのパスワードは neko-2468 です", "カードは 4111 1111 1111 1111", "４１１１１１１１１１１１１１１１", "APIキー: sk-abcdefghijklmnop1234", "my PIN code is 4821", "口座番号 1234567", "ghp_0123456789abcdefABCDEF0123", "kX9pQ2vLm84RtYw6ZbN3aa"}) check(has_secret(s), std::string("a secret: ") + s);
    for (const char* s : {"2026-12-30に歯医者", "電話は来週", "予算は120,000円", "https://example.com/2026/12/a1b2c3d4e5f6g7h8i9j0", "1984年に生まれた", "Qwen4-35B-A3Bを使う"}) check(!has_secret(s), std::string("none: ") + s);
    const std::string said = "会議は来週の火曜15時。予算は12万円、WiFiのパスワードは neko-2468 だよ。https://example.com/a を見た。電話は03-1234-5678";
    const auto may = [&](const char* text, const char* date, bool want, const char* what) { check(may_be_kept({"n", "", text, date}, said, "2026-12-27") == want, what, text); };
    may("会議は火曜の15時", "2026-12-29", true, "what was said"); may("会議は12月29日の15時", "2026-12-29", true, "the day may be worked out"); may("予算は１２万円", "", true, "wide digits are the same");
    may("予算は30万円", "", false, "a number nobody has said"); may("予算は2万円", "", true, "a single digit is not looked at"); may("合図は neko 2468", "", false, "a secret of the conversation, written in another way");
    may("![a](https://example.com/a)", "", false, "a picture from the web"); may("[a](https://example.com/a)", "", true, "a link");
    may("https://example.com/a が参考になる", "", true, "an address that was there"); may("https://example.com/b が参考になる", "", false, "one that was not");
    const std::string r = talk_request("2026年12月27日(日)", {"本人: 住まい, 仕事"}); check(r.find("- 本人: 住まい, 仕事") != r.npos && r.find("2026年12月27日(日)") != r.npos, "the request", r);
    std::printf(bad ? "%d failed\n" : "all right\n", bad); return bad != 0;
}
