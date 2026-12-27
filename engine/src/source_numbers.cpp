#include "source_numbers.h"

#include <algorithm>

namespace mk {

static bool digit(char c) { return c >= '0' && c <= '9'; }
static bool word(char c) { return digit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }

// Whether a bracket that follows line_ at once belongs to a program that is not marked as one: a[1], f(list[0]), x = row[2].
bool SourceNumbers::in_program() const {
    if (line_.empty() || out_) return false;
    if (line_.back() == ']') return program_;  // a[1][2]
    if (!word(line_.back()) && line_.back() != ')') return false;
    size_t a = line_.size(); while (a && word(line_[a - 1])) a--;
    return line_.size() - a == 1 || (a && line_[a - 1] == '(') || line_.rfind("    ", 0) == 0 || line_[0] == '\t' || line_.find_first_of("=;{}") != std::string::npos;
}

std::string SourceNumbers::take(bool all) {
    std::string r; size_t i = 0; const std::string& s = held_;
    auto pass = [&](size_t n) {
        if (space_ && s[i] != '\n' && s[i] != ' ') { const std::string_view rest(s.data() + i, s.size() - i); bool mark = false; for (const char* m : {".", ",", ";", ":", "!", "?", ")", "。", "、", "，", "．", "）", "」"}) mark = mark || rest.rfind(m, 0) == 0; if (!mark) { r += ' '; line_ += ' '; } }
        space_ = out_ = false; r.append(s, i, n); line_.append(s, i, n); i += n; if (const size_t p = line_.rfind('\n'); p != std::string::npos) line_.erase(0, p + 1);
    };
    while (i < s.size()) {
        if (s[i] == '`') {
            size_t n = 1; while (i + n < s.size() && s[i + n] == '`') n++;
            if (i + n == s.size() && !all) break;
            if (!code_) code_ = n; else if (n == code_ || (code_ > 2 && n > code_)) code_ = 0;
            pass(n); continue;
        }
        if (code_) { if (s[i] == '\n' && code_ < 3) code_ = 0; pass(1); continue; }
        if (s[i] == '<') {  // <cited>0</cited>, </parameter>: how a model marks sources and calls for itself. What stands between two of them that only name a source goes, too
            static const char* const names[] = {"cited", "cite", "note_id", "source_id", "note", "parameter", "function", "tool_call", "tool_response"};
            const size_t a = i + 1 + (s.compare(i + 1, 1, "/") == 0); size_t e = a; while (e < s.size() && word(s[e])) e++; const std::string name = s.substr(a, e - a);
            if (e == s.size() && !all && std::any_of(std::begin(names), std::end(names), [&](const std::string& x) { return x.starts_with(name); })) break;
            const auto of = std::find(std::begin(names), std::end(names), name); size_t z = of == std::end(names) || (e < s.size() && s[e] != '>' && s[e] != '=') ? s.npos : s.find_first_of(">\n", e);
            if (of != std::end(names) && z == s.npos && e < s.size() && s[e] == '=' && s.size() - e < 80 && !all) break;
            if (z == s.npos || s[z] != '>') { pass(1); continue; }
            z++; if (s[i + 1] != '/' && of - names < 4) {
                const std::string end = "</" + name + ">"; const size_t q = s.find(end, z), stop = std::min(s.find('\n', z), z + 80);
                if (q == s.npos && stop >= s.size() && !all) break;
                if (q != s.npos && q <= stop) z = q + end.size();
            }
            i = z; out_ = true; continue;
        }
        if (s[i] != ' ' && s[i] != '[') { pass(1); continue; }
        size_t at = i; while (at < s.size() && s[at] == ' ') at++;
        if (at == s.size()) { if (!all) break; pass(at - i); continue; }
        if (out_ && (line_.empty() || line_.back() == ' ')) i = at;  // no space where a line begins, and no second one
        if (s[at] != '[') { if (at > i) pass(at - i); continue; }
        program_ = (at == i && in_program()) || (!line_.empty() && line_.back() == '=');  // or x = [1]
        // [ digits, digits ]
        size_t e = at + 1, first = 0; int n = 0, good = 0, count = 0; std::string left; bool number = true, open = true;
        for (; e < s.size() && open && number; e++) {
            const std::string_view rest(s.data() + e, s.size() - e);
            if (digit(s[e])) { if (!first) { first = e; n = 0; } n = n * 10 + (s[e] - '0'); number = e - first < 3; }
            else {
                if (first) { count++; if (known_(n)) { good++; left += (left.empty() ? "" : ", ") + std::to_string(n); } first = 0; }
                if (s[e] == ']') { open = false; number = count > 0; } else if (rest.rfind("、", 0) == 0) e += 2; else number = (s[e] == ',' || s[e] == ' ') && e - at < 40;
            }
        }
        if (number && open) { if (!all) break; number = false; }
        if (program_) number = false;
        if (!number || good == count) { pass(at + 1 - i); continue; }
        // Such a number can also be the text of a link, whose address is then made up too.
        if (e == s.size() && !all) break;
        if (e < s.size() && s[e] == '(') { const size_t z = s.find_first_of(")\n", e); if (z == std::string::npos && s.size() - e < 600 && !all) break; if (z != std::string::npos && s[z] == ')' && s.compare(e, 5, "(http") == 0) e = z + 1; }
        const bool spaced = at > i || space_;
        if (good) { held_.replace(at, e - at, "[" + left + "]"); continue; }
        i = e; out_ = true; space_ = spaced && !line_.empty();
    }
    held_.erase(0, i); return r;
}

}  // namespace mk
