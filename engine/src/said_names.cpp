#include "said_names.h"

#include <algorithm>
#include <cstring>

#include "notes.h"

namespace mk {

static const std::vector<std::string> kRelations{"妹", "姉", "兄", "弟", "母", "父", "娘", "息子", "妻", "夫", "孫", "恋人", "婚約者", "弟子", "師匠", "幼馴染", "幼なじみ", "親友", "双子", "いとこ", "従兄", "従妹", "祖父", "祖母", "母親", "父親", "部下", "上司", "相棒", "ライバル", "関係"};
static bool kanji(const std::string& s, size_t i) { return i + 3 <= s.size() && s.compare(i, 3, "㐀") >= 0 && s.compare(i, 3, "龿") <= 0; }
static size_t before(const std::string& s, size_t i) { do i--; while (i && (s[i] & 0xC0) == 0x80); return i; }

static std::string without(std::string s, const std::vector<std::string>& names, const std::string& his, const std::string& all, std::vector<std::string>& gone) {
    for (auto& r : kRelations) if (his.find(r) == his.npos) for (size_t p = 0; (p = s.find("の" + r, p)) != s.npos;) {
        size_t e = p + 3 + r.size(), a = p; const bool named = std::any_of(names.begin(), names.end(), [&](auto& n) { return !s.compare(e, n.size(), n); });
        if (!named) { size_t n = 0; for (const char* c : {"・", "、", "の", "である", "で", "は", " "}) if (!s.compare(e, std::strlen(c), c)) { n = std::strlen(c); break; } if (!n) { p = e; continue; } e += n; }
        while (a) { const size_t b = before(s, a); const std::string c = s.substr(b, a - b); if (c == " " || c == "の" || c == "、" || c == "。" || c == "「" || c == "（" || c == "(" || c == "　") break; a = b; }
        if (a == p || std::any_of(names.begin(), names.end(), [&](auto& n) { return s.substr(a, p - a).find(n) != s.npos; })) { p = e; continue; }  // カナヲの妹 is asked of him
        if (all.find(s.substr(a, p + 3 + r.size() - a)) != all.npos) { p = e; continue; }
        gone.push_back(s.substr(a, p - a));
        s.erase(a, e - a); p = a;
    }
    for (auto& n : names) for (size_t p = 0; (p = s.find(n, p)) != s.npos; p += n.size()) {
        size_t a = p; while (a >= 3 && kanji(s, a - 3)) a -= 3; if (a == p || p - a > 12 || all.find(s.substr(a, p - a + n.size())) != all.npos) continue;
        s.erase(a, p - a); p = a;
    }
    for (auto& n : names) for (const std::string& x : {n + "（" + n + "）", n + "(" + n + ")"}) for (size_t p; (p = s.find(x)) != s.npos;) s.replace(p, x.size(), n);
    for (auto& n : names) for (auto& [open, close] : {std::pair{"（", "）"}, {"(", ")"}}) for (size_t p = 0; (p = s.find(n + open, p)) != s.npos;) {  // カナヲ（我妻灯子）
        const size_t a = p + n.size(), b = a + std::strlen(open), e = s.find(close, b); p = b; if (e == s.npos) break; size_t k = b; while (k < e && kanji(s, k)) k += 3;
        if (k == e && e - b >= 9 && e - b <= 18 && all.find(s.substr(b, e - b)) == all.npos) gone.push_back(s.substr(b, e - b)), s.erase(a, e + std::strlen(close) - a), p = a;
    }
    return s;
}

void only_said(std::string& goal, std::vector<std::string>& queries, const std::string& question, const std::string& said, const std::string& read) {
    std::vector<std::string> names, gone; for (auto& n : Notes::subjects(question)) if (n.size() >= 9 && (n.size() % 3) == 0 && (unsigned char)n[0] >= 0xE3) names.push_back(n); if (names.empty()) return;
    const auto has = [&](const std::string& s) { return std::any_of(names.begin(), names.end(), [&](auto& n) { return s.find(n) != s.npos; }); }; const std::string his = question + "\n" + said, all = his + "\n" + read;
    if (const std::string g = without(goal, names, his, all, gone); has(g)) goal = g;
    std::vector<std::string> l; bool changed = false; for (auto& q : queries) {
        std::vector<std::string> w; std::string x; for (size_t i = 0; i <= q.size(); i++) if (i == q.size() || q[i] == ' ') { if (!x.empty()) w.push_back(x); x.clear(); } else x += q[i];
        std::erase_if(w, [&](auto& y) { return std::find(gone.begin(), gone.end(), y) != gone.end(); });
        for (size_t i = 0; i < w.size(); i++) if (std::find(kRelations.begin(), kRelations.end(), w[i]) != kRelations.end() && his.find(w[i]) == his.npos) { const size_t a = i && !has(w[i - 1]) && his.find(w[i - 1].substr(0, 6)) == his.npos ? i - 1 : i; w.erase(w.begin() + a, w.begin() + i + 1); i = a - (a > 0); }
        std::string r; std::vector<std::string> there; for (auto& y : w) if (const std::string z = without(y, names, his, all, gone); !z.empty() && std::find(there.begin(), there.end(), z) == there.end()) there.push_back(z), r += (r.empty() ? "" : " ") + z;
        changed = changed || r != q; if (r == q || has(r)) { if (std::find(l.begin(), l.end(), r) == l.end()) l.push_back(r); }
    }
    if (changed) queries = l;
}

}  // namespace mk
