#include "vault_tools.h"
#include "request.h"
#include "vault_pages.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <utility>

#include "platform.h"
#include "search_need.h"
#include "vault_map.h"
#include "vault_views.h"

namespace mk {
namespace {
constexpr const char* kActions[] = {"create", "append", "replace", "task", "property", "move", "delete", "undo", "map", "link"};
constexpr int kDays = 31;             // as long as a change can be undone
constexpr size_t kAround = 160, kShown = 1200;  // bytes on the page: before and behind a changed place, and of itself

bool has(const std::string& s, std::initializer_list<const char*> l) { return std::any_of(l.begin(), l.end(), [&](const char* x) { return s.find(x) != s.npos; }); }
std::string lower(std::string s) { for (char& c : s) if (c >= 'A' && c <= 'Z') c += 32; return s; }
std::string bare(const std::string& s, const char* what) { const size_t a = s.find_first_not_of(what); return a == s.npos ? "" : s.substr(a, s.find_last_not_of(what) + 1 - a); }
bool within(const std::string& s, size_t i) { return i < s.size() && ((unsigned char)s[i] & 0xC0) == 0x80; }  // in the middle of a sign
std::string cut(const std::string& s, size_t most) { if (s.size() <= most) return s; while (most && within(s, most)) most--; return s.substr(0, most) + "…"; }
std::string title(const std::string& file) { const size_t a = file.rfind('/') + 1; return file.substr(a, file.size() - a - (file.ends_with(".md") ? 3 : 0)); }
// How long both begin and end alike: what stands between is what changed.
std::pair<size_t, size_t> alike(const std::string& a, const std::string& b) {
    const size_t n = std::min(a.size(), b.size()); size_t p = 0, e = 0; while (p < n && a[p] == b[p]) p++;
    while (p && (within(a, p) || within(b, p))) p--;
    while (e < n - p && a[a.size() - 1 - e] == b[b.size() - 1 - e]) e++;
    while (e && (within(a, a.size() - e) || within(b, b.size() - e))) e--;
    return {p, e};
}
std::string shown_at(const std::string& path) {
    std::string r = "obsidian://open?path="; for (const unsigned char c : path) { if (std::isalnum(c) ? c < 128 : c && std::strchr("-_.~", c)) { r += char(c); continue; } char b[4]; std::snprintf(b, sizeof b, "%%%02X", c); r += b; }
    return r;
}
std::string state(const Json& c) { return c.str("state"); }
std::string trimmed(const std::string& s) { const size_t a = s.find_first_not_of(" \t\r\n"); return a == s.npos ? "" : s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1); }
std::string days_date(int day) { const std::chrono::year_month_day d{std::chrono::sys_days{std::chrono::days{day}}}; char s[32]; std::snprintf(s, sizeof s, "%04d-%02u-%02u", int(d.year()), unsigned(d.month()), unsigned(d.day())); return s; }
std::string ascii_digits(const std::string& s) { std::string r; for (size_t i = 0; i < s.size(); i++) if (s.compare(i, 2, "\xEF\xBC") == 0 && i + 2 < s.size() && uint8_t(s[i + 2]) >= 0x90 && uint8_t(s[i + 2]) <= 0x99) r += char('0' + uint8_t(s[i + 2]) - 0x90), i += 2; else r += s[i]; return r; }
bool card_number(const std::string& s) {  // 13 to 19 digits, in groups or not, with the right check digit
    for (size_t i = 0; i < s.size(); i++) if (std::isdigit((unsigned char)s[i]) && (!i || !std::isdigit((unsigned char)s[i - 1]))) {
        std::string d; for (size_t k = i; k < s.size() && (std::isdigit((unsigned char)s[k]) || ((s[k] == ' ' || s[k] == '-') && k + 1 < s.size() && std::isdigit((unsigned char)s[k + 1]))); k++) if (s[k] != ' ' && s[k] != '-') d += s[k];
        if (d.size() < 13 || d.size() > 19) continue;
        int sum = 0; for (size_t k = 0; k < d.size(); k++) { int x = d[d.size() - 1 - k] - '0'; if (k % 2) x = x > 4 ? 2 * x - 9 : 2 * x; sum += x; }
        if (sum % 10 == 0) return true;
    }
    return false;
}
// Obsidian loads pictures and frames from the web as soon as it shows a note, and their addresses can carry something away. One that the person
// did not name becomes a link, or words that are only shown.
std::string plain(const std::string& text, const std::string& words) {
    static const std::regex picture(R"(!(\[(?!\[)[^\]\n]*\](\(\s*<?((https?:)?//[^\s)>]*)|\[|(?!\())))", std::regex::icase), tag(R"(<((?!a\s)[a-z][a-z0-9-]*[\s/][^>]*//[^\s"'>)]*))", std::regex::icase); std::string s = text;
    for (const auto& [e, with] : {std::pair{&picture, ""}, std::pair{&tag, "&lt;"}}) {
        std::string r; size_t at = 0; for (std::sregex_iterator i(s.begin(), s.end(), *e), end; i != end; ++i) {
            const std::string x = i->str(); const size_t a = x.find("//"); r.append(s, at, size_t(i->position()) - at); at = size_t(i->position()) + x.size(); r += (a == x.npos ? s.find("]:") == s.npos : x.size() > a + 5 && words.find(x.substr(a)) != words.npos) ? x : with + x.substr(1);
        }
        s = r + s.substr(at);
    }
    return s;
}
const std::pair<std::string, std::string> kNamed[] = {{"", "のノート"}, {"「", "」"}, {"[[", "]]"}};
const char* const kNotAsked = "Refused, nothing was changed: the user has not asked for this. On your own you may only make new notes and add to old ones. If it would help, offer it in the answer.";
}  // namespace

const std::vector<Function> VaultTools::kFunctions = {
    {"list_notes", "List notes, or the open tasks in them, the newest first.", {{"folder", "Only in this folder, or empty"}, {"tag", "Only with this tag, or empty"}, {"period", "One day or two with .. between them, like 2026-12-21..2026-12-27, or empty"}, {"tasks", "yes: the open tasks instead of the notes, otherwise no"}, {"links", "A note: only those that link to it. orphans: only those without any link. bookmarks: what the user has bookmarked. Otherwise empty"}}},
    {"change_note", "Make one change to the user's notes. The result says whether it was made.", {
        {"action", "create: a new note. append: add text. replace: put new words in place of old ones, or take a line out. task: tick a task that is done or open it again; the line stays. property: set a property. move: rename or move a note, all links follow. delete: into the trash. undo: take back the latest change of the note. map: make or renew an overview note with links to all notes of a folder or tag. link: make a link to one line of the note, for another note or the answer"},
        {"note", "The number of the note, its path or its title; today: the daily note of today; open: the note that is open in Obsidian. For create the title of the new note, or its path with folders. For map the folder, or the tag with # before it. With .canvas at the end of its title it is a canvas, with .base a table of notes"},
        {"place", "replace: the old words exactly as they stand in the note. append: the heading to add under, or empty for the end. task: the words of the task. property: its name. link: some words of the line. Otherwise empty"},
        {"text", "create and append: the text in Markdown. What stands in this conversation already is not written out: with nothing but <<message>> here the program puts in what the user has pasted, word for word, with <<answer>> your last answer, with <<list.md>> the file of this name, with <<message: Tools>> only the part under this heading, with <<message: Tools .. Rules>> all parts from one to the other, both included. For .canvas only such lines, places are found: \"- buy milk\" or \"- [[note]]\" is a card, \"buy milk -> cook\" an arrow (its label, if one is wanted, behind a colon), \"# Today\" begins a group. For .base lines like: folder: x, tag: x, where: status != \"done\", columns: file.name, status, sort: status asc, view: table or cards. replace: the new words, or empty to take the old ones out. task: done or open. property: the value, or empty to take it out. move: the new title or path. link: the note to write the link into, or empty. Otherwise empty"}}}};
const char* const VaultTools::kUse = R"T(ノートの作成・追記・修正・チェック・改名・移動・削除・取り消しを頼まれたら、返事に書くだけにせず change_note を呼び出す。変更が複数あれば一つずつ続けて呼び出す。ノートの一覧、期間やタグやリンク元で選ぶこと、ブックマーク、終わっていないタスクには list_notes を使う。「このノート」「開いているノート」は note に open、「今日のノート」は today と書く。貼り付けられた文、前の返事、ファイルをそのまま残すときは書き写さず、text を <<message>>、<<answer>>、<<ファイル名>> だけにする。その一部なら <<message: 見出し>> とする。言葉を直す前に open_note でそのノートを読む。ノートや日記をまとめるときは、先に list_notes で探して open_note で一つずつ全部読み、そこに書いてあることだけを書く。
Say that a note was changed only if the result of change_note begins with Done. Without being asked you may only make new notes and add to old ones.)T";
bool VaultTools::mine(const std::string& f) { return f == "list_notes" || f == "change_note"; }

bool VaultTools::means_open(const std::string& q) { return has(lower(q), {"このノート", "このメモ", "開いているノート", "開いてるノート", "開いているメモ", "開いてるメモ", "this note", "open note", "note i have open"}); }
bool VaultTools::adds(const std::string& question) {
    static const std::regex mark("(チェック(マーク)?|印|しるし)(を|も)?(入れ|付け|つけ)|書いてあ|書いてい|書いた"), add("足し|足す|追加|加え|作っ|作り|作成|入れ|書い|書き|登録|メモし|まとめ|保存|写し|残し(て|と)|(無|な)(けれ|かっ)|\\b(add|create|make|write|put|new|save|copy|note down|insert)\\b");
    return std::regex_search(std::regex_replace(lower(question.substr(0, 2000)), mark, " "), add);
}
bool VaultTools::of_tasks(const std::string& question) {
    const std::string q = lower(question.substr(0, 2000));
    static const std::regex task("タスク|やること|チェックリスト|買い物リスト|\\bto-?dos?\\b|\\btasks?\\b|\\bchecklist\\b"), state("済み|済ん|完了|終わ|終え|チェック|印を|外し|戻し|消し|消す|削除|残り|残って|一覧|\\b(done|tick|complete[d]?|check|finish(ed)?|left|open|remaining|uncheck|remove|delete)\\b"),
        world("調べ|検索|ネットで|最新|おすすめ|アプリ|マネージャ|スケジューラ|タスクバー|とは|\\b(search|look up|google|latest|apps?|manager|scheduler|taskbar)\\b");
    return std::regex_search(q, task) && std::regex_search(q, state) && !std::regex_search(q, world) && !Notes::asks_web(q);
}
// Without what tells of something written or changed before ("車のノートに書いてある", "先週追加した", "what did I write"), and without the form that the answer is to have ("表にして").
static std::string without_past(const std::string& question) {
    static const std::regex past("(に|で|へ)?(書い|足し|加え|入れ|付け|直し|変え|消し|残し|作っ|覚え|まとめ|メモし|記録し|登録し|(追加|追記|変更|修正|削除|保存|作成|更新|整理)し)(て(ある|あっ|あり|い(る|た|ま)|た|る(?!と))|と(いた|いて(ある|あっ|あり))|た(?!い|く|ら))|(に|で)?書かれ|にして(い(る|た|ま)|た)|に(ある|あっ|あり)|"
        "(表|一覧|箇条書き|リスト|要約|ひとこと|一言|一文|([0-9]|０|１|２|３|一|二|三)+行)(に|で)(して|まとめて|整理して)|書き方|\\b(did|have|had|do|where|what|when|which) (i|we|you) (ever |already |just |last )?\\w+|\\bto-?do list\\b|\\bmake (a|an) (list|table|summary)( of)?\\b");
    return std::regex_replace(lower(question.substr(0, 2000)), past, " ");
}
bool VaultTools::only_reads(const std::string& question) {
    static const std::regex writes("書(い|き|く|け|こ)|足(し|す|せ|そ)|加え|入れ|追加|追記|付け|つけて|外(し|す)|直(し|す|せ)|なおし|変え|変更|修正|置き換え|改名|(名前|題名)を|移(し|す|動)|消(し|す|せ)|削除|捨て|残(し|す)|保存|作(っ|成|る|れ|り)|つくって|まとめて[^。]*ノートに|ノートに[^。]*(まとめ|して)|にして|戻(し|す)|取り消|メモ(し|っ|と|を取)|記録(し|に|を付|をつ)|覚え(て|と)|控え|登録|更新|整理|並べ|片付|チェック(を|し)|済み|完了|リンク(を|し)|よろしく|頼(む|め|み|ん)|コピー|写(し|す)(て|と|も)|"
            "\\b(add|append|write|put|create|make|change|replace|fix|correct|rename|move|delete|remove|tick|check|undo|revert|save|set|update|log|remember|link|jot|note (this|that|down))\\b"),
        asks("\\?|？|(教え|見せ|見|読ん|探し|調べ|挙げ|あげ|まとめ|説明し|比べ|数え|出し|確認し)(て|で)(?!い|た|る|も|し|く(る|れた)|み)|教えろ|要約(し|を|$)|知りたい|(何|なに|いつ|どこ|どれ|どの|誰|だれ|いくつ|いくら|何時|っけ|かな|は)(。|\\s)*$|make (a|an) (list|table|summary)|^\\s*(what|when|where|which|who|how|why|is|are|do|does|did|tell|show|read|find|look|search|summari|list|give|explain|count|compare)\\b|\\b(tell|show|read) me\\b");
    static const std::regex shown("(教え|見せ|聞かせ|見|読ん|読み上げ|探し|調べ|挙げ|まとめ|要約し|説明し|比べ|数え|確認し)(て|で)(くれ|もら|いただ|頂|ほし|欲し)");
    const std::string q = without_past(question), rest = std::regex_replace(q, shown, " ");
    for (size_t a = 0, e; a < rest.size(); a = e + 3) { e = std::min(rest.find("。", a), rest.size()); if (Notes::to_be_done(rest.substr(a, e - a))) return false; }  // in any sentence
    return !std::regex_search(q, writes) && std::regex_search(std::regex_replace(lower(question.substr(0, 2000)), std::regex("こん(にち|ばん)は"), ""), asks);
}
std::string VaultTools::correction(const std::string& wish, const std::string& answer, const Json& changes, bool notes_on) {
    if (std::any_of(changes.a.begin(), changes.a.end(), [](const Json& c) { return state(c) == "made"; })) return "";
    const auto any = [](const std::string& s, const std::regex& r) { return std::regex_search(s, r); }; const std::string w = lower(wish.substr(0, 2000));
    static const std::string end = "(おいて|おけ|ください|下さい|くれる|くれない|くれ|ほしい|欲しい|もらえる|もらえます|もらえない|くれます|くれません|いただけます|ちょうだい|お願いします|お願い|か|ね|よ|な|。|！|？|!|\\?|\\s)*$";
    static const std::regex order("((変え|直し|なおし|けし|いれ|たし|コピーし|換え|替え|改め|消し|外し|足し|加え|増やし|減らし|ずらし|移し|動かし|残し|控え|メモし|(追加|追記|変更|修正|訂正|更新|改名|移動|削除|消去|保存|記録|登録|作成|予約|注文|購入|手配|送信|通知|リマインド|セット|設定)し|覚え|送っ|知らせ|思い出させ|起こし|声をかけ|(ノート|メモ)(?:を)?作っ)て|忘れないで|にして|(書い|入れ|いれ|し|直し|変え|消し|上げ|下げ|作っ|覚え)(ておいて|といて)|(予約|アラーム|タイマー|リマインダー)(?:を)?(取っ|とっ|入れ|かけ|セットし)て)" + end
            + "|^\\s*(please |can you |could you |would you )*(add|change|set|update|delete|remove|erase|save|store|note|write down|record|remember|remind|notify|alert|wake|book|order|reserve|rename|move|correct|fix)\\b"),
        of_text("文章|この文|次の文|文面|英文|作文|メール|手紙|報告|コード|関数|翻訳|誤字|脱字|(語|丁寧|文|表|書き|短く|長く|風|調|形)にして|(:|：)\\s*\\S|\\n|\\b(text|sentence|paragraph|code|e-?mail|letter|typo)\\b");
    const bool polite = any(w, std::regex("ノート|メモ|日記|リスト|タスク")) && Notes::to_be_done(w) && !Notes::only_asks(w) && !only_reads(w);
    if (any(std::regex_replace(w, std::regex("\\d(:|：)\\d|\\s+$"), ""), of_text)) return "";
    if (!any(w, order) && !polite) {  // nobody asked for it, and it says that it wrote into a note
        static const std::regex wrote("(ノート|メモ|日記|保管庫)(?:(?!。|」|が|とあ|と書)[^\\n]){0,120}(書き足し|書き加え|書き込み|書き留め|追記し|追加し|記入し|保存し|記録し|登録し|メモし|作成し|更新し|書いておき|残しておき|まとめておき)(ておき)?ました(?!と|」|が|か)|\\bi('ve| have)? (just )?(added|saved|written|wrote|recorded|noted|updated|created)\\b[^.\\n]{0,60}\\b(note|notes|vault|diary)\\b", std::regex::icase), before("先ほど|さっき|すでに|既に|以前|前回|\\[\\d+\\]|\\b(already|earlier|before)\\b", std::regex::icase);
        std::istringstream in(answer.substr(0, 20000)); bool claims = false; for (std::string l, one; std::getline(in, l);) for (size_t p = 0, e; p < l.size(); p = e) { e = l.find("。", p); e = e == l.npos ? l.size() : e + 3; one = l.substr(p, e - p); for (size_t a, z; (a = one.find("「")) != one.npos && (z = one.find("」", a)) != one.npos;) one.erase(a, z + 3 - a); claims = claims || (any(one, wrote) && !any(one, before)); }
        return !claims ? "" : std::any_of(wish.begin(), wish.end(), [](unsigned char c) { return c >= 0xE3; }) ? "\n\n(プログラムからの確認: この返事では、ノートは何も変更されていません。)" : "\n\n(From the program: no note was changed in this answer.)";
    }
    static const std::string did = "(し|いたし|)(ておき|てあり|)まし(た|て)", will = "(し|いたし|)(ておき|ておいてあげ)ます";
    static const std::regex change("(変更|修正|訂正|更新|改名|移動)(" + did + "|" + will + ")|(直|移|増や|減ら|ずら|に|消|外)し(ておき|)(まし(た|て)|ておきます)|(書き換え|替え|換え|変え|改め|上げ|下げ)(ておき|)まし(た|て)|(削除|消去)(" + did + "|" + will + "|します)|取り除き(ておき|)ました|(追加|追記|記入)(" + did + "|" + will + ")|(書き込み|書き加え|書き足し|付け加え|加え)(ておき|)ました"
            "|(保存|記録|登録|メモ|作成)(" + did + "|" + will + ")|(書いて|残して|入れて|控えて)おき(ました|ます)|\\b(changed|updated|corrected|renamed|moved|deleted|removed|erased|added|saved|recorded|noted|stored)\\b|\\b(i'll|i will) (save|note|record|store|write)\\b"),
        mind("(覚え|記憶し)(ておき(ます|ました)|ました|ておく)|忘れません|(記録|記憶|保持|覚えて)(?:(?!。)[^\\n]){0,45}約束|\\b(i'll|i will) (always )?(remember|keep (that|this|it) in mind)\\b"), book("(予約|注文|購入|送信|手配)(" + did + "|" + will + "|(を)?(入れ|取り)(ておき)?まし(た|て))|\\bi('ve| have)? (booked|ordered|reserved|sent)\\b"),
        call("(お知らせ|知らせ|通知|リマインド|お伝え|お声がけ|声をかけ|起こし|思い出させ|アラーム|タイマー)(し|いたし|(?:を)?(セット|設定)し|)(ます|ておきます|ました)|\\b(i'll|i will) (remind|notify|alert|wake|let you know|tell you)\\b|\\b(reminder|alarm|timer) (is |has been )?set\\b"),
        called("知らせて|通知|リマイン|思い出させ|起こして|アラーム|タイマー|声をかけて|\\b(remind|notify|alert|wake|alarm|timer|ping)\\b"), booking("予約|注文|購入|手配|送信|送って|\\b(book|order|reserve|send)\\b"), asked_to_mind("覚え|忘れない|記憶|\\bremember\\b"),
        maybe("なら|れば|場合|ましょうか|ません|ていま(す|した)|先ほど|さっき|すでに|既に|以前|\\b(if|would|could|can|not|n't|already|earlier|before)\\b"), itself("\\b(i|i've|i have|i'll|i will|has been|have been|is now|are now|done)\\b|^\\s*(changed|updated|corrected|renamed|moved|deleted|removed|erased|added|saved|recorded|noted|stored)\\b|\\b(line|note|list|item|entry) was\\b");
    std::string s; int in = 0; const std::string all = lower(answer.substr(0, 20000));  // what is not quoted, a sentence in a line
    for (size_t i = 0; i < all.size(); i++) { if (!all.compare(i, 3, "「") || !all.compare(i, 3, "『")) in++; if (all[i] == '\n') in = 0; if (!in) { s += all[i]; if (i >= 2 && !all.compare(i - 2, 3, "。")) s += '\n'; else if ((all[i] == '.' || all[i] == '!') && i + 1 < all.size() && all[i + 1] == ' ') s += '\n'; } else if (i >= 2 && (!all.compare(i - 2, 3, "」") || !all.compare(i - 2, 3, "』"))) in--; }
    bool changed = false, minded = false, booked = false, calls = false; std::istringstream lines(s);
    for (std::string l; std::getline(lines, l);) {
        for (size_t i; (i = l.find("取り消し")) != l.npos;) l.erase(i, std::strlen("取り消し"));  // that is undone, not taken away
        const bool ascii = std::none_of(l.begin(), l.end(), [](unsigned char c) { return c >= 0x80; }), another = l.find("が") != l.npos;  // somebody or something else did it
        calls = calls || (any(l, call) && !another && !any(l, std::regex("なら|れば|ません|\\bcan(no|')t\\b"))); if (another || any(l, maybe) || (ascii && !any(l, itself))) continue;
        changed = changed || any(l, change); minded = minded || any(l, mind); booked = booked || any(l, book);
    }
    const bool japanese = std::any_of(wish.begin(), wish.end(), [](unsigned char c) { return c >= 0xE3; }); calls = calls && any(w, called); booked = booked && any(w, booking); minded = minded && !notes_on && any(w, asked_to_mind); std::string r;
    if (calls) r += japanese ? "時間が来ても、知らせることはできません。" : "it cannot call you at any time.";
    if (booked) r += japanese ? "予約、注文、送信は何もしていません。" : (r.empty() ? "" : " ") + std::string("nothing was booked, ordered or sent.");
    if (changed || minded) r += japanese ? notes_on ? "この返事では、ノートは何も変更されていません。" : "この会話の外には何も保存も変更もされていません。次の会話には残りません。" : (r.empty() ? "" : " ") + std::string(notes_on ? "no note was changed in this answer." : "nothing was saved or changed outside of this conversation; the next one will not know of it.");
    return r.empty() ? r : japanese ? "\n\n(プログラムからの確認: " + r + ")" : "\n\n(From the program: " + r + ")";
}
bool VaultTools::orders(const std::string& question) {
    const std::string q = lower(question.substr(0, 2000));
    if (has(q, {"チェックを付け", "チェックをつけ", "チェックを入れ", "チェックを外", "変更を戻し", "変更を元に", "変更を取り消", "タスクを一覧", "タスクの一覧", "バックリンク", "孤立したノート", "孤立ノート", "obsidianのブックマーク", "保管庫のブックマーク", "backlink", "orphan", "終わっていないタスク", "未完了のタスク", "open tasks"})) return true;
    if (!has(q, {"ノート", "メモ", "日記", "キャンバス", "canvas", ".base", "リスト", "タスク", "プロパティ", "タグ", "obsidian", "note", "vault", "diary"}) || has(q, {"ノートpc", "ノートパソコン", "notebook"})) return false;
    static const std::regex change("足し(て|と)|加え(て|と)|書い(て|と)|書き(足|加|込|直|換)|入れ(て|と)|追加|追記|付け(て|と)|外し(て|と)|直し(て|と)|変え(て|と)|変更|修正|置き換え|改名|(名前|題名)を|移(し|動)|消し(て|と)|削除|捨て(て|と)|残し(て|と)|保存|作(っ|成)|まとめて[^。]*ノートに|ノートに[^。]*まとめ|にして|戻し(て|と)|一覧|リンク(元|して|され)|"
        "\\b(add|append|write|put|create|make|change|replace|fix|correct|rename|move|delete|remove|tick|check off|undo|revert|save|list|set)\\b");
    if (std::regex_search(q, std::regex("一覧|リンク(元|して|され)|\\blist\\b"))) return true;
    return !only_reads(question) && std::regex_search(without_past(question), change);
}

VaultTools::VaultTools(Notes& n, const std::string& home, const Secret& owner) : notes_(n), edit_(n, home, owner) {}

void VaultTools::shorten(std::string& a, std::string& b) {
    const auto [p, e] = alike(a, b); size_t from = p, line = p ? a.rfind('\n', p - 1) : a.npos; if (line != a.npos && line) line = a.rfind('\n', line - 1);  // the line before is shown, too
    from = line == a.npos ? 0 : line + 1; if (p - from > kAround) for (from = p - kAround; within(a, from);) from++;
    auto part = [&, p = p, e = e](const std::string& s) {
        const size_t z = s.size() - e; size_t to = s.find('\n', z); to = to == s.npos ? s.size() : to; if (to - z > kAround) for (to = z + kAround; within(s, to);) to--;
        std::string mid = s.substr(p, z - p); if (mid.size() > kShown) { size_t t = mid.size() - kShown / 3; while (within(mid, t)) t++; mid = cut(mid, kShown * 2 / 3) + "\n" + mid.substr(t); }
        return (from ? "…" : "") + s.substr(from, p - from) + mid + s.substr(z, to - z) + (to < s.size() ? "…" : "");
    };
    std::string x = part(a), y = part(b); a = std::move(x); b = std::move(y);
}
Json VaultTools::card(const Change& c, const std::string& action) const {
    std::string a = c.before, b = c.after; shorten(a, b); const std::string root = notes_.settings().str("path") + "/", at = c.applied && !c.to.empty() ? c.to : c.file;
    Json j = Json::object({{"id", c.id}, {"action", action}, {"what", c.what}, {"file", c.file}, {"to", c.to}, {"before", a}, {"after", b}, {"asked", c.asked}, {"time", c.time}, {"state", c.applied ? "made" : "undone"}});
    if (c.applied ? action != "delete" : action != "create") j.set("url", shown_at(root + at));  // it is there
    return j;
}

std::string VaultTools::wish(const std::string& words, const std::string& action, const std::string& target, bool offered) {
    static const std::map<std::string, const char*> does = {{"create", "を新しく作る"}, {"append", "に書き足す"}, {"replace", "の中身の一部を変える"}, {"task", "のタスクの印を変える"}, {"property", "のプロパティを変える"}, {"move", "の名前か場所を変える"}, {"delete", "を消す"}, {"undo", "への変更を元に戻す"}, {"map", "を作るか新しくする"}, {"link", "の一行へのリンクを作る"}};
    std::string said = words.size() > 1500 ? cut(words, 900) + "\n" + words.substr([&] { size_t i = words.size() - 500; while (within(words, i)) i++; return i; }()) : words, to = cut(target, 160);
    for (std::string* s : {&said, &to}) for (char& c : *s) if ((unsigned char)c < 32) c = ' ';
    const std::string act = to + does.at(action); return (offered ? "アプリの提案: " + act + "\n" : "") + "ユーザーの言葉: " + said + "\nアプリの操作: " + act;
}

namespace {
struct Word { std::string s; size_t at; int kind; };  // kind: 1 hiragana, 2 digits, 3 letters, 4 katakana, 5 the rest: mostly kanji
std::vector<Word> words_in(const std::string& text) {
    std::vector<Word> r; const std::string s = lower(ascii_digits(text)); int last = 0;
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = s[i]; const size_t n = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4; const std::string x = s.substr(i, n);
        const int k = c < 0x80 ? (std::isdigit(c) ? 2 : std::isalpha(c) ? 3 : 0) : n == 2 ? 3 : n == 3 && x >= "ぁ" && x <= "ゖ" ? 1 : n == 3 && ((x >= "ァ" && x <= "ヺ") || x == "ー") ? 4 : n == 3 && x < "㐀" && x != "々" ? 0 : n == 3 && x >= "！" ? 0 : 5;
        if (k && k == last) r.back().s += x; else if (k) r.push_back({x, i, k});
        last = k; i += n;
    }
    return r;
}
bool holds(const std::vector<Word>& l, const Word& w) { return std::any_of(l.begin(), l.end(), [&](const Word& x) { return w.kind == 2 ? x.kind == 2 && x.s == w.s : x.s.find(w.s) != x.s.npos; }); }
}  // namespace
std::vector<std::string> VaultTools::meant(const std::string& words, const std::string& title, const std::string& text, const std::string& before, const std::string& after) {
    if (words.size() > 200 || SearchNeed::sounds(words) != 1 || bare(before, "\n").find('\n') != before.npos || bare(after, "\n").find('\n') != after.npos) return {};
    const auto said = words_in(words), was = words_in(before), is = words_in(after), all = words_in(title + "\n" + text); if (was.empty()) return {};
    const std::string s = lower(ascii_digits(words)); size_t end = s.rfind("を"); if (end == s.npos) end = s.rfind("は"); if (end == s.npos) return {};  // up to there it says what is to be changed, behind it the new words, and that it is to be done
    static const std::set<std::string> verbs{"変", "替", "換", "直", "変更", "修正", "訂正", "更新", "消", "外", "削除", "除", "取", "減", "増", "移", "戻", "願", "頼", "下", "欲", "良", "書", "書換"}, small{"さっき", "やっぱり", "やはり", "ちょっと", "ついでに", "それじゃ", "じゃあ"};
    // "冷蔵庫の卵を消して": what goes has to be named, all of it but how many of it, and by what stands behind the last の: not the note itself.
    static const std::regex out("^を(ノート|メモ|リスト)?(から)?(消し|外し|削除し|取り除い|除い)(て|と(い|)て|ておい(て|)|とい(て|))(くれ|くれる|くれない|くれます(か|)|くれません(か|)|ください|下さい|ほしい|欲しい|もらえる|もらえます(か|)|もらえない|ちょうだい|お願い|お願いします|)(ね|よ|な|)(。|！|？|!|\\?|\\s)*$");
    std::string line = lower(ascii_digits(bare(before, "\n"))); line = std::regex_replace(line, std::regex("^\\s*([-*+]\\s+)?(\\[.\\]\\s+)?|[0-9]+ ?(個|本|枚|袋|パック|箱|つ|人|kg|g|ml|l)?"), " ");
    std::vector<Word> gone; for (const Word& w : words_in(line)) if ((w.kind > 1 || w.s.size() > 3) && !holds(is, w)) gone.push_back(w);
    const bool takes = !gone.empty() && std::regex_search(s.substr(end), out) && std::all_of(gone.begin(), gone.end(), [&](const Word& w) { return s.substr(0, end).find(w.s) != s.npos; }); if (is.empty() && !takes) return {};
    std::vector<std::string> r; bool fresh = false; for (const Word& w : said) {
        if (w.kind == 1) {  // short ones only hold the sentence together; the end is the order itself
            std::string x = w.s; for (const char* p : {"は", "が", "を", "に", "で", "の", "と", "へ", "も"}) if (x.starts_with(p)) { x.erase(0, 3); break; } for (const char* p : {"は", "が", "を", "の", "も"}) if (x.ends_with(p)) { x.resize(x.size() - 3); break; }
            if (w.at < end && x.size() > 6 && !small.count(x) && (title + "\n" + text).find(x) == text.npos) return {};
            continue;
        }
        if (w.at > end && verbs.count(w.s)) continue;
        const bool old = holds(was, w), now = holds(is, w); if (!old && !now && (w.kind == 2 || !holds(all, w))) return {};
        if (w.kind != 2 && w.at < end && old && now) r.push_back(w.s); else if (w.at > end && now && !old) fresh = true;
    }
    for (const Word& w : is) if (w.kind > 1 && !holds(was, w) && !holds(said, w)) return {};  // something else would be written, too
    if (takes) { size_t from = 0; for (const char* p : {"の", "から"}) if (const size_t i = s.rfind(p, end); i != s.npos) from = std::max(from, i + std::strlen(p)); r.clear(); for (const Word& w : gone) if (s.substr(from, end - from).find(w.s) != s.npos) r.push_back(w.s); return r; }
    return fresh ? r : std::vector<std::string>{};
}
bool VaultTools::elsewhere(const std::string& words, const std::string& note) {
    const std::string s = lower(ascii_digits(words.substr(0, 2000))), all = lower(ascii_digits(note)); const auto there = words_in(all);
    for (auto& [open, close] : {std::pair{"「", "」"}, {"『", "』"}, {"“", "”"}, {"\"", "\""}}) for (size_t a = 0, e; (a = s.find(open, a)) != s.npos; a = e + std::strlen(close)) { a += std::strlen(open); e = s.find(close, a); if (e == s.npos) break; if (all.find(s.substr(a, e - a)) == all.npos) return true; }
    for (const Word& w : words_in(s)) if (w.kind == 2 && !holds(there, w)) { const std::string after = s.substr(w.at + w.s.size(), 9); if (!after.starts_with("つ目") && !after.starts_with("行目") && !after.starts_with("番目") && !after.starts_with("個目")) return true; }
    return false;
}
bool VaultTools::the_one(const std::string& file, const std::vector<std::string>& by) {
    if (words_.find(title(file)) != words_.npos) return true;
    const std::string root = notes_.settings().str("path") + "/"; uint64_t room = 100 << 20;
    const auto rival = [&](const std::string& p) {  // cannot be told: as if it were one
        std::ifstream f(fs_path(root + p), std::ios::binary); std::ostringstream s; s << f.rdbuf(); const std::string t = s.str(); if (!f || t.size() > room) return true; room -= t.size();
        if (t.find("\n種類: 会話\n") != t.npos) return false; std::istringstream in(lower(ascii_digits(t))); for (std::string l; std::getline(in, l);) if (std::all_of(by.begin(), by.end(), [&](auto& w) { return l.find(w) != l.npos; })) return true; return false; };
    for (auto& l : shown_) {
        std::vector<std::string> r; for (auto& p : l) if (p == file || rival(p)) r.push_back(p); if (r.empty()) continue;  // that answer was about something else
        if (r.size() > 1) std::erase_if(r, [&](auto& p) { return before_.find(title(p)) == before_.npos; });
        return r.size() == 1 && r[0] == file;
    }
    const auto files = edit_.files(); const Json all = edit_.list("", "", "", "", false); const Json* online = all.find("online"); if (files.size() > 20000 || (online && !online->a.empty())) return false;
    return std::none_of(files.begin(), files.end(), [&](auto& p) { return p != file && rival(p); });
}

VaultTools::Source VaultTools::rests_on(const std::string& question) {
    static const std::regex notes("(日記|ノート|メモ|記録|予定|タスク|リスト)(を|の|から|に書い|にあ|、)[^。\\n]*(まとめ|要約|整理|振り返|抜き出|一つに|書き出)|(summar|recap|digest|collect|condense|review)[^.\\n]*\\b(notes?|diary|journal|entries|tasks)\\b"), perhaps("まとめ|要約|日記|振り返|\\b(summar|recap|diary|journal)");
    const std::string q = lower(question.substr(0, 1500)); return std::regex_search(q, notes) ? NOTES : std::regex_search(q, perhaps) ? PERHAPS : NONE;
}
std::string VaultTools::made_up(const std::string& text, const std::string& seen) {
    static const std::set<std::string> common{"日記", "記録", "内容", "今日", "昨日", "明日", "一日", "三日", "日間", "要約", "概要", "予定", "特記", "事項", "月曜", "火曜", "水曜", "木曜", "金曜", "土曜", "日曜", "曜日", "ノート", "メモ", "まとめ", "notes", "note", "summary", "diary", "with", "that", "this", "from", "have", "were", "went", "about", "tasks"};
    std::set<std::string> all, new_; const std::string t = lower(text), s = lower(seen); enum { OTHER, KANJI, KATA, LATIN };
    const auto kind = [&](size_t i, size_t& n) { const unsigned char c = t[i]; n = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4; if (c < 0x80) return std::isalpha(c) ? LATIN : OTHER; if (n != 3 || i + 2 >= t.size()) return OTHER;
        const int u = (c & 15) << 12 | (t[i + 1] & 63) << 6 | (t[i + 2] & 63); return (u >= 0x4E00 && u <= 0x9FFF) || u == 0x3005 ? KANJI : u >= 0x30A1 && u <= 0x30FC ? KATA : OTHER; };
    for (size_t i = 0, n; i < t.size();) {
        const auto k = kind(i, n); size_t e = i + n, m; while (e < t.size() && k != OTHER && kind(e, m) == k) e += m;
        if (k == KANJI) for (size_t a = i; a + 6 <= e; a += 3) all.insert(t.substr(a, 6)); else if ((k == KATA && e - i >= 9) || (k == LATIN && e - i >= 4)) all.insert(t.substr(i, e - i));
        i = e;
    }
    std::string r; for (auto& w : all) if (!common.count(w) && s.find(w) == s.npos) { new_.insert(w); if (new_.size() <= 8) r += (r.empty() ? "" : ", ") + w; }
    std::erase_if(all, [&](auto& w) { return common.count(w); }); return new_.size() >= 3 && new_.size() * 2 > all.size() ? r : "";
}

static const char* const names[] = {"日", "月", "火", "水", "木", "金", "土"}, * const english[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
std::string VaultTools::wrong_day(const std::string& text, const std::string& seen, int today) {
    using namespace std::chrono;
    static const std::regex date("(?:(\\d{4}) ?(?:-|/|年) ?)?(\\d{1,2}) ?(?:-|/|月) ?(\\d{1,2})(?:日)? ?(?:(?:\\(|（)(日|月|火|水|木|金|土|sun|mon|tue|wed|thu|fri|sat)(?:曜(?:日)?|[a-z]*)(?:\\)|）)|(日|月|火|水|木|金|土)曜)");
    const std::string s = lower(ascii_digits(text)), had = lower(ascii_digits(seen)); const sys_days now{days(today)};
    for (std::sregex_iterator i(s.begin(), s.end(), date), end; i != end; ++i) {
        const auto& m = *i; if (const size_t at = (size_t)m.position(); (at && (std::isdigit((unsigned char)s[at - 1]) || std::strchr("/-.", s[at - 1]))) || had.find(m.str()) != had.npos) continue;
        const std::string w = m[4].matched ? m[4].str() : m[5].str(); unsigned said = 0; while (said < 7 && w != names[said] && w != lower(english[said]).substr(0, 3)) said++;
        const month_day md{month(std::stoi(m[2])), day(std::stoi(m[3]))}; const int here = int(year_month_day(now).year()); std::vector<year_month_day> l;
        if (m[1].matched) l = {year(std::stoi(m[1])) / md}; else for (int y = here - 1; y <= here + 1; y++) l.push_back(year(y) / md);
        std::erase_if(l, [](auto& x) { return !x.ok(); }); if (l.empty()) continue;
        const sys_days is = *std::min_element(l.begin(), l.end(), [&](auto& a, auto& b) { return abs(sys_days(a) - now) < abs(sys_days(b) - now); }); const unsigned right = weekday(is).c_encoding(); if (right == said) continue;
        const auto told = [](sys_days d) { const year_month_day x(d); char b[40]; std::snprintf(b, sizeof b, "%04d-%02u-%02u", int(x.year()), unsigned(x.month()), unsigned(x.day())); return std::string(b); };
        const sys_days before = is - days((right + 7 - said) % 7); return told(is) + " is a " + english[right] + ", not a " + english[said] + ". The nearest " + english[said] + "s are " + told(before) + " and " + told(before + days(7));
    }
    return "";
}

std::string VaultTools::other_day(const std::string& words, const std::string& text, const std::string& seen, int today) {
    using namespace std::chrono; const auto [order, own] = Copies::parts(words); const std::string q = lower(ascii_digits(own.empty() ? words : order)), s = ascii_digits(text), had = ascii_digits(seen);
    static const std::regex week("(日|月|火|水|木|金|土)曜|\\b(sun|mon|tue|wed|thu|fri|sat)[a-z]*day\\b"), more("[0-9]+ ?(/|-|月|日)[ 0-9]*|今日|本日|明日|明後日|あさって|昨日|おととい|前日|翌日|翌|前に|日前|日後|週間|毎|ごと|土日|週末|平日|祝日|以外|\\b(today|tomorrow|yesterday|day (before|after)|days?|weeks? (before|after)|every|each|weekend|except)\\b"),
        date("(?:(\\d{4}) ?(?:-|/|年) ?(\\d{1,2}) ?(?:-|/|月) ?(\\d{1,2})|(\\d{1,2}) ?(?:/|月) ?(\\d{1,2}))(?![0-9/])");
    const std::sregex_iterator w(q.begin(), q.end(), week), end; if (std::distance(w, end) != 1 || std::regex_search(q, more)) return "";  // several days, or another one that is reckoned from it
    const std::string named = (*w)[1].matched ? (*w)[1].str() : (*w)[2].str(); unsigned want = 0; while (named != names[want] && named != lower(english[want]).substr(0, 3)) want++;
    const sys_days now{days(today)}; std::set<sys_days> all; for (std::sregex_iterator i(s.begin(), s.end(), date); i != end; ++i) {
        const auto& m = *i; const std::string x = m.str(); if (const size_t at = (size_t)m.position(); (at && (std::isdigit((unsigned char)s[at - 1]) || std::strchr("/-.", s[at - 1]))) || had.find(x) != had.npos || x == "1/2" || x == "1/3" || x == "2/3" || x == "1/4" || x == "3/4") continue;  // parts of a cup
        const bool whole = m[1].matched; const month_day md{month(std::stoi(m[whole ? 2 : 4])), day(std::stoi(m[whole ? 3 : 5]))}; std::vector<sys_days> l; const int here = int(year_month_day(now).year());
        for (int y = whole ? std::stoi(m[1]) : here - 1; y <= (whole ? std::stoi(m[1]) : here + 1); y++) if (const year_month_day d = year(y) / md; d.ok()) l.push_back(d);
        if (!l.empty()) if (const sys_days d = *std::min_element(l.begin(), l.end(), [&](auto& a, auto& b) { return abs(a - now) < abs(b - now); }); d != now) all.insert(d);
    }
    if (all.size() != 1) return ""; const sys_days is = *all.begin(); const unsigned right = weekday(is).c_encoding(); if (right == want) return "";
    const auto told = [](sys_days d) { return days_date(int(d.time_since_epoch().count())); }; const sys_days before = is - days((right + 7 - want) % 7), next = now + days((want + 6 - weekday(now).c_encoding()) % 7 + 1);
    static const std::regex soon("(今度|次)の?(日|月|火|水|木|金|土)曜|\\bnext\\b"); return told(is) + " is a " + english[right] + ", but the user speaks of a " + english[want] + ". The " + (std::regex_search(q, soon) ? std::string("next ") + english[want] + " is " + told(next) : std::string("nearest ") + english[want] + "s are " + told(before) + " and " + told(before + days(7)));
}

std::string VaultTools::begin(const std::string& chat, const std::string& words, Json& before, const Json& kept, std::vector<Copies::File> files, size_t came) {
    std::lock_guard<std::mutex> l(m_); chat_ = chat; words_ = words; copies_.begin(words, before, std::move(files), came); all_of_it_ = false; other_days_ = 0; changes_ = kept; earlier_ = offered_ = Json::array(); seen_ = words + "\n"; unread_ = 0; std::string news;
    for (const Json& m : before.a) { seen_ += m.str("text") + "\n"; if (const Json* l = m.find("steps")) for (const Json& x : l->a) seen_ += x.str("result") + "\n"; }
    left_ = !before.a.empty() && before.a.back().str("role") == "assistant"; if (left_) if (const Json* x = before.a.back().find("changes")) for (const Json& c : x->a) left_ = left_ && state(c) == "refused";
    shown_.clear(); before_.clear(); for (size_t i = before.a.size(); i-- > 0 && shown_.size() < 2;) {
        const Json& m = before.a[i]; if (m.str("role") == "user") { if (before_.empty()) before_ = m.str("text"); continue; }
        std::vector<std::string> named, l; const auto add = [&](auto& to, const std::string& p) { if (!p.empty() && std::find(to.begin(), to.end(), p) == to.end()) to.push_back(p); };
        if (const Json* x = m.find("sources")) for (const Json& s : x->a) if (const std::string p = s.str("note"); !p.empty()) { add(l, p); if (m.str("text").find("[" + std::to_string((int)s.num("n")) + "]") != std::string::npos) add(named, p); }
        if (const Json* x = m.find("changes")) for (const Json& c : x->a) if (state(c) == "made" && !c.str("file").empty()) { add(l, c.str("file")); add(named, c.str("file")); }
        if (!l.empty()) shown_.push_back(named.empty() ? l : named);
    }
    std::set<std::string> made; bool looked = false;
    const auto now = [&](Json& c) { if (!std::exchange(looked, true)) for (auto& x : edit_.done(kDays)) if (x.applied) made.insert(x.id); const bool was = state(c) == "made", is = made.count(c.str("id")); if (was && !is) c.set("state", "undone"); return was && !is; };
    for (Json& m : before.a) if (Json* l = const_cast<Json*>(m.find("changes"))) for (Json& c : l->a) { if (now(c)) news += "\nThe user has undone your change (" + c.str("action") + ") of the note " + c.str("file") + "."; earlier_.a.push_back(c); }
    if (!before.a.empty()) if (const Json* l = before.a.back().find("changes")) for (const Json& c : l->a) if (state(c) == "refused") offered_.a.push_back(c);
    for (Json& c : changes_.a) now(c);
    // What was written down of a story before it was to be written anew: the new version takes its place.
    rejected_.clear(); std::vector<std::string> said, wrote; const auto titles = beside(before); const auto anew = [&](const std::string& q) { if (story_talk(said, q, titles).anew) rejected_ = wrote; said.push_back(q); };
    for (const Json& m : before.a) { if (m.str("role") == "user") anew(m.str("text")); if (const Json* x = m.find("changes")) for (const Json& c : x->a) if (state(c) == "made" && (c.str("action") == "create" || c.str("action") == "append")) wrote.push_back(c.str("id")); }
    anew(words); return news;
}
std::vector<std::string> VaultTools::beside(const Json& msgs) {
    std::vector<std::string> r, before; for (size_t i = 0; i + 1 < msgs.a.size(); i++) if (msgs.a[i].str("role") == "user") {
        const std::string q = msgs.a[i].str("text"); const Json& m = msgs.a[i + 1]; const Json* l = m.find("changes"); const bool writes = l && story_talk(before, q).writes; before.push_back(q); if (!l) continue;
        const std::string s = writes ? Copies::story(m) : ""; for (const Json& c : l->a) if (c.str("action") == "create" && c.str("state") != "undone" && (s.empty() || share(s, c.str("call")) < 0.8)) r.push_back(title(c.str("file")));
    }
    return r;
}
double VaultTools::share(const std::string& text, const std::string& of) {
    const auto pieces = [](const std::string& s) {
        std::vector<uint32_t> l; std::vector<uint64_t> r; for (size_t i = 0; i < s.size();) { const unsigned char c = s[i]; const int n = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4; uint32_t x = n == 1 ? c : c & (0x7F >> n); for (int k = 1; k < n && i + k < s.size(); k++) x = x << 6 | (s[i + k] & 0x3F); i += n; if (n == 1 ? std::isalnum(c) : x >= 0x3041 ? x < 0xFF00 || (x > 0xFF0F && x < 0xFFE0) : x > 0xBF && x < 0x2000) l.push_back(n == 1 ? std::tolower(c) : x); }
        for (size_t i = 0; i + 2 < l.size(); i++) r.push_back(uint64_t(l[i]) << 42 | uint64_t(l[i + 1]) << 21 | l[i + 2]); return r;
    };
    const auto a = pieces(text), b = pieces(of); if (a.empty()) return 0; const std::set<uint64_t> there(b.begin(), b.end()); return double(std::count_if(a.begin(), a.end(), [&](uint64_t x) { return there.count(x); })) / double(a.size());
}
Json VaultTools::follow(const std::string& chat, Json& msgs, const std::vector<size_t>& versions, size_t now, const std::string& story, const std::string& his, bool own, const Tell& tell, Json* renew, bool amended) {
    std::lock_guard<std::mutex> l(m_); Json r = Json::array(); std::vector<size_t> tells; std::vector<std::string> stories; std::string typed = his, read, told;
    for (const size_t i : versions) if (const std::string s = Copies::story(msgs.a[i]); !s.empty()) tells.push_back(i), stories.push_back(s), told += "\n" + s;
    if (tells.empty()) return r;
    for (const Json& m : msgs.a) if (m.str("role") == "user") typed += "\n" + m.str("text"); else if (const Json* x = m.find("steps")) for (const Json& s : x->a) if (const std::string f = s.str("result"); std::none_of(stories.begin(), stories.end(), [&](auto& y) { return share(y, f) >= 0.5; })) read += "\n" + f;  // not what it has read of its own story
    const auto head = [&](size_t v) { return (size_t)msgs.a[v].num("version", msgs.a[v].num("part_of", double(v))); };  // where it begins
    const auto root = [&](size_t v) { for (size_t i = tells.size(); i-- > 0;) if (tells[i] == v && msgs.a[v].find("amended") && i) v = head(tells[i - 1]); return v; };  // the one that was corrected
    // What it has written into notes since the first version, as it is now.
    struct Piece { std::string id, file, action, text; size_t of; bool same, there = true, holds = false, doubt = false; std::string gone, had; std::map<size_t, std::string> was; }; std::vector<Piece> all; std::map<size_t, std::pair<size_t, double>> worded;
    static const std::regex about("人物|キャラ|人たち|人びと|人々|プロフィール|設定|あらすじ|粗筋|筋書|要約|概要|まとめ(?!て|る|と)|年表|用語|一覧|リスト|紹介|感想|character|synops|summary|setting", std::regex::icase), listed("^\\s*([-*+] |・|[^\n:：。「]{1,60}(：|: ))"), itself("(物語|小説|本文|全文|ストーリー|これ)(を|は|も|と)|story", std::regex::icase);
    std::set<std::string> made; for (auto& c : edit_.done(kDays)) if (c.applied) made.insert(c.id);
    for (size_t i = tells[0]; i < msgs.a.size(); i++) if (Json* x = const_cast<Json*>(msgs.a[i].find("changes"))) for (Json& c : x->a) if (state(c) == "made" && made.count(c.str("id"))) {
        size_t of = tells[0]; bool same = false; for (const size_t v : tells) if (v <= i) of = head(v), same = v == i;
        if (const std::string id = c.str("piece"); !id.empty()) { for (Piece& p : all) if (p.id == id) { if (const std::string had = c.str("had"); !had.empty()) p.was[p.of] = had; p.had.clear(); if (c.str("now").empty()) p.there = false, p.gone = c.str("id"); else p.there = true, p.text = p.was[of] = c.str("now"), p.of = of; } continue; }
        const std::string action = c.str("action"), copied = c.str("copied"); if (action == "replace" && !c.find("now")) for (Piece& p : all) if (p.file == c.str("file") && p.action == "create" && std::count_if(all.begin(), all.end(), [&](const Piece& y) { return y.file == p.file; }) == 1) p.had = "?";  // told to, it has changed the note itself
        if ((action != "create" && action != "append") || (!copied.empty() && !copied.starts_with("answer"))) continue;
        std::string t = c.str("call"); for (int k = 0; k < 3; k++) t.erase(0, std::min(t.find('\n'), t.size() - 1) + 1);  // behind what is done, and where
        if (!copied.empty()) for (auto& d : edit_.done(kDays)) if (d.id == c.str("id")) t = d.after;
        all.push_back({c.str("id"), c.str("file"), action, t, of, same}); all.back().was[of] = t; if (c.find("renewed")) continue;
        // A short synopsis, or the people of it, may have nearly all the words of the story, and a note that tells it less. So what was asked for and the title say what is about the story; the rest tells it, if the words agree.
        const std::string asked = i ? msgs.a[i - 1].str("text") : ""; Piece& p = all.back(); if (std::regex_search(title(p.file), about) || (!same && std::regex_search(asked, about) && !std::regex_search(asked, itself))) continue;
        double in = 0, of_it = 0; for (auto& s : stories) if (const double x = share(s, t); x > of_it) of_it = x, in = share(t, s);
        int lines = 0, lists = 0; std::istringstream each(t); for (std::string x; std::getline(each, x);) if (!bare(x, " \r").empty()) lines++, lists += std::regex_search(x, listed);
        if (lists * 2 > lines) continue;
        p.holds = share(t, told) >= 0.8 && of_it >= 0.8; p.doubt = !p.holds && in >= 0.5 && of_it >= 0.4; if (same && p.doubt && in >= 0.6 && of_it >= 0.5 && (!worded.count(i) || worded[i].second < of_it)) worded[i] = {all.size() - 1, of_it};
    }
    for (auto& [i, x] : worded) if (Piece& p = all[x.first]; std::none_of(all.begin(), all.end(), [&](const Piece& y) { return y.holds && y.same && y.of == p.of; })) p.holds = true, p.doubt = false;  // written down in the answer that tells it, in slightly other words
    for (Piece& p : all) { if (!p.had.empty()) p.had = p.holds && p.there && edit_.own(p.file) ? edit_.text(p.file).second : ""; if (!p.had.empty()) p.was[p.of] = p.text = p.had; }  // as long as the person has not written in it
    // Everything is a change like any other: seen below the answer, and undone there.
    const auto put = [&](const Piece& p, const Change& c, const std::string& text) { Json j = card(c, c.what == "trash" ? "delete" : c.what); j.set("piece", p.id); j.set("now", text); if (!p.had.empty()) j.set("had", p.had); r.a.push_back(j); tell(Json::object({{"type", "change"}, {"change", j}})); };
    const auto change = [&](Piece& p, const std::string& text) {
        try {
            const std::string is = edit_.text(p.file).second; const bool whole = p.action == "create" && bare(is, " \r\n") == bare(p.text, " \r\n"); if (p.action == "create" && !edit_.own(p.file)) return false;  // the person has written in it since
            Change c = whole && text.empty() ? edit_.trash(p.file) : edit_.replace(p.file, bare(p.text, "\n") + (text.empty() ? "\n" : ""), text); edit_.apply(c.id, true, chat); c.applied = c.asked = true;
            put(p, c, text); return true;
        } catch (const std::exception& e) { std::fprintf(stderr, "%s: %s\n", p.file.c_str(), e.what()); return false; }
    };
    const auto left = [&](const Piece& p) { const Json j = Json::object({{"action", p.action}, {"file", p.file}, {"state", "left"}}); r.a.push_back(j); tell(Json::object({{"type", "change"}, {"change", j}})); };
    std::set<std::string> held, there; std::vector<Piece*> back; for (Piece& p : all) if (p.there) {
        if (p.holds ? p.of == now : amended || (now < msgs.a.size() && root(p.of) == root(now))) { if (p.holds) held.insert(p.file); there.insert(p.file); continue; }
        const double in_story = share(p.text, told); if (share(p.text, typed) >= 0.5 || (!p.holds && (share(p.text, read) >= 0.5 || (!p.same && in_story < 0.12)))) continue;
        if (p.holds ? story.empty() : p.doubt || in_story < (p.same ? 0.12 : 0.25)) { left(p); continue; }  // perhaps it is about something else
        if (p.holds && !own && held.insert(p.file).second) { const auto w = p.was.find(now); const bool parts = std::count_if(all.begin(), all.end(), [&](const Piece& x) { return x.holds && x.file == p.file && x.was.count(now); }) > 1; change(p, w == p.was.end() || parts ? story : bare(w->second, "\n")); continue; }  // as the note had it, without what the answer said around it
        if (change(p, "") && !p.holds) p.there = false;
    }
    for (Piece& p : all) if (!p.there && !p.holds) { if (!p.gone.empty() && now < msgs.a.size() && root(p.of) == root(now)) back.push_back(&p); else if (renew && !amended && !there.count(p.file) && p.action == "create" && edit_.text(p.file).first.empty()) { std::erase_if(renew->a, [&](const Json& x) { return x.str("file") == p.file; }); renew->a.push_back(Json::object({{"file", p.file}, {"text", p.text}})); } }
    for (auto i = back.rbegin(); i != back.rend(); ++i) try {
        Piece& p = **i; Change c = edit_.reverse(p.gone); edit_.apply(c.id, true, chat); c.applied = c.asked = true;
        for (Json& x : r.a) if (x.str("state") == "made" && x.str("file") == p.file) x.set("first", c.id), tell(Json::object({{"type", "change"}, {"change", x}})); put(p, c, p.text);  // that one can only be taken back after this one
    } catch (const std::exception& e) { std::fprintf(stderr, "%s: %s\n", (*i)->file.c_str(), e.what()); left(**i); }  // the person has written in it since
    keep_maps(notes_, edit_, chat); return r;
}
Json VaultTools::made_anew(const std::string& chat, const std::string& file, const std::string& text) {
    std::lock_guard<std::mutex> l(m_); Change c = edit_.create(file, text); edit_.apply(c.id, true, chat); c.applied = c.asked = true; Json j = card(c, "create"); j.set("call", "create\n" + file + "\n\n" + text); j.set("renewed", true); keep_maps(notes_, edit_, chat); return j;
}
// The one day whose note somebody speaks of ("昨日のノート", "12月27日の日記", "yesterday's note"); 0 if none or several.
static int day_named(const std::string& words) {
    static const std::regex of("((?:一昨日|おととい|昨日|きのう|今日|きょう|本日|明日|あした|明後日|あさって|[0-9]+[-/年月日 ]*|と|や|、)+)の?(?:分の)?(?:デイリー)?(?:ノート|日記)|((?:day before )?yesterday|today|tomorrow|[0-9]{4}-[0-9]{2}-[0-9]{2})(?:'?s)? (?:daily )?(?:note|diary|journal)");
    const std::string s = lower(words); const int today = Notes::today(); std::set<int> named;
    for (std::sregex_iterator m(s.begin(), s.end(), of), end; m != end; ++m) {
        std::vector<int> all; for (auto& [a, e] : Notes::days(m->str(), today)) if (a == e) all.push_back(a);
        const bool no_year = all.size() == 3 && all[1] - all[0] > 300 && all[2] - all[1] > 300;  // of these the last one that has been
        if (no_year) named.insert(all[1] <= today ? all[1] : all[0]); else named.insert(all.begin(), all.end());
    }
    return named.size() == 1 ? *named.begin() : 0;
}
std::string VaultTools::place(const std::string& note) { std::lock_guard<std::mutex> l(m_); return note == "open" ? edit_.open_now() : edit_.daily(Notes::today()); }

bool VaultTools::copies(const ChatFormat::Call& c) const {
    const auto arg = [&](const char* k) { const auto i = c.args.find(k); return i == c.args.end() ? std::string() : i->second; }; const std::string a = lower(bare(arg("action"), " \t\r\n\"'")); if (c.name != "change_note" || (a != "create" && a != "append") || of_page(arg("note"))) return false;
    std::lock_guard<std::mutex> l(m_); std::vector<std::string> again; for (const Json& x : changes_.a) if (state(x) == "made" && !x.str("copied").empty()) again.push_back(x.str("copied")); return copies_.begun(arg("text"), again);
}
VaultTools::Result VaultTools::call(const ChatFormat::Call& c, const std::function<std::string(const std::string&)>& numbered, const Asked& asked, const Tell& tell) {
    std::unique_lock<std::mutex> l(m_); auto arg = [&](const char* k) { const auto i = c.args.find(k); return i == c.args.end() ? std::string() : bare(i->second, " \t\r\n"); };
    try {
        if (c.name == "list_notes") {
            const std::string p = arg("period"), t = lower(arg("tasks")); const size_t to = p.find(".."); const bool tasks = t.starts_with("y") || t == "true" || t == "はい";
            std::string links = arg("links"); if (lower(bare(links, " \"'")) == "bookmarks") {
                const std::string path = notes_.settings().str("path"); if (path.empty()) return {"No Obsidian vault is chosen."}; const std::string s = bookmarks_of(fs_path(path)); if (s.empty()) return {"There are no bookmarks.\n"};
                size_t e = s.size() > 6000 ? s.rfind('\n', 6000) : s.npos; return {s.size() <= 6000 ? s : (e == s.npos ? cut(s, 6000) + "\n" : s.substr(0, e + 1)) + "(There are more bookmarks than these.)\n", true};
            }
            if (!links.empty()) links = numbered(links);
            const Json r = edit_.list(arg("folder"), bare(arg("tag"), "# "), bare(p.substr(0, to), " "), to == p.npos ? "" : bare(p.substr(to + 2), " "), tasks, links); std::string s; size_t n = 0; const Json* a = r.find(tasks ? "tasks" : "notes"), *online = r.find("online");
            if (a) for (const Json& x : a->a) { if (s.size() > 6000) break;
                if (!tasks && notes_.left_out(x.str("file"))) continue;
                s += "- " + (tasks ? cut(x.str("text"), 300) + " | " + x.str("file") : x.str("file") + " | " + x.str("day")) + "\n"; n++; }
            const size_t all = (size_t)r.num("all"); if (n && all > n) s += "(" + std::to_string(n) + " of " + std::to_string(all) + ". Ask for a folder, a tag or a shorter period to see the others.)\n";
            if (online && !online->a.empty()) s += "(" + std::to_string(online->a.size()) + " notes lie only online and were not looked at.)\n";
            if (const Json* x = r.find("skipped")) { s += "(" + std::to_string(x->a.size()) + " notes were not looked at, as they are larger than 2 MB or another program holds them:"; for (size_t i = 0; i < std::min<size_t>(x->a.size(), 5); i++) s += (i ? ", " : " ") + x->a[i].s; s += ". Tell the user.)\n"; }
            if (r.num("unread") > 0) s += "(" + std::to_string((int)r.num("unread")) + " notes could not be read, so their links are not known.)\n";
            return n ? Result{s, true} : Result{(tasks ? "There is no such open task.\n" : "There is no such note.\n") + s};
        }
        std::string note = arg("note"); if (note.size() > 2 && note.starts_with("[") && note.ends_with("]")) note = bare(note, "[]");
        if (lower(note) == "open" || lower(note) == "today") note = lower(note); else note = numbered(note);
        if (note == "today") if (const int day = day_named(words_); day && day != Notes::today()) note = edit_.daily(day);  // the user said which
        if (note == "today" && words_.find("日記に") != words_.npos) if (const std::string own = edit_.subject("日記"); !own.empty() && (!edit_.keeps_days() || edit_.text(edit_.daily(Notes::today())).first.empty())) note = own;  // that one is meant, not a new note for the day
        return change(c, note, asked, tell, l);
    } catch (const std::exception& e) { return {std::string("Error, nothing was changed: ") + e.what(), true}; }  // it may name passages of the note
}

VaultTools::Result VaultTools::change(const ChatFormat::Call& c, const std::string& given, const Asked& asked, const Tell& tell, std::unique_lock<std::mutex>& l) {
    auto arg = [&](const char* k) { const auto i = c.args.find(k); return i == c.args.end() ? std::string() : i->second; }; std::string action = lower(bare(arg("action"), " \t\r\n\"'")), note = given, place = arg("place"), text = arg("text");
    if (std::find(std::begin(kActions), std::end(kActions), action) == std::end(kActions)) return {"Error: there is no action \"" + cut(action, 40) + "\". The actions are create, append, replace, task, property, move, delete, undo, map and link."};
    Copies::Copy copy; if ((action == "create" || action == "append") && !of_page(note)) copy = copies_.of(text); const bool exact = !copy.name.empty(); if (exact) text = copy.text; if (!copy.his || !exact) text = plain(text, words_);
    if (exact && copy.whole && copies_.wish() != Copies::WHOLE && !std::exchange(all_of_it_, true)) { const std::string h = copies_.named(copy.text); return {"Nothing was changed: this would be the whole text as it stands, and the user seems to want a part of it, or something else in it. For a part call change_note again with <<" + copy.name + ": " + (h.empty() ? "its heading" : h) + ">>, for several parts with the first and the last heading and .. between them, for a changed text write it out, and if all of it is meant, call it again as before. Its headings: " + Copies::headings(copy.text)}; }
    if (exact) for (const Json& x : changes_.a) if (state(x) == "made" && x.str("copied") == copy.name && title(x.str("file")) == title(note.ends_with(".md") ? note : note + ".md")) return {"Done already: all of this text stands in the note " + x.str("file") + ", word for word. Nothing of it is missing."};
    if (const std::string p = bare(place, " \t#"); action == "append" && (p.starts_with("[!") || p.starts_with(">"))) { text = (p[0] == '>' ? "" : "> ") + p + "\n" + text; place.clear(); }  // a callout is no heading
    static const std::regex renames("改名|名前を|名前に|題名|タイトル|リネーム|\\brenam");
    if (action == "move" && trimmed(text).empty() && !trimmed(place).empty() && words_.find(place) != words_.npos && std::regex_search(lower(words_), renames)) text = std::exchange(place, "");  // the new title came as the place
    if (action == "create" && !exact && !of_page(note)) {  // the end of the name was forgotten
        const std::string q = lower(words_), n = bare(note.ends_with(".md") ? note.substr(0, note.size() - 3) : note, " \t"); static const std::regex canvas("キャンバス(を|に|で|へ|」)|\\bcanvas\\b"), base("ベース(を|に|で|へ|「|」)|\\.base\\b|\\bbase\\b");
        if (std::regex_search(q, canvas) && is_canvas(text)) note = n + ".canvas"; else if (std::regex_search(q, base) && is_base(text)) note = n + ".base";
    }
    if (of_page(note)) text = page_without_web(note, text, words_);
    if (note == "open" && !means_open(words_)) if (const Json l = edit_.list("", "", "", "", false); const Json* a = l.find("notes")) for (const Json& x : a->a) {  // it is not the one that is open which was named
        const std::string t = x.str("title"); if (!t.empty() && x.str("file") != edit_.open_now() && std::any_of(std::begin(kNamed), std::end(kNamed), [&](auto& k) { return words_.find(k.first + t + k.second) != words_.npos; })) return {"Nothing was changed: the user does not speak of the note that is open, but of " + x.str("file") + ". Call change_note again with note: " + x.str("file")};
    }
    if ((action == "create" || action == "append") && of_tasks(words_) && !adds(words_)) return {"Nothing was changed: the user speaks of a task that should be there already, and has not asked to add one. If no note has it, say that it was not found, and ask whether to add it."};
    if (note.empty() && action != "undo") return {"Error: say which note is meant."};
    if (only_reads(words_)) {  // what it wants to write then it has made up
        changes_.a.push_back(Json::object({{"action", action}, {"file", note}, {"state", "refused"}}));
        return {"Refused, nothing was changed: the user only wants to know something, and asked for no change. Do not call change_note again in this answer. If it is about the notes, read them with search_notes or open_note first; then answer with what stands there."};
    }
    // What is to be added to a note that is there goes into that one, wherever it lies, not into a second of the same name.
    static const std::regex anew("新し|新規|別の|別に|もう(一つ|ひとつ|1つ)|作って|作り|作成|\\b(new|another|create|make)\\b");
    const auto [order, own] = Copies::parts(words_); const std::string told = own.empty() ? words_ : order.empty() ? words_.substr(0, words_.find('\n')) : order;  // what was pasted asks for nothing
    if (action == "create" && !of_page(note) && adds(told) && !std::regex_search(lower(told), anew)) if (const std::string name = title(note), there = name.empty() ? "" : edit_.text(name).first; !there.empty() && !notes_.left_out(there) && lower(told).find(lower(name)) != told.npos)
        return {"Nothing was changed yet: the user means the note " + there + ", which is there already. Call change_note again with action: append, note: " + there + ", and as text only what is new."};
    // To write one anew it has to be there: 「買い物リスト」 may be the note 「買い物」.
    static const std::regex again("(書き直|書き換え|書きかえ)(し)?て"), kind("(リスト|一覧|ノート|メモ|表)$");
    if (action == "create" && !of_page(note) && std::regex_search(told, again) && !std::regex_search(lower(told), anew)) if (const std::string name = title(note), bare_name = std::regex_replace(name, kind, ""); !bare_name.empty() && told.find(bare_name) != told.npos && edit_.subject(name).empty())
        for (const char* more : {"", "リスト", "一覧", "ノート", "メモ", "表"}) if (const std::string there = edit_.subject(bare_name + more); !there.empty() && !notes_.left_out(there))
            return {"Nothing was changed yet: the user means the note " + there + ", which is there already. Read it with open_note, then call change_note with action: replace and note: " + there + "."};
    const auto wanted = [&](const std::string& file) {
        const bool offered = std::any_of(offered_.a.begin(), offered_.a.end(), [&](const Json& x) { return x.str("action") == action && x.str("file") == file; });
        const std::string w = wish(words_, action, (note == "open" ? "いま開いているノート「" : note == "today" ? "今日のノート「" : "ノート「") + title(file) + "」", offered);
        l.unlock(); bool yes; try { yes = asked(w); } catch (...) { l.lock(); throw; } l.lock(); return yes;  // the page need not wait for the model
    };
    const auto refused = [&](const std::string& file) { changes_.a.push_back(Json::object({{"action", action}, {"file", file}, {"state", "refused"}}));
        return Result{std::count_if(changes_.a.begin(), changes_.a.end(), [&](const Json& x) { return state(x) == "refused" && x.str("action") == action && x.str("file") == file; }) > 1 ? "Refused again, and it will be refused every time in this answer. Do not call change_note any more: write the answer now, say that nothing was changed, and ask whether to do it." : kNotAsked}; };
    if (action == "undo") {
        Json* last = nullptr; const std::string want = note == "open" || note == "today" ? note == "open" ? edit_.open_now() : edit_.daily(Notes::today()) : note;
        for (Json* l : {&earlier_, &changes_}) for (Json& x : l->a) if (state(x) == "made" && (want.empty() || want == x.str("file") || want == x.str("to") || want == title(x.str("file")) || want == title(x.str("to")))) last = &x;
        if (!last) return {"Error: there is no change of yours in this conversation that could be undone" + std::string(want.empty() ? "." : " in this note.")};
        if (!wanted(last->str("file"))) return refused(last->str("file"));
        edit_.undo(last->str("id")); keep_maps(notes_, edit_, chat_); last->set("state", "undone"); Json now = *last; now.o.erase(std::remove_if(now.o.begin(), now.o.end(), [&](auto& x) { return x.first == "url" && last->str("action") == "create"; }), now.o.end());
        tell(Json::object({{"type", "change"}, {"change", now}})); return {"Done: your change (" + last->str("action") + ") of the note " + last->str("file") + " was undone."};
    }
    // A summary of notes that were not read is made up. If it may also come from the model's own knowledge, it is told once.
    if (const Source from = rests_on(words_); from != NONE && !exact && (from == NOTES || !unread_) && (action == "create" || action == "append" || action == "replace")) if (const std::string new_ = made_up(text, seen_); !new_.empty()) {
        unread_++; return {"Nothing was changed: these words stand in nothing you have read: " + new_ + ". Never make up what the user did, wrote or plans. Read every note this is about first: list_notes with the period or folder, then open_note for each one. Then call change_note with nothing but what stands there." + (from == NOTES ? "" : " If it is not about the user or the notes, call change_note again.")};
    }
    if (!exact && action != "delete" && action != "undo" && action != "map") if (std::string no = wrong_day(text, seen_, Notes::today()); !no.empty() || (other_days_ < 2 && (action == "create" || action == "append" || action == "property") && !(no = other_day(words_, (action == "create" ? note + "\n" : "") + text, seen_, Notes::today())).empty() && ++other_days_)) return {"Nothing was changed: " + no + ". Work out which day the user means, and call change_note again with the right date."};
    if (action == "link") {  // the line may need a name first, and the note that gets the link may be another
        auto [link, name] = edit_.link_to(note, place); const std::string into = text.empty() ? "" : edit_.append(text, "", "- " + link).file, where = name.id.empty() ? into : name.file;
        const bool his = !where.empty() && wanted(where);
        const auto make = [&](Change p) { edit_.apply(p.id, his, chat_); p.asked = his; p.applied = true; changes_.a.push_back(card(p, action)); tell(Json::object({{"type", "change"}, {"change", changes_.a.back()}})); };
        if (!name.id.empty()) make(name);
        if (!into.empty()) make(edit_.append(into, "", "- " + link));
        return {"Done: the link is " + link + (into.empty() ? ". Give it in the answer exactly so." : " and stands in " + into + ".")};
    }
    // Asked for once more, as an answer is written anew, it must not be done twice.
    const std::string same = action + "\n" + note + "\n" + place + "\n" + (exact ? "<<" + copy.name + ">>" : text);
    for (const Json& x : changes_.a) if (state(x) == "made" && x.str("call") == same) return {"Done already: this change was made before, in this answer. Do not make it again."};
    const auto planned = [&](const std::string& text) { return action == "create" ? edit_.create(note, text) : action == "append" ? edit_.append(note, place, text) : action == "replace" ? edit_.replace(note, place, text) : action == "property" ? edit_.property(note, bare(place, " :"), text)
        : action == "move" ? edit_.move(note, text) : action == "delete" ? edit_.trash(note) : action == "map" ? plan_map(notes_, edit_, note) : edit_.task(note, place, !has(lower(text), {"open", "undone", "not done", "todo", "未完", "外", "false"})); };
    struct Back { std::function<void()> f; ~Back() { if (f) try { f(); } catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); } } } back;  // if nothing comes in its place it stands there again
    if (action == "append" || action == "create") {  // the version of the story that was rejected goes, the last one first
        std::string file, was; try { file = action == "append" ? planned(text).file : edit_.create(note, text).file; } catch (const std::exception&) {}
        const std::string asked_for = note.ends_with(".md") ? note : note + ".md"; bool gone = false; for (size_t i = earlier_.a.size(); i-- > 0;) if (Json& c = earlier_.a[i]; state(c) == "made" && std::find(rejected_.begin(), rejected_.end(), c.str("id")) != rejected_.end() && (c.str("file") == file || c.str("file") == asked_for || c.str("file").ends_with("/" + asked_for))) {
            note = c.str("file"); try { if (was.empty()) was = edit_.text(note).second; edit_.undo(c.str("id")); c.set("state", "undone"); gone = gone || c.str("action") == "create"; } catch (const std::exception&) { break; }  // the person has written in it since: then it stays
        }
        if (gone) action = "create", place.clear();
        if (!was.empty()) back.f = [this, note, was, gone] { const std::string now = gone ? "" : edit_.text(note).second; if (was.size() > now.size() && was.starts_with(now)) edit_.apply((gone ? edit_.create(note, was) : edit_.append(note, "", was.substr(now.size()))).id, true, chat_); };
    }
    Change p; try { p = planned(text); } catch (const std::exception&) { const std::string m = exact ? mended(text, "") : ""; const size_t a = m.find_first_of("`~", m.rfind('\n') + 1); if (a == m.npos || m.size() <= text.size()) throw; p = planned(text + "\n" + m.substr(a)); }  // it ends in a block of code
    if (!exact && (action == "create" || action == "append") && !of_page(p.file)) {  // as Obsidian shows it
        std::string there; if (action == "append") { std::ifstream f(fs_path(notes_.settings().str("path") + "/" + p.file), std::ios::binary); std::ostringstream s; s << f.rdbuf(); there = s.str(); } if (const std::string m = mended(text, there); m != text) p = planned(m);
    }
    if (p.id.empty()) return {"The overview " + p.file + " is up to date. Nothing had to be changed."};
    // Of a line whose words are taken out nothing stays, neither its mark nor an empty line.
    static const std::regex rest(R"(\s*([-*+]\s*(\[[ xX]\])?)?\s*)"); if (action == "replace" && text.empty() && !bare(p.before, "\n").empty() && std::regex_match(p.after, rest)) try { p = edit_.replace(note, bare(p.before, "\n") + "\n", ""); } catch (const std::exception&) {}  // the last one, without an end
    static const std::regex away("消し(て|と)|削除|外し(て|と)|取り除|\\b(remove|delete|take)\\b"), tick("チェック|完了|済|印|\\b(check|tick|done|complete)"); const std::string q = lower(words_.substr(0, 1500));
    if (action == "task" && std::regex_search(q, away) && !std::regex_search(q, tick)) return {"Nothing was changed: the user wants this taken out, not ticked. Use replace with place: " + bare(p.before, " \t\n") + " and an empty text."};
    // An order that names the line, not the note, sounds like no order to whoever sees nothing but the two.
    bool his = false; if ((action == "replace" || action == "property") && note != "open" && note != "today") {
        // Asked which one, the person only gives its name: "歯医者のほう". Then the order is the one before.
        static const std::regex just(R"(\s*(の(ほう|方|ノート|メモ))?(で|を|に)?(です|だよ|お願いします|お願い)?[。！!\s]*)"); std::string said = bare(words_, " \t\r\n「"); const std::string name = title(p.file); bool chosen = false;
        if (left_ && said.starts_with(name)) { said.erase(0, name.size()); if (said.starts_with("」")) said.erase(0, 3); chosen = std::regex_match(said, just); }
        const auto by = meant(chosen ? before_ : words_, name, edit_.text(p.file).second, p.before, p.after); his = !by.empty() && (chosen || the_one(p.file, by)); if (!by.empty() && !his) { refused(p.file); return {"Nothing was changed: other notes have such a line, too, and the user has not said which one is meant. Ask in the answer which note it is, and name " + p.file + " as one of them."}; }
    }
    if (!his) his = !(action == "replace" && note != "open" && note != "today" && words_.find(title(p.file)) == words_.npos && elsewhere(words_, title(p.file) + "\n" + edit_.text(p.file).second + "\n" + p.after)) && wanted(p.file);
    try { edit_.apply(p.id, his, chat_); } catch (const std::exception& e) { if (std::string(e.what()).starts_with("The user did not ask")) return refused(p.file); throw; }
    back.f = nullptr; p.asked = his; p.applied = true; Json j = card(p, action); j.set("call", same); if (exact) j.set("copied", copy.name); changes_.a.push_back(j);
    tell(Json::object({{"type", "change"}, {"change", j}})); if (action != "map") keep_maps(notes_, edit_, chat_);
    return {"Done: " + (action == "create" ? "the new note " + p.file + " was made" : action == "map" ? "the overview " + p.file + " has links to all notes of " + note + " now and is kept up to date" : action == "move" ? "the note " + p.file + " is now " + p.to : action == "delete" ? "the note " + p.file + " is in the trash" : "the note " + p.file + " was changed (" + action + "): " + (action == "task" ? "the line is still there and reads now " + cut(p.after, 200) : action == "replace" && text.empty() ? "the words were taken out" : "as asked")) +
        (exact ? ". The text was copied word for word, " + std::to_string(std::count_if(text.begin(), text.end(), [](unsigned char c) { return (c & 0xC0) != 0x80; })) + " characters, all of it" + (copy.left.empty() ? "" : "; not copied, as it is said to you or by you: " + cut(copy.left, 200)) : "") + ". The user sees the change below the answer and can undo it there. Unless more was asked for, your whole answer is one short sentence that says what was done, without the text itself. It ends there."};
}

void VaultTools::show(Json& chat) {
    std::lock_guard<std::mutex> l(m_); Json* msgs = const_cast<Json*>(chat.find("messages")); if (!msgs) return;
    const std::string id = chat.str("id"); std::set<std::string> made, there; Json kept = Json::array(); const auto all = edit_.done(kDays); for (auto& c : all) if (c.applied) made.insert(c.id);
    for (Json& m : msgs->a) if (Json* l = const_cast<Json*>(m.find("changes"))) for (Json& c : l->a) { there.insert(c.str("id")); if (state(c) == "made" && !made.count(c.str("id"))) c.set("state", "undone"); }
    for (auto i = all.rbegin(); i != all.rend(); ++i) if (i->chat == id && !there.count(i->id)) kept.a.push_back(card(*i, i->what));
    if (!kept.a.empty()) chat.set("kept", kept);
    if (!msgs->a.empty()) if (const std::string lost = msgs->a.back().str("notes_failed"); !lost.empty()) chat.set("notes_failed", lost);
}
Json VaultTools::all(int days) { std::lock_guard<std::mutex> l(m_); Json r = Json::array(); for (auto& c : edit_.done(days)) r.a.push_back(card(c, c.what)); return r; }
Json VaultTools::undo(const std::vector<std::string>& ids) {
    std::lock_guard<std::mutex> l(m_); Json r = Json::array();
    for (auto& id : ids) {
        Json x = Json::object({{"id", id}, {"state", "undone"}}); try { edit_.undo(id); } catch (const std::exception& e) { x.set("state", "made"); x.set("error", e.what()); }
        if (x.str("state") == "undone") for (Json* l : {&earlier_, &changes_}) for (Json& c : l->a) if (c.str("id") == id) c.set("state", "undone");
        r.a.push_back(x);
    }
    keep_maps(notes_, edit_); return r;
}

bool looks_secret(const std::string& text) {
    static const std::regex word(R"((パスワード|暗証番号|秘密鍵|口座番号|セキュリティコード|pass ?word|passcode|pass ?phrase|api[ _-]?key|secret[ _-]?key|access[ _-]?token|\bcvv\b|\bpin\b)[^\n]{0,20}[:：=はがis ]+[^\n]*[0-9A-Za-z]{3})", std::regex::icase), pem("-----BEGIN [A-Z ]*PRIVATE KEY"), run("[A-Za-z0-9_+/=-]{24,}");
    const std::string s = ascii_digits(text); if (std::regex_search(s, word) || std::regex_search(s, pem) || card_number(s)) return true;
    for (std::sregex_iterator i(s.begin(), s.end(), run), end; i != end; ++i) {  // a key: long, without blanks, of small and capital letters and digits. Not a part of an address
        const std::string x = i->str(); const size_t at = size_t(i->position()), from = s.find_last_of(" \n\t(<", at); if (s.substr(from == s.npos ? 0 : from + 1, at - (from == s.npos ? 0 : from + 1)).find("://") != std::string::npos) continue;
        auto any = [&](auto f) { return std::any_of(x.begin(), x.end(), [&](unsigned char c) { return f(c); }); }; if (any([](int c) { return std::islower(c); }) && any([](int c) { return std::isupper(c); }) && any([](int c) { return std::isdigit(c); })) return true;
    }
    return false;
}

Json keep(Vault_edit& v, const Notes& notes, const Kept& k, const std::string& chat) {
    std::string text = trimmed(k.text); if (text.empty()) throw std::runtime_error("there is no text to keep"); if (looks_secret(k.note + "\n" + k.heading + "\n" + text)) throw std::runtime_error("this looks like a secret");
    if (k.task && !text.starts_with("- [")) text = "- [ ] " + text;
    Change c; const std::string note = k.note.empty() ? days_date(k.day) : k.note; bool made = false;
    if (!k.note.empty()) try { c = v.create(note, k.heading.empty() ? text : "## " + k.heading + "\n" + text); made = true; } catch (const std::exception&) {}  // it is there already
    if (!made) c = v.append(note, k.heading, text);
    std::ifstream f(fs_path(notes.settings().str("path") + "/" + c.file), std::ios::binary); std::ostringstream s; s << f.rdbuf(); f.close();  // Windows does not replace what is open
    std::string old = "\n" + s.str() + "\n"; std::erase(old, '\r');
    if (!made && old.find("\n" + text + "\n") != old.npos) throw std::runtime_error("it stands in " + c.file + " already");
    return v.apply(c.id, false, chat);
}

}  // namespace mk
