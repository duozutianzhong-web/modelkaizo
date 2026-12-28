#include "answer.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <regex>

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

size_t sentence_end(const std::string& said, size_t from) {
    const auto ends = [&](size_t i) { if (i < said.size() && (said[i] == '\n' || ((said[i] == '.' || said[i] == '!' || said[i] == '?') && (i + 1 == said.size() || said[i + 1] == ' ' || said[i + 1] == '\n')))) return 1; for (const char* c : {"。", "！", "？", "」", "』"}) if (!said.compare(std::min(i, said.size()), 3, c)) return 3; return 0; };
    size_t last = said.find_last_not_of(" \n", from ? from - 1 : 0); if (!from || last == said.npos || said.find('\n', last) < from) return from;
    while (last && (said[last] & 0xC0) == 0x80) last--;
    if (ends(last)) return from;
    for (size_t i = from; i < said.size(); i++) if (int n = ends(i)) { if (said[i] == '\n') return i; for (i += n; (n = ends(i)) == 3; i += n) {} return i; }
    return from;
}

size_t preface(const std::string& said, bool asked) {
    static const std::regex plain[] = {  // no story speaks so of itself, or hardly ever
            std::regex("(前|元|最初|今まで|さっき)の(版|物語|話では)|前回(は|の)|(previous|earlier|first|last) (version|draft)", std::regex::icase), std::regex("(という|との|ご)指摘|つまらない、?と(いう|の)|つまらなかった|what was wrong|the problem was|felt flat", std::regex::icase),
            std::regex("主人公|読者|伏線|受動的|受け身|山場|クライマックス|結末|起承転結|語り手|protagonist|the reader|the plot", std::regex::icase), std::regex("書き直し(ます|ました)|書き直す(にあたり|ので|。)|rewrote|rewritten", std::regex::icase), std::regex("葛藤|動機|秘密として|と受け取った|motive", std::regex::icase), std::regex("人称は|字(程度|くらい|ぐらい|ほど|前後)の(短い)?(物語|小説|話)|新規に書く|設定は|(first|third) person", std::regex::icase)},
        with[] = {std::regex("(に|へ)(する|した|しました|変える|変えた|変えました)(。|$)|ことに(する|した|しました)|据え(直す|直した|る)|軸に|を(?:(?!。)[^\\n]){1,60}に使う|i('ve| have)? (changed|made|gave)", std::regex::icase), std::regex("今回は|今度は|新しい版|this time", std::regex::icase), std::regex("秘密(（(?:(?!）)[^\\n]){1,60}）)?は(?:(?!。)[^\\n])*だけ(が知|の(もの|秘密))|(なかった|単調だった|だった)(ので|ため|から)|because", std::regex::icase)};
    static const std::regex item("^\\s*([0-9]+(\\.|．|、|\\))|[-*]|・|(一|二|三|四|五|六)(つ|つ目)?(、|は))");
    const auto count = [](const auto& l, const std::string& x) { return std::count_if(std::begin(l), std::end(l), [&](const std::regex& r) { return std::regex_search(x, r); }); };
    // Scenes that are announced and then counted: a plan, and so is all before it.
    static const std::regex scenes("(場面|構成|シーン)は(?:(?!。)[^\\n]){0,24}(つ|幕|部|段|場面)|(three|four|five|six) scenes", std::regex::icase), first("(^|\n|。|:|：|\\s)(一つ(目)?(、|は|：)|一、|1(\\.|．|、|\\)))"), second("(\n|。|\\s)(二つ(目)?(、|は|：)|二、|2(\\.|．|、|\\)))"),
        on("争点|(最初|最後|冒頭|終盤|次)の場面(に|で|は|を)|(に|へ)持っていく|設定は|語り手|前の版|伏線|結末|読者|人称");
    size_t counted = 0; for (size_t at = 0, lines = 0; at < said.size() && at < 4000 && lines < 4;) {
        const size_t e = std::min(said.find('\n', at), said.size()); const std::string x = said.substr(at, std::min<size_t>(e - at, 3000)); if (x.starts_with("「") || x.starts_with("『")) break;
        if (std::smatch m; std::regex_search(x, m, scenes)) { const std::string y = said.substr(at + m.position(), 3000), before = x.substr(0, m.position()); const auto n = [&](const char* q) { int k = 0; for (size_t p = 0; (p = before.find(q, p)) != before.npos; p += 3) k++; return k; }; std::smatch a, b; if (std::regex_search(y, a, first) && std::regex_search(y, b, second) && a.position() < b.position() && n("「") <= n("」")) counted = std::min(e + 1, said.size()); break; }
        lines += x.find_first_not_of(" \r-*") != x.npos; at = e + 1;
    }
    size_t end = counted; for (size_t at = counted; at < said.size() && at < 12000;) {
        const size_t e = std::min(said.find('\n', at), said.size()); const std::string x = said.substr(at, std::min<size_t>(e - at, 3000)); at = e + 1;
        if (x.find_first_not_of(" \r-*") == x.npos) { if (end) end = std::min(at, said.size()); continue; }
        if (x.starts_with("「") || x.starts_with("『") || x.starts_with("\"")) break;  // a line of speech
        const auto a = count(plain, x), b = count(with, x); const bool sure = std::any_of(plain, plain + 2, [&](const std::regex& r) { return std::regex_search(x, r); });
        if (end ? !sure && !(counted && std::regex_search(x, on)) && !x.starts_with("秘密は") && !x.starts_with("秘密（") && !(a + b >= 2 && a) && !std::regex_search(x, item) : !(asked ? a && a + b >= 2 : a >= 2 && a + b >= 3)) break;
        end = std::min(at, said.size());
    }
    return end && said.size() - end >= 300 ? end : 0;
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

Answer::Answer(const Owner& who, std::string i, int question, bool a, Json o) : owner(who), id(std::move(i)), at(question), added(a), options(std::move(o)), since_(now_s()) {}

void Answer::begin() { { std::lock_guard<std::mutex> l(m_); since_ = now_s(); } tell(Json::object({{"type", "begins"}})); }
void Answer::tell(const Json& e) { { std::lock_guard<std::mutex> l(m_); if (over_) return; add(e); } changed_.notify_all(); }
void Answer::end(const Json& e) { { std::lock_guard<std::mutex> l(m_); if (over_) return; add(e); over_ = true; } changed_.notify_all(); }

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
