// One note with everything that Obsidian knows: whatever is changed in it, all the rest stays byte for byte as it was.
#include <chrono>
#include <cstdio>
#include <fstream>
#include <functional>
#include <sstream>
#include <tuple>

#include "platform.h"
#include "vault.h"
#include "vault_map.h"

using namespace mk; namespace fs = std::filesystem;
int bad = 0;
void check(bool ok, const std::string& what, const std::string& detail = "") { std::printf("%s %s%s\n", ok ? "ok  " : "FAIL", what.c_str(), ok || detail.empty() ? "" : (": " + detail).c_str()); bad += !ok; }
std::string crlf(const std::string& s) { std::string r; for (char c : s) r += c == '\n' ? "\r\n" : std::string(1, c); return r; }

const std::string kAll = R"(---
title: "全部: 一つに"
tags:
  - 旅
  - 仕事/会議
aliases: [すべて, "a, b"]
date: 2026-12-27
bei: "[[京都]]"
---
%% 目には見えない [[京都]]
# 見出しではない
- [ ] 隠れたタスク
%%
# 始め

本文に[^1]注と[[京都|都]]、![[京都#^x1|300]]、[京](京都.md)、`[[京都]]`、$a_b$、==印==、<!-- [[京都]] --> #タグ ^p1

> [!warning]- 注意 **大事**
> 中の行 [[京都]]
> - [ ] 箱のタスク
> > [!note]
> > 内側の行
>
> ```sh
> # 箱のコード
> ```

^box

## 表

| 名 | 数 |
|:---|---:|
| [[京都\|都]] | 1 |
| a \| b | `x|y` |

^t1

## 式

$$
# 式の行
a_1 = \frac{b}{c} \\
- [ ] d
$$

## 図

```mermaid
graph TD
  A[始点] --> B{[[京都]]}
  %% 図の注
  B --> C
```

~~~~js
```
# コードの行
- [ ] コードのタスク
~~~~

    字下げのコード

## やること

- [ ] 牛乳
	- [x] 低脂肪 ^m1
- [ ] 電話 #仕事 📅 2026-12-28
1. 一
2. 二

[^1]: 注の文 [[京都]]
    続きの行

    ```
    # 注のコード
    ```
[^長い]: 二つ目の注

***

%% 目次 フォルダ: 旅 ・ ここから「目次ここまで」の間は modelkaizo が書き換えます %%

- [[京都]] 好き

%% 目次ここまで %%

## 終わり
最後の行)";

std::string swap(const std::string& s, std::string a, std::string b, bool all = false) {
    size_t p = s.find(a); if (p == s.npos || (!all && s.find(a, p + 1) != s.npos)) { check(false, "the test itself: " + a); return s; }
    std::string r = s; for (; p != r.npos; p = all ? r.find(a, p + b.size()) : r.npos) r.replace(p, a.size(), b); return r;
}

void all_of_it(const fs::path& d, bool windows, bool bom) {
    const fs::path v = d / fs_path("保管庫"); fs::create_directories(v / fs_path("旅")); Secret who; for (int i = 0; i < 32; i++) who.b[i] = uint8_t(i + 1); Notes notes(utf8(d / "home"), who); notes.choose(utf8(v), "modelkaizo"); Vault_edit e(notes, utf8(d / "home"), who);
    const auto form = [&](const std::string& s) { return (bom ? "\xEF\xBB\xBF" : "") + (windows ? crlf(s) : s); }; const auto put = [&](const std::string& p, const std::string& s) { std::ofstream(v / fs_path(p), std::ios::binary) << s; };
    const auto get = [&](const std::string& p) { std::ifstream f(v / fs_path(p), std::ios::binary); std::ostringstream s; s << f.rdbuf(); return s.str(); }; const std::string note = "全部の目次.md", was = form(kAll), kind = std::string(windows ? "CRLF" : "LF") + (bom ? ", BOM: " : ": ");
    put(note, was); put("旅/京都.md", "寺 ^x1\n");
    const auto same = [&](const std::string& what, const std::string& now, const std::string& to, const std::string& from) {  // where they part
        size_t i = 0; while (i < now.size() && i < to.size() && now[i] == to[i]) i++; i = i < 30 ? 0 : i - 30; check(now == to, kind + what, "is <" + now.substr(i, 160) + "> instead of <" + to.substr(i, 160) + ">"); check(get(note) == from, kind + what + ", taken back");
    };
    const auto once = [&](const std::string& what, const std::string& to, const std::function<Change()>& plan) {
        try { const Change c = plan(); if (get(note) != was) check(false, kind + what + ": planning wrote"); e.apply(c.id, true); const std::string now = get(note); e.undo(c.id); same(what, now, form(to), was); } catch (const std::exception& x) { check(false, kind + what, x.what()); put(note, was); }
    };
    const auto add = [&](const char* heading, const std::string& text, const std::string& a, const std::string& b) { once(std::string("append to ") + (*heading ? heading : "the end"), swap(kAll, a, b), [&] { return e.append("全部の目次", heading, text); }); };
    add("", "足した行", "\n最後の行", "\n最後の行\n足した行"); add("始め", "足した行", "> ```\n\n^box\n", "> ```\n\n^box\n\n足した行\n"); add("表", "足した行", "\n^t1\n", "\n^t1\n\n足した行\n"); add("式", "足した行", "- [ ] d\n$$\n", "- [ ] d\n$$\n足した行\n"); add("図", "足した行", "    字下げのコード\n", "    字下げのコード\n足した行\n");
    add("やること", "- [ ] 足した", "\n%% 目次ここまで %%\n", "\n%% 目次ここまで %%\n- [ ] 足した\n");
    const auto put_in = [&](const char* old, const char* neu) { once(std::string("replace ") + old, swap(kAll, old, neu), [&] { return e.replace("全部の目次", old, neu); }); };
    for (const auto& [a, b] : {std::pair{"中の行", "別の行"}, {"内側の行", "一\n> > 二"}, {"**大事**", "*小さい*"}, {"| a \\| b |", "| c \\| d |"}, {"\\frac{b}{c} \\\\", "\\frac{c}{b}"}, {"B --> C", "B --> D\n  D --> A"}, {"見えない", "見えにくい"}, {"注の文", "注の言葉"}, {"続きの行", "続き"}, {"二つ目の注", "二つ目"}, {"字下げのコード", "コード"}, {"全部: 一つに", "全部"}, {"本文に[^1]注と", "本文と"}, {"==印==", "**印**"}, {"最後の行", ""}}) put_in(a, b);
    once("task", swap(kAll, "- [ ] 牛乳", "- [x] 牛乳"), [&] { return e.task("全部の目次", "牛乳", true); }); once("task in a callout", swap(kAll, "> - [ ] 箱", "> - [x] 箱"), [&] { return e.task("全部の目次", "箱のタスク", true); }); once("task with a name", swap(kAll, "- [x] 低脂肪", "- [ ] 低脂肪"), [&] { return e.task("全部の目次", "低脂肪", false); });
    for (const char* x : {"コードのタスク", "隠れたタスク", "- [ ] d"}) { bool no = false; try { e.task("全部の目次", x, true); } catch (const std::exception&) { no = true; } check(no, kind + "no task: " + x); }
    once("property", swap(kAll, "date: 2026-12-27", "date: 2026-12-28"), [&] { return e.property("全部の目次", "date", "2026-12-28"); }); once("property, new", swap(kAll, "bei: \"[[京都]]\"\n", "bei: \"[[京都]]\"\nstatus: 完了\n"), [&] { return e.property("全部の目次", "status", "完了"); }); once("property, a list", swap(kAll, "  - 仕事/会議\n", "  - 仕事/会議\n  - 新\n"), [&] { return e.property("全部の目次", "tags", "旅, 仕事/会議, 新"); }); once("property, out", swap(kAll, "date: 2026-12-27\n", ""), [&] { return e.property("全部の目次", "date", ""); });
    {   // Links follow a note that gets another name, but not where they are only shown as text.
        std::string to = swap(kAll, "[[京都", "[[古都", true); to = swap(to, "(京都.md)", "(古都.md)"); for (const char* x : {"`[[古都]]`", "B{[[古都]]}"}) to = swap(to, x, swap(x, "古都", "京都"));
        for (const char* x : {"見えない [[古都]]", "<!-- [[古都]] -->"}) if (const std::string y = swap(x, "古都", "京都"); true) { const Change c = e.move("京都", "古都"); e.apply(c.id, true); const bool stays = get(note).find(y) != std::string::npos; e.undo(c.id); if (stays) to = swap(to, x, y); }  // in a comment it may be either
        once("move", to, [&] { return e.move("京都", "古都"); });
    }
    {   // The part of the overview.
        put("旅/奈良.md", "鹿\n"); const Json l = keep_maps(notes, e); const std::string now = get(note); if (l.a.size() == 1) e.undo(l.a[0].str("id")); same("map", now, form(swap(kAll, "- [[京都]] 好き\n", "- [[京都]] 好き\n- [[奈良]]\n")), was);
    }
    {   // A link to each kind of line: only a name comes to it, and those that have one keep it.
        const std::string n = kAll; int line = 0, named = 0; std::istringstream in(n); for (std::string x; std::getline(in, x);) {
            line++; std::pair<std::string, Change> r; try { r = e.link_to("全部の目次", line); } catch (const std::exception&) { continue; } if (r.second.id.empty()) { named++; continue; }
            e.apply(r.second.id); std::string now = get(note); const std::string id = r.first.substr(r.first.find('^'), 7); const size_t at = now.find(id); if (at == now.npos || now.find(id, at + 1) != now.npos) { check(false, kind + "a name for line " + std::to_string(line)); break; }
            size_t a = at, b = at + id.size(); while (a && std::string(" \r\n").find(now[a - 1]) != std::string::npos) a--; while (b < now.size() && std::string("\r\n").find(now[b]) != std::string::npos) b++; std::string x1 = now.substr(0, a) + now.substr(b), y1 = was; for (std::string* s : {&x1, &y1}) { std::erase(*s, '\n'); std::erase(*s, '\r'); std::erase(*s, ' '); }
            const bool found = e.link_to("全部の目次", line).first == r.first; e.undo(r.second.id); if (x1 != y1 || !found || get(note) != was) check(false, kind + "a name for line " + std::to_string(line) + ": " + x, now.substr(a > 60 ? a - 60 : 0, 160));
        }
        check(named >= 5, kind + "lines that have a name or are headings", std::to_string(named));
    }
    // Behind something that would take the new line for its own.
    put(note, form("x")); for (const auto& [last, text, gap] : {std::tuple{"| a |\n|---|\n| 1 |", "行", true}, {"| a |\n|---|\n| 1 |", "| 2 |", false}, {"> [!note]\n> a", "行", true}, {"> [!note]\n> a", "> b", false}, {"> [!note]\n> a", "> [!tip]\n> b", true}, {"[^1]: a", "行", true}, {"[^1]: a", "[^2]: b", false}, {"> a\n\n^x1", "行", true}, {"```\n^x1\n```", "行", false}, {"$$\na\n$$", "行", false}, {"文", "行", false}, {"- a", "- b", false}})
        for (const bool end : {true, false}) { const std::string a = std::string("# 頭\n") + last + "\n", b = end ? "" : "\n# 次\n"; put(note, form(a + b)); const Change c = e.append("全部の目次", end ? "" : "頭", text); e.apply(c.id, true); const std::string now = get(note), to = form(a + (gap ? "\n" : "") + text + "\n" + b); e.undo(c.id); same(std::string("behind ") + last + ": " + text, now, to, form(a + b)); }
    // One that is never closed hides nothing.
    for (const char* x : {"$$ a", "%% a", "<!-- a"}) { const std::string a = std::string(x) + "\n\n# 次\n- [ ] b\n"; put(note, form(a)); bool good = true; try { e.apply(e.task("全部の目次", "b", true).id, true); good = get(note) == form(swap(a, "[ ]", "[x]")); } catch (const std::exception&) { good = false; } check(good, kind + "never closed: " + x); }
    put(note, was);
    check(get(note) == was, kind + "at the end as at the beginning");
}

int main() {
    const fs::path d = fs::temp_directory_path() / ("mk_vault_all_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())); int n = 0; for (const bool windows : {false, true}) for (const bool bom : {false, true}) try { all_of_it(d / std::to_string(n++), windows, bom); } catch (const std::exception& e) { check(false, "broke off", e.what()); }
    std::error_code ec; fs::remove_all(d, ec); std::printf("%s\n", bad ? "FAILED" : "all passed"); return bad != 0;
}
