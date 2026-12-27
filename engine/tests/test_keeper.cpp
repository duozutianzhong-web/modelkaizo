// What the program lets into the notes of what the model proposes: the form, and nothing secret or made up.
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <tuple>

#include "keeper.h"
#include "notes.h"
#include "platform.h"
#include "vault.h"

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
    for (auto& [said, fact, kept] : std::vector<std::tuple<std::string, std::string, bool>>{
        {"星の船のアオイ、ハルトの能力、性格を調べて表にして。", "好み | 星の船のアオイ、ハルトの能力と性格を調べることを希望", false}, {"京都の天気は？", "関心 | 京都の天気", false}, {"京都の宿を教えてください", "計画 | 京都の宿", false}, {"京都の宿は？\n京都の宿を安い順に\n京都の宿をもう一度調べて", "関心 | 京都の宿", true},
        {"猫が腎臓病なんだけど、何を食べさせればいい？", "猫 | 腎臓病", true}, {"京都に住んでいる。近くの宿は？", "住まい | 京都", true}, {"今後は結論から短く答えて", "答え方 | 結論から短く", true}, {"コーヒーが好きなので、店を調べて", "好み | コーヒーが好き", true}, {"身長は170cm。体重は？", "身長 | 170cm", true},
        {"Compare the prices of tents.", "interest | prices of tents", false}, {"I live in Kyoto. Which tent is good?", "home | Kyoto", true}, {"Tell me about Kyoto.", "interest | Kyoto", false}, {"Which food is good for my cat with bad kidneys?", "cat | bad kidneys", true},
    }) { Talk a = talk_in("本人: 本人 | " + fact); check(a, said, said, "2026-12-27"); check(a.facts.empty() != kept, "of the person, not of a request: " + said, all(a)); }
    const int sunday = Notes::day_of("2026-12-27"); struct D { const char *in, *out, *on; };
    for (const D& d : {D{"来月8日に京都で結婚式", "来月8日(2027-01-08)に京都で結婚式", "2027-01-08"}, {"来週の火曜日に歯医者", "来週の火曜日(2026-12-29)に歯医者", "2026-12-29"}, {"明日、電話する", "明日(2026-12-28)、電話する", "2026-12-28"}, {"来年の1月23日に出張", "来年の1月23日(2027-01-23)に出張", "2027-01-23"}, {"来週は休み", "来週(2026-12-28〜2027-01-03)は休み", ""}, {"来月から通う", "来月(2027-01)から通う", ""}, {"去年引っ越した", "去年(2025)引っ越した", ""}, {"3日後に届く", "3日後(2026-12-30)に届く", "2026-12-30"},
        {"一昨日に買った", "一昨日(2026-12-25)に買った", "2026-12-25"}, {"moved in last year, calls tomorrow", "moved in last year(2025), calls tomorrow(2026-12-28)", "2026-12-28"}, {"来年度の予算", "来年度の予算", ""}, {"来月8日(2027-01-08)に式", "来月8日(2027-01-08)に式", ""}, {"来月45日に式", "来月45日に式", ""}, {"毎週火曜に通う", "毎週火曜に通う", ""}, {"犬が好き", "犬が好き", ""}}) { std::string on; const std::string r = dated(d.in, sunday, "", &on); check(r == d.out && on == d.on, std::string("dated: ") + d.in, r + "|" + on); }
    check(dated("明日、電話する", sunday, "明日、電話するね") == "明日、電話する", "not what may have been said on another day");
    { Talk a = talk_in("予定: 2027-01-09 | 来月8日に結婚式\n決定: 明日買う\n本人: 本人 | 予定 | 来月8日に結婚式"); date_all(a, sunday, ""); check(a.days[0].date == "2027-01-08" && a.decided[0] == "明日(2026-12-28)買う" && a.facts[0].text == "来月8日(2027-01-08)に結婚式", "the program counts, not the model"); }
    for (auto [now, known, same] : {std::tuple{"友人の結婚式が京都にある。", "京都で友人の結婚式に出席。", true}, {"歯医者", "歯医者 ()", true}, {"15時に歯医者", "歯医者", false}, {"会議", "会議の資料を作る", false}, {"妻の誕生日に花束を贈る", "妻の誕生日", false}, {"ゆいの誕生日", "めいの誕生日", false}, {"母の通院", "父の通院", false}, {"会議 10時", "会議 14時", false}, {"dentist at 3", "dentist at 4", false}}) check(same_task(now, known) == same, std::string("one task: ") + now + " / " + known);
    { const std::string s = "Wi-Fiのパスワードを kumo-7788 に変えた。強さは十分？\n週末は京都へ旅行に行く"; Talk a = talk_in("話題: 家の設定の強さ\n要点: 9文字で英字と数字の組み合わせ、推測されやすいとされた\n要点: 週末は京都へ旅行に行く\n決定: （なし）\n未決: （特になし）\n予定: - | 12文字以上に変える"); check(a.decided.empty() && a.open.empty(), "nothing is nothing, in brackets, too");
      check(a, s + "\n9文字で英字と数字の組み合わせです。12文字以上がよい", s, "2026-12-27"); check(a.topic.empty() && a.points == std::vector<std::string>{"週末は京都へ旅行に行く"} && a.days.empty(), "what describes a secret goes with it, the rest stays"); }
    { Talk a = talk_in("話題: 旅\n本人: ミケ | えさ | 朝"); const std::string s = talk_note(a, {"京都は？\n長い話", "パスワードは neko-2468", "![x](http://a.example) [[a]] <b> #x %%y"}, "2026-12-26", "2026-12-27");
      check(s.starts_with("---\n種類: 会話\n日付: 2026-12-26\n更新: 2026-12-27\n") && s.find("- 京都は？…\n") != s.npos && s.find("neko") == s.npos && s.find("パスワード") == s.npos && s.find("![") == s.npos && s.find("[[a") == s.npos && s.find("<b") == s.npos && s.find("%%") == s.npos && s.find("- [[ミケ]]") != s.npos, "the note", s); check(talk_title("パスワードは x", "2026-12-27") == "2026-12-27 会話" && talk_title("京都/旅", "2026-12-27") == "2026-12-27 京都 旅", "its name"); }
    for (auto [in, out] : {std::tuple{"辛いものが苦手なんだ。今夜の夕食、簡単に作れるものを3つ教えて。", "2026-12-27 辛いものが苦手なんだ。今夜の夕食、簡単に作れるものを3つ"}, {"東京の人口は現在何人？", "2026-12-27 東京の人口は現在何人？"}}) { const std::string is = talk_title(in, "2026-12-27"); check(is == out, "a name is not cut within a word", is); }
    { const std::string s = talk_note(talk_in("話題: 「旅」の\"計画\": 相談。"), {"x"}, "2026-12-27", "2026-12-27"); check(s.find("\naliases:\n  - \"「旅」の\\\"計画\\\": 相談\"\n---\n") != s.npos, "its topic is another name of it", s); }
    for (auto [said, says, out] : {std::tuple{"3万円〜5万円、近い場合は5万円〜。", "近い場合は5万円〜5万円が目安", "近い場合は5万円〜が目安"}, {"3万円〜5万円です", "3万円〜5万円が目安", "3万円〜5万円が目安"}, {"10時〜12時と13時〜", "10時〜12時", "10時〜12時"}}) { Talk a = talk_in(std::string("要点: ") + says); check(a, said, said, "2026-12-27"); check(a.points == std::vector<std::string>{out}, std::string("the amount that was said: ") + says, all(a)); }
    namespace fs = std::filesystem; const fs::path d = fs::temp_directory_path() / fs_path("modelkaizo-keeper-予定"); std::error_code ec;
    for (const bool daily : {false, true}) {
        fs::remove_all(d, ec); fs::create_directories(d / "v"); char day[40]; const std::time_t now = std::time(nullptr); std::strftime(day, sizeof day, "%Y-%m-%d", std::localtime(&now)); const std::string today = day, at = "modelkaizo/予定.md";
        const auto get = [&](const std::string& p) { std::ifstream f(d / "v" / fs_path(p), std::ios::binary); std::ostringstream s; s << f.rdbuf(); return s.str(); }; if (daily) std::ofstream(d / "v" / fs_path(today + ".md"), std::ios::binary) << "散歩\n";
        Secret me; for (int i = 0; i < 32; i++) me.b[i] = uint8_t(i + 1); Notes notes(utf8(d / "home"), me); notes.choose(utf8(d / "v"), "modelkaizo"); Vault_edit v(notes, utf8(d / "home"), me);
        for (const char* s : {"京都で友人の結婚式に出席。", "友人の結婚式が京都にある。", "友人の結婚式で京都に泊まる宿を取る"}) mk::keep(talk_in(std::string("予定: 2027-01-08 | ") + s), notes, v, "chat", "", today);
        const std::string is = get(daily ? today + ".md" : at), other = get(daily ? at : today + ".md"); check(is.find("- [ ] 京都で友人の結婚式に出席。 (2027-01-08)") != is.npos && is.find("京都にある") == is.npos && is.find("宿を取る") != is.npos && other.empty(), daily ? "plans stand in the daily note, each once" : "without daily notes they stand in a note of their own", is + "|" + other);
    }
    fs::remove_all(d, ec);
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
