#include <cstdio>

#include "text_find.h"

using namespace mk;
int bad = 0;
void check(bool ok, const char* what) { std::printf("%s %s\n", ok ? "ok  " : "FAIL", what); bad += !ok; }

int main() {
    check(folded("AbC １２ａＢ！　リンゴ ﾘﾝｺﾞ\n漢字") == "abc 12ab! りんご ﾘﾝｺﾞ 漢字", "case, width and kana");
    check(folded("\xE3\x82") == "\xE3\x82" && folded("") == "", "cut characters");
    check(folded_words("　りんご  ＡＢＣ\n") == std::vector<std::string>{"りんご", "abc"}, "words");
    Excerpt e = excerpt("赤いＡＰＰＬＥとリンゴ。", folded_words("りんご apple"));
    check(e.before == "赤い" && e.hit == "ＡＰＰＬＥ" && e.after == "とリンゴ。", "the first hit, as it was written");
    e = excerpt("終わりの X", {"x"}); check(e.hit == "X" && e.after.empty(), "at the end");
    std::string t; for (int i = 0; i < 100; i++) t += "あいう"; e = excerpt(t + "ここ" + t, {"ここ"});
    check(e.before == "…" + t.substr(t.size() - 45) && e.hit == "ここ" && e.after == t.substr(0, 240), "whole characters around it");
    check(excerpt("abc", {"x"}).hit.empty(), "nothing");
    std::printf(bad ? "%d FAILED\n" : "all passed\n", bad); return bad != 0;
}
