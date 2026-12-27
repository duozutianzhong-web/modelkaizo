// Text that goes into a note word for word (copies.h, vault_tools.h): which text is meant, where it begins and ends, and when a copy that the
// model has begun may be finished by the program.
#include <cstdio>
#include <fstream>
#include <sstream>

#include "platform.h"
#include "vault_tools.h"

using namespace mk; namespace fs = std::filesystem;
int bad = 0;
void check(bool ok, const std::string& what, const std::string& detail = "") { std::printf("%s %s%s\n", ok ? "ok  " : "FAIL", what.c_str(), ok || detail.empty() ? "" : (": " + detail).c_str()); bad += !ok; }
template<class F> std::string fails(F f) { try { f(); return ""; } catch (const std::exception& e) { return e.what(); } }
bool has(const std::string& s, const std::string& x) { return s.find(x) != s.npos; }
Json said(const char* role, const std::string& text) { return Json::object({{"role", role}, {"text", text}}); }

int main() {
    std::string sheet = "# 灯台守のトワ\n\n## 外見\n\n- 髪は灰色で、いつも**海の匂い**がする\n- [作業着](https://a.example/w) と ![[帽子.png]] ![絵](https://a.example/p.png)\n\n| 項目 | 値 |\n|---|---|\n| 身長 | 171cm |\n\n### 傷\n左手に古い火傷。12/31(金)に負った。\n\n## 口調\n\n```\n# これは見出しではない\nLINE  二つの空白  \n```\n\n「灯は消さない。\\(x\\)[^1]」\n\n## 決まり\n\n";
    for (int i = 1; i <= 60; i++) sheet += std::to_string(i) + ". 夜の" + std::to_string(i) + "番目の鐘が鳴るまでに、階段を" + std::to_string(i * 7) + "段のぼって油を足す。\n";
    sheet += "\n> [!注意] 霧の日は二倍"; const std::string start = sheet.substr(0, sheet.find("## 口調"));
    const auto parts = [](const std::string& s) { return Copies::parts(s); };
    check(parts(sheet) == std::pair{std::string(), sheet}, "a text about which nothing is said"); check(parts("短い話") == std::pair{std::string("短い話"), std::string()}, "nothing is pasted");
    for (const char* o : {"これをノートに保存して", "新しい設定です。\nノートに「トワ」で入れておいて！", "以下をメモに残してください：", "Save this to my notes:"}) {
        const std::string last = std::string(o).substr(std::string(o).rfind(char(10)) + 1); check(parts(o + ("\n\n" + sheet)) == std::pair{std::string(o), sheet} && parts(o + ("\n" + sheet)) == std::pair{std::string(o), sheet}, std::string("said before it: ") + o); check(parts(sheet + "\n\n" + last) == std::pair{last, sheet}, "said behind it", parts(sheet + "\n\n" + last).first); }
    for (const char* o : {"# ノートに保存して", "灯台のメモ", "- 日記を書いて", "ノートを保存する方法"}) check(parts(o + ("\n\n" + sheet)).first.empty(), std::string("belongs to the text: ") + o);

    check(Copies::section(sheet, "外見", "") == sheet.substr(sheet.find("## 外見"), sheet.find("\n\n## 口調") - sheet.find("## 外見")), "a part goes up to the next heading of its level"); check(Copies::section(sheet, "## 口調", "決まり") == sheet.substr(sheet.find("## 口調")), "from one to the other, and what looks like a heading in code is none");
    check(has(fails([&] { Copies::section(sheet, "趣味", ""); }), "### 傷") && has(fails([&] { Copies::section(sheet, "決まり", "外見"); }), "behind the first"), "what there is, if there is no such heading");

    Copies c; const Json none = Json::array(); c.begin(sheet, none, {}); check(c.begun(start) && !c.begun(start.substr(0, 90)) && !c.begun(sheet.substr(sheet.find("30. "), 600)), "a copy is seen once it is no chance, and only of the beginning"); check(c.begun(sheet.substr(sheet.find("30. "), 600), {"message"}), "of what was copied before every piece is known");
    check(c.begun("# トワ\n\n" + sheet.substr(sheet.find("## 外見"), 400)) && !c.begun("灰色の髪で海の匂いがする灯台守。" + std::string(60, 'x') + "左手には古い火傷があり、灯を消さないと言う。毎晩の鐘が鳴るまでに階段をのぼって、油を足すのが決まりになっている。霧の日はその仕事が二倍になる。"), "a title of its own before it does not matter, a summary is no copy");
    check(c.of(start + Copies::kRest).text == sheet && c.of("COPY message").text == sheet && c.of("`COPY message: 口調 .. 決まり`").text == sheet.substr(sheet.find("## 口調")) && c.of("COPY that\nand more").name.empty() && c.of("写し").name.empty(), "the whole of it, or a part"); check(has(fails([&] { c.of("COPY answer"); }), "no such text") && has(fails([&] { c.of(std::string(300, 'q') + Copies::kRest); }), "nowhere"), "what is not there");
    for (const char* o : {"誤字を直してノートに保存して", "外見だけノートに残して", "英語にしてノートに保存して", "口調から決まりまでをノートに入れて", "Save this to my notes as a table"}) { c.begin(o + ("\n\n" + sheet), none, {}); check(!c.begun(start) && c.of("COPY message").text == sheet && c.of("COPY message").left == o, std::string("the model writes it itself, or says what it wants: ") + o); }
    c.begin("誤字を直してノートに\n\n" + sheet, none, {}); check(!c.begun(start), "also if the order was not told from the text");

    std::string story = "# 霧の夜\n\n"; for (int i = 0; i < 30; i++) story += "トワは" + std::to_string(i) + "段目で立ち止まり、海を見た。「まだ来ないか」\n\n"; story += "灯は朝まで消えなかった。"; Json before = none; before.a = {said("user", sheet), said("assistant", "物語を書きました。\n\n---\n\n" + story + "\n\n---\n\n続きも書きましょうか？")};
    c.begin("その物語を保存して", before, {}); auto r = c.of("COPY answer"); check(r.text == story && !r.his && r.left == "続きも書きましょうか？ / 物語を書きました。" && c.begun(story.substr(0, 500)) && c.of(story.substr(0, 500) + Copies::kRest).text == story && c.begun(start) && c.of("COPY message").text == sheet, "an answer without what is said around it, and the message before", r.left + "|" + r.text.substr(0, 60));
    before.a.push_back(said("user", "ありがとう")); before.a.push_back(said("assistant", "どういたしまして。")); c.begin("さっきの物語を保存して", before, {}); check(c.of("COPY answer").text == story && !c.begun(story.substr(0, 500)), "further back it has to be named");
    int read = 0; c.begin("このファイルをノートに入れて", none, {{"設定.md", [&] { read++; return "古い" + sheet; }}, {"設定.md", [&] { read++; return sheet; }}}); check(!read && c.of("COPY 設定.md").text == sheet && read == 1 && c.begun(start) && has(fails([&] { c.of("COPY 別.md"); }), "設定.md"), "a file, the latest of its name");

    const fs::path d = fs::temp_directory_path() / ("mk_copies_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())), vault = d / "v"; fs::create_directories(vault); fs::create_directories(d / "home"); const auto get = [&](const char* n) { std::ifstream f(vault / fs_path(n), std::ios::binary); std::ostringstream s; s << f.rdbuf(); return s.str(); };
    {   Secret who; for (int i = 0; i < 32; i++) who.b[i] = uint8_t(i + 1);
        Notes notes(utf8(d / "home"), who); notes.choose(utf8(vault), ""); VaultTools t(notes, utf8(d / "home"), who); Json b = Json::array();
        const auto made = [](const char* action, const char* note, const std::string& text) { ChatFormat::Call c; c.name = "change_note"; c.args = {{"action", action}, {"note", note}, {"place", ""}, {"text", text}}; return c; };
        const auto call = [&](const char* action, const char* note, const std::string& text) { return t.call(made(action, note, text), [](const std::string& s) { return s; }, [](const std::string&) { return true; }, [](const Json&) {}).text; };
        t.begin("c1", sheet, b, Json::array()); check(t.copies(made("create", "トワ", start)) && !t.copies(made("replace", "トワ", start)) && !t.copies(made("create", "トワ.canvas", start)), "only what makes a note or adds to one"); const std::string done = call("create", "トワ", start + Copies::kRest);
        check(done.starts_with("Done: ") && has(done, "word for word") && get("トワ.md") == sheet, "the note is the text, byte for byte: tables, code, pictures, dates", done);
        check(t.copies(made("append", "トワ", sheet.substr(sheet.find("30. "), 600))) && call("append", "トワ", sheet.substr(sheet.find("30. "), 600) + Copies::kRest).starts_with("Done already") && call("append", "トワ.md", "COPY message").starts_with("Done already") && get("トワ.md") == sheet, "no piece of it is added again");
        check(has(call("append", "トワ", "一行"), "Done") && get("トワ.md").starts_with(sheet + "\n") && has(call("undo", "トワ", ""), "undone") && has(call("undo", "トワ", ""), "undone") && get("トワ.md").empty(), "taken back like any other change");
        t.begin("c2", "ノートに残して：\n" + sheet + "\n```\n開いたまま", b, Json::array()); call("create", "箱", "一行目\n"); const std::string more = call("append", "箱", "COPY message"); check(has(more, "not copied") && get("箱.md") == "一行目\n\n" + sheet + "\n```\n開いたまま\n```\n", "added to a note; an open block of code is closed", more + get("箱.md"));
        b.a = {said("user", "書いて"), said("assistant", "# 絵\n\n![x](https://b.example/?q=1)\n\n" + story)}; t.begin("c3", "保存して", b, Json::array()); call("create", "絵", "COPY answer"); check(get("絵.md") == "# 絵\n\n[x](https://b.example/?q=1)\n\n" + story, "what the model wrote loads nothing from the web, copied or not"); }
    std::error_code ec; fs::remove_all(d, ec);
    std::printf("%s\n", bad ? "FAILED" : "all ok"); return bad != 0;
}
