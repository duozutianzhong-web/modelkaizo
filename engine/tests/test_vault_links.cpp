// Notes shown inside others, who links to whom, and queries as Obsidian has them (vault_links.h). MANY: how many notes the last part makes.
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>
#include <thread>

#include "platform.h"
#include "vault_links.h"
#include "vault_tools.h"

using namespace mk; namespace fs = std::filesystem;
int bad = 0;
void check(bool ok, const std::string& what, const std::string& detail = "") { std::printf("%s %s%s\n", ok ? "ok  " : "FAIL", what.c_str(), ok || detail.empty() ? "" : (": " + detail).c_str()); bad += !ok; }
bool has(const std::string& s, const std::string& x) { return s.find(x) != s.npos; }
void put(const fs::path& p, const std::string& s) { fs::create_directories(p.parent_path()); std::ofstream(p, std::ios::binary) << s; }
std::string joined(const std::set<std::string>& l) { std::string r; for (auto& x : l) r += (r.empty() ? "" : ",") + x; return r; }

void embeds() {
    std::map<std::string, std::string> v = {{"a.md", ""}, {"人/佐藤.md", "---\ntags: x\n---\r\n# 佐藤\r\n内線は42番。\r\n## 趣味 (冬)\r\nスキー\r\n### 道具\r\n板\r\n## 家\r\n大阪 ^ie\r\n"}, {"b.md", "二\n![[a]]\n![[c]]"}, {"c.md", "三 ![[b]]"},
        {"l.md", "- 一 ^x1\n- 二 ^x2\n  - 二の下\n- 三\n\n段落の\n終わり ^p\n\n| a |\n| b |\n\n^t\n\n```\n^code\n```\n"}, {"long.md", std::string(3999, 'x') + "長い話"}};
    std::vector<std::string> notes, read; for (auto& x : v) notes.push_back(x.first); const auto from = [&](const std::string& p) { read.push_back(p); return v.at(p); }; const auto show = [&](const std::string& s) { return with_embeds(s, "a.md", notes, from); };
    check(show("前 ![[佐藤]] 後\n次") == "前 ![[佐藤]] 後\n> (The text of 人/佐藤:)\n> # 佐藤\n> 内線は42番。\n> ## 趣味 (冬)\n> スキー\n> ### 道具\n> 板\n> ## 家\n> 大阪 ^ie\n次", "a whole note, without its front matter", show("前 ![[佐藤]] 後\n次"));
    check(show("![[佐藤#趣味 冬|x]]") == "![[佐藤#趣味 冬|x]]\n> (The text of 人/佐藤:)\n> ## 趣味 (冬)\n> スキー\n> ### 道具\n> 板", "a heading with what is under it", show("![[佐藤#趣味 冬|x]]")); check(show("![[人/佐藤.md#佐藤#道具]]").ends_with(":)\n> ### 道具\n> 板"), "a heading under a heading");
    for (auto& [id, text] : std::map<std::string, std::string>{{"x1", "- 一 ^x1"}, {"X2", "- 二 ^x2\n>   - 二の下"}, {"p", "段落の\n> 終わり ^p"}, {"t", "| a |\n> | b |"}}) check(show("![[l#^" + id + "]]") == "![[l#^" + id + "]]\n> (The text of l:)\n> " + text, "the block " + id, show("![[l#^" + id + "]]"));
    for (const char* s : {"![[佐藤#無い]]", "![[l#^無い]]", "![[l#^code]]", "![[無い]]", "![[bild.png]]", "[[佐藤]]", "`![[佐藤]]`", "```\n![[佐藤]]\n```", "\\![[佐藤", "![[", "![[]]", "![[#x]]", "![[a]]"}) check(show(s) == s, std::string("nothing is shown for ") + s, show(s));
    read.clear(); for (const char* s : {"![[../outside/o]]", "![[../../etc/passwd]]", "![[/etc/passwd]]", "![[C:\\Windows\\x]]", "![[.obsidian/x]]", "![[人/../../o]]"}) check(show(s) == s && read.empty(), std::string("nothing is even opened for ") + s);
    const std::string circle = show("![[b]]"); check(circle == "![[b]]\n> (The text of b:)\n> 二\n> ![[a]]\n> ![[c]]" && read.size() == 1, "one level, so that a circle ends", circle); check(show("![[b]] ![[B]]\n![[b]]") == "![[b]] ![[B]]\n> (The text of b:)\n> 二\n> ![[a]]\n> ![[c]]\n![[b]]", "each once");
    const std::string l = show("![[long]]"); check(l.ends_with("x…") && l.size() < 4100, "cut between two characters"); std::string many; for (int i = 0; i < 50; i++) { v["n" + std::to_string(i) + ".md"] = std::string(5000, 'y'); notes.push_back("n" + std::to_string(i) + ".md"); many += "![[n" + std::to_string(i) + "]]\n"; }
    check(show(many).size() < 18000, "of many only the first", std::to_string(show(many).size())); check(with_embeds("![[b]]", "a.md", notes, [](const std::string&) -> std::string { throw std::runtime_error("only online"); }) == "![[b]]", "one that is not to be read");
}

void links() {
    std::map<std::string, std::string> v = {{"計画.md", "x"}, {"a.md", "[[計画|p]]\r\n"}, {"仕事/b.md", "[p](../%E8%A8%88%E7%94%BB.md) ![[計画#x]]"}, {"c.md", "---\nup: \"[[計画]]\"\n---\n"}, {"code.md", "`[[計画]]`\n```\n[[計画]]\n```\n"}, {"self.md", "[[self]] [[#x]] [[無い]] [[bild.png]] [w](https://a.example/計画.md)"},
        {"o.md", "[[../../計画]] [[../計画]]"}, {"r1.md", "[[r2]]"}, {"r2.md", "[[r1]]"}, {"仕事/計画2.md", ""}, {"locked.md", "?"}};
    std::vector<std::string> notes, files{"bild.png"}; for (auto& x : v) { notes.push_back(x.first); files.push_back(x.first); } const auto read = [&](const std::string& p) { if (p == "locked.md") throw std::runtime_error("online"); return v.at(p); };
    auto r = linked("計画.md", notes, files, read); check(joined(r.notes) == "a.md,c.md,仕事/b.md" && r.unread == 1, "who links to a note", joined(r.notes)); r = linked("", notes, files, read); check(joined(r.notes) == "code.md,o.md,self.md,仕事/計画2.md" && r.unread == 1, "notes without links, a link that leaves the vault is none", joined(r.notes));
    const auto takes = [&](const std::string& piece, int many) { std::string& s = v["code.md"]; s.clear(); for (int i = 0; i < many; i++) s += piece; const double t = now_s(); linked("計画.md", notes, files, read); return now_s() - t; };
    for (const char* piece : {"[[", "[[a]]", "](<\n"}) { double times = 0; for (int i = 0; i < 4 && (!i || times > 8); i++) { const double few = takes(piece, 75000); times = takes(piece, 300000) / few; } check(times <= 8, std::string("four times as much of ") + piece + " takes about four times as long, not sixteen", std::to_string(times)); }
    check(joined(linked("r1.md", notes, files, read).notes) == "r2.md", "a circle"); check(linked("", notes, files, read, -1).unread == notes.size() && linked("", notes, files, read, -1).notes.empty(), "out of time nothing is claimed");
}

void queries() {
    const std::string note = "---\ntags: [仕事/会議, Home]\n---\r\n予算の会議は月曜。\r\n担当は Star Wars 係\r\n#急ぎ `#code`\r\nコーヒー 牛乳\r\n"; int read = 0;
    const auto fits = [&](const std::string& q) { return Note_query(q).fits("日記/2026/Trip 京都.md", [&]() -> const std::string& { read++; return note; }); };
    for (const char* q : {"tag:仕事", "tag:#仕事/会議", "tag:home", "tag:急ぎ", "path:日記", "path:\"2026/trip\"", "file:京都", "file:.md OR x", "line:(予算 月曜)", "line:\"star wars\"", "\"の会議は\"", "予算 -旅行", "無い OR 牛乳", "無い OR (牛乳 -茶)", "-tag:休み", "tag:(休み OR home)", "こーひー　牛乳", "京都 会議", "line:(コーヒー -予算)", "path:日記 tag:home 予算", "-(茶 会議)", "ＳＴＡＲ OR x"}) check(Note_query(q).any == (std::string("京都 会議 こーひー　牛乳").find(q) == std::string::npos) && fits(q), std::string("fits: ") + q);
    for (const char* q : {"tag:仕", "tag:code", "tag:会議", "path:京都/", "file:日記", "line:(予算 担当)", "\"予算は\"", "予算 -月曜", "-京都", "無い OR 茶", "tag:home tag:休み", "予算 (茶 OR 紅茶)", "-(予算 会議)"}) check(!fits(q), std::string("does not: ") + q);
    read = 0; fits("path:仕事 予算 tag:home line:x"); fits("-file:trip 予算"); check(!read, "no note is opened whose path tells");
    for (const char* q : {"", "予算 会議", "2026-12-27 歯医者", "e-mail - 牛乳", "ORACLE", "(株)山田", "https://a.example/x", "file:///etc", "tag:", "path: ", "\"\"", "\"", "-", "((((", "))", "Re:ゼロ", "10:30"}) check(!Note_query(q).any, std::string("no syntax: ") + q); check(!Note_query("\"a b\" OR c").strict && Note_query("a -b").strict, "how sure it is meant so");
    std::string deep, lines; for (int i = 0; i < 100000; i++) deep += "-("; for (int i = 0; i < 1000; i++) lines += "line:"; fits(deep); fits(lines + "x"); fits("\xE3\x80 tag:\xFF line:\xE3"); check(fits(lines + "予算"), "nonsense does no harm");
}

void in_chat(const fs::path& d) {
    const fs::path vault = d / fs_path("保管庫"); put(vault / fs_path("旅行.md"), "# 旅行\r\n持ち物は ![[持ち物#冬]]\r\n![[o]] ![[../outside/o]] ![[.obsidian/x]] ![[out/o]]\r\n"); put(vault / fs_path("持ち物.md"), "## 夏\n帽子\n## 冬\n手袋とマフラー\n![[旅行]]\n"); put(vault / fs_path("仕事/会議.md"), "---\ntags: [work]\n---\n予算の話。[[旅行]]\n"); put(vault / fs_path("仕事/古い会議.md"), "#work 予算の話。済み。\n"); put(vault / fs_path("一人.md"), "予算の話。\n"); put(vault / ".obsidian/x.md", "秘密 [[旅行]] #work"); put(d / "outside/o.md", "外の秘密 [[旅行]] #work");
    std::error_code ec; fs::create_directory_symlink(d / "outside", vault / "out", ec); fs::create_symlink(d / "outside/o.md", vault / "o.md", ec);
    Secret me; random_bytes(me.b, 32); Notes n(utf8(d / "home"), me); n.choose(utf8(vault), ""); for (int i = 0; i < 500 && !n.fit("x").whole; i++) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    const auto f = n.open("旅行", "x"); check(n.open("「旅行」", "x").notes.size() == 1, "a title whose last sign ends like a bracket"); const std::string s = f.notes.empty() ? "" : f.notes[0].excerpts[0]; check(has(s, "> ## 冬\n> 手袋とマフラー\n> ![[旅行]]") && !has(s, "帽子") && !has(s, "秘密"), "read with what it shows, and nothing from outside, hidden or behind a link", s);
    const auto ask = [&](std::vector<std::string> q) { std::set<std::string> r; for (auto& x : n.search("予算", q).notes) r.insert(x.title); return joined(r); };
    check(ask({"tag:work", "予算を探す"}) == "会議,古い会議", "by tag", ask({"tag:work", "予算を探す"})); check(ask({"path:仕事 -済み"}) == "会議" && ask({"\"予算の話\" -tag:work"}) == "一人" && ask({"file:会議 OR file:一人"}) == "一人,会議,古い会議" && ask({"line:(予算 済み)"}) == "古い会議", "path, without, OR, line");
    check(ask({"tag:none"}).empty() && ask({"path:obsidian"}).empty() && ask({"path:out"}).empty() && ask({"\"外の秘密\" tag:work"}).empty(), "nothing where nothing fits"); check(has(ask({"\"予算の無い話\""}), "一人"), "a phrase that is nowhere is searched for as words");
    check(has(ask({"予算", "-予算"}), "一人"), "the last of several is a sentence");
    VaultTools t(n, utf8(d / "home"), me); const auto list = [&](const char* links, const char* folder = "", const char* tag = "") { ChatFormat::Call c; c.name = "list_notes"; c.args = {{"links", links}, {"folder", folder}, {"tag", tag}}; return t.call(c, [](const std::string& x) { return x == "3" ? "旅行.md" : x; }, {}, {}); };
    for (const char* x : {"3", "旅行", "[[旅行]]"}) { const std::string l = list(x).text; check(has(l, "持ち物.md") && has(l, "仕事/会議.md") && !has(l, "古い") && !has(l, "一人") && !has(l, "x.md") && !has(l, "o.md"), std::string("the model learns who links to ") + x, l); } check(list("3").notes && !has(list("3", "仕事").text, "持ち物"), "in a folder");
    const std::string l = list("orphans").text; check(has(l, "一人.md") && has(l, "古い会議.md") && !has(l, "旅行") && !has(l, "持ち物") && !has(list("orphans", "", "work").text, "一人"), "and which notes stand alone", l); check(has(list("一人").text, "no such note") && has(list("無い名前").text, "Error"), "nobody links to it, and it is not there"); check(has(list("").text, "一人.md") && has(list("").text, "旅行.md"), "without it all");
    for (const char* q : {"旅行のノートへのバックリンクは？", "孤立したノートを教えて", "このノートにリンクしているノートは？", "Which notes are orphans?"}) check(VaultTools::orders(q), std::string("asks for a list: ") + q);
}

void attached() {
    const std::vector<std::string> all{"a/x.png", "b/x.png", "見積書.pdf", "c d.pdf"}; const auto of = [&](const char* s, const char* path = "b/n.md") { std::string r; for (auto& x : files_in(s, path, all)) r += x.path + (x.page ? "#" + std::to_string(x.page) : "") + ";"; return r; };
    check(of("[z](c%20d.pdf#page=12) ![[x.png|300]] [[見積書.pdf]] ![[見積書.pdf#page=3]] ![[x.png]]") == "b/x.png;見積書.pdf#3;c d.pdf#12;見積書.pdf;", "files that a note shows come first, then those it links to, each once", of("[z](c%20d.pdf#page=12) ![[x.png|300]] [[見積書.pdf]] ![[見積書.pdf#page=3]] ![[x.png]]"));
    check(of("![](https://x.example/x.png) `![[x.png]]` ![[../../x.png]] ![[/etc/x.png]] ![[]] ![[none.png]]").empty(), "nothing from the web, out of code or from outside", of("![](https://x.example/x.png) `![[x.png]]` ![[../../x.png]] ![[/etc/x.png]] ![[]] ![[none.png]]"));
}

void many(const fs::path& d) {
    const int n = std::getenv("MANY") ? std::atoi(std::getenv("MANY")) : 2000; const fs::path vault = d / "many"; for (int i = 0; i < n; i++) { std::string s = "---\ntags: [t" + std::to_string(i % 50) + "]\n---\n"; for (int k = 0; k < 40; k++) s += "予算の会議は計画どおりに進み、報告は月曜の project にする。番号" + std::to_string(i * 40 + k) + "。\n"; if (i % 10) for (int k = 1; k < 6; k++) s += "[[記録" + std::to_string((i * k + 1) % n) + "]] "; put(vault / std::to_string(i % 97) / fs_path("記録" + std::to_string(i) + ".md"), s); }
    Secret me; random_bytes(me.b, 32); Notes one(utf8(d / "home2"), me); one.choose(utf8(vault), ""); Notes::Found f; for (int i = 0; i < 6000 && (f = one.open("記録1", "x")).read < n; i++) std::this_thread::sleep_for(std::chrono::milliseconds(20)); one.fit("x"); one.search("x", {});
    Vault_edit v(one, utf8(d / "home2"), me); const double before = (double)rss_bytes(); double most = before; bool end = false; std::thread look([&] { while (!end) { most = std::max(most, (double)rss_bytes()); std::this_thread::sleep_for(std::chrono::milliseconds(2)); } });
    const auto time = [&](const char* what, const std::function<bool()>& g) { const double t = now_s(); const bool ok = g(); const double s = now_s() - t; check(ok && s < 10, std::string("among many: ") + what); std::printf("     %d notes: %s %.0f ms\n", n, what, s * 1e3); };
    time("backlinks", [&] { return v.list("", "", "", "", false, "[[記録2]]").num("all") >= 1; }); time("orphans", [&] { v.list("", "", "", "", false, "orphans"); return true; }); time("path:", [&] { return !one.search("x", {"path:7/"}).notes.empty(); }); time("tag: and -", [&] { return one.search("x", {"tag:t7 -番号280。"}).notes.size() == size_t(std::min(8, n / 50 - (n > 7))); });
    time("line: that nothing fits", [&] { return one.search("x", {"line:(予算 無い言葉)"}).notes.empty(); }); time("a phrase", [&] { return one.search("x", {"\"番号" + std::to_string(n * 20) + "。\""}).notes.size() == 1; }); end = true; look.join(); std::printf("     %.0f MB of RAM more\n", (most - before) / 1e6);
#ifndef __SANITIZE_ADDRESS__
    check(most - before < 50e6, "within 50 MB of RAM");
#endif
}

int main() {
    const fs::path d = fs::temp_directory_path() / ("mk_vault_links_" + std::to_string((long long)(now_s() * 1e6))); fs::create_directories(d);
    embeds(); links(); attached(); queries(); in_chat(d); many(d); std::error_code ec; fs::remove_all(d, ec); std::printf(bad ? "%d FAILED\n" : "all passed\n", bad); return bad != 0;
}
