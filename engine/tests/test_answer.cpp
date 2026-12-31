// Whoever follows an answer hears all of it once, no matter when they begin, how slow they are, and who leaves.
#include <atomic>
#include <cstdio>
#include <thread>

#include "answer.h"
#include "platform.h"

using namespace mk;
static int bad = 0;
static void check(bool ok, const char* what) { std::printf("%s %s\n", ok ? "ok  " : "FAIL", what); bad += !ok; }
static void wait(double s) { std::this_thread::sleep_for(std::chrono::duration<double>(s)); }

struct Heard {
    std::string think, text, order, last; int waiting = 0, at = -1;
    bool operator()(const std::string& s) {
        for (size_t p = 0, e; (e = s.find("\n\n", p)) != std::string::npos; p = e + 2) {
            const Json j = Json::parse(s.substr(p + 6, e - p - 6)); const std::string t = last = j.str("type");
            if (t == "text") text += j.str("delta"); else if (t == "think") think += j.str("delta");
            if (t == "waiting") waiting++; else if (t == "chat") at = (int)j.num("at");
            if (t != "speed" && t != "alive" && (order.empty() || order.back() != t[0])) order += t[0];
        }
        return true;
    }
};

static std::vector<int> times(std::vector<int> before, const std::vector<int>& piece, int n) { for (int i = 0; i < n; i++) before.push_back(piece[i % piece.size()]); return before; }

int main() {
    check(!repeated({}) && !repeated(times({}, {1, 2, 3, 4, 5, 6, 7, 8, 9}, 200)), "nothing, and a piece of 9 tokens that fills 200, do not count as repeated");
    for (int p = 1; p <= 8; p++) { std::vector<int> piece; for (int i = 0; i < p; i++) piece.push_back(i + 1); const std::string what = "a piece of " + std::to_string(p); check(!repeated(times({50, 51}, piece, 100)), (what + " may fill 100 tokens").c_str()); check(repeated(times({50, 51}, piece, kRepeated)) == kRepeated - p, (what + " may not go on, and stays once").c_str()); }
    check(!repeated(times(times({}, {7}, 1000), {8}, 1)), "only the end counts");
    {   // a story that tells its last scene once more
        std::string scene, start = "波が岩を叩いた。\n\n老人は灯台の階段をゆっくりと昇った。\n\n"; for (int i = 0; i < 9; i++) scene += "「" + std::string(1, char('a' + i)) + "の刻に船が来ると、あの人は言っていたのだ」\n\n";
        {   // a search that was written as text before a story, or instead of it
            const std::string tale = "俺は、灯台の古い扉の前に佇んでいた。\n\n潮風が頬を撫でた。";
            for (const std::string& x : {std::string("ウェブ検索を実行します。\nqueries:\n- 灯台守\n- 迷子の猫\n\n"), std::string("ウェブ検索を呼び出しました。\n名前: 探偵\nご要望：短編小説を執筆したい。\n\n"), std::string("ウェブ_search\nqueries: 灯台守の物語\nqueries: 迷子の猫の物語\n\n"), std::string("queries: 灯台守\nqueries: 迷子の猫\n\n"),
                std::string("ウェブ_search()\n"), std::string("ウェブ検索の必要がないため、物語を直接書き始めます。\n\n"), std::string("検索せずに答える。\n\n"), std::string("ウェブ検索は行いません。\n\n船長と少年の短い小説を創作します。\n\n"), std::string("ウェブ検索を呼び出します。\ngoal: 漁師の物語\n\n検索の結果、具体的な物語は見つかりませんでした。そのため、私が物語を作成します。\n\n"), std::string("ウェブ検索 を呼び出します。\n"), std::string("ウェブ検索\n名前: 新聞記者 調べる言葉\n名前: 市長 調べる言葉\n\n"), std::string("ウェブ検索を呼び出します。\nnames: 漁師 調べる\ngoal: 漁師と人魚の短い物語を作成する\n\n"), std::string("承知いたしました。ウェブ検索は行わず、ご要望に基づき物語を作成します。\n\n"), std::string("ウェブ検索を実行しましたが、具体的な情報は見つかりませんでした。\n\n"),
                std::string("`about`: 雪山の小屋\n`goal`: 雪山の小屋にいる四人の物語\n`queries`:\n雪山の小屋の四人\n雪山\n\n"), std::string("ウェブ_search\n{\n  \"about\": \"船長\",\n  \"queries\": [\n    \"船長と密航した少年\"\n  ]\n}\n\n"), std::string("web_search(\"lighthouse\")\n\n"), std::string("ウェブ検索を実行します。\n\n```json\n[\n  {\"queries\": [\n    \"漁師 と 人魚\",\n    \"人魚\"\n  ]}\n]\n```\n")}) {
                check(search_before(x + tale, true) == x.size() && search_before(x + tale + "\n", false) == x.size(), ("goes before the story: " + x).c_str()); check(search_before(x, true) == x.size(), ("is all there is: " + x).c_str());
                bool early = false; for (size_t n = 0; n <= x.size(); n++) if (const size_t e = search_before(x.substr(0, n), false); e && e != n) early = true; check(!early, ("is not cut before it is through: " + x).c_str());
            }
            check(!search_before("ウェブ検索を実行します。\n俺は、灯台の", false), "a line that has only begun is waited for");
            for (const std::string& x : {std::string(), tale, std::string("「検索」と、彼女は言った。\n\n画面には何も出ない。\n"), std::string("ウェブ検索を実行した。画面に父の名が出た。\n\n俺は息をのんだ。\n"), std::string("検索窓に、三年ぶりにその名前を打ち込んだ。\n"), std::string("ウェブ検索を何度繰り返しても、祖父の船は見つからなかった。\n\n港は静かだった。\n"),
                std::string("「ウェブ検索を実行します。」機械の声がした。\n\n俺は待った。\n"), std::string("ウェブ検索は必要ない、と所長は言った。\n"), std::string("検索の結果、妹の小説は見つかりませんでした。\n\n私は端末を閉じた。\n"), std::string("ウェブ検索を試みましたが、小説は特定できませんでした。どのような雰囲気がよいか教えてください。\n"), std::string("短い小説を創作します。\n\nそう書いて、手が止まった。\n"), std::string("名前: ケン\n年齢: 十二\n\n履歴書はそこで終わっていた。\n"), std::string("Goal: find the boat.\n\nShe crossed the line out.\n"), std::string("検索する前に、どのような雰囲気の小説をご希望でしょうか？\n"),
                std::string("ウェブ検索とは、インターネットの情報を探すしくみです。\n\n物語とは違います。\n"), std::string("def web_search(queries):\n    return []\n"), std::string("```python\nweb_search(\"a\")\n```\n"), std::string("[一]\n\n港に船が着いた。\n")}) check(!search_before(x, true) && !search_before(x, false), ("loses nothing: " + x).c_str());
            check(search_before("ウェブ検索を実行します。\n\n「ウェブ検索を実行します。」と機械が言った。\n", true) == std::string("ウェブ検索を実行します。\n\n").size(), "what the story itself says of it stays");
        }
        {   // a plan before the story
            std::string tale; for (int i = 0; i < 8; i++) tale += "美咲は階段をのぼり、沖を行く船のために灯りをともした。\n\n"; const auto at = [&](const std::string& x) { return plan_before(x + tale); };
            const std::string three = "つまらない、という指摘は、老人が茶をいれて黙って座るだけの受動的な物語で、娘が来た理由も葛藤もなかった点だと受け取った。だから、探す相手を母にし、老人がその兄であることを秘密として持たせ、二人の対立に据え直す。\n\n場面は四つ。一つ、冬の夕方、駅の待合室で老人がストーブに火を入れ、濡れた娘が扉を開ける。二つ、娘が母のことを話す。三つ、老人が若かった頃のことを話す。四つ、朝の汽車で娘が発つ。\n\n秘密は老人だけが知っている。娘の前では老人は口にしない。前の版の「古い切符」を老人の告白に使う。\n\n";
            const std::string sheet = "駅の老人が主人公、300字程度の物語を新規に書く。人称は一人称「私」。場面は三つに絞る。\n\n一、冬の駅。老人と娘。\n二、汽車が来ない。\n三、朝、娘が発つ。\n\n秘密（切符のこと）は老人だけのもの。娘は知らない。\n\n";
            for (const std::string& list : {std::string("前の版では古賀が鍵を持つ理由が説明されず、支離滅裂だった。だから、合鍵を渡した経緯を会話の中に見せることにした。\n\n- 場面一：雨の夕方の店。止まった時計の刻印を見て、千歳が固まる。\n- 場面二：古賀が店に入る。「鍵は前にお前が渡した」と言う。\n- 場面三：時計の持ち主を店に呼ぶ。\n\n---\n\n"), std::string("**場面1（夕方）：** 店に時計が届く。\n**場面2（夜）：** 鍵の話をする。\n\n"), std::string("構成を変えました。\n1. 起：時計が届く\n2. 承：古賀が来る\n3. 転：鍵の由来\n4. 結：持ち主へ\n---\n")}) check(at(list) == list.size(), ("a list of the scenes: " + list.substr(0, 60)).c_str());
            for (const std::string& none : {std::string("場面一：港\n\n雨の港に船が着いた。\n\n場面二：灯台\n\n"), std::string("雨の夕方だった。\n- 場面一：港\n凪は船を見た。\n"), std::string("「場面一：港」\n「場面二：灯台」\n"), std::string("結局、船は来なかった。\n起きたのは昼だった。\n")}) check(at(none) == 0, ("no list of scenes: " + none.substr(0, 40)).c_str());
            check(at(three) == three.size() && at(sheet) == sheet.size(), "a plan of three paragraphs, and one like a sheet"); const std::string brief = "つまらない、という指摘は、美咲が見ているだけだったから。場面は四つ。前の版の「灯り」は最後に使う。\n\n"; check(at(brief) == brief.size(), "what was objected to, and what is kept of the version before"); check(plan_before(three + "美咲は階段をのぼった。") == 0, "nothing is taken away as long as no story follows");
            for (const char* gap : {"\n\n", "\n"}) {
                const std::string g = gap, who = "駅長の孫の「私」が語り手。サチは姉として駅を手伝い、駅長とは口でぶつかる。前より静かに始める。", end = "二人の争点は時計の扱い。サチは進めたい、駅長は止めたい。ここで最後の場面に持っていく。\n\n";
                for (const std::string& x : {who + g + "場面は四つ。一つ、冬の駅、雪の朝。二つ、待合室。三つ、二月の時刻表。四つ、灯を点す夜。" + g + end, who + "場面は三つ。" + g + "1. 冬の駅\n2. 待合室\n3. 灯を点す夜" + g + end}) check(at(x) == x.size(), "scenes that are counted, and what they are about");
            }
            for (const char* x : {"", "これは、祖父から聞いた話だ。\n\n", "拝啓　父上様\n\n前の手紙は書き直した。今度は本当のことを書くことにした。\n\n", "拝啓　読者のみなさま。前回の手紙は途中で終わってしまい、失礼しました。今回は、あの冬の話の続きを書きます。\n\n", "その秘密は、美咲だけが知っていた。あの場面を、彼女は何度も思い出した。\n\n",
                "夢の中で、私はいつも主人公だった。場面は三つしかない。一つ、階段。二つ、海。三つ、開かない扉。\n\n", "人形芝居「冬の舟」。場面は三つ。語り手が幕の前に立つ。\n\n", "登場人物　ミヨ、源造。\n\n場面は三つ。一つ、台所。二つ、港。三つ、台所。\n\n", "私は小説家で、その冬、一つの物語を書き直していた。主人公が動かないのだ。動機がない、と編集者は言った。\n\n", "十二月三日。今日から日記の設定はやめて、本当のことだけを書くことにした。秘密は、私だけが知っている。\n\n",
                "これは芝居だ。場面は三つ。海と、小屋と、もう一度海。語り手は私がやる。\n\n", "この物語の語り手は、もう生きていない。それでも読者のみなさんには、結末まで聞いてほしい。\n\n", "「つまらない、という指摘は正しい。場面は四つ、結末は書き直します」と編集者は言った。\n\n", "座長は言った。「場面は二つ。一つ、海。二つ、小屋。争点は舟だ」\n\n", "つまらない、という指摘は、もう聞き飽きた。私は原稿を閉じた。\n\n", "親愛なるミヨへ。\n\n場面は二つ。一つ、海。二つ、小屋。二人の争点は舟だった。\n\n", "老人は少年に粥を出すことにした。今度は冷めていなかった。\n\n"}) check(at(x) == 0, (std::string("the story begins so: ") + x).c_str());
        }
        const std::string on = "朝になって霧が晴れた。\n\n"; check(told_twice(start + scene + on) == std::string::npos, "told once"); check(told_twice(start + scene + on + scene) == (start + scene + on).size(), "told twice it is cut where it begins again");
        check(told_twice(start + scene + on + "老人は、また階段を昇った。\n" + scene) != std::string::npos && told_twice(start + scene + on + scene.substr(0, scene.size() / 3)) == std::string::npos, "a few lines may come back"); check(told_twice("") == std::string::npos && told_twice("はい\nはい\nはい\nはい\nはい\nはい\nはい\nはい\nはい\n") == std::string::npos, "nor do short ones count");
    }
    {  // what the real Qwen4 wrote once its calls were used up
        const char* ends[] = {"run the tests.", "test everything now.", "run the tests now.", "test everything.", "run tests."}; std::string l = "Now let me test everything. Note I spotted a typo in setup.sh.\n25565 works on the VPS but not locally. Let me test the scripts now.\n"; const size_t good = l.size(); int k = 0;
        for (; k < 60 && goes_round(l) == l.npos; k++) l += std::string("Let me fix the relay design and ") + ends[(k * 7 + k / 3) % 5] + "\n";
        check(k < 40 && goes_round(l) >= good && goes_round(l) < good + 200, ("the same few sentences in any order are noticed after " + std::to_string(k)).c_str()); check(announced(l) > 5 && announces(l), "and that they only announce");
        std::string list = "結果:\n"; for (int i = 0; i < 40; i++) list += "- テスト" + std::to_string(i) + "番目の入力では、答えが合っていました。\n"; check(goes_round(list) == list.npos, "a list of like lines does not go round");
        std::string code = "```\n"; for (int i = 0; i < 40; i++) code += "print('one more line of it')\n"; check(goes_round(code) == code.npos && goes_round("") == std::string::npos, "nor does a program");
        for (const char* x : {"Let me read the existing files first, then do the research and implementation.", "ファイルを読みました。次に、テストを実行します。", "I'll fix the script now.", "まず、いまのファイルを確認します"}) check(announces(x), (std::string("only announces: ") + x).c_str());
        for (const char* x : {"全部できました。\n目標に完全に合わせるには、README.md の「仕組み」セクションを更新し、VPS中継構成の説明を追加する必要があります。", "To fully meet the goal, the README has to be updated: you need to add a section on the relay."}) check(!leaves_open(x).empty(), (std::string("it leaves open what it could write: ") + x).c_str());
        { const auto through = [](const std::string& s, bool twice) { CallRounds r; int n = 0; for (size_t p = 0, e; p < s.size(); p = e + 1) { e = std::min(s.find('\n', p), s.size() - 1); if (r.push((int)(std::hash<std::string>()(s.substr(p, e + 1 - p)) & 0xffffff), std::string_view(s).substr(p, e + 1 - p), twice)) return n; n++; } return -1; };
          std::string page; for (int i = 0; i < 80; i++) page += "- 手順" + std::to_string(i) + ": 設定ファイルを開いて、値を確かめます。\n"; std::string four; for (int i = 0; i < 60; i++) four += "# 設定を確かめます\nif not exist eula.txt (\n    echo もう一度起動してください\n)\n    pause && exit /b 1\n";
          std::string board; for (int i = 0; i < 80; i++) board += i % 2 ? "<div class=\"cell white\"></div>\n" : "<div class=\"cell black\"></div>\n"; check(through(board, false) < 0, "the squares of a board may be alike"); std::string big = "0"; for (int i = 0; i < 700; i++) big += ", 0"; CallRounds zeros; int at = -1; for (int i = 0; i < 3000 && at < 0; i++) if (zeros.push(i % 2, i % 2 ? ", " : "0", false)) at = i;
          check(through(page, false) < 0 && through(page + page, false) > 120 && through(page + page, true) < 0 && through(page + page + page, true) > 170 && through(four, true) > 40 && through(four, true) < 200 && at > 1000 && at < 1300, "a call that writes the same lines over and over is seen, a file of its own lines is not"); }
        { std::string last = "# 調査結果\n"; for (int i = 0; i < 20; i++) last += "- " + std::to_string(i) + "番目の設定ファイルを作り、書き方を確かめました。\n"; check(said_before(last.substr(0, 1200), last) && !said_before(last.substr(0, 300), last) && !said_before("中継の設定を追加しました。\n" + last.substr(0, 90) + "\n新しいファイルは2つです。\n", last) && !said_before(last, ""), "the last answer once more"); }
        for (const char* x : {"目標は「アドレスだけで入れる」ですが、**Cloudflare Tunnelだけでは実現できません**。", "できました。\n\n## 目標とのギャップ\n\n### 目標1: アドレスを入れるだけ\n**Cloudflare Tunnel だけでは達成できません。** 参加者は cloudflared を入れます。", "## 次のステップ\n**目標「参加者はアドレスを入れるだけで入れる」を満たすには:**\n1. VPSで中継する"}) check(leaves_open(x).empty() && !leaves_open(x, true).empty(), (std::string("it says itself that it misses the goal: ") + x).c_str());
        for (const char* x : {"目標の速さは達成できませんでした。", "## 調査結果\n無料プランでは実現できません。", "目標どおりに動きます。Java が無いと起動できません。"}) check(leaves_open(x, true).empty(), (std::string("that is none: ") + x).c_str());
        for (const char* x : {"目標を実現するには、有料プランを契約し、設定ファイルを変更する必要があります。", "目標は、Cloudflare Tunnelだけでは実現できません。", "使うには、.env を作成する必要があります。", "目標どおりにできました。", ""}) check(leaves_open(x).empty(), (std::string("nothing is left open: ") + x).c_str());
        for (const char* x : {"Let me know if it works.", "次に、何を作りますか？", "テストは全部通りました。", "I will not change it. All tests pass.", "これからの予定は決まっています。", ""}) check(!announces(x), (std::string("announces nothing: ") + x).c_str());
    }
    { const std::vector<int> end{60, 61, 62, 63}; check(repeated(times({50, 51}, end, 32 * 4)) == 31 * 4, "of 32 times （了） one is left"); }
    {   // a list that goes round counts on; counting does not go round, and a form has more lines
        const std::vector<int> three = times({}, {kNumber, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, kNumber, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, kNumber, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56}, 51 * 6);
        check(repeated(three) == 51 * 5 && !repeated(times({}, {kNumber, 1}, 3000)) && !repeated(times({}, {kNumber, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11}, 1000)), "three numbered points in turn are noticed, counting and a form are not");
        const auto at = [](const std::string& s, const char* piece) { return numbers_line(s, s.size(), piece); };
        check(at("a\n**", "8") && at("a\n**8", "5") && at("", "1") && at("a\n\n### ", "3") && !at("a\n**85. ", "ゼ") && !at("a\n**85. 塩", "3") && !at("| ", "1"), "the number of a line is the one it begins with");
    }
    for (int p : {9, 16, 60, 700}) {  // a sentence, or a whole scene: the first stays, and nothing before it is lost
        std::vector<int> piece, some; for (int i = 0; i < p; i++) piece.push_back(1000 + i); for (int i = 0; i < 400; i++) some.push_back(i); int at = 0, gone = 0;
        for (int n = 1; n < 40 * p + 300 && !at; n++) if ((gone = repeated(times(some, piece, n)))) at = n;
        check(at == std::max(256, 6 * p) && 400 + at - gone == 400 + p, ("a piece of " + std::to_string(p) + " that goes round is noticed, and stays once").c_str());
        check(!repeated(times(some, piece, 5 * p)) && !repeated(times(some, piece, 20 * p), 20) && repeated(times(some, piece, std::max(256, 26 * p)), 20), "a refrain and what was asked for 20 times stay");
    }
    for (auto& [q, n] : std::vector<std::pair<std::string, int>>{{"「今日もよい一日でした」と20回書いて", 20}, {"同じ文を３０行書いて", 30}, {"ありがとうを百二十回", 120}, {"Write it 25 times", 25}, {"「がんばれ」 x30", 30}, {"このxは5と等しい", 0}, {"この文を繰り返して", 50}, {"雪の夜の短い物語を書いて", 0}, {"2025年の売上は？", 0}, {"3000文字で書いて", 0}}) check(times_asked(q) == n, ("how often it is wanted: " + q + " " + std::to_string(times_asked(q))).c_str());
    check(in_rows("a\n```c\nx = 1;\nx = 1;\n") && in_rows("| a |\n|---|\n| | |\n") && !in_rows("```\nx\n```\nThen") && !in_rows("雪が降る。") && !in_rows("| a |\n\nund"), "in a program or a table equal lines are left longer");
    const std::string tale = "雪だ。\n\n彼は「寒い。」と言った。\n\n彼は「寒い。」と言った。"; const size_t mid = tale.find("と言った") + 3;
    check(tale.substr(0, sentence_end(tale, mid)) == "雪だ。\n\n彼は「寒い。」と言った。" && sentence_end(tale, 11) == 11 && sentence_end(tale, 9) == 9 && sentence_end("One. Two is. Two is.", 7) == 12 && sentence_end("abc", 2) == 2, "what is left ends with its sentence");
    const auto when = [](const std::vector<int>& t) { Rounds r; for (size_t i = 0; i < t.size(); i++) if (r.push(t[i])) return (int)i + 1; return 0; };
    std::vector<int> part, fresh; for (int i = 0; i < 300; i++) part.push_back(i * 7919 % 1009); for (int i = 0; i < 20000; i++) fresh.push_back(int(uint32_t(i) * 2654435761u >> 18));
    check(!when(fresh) && !when(times({}, part, 600)) && !when(times(fresh, part, 700)), "thoughts that go on, or say a thing twice, are not cut short");
    for (int p : {1, 8, 50, 300}) { const int n = when(times({5, 6}, std::vector<int>(part.begin(), part.begin() + p), 5000)); check(n >= 240 && n < 3 * p + 300, ("thoughts that go round after " + std::to_string(p) + " tokens are noticed").c_str()); }
    std::vector<int> mixed; uint32_t x = 1; for (int i = 0; i < 600; i++) { x = x * 1103515245 + 12345; const int s = x >> 16 & 7; for (int j = 0; j < 11; j++) mixed.push_back(s * 20 + j); }
    check(when(mixed) > 250 && when(mixed) < 3000, "and those that say the same few sentences in any order");
    Answer a(Secret{}, "1-1", 4, true, Json::object()); std::string think, text; std::vector<Heard> all(24); std::vector<std::thread> threads; std::atomic<bool> written{false};
    a.tell(Json::object({{"type", "waiting"}, {"before", 1}}));
    for (size_t i = 0; i < all.size(); i++) threads.emplace_back([&, i] {
        if (i) wait(0.02 * i); a.follow([&, i](const std::string& s) { if (i % 6 == 1) wait(0.05); return all[i](s); });  // the last ones begin after the end
    });
    std::thread stuck([&] { a.follow([&](const std::string&) { while (!written) wait(0.01); return false; }); }), gone([&] { int n = 3; a.follow([&](const std::string&) { return --n > 0; }); });
    wait(0.05); a.begin(); a.tell(Json::object({{"type", "reading"}, {"done", 1}})); const double t0 = now_s();
    auto say = [&](const char* type, std::string& to, int n) { for (int i = 0; i < n; i++) { const std::string d = std::to_string(i) + "、\n"; to += d; a.tell(Json::object({{"type", type}, {"delta", d}})); if (i % 50 == 0) { a.tell(Json::object({{"type", "speed"}, {"tokens", i}})); wait(0.002); } } };
    say("think", think, 2000); a.tell(Json::object({{"type", "search"}, {"goal", "x"}})); say("text", text, 5000); const double took = now_s() - t0; written = true;
    a.tell(Json::object({{"type", "speed"}, {"tokens", 1}})); a.end(Json::object({{"type", "done"}})); a.tell(Json::object({{"type", "text"}, {"delta", "too late"}})); a.end(Json::object({{"type", "error"}}));
    for (auto& t : threads) t.join(); stuck.join(); gone.join(); bool same = true, order = true;
    for (auto& h : all) { same = same && h.think == think && h.text == text && h.at == 4; order = order && (h.order == "cwbtstd" || h.order == "cbtstd" || h.order == "cbrtstd" || h.order == "cwbrtstd"); if (!order) std::printf("%s\n", h.order.c_str()); }
    check(same, "all of it, once"); check(order, "in order"); check(std::all_of(all.begin(), all.end(), [](auto& h) { return h.last == "done"; }), "its end comes last, also for who listens slowly"); check(all[0].waiting == 1 && !all.back().waiting, "waiting is forgotten once it is over"); check(took < 5, "nobody holds up the writing");
    return bad;
}
