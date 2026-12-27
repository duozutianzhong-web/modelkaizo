// No two files of the engine may define a type of the same name in the same namespace. The linker keeps one of their destructors for both, no
// compiler has to say so, and the program falls or not by what was written in place: test_types [FOLDER].
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>
namespace fs = std::filesystem;
using Types = std::map<std::string, std::set<std::string>>;  // where each is defined

static bool of_word(char c) { return std::isalnum((unsigned char)c) || c == '_'; }
// The program without comments, texts and lines for the preprocessor.
static std::string bare(const std::string& s) {
    std::string r; const auto past = [&](size_t at, size_t n) { return at == s.npos ? s.size() : at + n; };
    for (size_t i = 0; i < s.size();) {
        const char c = s[i], before = r.empty() ? ' ' : r.back();
        if (s.compare(i, 2, "//") == 0) i = past(s.find('\n', i), 0);
        else if (s.compare(i, 2, "/*") == 0) i = past(s.find("*/", i), 2);
        else if (c == '#' && s.find_last_not_of(" \t", i ? i - 1 : 0) != s.npos && (!i || s[s.find_last_not_of(" \t", i - 1)] == '\n')) do i = past(s.find('\n', i), 1); while (i > 1 && i < s.size() && s[i - 2] == '\\');
        else if (c == '"' && before == 'R') { const std::string end = ")" + s.substr(i + 1, s.find('(', i) - i - 1) + "\""; i = past(s.find(end, i), end.size()); }
        else if (c == '"' || (c == '\'' && !of_word(before))) { for (i++; i < s.size() && s[i] != c; i++) i += s[i] == '\\'; i++; r += ' '; }
        else r += c, i++;
    }
    return r;
}
// What a brace opens after these words: "namespace X", "type X", or nothing that matters.
static std::string opened(const std::string& s) {
    std::vector<std::string> w; int deep = 0;
    for (size_t i = 0; i < s.size(); i++) {
        if (of_word(s[i])) { std::string x; while (i < s.size() && (of_word(s[i]) || s.compare(i, 2, "::") == 0 || (s[i] == ':' && x.ends_with(":")))) x += s[i++]; i--; if (!deep) w.push_back(x); continue; }
        if (s[i] == '(' || s[i] == '<') deep++; else if (s[i] == ')' || s[i] == '>') deep--;
        if (!deep && std::string("()=:").find(s[i]) != std::string::npos) w.push_back(std::string(1, s[i]));
    }
    for (size_t i = 0; i < w.size(); i++) {
        if (w[i] == "namespace") return "namespace " + (i + 1 < w.size() ? w[i + 1] : "");
        if (w[i] != "struct" && w[i] != "class" && w[i] != "union" && w[i] != "enum") continue;
        while (i + 1 < w.size() && (w[i + 1] == "class" || w[i + 1] == "struct" || w[i + 1] == "alignas" || w[i + 1] == ")")) i++;
        if (i + 1 >= w.size() || !of_word(w[i + 1][0])) return "";
        for (size_t k = i + 2; k < w.size() && w[k] != ":"; k++) if (w[k] != "final") return "";  // a function that gives one, or a variable
        return "type " + w[i + 1];
    }
    return "";
}
static void look_in(const std::string& program, const std::string& file, Types& types) {
    const std::string s = bare(program); std::vector<std::string> in; std::string words;
    for (char c : s) {
        if (c != '{' && c != '}' && c != ';') { words += c; continue; }
        if (c == '}' && !in.empty()) in.pop_back();
        if (c == '{') {
            const std::string x = opened(words); in.push_back(x); std::string name;
            // Within a function, a type or a namespace without a name it is nobody else's, or belongs to one that is looked at itself.
            if (x.starts_with("type ")) { bool open = true; for (auto& y : in) { open = open && (&y == &in.back() || (y.starts_with("namespace ") && y.size() > 10)); name += "::" + y.substr(std::min(y.size(), y.find(' ') + 1)); } if (open) types[name.substr(2)].insert(file); }
        }
        words.clear();
    }
}

int main(int argc, char** argv) {
    int bad = 0; const auto check = [&](const std::string& what, bool ok) { std::printf("%-60s %s\n", what.c_str(), ok ? "ok" : "FAILED"); bad += !ok; };
    Types t; const std::string one = "#pragma once\n#define X struct Hidden {\nnamespace mk {\nstruct Listed { int a; struct Part { int b; }; };  // struct Told {\n", rest = "Listed f(); const char* s = \"struct Text {\"; char q = '{'; int n = 1'000;\n}\n";
    look_in(one + rest, "a", t); look_in("namespace mk { template <class T> struct Of { T t; }; enum class Kind : int { A }; class Listed final : public Of<int> { std::string s; }; }", "b", t); look_in("namespace mk { namespace { struct Of { }; } struct Listed::Part { }; struct Kind f() { struct Of { }; return {}; } struct Row { } r; Listed x = {}; }", "c", t);
    check("a name that two files give is found", t["mk::Listed"].size() == 2); check("also of a template and an enum", t.count("mk::Of") && t.count("mk::Kind"));
    check("one within a function or without a namespace's name is not", t["mk::Of"].size() == 1 && t["mk::Kind"].size() == 1); check("nor one in a comment, a text or a macro", !t.count("mk::Told") && !t.count("mk::Text") && !t.count("Hidden") && !t.count("mk::Hidden"));
    t.clear(); int files = 0; for (auto& e : fs::directory_iterator(argc > 1 ? argv[1] : SOURCES)) if (const auto x = e.path().extension(); x == ".h" || x == ".cpp") { std::ifstream f(e.path(), std::ios::binary); std::ostringstream o; o << f.rdbuf(); look_in(o.str(), e.path().filename().string(), t); files++; }
    for (auto& [name, where] : t) if (where.size() > 1) { std::string s = name + " is defined in"; for (auto& f : where) s += " " + f; check(s, false); }
    std::printf("%d types in %d files\n", (int)t.size(), files); check("the engine was read", files > 100 && t.size() > 150 && t.count("mk::Model") && t.count("mk::Listed")); std::printf("%s\n", bad ? "FAILED" : "all passed"); return bad != 0;
}
