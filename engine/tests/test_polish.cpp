// What is put right in an answer before it is shown: weekdays beside dates, and offers to write into the notes.
#include <cstdio>
#include "polish.h"

using namespace mk;
int bad = 0;
void check(const std::string& is, const std::string& want, const std::string& what) { const bool ok = is == want; std::printf("%s %s%s\n", ok ? "ok  " : "FAIL", what.c_str(), ok ? "" : (": " + is).c_str()); bad += !ok; }
// It must not matter in which pieces of whole characters the text comes.
template<class F> std::string through(F make, const std::string& s, const std::string& what) {
    std::string first; for (size_t most : {1000000, 1, 2, 5}) {
        auto f = make(); std::string r, piece; size_t n = 0; for (size_t i = 0; i < s.size();) { do piece += s[i++]; while (i < s.size() && (s[i] & 0xC0) == 0x80); if (++n == most) r += f.push(piece), piece.clear(), n = 0; }
        r += f.push(piece); r += f.flush(); if (most == 1000000) first = r; else check(r, first, what + ", in pieces of " + std::to_string(most));
    }
    return first;
}

int main() {
    const int today = 20815;  // 2026-12-28, a Monday
    const auto day = [&](const std::string& s, const std::string& want, const std::string& what, const std::string& his = "メール書いて", const std::string& read = "", bool web = false) { check(through([&] { DayNames d(his, today); d.read(read, web); return d; }, s, what), want, what); };
    day("納品は1月31日（土）になる見込みです。", "納品は1月31日（日）になる見込みです。", "a wrong weekday is put right");
    day("- **1月31日**（土曜日）\n- 1/31(土)、2027-01-31 (Sat)、2027年1月31日(Saturday)", "- **1月31日**（日曜日）\n- 1/31(日)、2027-01-31 (Sun)、2027年1月31日(Sunday)", "however it is written");
    day("1月31日（日）と2月11日（金・祝）、1月31日土曜日", "1月31日（日）と2月11日（木・祝）、1月31日日曜日", "a right one stays, a holiday keeps its mark");
    day("「1月31日（土）」と『1月31日（土）』\n> 1月31日（土）\n`1月31日（土）`\n```\n1月31日（土）\n```\n", "「1月31日（土）」と『1月31日（土）』\n> 1月31日（土）\n`1月31日（土）`\n```\n1月31日（土）\n```\n", "what is quoted and programs stay");
    day("11月20日（月）に会いました。1月31日に、1/2 (半分)、12/31/2026、比は3/4（水）", "11月20日（月）に会いました。1月31日に、1/2 (半分)、12/31/2026、比は3/4（木）", "a day of the past without a year stays, and what is no date");
    day("2023年の予定: 1月31日（火）", "2023年の予定: 1月31日（火）", "another year is spoken of");
    day("2023年1月31日（水）でした。", "2023年1月31日（火）でした。", "a year beside it counts, also in the past");
    day("5月19日（日）", "5月19日（金）", "the year of that day from the notes", "いつ？", "誕生日 2028-05-19");
    day("会議は1月11日(月)10時", "会議は1月11日(月)10時", "it stands so in what was read", "いつ？", "餅つき大会は1月11日(月)10時から");
    day("最少は4月15日（火）、2027年4月15日（火）でした。", "最少は4月15日（火）、2027年4月15日（木）でした。", "a page may mean another year", "いつ？", "4月15日", true);
    day("（1月29日・木曜日）、1月29日・火の用心", "（1月29日・金曜日）、1月29日・火の用心", "a dot between them");
    day("2月30日（月）、13月1日（火）、1月", "2月30日（月）、13月1日（火）、1月", "no such day, and the end in the middle");
    { DayNames d("1月31日の土曜に会う。予定に入れて", today); std::string s = d.push("1月31日（土）ですね。1月31日（土）"); s += d.flush(); check(s, "1月31日（土）ですね。1月31日（土）", "the weekday that the user named stays"); check(d.closing(true), "\n\n※2027年1月31日は日曜日です。日付と曜日のどちらが正しいか、確かめてください。", "and is told of, once"); check(d.closing(false), "\n\nNote: 2027-01-31 is a Sunday. Please check which is right, the date or the weekday.", "in English, too"); }

    const auto offer = [&](const std::string& s, const std::string& want, const std::string& what, bool text = false) { check(through([&] { return NoteOffers(text); }, s, what), want, what); };
    offer("表です。\n\nこの表を「祖母」ノートに追記しておきましょうか？", "表です。\n", "the offer at the end goes");
    offer("本文\n\n---\n\nノートに保存しておきましょうか？", "本文\n", "with the rule above it");
    offer("本文\n\nこれらを「祖母」ノートに追記しておきましょうか？ 追記するなら、どの項目にしたいか教えてください。", "本文\n", "with what is asked about it");
    offer("本文\n\nこれでよければ、そのままノートにも残しとく？\n\n続き", "本文\n\n\n続き", "what follows stays");
    offer("本文\n\nWould you like me to save this in your notes?", "本文\n", "in English");
    offer("本文\n\nこのノートPCは軽いです。\nこの順で進めましょうか？\n「ノートに残しますか？」と彼は言った。\n\n---\n\n## 次\n- ノートに書いてある", "本文\n\nこのノートPCは軽いです。\nこの順で進めましょうか？\n「ノートに残しますか？」と彼は言った。\n\n---\n\n## 次\n- ノートに書いてある", "other sentences stay as they are");
    offer("補足:\n- CCに入れますか?\n- このメール文面をノートに保存しておきましょうか?\n", "補足:\n- CCに入れますか?\n", "a point of a list");
    offer("短くしました。\n\n必要なら言ってください。ノートに保存しておきますか?", "短くしました。\n\n必要なら言ってください。", "at the end of a line");
    offer("以上です。\n\nこの3点をノートに作っておきましょうか？\nこの3点のノートを作っておきましょうか？ 作るとしたら別のノートにするか選べます。", "以上です。\n\nこの3点をノートに作っておきましょうか？\n", "a new note, too");
    offer("必要なら言ってください。この文をノートに残しますか？\n\n続き。", "必要なら言ってください。\n\n続き。", "in the middle");
    offer("ノートに残しますか？", "ノートに残しますか？", "an answer that is nothing else stays");
    offer("```\nこの\n\n---\nノートに保存しますか？\n```\n\n", "```\nこの\n\n---\nノートに保存しますか？\n```\n", "programs stay");
    offer("ノートを調べましたが、このお話のメモはありませんでしたので、書き直しました。\n\n---\n\n**タマ**\n\n雪だ。", "---\n\n**タマ**\n\n雪だ。", "before a text that was ordered nobody hears of the notes", true);
    offer("ノートを調べましたが、このお話のメモはありませんでしたので、書き直しました。", "ノートを調べましたが、このお話のメモはありませんでしたので、書き直しました。", "if there is a text", true);
    offer("ノートを調べましたが、傘のことは見つかりませんでした。\n\n玄関かもしれません。", "ノートを調べましたが、傘のことは見つかりませんでした。\n\n玄関かもしれません。", "an answer about the notes keeps it");
    check(NoteOffers::spoken_of("ノートに書いて") && NoteOffers::spoken_of("これメモしといて") && NoteOffers::spoken_of("覚えといて") && NoteOffers::spoken_of("Save this") && !NoteOffers::spoken_of("もうちょい短くして") && !NoteOffers::spoken_of("メール書いて") ? "" : "no", "", "whether somebody speaks of notes");
    std::printf(bad ? "%d FAILED\n" : "all right\n", bad); return bad != 0;
}
