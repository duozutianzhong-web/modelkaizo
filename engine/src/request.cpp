#include "request.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <initializer_list>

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
    return trait(s) || (s.size() > 1 && ends(s, {U"速度", U"速さ", U"強さ", U"年数", U"両数", U"台数", U"本数", U"個数", U"駅数", U"者数", U"員数", U"画素数", U"定員", U"人員", U"総数", U"回数", U"開始年", U"開始日", U"頂年", U"立年", U"造年", U"成年", U"業年", U"売年", U"場年", U"業日", U"売日", U"立日", U"製造", U"会社", U"メーカー", U"出力", U"馬力", U"燃費", U"電圧", U"寸法", U"車両長", U"全長", U"全高", U"全幅", U"車幅", U"体長", U"体高", U"寿命", U"生息地", U"原産地", U"産地", U"所在地", U"所在国", U"本社", U"首都", U"公用語", U"言語", U"通貨", U"宗教", U"標高", U"水深", U"流域", U"密度", U"融点", U"沸点", U"分子量", U"濃度", U"温度", U"湿度", U"売上高", U"売上", U"利益", U"資本金", U"株価", U"時価総額", U"社長", U"代表者", U"創業者", U"設計者", U"開発者", U"発明者", U"入場料", U"使用料", U"年収", U"給料", U"区間", U"停車駅", U"所要時間", U"保証", U"色", U"素材", U"材質", U"対応OS", U"解像度", U"タイプ", U"属性", U"種族値", U"進化先", U"番号", U"型番", U"居城", U"家紋", U"官位", U"正室", U"側室", U"子孫", U"必殺技", U"決め台詞", U"教訓", U"段位", U"師匠", U"弟子", U"担当", U"声域", U"仕事", U"作品", U"受賞歴", U"戦い", U"生没年", U"人口密度", U"長所", U"短所", U"利点", U"欠点"}));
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
bool gathers(const std::string& s) { for (const char* w : {"まとめ", "設定", "整理", "一覧", "プロフィール", "profile", "summar", "Summar"}) if (s.find(w) != s.npos) return true; return false; }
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

}  // namespace mk
