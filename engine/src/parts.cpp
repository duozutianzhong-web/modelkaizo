#include "parts.h"

#include <algorithm>
#include <map>
#include <sstream>

namespace mk {

static const char* const kWords[] = {
    "(検索はすべて終わった。もう web_search も open_page も呼び出さず、すぐに答えを書く。ここにあるのは{X}を調べた結果だけ。{others}の部分は別に書かれるので、ここでは何も書かない。結果にほかの名前のことが混ざっていれば使わない。{X}の部分だけを書く: 見出し「### {X}」はもう書いてあるので、その下に、質問で聞かれたことを聞かれた順に、一つにつき一行「- **項目**: 内容 [{N}]」の形で書いて終わる。前置き、まとめ、補足、ほかとの比較は書かない。上の結果だけを根拠にし、根拠にした文の後に必ずその出典の番号を [{N}] の形で付ける。聞かれたことに当たる記述が結果にあれば、一部だけでもその内容をそのまま書く。何も書かれていない項目だけは、推測や記憶で補わず、その行に「結果には見当たらない」とだけ書く)\n\n(答えは日本語で書く)",
    "(All searching is done. Do not call web_search or open_page again; write the answer now. These are the results of looking up {X} only. The parts about {others} are written separately, so write nothing about them here, and use nothing in the results that is about another name. Write only the part about {X}: its heading \"### {X}\" is already written, so go on below it, in the order of the question, with one line for each thing that was asked for, like \"- **Item**: what was found [{N}]\", and end there. No introduction, no conclusion, no notes, no comparison with the others. Base it only on the results above and always put the number of its source like [{N}] behind each statement taken from them. If the results say something that answers a point, even in part, write just that. Only for a point on which they say nothing, do not guess or fill in from memory: write only \"not found in the results\" in its line.)"};

bool asks_alike(const std::string& q) {
    std::string s = q; for (char& c : s) if (c >= 'A' && c <= 'Z') c += 32;
    static const char* const kTogether[] = {"比較", "比べ", "違い", "異な", "共通", "似て", "どちら", "どっち", "どの人", "誰が", "だれが", "誰の方", "一番", "最も", "順番", "順位", "順に並", "ランキング", "関係", "同士", "合計", "平均", "全員で", "物語", "小説", "会話", "対談", "表で", "表に", "一覧表", "コード", "プログラム", "json", "csv",
        "compar", "differ", "in common", "similar", "versus", " vs", "which of", "which one", "who is the", "who was the", "rank", "relation", "between", "together", "total", "average", "story", "dialog", "table", "code", "program"};
    return std::none_of(std::begin(kTogether), std::end(kTogether), [&](const char* x) { return s.find(x) != s.npos; });
}
std::vector<std::string> each_found(const std::string& found, const std::vector<std::string>& names) {
    std::vector<std::string> r(names.size()); std::map<std::string, size_t> whose;
    for (size_t at = 0; (at = found.find("===== ", at)) != found.npos;) {
        const size_t name = at + 6, e = found.find(" =====\n", name); if (e == found.npos) return {};
        const std::string n = found.substr(name, e - name), end = "\n===== /" + n + " ====="; const size_t z = found.find(end, e), i = std::find(names.begin(), names.end(), n) - names.begin();
        if ((at && found[at - 1] != '\n') || z == found.npos || i == names.size()) return {};
        std::stringstream lines(found.substr(e + 7, z - e - 7)); std::string source;
        for (std::string l; std::getline(lines, l);) {
            if (l[0] == '[' && l.find(" | ") != l.npos) { source = l.substr(0, l.find(']')); continue; }
            if (l.size() > 20 && whose.emplace(l.size() > 120 ? l : source + l, i).first->second != i) return {};  // a short line may well be true of two, if two pages say so
        }
        at = z + end.size(); r[i] += (r[i].empty() ? "" : "\n\n") + found.substr(name - 6, at - name + 6);
    }
    return r;
}
std::string part_words(const std::vector<std::string>& names, size_t i, int source, bool ja) {
    std::string others, r = kWords[!ja]; for (size_t k = 0; k < names.size(); k++) if (k != i) others += (others.empty() ? "" : ja ? "、" : ", ") + names[k];
    for (auto& [mark, s] : {std::pair<std::string, std::string>{"{X}", names[i]}, {"{others}", others}, {"{N}", std::to_string(source)}}) for (size_t at = 0; (at = r.find(mark, at)) != r.npos; at += s.size()) r.replace(at, mark.size(), s);
    return r;
}
PartText cut_part(const std::string& s, bool ended) {
    const auto begun = [&](size_t end) { const size_t a = s.rfind("\n\n", end), b = s.rfind("\n- ", end); return a == s.npos ? b == s.npos ? 0 : b : b == s.npos ? a : std::max(a, b); };  // the latest paragraph or point
    const auto bare = [&](size_t end) { std::string r = s.substr(0, end); r.erase(r.find_last_not_of(" \n") + 1); return r; };
    size_t call = s.npos; for (const char* x : {"<function", "<tool_call", "<parameter", "</parameter", "web_search"}) call = std::min(call, s.find(x));
    for (size_t at = s.find('\n'); at != s.npos && at < call;) {
        const size_t e = s.find('\n', at + 1), z = e == s.npos ? s.size() : e; const std::string l = s.substr(at + 1, z - at - 1);
        if (const size_t n = l.find_first_not_of('#'); n != l.npos && n > 0 && n < 7 && l[n] == ' ') return {bare(at), true};
        if (const size_t a = l.find_first_not_of(' '); (e != s.npos || ended) && a != l.npos && std::string("-*_=").find(l[a]) != std::string::npos)
            if (const size_t b = std::min(l.find_first_not_of(l[a], a), l.size()); b - a >= 3 && l.find_first_not_of(' ', b) == l.npos) return {bare(at), true};
        at = e;
    }
    if (call != s.npos) {  // with a call goes what announced it
        const std::string b = bare(call); const size_t line = b.rfind('\n') + 1; return {b.compare(line, 2, "- ") ? bare(call ? begun(call - 1) : 0) : b, true};
    }
    return {bare(ended ? s.size() : begun(s.size())), false};
}
std::string PartsInOrder::more() {
    std::string r;
    for (; at_ < parts_.size(); at_++, sent_ = 0, begun_ = false) {
        const auto& p = parts_[at_]; if (p.written.empty() && !p.over) break;
        if (!begun_) { r += (any_ ? "\n\n" : "") + heading(names_[at_]); begun_ = any_ = true; }
        r += p.text.substr(sent_); sent_ = p.text.size(); if (!p.over) break;
    }
    return r;
}
std::string PartsInOrder::the_rest() {
    std::string r; for (size_t i = 0; i < parts_.size(); i++) if (!parts_[i].written.empty()) end(i);
    for (;;) { r += more(); if (at_ == parts_.size()) return r; at_++; }
}

}  // namespace mk
