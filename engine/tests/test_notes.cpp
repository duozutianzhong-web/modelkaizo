#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>

#include "notes.h"
#include "platform.h"

using namespace mk; namespace fs = std::filesystem;
int bad = 0;
void check(bool ok, const std::string& what, const std::string& detail = "") { std::printf("%s %s%s\n", ok ? "ok  " : "FAIL", what.c_str(), ok || detail.empty() ? "" : (": " + detail).c_str()); bad += !ok; }
template<class F> std::string fails(F f) { try { f(); return ""; } catch (const std::exception& e) { return e.what(); } }
std::string all_of(const fs::path& p) { std::ifstream f(p, std::ios::binary); std::ostringstream s; s << f.rdbuf(); return s.str(); }
void put(const fs::path& p, const std::string& text) { fs::create_directories(p.parent_path()); std::ofstream(p, std::ios::binary) << text; }

void names() {
    for (auto& [title, name] : std::vector<std::pair<std::string, std::string>>{{"買い物", "買い物"}, {"a/b\\c:d*e?f\"g<h>i|j", "a b c d e f g h i j"}, {"税率は? [1] #税 ^x", "税率は 1 税 x"}, {"  ..\\..\\etc  ", "etc"}, {"終わり...  ", "終わり"}, {"", "無題"}, {"???", "無題"}, {"a\nb\tc", "a b c"},
             {"CON", "_CON"}, {"nul", "_nul"}, {"Aux.txt", "_Aux.txt"}, {"com1", "_com1"}, {"LPT9 .md", "_LPT9 .md"}, {"COM¹", "_COM¹"}, {"com", "com"}, {"COM10", "COM10"}, {"console", "console"}, {"e\xE2\x80\xAE" "dm.exe", "edm.exe"}, {".hidden", "hidden"}})
        check(Notes::file_name(title) == name, "a name for " + name, Notes::file_name(title));
    std::string l; for (int i = 0; i < 100; i++) l += "長"; const std::string s = Notes::file_name(l); check(s.size() == 150 && l.rfind(s, 0) == 0, "cut between two characters", std::to_string(s.size()));
    check(Notes::folder_name("modelkaizo") == "modelkaizo" && Notes::folder_name("") == "" && Notes::folder_name("メモ\\会話/") == "メモ/会話", "folders");
    for (const char* f : {"..", "a/../..", "../x", "C:\\Windows", "C:", "a/NUL/b", "com1", ".obsidian", "a/.trash", "x.", "x /y", "a*b", "a\nb"}) check(!fails([&] { Notes::folder_name(f); }).empty(), std::string("refused as a folder: ") + f);
    check(Notes::link("私の ノート", "a b/c&d.md") == "obsidian://open?vault=%E7%A7%81%E3%81%AE%20%E3%83%8E%E3%83%BC%E3%83%88&file=a%20b%2Fc%26d", "the address", Notes::link("私の ノート", "a b/c&d.md"));
}

void saving(const fs::path& d) {
    const fs::path vault = d / fs_path("私の保管庫"), home = d / "home"; fs::create_directories(vault); Secret me; random_bytes(me.b, 32); Notes n(utf8(home), me);
    check(n.settings().str("vault").empty() && !fs::exists(home) && !fails([&] { n.save("x", "y"); }).empty(), "nothing before a vault was chosen, not even a folder");
    check(!fails([&] { n.choose("relative", ""); }).empty() && !fails([&] { n.choose(utf8(vault / "none"), ""); }).empty() && !fails([&] { n.choose(utf8(vault.root_path()), ""); }).empty() && !fails([&] { n.choose(utf8(vault), "../x"); }).empty() && n.settings().str("path").empty(), "what cannot be a vault is refused");
    n.choose(" \"" + utf8(vault) + "\" ", "modelkaizo"); check(n.settings().str("vault") == "私の保管庫", "chosen, as Windows copies a path", n.settings().dump());
    const std::string was = "これは私のノート\n"; put(vault / "modelkaizo" / fs_path("税金.md"), was);
    const Json a = n.save("税金", "一"), b = n.save("税金", "二"); check(all_of(vault / "modelkaizo" / fs_path("税金.md")) == was && a.str("file") == "modelkaizo/税金 2.md" && all_of(vault / fs_path(a.str("file"))) == "一" && b.str("file") == "modelkaizo/税金 3.md", "what is there stays as it is", a.dump() + b.dump());
    check(a.str("url") == Notes::link("私の保管庫", "modelkaizo/税金 2"), "with its address", a.str("url"));
    check(n.save("../../weg", "x").str("file") == "modelkaizo/weg.md" && !fs::exists(d / "weg.md"), "a title leads nowhere else");
    Notes again(utf8(home), me); check(again.settings().dump() == n.settings().dump(), "kept"); check(all_of(home / ".notes").find("保管庫") == std::string::npos, "encrypted");
    Secret other; random_bytes(other.b, 32); check(Notes(utf8(home), other).settings().str("path").empty(), "for nobody else");
    std::error_code ec; fs::create_directory(d / "outside"); fs::create_directory_symlink(d / "outside", vault / "link", ec);
    if (!ec) { n.choose(utf8(vault), "link/new"); check(!fails([&] { n.save("x", "y"); }).empty() && fs::is_empty(d / "outside"), "not through a link that leads out of the vault"); }
    n.choose(utf8(vault), ""); check(n.save("oben", "x").str("file") == "oben.md" && fs::exists(vault / "oben.md"), "into the vault itself");
    n.choose("", ""); check(n.settings().str("vault").empty() && !fs::exists(home / ".notes") && !fails([&] { n.save("x", "y"); }).empty(), "and none again");
}

void list(const fs::path& d) {
    const fs::path one = d / "A", two = d / fs_path("二"); fs::create_directories(one); fs::create_directories(two); Json v = Json::object();
    v.set("1", Json::object({{"path", utf8(one)}, {"ts", 5}})); v.set("2", Json::object({{"path", utf8(two)}, {"ts", 9}})); v.set("3", Json::object({{"path", utf8(d / "gone")}, {"ts", 99}}));
#ifdef _WIN32
    _wputenv_s(L"APPDATA", d.c_str());
#else
    setenv("XDG_CONFIG_HOME", d.c_str(), 1); setenv("HOME", d.c_str(), 1);
#endif
    check(Notes::vaults().empty(), "without Obsidian there are none"); put(d / "obsidian" / "obsidian.json", Json::object({{"vaults", v}}).dump());
    auto l = Notes::vaults(); check(l.size() == 2 && l[0].name == "二" && l[1].path == utf8(one), "Obsidian's own list, the last used first");
    put(d / "obsidian" / "obsidian.json", "{broken"); check(Notes::vaults().empty(), "a broken list is none");
}

int main() {
    const fs::path d = fs::temp_directory_path() / ("mk_notes_" + std::to_string((long long)(now_s() * 1e6))); fs::create_directories(d);
    names(); saving(d / "saving"); list(d / "list");
    std::error_code ec; fs::remove_all(d, ec); std::printf(bad ? "%d FAILED\n" : "all passed\n", bad); return bad != 0;
}
