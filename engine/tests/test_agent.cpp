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

    check("the same again", x.same("ls", "a (0.1 s)") == 1 && x.same("ls", "b") == 1 && x.same("ls", "a (0.3 s)") == 2); x.step_done(""); check("a new step", x.same("ls", "a (0.1 s)") == 1);
    check("what a check says", x.lacks("OK").empty() && x.lacks("OK. All of it is there.").empty() && x.lacks("- なし").empty() && x.lacks("気になる点:\n- 合計の行がない -> 足す\n- 日付が違う → 直す\n- よくできている").size() == 2 && x.lacks("[x] 摂氏から華氏 -> temp.py\n- [x] テスト: test.py\n[ ] 華氏から摂氏: 関数がない\n- [ ] 表: ない").size() == 2 && x.lacks("[ ] 華氏から摂氏: 関数がない")[0] == "華氏から摂氏: 関数がない");
    for (int i = 0; i < 6; i++) x.now.a.push_back(Json::object({{"result", std::string(3000, 'x')}})); check("older results are cut", AgentWork::shorter(x.now, 0).size() < 600 && AgentWork::shorter(x.now, 5).size() == 3000);

    check("asks for the web", AgentWork::of_web("RISC-Vとは何かをネットで調べて") && AgentWork::of_web("look it up on the web") && !AgentWork::of_web("ネットワーク図を作って") && !AgentWork::of_web("make a web page"));
    check("nothing was run", has(w.closing("テストしました。すべて通りました。", {}), "実行されていません")); w.ran = true; check("it was run", w.closing("テストしました。すべて通りました。", {}).empty()); w.good = false; check("but not well", has(w.closing("実行して確認しました。", {}), "最後の実行"));
    check("no search", has(w.closing("ネットで調べた結果です。", {}), "ネットは調べていません") && w.closing("ネットは調べていません。", {}).empty()); w.searches.a.push_back("x"); check("a search", w.closing("ネットで調べた結果です。", {}).empty());
    check("files", has(w.closing("`a.py` と `b.csv` を作りました。", {"src/a.py"}), "b.csv") && !has(w.closing("`a.py` と `b.csv` を作りました。", {"src/a.py"}), "a.py") && w.closing("`list.sort()` を使う。", {}).empty());

    { AgentWork u("a を作って"); Json m = Json::array(); m.a.push_back("a.py"); u.log.a.push_back(Json::object({{"step", 1}, {"run", Json::object({{"tool", "write_file"}, {"path", "a.py"}, {"text", "x = 1"}, {"code", 0}, {"made", m}})}})); u.urged = true; check("never run", u.untried().size() == 1 && has(u.closing("作りました。", {"a.py"}), "一度も実行していません: a.py") && AgentWork::from(u.kept()).urged); }
    {
        AgentWork u("温度を両方向に変換して"); const auto did = [&](const char* tool, const char* path, const char* text, int code = 0) { Json m = Json::array(); if (*path) m.a.push_back(path); u.log.a.push_back(Json::object({{"step", 1}, {"run", Json::object({{"tool", tool}, {"path", path}, {"text", text}, {"code", code}, {"made", m}})}})); };
        const std::vector<std::string> files = {"temp.py", "memo.md"}; did("write_file", "temp.py", "x = 1"); u.judge("[x] 摂氏から華氏: temp.py\n[ ] 華氏から摂氏: 関数がない\n- [x] メモ: memo.md\n[x] 表: 良い", files);
        check("each demand", u.demands.size() == 4 && u.demands[0].state == "unshown" && u.demands[1].state == "unmet" && u.demands[1].by == "関数がない" && u.demands[2].state == "met" && u.demands[3].state == "unshown"); check("the table", has(u.table(), "✗ 華氏から摂氏: 関数がない") && has(u.table(), "✓ メモ: memo.md") && has(u.table(), "？ 表"));
        did("run_command", "", "python3 temp.py"); check("the table is old", u.table().empty()); did("run_command", "", "python3 temp.py", 1); u.judge("[x] a: run 1\n[x] b: run 2\n[x] c: run 9\n[x] d: temp.py", files); check("runs", u.demands[0].state == "met" && u.demands[1].state == "unshown" && u.demands[2].state == "unshown" && u.demands[3].state == "unshown" && has(u.runs(), "run 2: exit code 1"));
        check("kept with it", AgentWork::from(u.kept()).table() == u.table()); did("write_file", "temp.py", "x = 2"); u.judge("[x] a: run 1", files); check("changed since the run", u.demands[0].state == "unshown"); u.judge("[x] a: memo.md", files); u.judge("[x] put it into memo.md\n[x] memo.md\n[x] run 1", files); check("its own words show nothing", u.demands.size() == 1 && u.demands[0].state == "unshown"); u.judge("[x] a: memo.md", files); check("nothing to tell of one", u.table().empty());
        { AgentWork t("テストを作って"); u = t; did("write_file", "test_a.py", "x"); did("run_command", "", "python3 test_a.py", 1); did("run_command", "", "python3 main.py 25"); u.ran = u.good = true; const char* all = "テストも成功しました。"; check("a test that failed", has(u.closing(all, {"test_a.py"}), "最後に実行したときエラーか時間切れで終わっています: test_a.py")); u.judge("[x] a: test_a.py", {"test_a.py"}); check("shows nothing", u.demands[0].state == "unshown"); did("run_command", "", "cd /work && python3 -m unittest test_a.py"); check("until it runs well", u.closing(all, {"test_a.py"}).empty()); check("no fault", u.lacks("[ ] (なし)").empty()); }
        AgentWork v("a"); v.lay("[done] ab\n[open now] cd\n[later] ef"); check("marks of the plan", v.plan.size() == 3 && v.plan[1].text == "cd" && v.plan[2].text == "ef");
    }
    w.wishes.push_back("赤字は赤で"); w.rounds = 7; w.guard = "read"; w.wait = "paused"; w.phase = AgentWork::WORK; w.same("k", "o"); AgentWork y = AgentWork::from(w.kept()); check("kept", y.kept() == w.kept() && y.open() == w.open() && y.rounds == 7 && y.wishes == w.wishes && has(y.to_work(""), "赤字は赤で") && y.same("k", "o") == 2);
    for (const char* s : {"", "{}", "{\"goal\":\"a\",\"phase\":\"x\"}"}) { bool no = false; try { AgentWork::from(s); } catch (const std::exception&) { no = true; } check("no work", no); }

    const auto dir = std::filesystem::temp_directory_path() / ("mk-agent-" + std::to_string(std::random_device()())); std::filesystem::create_directories(dir); places::data(utf8(dir));
    AgentRules r = AgentRules::kept(); check("as it is at first", r.show && r.pc && r.web && r.notes && !r.write && r.minutes == 30 && r.rounds == 40);
    AgentRules::change(Json::parse("{\"start\":\"go\",\"tools\":{\"web\":false,\"write\":true},\"minutes\":60}")); r = AgentRules::kept(); check("changed", !r.show && r.pc && !r.web && r.write && r.minutes == 60 && r.rounds == 40 && r.told().str("start") == "go" && !r.told().find("tools")->find("web")->b);
    for (const char* s : {"{\"minutes\":4}", "{\"rounds\":301}", "{\"start\":\"now\"}"}) { bool no = false; try { AgentRules::change(Json::parse(s)); } catch (const std::exception&) { no = true; } check("what cannot be", no); }
    std::filesystem::remove_all(dir); std::printf(bad ? "%d wrong\n" : "all passed\n", bad); return bad != 0;
}
