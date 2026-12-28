#include "copies.h"
#include "answer.h"

#include <algorithm>
#include <cstring>
#include <regex>
#include <stdexcept>

namespace mk {

namespace {
const size_t kLong = 300, kSure = 240;  // characters that are worth copying; bytes after which a beginning is no chance
const char* const kSpace = " \t\r\n";
std::string trimmed(const std::string& s, const char* of = kSpace) { const size_t a = s.find_first_not_of(of); return a == s.npos ? "" : s.substr(a, s.find_last_not_of(of) + 1 - a); }
std::string lower(std::string s) { for (char& c : s) if (c >= 'A' && c <= 'Z') c += 32; return s; }
size_t characters(const std::string& s) { return (size_t)std::count_if(s.begin(), s.end(), [](unsigned char c) { return (c & 0xC0) != 0x80; }); }
bool is_long(const std::string& s) { return characters(s) > kLong; }
struct Line { size_t at, end, next; int level = 0; std::string heading; };
std::vector<Line> lines(const std::string& s) {
    std::vector<Line> r; std::string fence; for (size_t i = 0; i < s.size();) {
        Line l; l.at = i; l.end = std::min(s.find('\n', i), s.size()); l.next = i = std::min(l.end + 1, s.size()); const std::string x = trimmed(s.substr(l.at, l.end - l.at));
        if (const size_t n = x.empty() ? 0 : std::min(x.find_first_not_of(x[0]), x.size()); n >= 3 && (x[0] == '`' || x[0] == '~')) { if (fence.empty()) fence = x.substr(0, n); else if (x[0] == fence[0] && n >= fence.size() && n == x.size()) fence.clear(); }
        else if (const size_t k = x.find_first_not_of('#'); fence.empty() && k != x.npos && k && k <= 6 && x[k] == ' ') l.level = (int)k, l.heading = lower(trimmed(x, " \t#"));
        r.push_back(l);
    }
    return r;
}
bool marked(const std::string& line) { return line.empty() || std::strchr("#|>-*+`~", line[0]) || std::isdigit((unsigned char)line[0]); }  // Markdown, not a word to the program
// "これをノートに保存して", "save this in my notes": an order, and not only a line that speaks of notes
bool wants_kept(const std::string& line) {
    static const std::regex what("ノート|メモ|日記|obsidian|保管庫|保存|記録|残し|残す|\\b(note|notes|vault|diary|save|keep)\\b"), ja("(して|しといて|とい(て|てね)|おいて|て(おいて|ください|下さい|くれ|くれる|くれますか|もらえる|もらえますか|ほしい|欲しい|ね)|入れて|残して|書いて|作って|貼って|足して|加えて|お願い(します|いたします)?|頼む|頼みます)[。．.!！?？:：、ね\\s↓]*$"),
        en("\\b(save|keep|store|put|add|copy|append|write|make)\\b.*\\b(this|following|below|above|it|that|text)\\b");
    const std::string l = lower(line); return line.size() <= 300 && !marked(line) && std::regex_search(l, what) && (std::regex_search(l, ja) || std::regex_search(l, en));
}
bool alters(const std::string& order) {  // something else than what stands there, or a part that no heading names
    static const std::regex x("直し|直す|修正|校正|訳|要約|まとめ|整え|整理|短く|簡単|変え|変更|書き換|一部|から.{1,90}まで|抜|表に|箇条|形式|英語|日本語|タグ|最初|最後|前半|後半|以外|除|"
        "\\b(fix|correct|translat\\w*|summar\\w*|shorten|rewrite|reword|format|tags?|table|list|without|except|first|last|turn|clean|change|replace)\\b"); return std::regex_search(lower(order), x);
}
bool parted(const std::string& order) { static const std::regex x("だけ|のみ|ところ|部分|章|節|\\b(only|just|part|section|chapter)\\b"); return std::regex_search(lower(order), x); }
}  // namespace

const char* const Copies::kRest = " [the program copies the rest word for word]";

std::pair<std::string, std::string> Copies::parts(const std::string& m) {
    const auto l = lines(m); const auto line = [&](size_t i) { return trimmed(m.substr(l[i].at, l[i].end - l[i].at)); }; const size_t none = l.size();
    size_t a = 0, z = none; while (a < z && line(a).empty()) a++; while (z > a && line(z - 1).empty()) z--;
    size_t from = none, to = none; for (size_t i = a; i < z && i < a + 4 && !line(i).empty(); i++) if (wants_kept(line(i))) from = i;
    if (from != none && is_long(m.substr(l[from].next))) { const std::string rest = m.substr(l[from].next); return {trimmed(m.substr(0, l[from].end)), rest.substr(std::min(rest.find_first_not_of("\r\n"), rest.size()))}; }
    for (size_t i = z; i-- > a && i + 4 >= z && !line(i).empty();) if (wants_kept(line(i))) to = i;
    if (to != none && is_long(m.substr(0, l[to].at))) { const std::string rest = m.substr(0, l[to].at); return {trimmed(m.substr(l[to].at)), rest.substr(0, rest.find_last_not_of("\r\n") + 1)}; }
    return is_long(m) ? std::pair{std::string(), m} : std::pair{m, std::string()};
}

std::string Copies::headings(const std::string& s) {
    std::string all; for (auto& x : lines(s)) if (x.level && all.size() < 1500) all += (all.empty() ? "" : ", ") + trimmed(s.substr(x.at, x.end - x.at)); return all.empty() ? "none" : all;
}
std::string Copies::named(const std::string& s) const {
    const std::string said = lower(order_.empty() ? words_.substr(0, 1000) : order_); const auto l = lines(s); const Line* best = nullptr; for (auto& x : l) if (!x.heading.empty() && said.find(x.heading) != said.npos && (!best || x.heading.size() > best->heading.size())) best = &x;
    if (!best || std::any_of(l.begin(), l.end(), [&](auto& x) { return &x != best && !x.heading.empty() && said.find(x.heading) != said.npos && (x.heading == best->heading || best->heading.find(x.heading) == x.heading.npos); })) return ""; return trimmed(s.substr(best->at, best->end - best->at));
}
std::string Copies::section(const std::string& s, const std::string& from, const std::string& to) {
    const auto l = lines(s); const auto find = [&](const std::string& name, size_t i) {
        const std::string want = lower(trimmed(name, " \t#\"'「」")); if (!want.empty()) for (const bool whole : {true, false}) for (size_t k = i; k < l.size(); k++) if (l[k].level && (whole ? l[k].heading == want : l[k].heading.find(want) != std::string::npos)) return k;
        throw std::runtime_error("there is no heading \"" + trimmed(name) + "\" in this text" + (i ? " behind the first one" : "") + ". Its headings: " + headings(s));
    };
    const size_t a = find(from, 0); if (std::count_if(l.begin(), l.end(), [&](auto& x) { return !x.heading.empty() && x.heading == l[a].heading; }) > 1) throw std::runtime_error("several headings are called \"" + trimmed(from) + "\". Name the one above it, or write the text out");
    const size_t b = to.empty() ? a : find(to, a); size_t e = b + 1; while (e < l.size() && !(l[e].level && l[e].level <= l[b].level)) e++;
    const std::string r = s.substr(l[a].at, (e < l.size() ? l[e].at : s.size()) - l[a].at); return e < l.size() ? r.substr(0, r.find_last_not_of("\r\n") + 1) : r;
}

void Copies::begin(const std::string& words, const Json& before, std::vector<File> files, size_t now) { now_ = now; words_ = words; before_ = before; files_ = std::move(files); order_ = parts(words).first; }

// Without what it says to the person before and behind the text itself.
std::string Copies::story(const Json& m) {
    const Json* l = m.find("changes"); if (!kNotesFollow) return l && m.str("text").size() < 300 ? "" : m.str("text");
    static const std::regex claims("^[^\n]*(書き直|書き換え|書き|直|変え|保存|作成|修正|変更|作り|作っ|まとめ|足|加え)(し|き)?(まし)?た(よ|ね|わ|から)?(。|！|!)?$"); std::string s = answer(m).text, r; if (s.size() < 300 && std::min(s.find("。"), s.size()) + 3 >= s.size() && std::regex_search(s, claims)) s.clear();  // it only says that it has written one
    static const std::regex saved("^(?=[^\n]*(ノート|メモ|「[^\n]*」(に|へ|として|という)))[^\n]*(保存|作成|更新|反映|追記|上書き)(し|されて|して)?(い|おき)?((ました|ます)(よ|ね)?|たよ)(。|！|!)?$");  // and behind the story, that it was
    if (const size_t e = s.find_last_not_of("\r\n") + 1, a = e ? s.rfind('\n', e - 1) : s.npos; a != s.npos && a >= 300 && e - a < 300 && s[a - 1] == '\n' && std::regex_search(s.substr(a + 1, e - a - 1), saved)) {
        s.resize(s.find_last_not_of("\r\n", a) + 1); if (s.ends_with("\n---")) s.resize(s.size() - 3); s.resize(s.find_last_not_of("\r\n") + 1);
    }
    // Before it, that it is written anew, a line across the page, and the plan it was written by.
    static const std::regex wrote("^(?:(?!。)[^\n])*((物語|小説|話|ストーリー|版|ノート)(を|に|として)(?:(?!。)[^\n]){0,90}(書き直|書き換え|変更|更新|保存|作成)|書き直|書き)(し|き|い)?(まし)?た(よ)?(。|！|!)?$"), sure("(物語|小説|話|ストーリー|版|ノート)(を|に|として)(?:(?!。)[^\n]){0,90}(書き直|書き換え|変更|更新|保存|作成)(し)?(ました|たよ)");
    const auto across = [&] { for (size_t e; s.starts_with("---") || s.starts_with("***") || s.starts_with("＊");) { e = std::min(s.find('\n'), s.size()); if (s.substr(0, e).find_first_not_of("-* \r\xEF\xBC\x8A") != s.npos) break; s.erase(0, std::min(s.find_first_not_of("\r\n", e), s.size())); } };
    if (const size_t e = s.find('\n'); e != s.npos && e < 300 && s.size() - e >= 300) if (const std::string x = trimmed(s.substr(0, e)), rest = s.substr(s.find_first_not_of("\r\n", e)); std::regex_search(x, wrote) && !x.ends_with("」") && (std::regex_search(x, sure) || rest.starts_with("---\n") || rest.starts_with("***\n") || rest.starts_with("＊\n"))) s = rest;
    across();
    if (const size_t n = (size_t)m.num("preface"); n && n < s.size() && m.str("text").starts_with(s)) s.erase(0, n); else if (const size_t n = preface(s, false)) s.erase(0, n);
    across();
    if (!l || s.size() >= 300 || m.find("version")) return s; bool follows = false;  // the program has changed notes after it, not the model
    for (const Json& c : l->a) if (const std::string a = c.str("action"); c.find("piece") || c.find("renewed")) follows = true; else if (a == "create" || a == "append") {
        std::string t = c.str("call"); for (int i = 0; i < 3; i++) t.erase(0, std::min(t.find('\n'), t.size() - 1) + 1);  // behind what is done, and where
        int lines = 0, lists = 0; for (size_t i = 0; i < t.size();) { const size_t e = std::min(t.find('\n', i), t.size()); if (e > i) lines++, lists += marked(t.substr(i, e - i)); i = e + 1; }
        if (!t.starts_with("<<") && lists * 2 <= lines && t.size() > r.size() && t.size() >= s.size()) r = t;
    }
    static const std::regex report("ノート|メモ|保存|作成|追加|新規|まとめ|記録|登録|完了|(書き|入れ|残し|おき)(まし|ておき)|\\b(notes?|saved|added|created|done)\\b"); int ends = 0; for (const char* e : {"。", "！", "？", ". "}) for (size_t p = 0; (p = s.find(e, p)) != s.npos; p++) ends++;
    return r.empty() && (follows || (ends > 1 && !std::regex_search(lower(s), report))) ? s : r;  // a very short story
}
Copies::Text Copies::answer(const Json& m) {
    static const std::regex offer("いかが|ましょうか|ますか|ください|お知らせ|お申し付け|気軽|let me know|would you like|do you want|want me to|feel free"), here("(ました|します|です|ください|こちら|どうぞ|以下|here (is|are)\\b.*|below)[。.:：!！]*$");
    Text t{"answer", m.str("text"), "", false}; std::string& s = t.text; const auto drop = [&](size_t a, size_t n, size_t cut, size_t cut_n) { const std::string x = trimmed(s.substr(a, n)); t.left += (t.left.empty() ? "" : " / ") + x; s.erase(cut, cut_n); };
    if (const size_t e = s.rfind("\n\n"); e != s.npos) if (const std::string x = lower(trimmed(s.substr(e))); x.size() < 600 && !marked(x) && x.find("」") == x.npos && x.find('\n') == x.npos && std::regex_search(x, offer)) {
        size_t c = e; const std::string rule = trimmed(s.substr(std::min(s.rfind('\n', e - 1), e), e - std::min(s.rfind('\n', e - 1), e))); if (rule == "---" || rule == "***") c = s.rfind('\n', e - 1); if (is_long(s.substr(0, c))) { drop(e, s.npos, c, s.npos); s.resize(s.find_last_not_of("\r\n") + 1); } }
    static const std::regex about("^(以上、|全部で|約)*[0-9]+ ?字[^\n]*(ました|です|ています)(。)?$");  // behind a line across the page: how long its own story is
    if (const size_t e = s.rfind("\n---\n"); e != s.npos) if (const std::string x = trimmed(s.substr(e + 5)); x.size() < 400 && x.find('\n') == x.npos && x.find("」") == x.npos && std::regex_search(x, about) && is_long(s.substr(0, e))) drop(e + 5, s.npos, e, s.npos), s.resize(s.find_last_not_of("\r\n") + 1);
    if (const size_t e = s.find("\n\n"); e != s.npos && e < 400) if (const std::string x = lower(trimmed(s.substr(0, e))); !marked(x) && x.find('\n') == x.npos && x.find("」") == x.npos && std::regex_search(x, here)) {
        size_t c = s.find_first_not_of("\r\n", e); const bool rule = !s.compare(c, 4, "---\n") || !s.compare(c, 4, "***\n"); if (rule) c = std::min(s.find_first_not_of("\r\n", c + 3), s.size()); if ((rule || s[c] == '#' || !s.compare(c, 2, "**")) && is_long(s.substr(c))) drop(0, e, 0, c); }
    return t;
}

std::vector<Copies::Text> Copies::near() const {
    std::vector<Text> r = latest(); if (wish() != PART) return r;
    std::erase_if(r, [&](Text& t) { const std::string h = named(t.text); if (h.empty()) return true; t = {t.name + ": " + h, section(t.text, h, ""), "", t.his, false}; return !is_long(t.text); }); return r;
}
std::vector<Copies::Text> Copies::latest() const {
    std::vector<Text> r; if (const auto [order, own] = parts(words_); !own.empty()) return {{"message", own, order, true}};
    size_t n = before_.a.size(); if (n && before_.a[n - 1].str("role") == "assistant" && is_long(before_.a[n - 1].str("text"))) r.push_back(answer(before_.a[n - 1]));
    if (n > 1) if (const auto [order, own] = parts(before_.a[n - 2].str("role") == "user" ? before_.a[n - 2].str("text") : ""); !own.empty()) r.push_back({"message", own, order, true});
    for (size_t i = files_.size(); i-- > 0 && r.size() < 5;) if (std::string s = files_[i].second(); is_long(s)) r.push_back({files_[i].first, std::move(s), "", true});
    return r;
}

namespace {
// Where the last words of `text` stand in `all`, once and not much further on than they are in it.
bool copied(const std::string& text, const std::string& all, bool anywhere) {
    if (text.size() < kSure) return false; size_t at = text.size() - kSure / 2; while (at < text.size() && ((unsigned char)text[at] & 0xC0) == 0x80) at++; const std::string tail = text.substr(at); const size_t p = all.find(tail);
    if (p == all.npos || (!anywhere && (all.find(tail, p + 1) != all.npos || p > at + kSure))) return false;
    size_t begun = at; for (size_t q = p; begun && q && text[begun - 1] == all[q - 1]; q--) begun--; return at - begun >= kSure / 4;  // and what stands before it, too
}
}  // namespace

void Copies::begins(Text& t, const std::string& text) {
    static const std::regex to_you("(ください|下さい|お願いします|お願い|教えて|どう思う|どうかな|ですか|ますか|[?？])[。.！!\\s]*$|\\b(please|what do you|can you|could you)\\b"), think("感想|意見|教えて|どう思|どうかな|評価|チェックし|確認し|見て(くだ|下さ|くれ|もら)|what do you think|feedback|\\b(review|check)\\b"); const size_t e = t.text.find("\n\n"); if (e == t.text.npos || e > 400 || !is_long(t.text.substr(e))) return;
    const std::string said = trimmed(t.text.substr(0, e)); if (marked(said) || text.find(said.substr(0, said.find('\n'))) != text.npos || !std::regex_search(lower(said), to_you) || (text.empty() && (t.text[t.text.find_first_not_of("\r\n", e)] != '#' || !std::regex_search(lower(said), think)))) return;
    t.left += (t.left.empty() ? "" : " / ") + said; t.text.erase(0, t.text.find_first_not_of("\r\n", e));
}

Copies::Wish Copies::wish() const {
    const auto line = [](const std::string& s) { return marked(s) || s.size() > 300 ? "" : s; }; const std::string w = trimmed(words_); std::string said = order_; if (said.size() > 1000) return OTHER;
    if (const size_t a = w.find('\n'); a != w.npos) said += "\n" + line(w.substr(0, a)) + "\n" + line(w.substr(w.rfind('\n') + 1)); return alters(said) ? OTHER : parted(said) ? PART : WHOLE;
}
bool Copies::begun(const std::string& text, const std::vector<std::string>& again) const {
    if (text.size() < kSure || text.find(kRest) != text.npos || wish() == OTHER) return false;
    const auto all = near(); return std::any_of(all.begin(), all.end(), [&](const Text& t) { return copied(text, t.text, std::find(again.begin(), again.end(), t.name) != again.end()); });
}

Copies::Copy Copies::of(const std::string& typed) const {
    const std::string s = trimmed(typed, " \t\r\n`\"'"); const auto got = [](const Text& t) { return Copy{t.name, t.text, t.left, t.his, t.whole}; };
    if (s.ends_with(kRest)) { const std::string text = s.substr(0, s.size() - std::strlen(kRest)); for (const bool anywhere : {false, true}) for (auto& t : near()) if (copied(text, t.text, anywhere)) { Text x = t; begins(x, text); return got(x); } throw std::runtime_error("this text stands nowhere in the conversation. Write it whole"); }
    if (!s.starts_with("<<") || !s.ends_with(">>") || s.find('\n') != s.npos) return {};
    std::string name = trimmed(s.substr(2, s.size() - 4)), from, to; if (const size_t c = name.find(':'); c != name.npos) { from = trimmed(name.substr(c + 1)); name = trimmed(name.substr(0, c)); if (const size_t e = from.find(".."); e != from.npos) { to = trimmed(from.substr(e + 2)); from = trimmed(from.substr(0, e)); } }
    name = trimmed(name, " \"'「」[]"); const std::string l = lower(name); Copy r;
    if (const std::string own = parts(words_).second; l == "message" && own.empty() && now_ == 1) r = {files_.back().first, files_.back().second(), "", true};
    else if (l == "message") { Text t{l, own, own.empty() ? "" : order_, true}; for (size_t i = before_.a.size(); t.text.empty() && i-- > 0;) if (before_.a[i].str("role") == "user") if (const auto p = parts(before_.a[i].str("text")); !p.second.empty()) t.text = p.second, t.left = p.first; begins(t); r = got(t); }
    else if (l == "answer") { for (const bool any : {false, true}) for (size_t i = before_.a.size(); r.text.empty() && i-- > 0;) if (const Json& m = before_.a[i]; m.str("role") == "assistant" && (any || is_long(m.str("text")))) r = got(answer(m)); }
    else for (size_t i = files_.size(); r.name.empty() && i-- > 0;) if (lower(files_[i].first) == l) r = {files_[i].first, files_[i].second(), "", true};
    if (trimmed(r.text).empty()) { std::string all; for (auto& f : files_) all += ", " + f.first; throw std::runtime_error("there is no such text to copy. There can be: message, answer" + all + ". A short text is written out"); }
    if (!from.empty()) { r.text = section(r.text, from, to); r.name += ": " + from + (to.empty() ? "" : " .. " + to); r.left.clear(); r.whole = false; }
    return r;
}

}  // namespace mk
