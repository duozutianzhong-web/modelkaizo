#include "answer.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <regex>
#include <set>
#include <sstream>

#include "platform.h"

namespace mk {

int repeated(const std::vector<int>& t, int asked) {
    for (size_t p = 1; p <= std::max<size_t>(8, t.size() / 6); p++) {
        size_t n = std::min(p, t.size()); while (n < t.size() && t[t.size() - 1 - n] == t[t.size() - 1 - n + p]) n++;
        if (n >= std::max(p > 8 ? std::max<size_t>(2 * kRepeated, 6 * p) : kRepeated, asked ? (asked + 5) * p : 0)) { const auto numbers = std::count(t.end() - p, t.end(), kNumber); return numbers && (p <= 8 || (numbers == 1 && n < size_t(kInRows))) ? 0 : (int)(n - p); }  // counting, or a form with numbered lines
    }
    return 0;
}

bool numbers_line(const std::string& said, size_t at, std::string_view piece) {
    if (piece.empty() || piece.find_first_not_of("0123456789") != piece.npos) return false;
    while (at && std::strchr(" *#-0123456789", said[at - 1])) at--;
    return !at || said[at - 1] == '\n';
}

int times_asked(const std::string& question) {
    static const std::regex number("([0-9]{1,4}|(?:０|１|２|３|４|５|６|７|８|９){1,4}|(?:一|二|三|四|五|六|七|八|九|十|百|千){1,7}) ?(?:回|度|個|つ|行|本|枚|匹|人|連|x\\b|(?:times|lines|rows|copies|items)\\b)|(?:\\bx|×) ?([0-9]{1,4})", std::regex::icase),
        again("繰り?返|くり返|くりかえ|リピート|連呼|\\b(repeat|repeatedly|over and over|again and again|forever)\\b", std::regex::icase);
    const std::string q = question.substr(0, 4000); int most = std::regex_search(q, again) ? 50 : 0;
    for (std::sregex_iterator i(q.begin(), q.end(), number), e; i != e; ++i) {
        const std::string s = (*i)[(*i)[1].matched ? 1 : 2]; int all = 0, now = 0;
        for (size_t k = 0; k < s.size(); k += s[k] & 0x80 ? 3 : 1) {
            static const std::vector<std::string> wide{"０", "１", "２", "３", "４", "５", "６", "７", "８", "９"}, kanji{"", "一", "二", "三", "四", "五", "六", "七", "八", "九"};
            const std::string c = s.substr(k, s[k] & 0x80 ? 3 : 1); const auto of = [&](auto& l) { const auto x = std::find(l.begin(), l.end(), c); return x == l.end() ? -1 : int(x - l.begin()); };
            if (c == "十" || c == "百" || c == "千") all += std::max(now, 1) * (c == "十" ? 10 : c == "百" ? 100 : 1000), now = 0;
            else now = now * 10 + (c.size() == 1 ? c[0] - '0' : std::max(of(wide), of(kanji)));
        }
        most = std::max(most, std::min(all + now, 1000));
    }
    return most;
}

bool in_rows(const std::string& said) {
    bool code = false, table = false;
    for (size_t p = 0, e; p < said.size(); p = e + 1) {
        e = std::min(said.find('\n', p), said.size()); const size_t a = said.find_first_not_of(" \t", p); if (a >= e) continue;
        if (!said.compare(a, 3, "```") || !said.compare(a, 3, "~~~")) code = !code;
        table = said[a] == '|';
    }
    return code || table;
}

// Its sentences outside of programs and tables, without the marks of a list, and where each begins.
static std::vector<std::pair<size_t, std::string>> sentences(const std::string& said) {
    std::vector<std::pair<size_t, std::string>> r; bool code = false;
    for (size_t p = 0, e; p < said.size(); p = e + 1) {
        e = std::min(said.find('\n', p), said.size()); size_t a = said.find_first_not_of(" \t", p); if (a >= e) continue;
        if (!said.compare(a, 3, "```") || !said.compare(a, 3, "~~~")) { code = !code; continue; } if (code || said[a] == '|' || said[a] == '#') continue;
        for (size_t i = a; i < e; i++) {
            const int n = !said.compare(i, 3, "。") || !said.compare(i, 3, "！") || !said.compare(i, 3, "？") ? 3 : std::strchr(".!?", said[i]) && (i + 1 == e || said[i + 1] == ' ' || (i > a && (unsigned char)said[i + 1] >= 'A' && !std::isdigit((unsigned char)said[i - 1]) && std::isupper((unsigned char)said[i + 1]))) ? 1 : 0;
            if (!n && i + 1 < e) continue;
            const size_t z = n ? i + n : e; size_t b = a; while (b < z && std::strchr(" \t*->0123456789.)", said[b])) b++; if (z > b) r.push_back({b, said.substr(b, z - b)}); a = z; i = z - 1;
        }
    }
    return r;
}

size_t goes_round(const std::string& said) {
    constexpr size_t kLast = 12; auto l = sentences(said); std::erase_if(l, [](auto& x) { return x.second.size() < 12; }); if (l.size() < 4 * kLast / 2) return said.npos;
    std::unordered_map<std::string, int> n; for (auto& x : l) n[x.second]++;
    size_t first = l.size() - kLast; if (n[l.back().second] < 4 || std::count_if(l.begin() + first, l.end(), [&](auto& x) { return n[x.second] >= 4; }) + 1 < (int)kLast) return said.npos;
    for (size_t i = first, miss = 0; i-- > 0 && miss < 3;) if (n[l[i].second] > 1) first = i, miss = 0; else miss++;
    return l[first].first;
}

static bool only_announces(const std::string& sentence) {
    static const std::regex en("^((ok|okay|now|first|next|then|so|alright|great|good|also|and),? )*(let me|let's|i('ll| will| am going to|'m going to| need to| should)) ((now|first|then|also|just|quickly) )*(read|check|look|fix|test|run|re-?run|search|write|create|start|verify|see|do|open|try|build|update|examine|review|find|implement|make|add|rewrite|begin|proceed|continue|go)\\b", std::regex::icase),
        ja("^(では|それでは|まず|次に|つぎに|これから|今から|いまから|さっそく|早速|続けて|続いて|最初に|はじめに)[^\n]*(読み|確認し|調べ|作り|作成し|書き|実行し|テストし|修正し|直し|進め|始め|検索し|実装し|更新し|見)(ます|ましょう|ていきます|てみます)(。|！|:|：|$)");
    const std::string s = sentence.substr(0, 400); return std::regex_search(s, en) || std::regex_search(s, ja);
}
int announced(const std::string& said) { int n = 0; for (auto& x : sentences(said)) n += only_announces(x.second); return n; }
bool announces(const std::string& said) { const auto l = sentences(said); return !l.empty() && only_announces(l.back().second); }

bool said_before(const std::string& said, const std::string& last) {
    const auto trimmed = [](const std::string& s) { const size_t a = s.find_first_not_of(" \t\r"), e = s.find_last_not_of(" \t\r"); return a == s.npos ? std::string() : s.substr(a, e - a + 1); };
    std::set<std::string> had; { std::istringstream in(last); for (std::string l; std::getline(in, l);) had.insert(trimmed(l)); }
    size_t all = 0, same = 0, n = 0; std::istringstream in(said); for (std::string l; std::getline(in, l);) if (l = trimmed(l); l.size() > 12) { all += l.size(); if (had.count(l)) same += l.size(), n++; }
    return n >= 4 && same >= 500 && same * 10 >= all * 8;
}
std::string leaves_open(const std::string& said, bool missed) {
    static const std::regex misses("(満た|達成|実現|叶え|届)[^\\n]{0,9}(には|ためには|ために必要)|(達成|実現|満た|叶|届|沿|合い|合って|合わ)[^\\n]{0,12}ません(?!でした)|(達成|実現|満た|叶|届|沿|合い|合って|合わ)[^\\n]{0,12}ない(。|$)|(does not|do not|cannot|can't|doesn't) (meet|reach|achieve|fulfil)", std::regex::icase);
    static const std::regex goal("目標|目的|要望|要件|希望|依頼|頼まれ|(^|[^a-z])(goal|request|requirements?)([^a-z]|$)", std::regex::icase), lacks("(には|ために(は)?|ためには)(、|,)?.*(追加|更新|変更|修正|作成|用意|書き換え|書き直|書き足|分け)[^\n]{0,24}(必要(が|です|だ)|しなければ|(し)?てください)|(need|have|has|must)( to)?( be)? (add|updat|chang|writ|rewrit|creat|mend|extend)", std::regex::icase),
        own("ファイル|スクリプト|説明|手順|構成|コード|セクション|テスト|\\.(md|sh|yml|yaml|py|js|html|json|toml|conf|txt)|(^|[^a-z])(files?|script|section|code|tests?|instructions)([^a-z]|$)", std::regex::icase), his("契約|購入|加入|支払|料金|同意|登録|申し込|アカウント|(^|[^a-z])(buy|pay|purchase|subscribe|sign up|account)([^a-z]|$)", std::regex::icase);
    for (auto& [at, whole] : sentences(said)) { const std::string s = whole.substr(0, 600); if (std::regex_search(s, goal) && std::regex_search(s, lacks) && std::regex_search(s, own) && !std::regex_search(s, his)) return s;
        const size_t head = missed ? said.rfind("\n#", at) : said.npos; const std::string over = head == said.npos ? "" : said.substr(head + 1, std::min<size_t>(said.find('\n', head + 1) - head - 1, 300));
        if (missed && std::regex_search(s, misses) && (std::regex_search(s, goal) || std::regex_search(over, goal))) return s; }
    return "";
}

size_t sentence_end(const std::string& said, size_t from) {
    const auto ends = [&](size_t i) { if (i < said.size() && (said[i] == '\n' || ((said[i] == '.' || said[i] == '!' || said[i] == '?') && (i + 1 == said.size() || said[i + 1] == ' ' || said[i + 1] == '\n')))) return 1; for (const char* c : {"。", "！", "？", "」", "』"}) if (!said.compare(std::min(i, said.size()), 3, c)) return 3; return 0; };
    size_t last = said.find_last_not_of(" \n", from ? from - 1 : 0); if (!from || last == said.npos || said.find('\n', last) < from) return from;
    while (last && (said[last] & 0xC0) == 0x80) last--;
    if (ends(last)) return from;
    for (size_t i = from; i < said.size(); i++) if (int n = ends(i)) { if (said[i] == '\n') return i; for (i += n; (n = ends(i)) == 3; i += n) {} return i; }
    return from;
}

size_t search_before(const std::string& said, bool over) {
    static const std::regex name("^[`* ]*(web|ウェブ|ネット)_search[`* ]*(\\([^)]*\\))?[`*:{ ]*$"), titled("^(ウェブ|ネット)検索((:|：)|$)"), web("^(承知しました。|承知いたしました。|はい、)?(ウェブ|ネット)検索(を|は|の)"),
        done("^(承知しました。|承知いたしました。|はい、)?(ウェブ|ネット)検索 ?を(呼び出し|呼び|実行し|行い)(ます|ました)。?$"), of_order("物語|小説|設定|ご要望|具体的な情報"), left("(行いません|呼び出|実行し|行わ|行い|必要|スキップ|試み)"), to_user("？|\\?|どのような|ください|教えて|でしょうか"), none("^(検索せずに(、|直接)?(答え|書き?)(る|ます)|(ウェブ|ネット)検索は(行いません|必要ありません))。?$"),
        given("^[`*\"{ -]*(about|goal|queries|query)[`*\" ]*(:|：)"), asks("^[`*\"{ -]*(queries|query)[`*\" ]*(:|：)"), listed("(:|：)$"), more("^(名前|names?|ご要望|検索語)(:|：)|(について|を)(調べる|検索する)。?$|検索の結果、[^\n]*(物語|小説|情報)[^\n]*(見つかりませんでした|見つけることができませんでした)|(物語|小説|短編)を(創作|作成|執筆)し(ます|ました)。$|^<channel\\|>$"), signs("^(```(json)?|[\\[\\]{}\", ]+)$");
    const auto has = [](const std::string& x, const std::regex& r) { return std::regex_search(x, r); };
    size_t end = 0; bool head = false, list = false, asked = false; int depth = 0;
    for (size_t at = 0, next; at < said.size(); at = next) {
        const size_t e = said.find('\n', at); if (e == said.npos && !over) return 0;  // it may still become one
        next = e == said.npos ? said.size() : e + 1; std::string x = said.substr(at, std::min<size_t>((e == said.npos ? said.size() : e) - at, 3000)); while (x.ends_with(' ') || x.ends_with('\r')) x.pop_back(); x.erase(0, std::min(x.find_first_not_of(' '), x.size()));
        if (x.empty()) { list = false; if (end == at) end = next; continue; }
        const bool is = x.find("「") == x.npos && (has(x, name) || has(x, titled) || has(x, done) || has(x, none) || (has(x, web) && has(x, left) && has(x, of_order) && !has(x, to_user))), arg = has(x, given);
        if (!(is || arg || list || (depth > 0 && x[0] == '"') || ((head || arg) && has(x, signs)) || (head && has(x, more)))) return head || asked ? end : 0;
        head |= is; asked |= has(x, asks); if (arg) list = has(x, listed); for (char c : x) depth += c == '{' || c == '[' ? 1 : c == '}' || c == ']' ? -1 : 0; end = next;
    }
    return head || asked ? said.size() : 0;
}

size_t plan_before(const std::string& said) {
    static const std::regex scenes("(場面|シーン)(は|を)(?:(?!。)[^\\n]){0,24}(つ|幕|場面)|(three|four|five|six) scenes", std::regex::icase), first("(^|\n|。|:|：|\\s)(一つ(目)?(、|は|：)|一、|1(\\.|．|、|\\)))"), second("(\n|。|\\s)(二つ(目)?(、|は|：)|二、|2(\\.|．|、|\\)))"),
        item("^\\s*([0-9]+(\\.|．|、|\\))|[-*]|・|(一|二|三|四|五|六)(つ|つ目)?(、|は))"), to("^\\s*(拝啓|前略|親愛なる|みなさ(ま|ん)|皆(様|さま|さん)|dear\\b|「|『|\")|^[^\\n]{0,60}へ(。|、)?\\s*$", std::regex::icase),
        objected("(という|との)指摘は"), before("前の版の"), on("争点は|(最初|最後|冒頭|次)の場面(に|で|は)|場面は|(に|へ)持っていく|前の版の|秘密(（(?:(?!）)[^\\n]){1,60}）)?は(?:(?!。)[^\\n])*だけ(が知|のもの)"),
        of_text("争点は|の場面に持っていく|が語り手。|人称は|字(程度|くらい|ぐらい|ほど|前後)の(短い)?(物語|小説|話)を|the narrator is", std::regex::icase);  // no story says so of itself
    const auto has = [](const std::string& x, const std::regex& r) { return std::regex_search(x, r); }; const auto line = [&](size_t at) { return said.substr(at, std::min<size_t>(std::min(said.find('\n', at), said.size()) - at, 3000)); };
    const auto behind = [&](size_t at) { return std::min(said.find('\n', at), said.size() - 1) + 1; }; const auto empty = [](const std::string& x) { return x.find_first_not_of(" \r-*") == x.npos; };
    if (said.empty() || has(line(0), to)) return 0;
    size_t end = 0; bool counted = false; for (size_t at = 0, lines = 0; at < said.size() && lines < 4 && !counted; at = behind(at)) {
        const std::string x = line(at); if (x.starts_with("「") || x.starts_with("『")) break;
        if (std::smatch m; std::regex_search(x, m, scenes)) {
            const std::string y = said.substr(at + m.position(), 3000), left = x.substr(0, m.position()); const auto n = [&](const char* q) { int k = 0; for (size_t p = 0; (p = left.find(q, p)) != left.npos; p += 3) k++; return k; };
            std::smatch a, b; if (!std::regex_search(y, a, first) || !std::regex_search(y, b, second) || a.position() > b.position() || n("「") > n("」")) { if (!has(x, objected)) break; } else counted = true;
            end = behind(at);
        } else if (has(x, objected)) end = behind(at);
        lines += !empty(x);
    }
    if (!end) {  // - 場面一：雨の夕方の店。, one such line right under the other: a list of the scenes, and with it all that stands before and the line drawn below
        static const std::regex listed("^\\s*([-*]|・|[0-9]+(\\.|．|、|\\)))?\\s*(\\*\\*)?((場面|シーン|幕|scene|act)\\s*([0-9]|０|１|２|３|４|５|６|７|８|９|一|二|三|四|五|六|七|八|九|十)+|第?([0-9]|１|２|３|４|５|６|一|二|三|四|五|六|七|八|九|十)+(つ目の|の)?(場面|シーン|幕|章)|起|承|転|結)\\s*(（(?:(?!）)[^\\n]){1,60}）|\\([^)\\n]{1,60}\\))?\\s*(\\*\\*)?\\s*(：|:)\\s*(\\*\\*)?\\s*[^\\s*]", std::regex::icase);
        size_t row = 0, over = 0; for (size_t at = 0, lines = 0; at < said.size() && lines < 8 + row && at < 12000; at = behind(at)) {
            const std::string x = line(at); if (empty(x)) { if (row > 1) over = behind(at); continue; } lines++; if (has(x, listed)) row++, over = behind(at); else if (row > 1) break; else if (row || x.starts_with("「") || x.starts_with("『")) return 0;
        }
        if (row < 2) return 0;
        for (size_t at = over; at < said.size(); at = behind(at)) { const std::string x = line(at); if (!empty(x) && !has(x, on)) break; over = behind(at); }
        return said.size() - over >= 300 ? over : 0;
    }
    for (size_t at = end; at < said.size() && at < 12000; at = behind(at)) { const std::string x = line(at); if (!empty(x) && (x.starts_with("「") || x.starts_with("『") || !(has(x, on) || (counted && has(x, item))))) break; end = behind(at); }
    const std::string plan = said.substr(0, end); const bool both = has(plan, objected) && has(plan, before);
    return said.size() - end >= 300 && (both || (counted && (has(plan, of_text) || has(plan, objected) || has(plan, before)))) ? end : 0;
}
size_t told_twice(const std::string& said) {
    std::vector<std::pair<size_t, std::string>> l;
    for (size_t i = 0, n; (n = said.find('\n', i)) != said.npos; i = n + 1) { size_t a = i, b = n; while (a < b && std::strchr(" \t\r", said[a])) a++; while (b > a && std::strchr(" \t\r", said[b - 1])) b--; if (b > a) l.push_back({i, said.substr(a, b - a)}); }
    const size_t n = l.size(); size_t first = said.npos;
    for (size_t j = 0; j + 1 < n; j++) {  // the last line is line j, too
        size_t k = 0, bytes = 0; while (k <= j && j + k + 1 < n && l[j - k].second == l[n - 1 - k].second) bytes += l[n - 1 - k].second.size(), k++;
        if (k >= kSameLines && bytes >= kSameBytes) first = std::min(first, n - k);
    }
    if (first == said.npos) return first;
    const auto before = [&](size_t i) { return std::any_of(l.begin(), l.begin() + i, [&](auto& x) { return x.second == l[i].second; }); };  // it may have begun earlier, but for a line
    for (size_t i = first, miss = 0; i-- > 1 && miss < 3;) if (before(i)) first = i, miss = 0; else miss++;
    return l[first].first;
}

bool Rounds::push(int token) {
    if (round_) return true;
    last_.push_back(token); if (last_.size() < 6) return false;
    if (last_.size() > 6) last_.erase(last_.begin());
    uint64_t h = 1469598103934665603ull; for (int x : last_) h = (h ^ (uint64_t)(uint32_t)x) * 1099511628211ull, h ^= h >> 29;
    old_.push_back(seen_[h]++ >= 2); olds_ += old_.back(); if ((int)old_.size() > kRound) olds_ -= old_.front(), old_.pop_front();
    return round_ = olds_ >= kRound * 15 / 16;
}

bool CallRounds::push(int token, std::string_view piece, bool twice_is_right) {
    if (round_) return true;
    tokens_.push_back(token); if (repeated(tokens_) >= kInRows) return round_ = true;
    for (char c : piece) {
        if (c != '\n') { line_ += c; continue; }
        const size_t a = line_.find_first_not_of(" \t\r"), e = line_.find_last_not_of(" \t\r"); const std::string s = a == line_.npos ? "" : line_.substr(a, e - a + 1); line_.clear(); if (s.size() < 12) continue;
        last_.push_back(s); if (last_.size() > windows_[0].lines) last_.pop_front();
        const int n = ++seen_[s]; for (auto& w : windows_) {
            w.l.push_back(n >= w.times); w.bad += n < w.times; if (w.l.size() > w.lines) w.bad -= !w.l.front(), w.l.pop_front();
            if (w.l.size() == w.lines && w.bad <= w.misses && !(twice_is_right && w.times < 3) && std::set<std::string>(last_.end() - w.lines, last_.end()).size() > 3) round_ = true; }
    }
    return round_;
}

Answer::Answer(const Owner& who, std::string i, int question, bool a, Json o) : owner(who), id(std::move(i)), at(question), added(a), options(std::move(o)), since_(now_s()) {}

void Answer::begin() { { std::lock_guard<std::mutex> l(m_); since_ = now_s(); } tell(Json::object({{"type", "begins"}})); }
void Answer::tell(const Json& e) { { std::lock_guard<std::mutex> l(m_); if (over_) return; add(e); } changed_.notify_all(); }
void Answer::end(const Json& e) { { std::lock_guard<std::mutex> l(m_); if (over_) return; add(e); now_.clear(); over_ = true; } changed_.notify_all(); }

void Answer::add(const Json& e) {
    const std::string type = e.str("type");
    if (type == "waiting" || type == "search_waits" || type == "seeing" || type == "reading" || type == "speed") { now_ = line(e); passing_ = type != "speed"; count_++; return; }
    if (passing_) now_.clear();  // waiting, searching later, seeing and reading are over once anything else happens
    if (type != "text" && type != "think") { pieces_.push_back({"", line(e)}); return; }
    if (pieces_.empty() || pieces_.back().type != type) pieces_.push_back({type, ""});
    pieces_.back().text += e.str("delta");
}

void Answer::follow(const std::function<bool(const std::string&)>& send) {
    size_t i = 0, from = 0, seen = 0; std::unique_lock<std::mutex> l(m_);
    std::string out = line(Json::object({{"type", "chat"}, {"id", id}, {"at", at}, {"seconds", now_s() - since_}}));
    for (;;) {
        for (; i < pieces_.size(); i++, from = 0) {
            const Piece& p = pieces_[i]; if (p.type.empty()) { out += p.text; continue; }
            if (from < p.text.size()) out += line(Json::object({{"type", p.type}, {"delta", p.text.substr(from)}}));
            from = p.text.size(); if (i + 1 == pieces_.size()) break;  // it may still grow
        }
        if (seen != count_) { out += now_; seen = count_; }
        if (out.empty()) {
            if (over_) return;
            if (changed_.wait_for(l, std::chrono::seconds(kQuiet)) != std::cv_status::timeout) continue;
            out = line(Json::object({{"type", "alive"}}));
        }
        l.unlock(); const bool here = send(out); l.lock(); if (!here) return; out.clear();
    }
}

}  // namespace mk
