// Copying from earlier text: the place must be kept where many places look alike.
#include <cstdio>

#include "decode.h"

using namespace mk;

int main() {
    int bad = 0; auto check = [&](const char* what, bool ok) { std::printf("%-56s %s\n", what, ok ? "ok" : "FAILED"); bad += !ok; };
    // Rows of a table: the name, 9 tokens that are the same in all, a word to be changed, 9 more, the end of the row.
    const int kRows = 6, kWide = 21; auto table = [&](int word) { std::vector<int> v; for (int r = 0; r < kRows; r++) { v.push_back(1000 + r); for (int i = 0; i < 9; i++) v.push_back(100 + i); v.push_back(word); for (int i = 0; i < 9; i++) v.push_back(200 + i); v.push_back(10); } return v; };
    // Copies `want` behind `text`, token by token with `ahead` tokens known beyond the accepted ones, and returns the places where the next one was named wrongly.
    auto copy = [&](std::vector<int> text, const std::vector<int>& want, int ahead) {
        Echo e; std::vector<int> wrong; e.learn(text);
        for (int i = 0; i + 1 < (int)want.size(); i++) {
            const std::vector<int> tail(want.begin() + std::max(0, i - ahead), want.begin() + i + 1); int kind = -1; const int64_t n = (int64_t)text.size(), p = e.find(text, tail, kind);
            if (p >= 0 && (kind < 0 || kind >= Echo::kKinds)) wrong.push_back(-1);
            if (p < 0 || (p < n ? text[p] : tail[p - n]) != want[i + 1]) wrong.push_back(i + 1);
            if (i >= ahead) { text.push_back(want[i - ahead]); e.learn(text); }
        }
        return wrong;
    };
    std::vector<int> text{1, 2, 3}; for (int x : table(50)) text.push_back(x); for (int x : {4, 5, 6, 1, 2, 3}) text.push_back(x);
    for (int ahead : {0, 3}) {
        const auto same = copy(text, table(50), ahead); check("an exact copy: nothing wrong after the first row", same.empty() || same.back() <= kWide);
        const auto wrong = copy(text, table(60), ahead); std::vector<int> changed; for (int r = 1; r < kRows; r++) changed.push_back(r * kWide + 10);
        std::vector<int> later; for (int x : wrong) if (x > kWide) later.push_back(x);
        check("a word changed in every row: only that is wrong", later == changed); if (later != changed) { for (int x : later) std::printf(" %d", x); std::printf("\n"); }
    }
    {   std::vector<int> v = table(50), less(v); less.erase(less.begin() + 2 * kWide + 3, less.begin() + 2 * kWide + 8); std::vector<int> more(v); more.insert(more.begin() + 2 * kWide + 3, {70, 71, 72, 73});
        check("words left out: found again at once", copy(text, less, 0).back() <= 2 * kWide + 4); check("words put in: found again behind them", copy(text, more, 0).back() <= 2 * kWide + 8); }
    {   std::vector<int> other; for (int i = 0; i < 40; i++) other.push_back(5000 + i); int kind; Echo e; std::vector<int> t = text; e.learn(t); for (int x : table(50)) { t.push_back(x); e.learn(t); } check("copying is noticed", e.find(t, {10}, kind) >= 0 && kind >= 8);
        for (int x : other) { t.push_back(x); e.learn(t); } check("new text ends it", e.find(t, {6000}, kind) < 0);
        t.resize(20); e.learn(t); check("a shorter text begins anew", e.find(t, {6000}, kind) < 0); }
    std::printf(bad ? "%d failed\n" : "all passed\n", bad); return bad != 0;
}
