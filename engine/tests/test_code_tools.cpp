// The functions with which the model uses the small PC: what counts as a question about code, what a call becomes, what the model and the page are told of a run, and what is said behind a claim that is not true.
#include <algorithm>
#include <cstdio>
#include <stdexcept>

#include "code_tools.h"
#include "unicode.h"

using namespace mk;
static int bad = 0;
static void check(const std::string& what, bool ok) { if (!ok) bad++, std::printf("WRONG: %s\n", what.c_str()); }

int main() {
    for (const char* s : {"Pythonで素数を100個出すプログラムを書いて", "このコードのバグを直して", "リストを逆順にする関数を書いて", "Write a function that reverses a string.", "C言語でフィボナッチ数列を実装してください", "JavaScriptで配列の重複を消すコードがほしい", "```python\nprint(x)\n```\nエラーになる", "SQLで部署ごとの平均給与を出すクエリを書いて", "正規表現で郵便番号を取り出すものを作って", "二分探索のアルゴリズムをPythonで実装して、テストもして", "Can you fix this bug in my python script?", "数独を解くプログラムを作って", "一次関数のグラフの傾きを求めるPythonのコードを書いて"}) check(std::string("about code: ") + s, CodeTools::about(s));
    for (const char* s : {"東京の天気は？", "Pythonとは？", "Python", "おすすめのPythonの本", "昨日のテレビのプログラムを教えて", "コードギアスの感想を書いて", "猫の物語を書いて", "バーコードの仕組みを教えてください", "ギターのコードをEmから始めて作って", "Rustで電卓を書いて", "PythonとJavaScriptの違い", "Pythonの最新版を調べて教えてください", "二次関数の問題を作って", "Excelのマクロを作って", "メールの返事を書いて", "What is a function?", "この文章を直して", "テストの点が悪かった。どうすればいい？"}) check(std::string("not about code: ") + s, !CodeTools::about(s));

    check("a marked block", [] { const auto c = CodeTools::marked("まず試す。\n```python run\nprint(1)\n```"); return c.name == "run_code" && c.args.at("code") == "print(1)\n" && c.args.at("language") == "python"; }());
    check("a block that is not closed", CodeTools::marked("```python run\nprint(1)\n").name.empty()); check("a block that is not marked", CodeTools::marked("```python\nprint(1)\n```\n").name.empty()); check("a longer fence", CodeTools::marked("````c run\n```\n````").args["code"] == "```\n");

    std::string many; for (int i = 0; i < 3000; i++) many += "あ"; const std::string half = CodeTools::middle_cut(many, 100); check("cut in the middle", valid_utf8(half) && half.starts_with(many.substr(0, 150)) && half.ends_with(many.substr(0, 150)) && half.find("2900 letters") != half.npos); check("short enough", CodeTools::middle_cut("abc", 3) == "abc");

    std::vector<Workshop::File> work; Workshop::Outcome next; Workshop::Job got; std::vector<Json> page; bool yes = true; int asked = 0;
    const auto put = [&](const Workshop::File& f) { std::erase_if(work, [&](auto& x) { return x.path == f.path; }); work.push_back(f); };
    const CodeTools::Host host{[&](const Workshop::Job& j, const Workshop::Live& live) { got = j; live(false, "\xE3\x81"); live(false, "\x82"); live(true, next.err); return next; }, [&] { return work; },
        [&](auto& made, auto& gone) { for (auto& f : made) { if (f.path.find("..") != f.path.npos) throw std::runtime_error("bad path"); put(f); } for (auto& g : gone) std::erase_if(work, [&](auto& x) { return x.path == g; }); },
        [&](const Workshop::Outcome& r) { std::vector<std::string> left; for (auto& f : r.made) if (f.path.find(':') != f.path.npos) left.push_back(f.path); else put(f); for (auto& g : r.gone) std::erase_if(work, [&](auto& x) { return x.path == g; }); return left; },
        [&](const Json&) { asked++; return yes; }, [&](const Json& j) { page.push_back(j); }, true};
    const auto call = [](const char* name, std::map<std::string, std::string> args) { ChatFormat::Call c; c.name = name; c.args = std::move(args); return c; };
    {
        CodeTools t(host); Json done; next = {}; next.code = 1; next.err = "NameError: x"; next.seconds = .25;
        std::string s = t.call(call("run_code", {{"language", "Python"}, {"input", "-"}, {"code", "```python\nprint(x)\n```"}}), done);
        check("the job", got.command == "python3 run.py" && got.files.size() == 1 && got.files[0].data == "print(x)\n" && got.input.empty() && got.far);
        check("an error is told", s.find("exit code 1") != s.npos && s.find("NameError: x") != s.npos && s.find("mend") != s.npos && done.num("code") == 1 && done.str("err") == "NameError: x" && done.str("text") == "print(x)\n");
        check("the page", page.size() == 4 && page[0].str("type") == "run" && page[1].str("delta") == "あ" && page[2].find("error")->b && page[3].str("type") == "outcome" && page[3].num("code") == 1);
        check("a claim after an error", !t.closing("実行して確認しました。", true).empty() && t.closing("まだ動きません。", true).empty());
        next = {}; next.code = 0; next.out = "3\n"; next.made = {{"run.py", "print(3)\n"}, {"a.txt", "1"}}; s = t.call(call("run_code", {{"language", "python"}, {"input", "5"}, {"code", "def f(a):\n    return a\nx = 3\nprint(f(x))  \n"}}), done);
        check("it ran", s.find("exit code 0") != s.npos && s.find("Output:\n3") != s.npos && s.find("a.txt (1 byte)") != s.npos && got.input == "5\n"); check("only new files are kept", work.size() == 1 && work[0].path == "a.txt");
        check("the code that ran", t.closing("実行して確認しました。\n```python\ndef f(a):\n  return a\nx = 3\n```\n", true).empty()); check("another code", !t.closing("```python\ndef f(a):\n  return a + 1\nx = 3\n```\n", true).empty());
        {
            const auto were = work; const auto fence = [](const std::string& code) { return "```python\n" + code + "```\n"; }; const auto ran = [&](const Json& l, size_t i) { return i < l.a.size() ? l.a[i].str("text") : std::string("nothing"); };
            const std::string f = "def twice(x):\n    y = x * 2\n    return y\n", shows = "print(twice(1))\nprint(twice(2))\nprint(twice(3))\n"; std::vector<std::string> codes; bool alone = false;
            CodeTools::Host h = host; h.run = [&](const Workshop::Job& j, const Workshop::Live&) {  // knows what is defined
                const std::string code = j.files.back().data; codes.push_back(code); Workshop::Outcome r; r.code = 0; const bool has = code.find("def twice") != code.npos;
                if ((alone && has) || (!has && code.find("twice(") != code.npos)) r.code = 1, r.err = "NameError: name 'twice' is not defined"; if (code.find("thrice") != code.npos) r.code = 1, r.err = "x\nNameError: name 'thrice' is not defined"; return r; };
            const auto begun = [&] { work.clear(); codes.clear(); CodeTools u(h); Json d; u.call(call("run_code", {{"language", "python"}, {"input", "-"}, {"code", f + "print(twice(4))\n"}}), d); return u; };
            { CodeTools u = begun(); Json l = Json::array(); check("calls behind the function", u.closing("関数:\n" + fence(f) + "使い方:\n" + fence(shows), true, &l).empty() && ran(l, 0) == f + "\n" + shows); check("the program is kept", work.size() == 1 && work[0].path == "twice.py" && work[0].data == f); }
            { CodeTools u = begun(); Json l = Json::array(); check("calls, the function stands above", u.closing(fence(shows), true, &l, fence(f)).empty() && codes.size() == 2 && work.size() == 1); }
            { CodeTools u = begun(); alone = true; Json l = Json::array(); check("only the name of a block before is missing", u.closing(fence(f) + fence(shows), true, &l).empty()); alone = false; }
            { CodeTools u = begun(); Json l = Json::array(); check("what is really wrong", u.closing(fence(f) + fence("a = 1\nb = 2\nprint(thrice(a))\n"), true, &l).find("NameError: name 'thrice'") != s.npos && work.empty()); }
            { CodeTools u = begun(); Json l = Json::array(); check("calls without the function", u.closing(fence(shows), true, &l).find("NameError: name 'twice'") != s.npos); }
            { CodeTools u = begun(); work.push_back({"calc.py", "x"}); Json l = Json::array(); check("the name from the answer, nothing is replaced", u.closing("`calc.py` です。\n" + fence(f), true, &l).empty() && work.size() == 2 && work[1].path == "calc2.py" && work[0].data == "x"); u.closing(fence(f), true, &l); check("once", work.size() == 2); }
            { CodeTools u = begun(); Json d, l = Json::array(); u.call(call("write_file", {{"path", "a.py"}, {"text", f}}), d); u.closing(fence(f + "\n\nprint(1)\nprint(2)\n"), true, &l); check("its own file is enough", work.size() == 1); }
            { CodeTools u(h); Json d; u.call(call("run_code", {{"language", ""}, {"input", "-"}, {"code", f + "print(twice(4))\n"}}), d); check("a call without its language", d.num("code", -1) == 0 && d.str("language") == "python"); check("and one that cannot be guessed", u.call(call("run_code", {{"language", ""}, {"input", "-"}, {"code", "abc"}}), d).find("language is missing") != s.npos); }
            { CodeTools u(h); Json d; const auto run = [&] { return u.call(call("run_code", {{"language", "python"}, {"input", "-"}, {"code", f + "print(twice(4))\n"}}), d); }; check("the code is to be written", run().find("with the code just as it ran") != s.npos); u.saw("こうします。\n" + fence(f)); check("the code is there already", run().find("a second time") != s.npos); u.saw(fence("def twice(x):\n    y = x + 2\n    return y\n")); check("but not as it ran", run().find("with the code just as it ran") != s.npos); }
            {   // an answer that says it was tested, though nothing was run
                h.run = [&](const Workshop::Job& j, const Workshop::Live&) { codes.push_back(j.files.back().data); Workshop::Outcome r; r.code = alone ? 1 : 0; r.out = "2\n4\n"; if (alone) r.err = "SyntaxError: x"; return r; };
                const auto says = [&](const std::string& answer, bool ja = true) { work.clear(); codes.clear(); CodeTools u(h); Json l = Json::array(); const std::string r = u.closing(answer, ja, &l); return std::pair(r, l); }; const std::string code = fence(f + "print(twice(1))\nprint(twice(2))\n");
                auto [same, l] = says("テストしました。\n" + code + "結果:\n2\n4\n"); check("a claim without a run: it is run now", codes.size() == 1 && l.a.size() == 2 && l.a[0].str("tool") == "run_code" && work.size() == 1 && same.find("上に書かれたとおり") != s.npos);
                check("what really came out", says("テストしました。\n" + code + "結果:\n1\n3\n").first.find("```\n2\n4\n```") != s.npos && says("I tested it.\n" + code, false).first.find("really printed") != s.npos);
                alone = true; check("and that it fails", says("テストしました。\n" + code).first.find("エラーで終わります: `SyntaxError: x`") != s.npos); alone = false; check("no claim, no run", says(code).first.empty() && codes.empty()); check("nothing to run", says("テストしました。").first.find("実行されていません") != s.npos && codes.empty());
                { const auto was = h.run; h.run = [&](const Workshop::Job& j, const Workshop::Live&) { Workshop::Outcome r; r.code = 1; r.err = "NameError: name 'g' is not defined"; return r; }; check("a name that a block before defines: it is told, too", !says("テストしました。\n" + fence("def g(x):\n    y = x\n    return y\n") + fence("print(g(1))\nprint(g(2))\nprint(g(3))\n")).first.empty()); h.run = was; }
                h.asks = true; check("not without being asked", says("テストしました。\n" + code).first.find("実行されていません") != s.npos && codes.empty()); h.asks = false;
                h.run = [&](const Workshop::Job&, const Workshop::Live&) { Workshop::Outcome r; r.code = -1; r.why = "x"; return r; }; check("a PC that does not start", says("テストしました。\n" + code).first.find("実行されていません") != s.npos);
            }
            work = were; page.clear(); asked = 2;
        }
        check("a command is no program", t.closing("```bash\npip install a\ncd b\nls\n```\n", true).empty());
        next.made.clear(); for (int i = 0; i < 3; i++) s = t.call(call("run_command", {{"command", "ls"}}), done);
        check("the last one", t.over() && s.find("last run") != s.npos && got.files.size() == 1); s = t.call(call("run_command", {{"command", "ls"}}), done); check("no sixth", s.find("NOT run") != s.npos && done.num("code") == -1 && asked == 5);
    }
    {
        CodeTools t(host); Json done; std::string s = t.call(call("write_file", {{"path", "src/a.py"}, {"text", "x = 1"}}), done); check("written", s.starts_with("Written") && work.back().data == "x = 1\n" && done.find("made")->a.size() == 1);
        s = t.call(call("read_file", {{"path", "/work/src/a.py"}}), done); check("read", s.find("x = 1") != s.npos && done.str("out") == "x = 1\n"); s = t.call(call("read_file", {{"path", "b"}}), done); { work.push_back({"long.txt", std::string(20000, 'x') + "end"}); s = t.call(call("read_file", {{"path", "long.txt"}}), done); check("the first part", s.find("part 1 of 2") != s.npos && s.find("long.txt#2") != s.npos && s.find("end") == s.npos); s = t.call(call("read_file", {{"path", "long.txt#2"}}), done); check("the second", s.ends_with("xend")); s = t.call(call("read_file", {{"path", "b"}}), done); work.pop_back(); }
        check("no such file", s.find("There is no file b") != s.npos && s.find("a.txt") != s.npos);
        s = t.call(call("write_file", {{"path", "../a"}, {"text", "x"}}), done); check("a bad path", s == "bad path" && done.num("code") == -1); check("nothing ran", !t.ran() && !t.closing("テストしました。すべて通りました。", true).empty() && !t.closing("I ran it and it works.", false).empty());
        work.push_back({"run.py", "his own"}); next = {}; next.code = 0; t.call(call("run_code", {{"language", "py"}, {"input", "-"}, {"code", "1"}}), done); check("a file of the user's stays", got.command == "python3 run2.py" && got.files.back().path == "run2.py");
        s = t.call(call("run_code", {{"language", "java"}, {"input", "-"}, {"code", "1"}}), done); check("a language that is not there", s.find("NOT run") != s.npos && s.find("java") != s.npos);
        yes = false; s = t.call(call("run_code", {{"language", "c"}, {"input", "-"}, {"code", "int main(){}"}}), done); check("not allowed", s.find("did not allow") != s.npos && t.over()); yes = true;
    }
    next = {}; next.why = "仮想PCを起動できません。"; check("why it did not run", CodeTools::told(next).find(next.why) != std::string::npos); next.stopped = true; check("stopped", CodeTools::told(next).find("stopped by the user") != std::string::npos);
    next = {}; next.code = 124; next.late = true; next.out = "\xFF\xE3"; check("too long, and bytes that are no letters", valid_utf8(CodeTools::told(next)) && CodeTools::told(next).find("did not end") != std::string::npos);
    for (const char* s : {"実行して確認しました。", "このコードは実行済みです。", "テストはすべて通りました。", "正しく動作することを確認しました。", "実行結果:", "I tested it with three inputs.", "All tests pass."}) check(std::string("claims: ") + s, CodeTools::claims_run(s));
    for (const char* s : {"実行してください。", "次のコマンドで実行します。", "このコードは実行していません。", "実行結果の例:", "I have not run this.", "Run it with python3 a.py.", "```\n実行しました\n```", "動作確認はしていません。"}) check(std::string("claims nothing: ") + s, !CodeTools::claims_run(s));
    {
        CodeTools t(host); Json done; work.clear(); next = {}; next.code = 0; next.made = {{"a.txt", "1"}, {"b:c", "2"}}; const std::string s = t.call(call("run_code", {{"language", "python"}, {"input", "-"}, {"code", "x"}}), done);
        check("what can be kept is kept, and the rest is told", work.size() == 1 && work[0].path == "a.txt" && s.find("Not kept") != s.npos && s.find("b:c") != s.npos && done.find("made")->a.size() == 1);
        next.made.clear(); next.code = 1; check("a program that wants arguments", t.call(call("run_code", {{"language", "python"}, {"input", "-"}, {"code", "import sys\nprint(sys.argv[1])"}}), done).find("run_command") != s.npos);
    }
    {
        CodeTools t(host); Json done; const auto run = [&](const char* c) { return t.call(call("run_command", {{"command", c}}), done); }; work.clear();
        next = {}; next.code = 127; next.err = "/bin/sh: line 0: gcc: not found\n"; for (int i = 0; i < 3; i++) run("gcc a.c"); next.code = 2; next.err = "cat: b: No such file\n"; run("cat b"); check("three slips do not count", !t.over());
        next = {}; next.code = 0; next.made = {{"sort", "\x7f" "ELF.."}, {"a.o", "x"}, {"__pycache__/a.pyc", "x"}, {"out.txt", "1"}}; std::string s = run("make"); check("what was built is not kept", work.size() == 1 && work[0].path == "out.txt" && s.find("this answer only: sort, a.o") != s.npos && done.find("made")->a.size() == 1);
        next = {}; next.code = 0; next.gone = {"a.o"}; run("./sort"); check("but it is there for the next run", got.files.size() == 4); run("ls"); check("until it is deleted", got.files.size() == 3 && !t.over());
        next = {}; next.code = 1; next.out = "case 1 ok\n"; s = run("sh test.sh"); check("a last run that fails", t.over() && s.find("NOT tried") != s.npos && s.find("last run") != s.npos); check("and a claim after it", t.closing("すべてテストしました。", true).find("終わりまで動いていません") != s.npos);
    }
    {
        const auto wrote = [](const char* path, const char* text) { Json m = Json::array(); m.a.push_back(path); return Json::object({{"tool", "write_file"}, {"path", path}, {"text", text}, {"code", 0}, {"made", m}}); }; const auto ran = [](const char* c, int code = 0) { return Json::object({{"tool", "run_command"}, {"text", c}, {"code", code}}); };
        const Json temp = wrote("temp.py", "def f(): pass"), main = wrote("main.py", "from temp import f"), test = wrote("test_temp.py", "import subprocess"), note = wrote("a.md", "x"); using L = std::vector<std::string>;
        check("written, not run", CodeTools::untried({temp, main, test, note}) == L{"temp.py", "main.py", "test_temp.py"}); check("what it brings along ran, too", CodeTools::untried({temp, main, test, ran("python3 main.py 3")}) == L{"test_temp.py"});
        check("tests run all", CodeTools::untried({temp, main, test, ran("python3 -m pytest -q", 1)}).empty()); check("not found is not run", CodeTools::untried({temp, ran("pyhton temp.py", 127)}).size() == 1); check("changed since", CodeTools::untried({temp, ran("python3 temp.py"), temp}).size() == 1);
        const auto code = [](const char* c, int end = 0) { return Json::object({{"tool", "run_code"}, {"text", c}, {"code", end}}); }; const Json sum = wrote("sum.py", "# adds\ndef add(a, b):\n    return a + b\n");
        check("the same code ran before it was a file, or after", CodeTools::untried({code("def add(a, b):\n    return a + b\nprint(add(1, 2))\n"), sum}).empty() && CodeTools::untried({sum, code("def add(a, b):\n  return a + b\nprint(add(1, 2))")}).empty());
        check("other code is none of it", CodeTools::untried({code("def add(a, b):\n    return a - b\n"), sum}).size() == 1 && CodeTools::untried({code("def add(a, b):\n    return a + b\n", 127), sum}).size() == 1);
        Workshop::State s; const std::string bare = CodeTools::use(true, s); check("what the PC has", bare.find("%p") == bare.npos && bare.find("QuickJS") != bare.npos && bare.find("settings of the virtual PC: numpy, matplotlib, scipy, sympy, pandas, openpyxl, Pillow, requests, beautifulsoup4, lxml, C++, Node.js, git") != bare.npos);
        { Workshop::State t; check("nothing of his but the files", CodeTools::has(t).find("Nothing else of their PC") != std::string::npos); t.rules.folder = WorkshopRules::Read; t.rules.at = "/home/me/Bilder"; const std::string l = CodeTools::has(t); check("his folder", l.find("the folder Bilder, which lies here as /folder and can only be read") != l.npos && CodeTools::has(t, true).find("Bilder") == l.npos); t.rules.folder = WorkshopRules::Write; check("and to be changed", CodeTools::use(true, t).find("can be changed there") != l.npos); }
        for (const char* id : {"cpp", "node", "science", "data", "git"}) s.parts.push_back({id, "", "", 0, true}); const std::string full = CodeTools::use(false, s); check("and with all additions", full.find("QuickJS") == full.npos && full.find("g++") != full.npos && full.find("Only if") == full.npos && full.find("by hand") == full.npos);
    }
    {
        work = {{"a.csv", "日付,店\n4/1,東\n4/2,西\n4/3,南\n"}, {"b.txt", "secret"}, {"c.json", "{}"}}; CodeTools t(host); Json done; check("tables show how they begin", t.there() == "In /work there are now: a.csv (35 bytes), b.txt (6 bytes), c.json (2 bytes).\na.csv begins:\n日付,店\n4/1,東\n4/2,西\nc.json begins:\n{}");
        next = {}; next.code = 1; next.err = "ModuleNotFoundError: No module named 'svg'\n"; check("a module that is not there", t.call(call("run_code", {{"language", "python"}, {"input", "-"}, {"code", "import svg"}}), done).find("There is no svg in this PC, and it cannot be installed") != std::string::npos);
        next.err = "ModuleNotFoundError: No module named 'pandas.io'\n"; check("one that the user can add", t.call(call("run_code", {{"language", "python"}, {"input", "-"}, {"code", "import pandas.io"}}), done).find("「表とデータ」; say that") != std::string::npos);
    }
    {
        { CodeTools::Host n = host; bool read = false; n.net = true; n.apart = [&] { return read; }; CodeTools v(n); Json w; next = {}; next.code = 1; next.err = "<urlopen error [Errno -3] Temporary failure in name resolution>"; const auto s = [&] { return v.call(call("run_command", {{"command", "python3 a.py"}}), w); }; check("a network that fails", s().find("notes were read") == std::string::npos); read = true; check("one that is shut because of the notes", s().find("notes were read") != std::string::npos); }
        CodeTools::Host h = host; h.allowed = [](const Json&) { return std::optional<bool>(); }; CodeTools t(h); Json done; got = {}; check("nobody answers", t.call(call("run_command", {{"command", "ls"}}), done).find("nobody answered") != std::string::npos && got.command.empty() && t.over());
        h = host; h.built = true; work.clear(); next = {}; next.code = 0; next.made = {{"sort", "\x7f" "ELF.."}}; CodeTools u(h); u.call(call("run_command", {{"command", "make"}}), done); check("a program that was asked for as such is kept", work.size() == 1);
    }
    {
        const auto files = [](const std::string& in, int n) { std::vector<Workshop::File> r; for (int i = 0; i < n; i++) r.push_back({in + "f" + std::to_string(i) + ".txt", "x"}); return r; }; Json done; work.clear();
        CodeTools t(host); next = {}; next.code = 0; next.made = files("out/", 1000); std::string s = t.call(call("run_command", {{"command", "a"}}), done); check("a thousand files are not kept", work.empty() && s.size() < 600 && s.find("1000 files") != s.npos && done.dump().size() < 1000);
        next.made = files("env/lib/", 700); next.made.push_back({"env/pyvenv.cfg", "x"}); for (const char* p : {"node_modules/a/b.js", ".git/HEAD", "x/.pytest_cache/c", "a-1.0.dist-info/METADATA", "dist/index.html", "main.py"}) next.made.push_back({p, "x"});
        s = t.call(call("run_command", {{"command", "a"}}), done); check("nor what tools make for themselves", work.size() == 2 && work[0].path == "dist/index.html" && work[1].path == "main.py" && s.size() < 600);
        next.made = files("p/", 150); s = t.call(call("run_command", {{"command", "a"}}), done); check("twenty names at most", work.size() == 152 && s.find("and 130 more") != s.npos && t.there().find("and 132 more") != std::string::npos);
        CodeTools::Host h = host; h.many = true; CodeTools u(h); work.clear(); next.made = files("", 500); u.call(call("run_command", {{"command", "a"}}), done); check("but if he asked for them", work.size() == 500 && done.find("made")->a.size() == 200);
        next = {}; next.code = 1; next.err = "error: externally-managed-environment"; check("nothing can be installed", u.call(call("run_command", {{"command", "pip install a"}}), done).find("Nothing can be installed") != std::string::npos); work.clear();
    }
    { CodeTools t(host); Json done; work.clear(); t.call(call("write_file", {{"path", "a.py"}, {"text", "a.py:\nprint(1)"}}), done); check("the name above a file is not in it", work.size() == 1 && work[0].data == "print(1)\n"); work.clear(); }
    {   // a part of a file
        CodeTools t(host); Json done; std::string s; const std::string first = "def f(x):\n    if x:\n        return 1\n    return 2\n\nprint(f(0))\nprint(f(0))\n"; const auto anew = [&] { work = {{"a.py", first}, {"b.bin", std::string("\0x", 2)}}; }; anew();
        const auto change = [&](const char* old, const char* put, const char* path = "a.py") { s = t.call(call("edit_file", {{"path", path}, {"old", old}, {"new", put}}), done); }; const auto text = [&] { return work.back().path == "a.py" ? work.back().data : work[0].data; };
        change("        return 1\n", "        return 3\n", "/work/a.py"); check("a part is changed", s == "Changed: a.py, from line 3 on. It was not run since." && text() == "def f(x):\n    if x:\n        return 3\n    return 2\n\nprint(f(0))\nprint(f(0))\n" && done.str("tool") == "write_file" && done.str("path") == "a.py" && done.str("text") == text() && done.str("old") == "        return 1\n" && done.str("new") == "        return 3\n" && done.find("made")->a.size() == 1); anew();
        change("    return 2\n", "    return 4"); check("whole lines stay whole", text().find("    return 4\n\nprint") != s.npos); anew(); change("    return 2", "    return 4\n"); check("and no empty line comes of it", text().find("    return 4\n\nprint") != s.npos); anew();
        change("    return 2", ""); check("a line is taken out with its end", text().find("return 1\n\nprint") != s.npos); anew(); change("if x:\n    return 1\nreturn 2\n", "if not x:\n    return 1\n\nreturn 5\n"); check("a wrong indentation", text().find("    if not x:\n        return 1\n\n    return 5\n\nprint") != s.npos); anew();
        change("    if x:  \n        return 1", "    if x > 1:\n        return 1"); check("blanks at the ends of lines", text().find("    if x > 1:\n        return 1\n    return 2") != s.npos); anew();
        change("print(f(0))", "print(1)"); check("it stands there twice", s.find("2 times, at the lines 6, 7") != s.npos && text() == first && done.num("code") == -1); change("    if x:\n        return 7\n", "a"); check("not like that: how it is", s.find("From line 2 on there is:\n    if x:\n        return 1\n") != s.npos && text() == first);
        change("nothing like it", "a"); check("not there at all", s.find("read_file") != s.npos && text() == first); change(" ", "a"); check("nothing to look for", s.find("old is empty") != s.npos); change("print", "print"); check("no change", s.find("the same") != s.npos); change("x", "y", "c.py"); check("no such file to change", s.find("There is no file c.py") != s.npos); change("x", "y", "b.bin"); check("no text", s.find("no text") != s.npos && work.size() == 2);
        got = {}; next = {}; next.code = 0; t = CodeTools(host); change("it's", "\"b\"\n", "/folder/x.txt"); check("in the folder of the user", got.command.find(R"(path, old, new = ["/folder/x.txt","it's","\"b\"\n"])") != s.npos && CodeTools::needs_pc(call("edit_file", {{"path", "/folder/a"}})));
        const auto said = [&](const char* language, const char* code) { CodeTools u(host); u.call(call("run_code", {{"language", language}, {"input", "-"}, {"code", code}}), done); return done.str("language"); };
        check("a language that is not that of the code", said("c", "import os\nc = 1\n#include <stdio.h>\n") == "python" && said("c", "\n# with a compiler\nimport os, sys\n") == "python" && said("python", "#include <stdio.h>\nint main() {}\n") == "c" && said("cpp", "#include <stdio.h>\nint main() {}\n") == "cpp" && said("js", "import a from 'a';\n") == "js" && said("sh", "echo import x\n") == "sh" && said("python", "x = '#include <a>'\n") == "python"); work.clear();
    }
    check("it says that it tried", CodeTools::claims_run("作って試した結果から先に言うと、16日です。") && CodeTools::claims_run("動かしてみました。") && !CodeTools::claims_run("動かしてみてください。") && !CodeTools::claims_run("まだ試していません。"));
    check("a question about files", CodeTools::of_files("フォルダの中にある a.csv を見せて") && CodeTools::of_files("What is in notes.txt?") && !CodeTools::of_files("今日の天気は？") && !CodeTools::of_files("e.g. this"));
    { CodeTools t(host); Json done; work.clear(); got = {}; next = {}; next.code = 0; t.call(call("write_file", {{"path", "/folder/x/it's.txt"}, {"text", "a"}}), done); check("a file for the folder of the user", got.command == "mkdir -p '/folder/x' && cat > '/folder/x/it'\\''s.txt' << 'END_OF_FILE'\na\nEND_OF_FILE" && done.str("tool") == "run_command"); t.call(call("read_file", {{"path", "/folder/a.csv"}}), done); check("and from it", got.command == "cat '/folder/a.csv'"); check("what needs the PC", CodeTools::needs_pc(call("read_file", {{"path", " /folder/a"}})) && CodeTools::needs_pc(call("run_command", {{"command", "ls"}})) && !CodeTools::needs_pc(call("write_file", {{"path", "folder/a"}, {"text", "x"}}))); }
    std::printf(bad ? "%d wrong\n" : "all passed\n", bad); return bad != 0;
}
