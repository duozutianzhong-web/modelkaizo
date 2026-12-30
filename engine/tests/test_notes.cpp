#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <thread>

#include "notes.h"
#include "platform.h"

#ifndef _WIN32
#include <csignal>
#include <sys/resource.h>
#endif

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

// Whatever is saved or read: every file that was there is still there as it was, in the vault and beside it.
void nothing_lost(const fs::path& d) {
    const fs::path vault = d / "V", home = d / "home"; Secret me; random_bytes(me.b, 32); std::error_code ec;
    for (const char* f : {"V/a.md", "V/a 2.md", "V/b.md", "V/b/c.md", "V/to/a.md", "V/to/x.txt", "V/.obsidian/app.json", "V/bild.png", "a.md", "to/a.md", "out/o.md"}) put(d / f, std::string(f) + " as it was, a whale\n");
    fs::create_symlink(d / "out" / "o.md", vault / "to" / "link.md", ec); fs::create_symlink(d / "out" / "none.md", vault / "to" / "leer.md", ec); const bool links = !ec;
    auto all = [&] { std::map<std::string, std::pair<std::string, fs::file_time_type>> r; for (auto& e : fs::recursive_directory_iterator(d)) if (const std::string p = utf8(e.path().lexically_relative(d)); e.is_regular_file() && !p.starts_with("home")) r[p] = {all_of(e.path()), e.last_write_time()}; return r; };
    const auto was = all(); auto lost = [&] { const auto now = all(); std::string r; for (auto& [p, x] : was) if (auto i = now.find(p); i == now.end() || i->second != x) r += p + " "; return r; };
    Notes n(utf8(home), me); n.choose(utf8(vault), "to"); n.refresh(); n.search("whale", {}); n.open("a", "x"); n.open("../a", "x"); check(lost().empty() && all().size() == was.size(), "reading changes nothing", lost());
    std::string made; for (const char* t : {"a", "a", "../a", "../../a", "b/c", "/a", "..", "a.md", "link", "leer", "x.txt", "C:\\a", "a/../../b"}) made += n.save(t, "new").str("file") + "\n";
    check(lost().empty(), "saving changes no other file", lost()); bool within = !fs::exists(d / "out" / "none.md"); for (auto& [p, x] : all()) within = within && (was.count(p) || (fs::path(p).parent_path() == fs::path("V/to") && x.first == "new")); check(within && all().size() == was.size() + 13, "what is new is in its folder", made); if (links) check(made.find("to/link 2.md\nto/leer 2.md\n") != made.npos, "a link is something that is there", made);
#ifndef _WIN32
    const auto before = all(); std::signal(SIGXFSZ, SIG_IGN); rlimit old{}; getrlimit(RLIMIT_FSIZE, &old); rlimit small = old; small.rlim_cur = 5000; setrlimit(RLIMIT_FSIZE, &small);  // as if the disk were full
    const std::string e = fails([&] { n.save("a", std::string(100000, 'x')); }); setrlimit(RLIMIT_FSIZE, &old); check(e == kDiskFull && all() == before, "on a full disk no half a note stays, and all others do", e);
#endif
    n.choose("", ""); check(lost().empty() && !fs::exists(home), "nor does it matter when the vault is not wanted any more", lost());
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

std::string titles(const Notes::Found& f) { std::string r; for (auto& x : f.notes) r += (r.empty() ? "" : ",") + x.title; return r; }
bool eventually(const std::function<bool()>& f, double most = 20) { for (const double t = now_s(); now_s() - t < most;) { if (f()) return true; std::this_thread::sleep_for(std::chrono::milliseconds(20)); } return false; }
std::string day(int from_now) { const std::time_t t = std::time(nullptr) + from_now * 86400; char b[20]; std::strftime(b, sizeof b, "%Y-%m-%d", std::localtime(&t)); return b; }

void words() {
    const int t = Notes::day_of("2026-12-26"); using Days = std::vector<std::pair<int, int>>; auto on = [&](const char* q, int a, int e) { const Days d = Notes::days(q, t); std::string s; for (auto& x : d) s += std::to_string(x.first - t) + ".." + std::to_string(x.second - t) + " "; check(std::find(d.begin(), d.end(), std::pair{t + a, t + e}) != d.end(), std::string("the days of ") + q, s); };
    on("今日のノートを要約して", 0, 0); on("昨日の日記", -1, -1); on("一昨日は何をした", -2, -2); on("今週の予定", -5, 1); on("先週の会議", -12, -6); on("2026年12月24日のメモ", -2, -2); on("12月24日のメモ", -2, -2); on("12/24のメモ", -2, -2); on("20261224", -2, -2); on("2026-11", -55, -26); on("11月の売上", -55, -26); on("today's note", 0, 0); on("先月の家計", -55, -26);
    check(Notes::days("東京の人口は3万人", t).empty() && Notes::days("2回の間に5/", t).empty(), "no days"); check(Notes::day_of("x 2026-02-30") == 0 && Notes::day_of("20261226_会議") == t && Notes::day_of("120261226") == 0, "what is a date");
    check(Notes::subjects("私の歯医者の予約はいつ？ 今日のノートから教えて") == std::vector<std::string>{"歯医者", "予約"}, "what a question is about"); check(Notes::subjects("母の好きな花は何？ 買うのは今？") == std::vector<std::string>{"母", "花"}, "words of one sign"); check(Notes::subjects("今夜はさばのスープにしようと思うけど、どうかな？") == std::vector<std::string>{"スープ", "さば"}, "a noun in hiragana"); check(Notes::subjects("これはどうするのがいいと思う？ そのほかにやることは？").empty(), "and what is none"); check(Notes::subjects("What did I write about the Berlin trip in my notes?") == std::vector<std::string>{"Berlin", "trip"}, "in English");
    for (const char* q : {"今日のノートを要約して", "議事録にある決定は", "メモを探して", "what is in my notes about Berlin", "[[計画]]の中身"}) check(Notes::about_notes(q), std::string("speaks of notes: ") + q);
    for (const char* q : {"私の予定は？", "母が好きな花は？", "年末に母はいつ来るって言ってた？", "佐藤さんの誕生日", "東京駅の忘れ物どうなった？", "プロジェクトの締め切りは？", "先週の会議で決まったことは？", "歯医者の予約はいつ？", "うちのルーターが止まったら？", "図書館で借りた本は何？", "家の鍵はどこ？", "田中部長の内線は？", "受付の人が言ってたことは？", "今日のノートを要約して", "ひまわり計画の締め切りは？", "いつだっけ", "When is my appointment?", "What did I decide about the hotel?", "What happened in the meeting?", "前回の結果は？", "行きたい店のリストを出して", "鍵は渡したはず"}) check(Notes::is_own(q), std::string("own: ") + q);
    for (const char* q : {"日本で一番高い山は？", "『雪国』の作者は誰？", "東京の人口は現在何人？", "東京タワーの高さは？", "大谷翔平の年齢は？", "ロキソニンの副作用は？", "ピカチュウの進化先は？", "明日の大阪の天気は？", "今日のニュースは？", "いまの首相は誰？", "皆さんがよく使うアプリは？", "ゴッホの妻は誰？", "3つのうちどれが安い？", "マンハッタン計画はいつ始まった？", "国際会議の多い都市は？", "『私の家』という映画の監督は？", "徳川家康の息子は何人？", "大丈夫の語源は？", "確定申告の締め切りは？", "How tall is the Eiffel Tower?", "Who wrote Hamlet?", "When did World War II end?", "How do I boil an egg?", "What is the population of Japan?"}) check(!Notes::is_own(q), std::string("not own: ") + q);
    for (const char* q : {"今日の天気は？", "最新のニュース", "次の選挙はいつ？", "What movies are out this week?"}) check(Notes::of_now(q) && !Notes::is_own(q), std::string("the world of now: ") + q); for (const char* q : {"去年見た映画の一覧", "今日の予定は？", "トヨタの株価"}) check(!Notes::of_now(q), std::string("not that: ") + q);
    check(Notes::asks_web("次の会議で使う資料の作り方をネットで調べて") && Notes::asks_web("https://example.com/ を要約して") && !Notes::asks_web("先月ネットで買った物は？"), "the web itself is asked for");
    for (const char* q : {"ノートPCのおすすめ", "メモリを増やすには", "what does this footnote mean", "東京の天気"}) check(!Notes::about_notes(q), std::string("does not: ") + q);
}

void reading(const fs::path& d) {
    const fs::path vault = d / fs_path("保管庫"), home = d / "home"; Secret me; random_bytes(me.b, 32); auto one = std::make_unique<Notes>(utf8(home), me);
    put(vault / fs_path("健康/歯医者.md"), "# 歯医者\n次の予約は1月15日の午後3時。担当は [[佐藤先生]]。\n"); put(vault / fs_path("人/佐藤先生.md"), "電話は内線の42番。緑の扉の部屋。\n"); put(vault / fs_path("日記") / fs_path(day(0) + ".md"), "朝は雨。鯖の味噌煮を作った。\n"); put(vault / fs_path("日記") / fs_path(day(-1) + ".md"), "図書館で本を三冊借りた。\n");
    put(vault / "Projects" / "Berlin trip.md", "---\naliases: [Germany]\ntags: [travel]\n---\nThe hotel is near Alexanderplatz. Budget 900 euros.\n"); put(vault / fs_path("家計.md"), "電気代は8200円。\n#節約 したい\n"); put(vault / fs_path("レシピ.md"), "鶏肉と大根の煮物。醤油は大さじ二杯。みょうがは苦手。\n");
    put(vault / ".obsidian" / "x.md", "秘密の設定ヒマラヤ"); put(vault / ".trash" / "y.md", "捨てたヒマラヤ"); put(vault / "z.txt", "ヒマラヤ"); put(vault / fs_path("大きい.md"), "ヒマラヤ" + std::string(2000001, 'x')); put(d / "outside" / "o.md", "外のヒマラヤ");
    std::error_code ec; fs::create_directory_symlink(d / "outside", vault / "out", ec); fs::create_symlink(d / "outside" / "o.md", vault / "o.md", ec);
    one->choose(utf8(vault), ""); auto ask = [&](const std::string& q, std::vector<std::string> l = {}) { return one->search(q, l); }; auto first = [&](const std::string& q, const std::string& title, std::vector<std::string> l = {}) { const std::string s = titles(ask(q, l)); check(s == title || s.starts_with(title + ","), "found for " + q, s); };
    first("歯医者の予約はいつ？", "歯医者"); first("レシピのノート", "レシピ"); first("ノート「家計」の中身は？", "家計"); first("今日のノートを要約して", day(0)); first("昨日の日記には何を書いた？", day(-1)); check(titles(ask("昨日の日記を要約して")) == day(-1), "only those of that day", titles(ask("昨日の日記を要約して"))); first("Where is my hotel in Germany?", "Berlin trip"); first("travelのタグ", "Berlin trip"); first("節約", "家計"); first("煮物の作り方", "レシピ", {"大根 煮物"}); first("鯖はいつ食べた？", day(0));
    const auto f = ask("歯医者の担当の電話"); check(titles(f).find("佐藤先生") != std::string::npos, "a note that the best one points to", titles(f)); check(f.all == 7 && f.read == 7, "how many there are", std::to_string(f.read) + "/" + std::to_string(f.all));
    check(f.out == std::vector<std::string>{"大きい.md"} && one->open("大きい", "").out == f.out && one->open("家計簿", "").out.empty(), "which one is too large to be read");
    { const std::string old = "\x8B\xE0\x8C\xC9\x82\xCC\x94\xD4\x8D\x86\x82\xCD\x8E\xB5\n"; if (readable(old) != old) { put(vault / fs_path("古い.md"), old); one->refresh(); const auto g = ask("金庫の番号は？"); check(titles(g).starts_with("古い") && g.notes[0].excerpts[0] == "金庫の番号は七\n", "one in Shift-JIS", titles(g)); fs::remove(vault / fs_path("古い.md")); one->refresh(); } else std::printf("this system knows no Shift-JIS\n"); }
    for (const char* s : {"caf\xE9 noir", "\xC4rger", "\xFF\xFE" "a", "東京\xFF" "大阪の人口と京都の人口", "普通"}) check(readable(s) == s, "not taken for Shift-JIS", readable(s));
    check(ask("ヒマラヤ").notes.empty() && ask("量子力学の歴史").notes.empty(), "hidden, thrown away, too large, others and outside: none of them", titles(ask("ヒマラヤ"))); check(f.notes[0].url == Notes::link("保管庫", "健康/歯医者.md") && f.notes[0].place == "健康/歯医者.md", "with its address");
    check(one->fit("歯医者の予約はいつ？").sure > 0.9 && one->fit("ブラジルの首都").any == 0 && one->fit("電気自動車の値段").any < 0.3 && one->fit("佐藤さんの誕生日").any >= 0.25, "how much a question is about the notes", std::to_string(one->fit("佐藤さんの誕生日").any));
    { put(vault / fs_path("健診.md"), "身長と体重を測った。\n\nえびのアレルギーがある。\n"); one->refresh(); const auto got = [&] { const auto h = one->must_not_eat(); return h.size() == 1 && h[0].place == "健診.md"; }; check(eventually(got), "what somebody must not eat is found");
      for (const char* q : {"今夜はうどんにしようかな", "手土産はケーキでいいかな？", "What should I cook tonight?"}) check(Notes::about_eating(q), std::string("about eating: ") + q);
      struct Whose { const char* q; bool place; }; for (const Whose& x : {Whose{"妹の町の明日の天気は？", true}, {"明日、母の住んでいる街は雨？", true}, {"主治医の先生の家の近くの駅は？", true}, {"祖母の家の近くの花火大会は？", true}, {"妹はどこに住んでる？", false}, {"函館に住む妹の町の天気は？", false}, {"母の日の贈り物は？", false}, {"東京の明日の天気は？", false}, {"What is the weather in my sister's town?", true}})
          check(Notes::where_he_lives(x.q) == x.place, std::string("whether it asks about a place it does not name: ") + x.q);
      {   const fs::path at = d / "guessed", v = at / "v"; fs::create_directories(v); fs::create_directories(at / "h"); const auto put = [&](const char* name, const std::string& s) { std::ofstream(v / fs_path(name), std::ios::binary) << s; };  // the model adds words of its own to the search, and one is the name of another note
          put("部活.md", "柏木の成績が上がった。戦績は5勝2敗\n倉橋、来週から復帰\n"); put("仕事.md", "長谷川から連絡。見積もりは金曜\n松本に5千円貸した。\n"); put("旅.md", "松山に2泊、道後温泉\n"); put("買い物.md", "本田の車を見に行く\n"); Notes n(utf8(at / "h"), me); n.choose(utf8(v), "");
          const auto first_of = [&](const char* q, std::vector<std::string> words) { std::string t; eventually([&] { const auto f = n.search(q, words); t = f.notes.empty() ? "" : f.notes[0].title; return !t.empty(); }); return t; };
          check(first_of("柏木って最近どう？", {"柏木", "柏木 最近", "柏木 仕事"}) == "部活", "a name that only the model said does not push out what was asked", first_of("柏木って最近どう？", {"柏木", "柏木 最近", "柏木 仕事"}));
          put("同級生.md", "小島健太、同級生。電話は夜\n森が怒っていた。理由は遅刻\n"); n.refresh(); check(eventually([&] { return n.fit("森が怒っていた理由は？").any > 0; }) && n.fit("森ってどうしたんだっけ？").any > 0, "a surname of one sign with って behind it", std::to_string(n.fit("森ってどうしたんだっけ？").any));
          { const auto l = Notes::subjects("パンを買ってどうするの？"); check(std::find(l.begin(), l.end(), "買") == l.end(), "but no verb"); }
          check(first_of("仕事の連絡は？", {"仕事 連絡"}) == "仕事" && first_of("それはいつ？", {"仕事"}) == "仕事", "a name that was asked for still comes first"); }
      {   const fs::path at = d / "her", v = at / "v"; fs::create_directories(v); fs::create_directories(at / "h"); const auto put = [&](const char* name, const std::string& s) { std::ofstream(v / fs_path(name), std::ios::binary) << s; }; put("家族.md", "妹の真理子は函館に住む。\n"); put("買い物.md", "- 牛乳\n- 卵\n");
          Notes m(utf8(at / "h"), me); m.choose(utf8(v), "to"); m.refresh(); for (int i = 0; i < 100 && m.search("妹", {}).notes.empty(); i++) std::this_thread::sleep_for(std::chrono::milliseconds(50));
          for (auto p : {Notes::PATIENT, Notes::ASIDE}) for (const std::vector<std::string>& w : {std::vector<std::string>{}, {"妹 町 天気", "妹の町の場所と明日の天気"}, {"明日 天気 予報"}}) { const auto f = m.search("妹の町の明日の天気は？", w, {}, p); check(f.notes.size() == 1 && f.notes[0].title == "家族", "the note on her is found beside words that no note has"); }
          check(m.search("東京の明日の天気は？", {"東京 天気"}, {}, Notes::ASIDE).notes.empty(), "and not without her"); }
      check(Notes::names_one_of("卵を使い切りたい", "# 健康\n卵アレルギーがある。\n水曜はジム") && !Notes::names_one_of("水曜はジムに行ける？", "# 健康\n卵アレルギーがある。\n水曜はジム"), "so is a question that names it");
      fs::remove(vault / fs_path("健診.md")); one->refresh(); check(eventually([&] { return one->must_not_eat().empty(); }), "and nothing else is taken for it"); }
    for (const char* q : {"回転寿司に誘われた。何を頼もう？", "今夜の献立を考えて", "Which tapas should I order?"}) check(Notes::about_eating(q), q); for (const char* q : {"富士山の高さは？", "The border town", "Pythonでリストを逆順にする方法"}) check(!Notes::about_eating(q), q);
    { const auto h = one->hint("今度はみょうがのスープを作ろうと思う"); check(h.size() == 1 && h[0].place == "レシピ.md" && one->hint("富士山の高さは？").empty() && one->hint("これはどうかな？").empty(), "one that shares a rare word, and else none"); }
    one->leave_out({"レシピ.md"}); check(one->hint("今度はみょうがのスープを作ろうと思う").empty() && [&] { for (auto& n : one->search("みょうがのスープ", {}).notes) if (n.place == "レシピ.md") return false; return true; }() && one->open("レシピ", "").notes.size() == 1, "a note made of this conversation is only opened by name"); one->leave_out({});
    for (const char* s : {"私は東京の本社の会長室にいる", "私の秘書が入ってくる", "続きを書いて"}) check(Notes::in_story({"社長が主人公の物語を書いて"}, s) && !Notes::in_story({"明日の天気は？"}, s), std::string("in a story: ") + s);
    {   std::string set = "【設定】\n主人公は海運会社の会長、瀬名。\n"; for (int i = 0; i < 60; i++) set += "秘書の三崎は会長の予定と日記を預かる。今日の会議のメモも三崎が持つ。\n";
        check(Notes::in_story({}, set + "この設定で物語を書いて。話に要らないことは書かないで") && Notes::in_story({}, "次の設定で小説を書いて。\n" + set) && Notes::in_story({}, set + "瀬名が港で少年に会う話を書いて"), "a long setting is not the wish, whatever stands in it");
        for (const char* s : {"続きを書いて", "書き直して", "もっと長く書き直して。瀬名は俺と言う", "話に要らないことは書かないで"}) check(Notes::in_story({set + "この設定で物語を書いて"}, s), std::string("and on: ") + s);
        check(!Notes::in_story({}, set + "これをノートに保存して") && !Notes::in_story({}, set + "三崎は誰？"), "but not everything behind one is a story"); }
    check(Notes::in_story({}, "魔法使いの役になりきって話して") && !Notes::in_story({"短い小説を書いて"}, "私の歯医者の予約は何時だっけ？") && !Notes::in_story({"短い小説を書いて"}, "ノートに保存して"), "but not a question of one's own");
    for (const char* s : {"本番はいつ？", "名前を教えて", "いくらだったかな", "何時だった？", "見せてください", "What is the rent?"}) check(Notes::only_asks(s), std::string("only asks: ") + s);
    for (const char* s : {"直してくれる？", "9千円に上げといて", "黒にして", "変更をお願い", "消してもらえますか？", "5株に増やして", "続きを書いて"}) check(!Notes::only_asks(s), std::string("wants something done: ") + s);
    {   const std::string tale = "竜を拾う少年の話を書いて\n少年は浜で竜を拾った。王の兵が三人来た。竜の名前はソラ。\n";
        for (const char* s : {"歯医者の予約はどうなってる？", "電気代はいくら？", "大根の煮物は醤油をどれだけ入れる？", "歯医者の担当を山口に改めて", "電気代を9000円に書き換えてくれる？"}) check(one->leaves(tale, s, false), std::string("of the notes, not of the story: ") + s);
        for (const char* s : {"続きを書いて", "竜は何歳？", "王の兵を五人にして", "主人公の名前を変えて", "結末を悲しくして", "少年が歯医者へ行く", "もっと長くして"}) check(!one->leaves(tale, s, false), std::string("of the story: ") + s);
        {   const std::string own = "井上 直子さん。電話は昼まで\n担任は岡先生。妹の千夏は松江に住む。担当: 倉橋\n蒼鷹は新しい倉庫の計画の名前。\nMy dentist is Moreau.\n";
            for (const char* x : {"井上", "直子", "千夏", "倉橋", "Moreau"}) check(Notes::names(own, x) == Notes::PERSON, std::string("somebody of his own: ") + x); check(Notes::names(own, "蒼鷹") == Notes::PROJECT, "his project");
            const std::string world = "京都へ2泊。ピアノの練習。材料: 豚肉、玉ねぎ\n動物病院に電話。桃太郎を読む。母は医者に行く。RTX 5090 を買う。税理士に聞く\n妹の千夏は松江に住む。取引先の名前: トヨタ。母のピアノは古い。開成高校の文化祭。娘の宿題\n宿: 帝国ホテル\n息子は炭治郎くんが大好き。美容師さんに聞く。羽生結弦さんのファン。花屋さんへ。取引先は東雲工業。\n";
            for (const char* x : {"京都", "ピアノ", "豚肉", "動物病院", "桃太郎", "医者", "5090", "RTX", "税理士", "松江", "トヨタ", "開成高校", "宿題", "帝国ホテル", "炭治郎", "羽生結弦", "美容師", "花屋", "東雲工業"}) check(Notes::names(world, x) == Notes::WORLD, std::string("of the world: ") + x); }
        for (const char* n : {"柏木さんの新曲を聴いた。", "柏木さんの成績が上がった。", "柏木さんの成績を保護者に送る。", "柏木さんの新刊、同人誌の即売会で。", "文化祭の劇は柏木さんが主演する。", "柏木さんの試合を見に行く。", "柏木さんの歌、よかった。", "柏木さんが好き。", "柏木さんは大リーグを毎朝見ている。"}) check(Notes::names(n, "柏木") == Notes::PERSON, std::string("a friend sings, a pupil has marks: ") + n);
        check(Notes::names("柏木さんの大ファン。", "柏木") == Notes::WORLD, "but nobody is a fan of a neighbour");
        for (auto& [n, w] : std::vector<std::pair<const char*, const char*>>{{"柏木の成績が上がった。戦績も", "柏木"}, {"- 柏木: 数学が苦手", "柏木"}, {"今日は倉橋、田代と飲んだ", "田代"}, {"柏木健太、同級生。", "柏木"}, {"柏木健太、同級生。", "柏木健太"}, {"柏木は将棋の試合で勝った", "柏木"}, {"松本に5千円貸した。\n松本は先月転職した", "松本"}, {"小島\n090に電話", "小島"},
                {"森が怒っていた", "森"}, {"望月は新曲を書いた。望月とライブ", "望月"}, {"上田は新車を買った", "上田"}, {"山口と飲みに行く", "山口"}, {"佐々木、来週面談", "佐々木"}, {"長谷川から連絡", "長谷川"}}) check(Notes::names(n, w) == Notes::PERSON, std::string("somebody without a title: ") + n);
        for (auto& [n, w] : std::vector<std::pair<const char*, const char*>>{{"松本に2泊。松本城を見る", "松本"}, {"大谷選手の試合を見た", "大谷"}, {"大谷翔平の本を読んだ", "大谷翔平"}, {"石川と富山を回る", "石川"}, {"藤原家の歴史を読む", "藤原"}, {"藤井九段の棋譜", "藤井"}, {"森を歩く", "森"}, {"推しは桜井、歌がうまい", "桜井"}, {"# 登場人物\n柏木は探偵。相棒は倉橋", "柏木"}, {"本田の車を見に行く", "本田"},
                {"川崎が鹿島を破った", "川崎"}, {"福島は桃の産地", "福島"}, {"高島屋で買い物", "高島"}, {"田中町の歯医者", "田中"}, {"伊藤園のお茶", "伊藤"}, {"会議は水曜。資料を送る", "会議"}, {"渋谷で飲み会", "渋谷"}, {"成田から出発", "成田"}, {"泉の水がきれい", "泉"}}) check(Notes::names(n, w) == Notes::WORLD, std::string("nobody he knows: ") + n);
        for (const char* q : {"ネットでも調べて", "ウェブで検索して", "ネットで詳しく調べてください", "Search the web"}) check(Notes::only_web(q), std::string("the web for the question before: ") + q);
        for (const char* q : {"進めろ", "進めて", "続けて", "続けろ。", "はい、お願いします", "やれ", "そのまま進めてください", "いいよ、続けて", "go on", "OK"}) check(Notes::only_on(q), std::string("the order before: ") + q);
        for (const char* q : {"妹の誕生日は？", "表を作って", "続きを書いて", "話を進めて", "それは何？", ""}) check(!Notes::only_on(q), std::string("something else: ") + q);
        for (const char* q : {"京都の宿をネットで調べて", "調べて", "ネットの速度を調べて"}) check(!Notes::only_web(q), std::string("names something itself: ") + q);
        for (const char* q : {"その車の燃費はどれくらい？", "そこの定休日はいつ？", "じゃあ、あの店は日曜もやってる？", "その病院って駐車場ある？", "そこまで電車で何分？", "What is its mileage?", "When does that shop close?"}) check(Notes::points_at(q), std::string("it points at a thing: ") + q);
        for (const char* q : {"その人に贈る退職祝いの相場は？", "その日の東京の天気は？", "プリウスの燃費は？", "そのまま食べられる野菜は？", "そのほかの方法は？", "そこそこ安い宿は？", "What is the mileage of a Prius?"}) check(!Notes::points_at(q), std::string("it points at nothing: ") + q);
        bool home = false; for (const char* q : {"うちから東京駅までどれくらいかかる？", "家の近くのラーメン屋を教えて", "自宅から一番近い空港は？", "How long is it from my home to Tokyo station?"}) check(Notes::from_here(q, home) && home, std::string("from home: ") + q);
        for (const char* q : {"ここから一番近い空港までの行き方は？", "近くのおすすめのカフェは？", "この辺で安い宿は？", "Is there a pharmacy near me?"}) check(Notes::from_here(q, home) && !home, std::string("from here: ") + q);
        for (const char* q : {"京都駅から清水寺までどれくらいかかる？", "京都の近くの温泉は？", "家から出られない日の過ごし方は？", "家の近況を伝える手紙の書き方", "家賃の相場は？", "ここから先の展開は？", "渋谷駅の近くのカフェは？", "東京から大阪まで何時間？", "清水寺の最寄り駅は？", "画家の近代の作品は？"}) check(!Notes::from_here(q, home), std::string("it says where, or asks no way: ") + q);
        for (const char* q : {"今そこの天気は？", "その近くでおいしい店は？", "5月のそのあたりの見どころを調べて", "What is the weather there today?"}) check(Notes::points_there(q), std::string("a place named before: ") + q);
        for (const char* q : {"その人に贈る退職祝いの相場は？", "そこそこ安い宿は？", "京都の近くの温泉は？", "Is there a train?"}) check(!Notes::points_there(q), std::string("no such place: ") + q);
        for (const auto& [q, w] : std::vector<std::pair<std::string, std::string>>{{"水やりは何時だった？", "水やり"}, {"窓ふきを忘れてた", "窓ふき"}, {"次の草むしりはいつ？", "草むしり"}}) { const auto l = Notes::subjects(q); check(std::find(l.begin(), l.end(), w) != l.end(), "what is done with a thing is a word: " + w); }
        for (const char* q : {"代わりはある？", "私たちは何をする？", "安いのはどれ？"}) check(Notes::subjects(q).empty(), std::string("no subject in it: ") + q);
        for (const char* q : {"主治医の出身大学はどこ？", "妹の電話番号は？", "大家さんの名前は？", "車のナンバーを教えて", "販売店の担当者の電話番号は？", "旅行の予約番号は？", "行きつけの喫茶店の店主は誰？", "What is my dentist's name?"}) check(Notes::asks_who(q), std::string("no web knows it: ") + q);
        for (const char* q : {"母の誕生日プレゼントは何がいい？", "いつもの頭痛薬のおすすめの名前は？", "織田信長の妹の名前は？", "日本の首相は誰？", "税理士に頼むといくらかかる？", "車の番号の変更はどこでできる？", "車検の費用の相場は？", "妹の電話番号をネットで調べて", "Who is the president?"}) check(!Notes::asks_who(q), std::string("the world may know it: ") + q);
        check(one->leaves(tale, "ほかには？", true) && !one->leaves(tale, "ほかには？", false), "and on with what was asked last"); }
    check(one->fit("午後").any > 0.9 && one->fit("午後").sure == 0, "a word that is somewhere in a note says little");
    // Where the answer to a question may be looked for: a title of a note, and who is spoken of in one, are as good as signs of the user's own life.
    put(vault / fs_path("富士山.md"), "8月に登った。\n"); put(vault / fs_path("連絡.md"), "鈴木さんと大谷翔平さんに電話した。東京で会う。\n"); one->refresh(); eventually([&] { return one->fit("富士山").named; });
    auto where = [&](const char* q, const char* words = "") { const int w = one->where(q, words); return std::string(w == Notes::FIRST ? "first" : "anywhere"); };
    for (const char* q : {"富士山の高さは？", "大谷翔平の年齢は？", "鈴木の電話番号は？", "佐藤さんの誕生日", "東京駅の忘れ物どうなった？", "プロジェクトの締め切りは？", "歯医者の代金はいくら？", "ノートに東京の人口はある？"}) check(where(q) == "first", std::string("first in the notes: ") + q, where(q));
    for (const char* q : {"日本で一番高い山は？", "雪国の作者は誰？", "東京の人口は現在何人？", "東京タワーの高さは？", "イチローの年齢は？", "ロキソニンの副作用は？", "ピカチュウの進化先は？", "いまの首相は誰？", "富士山の高さをネットで調べて", "How tall is the Eiffel Tower?"}) check(where(q) == "anywhere", std::string("as without notes: ") + q, where(q));
    put(vault / fs_path("英語.md"), "毎朝ニュースを聞く。\n"); one->refresh(); check(eventually([&] { return where("ニュースはいつ聞く？") == "first"; }) && where("最新のニュース") == "anywhere", "no note tells the news of today"); fs::remove(vault / fs_path("英語.md"));
    auto general = [&](const char* q, const char* words = "") { const auto w = one->where(q, words, true); return std::string(w == Notes::FIRST ? "first" : "anywhere"); };  // as when the model finds it to be of the world
    check(general("富士山の火口の直径と標高は？") == "anywhere" && where("富士山の火口の直径と標高は？") == "first" && general("富士山の高さは？") == "first", "the name of a note alone does not count for what is known to be general", general("富士山の火口の直径と標高は？") + " " + general("富士山の高さは？"));
    for (const char* q : {"大谷翔平の年齢は？", "鈴木の電話番号は？", "私の富士山の写真は？"}) check(general(q) == "first", std::string("but this: ") + q, general(q));
    check(where("鶏肉と大根は何分煮る？") == "first" && where("ノートとネットで調べて") == "first", "first in the notes"); check(where("日本で一番高い山は？", "富士山 標高") == "first" && where("日本で一番高い山は？", "日本 最高峰 標高") == "anywhere", "what the model would search for counts, too");
    fs::remove(vault / fs_path("富士山.md")); fs::remove(vault / fs_path("連絡.md")); one->refresh(); eventually([&] { return !one->fit("富士山").named; }); check(where("大谷翔平の年齢は？") == "anywhere", "until the note is gone");
    check(titles(one->open("家計", "x")) == "家計" && titles(one->open("[[berlin trip]]", "x")) == "Berlin trip" && titles(one->open("健康/歯医者.md", "x")) == "歯医者", "opened by name");
    for (const char* p : {"../outside/o", "../outside/o.md", "/etc/passwd", "C:\\Windows", ".obsidian/x", "out/o", "z.txt"}) check(one->open(p, "x").notes.empty(), std::string("not opened: ") + p);
    // changed, new, renamed and deleted
    put(vault / fs_path("家計.md"), "ガス代は3100円になった。\n"); fs::remove(vault / fs_path("レシピ.md")); fs::rename(vault / fs_path("健康/歯医者.md"), vault / fs_path("健康/通院.md")); put(vault / fs_path("新しい.md"), "ペンギンを見た。\n");
    std::this_thread::sleep_for(std::chrono::milliseconds(20)); one->refresh(); first("ガス代", "家計"); check(ask("電気代の8200円").notes.empty(), "what was changed is forgotten", titles(ask("電気代の8200円"))); check(titles(ask("大根の煮物")).empty(), "what was deleted, too"); first("予約の午後", "通院"); first("ペンギン", "新しい");
    // on the disk
    std::string all; int files = 0; for (auto& e : fs::recursive_directory_iterator(home)) if (e.is_regular_file()) { all += all_of(e.path()); files++; } check(files >= 3 && all.find("歯") == std::string::npos && all.find("Berlin") == std::string::npos && all.find("ガス") == std::string::npos, "nothing of it as text on the disk", std::to_string(files));
    one = std::make_unique<Notes>(utf8(home), me); check(titles(one->search("ペンギン", {})) == "新しい", "after a new start");
    one.reset(); for (auto& e : fs::directory_iterator(home / ".notes-index")) { std::string s = all_of(e.path()); s[s.size() / 2] ^= 1; std::ofstream(e.path(), std::ios::binary) << s; }
    one = std::make_unique<Notes>(utf8(home), me); check(eventually([&] { return titles(one->search("ペンギン", {})) == "新しい"; }), "damaged, it is made anew");
    one->choose("", ""); check(!fs::exists(home / ".notes-index") && !fs::exists(home), "nothing stays when no vault is wanted"); check(!fails([&] { one->search("ペンギン", {}); }).empty(), "and nothing is read");
}

// Notes of about 3 KB. MANY: how many
void many(const fs::path& d) {
    const int n = std::getenv("MANY") ? std::atoi(std::getenv("MANY")) : 5000; const char* const parts[] = {"会議", "予算", "計画", "旅行", "写真", "料理", "家族", "開発", "設計", "試験", "報告", "天気", "散歩", "音楽", "映画", "読書", "健康", "運動", "掃除", "買物", "server", "project", "meeting", "budget", "design"}; uint32_t x = 1; auto next = [&] { x ^= x << 13; x ^= x >> 17; x ^= x << 5; return x; };
    const fs::path vault = d / "many"; for (int i = 0; i < n; i++) { std::string s = "# 記録" + std::to_string(i) + "\n"; for (int k = 0; k < 40; k++) { for (int j = 0; j < 6; j++) s += std::string(parts[next() % 25]) + (j % 2 ? "の" : "は"); s += "番号" + std::to_string(next() % 100000) + "。\n"; } put(vault / std::to_string(i % 97) / fs_path("記録" + std::to_string(i) + ".md"), s); }
    put(vault / "5" / fs_path("探し物.md"), "合鍵は青い缶の中にある。\n"); Secret me; random_bytes(me.b, 32); const double before = (double)rss_bytes(); double most = before, t = now_s(); Notes one(utf8(d / "home2"), me); one.choose(utf8(vault), "");
    check(eventually([&] { most = std::max(most, (double)rss_bytes()); return one.fit("合鍵の缶").any > 0.9; }, 300), "a note among many"); Notes::Found f; eventually([&] { most = std::max(most, (double)rss_bytes()); f = one.search("合鍵はどこの缶？", {}); return f.read == n + 1; }, 300); const double built = now_s() - t;
    t = now_s(); f = one.search("合鍵はどこの缶？", {}); const double found = now_s() - t; check(titles(f) == "探し物" && found < 1, "found", titles(f)); one.search("会議の予算と計画の報告", {"meeting budget project", "設計 試験 開発"}); most = std::max(most, (double)rss_bytes());
    put(vault / "5" / fs_path("探し物.md"), "合鍵は赤い箱の中にある。\n"); t = now_s(); one.refresh(); f = one.search("合鍵はどこの箱？", {}); const double changed = now_s() - t; check(f.notes.size() == 1 && f.notes[0].excerpts[0].find("赤い箱") != std::string::npos, "one of them changed");
    uint64_t disk = 0; for (auto& e : fs::directory_iterator(d / "home2" / ".notes-index")) disk += e.file_size(); std::printf("     %d notes: read in %.1f s, a search %.0f ms, after a change %.0f ms, %.0f MB of RAM more, %.0f MB on the disk\n", n + 1, built, found * 1e3, changed * 1e3, (most - before) / 1e6, double(disk) / 1e6);
#ifndef __SANITIZE_ADDRESS__  // which keeps what was given back
    check(most - before < 50e6, "within 50 MB of RAM");
#endif
}

int main() {
    const fs::path d = fs::temp_directory_path() / ("mk_notes_" + std::to_string((long long)(now_s() * 1e6))); fs::create_directories(d);
    names(); words(); saving(d / "saving"); nothing_lost(d / "lost"); list(d / "list"); reading(d / "reading"); many(d);
    std::error_code ec; fs::remove_all(d, ec); std::printf(bad ? "%d FAILED\n" : "all passed\n", bad); return bad != 0;
}
