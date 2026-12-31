#include "code_tools.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>

#include "platform.h"
#include "unicode.h"

namespace mk {
namespace {
std::string trimmed(const std::string& s) { const size_t a = s.find_first_not_of(" \t\r\n"); return a == s.npos ? "" : s.substr(a, s.find_last_not_of(" \t\r\n") + 1 - a); }
std::string lower(std::string s) { for (char& c : s) if (c >= 'A' && c <= 'Z') c += 32; return s; }
std::string whole(const std::string& s) { Utf8Stream u; std::string r = u.push(s); r += u.flush(); std::erase(r, '\0'); return r; }  // output may be anything
constexpr size_t kPart = 16000;  // bytes of a file that are read at once
size_t letters_of(std::string_view s) { return std::count_if(s.begin(), s.end(), [](char c) { return (c & 0xC0) != 0x80; }); }
// How a program is started, by the names that people and models give its language. C++ and Node.js are there only if they were added.
struct Way { const char *file, *command; };
Way way(const std::string& language) {
    static const std::vector<std::pair<std::vector<const char*>, Way>> ways = {
        {{"python", "python3", "py"}, {"run.py", "python3 run.py"}},
        {{"javascript", "js", "node", "nodejs", "node.js", "ecmascript"}, {"run.js", "if command -v node > /dev/null; then node run.js; else qjs --std run.js; fi"}},
        {{"c"}, {"run.c", "if command -v gcc > /dev/null; then gcc -Wall -o /tmp/run run.c -lm; else tcc -Wall -o /tmp/run run.c -lm; fi && /tmp/run"}},
        {{"c++", "cpp", "cxx", "cc"}, {"run.cpp", "if command -v g++ > /dev/null; then g++ -std=c++20 -Wall -o /tmp/run run.cpp && /tmp/run; else echo 'There is no C++ in this PC. The user can add it in the settings of the virtual PC.' >&2; exit 127; fi"}},
        {{"sh", "bash", "shell", "zsh", "console"}, {"run.sh", "if command -v bash > /dev/null; then bash run.sh; else sh run.sh; fi"}},
        {{"sql", "sqlite", "sqlite3"}, {"run.sql", "sqlite3 -bail :memory: < run.sql"}}};
    const std::string l = lower(trimmed(language)); for (auto& [names, w] : ways) for (const char* n : names) if (l == n) return w;
    return {nullptr, nullptr};
}
// Models put the marks of a block around code though it is an argument already.
std::string bare(const std::string& code) {
    const std::string s = trimmed(code); if (!s.starts_with("```") || !s.ends_with("```") || s.size() < 7) return code;
    const size_t a = s.find('\n'); return a == s.npos ? code : s.substr(a + 1, s.size() - 3 - a - 1);
}
constexpr size_t kNamed = 20, kForPage = 200, kMany = 200;  // names for the model and for the page; more new files than kMany from one run are not kept
Json names(const std::vector<Workshop::File>& l) { Json r = Json::array(); for (size_t i = 0; i < l.size() && i < kForPage; i++) r.a.push_back(l[i].path); return r; }
std::string some(const std::vector<std::string>& l) { std::string r; for (size_t i = 0; i < l.size() && i < kNamed; i++) r += (i ? ", " : "") + l[i]; return r + (l.size() > kNamed ? " and " + std::to_string(l.size() - kNamed) + " more" : ""); }
std::set<std::string> lines(const std::string& code) {  // without what may change and still be the same program
    std::set<std::string> r; std::istringstream in(code);
    for (std::string l; std::getline(in, l);) { std::erase_if(l, [](char c) { return c == ' ' || c == '\t' || c == '\r'; }); if (l.size() > 1 && !l.starts_with("#") && !l.starts_with("//") && !l.starts_with("--")) r.insert(l); }
    return r;
}
struct Block { std::string language, code; const char* file; };
std::vector<Block> blocks(const std::string& text) {  // the programs in an answer; what is typed into a shell is none
    std::vector<Block> r; std::istringstream in(text); std::string language, code; bool within = false;
    for (std::string l; std::getline(in, l);) {
        const std::string t = trimmed(l); if (!t.starts_with("```")) { if (within) code += l + "\n"; continue; }
        if (within = !within; within) { code.clear(); const size_t a = t.find_first_not_of('`'); language = a == t.npos ? "" : trimmed(t.substr(a)); continue; }
        const Way w = way(language); if (w.file && std::string_view(w.file) != "run.sh") r.push_back({language, code, w.file});
    }
    return r;
}
// What a compiler makes: it can be made again, and is no work of anybody's.
bool built(const Workshop::File& f) { return f.data.starts_with("\x7f" "ELF") || f.path.ends_with(".o") || f.path.ends_with(".pyc") || f.path.starts_with("__pycache__/") || f.path.find("/__pycache__/") != f.path.npos; }
// Folders that tools make for themselves: they hold hundreds of files, and nobody's work.
bool of_tools(const std::string& path, const std::vector<std::string>& envs) {
    static const std::regex folder("(^|/)(venv|\\.venv|node_modules|site-packages|\\.git|\\.pytest_cache|\\.mypy_cache|\\.cache|[^/]+\\.(dist|egg)-info|target/(debug|release))/");
    return std::regex_search(path, folder) || std::any_of(envs.begin(), envs.end(), [&](auto& e) { return path.starts_with(e); });
}
// The program itself never began: a command that is not there, a wrong path, a slip in the command line.
bool never_began(const Workshop::Outcome& r) {
    static const std::regex slip("^(/bin/)?sh: .*(not found|syntax error|unterminated|can't open|Permission denied)|can't open file '|^cat: |No rule to make target");
    return r.code > 0 && !r.late && !r.stopped && r.out.empty() && (r.code == 127 || r.code == 126 || std::regex_search(r.err, slip));
}
// The name that an error says is not known, and whether `code` defines it.
std::string missing(const std::string& err) {
    static const std::regex r("name '(\\w+)' is not defined|'?([\\w$]+)'? is not defined|'(\\w+)' undeclared|undefined symbol '(\\w+)'|undefined reference to `(\\w+)'|'(\\w+)' was not declared|no such table: (\\w+)");
    std::smatch m; if (std::regex_search(err, m, r)) for (size_t i = 1; i < m.size(); i++) if (m[i].matched) return m[i];
    return "";
}
bool defines(const std::string& code, const std::string& name) {
    if (name.empty() || name.find('$') != name.npos) return false;
    return std::regex_search(code, std::regex("\\b(def|class|function|const|let|var|import|as|struct|table|int|void|char|double|float|long|bool|auto|unsigned|size_t)\\b[^\\n;=()]*\\b" + name + "\\b|\\b" + name + "\\s*=[^=]", std::regex::icase));
}
const std::regex& first_of() { static const std::regex r("(^|\\n)(?:async )?(?:def|class|function|const|create table)\\s+([A-Za-z]\\w{0,40})", std::regex::icase); return r; }  // what a program defines
bool whole_program(const Block& b) { return std::string_view(b.file) == "run.c" || std::string_view(b.file) == "run.cpp" ? b.code.find("main") != b.code.npos : std::regex_search(b.code, first_of()); }
std::string guessed(const std::string& code) {  // a call may come without its language
    static const std::vector<std::pair<const char*, std::regex>> signs = {{"c++", std::regex("#include\\s*<(iostream|vector|string|algorithm|map)>")}, {"c", std::regex("#include\\s*[<\"]")},
        {"javascript", std::regex("\\bconsole\\.log\\(|(^|\\n)\\s*(const|let|var|function)\\s+\\w+")}, {"python", std::regex("\\bprint\\(|(^|\\n)\\s*(def \\w+\\(|import \\w+|from \\w+ import )")},
        {"sql", std::regex("(^|\\n)\\s*(select|create table|insert into)\\s", std::regex::icase)}, {"shell", std::regex("^#!.*sh\\b|(^|\\n)\\s*echo ")}};
    for (auto& [name, r] : signs) if (std::regex_search(code, r)) return name;
    return "";
}
// The language of a call, unless the first line shows that it is another one: the real Qwen4 called a Python program that compiles C "c".
std::string really(const std::string& language, const std::string& code) {
    static const std::regex python("^(\\s*(#(?!include)[^\\n]*)?\\n)*(import \\w+|from [\\w.]+ import )[^\\n;]*(\\n|$)"), c("^(\\s*(//[^\\n]*)?\\n)*\\s*#include\\s*[<\"]"); const std::string l = lower(trimmed(language)), head = code.substr(0, 2000); const Way w = way(l); if (!w.file) return language;
    const std::string_view f = w.file; if (f != "run.py" && f != "run.js" && std::regex_search(head, python)) return "python"; if (f != "run.c" && f != "run.cpp" && std::regex_search(head, c)) return guessed(code); return language;
}
// A passage that is named by its beginning and its end: the real Qwen4 copied 275 lines to change a few of them, and that took ten minutes.
bool is_gap(const std::string& line) { const std::string s = trimmed(line); return s == "..." || s == "…"; }
std::vector<std::string> lines_of(const std::string& s) { std::vector<std::string> l; std::istringstream in(s); for (std::string x; std::getline(in, x);) l.push_back(x); return l; }
size_t gap(const std::vector<std::string>& l) { for (size_t i = 1; i + 1 < l.size(); i++) if (is_gap(l[i])) return i; return std::string::npos; }
// Where `old` stands in `text`: just so, or but for blanks at the ends of lines, or for a wrong indentation that is the same for all lines; `put` is then moved in the same way.
struct Place { size_t at = 0, size = 0; std::vector<int> lines; std::string put; };
Place place(const std::string& text, std::string old, std::string put) {
    Place r; const auto line = [&](size_t at) { return int(std::count(text.begin(), text.begin() + at, '\n')) + 1; };
    for (size_t i = 0; (i = text.find(old, i)) != text.npos; i += old.size()) { if (r.lines.empty()) r.at = i, r.size = old.size(); r.lines.push_back(line(i)); } r.put = put; if (!r.lines.empty()) return r;
    const auto split = [](const std::string& s) { std::vector<std::string> l; std::istringstream in(s); for (std::string x; std::getline(in, x);) l.push_back(x); return l; }; const auto end = [](std::string s) { s.resize(s.find_last_not_of(" \t\r") + 1); return s; }; const auto deep = [](const std::string& s) { return std::min(s.find_first_not_of(" \t"), s.size()); };
    auto have = split(text), want = split(old), now = split(put); while (!want.empty() && end(want.front()).empty()) want.erase(want.begin()); while (!want.empty() && end(want.back()).empty()) want.pop_back(); if (want.empty()) return r;
    for (int moved = 0; moved < 2 && r.lines.empty(); moved++) for (size_t i = 0; i + want.size() <= have.size(); i++) {
        const std::string in = have[i].substr(0, deep(have[i])), was = want[0].substr(0, deep(want[0])); bool same = true;
        for (size_t k = 0; same && k < want.size(); k++) { const std::string a = end(have[i + k]); std::string b = end(want[k]); if (moved && !b.empty()) b = b.starts_with(was) ? in + b.substr(was.size()) : "\n"; same = a == b; }
        if (!same) continue; if (!r.lines.empty()) { r.lines.push_back(int(i) + 1); continue; }
        r.lines.push_back(int(i) + 1); r.at = 0; for (size_t k = 0; k < i; k++) r.at += have[k].size() + 1; r.size = 0; for (size_t k = 0; k < want.size(); k++) r.size += have[i + k].size() + 1; r.size = std::min(r.size, text.size() - r.at);
        r.put.clear(); for (auto& x : now) r.put += (moved && !end(x).empty() && x.starts_with(was) ? in + x.substr(was.size()) : x) + "\n"; if (end(r.put).find_first_not_of('\n') == r.put.npos) r.put.clear();
    }
    return r;
}
// The same for `old` with a gap in it (is_gap). If `put` has one, too, what lies between stays as it is.
Place place_by_ends(const std::string& text, const std::string& old, const std::string& put, std::string& why) {
    Place r; const auto have = lines_of(text), now = lines_of(put); auto want = lines_of(old); while (!want.empty() && trimmed(want.front()).empty()) want.erase(want.begin()); while (!want.empty() && trimmed(want.back()).empty()) want.pop_back();
    const size_t g = gap(want); if (g == std::string::npos) return r; const auto end = [](std::string s) { s.resize(s.find_last_not_of(" \t\r") + 1); return s; };
    const auto at = [&](size_t a, size_t e, size_t from) { std::vector<size_t> l; for (int loose = 0; loose < 2 && l.empty(); loose++) for (size_t i = from; i + (e - a) <= have.size(); i++) { bool same = true; for (size_t k = a; same && k < e; k++) same = loose ? trimmed(have[i + k - a]) == trimmed(want[k]) : end(have[i + k - a]) == end(want[k]); if (same) l.push_back(i); } return l; };
    const auto say = [&](const char* which, const std::vector<size_t>& l) { why = std::string("the lines ") + which + " the ... "; if (l.empty()) why += "do not stand there like that."; else { why += "stand there " + std::to_string(l.size()) + " times, at the lines "; for (size_t i = 0; i < l.size() && i < 10; i++) why += (i ? ", " : "") + std::to_string(l[i] + 1); why += ". Copy so many of them that they are found only once."; } };
    const auto first = at(0, g, 0); if (first.size() != 1) { say("before", first); return r; } const size_t from = first[0] + g; const auto last = at(g + 1, want.size(), from); if (last.size() != 1) { say("after", last); return r; }
    const size_t till = last[0] + want.size() - g - 1; for (size_t i = 0; i < first[0]; i++) r.at += have[i].size() + 1; for (size_t i = first[0]; i < till; i++) r.size += have[i].size() + 1; r.size = std::min(r.size, text.size() - r.at);
    const size_t n = gap(now); for (size_t i = 0; i < now.size(); i++) if (i != n) r.put += now[i] + "\n"; else for (size_t k = from; k < last[0]; k++) r.put += have[k] + "\n"; r.lines.push_back(int(first[0]) + 1); return r;
}
// Why a change could not be made: `p` is what place() has found.
std::string unplaced(const std::string& text, const std::string& to, const std::string& old, const Place& p, const std::string& why) {
    std::string s = "Nothing was changed: "; if (!p.lines.empty()) { s += "old stands in " + to + " " + std::to_string(p.lines.size()) + " times, at the lines "; for (size_t i = 0; i < p.lines.size() && i < 10; i++) s += (i ? ", " : "") + std::to_string(p.lines[i]); return s + ". Copy more of the lines around the one that is meant."; }
    if (!why.empty()) { s += "in " + to + " " + why; if (why.find("only once") != why.npos) return s; } else s += "old does not stand in " + to + " like that.";
    std::istringstream in(old); const auto all = lines_of(text); std::string first; while (std::getline(in, first) && trimmed(first).size() < 4) {}  // where it was meant, as it is there
    for (size_t i = 0; i < all.size(); i++) if (trimmed(first).size() > 3 && all[i].find(trimmed(first)) != all[i].npos) { s += " From line " + std::to_string(i + 1) + " on there is:\n"; const size_t n = std::count(old.begin(), old.end(), '\n') + 3; for (size_t k = i; k < all.size() && k < i + std::min<size_t>(n, 40); k++) s += all[k] + "\n"; return s; }
    return s + " Look at it with read_file, and copy the lines from there.";
}
std::string name_for(const Block& b, const std::string& answer) {  // the name the answer gives it, or that of what it defines, without the ending
    const std::string end = std::string(b.file).substr(4); std::smatch m;
    if (std::regex_search(answer, m, std::regex("\\b([A-Za-z][\\w-]{0,60})\\." + end + "\\b(?![\\w(])"))) return m[1];
    return std::regex_search(b.code, m, first_of()) ? m[2].str() : "program";
}
// Where `x` stands as words of their own: docker-compose, but not in docker-compose.yml.
std::vector<size_t> own_places(const std::string& text, const std::string& x) {
    std::vector<size_t> r; const auto in_word = [&](size_t i) { return i < text.size() && (std::isalnum((unsigned char)text[i]) || text[i] == '_'); };
    for (size_t i = 0; !x.empty() && (i = text.find(x, i)) != text.npos; i += x.size()) {
        const size_t e = i + x.size(); const auto tied = [&](size_t at, size_t beyond) { return at < text.size() && std::strchr("-./", text[at]) && text[at] && in_word(beyond); };
        if (!(in_word(e) && in_word(e - 1)) && !(i && in_word(i - 1) && in_word(i)) && !tied(e, e + 1) && !(i > 1 && tied(i - 1, i - 2))) r.push_back(i); }
    return r;
}
// The words that all changed lines have in common, if each of them differs in the same words only.
std::pair<std::string, std::string> same_words(const std::string& old, const std::string& put) {
    const auto a = lines_of(old), b = lines_of(put); std::pair<std::string, std::string> r; if (a.size() != b.size()) return r;
    for (size_t i = 0; i < a.size() && r.first.empty(); i++) if (a[i] != b[i]) {
        const std::string &x = a[i], &y = b[i]; size_t p = 0, s = 0; while (p < std::min(x.size(), y.size()) && x[p] == y[p]) p++; while (s < std::min(x.size(), y.size()) - p && x[x.size() - 1 - s] == y[y.size() - 1 - s]) s++;
        const auto ends = [](char k) { return k == ' ' || k == '\t' || std::strchr("\"'`()[]{}<>,;:=|", k) || (unsigned char)k >= 0x80; };
        const auto back = [&] { while (p && !ends(x[p - 1])) p--; }; back(); while (s && !ends(x[x.size() - s])) s--; if (x.size() - s - p < 4 && p > 1 && x[p - 1] == ' ') p--, back();
        r = {x.substr(p, x.size() - s - p), y.substr(p, y.size() - s - p)}; if (r.second.empty() || trimmed(r.first).size() < 4 || !valid_utf8(r.first) || !valid_utf8(r.second)) return {};
    }
    if (r.first.empty()) return r; const auto changed = [&](std::string x) { const auto l = own_places(x, r.first); for (size_t i = l.size(); i--;) x.replace(l[i], r.first.size(), r.second); return x; };
    for (size_t i = 0; i < a.size(); i++) if (a[i] != b[i] && changed(a[i]) != b[i]) return {}; if (!own_places(r.second, r.first).empty()) return {}; return r;
}
std::string size_of(size_t n) { return std::to_string(n) + (n == 1 ? " byte" : " bytes"); }
}  // namespace

const std::vector<Function> CodeTools::kFunctions = {
    {"run_code", "Run a program in your small PC and get what it prints, its errors and its exit code.", {{"language", "python, javascript, c, c++, shell or sql"}, {"input", "What the program reads from its standard input. None: -"}, {"code", "The whole program, with tests of your own that print what comes out"}}},
    {"write_file", "Write a file into /work, in place of one with that name. It stays there for later runs, and the user gets it. The user can open an HTML page here, but without the internet: put nothing from a CDN into it.", {{"path", "Such as main.py or src/util.c"}, {"text", "All of the file"}}},
    {"read_file", "Read a text file in /work.", {{"path", "Its path. Of a long one the next part comes with #2, #3 behind it: report.txt#2"}}},
    {"run_command", "Run a command line with sh in /work, such as python3 main.py or make && ./test.", {{"command", "The command line"}}},
    {"edit_file", "Change a part of a text file that is in /work. Much quicker than writing all of it anew.", {{"path", "Its path"}, {"old", "The lines as they stand there now, copied exactly, and so many of them that they are found only once. If they are more than ten: only the first two or three, then a line with nothing but ..., then the last two or three. All that lies between is meant, too"}, {"new", "The lines that take their place. Empty: the old ones are taken out"}}}};
const char* const CodeTools::kUse = R"T(You have a small PC of your own (Linux, folder /work) in which you can run code. %p It has no window and nobody types into it: programs that ask for input get it from the argument input.
プログラムを書く・直す・試す依頼では、すぐに答えを書かず、まず run_code で実行して確かめる:
1. 頼まれたコードに、結果を print する小さなテスト(ふつうの場合と、空・0・負の数などの端の場合)を付けて実行する。試すコードは run_code の中にだけ書き、その前の文には書かない(同じものを二度書かない)。
2. 出力を読む。エラーや思った結果との違いがあれば、原因を考えてコードを直し、もう一度実行する。実行は1回の返事で5回まで。
3. 正しく動いたら、実行したコードをそのまま答えに一度だけ書き(前の文に書いてあれば、もう書かない)、何を試してどうなったかを一、二文で書く。
What the PC prints is the truth, not what you expected. Say that code was run or tested only if it was, and give its real output. Use write_file and run_command only for something made of several files, or for a file that the user wants to have; change a file that is there already with edit_file. 頼まれた物がファイル(設定ファイル、スクリプト、文書など)なら、中身を答えに書かず、write_file で1つずつ作る。答えには、何のファイルかだけを書く。ほかの人がつなぐサーバー、Docker、Windowsのソフトなど、この仮想PCで動かせない物は、試すプログラムを書かずに、すぐ write_file で作り、「動かして確かめてはいない」と書く。 実行の要らない質問(言葉の意味、考え方)には、そのまま答える。)T";
const char* const CodeTools::kUseBlocks = R"T(You have a small PC of your own (Linux) in which code is run. %p It has no window, and nobody types into it.
プログラムを書く・直す・試す依頼では、答えの前に実行して確かめる。実行したいコードは、言語名の後に run と書いたコードブロックに書き、そこで止まる:
```python run
print(1 + 1)
```
すると、次のメッセージで実際の出力が届く。頼まれたコードに、結果を print する小さなテストを付ける。エラーや思った結果との違いがあれば、直してもう一度実行する(5回まで)。正しく動いたら、run を付けないコードブロックに完成したコードを書いて答える。
What the PC prints is the truth. Never write an output yourself, and say that code was run only if it was.)T";

#ifdef _WIN32
static const char* const kSystem = ", Windows";
#else
static const char* const kSystem = ", Linux";
#endif
std::string CodeTools::has(const Workshop::State& s, bool far) {
    const std::string folder = utf8(fs_path(s.rules.at).filename());
    const auto is = [&](const char* id) { return std::any_of(s.parts.begin(), s.parts.end(), [&](auto& p) { return p.id == id && p.there; }); }; const bool cpp = is("cpp"), node = is("node"), science = is("science"), data = is("data"), git = is("git"); std::string none;
    for (auto& [there, name] : {std::pair{science, "numpy, matplotlib, scipy, sympy"}, {data, "pandas, openpyxl, Pillow, requests, beautifulsoup4, lxml"}, {cpp, "C++"}, {node, "Node.js"}, {git, "git"}}) if (!there) none += (none.empty() ? "" : ", ") + std::string(name);
    return std::string("There: Python 3 with its standard library") + (science ? ", numpy, matplotlib (Japanese in charts works as it is: choose no font), scipy, sympy" : "") + (data ? ", pandas, openpyxl, Pillow, requests, beautifulsoup4, lxml" : "") + " and pytest, " + (cpp ? "C and C++ (gcc, g++), " : "C (gcc is tcc), ") + (node ? "JavaScript (Node.js), " : "plain JavaScript (node FILE runs with QuickJS, no Node modules), ") + "shell (sh, there is no bash), SQLite, make" + (git ? ", git" : "") + ". No pip, no apt." + (science ? "" : " Charts: write an SVG file by hand.") + (none.empty() ? "" : " Only if the user adds them in the settings of the virtual PC: " + none + ".") +
        " It is a virtual PC with a processor of its own (riscv64) and not the user's PC, which is an ordinary one (x86-64" + std::string(far ? "" : kSystem) + "): that a program is not there, cannot be loaded or does not start here says nothing about theirs, so never make or change anything for riscv64 because of it. To the user call it 仮想PC, never このPC. Nobody can reach it from outside, and what runs in it ends with the run: a server or a program that the user wants to keep running is made as files for their PC (for Windows and Linux as they need it, with a start script and the commands to type), not installed or started here. " + std::string(s.rules.net == WorkshopRules::None || far ? "It has no internet: nothing can be loaded into it. " : "") + "Of theirs there are only the files that they attach" + (s.rules.folder == WorkshopRules::No || far ? ". Nothing else of their PC can be seen or changed from here." : " and the folder " + (folder.empty() ? s.rules.at : folder) + ", which lies here as /folder" + (s.rules.folder == WorkshopRules::Write ? " and can be changed there. A file for the folder belongs into /folder, such as /folder/a.txt." : " and can only be read."));
}
std::string CodeTools::use(bool tools, const Workshop::State& s, bool far) { std::string r = tools ? kUse : kUseBlocks; return r.replace(r.find("%p"), 2, has(s, far)); }

// Those that are named in what is run count as tried, and what they name themselves; also those of which every line has run as it is, in code that was no file yet.
std::vector<std::string> CodeTools::untried(const std::vector<Json>& runs) {
    static const std::regex program("([^/]+)\\.(py|js|mjs|c|cpp|cc|sh)$"), all("\\b(make|pytest|unittest)\\b"); std::vector<std::pair<std::string, std::string>> l;  // path and text
    const auto names = [](const std::string& text, const std::string& path) { std::smatch m; return std::regex_search(path, m, program) && std::regex_search(text, std::regex("\\b" + std::regex_replace(m[1].str(), std::regex("[^\\w]"), "\\$&") + "\\b")); };
    const auto lines = [](const std::string& t) { std::set<std::string> s; std::istringstream i(t); for (std::string x; std::getline(i, x);) if (x = trimmed(x); !x.empty() && !x.starts_with("# ") && !x.starts_with("#!") && !x.starts_with("//")) s.insert(x); return s; };
    std::vector<std::set<std::string>> ran; const auto in = [&](const std::string& text, const std::set<std::string>& all) { const auto s = lines(text); return !s.empty() && std::includes(all.begin(), all.end(), s.begin(), s.end()); };
    for (const Json& r : runs) {
        if (r.num("code", -1) < 0) continue;
        if (r.str("tool") == "write_file") { const Json* m = r.find("made"); const std::string path = m && !m->a.empty() ? m->a[0].s : r.str("path"); std::erase_if(l, [&](auto& x) { return x.first == path; }); if (std::regex_search(path, program) && std::none_of(ran.begin(), ran.end(), [&](auto& x) { return in(r.str("text"), x); })) l.push_back({path, r.str("text")}); continue; }
        if (!CodeTools::runs(r.str("tool")) || r.num("code") == 126 || r.num("code") == 127) continue;
        std::vector<std::string> texts = {r.str("text")}; if (std::regex_search(texts[0], all)) { std::erase_if(l, [&](auto& x) { return !x.first.ends_with(".sh"); }); }
        if (r.str("tool") == "run_code") { ran.push_back(lines(texts[0])); std::erase_if(l, [&](auto& x) { return in(x.second, ran.back()); }); }
        for (size_t i = 0; i < texts.size(); i++) for (size_t k = 0; k < l.size();) if (names(texts[i], l[k].first)) texts.push_back(l[k].second), l.erase(l.begin() + k); else k++;
    }
    std::vector<std::string> r; for (auto& x : l) r.push_back(x.first); return r;
}

std::vector<std::string> CodeTools::failing(const std::vector<Json>& runs) {
    static const std::regex started("(?:^|[\\s;&|])(?:python3?|node|qjs|sh|bash|pytest|unittest)\\s+(?:-m\\s+(?:pytest|unittest)\\s+)?(?:-\\w+\\s+)*(?:\\./|/work/)?([\\w./-]+)"); std::vector<std::string> r;
    for (const Json& x : runs) if (x.str("tool") == "run_command" && x.num("code", -1) >= 0) {
        const std::string text = x.str("text"); std::sregex_iterator i(text.begin(), text.end(), started), e; if (i == e) continue; std::string last; int n = 0; for (; i != e; ++i, n++) last = (*i)[1];
        const bool bad = x.num("code") != 0 || x.find("late"); if (bad && n > 1) continue;  // which of them it was is not known
        std::erase(r, last); if (bad) r.push_back(last);
    }
    return r;
}

ChatFormat::Call CodeTools::fit(ChatFormat::Call c) {
    const auto f = std::find_if(kFunctions.begin(), kFunctions.end(), [&](auto& x) { return x.name == c.name; }); if (f == kFunctions.end()) return c;
    const auto known = [&](const std::string& k) { return std::any_of(f->args.begin(), f->args.end(), [&](auto& a) { return a.first == k; }); };
    for (const bool paths : {true, false}) for (auto& [k, what] : f->args) if ((k == "path") == paths && k != "input" && k != "language" && (k == "new" ? !c.args.count(k) : trimmed(c.args.count(k) ? c.args[k] : "").empty())) {
        static const std::regex of_path("path|file_?name|^file$|^name$", std::regex::icase), was("old|before|search|find|from", std::regex::icase); auto best = c.args.end();
        for (auto i = c.args.begin(); i != c.args.end(); ++i) if (!known(i->first) && std::regex_search(i->first, of_path) == paths && !(k == "new" && std::regex_search(i->first, was)) && !(k == "old" && !std::regex_search(i->first, was)) && (best == c.args.end() || i->second.size() > best->second.size())) best = i;
        if (best != c.args.end()) { std::string v = best->second; c.args.erase(best); c.args[k] = std::move(v); }
    }
    return c;
}
bool CodeTools::mine(const std::string& f) { return std::any_of(kFunctions.begin(), kFunctions.end(), [&](auto& x) { return x.name == f; }); }
bool CodeTools::runs(const std::string& f) { return f == "run_code" || f == "run_command"; }
bool CodeTools::needs_pc(const ChatFormat::Call& c) { const auto i = c.args.find("path"); return runs(c.name) || (mine(c.name) && i != c.args.end() && trimmed(i->second).starts_with("/folder/")); }

bool CodeTools::about(const std::string& question) {
    if (!valid_utf8(question)) return false;
    // Of a long one, most of which was pasted, the wish stands at the beginning or the end.
    std::string s = lower(question), wish = s; if (s.size() > 3000) { wish = s.substr(0, 1000) + "\n" + s.substr(s.size() - 1000); wish = whole(wish); }
    static const std::regex known("(^|[^a-z])(python3?|numpy|javascript|js|node\\.?js|typescript|sqlite3?|sql|bash|sh|shell ?script|makefile|c\\+\\+|cpp|regex|regexp|json|csv)(?![a-z])|(^|[^a-z])c(言語| (program|code|function)|で(書|作|実装))|シェルスクリプト|正規表現|パイソン"),
        other("(^|[^a-z])(java|rust|golang|go言語|swift|kotlin|ruby|php|perl|c#|\\.net|vba|gas|react|vue|flutter|unity|css|html|cobol|fortran|haskell|scala|matlab|r言語)(?![a-z])|マクロ|google apps script|excel"),
        thing("クエリ|プログラム(?!を(見|観|録画)|番組)|スクリプト|ソースコード|(^|[^ァ-ヶー])コード(?![ァ-ヶー])|関数|アルゴリズム|バグ|デバッグ|実装|コマンド|クラスを|単体テスト|ユニットテスト|(設定|構成)ファイル|サーバー(を)?(立て|建て|作|構築)|dockerfile|docker[ -]?compose|[a-z0-9_-]\\.(ya?ml|toml|ini|conf|env|bat|ps1|md|service)(?![a-z])|(^|[^a-z])(code|program|script|function|algorithm|bug|debug|unit tests?|one-liner|query)(?![a-z])"),
        does("書い|書け|書き|作っ|作り|作れ|作成|つくっ|直し|直せ|なおし|修正|実装|実行|動か|動き|動く|試し|試せ|テスト|確かめ|検証|変換して|計算して|デバッグ|リファクタ|高速化|改良|改善|追加して|立て|建て|構築|書き換|移植|エラー|おかしい|うまくいかない|頼む|お願い|ください|下さい|ほしい|欲しい|(^|[^a-z])(write|make|create|implement|fix|run|test|try|debug|build|refactor|optimi[sz]e|solve|convert|add|check|verify|compute|execute|port|need|want|gives|fails|error)(?![a-z])"),
        only_word("^[^\\n]{0,60}(とは|って何|ってなに|の意味|の違い|どう違|の歴史|の作者|の読み方|おすすめの(本|サイト|言語)|what is|what are|who made)[^\\n]{0,40}$"),
        tv("番組|放送|コンサート|音楽会|運動会|式典|研修プログラム|ポイントプログラム|qrコード|バーコード|ドレスコード|コード進行|ギター|ピアノ|三角関数|二次関数|一次関数|指数関数|対数関数|微分|積分|証明");
    const bool block = s.find("```") != s.npos, lang = std::regex_search(wish, known), named = std::regex_search(wish, thing), works = std::regex_search(wish, does);
    if (std::regex_search(wish, only_word) && !block) return false;
    if (!named && std::regex_search(wish, std::regex("調べて|検索して|look up|search the web")) && !std::regex_search(wish, std::regex("作っ|作る|作り|作れ|作成|書い|書け|実装|改善|直し|直せ|修正|(^|[^a-z])(write|make|create|implement|fix)(?![a-z])")) && !block) return false;  // to look something up and then to make something of it is work
    if (std::regex_search(wish, other) && !lang) return false;
    if (!lang && !block && std::regex_search(wish, tv)) return false;
    return works && (named || block || std::regex_search(wish, std::regex("python|パイソン|javascript|c言語|c\\+\\+|sqlite|正規表現|シェルスクリプト|bash|regex")));
}

ChatFormat::Call CodeTools::marked(const std::string& text) {
    ChatFormat::Call c; static const std::regex head("(^|\\n)(`{3,})[ \\t]*([A-Za-z+#0-9]+)[ \\t:,]+run[ \\t]*\\n"); std::smatch m; if (!std::regex_search(text, m, head)) return c;
    const size_t a = size_t(m.position(0) + m.length(0)), e = text.find("\n" + m[2].str(), a - 1); if (e == text.npos) return c;
    if (const size_t n = e + 1 + m[2].length(); n < text.size() && text[n] == '`') return c;
    c.name = "run_code"; c.args = {{"language", m[3].str()}, {"input", "-"}, {"code", text.substr(a, e + 1 > a ? e + 1 - a : 0)}}; c.end = e + 1 + m[2].length(); return c;
}

std::string CodeTools::changes(const std::string& was, const std::string& now) {
    const auto lines = [](const std::string& s) { std::vector<std::string> r; std::istringstream in(s); for (std::string l; std::getline(in, l);) { if (l.ends_with('\r')) l.pop_back(); r.push_back(l); } return r; };
    const auto a = lines(was), b = lines(now); size_t p = 0, q = 0; while (p < a.size() && p < b.size() && a[p] == b[p]) p++; while (q < a.size() - p && q < b.size() - p && a[a.size() - 1 - q] == b[b.size() - 1 - q]) q++;
    const size_t n = a.size() - p - q, m = b.size() - p - q, w = m + 1; const bool fine = n * m <= 4000000; std::vector<uint32_t> same(fine ? (n + 1) * w : 0);  // the most lines in common from i and k on; too large, all of it counts as new
    if (fine) for (size_t i = n; i-- > 0;) for (size_t k = m; k-- > 0;) same[i * w + k] = a[p + i] == b[p + k] ? same[(i + 1) * w + k + 1] + 1 : std::max(same[(i + 1) * w + k], same[i * w + k + 1]);
    std::string r; for (size_t i = 0, k = 0; i < n || k < m;) {
        if (fine && i < n && k < m && a[p + i] == b[p + k]) i++, k++;
        else if (i < n && (k == m || !fine || same[(i + 1) * w + k] >= same[i * w + k + 1])) r += "- " + a[p + i++] + "\n";
        else r += "+ " + b[p + k++] + "\n"; }
    return r;
}
std::string CodeTools::middle_cut(const std::string& s, size_t most) {
    const size_t n = letters_of(s); if (n <= most) return s;
    const auto at = [&](size_t letter) { size_t i = 0, k = 0; for (; i < s.size(); i++) if ((s[i] & 0xC0) != 0x80 && k++ == letter) break; return i; };
    return s.substr(0, at(most / 2)) + "\n[... " + std::to_string(n - most / 2 * 2) + " letters left out ...]\n" + s.substr(at(n - most / 2));
}

std::string CodeTools::told(const Workshop::Outcome& r) {
    if (r.code < 0) return r.stopped ? "It was stopped by the user before it was through." : "It was NOT run: " + (r.why.empty() ? "the small PC did not start" : r.why) + "\nSay in the answer that the code was not run, and why. Do not claim any output.";
    char took[32]; std::snprintf(took, sizeof took, "%.1f s", r.seconds); std::string s;
    if (r.stopped) s = "It was stopped by the user after " + std::string(took) + ".";
    else if (r.late) s = "It did not end and was stopped after " + std::string(took) + ": it runs for ever, waits for something, or needs less work. This PC is many times slower than a usual one: try a small or easy input first.";
    else if (r.code == 0) s = "It ran and ended normally (exit code 0, " + std::string(took) + ").";
    else s = "It ended with an error (exit code " + std::to_string(r.code) + (r.code == 139 || r.code == 134 || r.code == 136 ? ", it crashed" : r.code == 137 ? ", it was ended, perhaps for want of memory" : "") + ", " + took + ").";
    const auto add = [&](const char* what, const std::string& x) { if (const std::string t = whole(x); t.find_first_not_of(" \r\n\t") != t.npos) s += std::string("\n") + what + ":\n" + middle_cut(t, 4000) + (t.ends_with('\n') ? "" : "\n"); };
    add("Output", r.out); add("Errors", r.err); if (r.out.empty() && r.err.empty()) s += "\nIt printed nothing.";
    if (r.cut) s += "\nThere was more than the PC gives back; the rest is missing.";
    std::vector<std::string> made; for (auto& f : r.made) made.push_back(f.path + " (" + size_of(f.data.size()) + ")"); if (!made.empty()) s += "\nFiles written: " + some(made); if (!r.gone.empty()) s += "\nFiles deleted: " + some(r.gone);
    return s;
}

std::string CodeTools::there() const {
    const auto l = host_.files(); std::vector<std::string> all; for (auto& f : l) all.push_back(f.path + " (" + size_of(f.data.size()) + ")");
    std::string tables; int shown = 0; static const std::regex table("\\.(csv|tsv|json|jsonl)$", std::regex::icase);  // their columns are not to be guessed
    for (auto& f : l) if (shown < 5 && std::regex_search(f.path, table) && !f.data.empty()) {
        size_t e = 0; for (int i = 0; i < 3 && e < f.data.size(); i++) e = std::min(f.data.find('\n', e), f.data.size() - 1) + 1;
        shown++; tables += "\n" + f.path + " begins:\n" + trimmed(middle_cut(whole(f.data.substr(0, std::min<size_t>(e, 4000))), 300));
    }
    return l.empty() ? "" : "In /work there are now: " + some(all) + "." + tables;
}

// Four of the five runs of an answer went into ls, and ten rounds of an agent into looking for Java.
bool CodeTools::only_looks(const std::string& command) {
    static const std::regex quiet("2>&1|[12]?> */dev/null"), sep("&&|\\|\\|?|;|\\n"), looks("\\s*((ls|find|cat|head|tail|wc|pwd|echo|tree|file|stat|which|type|command|grep|uname|cd)\\b.*|[\\w./+-]+ +(compose +)?(--?v(ersion)?|version)\\s*)?"), changes("[<>`]|\\$\\(|-delete|-exec");
    const std::string s = std::regex_replace(command, quiet, ""); if (s.size() > 3000 || std::regex_search(s, changes)) return false;
    for (std::sregex_token_iterator i(s.begin(), s.end(), sep, -1), e; i != e; ++i) if (!std::regex_match(i->str(), looks)) return false;
    return true;
}

static bool wants_arguments(const std::string& code) { static const std::regex r("\\bargv\\b|\\bargparse\\b"); return std::regex_search(code, r); }

// Asked for a relay with frp, the real Qwen4 made up the name of the image, and wrote ${VPS_HOST} into a file that only frp reads. Neither can be seen by running it here: there is no Docker.
static const std::regex kAgreed("(?:^|\\n)[ \\t]*(?:-[ \\t]+)?(?:accept_?|(?:[a-z0-9]+_){1,3})?eula[ \\t]*[:=][ \\t]*[\"']?(?:\\$\\{[a-z0-9_]+:?-)?true|(?:echo|printf)[^\\n]*eula[ \\t]*=[ \\t]*true[^\\n]*>|s/eula=false/eula=true", std::regex::icase);
// With no search left, the real Qwen4 told the user to download a program from a site that it had made up. Whoever owns such a name can put anything there.
std::vector<std::string> CodeTools::made_up(const std::string& path, const std::string& text, const std::string& known) {
    static const std::regex where("(\\.(md|markdown|txt|sh|bat|cmd|ps1|ya?ml)|(^|/)Dockerfile)$", std::regex::icase), address("https?://([A-Za-z0-9-]+(\\.[A-Za-z0-9-]+)*\\.[A-Za-z]{2,})(?![A-Za-z0-9.-]*[$<{%])"), stands_in("(^|[.-])(example|your|my|sample|test|placeholder|domain|host|localhost|server|foo|bar|xxx+|abc[0-9]*)[a-z0-9]*([.-]|$)|\\.(local|lan|internal|invalid|localhost|tld|arpa)$", std::regex::icase);
    static const std::regex everywhere("(^|\\.)(github\\.(com|io)|githubusercontent\\.com|gitlab\\.com|bitbucket\\.org|codeberg\\.org|google\\.com|googleapis\\.com|gstatic\\.com|microsoft\\.com|visualstudio\\.com|aka\\.ms|apple\\.com|mozilla\\.org|w3\\.org|schema\\.org|json-schema\\.org|python\\.org|pypa\\.io|readthedocs\\.io|nodejs\\.org|nodesource\\.com|npmjs\\.(com|org)|jsdelivr\\.net|unpkg\\.com|cloudflare\\.com|trycloudflare\\.com|docker\\.com|docker\\.io|debian\\.org|ubuntu\\.com|alpinelinux\\.org|archlinux\\.org|fedoraproject\\.org|redhat\\.com|kernel\\.org|gnu\\.org|freedesktop\\.org|oracle\\.com|java\\.com|openjdk\\.org|java\\.net|adoptium\\.net|azul\\.com|amazon\\.com|amazonaws\\.com|minecraft\\.net|mojang\\.com|minecraft\\.wiki|papermc\\.io|fabricmc\\.net|minecraftforge\\.net|spigotmc\\.org|modrinth\\.com|curseforge\\.com|geysermc\\.org|playit\\.gg|ngrok\\.com|tailscale\\.com|wireguard\\.com|openvpn\\.net|zerotier\\.com|letsencrypt\\.org|eff\\.org|nginx\\.(org|com)|apache\\.org|haproxy\\.(org|com)|traefik\\.io|gofrp\\.org|tcpshield\\.com|duckdns\\.org|noip\\.com|steampowered\\.com|discord\\.(com|gg)|wikipedia\\.org|stackoverflow\\.com|youtube\\.com|x\\.com|twitter\\.com|sqlite\\.org|postgresql\\.org|mysql\\.com|mariadb\\.org|redis\\.io|php\\.net|go\\.dev|golang\\.org|rust-lang\\.org|rustup\\.rs|crates\\.io|ruby-lang\\.org|git-scm\\.com|ietf\\.org|rfc-editor\\.org|opensource\\.org|creativecommons\\.org|obsidian\\.md|huggingface\\.co|httpbin\\.org|open-meteo\\.com|openstreetmap\\.org|shields\\.io|brew\\.sh|chocolatey\\.org|ssh\\.com|openssh\\.com)$", std::regex::icase);
    std::vector<std::string> r; if (!std::regex_search(path, where)) return r;
    for (std::sregex_iterator i(text.begin(), text.end(), address), e; i != e && r.size() < 6; ++i) {
        std::string x = (*i)[1]; for (char& k : x) k = (char)std::tolower((unsigned char)k); if (x.starts_with("www.")) x.erase(0, 4);
        if (known.find(x) != known.npos || std::regex_search(x, stands_in) || std::regex_search(x, everywhere) || std::find(r.begin(), r.end(), x) != r.end()) continue; r.push_back(x);
    }
    return r;
}
std::string CodeTools::without_guesses(std::string s) {
    static const std::regex note("(?:アドレス|イメージの名前|the address|the name of the image) ([^\\n]*?) (?:は、調べた結果のどこにも|stands in nothing that was found)"); std::set<std::string> l;
    for (std::sregex_iterator i(s.begin(), s.end(), note), e; i != e; ++i) { std::istringstream in((*i)[1].str()); for (std::string x; std::getline(in, x, ',');) { x = x.substr(std::min(x.find_first_not_of(' '), x.size())); x = x.substr(0, x.find(" (")); if (x.size() > 3) l.insert(x); } }
    for (auto& x : l) for (size_t p = 0; (p = s.find(x, p)) != s.npos;) s.erase(p, x.size()); return s;
}
std::string CodeTools::doubts(const std::string& path, const std::string& text, const std::vector<Workshop::File>& all, const std::string& known, const std::string* found) {
    static const std::regex image("(?:^|\\n)[ \\t]*(?:-[ \\t]+)?(?:image:|FROM)[ \\t]+[\"']?(?:docker\\.io/)?([a-z0-9._-]+(?:/[a-z0-9._-]+)+)"), value("\\$\\{([A-Z][A-Z0-9_]*)[^}\\n]*\\}"), config("\\.(toml|ini|cfg|conf|properties|json|ya?ml)$"), compose("(^|/)(docker-)?compose[^/]*\\.ya?ml$"), actions("(^|/)\\.(github|gitlab)[^/]*(/|$)");
    static const std::regex there("cloudflare/cloudflared|itzg/minecraft-(server|bedrock-server)|snowdreamtech/frp[cs]|grafana/grafana|prom/prometheus|portainer/portainer-ce|jellyfin/jellyfin|vaultwarden/server|louislam/uptime-kuma|alpine/socat|jc21/nginx-proxy-manager|pihole/pihole|adguard/adguardhome|homeassistant/home-assistant|gitea/gitea|n8nio/n8n|ollama/ollama|(lscr\\.io/)?linuxserver/wireguard|(ghcr\\.io/)?playit-cloud/playit-agent|playitcloud/playit");  // these are, and much used
    std::string r; std::set<std::string> had;
    for (std::sregex_iterator i(text.begin(), text.end(), image), e; i != e; ++i) if (const std::string x = (*i)[1]; known.find(x) == known.npos && !std::regex_match(x, there)) had.insert(x);
    if (!had.empty()) { for (auto& x : had) r += (r.empty() ? "" : ", ") + x; r = "Not known to exist: " + r + ". This name of an image stands in nothing that was found or said here. Look it up with web_search if that is possible, and mend the file if it is another one. If not, the user has to be told that it was not checked."; }
    if (std::any_of(had.begin(), had.end(), [](auto& x) { return x.find("playit") != x.npos; })) r += " The image of playit.gg itself is ghcr.io/playit-cloud/playit-agent, and it takes the secret key from the variable SECRET_KEY.";
    if (std::any_of(had.begin(), had.end(), [](auto& x) { const std::string n = x.substr(x.rfind('/') + 1); return n == "frps" || n == "frpc" || n == "frp"; })) r += " frp has no image of its own; those in use are snowdreamtech/frps for the VPS and snowdreamtech/frpc for the PC at home, which read /etc/frp/frps.toml and /etc/frp/frpc.toml.";  // it left the name out: 「fatedier/frps のイメージ名を確かめられていない」
    if (static const std::regex playit("(ghcr\\.io/playit-cloud/playit-agent|playitcloud/playit)([^A-Za-z-]|$)"); std::regex_search(path, compose) && std::regex_search(text, playit) && text.find("SECRET_KEY") == text.npos && text.find("env_file") == text.npos) r += (r.empty() ? "" : "\n") + ("The agent of playit.gg in " + path + " takes its secret key from the variable SECRET_KEY, which stands nowhere there: environment: SECRET_KEY: ${PLAYIT_SECRET_KEY}, with the value in .env.");
    if (const auto l = made_up(path, text, found ? *found : known); !l.empty()) { r += r.empty() ? "" : "\n"; r += "Not known to exist: "; for (auto& x : l) r += (&x == &l[0] ? "" : ", ") + x; r += ". This address, in " + path + ", stands in nothing that was found or said here: it comes from your memory or is made up. Somebody else can own that name, and the user would run a program from there. Look it up with web_search if that is possible. If not, take a way whose address is sure (as playit.gg, or github.com/fatedier/frp for frp), or write that the user has to look for the official site, and leave the address out."; }
    // Services for the VPS and for the PC at home stood in one file, and nothing led from the one to the other. docker compose starts all of them where it is called.
    static const std::regex service("(^|\\n)[ \\t]+image:"), away("(^|[^A-Za-z])vps([^A-Za-z]|$)", std::regex::icase), home("自宅|家のPC|(^|[^A-Za-z])home([^A-Za-z/]|$)", std::regex::icase), of_one("home|vps|relay|local|自宅|中継", std::regex::icase), game("image:[^\\n]*(minecraft|palworld|valheim|terraria|game)", std::regex::icase), relays("image:[^\\n]*(socat|haproxy|nginx|traefik|frps|gost|rinetd|envoy)", std::regex::icase), into_home("((^|\\n)[ \\t]*server[ \\t]|socat|haproxy|nginx|proxy_pass|iptables|ssh)[^\\n]*(home[A-Za-z_-]*ip|自宅[^\\n]{0,12}ip)", std::regex::icase), opened("ポート(の|を|)(開放|転送|開け)|ポートフォワ|ルーター|ルータ|port[ -]?forward|router", std::regex::icase);
    if (std::regex_search(path, compose) && std::distance(std::sregex_iterator(text.begin(), text.end(), service), std::sregex_iterator()) > 1 && std::regex_search(text, away) && ((std::regex_search(text, home) && !std::regex_search(path.substr(path.rfind('/') + 1), of_one)) || (std::regex_search(text, game) && std::regex_search(text, relays))))
        r += (r.empty() ? "" : "\n") + ("This cannot work: " + path + " holds services for two machines, the VPS and the PC at home, and docker compose starts all of them on the one where it is called. Keep " + path + " for the PC at home, with only what runs there, and write what runs on the VPS into a second file, such as docker-compose.vps.yml. Then look at the way between them: from the VPS, what does it connect to, under which address and port, and what at home listens for it or has built the connection from there? cloudflared on the server's side alone does not do that: the VPS would have to run cloudflared access tcp as well. frp, WireGuard and an SSH tunnel (ssh -R) are built from home and need no open port there.");
    // Said near it, that is: a title among the sources, "Without Port Forwarding", had kept this silent about a way through nginx
    if (std::smatch m; std::regex_search(text, m, into_home) && [&] { const size_t at = size_t(m.position(0)), from = at > 900 ? at - 900 : 0; return !std::regex_search(text.substr(from, at - from + 1500), opened); }())
        r += (r.empty() ? "" : "\n") + ("In " + path + " the relay connects to the address of the home from outside. That reaches the server only if the port is forwarded in the router at home, and the firewall there has to let in nobody but the relay; else whoever finds the address gets in. Say so there with the steps, or let the home build the connection (frp, WireGuard, ssh -R), which needs no open port.");
    // A relay that goes on to its own port, and a tunnel in a container: localhost there is the container, and the bare alpine has no ssh. All three stood in one order.
    static const std::regex itself("tcp[46]?-listen:([0-9]+)[^#]{0,160}?tcp[46]?(-connect)?:(localhost|127\\.0\\.0\\.1):\\1([^0-9]|$)", std::regex::icase), to_own("-[A-Za-z]*R[ \\t]*[^ \\t\\n]*:(localhost|127\\.0\\.0\\.1):[0-9]"), bare("image:[ \\t]*[\"']?alpine(:[^\\n]*)?(\\n|$)"), with_ssh("(^|[^A-Za-z/_.-])ssh[ \\t]+[^\\n]*-");
    if (std::smatch m; std::regex_search(text, m, itself))
        r += (r.empty() ? "" : "\n") + ("In " + path + " the relay listens on port " + m[1].str() + " and goes on to localhost:" + m[1].str() + ", which is itself: nothing comes through. Where ssh -R opens that port on the VPS with GatewayPorts yes, no socat is needed there: leave it out, and with it what is only there for it. Else ssh -R takes another port, such as 25566, and socat goes on to that one.");
    const auto text_of = [&](const std::string& p) { if (p == path) return text; for (auto& f : all) if (f.path == p) return f.data; return std::string(); };
    std::vector<std::string> yards; if (std::regex_search(path, compose)) yards.push_back(path); else if (path.ends_with(".sh")) for (auto& f : all) if (f.path != path && std::regex_search(f.path, compose)) yards.push_back(f.path);
    for (auto& yard : yards) {
        const std::string what = text_of(yard), folder = yard.substr(0, yard.rfind('/') == yard.npos ? 0 : yard.rfind('/') + 1); static const std::regex mounts("-[ \\t]*[\"']?\\./([^:\\n]+\\.sh):"); std::string in = what; bool mine = yard == path;
        for (std::sregex_iterator i(what.begin(), what.end(), mounts), e; i != e; ++i) { const std::string p = folder + (*i)[1].str(); in += "\n" + text_of(p); mine |= p == path; }
        if (!mine || !std::regex_search(in, with_ssh)) continue;
        if (std::regex_search(what, bare) && in.find("apk add") == in.npos) r += (r.empty() ? "" : "\n") + ("The image alpine in " + yard + " has no ssh in it, so the container ends at once: first apk add --no-cache openssh-client in its command. Or leave out the container and run ssh -R on the PC itself.");
        if (std::regex_search(in, to_own) && what.find("network_mode: host") == what.npos && what.find("network_mode: \"host\"") == what.npos) r += (r.empty() ? "" : "\n") + ("In a container localhost is that container and not the PC: ssh -R in " + yard + " has to go on to the name of the service, as in ssh -N -R 0.0.0.0:25565:minecraft:25565 user@vps, where the service is called minecraft.");
    }
    static const std::regex wrong_way("ssh[ \\t][^\\n]*-[A-Za-z]*R[ \\t]*[^\\n]*@[^ \\t\\n]*(home|自宅)", std::regex::icase), reverse("(^|[^A-Za-z])ssh[ \\t][^\\n]*-[A-Za-z]*R[ \\t]*[^\\n]*:[0-9]");
    if (std::regex_search(text, wrong_way))
        r += (r.empty() ? "" : "\n") + ("In " + path + " ssh -R goes the wrong way: it opens the port on the machine that it logs in to. So it has to run on the PC at home and log in to the VPS (ssh -N -R 0.0.0.0:25565:localhost:25565 user@vps), and a service for it belongs on the PC at home, not on the VPS. Mend it, also where the instructions say on which machine it is set up.");
    else if (std::regex_search(text, reverse) && text.find("GatewayPorts") == text.npos && std::none_of(all.begin(), all.end(), [&](auto& f) { return f.data.find("GatewayPorts") != f.data.npos; }))
        r += (r.empty() ? "" : "\n") + ("In " + path + " ssh -R opens the port on the VPS only for the VPS itself, unless the sshd_config there has the line GatewayPorts yes and sshd was started again. Say so in the instructions, with the port that the firewall of the VPS has to let in.");
    // Told of GatewayPorts, it wrote "clientspecified" there and left the command as it was, with an option that does nothing for -R.
    else if (static const std::regex chosen("GatewayPorts[ \\t]+clientspecified"), bound("-[A-Za-z]*R[ \\t]*[\"']?(0\\.0\\.0\\.0|\\*|\\[?::\\]?)?:[0-9]"); std::regex_search(text, reverse) && !std::regex_search(text, bound) && (std::regex_search(text, chosen) || std::any_of(all.begin(), all.end(), [&](auto& f) { return f.path != path && std::regex_search(f.data, chosen); })))
        r += (r.empty() ? "" : "\n") + ("In " + path + " ssh -R opens the port on the VPS only for the VPS itself: with GatewayPorts clientspecified the address has to stand in the command, in front of the port: -R 0.0.0.0:25565:… with the rest as it is. The simplest is the line GatewayPorts yes in the sshd_config of the VPS. The option -o GatewayPorts=yes in the command changes nothing for -R.");
    static const std::regex paper("(^|/)(?!eula\\.txt$)[^/]*\\.(md|markdown|txt)$", std::regex::icase), asks("同意|読ん|agree|read the", std::regex::icase);  // instructions that leave it to the user; eula.txt itself is what counts
    if (std::regex_search(text, kAgreed) && !(std::regex_search(path, paper) && std::regex_search(text, asks))) r += (r.empty() ? "" : "\n") + ("In " + path + " an agreement to the terms of use (EULA) is given in the user's name. Only they can give it. Unless they have said that they agree, write false there, or leave the value to be filled in, and tell them where the terms stand and what to change once they have read them.");
    static const std::regex starts("(^|\\n)[ \\t]*command:([^\\n]*[^\\w-])?tunnel([^\\w-][^\\n]*)?(?=\\n|$)"), runs_it("[^\\w-]run([^\\w-]|$)|--url|--hello-world");
    if (std::smatch m; std::regex_search(path, compose) && text.find("cloudflare/cloudflared") != text.npos && std::regex_search(text, m, starts) && !std::regex_search(m.str(), runs_it) && trimmed(m.str()).back() != '[') r += (r.empty() ? "" : "\n") + ("In " + path + " cloudflared tunnel stands without the word run: it starts no tunnel that way. As in command: tunnel --no-autoupdate run, with TUNNEL_TOKEN in the environment.");
    // Three things in one order: the token where the name of the tunnel belongs, --config behind run, and a check of its health by a shell that the image does not have
    { static const std::regex token("(^|\\n)[ \\t]*tunnel:[ \\t]*[\"']?[$<{%]*[A-Za-z_]*token", std::regex::icase), no_key("(^|\\n)[ \\t]*credentials-file:[ \\t]*[^\\n#]*\\.ya?ml", std::regex::icase), late("[^\\w-]run[^\\w-][^\\n]*--config([^\\w-]|$)"), needs("(CMD-SHELL|[^\\w-](sh|bash|wget|curl|nc|pgrep)[^\\w-])"), health("(^|\\n)[ \\t]*test:([^\\n]*(\\n[ \\t]*-[^\\n]*)*)"), own("(^|\\n)([ \\t]*)(-[ \\t]*)?image:[ \\t]*[\"']?(docker\\.io/)?cloudflare/cloudflared");
      if (text.find("ingress:") != text.npos && (std::regex_search(text, token) || std::regex_search(text, no_key))) r += (r.empty() ? "" : "\n") + ("cloudflared cannot use " + path + " like this: tunnel: takes the name or the UUID of the tunnel, and credentials-file: the .json that cloudflared tunnel create has made, not a token and not this file. There are two ways, and only one of them is to be taken. With this file: the user calls cloudflared tunnel login and cloudflared tunnel create NAME, that .json is mounted into the container, and there is no TUNNEL_TOKEN. With TUNNEL_TOKEN: the name and where it goes to (tcp://minecraft:25565) are set in the dashboard, and this file, its mount and --config are left out.");
      if (std::regex_search(path, compose) || path.ends_with(".sh")) for (auto& l : lines_of(text)) if (l.find("tunnel") != l.npos && std::regex_search(l, late)) { r += (r.empty() ? "" : "\n") + ("In " + path + " --config stands behind run, where cloudflared does not take it: tunnel --no-autoupdate --config /etc/cloudflared/config.yml run."); break; }
      if (std::regex_search(path, compose)) for (std::sregex_iterator i(text.begin(), text.end(), own), e; i != e; ++i) {  // the lines of that service, above and below
          const size_t deep = (*i)[2].length(), at = size_t(i->position(0)) + (*i)[1].length(); const auto l = lines_of(text); size_t n = size_t(std::count(text.begin(), text.begin() + at, '\n')), a = n, b = n + 1; const auto in = [&](const std::string& x) { const size_t s = x.find_first_not_of(" \t"); return s == x.npos || x[s] == '#' || s >= deep; };
          while (a && in(l[a - 1])) a--; while (b < l.size() && in(l[b])) b++; std::string part; for (size_t j = a; j < b; j++) part += "\n" + l[j]; std::smatch h;
          if (std::regex_search(part, h, health) && std::regex_search(h[2].first, h[2].second, needs)) { r += (r.empty() ? "" : "\n") + ("In " + path + " the healthcheck of cloudflared can never pass: its image holds nothing but that program, no shell, no wget, no curl and no nc. For a tunnel it is test: [\"CMD\", \"cloudflared\", \"tunnel\", \"--metrics\", \"localhost:20241\", \"ready\"], with --metrics localhost:20241 in front of run in its command, too. For cloudflared access tcp leave the healthcheck out."); break; } } }
    // With no search left, the real Qwen4 promised: 「参加者は mc.example.com を入力するだけで接続できる」, with the tunnel alone.
    static const std::regex kind("(^|\\n)[ \\t]*(-[ \\t]*)?service:[ \\t]*[\"']?([a-z][a-z0-9+]*)://", std::regex::icase), known_kind("https?|unix(\\+tls)?|tcp|ssh|rdp|smb", std::regex::icase), tunnel("cloudflare/cloudflared|cloudflared[ \\t]+tunnel|service:[ \\t]*tcp://", std::regex::icase), own_program("cloudflared access|access tcp", std::regex::icase), nothing_else("(cloudflared|vpn|ランチャー|ソフト|アプリ|何も)[^\\n]{0,80}(入れさせない|入れさせず|入れなくて|インストールさせない|インストールしない|インストールなし|インストール不要)|アドレス[^\\n]{0,40}(だけ|のみ)[^\\n]{0,40}(入れる|入れて|参加|接続|つなが)|(only|just) (enter|type|need)[^\\n]{0,40}address", std::regex::icase);
    std::smatch m; if (text.find("ingress:") != text.npos && std::regex_search(text, m, kind) && !std::regex_match(m[3].str(), known_kind)) r += (r.empty() ? "" : "\n") + ("cloudflared knows no service of the kind " + m[3].str() + ":// (" + path + "): for a Minecraft server it is tcp://, as in service: tcp://minecraft:25565.");
    if (static const std::regex bare("(^|\\n)[ \\t]*(-[ \\t]*)?service:[ \\t]*[\"']?([A-Za-z0-9_.-]+:[0-9]{2,5})[\"']?[ \\t]*(?=\\n|#|$)"); text.find("ingress:") != text.npos && std::regex_search(text, m, bare) && !m[3].str().starts_with("http_status:")) r += (r.empty() ? "" : "\n") + ("In " + path + " service: " + m[3].str() + " names no kind, and cloudflared refuses that. For a Minecraft server it is service: tcp://" + m[3].str() + ".");
    { std::string both = text; for (auto& f : all) if (f.path != path) both += "\n" + f.data; std::vector<Workshop::File> now = {{path, text}}; for (auto& f : all) if (f.path != path) now.push_back(f);
      if (std::regex_search(text, tunnel) && std::regex_search(both, tunnel) && std::regex_search(both, game) && (!std::regex_search(both, own_program) || std::regex_search(known, nothing_else)) && !CodeTools::relays(now)) r += (r.empty() ? "" : "\n") + std::string("A Cloudflare Tunnel alone lets no player in who only types the address into Minecraft: for a plain TCP connection each player has to run cloudflared too (cloudflared access tcp --hostname NAME --url localhost:25565), or Cloudflare Spectrum is needed, which costs money. If the players are to install nothing, a relay is needed that Minecraft can reach by itself: a service for that such as playit.gg, which has a free plan, or a VPS, which costs money every month and to which the PC at home builds the connection (ssh -N -R, frp or WireGuard). Write its files and steps now, beside the tunnel, and write nowhere that the address is enough with the tunnel alone. To name it in the instructions is not enough. For playit.gg it is one more service in the compose file, with image: ghcr.io/playit-cloud/playit-agent, network_mode: \"service:NAME\" with the name of the service of the server, and SECRET_KEY: ${PLAYIT_SECRET_KEY} under environment:, that variable in .env.example, and in the instructions where the key comes from (the user makes the agent on https://playit.gg) and that a tunnel for Minecraft Java to 127.0.0.1 and 25565 is added there."); }
    // The user had asked for what costs nothing, and got a VPS for 5 dollars a month, with an frps on it that anybody could use.
    { static const std::regex own("vps[^\\n]{0,40}(持って|借りて(い|る|あ)|契約済|あります|have|already)|(have|own|rent)[^\\n]{0,24}vps", std::regex::icase), free_way("playit|無料[^\\n]{0,12}(中継|トンネル)サービス", std::regex::icase), to_rent("vps[^\\n]{0,60}(契約|借り|レンタル|用意|準備|作成|使用|利用|経由|推奨)|(契約|借り|レンタル|用意|準備|外部|推奨)[^\\n]{0,40}vps|\\b(rent|get|prepare|set up|create)\\b[^\\n]{0,24}\\bvps\\b", std::regex::icase), of_game("minecraft|マイクラ|マインクラフト", std::regex::icase), port("(^|\\n)[ \\t]*bind_?port[ \\t]*=", std::regex::icase), secret("auth\\.(token|method|tokenSource)|(^|\\n)[ \\t]*token[ \\t]*=|\\[auth\\]", std::regex::icase);
      std::string both = text; for (auto& f : all) if (f.path != path) both += "\n" + f.data;
      if (std::regex_search(path, paper) && std::regex_search(text, to_rent) && std::regex_search(both, of_game) && [&] { std::vector<Workshop::File> now = {{path, text}}; for (auto& f : all) if (f.path != path) now.push_back(f); return CodeTools::relays(now); }() && !std::regex_search(both, free_way) && !std::regex_search(known, own))
          r += (r.empty() ? "" : "\n") + ("The way in " + path + " needs a VPS, which costs money every month, and no way without that is named. playit.gg relays Minecraft Java Edition in its free plan: its agent runs on the PC at home and builds the connection from there, and the players only type the address that it gives out. Name it in " + path + " as the first way, with its steps, and that its limits stand on https://playit.gg; the VPS is the second. Add it with edit_file; the rest stays.");
      if (std::regex_search(text, port) && !std::regex_search(both, secret)) r += (r.empty() ? "" : "\n") + ("The frps in " + path + " has no auth.token: whoever finds it can open ports on that VPS. Write auth.token = \"...\" into frps.toml and the same one into frpc.toml, a long random value that the user makes, such as with openssl rand -hex 32, and say so in the instructions."); }
    // Three ways that looked right and let nobody in, all of them in one order: the agent of playit.gg in a network of its own, names put on the list over an RCON that was turned off, and a VPS that was to come through the tunnel by itself.
    { static const std::regex agent("(^|\\n)[ \\t]*(-[ \\t]*)?image:[^\\n]*playit", std::regex::icase), shares("network_mode:"), by_name("(^|[^/A-Za-z.])(minecraft|mc|server):[0-9]{4,5}", std::regex::icase), rcon("rcon-cli"), no_rcon("enable_rcon[\"']?[ \\t]*[:=][ \\t]*[\"']?false", std::regex::icase),
          offered("service:[ \\t]*tcp://", std::regex::icase), over_both("(vps|:25565)[^\\n]{0,40}(→|─|->|=>|-->)[^\\n]{0,20}cloudflared? ?(tunnel|トンネル)?[^\\n]{0,20}(→|─|->|=>|-->)[^\\n]{0,12}(自宅|home)|cloudflared (を|)[^\\n]{0,4}vps[^\\n]{0,8}に|vps[^\\n]{0,6}(で|に|side)[^\\n]{0,12}cloudflared[^\\n]{0,30}(起動|動か|インストール|入れ|置)", std::regex::icase), takes("access[ \\t]+tcp[ \\t]+[^\\n]*(0\\.0\\.0\\.0|\\*):|--url[ \\t]+[^\\n ]*0\\.0\\.0\\.0", std::regex::icase);
      std::string both = text; for (auto& f : all) if (f.path != path) both += "\n" + f.data;
      if (std::regex_search(path, compose) && std::regex_search(text, agent) && text.find("minecraft") != text.npos && !std::regex_search(text, shares) && ![&] {  // the address may stand in the instructions; where cloudflared is sent to says nothing about this agent
              std::istringstream in(both); for (std::string l; std::getline(in, l);) if (l.find("service:") == l.npos && l.find("->") == l.npos && l.find("→") == l.npos && l.find("=>") == l.npos && std::regex_search(l, by_name)) return true; return false; }())
          r += (r.empty() ? "" : "\n") + ("In " + path + " the agent of playit.gg has a network of its own, where 127.0.0.1 is that container itself: a tunnel to 127.0.0.1:25565 reaches no server. Give it network_mode: \"service:NAME\", with the name of the service of the server, so that it shares its network, and take networks: out of the agent. The instructions then name 127.0.0.1 and 25565 as the local address of the tunnel.");
      if (std::regex_search(both, rcon) && std::regex_search(both, no_rcon) && (std::regex_search(text, rcon) || std::regex_search(text, no_rcon))) r += (r.empty() ? "" : "\n") + std::string("rcon-cli talks with the server over RCON, and ENABLE_RCON is false: none of those commands does anything. Take ENABLE_RCON out: with itzg/minecraft-server it is on by itself, and its port is not opened to the outside as long as ports: does not name it.");
      if (std::regex_search(path, paper) && std::regex_search(text, over_both) && std::regex_search(both, offered) && !std::regex_search(both, takes)) r += (r.empty() ? "" : "\n") + ("In " + path + " a VPS is to pass the players on through a Cloudflare Tunnel, but nothing takes them in there. What a tunnel offers as tcp:// comes out only where cloudflared access tcp runs. So the tunnel with its ingress runs on the PC at home; its name, such as mc.example.com, is led to the tunnel (cloudflared tunnel route dns) and not to the IP of the VPS; and on the VPS runs cloudflared access tcp --hostname mc.example.com --url 0.0.0.0:25565. Say for each step on which of the two machines it is done."); }
    if (static const std::regex lists("(^|/)(whitelist|ops|banned-players|banned-ips)\\.json$"); std::regex_search(path, m, lists) && !trimmed(text).starts_with("["))  // {"configVersion": 1, "entries": []}, by the real Qwen4
        r += (r.empty() ? "" : "\n") + ("The server of Minecraft reads " + path + " as a list, and cannot read it like this. Empty it is just [], and the server fills it by itself: the instructions say with which command of its console, such as whitelist add NAME. Write [] there.");
    if (static const std::regex example("(^|/)\\.env(\\.(example|sample|template))?$"), given("(?:^|\\n)([A-Z][A-Z0-9_]{2,})="); std::regex_search(path, example)) {  // the user sets the memory there, and nothing happens
        const std::string at = path.substr(0, path.rfind('/') + 1); std::string rest, l; bool stack = false, whole = false; for (auto& f : all) if (f.path != path && f.path.starts_with(at) && !std::regex_search(f.path, paper)) { rest += f.data + "\n"; if (std::regex_search(f.path, compose)) stack = true; if (f.data.find("env_file") != f.data.npos) whole = true; }
        if (stack && !whole) for (std::sregex_iterator i(text.begin(), text.end(), given), e; i != e; ++i) if (const std::string x = (*i)[1]; !x.starts_with("COMPOSE_") && !std::regex_search(rest, std::regex("(^|[^A-Z0-9_])" + x + "([^A-Z0-9_]|$)"))) l += (l.empty() ? "" : ", ") + x;
        if (!l.empty()) r += (r.empty() ? "" : "\n") + ("Nobody reads these values of " + path + ": " + l + ". The user would change them, and nothing would happen. Put each of them where it belongs in docker-compose.yml, as in MEMORY: ${MEMORY:-2G}, or take it out here."); }
    if (const std::string x = unset(path, text, all); !x.empty()) r += (r.empty() ? "" : "\n") + x;
    const std::string name = path.substr(path.rfind('/') + 1);
    if (std::regex_search(path, config) && !std::regex_search(path, compose) && !std::regex_search(path, actions) && std::regex_search(text, m, value) && std::none_of(all.begin(), all.end(), [&](auto& f) { return f.path != path && (f.data.find("envsubst") != f.data.npos || (f.data.find("sed ") != f.data.npos && f.data.find(name) != f.data.npos)); }))
        r += (r.empty() ? "" : "\n") + ("Nobody puts a value in for ${" + m[1].str() + "} in " + path + ": docker compose does it only in its own file, not in one that it hands on. Either the setup script makes this file and fills the values in (envsubst or sed), or it is written in the way in which the program that reads it takes them from the environment.");
    return r;
}

// Instructions for something that several machines have a part in. An agent has a check of its own for that.
bool CodeTools::walks(const std::string& path, const std::string& text, const std::vector<Workshop::File>& all) {
    static const std::regex prose("\\.(md|markdown|txt)$", std::regex::icase), between("中継|トンネル|リバースプロキシ|(^|[^A-Za-z])(vps|relay|tunnel|frps?|reverse proxy)([^A-Za-z]|$)", std::regex::icase);
    return std::regex_search(path, prose) && std::regex_search(text, between) && std::any_of(all.begin(), all.end(), [&](auto& f) { return serves(f.path, f.data); });
}
// 「[OK] 参加者はドメイン名だけで接続可能」 stood in a text that the program printed, and was taken for a check. It was not even so.
bool CodeTools::only_says(const std::string& code) {
    std::string rest; size_t words = 0; bool filled = false;
    for (size_t i = 0; i < code.size();) {
        const char c = code[i];
        if (c == '#') { while (i < code.size() && code[i] != '\n') i++; continue; }
        if (c != '"' && c != '\'') { rest += c; i++; continue; }
        const std::string q = code.compare(i, 3, std::string(3, c)) == 0 ? std::string(3, c) : std::string(1, c); const bool f = !rest.empty() && (rest.back() == 'f' || rest.back() == 'F'); size_t e = i + q.size();
        while (e < code.size() && code.compare(e, q.size(), q) != 0) e += code[e] == '\\' ? 2 : 1;
        e = std::min(e, code.size()); words += e - i - q.size(); filled |= f && code.substr(i, e - i).find('{') != std::string::npos; rest += "\"\""; i = std::min(e + q.size(), code.size());
    }
    static const std::regex line("[ \\t]*((print[ \\t]*\\(|[A-Za-z_]\\w*[ \\t]*=(?!=))[ \\t]*([rRbBuUfF]?\"\"|[A-Za-z_]\\w*|\\*[ \\t]*[0-9]+|[+,()]|[ \\t\\n])*)?[ \\t]*"), calls("[A-Za-z_]\\w*[ \\t]*\\("), prints("^print[ \\t]*\\($");
    if (words < 200 || filled || rest.find("print") == rest.npos || rest.size() > 20000) return false;
    for (std::sregex_iterator i(rest.begin(), rest.end(), calls), e; i != e; ++i) if (!std::regex_search(i->str(), prints)) return false;
    std::istringstream in(rest); int open = 0;
    for (std::string l; std::getline(in, l);) {
        if (open <= 0 && !std::regex_match(l, line)) return false;
        open += int(std::count(l.begin(), l.end(), '(')) - int(std::count(l.begin(), l.end(), ')'));
    }
    return true;
}
// What only runs where Docker, Java or a system with services is
bool CodeTools::serves(const std::string& path, const std::string& text) {
    static const std::regex file("(^|/)((docker-)?compose[^/]*\\.ya?ml|Dockerfile|[^/]+\\.service)$"), script("(^|\\n|&&|;)[ \\t]*((sudo|exec|nohup|if|!)[ \\t]+)*(docker|docker-compose|java|systemctl|cloudflared|frp[cs])[ \\t]"), kind("\\.(sh|bat|cmd|ps1)$");
    return std::regex_search(path, file) || (std::regex_search(path, kind) && std::regex_search(text, script));
}

// A batch file whose lines end with LF alone goes wrong on Windows now and then (labels, goto). The real Qwen4 tried for ten rounds to put that right, in a copy.
bool CodeTools::for_windows(const std::string& path) { static const std::regex r("\\.(bat|cmd)$", std::regex::icase); return std::regex_search(path, r); }
std::string CodeTools::line_ends(const std::string& path, const std::string& text) {
    const bool plain = std::all_of(text.begin(), text.end(), [](unsigned char x) { return x < 0x80; }); static const std::string mark = "\xEF\xBB\xBF";
    if (path.ends_with(".ps1") && !plain && !text.starts_with(mark)) return mark + text;  // else the PowerShell of Windows takes it for the code page of the system
    if (!for_windows(path)) return text;
    // cmd reads a batch file in the code page of the system, in Japan 932: what stands there in UTF-8 comes out as garbage, and can swallow the end of a line with the command after it
    if (static const std::regex page("(^|\\n)[ \\t@]*chcp[ \\t]", std::regex::icase), off("[ \\t]*@echo[ \\t]+off[ \\t]*\\r?\\n", std::regex::icase); !plain && !std::regex_search(text, page)) {
        std::smatch m; const size_t at = std::regex_search(text, m, off, std::regex_constants::match_continuous) ? m.length(0) : 0; return line_ends(path, text.substr(0, at) + (at ? "" : "@") + "chcp 65001 >nul\n" + text.substr(at)); }
    std::string r; for (char c : text) if (c == '\n') r += "\r\n"; else if (c != '\r') r += c; return r;
}

std::string CodeTools::with_sources(const std::string& path, const std::string& text, const std::map<int, std::pair<std::string, std::string>>& sources) {
    static const std::regex prose("\\.(md|markdown|txt)$", std::regex::icase), number("\\[(\\d{1,3})\\](?![(:\\d])"); if (sources.empty() || !std::regex_search(path, prose)) return text;
    std::set<int> named; std::istringstream in(text); bool code = false; for (std::string l; std::getline(in, l);) {
        if (trimmed(l).starts_with("```")) { code = !code; continue; }
        if (!code) for (std::sregex_iterator i(l.begin(), l.end(), number), e; i != e; ++i) if (const auto s = sources.find(std::stoi((*i)[1])); s != sources.end() && !s->second.second.empty() && text.find(s->second.second) == text.npos) named.insert(s->first); }
    if (named.empty()) return text; std::string r = text; if (!r.ends_with('\n')) r += '\n'; const std::string head = std::any_of(text.begin(), text.end(), [](unsigned char x) { return x >= 0xE3 && x <= 0xE9; }) ? "\n## 出典\n\n" : "\n## Sources\n\n";
    if (const size_t i = r.rfind(head); i == r.npos || r.find("\n#", i + head.size()) != r.npos || r.find("\n- [", i) == r.npos) r += head;  // the list that is there goes on
    for (const int n : named) r += "- [" + std::to_string(n) + "] " + sources.at(n).first + " " + sources.at(n).second + "\n"; return r;
}

// Else a step of its own goes into it, with five to ten rounds.
// Texts and settings: that they were not run is no news. Each word of a result is read by the model, which takes as long as writing one where the parts come from the SSD.
static bool nothing_to_run(const std::string& path) {
    static const std::regex ends("(\\.(md|txt|ya?ml|json|toml|ini|conf|cfg|csv|env|example|sample|template|tmpl|properties)|(^|/)\\.(gitignore|dockerignore|env[a-z.]*)|(^|/)LICENSE)$", std::regex::icase); return std::regex_search(path, ends);
}
std::string CodeTools::reads_well(const std::string& path, const std::string& text) const {
    if (!host_.tries || !path.ends_with(".sh")) return "";
    Workshop::Job j; j.files = {{"check.sh", text}}; j.command = "sh -n check.sh"; j.seconds = 20; j.far = host_.far; j.apart = true; Workshop::Outcome r; try { r = host_.run(j, [](bool, std::string_view) {}); } catch (const std::exception&) { return ""; }
    if (r.code == 0 && !r.late && !r.stopped) return " sh -n finds no fault in it, so that need not be tried again.";
    if (static const std::regex other("^#!.*\\b(bash|zsh|ksh)\\b"); r.code < 1 || r.late || r.stopped || trimmed(r.err).empty() || std::regex_search(text.substr(0, text.find('\n')), other)) return "";  // what sh does not know may be right there
    std::string e = middle_cut(trimmed(r.err), 600); for (size_t i = 0; (i = e.find("check.sh", i)) != e.npos; i += path.size()) e.replace(i, 8, path); return " sh -n finds a fault in it, which has to be mended:\n" + e;
}

std::vector<Workshop::File> CodeTools::beside(const std::string& path) const {
    const auto top = [](const std::string& p) { return p.substr(0, p.find('/') == p.npos ? 0 : p.find('/') + 1); }; std::set<std::string> now, tops; if (!path.empty()) tops.insert(top(path));
    for (auto& x : done_) if (x.str("tool") == "write_file" && x.num("code") == 0) { now.insert(x.str("path")); if (path.empty()) tops.insert(top(x.str("path"))); }
    auto l = host_.files(); std::erase_if(l, [&](auto& f) { return !now.count(f.path) && !tops.count("") && !tops.count(top(f.path)); }); return l;
}
std::string CodeTools::doubt(const std::string& path, const std::string& text) {
    std::istringstream in(doubts(path, text, beside(path), known_, &found_)); std::string r; for (std::string l; std::getline(in, l);) if (!l.empty()) {
        // One name of an image after the other was tried, five of them, until one came round that it had been told of before.
        if (l.starts_with("Not known to exist")) { doubted_.insert(l); if (guesses_++ > 0) l += " Do not try one name after the other: a guess does not become right by not being named again."; } else if (!doubted_.insert(l).second) {
            // The real Qwen4 wrote the file once more with the same fault, was told nothing, and heard of it again when seven files were built on it: mending them took two minutes.
            if (!again_.insert(l).second) continue; l = "Still so, mend it now, before more is built on it: " + l; }
        r += (r.empty() ? "" : "\n") + l; }
    return r;
}
std::vector<std::string> CodeTools::ordered(const std::string& order) {
    static const std::regex file("[A-Za-z0-9_./-]*[A-Za-z0-9_-]*\\.(env\\.example|py|js|ts|html|css|sh|bat|ps1|ya?ml|toml|ini|conf|md|template)(\\.(template|example|sample|tmpl))?(?![A-Za-z0-9_/-])|\\bDockerfile\\b"), source("^(」|』|[ `\"'])*(を|から|は|の|)(読|見て|見た|参考|参照|もと|元に|使って|消|削除|作らない|作らなく|不要|要らない|いらない)|^[ `\"']*(is there|exists|as (a )?(source|model))", std::regex::icase), not_so("(without|delete|remove|no|read|see|look at|based on|use)[ `\"']+$", std::regex::icase);
    std::vector<std::string> r; if (!of_making(order)) return r; std::istringstream in(order); bool code = false;
    for (std::string l; std::getline(in, l) && r.size() < 24;) { if (l.starts_with("```")) code = !code; if (code || l.size() > 2000) continue;
        for (std::sregex_iterator i(l.begin(), l.end(), file), e; i != e; ++i) { std::string x = i->str(); const std::string after = l.substr(size_t(i->position(0)) + x.size(), 60), before = l.substr(0, size_t(i->position(0)));
            if (before.ends_with(':') || x.find("//") != x.npos || std::regex_search(after, source) || std::regex_search(before.size() > 40 ? before.substr(before.size() - 40) : before, not_so)) continue;
            if (x.starts_with("/work/")) x.erase(0, 6); if (x.starts_with("./")) x.erase(0, 2); if (x.empty() || x[0] == '/' || x.starts_with("../") || std::find(r.begin(), r.end(), x) != r.end()) continue;
            r.push_back(x); } }
    return r;
}
void CodeTools::wants(const std::string& order) { order_ = order; ordered_ = ordered(order); }
std::string CodeTools::next_name(const std::string& asked) {
    // In 91 of 95 changes the real Qwen4 wrote new, old, path: what vain() looks at came last, when all of the text was written.
    static const std::string kBegin = "<parameter=", kEnd = "\n</parameter>"; const size_t l = asked.rfind('\n') + 1; if (!l || asked.size() - l < kBegin.size() - 1 || asked.size() - l > 40 || asked.compare(l, kBegin.size() - 1, kBegin, 0, kBegin.size() - 1)) return "";
    const size_t f = asked.rfind("<function=", l); if (f == asked.npos) return ""; const std::string head = asked.substr(f, asked.find('\n', f) - f); std::vector<std::string> names; if (head == "<function=write_file>") names = {"path", "text"}; else if (head == "<function=edit_file>") names = {"path", "old", "new"}; else return "";
    for (size_t at = f + head.size() + 1; at < l;) {  // the arguments that are complete
        const size_t e = asked.find(">\n", at); if (asked.compare(at, kBegin.size(), kBegin) || e == asked.npos) return ""; std::erase(names, asked.substr(at + kBegin.size(), e - at - kBegin.size()));
        const size_t end = asked.find(kEnd, e + 1); if (end == asked.npos) return ""; at = end + kEnd.size(); while (at < l && asked[at] == '\n') at++;
    }
    if (names.empty()) return ""; const std::string whole = kBegin + names[0] + ">\n", now = asked.substr(l); return whole.starts_with(now) ? whole.substr(now.size()) : "";
}
std::string CodeTools::vain(const std::string& asked) {
    const size_t f = asked.rfind("<function="); if (f == asked.npos) return ""; const bool whole = asked.compare(f, 21, "<function=write_file>") == 0; if (!whole && asked.compare(f, 20, "<function=edit_file>")) return ""; size_t from = 0, till = 0;
    const auto find = [&](const char* name) { const std::string mark = std::string("<parameter=") + name + ">"; from = asked.find(mark, f); if (from == asked.npos) return false; from += mark.size(); if (from < asked.size() && asked[from] == '\n') from++; till = asked.find("</parameter>", from); return true; };
    if (!find("path") || till == asked.npos) return ""; std::string to = trimmed(asked.substr(from, till - from)); if (to.starts_with("/folder")) return ""; if (to.starts_with("/work/")) to.erase(0, 6); while (to.starts_with("./")) to.erase(0, 2); if (whole) { const bool was = moved_; to = in_folder(to); moved_ = was; }  // it does not stand there yet
    // To add 14 lines to instructions of 307, the real Qwen4 wrote all of them again, for 157 s. In 34 files that were written twice, three quarters were as before.
    if (whole) {
        // Asked for a server, it wrote a README, then a QUICKSTART.md and a PLAYIT_GUIDE.md that said the same: five minutes for what nobody had asked for.
        static const std::regex guide("(guide|quick[ _-]?start|manual|how[ _-]?to|instructions?|getting[ _-]?started|tutorial|summary|readme|research|findings|report|手順|ガイド|マニュアル|使い方|説明|はじめ|まとめ|調査|報告)[^/]*\\.(md|markdown|txt)$", std::regex::icase), first("(^|/)(readme|[^/]*(guide|instructions?|手順|ガイド|マニュアル|使い方|説明))[^/]*\\.(md|markdown|txt)$", std::regex::icase), asked_for("guide|manual|tutorial|quick ?start|report|ガイド|マニュアル|チュートリアル|使い方|まとめ|説明書|手順書|レポート|報告書|資料|文書", std::regex::icase);
        if (surplus_ < 2 && asked.find("<parameter=text>", till) != asked.npos && std::regex_search(to, guide) && !std::regex_search(order_, asked_for) && std::none_of(ordered_.begin(), ordered_.end(), [&](auto& x) { return to == x || to.ends_with("/" + x); })) {
            const auto l = host_.files(); const auto top = [](const std::string& p) { const size_t i = p.find('/'); return i == p.npos ? std::string() : p.substr(0, i); };
            if (std::none_of(l.begin(), l.end(), [&](auto& x) { return x.path == to; })) if (const auto i = std::find_if(l.begin(), l.end(), [&](auto& x) { return top(x.path) == top(to) && std::regex_search(x.path, first) && std::count(x.data.begin(), x.data.end(), '\n') >= kCopied; }); i != l.end()) { surplus_++; calls_++;
                return "That call was broken off: " + i->path + " holds the instructions already, and nobody has asked for " + to + ". One text is enough; a second one takes minutes and says the same. If something is missing in " + i->path + ", add it there with edit_file. Otherwise go on with what is not made yet, or come to the end."; }
        }
        if (copies_ > 1 || !find("text") || till != asked.npos) return ""; auto now = lines_of(asked.substr(from)); if (now.size() && !asked.ends_with('\n')) now.pop_back(); if ((int)now.size() < looked_at_) looked_at_ = 0; if ((int)now.size() < std::max(kCopied, looked_at_ + 10)) return ""; looked_at_ = (int)now.size();
        const auto l = host_.files(); const auto i = std::find_if(l.begin(), l.end(), [&](auto& x) { return x.path == to; }); if (i == l.end()) return ""; std::string text = i->data; std::erase(text, '\r'); const auto was = lines_of(text);
        size_t at = 0; std::vector<bool> same; for (auto& x : now) { size_t p = at; const size_t far = std::min(was.size(), at + (trimmed(x).size() < 3 ? 1 : 60)); while (p < far && was[p] != x) p++; same.push_back(p < far); if (p < far) at = p + 1; }
        if (std::count(same.end() - kCopied, same.end(), true) < kCopied - 2 || was.size() - at < kCopied) return ""; copies_++; calls_++;
        return "That call was broken off, and " + to + " is as it was, with all of its " + std::to_string(was.size()) + " lines: it was being written once more just as it is, and copying it takes minutes. Give only what is to be another, with edit_file: old = one to three lines as they stand there, new = what comes in their place. What is only added needs just the line before it as old, which then stands in new, too. Several places need several calls, and these can follow each other in one reply.";
    }
    if (!find("old")) return "";
    if (till == asked.npos) {
        const auto l = lines_of(asked.substr(from)); if ((int)l.size() <= kOldLines || gap(l) != std::string::npos || vains_ > 1) return ""; vains_++; calls_++;
        return "That call was broken off, and nothing was changed: old has more than " + std::to_string(kOldLines) + " lines already, and copying them takes minutes. Name only the few lines that change, once for each place. If all of a longer passage is to be replaced, old is short all the same: its first two lines, a line with nothing but ..., its last two lines. What is only added needs just the line before it, which then stands in new, too.";
    }
    if (asked.find_first_not_of(" \r\n", till + 12) != asked.npos || asked.find('\n', till) == asked.npos) return ""; std::string old = asked.substr(from, till - from); if (old.ends_with('\n')) old.pop_back(); if (trimmed(old).empty() || everywhere_.contains(trimmed(old))) return ""; to = meant(to, trimmed(old));
    const auto l = host_.files(); const auto i = std::find_if(l.begin(), l.end(), [&](auto& x) { return x.path == to; }); if (i == l.end()) { calls_++; return "There is no file " + to + ". " + there(); }
    std::string text = i->data, why; if (for_windows(to)) std::erase(text, '\r'); const Place p = place(text, old, ""); if (p.lines.size() == 1 || (p.lines.empty() && !place_by_ends(text, old, "", why).lines.empty())) return "";
    calls_++; return unplaced(text, to, old, p, why);
}
std::string CodeTools::meant(std::string x, const std::string& old) {
    if (x.starts_with("/work/")) x.erase(0, 6); while (x.starts_with("./")) x.erase(0, 2); const auto l = host_.files(); if (moved_ && !x.empty() && x[0] != '/') if (const std::string y = in_folder(x); std::any_of(l.begin(), l.end(), [&](auto& f) { return f.path == y; })) return y;
    // 「healthcheck.sh」 for minecraft-tunnel/healthcheck.sh: the real Qwen4 wrote the whole change for three minutes, heard that there is no such file, and wrote it again
    const std::string name = x.substr(x.rfind('/') + 1); std::vector<std::string> r, with; if (x.empty() || x.starts_with("/folder/") || name.empty()) return x;
    for (auto& f : l) { if (f.path == x) return x; if (f.path.substr(f.path.rfind('/') + 1) == name) { r.push_back(f.path); if (!old.empty() && f.data.find(old) != f.data.npos) with.push_back(f.path); } }
    return r.size() == 1 ? r[0] : with.size() == 1 ? with[0] : x;
}
std::pair<std::string, int> CodeTools::being_written(const std::string& asked) {
    size_t at = asked.rfind("write_file"); if (at == asked.npos) at = asked.rfind("edit_file"); if (at == asked.npos) return {}; at = asked.find("path", at); if (at == asked.npos) return {};
    at = asked.find_first_not_of(" \t\r\n\"':=><|", at + 4); const size_t end = at == asked.npos ? at : asked.find_first_of("\r\n\"'<|,}", at); if (end == asked.npos || end - at > 200) return {};
    int lines = 0; for (size_t i = asked.find("text", end); i < asked.size(); i++) lines += asked[i] == '\n' || (asked[i] == '\\' && i + 1 < asked.size() && asked[i + 1] == 'n'); return {asked.substr(at, end - at), lines};
}
static bool stands_for(const std::string& path, const std::string& name) { return path == name || path.ends_with("/" + name); }
// Asked for cloudflared/config.yml.template among seven files, and going on to another way, the real Qwen4 deleted it and said nothing of it.
std::vector<std::string> CodeTools::unmade() const {
    std::vector<std::string> r; const auto l = host_.files();
    const auto in_folder = [&](const std::string& x) { return std::any_of(done_.begin(), done_.end(), [&](const Json& d) { const std::string s = d.str("path") + "\n" + d.str("text"); return s.find("/folder") != s.npos && s.find(x) != s.npos; }); };  // the user's own folder is not seen from here
    for (auto& x : ordered_) if (!in_folder(x) && std::none_of(l.begin(), l.end(), [&](auto& f) { return stands_for(f.path, x); })) r.push_back(x);
    return r;
}
std::string CodeTools::absent() {
    std::string r; for (auto& x : unmade()) if (pressed_.insert("absent " + x).second) r += (r.empty() ? "" : ", ") + x;
    return r.empty() ? r : "- The user has asked for " + r + " by name, and there is no such file. Write what is missing. If one of them makes no sense any more, say so in the report, with the reason.";
}
// With 「進めろ」 the real Qwen4 made the files that were missing, and left the one that let nobody in as it was: nothing had told it so any more.
std::string CodeTools::left_wrong(const std::set<std::string>& paths) {
    carried_ = paths; std::string r; int n = 0; for (auto& f : host_.files()) if (paths.contains(f.path) && valid_utf8(f.data) && f.data.find('\0') == f.data.npos) {
        std::istringstream in(doubts(f.path, f.data, beside(f.path), known_, &found_)); for (std::string s; std::getline(in, s);) if (!s.empty() && (!s.starts_with("Not known to exist") || s.find(". This address, in") != s.npos) && doubted_.insert(s).second && n++ < 6) r += (r.empty() ? "" : "\n") + ("- " + s); }
    return r;
}
// Told of a missing line in the instructions, the real Qwen4 wrote it into its report, and left the instructions wrong.
// An agreement in the user's name (EULA=TRUE) counts as well: told at the writing only, the real Qwen4 left it in three orders of three.
// What lets nobody in is said twice: told once more at the end, with two other things, the real Qwen4 mended those and named playit.gg only in the instructions.
static bool grave(const std::string& s) { return s.starts_with("A Cloudflare Tunnel alone lets no player in"); }
std::string CodeTools::unmended(bool once) {
    const auto l = host_.files(); std::set<std::string> seen; std::string r; std::vector<std::string> paths; for (auto& x : done_) if (x.str("tool") == "write_file" && x.num("code") == 0) paths.push_back(x.str("path")); paths.insert(paths.end(), carried_.begin(), carried_.end());
    for (auto& p : paths) if (seen.insert(p).second) if (const auto f = std::find_if(l.begin(), l.end(), [&](auto& y) { return y.path == p; }); f != l.end()) {
        std::istringstream in(doubts(p, f->data, beside(p), known_, &found_)); for (std::string s; std::getline(in, s);) if (!s.empty() && doubted_.count(s) && (!s.starts_with("Not known to exist") || s.find(". This address, in") != s.npos) && (!once || pressed_.insert(s).second || (grave(s) && pressed_.insert("again " + s).second))) r += (r.empty() ? "" : "\n") + ("- " + s); }
    if (const std::string x = once ? absent() : ""; !x.empty()) r += (r.empty() ? "" : "\n") + x;
    return r;
}
// A relay was set up for ${HOME_PC_IP}, and no line, no .env and no instructions said where that comes from.
std::string CodeTools::unset(const std::string& path, const std::string& text, const std::vector<Workshop::File>& all) {
    if (!path.ends_with(".sh")) return ""; const std::string name = path.substr(path.rfind('/') + 1);
    static const std::regex foreign("(^|[^\\w])(source|eval|export -f)[ \\t]|(^|\\n|;|&&)[ \\t]*\\.[ \\t]+[^ \\t\\n]|<<-?[ \\t]*[\"'\\\\]|set -a"), quoted("'[^'\\n]*'"), use("\\$(?:\\{([A-Z][A-Z0-9_]{3,})\\}|([A-Z][A-Z0-9_]{3,}))"), known("HOME|PATH|USER|SHELL|HOSTNAME|LANG|LC_\\w+|TMPDIR|EDITOR|TERM|LOGNAME|SUDO_\\w+|RANDOM|OLDPWD|PPID|SECONDS|LINENO|OPTARG|OPTIND|DISPLAY|XDG_\\w+|JAVA_HOME|VIRTUAL_ENV|BASH\\w*|OSTYPE|EUID|FUNCNAME|PIPESTATUS|REPLY|USERPROFILE|APPDATA");
    if (std::regex_search(text, foreign)) return ""; for (auto& f : all) if (f.path != path && !f.path.ends_with(".md") && !f.path.ends_with(".txt") && f.data.find(name) != f.data.npos) return "";  // who starts it may hand them on
    std::string code; { std::istringstream in(text); for (std::string l; std::getline(in, l);) if (!trimmed(l).starts_with("#")) code += std::regex_replace(l, quoted, "''") + "\n"; } std::set<std::string> l;
    for (std::sregex_iterator i(code.begin(), code.end(), use), e; i != e; ++i) if (const std::string x = (*i)[1].matched ? (*i)[1].str() : (*i)[2].str(); !std::regex_match(x, known)) {
        const std::regex given("(^|[^\\w$])" + x + "=|(read|for|export|getopts)[ \\t][^\\n]*" + x + "|\\$\\{" + x + "[:=+?-]|-[zn][ \\t]+\"?\\$\\{?" + x);
        if (!std::regex_search(code, given) && std::none_of(all.begin(), all.end(), [&](auto& f) { return f.path != path && std::regex_search(f.data, std::regex("(^|[^\\w$])" + x + "=")); })) l.insert(x); }
    if (l.empty()) return ""; std::string r; for (auto& x : l) r += (r.empty() ? "" : ", ") + x; const bool one = l.size() == 1;
    return "In " + path + (one ? " this name has" : " these names have") + " no value, so what is made of " + (one ? "it" : "them") + " is empty: " + r + ". Nothing sets " + (one ? "it" : "them") + ", here or in the instructions. Take " + (one ? "it" : "them") + " as arguments, end with a message that tells how to call the script when one is missing, and show the call in the instructions.";
}
// To write `docker compose` for `docker-compose`, the real Qwen4 changed the same instructions in four calls, for 200 s, and other files kept the old words.
std::string CodeTools::more_of(const std::string& path, const std::string& old, const std::string& put, const std::string& text) {
    const auto [a, b] = same_words(old, put); if (a.empty() || everywhere_.contains(a)) return ""; std::string where; size_t n = 0; const auto top = [](const std::string& p) { const size_t i = p.find('/'); return i == p.npos ? std::string() : p.substr(0, i); };
    const auto look = [&](const std::string& name, const std::string& data) { const auto l = own_places(data, a); if (l.empty()) return; n += l.size(); std::set<int> at; for (size_t i : l) at.insert(int(std::count(data.begin(), data.begin() + i, '\n')) + 1); std::string s; int k = 0; for (int x : at) if (k++ < 8) s += (s.empty() ? "" : ", ") + std::to_string(x); where += (where.empty() ? "" : "; ") + name + " (line " + s + (k > 8 ? ", ..." : "") + ")"; };
    look(path, text); for (auto& f : host_.files()) if (f.path != path && top(f.path) == top(path) && valid_utf8(f.data) && f.data.find('\0') == f.data.npos) look(f.path, f.data);
    if (n < 2) return ""; everywhere_[a] = b;
    return "\nThe same words still stand in " + where + ". If they are to become the same there, one call for each file does it for all of its places: edit_file with old = " + a + " and new = " + b + ", and no more than these words.";
}
// Before its report the real Qwen4 read all eight files that it had written a moment before, one after the other, for 90 s.
std::string CodeTools::as_written(const std::string& command) {
    static const std::regex shows("\\s*(?:cd +(?:/work/?)?([A-Za-z0-9_./-]*) *&& *)?(?:cat|head|tail)(?: +-n? *[0-9]+)? +([A-Za-z0-9_./-]+) *(?:\\| *(?:head|tail)(?: +-n? *[0-9]+)? *)?\\s*"); std::smatch m; if (!host_.bounded || !std::regex_match(command, m, shows)) return "";
    std::string at = m[1], path = m[2]; while (at.ends_with('/')) at.pop_back(); if (path.starts_with("/work/")) path.erase(0, 6); else { while (path.starts_with("./")) path.erase(0, 2); if (!at.empty() && at != ".") path = at + "/" + path; }
    std::map<std::string, std::string> mine; for (auto& d : done_) if (d.str("tool") == "write_file" && d.num("code") == 0 && (!d.find("old") || mine.contains(d.str("path")))) mine[d.str("path")] = d.str("text");  // of a file that was only changed it knows but a part
    const auto all = host_.files(); std::erase_if(mine, [&](auto& x) { return std::none_of(all.begin(), all.end(), [&](auto& f) { return f.path == x.first && f.data == line_ends(x.first, x.second); }); });
    if (!mine.contains(path) || !reread_.insert(path).second) return ""; std::string l; for (auto& [p, t] : mine) l += (l.empty() ? "" : ", ") + p;
    return "It was not run, for it shows nothing new: you have written " + path + " in this answer, and it stands there just so. The same goes for all of these: " + l + ". Do not read them once more. If something in them is wrong or missing, change it with edit_file. Else write the answer now.";
}
// Told to work on /work/minecraft-tunnel/, the real Qwen4 laid all seven files beside that folder.
std::string CodeTools::in_folder(const std::string& path) {
    static const std::regex folder("/work/([A-Za-z0-9_][A-Za-z0-9_.-]*)/(?![A-Za-z0-9_.])"); std::set<std::string> l; for (std::sregex_iterator i(order_.begin(), order_.end(), folder), e; i != e; ++i) l.insert((*i)[1]);
    if (l.size() != 1 || path.empty() || path[0] == '/' || path.starts_with(*l.begin() + "/") || order_.find("/work/" + path) != order_.npos) return path;
    if (!moved_ && std::find(ordered_.begin(), ordered_.end(), path) == ordered_.end()) return path;
    const bool named = std::find(ordered_.begin(), ordered_.end(), path) != ordered_.end(); const auto all = host_.files();  // it lies there from before; one that this order wants in the folder is another one, and the README.md of the order before was lost that way
    if (std::any_of(all.begin(), all.end(), [&](auto& f) { return f.path == path; }) && (!named || std::any_of(done_.begin(), done_.end(), [&](const Json& d) { return d.str("tool") == "write_file" && d.str("path") == path; }))) return path;
    moved_ = true; return *l.begin() + "/" + path;
}
// Between two forms of the same eight lines the real Qwen4 went to and fro fourteen times, until no call was left, and six files that were asked for were never written.
std::string CodeTools::to_and_fro(const std::string& path, const std::string& was, const std::string& text) {
    const std::hash<std::string> h; auto& f = forms_[path]; f.insert(h(was)); if (f.insert(h(text)).second) return "";
    std::string left; for (auto& x : unmade()) left += (left.empty() ? "" : ", ") + x; left = left.empty() ? " Go on with what is still missing; if nothing is, answer." : " Still asked for and not there: " + left + ". Write the next of them now, with write_file.";
    if (turns_[path]++) { barred_ = "edit_file"; throw std::runtime_error("Nothing was changed: " + path + " would be again as it was before, and it has gone to and fro already. It stays as it is now. Do not change this place any more." + left); }
    return "\nWith that the file is again as it was before in this answer. Leave it so, and do not change it back." + left;
}
std::string CodeTools::call(const ChatFormat::Call& c, Json& done) { barred_.clear(); const std::string r = work(c, done); done_.push_back(done); return r; }
std::string CodeTools::work(const ChatFormat::Call& c, Json& done) {
    const auto arg = [&](const char* k) { const auto i = c.args.find(k); return i == c.args.end() ? std::string() : i->second; };
    if (const std::string path = trimmed(arg("path")); needs_pc(c) && !runs(c.name)) {  // the user's folder is reached only from within the PC, and there his permission counts
        const auto quoted = [](const std::string& x) { std::string r = "'"; for (char k : x) r += k == '\'' ? std::string("'\\''") : std::string(1, k); return r + "'"; }; std::string text = bare(whole(arg("text"))), end = "END_OF_FILE"; while (text.find(end) != text.npos) end += "_"; if (!text.empty() && !text.ends_with('\n')) text += '\n';
        ChatFormat::Call d = c; d.name = "run_command"; d.args = {{"command", c.name == "read_file" ? "cat " + quoted(path) : c.name == "edit_file" ? "python3 - << 'END_OF_FILE'\npath, old, new = " + [&] { Json l = Json::array(); l.a = {path, whole(arg("old")), whole(arg("new"))}; return l.dump(); }() + "\ntext = open(path, encoding='utf-8', newline='').read()\nn = text.count(old) if old else 0\nif n != 1: raise SystemExit(f'Nothing was changed: old stands there {n} times, not once.')\nopen(path, 'w', encoding='utf-8', newline='').write(text.replace(old, new))\nEND_OF_FILE" : "mkdir -p " + quoted(path.substr(0, path.rfind('/'))) + " && cat > " + quoted(path) + " << '" + end + "'\n" + text + end}}; return work(d, done);
    }
    done = Json::object({{"tool", c.name}}); calls_++; const int n = shown_++; const auto refuse = [&](const std::string& why) { done.set("code", -1); done.set("why", why); return why; };
    const auto tell = [&](const char* type, Json x) { x.o.insert(x.o.begin(), {{"type", type}, {"n", n}}); host_.tell(x); };
    if (c.name == "write_file" || c.name == "read_file" || c.name == "edit_file") {
        std::string path = trimmed(arg("path")); if (c.name == "write_file") { if (path.starts_with("/work/") && path.size() > 6) path.erase(0, 6); while (path.starts_with("./")) path.erase(0, 2); path = in_folder(path); } done.set("path", path);  // as the page knows it
        try {
            if (c.name == "write_file") {
                if (static const std::regex bare_file("(^|/)(__init__\\.py|\\.[^/]*keep|[^/]*\\.(txt|log))$"); trimmed(arg("text")).empty() && !std::regex_search(path, bare_file)) {  // 200 seconds of writing ended as a file of 0 bytes, and the real Qwen4 looked for the fault in the program
                    std::string had; for (auto& [k, v] : c.args) had += (had.empty() ? "" : ", ") + k + " (" + size_of(v.size()) + ")"; return refuse("Nothing was written: the call brought no text for " + path + ". It had only: " + had + ". Call write_file again with path and text, and all of the file in text. If it is to be empty: run_command with touch.");
                }
                std::string text = bare(whole(arg("text"))); if (text.starts_with(path + ":\n")) text.erase(0, path.size() + 2);  // the name that read_file puts above a file, copied with it
                if (!text.empty() && !text.ends_with('\n')) text += '\n';
                text = with_sources(path, text, sources_);
                const auto l = host_.files(); const bool same = std::any_of(l.begin(), l.end(), [&](auto& f) { return f.path == path && f.data == line_ends(path, text); });  // told to go on, the real Qwen4 wrote seven files once more, letter by letter, for nine minutes
                done.set("text", text); tell("run", done); if (!same) host_.change({{path, line_ends(path, text)}}, {}); wrote_ = true; Json made = Json::array(); made.a.push_back(path); done.set("code", 0); done.set("made", made); tell("outcome", Json::object({{"code", 0}, {"made", made}}));
                if (same) return path + " was there already with exactly this text, so nothing has changed. Do not write the other files that are there again either: " + there() + " Do now what is still missing or does not yet do what was asked for: change the part with edit_file, or write a file that is new. If nothing is left to do, answer.";
                std::string doubt = this->doubt(path, text);
                if (host_.bounded && doubt.empty() && walks(path, text, host_.files()) && doubted_.insert("walk").second) doubt = "Once all files are there, follow one connection from the player or visitor to the server through them, by thinking and not with a program, which cannot see it: on which machine does each part run, to which address and port does it go on, and what listens there? The address of a relay may be seen, only that of the home may not. Does it ask anything of the player that the user has ruled out, such as a program to install? Where the parts do not meet, or this way is not what was asked for, change the files. Then answer, and say plainly that nothing of this was started here: there is no Docker, no Java and no second machine.";
                return "Written: " + path + " (" + size_of(text.size()) + ")." + (nothing_to_run(path) ? "" : " It was not run yet.") + reads_well(path, text) + (for_windows(path) ? " Its lines end with CR LF, as Windows wants it, and chcp 65001 is put into it if it has more than ASCII, so nothing is left to do about that. It cannot be run here, and need not be tried: the user has to be told that." : "") + (doubt.empty() ? "" : "\n" + doubt);
            }
            if (c.name == "edit_file") {  // for the page and the checks it is the writing of the whole file, with what was changed in it
                std::string to = meant(path, trimmed(whole(arg("old")))); auto l = host_.files(); const auto f = std::find_if(l.begin(), l.end(), [&](auto& x) { return x.path == to; }); if (f == l.end()) throw std::runtime_error("There is no file " + path + ". " + there()); if (for_windows(to)) std::erase(f->data, '\r');
                if (!valid_utf8(f->data) || f->data.find('\0') != f->data.npos) throw std::runtime_error(path + " is no text.");
                const std::string old = whole(arg("old")); std::string put = whole(arg("new")); if (!put.empty() && old.ends_with('\n') != put.ends_with('\n')) { if (old.ends_with('\n')) put += '\n'; else put.pop_back(); }  // whole lines stay whole lines
                if (trimmed(old).empty()) throw std::runtime_error("Nothing was changed: old is empty. A whole file is written with write_file."); if (old == put) throw std::runtime_error("Nothing was changed: old and new are the same.");
                if (const auto e = everywhere_.find(trimmed(old)); e != everywhere_.end() && trimmed(put) == e->second) if (const auto at = own_places(f->data, e->first); at.size() > 1) {
                    std::string text = f->data; for (size_t i = at.size(); i--;) text.replace(at[i], e->first.size(), e->second); done.set("text", text); done.set("tool", "write_file"); done.set("path", to); done.set("old", e->first); done.set("new", e->second); tell("run", done);
                    host_.change({{to, line_ends(to, text)}}, {}); wrote_ = true; Json made = Json::array(); made.a.push_back(to); done.set("code", 0); done.set("made", made); tell("outcome", Json::object({{"code", 0}, {"made", made}})); return "Changed: " + to + ", in all " + std::to_string(at.size()) + " places." + (nothing_to_run(to) ? "" : " It was not run since.") + reads_well(to, text);
                }
                std::string why; Place p = place(f->data, old, put); if (p.lines.empty()) { Place q = place_by_ends(f->data, old, put, why); if (!q.lines.empty()) p = std::move(q); } if (p.put.empty() && p.size && (!p.at || f->data[p.at - 1] == '\n') && f->data[p.at + p.size - 1] != '\n' && p.at + p.size < f->data.size() && f->data[p.at + p.size] == '\n') p.size++;
                if (p.lines.size() != 1) throw std::runtime_error(unplaced(f->data, to, old, p, why));
                const auto bare_gap = [](const std::string& x) { for (auto& y : lines_of(x)) if (y == "..." || y == "…") return true; return false; }; if (bare_gap(p.put) && !bare_gap(f->data.substr(p.at, p.size))) throw std::runtime_error("Nothing was changed: new has a line with nothing but ..., which would stand in " + to + " just so. Put such a line into old, too, between the lines around it, if what lies there is to stay. Else write out what is to stand there.");
                std::string text = f->data; text.replace(p.at, p.size, p.put); text = with_sources(to, text, sources_); const std::string again = to_and_fro(to, f->data, text); done.set("text", text); done.set("tool", "write_file"); done.set("path", to); done.set("old", f->data.substr(p.at, p.size)); done.set("new", p.put); tell("run", done);
                host_.change({{to, line_ends(to, text)}}, {}); wrote_ = true; Json made = Json::array(); made.a.push_back(to); done.set("code", 0); done.set("made", made); tell("outcome", Json::object({{"code", 0}, {"made", made}})); return "Changed: " + to + ", from line " + std::to_string(p.lines[0]) + " on." + (nothing_to_run(to) ? "" : " It was not run since.") + reads_well(to, text) + more_of(to, f->data.substr(p.at, p.size), p.put, text) + [&] { const std::string d = doubt(to, text); return d.empty() ? d : "\n" + d; }() + again;
            }
            tell("run", done); std::string want = meant(path);
            auto l = host_.files(); const auto find = [&] { return std::find_if(l.begin(), l.end(), [&](auto& x) { return x.path == want; }); }; auto f = find(); size_t part = 1; if (const size_t i = want.rfind('#'); f == l.end() && i != want.npos) part = std::max(1, std::atoi(&want[i + 1])), want.resize(i), f = find(); if (f == l.end()) throw std::runtime_error("There is no file " + path + ". " + there());
            if (for_windows(want)) std::erase(f->data, '\r');
            const bool text = valid_utf8(f->data) && f->data.find('\0') == f->data.npos; done.set("code", 0); tell("outcome", Json::object({{"code", 0}}));
            if (!text) return path + " is no text (" + size_of(f->data.size()) + "). Look at it with a program.";
            done.set("out", middle_cut(f->data, 20000)); std::string s = f->data; const auto cut = [](const std::string& x, size_t at) { at = std::min(at, x.size()); while (at && at < x.size() && (x[at] & 0xC0) == 0x80) at--; return at; };
            const size_t parts = std::max<size_t>(1, (s.size() + kPart - 1) / kPart); if (part > parts) return want + " has only " + std::to_string(parts) + (parts == 1 ? " part." : " parts.");
            const size_t a = cut(s, (part - 1) * kPart), e = cut(s, part * kPart); return want + (parts > 1 ? " (part " + std::to_string(part) + " of " + std::to_string(parts) + ")" : "") + ":\n" + s.substr(a, e - a) + (part < parts ? "\n[The next part: read_file with " + want + "#" + std::to_string(part + 1) + "]" : "");
        } catch (const std::exception& e) { tell("outcome", Json::object({{"code", -1}, {"why", e.what()}})); return refuse(e.what()); }
    }
    Workshop::Job job; job.far = host_.far; job.files = host_.files(); for (auto& f : built_) if (std::none_of(job.files.begin(), job.files.end(), [&](auto& x) { return x.path == f.path; })) job.files.push_back(f);
    std::string own;
    if (c.name == "run_code") {
        const std::string input = arg("input"); std::string language = trimmed(arg("language")), code = bare(whole(arg("code"))); language = language.empty() ? guessed(code) : really(language, code); if (!code.empty() && !code.ends_with('\n')) code += '\n'; done.set("language", lower(language)); done.set("text", code);
        const Way w = way(language); if (!w.file) return refuse("It was NOT run: " + (language.empty() ? "the argument language is missing" : "this PC has no " + middle_cut(language, 40)) + ". It knows python, javascript, c, shell and sql.");
        if (trimmed(code).empty()) return refuse("It was NOT run: there was no code in the call.");
        own = w.file; for (int i = 2; std::any_of(job.files.begin(), job.files.end(), [&](auto& f) { return f.path == own; }); i++) own = std::string("run").append(std::to_string(i)) + (w.file + 3);  // a file of that name may be the user's
        job.command = w.command; for (size_t i = 0; own != w.file && (i = job.command.find(w.file, i)) != job.command.npos; i += own.size()) job.command.replace(i, std::string(w.file).size(), own);
        job.files.push_back({own, code}); if (trimmed(input) != "-") job.input = input + (input.empty() || input.ends_with('\n') ? "" : "\n");
        if (!job.input.empty()) done.set("input", job.input);
    } else { job.command = whole(arg("command")); done.set("text", job.command); if (trimmed(job.command).empty()) return refuse("It was NOT run: there was no command in the call."); }
    if (const std::string x = c.name == "run_command" ? as_written(job.command) : ""; !x.empty()) return refuse(x);
    if (host_.bounded && runs_ >= kRuns && !last_) { beyond_++; return refuse("It was NOT run: no more runs are possible in this answer. If a file that was asked for is still missing, write it now with write_file. Else write the answer now, and say what works, what does not and what was not run."); }
    if (over() && !last_) return refuse("It was NOT run: nothing more can be called in this answer. Write the answer now, and say what works and what does not.");
    if (Json what = done; true) {
        what.set("files", names(job.files)); const auto yes = host_.allowed(what); if (!yes) { refused_ = true; return refuse("It was NOT run: the user was asked for permission and nobody answered. Say that the code was not run, and that it can be run once the user allows it."); }
        if (!*yes) { refused_ = true; return refuse("It was NOT run: the user did not allow it. Answer now without running anything, and say that the code was not run."); }
    }
    runs_++; tell("run", done); std::string said[2]; Utf8Stream u8[2]; size_t shown = 0; int told_of = 0; auto last = std::chrono::steady_clock::now();
    const auto flush = [&](bool all) { for (int e = 0; e < 2; e++) { if (all) said[e] += u8[e].flush(); std::erase(said[e], '\0'); if (said[e].empty()) continue; if (shown < 200000) tell("ran", Json::object({{"delta", said[e]}, {"error", bool(e)}})); shown += said[e].size(); said[e].clear(); } last = std::chrono::steady_clock::now(); };
    Workshop::Outcome r;
    try { r = host_.run(job, [&](bool error, std::string_view s) { said[error] += u8[error].push(std::string(s)); if (told_of++ < 200 || said[0].size() + said[1].size() > 4000 || std::chrono::steady_clock::now() - last > std::chrono::milliseconds(100)) flush(false); }); flush(true); }
    catch (const std::exception& e) { r = {}; r.why = e.what(); }
    std::erase_if(r.made, [&](auto& f) { return f.path == own; }); std::erase(r.gone, own); std::string trouble;
    std::vector<std::string> envs, made_here; for (auto& f : r.made) if (f.path.ends_with("/pyvenv.cfg")) envs.push_back(f.path.substr(0, f.path.size() - 10));
    if (std::erase_if(r.made, [&](auto& f) { return of_tools(f.path, envs); })) trouble += "\nFolders that tools made for themselves (venv, packages, caches) were not kept, and are not there for the next run.";
    if (!host_.built) for (auto& f : r.made) if (built(f)) { std::erase_if(built_, [&](auto& x) { return x.path == f.path; }); built_.push_back(f); made_here.push_back(f.path); }
    if (!made_here.empty()) trouble += "\nBuilt, and there for the next runs of this answer only: " + some(made_here);
    if (!host_.built) std::erase_if(r.made, built); std::erase_if(r.gone, [&](auto& g) { return std::erase_if(built_, [&](auto& x) { return x.path == g; }) > 0; });
    if (r.made.size() > kMany && !host_.many) { trouble += "\nIt wrote " + std::to_string(r.made.size()) + " files. So many are not kept: write fewer, or one that holds it all."; r.made.clear(); }
    if (r.code >= 0 && (!r.made.empty() || !r.gone.empty())) try { const auto left = host_.keep(r); if (!left.empty()) trouble += "\nNot kept, as its name or its size cannot be: " + some(left); for (auto& x : left) { std::erase_if(r.made, [&](auto& f) { return f.path == x; }); } } catch (const std::exception& e) { trouble += std::string("\nThe files it wrote were not kept: ") + e.what(); r.made.clear(); r.gone.clear(); }
    Json end = Json::object({{"code", r.code}, {"seconds", r.seconds}, {"made", names(r.made)}}); Json gone = Json::array(); for (auto& x : r.gone) gone.a.push_back(x); if (!gone.a.empty()) end.set("gone", gone);
    for (auto& [k, v] : {std::pair{"late", r.late}, {"stopped", r.stopped}, {"cut", r.cut}}) if (v) end.set(k, true);
    if (!r.why.empty()) end.set("why", r.why);
    tell("outcome", end); for (auto& [k, v] : end.o) done.set(k, v); done.set("out", middle_cut(whole(r.out), 20000)); done.set("err", middle_cut(whole(r.err), 20000));
    if (r.code >= 0) { if (!only_looks(arg("command"))) forms_.clear(), turns_.clear(); ran_ = true; last_code_ = r.code; last_good_ = r.code == 0 && !r.late && !r.stopped; if (last_good_) for (auto& f : job.files) if (f.data.size() < 200000) good_ += f.data + "\n"; }
    const bool slip = never_began(r) && slips_ < kSlips; if (slip) slips_++, runs_--;  // it does not count
    else if (host_.bounded && c.name == "run_command" && looks_ < kLooks && only_looks(job.command)) looks_++, runs_--;
    const bool says = c.name == "run_code" && r.code == 0 && done.str("language") == "python" && only_says(done.str("text"));
    for (auto& g : r.gone) if (std::any_of(ordered_.begin(), ordered_.end(), [&](auto& x) { return stands_for(g, x); })) trouble += "\n" + g + " is one of the files that the user has asked for by name, and it is gone now. Write it again if the user has not said that it may go.";
    std::string s = told(r) + trouble; if (says) s += "\n\nThis program only prints what you have written into it. It has looked at nothing, so it shows nothing: every OK in it is a claim of your own, and it can be wrong. Do not call it a check. Go by what the searches and the files say. Write no other program of this kind: think it through, mend the files where it is needed, and answer.";
    if (r.code >= 0 && host_.bounded && runs_ >= kRuns) s += "\n\nThis was the last run in this answer. If a file that was asked for is still missing, write it now with write_file: that is still possible. Else write the answer now" + std::string(last_good_ ? "." : ". It ended with an error" + std::string(r.out.empty() ? " and printed nothing, so nothing was shown to work. Say so." : ": only what stands under Output above was tried. Every case that is not in that output was NOT tried: name those as not tried, and do not say that all is as expected.") + " Say what does not work yet."); else if (r.code >= 0 && !last_good_ && !r.stopped) s += c.name == "run_command" && only_looks(job.command) ? "\n\nThat is no fault of the code: it only shows what is there and what is not. Go on with what was asked for." : "\n\nFind the cause, mend the code and run all of it again.";
    else if (last_good_ && r.code == 0 && !says && !only_looks(job.command)) s += host_.bounded ? "\n\nCompare this with what was asked for. If something is wrong or missing, mend it and run it again. If all is right, write the answer now, " + std::string(shown_above(done) ? "without the code: the user has it above already, just as it ran. Refer to it, and do not write it a second time." : "with the code just as it ran.") : "";
    if (host_.bounded && looks_ > 1 && !wrote_ && c.name == "run_command" && only_looks(job.command)) s += "\n\nThat is enough of looking around: what was not found is not here and cannot be had. Do not look for more programs. Do what was asked for now.";
    static const std::regex install("Name does not resolve|name resolution|externally-managed|No matching distribution|ensurepip|pip: not found|No module named '?pip|apt(-get)?: not found|apk: ");
    static const std::regex reaches("Name does not resolve|name resolution|bad address|Network is unreachable|Network unreachable|Could not resolve|ENOTFOUND|EAI_AGAIN", std::regex::icase); const bool apart = host_.net && host_.apart && host_.apart();
    if (apart && std::regex_search(r.err + r.out, reaches)) s += "\nThe user's own notes were read in this conversation. So that nothing of them gets out, programs have no network in it, whatever the settings say. Say so to the user, and that a new conversation without the notes has it.";
    else if (r.code != 0 && !host_.net && std::regex_search(r.err + r.out, install)) s += "\nNothing can be installed in this PC, in no way: it has no network. Use what is there.";
    static const std::regex module("No module named '([\\w.]+)'"); if (std::smatch m; r.code > 0 && std::regex_search(r.err, m, module)) {
        static const std::regex science("(numpy|matplotlib|scipy|sympy)\\b.*"), data("(pandas|openpyxl|PIL|requests|bs4|lxml)\\b.*"); const std::string is = m[1], part = std::regex_match(is, science) ? "計算とグラフ" : std::regex_match(is, data) ? "表とデータ" : "";
        s += "\nThere is no " + is + " in this PC, and " + (part.empty() ? "it cannot be installed" : "only the user can add it, in the settings of the virtual PC with 「" + part + "」; say that in the answer") + ". Do without it now, with the standard library. A picture is written as the text of an SVG file.";
    }
    if (c.name == "run_code" && r.code > 0) if (wants_arguments(done.str("text"))) s += "\nrun_code starts a program without arguments. One that needs some: save it with write_file, then start it with run_command, for example: python3 name.py file.txt";
    return s;
}

bool CodeTools::claims_run(const std::string& answer) {
    static const std::regex says("(実行|テスト|検証|動作確認|動作を確認|動作テスト)(も|は|を|に)?(すべて|全て|全部)?(、)?(し(て|)(確認|確かめ)?(し)?(ました|済み|た(結果|ところ))|しました|した(結果|ところ)|済み|通(り|過し)ました|通っています|成功しました|合格しました)|(動くこと|動作|正しく動作すること|結果)を(実際に)?(確認|確かめ)(し|済|ま)|(試し|動かし)(た(結果|ところ)|ました|てみ(た|ました)|て確かめ(た|ました))|実行結果(?!の例|例|は環境|が|を|に)|"
        "\\b(i|we)( have|'ve)? (just |actually |also )?(ran|run|tested|executed|verified)\\b|\\b(was|were|been) (run|tested|executed)\\b|\\b(all )?tests? (all )?(pass(ed)?|succeeded)\\b|\\b(actual|program) output\\b", std::regex::icase),
        not_so("実行(は|して)(い|お|)?(ませ|な)|未実行|(実行|テスト|確認)(して|は|も)?(い|)?(ません|ない|なかった|できませ)|\\b(not|never|n't|cannot|could not) (been |be )?(run|tested|executed)|(実行|テスト)(した|して)(みて)?(ください|場合|とき|ら)|\\bif you\\b", std::regex::icase);
    std::istringstream in(answer); bool code = false; for (std::string l; std::getline(in, l);) {
        if (l.find("```") != l.npos) { code = !code; continue; }
        if (code) continue;
        for (size_t p = 0, e; p < l.size(); p = e) { e = l.find("。", p); e = e == l.npos ? l.size() : e + 3; const std::string one = l.substr(p, e - p); if (std::regex_search(one, says) && !std::regex_search(one, not_so)) return true; }
    }
    return false;
}

bool CodeTools::claims_files(const std::string& answer) {
    static const std::regex of("ファイル|フォルダ|スクリプト|/work/|\\b(files?|folders?|scripts?)\\b|[^\\s/]\\.(py|js|ts|html|css|sh|bat|ps1|ya?ml|json|toml|ini|env|md|txt|csv|c|cpp|h|java|template)\\b", std::regex::icase),
        says("(作成|改善|更新|修正|保存|生成|用意|追加|配置|変更|実装|整備)(を|が|は)?(すべて|全て|全部)?((いた)?しました|した(。|$)|完了|済み|できました)|(作り|書き|直し|書き直し|書き込み|書き換え|まとめ|そろえ|揃え)ました|(作って|書いて|直して)(おき|あり)ました|"
            "\\b(i|we)( have|'ve)? (just |also |now )?(created|written|wrote|made|updated|saved|added|generated|improved)\\b|\\b(was|were|have been|has been) (created|written|updated|saved|generated)\\b", std::regex::icase),
        not_so("前回|前の返事|先ほど|さっき|すでに|既に|以前|ません|ていない|なかった|ください|あなたが|利用者が|ユーザーが|\\b(not|never|n't|earlier|before|already|you)\\b", std::regex::icase);
    std::istringstream in(answer); bool code = false; for (std::string l; std::getline(in, l);) {
        if (l.find("```") != l.npos) { code = !code; continue; }
        if (!code && l.size() < 1200 && std::regex_search(l, of) && std::regex_search(l, says) && !std::regex_search(l, not_so)) return true;
    }
    return false;
}

std::vector<std::pair<std::string, std::string>> CodeTools::named(const std::string& answer) {
    static const std::regex line("^(?:#+ +|[-*] +)?(?:(?:では|まず|まずは|次に|次は|続いて|続けて|さらに|最後に|最後は|first|next|then|now|finally)(?:、|,|:)? *)?(?:`|\\*|「|ファイル|:|：| |\\(?\\d+[.)] +)*((?:[\\w.-]+/|/work/)*[\\w.-]+)(?:`|\\*|」)*(?: *(?:\\([^()]*\\)|（.*）))?(?:`|\\*|:|：| )*$", std::regex::icase),
        file("^(?:.*/)?(?:Dockerfile|Makefile|\\.gitignore|\\.dockerignore|\\.env(?:\\.\\w+)?|[\\w.-]+\\.(?:py|js|mjs|ts|tsx|jsx|html?|css|sh|bat|cmd|ps1|ya?ml|json|toml|ini|cfg|conf|env|md|txt|csv|tsv|sql|c|cc|cpp|h|hpp|java|kt|go|rs|rb|php|xml|svg|properties|service|template|example|gradle))$", std::regex::icase);
    std::vector<std::pair<std::string, std::string>> r; std::vector<std::string> lines; { std::istringstream in(answer); for (std::string l; std::getline(in, l);) lines.push_back(l); } std::string before, name, text; size_t ticks = 0, depth = 0; bool md = false;
    for (size_t at = 0; at < lines.size(); at++) {
        const std::string &l = lines[at], t = trimmed(l), then = at + 1 < lines.size() ? trimmed(lines[at + 1]) : ""; const size_t n = t.starts_with("```") ? std::min(t.find_first_not_of('`'), t.size()) : 0; const std::string info = n ? trimmed(t.substr(n)) : "";
        if (!ticks) {
            if (!n) { if (!t.empty()) before = t; continue; }
            ticks = n; depth = 0; md = info.starts_with("markdown") || info.starts_with("md"); text.clear(); name.clear(); std::smatch m;
            if (const size_t p = info.find(':'); p != info.npos && before.size() < 400 && std::regex_match(info.substr(p + 1), file)) name = info.substr(p + 1);
            else if (before.size() < 200 && std::regex_match(before, m, line) && std::regex_match(m[1].str(), file)) name = m[1];
            continue;
        }
        if (n >= ticks && md && (!info.empty() || (!depth && !then.empty() && then[0] != '#' && !then.starts_with("---") && !then.starts_with("```")))) depth++;  // a block within a text in Markdown; what stands right behind the end of one is a heading or an empty line
        else if (n >= ticks && info.empty()) {
            if (!depth) {
                if (name.starts_with("/work/")) name.erase(0, 6); while (name.starts_with("./")) name.erase(0, 2);
                if (!name.empty() && name[0] != '/' && ("/" + name + "/").find("/../") == name.npos && !trimmed(text).empty()) { std::erase_if(r, [&](auto& x) { return x.first == name; }); r.push_back({name, text}); }
                ticks = 0; before.clear(); continue;
            }
            depth--;
        }
        text += l + "\n";
    }
    return r;
}
bool CodeTools::wrote() const { return refused_ || std::any_of(done_.begin(), done_.end(), [](const Json& d) { const Json* m = d.find("made"); return m && !m->a.empty(); }); }
bool CodeTools::unwritten(const std::string& answer) const {
    if (wrote() || !claims_files(answer)) return false; if (!begun()) return true; const auto there = host_.files();  // it may speak of those of an earlier answer
    return std::none_of(there.begin(), there.end(), [&](auto& f) { return answer.find(f.path.substr(f.path.rfind('/') + 1)) != answer.npos; });
}
static const std::regex kOrder("作って|作る|作れ|作り|作成|書いて|書け|実装|改善|用意|直して|直せ|修正|変更|立てて|組んで|\\b(build|create|write|make|implement|improve|fix|set up|change)\\b", std::regex::icase);
// 「では、ファイルを作成します。」: the real Qwen4 went on with their contents as plain text, or with the same table again, and made none.
bool CodeTools::to_files(const std::string& line) {
    static const std::regex ja("(ファイル|スクリプト|フォルダ|一式|[A-Za-z0-9_]\\.(py|js|ts|html|css|sh|bat|ps1|ya?ml|json|toml|ini|conf|env|md|txt|template)`? ?)(一式|群|全部|すべて|全て)?(を|の)?(、|順に|順番に|順次|1つずつ|一つずつ|新しく|新規に|新規|実際に)*((作成|生成|作り|書き出し|書き|用意)(を開始し|を始め|し|始め|)(ます|ていきます|ましょう)|(作って|書いて)いきます)(。|:|：|!|！)?$"),
        en("^((ok|okay|now|first|next|then|so|great|good|alright|and),? )*(let me|let's|i('ll| will| am going to|'m going to)) ((now|first|then) )?(create|write|make|generate|build)\\b[^.]{0,60}\\b(files?|scripts?|project)\\b[^.]{0,40}[.:!]?$", std::regex::icase);
    std::string s = trimmed(line); if (s.empty() || s.size() > 400 || s[0] == '#' || s[0] == '|') return false;
    for (const char* x : {"それでは", "では"}) if (s.starts_with(x)) s.erase(0, std::strlen(x));
    for (const char* x : {"は", "が", "ません", "ください", "場合", "すると", "コマンド"}) if (s.find(x) != s.npos) return false;  // what a program does, or what he is to do
    return std::regex_search(s, ja) || std::regex_search(s, en);
}
bool CodeTools::asks_first(const std::string& line) {
    static const std::regex ja("(作成|作り|作って|生成|書き出|用意|実装|構築|始め|開始|進め|進み|続け).{0,60}(ますか|しょうか|(いい|よい|良い|よろしい|宜しい)ですか)(。|？|\\?)*$|(れば|なら|たら)(、|).{0,60}(作成|生成|作り|書き出|用意|実装)(し|)(ます|ましょう)(。|！|!)*$"), which("どの|どちら|どれ|どんな|どう|どこ|何|なに|いつ|いくつ"),
        en("\\b(shall|should|may|can) i\\b.{0,40}\\b(create|write|make|build|start|go ahead|proceed|implement|generate|continue)\\b.*\\?$|\\b(would you like|do you want) me to\\b.*\\?$|\\blet me know\\b.{0,60}\\b(create|write|make|build|start|go ahead|proceed|implement|generate)\\b", std::regex::icase), what("\\b(which|what|how|where|when)\\b", std::regex::icase);
    const std::string s = trimmed(line); if (s.empty() || s.size() > 400) return false;
    return (std::regex_search(s, ja) && !std::regex_search(s, which)) || (std::regex_search(s, en) && !std::regex_search(s, what));  // 「どのOSで作りますか？」 has to be known
}
bool CodeTools::asks_which(const std::string& said) {
    static const std::regex ja("((どの|どれ|どちら|どっち|いずれか|以下から|次から)[^\\n]{0,80}(進め|選|使|作|始め|実装|構築|希望|しま)[^\\n]{0,40}(ますか|しょうか|ですか|か、|か(教え|知らせ|選|決め|指定)|(教えて|選んで|選択して|決めて|指定して|知らせて)(ください|下さい)))|(いずれか|以下から|次から)[^\\n]{0,40}(選んで|選択して|決めて|教えて)(ください|下さい)|(どちら|どれ)(が|に|を|で)[^\\n]{0,20}(ですか|ますか|しょうか)"),
        en("\\b(which|what)\\b.{0,20}\\b(one|option|way|approach|method|route|of these)\\b.{0,120}\\?|\\b(let me know|tell me) which\\b|\\b(please )?(choose|pick) (one|between|which)\\b", std::regex::icase);
    size_t from = said.size() > 900 ? said.size() - 900 : 0; while (from < said.size() && (said[from] & 0xC0) == 0x80) from++; const std::string s = said.substr(from); return std::regex_search(s, ja) || std::regex_search(s, en);
}
bool CodeTools::of_making(const std::string& wish) {
    static const std::regex what("ファイル|フォルダ|サーバー|プロジェクト|一式|アプリ|サイト|[A-Za-z0-9_*]\\.(py|js|ts|html|css|sh|bat|ps1|ya?ml|json|toml|ini|conf|env|md|template)|\\b(files?|folder|project|server|app|site)\\b", std::regex::icase), only("(コード|ファイル|設定)(だけ|のみ)?(を|)(見せて|教えて|説明)");
    return std::regex_search(wish, kOrder) && std::regex_search(wish, what) && !std::regex_search(wish, only);
}
void CodeTools::keep_named(const std::string& answer, const std::string& wish, Json& done) {
    if (wrote() || !std::regex_search(wish, kOrder)) return; const auto there = host_.files();
    for (auto& [path, text] : named(answer)) {
        const auto old = std::find_if(there.begin(), there.end(), [&, p = path](auto& f) { return f.path == p; }); if (old != there.end() && (text.size() * 10 < old->data.size() * 7 || text == old->data)) continue;
        Json d; ChatFormat::Call c; c.name = "write_file"; c.args = {{"path", path}, {"text", text}}; try { call(c, d); done.a.push_back(d); } catch (const std::exception&) {} if (over()) return;
    }
}

bool CodeTools::shown_above(const Json& done) const {  // the code that ran, but perhaps for its tests
    const auto ran = lines(done.str("text")); const Way w = way(done.str("language")); if (!w.file || ran.size() < 3) return false; std::set<std::string> seen;
    for (auto& b : blocks(said_)) if (std::string_view(b.file) == w.file) { const auto l = lines(b.code); if (l.size() * 2 >= ran.size() && std::all_of(l.begin(), l.end(), [&](auto& x) { return ran.count(x) > 0; })) return true; }
    return false;
}

bool CodeTools::of_files(const std::string& question) { static const std::regex r("フォルダ|ファイル|\\b(folder|file|directory)s?\\b|[^\\s/]\\.(csv|tsv|txt|md|json|py|js|c|cpp|html|xml|log|xlsx|docx|pdf|jpg|png)\\b", std::regex::icase); return std::regex_search(question, r); }
std::string CodeTools::not_run(bool ja) { return ja ? "\n\n(プログラムからの確認: この返事では、コードは実行されていません。)" : "\n\n(From the program: no code was run in this answer.)"; }
std::string CodeTools::none_made(bool ja) { return ja ? "\n\n(プログラムからの確認: この返事では、ファイルは1つも作られていません。)" : "\n\n(From the program: no file was made or changed in this answer.)"; }
std::string CodeTools::not_started(const std::string& answer, bool ja) const {
    static const std::regex told("(確かめ|確認し|試し|検証し|テストし|起動し|動かし|実行し|実測し)て(い|)(ない|ません)|未確認|未検証|未実施|(確かめ|確認|検証|実行|起動)でき(ない|ません|なかった)|not (been |yet )*(tested|tried|started|run|verified)|untested", std::regex::icase);
    if (std::none_of(done_.begin(), done_.end(), [](const Json& x) { return x.str("tool") == "write_file" && x.num("code", -1) == 0 && serves(x.str("path"), x.str("text")); }) || std::regex_search(answer, told)) return "";
    return ja ? "\n\n(プログラムからの確認: この仮想PCには Docker も Java も無いので、サーバーは起動していません。書いたファイルで本当に動くかは、まだ確かめていません。)" : "\n\n(From the program: there is no Docker and no Java in this virtual PC, so no server was started. Whether these files really work is still to be tried.)";
}
std::string CodeTools::agreed(const std::string& answer, bool ja) const {
    static const std::regex told("eula|利用規約|terms of use", std::regex::icase), paper("\\.(md|markdown|txt)$", std::regex::icase); if (std::regex_search(answer, told)) return ""; std::string l;
    for (auto& f : host_.files()) if (!std::regex_search(f.path, paper) && std::regex_search(f.data, kAgreed) && std::any_of(done_.begin(), done_.end(), [&](const Json& x) { return x.str("tool") == "write_file" && x.str("path") == f.path; })) l += (l.empty() ? "" : ", ") + f.path;
    if (l.empty()) return "";
    return ja ? "\n\n(プログラムからの確認: " + l + " では、Minecraftの利用規約(EULA)に同意することになっています。https://www.minecraft.net/eula を読み、同意できるときだけ使ってください。同意しないなら false にします。)" : "\n\n(From the program: " + l + " accepts the terms of Minecraft (EULA). Read https://www.minecraft.net/eula first, and use it only if you agree; else put false there.)";
}
std::string CodeTools::unknown(const std::string& answer, bool ja) const {
    static const std::regex told("(イメージ|image)[^\\n]*(確認|確かめ|未確認|推測|不明|not (checked|verified|known)|unverified|guess)", std::regex::icase); std::set<std::string> l, hosts; const std::string begins = "Not known to exist: "; const bool says = std::regex_search(answer, told);
    for (auto& f : host_.files()) if (std::any_of(done_.begin(), done_.end(), [&](const Json& x) { return x.str("tool") == "write_file" && x.str("path") == f.path; })) { const std::string d = doubts(f.path, f.data, {}, known_); if (d.starts_with(begins) && d.find(". This name") != d.npos && !says) l.insert(d.substr(begins.size(), d.find(". This name") - begins.size()) + " (" + f.path + ")"); for (auto& x : made_up(f.path, f.data, found_)) hosts.insert(x + " (" + f.path + ")"); }
    const auto all = [](const std::set<std::string>& v) { std::string s; for (auto& x : v) s += (s.empty() ? "" : ", ") + x; return s; }; std::string r;
    if (const std::string s = all(hosts); !s.empty()) r = ja ? "\n\n(プログラムからの確認: アドレス " + s + " は、調べた結果のどこにもありません。推測で書かれた可能性があります。本物の公式サイトだと確かめるまで、そこから何もダウンロードしないでください。)" : "\n\n(From the program: the address " + s + " stands in nothing that was found. It may be a guess. Download nothing from there before you know that it is the real site.)";
    if (l.empty()) return r; const std::string s = all(l);
    return r + (ja ? "\n\n(プログラムからの確認: イメージの名前 " + s + " は、調べた結果のどこにもありません。推測で書かれた可能性があります。あることを確かめてから使ってください。)" : "\n\n(From the program: the name of the image " + s + " stands in nothing that was found. It may be a guess. Make sure that it exists before you use it.)");
}
bool CodeTools::relays(const std::vector<Workshop::File>& all) {
    static const std::regex way("(^|[^A-Za-z])(ssh[ \\t][^\\n]*-[A-Za-z]*R|frp[cs]|playit|tcpshield|wireguard|wg-quick|socat|proxy_pass)([^A-Za-z]|$)", std::regex::icase), command("(^|\\n)[ \\t]*(sudo )?(ssh[ \\t][^\\n]*-[A-Za-z]*R[ \\t]*[^ \\t\\n]*:[0-9]|socat[ \\t]+[^\\n]*listen|frpc?[ \\t]+-c)", std::regex::icase), paper("\\.(md|markdown|txt)$", std::regex::icase);
    return std::any_of(all.begin(), all.end(), [](auto& f) { return std::regex_search(f.data, std::regex_search(f.path, paper) ? command : way); });  // instructions also name what was not chosen
}
std::string CodeTools::closing(const std::string& answer, bool ja, Json* done, const std::string& above) { const std::string s = close(answer, ja, done, above); return (s.empty() ? not_started(answer, ja) : s) + unknown(answer, ja) + agreed(answer, ja); }
std::string CodeTools::close(const std::string& answer, bool ja, Json* done, const std::string& above) {
    const bool claims = claims_run(answer);
    if (!claims && unwritten(answer)) return none_made(ja);
    if (!ran_) {  // it says so all the same: then what it shows is run now, and what really comes out stands behind its claim
        const std::string not_run = CodeTools::not_run(ja);
        if (!claims) return ""; if (!done || host_.asks || refused_ || !done_.empty() || blocks(answer).empty()) return not_run;
        Json l = Json::array(); ran_ = last_good_ = true; const std::string s = close(answer, ja, &l, above); done->a.insert(done->a.end(), l.a.begin(), l.a.end()); const Json* run = nullptr; for (const Json& x : l.a) if (runs(x.str("tool")) && x.num("code", -1) >= 0) run = &x;
        if (!run) { ran_ = false; return not_run; }
        if (!s.empty()) return s;
        if (run->num("code") != 0) return ja ? "\n\n(プログラムからの確認: AIはこのコードを実行せずに答えを書きました。プログラムが実行すると、終わりまで動きませんでした。)" : "\n\n(From the program: the answer was written without running this code. When the program ran it, it did not get to its end.)";
        const std::string out = trimmed(run->str("out")); std::istringstream in(out); bool as_said = true; for (std::string x; std::getline(in, x);) as_said = as_said && answer.find(trimmed(x)) != answer.npos;
        const std::string is = ja ? "\n\n(プログラムからの確認: AIはこのコードを実行せずに答えを書いたので、プログラムが実行しました。" : "\n\n(From the program: the answer was written without running this code, so the program ran it. ";
        if (out.empty()) return is + (ja ? "エラーなく終わり、出力はありませんでした。)" : "It ended without an error and printed nothing.)");
        return is + (as_said ? ja ? "結果は、上に書かれたとおりでした。)" : "It came out as written above.)" : (ja ? "実際の出力は次のとおりです。上の説明と違うところは、こちらが正しい結果です。)" : "This is what it really printed; where the text above differs, this is right.)") + std::string("\n```\n") + middle_cut(out, 1500) + "\n```");
    }
    if (!last_good_) return !claims ? "" : ja ? "\n\n(プログラムからの確認: 最後の実行は途中でエラーか時間切れになり、終わりまで動いていません。上の「確認した」「通った」という説明は、実際に出た結果と違うことがあります。)" : "\n\n(From the program: the last run ended with an error or ran out of time before it was through. What is said above about tests may differ from what really came out.)";
    if (std::string l; claims) { for (auto& x : untried(done_)) l += (l.empty() ? "" : ", ") + x; if (!l.empty()) return ja ? "\n\n(プログラムからの確認: 次のファイルは書いただけで、一度も実行していません: " + l + ")" : "\n\n(From the program: these files were written, but never run: " + l + ")"; }
    const auto ran = lines(good_); auto all = blocks(above); const size_t old = all.size(); for (auto& b : blocks(answer)) all.push_back(b);
    const auto as_it_ran = [&](const Block& b) { const auto l = lines(b.code); return std::all_of(l.begin(), l.end(), [&](auto& x) { return ran.count(x) > 0; }); };
    int tries = 0; std::set<size_t> good; for (size_t i = 0; i < all.size(); i++) {
        const Block& b = all[i]; if (lines(b.code).size() < 3) continue;
        if (as_it_ran(b)) { good.insert(i); continue; }
        if (i < old || tries++ > 2) continue;
        if (!done || host_.asks || refused_) return ja ? "\n\n(プログラムからの確認: 上のコードには、実行したものと違う行があります。この形のままでは実行していません。)" : "\n\n(From the program: the code above has lines that differ from what was run. In just this form it was not run.)";
        std::string before; for (size_t k = 0; k < i; k++) if (all[k].file == b.file) before += all[k].code + "\n";
        const auto runs = [&](const std::string& code) { Json d; ChatFormat::Call c; c.name = "run_code"; c.args = {{"language", b.language}, {"input", "-"}, {"code", code}}; last_ = true; call(c, d); done->a.push_back(d); return d.num("code", -1) == 0; };
        if ((!before.empty() && runs(before + b.code)) || runs(b.code)) { good.insert(i); continue; }  // it may go on with the blocks before it, or be all of it anew
        const Json& d = done->a.back(); const std::string err = trimmed(d.str("err")); if (d.find("stopped")) return "";
        if (d.num("code", -1) > 0 && !d.find("late") && err.find("EOFError") == err.npos && !wants_arguments(b.code)) {  // what waits for input or arguments cannot be tried like this
            if (defines(before, missing(err))) continue;
            const std::string line = middle_cut(err.substr(err.rfind('\n') == err.npos ? 0 : err.rfind('\n') + 1), 200);
            return (ja ? "\n\n(プログラムからの確認: 上のコードをこの形のまま実行すると、エラーで終わります" : "\n\n(From the program: run just as it stands above, the code ends with an error") + (line.empty() ? "" : ": `" + line + "`") + (ja ? "。)" : ".)");
        }
        return ja ? "\n\n(プログラムからの確認: 上のコードには、実行したものと違う行があります。この形のままでは実行していません。)" : "\n\n(From the program: the code above has lines that differ from what was run. In just this form it was not run.)";
    }
    if (done && !wrote_ && !good.empty()) {  // the program itself: the longest one that ran and is more than calls, the later of two
        const Block* b = nullptr; for (size_t i : good) if (whole_program(all[i]) && (!b || all[i].code.size() >= b->code.size())) b = &all[i];
        if (!b) return "";
        const auto there = host_.files(); if (std::any_of(there.begin(), there.end(), [&](auto& f) { return trimmed(f.data) == trimmed(b->code); })) return "";
        const std::string end = std::string(b->file).substr(3), base = name_for(*b, above + "\n" + answer); std::string name = base + end; for (int i = 2; std::any_of(there.begin(), there.end(), [&](auto& f) { return f.path == name; }); i++) name = base + std::to_string(i) + end;
        Json d; ChatFormat::Call c; c.name = "write_file"; c.args = {{"path", name}, {"text", b->code}}; call(c, d); done->a.push_back(d);
    }
    return "";
}

}  // namespace mk
