// What the model is let do with notes (vault_tools.h): how its calls are read, who decides that something was asked for, and the door for what
// the program keeps by itself. The files themselves: test_vault.cpp.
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

int main() {
    const fs::path d = fs::temp_directory_path() / ("mk_vault_tools_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())), vault = d / "v"; fs::create_directories(vault); fs::create_directories(d / "home");
    const auto put = [&](const char* n, const std::string& s) { std::ofstream(vault / fs_path(n), std::ios::binary) << s; }; const auto get = [&](const std::string& n) { std::ifstream f(vault / fs_path(n), std::ios::binary); std::ostringstream s; s << f.rdbuf(); return s.str(); };
    put("旅行.md", "京都\n"); put("買い物.md", "- [ ] 牛乳\n");
    {
        Secret who; for (int i = 0; i < 32; i++) who.b[i] = uint8_t(i + 1);
        Notes notes(utf8(d / "home"), who); notes.choose(utf8(vault), ""); VaultTools t(notes, utf8(d / "home"), who); Json before = Json::array(); std::string seen; int told = 0; bool yes = false;
        const auto call = [&](const char* action, const char* note, const char* place, const char* text) { ChatFormat::Call c; c.name = "change_note"; c.args = {{"action", action}, {"note", note}, {"place", place}, {"text", text}}; return t.call(c, [](const std::string& n) { return n == "3" ? "旅行.md" : n; }, [&](const std::string& w) { seen = w; return yes; }, [&](const Json&) { told++; }).text; };
        // not asked for: only add
        t.begin("c1", "旅行の話をしよう", before, Json::array());
        check(has(call("append", "3", "", "奈良"), "Done") && get("旅行.md") == "京都\n奈良\n" && told == 1, "unasked it may add, to the note with a number"); check(has(seen, "旅行の話をしよう") && has(seen, "「旅行」に書き足す") && !has(seen, "京都") && !has(seen, "奈良"), "who decides sees the person's words and the name, no text of a note", seen);
        check(call("append", "3", "", "奈良").starts_with("Done already") && get("旅行.md") == "京都\n奈良\n", "the same is not done twice"); check(has(call("task", "買い物", "牛乳", "done"), "Done") && get("買い物.md") == "- [x] 牛乳\n", "it may tick a task");
        check(has(call("task", "買い物", "牛乳", "open"), "Refused") && has(call("replace", "3", "京都", "大阪"), "Refused") && has(call("move", "3", "", "旅"), "Refused") && has(call("delete", "3", "", ""), "Refused") && get("旅行.md") == "京都\n奈良\n" && get("買い物.md") == "- [x] 牛乳\n", "but not take away, reword, rename or delete");
        check(has(call("burn", "3", "", ""), "no action") && has(call("append", "", "", "x"), "which note") && has(call("append", "無い", "", "x"), "Error"), "calls that make no sense");
        // offered, and then asked for
        Json m = Json::object({{"role", "assistant"}, {"changes", t.changes()}}), msgs = Json::array(); msgs.a.push_back(m); yes = true; t.begin("c1", "はい、お願いします", msgs, Json::array()); check(has(call("delete", "3", "", ""), "Done") && get("旅行.md").empty() && has(seen, "アプリの提案: ノート「旅行」を消す"), "a yes to what was offered", seen);
        put("一覧.md", "- [ ] 卵\n- [ ] 洗剤\n- [x] パン\n"); for (const char* x : {"- [ ] 洗剤", "洗剤"}) { check(has(call("replace", "一覧", x, ""), "Done") && get("一覧.md") == "- [ ] 卵\n- [x] パン\n", std::string("a line is taken out as a whole: ") + x, get("一覧.md")); call("undo", "一覧", "", ""); t.begin("c1", "はい、お願いします", msgs, t.changes()); }
        check(has(call("replace", "一覧", "ン", ""), "Done") && get("一覧.md") == "- [ ] 卵\n- [ ] 洗剤\n- [x] パ\n", "but of a word only the word", get("一覧.md")); call("undo", "一覧", "", "");
        check(has(call("undo", "", "", ""), "undone") && get("旅行.md") == "京都\n奈良\n", "and taken back when that is asked for"); check(t.all(1).a.size() == 2, "the list of all"); const Json u = t.undo({t.all(1).a[0].str("id"), "x"}); check(u.a[0].str("state") == "undone" && u.a[1].str("state") == "made" && get("買い物.md") == "- [ ] 牛乳\n", "undone from the page");
        // what Obsidian would load from the web by itself
        t.begin("c2", "洗車のタスクを完了にして", before, Json::array()); check(has(call("create", "今日のノート", "", "- [ ] 洗車"), "has not asked to add one") && get("今日のノート.md").empty() && has(call("append", "一覧", "", "- [x] 洗車"), "has not asked to add one"), "a task that is not there is not added");
        t.begin("c2", "洗車のタスクを完了にして。無ければ追加して", before, Json::array()); { const std::string was = get("一覧.md"); check(has(call("append", "一覧", "", "- [x] 洗車"), "Done"), "but it is if that is asked for"); put("一覧.md", was.c_str()); }
        t.begin("c2", "まとめてノートにして。絵は https://a.example/mine.png", before, Json::array()); call("create", "網", "", "![x](https://b.example/p.png?q=1) ![y](https://a.example/mine.png) ![[近所.png]] ![z](近所.png) <https://c.example/> <a href=\"https://c.example\">c</a> <img src=\"https://b.example/q\"> すごい![1]");
        check(get("網.md") == "[x](https://b.example/p.png?q=1) ![y](https://a.example/mine.png) ![[近所.png]] ![z](近所.png) <https://c.example/> <a href=\"https://c.example\">c</a> &lt;img src=\"https://b.example/q\"> すごい![1]", "pictures of the web become links, but for the person's own", get("網.md")); t.undo({t.all(1).a[0].str("id")});
        yes = true; t.begin("c6", "買い物から牛乳を消して", before, Json::array()); check(has(call("task", "買い物", "牛乳", "done"), "taken out"), "taking out is not ticking"); t.begin("c6", "牛乳のチェックを消して", before, Json::array()); check(!has(call("task", "買い物", "牛乳", "done"), "taken out"), "but a tick can be taken out"); for (auto& x : t.all(1).a) if (x.str("file") == "買い物.md") { t.undo({x.str("id")}); break; }
        // a day of the week that does not belong to its date
        { const int day = Notes::day_of("2026-12-27"); const auto wrong = [&](const char* s, const char* seen = "") { return VaultTools::wrong_day(s, seen, day); };
          check(wrong("- [ ] 12/31(金) 10:00 会議") == "2026-12-31 is a Thursday, not a Friday. The nearest Fridays are 2026-12-25 and 2027-01-01", "12/31(金) in 2026", wrong("- [ ] 12/31(金) 10:00 会議")); check(!wrong("１２月３１日（金曜日）").empty() && !wrong("12月31日金曜").empty() && !wrong("2027-01-01 (Thu)").empty(), "in other ways of writing");
          check(wrong("1/1(金)、12月31日(木)、2025/12/31(水)、2026年12月27日(日曜日)、1/2 (Sat)").empty() && wrong("13/45(金) 1/2 予定(金) 2/30(火)").empty(), "right ones, and what is no date"); check(wrong("12/31(金)", "日記: 12/31(金) 晴れ").empty(), "one that was read is copied as it is"); }
        // a summary of notes that nobody has read
        yes = true; t.begin("c3", "この三日の日記をまとめて、「三日のまとめ」という新しいノートにして", before, Json::array()); const char* const made = "- 会社で年末調整の書類を提出\n- 家族で鍋を食べた\n- 友人とランチ";
        check(has(call("create", "三日のまとめ", "", made), "年末") && has(call("create", "三日のまとめ", "", made), "Nothing was changed") && get("三日のまとめ.md").empty(), "a summary is not made up, not even at the second try");
        t.seen("朝は川沿いを散歩した。図書館に本を返す。週次会議のあと、佐伯さんと昼食。一日じゅう雨。棚を直した。"); check(has(call("create", "三日のまとめ", "", "- 川沿いを散歩、図書館\n- 会議のあと佐伯さんと昼食\n- 雨。棚を修理した"), "Done"), "what was read may be written down"); t.undo({t.all(1).a[0].str("id")});
        t.begin("c4", "Pythonのリストの使い方をまとめてノートにして", before, Json::array()); const char* const known = "要素の追加、削除、並び替え、スライス、内包表記"; check(has(call("create", "リスト", "", known), "Nothing was changed") && has(call("create", "リスト", "", known), "Done"), "of the model's own knowledge at the second try"); t.undo({t.all(1).a[0].str("id")});
        t.begin("c5", "今日のノートに俳句を一つ書いて", before, Json::array()); check(has(call("append", "3", "", "古池や蛙飛びこむ水の音、夏草や兵どもが夢の跡、閑さや岩にしみ入る蝉の声"), "Done"), "a poem needs no source"); t.undo({t.all(1).a[0].str("id")}); yes = false;
        // "値段を520円にして" names no note: the one that was just spoken of is meant, or the only one with such a line; else it is asked which
        yes = false; const auto shown = [&](const char* q, const char* a, std::vector<const char*> l) { Json s = Json::array(); int n = 0; for (const char* x : l) s.a.push_back(Json::object({{"n", ++n}, {"note", x}})); Json b = Json::array(); b.a = {Json::object({{"role", "user"}, {"text", q}}), Json::object({{"role", "assistant"}, {"text", a}, {"sources", s}})}; return b; };
        const auto fresh = [&] { put("弁当.md", "値段: 480円\n場所: 駅前\n"); put("喫茶.md", "値段: 650円\n場所: 二階\n家賃: 9万円\n"); }; fresh(); Json none = Json::array(), lunch = shown("弁当の値段は？", "480円です [1]。", {"弁当.md", "喫茶.md"}), two = shown("値段は？", "480円と650円です。", {"弁当.md", "喫茶.md"});
        t.begin("o1", "値段を520円にして", lunch, Json::array()); check(has(call("replace", "喫茶", "650円", "520円"), "which one") && has(call("replace", "弁当", "480円", "520円"), "Done") && has(get("弁当.md"), "520円") && has(get("喫茶.md"), "650円"), "the note that was just shown, and no other", get("弁当.md") + get("喫茶.md"));
        fresh(); t.begin("o2", "値段を520円にして", none, Json::array()); check(has(call("replace", "弁当", "480円", "520円"), "which one"), "two have such a line"); t.begin("o3", "値段を520円にして", two, Json::array()); check(has(call("replace", "弁当", "480円", "520円"), "which one"), "both were shown");
        {   Json m = Json::object({{"role", "assistant"}, {"text", "どちらですか？"}, {"changes", t.changes()}}), b = Json::array(); b.a = {Json::object({{"role", "user"}, {"text", "値段を520円にして"}}), m};
            for (const char* w : {"弁当じゃない", "弁当は？", "喫茶のほう", "弁当のほうはそのまま"}) { t.begin("o3", w, b, Json::array()); check(has(call("replace", "弁当", "480円", "520円"), "Refused"), std::string("no choice of this one: ") + w); }
            t.begin("o3", "弁当のほう", b, Json::array()); check(has(call("replace", "弁当", "480円", "530円"), "Refused") && has(call("replace", "弁当", "480円", "520円"), "Done"), "asked which one, its name is enough"); fresh();
            b.a[1] = Json::object({{"role", "assistant"}, {"text", "どちらですか？"}}); t.begin("o3", "弁当です", b, Json::array()); check(has(call("replace", "弁当", "480円", "520円"), "Done"), "also if nothing was tried before"); fresh();
            b.a[1] = Json::object({{"role", "assistant"}, {"text", "直しました。"}, {"changes", Json::array()}}); const_cast<Json*>(b.a[1].find("changes"))->a.push_back(Json::object({{"id", "x"}, {"action", "replace"}, {"file", "喫茶.md"}, {"state", "made"}})); t.begin("o3", "弁当です", b, Json::array()); check(!has(call("replace", "弁当", "480円", "520円"), "Done"), "not once the order was carried out"); fresh(); }
        t.begin("o4", "家賃を8万円に直して", none, Json::array()); check(has(call("replace", "喫茶", "家賃: 9万円", "家賃: 8万円"), "Done") && has(get("喫茶.md"), "家賃: 8万円"), "the only one with such a line"); fresh();
        for (const char* w : {"値段を520円にしたら売れるかな？", "「値段を520円にして」って英語で何て言う？", "この文の値段を520円にして。「りんごの値段は100円」", "コロッケの値段を520円にして", "駅裏の弁当の値段を520円にして", "値段を530円にして", "場所を520円にして", "値段はそのままにして"}) { t.begin("o5", w, lunch, Json::array()); check(has(call("replace", "弁当", "480円", "520円"), "Refused") && has(get("弁当.md"), "480円"), std::string("does not mean this: ") + w); }
        yes = true; t.begin("o5", "この文の値段を520円にして。「りんごの値段は100円です」", none, Json::array()); check(has(call("replace", "弁当", "480円", "520円"), "Refused"), "another text is meant, whatever the model thinks"); t.begin("o5", "「480円」を「520円」に", none, Json::array()); check(has(call("replace", "弁当", "480円", "520円"), "Done"), "a quotation out of the note"); fresh(); yes = false;
        check(!VaultTools::elsewhere("3つ目の値段を５２０円に", "値段: 480円\n520円") && VaultTools::elsewhere("値段を7円に", "値段: 480円\n520円"), "numbers of another text");
        t.begin("o6", "値段を520円にして", lunch, Json::array()); check(has(call("replace", "弁当", "値段: 480円\n場所: 駅前", "値段: 520円"), "Refused") && has(call("replace", "弁当", "480円", "520円(特売)"), "Refused"), "nothing else goes or comes with it"); fs::remove(vault / fs_path("弁当.md")); fs::remove(vault / fs_path("喫茶.md"));
        t.begin("o7", "ありがとう", none, Json::array()); check(has(call("replace", "3", "京都", "大阪"), "Refused, nothing") && has(call("replace", "3", "京都", "大阪"), "Refused again"), "refused twice: it is told to stop trying");
        // an overview, and a link to one line; both unasked, too, as they only add
        t.begin("c7", "旅の目次がほしい", before, Json::array()); fs::create_directories(vault / fs_path("旅")); put("旅/京都.md", "寺\n\n庭が静か\n"); told = 0; check(has(call("map", "旅", "", ""), "Done") && has(get("目次/旅の目次.md"), "- [[京都]]\n") && told == 1 && has(seen, "「旅の目次」を作るか新しくする") && has(call("map", "旅/", "", ""), "up to date"), "an overview", get("目次/旅の目次.md"));
        check(has(call("create", "旅/奈良", "", "鹿"), "Done") && has(get("目次/旅の目次.md"), "- [[奈良]]\n"), "it follows a new note", get("目次/旅の目次.md"));
        const std::string line = call("link", "旅/京都", "庭が", "旅/奈良"); check(has(line, "[[京都#^") && has(get("旅/奈良.md"), "\n- [[京都#^") && has(get("旅/京都.md"), "庭が静か ^"), "a link to a line, in another note", line + get("旅/奈良.md")); const std::string same = get("旅/京都.md"); check(has(call("link", "旅/京都", "静か", ""), "[[京都#^") && get("旅/京都.md") == same, "and for the answer; the line has its name already"); check(has(call("link", "旅/京都", "海", ""), "Error") && has(call("map", "海", "", ""), "Error"), "nothing there"); const size_t before_these = t.all(1).a.size();
        // what the program keeps by itself
        Kept k; k.note = "健康"; k.heading = "体質"; k.text = "えびのアレルギー"; keep(t.edit(), notes, k, "c1"); check(has(get("健康.md"), "## 体質\nえびのアレルギー") , "kept in a new note", get("健康.md")); check(has(fails([&] { keep(t.edit(), notes, k); }), "already"), "once only");
        k.text = "歯医者に電話"; k.task = true; k.heading = ""; keep(t.edit(), notes, k); check(has(get("健康.md"), "- [ ] 歯医者に電話"), "as a task"); k.note = ""; k.day = Notes::today(); keep(t.edit(), notes, k); check(t.all(1).a.size() == before_these + 3, "in the daily note");
        for (const char* s : {"パスワードはhunter22", "カードは4111 1111 1111 1111", "sk-Ab3dEf6hIj9kLmN0pQr5tUv8x"}) { k.text = s; check(has(fails([&] { keep(t.edit(), notes, k); }), "secret"), std::string("no secret: ") + s); } check(!looks_secret("電話は06-5544-7788、予約は2026-12-27 15:00"), "a telephone number is none");
    }
    for (const char* q : {"買い物リストに牛乳を足して", "今日のノートに「会議」と書いて", "旅行のノートを消して", "このノートのタグにworkを追加して", "終わっていないタスクを一覧にして", "Add milk to my shopping note"}) check(VaultTools::orders(q), std::string("speaks of a change: ") + q);
    for (const char* q : {"買い物リストに卵を足して", "洗車のタスクを追加して", "タスクが無ければ作って、チェックを入れて", "Add a task to call the bank"}) check(VaultTools::adds(q), std::string("wants something new: ") + q);
    for (const char* q : {"洗車のタスクにチェックを入れて", "印を付けといて", "「見本」と書いてあるタスクを完了にして", "Tick off the task to call the bank"}) check(!VaultTools::adds(q), std::string("does not: ") + q);
    for (const char* q : {"歯医者のタスクを済みにして", "やることの残りは何？", "買い物リストの卵にチェックを付けて", "Mark the plumber task as done", "Which tasks are left?"}) check(VaultTools::of_tasks(q), std::string("only the notes know: ") + q);
    for (const char* q : {"タスク管理アプリのおすすめを教えて", "今の円相場を調べて、タスクを完了にして", "タスクバーの時計が消えた。戻し方は？", "最新のiPhoneを買い物リストに足して", "How do I complete a marathon?", "Windowsのタスクマネージャーで終わらせる方法は？"}) check(!VaultTools::of_tasks(q), std::string("the web may know: ") + q);
    for (const char* q : {"ノートパソコンのおすすめを教えて", "えびのパスタを作りたい", "メモには何がある？", "富士山の高さは？"}) check(!VaultTools::orders(q), std::string("does not: ") + q);
    for (const char* q : {"猫のノートに書いてある薬の名前と量を教えて。", "台所のノートを読んで、いつ何を買ったかを表にして。", "先週追加したタスクはどれ？", "読書のノートを見て、まだ読んでいない本を挙げて", "会議のノートに書いてあることをまとめて", "メモには何がある？", "切符はいつまで？旅のノートを見て。", "健康のノートを要約して", "What did I write about the garden?", "Show me my note on tea", "Make a table of what I planted, from my garden note", "傘はどこで買ったっけ", "庭のノートを読んで", "旅のノートを見せてください", "鍵の場所を教えてくれる？", "車検は", "旅の予算、いくらにしてたっけ"}) check(VaultTools::only_reads(q) && !VaultTools::orders(q), std::string("only reads: ") + q);
    for (const char* q : {"旅のノートを読んで、ノートに要点を書き足して", "この週の日記をまとめて、「週のまとめ」という新しいノートにして", "買い物リストに卵を足してくれる？", "猫のノートに書いてある薬を消して", "明日10時に歯医者", "はい、お願い", "パンも", "旅の目次がほしい", "鍵の番号を覚えておいて", "このメモを直せる？", "Can you add milk to my list?", "Read my tea note and write a summary into it", "庭のノートを表にして、ノートに保存して", "昨日書いた日記を消して", "こんにちは", "この本を読んだ", "説明会は来週の火曜", "昨日見ていた映画は面白かった", "鍵を探しているところ", "友達に教えてもらった店はよかった", "Hello"}) check(!VaultTools::only_reads(q), std::string("may write: ") + q);
    std::string a = "一\n" + std::string(3000, 'x') + "\n古い\n", b = "一\n" + std::string(3000, 'x') + "\n新しい\n"; VaultTools::shorten(a, b); check(a.size() < 500 && has(a, "古い") && has(b, "新しい"), "shortened to the changed place"); fs::remove_all(d);
    std::printf(bad ? "%d failed\n" : "all passed\n", bad); return bad != 0;
}
