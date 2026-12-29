// The files that a conversation has in the small PC: which names they can have, how much there may be, and that nothing of a change is lost, half done or left behind.
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <random>
#include <thread>

#include "pc_runs.h"
#include "work_files.h"

using namespace mk;
namespace fs = std::filesystem;
static int bad = 0;
static void check(bool ok, const char* what, const std::string& is = "") { std::printf("%s %s%s\n", ok ? "ok  " : "FAIL", what, ok || is.empty() ? "" : (": " + is).c_str()); bad += !ok; }
template <class F> static std::string why(F&& f) { try { f(); return ""; } catch (const std::exception& e) { return e.what(); } }

int main() {
    const std::string d = utf8(fs::temp_directory_path() / fs_path("mk-work-会話-" + std::to_string(std::random_device{}()))); fs::create_directories(fs_path(d)); const auto touch = [&](const char* n) { std::ofstream(fs_path(d + "/" + n)) << "{}"; };
    Secret s; random_bytes(s.b, 32); const WorkFiles w(d, Vault(s, "1-1")); using File = Workshop::File; const auto names = [&] { std::string r; for (auto& e : w.list()) r += e.path + ":" + std::to_string(e.bytes) + " "; return r; };

    const auto p = [](const std::string& x) { try { return WorkFiles::proper(x); } catch (const std::exception&) { return std::string("-"); } };
    check(p("a") == "a" && p("./a//b/") == "a/b" && p("/work/a b.txt") == "a b.txt" && p("結果/表.csv") == "結果/表.csv" && p(".git/x") == ".git/x" && p("a/./b") == "a/b" && p("console.log") == "console.log" && p("com10") == "com10" && p("...a") == "...a", "names as they are kept");
    for (const char* x : {"", ".", "/", "/work/", "/etc/passwd", "/workshop/a", "..", "../a", "a/../b", "a\nb", "a\x7f", "a\\b", "c:a", "a*", "a?", "\"a", "<a", "a|b", "a.", "a ", "a./b", "con", "NUL.txt", "a/Aux", "com1.log", "lpt9 .x", "conin$", "a\xE2\x80\xAE" "b", "\xFF", "a\xC2\x85"}) if (p(x) != "-") check(false, "a name that cannot be", x);
    check(p(std::string(200, 'a')) != "-" && p(std::string(201, 'a')) == "-", "names of at most 200 bytes"); check(why([] { WorkFiles::proper("../x"); }).find("../x") != std::string::npos, "the error names it");

    check(why([&] { w.change({{"a", "1"}}); }) == "no such conversation" && why([&] { w.keep_agent("x"); }) == "no such conversation" && fs::is_empty(fs_path(d)), "nothing without a conversation"); touch("chat.json");
    check(w.list().empty() && w.all().empty() && w.agent().empty() && why([&] { w.read("a"); }) == "no such file", "none at first");
    std::string every(256, 0); for (int i = 0; i < 256; i++) every[size_t(i)] = char(i); w.change({{"b/c", every}, {"a", ""}, {"./z", "zz"}});
    check(names() == "a:0 b/c:256 z:2 " && w.read("/work/b/c") == every && w.read("z") == "zz" && w.read("a").empty() && w.all().size() == 3 && w.all()[1].data == every, "what was written comes back", names());
    w.change({{"z", "new"}, {"y", "1"}, {"y", "2"}}, {"a", "nothing"}); check(names() == "b/c:256 y:1 z:3 " && w.read("y") == "2", "written over, added and removed at one stroke", names());
    const auto before = names(); for (auto& l : {std::vector<File>{{"new", "1"}, {"../x", "1"}}, {{"new", "1"}, {"z/a", "1"}}, {{"new", "1"}, {"b", "1"}}, {{"new", "1"}, {"big", std::string((16 << 20) + 1, 'x')}}}) check(!why([&] { w.change(l, {"y"}); }).empty() && names() == before, "or not at all");
    w.change({{"b", "now a file"}}, {"b/c"}); check(w.read("b") == "now a file", "a folder can become a file");
    Workshop::Outcome r; r.made = {{"ok", "1"}, {"a:b", "2"}, {"b/x", "3"}, {std::string(300, 'l'), "4"}, {"ok2", "5"}}; r.gone = {"y", "c:d"}; const auto left = w.keep(r); check(left.size() == 3 && left[0] == "a:b" && left[1] == "b/x" && names() == "b:10 ok:1 ok2:1 z:3 ", "of a run all that can be kept", names());
    { std::vector<File> l; for (int i = 0; i < 5; i++) l.push_back({"big" + std::to_string(i), std::string(16 << 20, char('a' + i))}); check(!why([&] { w.change(l); }).empty(), "no more than 64 MB"); r = {}; r.made = l; const auto rest = w.keep(r); check(rest.size() == 2 && w.read("big2") == l[2].data, "and of a run what has room"); w.change({}, {"big0", "big1", "big2"}); }
    { std::vector<File> l; for (int i = 0; i < 2000; i++) l.push_back({"n/" + std::to_string(i), "x"}); check(!why([&] { w.change(l); }).empty(), "no more than 2,000 files"); l.resize(1996); w.change(l); check(w.list().size() == 2000 && w.read("n/1234") == "x", "just so many"); std::vector<std::string> g; for (auto& f : l) g.push_back(f.path); w.change({}, g); check(w.list().size() == 4, "and gone again"); }

    { std::ifstream f(fs_path(d + "/work"), std::ios::binary); const std::string on((std::istreambuf_iterator<char>(f)), {}); check(on.find("now a file") == on.npos && on.find("ok2") == on.npos, "neither names nor contents can be read on the disk"); }
    Secret o; random_bytes(o.b, 32); check(!why([&] { WorkFiles(d, Vault(o, "1-1")).list(); }).empty() && !why([&] { WorkFiles(d, Vault(s, "1-2")).all(); }).empty(), "nor with another key, or as another conversation");
    std::vector<std::thread> t; for (int i = 0; i < 4; i++) t.emplace_back([&, i] { for (int k = 0; k < 10; k++) WorkFiles(d, Vault(s, "1-1")).change({{"t" + std::to_string(i * 10 + k), "x"}}); }); for (auto& x : t) x.join(); check(w.list().size() == 44, "several at once lose nothing");
    w.keep_agent("step 3"); check(w.agent() == "step 3" && w.list().size() == 44, "how far the agent is"); w.keep_agent(""); check(w.agent().empty() && !fs::exists(fs_path(d + "/agent")), "and nothing of it");
    fs::remove(fs_path(d + "/chat.json")); check(why([&] { w.change({{"a", "1"}}); }) == "no such conversation", "not after it was deleted"); touch("chat.json"); std::vector<std::string> g; for (auto& e : w.list()) g.push_back(e.path); w.change({}, g); check(!fs::exists(fs_path(d + "/work")), "without files there is none on the disk");

    const std::vector<Workshop::Part> none{{"cpp", "", "", 0, false}, {"node", "", "", 0, false}}, all{{"cpp", "", "", 0, true}, {"node", "", "", 0, true}}; const auto how = [](const char* l, auto& have, const std::string& f = "") { const auto x = start_of(l, have, f); return x.file + "|" + x.command; };
    check(how("Python", none) == "main.py|python3 main.py" && how("js", none) == "main.js|qjs --std main.js" && how("js", all) == "main.js|node main.js" && how("c", none) == "main.c|tcc -o /tmp/main main.c -lm && /tmp/main" && how("bash", none) == "main.sh|sh main.sh", "how programs are started", how("js", all));
    check(how("c++", all) == "main.cpp|g++ -std=c++20 -O1 -o /tmp/main main.cpp && /tmp/main" && why([&] { start_of("cpp", none); }).find("C++") != std::string::npos && !why([&] { start_of("cobol", all); }).empty(), "C++ only if it is there, and nothing unknown");
    check(how("py", none, "a/b.py") == "a/b.py|python3 a/b.py" && how("py", none, "-x 'y'.py") == "-x 'y'.py|python3 './-x '\\''y'\\''.py'", "names with signs of the shell", how("py", none, "-x 'y'.py"));
    std::error_code ec; fs::remove_all(fs_path(d), ec); std::printf("%s\n", bad ? "FAILED" : "all passed"); return bad != 0;
}
