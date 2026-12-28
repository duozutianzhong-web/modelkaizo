#include "polish.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <regex>

namespace mk {

using namespace std::chrono;
static const char* const kDays[] = {"日", "月", "火", "水", "木", "金", "土"}, * const kEnglish[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
static bool number(char c) { return c >= '0' && c <= '9'; }

DayNames::DayNames(const std::string& his, int today) : his_(his), today_(today) {}

namespace {
struct Dated { int state = 0, year = 0, month = 0, day = 0, said = 0; size_t date = 0, at = 0, length = 0, end = 0; bool letters = false; };  // state: 0 none, 1 may become one, 2 is one
Dated dated_at(const std::string& s, size_t i) {
    Dated d; const size_t from = i; const Dated none, more{1};
    const auto digits = [&](size_t most) { int n = 0; size_t k = 0; while (i < s.size() && number(s[i]) && k <= most) n = n * 10 + (s[i++] - '0'), k++; return k && k <= most ? n : -1; };
    const auto is = [&](std::initializer_list<const char*> l) { for (const char* c : l) if (!s.compare(i, std::strlen(c), c)) { i += std::strlen(c); return 1; } else if (const size_t left = s.size() - i; left < std::strlen(c) && !s.compare(i, left, c, left)) return 2; return 0; };
    const auto space = [&] { while (i < s.size() && s[i] == ' ') i++; };
    int n = digits(4); if (i == s.size()) return more; if (n < 0) return none;
    if (n > 999) { d.year = n; space(); if (const int k = is({"年", "-", "/"}); k != 1) return k ? more : none; space(); n = digits(2); if (i == s.size()) return more; }
    d.month = n; space(); if (const int k = d.year ? is({"月", "-", "/"}) : is({"月", "/"}); k != 1) return k ? more : none;
    space(); d.day = digits(2); if (i == s.size()) return more; space(); if (is({"日"}) == 2) return more;
    d.date = i - from; if (is({"**"}) == 2) return more; space(); const int open = is({"（", "("}); if (open == 2 || i == s.size() || (!open && is({"・"}) == 2) || i == s.size()) return more;
    d.at = i; d.said = -1; for (int k = 0; k < 7; k++) { if (!s.compare(i, 3, kDays[k])) d.said = k, i += 3; if (d.said >= 0) break; }
    if (d.said >= 0) {
        if (i == s.size()) return more; const size_t name = i; const int k = is({"曜"}); if (k == 2) return more; if (!open && !k) return none; if (k && is({"日"}) == 2) return more;
        if (open) { if (const int z = is({"）", ")", "・", "、", "祝"}); z != 1) return z ? more : none; }
        d.length = 3; d.end = name;
    } else {
        size_t e = i; while (e < s.size() && std::isalpha((unsigned char)s[e])) e++; if (!open || e == i) return s.size() - i < 3 && i < s.size() && (unsigned char)s[i] > 0xE0 ? more : none; if (e == s.size()) return e - i < 10 ? more : none;
        for (int k = 0; k < 7; k++) if (e - i >= 3 && e - i <= std::strlen(kEnglish[k]) && !std::strncmp(s.c_str() + i, kEnglish[k], e - i)) d.said = k;
        if (d.said < 0 || s[e] != ')') return none; d.length = e - i; d.end = e; d.letters = true;
    }
    d.state = 2; return d;
}
}  // namespace

std::string DayNames::take(bool all) {
    std::string r; size_t i = 0; std::string& s = held_;
    const auto pass = [&](size_t n) { r.append(s, i, n); said_.append(s, i, n); i += n; };
    while (i < s.size()) {
        if (s[i] == '`') { size_t n = 1; while (i + n < s.size() && s[i + n] == '`') n++; if (i + n == s.size() && !all) break; if (!code_) code_ = n; else if (n >= code_) code_ = 0; pass(n); continue; }
        if (code_) { if (s[i] == '\n' && code_ < 3) code_ = 0; pass(1); continue; }
        if (s[i] == '\n') { quoted_.clear(); pass(1); continue; }
        if (quoted_.empty() ? false : !s.compare(i, quoted_.back().size(), quoted_.back())) { const size_t n = quoted_.back().size(); quoted_.pop_back(); pass(n); continue; }
        bool opens = false; for (auto& [a, b] : {std::pair{"「", "」"}, {"『", "』"}, {"“", "”"}}) if (!s.compare(i, std::strlen(a), a)) { quoted_.push_back(b); pass(std::strlen(a)); opens = true; break; }
        if (opens) continue;
        const size_t line = said_.rfind('\n') + 1; if (!number(s[i]) || !quoted_.empty() || said_.compare(line, 1, ">") == 0 || (!said_.empty() && (number(said_.back()) || std::strchr("/-.", said_.back())))) { pass(1); continue; }
        const Dated d = dated_at(s, i); if (d.state == 1 && !all && s.size() - i < 60) break; if (d.state != 2) { pass(1); continue; }
        const size_t end = d.end; const std::string whole = s.substr(i, end - i); const sys_days now{days(today_)}; const month_day md{month(d.month), day(d.day)};
        const auto put = [&](int right) { std::string to = d.letters ? kEnglish[right] : kDays[right]; if (d.letters && d.length < 4) to.resize(3); s.replace(d.at, d.length, to); pass(d.at + to.size() - i); };
        int year = d.year; if (!year) {  // of the same day where the user or a page has one, else the nearest
            static const std::regex full("([0-9]{4}) ?(?:-|/|年) ?([0-9]{1,2}) ?(?:-|/|月) ?([0-9]{1,2})"); int told = 0; for (const std::string* t : {&his_, &read_}) { for (std::sregex_iterator m(t->begin(), t->end(), full), e; m != e; ++m) if (std::stoi((*m)[2]) == d.month && std::stoi((*m)[3]) == d.day) { const int y = std::stoi((*m)[1]); told = told && told != y ? -1 : y; } if (told) break; }
            if (told < 0 || (web_ && !told) || !md.ok()) { pass(end - i); continue; }
            const int here = int(year_month_day(now).year()); if (told) year = told; else { days least = days::max(); for (int y = here - 1; y <= here + 1; y++) if (const year_month_day x = std::chrono::year(y) / md; x.ok() && abs(sys_days(x) - now) < least) least = abs(sys_days(x) - now), year = y; if (!year || sys_days(std::chrono::year(year) / md) < now) { pass(end - i); continue; } }
            static const std::regex other("(?:^|[^0-9])((?:19|20)[0-9]{2}) ?(?:年|-|/)"); const std::string near = his_ + "\n" + said_; bool another = false; if (!told) for (std::sregex_iterator m(near.begin(), near.end(), other), e; m != e; ++m) another = another || (std::stoi((*m)[1]) != year && std::stoi((*m)[1]) != here); if (another) { pass(end - i); continue; }
        }
        const year_month_day is = std::chrono::year(year) / md; if (!is.ok()) { pass(end - i); continue; } const int right = (int)weekday(sys_days(is)).c_encoding();
        if (right == d.said || read_.find(whole) != read_.npos) { pass(end - i); continue; }
        const std::string day = kDays[d.said]; if (his_.find(day + "曜") != his_.npos || his_.find("（" + day + "）") != his_.npos || his_.find("(" + day + ")") != his_.npos || his_.find(kEnglish[d.said]) != his_.npos) {
            const std::string date = std::to_string(year) + "年" + std::to_string(d.month) + "月" + std::to_string(d.day) + "日"; char b[40]; std::snprintf(b, sizeof b, "%04d-%02d-%02d", year, d.month, d.day);
            if (doubts_.find(date) == doubts_.npos) doubts_ += (doubts_.empty() ? "" : "、") + date + "は" + kDays[right] + "曜日", doubts_en_ += (doubts_en_.empty() ? "" : ", ") + std::string(b) + " is a " + kEnglish[right]; pass(end - i); continue;
        }
        put(right);
    }
    held_.erase(0, i); return r;
}
std::string DayNames::closing(bool japanese) const { return doubts_.empty() ? "" : japanese ? "\n\n※" + doubts_ + "です。日付と曜日のどちらが正しいか、確かめてください。" : "\n\nNote: " + doubts_en_ + ". Please check which is right, the date or the weekday."; }

bool NoteOffers::spoken_of(const std::string& question) {
    static const std::regex notes("ノート|メモ|日記|記録|控え|obsidian|書い(と|て)(い|お)|書いと|残し(と|て)|残そ|保存|覚え(と|て)|\\b(notes?|save|remember|write (it|this|that) down|diary|journal)\\b", std::regex::icase); return std::regex_search(question.substr(0, 4000), notes);
}
std::string NoteOffers::take(bool all) {
    static const std::vector<std::string> begins{"この", "これ", "こちら", "その", "以上", "上の", "必要", "よけれ", "よろし", "もし", "ノート", "メモ", "「", "なお", "今回", "いま", "今", "完成", "Would you like", "Shall I", "Should I", "Do you want", "Want me to", "If you"};
    static const std::regex offer("^.*(ノート|メモ).*(保存|追記|記録|残|書|まとめ|追加|入れ|登録|メモ|を作).*(ましょうか|ますか|とく|とこうか|おこうか|ようか|でしょうか|ですか)(？|\\?|。)?$|^(Would you like|Shall I|Should I|Do you want|Want me to|If you).*\\bnotes?\\b.*[?.]$"),
        nothing("^.{0,30}ノート.*(なかった|ありません|見つから|見当たら|無かった|無く|なく).*(ので|ため|から|が、|けど).*(書|作|考え|お話|まとめ|用意).*。$"), asks("(追記|保存|記録|残|作る).*(ください|教えて|ますか|ましょうか|選べ).*$");
    std::string r; size_t i = 0; const std::string& s = held_;
    const auto pass = [&](size_t n) { if (n) { r += blank_; blank_.clear(); r.append(s, i, n); i += n; begun_ = true; } };
    const auto end_of = [](const std::string& l) { size_t e = l.npos; for (const char* c : {"。", "？", "！", "?"}) if (const size_t p = l.find(c); p != l.npos) e = std::min(e, p + std::strlen(c)); return e; };
    while (i < s.size()) {
        if (s[i] == '\n' && (dropped_ || !line_)) { if (dropped_ && start_) i++; else pass(1); dropped_ = false; line_ = true; continue; }
        const size_t eol = s.find('\n', i); const bool whole = eol != s.npos || all; const std::string l = s.substr(i, eol == s.npos ? s.npos : eol - i);
        if (line_) {
            if (!whole && l.size() < 3 && (!code_ || l.find_first_not_of('`') == l.npos)) break;  // ``` or ---
            if (l.starts_with("```")) code_ = !code_;
            if (!code_ && begun_ && l.find_first_not_of(" -") == l.npos) { if (!whole) break; blank_ += l + (eol == s.npos ? "" : "\n"); i += l.size() + (eol != s.npos); continue; }
            line_ = false; sentence_ = start_ = true; point_ = !code_ && begun_ && (l.starts_with("- ") || l.starts_with("* ")); if (point_) { blank_ += l.substr(0, 2); i += 2; continue; }
        }
        if (code_) { pass(l.size()); continue; }
        size_t e = end_of(l);
        if (sentence_) {
            const bool first = opening_ && !begun_ && (l.starts_with("ノート") || l.starts_with("メモ") || l.starts_with("「") || (!whole && l.size() < 9 && std::string("ノート").starts_with(l)));
            const bool may = begun_ && std::any_of(begins.begin(), begins.end(), [&](auto& b) { return l.starts_with(b) || (!whole && b.starts_with(l)); });
            if (first || may || dropped_) {
                if (e == l.npos && !whole && l.size() < 240) break;
                const std::string x = l.substr(0, e); if (first ? std::regex_match(x, nothing) : dropped_ && !may ? std::regex_search(x, asks) : x.starts_with("「") <= (x.find("」") != x.npos) && std::regex_match(x, offer)) {
                    size_t n = i + x.size(); while (n < s.size() && (s[n] == ' ' || !s.compare(n, 3, "　"))) n += s[n] == ' ' ? 1 : 3;
                    const bool last = first && s.find_first_not_of(" \n", n) == s.npos; if (last && !all) break;  // it is all there is to say, perhaps
                    if (!last) { i = n; if (first) { while (i < s.size() && s[i] == '\n') i++; opening_ = false; line_ = true; } else { if (point_) blank_.erase(blank_.rfind('\n') + 1); dropped_ = true; } point_ = false; continue; }
                }
            }
        }
        dropped_ = point_ = start_ = false; sentence_ = e != l.npos; pass(e == l.npos ? l.size() : e);
    }
    held_.erase(0, i); if (all && !begun_) { r += held_; held_.clear(); } return r;
}

}  // namespace mk
