#include "recall.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace mk {

template <class F> static void terms(const std::string& s, F&& f) {
    uint64_t word = 0, before = 0; bool before_kana = false, digit = false; int length = 0;
    auto end_word = [&] { if (length > 1 || (length && digit)) f(word | 1, 1.0f); word = 0; length = 0; };
    for (size_t i = 0; i < s.size();) {
        const unsigned char b = (unsigned char)s[i]; const int n = b < 0x80 ? 1 : b < 0xE0 ? 2 : b < 0xF0 ? 3 : 4; uint32_t c = n == 1 ? b : b & (0x7F >> n);
        for (int k = 1; k < n; k++) c = c << 6 | (i + k < s.size() ? (unsigned char)s[i + k] & 0x3F : 0);
        i += n; if (c >= 0xFF01 && c <= 0xFF5E) c -= 0xFEE0;  // full-width forms of ASCII
        if (c >= 'A' && c <= 'Z') c += 32;
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || (c >= 0xC0 && c < 0x2000)) { word = (word ^ c) * 0x9E3779B97F4A7C15ull; word ^= word >> 29; length++; digit = c <= '9'; before = 0; continue; }
        end_word(); const bool kana = c >= 0x3041 && c <= 0x309F, letter = kana || (c >= 0x30A1 && c <= 0x30FF) || c == 0x3005 || (c >= 0x3400 && c <= 0x9FFF) || (c >= 0xAC00 && c <= 0xD7AF) || (c >= 0xF900 && c <= 0xFAFF) || c >= 0x20000;
        if (!letter) { before = 0; continue; }
        if (before) f((before << 32 | c) * 0x9E3779B97F4A7C15ull & ~1ull, kana && before_kana ? 0.25f : 1.0f);
        before = c; before_kana = kana;
    }
    end_word();
}

void for_terms(const std::string& text, const std::function<void(uint64_t, float)>& f) { terms(text, f); }

std::vector<Passage> find_passages(const Tokenizer& tok, ThreadPool& pool, const std::vector<int>& tokens, const std::vector<char>& gone, const std::function<bool(int64_t, int64_t)>& known, const std::string& question, int most) {
    // Of a very long question the beginning and the end count: that is where it is asked.
    std::unordered_map<uint64_t, std::pair<int, float>> want; auto add = [&](uint64_t h, float w) { want.insert({h, {(int)want.size(), w}}); };
    if (question.size() <= 6000) terms(question, add); else { terms(question.substr(0, 3000), add); terms(question.substr(question.size() - 3000), add); }
    const int size = std::min(192, most) / 8 * 8, step = size / 2; if (!step) return {};  // of a passage, and the distance between two
    const int64_t n = (int64_t)tokens.size(), count = (n + step - 1) / step; const int T = (int)want.size(); if (!T || !count) return {};
    auto text = [&](int64_t a, int64_t e) { std::string s; for (int64_t i = a; i < e; i++) { if (!tok.is_control(tokens[i])) s += tok.bytes(tokens[i]); else if (!s.empty() && s.back() != '\n') s += '\n'; } return s; };
    struct Hit { int term, times; }; std::vector<std::vector<Hit>> hits(count);
    pool.dynamic((int)count, 64, [&](int a, int e) {
        std::vector<int> times(T); for (int p = a; p < e; p++) {
            terms(text(int64_t(p) * step, std::min<int64_t>(n, int64_t(p) * step + size)), [&](uint64_t h, float) { auto i = want.find(h); if (i != want.end()) times[i->second.first]++; });
            for (int t = 0; t < T; t++) if (times[t]) { hits[p].push_back({t, times[t]}); times[t] = 0; }
        }
    });
    std::vector<double> weight(T), in(T); for (auto& h : hits) for (auto& x : h) in[x.term]++;
    // Rare terms count much more than others: a question has one name and ten words like "value" or "code", which together must not outweigh
    // it. A whole word (its hash is odd) says more than a pair of characters, of which a word has several.
    const double top = std::log(1 + (count - 0.5) / 1.5);
    double all = 0; for (auto& [h, x] : want) if (const double k = in[x.first]) { const double rare = std::log(1 + (count - k + 0.5) / (k + 0.5)), share = rare / top; all += weight[x.first] = x.second * rare * share * (h & 1 ? 3 * share : 1); }
    std::vector<Passage> found;
    for (int64_t p = 0; p < count; p++) {
        double score = 0; for (auto& x : hits[p]) score += weight[x.term] * x.times * 2.2 / (x.times + 1.2);
        // A single common word in common is no reason to bring something up.
        if (score < std::max(0.2 * all, 1.5)) continue;
        const int64_t a = p * step, e = std::min(n, a + size); int lost = 0; for (int64_t g = a / 4; g < e / 4 && g < (int64_t)gone.size(); g++) lost += gone[g];
        if (lost * 4 * 8 >= e - a && !known(a, e)) found.push_back({a, e, score, {}});
    }
    std::sort(found.begin(), found.end(), [](auto& a, auto& b) { return a.score != b.score ? a.score > b.score : a.at > b.at; });
    std::vector<Passage> r; int64_t used = 0;
    for (auto& f : found) {
        if (f.score < 0.5 * found[0].score) break;
        bool overlaps = false; for (auto& o : r) overlaps = overlaps || (f.at < o.end && o.at < f.end);
        if (overlaps) continue;
        if (used + f.end - f.at > most) break;
        used += f.end - f.at; r.push_back(f);
    }
    std::sort(r.begin(), r.end(), [](auto& a, auto& b) { return a.at < b.at; });
    for (auto& f : r) {
        f.text = Utf8Stream().push(text(f.at, f.end)); static const std::string kBad = "\xEF\xBF\xBD";  // characters cut in half
        while (f.text.rfind(kBad, 0) == 0) f.text.erase(0, kBad.size());
        f.text.erase(0, std::min(f.text.find_first_not_of("\n "), f.text.size())); while (!f.text.empty() && (f.text.back() == '\n' || f.text.back() == ' ')) f.text.pop_back();
    }
    return r;
}

}  // namespace mk
