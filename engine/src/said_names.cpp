#include "said_names.h"

#include <algorithm>
#include <cstring>

#include "notes.h"

namespace mk {

static const std::vector<std::string> kRelations{"妹", "姉", "兄", "弟", "母", "父", "娘", "息子", "妻", "夫", "孫", "恋人", "婚約者", "弟子", "師匠", "幼馴染", "幼なじみ", "親友", "双子", "いとこ", "従兄", "従妹", "祖父", "祖母", "母親", "父親", "部下", "上司", "相棒", "ライバル"};
static bool kanji(const std::string& s, size_t i) { return i + 3 <= s.size() && s.compare(i, 3, "㐀") >= 0 && s.compare(i, 3, "龿") <= 0; }
static size_t before(const std::string& s, size_t i) { do i--; while (i && (s[i] & 0xC0) == 0x80); return i; }

// The first letters of w are those of one in gone: 我妻カナヲ of 我妻善逸.
static bool borrowed(const std::string& w, const std::vector<std::string>& gone) { return w.size() >= 6 && std::any_of(gone.begin(), gone.end(), [&](auto& g) { return g.starts_with(w.substr(0, 6)); }); }

// 「我妻善逸の妹・カナヲ」: whose sister she is goes, if nobody has said so, into gone.
static void unrelated(std::string& s, const std::vector<std::string>& names, const std::string& his, const std::string& all, std::vector<std::string>& gone) {
    for (auto& r : kRelations) if (his.find(r) == his.npos) for (size_t p = 0; (p = s.find("の" + r, p)) != s.npos;) {
        size_t e = p + 3 + r.size(), a = p; for (const char* c : {"・", "、", "の", "である", " "}) if (!s.compare(e, std::strlen(c), c)) { e += std::strlen(c); break; }
        size_t k = e; while (k - e < 12 && kanji(s, k)) k += 3; const bool named = std::any_of(names.begin(), names.end(), [&](auto& n) { const size_t at = s.find(n, e); return at != s.npos && at <= k; });
        while (a) { const size_t b = before(s, a); const std::string c = s.substr(b, a - b); if (c == " " || c == "の" || c == "、" || c == "。" || c == "「" || c == "（" || c == "(" || c == "　") break; a = b; }
        const std::string who = s.substr(a, p - a); if (!named || who.empty() || std::any_of(names.begin(), names.end(), [&](auto& n) { return who.find(n) != who.npos; }) || all.find(who + "の" + r) != all.npos) { p += 3; continue; }
        gone.push_back(who); s.erase(a, e - a); p = a;
    }
}

static std::string without(std::string s, const std::vector<std::string>& names, const std::string& all, const std::vector<std::string>& gone) {
    for (auto& n : names) for (size_t p = 0; (p = s.find(n, p)) != s.npos; p += n.size()) {
        size_t a = p; while (a >= 3 && kanji(s, a - 3)) a -= 3; if (a == p || !borrowed(s.substr(a, p - a), gone) || all.find(s.substr(a, p - a + n.size())) != all.npos) continue;
        s.erase(a, p - a); p = a;
    }
    for (auto& n : names) for (auto& [open, close] : {std::pair{"（", "）"}, {"(", ")"}}) for (size_t p = 0; (p = s.find(n + open, p)) != s.npos;) {  // カナヲ（我妻灯子）, and what is left of カナヲ（我妻カナヲ）
        const size_t a = p + n.size(), b = a + std::strlen(open), e = s.find(close, b); p = b; if (e == s.npos) break;
        if (const std::string x = s.substr(b, e - b); x == n || (borrowed(x, gone) && all.find(x) == all.npos)) s.erase(a, e + std::strlen(close) - a), p = a;
    }
    return s;
}

void only_said(std::string& goal, std::vector<std::string>& queries, const std::string& question, const std::string& said, const std::string& read) {
    std::vector<std::string> names, gone; for (auto& n : Notes::subjects(question)) if (n.size() >= 9 && (n.size() % 3) == 0 && (unsigned char)n[0] >= 0xE3) names.push_back(n);
    const std::string his = question + "\n" + said, all = his + "\n" + read; std::string g = goal; unrelated(g, names, his, all, gone); for (auto& q : queries) unrelated(q, names, his, all, gone);
    if (gone.empty()) return;  // nobody was made up: a surname, a kind or a relation that the model has added may well be right
    goal = without(g, names, all, gone);
    std::vector<std::string> l; for (auto& q : queries) {
        std::vector<std::string> w; std::string x, r; for (size_t i = 0; i <= q.size(); i++) if (i == q.size() || q[i] == ' ') { if (!x.empty()) w.push_back(without(x, names, all, gone)); x.clear(); } else x += q[i];
        std::erase_if(w, [&](auto& y) { return his.find(y) == his.npos && (std::find(kRelations.begin(), kRelations.end(), y) != kRelations.end() || std::any_of(gone.begin(), gone.end(), [&](auto& g) { return g.ends_with(y); }) || (borrowed(y, gone) && all.find(y) == all.npos)); });
        for (size_t i = 0; i < w.size(); i++) if (std::find(w.begin(), w.begin() + i, w[i]) == w.begin() + i) r += (r.empty() ? "" : " ") + w[i];
        if (std::any_of(names.begin(), names.end(), [&](auto& n) { return r.find(n) != r.npos; }) && std::find(l.begin(), l.end(), r) == l.end()) l.push_back(r);
    }
    queries = l;
}

}  // namespace mk
