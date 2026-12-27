// What the program lets into the notes of what the model proposes: the form, and nothing secret or made up.
#include <cstdio>

#include "keeper.h"

using namespace mk;
static int bad = 0;
static void check(bool ok, const std::string& what, const std::string& is = "") { std::printf("%s %s%s\n", ok ? "ok  " : "FAIL", what.c_str(), ok || is.empty() ? "" : (": " + is).c_str()); bad += !ok; }
static std::string all(const std::vector<Proposal>& l) { std::string r; for (auto& k : l) r += "[" + k.note + "|" + k.heading + "|" + k.text + "|" + k.date + (k.task ? "|task" : "") + "]"; return r; }

int main() {
    const auto form = [](const char* reply, const char* want) { const std::string is = all(kept_in(reply)); check(is == want, std::string("form: ") + std::string(reply).substr(0, 40), is); };
    form("なし", ""); form("", ""); form("残すものはありません。", ""); form("ノート: 旅行\n見出し:\n日付:", "");
    form("ノート: 今日\n見出し: 空\n内容: 歯医者に行く\n日付: 2026-12-30\n\nノート: 「京都旅行」\n見出し: 宿\n内容: 予算は3万円まで\n日付:\n", "[today||歯医者に行く|2026-12-30|task][京都旅行|宿|予算は3万円まで|]");
    form("**ノート**： [[猫]]\n- **見出し**: ## えさ\n- **内容**: 朝だけ\n日付: 来週", "[猫|えさ|朝だけ|]");
    form("ノート: a\n内容: 1\nノート: b\n内容: 2\nノート: c\n内容: 3\nノート: d\n内容: 4", "[a||1|][b||2|][c||3|]");
    for (const char* s : {"Wi-Fiのパスワードは neko-2468 です", "カードは 4111 1111 1111 1111", "４１１１１１１１１１１１１１１１", "APIキー: sk-abcdefghijklmnop1234", "my PIN code is 4821", "口座番号 1234567", "ghp_0123456789abcdefABCDEF0123", "kX9pQ2vLm84RtYw6ZbN3aa"}) check(has_secret(s), std::string("a secret: ") + s);
    for (const char* s : {"2026-12-30に歯医者", "電話は来週", "予算は120,000円", "https://example.com/2026/12/a1b2c3d4e5f6g7h8i9j0", "1984年に生まれた", "Qwen4-35B-A3Bを使う"}) check(!has_secret(s), std::string("none: ") + s);
    const std::string said = "会議は来週の火曜15時。予算は12万円、WiFiのパスワードは neko-2468 だよ。https://example.com/a を見た。電話は03-1234-5678";
    const auto may = [&](const char* text, const char* date, bool want, const char* what) { check(may_be_kept({"n", "", text, date}, said, "2026-12-27") == want, what, text); };
    may("会議は火曜の15時", "2026-12-29", true, "what was said"); may("会議は12月29日の15時", "2026-12-29", true, "the day may be worked out"); may("予算は１２万円", "", true, "wide digits are the same");
    may("予算は30万円", "", false, "a number nobody has said"); may("予算は2万円", "", true, "a single digit is not looked at"); may("合図は neko 2468", "", false, "a secret of the conversation, written in another way");
    may("![a](https://example.com/a)", "", false, "a picture from the web"); may("[a](https://example.com/a)", "", true, "a link");
    may("https://example.com/a が参考になる", "", true, "an address that was there"); may("https://example.com/b が参考になる", "", false, "one that was not");
    const std::string r = keep_request("2026年12月27日(日)", {"旅行", "買い物"}, {"- 予算は12万円"}); check(r.find("旅行 / 買い物") != r.npos && r.find("- - 予算は12万円") != r.npos && r.find("2026年12月27日(日)") != r.npos, "the request", r);
    std::printf(bad ? "%d failed\n" : "all right\n", bad); return bad != 0;
}
