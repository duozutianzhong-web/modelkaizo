// The agent without a model: its plan, what is told at each step, going round in circles, what the report may claim, and how all of it is kept.
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <random>

#include "agent.h"
#include "places.h"
#include "platform.h"

using namespace mk;
static int bad = 0;
static void check(const std::string& what, bool ok) { if (!ok) bad++, std::printf("WRONG: %s\n", what.c_str()); }
static bool has(const std::string& s, const std::string& x) { return s.find(x) != s.npos; }

int main() {
    AgentWork w("家計簿のプログラムを作って"); check("no plan in nothing", !w.lay(" \n")); check("nothing is open", w.open() == -1);
    check("a plan", w.lay("1. 表の形を決める\n2) プログラムを書く\n- 試す\nStep 4: 確かめる\n") && w.plan.size() == 4 && w.plan[1].text == "プログラムを書く" && w.plan[3].text == "確かめる" && w.open() == 0);
    check("the open step is told", has(w.to_work("In /work there are now: a.txt"), "Work on step 1 now: 表の形を決める") && has(w.to_work(""), "[later] 試す") && has(w.to_work("In /work there are now: a.txt"), "a.txt"));
    w.now.a.push_back(Json::object({{"result", "x"}})); w.step_done("列は日付、費目、金額"); check("a step is done", w.open() == 1 && w.plan[0].state == "done" && has(w.to_work(""), "-> 列は日付、費目、金額"));
    w.step_done("failed: ディスクがない"); check("a step has failed", w.plan[1].state == "failed" && w.plan[1].result == "ディスクがない" && w.open() == 2);
    check("another plan for the rest", w.lay("[\"直す\", \"もう一度試す\"]") && w.plan.size() == 4 && w.plan[0].state == "done" && w.plan[2].text == "直す" && w.open() == 2); w.step_done("a"); check("all of it", w.step_done("b") == "All steps are through." && w.open() == -1); w.add("足りない点を直す"); check("one more", w.open() == 4);
    std::string many; for (int i = 0; i < 40; i++) many += "step " + std::to_string(i) + "\n"; AgentWork x("a"); x.lay(many); check("twelve at most", x.plan.size() == 12);
    { const auto steps = [](const char* p) { AgentWork y("a"); y.lay(p); return y.plan.size(); };
      check("no step only for the report", steps("直す\n間違いのリストと修正内容を報告する") == 1 && steps("直す\n間違いの内容と直し方を報告する。") == 1 && steps("Mend it\nReport the faults to the user") == 1);
      check("but one that does something stays", steps("直す\n動かした結果を報告する") == 2 && steps("直す\n速さを調べて報告する") == 2 && steps("調べる\nreport.md にまとめる") == 2 && steps("間違いを報告する") == 1 && steps("書く\n動かす\n表を作る") == 3); }

    { AgentWork c("原因を調べて"); c.lay("調べる\n直す"); c.step_done("原因は1行目"); c.step_done("failed: 直せない"); const std::string t = c.to_check("No files.\n"); check("the check sees what was found out", has(t, "- 原因は1行目\n- failed: 直せない\n") && !has(AgentWork("a").to_check("No files.\n"), "found out and noted")); }
    { AgentWork c("a.pyの間違いを直して、何が間違いかも書いて"); c.lay("直す\n速くする"); Json m = Json::array(), t = Json::array(); m.a.push_back("a.py"); t.a.push_back("tmp_a.py");
      c.log.a.push_back(Json::object({{"step", 1}, {"run", Json::object({{"tool", "write_file"}, {"code", 0}, {"made", t}})}})); check("a copy to compare with is no program that was made", !c.built());
      c.log.a.push_back(Json::object({{"step", 1}, {"run", Json::object({{"tool", "write_file"}, {"code", 0}, {"made", m}})}})); c.step_done("3行目が間違い"); c.step_done("failed: 速くならない"); const std::string s = c.to_check("Made: a.py\n");
      check("of a program the check sees files and runs, and not the notes", c.built() && !has(s, "3行目が間違い") && has(s, "- failed: 速くならない") && has(s, "a report that is written later") && has(s, "判定は最後に書く") && !has(s, "最後の実行を、命令一つにつき"));
      check("wishes for proof and words", c.lacks("[ ] done()の処理: 間違いかどうかの根拠が示されていない。\n[ ] remove(): 修正範囲が全部でよいかの最終確認が抜けている。").empty() && c.lacks("[ ] add: `python3 a.py add x` で ID が重なる。1 と 1 でなく 1 と 2").size() == 1); }
    { AgentWork c("足し算のプログラムを作って"); c.lay("作る"); c.step_done("a.py を作った"); const std::string one = c.to_check("Made: a.py\n"); c.checks = 1; c.mend({"負の数: 間違う", "表: ない"}); const std::string two = c.to_check("Made: a.py\n");
      check("the first check takes the request apart", has(one, "頼まれたことを一つずつに分け") && !has(one, "見つかった点を直した") && has(AgentWork("make a table").to_check("No files.\n"), "First take the request apart")); check("the second looks at what was mended", c.plan[1].text == "確認で見つかった点を直す:\n   - 負の数: 間違う\n   - 表: ない" && has(two, "次の点だけを、1行ずつ確かめる:\n   - 負の数: 間違う\n   - 表: ない\n") && !has(two, "頼まれたことを一つずつに分け") && has(two, "ほかのことは探さない") && has(two, "- a.py を作った"));
      c.step_done("直した"); c.wish("引き算も"); check("after a new wish all is looked at again", has(c.to_check(""), "頼まれたことを一つずつに分け") && has(c.to_check(""), "- 引き算も")); }
    check("the same again", x.same("ls", "a (0.1 s)") == 1 && x.same("ls", "b") == 1 && x.same("ls", "a (0.3 s)") == 2); check("with more patience", x.same("timeout 10 sh a.sh", "no jar") == 1 && x.same("timeout 20 sh a.sh", "no jar") == 2 && x.same("timeout 300 sh a.sh", "no jar") == 3 && x.same("sh a.sh 1", "no") == 1 && x.same("sh a.sh 2", "no") == 1); x.step_done(""); check("a new step", x.same("ls", "a (0.1 s)") == 1);
    check("what a check says", x.lacks("OK").empty() && x.lacks("OK. All of it is there.").empty() && x.lacks("- なし").empty() && x.lacks("気になる点:\n- 合計の行がない -> 足す\n- 日付が違う → 直す\n- よくできている").size() == 2 && x.lacks("[x] 摂氏から華氏 -> temp.py\n- [x] テスト: test.py\n[ ] 華氏から摂氏: 関数がない\n- [ ] 表: ない").size() == 2 && x.lacks("[ ] 華氏から摂氏: 関数がない")[0] == "華氏から摂氏: 関数がない");
    for (int i = 0; i < 6; i++) x.now.a.push_back(Json::object({{"result", std::string(3000, 'x')}})); check("older results are cut", AgentWork::shorter(x.now, 0).size() < 600 && AgentWork::shorter(x.now, 5).size() == 3000);

    { AgentWork u("a"); Json made = Json::array(); made.a.push_back("stats.py"); for (int i : {1, 2}) u.log.a.push_back(Json::object({{"step", i}, {"run", Json::object({{"tool", "write_file"}, {"made", made}})}})); check("a file of the user that was changed", has(u.changed("stats.py"), "in step 2") && u.changed("b.csv") == ", unchanged"); }
    check("asks for the web", AgentWork::of_web("RISC-Vとは何かをネットで調べて") && AgentWork::of_web("look it up on the web") && !AgentWork::of_web("ネットワーク図を作って") && !AgentWork::of_web("make a web page"));
    { AgentWork n("表を作って"); n.lay("作る"); n.checks = 3; n.wish("色も付けて"); check("a new order is checked as the first one was", n.checks == 0); }
    { AgentWork n("消費税の歴史をネットで調べて"); check("needs the web until something was found", n.needs_web() && !AgentWork("表を作って").needs_web()); n.wishes = {"もっと短く"}; check("whatever else is said", n.needs_web()); for (const char* x : {"検索なしで進めて", "ネットは使わなくていいから続けて", "記憶で書いて", "go on without the web"}) { n.wishes = {x}; check("or he says to go on without", !n.needs_web()); }
      n.wishes.clear(); n.lay("調べる\n書く"); check("a search that is possible is not talked about", !has(n.to_work(""), "refuses") && !has(n.to_check(""), "searched any more")); n.shut = 37; check("one that is not is", has(n.to_work(""), "about 37 minutes") && has(n.to_check(""), "searched any more"));
      n.searches.a.push_back("消費税"); check("and the report does not pass for a searched one", has(n.closing("1989年に始まりました。", {}), "ネットからは何も取れていません")); n.sources.a.push_back(Json::object({{"n", 1}})); check("unless something was found", !n.needs_web() && n.closing("1989年に始まりました。", {}).empty()); }
    check("nothing was run", has(w.closing("テストしました。すべて通りました。", {}), "実行されていません")); w.ran = true; check("it was run", w.closing("テストしました。すべて通りました。", {}).empty()); w.good = false; check("but not well", has(w.closing("実行して確認しました。", {}), "最後の実行"));
    check("no search", has(w.closing("ネットで調べた結果です。", {}), "ネットは調べていません") && w.closing("ネットは調べていません。", {}).empty()); w.searches.a.push_back("x"); check("a search", w.closing("ネットで調べた結果です。", {}).empty());
    check("files", has(w.closing("`a.py` と `b.csv` を作りました。", {"src/a.py"}), "b.csv") && !has(w.closing("`a.py` と `b.csv` を作りました。", {"src/a.py"}), "a.py") && w.closing("`list.sort()` を使う。", {}).empty());
    check("not what somebody else's program makes later", w.closing("1. `server.jar` をダウンロードする\n2. 初回起動後、`eula.txt` を直す", {}).empty() && has(w.closing("初回起動後に `eula.txt` を直す。\n`eula.txt` も作りました。", {}), "eula.txt"));

    { AgentWork u("a"); for (const char* f : {"a.py", "tmp_old.py", "b/tmp_x.csv"}) { Json m = Json::array(); m.a.push_back(f); u.log.a.push_back(Json::object({{"step", 1}, {"run", Json::object({{"tool", "write_file"}, {"made", m}})}})); }
      check("what was only for trying goes at the end", u.tidy({"a.py", "tmp_old.py", "b/tmp_x.csv", "tmp_his.txt"}) == std::vector<std::string>{"tmp_old.py", "b/tmp_x.csv"} && u.log.a.back().find("run")->find("gone")->a.size() == 2); }
    { AgentWork u("a を作って"); Json m = Json::array(); m.a.push_back("a.py"); u.log.a.push_back(Json::object({{"step", 1}, {"run", Json::object({{"tool", "write_file"}, {"path", "a.py"}, {"text", "x = 1"}, {"code", 0}, {"made", m}})}})); u.urged = true; check("never run", u.untried().size() == 1 && has(u.closing("作りました。", {"a.py"}), "一度も実行していません: a.py") && AgentWork::from(u.kept()).urged); }
    {
        AgentWork u("温度を両方向に変換して"); const auto did = [&](const char* tool, const char* path, const char* text, int code = 0) { Json m = Json::array(); if (*path) m.a.push_back(path); u.log.a.push_back(Json::object({{"step", 1}, {"run", Json::object({{"tool", tool}, {"path", path}, {"text", text}, {"code", code}, {"made", m}})}})); };
        { AgentWork t("テストを作って"); u = t; did("write_file", "test_a.py", "x"); did("run_command", "", "python3 test_a.py", 1); did("run_command", "", "python3 main.py 25"); u.ran = u.good = true; const char* all = "テストも成功しました。"; check("a test that failed", has(u.closing(all, {"test_a.py"}), "最後に実行したときエラーか時間切れで終わっています: test_a.py")); did("run_command", "", "cd /work && python3 -m unittest test_a.py"); check("until it runs well", u.closing(all, {"test_a.py"}).empty()); check("no fault", u.lacks("[ ] (なし)").empty());
          check("lines that ask for nothing", u.lacks("[ ] 名前: 一致している。テストの数とも矛盾しない。\n[ ] 不足は見当たらない。\n[ ] 使っていない import は、依頼の範囲外。\n[ ] CLI は要求していない。\n[ ] The import is unused, but that was not asked for.").empty()); check("and those that do", u.lacks("[ ] 名前: 一致していない\n[ ] 表: 合計が見当たらないので、足す\n[ ] The names do not match").size() == 3); }
        AgentWork v("a"); v.lay("[done] ab\n[open now] cd\n[later] ef"); check("marks of the plan", v.plan.size() == 3 && v.plan[1].text == "cd" && v.plan[2].text == "ef");
    }
    { const std::string a = "[ ] 引数がないときの表示: 今はエラーで止まるので、使い方を出す\n", b = "[x] 平均と中央値の両方を出すこと: stats.py の show にある\n"; check("a check that goes round has said enough", !x.enough(a + b) && x.enough(a + b + a) && !x.enough(a + b + a.substr(0, a.size() - 1)) && x.lacks(a + b + a).size() == 1);
      std::string l; for (int i = 1; i < 4; i++) l += "[ ] " + std::to_string(i) + ": ない\n"; check("and one that has found as much as a step can mend", !x.enough(l) && !x.enough(l + "[ ] 4: ない") && x.enough(l + "[ ] 4: ない\n") && !x.enough(l + b) && !x.enough(""));
      l = "[ ] 1: ない\n"; for (int i = 1; i < 5; i++) check("thoughts instead of lines", x.enough(l += "Wait, let me read the request again, number " + std::to_string(i) + ".\n") == (i > 3)); }
    check("more lines that ask for nothing", x.lacks("[ ] 依頼は直しなので、余計な変更は加えない。\n[ ] 数値の一致: 依頼との食い違いは確認できない。\n[ ] テスト: 求められていない").empty() && x.lacks("[ ] 動くことが確認できない").size() == 1);
    check("a doubt is no fault", x.lacks("[ ] items=[] は、load()で上書きされるため実害がない。報告として正確かを再確認すべき。\n[ ] テストが不十分かどうかを確認すべき。\n[ ] 番号の対応が利用者に伝わっているか不明瞭。\n[ ] 0で割る判定は、差の小ささで見るほうがより堅実。\n[ ] 指摘が不正確: items=[] は直後の load() で無害化されるため実害はゼロ。\n[ ] 説明として曖昧: どの入力でどう失敗するか1行で示す。").empty() && x.lacks("[] 実行テストが1本しかなく、確認結果は記録に残っていない。その出力を報告に書く。\n[ ] doneの修正が効いたことの証拠がない。\n[ ] 5件全部を数えるのか、分けて書くのかを明記する。\n[ ] 修正後のtodo.py全体が提示されていない。").empty() && x.lacks("[ ] 使い方: READMEに書かれていない。例を足す").size() == 1 && x.lacks("[ ] 報告の個数が実測と食い違う。全28個と書かれているが、結果は29個。29個に修正する。").empty() && AgentWork("売上の報告書を作って").lacks("[ ] 報告書の合計: 表と食い違う。12,300に直す").size() == 1 && x.lacks("[ ] 日付: 2024-1-5 を足すと、月の合計から消える。形を調べて断る\n[ ] 削除: 無い番号でも成功と出る").size() == 2);
    // What the real Qwen4 has written in the form with the verdict at the end, of right and of broken work
    check("a verdict at the end: all is right", x.lacks("- 命令: `python3 todo.py add 本` → できている\n- 命令: `python3 todo.py show` → 1 [ ] 牛乳 / 2 [ ] 本 となり、できている\n- 確かめること: 頼まれごと5「データをSQLiteに入れる」 → db関数で sqlite3.connect を実行している → できている\n- `python3 todo.py show`: 「1 [x] 牛乳」 -> OK\n- 確かめること: ./calc \"1/0\" → 0で割ることはできません → できている\n- 判定: できている").empty());
    check("and what is not", x.lacks("- 命令: `python3 todo.py done 1` → できている\n- 命令: `python3 todo.py show` → 1 [ ] 牛乳 / 2 [ ] 本 となり、done が効いていない: `done()` 内で `save(items)` を追加する\n- 頼まれたこと: 費目ごとの合計を出せること → できていない: 合計を出す関数がないため、足す\n- 0で割ったときのエラー: できていない: `bad = 2` を代入する\n- `./calc 1/0`: inf -> WRONG: say that nothing can be divided by 0").size() == 4);
    { AgentWork f("a"); f.searches.a.push_back("サーバーのIPを隠す方法(VPN、プロキシ) (hide server IP / IP 隠す)"); f.searches.a.push_back("ノート: 東京 (京都)"); std::string g = "サーバーのIPを隠す方法(VPN、プロキシ)"; std::vector<std::string> q{"hide server IP", "Hide  server ip", "IP 隠す"};
      check("a search with nothing new in it", !f.fresh(g, q) && q.empty()); q = {"hide server IP", "tcp proxy", "tcp  proxy", "a1", "b1", "c1", "d1"}; check("only what is new, and not too much of it", f.fresh(g, q) && q == std::vector<std::string>{"tcp proxy", "a1", "b1", "c1"} && g == "tcp proxy");
      q = {"IP server", "hide ip", "server IP list"}; check("nor the same words in another order or fewer of them", f.fresh(g, q) && q == std::vector<std::string>{"server IP list"});
      f.went(f.searches.a[0].s, false); g = "x"; q = {"hide server IP"}; check("one that the service refused may be made again", AgentWork::from(f.kept()).fresh(g, q) && q.size() == 1); f.went(f.searches.a[0].s, true); check("not once it was answered", !f.fresh(g, q));
      g = "京都"; q = {}; check("what the notes were asked is not what the web was asked", f.fresh(g, q)); g = "サーバーのIPを隠す方法(VPN、プロキシ)"; check("without queries the goal counts", !f.fresh(g, q)); }
    check("what is there and called so is no fault", x.lacks("- サーバーを立てる — `docker-compose.yml`(minecraft → cloudflared の2サービス)と `setup.sh`(login→tunnel作成→DNS→`up -d`)としてある。\n- IPを隠す — `ports:` なし、`setup.sh` の `tunnel create` → `route dns` で構成されている。\n- ノート検索 — 詳細は無い旨が報告されている。").empty());
    { AgentWork b("進めて"); b.before = "- 表を作って\n"; check("what was said before stands before the goal", has(b.to_plan(""), "- 表を作って\n\nGoal") && AgentWork::from(b.kept()).before == b.before && !has(AgentWork("a").to_plan(""), "Said in this conversation")); }
    check("crosses of other kinds", x.lacks("[✓] FizzBuzz: ある\n[✗] 「ぽん」にする: Fizzのまま\n[×] 表: ない\n❌ 図: ない\n✅ 色: ある").size() == 3 && x.lacks("[✓] a: b\n[✔] c: d").empty());
    { AgentWork t("FizzBuzzを作って"); t.wish("短く"); t.lay("書く\n動かす"); t.wish("Fizzは「ぽん」に"); check("what is said meanwhile is the next step", t.wishes.size() == 2 && t.plan.size() == 3 && t.open() == 0 && has(t.plan[1].text, "「ぽん」") && t.plan[1].state == "open" && has(t.to_work(""), "短く"));
      t.step_done("a"); t.step_done("b"); t.step_done("c"); t.wish("赤で"); check("and opens the work again", t.open() == 3 && t.plan.size() == 4); }
    { AgentWork t("FizzBuzzを作って"); t.lay("書く\n動かす\nまとめる"); t.wish("青で"); t.wish("いや、赤で"); check("orders are followed in the order in which they were given", t.plan.size() == 5 && has(t.plan[1].text, "青で") && has(t.plan[2].text, "赤で") && t.plan[3].text == "動かす"); t.lay("別のやり方で書く\n動かす");
      check("and are not lost with a new plan", t.plan.size() == 4 && t.open() == 0 && has(t.plan[2].text, "青で") && has(t.plan[3].text, "赤で") && t.plan[3].said); AgentWork y = AgentWork::from(t.kept()); check("nor with a new start", y.plan[3].said && !y.plan[1].said); }
    for (const char* g : {"私のパソコンのDドライブにある写真を、撮った日付ごとのフォルダに分けて整理して。", "デスクトップの書類を種類ごとに分けて", "Sort the photos on my drive by date", "自分のPCの写真フォルダを片付けて", "Cドライブの中を整理して", "デスクトップを片付けて", "D:\\photos を日付で分けて"}) check(g, AgentWork::of_his(g));
    for (const char* g : {"1から100までのFizzBuzzを出すプログラムを作って。", "パソコンの空き容量を調べるスクリプトを書いて", "日本の消費税の歴史をネットで調べて", "ノートパソコンのおすすめを3つ調べて表にして", "Write a script that sorts my photos", "写真の撮り方をまとめて", "パソコンの歴史をネットで調べて", "週末のドライブの計画を立てて", "Cドライブの空きを増やす方法をまとめて", "PCの部品を3つ比べて", "フォルダ構成の例を作って"}) check(g, !AgentWork::of_his(g));
    { AgentWork t("Dドライブの写真を整理して"); t.away = true; t.lay_away(); check("one step, and what is not here", t.plan.size() == 1 && t.open() == 0 && has(t.to_work(""), "no folder is open") && has(t.to_work(""), "failed:")); t.plan.clear(); t.lay("写真を見る\n分ける\nまとめる"); t.step_done("failed: 写真がここにない"); check("no step after what is not there", t.open() < 0 && t.nothing() && t.plan[2].state == "failed"); check("the report says so", has(t.closing("整理しました。", {}), "見ても変えてもいません"));
      AgentWork u("AとBを作って"); u.lay("Aを作る\nBを作る"); u.step_done("failed: x"); check("else the next one has its turn", u.open() == 1); }
    { AgentWork t("Dドライブの写真を整理して"); t.lay("写真を渡してもらう"); check("not over yet", !t.nothing()); t.step_done("failed: 写真がここにない。会話に添付する"); check("nothing came of it", t.nothing() && t.plan[0].state == "failed"); }
    w.wishes.push_back("赤字は赤で"); w.rounds = 7; w.guard = "read"; w.wait = "paused"; w.phase = AgentWork::WORK; w.same("k", "o"); AgentWork y = AgentWork::from(w.kept()); check("kept", y.kept() == w.kept() && y.open() == w.open() && y.rounds == 7 && y.wishes == w.wishes && has(y.to_work(""), "赤字は赤で") && y.same("k", "o") == 2);
    for (const char* s : {"", "{}", "{\"goal\":\"a\",\"phase\":\"x\"}"}) { bool no = false; try { AgentWork::from(s); } catch (const std::exception&) { no = true; } check("no work", no); }

    const auto dir = std::filesystem::temp_directory_path() / ("mk-agent-" + std::to_string(std::random_device()())); std::filesystem::create_directories(dir); places::data(utf8(dir));
    AgentRules r = AgentRules::kept(); check("as it is at first", r.show && r.pc && r.web && r.notes && !r.write && r.minutes == 30 && r.rounds == 40);
    AgentRules::change(Json::parse("{\"start\":\"go\",\"tools\":{\"web\":false,\"write\":true},\"minutes\":60}")); r = AgentRules::kept(); check("changed", !r.show && r.pc && !r.web && r.write && r.minutes == 60 && r.rounds == 40 && r.told().str("start") == "go" && !r.told().find("tools")->find("web")->b);
    for (const char* s : {"{\"minutes\":4}", "{\"rounds\":301}", "{\"start\":\"now\"}"}) { bool no = false; try { AgentRules::change(Json::parse(s)); } catch (const std::exception&) { no = true; } check("what cannot be", no); }
    std::filesystem::remove_all(dir); std::printf(bad ? "%d wrong\n" : "all passed\n", bad); return bad != 0;
}
