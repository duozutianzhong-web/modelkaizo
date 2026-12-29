#include "request.h"

#include <set>
#include <sstream>

#include <algorithm>
#include <array>
#include <regex>
#include <cctype>
#include <cstring>
#include <functional>
#include <initializer_list>
#include <regex>

#include "unicode.h"

namespace mk {
namespace {
using U = std::u32string; using Words = std::initializer_list<const char32_t*>;
enum Kind { HIRA, KATA, KANJI, LATIN, BLANK, OTHER };
Kind kind(char32_t c) {
    if (c >= 0x3041 && c <= 0x309F) return HIRA;
    if ((c >= 0x30A1 && c <= 0x30FF) || (c >= 0xFF66 && c <= 0xFF9F)) return KATA;  // ・ and ー, too
    if (c == 0x3005 || c == 0x3007 || (c >= 0x3400 && c <= 0x9FFF) || (c >= 0xF900 && c <= 0xFAFF) || c >= 0x20000) return KANJI;
    if (c == ' ' || c == '\t' || c == '\r' || c == 0x3000) return BLANK;
    if ((c < 0x80 && std::isalnum((int)c)) || (c >= 0xC0 && c < 0x2000) || (c >= 0xFF10 && c <= 0xFF19) || (c >= 0xFF21 && c <= 0xFF3A) || (c >= 0xFF41 && c <= 0xFF5A)) return LATIN;
    return OTHER;
}
bool japanese(char32_t c) { return kind(c) <= KANJI; }
U wide(const std::string& s) { U r; for (size_t i = 0; i < s.size() && i + utf8_length(s[i]) <= s.size(); i += utf8_length(s[i])) r += utf8_char(&s[i]); return r; }
std::string narrow(const U& s) { std::string r; for (char32_t c : s) if (c < 0x80) r += char(c); else if (c < 0x800) r += {char(0xC0 | c >> 6), char(0x80 | (c & 63))}; else if (c < 0x10000) r += {char(0xE0 | c >> 12), char(0x80 | (c >> 6 & 63)), char(0x80 | (c & 63))}; else r += {char(0xF0 | c >> 18), char(0x80 | (c >> 12 & 63)), char(0x80 | (c >> 6 & 63)), char(0x80 | (c & 63))}; return r; }
U small(U s) { for (char32_t& c : s) if (c >= 'A' && c <= 'Z') c += 32; return s; }
bool one_of(char32_t c, const char32_t* l) { return U(l).find(c) != U::npos; }
bool at(const U& s, size_t i, Words l) { for (const char32_t* w : l) if (s.compare(i, U(w).size(), w) == 0) return true; return false; }
bool has(const U& s, Words l) { for (const char32_t* w : l) if (s.find(w) != s.npos) return true; return false; }
bool ends(const U& s, Words l) { for (const char32_t* w : l) if (s.ends_with(w)) return true; return false; }
bool is(const U& s, Words l) { for (const char32_t* w : l) if (s == w) return true; return false; }
U bare(const U& s) { size_t a = 0, e = s.size(); const auto edge = [&](char32_t c) { return kind(c) == BLANK || one_of(c, U"「」『』\"'*`"); }; while (a < e && edge(s[a])) a++; while (e > a && edge(s[e - 1])) e--; return s.substr(a, e - a); }
constexpr const char32_t* kWithin = U".-'=＝+#&!★☆";  // may stand in a name

// Words that stand in lists but are nobody's name. If what is listed are such, all of them say what is asked about one thing.
bool trait(const U& s) {
    return at(s, 0, {U"主な", U"おもな"}) || ends(s, {U"生年", U"没年", U"生年月日", U"享年", U"死因", U"幼名", U"本名", U"別名", U"出身地", U"生まれ", U"国籍", U"学歴", U"業績", U"功績", U"代表作", U"重さ", U"重量", U"長さ", U"高さ", U"大きさ", U"容量", U"性格", U"口調", U"関係", U"設定", U"年齢", U"身長", U"体重", U"誕生日", U"一人称", U"能力", U"過去", U"生い立ち", U"外見", U"容姿", U"特徴", U"価格", U"値段", U"性能", U"発売日", U"評判", U"評価", U"場所", U"時間", U"住所", U"歴史", U"文化", U"意味", U"使い方", U"原因", U"対策", U"症状", U"治療", U"予防", U"費用", U"料金", U"人口", U"面積", U"気候", U"天気", U"予算", U"期間", U"日程", U"メリット", U"違い", U"比較", U"分析", U"要約", U"概要", U"理由", U"方法", U"手順", U"結果", U"経緯", U"背景", U"作者", U"声優", U"監督", U"キャスト", U"あらすじ", U"感想", U"スペック", U"サイズ", U"デザイン", U"機能", U"種類", U"情報", U"話し方", U"見た目", U"経歴", U"趣味", U"家族", U"名前", U"出身", U"職業", U"台詞", U"セリフ", U"口癖", U"武器", U"技", U"立場", U"役割", U"性別", U"血液型", U"歌詞", U"曲名", U"順位", U"成績", U"人数", U"割合", U"率", U"交通", U"観光", U"食事", U"宿泊", U"魅力", U"見どころ", U"注意点", U"問題点", U"課題", U"展開", U"結末", U"世界観", U"ストーリー", U"キャラ", U"キャラクター", U"登場人物"});
}
// The same by how it ends, for what no list can hold: 最高速度, 営業開始年. Too weak alone, as names end so, too.
bool fact(const U& s) {
    return trait(s) || (s.size() > 1 && ends(s, {U"速度", U"楽器", U"担当", U"役割", U"役職", U"パート", U"ポジション", U"速さ", U"強さ", U"年数", U"両数", U"台数", U"本数", U"個数", U"駅数", U"者数", U"員数", U"画素数", U"定員", U"人員", U"総数", U"回数", U"開始年", U"開始日", U"頂年", U"立年", U"造年", U"成年", U"業年", U"売年", U"場年", U"業日", U"売日", U"立日", U"製造", U"会社", U"メーカー", U"出力", U"馬力", U"燃費", U"電圧", U"寸法", U"車両長", U"全長", U"全高", U"全幅", U"車幅", U"体長", U"体高", U"寿命", U"生息地", U"原産地", U"産地", U"所在地", U"所在国", U"本社", U"首都", U"公用語", U"言語", U"通貨", U"宗教", U"標高", U"水深", U"流域", U"密度", U"融点", U"沸点", U"分子量", U"濃度", U"温度", U"湿度", U"売上高", U"売上", U"利益", U"資本金", U"株価", U"時価総額", U"社長", U"代表者", U"創業者", U"設計者", U"開発者", U"発明者", U"入場料", U"使用料", U"年収", U"給料", U"区間", U"停車駅", U"所要時間", U"保証", U"色", U"素材", U"材質", U"対応OS", U"解像度", U"タイプ", U"属性", U"種族値", U"進化先", U"番号", U"型番", U"居城", U"家紋", U"官位", U"正室", U"側室", U"子孫", U"必殺技", U"決め台詞", U"教訓", U"段位", U"師匠", U"弟子", U"担当", U"声域", U"仕事", U"作品", U"受賞歴", U"戦い", U"生没年", U"人口密度", U"長所", U"短所", U"利点", U"欠点"}));
}
bool filler(const U& s) { return is(s, {U"歌手", U"俳優", U"女優", U"声優", U"作家", U"画家", U"漫画家", U"小説家", U"作曲家", U"音楽家", U"政治家", U"武将", U"選手", U"棋士", U"力士", U"芸人", U"学者", U"科学者", U"詩人", U"監督", U"主演", U"姉妹", U"兄弟", U"双子", U"今日", U"明日", U"昨日", U"今週", U"来週", U"今月", U"来月", U"今年", U"去年", U"来年", U"最近", U"現在", U"最新", U"今回", U"次回", U"前回", U"友達", U"家族", U"彼女", U"彼氏", U"子供", U"友人", U"自分", U"みんな", U"それ", U"これ", U"あれ", U"まず", U"そして", U"また", U"ただ", U"あと", U"さらに", U"例えば", U"たとえば", U"特に", U"実際", U"本当", U"最後", U"最初", U"以下", U"以上", U"全員", U"全部", U"はい", U"いや", U"でも", U"だから", U"なお", U"つまり", U"もし", U"ちなみに", U"できれば", U"その", U"あの", U"この", U"すみません", U"お願い", U"And", U"But", U"Please", U"Then", U"Also", U"However", U"Hello", U"Hi", U"Write", U"Tell", U"Compare", U"Find", U"Look", U"Search", U"What", U"Who", U"How", U"When", U"Where", U"Yes", U"No"}); }
bool upper(char32_t c) { return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || (c >= 0xC0 && c <= 0xDE); }
bool capital(const U& w) { return std::any_of(w.begin(), w.end(), upper); }  // iPhone, too
std::vector<U> split(const U& s) { std::vector<U> r; U w; for (char32_t c : s + U" ") if (kind(c) != BLANK) w += c; else if (!w.empty()) r.push_back(w), w.clear(); return r; }
U once(const U& s) { std::vector<U> had; U r; for (auto& w : split(s)) if (const U x = small(w); std::find(had.begin(), had.end(), x) == had.end()) { had.push_back(x); r += (r.empty() ? U"" : U" ") + w; } return r; }  // each word a single time: a line about several says the same for each of them

// Whether all of this can be one name.
bool name(const U& s) {
    if (s.size() < 2 || filler(s) || trait(s)) return false;
    int n[6] = {}; for (char32_t c : s) { if (kind(c) == OTHER && !one_of(c, kWithin) && c != ':') return false; n[kind(c)]++; }
    if (!(n[HIRA] + n[KATA] + n[KANJI])) { const auto w = split(s); if (s.size() > 40 || w.size() > 5 || !capital(w[0])) return false; for (auto& x : w) if (!capital(x) && !is(x, {U"of", U"the", U"de", U"van", U"von", U"and", U"no", U"la", U"for", U"in"})) return false; return n[LATIN] > 0; }
    if (s.size() > 20 || has(s, {U"を", U"について", U"という", U"です", U"ます", U"ください", U"けど", U"したい", U"した", U"なら", U"から"}) || ends(s, {U"て", U"で", U"する", U"ない", U"たい", U"など", U"とか", U"って"})) return false;
    if (n[KANJI] == 1 && !n[KATA] && !n[LATIN] && n[HIRA] && kind(s[0]) == KANJI) return false;  // 赤い, 走る
    return !(n[HIRA] == (int)s.size() && s.size() > 6);
}
// Where a name ends that `s` begins with: before a particle or a mark. 0: what stands there is not a name but something to do.
size_t cut(const U& s) {
    for (size_t i = 1; i < s.size(); i++) {
        const Kind before = kind(s[i - 1]), k = kind(s[i]), next = i + 1 < s.size() ? kind(s[i + 1]) : OTHER;
        if (k == BLANK ? !(before == LATIN && next == LATIN) : k == OTHER && !one_of(s[i], kWithin)) return i;
        if (k == LATIN && before == BLANK && !capital(s.substr(i, std::min(s.find(U' ', i), s.size()) - i))) return i - 1;  // Goku in ...
        if (k != HIRA || i < 2) continue;
        if (at(s, i, {U"について", U"に関", U"のこと", U"それぞれ", U"たち", U"など", U"とか", U"って", U"という", U"とは", U"から", U"まで", U"より", U"を", U"だけ"})) return i;
        if (before != HIRA && at(s, i, {U"して", U"した", U"する", U"しま", U"しな", U"され", U"でき"})) return 0;
        if (at(s, i, {U"の", U"が", U"は", U"に", U"で", U"も", U"へ", U"と", U"や"}) && (next == HIRA ? before != HIRA : next != KATA || before != HIRA)) return i;
    }
    return s.size();
}
U head(const U& p) {
    const size_t a = p.find_first_not_of(U" 　"); const U s = a == p.npos ? U() : p.substr(a);
    if (!s.empty() && (s[0] == U'「' || s[0] == U'『')) { const size_t e = s.find_first_of(U"」』"); return e == s.npos ? U() : s.substr(1, e - 1); }
    return bare(s.substr(0, cut(s)));
}
// The name that `p` ends with.
U tail(const U& p) {
    U s = p; while (!s.empty() && kind(s.back()) == BLANK) s.pop_back(); if (s.empty()) return s;
    if (s.back() == U'」' || s.back() == U'』') { const size_t a = s.find_last_of(U"「『"); return a == s.npos ? U() : s.substr(a + 1, s.size() - a - 2); }
    if (const size_t a = s.find_last_of(U"「『」』"); a != s.npos) { s = s.substr(a + 1); if (at(s, 0, {U"の"}) && s.size() > 2) s.erase(0, 1); }
    if (std::none_of(s.begin(), s.end(), japanese)) { auto w = split(s); U r; while (!w.empty() && capital(w.back()) && !filler(w.back())) { r = w.back() + (r.empty() ? U"" : U" ") + r; w.pop_back(); } return r; }
    if (name(s) && cut(s) == s.size()) return s;
    size_t h = s.size(); while (h && kind(s[h - 1]) == HIRA) h--; size_t r = h;
    const auto inner = [&](size_t i) { return i && i + 1 < s.size() && one_of(s[i], U"-.") && kind(s[i - 1]) == LATIN && kind(s[i + 1]) == LATIN; };  // AX-1
    while (r && (inner(r - 1) || (kind(s[r - 1]) != HIRA && kind(s[r - 1]) != BLANK && kind(s[r - 1]) != OTHER) || (r > 1 && r < s.size() && kind(s[r - 1]) == BLANK && kind(s[r - 2]) == LATIN && kind(s[r]) == LATIN))) r--;
    if (h < s.size() && at(s, h, {U"の", U"は", U"が"}) && s.size() - h > 2) return s.substr(h + 1);  // 鬼滅の刃のしのぶ
    return s.size() - r < 2 && s.size() < 11 && name(s) ? s : s.substr(r);  // 鬼滅の刃
}
struct Part { U s; enum Sep { NONE, COMMA, AND } before; };
// A sentence, cut where it lists.
std::vector<Part> parts(const U& s) {
    std::vector<Part> r{{U(), Part::NONE}}; const auto next = [&](Part::Sep k) { if (!bare(r.back().s).empty()) r.push_back({U(), k}); };
    const U low = small(s); for (size_t i = 0; i < s.size(); i++) {
        const char32_t c = s[i], b = i ? s[i - 1] : 0, n = i + 1 < s.size() ? s[i + 1] : 0; const bool digits = b >= '0' && b <= '9' && n >= '0' && n <= '9', word = kind(n) == KANJI || kind(n) == KATA || kind(n) == LATIN || n == U'「' || n == U'『';
        if ((c == U'「' && b == U'」') || (c == U'『' && b == U'』')) next(Part::COMMA);
        if (one_of(c, U"、，､／＆") || (c == ',' && !digits) || (c == '/' && !(b < 0x80 && n < 0x80))) { next(Part::COMMA); continue; }
        if (b == ' ' && at(low, i, {U"and ", U"or ", U"vs ", U"vs. ", U"& "})) { next(Part::AND); i = s.find(U' ', i); continue; }
        if (c == U'と' && ((b && kind(b) <= LATIN) || b == U'」' || b == U'』') && (word || (kind(n) == HIRA && kind(b) != HIRA && !at(s, i + 1, {U"いう", U"いっ", U"は", U"も", U"か", U"して", U"き", U"ころ", U"こと", U"の", U"に", U"で", U"が", U"を", U"って", U"なる", U"なっ", U"おも"})))) { next(Part::AND); continue; }
        if (c == U'や' && kind(b) != HIRA && (kind(b) <= LATIN || b == U'」') && word) { next(Part::AND); continue; }
        r.back().s += c;
    }
    return r;
}
struct Chain { std::vector<U> names; bool commas = true; U after, before; };  // what follows the last one, and what precedes the first
bool each_for_itself(const Chain& c, const U& question) {
    if (c.names.size() < 2 || at(c.after, 0, {U"を使", U"で作", U"の組", U"の間", U"を合わせ", U"を混ぜ", U"を含", U"を組", U"で行", U"へ行", U"に行", U"を回", U"を入れ", U"の順"}) || has(question, {U"レシピ", U"材料", U"recipe", U"ingredient"})) return false;
    if (c.names.size() > 2) return true;
    // Two are often one: 罪と罰, 友達と京都, or a work and somebody in it.
    if (has(question, {U"違い", U"比較", U"比べ", U"それぞれ", U"どっち", U"どちら", U"二人", U"2人", U"２人", U"両方", U"2つ", U"二つ", U"compare", U"comparison", U"difference", U"versus", U" vs", U"both", U" each", U" they", U" their"})) return true;
    if (c.commas && std::any_of(c.names.begin(), c.names.end(), [](const U& n) { return n.find(U'の') != n.npos && n.size() > 3; })) return false;
    if (std::all_of(c.names.begin(), c.names.end(), [](const U& n) { return kind(n[0]) == LATIN && split(n).size() > 1; })) return true;  // two full names
    if (U a = c.after; at(a, 0, {U"の"})) { a.erase(0, 1); a = a.substr(0, cut(a)); if (fact(a) && c.names[0].size() > 2 && !ends(a, {U"あらすじ", U"作者", U"監督", U"声優", U"キャスト", U"登場人物", U"キャラ", U"キャラクター", U"主人公", U"感想", U"結末", U"ストーリー", U"世界観", U"歌詞", U"観光", U"天気", U"気候", U"食事", U"宿泊", U"交通", U"予算", U"費用", U"料金", U"関係", U"歴史", U"文化", U"意味", U"場所", U"時間", U"日程", U"作品", U"使い方", U"方法"})) return true; }
    return !at(c.after, 0, {U"の登場人物", U"のキャラ", U"の作者", U"の声優", U"のあらすじ", U"の監督", U"の主人公"}) && has(question, {U"キャラ", U"登場", U"人物", U"物語", U"小説", U"ストーリー", U"お話", U"性格", U"口調", U"設定", U"プロフィール", U"character", U"story", U"novel", U"personality"});
}
Chain in_sentence(const U& s, const U& question) {
    const auto p = parts(s); Chain now, best; const auto keep = [&](const U& after) { now.after = after; if (now.names.size() > best.names.size() && std::count_if(now.names.begin(), now.names.end(), fact) * 3 < (int)now.names.size() * 2 && each_for_itself(now, question)) best = now; now = Chain(); };
    const auto add = [&](const U& n) { if (std::find(now.names.begin(), now.names.end(), n) == now.names.end()) now.names.push_back(n); };
    for (size_t i = 0; i < p.size(); i++) {
        const U whole = bare(p[i].s); const bool last = i + 1 == p.size();
        if (!now.names.empty()) {
            if (p[i].before == Part::AND) now.commas = false;
            // 徳川家康の生年、没年、...: he is the last of them, and what is asked begins.
            if (const size_t of = whole.rfind(U'の'); !last && of != whole.npos && name(whole.substr(0, of)) && fact(whole.substr(of + 1))) { add(whole.substr(0, of)); keep(whole.substr(of)); continue; }
            if (!last && name(whole) && (cut(whole) == whole.size() || (whole.size() <= 10 && whole.find(U'の') != whole.npos))) { add(whole); continue; }
            const U h = head(p[i].s); if (name(h)) { add(h); keep(p[i].s.substr(p[i].s.find(h) + h.size())); } else { if (trait(h)) now.names.clear(); keep(U()); }
        }
        if (last) break;
        if (const U t = tail(p[i].s); name(t)) { now.names = {t}; now.before = p[i].s.substr(0, p[i].s.rfind(t)); } else if (trait(t)) while (i + 1 < p.size() && fact(head(p[i + 1].s))) i++;
    }
    return best;
}
// One in a line, with or without a mark before it: "- 名前: ...".
Chain in_lines(const std::vector<U>& lines, const U& question) {
    Chain now, best; bool marked = false; const auto keep = [&] { if (now.names.size() > best.names.size() && (now.names.size() > 2 || marked) && now.names.size() > 1 && !has(question, {U"レシピ", U"材料", U"recipe", U"ingredient"})) best = now; now = Chain(); marked = false; };
    for (const U& l : lines) {
        const U s = bare(l); size_t a = 0; while (a < s.size() && (one_of(s[a], U"-*・•●○■◆①②③④⑤⑥⑦⑧⑨⑩") || (a && kind(s[a]) == BLANK))) a++;
        if (!a) { size_t d = 0; while (d < s.size() && s[d] >= '0' && s[d] <= '9') d++; if (d && d < 3 && d + 1 < s.size() && one_of(s[d], U".)．）")) a = d + 1; }
        const U all = bare(s.substr(a)), n = bare(all.substr(0, std::min({all.find(U'：'), all.find(U": "), all.find(U'（'), all.find(U'('), all.size()})));
        const bool good = name(n) && (a || (n == all && n.size() <= 16 && cut(n) == n.size())); if (!good || (marked && !a)) keep();
        if (good) { marked = marked || a; if (std::find(now.names.begin(), now.names.end(), n) == now.names.end()) now.names.push_back(n); }
    }
    keep(); return best;
}
// What stands in 『』 or 「」.
void titles(const U& s, std::vector<U>& to) { for (size_t a = 0; (a = s.find_first_of(U"『「", a)) != s.npos; a++) if (const size_t e = s.find(s[a] == U'『' ? U'』' : U'」', a); e != s.npos && e - a > 2 && e - a < 40) to.push_back(s.substr(a + 1, e - a - 1)); }
// Where `n` stands in `s`: not in the middle of a longer word of the same letters, as ゴン in ドラゴンボール.
size_t find_name(const U& s, const U& n, size_t from = 0) {
    const auto joined = [&](char32_t a, char32_t b) { return kind(a) == kind(b) && (kind(a) == KATA || kind(a) == LATIN) && a != U'・' && b != U'・'; };
    for (size_t i = from; (i = s.find(n, i)) != s.npos; i++) if ((!i || !joined(s[i - 1], n[0])) && (i + n.size() == s.size() || !joined(n.back(), s[i + n.size()]))) return i;
    return s.npos;
}
constexpr char32_t kHidden = 0xE000;
struct Found { size_t at, size; int who; };
}  // namespace

Listed listed(const std::string& question) {
    if (!valid_utf8(question) || question.size() > 6000 || question.find("```") != question.npos) return {};
    const U q = wide(question), low = small(q); std::vector<U> lines{U()}, sentences{U()};
    for (size_t i = 0; i < q.size(); i++) {
        const Kind next = i + 1 < q.size() ? kind(q[i + 1]) : OTHER; if (q[i] == '\n') lines.push_back(U()); else lines.back() += q[i];
        if (one_of(q[i], U"\n。！？!?：（）()[]【】；;…") || (q[i] == ':' && next != LATIN) || (q[i] == '.' && next == BLANK && i > 1 && kind(q[i - 2]) == LATIN)) {
            sentences.push_back(U()); if (one_of(q[i], U"！？!?") && next == HIRA && q[i + 1] == U'の' && i + 2 < q.size() && kind(q[i + 2]) != HIRA) i++;  // ぼっち・ざ・ろっく！の後藤ひとり、...
        } else sentences.back() += q[i];
    }
    Chain best = in_lines(lines, low); for (auto& s : sentences) if (Chain c = in_sentence(s, low); c.names.size() > best.names.size()) best = std::move(c);
    Listed r; if (best.names.empty()) return r;
    for (auto& n : best.names) { if (kind(n[0]) == LATIN && n.size() > 3 && n.back() == '.' && n[n.size() - 3] != '.' && kind(n[n.size() - 3]) == LATIN) n.pop_back(); r.names.push_back(narrow(n)); }
    std::vector<U> works; titles(q, works);
    if (U b = best.before; b.ends_with(U'の')) {  // 葬送のフリーレンのフリーレン、...: from every place where a word begins
        b.pop_back(); for (size_t i = b.size(); i-- > 0 && kind(b[i]) != OTHER && kind(b[i]) != BLANK;) if (kind(b[i]) != HIRA && (!i || kind(b[i - 1]) != kind(b[i])) && b.size() - i > 2) works.push_back(b.substr(i));
    }
    for (auto& n : best.names) if (const size_t i = q.find(n); q.find(n, i + 1) != q.npos) for (size_t k = i; k != q.npos; k = q.find(n, k + 1)) if (k > 1 && q[k - 1] == U'の') {  // 葬送のフリーレンに出てくるフリーレン、...
        size_t b = k - 1; while (b && kind(q[b - 1]) != HIRA && kind(q[b - 1]) != OTHER && kind(q[b - 1]) != BLANK) b--;
        if (b < k - 1 && q.compare(b, k - 1 - b, n)) works.push_back(q.substr(b, k + n.size() - b));
    }
    for (auto& w : works) if (const std::string x = narrow(w); std::find(best.names.begin(), best.names.end(), w) == best.names.end() && std::find(r.works.begin(), r.works.end(), x) == r.works.end()) r.works.push_back(x);
    return r;
}

Shares share_out(const Listed& who, const std::string& goal, const std::vector<std::string>& lines) {
    Shares r; r.of.resize(who.names.size()); r.made.resize(who.names.size()); const U g = wide(goal); std::vector<U> names, l, works; for (auto& n : who.names) names.push_back(small(wide(n))); for (auto& x : lines) l.push_back(wide(x));
    for (auto& w : who.works) works.push_back(wide(w));
    titles(g, works); for (auto& x : l) titles(x, works);
    // A word of several lines that holds a name behind の is the work, not the one of that name.
    std::vector<U> seen; for (auto& x : l) for (auto& w : split(x)) { const bool holds = std::any_of(names.begin(), names.end(), [&](const U& n) { return small(w) != n && small(w).find(U"の" + n) != w.npos; }); if (!holds) continue; if (std::find(seen.begin(), seen.end(), w) != seen.end()) works.push_back(w); seen.push_back(w); }
    for (auto& w : works) w = small(w);
    std::erase_if(works, [&](const U& w) { return std::any_of(names.begin(), names.end(), [&](const U& n) { return n.find(w) != n.npos; }); }); std::sort(works.begin(), works.end(), [](const U& a, const U& b) { return a.size() > b.size(); });
    std::vector<int> order(names.size()); for (size_t i = 0; i < order.size(); i++) order[i] = (int)i;
    std::sort(order.begin(), order.end(), [&](int a, int b) { return names[a].size() > names[b].size(); });  // 孫悟空 before 悟空
    const auto find = [&](const U& text, bool titled) {
        U s = small(text); std::vector<Found> f; if (!titled) for (auto& w : works) for (size_t i = 0; (i = s.find(w, i)) != s.npos;) s.replace(i, w.size(), U(w.size(), kHidden));
        for (size_t n = 0; n < who.fuller.size(); n++) if (const U x = small(wide(who.fuller[n])); !x.empty()) for (size_t i = 0; (i = find_name(s, x, i)) != s.npos;) { f.push_back({i, x.size(), (int)n}); s.replace(i, x.size(), U(x.size(), kHidden)); }
        for (int n : order) for (size_t i = 0; (i = find_name(s, names[n], i)) != s.npos;) { f.push_back({i, names[n].size(), n}); s.replace(i, names[n].size(), U(names[n].size(), kHidden)); }
        std::sort(f.begin(), f.end(), [](auto& a, auto& b) { return a.at < b.at; }); return f;
    };
    const auto people = [](const std::vector<Found>& f) { std::vector<int> p; for (auto& x : f) if (std::find(p.begin(), p.end(), x.who) == p.end()) p.push_back(x.who); return p; };
    // The words of a text without the names in it, and without what joined them.
    const auto others = [&](const U& text, const std::vector<Found>& f) {
        U s = text, r, w; for (auto& x : f) for (size_t i = 0; i < x.size; i++) s[x.at + i] = '\n';
        for (char32_t c : s + U"\n") {
            if (kind(c) != BLANK && (kind(c) != OTHER || one_of(c, kWithin))) { w += c; continue; }
            const auto joint = [](char32_t c) { return one_of(c, U"のとやをがはにでも&"); }; while (!w.empty() && joint(w[0])) w.erase(0, 1); while (w.size() > 1 && joint(w.back()) && kind(w[w.size() - 2]) != HIRA) w.pop_back();
            for (const char32_t* v : {U"について", U"に関", U"を調", U"を確", U"を検索", U"を知", U"を集", U"を探", U"を教", U"を見", U"をまと"}) if (const size_t i = w.find(v); i != w.npos) w.resize(i);
            if (!is(small(w), {U"and", U"or", U"vs", U"with"}) && std::any_of(w.begin(), w.end(), [](char32_t c) { return kind(c) == KATA || kind(c) == KANJI || kind(c) == LATIN; })) r += (r.empty() ? U"" : U" ") + w;
            w.clear();
        }
        return r;
    };
    const auto in_goal = find(g, false); const U aim = others(g, in_goal), low = small(aim); std::vector<size_t> unsure; std::vector<std::pair<U, std::vector<Found>>> mixed{{g, in_goal}};
    const auto give = [&](int n, const U& line, const std::vector<Found>& f) {
        // A line that has nothing in common with the goal lacks the work, or what is asked.
        const U mine = small(others(line, f)); bool shares = aim.empty(); U w; for (char32_t c : mine + U" ") if (kind(c) == KATA || kind(c) == KANJI || kind(c) == LATIN) w += c; else { shares = shares || (w.size() > 1 && low.find(w) != low.npos); w.clear(); }
        r.of[n].push_back(narrow(shares ? line : once(aim + U" " + line))); r.any = true;
    };
    for (size_t i = 0; i < l.size(); i++) { auto f = find(l[i], false); const auto p = people(f); if (p.size() == 1) give(p[0], l[i], f); else if (p.empty()) unsure.push_back(i); else mixed.push_back({l[i], std::move(f)}); }
    const auto meant = people(in_goal);
    for (size_t i : unsure) {
        if (meant.size() == 1) { auto& his = r.of[meant[0]]; if (his.empty()) his.push_back(goal); his.push_back(narrow(l[i])); r.any = true; continue; }  // the goal says about whom
        const auto f = find(l[i], true); if (const auto p = people(f); p.size() == 1 && r.of[p[0]].empty()) give(p[0], l[i], f); else r.rest.push_back(narrow(l[i]));  // the only name is in a title
    }
    for (size_t n = 0; n < names.size(); n++) if (r.of[n].empty()) for (auto& [text, f] : mixed) if (auto x = std::find_if(f.begin(), f.end(), [&](const Found& x) { return x.who == (int)n; }); x != f.end()) {
        const U words = once(others(text, f)); r.of[n].push_back(narrow(text.substr(x->at, x->size) + (words.empty() ? U() : U" " + words))); r.any = r.made[n] = true; break;
    }
    return r;
}

bool about_someone(const std::string& question) {
    if (!valid_utf8(question)) return false;
    const U q = small(wide(question)); for (size_t i = 0; (i = q.find(U"キャラ", i)) != q.npos; i += 3) if (!at(q, i, {U"キャラメル", U"キャラバン", U"キャラウェイ"})) return true;
    return has(q, {U"性格", U"口調", U"一人称", U"登場人物", U"人物像", U"プロフィール", U"経歴", U"生い立ち", U"personality", U"biography", U"backstory", U"fictional character"}) || !someone(question).empty();
}
std::string someone(const std::string& question) {
    if (!valid_utf8(question)) return "";
    const U q = wide(question); size_t e = q.npos;
    for (const U w : {U"の性格", U"の口調", U"の一人称", U"の人物像", U"のプロフィール", U"の経歴", U"の生い立ち", U"の設定", U"は誰", U"って誰", U"とは誰", U"はだれ", U"ってだれ", U"は何者", U"って何者", U"はどんな人", U"ってどんな人", U"はどういう人", U"ってどういう人"}) e = std::min(e, q.find(w));
    if (e == q.npos) return "";
    size_t b = e; while (b && ((kind(q[b - 1]) != OTHER && q[b - 1] != '\n') || q[b - 1] == U'・') && kind(q[b - 1]) != BLANK) b--;
    U n = q.substr(b, e - b); const auto ends = [&](const U& w) { return n.size() > w.size() && n.compare(n.size() - w.size(), w.size(), w) == 0; };
    for (const U w : {U"の公式", U"の最新", U"の詳細", U"の詳しい", U"の正確"}) if (ends(w)) n.resize(n.size() - w.size());
    for (size_t i = n.size(); i-- > 1;) if (n[i] == U'の' && kind(n[i - 1]) != HIRA && n.size() - i > 2) { n = n.substr(i + 1); break; }  // 鬼滅の刃の胡蝶しのぶ
    if ((ends(U"たの") || ends(U"だの") || ends(U"るの")) && (has(n, {U"を", U"が", U"に", U"で"}) || ends(U"したの") || ends(U"てるの") || ends(U"ているの"))) return "";  // 「…」を書いたのは誰: that is what is asked, no name
    for (const U w : {U"さん", U"ちゃん", U"くん", U"君", U"様", U"氏", U"先生", U"選手"}) if (ends(w)) { n.resize(n.size() - w.size()); break; }
    for (const U w : {U"人", U"者", U"これ", U"それ", U"あれ", U"私", U"俺", U"僕", U"領", U"相", U"長", U"王", U"監督", U"優", U"声優", U"主人公", U"犯人", U"キャラ", U"キャラクター", U"リーダー", U"メンバー", U"事", U"帝", U"役", U"妻", U"夫", U"父", U"母", U"家", U"手", U"位", U"代"}) if (n == w || ends(w)) return "";  // what somebody is, not who
    return n.size() < 2 || std::all_of(n.begin(), n.end(), [](char32_t c) { return kind(c) == HIRA; }) ? "" : narrow(n);
}
bool speaks_of(const std::string& text, const std::string& name) {
    const auto bare = [](const std::string& s) { U r; for (char32_t c : small(wide(s))) if (const Kind k = kind(c); k != BLANK && k != OTHER && c != U'・' && c != U'＝') r += c; return r; };
    const U t = bare(text), n = bare(name); if (n.size() < 3) return t.find(n) != t.npos;
    size_t there = 0; for (size_t i = 0; i + 1 < n.size(); i++) there += t.find(n.substr(i, 2)) != t.npos; return 2 * there >= n.size() - 1;
}
bool wants_search(const std::string& question) {
    if (!valid_utf8(question)) return false;
    const U q = small(wide(question)); if (has(q, {U"関数", U"プログラム", U"スクリプト", U"アルゴリズム", U"添付", U"この文章", U"この文を", U"この文の", U"```", U" code", U"function", U" file", U" script", U"algorithm", U"this text"})) return false;
    for (const U w : {U"コード", U"バグ", U"ファイル"}) for (size_t i = 0; (i = q.find(w, i)) != q.npos; i += w.size()) if ((!i || kind(q[i - 1]) != KATA) && (i + w.size() == q.size() || kind(q[i + w.size()]) != KATA)) return false;  // not コードギアス
    for (const U w : {U"調べて", U"検索して", U"調査して", U"リサーチして", U"ググって", U"ネットで探して"}) for (size_t i = 0; (i = q.find(w, i)) != q.npos;) {
        i += w.size(); if (!at(q, i, {U"いる", U"いま", U"いた", U"いて", U"いな", U"も", U"みた", U"みま", U"ある", U"あり", U"あっ", U"ない", U"な"}) || at(q, i, {U"もら"})) return true;  // told to him, not told of: 調べている, 調べても, 調べてみた
    }
    if (has(q, {U"調べた上で", U"調べたうえで", U"調べたあと", U"調べた後", U"検索した上で", U"検索したうえで", U"調べなさい", U"調べろ", U"検索しろ", U"調べ、", U"調べ上げ", U"調べといて", U"調べ直"})) return true;
    for (const U w : {U"look up", U"look it up", U"look them up", U"look this up", U"look that up", U"search for", U"search the web", U"search online", U"search the internet", U"google it", U"google for", U"google the", U"find out", U"do some research", U"do research", U"research the"})
        if (const size_t i = q.find(w); i != q.npos && !ends(q.substr(0, i), {U"n't ", U"n’t ", U"not ", U"without ", U"never ", U"how to ", U"did i ", U"do i ", U"the ", U"in ", U"a "})) return true;
    return false;
}

bool heads_story(const std::string& line) {
    const bool heading = line.starts_with("#") || line.starts_with("【") || (line.starts_with("**") && line.ends_with("**")); const auto has = [&](std::initializer_list<const char*> l) { return std::any_of(l.begin(), l.end(), [&](const char* w) { return line.find(w) != line.npos; }); };
    return heading && has({"場面", "物語", "本編", "本文", "シーン", "ストーリー", "小説", "Scene", "scene", "Story", "story"}) && !has({"設定", "まとめ", "人物", "キャラ", "Character", "character", "Setting", "setting"});
}
std::vector<std::string> wishes_in(const std::string& s) {
    if (s.size() <= 1200) return {s};
    std::vector<std::string> r; const auto lines = [&](size_t a, size_t e) { for (size_t n; a < e; a = n + 1) { n = std::min(s.find('\n', a), e); if (n > a) r.push_back(s.substr(a, n - a)); } };
    size_t a = 300, b = s.size() - 600; while (a && (s[a] & 0xC0) == 0x80) a--; while (b < s.size() && (s[b] & 0xC0) == 0x80) b++; lines(0, a); lines(b, s.size()); return r;
}
bool tale(const std::string& s) {
    // 話 behind kana stands for itself: 短い話, 灯台守の話, but not 電話 or 会話.
    static const std::regex asks("((短編|掌編|昔話|童話|怪談|寓話)(?!映画|集)|\xE3[\x81-\x83][\x80-\xBF]話を)(?:(?!。)[^\n]){0,60}(書い|書こ|書け|作っ|作ろ|作れ|考えて)");
    static const std::regex real("(この|その|あの|上の|前の|次の|今の)話|ノート|メモ|日記|議事録|会議|打ち合わせ|電話|昨日|今日|今朝|さっき|先ほど|先週|先月|先日|さんの話|(私|僕|俺|自分|うち)の|残し|まとめ|要約");
    const auto l = wishes_in(s); return std::any_of(l.begin(), l.end(), [&](auto& q) { return std::regex_search(q, asks) && !std::regex_search(q, real); });
}
bool makes_up(std::string s) {
    for (char& c : s) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    for (const char* w : {"物語", "小説", "ストーリー", "創作", "脚本", "台本", "シナリオ", "セリフ", "台詞", "歌詞", "短歌", "俳句", "詩を", "お話を", "なりきって", "二次創作", "story", "novel", "poem", "lyrics", "fiction", "screenplay", "role-play", "roleplay"}) if (s.find(w) != std::string::npos) return true;
    return tale(s);
}

// A talk about a story stays one until a text of another kind is asked for: "it makes no sense" names no story, but wants it written anew.
Back goes_back(const std::string& question) {
    static const std::regex one("^(やっぱり|やはり|では|じゃあ|、|\\s)*(一つ|ひとつ|一個|１つ|1つ)?(前|さっき|先ほど|最初|元|没にした)(の)?(版|バージョン|物語|話|文章|小説|もの|ほう|方)?(に|へ|を|が|の(ほう|方)が)?(戻|もど|復元|見せ|出し|もう(一度|一回)|いい|良い|よかった|良かった)(し|して|せ|す|そう|いて)?(て|ください|下さい|くれ|くれる|ほしい|欲しい|お願い|します|です|ね|よ|。|！|!|\\s)*$|"
        "^(please |ok,? |now )*(go back to|restore|bring back|return to|give me( back)?|show me) (the |my )?(previous|earlier|old|first|original|last) (version|one|draft|story)( again)?( please)?[.!\\s]*$", std::regex::icase), first("最初|\\b(first|original)\\b", std::regex::icase);
    return question.size() > 200 || !std::regex_match(question, one) ? Back::NO : std::regex_search(question, first) ? Back::FIRST : Back::ONE;
}
bool names_story(const std::string& q) {
    // Of 「宮沢賢治の短い童話。」 nobody knows whether it is wanted or spoken of: something of the story has to be laid down, too.
    static const std::regex named("^\\s*((?:(?!。|？|\\?|！|!)[^\\n]){3,180}?)(ごく|とても|少し)?((短い|短めの|短編の|長い|長めの)(物語|小説|童話|怪談|恋愛小説|推理小説|ファンタジー)|(短い|短めの)(お)?話|(物語|小説|お話|話|童話|怪談|短編|掌編)(、|を|で)?(約|だいたい)?(?:[0-9]|０|１|２|３|４|５|６|７|８|９|百|千|万)+(文)?字(くらい|ぐらい|程度|ほど|以内|前後)?(で)?)(、|で)?(です|お願い(します|いたします)?|頼む|よろしく)?(。|、|！|!|\\s*$|\\s*\\n)"),
        another("^\\s*(この|その|あの|これ|それ|さっき|前の|先ほど|上の|次の|以下の)|感想|要約|あらすじ|書評|意味|作者|著者|作家|おすすめ|お勧め|人気の|有名|読(み|ん|め|む)|書い(た|てい|てあ)|書かれ|連載|られる(短|長)|ような(短|長)|見(た|つけ)|探し|好き|嫌い|覚え|思い出|昨日|今日|今朝|昨夜|先日|先週|聞(い|か|く)|載|出てくる|スピーチ|会議|朝礼|授業|話のネタ|使える|『|について|とは|という|翻訳|英訳"),
        acts("(る|い|く|う|つ|む|ぶ|ぐ|す)(、)?$"), who("((を|が|に|で)(?:(?!。|、|の)[^\\n]){0,45}(る|た|く|う|つ|む|ぶ|ぐ|す|い)|ない)(?!短|長)([\xE4-\xE9]|\xE3\x82[\xA1-\xBF]|\xE3\x83)"), two("(と|や)[^\\n]+の(、)?$"), set("主人公|舞台|語り手"), kept("(終わり|結末|最後|感じ|雰囲気|調子|舞台)(?:(?!。)[^\\n]){0,24}にして|(?:(?!。)[^\\n])*(ノート|メモ|ファイル|obsidian)(?:(?!。)[^\\n])*(保存|書|残|入れ)(?:(?!。)[^\\n])*", std::regex::icase),
        about("？|\\?|(です|ます|でしょう|ません)か|かな(。|$|\\n)|感想|要約|あらすじ|書評|の意味|作者|著者|出典|教えて|おすすめ|お勧め|どう思|どうだ|添削|翻訳|英訳|英語に|一覧|たい(です)?(。|\\s)*$|(し|っ|い|げ|べ|け|え|せ|め|見)て(ください|ほしい|くれ)?(。|\\s)*$|(面白|おもしろ|つまらな|良|よ|怖)かった|これ(は|って)|この(物語|小説|話|作品)(を|は|の|って)|(タイトル|題名)(が|は|を)|思い出せ|(続き|結末|展開|文章|評判|人気)が|発売|原作|映画(化|に)な|作った(人|のは)|飽き|授業");
    std::smatch m; if (q.size() > 3000 || !std::regex_search(q, m, named) || std::regex_search(m.str(), another)) return false;
    const std::string head = m[1]; std::string rest = m.suffix(); for (size_t a; (a = rest.find("「")) != rest.npos;) { const size_t b = rest.find("」", a); rest.erase(a, b == rest.npos ? b : b + 3 - a); }  // what they say in it asks nothing
    if (std::regex_search(rest = std::regex_replace(rest, kept, ""), about)) return false;
    return (head.size() >= 21 && (std::regex_search(head, acts) || std::regex_search(head, who))) || std::regex_search(head, two) || std::regex_search(head, set) || rest.size() >= 21;
}
StoryTalk story_talk(const std::vector<std::string>& before, const std::string& question, const std::vector<std::string>& titles) {
    static const std::regex other("(メール|報告書|レポート|議事録|履歴書|志望動機|作文|論文|プログラム|スクリプト|コード|関数|記事|翻訳|e-?mail|report|essay|program|script|code|function)(?:(?!。)[^\n]){0,30}(書|作|直|write|fix)|(write|fix)[^\n.]{0,30}\\b(e-?mail|report|essay|program|script|code|function)\\b", std::regex::icase);
    static const std::regex anew("((書|描)き|作り|やり|練り|考え)直|(直|修正し|変更し|改稿し|改善し)(て|ろ|なさい|てくれ)|直せ|直し(て|ろ)|書き換え(て|ろ)|(変え|改め)(て|ろ)|最初から(書|頼|お願|やれ)|もう(一度|一回|いちど)(書|作)|rewrite|re-write|start over|write it again|(fix|redo|revise|correct) (it|this|that|the (story|text|scene))", std::regex::icase);
    static const std::regex blame("支離滅裂|(め|む)ちゃくちゃ|めちゃめちゃ|(滅|目)茶苦茶|意味不明|(^|。|、|！|!|\\s|文章の|話の|文の|全然|全く|まったく|もう)意味が(全然|全く|まったく)?(分|わ)か(らない|らん|りません)|話になら(ない|ん)|(つじつま|辻褄)が合|破綻し|矛盾(し|だらけ|が(多|あ))|(文章|日本語|設定|口調|話し方|性格|展開|流れ|内容|呼び方|一人称|セリフ|台詞|キャラ|筋|立場|人物|(^|。|、|！|この|その|まだ|お|全体の)話)(が|は|も)?(全然|全く|まったく|色々|いろいろ|完全に)?(おかし|変だ|変す|違う|違い|ちが|ひど|酷|不自然|崩壊|崩れ|ばらばら|バラバラ)|(設定|口調|一人称|性格|キャラ)(を|が)(全然|全く)?間違|筋が(通(ら|って(い)?な)|見えな)|(さっき|前|元)と(ほとんど|ほぼ|全く|まったく)?(同じ|変わ(ら|って(い)?な))|(何も|全然|全く|ほとんど)(変わ|直)って(い)?な|(makes?|making) no sense|nonsense|incoherent|out of character", std::regex::icase);
    static const std::regex kept("ノート|メモ|obsidian|フォルダ|ファイル|vault|\\bnotes?\\b", std::regex::icase), only("^[^\n]{0,60}(？|\\?|ですか|ますか|かな)[。\\s]*$");
    // "Write a story and put it into a note" is an order for a story, "write what this story is about into a note" is not.
    static const std::regex tells("(物語|小説|話|ストーリー|童話|怪談|脚本|台本|詩|俳句|短歌|歌詞|続き|story|novel|poem)(を|も|が読みたい)?((約|だいたい)?(?:[0-9]|０|１|２|３|４|５|６|７|８|９|百|千|万)(?:(?!。|、)[^\n]){3,30}(で|に))?(?:(?!。|、)[^\n]){0,12}(書|作|考え|聞かせ|直)|(write|tell|make)[^\n.]{0,40}(story|novel|poem)", std::regex::icase), there("(この|その|今の|いまの|さっきの|上の|先ほどの)(物語|小説|話|ストーリー|童話|怪談|脚本|台本|詩|俳句|短歌|歌詞|続き)を|(this|that|the) (story|novel|poem)", std::regex::icase);
    const auto any = [](const std::string& s, const std::regex& r) { const auto l = wishes_in(s); return std::any_of(l.begin(), l.end(), [&](auto& x) { return std::regex_search(x, r); }); };
    const auto asks = [](const std::string& s) { const auto l = wishes_in(s); return std::any_of(l.begin(), l.end(), [](auto& x) { return asks_for_text(x); }); };
    static const std::regex again("(前|さっき|元|最初|一つ前|ひとつ前|先ほど|没にした)の(版|バージョン)|(版|物語|話|文章|バージョン)(に|へ)戻し|(previous|earlier|old|first|last) (version|one|draft)|go back", std::regex::icase);
    // A part or a small thing is named: the rest is liked. Only "from the beginning" is stronger.
    static const std::regex part("名前|氏名|誤字|脱字|漢字|タイトル|題名|題を|見出し|結末|ラスト|終わり(方|を|が)|最後(の|を|が|は|だけ)|(ハッピー|バッド)エンド|冒頭|書き出し|出だし|最初の(場面|一文|文|段落|行|シーン)|(?:[0-9]|０|１|２|３|４|５|６|７|８|９|一|二|三|四|五|六|七|八|九|十)+(行|つ|番|段落|文|章|場面|幕)目|段落|だけ|(」|』)を|長く|短く|長め|短め|増や|減ら|縮め|伸ばし|削|英語|中国語|韓国語|敬体|常体|です・ます|ですます|だ・である|である調|ひらがな|読みやす|句読点|改行|title|ending|typo|name|longer|shorter|only|last scene|first scene|more|less", std::regex::icase),
        alone("だけ|そこ(だけ)?(を|は)?(直|変え|書き直)|の(部分|ところ|所|箇所)(を|は)(直|変え|書き直)|\\bonly\\b", std::regex::icase), length("長く|短く|長め|短め|縮め|英語|中国語|韓国語|敬体|常体|です・ます|ですます|だ・である|である調|ひらがな|longer|shorter|english", std::regex::icase),  // these are changed though something is blamed, or though it is "written again"
        whole("((最初|頭|はじめ|初め|一|ゼロ|0|０)(の(場面|シーン|章|幕|話|一文|文|行|段落))?|冒頭|書き出し|出だし|(第)?(一|1|１)(場面|章|幕|話))から(全部|全て|すべて|もう一度|もう一回|、)*(書|作|描|やり|練り|考え|頼|お願|やれ)|(全部|全て|すべて|全|どの)(の)?(場面|シーン|章)(を|も)|もう(一度|一回|いちど)(書|作)|from scratch|start over", std::regex::icase), slight("(直|修正し|変更し|変え|改め|書き換え)|(fix|correct|revise)", std::regex::icase), object("を"),
        all("(設定|口調|話し方|話|物語|小説|ストーリー|文章|全体|全部|これ|それ|内容|展開|流れ|筋|性格|キャラ|日本語|立場)(を|も|と)|(it|this|that|story|text)"),
        small("(直|変え|変更し|修正し|増やし|減らし|足し|加え|削っ|削除し|消し|入れ|外し|縮め|伸ばし|付け|つけ|くし|にし|めにし)(て|ろ|なさい)|直し(て|ろ)|直せ|make it|change|fix|shorten|lengthen|translate|add|remove", std::regex::icase),
        about("(^|の|、)(感想|要約|解説|書評|レビュー|評価|分析|紹介文|あらすじ|粗筋)(を|も)(?:(?!。|、)[^\\n]){0,24}(書|作|教|まとめ|聞かせ)");
    // The title, the ending, one scene is what is to be written again, not the story around it. With several bytes to a letter "き?" takes away only the last of them.
    static const std::regex piece("(タイトル|題名|題|見出し|名前|氏名|結末|ラスト(シーン)?|終わり(方)?|オチ|前半|後半|序盤|中盤|終盤|途中|クライマックス|(冒頭|書き出し|出だし|最後|最初|はじめ|初め)(の(場面|シーン|章|幕|話|一文|文|段落|行|部分|ところ|所))?|第(?:[0-9]|０|１|２|３|４|５|６|７|８|９|一|二|三|四|五|六|七|八|九|十)+(場面|章|幕|話)|(?:[0-9]|０|１|２|３|４|５|６|７|８|９|一|二|三|四|五|六|七|八|九|十)+(行|つ|番|段落|文|章|場面|幕|話)目(の(場面|シーン|章|幕|話|一文|文|段落|行|部分|ところ|所))?|(この|その|あの|の|る|た|う|く|す|つ|む|ぶ|ぐ|ぬ|い|な)(場面|シーン|章|段落|部分|ところ|所))(まで|だけ)?(を|も|は|から)(?:(?!。|、|を|て|で)[^\n]){0,45}(書|描|作り|やり|練り|考え)(き)?直"),
        lines("(口調|話し方|しゃべり方|喋り方|一人称|呼び方|語尾|台詞|セリフ|せりふ)(だけ)?(を|も)(?:(?!。|、|を|て|で)[^\n]){0,45}(書|作り|やり|練り|考え)(き)?直"), rewrite("(書|描|作り|やり|練り|考え)(き)?直|rewrite");
    // Something beside the story is to be written again or changed: a list, a diary, who is in it.
    static const std::regex beside("(リスト|一覧|日記|日誌|予定|予定表|計画表|献立|レシピ|メール|あらすじ|粗筋|人物|人物表|人たち)(」|』)?(を|も)(もう一度|もう一回|最初から|はじめから|初めから|全部|すべて|きれいに|短く|詳しく|、)*((書き|作り|まとめ|やり)?直|書き換え|変え)|(リスト|一覧|予定表|計画表|献立|レシピ|日記|日誌)(」|』)?の(?:(?!。|、)[^\n]){1,40}(変え|直|書き換え|消|足|加え)|の予定を(?:(?!。|、)[^\n]){1,40}(変え|直|書き換え)|(リスト|一覧|予定表|計画表|献立|レシピ|日記|日誌)(」|』)?に(?:(?!。|、)[^\n]){1,40}(書き(足|加え)|足し|加え)"),
        inside("(場面|シーン|章|段落|物語|小説|話)(に|を)|人物(を|も)(全部|すべて|もう一度)?変え");
    // A list, a diary, the sheet of the characters: written again or added to, it is not the story that is.
    static const std::regex aside("(日記|日誌|リスト|一覧|献立|レシピ|家計簿|スケジュール|予定(表)?|計画(表)?|年表|あらすじ|粗筋|(人物|キャラ(クター)?)(表|紹介|一覧|の(紹介|設定|まとめ))?)(」|』)?((の(最後|終わり|先頭|頭|最初|下|上|中))?(に|へ)(?:(?!。)[^\n]){0,60}書(き)?(足|加|込|入|い)|(の(最後|終わり|最初|先頭)の(行|一行|項目))?(を|も)(?:(?!。|、|を|て|で)[^\n]){0,16}((書き|作り|やり|練り|考え|まとめ)直|書き換え|書い(て|と)|作っ(て|と)|消し(て|と)|rewrite))");
    static const std::regex further("(続き|場面|シーン|章|後日談|エピローグ)(を|も)(?:(?!。|、)[^\n]){0,12}(書(い|け|こ)|作(っ|れ))|(続け|go on|continue)", std::regex::icase);  // something new is to be written, whatever is changed on the way
    // Told to go on and to change something at once, it writes the last scene again with the change in it. Told only to go on it needs no word about that, and writes worse with one.
    static const std::regex onward("続き|続け|つづき|(場面|シーン|章|後日談|エピローグ)(を|も)|go on|continue", std::regex::icase), manner_of("(中心|メイン|一緒|大事|大切|参考|もと|元|基|テーマ|感じ|ふう|風|口調|視点|弁|語|文体|結末|終わり|エンド|最後|ラスト)に(する|して)|(最後|結末|ラスト|終わり)(は|を)"),
        lays_down("(は|を|が)(?:(?!。|、)[^\n]){1,30}(に|と)(する|して|変え|変更|改め|しよう|した)|(名前|年齢|設定|職業|歳|才)(は|を)|実は|(という|って)(設定|こと)(に|で)|(これ|この設定|それ)を(入れ|加え|踏まえ|使)|(change|make|call|rename)\\b", std::regex::icase);
    static const std::regex next("^(続き|つづき)(。|、|を|で|は|$)|(続き|場面|シーン|章|後日談|エピローグ)(を|も)(?:(?!。|、)[^\n]){0,12}(書(い|け|こ)|作(っ|れ))");  // also after a question about the story
    static const std::regex speech("口調|話し方|しゃべり方|喋り方|一人称|二人称|呼び方|語尾|台詞|セリフ|way .{0,20}(speak|talk)", std::regex::icase),
        besides("支離滅裂|ちゃくちゃ|茶苦茶|意味|つじつま|辻褄|矛盾|破綻|設定|展開|筋|内容|文章|日本語|立場|性格|場面|流れ|物語|小説|ストーリー|話(が|も|は|の)|同じ|名前|調べ|nonsense|incoherent|sense|plot|scene");  // something else is blamed, too
    // 書き直してもらえる？ orders it, though it is put as a question. もう一回 alone means the story if that was the last thing, and 書き直す前に says that it is not yet to be done.
    static const std::regex pleads("(直し|直して|変えて|書いて|やって|作って|して)(もら(え|い)|くれ(る|ない|ませ)|くださ|ほし|欲し|いただ|頂)|(お願い|頼め|頼ん)(でき|し|ます|る|で)", std::regex::icase), wonders("思う|(た|る)(ほう|方)が|べき|必要|なぜ|どうして|どう(やって|すれば)"),
        once_more("^(じゃあ|では|じゃ|やっぱり|すみません(が)?|ごめん)?(、|。)?もう(一度|一回|いちど)(、|。|！|!|お願|頼|やって|やり|$)|(^|、|。|だめ|ダメ|駄目|だ)(最初|はじめ|初め|頭)から(、|。|！|!|お願|頼|で(お願|頼)|やって|$)"),
        another("(違う|別の|ほかの|他の|新しい)(話|物語|ストーリー|展開|内容|バージョン|版|もの)(に|で)(して|変えて|お願|頼|書|$)"), hopeless("(全然|全く|まったく|これじゃ|これでは|ぜんぶ|全部|もう)(ダメ|だめ|駄目)($|。|！|!|だ|です|すぎ|過ぎ)"), not_yet("(直|作|書|変え)(す|る|く|し)(前に|なら|としたら|とすれば|場合)");
    StoryTalk r; bool on = false, wrote = false, last = false; const size_t n = before.size();
    for (size_t i = 0; i <= n; i++) {
        const std::string& q = i < n ? before[i] : question; r = {}; const bool only_named = !i && names_story(q), told = only_named || any(q, tells), named = only_named || makes_up(q) || (on && any(q, next) && any(q, kept) && !any(q, only)), titled = std::any_of(titles.begin(), titles.end(), [&](const std::string& t) { return q.find("「" + t + "」を") != q.npos || q.find("「" + t + "」の") != q.npos || q.find("「" + t + "」に") != q.npos; });
        r.aside = on && ((!told && any(q, aside)) || ((titled || any(q, beside)) && !any(q, inside))); const bool of_notes = r.aside || (any(q, kept) && (!named || !told || any(q, there))) || any(q, about) || (!told && any(q, aside)) || (any(q, beside) && !any(q, inside));
        if (on && !named && any(q, other)) on = false;
        const bool was = on;
        const bool asked = any(q, only) && !(any(q, pleads) && !any(q, wonders)), later = any(q, not_yet) && !any(q, whole), talks = later || (asked && any(q, rewrite));  // a question, not an order in the form of one
        r.blames = on && !of_notes && !later && (any(q, blame) || any(q, hopeless)) && !asked; r.anew = r.blames || (on && !of_notes && !later && !asked && (any(q, anew) || any(q, another) || (any(q, pleads) && any(q, rewrite)) || (last && any(q, once_more))));
        const bool rewrites = any(q, rewrite), some = !any(q, whole) && (any(q, alone) || any(q, piece) || (!r.blames && (!rewrites || any(q, length)) && (any(q, part) || (any(q, slight) && any(q, object) && !any(q, all)))));
        if (any(q, further) && !r.blames && !rewrites && !any(q, whole)) r.anew = false;
        r.amends = on && !of_notes && !(named && !any(q, there)) && some && !asked && !later && !any(q, further) && (r.anew || any(q, small)); if (r.amends) r.anew = r.blames = false;
        r.manner = (r.anew || r.amends) && (!rewrites || any(q, lines)) && !any(q, whole) && any(q, speech) && !any(q, besides) && (kLinesAlone || q.find("もっと") == q.npos); if (r.manner) r.amends = true, r.anew = r.blames = false;
        const bool goes_on = q.size() < 60 && !named && !r.anew && asks(q);  // "go on" is with what was done last
        r.invents = named || r.anew || (i && makes_up(before[i - 1])) || (i > 1 && makes_up(before[i - 2])); r.writes = r.anew || r.amends || (only_named && !of_notes) || (asks(q) && !of_notes && !(was && talks) && (goes_on && on ? wrote || !(i && any(before[i - 1], kept)) : r.invents || (on && wrote))); if (was && !r.writes && !of_notes && !any(q, only) && !any(q, other) && !(i && any(before[i - 1], kept)) && any(q, next)) r.writes = true; r.invents = r.invents || r.writes;
        on = on || (named && r.writes) || (named && gathers(q)); if (r.writes || !goes_on) wrote = r.writes;
        r.further = was && r.writes && !r.anew && !r.amends && !(named && !any(q, further)) && any(q, onward) && any(q, lays_down) && !any(q, manner_of);
        r.on = on; r.back = on && !r.anew && any(q, again); last = r.writes;
    }
    return r;
}
static std::vector<std::pair<size_t, size_t>> speech_in(const std::string& s) {  // from the mark that opens to behind the one that closes
    std::vector<std::pair<size_t, size_t>> l; int deep = 0; size_t from = 0;
    for (size_t i = 0; i + 3 <= s.size(); i++) if (!s.compare(i, 3, "「")) { if (!deep++) from = i; } else if (deep && !s.compare(i, 3, "」")) { if (!--deep) l.push_back({from, i + 3}); } else if (deep && !s.compare(i, 2, "\n\n")) deep = 0;
    return l;
}
std::vector<std::string> spoken(const std::string& story) { std::vector<std::string> l; for (auto [a, b] : speech_in(story)) l.push_back(story.substr(a, b - a)); return l; }
std::string to_respeak(const std::string& story) {
    std::string r; size_t from = 0; int n = 0;
    for (auto [a, b] : speech_in(story)) {
        std::string t = story.substr(from, a - from), before; std::istringstream in(t); for (std::string x; std::getline(in, x);) if (x.find_first_not_of(" \t\r") != x.npos) before = x;
        if (before.size() > 150) { size_t i = before.size() - 150; while (i < before.size() && ((unsigned char)before[i] & 0xC0) == 0x80) i++; before = "…" + before.substr(i); }
        std::string line = story.substr(a, b - a); std::replace(line.begin(), line.end(), '\n', ' ');
        r += std::to_string(++n) + ". " + (before.empty() ? "" : "(" + before + ") ") + line + "\n"; from = b;
    }
    return r;
}
static constexpr std::array kSpeaks{"一人称", "口調", "話し方", "話す", "speaks", "Speaks"};
bool lays_people(const std::string& s) {
    size_t n = 0; std::istringstream in(s); for (std::string x; std::getline(in, x);) n += std::any_of(kSpeaks.begin(), kSpeaks.end(), [&](const char* w) { return x.find(w) != x.npos; }); return n >= 2;
}
std::string teller_of(const std::string& s) {
    static const std::regex w("一人称(の)?「((?:(?!」)[^\n]){3,12})」(で|視点|の語り|が語)|「((?:(?!」)[^\n]){3,12})」(の一人称|の語り|の視点|が語る|視点)"); std::smatch m; return std::regex_search(s, m, w) ? m[2].matched ? m[2] : m[4] : std::string();
}
std::string secrets_of(const std::string& s, size_t most) {
    static const std::regex w("(しか|誰も|だれも|まだ|ことを|ことは|人は|ない人は)[^。\n]{0,24}知らない|知っている(のは|人は)|(秘密|隠し事|隠していること)(:|：|は)|(内緒|秘密)に(し|する)|人には(決して)?言わない|only .{0,40} knows?|secret:", std::regex::icase);
    std::string r; std::istringstream in(s); for (std::string x; std::getline(in, x);) if (std::regex_search(x, w)) { x.erase(0, std::min(x.size(), x.find_first_not_of(" -*#\t"))); if (letters_in(x) >= 10 && r.size() + x.size() < most) r += (r.empty() ? "" : " ") + x; } return r;
}
size_t comes_back(const std::string& s, size_t from) {
    std::vector<std::string> l; size_t n = 0;
    for (size_t i = 0; i < s.size();) { size_t e = s.find('\n', i); if (e == s.npos) e = s.size(); size_t a = i; while (a < e && (s[a] == ' ' || s.compare(a, 3, "　") == 0)) a += s[a] == ' ' ? 1 : 3; if (e - a >= 36) { const std::string b = s.substr(a, 36); n = std::count(l.begin(), l.end(), b); if (n >= 2 && i >= from) return i; l.push_back(b); } i = e + 1; }
    return s.npos;
}
bool outlined(const std::string& s) { static const std::regex w("(あらすじ|粗筋|筋書き|プロット|(話|物語|一日|場面|全体)の(運び|流れ|順)|(^|\n)[ #*]*(■|●|◆|【|＜|《)?(流れ|筋|展開|構成)(】|＞|》|:|：|\n)|場面は[^。\n]{0,60}の順|[Pp]lot|[Oo]utline)"); return s.size() > 900 && std::regex_search(s, w); }
size_t remark(const std::string& s) {
    const size_t e = s.find_last_not_of(" \n"); if (e == s.npos) return e; const size_t at = s.rfind('\n', e) + 1;
    static const std::regex w("[ *（(—―-]*((この|本)(物語|話|作品|場面)(は|の(本文|続き|結末))(?:(?!「|」).){0,60}(終わ|完結|書[いか]|ここまで|設定|指示|場面)|(訂正|補足|注|※|メモ|本文)(。|：|:|\\.)|(ただ、)?(?:(?!「|」).){0,20}(直したい|書き直し(ます|ました)|修正し(ます|ました))|(以上|その後の説明|あとがき|いかが(でした|でしょう)|ご(希望|要望|指摘|指示))|(指示|設定|あらすじ)(の)?(とおり|通り)|\\[(sheet|text)\\]|This story (is|ends|has)|(I|The story) (hope|ends here|is complete)).*");
    return std::regex_match(s.substr(at, e + 1 - at), w) ? at : s.npos;
}
std::vector<std::string> last_lines(const std::string& s, size_t from) {
    std::vector<std::string> l; std::istringstream in(s.substr(std::min(from, s.size()))); for (std::string x; std::getline(in, x);) { while (x.starts_with(" ") || x.starts_with("　")) x.erase(0, x[0] == ' ' ? 1 : 3); if (!x.empty()) l.push_back(x); }
    if (l.size() > 12) l.erase(l.begin(), l.end() - 12); return l;
}
std::string without_plan(const std::string& piece, bool at_start, const std::vector<std::string>& noted, bool all, std::string& rest, std::vector<std::string>* again) {
    static const std::regex numbered("(?:[0-9]|０|１|２|３|４|５|６|７|８|９){1,2}(?:(?:\\.|．|。|\\)|）)(?![0-9]).*)?"), scene("(?:(?!「).)*(?:場面|[Ss]cene ?)(?:[0-9]|０|１|２|３|４|５|６|７|８|９).*");
    static const std::regex onward("(?:.*(?:」|』)(?:から|の)|(?:（|\\()(?:前の.*)?)(?:続き|つづき).*");
    static const std::vector<std::string> labels{"場所と時刻：", "いる人と、", "終わりに変わること：", "ここでまだ誰も言ってはいけないこと：", "品物と約束：", "この場面にかかわる決まり：", "Place and time:", "Who is there and what", "場面の数：", "全体の流れ"};
    const auto bare = [](const std::string& x) { size_t a = 0; for (;;) if (a < x.size() && std::strchr(" *#\t", x[a])) a++; else if (x.compare(a, 3, "　") == 0 || x.compare(a, 3, "／") == 0) a += 3; else return x.substr(a); };
    const auto begins = [](const std::string& x, const std::string& y) { return x.starts_with(y) || y.starts_with(x); };
    std::string out; rest.clear();
    for (size_t i = 0; i < piece.size();) {
        if (at_start && (piece.compare(i, 3, "。") == 0 || piece.compare(i, 3, "、") == 0)) { i += 3; continue; }  // after an order between two lines it sometimes ends the sentence that is over already
        const size_t n = piece.find('\n', i); const bool whole = n != piece.npos; const std::string line = piece.substr(i, whole ? n + 1 - i : piece.npos), x = bare(whole ? line.substr(0, line.size() - 1) : line);
        if (at_start && again && !again->empty() && (whole || all || !x.empty())) {  // the first of them, if it is there, is a mark that one was dropped
            const bool gone = again->front().empty(); if (x.empty()) { if (gone) { i += line.size(); continue; } }
            else if (whole || all) { if (std::find(again->begin() + gone, again->end(), x) != again->end() && (gone || x.size() >= 18)) { if (!gone) again->insert(again->begin(), ""); i += line.size(); continue; } again->clear(); }
            else if (std::any_of(again->begin() + gone, again->end(), [&](auto& l) { return l.starts_with(x); })) { rest = line; return out; }
            else again->clear();
        }
        if (at_start && !whole && !all && x.empty()) { rest = line; return out; }
        if (at_start && !x.empty()) {
            if (whole || all) {
                if ((std::regex_match(x, numbered) && x.size() > 2) || std::regex_match(x, scene) || std::regex_match(x, onward) || std::any_of(labels.begin(), labels.end(), [&](auto& l) { return x.starts_with(l); }) || std::any_of(noted.begin(), noted.end(), [&](auto& l) { const std::string y = bare(l); return y.size() >= 24 && x.starts_with(y) && x.size() <= y.size() + 6; })) { i += line.size(); continue; }
            } else if (std::regex_match(x, numbered) || begins(x, "場面") || begins(x, "Scene") || std::any_of(labels.begin(), labels.end(), [&](auto& l) { return begins(x, l); }) || std::any_of(noted.begin(), noted.end(), [&](auto& l) { return begins(x, bare(l)); })) { rest = line; return out; }
        }
        out += line; i += line.size(); at_start = whole;
    }
    return out;
}
size_t end_mark(const std::string& s) {
    const size_t e = s.find_last_not_of(" \n"); if (e == s.npos) return e; const size_t at = s.rfind('\n', e) + 1; static const std::regex w("[ *]*(（|\\(|「|—|―|～|~)*(了|終|完|終わり|おわり|おしまい|The End|THE END|End)\\.?(）|\\)|」|—|―|～|~)*[ *]*");
    return std::regex_match(s.substr(at, e + 1 - at), w) ? at : s.npos;
}
int letters_in(std::string_view s) { int n = 0; for (size_t i = 0; i < s.size(); i++) n += (s[i] & 0xC0) != 0x80 && (unsigned char)s[i] > ' ' && s.substr(i, 3) != "　"; return n; }
int letters_wanted(const std::string& s) {
    static const std::regex range("([0-9][0-9,]{2,6}) ?(字|文字|words)?(以上|から|〜|～|-|–|ー| to )(?:、)? ?([0-9][0-9,]{2,6}) ?(字|文字|words)"), one("([0-9][0-9,]{2,6}) ?(字|文字|words)");
    const auto number = [](std::string x) { std::erase(x, ','); return std::atoi(x.c_str()); }; std::smatch m;
    if (std::regex_search(s, m, range)) return (number(m[1]) + number(m[4])) / 2 * (m[5] == "words" ? 5 : 1);
    return std::regex_search(s, m, one) ? number(m[1]) * (m[2] == "words" ? 5 : 1) : 0;
}
bool same_story(const std::string& story, const std::string& text) {
    const auto lines = [](const std::string& s) { std::vector<std::string> r; std::istringstream in(s); for (std::string x; std::getline(in, x);) if (x.size() > 6) r.push_back(x); return r; };
    const auto x = lines(story), y = lines(text); const size_t both = std::count_if(y.begin(), y.end(), [&](auto& l) { return std::find(x.begin(), x.end(), l) != x.end(); }), a = spoken(story).size(), b = spoken(text).size();
    return (both >= 3 && both * 3 >= y.size()) || (a >= 3 && b >= 3 && b * 3 >= a * 2 && text.size() * 2 > story.size());
}
bool renewed(const Respoken& r) { return !r.slipped && r.changed && r.changed * 3 >= r.given; }
// How much two lines have in common, 0 to 1: pairs of characters that stand in both.
static double alike(const std::string& a, const std::string& b) {
    const auto pairs = [](const std::string& s) { std::vector<std::string> c, r; for (size_t i = 0; i < s.size();) { size_t n = 1; while (i + n < s.size() && (s[i + n] & 0xC0) == 0x80) n++; std::string x = s.substr(i, n); i += n; bool mark = x == " "; for (const char* m : {"「", "」", "、", "。", "…", "！", "？", "　", "ー"}) mark |= x == m; if (!mark) c.push_back(x); } if (c.size() == 1) r = c; for (size_t i = 1; i < c.size(); i++) r.push_back(c[i - 1] + c[i]); std::sort(r.begin(), r.end()); return r; };
    const auto x = pairs(a), y = pairs(b); std::vector<std::string> both; std::set_intersection(x.begin(), x.end(), y.begin(), y.end(), std::back_inserter(both)); return x.empty() || y.empty() ? 0 : 2.0 * both.size() / (x.size() + y.size());
}
Respoken respoken(const std::string& story, const std::string& lines, bool all) {
    const auto at = speech_in(story); std::vector<std::string> now(at.size()); std::vector<std::string> names(at.size()), old; for (auto [a, b] : at) old.push_back(story.substr(a, b - a)); Respoken z; size_t& last = z.last; std::istringstream in(all ? lines : lines.substr(0, lines.rfind('\n') + 1));
    for (std::string x; std::getline(in, x);) {
        size_t i = x.find_first_not_of(" \t*-"); size_t n = 0, digits = 0; if (i == x.npos) continue;
        for (; i < x.size() && digits < 5; digits++) if (std::isdigit((unsigned char)x[i])) n = n * 10 + (x[i++] - '0'); else if (!x.compare(i, 2, "\xEF\xBC") && i + 2 < x.size() && (unsigned char)x[i + 2] >= 0x90 && (unsigned char)x[i + 2] <= 0x99) n = n * 10 + ((unsigned char)x[i + 2] - 0x90), i += 3; else break;
        if (const size_t to = x.rfind("→「"); to != x.npos) i = std::max(i, to); const size_t a = x.find("「", i), b = x.rfind("」"); if (!digits || !n || n > at.size() || a == x.npos || b == x.npos || b <= a + 3) continue;
        std::string name = x.substr(i, a - i); if (const size_t e = name.rfind(")"); e != name.npos) name.erase(0, e + 1); std::erase_if(name, [](char c) { return std::strchr(".: \t*()", c) != nullptr; }); for (const char* m : {"．", "：", "）", "→"}) for (size_t p; (p = name.find(m)) != name.npos;) name.erase(p, 3);
        if (!name.empty()) { if (!names[n - 1].empty() && names[n - 1] != name) z.slipped = true; names[n - 1] = name; }
        const std::string line = x.substr(a, b + 3 - a), was = story.substr(at[n - 1].first, at[n - 1].second - at[n - 1].first); std::string& to = now[n - 1];
        z.given += to.empty(); if (line != was) z.changed += to.empty() || to == was, to = line; else if (to.empty()) to = line; last = std::max(last, n);
    }
    size_t own = 0, beside = 0, none = 0;
    for (size_t i = 0; i < now.size(); i++) if (!now[i].empty() && now[i] != old[i]) {
        double here = alike(now[i], old[i]), there = 0; for (size_t j = i < 3 ? 0 : i - 3; j < std::min(now.size(), i + 4); j++) if (j != i && old[j] != old[i]) there = std::max(there, alike(now[i], old[j]));
        if (there > here + 0.1) beside++; else if (here >= 0.1) own++; else none++;
    }
    if (beside > own / 4 || none > own + 1) z.slipped = true;
    if (!last) return z; std::string& r = z.text; size_t from = 0; for (size_t i = 0; i < (all ? at.size() : last); i++) { r += story.substr(from, at[i].first - from) + (now[i].empty() ? story.substr(at[i].first, at[i].second - at[i].first) : now[i]); from = at[i].second; }
    r += all ? story.substr(from) : last < at.size() ? story.substr(from, at[last].first - from) : ""; z.whole = last == at.size(); return z;
}
std::string cast_of(const std::vector<std::string>& his, const std::string& now, size_t most) {
    struct One { std::string name, all; bool speaks = false; }; std::vector<One> l; const auto cut = [](std::string s, size_t n) { if (s.size() > n) { while (n && (s[n] & 0xC0) == 0x80) n--; s.resize(n); } return s; };
    const auto bare = [](std::string s) { while (!s.empty() && std::strchr(" \t\r#*-", s[0])) s.erase(0, 1); for (const char* m : {"・", "■", "●", "◆", "【", "○", "▼", "　"}) if (s.starts_with(m)) s.erase(0, 3); while (!s.empty() && std::strchr(" \t\r*", s.back())) s.pop_back(); return s; };
    const auto has = [](const std::string& s, std::initializer_list<const char*> w) { return std::any_of(w.begin(), w.end(), [&](const char* x) { return s.find(x) != s.npos; }); };
    for (size_t i = his.size(); i-- > 0;) {  // the latest word counts
        std::istringstream in(his[i]); std::vector<One> here; int deep = 0;
        for (std::string raw; std::getline(in, raw);) {
            const std::string s = bare(raw); if (s.empty()) continue;
            const size_t c = std::min(s.find("："), s.find(": ")); const int level = raw[0] == '#' ? (int)raw.find_first_not_of('#') : raw.starts_with("■") || raw.starts_with("【") || raw.starts_with("◆") || raw.starts_with("●") ? 7 : 0;
            const bool field = has(s.substr(0, std::min(c, s.size())), {"一人称", "二人称", "口調", "話し方", "語尾", "口癖", "呼び方", "呼称", "台詞", "セリフ", "年齢", "性別", "立場", "所属", "陣営", "目的", "秘密", "弱み", "関係", "役割", "正体", "性格"});
            if (level) { if (level != deep || !field) here.push_back({cut(bare(s.substr(0, std::min({s.find("】"), s.find("（"), s.find("("), s.size()}))), 60), "", false}), deep = level; continue; }
            if (c != s.npos && !field && c <= 45 && has(s, {"一人称", "口調", "語尾", "話し方"})) { here.push_back({cut(s.substr(0, c), 45), s.substr(c), true}); continue; }  // all about him in one line
            if (here.empty() || !field || c == s.npos || has(s.substr(0, c), {"台詞", "セリフ", "年齢"})) continue;  // these would be recited; they stand in the sheet
            here.back().all += (here.back().all.empty() ? "" : " / ") + cut(s, 330); here.back().speaks = here.back().speaks || has(s, {"一人称", "口調", "語尾", "話し方"});
        }
        for (auto& x : here) if (!x.name.empty()) { const auto y = std::find_if(l.begin(), l.end(), [&](auto& y) { return y.name == x.name; }); if (y != l.end()) y->all += " / " + x.all; else if (x.speaks) l.push_back(x); }
    }
    const auto there = [&](const One& x) { const std::string& n = x.name; return now.find(n) != now.npos || (n.size() >= 9 && (now.find(n.substr(n.size() - 6)) != now.npos || now.find(n.substr(0, 6)) != now.npos)); };  // 夜光 is 久世夜光
    std::stable_sort(l.begin(), l.end(), [&](auto& a, auto& b) { return there(a) > there(b); });
    std::string r; for (auto& x : l) { const std::string s = "- " + x.name + (x.all.starts_with("：") || x.all.starts_with(":") ? "" : "：") + cut(x.all, 900) + "\n"; if (r.size() + s.size() <= most) r += s; } return r;
}
bool gathers(const std::string& s) { for (const char* w : {"まとめ", "設定", "整理", "一覧", "プロフィール", "profile", "summar", "Summar"}) if (s.find(w) != s.npos) return true; return false; }
bool asks_clock(const std::string& s) {
    static const std::regex r("(今|いま|現在)(は|って|の)? ?(何時|時刻|時間は)|^何時(ですか|かな|？|\\?|$)|([0-9一二三四五六七八九十半]|何|数) ?(分|時間|秒)(半)?(くらい|ぐらい|ほど)?(後|あと|前|したら|経ったら|たったら)|(あと|残り) ?([0-9]+|何) ?(分|時間)|(あとで|後で|のちほど).*[0-9]+ ?(時|分|:)|[0-9]+ ?(時|分|:).*(あとで|後で)"
        "|what time is it|what's the time|current time|time (is it )?(right )?now|\\b(in|after) ([0-9]+|an?|half an) (minutes?|mins?|hours?)\\b|[0-9]+ (minutes?|mins?|hours?) (from now|later|ago)");
    if (const auto l = wishes_in(s); l.size() > 1 || (l.size() == 1 && l[0] != s)) return std::any_of(l.begin(), l.end(), [](auto& x) { return asks_clock(x); });  // not what stands somewhere in a text that was pasted
    std::string q = narrow(small(wide(s.substr(0, 2000)))); for (int d = 0; d < 10; d++) for (const std::string w = std::string("\xEF\xBC") + char(0x90 + d); q.find(w) != q.npos;) q.replace(q.find(w), 3, 1, char('0' + d));
    return std::regex_search(q, r);
}
bool asks_for_text(const std::string& s) {
    for (const char* w : {"まとめ", "整理", "一覧", "プロフィール", "profile", "summar", "Summar"}) if (s.find(w) != s.npos) return false;  // something else, too
    for (const char* w : {"書いて", "書け", "書こう", "書き", "書く", "書かな", "作って", "作れ", "続き", "続け", "つづき", "つづけ", "考えて", "語って", "聞かせて", "次の場面", "次の話", "次の章", "write", "Write", "tell me a", "Tell me a", "continue", "Continue", "go on", "Go on"}) if (s.find(w) != s.npos) return true;
    return false;
}
bool speaks(const std::string& s) { for (const char* w : {"一人称", "二人称", "口調", "話し方", "しゃべり方", "喋り方", "呼び方", "呼称", "語尾", "口癖", "セリフ", "台詞", "speech", "speak", "talk", "pronoun", "catchphrase"}) if (s.find(w) != s.npos) return true; return false; }

bool asks_anew(const std::string& question, const std::string& words) {
    if (!valid_utf8(question) || !valid_utf8(words)) return false;
    U q = wide(question); const U l = small(wide(words)), padded = U" " + small(q) + U" "; if (has(q, {U"この", U"その", U"それ", U"あの", U"彼", U"同じ", U"さっき", U"先ほど", U"上の", U"続き", U"みんな", U"全員"}) || has(padded, {U" they ", U" them ", U" their ", U" he ", U" him ", U" his ", U" she ", U" her ", U" it ", U" its ", U" this ", U" these ", U" that ", U" those "})) return false;
    for (const U x : {U"一度", U"再度", U"今度", U"調べ", U"検索", U"詳し", U"詳細"}) for (size_t i; (i = q.find(x)) != q.npos;) q.replace(i, x.size(), U" ");
    std::vector<bool> held; U w; for (char32_t c : q + U"\n") {
        if (const Kind k = kind(c); k == KANJI || k == KATA || k == LATIN) { w += c; continue; }
        const bool latin = std::all_of(w.begin(), w.end(), [](char32_t c) { return kind(c) == LATIN; }), count = !w.empty() && w[0] >= '0' && w[0] <= '9' && !latin;
        if (w.size() > 1 && !count && !filler(w) && (!latin || (capital(w) && !is(w, {U"More", U"Again", U"Now", U"Give", U"Can", U"Could", U"Is", U"Are", U"Do", U"Does", U"The", U"Explain", U"Describe"}))) && !is(w, {U"調査", U"情報", U"説明", U"結果", U"出典", U"確認", U"追加", U"質問", U"回答", U"返事", U"内容", U"部分", U"具体的", U"二人", U"三人", U"四人", U"ネット", U"ウェブ", U"ページ", U"サイト", U"ソース", U"物語", U"小説", U"会話", U"文章", U"紹介文", U"要約", U"比較", U"一覧", U"キャラ", U"人物", U"登場人物"})) held.push_back(l.find(small(w)) != l.npos);
        w.clear();
    }
    return !held.empty() && !held[0] && std::count(held.begin(), held.end(), true) < 2;
}

std::string address(const std::string& question) {
    if (question.find("```") != question.npos) return "";
    std::string r; for (size_t i = 0; (i = question.find("http", i)) != question.npos;) {
        const size_t a = i, h = question.compare(i, 8, "https://") == 0 ? 8 : question.compare(i, 7, "http://") == 0 ? 7 : 0; if (!h) { i += 4; continue; }
        while (i < question.size() && question[i] > ' ' && question[i] < 0x7F && !std::strchr("<>\"`", question[i])) i++;
        std::string s = question.substr(a, i - a); if (s == r) continue;
        if (!r.empty() || (a && std::strchr("\"'`=", question[a - 1]))) return "";  // which of them, or part of a program
        const std::string rest = question.substr(i, 3); if (!rest.empty() && (rest[0] & 0x80)) { const Kind k = kind(wide(rest)[0]); if (k == KANJI || k == KATA || k == LATIN) return ""; }  // where it ends is not clear
        while (std::strchr(".,;:!?'", s.back()) || (s.back() == ')' && s.find('(') == s.npos)) s.pop_back();
        const std::string host = s.substr(std::min(h, s.size()), s.find_first_of("/?#", h) - h); if (host.find('.') == host.npos || host.find('@') != host.npos || std::all_of(host.begin(), host.end(), [](char c) { return c == '.' || c == ':' || (c >= '0' && c <= '9'); })) return "";
        r = s;
    }
    return r;
}

Listed asked_about(const std::vector<std::string>& texts, const std::vector<std::string>& about, const std::vector<std::string>& lines) {
    Listed r = listed(texts[0]); std::vector<U> all; for (auto& t : texts) all.push_back(small(wide(t)));
    const auto part = [](const U& t, size_t a, size_t e) { const auto joined = [&](size_t i) { return i > 0 && i < t.size() && kind(t[i - 1]) == kind(t[i]) && (kind(t[i]) == KATA || kind(t[i]) == LATIN) && t[i - 1] != U'・' && t[i] != U'・'; }; const auto kanji = [&](size_t i) { return i < t.size() && kind(t[i]) == KANJI; }; return !joined(a) && !joined(e) && (e - a > 2 || !kanji(a) || (!kanji(a - 1) && !kanji(e))); };
    // As the text writes it, or nothing.
    const auto there = [&](const U& n) { for (size_t k = 0; k < all.size(); k++) for (size_t i = 0; n.size() > 1 || kind(n[0]) == KANJI; i++) { if ((i = all[k].find(n, i)) == n.npos) break; if (part(all[k], i, i + n.size())) return wide(texts[k]).substr(i, n.size()); } return U(); };
    const auto as_written = [&](const U& name) {
        const U n = small(bare(name)); if (n.empty()) return U(); if (const U x = there(n); !x.empty()) return x;
        std::vector<std::pair<size_t, size_t>> w; for (size_t i = 0; i < n.size();) { size_t e = i; while (e < n.size() && kind(n[e]) != BLANK && n[e] != U'・') e++; if (e > i) w.push_back({i, e}); i = e + 1; }
        for (size_t many = w.size(); many-- > 1;) for (size_t i = w.size() - many + 1; i-- > 0;) if (const U x = there(n.substr(w[i].first, w[i + many - 1].second - w[i].first)); x.size() > 1) return x;
        if (w.size() == 1 && std::none_of(n.begin(), n.end(), [](char32_t c) { return kind(c) == HIRA || kind(c) == OTHER; })) for (size_t e = n.size() - 1; e > 0; e--) for (const U& x : {n.substr(0, e), n.substr(n.size() - e)}) if (const U y = there(x); !y.empty() && (e > 1 || (kind(x[0]) == KANJI && n.ends_with(x)))) return y;  // 西郷隆盛: 西郷, 平沢唯: 唯
        return U();
    };
    std::vector<std::string> names; const auto add = [&](std::vector<std::string>& to, const U& x) { const std::string n = narrow(x); if (!x.empty() && !fact(small(x)) && std::find(to.begin(), to.end(), n) == to.end() && std::find(r.works.begin(), r.works.end(), n) == r.works.end()) to.push_back(n); };
    std::vector<std::string> fuller; for (auto& a : about) if (add(names, as_written(wide(a))); names.size() > fuller.size()) { const U f = bare(wide(a)); fuller.push_back(narrow(f) == names.back() || has(f, {U"の"}) ? "" : narrow(f)); }
    const U& q = all[0]; const auto beside = [&](size_t a, size_t b) { U s; for (size_t i = a; i < b; i++) if (!one_of(q[i], U"「」『』\"“” 　")) s += q[i]; return b > a && (s.empty() ? q[a] != U' ' : is(s, {U"と", U"、", U"や", U"・", U"とか", U",", U"&", U"/", U"and", U"or", U",and", U"か", U"vs"})); };
    // エレン ミカサ of 進撃の巨人のエレン ミカサ, 大根とこんにゃく of おでんの大根とこんにゃくの下ごしらえ: of two joined by の the one that stands in no list is the work or what is asked.
    {
        struct Seen { size_t a, e, who; }; std::vector<Seen> l; std::vector<bool> in(names.size()), out(names.size());
        for (size_t k = 0; k < names.size(); k++) { const U n = small(wide(names[k])); for (size_t i = 0; (i = q.find(n, i)) != q.npos; i++) if (part(q, i, i + n.size())) l.push_back({i, i + n.size(), k}); }
        const auto next = [&](const Seen& x, const Seen& y) { return x.who != y.who && y.a > x.e && (beside(x.e, y.a) || std::all_of(q.begin() + (long)x.e, q.begin() + (long)y.a, [](char32_t c) { return kind(c) == BLANK; })); };
        for (auto& x : l) for (auto& y : l) if (next(x, y)) in[x.who] = in[y.who] = true;
        for (auto& x : l) for (auto& y : l) if (x.who != y.who && y.a > x.e) { U s; for (size_t i = x.e; i < y.a; i++) if (!one_of(q[i], U"「」『』")) s += q[i]; if (s == U"の") { if (!in[x.who]) out[x.who] = true; else if (!in[y.who]) out[y.who] = true; } }
        if (std::count(out.begin(), out.end(), false) > 1) for (size_t k = names.size(); k-- > 0;) if (out[k]) names.erase(names.begin() + (long)k), fuller.erase(fuller.begin() + (long)k);
    }
    // It wrote one with more around him, 星の船のアオイ or アオイの性格: what the question lists is better.
    const auto within = [&](const std::string& n) { return std::find(names.begin(), names.end(), n) != names.end() || std::any_of(about.begin(), about.end(), [&](auto& a) { const U x = small(wide(a)), y = small(wide(n)); return ends(x, {(U"の" + y).c_str()}) || (x.starts_with(y + U"の") && x.find(U'の', y.size() + 1) == x.npos && fact(x.substr(y.size() + 1))); }); };
    if (names.size() < r.names.size() && std::all_of(r.names.begin(), r.names.end(), within)) return r;
    if (names.size() > 1) { r.names = names; r.fuller = fuller; return r; }
    if (r.names.size() > 1) return r;
    // Words of its searches that stand side by side in the question: 唯と澪と律. What is asked of one, 成績と年俸, does so as well: then only titles in marks count.
    std::vector<std::pair<size_t, size_t>> at; for (auto& l : lines) { U s = small(wide(l)); for (char32_t& c : s) if (one_of(c, U"、,・[]")) c = U' '; for (const U& w : split(s)) { const U b = bare(w); if (b.empty() || fact(b) || (b.size() < 2 && kind(b[0]) != KANJI)) continue; for (size_t i = 0; (i = q.find(b, i)) != q.npos; i++) if (part(q, i, i + b.size())) at.push_back({i, i + b.size()}); } }
    std::sort(at.begin(), at.end(), [](auto& a, auto& b) { return a.first != b.first ? a.first < b.first : a.second > b.second; }); std::vector<std::pair<size_t, size_t>> run, best;
    for (auto& x : at) { if (!run.empty() && x.first < run.back().second) continue; if (!run.empty() && !beside(run.back().second, x.first)) run.clear(); run.push_back(x); if (run.size() > best.size()) best = run; }
    if (best.size() > 1 && (names.empty() || (best[0].first && one_of(q[best[0].first - 1], U"「『\"“")))) { std::vector<std::string> l; for (auto& [a, e] : best) add(l, wide(texts[0]).substr(a, e - a)); if (l.size() > 1) r.names = l; }
    return r;
}
std::vector<std::string> names_in_lines(const std::vector<std::string>& lines) {
    std::vector<std::vector<U>> w; for (auto& l : lines) { if (!valid_utf8(l)) return {}; w.push_back(split(wide(l))); }
    std::vector<std::string> r; size_t named = 0; const auto in = [&](const U& x) { return std::count_if(w.begin(), w.end(), [&](auto& l) { return std::find(l.begin(), l.end(), x) != l.end(); }); };
    // 童磨 鬼滅の刃 身長, 鬼滅の刃 上弦 童磨 身長: one person in all of them.
    if (!w.empty()) { size_t same = 0; std::set<U> seen; for (auto& x : w[0]) same += seen.insert(x).second && in(x) == (std::ptrdiff_t)w.size() && !fact(small(x)) && !filler(x) && !trait(small(x)) && !speaks(narrow(x)); if (same > 1) return {}; }
    for (auto& l : w) {
        // The work first, in every line, then a word that no other line has, and then what is to be known.
        const bool one = l.size() > 2 && l.size() < 12 && in(l[0]) == (std::ptrdiff_t)w.size() && in(l[1]) == 1 && l[1].size() > 1 && l[1].size() < 25 && !fact(small(l[1])) && !filler(l[1]) && !trait(small(l[1]))
            && !has(l[1], {U"キャラ", U"登場人物", U"人物", U"一覧", U"作品", U"世界", U"設定", U"最新", U"あらすじ", U"用語", U"時系列", U"概要", U"アニメ", U"漫画", U"原作", U"主要", U"主人公"}) && std::any_of(l[1].begin(), l[1].end(), [](char32_t c) { const Kind k = kind(c); return k == KANJI || k == KATA || k == HIRA || upper(c); })
            && std::any_of(l.begin() + 2, l.end(), [](const U& x) { return fact(small(x)) || speaks(narrow(x)); });
        r.push_back(one ? narrow(l[1]) : ""); named += one;
    }
    return named > 1 ? r : std::vector<std::string>();
}
bool may_list(const std::string& question) {
    const U s = small(wide(question)); if (has(s, {U"、", U"・", U"と", U"や", U"&", U"＆", U"/", U"／", U"\n", U", ", U" and ", U" or ", U" vs", U"対", U"それぞれ", U"全員", U"みんな", U"彼ら", U"彼女ら", U"たち", U"比較", U"比べ", U"違い", U" them", U" they", U" these", U" both", U" each", U" members", U"メンバー"})) return true;
    if (split(s).size() > 2) return true;  // エレン ミカサ 身長
    for (size_t i = 1; i < s.size(); i++) if (one_of(s[i], U"人つ社曲冊台")) { const char32_t c = s[i - 1]; if ((c >= U'2' && c <= U'9') || (c >= U'２' && c <= U'９') || one_of(c, U"二三四五六七八九十両")) return true; }
    return false;
}

// Where a text names one of several: the longest name counts, a part of a name only if it is nobody else's, and the title of a work not at all.
namespace {
struct Naming { size_t at, end, who; };
// What stands with a name and is none: 水城隊長, キャプテン・レン, Dr. Quist.
const std::vector<U> kBehind = {U"さん", U"ちゃん", U"くん", U"さま", U"様", U"君", U"殿", U"氏", U"嬢", U"姫", U"卿", U"公", U"姉さん", U"兄さん", U"姉ちゃん", U"兄ちゃん", U"先生", U"先輩", U"後輩", U"隊長", U"副隊長", U"船長", U"艦長", U"団長", U"副団長", U"組長", U"部長", U"副部長", U"課長", U"係長", U"社長", U"会長", U"店長", U"校長", U"院長", U"所長", U"委員長", U"生徒会長", U"監督", U"選手", U"投手", U"捕手", U"騎手", U"名人", U"竜王", U"初段", U"二段", U"三段", U"四段", U"五段", U"六段", U"七段", U"八段", U"九段", U"教授", U"博士", U"師匠", U"提督", U"司令", U"将軍", U"大佐", U"中佐", U"少佐", U"大尉", U"中尉", U"少尉", U"軍曹", U"議員", U"大臣", U"首相", U"大統領", U"王子", U"王女", U"陛下", U"殿下", U"コーチ", U"キャプテン", U"リーダー", U"マネージャー", U"チーフ"};
const std::vector<U> kBefore = {U"キャプテン", U"ドクター", U"プロフェッサー", U"マスター", U"シスター", U"プリンセス", U"プリンス", U"ミスター", U"ミセス", U"ミス", U"マダム", U"レディ", U"サー", U"コーチ", U"リーダー", U"エージェント", U"隊長", U"船長", U"艦長", U"団長", U"部長", U"社長", U"博士", U"教授", U"dr. ", U"dr ", U"mr. ", U"mr ", U"mrs. ", U"mrs ", U"ms. ", U"ms ", U"miss ", U"captain ", U"professor ", U"prof. ", U"doctor ", U"sir ", U"lady ", U"lord "};
size_t title_behind(const U& t, size_t e) {  // its length, 0 if none
    size_t r = 0; for (auto& w : kBehind) if (w.size() > r && t.compare(e, w.size(), w) == 0) { const size_t z = e + w.size(); const Kind k = z < t.size() ? kind(t[z]) : OTHER; if (k != KANJI && !(k == KATA && kind(w.back()) == KATA)) r = w.size(); }
    return r;
}
size_t title_before(const U& t, size_t a) { for (auto& w : kBefore) if (a >= w.size() && t.compare(a - w.size(), w.size(), w) == 0 && (a == w.size() || kind(t[a - w.size() - 1]) != kind(w[0]))) return w.size(); return 0; }
U untitled(const U& n) {  // 水城先生: 水城
    for (size_t a = n.size() > 6 ? n.size() - 6 : 1; a < n.size(); a++) if (title_behind(n, a) == n.size() - a && (a > 1 || (n.size() - a > 1 && kind(n[0]) == KANJI && !one_of(n[0], U"母父兄姉弟妹皆奥客神王若副")))) return n.substr(0, a);
    return n;
}
struct Namer {
    struct Form { U s; size_t who; bool first = false, last = false, titled = false, brief = false; };  // first, last: only this part of the name; titled: asked for as 水城先生; brief: counts only with a title, 森先生
    std::vector<Form> forms; std::vector<U> works, whole;
    // Blanks count only between two words of katakana or of letters: 服部 平次, but カメラ ルミナ.
    static U low(const std::string& s) {
        U r; bool gap = false; for (char32_t c : small(wide(s))) {
            if (c == U'・' || c == U'＝') continue;
            if (kind(c) == BLANK) { gap = true; continue; }
            if (gap && !r.empty() && (kind(r.back()) == LATIN || kind(c) == LATIN || (kind(r.back()) == KATA && kind(c) == KATA))) r += U' ';
            gap = false; r += c;
        }
        return r;
    }
    void add(const U& s, size_t who, bool first, bool last) { if ((first || last) && std::any_of(whole.begin(), whole.end(), [&](const U& w) { return w != whole[who] && w.find(s) != w.npos; })) return; forms.push_back({s, who, first, last}); }
    void parts(const U& n, size_t who) {
        std::vector<U> w = split(n); if (w.size() > 1) { for (size_t i = 0; i < w.size(); i++) if (w[i].size() > 3) add(w[i], who, !i, i > 0); return; }
        if (std::any_of(n.begin(), n.end(), [](char32_t c) { return !japanese(c); })) return;
        size_t k = 0; while (k < n.size() && kind(n[k]) == KANJI) k++;
        if (k == n.size()) { if (k > 3) { add(n.substr(0, k == 4 ? 2 : k - 3), who, true, false); add(n.substr(k == 4 ? 2 : k - 3), who, false, true); if (k > 4) add(n.substr(0, k - 2), who, true, false), add(n.substr(k - 2), who, false, true); } }
        else if (k == 1 && n.size() > 2) { const size_t had = forms.size(); add(n.substr(0, 1), who, true, false); if (forms.size() > had) forms.back().brief = true; }
        else if (k > 1 && n.size() - k > 1 && std::all_of(n.begin() + (long)k, n.end(), [&](char32_t c) { return kind(c) == kind(n[k]); })) { add(n.substr(0, k), who, true, false); if (kind(n[k]) == KATA || n.size() - k > 2) add(n.substr(k), who, false, true); }
    }
    Namer(const std::vector<std::string>& names, const std::vector<std::string>& w) {
        std::vector<std::pair<U, size_t>> also; for (auto& n : names) { const size_t e = n.find('\n'); whole.push_back(low(n.substr(0, e))); if (e != n.npos) also.push_back({low(n.substr(e + 1)), whole.size() - 1}); }
        std::vector<U> bases; for (auto& w : whole) bases.push_back(untitled(w));
        for (size_t i = 0; i < whole.size(); i++) { if (bases[i] != whole[i]) { forms.push_back({whole[i], i}); if (std::count(bases.begin(), bases.end(), bases[i]) > 1) continue; whole[i] = bases[i]; forms.push_back({whole[i], i, false, false, true}); } also.push_back({whole[i], i}); }
        for (auto& [n, i] : also) if (n.size() > 1) forms.push_back({n, i}), parts(n, i); else if (n.size() == 1 && kind(n[0]) == KANJI) forms.push_back({n, i, true, true});
        for (auto& x : w) if (const U t = low(x); std::any_of(whole.begin(), whole.end(), [&](const U& n) { return t.size() > n.size() && t.find(n) != t.npos; }) && std::find(whole.begin(), whole.end(), t) == whole.end()) works.push_back(t);
    }
    // Positions are those of `t`, made by low().
    U without_works(U t) const { for (auto& w : works) for (size_t a; (a = t.find(w)) != t.npos;) t.replace(a, w.size(), U(w.size(), U'\x1')); return t; }
    std::vector<Naming> in(U t) const {
        t = without_works(std::move(t));
        std::vector<Naming> r; for (size_t i = 0; i < t.size(); i++) {
            const Form* best = nullptr; const Kind before = i ? kind(t[i - 1]) : OTHER;
            for (auto& f : forms) if ((!best || f.s.size() > best->s.size()) && t.compare(i, f.s.size(), f.s) == 0) {
                const size_t e = i + f.s.size(); const Kind a = kind(f.s[0]), z = kind(f.s.back()), after = e < t.size() ? kind(t[e]) : OTHER;
                const size_t behind = title_behind(t, e), ahead = title_before(t, i);
                if (f.brief && !behind) continue;
                if (((a == KATA || a == LATIN) && before == a && !ahead) || ((z == KATA || z == LATIN) && after == z && !behind)) continue;
                if (f.last && !ahead && (before == KANJI || (before == KATA && a != KANJI))) continue;  // somebody else of this name
                if (f.first && !behind && (after == KANJI || after == KATA || (z == LATIN && after == BLANK && e + 1 < t.size() && kind(t[e + 1]) == LATIN && !at(t, e + 1, {U"is ", U"was ", U"has ", U"had ", U"and "})))) continue;
                best = &f;
            }
            if (best) { size_t e = i + best->s.size(); if (!best->first && !best->last && kind(best->s.back()) == KANJI) {  // asked for by his surname, named in full
                size_t z = e; if (z < t.size() && one_of(t[z], U"都府県") && (z + 1 == t.size() || kind(t[z + 1]) != KANJI)) z++; else while (z < t.size() && kind(t[z]) == KATA) z++; if (z == e && best->titled) { while (z < t.size() && kind(t[z]) == KANJI) z++; if (z - e > 3) z = e; } if (!title_behind(t, e)) e = z; }
                r.push_back({i - title_before(t, i), e + title_behind(t, e), best->who}); i = r.back().end - 1; }
        }
        return r;
    }
    // Other names a text gives him: 桐島ハルカ（愛称：おはる）, 「レンレン」こと水城レン, 水城蓮司（みずき れんじ）, Edda "Sparrow" Fenn, nicknamed "Sparrow".
    void also(U n, size_t who) {
        n = bare(n); if (n.size() < 2 || n.size() > 16 || fact(n) || n.find(U'の') != n.npos || std::find(kBehind.begin(), kBehind.end(), n) != kBehind.end() || std::find(kBefore.begin(), kBefore.end(), n) != kBefore.end()) return;
        for (auto& f : forms) if (f.s == n || (f.who != who && f.s.find(n) != f.s.npos)) return;
        forms.push_back({n, who});
    }
    static U one_name(const U& t, size_t i) {  // at i, in marks or up to the next one
        if (i < t.size() && one_of(t[i], U"はがを")) i++; else while (i < t.size() && one_of(t[i], U":：、, |")) i++;
        if (i < t.size() && one_of(t[i], U"「『“\"")) { const size_t e = t.find_first_of(U"」』”\"", i + 1); return e == t.npos ? U() : t.substr(i + 1, e - i - 1); }
        const size_t e = std::min(t.find_first_of(U"、。,.;）)」』/|", i), t.size()); U n = t.substr(i, e - i); for (const U w : {U"です", U"だ", U"で"}) if (kind(w[0]) == HIRA && n.size() > w.size() + 1 && kind(n[n.size() - w.size() - 1]) != HIRA && n.ends_with(w)) n.resize(n.size() - w.size());
        return n.size() < 12 || kind(n[0]) == LATIN ? n : U();
    }
    static size_t calls(const U& t, size_t i) { for (const U w : {U"愛称", U"通称", U"あだ名", U"ニックネーム", U"呼び名", U"別名", U"異名", U"本名", U"nicknamed ", U"nickname", U"also known as ", U"known as ", U"also called ", U"aka ", U"alias "}) if (t.compare(i, w.size(), w) == 0) return w.size(); return 0; }
    void learn(const std::string& line) {
        const U t = low(line); const auto l = in(t);
        if (!l.empty() && std::all_of(l.begin(), l.end(), [&](auto& x) { return x.who == l[0].who; })) for (size_t i = l[0].end; i + 1 < t.size(); i++) if (one_of(t[i], U"。、.,")) { const size_t a = t.find_first_not_of(U' ', i + 1); if (const size_t c = a == t.npos ? 0 : calls(t, a)) also(one_name(t, a + c), l[0].who); }
        for (size_t k = 0; k < l.size(); k++) {
            const auto& x = l[k]; size_t i = x.end; while (i < t.size() && one_of(t[i], U"（(、, ")) i++;
            if (const size_t c = i > x.end ? calls(t, i) : 0) also(one_name(t, i + c), x.who);
            if (x.end < t.size() && one_of(t[x.end], U"（(")) if (const size_t e = t.find_first_of(U"）)、,", x.end); e != t.npos && e - x.end > 3) {
                const U n = t.substr(x.end + 1, e - x.end - 1), w = t.substr(x.at, x.end - x.at); if (std::all_of(n.begin(), n.end(), [](char32_t c) { return kind(c) == HIRA || kind(c) == BLANK; }) && std::any_of(w.begin(), w.end(), [](char32_t c) { return kind(c) == KANJI; })) also(n, x.who);
            }
            if (x.at > 3 && t.compare(x.at - 2, 2, U"こと") == 0) { size_t e = x.at - 2, a; if (one_of(t[e - 1], U"」』”\"")) { a = t.find_last_of(U"「『“\"", e - 2); if (a != t.npos) also(t.substr(a + 1, e - a - 2), x.who); } else { for (a = e; a && kind(t[a - 1]) == kind(t[e - 1]); a--) {} if (kind(t[e - 1]) == KATA) also(t.substr(a, e - a), x.who); } }
            if (k + 1 < l.size() && l[k + 1].who == x.who) if (const U n = t.substr(x.end, l[k + 1].at - x.end), b = bare(n); n.size() > b.size() + 1 && n.size() < 24 && n.find_first_of(U"\"“'") != n.npos && n.find_first_of(U"。.") == n.npos) also(b, x.who);
        }
    }
};
// Tables: a line for each, a column for each, or a part for each beneath his name.
std::vector<std::string> cells(const std::string& l) {
    std::vector<std::string> r; std::stringstream in(l.substr(l[0] == '|')); for (std::string c; std::getline(in, c, '|');) { const size_t a = c.find_first_not_of(" \t*"), e = c.find_last_not_of(" \t*"); r.push_back(a == c.npos ? "" : c.substr(a, e - a + 1)); }
    if (l[0] == '|' && !r.empty() && l.back() != '|' && r.back().empty()) r.pop_back();
    return r;
}
bool rule(const std::string& l) { return l.find('-') != l.npos && l.find_first_not_of("|-: \t") == l.npos; }
size_t table_end(const std::vector<std::string>& lines, size_t i) {
    const auto bars = [&](size_t k) { return k < lines.size() ? std::count(lines[k].begin(), lines[k].end(), '|') : 0; };
    const bool framed = lines[i][0] == '|'; const auto n = bars(i); if (!n || (!framed && bars(i + 1) != n)) return i;
    size_t z = i; while (z < lines.size() && !lines[z].empty() && lines[z][0] != '#' && (framed ? lines[z][0] == '|' : bars(z) == n)) z++;
    return z;
}
void sort_table(const std::vector<std::string>& t, const Namer& who, const std::vector<size_t>& now, bool under, const std::function<void(const std::string&, const std::vector<size_t>&)>& give) {  // under: his page or his part of it
    constexpr size_t NONE = size_t(-1); std::vector<std::vector<std::string>> c; for (auto& l : t) c.push_back(cells(l));
    const auto more = [](const U& u, size_t e) { return e + 1 < u.size() && u[e] == U' ' && kind(u[e - 1]) != KANJI && kind(u[e + 1]) == LATIN; };  // Aurora 5 Max is not Aurora 5
    // The cell is his name and no more than a little beside it, 水城レン（主人公）, but not 水城レンの師匠.
    const auto one = [&](const std::string& x) { U u = Namer::low(x); if (const size_t b = u.find_first_of(U"（(["); b != u.npos && b) u.resize(b); const auto m = who.in(u); return m.size() == 1 && !more(u, m[0].end) && u.size() - (m[0].end - m[0].at) < 5 && !at(u, m[0].end, {U"の", U"を", U"に", U"と", U"は", U"が"}) ? m[0].who : NONE; };
    const auto word = [](const std::string& x) { const U u = Namer::low(x); for (const U w : {U"名前", U"氏名", U"本名", U"名称", U"人物", U"人物名", U"キャラ", U"キャラ名", U"キャラクター", U"キャラクター名", U"登場人物", U"選手", U"選手名", U"機種", U"機種名", U"製品", U"製品名", U"商品", U"商品名", U"モデル", U"作品", U"作品名", U"name", U"full name", U"character", U"player", U"product", U"model"}) if (u == w) return true; return false; };
    const bool ruled = t.size() > 1 && rule(t[1]); const size_t body = ruled ? 2 : 0;
    std::vector<size_t> top; size_t named = 0; for (auto& x : c[0]) { top.push_back(one(x)); named += top.back() != NONE; }
    if (std::set<size_t> s(top.begin(), top.end()); s.erase(NONE), s.size() > 1 || (ruled && named && top[0] == NONE)) {
        const auto part = [&](const std::vector<size_t>& s, const auto& mine) { for (size_t k = 0; k < t.size(); k++) { std::string l = "|"; std::stringstream in(t[k].substr(t[k][0] == '|')); size_t j = 0; for (std::string x; std::getline(in, x, '|'); j++) if (j < c[k].size() && ((!j && top[0] == NONE) || mine(j))) l += x + "|"; give(l, s); } };
        for (size_t w : s) part({w}, [&](size_t j) { return j < top.size() && top[j] == w; });
        if (named + (top[0] == NONE) < top.size()) part({}, [&](size_t j) { return j >= top.size() || (j && top[j] == NONE); });  // of others
        return;
    }
    // A name by itself, or behind 名前, begins the part of each.
    const auto alone = [](const std::vector<std::string>& r) { return !r.empty() && !r[0].empty() && std::all_of(r.begin() + 1, r.end(), [](auto& x) { return x.empty(); }); };
    const auto begins = [&](size_t k) { return !rule(t[k]) && ((alone(c[k]) && one(c[k][0]) != NONE) || (c[k].size() == 2 && word(c[k][0]) && one(c[k][1]) != NONE)); };
    bool parts = false; for (size_t k = 0; k < t.size(); k++) parts = parts || begins(k);
    if (parts) {
        std::vector<size_t> s = now; for (size_t k = 0; k < t.size(); k++) { if (begins(k)) s = {one(c[k][alone(c[k]) ? 0 : 1])}; else if (!rule(t[k]) && ((c[k].size() == 2 && word(c[k][0])) || (alone(c[k]) && name(Namer::low(c[k][0])) && !fact(Namer::low(c[k][0]))))) s.clear(); give(t[k], s); }
        return;
    }
    size_t of = NONE, most = 0; for (size_t j = 0; j < 8; j++) { size_t n = 0; for (size_t k = body; k < t.size(); k++) n += j < c[k].size() && one(c[k][j]) != NONE; if (n && ruled && j < c[0].size() && word(c[0][j])) n += t.size(); if (n > most) most = n, of = j; }
    // On his own page or part a table tells of him, also if a line of it bears his name: unless it lists others of them, or persons at all.
    const auto lists = [&] { bool his = false; for (size_t k = body; k < t.size(); k++) if (const size_t w = of < c[k].size() ? one(c[k][of]) : NONE; w != NONE) { if (w != now[0]) return true; his = true; } return his && ruled && !of && word(c[0][0]); };
    if ((under && now.size() == 1 && !lists()) || (of != NONE && of && most < 2 && c[0].size() < 3)) of = NONE;  // his own page or part: what others are to him
    if (of == NONE) {
        for (size_t k = 0; k < t.size(); k++) { std::vector<size_t> s = now; if (s.empty()) for (auto& x : who.in(Namer::low(t[k]))) if (std::find(s.begin(), s.end(), x.who) == s.end()) s.push_back(x.who); give(t[k], s); }
        return;
    }
    std::string head; size_t first = body; if (ruled) head = t[0] + "\n" + t[1]; else if (of < c[0].size() && word(c[0][of])) head = t[0], first = 1;
    std::set<std::vector<size_t>> begun; std::vector<size_t> s;
    for (size_t k = first; k < t.size(); k++) {
        if (const std::string x = of < c[k].size() ? c[k][of] : ""; !x.empty()) { s.clear(); const U u = Namer::low(x); if (const size_t w = one(x); w != NONE) s = {w}; else for (auto& m : who.in(u)) if (!at(u, m.end, {U"の"}) && !more(u, m.end) && std::find(s.begin(), s.end(), m.who) == s.end()) s.push_back(m.who); }
        if (!head.empty() && begun.insert(s).second) give(head, s);
        give(t[k], s);
    }
}
// Lists with an entry for each: - 水城レン：慎重 / - 大門ゴウ：水城レンの師匠. What is indented below an entry belongs to it. Returns where the list ends, `i` if it is none of persons.
size_t sort_list(const std::vector<std::string>& lines, size_t i, const Namer& who, const std::vector<size_t>& now, bool under, const std::function<void(const std::string&, const std::vector<size_t>&)>& give) {
    constexpr size_t NONE = size_t(-1), FACT = size_t(-2), OPEN = size_t(-3); struct Entry { size_t depth, of; bool mark; };  // NONE: of somebody else; FACT: a trait; OPEN: it does not begin with a name
    const auto entry = [&](const std::string& l) {
        const U u = small(wide(l)); size_t a = 0; while (a < u.size() && kind(u[a]) == BLANK) a++;
        Entry r{a, OPEN, false}; size_t d = a; while (d < u.size() && u[d] >= U'0' && u[d] <= U'9') d++;
        if (d > a && d - a < 4 && d < u.size() && one_of(u[d], U".)")) a = d + 1, r.mark = true; else if (a < u.size() && (one_of(u[a], U"・●■◆○•") || (one_of(u[a], U"-*+") && a + 1 < u.size() && kind(u[a + 1]) == BLANK))) a++, r.mark = true;
        const U x = u.substr(a); size_t e = x.find_first_of(U"：:（(…"); for (const U w : {U" - ", U" – ", U" — "}) e = std::min(e, x.find(w)); const bool whole = e == x.npos; const U n = bare(x.substr(0, e)); if (n.size() < 2 || n.size() > 30) return r;
        const U t = Namer::low(narrow(n)); const auto m = who.in(t); if (m.size() == 1 && m[0].at == 0 && m[0].end == t.size()) r.of = m[0].who; else if (fact(n)) r.of = FACT; else if (name(bare(wide(l).substr(a, whole ? U::npos : e))) || !whole) r.of = has(n, {U"の", U"。", U"、"}) ? OPEN : m.empty() ? NONE : OPEN;
        return r;
    };
    std::vector<Entry> l; for (size_t k = i; k < lines.size() && !lines[k].empty() && lines[k][0] != '#' && lines[k][0] != '|' && lines[k] != "..." && lines[k] != "…"; k++) { const Entry e = entry(lines[k]); if (!l.empty() && l[0].mark && !e.mark && e.depth <= l[0].depth) break; if (!l.empty() && !l[0].mark && (e.mark || e.of == OPEN || e.of == FACT)) break; l.push_back(e); }
    if (l.empty()) return i;
    size_t asked = 0, others = 0, facts = 0, open = 0; bool his = false; for (auto& e : l) if (e.depth <= l[0].depth) { facts += e.of == FACT; others += e.of == NONE; open += e.of == OPEN; if (e.of < OPEN) asked++, his = his || (now.size() == 1 && e.of == now[0]); }
    const bool colons = l[0].mark || std::all_of(lines.begin() + (long)i, lines.begin() + (long)(i + l.size()), [](auto& x) { return x.find("：") != x.npos || x.find(':') != x.npos; });
    if ((l.size() < 2 && !(under && l[0].mark)) || !colons) return i;
    if (now.size() == 1 && !his && (asked ? under : facts || (under && !open))) { for (size_t k = 0; k < l.size(); k++) give(lines[i + k], now); return i + l.size(); }  // what is said of him, or who others are to him
    if (facts || !asked || asked + others < 2) return i;
    std::vector<size_t> s; for (size_t k = 0; k < l.size(); k++) { if (l[k].depth <= l[0].depth) { if (l[k].of < OPEN) s = {l[k].of}; else if (l[k].of == NONE) s.clear(); } give(lines[i + k], s); }
    return i + l.size();
}
}  // namespace

bool names_one(const std::string& text, const std::vector<std::string>& names, const std::vector<std::string>& works, size_t which) { for (auto& x : Namer(names, works).in(Namer::low(text))) if (x.who == which) return true; return false; }
static std::string unlinked(const std::string& l) {  // [アオイ](https://…)と戦い is read as アオイと戦い
    std::string r; for (size_t i = 0; i < l.size(); i++) {
        if (l[i] == '[') if (const size_t m = l.find("](", i), e = m == l.npos ? m : l.find(')', m); e != l.npos && l.find('[', i + 1) > m && (l.compare(m + 2, 4, "http") == 0 || l[m + 2] == '/' || l[m + 2] == '#')) { r += l.substr(i + 1, m - i - 1); i = e; continue; }
        r += l[i];
    }
    return r;
}

Owned owned(const std::string& title, const std::vector<std::string>& excerpts, const std::vector<std::string>& names, const std::vector<std::string>& works, size_t found_for) {
    constexpr size_t NONE = size_t(-1); Owned r; r.of.resize(names.size()); Namer who(names, works); who.learn(title); for (auto& e : excerpts) { std::stringstream in(e); for (std::string l; std::getline(in, l);) who.learn(l); } const U head = Namer::low(title);
    const auto several = [](const std::vector<Naming>& l) { std::vector<size_t> r; for (auto& x : l) if (std::find(r.begin(), r.end(), x.who) == r.end()) r.push_back(x.who); return r; };
    std::vector<Naming> in_title = who.in(head); std::erase_if(in_title, [&](const Naming& x) { return at(head, x.end, {U"戦", U"との戦", U"と戦", U"との対決", U"と対決"}); });  // カナの名言・アオイ戦まとめ is about カナ
    const std::vector<size_t> titled = several(in_title); size_t mine = titled.size() == 1 ? titled[0] : NONE;
    // 徳川家康とは？ 信長の同盟者: his, if nothing says otherwise. A、B and A と B are about both.
    std::vector<size_t> base; if (const auto& l = in_title; titled.size() > 1 && (at(head, l[0].end, {U"とは"}) || !at(head, l[0].end, {U"と", U"、", U"や", U",", U" and", U"&", U"＆", U"×", U"/"})) && !has(head, {U"登場人物", U"一覧", U"キャラクターまとめ", U"characters"})) base = {titled[0]};
    // "B (the work)": the page of somebody else.
    if (const size_t b = head.find_first_of(U"（("), e = b == head.npos ? b : head.find_first_of(U"）)", b); titled.empty() && e != head.npos && b > 1 && b < 20 && !has(head.substr(0, b), {U"キャラ", U"登場人物", U"一覧", U"ランキング", U"character", U"list of"}))
        if (const U w = head.substr(b + 1, e - b - 1); std::any_of(works.begin(), works.end(), [&](const std::string& x) { return Namer::low(x) == w; })) { r.other = true; return r; }
    if (mine == NONE && base.empty() && std::none_of(excerpts.begin(), excerpts.end(), [&](const std::string& e) { return !who.in(Namer::low(e)).empty(); })) {  // named in another way, or not at all
        std::string all = title; for (auto& e : excerpts) all += "\n" + e;
        const U text = who.without_works(Namer::low(all)); const std::string his = names[found_for].substr(0, names[found_for].find('\n')); if (const U n = Namer::low(his); !n.empty() && kind(n[0]) != LATIN && (text.find(n) != U::npos || (std::none_of(n.begin(), n.end(), [](char32_t c) { return kind(c) == KANJI; }) && speaks_of(narrow(text), his)))) mine = found_for;
    }
    // What is said of somebody: フリーレンは, フリーレンの性格, but フリーレンの弟子 and フリーレンを are said of another.
    enum Role { TOPIC, OBJECT, EITHER }; const auto role = [](const U& u, size_t end) {
        U a = u.substr(end);
        if (const size_t o = a.find_first_not_of(U' '); o != a.npos && (a[o] == U'(' || a[o] == U'（')) if (const size_t e = a.find_first_of(U")）", o); e != a.npos && e < o + 14 && at(a, e + 1, {U"と", U"を", U"に", U"へ", U"の"}) && !at(a, e + 1, {U"とは"})) a.erase(0, e + 1);  // アオイ(あおい)と戦い
        if (a.starts_with(U"が") && has(a.substr(1, 8), {U"中は", U"間は"})) return OBJECT;  // アオイが修行中は眠っていた。: another one
        if (a.empty() || at(a, 0, {U"は", U"が", U"も", U"：", U":", U"（", U"(", U"】", U"|", U" is ", U" was ", U" has ", U" had ", U"'s ", U","})) return TOPIC;
        if (at(a, 0, {U"の"})) { const size_t e = std::min(a.find_first_of(U"はがをにでともへや、。：:（(|？?！! ", 1), a.size()); if (e > 2 && a[e - 1] == U'方' && kind(a[e - 2]) == HIRA) return TOPIC; return ends(a.substr(1, e - 1), {U"弟子", U"師匠", U"師", U"先生", U"生徒", U"兄", U"弟", U"姉", U"妹", U"父", U"母", U"親", U"娘", U"息子", U"子", U"妻", U"夫", U"恋人", U"友", U"友人", U"親友", U"仲間", U"同僚", U"部下", U"上司", U"主君", U"家臣", U"敵", U"宿敵", U"ライバル", U"相棒", U"幼馴染", U"幼なじみ", U"継子", U"隣", U"下", U"もと", U"元", U"前", U"ため", U"死", U"死後", U"影響", U"面倒", U"世話", U"こと", U"方", U"側", U"護衛", U"後継者"}) ? OBJECT : TOPIC; }
        if (Namer::calls(a, a[0] == U'、' || a[0] == U',')) return TOPIC;
        return at(a, 0, {U"を", U"に", U"へ", U"と", U"から", U"より", U"や", U"、"}) ? OBJECT : EITHER;
    };
    // 口調は丁寧で、師匠のアオイは甘やかす: something else is spoken of before.
    const auto other_topic = [](const U& u, const std::vector<Naming>& m, size_t at) {
        for (size_t k = at; k-- > 1 && u[k] != U'。';) if (u[k] == U'は' && u[k - 1] != U'の' && std::none_of(m.begin(), m.end(), [&](const Naming& x) { return x.end == k; })) return true;
        return false;
    };
    // アオイと対決し、…。 命令でアオイの館を襲い、…。 病にかかり、アオイが治した。: somebody else is spoken of, who is not named.
    const auto unnamed = [](const U& u, const Naming& x) {
        const U front = u.substr(0, x.at); if (has(front, {U"は", U"が", U"も", U"。"})) return false;
        size_t e = x.end; if (const size_t o = u.find_first_not_of(U' ', e); o != u.npos && one_of(u[o], U"(（")) if (const size_t c = u.find_first_of(U")）", o); c != u.npos && c < o + 14) e = c + 1;
        if (at(u, e, {U"が"})) return front.size() > 3 && front.back() == U'、' && one_of(front[front.size() - 2], U"りてでしいきみちえれけせめ");
        if (at(u, e, {U"の"})) { const size_t p = u.find_first_of(U"はがもをに、。", e + 1); return p != u.npos && p < e + 6 && u[p] == U'を' && has(u.substr(e + 1, p - e - 1), {U"館", U"家", U"屋敷", U"もと", U"元", U"命", U"首", U"頸"}); }
        return at(u, e, {U"と", U"を", U"に", U"へ"}) && !at(u, e, {U"とは", U"といえ", U"という", U"に関", U"について", U"には", U"にと", U"にも"}) && !has(u.substr(e, std::min(u.find_first_of(U"、。", e), u.size()) - e), {U"は", U"が", U"も"});
    };
    // アオイを警戒する水城シノ。: about the one it ends with, whom the title names
    const auto ends_with_another = [&](const U& u) {
        const auto m = who.in(u); if (m.size() != 1 || role(u, m[0].end) != OBJECT || at(u, m[0].end, {U"と", U"、", U"や"})) return false;
        size_t z = u.size(), n = 0; while (z && (u[z - 1] == U'。' || u[z - 1] == U' ')) z--;
        while (z - n > m[0].end + 1 && head.find(u.substr(z - n - 1, n + 1)) != head.npos) n++;
        const U last = u.substr(z - n, n); return n > 2 && n < 13 && z - n > m[0].end + 1 && kind(u[z - n - 1]) == HIRA && (kind(last[0]) == KANJI || kind(last[0]) == KATA) && !fact(last) && !trait(last);
    };
    // Somebody nobody asked for: 船長の大門ゴウは, Edda Fenn, their teacher.
    const auto stranger = [&](const U& l, const std::string& line) {
        size_t k = 0; if (kind(l[0]) == LATIN) { const auto w = split(wide(line)); return w.size() > 2 && capital(w[0]) && capital(w[1]) && w[0].size() > 2 && !who.in(l).size() && (w[1].back() == ',' || is(small(w[2]), {U"is", U"was", U"has"})); }
        const size_t e = l.find_first_of(U"は:：（("); if (e == l.npos || e < 3 || e > 14) return false;
        U n = l.substr(0, e); if (const size_t o = n.rfind(U'の'); o != n.npos) n = n.substr(o + 1);
        if (const U b = untitled(n); b != n && b.size() > 1 && !one_of(b[0], U"お皆両同新元前副各") && name(b) && !fact(b)) return true;  // 沖田先生は
        while (k < n.size() && kind(n[k]) == KANJI) k++;
        return k > 0 && k < 4 && n.size() - k > 1 && n.size() < 9 && !fact(n) && std::all_of(n.begin() + (long)k, n.end(), [](char32_t c) { return kind(c) == KATA; });
    };
    // On a page about several a line that names nobody goes on about the last one only if it does not turn to something of its own: 性格は, 彼は, He, but not 副長は, The old captain is.
    const auto turns = [&](const U& l, const std::string& line) {
        if (kind(l[0]) == LATIN) {
            const auto w = split(wide(line)); const U a = small(w[0]); if (is(a, {U"he", U"she", U"it", U"they", U"his", U"her", U"its", U"their", U"born", U"also", U"later"})) return false;
            size_t k = is(a, {U"the", U"a", U"an"}); if (w.size() < k + 2) return false;
            for (size_t i = k; i < w.size() && i < k + 6; i++) { if (is(small(w[i]), {U"he", U"she", U"it", U"they", U"his", U"her", U"its", U"their"})) return false; if (i > k && is(small(w[i]), {U"is", U"was", U"has", U"had", U"are", U"were"})) { U n; for (size_t j = k; j < i; j++) n += (n.empty() ? U"" : U" ") + w[j]; return !fact(small(n)); } }
            return capital(w[0]) && capital(w[1]);
        }
        const size_t stop = l.find_first_of(U"。、「『"), e = l.find_first_of(U"は：:"); if (e == l.npos || e < 1 || e > 16 || stop < e) return false;
        if (l[e] == U'は' && e > 1 && one_of(l[e - 1], U"にでとへ")) return false;  // 強い相手には, 戦いでは: not who
        U n = l.substr(0, e); if (const size_t o = n.rfind(U'の'); o != n.npos && o + 1 < n.size()) n = n.substr(o + 1);
        return !fact(n) && !n.starts_with(U"彼") && !is(n, {U"本人", U"自身", U"自分", U"実は", U"実", U"元", U"普段", U"今", U"現在", U"後に", U"当時", U"最近", U"もと", U"当初", U"趣味", U"特技", U"声", U"髪", U"目", U"背", U"身", U"武器", U"家族", U"職業", U"好物", U"苦手", U"体", U"年", U"歳", U"口癖"});
    };
    // 兄は, Her father, where another one asked for is of the same family: he may be meant.
    const bool family = mine != NONE && std::any_of(who.whole.begin(), who.whole.end(), [&](const U& n) { const U& m = who.whole[mine]; if (n == m || n.size() < 3 || m.size() < 3) return false; if (kind(m[0]) != LATIN) return kind(m[1]) == KANJI && n.substr(0, 2) == m.substr(0, 2); const auto a = split(n), b = split(m); return a.size() > 1 && b.size() > 1 && a.back() == b.back(); });
    const auto kin = [](U l) { for (const U p : {U"his ", U"her ", U"their "}) if (l.starts_with(p)) { l.erase(0, p.size()); return at(l, 0, {U"brother", U"sister", U"father", U"mother", U"son ", U"daughter", U"wife", U"husband"}); } for (const U k : {U"兄", U"弟", U"姉", U"妹", U"父", U"母", U"息子", U"娘", U"妻", U"夫"}) if (l.starts_with(k)) return at(l, k.size(), {U"は", U"が", U"も", U"の"}); return false; };
    // A page with an entry for each: the headings beside theirs are of others, whose part is not wanted.
    std::set<size_t> entries; for (auto& e : excerpts) { std::stringstream in(e); for (std::string l; std::getline(in, l);) if (const size_t k = l.find_first_not_of('#'); k && k != l.npos && !who.in(Namer::low(l)).empty()) entries.insert(k); }
    // ## 大門ゴウ(だいもん), 大門ゴウは: somebody nobody asked for. 最終巻で生存 does not say who.
    const auto another = [&](const U& u) {
        const size_t b = std::min(u.find_first_not_of(U"#*-・ \t"), u.size()); const bool heading = u.starts_with(U"#"); size_t e = heading ? u.find_first_of(U"(（", b) : u.find_first_of(U"はが", b);
        if (!heading && (e == u.npos || e < b + 3 || e > b + 15)) return false;
        U t = u.substr(b, e == u.npos ? e : e - b); if (const size_t q = t.find_last_of(U":："); heading && q != t.npos && q + 1 < t.size()) t.erase(0, q + 1); while (!t.empty() && t.back() == U' ') t.pop_back();
        return !t.empty() && who.in(u).empty() && (heading || kind(t.back()) == KANJI || kind(t.back()) == KATA || t.back() == U'」' || t.back() == U'』') && !has(t, {U"、", U"。", U"その", U"で", U"は", U"が"}) && name(t) && !fact(t) && !trait(t);
    };
    const U page = head.substr(0, head.find_first_of(U"|｜")); bool others = page.size() < head.size() && !has(page, {U"登場人物", U"キャラ", U"一覧", U"まとめ"}) && another(U"# " + page); for (auto& e : excerpts) { std::stringstream in(e); for (std::string l; !others && std::getline(in, l);) others = another(Namer::low(l)); }
    for (const std::string& e : excerpts) {
        std::vector<std::string> to(names.size()); std::string none, left; std::vector<size_t> now, last; if (mine != NONE) base = {mine};
        now = last = base; size_t level = 99; bool foreign = false;  // foreign: beneath the heading of somebody else
        const auto give = [&](const std::string& l, const std::vector<size_t>& l_of) { for (size_t k : l_of) to[k] += l + "\n"; if (l_of.empty() && !foreign) none += l + "\n", left += l + "\n"; last = l_of; };  // left: none, and where something is missing
        std::vector<std::string> lines; { std::stringstream in(e); for (std::string l; std::getline(in, l);) {
            std::vector<std::string> part{""}; bool apart = false;  // a sentence about another one stands by itself, also in the middle of what is said of him
            for (size_t b = 0, z; b < l.size(); b = z) { z = l.find("。", b); z = z == l.npos ? l.size() : z + 3; const std::string x = l.substr(b, z - b); if (ends_with_another(Namer::low(unlinked(x)))) { part.push_back(x); part.push_back(""); apart = true; } else part.back() += x; }
            if (!apart) lines.push_back(l); else for (auto& x : part) if (!x.empty()) lines.push_back(x);
        } }
        for (size_t i = 0; i < lines.size(); i++) {
            const std::string& l = lines[i]; const U u = Namer::low(unlinked(l)); if (u.empty()) { give(l, last); continue; }
            if (u == U"..." || u == U"…") { if (foreign) left += "...\n"; give(l, last); now = base; level = 99; foreign = false; continue; }
            std::vector<Naming> m = who.in(u); size_t lead = 0; while (lead < u.size() && kind(u[lead]) == OTHER && !one_of(u[lead], U"「『\"“")) lead++;
            for (const U w : {U"一方、", U"一方で、", U"また、", U"そして、", U"なお、", U"次に、", U"さらに、", U"しかし、", U"ちなみに、"}) if (u.compare(lead, w.size(), w) == 0) lead += w.size();
            if (const size_t marks = l.find_first_not_of('#'); marks && marks != l.npos) {
                const auto s = several(m); if (s.size() == 1 && mine == NONE && std::all_of(m.begin(), m.end(), [&](const Naming& x) { return at(u, x.end, {U"と"}) && !at(u, x.end, {U"とは"}); })) { now.clear(); level = marks; foreign = true; }  // アオイと戦い: a part about somebody else
                else if (!s.empty()) { if (now != s || foreign || marks < level) level = marks; now = s; foreign = false; }  // ### アオイの特徴 inside of his part: what is beside it is his, too
                else if (mine == NONE && entries.count(marks) && marks <= level) { now.clear(); foreign = true; level = marks; }
                else if (marks < level && level != 99) { now = base; level = 99; foreign = false; }
                give(l, now); continue;
            }
            const auto put = [&](const std::string& t, const std::vector<size_t>& s) { give(t, s); }; const bool under = mine != NONE || level != 99; const std::vector<size_t> of = mine != NONE ? std::vector<size_t>{mine} : now;
            if (const size_t z = table_end(lines, i); z > i) { sort_table({lines.begin() + (long)i, lines.begin() + (long)z}, who, of, under, put); last = now; i = z - 1; continue; }
            if (const size_t z = sort_list(lines, i, who, of, under, put); z > i) { last = now; i = z - 1; continue; }
            // What somebody says names whom he speaks to.
            if (const auto said = [&] { std::vector<Naming> r; for (auto& x : m) { int open = 0; for (size_t k = 0; k < x.at; k++) open += one_of(u[k], U"「『“") - one_of(u[k], U"」』”"); if (open <= 0) r.push_back(x); } return r; }(); !said.empty() || !now.empty()) m = said;
            if (const size_t c = Namer::calls(u, lead); c && m.empty() && lead + c < u.size() && one_of(u[lead + c], U"はが:：")) if (const size_t k = mine != NONE ? mine : now.size() == 1 ? now[0] : NONE; k != NONE) who.also(Namer::one_name(u, lead + c), k);
            if (ends_with_another(u)) { give(l, {}); if (level == 99 && mine == NONE) now.clear(); continue; }
            const auto s = several(m); std::vector<size_t> to_whom = now; bool label = u.size() < 24 && lead && (u.back() == U'】' || u.ends_with(U"**"));
            if (label && s.empty()) { const U t = bare(u.substr(lead, u.size() - lead - 1)); const size_t c = t.find_first_of(U":："); label = c == t.npos ? !has(t, {U"で", U"は", U"が", U"を"}) : !is(t.substr(0, c), {U"cv", U"声優", U"声", U"演"}) && !fact(t.substr(0, c)); }  // **CV：石田彰**, **最終巻で生存**: nobody's heading
            size_t subject = NONE; bool sure = false;
            if (!m.empty()) if (const U front = u.substr(lead, m[0].at > lead ? m[0].at - lead : 0), after = u.substr(m[0].end); front.size() < (front.empty() || kind(front[0]) != LATIN ? 13 : 26) && !has(front, {U"。", U"、", U"「", U". ", U", ", U"と", U"は", U"が"}))
                { sure = role(u, m[0].end) == TOPIC || (front.empty() && kind(u[m[0].at]) == LATIN && at(u, m[0].end, {U" "}) && !at(u, m[0].end, {U" and ", U" or ", U" with "})); if (sure || (label && role(u, m[0].end) != OBJECT)) subject = m[0].who; }
            if (subject != NONE && s.size() > 1 && at(u, m[0].end, {U"("}) == false && at(u, m[0].end, {U",", U" and "})) subject = NONE;  // A, B and C
            if (label && s.empty() && mine == NONE && !now.empty() && !fact(bare(u.substr(lead, u.size() - lead - 1)))) { now.clear(); foreign = true; give(l, now); continue; }
            if (mine != NONE) { if (subject != NONE && subject != mine) to_whom = {subject}; else if (m.empty() && ((family && kin(u.substr(lead))) || stranger(u.substr(lead), l))) to_whom.clear(); else to_whom = {mine}; }
            else if (s.size() == 1 && (now == s || now.empty()) && unnamed(u, m[0])) { to_whom.clear(); if (level == 99) now.clear(); }
            else if (subject != NONE) { to_whom = {subject}; if (!foreign) now = to_whom; }  // under the heading of somebody else only this line
            else if (!s.empty()) { if (now.empty()) { std::vector<Naming> l; for (auto& x : m) if ((role(u, x.end) != OBJECT || s.size() > 1) && !other_topic(u, m, x.at)) l.push_back(x); to_whom = several(l); if (to_whom.size() == 1 && m[0].at < 13 && !foreign) now = to_whom; } }
            else if (stranger(u.substr(lead), l) || (lead < u.size() && turns(u.substr(lead), l))) { now.clear(); to_whom.clear(); }
            // A line that is about others of them only is not his whose page or part it stands in. ハルトを or アオイの弟子 may well be said of him.
            if (!to_whom.empty() && std::none_of(s.begin(), s.end(), [&](size_t k) { return std::find(to_whom.begin(), to_whom.end(), k) != to_whom.end(); })) {
                std::vector<Naming> l; for (auto& x : m) if (role(u, x.end) != OBJECT && !other_topic(u, m, x.at)) l.push_back(x);
                if (const auto about = several(l); !about.empty()) { to_whom.clear(); if (s.size() == 1) to_whom = about; }
            }
            // 柚木カリンは…ユズっちと呼ばれる: from here on カリン is she.
            if (s.size() == 1 && has(u, {U"と呼ばれ", U"と呼ぶ", U"あだ名", U"愛称", U"通称", U"本名", U" called ", U"known as", U"nickname"}) && m[0].at > lead) {
                const size_t z = kind(u[lead]) == LATIN ? u.find(U',') : u.find(U'は'); if (z != u.npos && z > lead + 1 && z < m[0].at && z - lead < 24) { const U n = u.substr(lead, z - lead); const auto w = split(n); if (name(n) || w.size() > 1) { who.forms.push_back({n, s[0]}); who.parts(n, s[0]); } }
                if (mine == NONE) now = to_whom = {s[0]};
            }
            give(l, to_whom);
        }
        const auto any = [](const std::string& t) { std::stringstream in(t); for (std::string l; std::getline(in, l);) if (!l.empty() && l[0] != '#' && l != "..." && l.find_first_not_of("|-: \t") != l.npos) return true; return false; };
        for (size_t k = 0; k < names.size(); k++) if (any(to[k])) r.of[k].push_back(to[k]);
        if (any(none)) r.nobody.push_back(none);
        // On a page that speaks of others, too, 「…アオイとの対決に敗れる。」 behind a gap has no owner whom anybody could find: shown, it would be given to one of them all the same.
        std::string clear; bool gap = others; std::stringstream in(left); for (std::string l; std::getline(in, l);) {
            const U u = Namer::low(l); const auto m = who.in(u); const bool other = another(u);
            if (l.starts_with("...") || l.starts_with("…")) gap = others; else if (!m.empty() ? u.starts_with(U"#") : other) gap = false;
            else if (gap && !u.starts_with(U"#") && l.find_first_not_of(" \t\r") != l.npos && l[0] != '|' && !has(u, {U"どちらも", U"両者", U"両方", U"二人", U"2人", U"3人", U"三人", U"ふたり", U"それぞれ", U"both", U"each"}) && std::all_of(m.begin(), m.end(), [&](const Naming& x) { return role(u, x.end) == OBJECT || at(u, x.end, {U")", U"）"}) || unnamed(u, x); })) continue;
            else if (!m.empty() && m[0].at < 4 && role(u, m[0].end) == TOPIC) gap = false;
            clear += l + "\n";
        }
        if (any(clear)) r.shown.push_back(clear);
    }
    return r;
}

}  // namespace mk
