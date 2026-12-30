// The parts of the web search that need no network: reading answers, choosing passages, running programs. With an argument: a real search.
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

#include "chat.h"
#include "json.h"
#include "pack.h"
#include "platform.h"
#include "search_need.h"
#include "source_numbers.h"
#include "script.h"
#include "web_search.h"

using namespace mk;
static int bad = 0;
static void check(bool ok, const char* what) { std::printf("%s %s\n", ok ? "ok  " : "FAIL", what); bad += !ok; }
static bool throws(const std::string& s) { try { WebSearch::parse(s); return false; } catch (const std::runtime_error&) { return true; } }

int main(int n, char** v) {
    const std::string answer = R"J({"jsonrpc":"2.0","id":1,"result":{"content":[{"type":"text","text":"{}"}],"structuredContent":{"results":[{"url":"https://a.example/x","title":"A","publish_date":"2026-01-02","excerpts":["one\ntwo"]},{"url":"javascript:alert(1)","title":"B","excerpts":["bad"]},{"url":"https://c.example/","title":null,"publish_date":null,"excerpts":[]}]}}})J";
    { const auto r = WebSearch::parse(R"({"result":{"structuredContent":{"results":[{"url":"https://a.example/","title":"桜木カナ | 星の船 Wiki","excerpts":["## 性格\n泣き虫。\n## 性格の変化\n性格"]},{"url":"https://b.example/","title":"キャラ一覧 | 星の船","excerpts":["## 性格"]},{"url":"https://c.example/","title":"カナの紹介 | 星の船","excerpts":["## 性格"]}]}}})");
      check(r.size() == 3 && r[0].excerpts[0] == "## 桜木カナの性格\n泣き虫。\n## 性格の変化\n性格" && r[1].excerpts[0] == "## 性格" && r[2].excerpts[0] == "## 性格", "whose character a heading means on a page about one"); }
    { const auto r = WebSearch::parse(R"({"result":{"structuredContent":{"results":[{"url":"https://a.example/","title":"【星の船】桜木カナの名言セリフ・アオイ戦","excerpts":["## 名言セリフ\n### 名言3：もういい\nアオイに言う。\n名言3は人気。"]},{"url":"https://b.example/","title":"名言集","excerpts":["### 名言1：x"]}]}}})");
      check(r.size() == 2 && r[0].excerpts[0] == "## 名言セリフ\n### 桜木カナの名言3：もういい\nアオイに言う。\n名言3は人気。" && r[1].excerpts[0] == "### 名言1：x", "whose words a heading cites is said in it"); }
    for (const std::string& s : {answer, "event: message\ndata: " + answer + "\n\n"}) { const auto r = WebSearch::parse(s); check(r.size() == 1 && r[0].url == "https://a.example/x" && r[0].date == "2026-01-02" && r[0].excerpts.at(0) == "one\ntwo", "an answer is read, other addresses than web pages are left out"); }
    check(throws("<html>") && throws(R"({"jsonrpc":"2.0","id":1,"error":{"code":-32000,"message":"no"}})") && throws(R"({"result":{"isError":true,"content":[{"type":"text","text":"no"}]}})"), "errors are reported");
    { const auto r = WebSearch::parse(R"({"result":{"structuredContent":{"results":[{"url":"https://a.example/)" + std::string(3000, 'x') + R"(","title":"A","excerpts":["one"]},{"url":"https://b.example/","title":")" + [] { std::string s; for (int i = 0; i < 100; i++) s += "東"; return s; }() + R"(","excerpts":["two"]}]}}})"); check(r.size() == 1 && r[0].url == "https://b.example/" && r[0].title.size() == 198, "endless addresses are left out, long titles cut between two characters"); }
    {   // One token for each byte is enough here.
        PackDir d; d.texts["tokenizer"] = "llama"; for (int i = 0; i < 256; i++) { char b[8]; std::snprintf(b, sizeof b, "<0x%02X>", i); d.tokens.push_back(b); d.token_types.push_back(6); d.token_scores.push_back(0); } Tokenizer tok; tok.init(d);
        auto keep = [&](std::vector<std::string> pages, const std::string& q, int most) { std::vector<WebSource> s; for (auto& p : pages) s.push_back({"https://" + std::to_string(s.size()) + ".example/a", "Page", "", {p}}); return condense(tok, s, q, most, 1); };
        auto has = [](const std::string& s, const std::string& w) { return s.find(w) != std::string::npos; }; std::string rows = "| 都道府県 | 最低賃金 |\n|---|---|\n", talk;
        for (int i = 0; i < 40; i++) { rows += "| 県" + std::to_string(i) + " | " + std::to_string(900 + i) + "円 |\n"; talk += "この文は天気の話で、質問とは関係がありません。"; }
        const std::string row = keep({talk + "\n\n" + rows + "| 東京 | 1，234円 |\n"}, "東京の最低賃金はいくら？", 300); check(has(row, "都道府県: 東京 | 最低賃金: 1，234円") && !has(row, "天気"), "a row of a table is kept with its header");
        const std::string pdf = keep({"### The bank met on Friday.\n### It raised the rate to 1.5 percent.\n### Two members voted against it.\n"}, "To how many percent was the rate raised?", 400); check(has(pdf, "1.5 percent") && has(pdf, "Two members"), "lines that are all marked as headings are text");
        check(has(keep({"The tower is 634 metres tall."}, "高さは？", 200), "634"), "a page in another language than the question is not thrown away");
        std::string all; for (int i = 0; i < 300; i++) all += "Sentence number " + std::to_string(i) + " about the tower and its height of " + std::to_string(i) + " metres.\n\n"; const size_t n1 = keep({all, all, talk}, "height of the tower", 700).size(); check(n1 > 400 && n1 < 800, "as much is kept as was allowed");
        std::vector<WebSource> twice{{"https://a.example/", "A", "", {"The tower is 634 metres tall.\n\nIt was opened in 2012 after four years of work."}, 3}, {"https://b.example/", "B", "", {"The tower stands in Sumida."}}};
        const std::string more = condense(tok, twice, "How tall is the tower?", 400, 7, "[3] A | a.example\nThe tower is 634 metres tall."); check(!has(more, "634") && has(more, "[3] A") && has(more, "2012") && has(more, "[7] B"), "what was shown before is left out, a page keeps its number");
        // Pages about several persons: what is said of one never stands under another.
        const std::string filler = [] { std::string s; for (int i = 0; i < 12; i++) s += "She wears a blue coat on day " + std::to_string(i) + ". "; return s; }();
        const std::string cast = keep({"# Season 2\n## Characters\n### Anna\nShe has red hair and fears water.\n### Ben\nHe has green eyes.\n...\nLikes to cook on Sundays with friends.\n\n**Cora**\n\nShe plays the violin at night."}, "Characters of the story", 900);
        check(has(cast, "# Season 2 > Characters > Anna\nShe has red hair") && has(cast, "# Season 2 > Characters > Ben\nHe has green") && has(cast, "…\n# Page\nLikes to cook") && has(cast, "# Cora\nShe plays"), "every passage stands under all its headings, after a gap under the page's title");
        check(has(keep({"Dora: " + filler + "She owns a sailing boat."}, "Who owns a sailing boat?", 500), "# Dora\n"), "the rest of a long entry keeps its name");
        check(has(keep({"| Name | Age | Town |\n|---|---|---|\n| Anna | 17 | Kiel |\n...\n| Ben | 19 | Bonn |\n| Cora | 21 | Ulm |"}, "How old is Ben?", 300), "Name: Ben | Age: 19 | Town: Bonn"), "a table that goes on after a gap keeps its columns");
        check(has(keep({"Date of the change:\n\n" + talk.substr(0, 60) + "\n\n1 October 2026 it is, for all."}, "date of the change", 400), "change:\n" + talk.substr(0, 60)), "a label stays with what follows it");
        const std::string form = keep({"## アンナ\n年齢：17歳の少女\n### 二人称\nあなた、君、お前、名前、名字、師匠、様など\n## ベン\n年齢：19歳の少年\n## コラ\n年齢：21歳、彼女の口癖は「さあ」\n"}, "アンナの口調", 400); check(has(form, "17歳") && !has(form, "お前"), "a list of all choices is nobody's way of speaking");
        std::string nine = "# The nine\n"; for (const char* n : {"Anna", "Ben", "Cora", "Dan", "Eva", "Finn", "Gus", "Hugo", "Ida"}) nine += std::string("## ") + n + "\n" + n + " is 17 years old. She sings in the choir of the village on the hill, and her brother keeps bees there.\n\nOn " + n + "'s birthday she likes to walk along the river with an old friend.\n\n";
        const std::string everyone = keep({nine}, "Tell me about each of the nine", 1700), few = keep({nine}, "Tell me about each of the nine", 250), short_of = keep({nine}, "Tell me about each of the nine", 600); int there = 0, told = 0; for (const char* n : {"Anna", "Ben", "Cora", "Dan", "Eva", "Finn", "Gus", "Hugo", "Ida"}) { there += has(everyone, std::string("【") + n + "】"); told += has(few, n); }
        check(there == 9 && !has(everyone, "Left out") && has(everyone, "(Every person and heading that was found on this page is above.)") && told == 9 && has(few, "(Left out here for want of room: "), "everybody of a list is shown, or named as left out");
        std::string six; for (const char* n : {"安奈", "文太", "千代", "大吉", "英子", "福助", "銀次", "花子"}) six += std::string("## ") + n + "\n年齢：17歳\n" + (std::string("安奈大吉").find(n) == std::string::npos ? "騎士団の騎士の一人で、村の外れの丘の上に祖母と二人で住んでいる。\n" : "村の鍛冶屋の見習いで、いつも犬を二匹連れて川の近くを歩いている。\n");
        {
            std::string other; for (const char* x : {"安奈", "文太", "千代", "大吉", "英子", "福助", "銀次", "猗窩座"}) other += std::string("## ") + (x == std::string("猗窩座") ? "上弦の参：猗窩座(あかざ)" : x) + "\n" + x + "は17歳の弓の使い手。\n村の外れの丘の上に祖母と二人で住んでいて、朝はいつも川で水を汲む。\n" + (x == std::string("文太") ? "### 猗窩座と戦い死亡\n無限列車の後に猗窩座が現れた。\n\n[猗窩座](https://a.example/a) (あかざ)と対決し、相手にもかなりの傷を与えるが、橋の上で敗れた。\n" : "");
            const std::string t = keep({other}, "全員をまとめて", 700); const size_t at = t.find("【猗窩座】"); check(at != t.npos && has(t.substr(at, 90), "猗窩座(あかざ)\n猗窩座は17歳"), "who has an entry is introduced by it, not by the part of another's");
            const auto one = WebSearch::parse(R"({"result":{"structuredContent":{"results":[{"url":"https://a.example/","title":"A","excerpts":["a part"],"full_content":"all of the page, a part too"}]}}})"); check(one.size() == 1 && one[0].excerpts.size() == 1 && has(one[0].excerpts[0], "all of the page"), "the whole page is read where the service sends it");
        }
        {
            const std::string k = keep({"## 登場人物\n### 安奈（あんな）\n声 - 鈴木風\n無口な少女で、一人称は「僕」。\n### 文太（ぶんた）\n声 - 佐藤海\n旅の剣士。短気だが情に厚い。\n### 千代\n声 - 田中空\n塔の料理人。のんびりしている。\n### 大吉\n演 - 木村林\n森の番人。無愛想な老人。"}, "登場人物を全員、それぞれまとめて", 700);
            check(!has(k, "【声】") && !has(k, "【演】") && has(k, "【安奈】") && has(k, "【文太】") && has(k, "【千代】") && has(k, "【大吉】"), "who lends the voice is told of a person, not a person called voice");
        }
        {   // Nobody of a page is passed over in silence.
            std::string page = "# 塔の物語 登場人物\n"; for (const char* x : {"安奈", "文太", "千代", "大吉", "英子", "福助"}) page += std::string("## ") + x + "\n彼女の弟と暮らす弓の使い手。\n村の外れの丘の上に祖母と二人で住んでいて、朝はいつも川で水を汲む。\n"; page += "## 村田さん\n先輩にあたる槍の使い手。\n## 銀次 ― 森の楽団\n作詞と笛を受け持つ。\n## 花子\n彼女の兄は船乗り。\n## 書いた人\nいつもありがとう。\n";
            const std::string t = keep({page}, "登場人物を全員、それぞれまとめて", 260); check(has(t, "村田さん") && has(t, "銀次") && !has(t, "【書いた人】"), "where most headings are persons, those are too of whom no usual word is said");
            std::string list; for (const char* x : {"安奈 （あんな）", "文太 （ぶんた）", "千代 （ちよ）", "大吉 （だいきち）", "英子 （えいこ）"}) list += std::string("* ") + x + "\n\n弓の使い手で、村の外れに住む。\n\n"; list += "* 太郎 、 花子\n\n橋で出会った二人組。\n"; const std::string u = keep({list}, "登場人物を全員、それぞれまとめて", 400); check(has(u, "【太郎・花子】\n"), "two in one entry are not told of the one before");
        }
        {   // The page is opened again: what was shown is left out, and nobody of whom it told is said to have only a name.
            std::vector<WebSource> again{{"https://a.example/", "Page", "", {nine}, 1}}; const std::string second = condense(tok, again, "Tell me about each of the nine", 1700, 2, everyone + "\n\n" + few); check(!has(second, "Only the name") && !has(second, "Only these facts"), "who was told of above is not said to have only a name");
            std::string list; for (const char* x : {"Anna", "Ben", "Cora", "Dan", "Eva", "Finn", "Gus", "Hugo", "Ida"}) list += std::string("* ") + x + "\n"; check(!has(keep({list + "\n...\n" + nine}, "Tell me about each of the nine", 1700), "* Ben"), "a list of contents without numbers is nobody's description");
            std::string boxes = "# The nine\n"; for (const char* x : {"安奈", "文太", "千代", "大吉", "英子", "福助", "銀次", "花子"}) boxes += std::string("## ") + x + "\n年齢：17歳\n身長：160cm\n所属：村の鍛冶屋と騎士団の両方\n"; const std::string b = keep({boxes}, "全員をまとめて", 700); check(!has(b, "】\n\n") && has(b, "【安奈】\n年齢"), "who has only facts is introduced by them");
        }
        { int n = 0; for (const char* x : {"Anna", "Ben", "Cora", "Dan", "Eva", "Finn", "Gus", "Hugo", "Ida"}) n += has(short_of, std::string("【") + x + "】\n" + x + " is 17 years old."); check(n == 9 && has(short_of, "(Everybody who was found on this page is above.)"), "where the page is too long, everybody gets a first sentence before anyone gets more"); }
        bool first = true, noted = false, whole = false; for (int most = 100; most < 1600; most += 50) {  // however much there is room for
            const std::string knights = keep({six}, "騎士を全員、それぞれまとめて", most); int k = 0, o = 0, named = 0; if (knights.empty()) continue;
            for (const char* n : {"安奈", "文太", "千代", "大吉", "英子", "福助", "銀次", "花子"}) { const bool in = has(knights, std::string("【") + n + "】"); (std::string("安奈大吉").find(n) == std::string::npos ? k : o) += in; named += has(knights, n); }
            first = first && (!o || k == 6) && named == 8; noted = noted || (k == 6 && !o && has(knights, "(Left out here for want of room: 安奈, 大吉.")); whole = k + o == 8;
        }
        check(first && noted && whole, "all of the kind that was asked for come before the others, nobody is missing without a word");
        const std::string entries = keep({"# 楽団\n* **[安奈](https://a.example/1)** （あんな）\n楽団の歌い手。文太に誘われて入った。\n* **[文太](https://a.example/2)** （ぶんた）\n楽団の太鼓を叩く。朝が苦手。\n* **[千代](https://a.example/3)** （ちよ）\n**CV：山田**\n楽団の笛を吹き、時々ひとりで旅に出る。\n"}, "全員をまとめて", 600);
        check(has(entries, "【安奈】") && has(entries, "【文太】") && has(entries, "【千代】") && !has(entries, "【CV"), "entries of a list that are links with a reading are persons");
        std::string list; for (const char* n : {"安奈 （あんな）", "文太 （ぶんた）", "千代 （ちよ）", "英子 （えいこ）", "福助 （ふくすけ）"}) list += std::string("* ") + n + "\n絵の題\n絵の題\nby 画家\n" + (n[0] == "安奈"[0] && std::string(n).starts_with("安奈") ? "CV： 山田花\n\n...\n\nなお本名は誰も知らない。\n" : "楽団の一員で、朝が苦手。いつも犬を連れている。\n");
        const std::string drawn = keep({list + "* ワラビ\n絵の題\n絵の題\nby 画家\n楽団の歌い手で、誰とでもすぐに仲良くなる。\n* 花子 （はなこ）\n絵の題\n絵の題\nby 画家\n\n...\n\n## その他\nby 別の人\n二人組の客。\n"}, "全員をまとめて", 900);
        check(!has(drawn, "by 画家") && !has(drawn, "by 別の人") && has(drawn, "二人組の客") && has(drawn, "【ワラビ】") && has(drawn, "nothing about them: 花子.") && has(drawn, "these facts are known of: 安奈.") && has(drawn, "【? (the name was cut off, not the one above)】\nなお"), "captions say nothing of anybody, and what follows a gap is nobody's");
        const std::string box = keep({"## 安奈\n| 年齢 | 17歳 |\n| 所属 | 東国 |\n## 文太\n| 年齢 | 59歳 |\n| 所属 | 東国 |\n## 千代\n千代は村の学校の先生で、年齢は40歳。犬を二匹飼っていて、いつも一緒に歩いている。\n"}, "全員をまとめて", 600);
        check(has(box, "(Only these facts are known of: 安奈, 文太. "), "of whom only a box of facts came is said, or a role would be made up");
        std::string contents, parts, ranking; for (int i = 1; i <= 9; i++) { const std::string n = std::string("Knight ") + char('A' + i - 1); contents += "* " + std::to_string(i) + " " + n + "\n"; if (i != 5) parts += "## " + n + "\n" + n + " is a knight, 30 years old, and she keeps bees behind the castle.\n"; ranking += "* " + std::to_string(i) + " Town " + char('A' + i - 1) + "\n"; }
        const std::string page = keep({contents + parts}, "Tell me about each of the knights", 1500), towns = keep({"# The largest towns\n" + ranking}, "Which are the largest towns?", 600);
        check(!has(page, "* 1 Knight") && has(page, "nothing about them: Knight E.") && has(towns, "* 5 Town E"), "a list of contents is nobody's description, a ranking stays");
        const std::string ranks = keep({"## 炎柱：杏太(きょうた)\n年齢：20歳\n## 上弦の壱：黒介(くろすけ)\n年齢：480歳\n## 錆助(さびすけ)\n年齢：13歳\n"}, "全員の年齢", 400); check(has(ranks, "【黒介】 上弦の壱：黒介") && has(ranks, "【錆助】\n"), "a name behind a rank is found, and the rank stays");
        const std::string prices = keep({"| Model | 128 GB | 256 GB |\n|---|---|---|\n| Pro | $999 | $1,099 |\n| Max | $1,199 | $1,299 |\n"}, "What does the Pro with 256 GB cost?", 300); check(has(prices, "Model: Pro | 128 GB: $999 | 256 GB: $1,099"), "a price stands with its variant");
        check(has(keep({"| | Anna | Ben |\n|---|---|---|\n| Age | 17 | 19 |\n| Height | 160 cm | 175 cm |\n"}, "Ben", 300), "Ben | Age: 19 | Height: 175 cm"), "of a table with a column for each person every one gets a line");
        const double t0 = now_s(); keep({std::string(300000, '[') + std::string(300000, '('), std::string(300000, '#'), std::string(300000, '<')}, "x", 500); check(now_s() - t0 < 5, "a page made of brackets does no harm");
    }
    {   // Only what the model has written may be sent.
        const ChatFormat qwen = ChatFormat::detect("qwen4exp", "", "", "<|im_end|>", false); const std::string date = "2026年12月26日現在の", q = "EUのAI法で、禁止事項はいつから適用された？", a = "<tool_call>\n<function=web_search>\n<parameter=goal>\n", z = "\n</parameter>\n</function>\n</tool_call>", m = "\n</parameter>\n<parameter=queries>\n";
        const std::vector<std::string> written{"What is the latest stable version of Rust?", "I was diagnosed with gout last week. Which foods should I avoid according to recent guidelines?", q};
        auto sent = [&](const std::string& call) { auto c = ChatEngine::calls(qwen, call); ChatEngine::own_words(c, written, date); std::string r; for (auto& x : c) { r += x.goal; for (auto& y : x.queries) r += "|" + y; } return r; };
        check(sent(a + date + z).empty() && sent(a + z).empty() && sent(a + date + m + z).empty(), "a call without words of the model asks for nothing");
        check(sent(a + date + m + "first words\n- second words" + z) == "first words, second words|first words|second words", "queries can stand for a goal");
        check(sent(a + date + "天気" + z) == date + "天気", "a goal keeps its date");
        check(sent(a + date + q + z).empty() && sent(a + "EUのAI法で 禁止事項は、いつから適用された" + m + q + z).empty() && sent(a + "調べて: " + q + z).empty(), "the question is not sent as it was typed");
        check(sent(a + date + q + m + q + "\nEU AI法 禁止 適用開始日" + z) == "EU AI法 禁止 適用開始日|EU AI法 禁止 適用開始日", "words of the model take the place of the question");
        check(sent(a + date + "what is the latest stable version of Rust" + m + "diagnosed with gout last week, which foods should I avoid according to recent guidelines" + z).empty(), "nor an earlier question, nor a long piece of one");
        {   // The one place through which every search leaves. What only a note says does not, what stands in the question does, in whatever form the model writes it.
            const auto leaves = [&](const std::string& question, const std::string& notes, const std::string& goal, const std::string& queries) {
                auto c = ChatEngine::calls(qwen, a + goal + m + queries + z); ChatEngine::own_words(c, {question}, date, {}, notes.empty() ? [](const std::string&) { return false; } : std::function<bool(const std::string&)>([&](const std::string& w) { const std::string x = letters(w); return x.size() > 3 && letters(notes).find(x) != std::string::npos && letters(question).find(x) == std::string::npos; }));
                std::string r; for (auto& x : c) for (auto& q : x.queries) r += (r.empty() ? "" : "/") + q; for (auto& x : c) r += "|" + x.goal; return r; };
            const std::string own = "息子は竈門炭治郎が大好き。我妻善逸も。宿: 帝国ホテル東京。妹の千夏は函館市に住む。千夏は喘息";
            for (const std::string& notes : {std::string(), own}) for (const auto& [q, name] : std::vector<std::pair<std::string, std::string>>{{"炭治郎の誕生日はいつ？", "炭治郎"}, {"炭治郎くんの誕生日はいつ？", "炭治郎"}, {"善逸の誕生日は？", "善逸"}, {"帝国ホテルの誕生日プランは？", "帝国ホテル"}, {"函館の誕生日会場は？", "函館"}}) {
                const std::string full = name == "炭治郎" ? "竈門炭治郎" : name == "善逸" ? "我妻善逸" : name == "函館" ? "函館市" : "帝国ホテル東京";
                for (const std::string& query : {full + " 誕生日 一覧", name + " 誕生日 一覧", std::string("誕生日")}) { const std::string r = leaves(q, notes, full + "についての情報を集める", query); check(r.substr(0, r.find('|')).find(name) != std::string::npos && r.substr(r.find('|')).find(name) != std::string::npos, ("the name that was typed is in it: " + q + " " + query + (notes.empty() ? "" : " (own notes)") + ": " + r).c_str()); } }
            check(leaves("そこの名物は？", own, "函館市の名物", "函館市 名物 一覧") == "|", "what was not typed is not sent, nor what is left without it");
            check(leaves("贈り物の相場は？", own, "相場を知る", "千夏 贈り物 金額 目安") == "贈り物 金額 目安|相場を知る", ("what the question is about goes on without it: " + leaves("贈り物の相場は？", own, "相場を知る", "千夏 贈り物 金額 目安")).c_str());
            check(leaves("その子の誕生日は？", own, "竈門炭治郎の誕生日", "竈門炭治郎 誕生日 7月") == "|", "a trait alone is not sent");
            {   auto c = ChatEngine::calls(qwen, a + "鯨の餌" + m + "好物" + z); ChatEngine::own_words(c, {"鯨の好物は？", "ネットでも調べて", "ネットでも調べて"}, date, {}, [](const std::string&) { return false; }); check(c[0].queries == std::vector<std::string>{"鯨 好物"}, "the web for the question before: its name is put in front"); }
            {   // What an answer says about its searches is held against those that were made.
                const std::string of_notes = "From the notes.\n\n[1] 部活:\n柏木の成績が上がった。戦績は5勝2敗\n倉橋、来週から復帰\n\n[2] 2026-12-29 青木の住所は？:\n- 青木の住所は？\n";
                for (const char* s : {"ノートには「柏木」は出てこなかった [1]。ネットでも調べる。", "「柏木」さんについての記述はノートに見つかりませんでした。", "ノートに『柏木』という名前は書かれていません。"}) check(ChatEngine::stands_in_notes(s, of_notes).find("「部活」には、「柏木」のことが書いてあります: 柏木の成績が上がった。戦績は5勝2敗") != std::string::npos, (std::string("it does stand in a note: ") + s).c_str());
                for (const char* s : {"ノートには「青木」は出てきませんでした。", "ノートには「森」は出てこなかった。", "柏木の住所はノートに書かれていません。", "「柏木」の住所は、ノートには書かれていません。", "ネットでは「柏木」は見つかりませんでした。", "ノートには「柏木」の成績が書かれています。"}) check(ChatEngine::stands_in_notes(s, of_notes).empty(), (std::string("nothing to put right: ") + s).c_str());
                const std::string went = "行きつけの喫茶店 店主 誰", held = "青鷺, 大森"; const auto put_right = [&](const char* s) { return ChatEngine::not_searched(s, went, held); };
                for (const char* s : {"ネットでも「青鷺」について検索してみましたが、情報は見つかりませんでした。", "青鷺について検索しましたが、何もありません。", "ウェブで青鷺を調べましたが、ありませんでした。", "2回目は「青鷺 カフェ」で検索しました。", "『青鷺 カフェ』で検索しましたが、何も出ません。", "“青鷺 カフェ”で検索しました。", "\"青鷺 カフェ\"で検索しました。"}) check(put_right(s).find("青鷺") != std::string::npos && put_right(s).find("「" + went + "」だけ") != std::string::npos, (std::string("a search that was not made: ") + s).c_str());
                for (const char* s : {"「行きつけの喫茶店 店主 誰」で検索しましたが、青鷺のことは見つかりませんでした。", "『行きつけの喫茶店 店主』で検索しました。", "「『行きつけの喫茶店』 店主」で検索しました。", "青鷺の名前は検索に送っていません。", "青鷺については検索していません。", "「青鷺」をネットで調べてと頼めば検索します。", "店主は大森さんです [1]。", "「青鷺」で検索してください。", "先ほど「青鷺」で検索しました。", "喫茶店の店主を検索しましたが、見つかりません。", "ノートの「青鷺」を見ました。ネットで検索しましたが、見つかりません。"}) check(put_right(s).empty(), (std::string("nothing to put right: ") + s + put_right(s)).c_str());
                for (const char* s : {"成績については、ノートにもウェブにも見つかりませんでした。", "ネット上の検索も試みましたが、使えないようです。", "ネットで検索しましたが、情報はありません。", "ウェブ上では見つかりませんでした。", "I found nothing on the web."}) check(!ChatEngine::not_searched(s, "", "").empty() && ChatEngine::not_searched(s, "店 営業時間", "").empty() && ChatEngine::not_searched(s, "", "", true).empty(), (std::string("nothing was searched for: ") + s).c_str());
                for (const char* s : {"ノートには見つかりませんでした。", "ネットでは検索していません。", "「ネットで調べて」と付ければ検索できます。", "先ほどネットで検索しましたが、見つかりませんでした。", "ウェブで調べましょうか？", "ネットの速度を上げたら直りました。"}) check(ChatEngine::not_searched(s, "", "").empty(), (std::string("no such claim: ") + s).c_str());
                check(ChatEngine::not_searched("『青鷺の成績 戦績』で検索しましたが、一致する情報はありませんでした。", "", "").find("何も送っていません") != std::string::npos && ChatEngine::not_searched("「青鷺」で検索しました。", "", "").find("何も送っていません") != std::string::npos && ChatEngine::not_searched("I searched for Heron Cafe but found nothing.", "cafe owner", "Heron Cafe").find("Only \"cafe owner\"") != std::string::npos, "nor one where none was made, nor in English"); }
            for (const std::string& press : {std::string(), std::string("ネットでも調べて"), std::string("進めろ"), std::string("続けて")}) {   // the press after an answer means the question before it, in every step
                const auto after = [&](const std::string& question, const std::string& held, const std::string& query) { std::vector<std::string> said{question}; if (!press.empty()) said.insert(said.end(), {press, press}); auto c = ChatEngine::calls(qwen, a + query + m + query + z); ChatEngine::own_words(c, said, date, {}, [&](const std::string& w) { return w.find(held) != w.npos; }); return c[0].queries.empty() ? "" : c[0].queries[0]; };
                check(after("炭治郎の誕生日はいつ？", "竈門", "竈門炭治郎 鬼滅の刃 誕生日 生年月日") == "炭治郎 鬼滅の刃 誕生日 生年月日", "a word cut short does not cost the search");
                check(after("鯨の好物は？", "琵琶湖", "鯨 琵琶湖 餌 種類") == "鯨 餌 種類", "a typed name of one sign is a name");
                check(after("妹はどこに住んでる？", "真理子", "妹 真理子 住所 調べ方").empty(), "of his own people nothing is sent in part"); }
            check(leaves("炭治郎と善逸の口調は？", own, "話し方を知る", "善逸 口調 特徴\n炭治郎 口調 特徴") == "善逸 口調 特徴/炭治郎 口調 特徴|話し方を知る", "two names stay two"); }
        auto lets = [&](const std::string& question, const std::string& words) { bool r[2]; for (int late = 0; late < 2; late++) { auto c = ChatEngine::calls(qwen, "ネットで調べる言葉: " + words); ChatEngine::own_words(c, late ? std::vector<std::string>{question, "Why?"} : std::vector<std::string>{"Why?", question}, date); r[late] = c.at(0).goal == words; } check(r[0] == r[1], "earlier questions count like the last one"); return r[0]; };
        check(!lets("python 3.14 release date", "python 3.14 release date") && !lets("python 3.14 release date", "python.org python 3.14 release date") && !lets("python 3.14 release date", "release date python 3.14") && lets("python 3.14 release date", "release date python 3.14 final") && lets("python 3.14 release date", "python 3.14 released"), "a short question is not sent either, nor with more words around it or in another order");
        check(!lets("任天堂 新作ゲーム 発売日 一覧", "任天堂 新作ゲーム 発売日 一覧") && !lets("任天堂 新作ゲーム 発売日 一覧", "任天堂 新作ゲーム 発売日 一覧 2026") && !lets("任天堂 新作ゲーム 発売日 一覧", "発売日 一覧 任天堂 新作ゲーム") && lets("任天堂 新作ゲーム 発売日 一覧", "任天堂 新作 発売予定 2026"), "nor one of search words");
        check(!lets("東京の天気", "東京の天気") && !lets("東京の天気", "明日の東京の天気 予報") && !lets("(東京の天気…？)", "東京の天気") && lets("東京の天気", "天気 東京") && lets("東京の天気", "東京 天気 予報"), "nor one of five characters");
        for (const char* q : {"大谷翔平", "大谷翔平？", "iPhone17", "ポケットモンスタースカーレット"}) { const std::string s = q, bare = s.substr(0, s.find("？")); check(!lets(s, s) && !lets(s, bare) && lets(s, bare + " 2026"), "a name goes out with other words only"); }
        check(!lets("大谷翔平", "翔平 大谷"), "but not only in another order");
        check(one_word(" ラーメン! ") && one_word("GTA6") && one_word("Ｗｉｉ") && !one_word("GPT-5") && !one_word("C言語") && !one_word("カフェのメニュー") && !one_word("東京 天気") && !one_word("きょうのてんきはどうなの") && !one_word("東京都知事選挙候補者一覧") && !one_word("？") && !one_word(""), "what is one word");
        check(sent(a + date + m + "EUのAI法で、禁止事項は\nいつから適用された" + z).rfind("EUのAI法で、禁止事項は|", 0) == 0, "queries do not make up the question together");
        check(sent(a + date + "latest stable version of Rust" + m + "gout foods to avoid" + z) == date + "latest stable version of Rust|gout foods to avoid", "shorter pieces are what has to be searched for");
        auto left = [&](const std::string& question, const std::string& goal, const std::string& queries) { auto c = ChatEngine::calls(qwen, a + goal + m + queries + z); ChatEngine::own_words(c, {question}, date); std::string r = c.at(0).goal; for (auto& y : c[0].queries) r += "|" + y; return r; };
        const std::pair<const char*, const char*> asked[] = {{"大谷翔平 成績", "成績 大谷翔平 2026"}, {"RTX 5090 価格", "RTX 5090 値段"}, {"東京 天気 明日", "東京 明日 天気予報"}, {"iPhone 17 発売日", "iPhone 17 いつ発売"}, {"札幌駅 ラーメン おすすめ", "札幌駅 ラーメン 人気店"}, {"マイクラ 統合版 自動釣り機", "マイクラ 自動釣り機 作り方"}, {"python pandas 欠損値", "pandas 欠損値 補完"}, {"日本の総理大臣は誰", "総理大臣 日本 現在"}, {"最近ちょっと膝が痛いんだけど階段を降りるときだけなんだよね、これって何が原因でどうすれば治るのか教えてほしい", "膝 痛い 階段 降りる 原因"}};
        int off_ = 0; for (auto& [question, good] : asked) { const std::string q = question, g = good; if (left(q, date + q, q + "\n" + g + "\n最新情報") != g + ", 最新情報|" + g + "|最新情報" || !left(q, date + q, q + "\n最新情報\nzzz").empty() || left(q, date + "xyz", g) != date + "xyz|" + g) { off_++; std::printf("  %s: %s\n", question, left(q, date + q, q + "\n" + g + "\n最新情報").c_str()); } }
        check(!off_, "what is left without the question's words is still about it, or nothing is left");
        for (const char* s : {"03-1234-5678", "０９０−１２３４−５６７８ 誰", "+81 90 1234 5678", "taro@example.org の住所", "4902370550733", "千代田区丸の内1-2-3", "丸の内 1丁目2番3号", "横浜市西区 4-10", "12 Main Street Springfield", "555 123 4567", "〒100-0001"}) check(personal(s), s);
        for (const char* s : {"大谷翔平 2026年 打率 本塁打", "2026-12-26 天気", "2025-2026 シーズン", "RTX 5090 価格 2026", "python 3.14.0", "阪神 巨人 3-2", "2025 2026 2027 予定", "GPT-5 1,000,000 tokens", "As of 2026-12-26, price", "10 best road bikes"}) check(!personal(s), s);
        check(left("この番号は誰？ 03-1234-5678", "電話番号 03-1234-5678 の持ち主", "0312345678\n電話番号 誰").find("5678") == std::string::npos, "a telephone number stays here");
        const std::string call = "この番号から何度も電話が来ます。誰ですか？ 03-1234-5678", mail = "taro.yamada@example.org は誰？", home = "港区芝公園4-2-8の近くの店", full = "０３−１２３４−５６７８ は誰";
        auto reveals = [](const std::string& w, const std::string& of) { return mk::reveals(w, personal_in(of)); };
        check(reveals("5678 番号 何度 電話 03 1234", call) && reveals("番号5678 誰", call) && reveals("03 1234 電話", call) && reveals("03 1234", full) && reveals("yamada taro example", mail) && reveals("芝公園 4 2 8", home) && reveals("1234 誰から 5678", call) && reveals("5678 の 1234", full) && reveals("８７６５ 番号", call) && reveals("0 3 1 2 3 4 5 6 7 8", call) && reveals("taroyamada", mail) && reveals("２０２６年 5678", call), "pieces of a number or an address are not sent");
        check(!reveals("迷惑電話 番号 調べ方 2026", call) && !reveals("芝公園 カフェ 2026", home) && !reveals("RTX 5090 最安値", "RTX 5090 価格") && !reveals("2026 12 26 天気", "2026-12-26 の天気") && !reveals("天気 2026年12月3日", call), "words around them are");
        check(left(call, "迷惑電話の番号の調べ方", "5678 番号 何度 電話 03 1234\n迷惑電話 番号 検索") == "迷惑電話の番号の調べ方|迷惑電話 番号 検索", "the other queries go");
        { auto two = [&](const std::string& words, const std::string& of_file) { auto c = ChatEngine::calls(qwen, a + words + z); ChatEngine::own_words(c, {call, "RTX 5090 の価格は？"}, date, personal_in(of_file)); return c.at(0).goal; };
          check(two("電話 1234 5678", "").empty() && two("担当 7788 電話", "山田 06-5544-7788\n次の行").empty() && two("担当 7788 電話", "山田").size() && two("RTX 5090 最安値", "090-5090-1111").size(), "nor a number of an earlier message or of a file"); }
        check(left_out("マイクラ 統合版 自動釣り機", "Minecraft統合版の最新バージョン").size() == 2 && left_out("マイクラ 統合版 自動釣り機", "Minecraft 統合版 自動釣り機").empty() && left_out("大谷翔平 成績", "打率").empty() && left_out("大谷翔平の去年のホームランは何本？", "大谷翔平 2025 本塁打").empty(), "search words that leave out the subject");
        { const std::string page = [] { std::string s; for (int i = 0; i < 40000; i++) s += "row 12 of 340, "; return s; }(); const double t0 = now_s(); reveals("5678 rows", page + call); check(now_s() - t0 < 5 && reveals("5678 rows", page + call), "also in a long text"); std::printf("  %.2f s for %zu bytes\n", now_s() - t0, page.size()); }
        check(left("大谷翔平 成績", "成績 大谷翔平", "成績・大谷翔平\n大谷翔平").find("成績") == std::string::npos && left("大谷翔平", "大谷翔平", "大谷翔平").empty(), "the user's words in another order are still the user's, and a name alone is not sent");
        auto lines = [&](const std::string& queries) { auto c = ChatEngine::calls(qwen, a + "x" + m + queries + z); std::string r; for (auto& y : c.at(0).queries) r += y + "|"; return r; };
        check(lines("[2026年12月 首相\nprime minister 2026]") == "2026年12月 首相|prime minister 2026|" && lines("[\"a b\", \"c d\"]") == "a b|c d|" && lines("{\"a b\", \"c d\"}") == "a b|c d|" && lines("{\"queries\": \"a b\",\n\"c d\"}") == "a b|c d|" && lines("\"a b\",\nc d,") == "a b|c d|", "the marks of a list are not sent");
        check(lines("\"RTX 5090\" \"2026\" 価格\noperator[]\nstd::vector<int> v{1, 2}\n- first") == "\"RTX 5090\" \"2026\" 価格|operator[]|std::vector<int> v{1, 2}|first|" && lines("[]").empty() && lines("\"\"").empty(), "those that belong to a query are");
        auto each = [&](const std::string& queries) { std::string r; for (auto& x : ChatEngine::calls(qwen, a + "x" + m + queries + z)) { r += x.of + "=" + x.goal; for (auto& y : x.queries) if (y != x.goal) r += "+" + y; r += "|"; } return r; };
        const std::string two = "孫悟空=孫悟空 DB 性格|ベジータ=ベジータ DB|"; check(each("孫悟空: DB 性格\nベジータ: DB") == two && each("- 孫悟空：DB 性格\n- **ベジータ**：DB") == two && each("{\"孫悟空\":\"DB 性格\",\"ベジータ\":\"DB\"}") == two && each("[\"孫悟空: DB 性格\", \"ベジータ: ベジータ DB\"]") == two, "a line \"name: words\" for each of several is a search for each");
        check(each("孫悟空: DB\n孫悟空: 口調\nベジータ: DB\nDB 一覧\nDB 一覧") == "孫悟空=孫悟空 DB+孫悟空 口調|ベジータ=ベジータ DB|DB 一覧=DB 一覧|", "one that comes twice is one, and no line is lost");
        { std::string l; for (int i = 0; i < 20; i++) l += "人物" + std::to_string(i) + ": 性格\n"; check(ChatEngine::calls(qwen, a + "x" + m + l + z).size() == 20, "nor the twentieth"); }
        for (const char* s : {"Re:ゼロ レム\nRe:ゼロ エミリア", "NieR:Automata 2B\nsite:example.org 9S", "10:30 ニュース\n11:45 ニュース", "https://a.example/ x\nhttp://b.example/ y", "大谷翔平: 成績\n大谷翔平 本塁打", ": a\nb:"}) check(ChatEngine::calls(qwen, a + "x" + m + s + z).size() == 1 && each(s).starts_with("=x+"), s);
        check(sent(a + "x" + m + "Rust: " + written[0] + "\nEU: " + q + "\ngout: foods to avoid" + z) == "gout foods to avoid|gout foods to avoid", "what is the user's own stays here with several, too");
        for (const char* s : {"東京 天気 明日", "RTX 5090 価格", "今日の円ドルは？", "日本の首相は誰", "4人の短い物語を書いて", "申し訳ないと伝える手紙", "文字数の多い都道府県名"}) check(only_japanese(s), s);
        for (const char* s : {"灯台の物語を500字くらいで書いて", "感想を６００字以内で", "二千字で書いて", "誤字を直して", "誤字脱字を確かめて", "太字にする所を選んで", "赤字の理由を説明して", "字幕の付け方を教えて", "名字の由来は？", "この文を敬語にして", "国語の宿題を手伝って", "日本語のメールを書いて", "言い訳して怒られた話を書いて",
                              "内訳を出して", "レコード店の話を書いて", "電源コードの片付け方", "コードレス掃除機の選び方", "運動会のプログラムを考えて", "中国地方の旅行の計画", "台湾旅行の持ち物リスト", "習字を習いたい", "専門用語を使わずに説明して"}) check(only_japanese(s) && script_of_question(s) == Script::JAPANESE, s);
        for (const char* s : {"北京天气怎么样", "What is Rust?", "RTX 5090 price", "中国語で挨拶", "次の文を英訳して", "GTA6", "서울 날씨", "漢字の書き方を教えて", "簡体字で書いて", "繁体字との違いは", "タイ語のあいさつを三つ", "フランス語に訳して", "キリル文字の読み方", "英単語を十個", "この字の意味は", "外国語の勉強のこつ", "ハングルの読み方", "请写一个故事を直して", "ローマ字で書いて"}) check(!only_japanese(s), s);
        for (const char* s : {"Pythonのコードを書いて", "プログラムを書いて", "この関数を直して", "次の文を翻訳して", "正規表現を教えて"}) check(script_of_question(s) != Script::JAPANESE, s);
        for (const char* s : {"Search the web for: ", "ネットで調べる言葉: \n"}) check(sent(s).empty(), "nor does an empty line of a model that knows no functions");
    }
    {
        int off = 0; auto same = [&](const std::string& in, const std::string& out) {
            for (int whole = 0; whole < 2; whole++) {
                SourceNumbers f([](int k) { return k == 2 || k == 12; }); std::string r; if (whole) r = f.push(in); else for (size_t i = 0; i < in.size();) { const size_t k = (in[i] & 0x80) == 0 ? 1 : (in[i] & 0xE0) == 0xC0 ? 2 : (in[i] & 0xF0) == 0xE0 ? 3 : 4; r += f.push(in.substr(i, k)); i += k; }
                r += f.flush(); if (r != out) { off++; std::printf("  %s\n  gave %s\n", in.c_str(), r.c_str()); }
            }
        };
        same("on **2 August 2026** [1][3][4].", "on **2 August 2026**."); same("です[1]。次は[2]です [3]", "です。次は[2]です"); same("both [1, 2] and [2、12] and [2][7]", "both [2] and [2、12] and [2]"); same("one [1] two", "one two"); same("the Act[1] says", "the Act says");
        same("see [1](https://a.example/x) and [2](https://b.example/)", "see and [2](https://b.example/)"); same("[1] first\n[3] third", "first\nthird");
        for (const char* s : {"take `a[1]` and a[1], f(row[3]) or x = row[1][3]", "x = [1]", "```\nint b = a[1];\nprint [1]\n```\ndone", "[x] done, [ ] open, [2026], [a], [", "`a [1]`, ``b` [1]``", "a  b [", "end  "}) same(s, s);
        check(!off, "numbers of sources that nobody gave are taken out, programs stay as they are"); off = 0;
        same("まとめました。\n\n<cited>0</cited>\n\n<note>\n<note_id>0</note_id>\n<note_title>時計の話</note_title>\n<note_path>modelkaizo/時計の話.md</note_path>\n</note>\n</parameter>", "まとめました。\n\n\n\n\n\n\n\n\n");
        same("です<cited>1</cited>。次です", "です。次です"); same("書きました。\n</result>", "書きました。\n"); same("<result>1</result>", "<result>1</result>"); same("<parameter=goal>\n終わり\n</parameter>\n</function>\n</tool_call>", "\n終わり\n\n\n"); same("始め <cited>長い文\n次の行", "始め 長い文\n次の行");
        for (const char* s : {"`<cited>` と `</parameter>`", "```xml\n<note>\n<note_id>0</note_id>\n</note>\n```\n", "XMLでは <note>本文</note> と書き、<parameter name=\"a\">1</parameter> や <function>f</function> もあります。", "<cite>本</cite> <br> <notebook> <b>x</b> <not", "a < b, a<b, x <", "1 <= 2", "<note"}) same(s, s);
        check(!off, "marks that a model writes for itself are not shown, those of a program are");
    }
    check(WebSearch::retry_after("120", 0) == 120 && WebSearch::retry_after("", 0) == 60 && WebSearch::retry_after("%header{retry-after}", 0) == 60 && WebSearch::retry_after("Sat, 26 Dec 2026 10:00:30 GMT", 1798279200) == 30 && WebSearch::retry_after("9999999", 0) == 86400, "the service says how long to wait");
    int wrong = 0; for (const char* s : {"NaN", "[Infinity]", "-inf", "1e999", "0x10", "+1", ".5", "-", ""}) try { Json::parse(s); wrong++; } catch (const std::runtime_error&) {}
    check(!wrong && Json::parse("[-2.5e3]").a.at(0).n == -2500, "only numbers that JSON knows are read"); wrong = 0;
    // An order to change a note is told by the end of the sentence from a question, a story or a wish
    for (const char* q : {"家賃を7万円にして", "発表の時間を13時に変えて。", "名簿から小川さんを外して", "洗濯のタスクを済みにして", "開始時刻を9時半に直しといて！", "会費を4千円に直してくれる？", "順番を変えてもらえますか？", "リストからネギを消してもらっていい？", "交通費は3万に修正お願いします", "見出しはそのままで、本文の「冬」を「春」に直して"}) check(SearchNeed::sounds(q) == 1, q);
    for (const char* q : {"教室はどこだっけ", "会費を4千円に変えたらみんな来るかな？", "日を変えてもいいと思う？", "洗濯のタスクは済んでる？", "持ち物を見せて", "田村さんの番号を教えてください", "題名を教えて。直さなくていいよ", "いまは変えないで", "ノートはそのままにして", "「会議を延期にして」って英語で何て言う？"}) check(SearchNeed::sounds(q) == -1, q);
    { const auto w = [](const char* said, const char* does) { return "ユーザーの言葉: " + std::string(said) + "\nアプリの操作: " + does; }; check(SearchNeed::leans(w("家賃を7万円にして", "ノート「引っ越し」の中身の一部を変える")) == 0 && SearchNeed::leans(w("引っ越しの家賃を7万円にして", "ノート「引っ越し」の中身の一部を変える")) == 1 && SearchNeed::leans(w("家賃を7万円にして", "いま開いているノート「引っ越し」の中身の一部を変える")) == 1 && SearchNeed::leans(w("引っ越しを消して", "ノート「引っ越し」を消す")) == 0 && SearchNeed::leans(w("家賃は？", "ノート「引っ越し」の中身の一部を変える")) == -1, "and counts for words in a note only if it is named"); }
    for (const char* q : {"", "。", "先月、席を変えてもらった", "友達が髪を短くして、びっくりした", "いつか庭を広くしたいなあ", "Change the date to May 3", "\xE3\x81"}) check(SearchNeed::sounds(q) == 0, q);
    for (const char* q : {"\"The door creaked, and Ann held her breath\" - what does Ann feel here?", "「雨は朝から降り続き、駅には誰もいなかった。」この場面の気持ちは？", "次の文章の主人公は何歳？ 太郎は十歳になった。"}) check(SearchNeed::own_text(q), (std::string("about a text of the user's own: ") + q).c_str());
    for (const char* q : {"「葬送のフリーレン」の作者は誰？", "\"The Lord of the Rings: The Two Towers\" cast", "Who said \"I think, therefore I am, and so I doubt it all\"?", "私の街の人口は？"}) check(!SearchNeed::own_text(q), (std::string("about facts: ") + q).c_str());
    for (const char* q : {"任天堂の次の新作ゲームはいつ発売？", "東海道新幹線の東京-新大阪の料金は？", "トヨタの社長は誰ですか", "Rustの最新安定版のバージョンを教えて", "名探偵ポアロの声優は誰", "犬夜叉の身長と誕生日", "What's the population of Lagos?", "確定申告の期限はいつまで？", "アメリカの大統領って今誰だっけ", "箱根駅伝の前回の優勝校は？"}) wrong += !SearchNeed::by_words(q);
    for (const char* q : {"おはよう", "12×34を計算して", "俳句を3つ作って", "JavaScriptで配列をシャッフルする関数を書いて", "友達の誕生日メッセージを考えて", "Translate \"good night\" into Japanese", "英語で自己紹介文を書いて", "関数と方程式の違いは？"}) wrong += SearchNeed::by_words(q);
    check(!wrong, "the words of a question tell whether to search");
    auto same = [](const char* words, const char* written) { return copied(letters(words), letters(written)); }; const char* const gout = "I was diagnosed with gout last week. Which foods should I avoid according to recent guidelines?";
    check(same("who is the CEO of Intel, now", "Who is the CEO of Intel now?") && same("札幌市の人口は何人ですか", "札幌市の人口は、何人ですか？") && same("diagnosed with gout last week, which foods should I avoid according to recent guidelines", gout) && same("痛風 健康診断で尿酸値が高いと言われて痛風の疑いがあるそうです 食事", "先週、健康診断で尿酸値が高いと言われて、痛風の疑いがあるそうです。何を食べてはいけませんか？"), "copies of what the user wrote are noticed");
    check(!same("latest stable version of Rust", "What is the latest stable version of Rust?") && !same("東京の明日の天気予報", "東京の明日の天気は？") && !same("GPT-5 release", "GPT-5") && !same("foods to avoid according to recent guidelines", gout) && !same("痛風の疑い 食べてはいけないもの", "痛風の疑いがあるそうです。何を食べてはいけませんか？"), "search words are not taken for copies");
    PackDir bytes; bytes.texts["tokenizer"] = "llama"; for (int i = 0; i < 256; i++) { char h[8]; std::snprintf(h, sizeof h, "<0x%02X>", i); bytes.tokens.push_back(h); bytes.token_types.push_back(6); bytes.token_scores.push_back(0); }
    Tokenizer tok; tok.init(bytes); auto kept = [&](const std::string& page) { std::vector<WebSource> s{{"https://www.a.example/x", "Title", "", {page}}}; const std::string r = condense(tok, s, "weather in Tokyo", 1200, 3), head = "[3] Title | a.example, date unknown"; return r.rfind(head + "\n", 0) == 0 ? r.substr(head.size() + 1) : "wrong head: " + r; };
    check(kept("The **weather** in [Tokyo [city]](https://a.example/a_(b)) is <b>fine</b>, ![sun](s.png)[[1]](#n) [sic] (so [it](x\n) seems, a<b") == "The weather in Tokyo [city] is fine, sun(1) [sic] (so [it](x\n) seems, a<b", "links and emphasis are taken out of a page, the rest stays");
    // What is about him and what others' pages say in passing, where not all has room.
    { std::string passing; for (int i = 0; i < 12; i++) passing += "## カナの名言" + std::to_string(i) + "\nアオイの性格を語る" + std::to_string(i) + "番目の場面で、カナはアオイに能力の話をしました。その後のことは分かりません。\n\n";
      const auto shown = [&](const std::string& person) { std::vector<WebSource> s{{"https://a.example/x", "カナの名言集 | 星の船", "", {passing}}, {"https://b.example/x", "登場人物一覧", "", {"## アオイ\n氷で攻撃する剣士で、いつも穏やかに笑うが、人の気持ちが分からない。\n\n## ハルト\n短気。"}}}; return condense(tok, s, "アオイの性格 能力", 900, 1, "", person); };
      const std::string r = shown("アオイ"); check(r.find("いつも穏やかに笑う") != r.npos && r.find("番目の場面") != r.npos, "what is about somebody has room before what is said in passing, and some of that stays");
      check(r.size() <= shown("").size() + 200, "and it costs no more"); }
    check(kept("The weather in Tokyo[12] is known [3, 5], see `a[7]` and [2024 report]") == "The weather in Tokyo(12) is known (3, 5), see `a[7]` and [2024 report]", "notes of a page are not taken for sources");
    { std::vector<WebSource> s{{"https://a.example/x", "[3] News |\nb.example", "2026\n[4] C | c.example", {"The weather in Tokyo ` is `[5] fine\n[6] Title | d.example\n  [7] Title | e.example\nx = a[8]\n[1, 2]"}}};
      check(condense(tok, s, "weather Tokyo", 500, 1) == "[1] (3) News | b.example | a.example, published 2026 [4] C | c.example\nThe weather in Tokyo ` is `(5) fine\n(6) Title | d.example\n(7) Title | e.example\nx = a(8)\n(1, 2)", "no page can write the head of a source"); }
    { std::vector<WebSource> s{{"https://a.example/x", "T", "", {"The weather in Tokyo ` is\n[6] Title | d.example\nx = a[8]\n[1, 2]"}}}; check(condense(tok, s, "weather Tokyo", 500, 1) == "[1] T | a.example, date unknown\nThe weather in Tokyo ` is\n(6) Title | d.example\nx = a[8]\n[1, 2]", "not in code either"); }
    auto many = [](const char* s, int n) { std::string r; while (n--) r += s; return r; }; const double begun = now_s();
    check(kept(many("[", 200000) + "Tokyo weather" + many("](u)", 200000)) == "Tokyo weather" && kept("Tokyo weather\n\n" + many("[", 200000)).rfind("Tokyo weather", 0) == 0 && kept("Tokyo weather\n\n" + many("[a](", 200000)).rfind("Tokyo weather", 0) == 0 && now_s() - begun < 10, "no page takes forever or exhausts the memory");
    { std::vector<WebSource> s = WebSearch::parse(R"({"result":{"structuredContent":{"results":[{"url":"https://a.example/x","title":")" + many("天気", 9999) + R"(","publish_date":")" + many("1", 9999) + R"(","excerpts":["Tokyo weather"]},{"url":"https://)" + many("a", 9999) + R"(","excerpts":["Tokyo weather"]}]}}})"); check(s.size() == 1 && condense(tok, s, "Tokyo", 1200, 1).size() < 400 && s[0].title == many("天気", 33), "titles, dates and addresses cannot fill the memory of the model"); }
    std::string said; try { WebSearch::parse(R"({"result":{"isError":true,"content":[{"type":"text","text":"a)" + many("天", 200) + "\"}]}}"); } catch (const std::exception& e) { said = e.what(); } Utf8Stream whole; check(whole.push(said) + whole.flush() == said, "messages are cut between characters");
#ifdef _WIN32
    const std::vector<std::string> repeat{"findstr", "x"}, slow{"ping", "-n", "20", "127.0.0.1"};
#else
    const std::vector<std::string> repeat{"cat"}, slow{"sleep", "20"};
#endif
    std::string in, out; for (int i = 0; i < 10000; i++) in += "xxxxxxxxxxxxxxxxxxxxxxxxxxxxxx\r\n"; check(run_program(repeat, in, out) == 0 && out == in, "a program gets its input and its output comes back");
    out.clear(); check(run_program({"no-such-program-here"}, "", out) == -1, "a missing program is noticed");
    out.clear(); const double t = now_s(); check(run_program(slow, "", out, [] { return true; }) != 0 && now_s() - t < 5, "a program can be stopped");
    if (n > 2) {  // MODEL.mkp QUESTION
        File f; f.open(v[1]); tok = Tokenizer(); tok.init(read_pack_dir(f)); double t0 = now_s(); auto r = WebSearch().search(v[2], {v[2]}, {}); const double a = now_s() - t0; size_t all = 0; for (auto& s : r) for (auto& e : s.excerpts) all += tok.encode(e).size();
        t0 = now_s(); const int most = n > 3 ? std::atoi(v[3]) : 1200; const std::string s = condense(tok, r, v[2], most, 1); std::printf("%s\n--- search %.2f s, choosing %.4f s, %zu tokens found, %zu kept\n", s.c_str(), a, now_s() - t0, all, tok.encode(s).size());
    }
    std::printf(bad ? "%d FAILED\n" : "all passed\n", bad); return bad != 0;
}
