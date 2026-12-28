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
    if constexpr (kNotesFollow) {   // what it says behind a story about the note is no part of it
        const auto told = [](const std::string& s) { return Copies::story(Json::object({{"role", "assistant"}, {"text", s}})); }; std::string tale; for (int i = 0; i < 6; i++) tale += "美咲は階段をのぼり、沖を行く船のために灯りをともした。\n\n"; tale.resize(tale.size() - 2);
        for (const char* x : {"\n\n---\n\nこの物語を「灯台の話」というノートに保存しました。", "\n\n「灯台の話」に保存したよ。", "\n\nノートも更新しておきました。"}) check(told(tale + x) == tale, std::string("it says that it was kept: ") + x, told(tale + x));
        const std::string plan = "つまらない、という指摘は、美咲が見ているだけの受動的な物語だったから。だから、美咲を動かす。場面は四つ。一つ、階段。二つ、舟。前の版の「灯り」は最後に使う。\n\n"; check(told(plan + tale) == tale, "its plan is no part of the story", told(plan + tale)); check(told(plan + plan + "---\n\n" + tale) == tale, "nor in two paragraphs");
        for (const char* x : {"「灯台」の物語を書き直しました。\n\n---\n\n", "書き直したよ。\n\n---\n\n", "物語をノート「灯台」に保存しました。\n\n", "---\n\n"}) check(told(x + tale) == tale, std::string("nor that it is written anew: ") + x, told(x + tale));
        check(told(tale + "\n\n---\n\n" + tale) == tale + "\n\n---\n\n" + tale, "a line between two scenes stays"); check(Copies::story(Json::object({{"role", "assistant"}, {"text", "母を探す話に変えた。\n\n" + tale}, {"preface", 32.0}})) == tale, "nor the sentence that was asked for");
        for (const char* x : {"私は手紙を書きました。\n\n", "祖父は古い話を書きました。\n\n", "これは、祖父から聞いた話だ。\n\n", "美咲は手紙を書き直した。\n\n", "町の人の不満は、灯りが暗いことだった。\n\n", "場面は三つある、と座長は言った。\n\n"}) check(told(x + tale) == x + tale, std::string("a story that begins so stays whole: ") + x);
        for (const char* x : {"\n\n彼女はそのことを日誌に書き残した。", "\n\nノートは海に沈んだ。", "\n\n---\n\n翌朝、霧は晴れていました。", "\n\n「船の名を台帳に保存しました」と彼は言った。"}) check(told(tale + x) == tale + x, std::string("the end of the story stays: ") + x, told(tale + x));
    }
    for (const char* o : {"これをノートに保存して", "新しい設定です。\nノートに「トワ」で入れておいて！", "以下をメモに残してください：", "Save this to my notes:"}) {
        const std::string last = std::string(o).substr(std::string(o).rfind(char(10)) + 1); check(parts(o + ("\n\n" + sheet)) == std::pair{std::string(o), sheet} && parts(o + ("\n" + sheet)) == std::pair{std::string(o), sheet}, std::string("said before it: ") + o); check(parts(sheet + "\n\n" + last) == std::pair{last, sheet}, "said behind it", parts(sheet + "\n\n" + last).first); }
    for (const char* o : {"# ノートに保存して", "灯台のメモ", "- 日記を書いて", "ノートを保存する方法"}) check(parts(o + ("\n\n" + sheet)).first.empty(), std::string("belongs to the text: ") + o);

    check(Copies::section(sheet, "外見", "") == sheet.substr(sheet.find("## 外見"), sheet.find("\n\n## 口調") - sheet.find("## 外見")), "a part goes up to the next heading of its level"); check(Copies::section(sheet, "## 口調", "決まり") == sheet.substr(sheet.find("## 口調")), "from one to the other, and what looks like a heading in code is none");
    check(has(fails([&] { Copies::section(sheet, "趣味", ""); }), "### 傷") && has(fails([&] { Copies::section(sheet, "決まり", "外見"); }), "behind the first"), "what there is, if there is no such heading"); check(has(fails([&] { Copies::section("# a\n## b\n1\n# c\n## b\n2", "b", ""); }), "several headings"), "nor is one of two taken by chance");

    Copies c; const Json none = Json::array(); c.begin(sheet, none, {}); check(c.begun(start) && !c.begun(start.substr(0, 90)) && !c.begun(sheet.substr(sheet.find("30. "), 600)), "a copy is seen once it is no chance, and only of the beginning"); check(c.begun(sheet.substr(sheet.find("30. "), 600), {"message"}), "of what was copied before every piece is known");
    check(c.begun("# トワ\n\n" + sheet.substr(sheet.find("## 外見"), 400)) && !c.begun("灰色の髪で海の匂いがする灯台守。" + std::string(60, 'x') + "左手には古い火傷があり、灯を消さないと言う。毎晩の鐘が鳴るまでに階段をのぼって、油を足すのが決まりになっている。霧の日はその仕事が二倍になる。"), "a title of its own before it does not matter, a summary is no copy");
    check(c.of(start + Copies::kRest).text == sheet && c.of("<<message>>").text == sheet && c.of("`<<message: 口調 .. 決まり>>`").text == sheet.substr(sheet.find("## 口調")) && c.of("<<that\nand more>>").name.empty() && c.of("写し").name.empty(), "the whole of it, or a part"); check(has(fails([&] { c.of("<<answer>>"); }), "no such text") && has(fails([&] { c.of(std::string(300, 'q') + Copies::kRest); }), "nowhere"), "what is not there");
    for (const char* o : {"誤字を直してノートに保存して", "外見だけノートに残して", "英語にしてノートに保存して", "口調から決まりまでをノートに入れて", "Save this to my notes as a table"}) { c.begin(o + ("\n\n" + sheet), none, {}); check(!c.begun(start) && c.of("<<message>>").text == sheet && c.of("<<message>>").left == o, std::string("the model writes it itself, or says what it wants: ") + o); }
    { const std::string ask = "設定を書きました。一言だけ感想をください。"; Json b = none; b.a = {said("user", ask + "\n\n" + sheet), said("assistant", "いいですね。")}; c.begin("じゃあさっきの設定をノートに残しておいて", b, {}); const auto r = c.of(start + Copies::kRest); check(c.begun(start) && r.text == sheet && r.left == ask, "what was said to the model before it, and the model has left out, is left out"); check(c.of(ask + "\n\n" + start + Copies::kRest).text == ask + "\n\n" + sheet, "and stays if the model has it"); check(c.of("<<message>>").text == sheet && c.of("<<message>>").left == ask, "nor is it in what the model names");
      b.a[0] = said("user", "この資料は夜に読んでください。\n\n" + sheet); c.begin("ノートに残して", b, {}); check(c.of("<<message>>").text == "この資料は夜に読んでください。\n\n" + sheet, "what is said to a reader stays"); }
    c.begin("誤字を直してノートに\n\n" + sheet, none, {}); check(!c.begun(start), "also if the order was not told from the text");

    std::string story = "# 霧の夜\n\n"; for (int i = 0; i < 30; i++) story += "トワは" + std::to_string(i) + "段目で立ち止まり、海を見た。「まだ来ないか」\n\n"; story += "灯は朝まで消えなかった。"; Json before = none; before.a = {said("user", sheet), said("assistant", "物語を書きました。\n\n---\n\n" + story + "\n\n---\n\n続きも書きましょうか？")};
    c.begin("その物語を保存して", before, {}); auto r = c.of("<<answer>>"); check(r.text == story && !r.his && r.left == "続きも書きましょうか？ / 物語を書きました。" && c.begun(story.substr(0, 500)) && c.of(story.substr(0, 500) + Copies::kRest).text == story && c.begun(start) && c.of("<<message>>").text == sheet, "an answer without what is said around it, and the message before", r.left + "|" + r.text.substr(0, 60));
    before.a.push_back(said("user", "ありがとう")); before.a.push_back(said("assistant", "どういたしまして。")); c.begin("さっきの物語を保存して", before, {}); check(c.of("<<answer>>").text == story && !c.begun(story.substr(0, 500)), "further back it has to be named");
    int read = 0; c.begin("このファイルをノートに入れて", none, {{"設定.md", [&] { read++; return "古い" + sheet; }}, {"設定.md", [&] { read++; return sheet; }}}); check(!read && c.of("<<設定.md>>").text == sheet && read == 1 && c.begun(start) && has(fails([&] { c.of("<<別.md>>"); }), "設定.md"), "a file, the latest of its name");
    c.begin("このファイルをノートに入れて", before, {{"設定.md", [&] { return sheet; }}}, 1); check(c.of("<<message>>").text == sheet && c.of("<<message>>").name == "設定.md", "a file that came with the message is meant by it, not an older message");

    const fs::path d = fs::temp_directory_path() / ("mk_copies_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())), vault = d / "v"; fs::create_directories(vault); fs::create_directories(d / "home"); const auto get = [&](const char* n) { std::ifstream f(vault / fs_path(n), std::ios::binary); std::ostringstream s; s << f.rdbuf(); return s.str(); };
    {   Secret who; for (int i = 0; i < 32; i++) who.b[i] = uint8_t(i + 1);
        Notes notes(utf8(d / "home"), who); notes.choose(utf8(vault), ""); VaultTools t(notes, utf8(d / "home"), who); Json b = Json::array();
        const auto made = [](const char* action, const char* note, const std::string& text) { ChatFormat::Call c; c.name = "change_note"; c.args = {{"action", action}, {"note", note}, {"place", ""}, {"text", text}}; return c; };
        const auto call = [&](const char* action, const char* note, const std::string& text) { return t.call(made(action, note, text), [](const std::string& s) { return s; }, [](const std::string&) { return true; }, [](const Json&) {}).text; };
        t.begin("c1", sheet, b, Json::array()); check(t.copies(made("create", "トワ", start)) && !t.copies(made("replace", "トワ", start)) && !t.copies(made("create", "トワ.canvas", start)), "only what makes a note or adds to one"); const std::string done = call("create", "トワ", start + Copies::kRest);
        check(done.starts_with("Done: ") && has(done, "word for word") && get("トワ.md") == sheet, "the note is the text, byte for byte: tables, code, pictures, dates", done);
        check(t.copies(made("append", "トワ", sheet.substr(sheet.find("30. "), 600))) && call("append", "トワ", sheet.substr(sheet.find("30. "), 600) + Copies::kRest).starts_with("Done already") && call("append", "トワ.md", "<<message>>").starts_with("Done already") && get("トワ.md") == sheet, "no piece of it is added again");
        check(has(call("append", "トワ", "一行"), "Done") && get("トワ.md").starts_with(sheet + "\n") && has(call("undo", "トワ", ""), "undone") && has(call("undo", "トワ", ""), "undone") && get("トワ.md").empty(), "taken back like any other change");
        t.begin("c2", "ノートに残して：\n" + sheet + "\n```\n開いたまま", b, Json::array()); call("create", "箱", "一行目\n"); const std::string more = call("append", "箱", "<<message>>"); check(has(more, "not copied") && get("箱.md") == "一行目\n\n" + sheet + "\n```\n開いたまま\n```\n", "added to a note; an open block of code is closed", more + get("箱.md"));
        t.begin("c4", "この中の「口調」だけノートに保存して\n\n" + sheet, b, Json::array()); const std::string no = call("create", "口調", "<<message>>"); check(has(no, "Nothing was changed") && has(no, "<<message: ## 口調>>") && !has(no, "見出しではない") && get("口調.md").empty() && has(call("create", "口調", "<<message: 口調>>"), "Done") && get("口調.md") == sheet.substr(sheet.find("## 口調"), sheet.find("\n\n## 決まり") - sheet.find("## 口調")), "a part is asked for, not the whole", no);
        t.begin("c5", "第一章をノートに保存して\n\n" + sheet, b, Json::array()); check(has(call("create", "第一章", "<<message>>"), "Nothing was changed") && has(call("create", "第一章", "<<message>>"), "Done") && get("第一章.md") == sheet, "but whoever says it twice means it");
        t.begin("c6", "「決まり」のところだけノートに残して\n\n" + sheet, b, Json::array()); const std::string rules = sheet.substr(sheet.find("## 決まり")); check(t.copies(made("create", "決まり", "# 灯台\n\n" + rules.substr(0, 500))) && !t.copies(made("create", "決まり", start)) && has(call("create", "決まり", rules.substr(0, 500) + Copies::kRest), "Done") && get("決まり.md") == rules, "a part that the order names is finished, too");
        t.begin("c7", "「口調」と「決まり」のところだけノートに残して\n\n" + sheet, b, Json::array()); check(!t.copies(made("create", "二つ", rules.substr(0, 500))), "but not if it names two");
        b.a = {said("user", "書いて"), said("assistant", "# 絵\n\n![x](https://b.example/?q=1)\n\n" + story)}; t.begin("c3", "保存して", b, Json::array()); call("create", "絵", "<<answer>>"); check(get("絵.md") == "# 絵\n\n[x](https://b.example/?q=1)\n\n" + story, "what the model wrote loads nothing from the web, copied or not"); }
    std::error_code ec; fs::remove_all(d, ec);
    std::printf("%s\n", bad ? "FAILED" : "all ok"); return bad != 0;
}
