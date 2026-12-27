// Answers about several persons or things of which the same is asked: each gets a part of the answer, written from the results found for it
// alone, and the parts are written side by side. What the model is told and where a part ends was settled in tests, see plans/several-pens.
#pragma once
#include <string>
#include <string_view>
#include <vector>

namespace mk {

bool asks_alike(const std::string& question);  // the same of all it names; no comparison, table or code, which need them together
// What a search found for each, headings included. Nothing if it cannot be told apart: a passage under two of the names mixes them up in
// the answer, and so does one under a heading that is none of them.
std::vector<std::string> each_found(const std::string& found, const std::vector<std::string>& names);
std::string part_words(const std::vector<std::string>& names, size_t i, int source, bool japanese);  // stands behind the results of the i-th; source: the number of one of its own

// What of a part is shown. It ends where the model goes on with another heading, a rule or a call.
struct PartText { std::string text; bool over; };
PartText cut_part(const std::string& written, bool ended);  // ended: nothing follows. Before that only what no later word can take back

// The parts while they are written: shown is the first that is not over, and what is further on waits for its turn.
class PartsInOrder {
public:
    explicit PartsInOrder(std::vector<std::string> names) : names_(std::move(names)), parts_(names_.size()) {}
    static std::string heading(const std::string& name) { return "### " + name + "\n"; }
    bool push(size_t i, std::string_view s) { parts_[i].written += s; return !cut(i, false); }  // false: this part is over
    void end(size_t i) { cut(i, true); }
    std::string more();      // what can be shown by now, after what has been
    std::string the_rest();  // nothing is written any more: what had not been begun is left out
private:
    struct Part { std::string written, text; bool over = false; };
    bool cut(size_t i, bool ended) { auto& p = parts_[i]; if (!p.over) { const auto r = cut_part(p.written, ended); p.text = r.text; p.over = r.over || ended; } return p.over; }
    std::vector<std::string> names_; std::vector<Part> parts_; size_t at_ = 0, sent_ = 0; bool begun_ = false, any_ = false;
};

}  // namespace mk
