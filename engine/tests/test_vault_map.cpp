// The overview of a theme (vault_map.h): the text for itself, and in a made-up vault.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <map>
#include <sstream>

#include "platform.h"
#include "vault.h"
#include "vault_map.h"

using namespace mk; namespace fs = std::filesystem;
int bad = 0;
void check(bool ok, const std::string& what, const std::string& detail = "") { std::printf("%s %s%s\n", ok ? "ok  " : "FAIL", what.c_str(), ok || detail.empty() ? "" : (": " + detail).c_str()); bad += !ok; }
template<class F> std::string fails(F f) { try { f(); return ""; } catch (const std::exception& e) { return e.what(); } }
bool has(const std::string& s, const std::string& x) { return s.find(x) != s.npos; }
std::string swap(std::string s, const std::string& a, const std::string& b) { const size_t p = s.find(a); return p == s.npos ? "(no " + a + ")" : s.replace(p, a.size(), b); }
std::string body(const std::string& s) { const size_t a = s.find("%%\n\n") + 4, b = s.find("%% 目次ここまで %%"); return a < b && b != s.npos ? s.substr(a, b - a) : "(none)" + s; }

void texts() {
    const std::vector<Listed> l{{"旅/奈良.md", "[[奈良]]", ""}, {"旅/2026/京都.md", "[[旅/2026/京都]]", "2026"}, {"旅/伊勢.md", "[[伊勢]]", ""}}; const std::string one = with_map("", "旅", l);
    check(body(one) == "- [[伊勢]]\n- [[奈良]]\n- 2026/\n\t- [[旅/2026/京都]]\n\n", "links in order, by folders", one); check(theme_of(one) == "旅" && theme_of(with_map("", "#旅/国内", l)) == "#旅/国内" && theme_of("x\n").empty(), "the theme is found again");
    check(with_map(one, "旅", l) == one, "the same notes, the same text"); const std::string in = "前\n\n" + one + "\n後 [[x]]\n"; auto more = l; more.push_back({"旅/金沢.md", "[[金沢]]", ""}); const std::string now = with_map(in, "旅", more);
    check(now.starts_with("前\n\n%%") && now.ends_with("%%\n\n後 [[x]]\n") && has(now, "- [[金沢]]\n") && only_map(in, now) && only_map(now, in), "a note comes and goes, nothing else is touched", now);
    check(with_map("前", "旅", l) == "前\n\n" + one, "at the end of a note that is there");
    // What the person writes in it.
    const std::string own = swap(swap(one, "- [[奈良]]\n", "- [[奈良]] 鹿がいる\n大事な行\n"), "- [[伊勢]]", "- [[伊勢|お伊勢さん]]"); check(with_map(own, "旅", l) == with_map(with_map(own, "旅", l), "旅", l) && has(with_map(own, "旅", l), "- [[奈良]] 鹿がいる\n") && has(with_map(own, "旅", l), "\n大事な行\n") && has(with_map(own, "旅", l), "[[伊勢|お伊勢さん]]"), "words behind a link and other lines stay", with_map(own, "旅", l));
    auto two = l; two[0].link = "[[旅/奈良]]"; check(has(with_map(own, "旅", two), "- [[旅/奈良]] 鹿がいる\n") && only_map(own, with_map(own, "旅", two)), "a longer link where there are two of a name now", with_map(own, "旅", two));
    const std::vector<Listed> less(l.begin() + 1, l.end()); check(has(with_map(own, "旅", less), "- [[奈良]] 鹿がいる\n") && !has(with_map(one, "旅", less), "奈良"), "a note goes: its bare link, too, but not the person's words", with_map(own, "旅", less));
    check(!only_map(own, one) && !only_map(one, swap(one, "%% 目次", "x\n%% 目次")) && !only_map("a", "b") && !only_map(one, with_map("", "#旅", l)), "what is no renewal is none");
    auto unsure = l; unsure[0].sure = false; check(with_map(one, "旅", unsure) == one && !has(with_map("", "旅", unsure), "奈良"), "one that cannot be read stays, and is not added");
    for (const std::string& s : {swap(one, "%% 目次ここまで %%", ""), one + one, "%% 目次ここまで %%\n" + one, one.substr(one.find('\n'))}) check(theme_of(s).empty() && !fails([&] { with_map(s, "旅", l); }).empty(), "marks that are not whole: hands off");
    check(!has(one, "#") && with_map(one, "旅", {}) == with_map(with_map(one, "旅", {}), "旅", {}), "no notes left");
}

void vault(const fs::path& d) {
    const fs::path v = d / fs_path("保管庫"); fs::create_directories(v); Secret who; for (int i = 0; i < 32; i++) who.b[i] = uint8_t(i + 1); Notes notes(utf8(d / "home"), who); notes.choose(utf8(v), "modelkaizo"); Vault_edit e(notes, utf8(d / "home"), who);
    const auto set = [&](const std::string& p, const std::string& s) { fs::create_directories((v / fs_path(p)).parent_path()); std::ofstream(v / fs_path(p), std::ios::binary) << s; }; const auto get = [&](const std::string& p) { std::ifstream f(v / fs_path(p), std::ios::binary); std::ostringstream s; s << f.rdbuf(); return f ? s.str() : "(none)"; };
    const std::string map = "modelkaizo/目次/旅の目次.md"; set("旅/京都.md", "寺 #国内\n"); set("旅/2026/奈良.md", "鹿\n"); set("別/奈良.md", "#国内\n"); set("modelkaizo/会話/話.md", "#国内\n"); set(".obsidian/templates.json", "{\"folder\": \"型\"}"); set("型/旅.md", "#国内\n");
    const Change c = plan_map(notes, e, "旅/"); check(get(map) == "(none)", "planning writes nothing"); e.apply(c.id); check(body(get(map)) == "- [[京都]]\n- 2026/\n\t- [[旅/2026/奈良]]\n\n", "of a folder", get(map)); check(plan_map(notes, e, "旅").id.empty() && keep_maps(notes, e).a.empty(), "nothing to renew");
    e.apply(plan_map(notes, e, "#国内").id); const std::string tagged = "modelkaizo/目次/国内の目次.md"; check(body(get(tagged)) == "- 別/\n\t- [[別/奈良]]\n- 旅/\n\t- [[京都]]\n\n", "of a tag: neither conversations nor templates", get(tagged)); check(!e.list("", "国内", "", "", false).find("notes")->a.empty() && !has(e.list("", "国内", "", "", false).dump(), "目次"), "it has not the tag itself");
    // The person writes in it, and notes come, go and get other names.
    set(map, "私の言葉\n" + swap(get(map), "- [[京都]]", "- [[京都]] また行く") + "\n終わり\n"); set("旅/伊勢.md", "海\n"); fs::remove(v / fs_path("旅/2026/奈良.md")); fs::rename(v / fs_path("別/奈良.md"), v / fs_path("別/鹿.md"));
    const Json done = keep_maps(notes, e, "c1"); const std::string now = get(map); check(done.a.size() == 2 && now.starts_with("私の言葉\n") && now.ends_with("%%\n\n終わり\n") && body(now) == "- [[京都]] また行く\n- [[伊勢]]\n\n" && has(get(tagged), "[[鹿]]") && !has(get(tagged), "奈良"), "renewed, unasked, though the person has written in it", now + get(tagged));
    e.apply(e.move("旅/京都", "旅/古都").id, true); check(has(get(map), "- [[古都]] また行く") && (keep_maps(notes, e), has(get(map), "- [[古都]] また行く")), "another name", get(map));
    { std::string s = get(map), r; for (char x : s) r += x == '\n' ? "\r\n" : std::string(1, x); set(map, r); set("旅/東京.md", "塔\n"); keep_maps(notes, e); const std::string n = get(map); check(has(n, "- [[東京]]\r\n") && size_t(std::count(n.begin(), n.end(), '\n')) == size_t(std::count(n.begin(), n.end(), '\r')), "CRLF stays", n); }
    fs::create_directories(v / fs_path("他")); fs::rename(v / fs_path(map), v / fs_path("他/私の目次.md")); set("旅/大阪.md", "城\n"); keep_maps(notes, e); check(has(get("他/私の目次.md"), "[[大阪]]") && get(map) == "(none)", "it is found where the person has put it", get("他/私の目次.md"));
    set("他/私の目次.md", swap(get("他/私の目次.md"), "%% 目次ここまで %%", "")); const std::string broken = get("他/私の目次.md"); set("旅/神戸.md", "港\n"); keep_maps(notes, e); check(get("他/私の目次.md") == broken, "a mark is gone: nothing is written");
    check(has(fails([&] { plan_map(notes, e, "山"); }), "no folder 山") && has(fails([&] { plan_map(notes, e, "#山"); }), "no notes") && !fails([&] { plan_map(notes, e, " # "); }).empty() && !fails([&] { plan_map(notes, e, ""); }).empty(), "what cannot be is said");
    // Links to a line by some of its words, and the names of lines.
    set("段.md", "一つ目の段落\n\n二つ目 の段落\n"); const auto [link, name] = e.link_to("段", "二つ目の"); e.apply(name.id); const std::string id = link.substr(link.find('^'), 7); check(has(get("段.md"), "二つ目 の段落 " + id + "\n") && e.link_to("段", "二つ目").first == link && e.link_to("段", "二つ目").second.id.empty(), "a line gets a name, once", get("段.md"));
    check(has(fails([&] { e.link_to("段", "段落"); }), "1, 3") && has(fails([&] { e.link_to("段", "三つ目"); }), "No line"), "which line must be clear");
    check(has(fails([&] { e.replace("段", "二つ目 の段落 " + id, "別の言葉"); }), id) && fails([&] { e.replace("段", "二つ目 の段落", "別の言葉"); }).empty() && fails([&] { e.replace("段", "二つ目 の段落 " + id + "\n", ""); }).empty() && fails([&] { e.replace("段", "二つ目 の段落 " + id, "別 " + id); }).empty(), "a line that stays keeps its name", id);
    check(has(fails([&] { e.append("段", "", "三 " + id); }), "twice") && has(fails([&] { e.replace("段", "一つ目の段落", "一 " + id); }), "twice"), "no name twice");
}

int main() {
    const fs::path d = fs::temp_directory_path() / ("mk_vault_map_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())); texts(); try { vault(d); } catch (const std::exception& e) { check(false, "the vault", e.what()); } std::error_code ec; fs::remove_all(d, ec);
    std::printf("%s\n", bad ? "FAILED" : "all passed"); return bad != 0;
}
