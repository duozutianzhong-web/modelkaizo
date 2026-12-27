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
        if (s[i] == '<') {  // the marks of a call or of a source. Those of a page or a program that the answer is about look like others: they are begun in it, and stay
            static const std::vector<std::string> names{"cited", "note_id", "note_title", "note_path", "tool_call", "tool_response", "note", "parameter", "function", "result"};  // of the first four what they hold goes, too
            const bool ends = s.compare(i + 1, 1, "/") == 0; const size_t a = i + 1 + ends; size_t e = a; while (e < s.size() && word(s[e])) e++; const std::string name = s.substr(a, e - a);
            if (e == s.size() && !all && std::any_of(names.begin(), names.end(), [&](auto& x) { return x.starts_with(name); })) break;
            const size_t of = std::find(names.begin(), names.end(), name) - names.begin(); if (of == names.size()) { pass(1); continue; }
            size_t z = s.find_first_of(">\n", e); if (z == s.npos && s.size() - e < 80 && !all) break;
            bool mine = z != s.npos && s[z] == '>' && (z == e || s[e] == '=');
            if (mine && ends) mine = begun_.find("<" + name + ">") == s.npos;
            else if (mine && name == "note") { const size_t n = s.find_first_not_of(" \n", z + 1); if ((n == s.npos || s.size() - n < 6) && !all) break; mine = n != s.npos && s.compare(n, 6, "<note_") == 0; }
            else if (mine && of > 6) mine = z != e;  // <parameter=goal>
            if (!mine) { if (!ends) begun_ += "<" + name + ">"; pass(e - i); continue; }
            z++; if (!ends && of < 4) {
                const std::string end = "</" + name + ">"; const size_t q = s.find(end, z), stop = std::min(s.find('\n', z), z + 300);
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
