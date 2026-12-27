// What somebody must not eat, by the notes, and an answer that keeps to it. A model that is told of an allergy still names a dish
// with it now and then; so the program says it first, and holds back what is made of it before anybody reads it.
#pragma once
#include <map>
#include <string>
#include <vector>
namespace mk {
class NotToEat {
public:
    static NotToEat of(const std::string& passages);  // from the lines that tell of an allergy: 「えびとかにのアレルギーがある」
    static bool only_knows(const std::string& question);  // it wants to know something of a food, not to eat it: そばの歴史を教えて
    bool empty() const { return foods_.empty(); }
    // Whom the meal of the question is for. Somebody else who may eat it, or a note about somebody who is not there: it is told, and nothing is held back.
    void ask(const std::string& question);
    std::string opening(int number, bool japanese);  // the first sentences of the answer. number: of the source
    // The answer as it is written: whole sentences and lines come back, but none that offers such a food. all: nothing follows.
    std::string pass(const std::string& s, bool all);
    bool enough() const { return over_; }  // a list that went on and on ended before its next point: with such a beginning a model may find no end
    std::string closing(bool japanese) const;  // what was left out, what usually has it, and who can tell
    std::vector<std::string> offers(const std::string& sentence) const;  // names in it that are such a food or made of it, and not to warn of it
private:
    std::string first(int number, bool japanese) const;
    struct Food { std::string name; const void* known = nullptr; };  // known: its line in the table
    void usual_in(const std::string& sentence);
    std::vector<Food> foods_; std::string said_, rest_; std::vector<std::pair<std::string, std::string>> usual_;  // a dish, and what it usually has
    std::string whose_; bool only_tell_ = false; size_t told_of_ = 0;  // whose allergy it is, if not his own; how much of the answer was shown
    bool left_out_ = false, skipping_ = false, gap_ = false, to_avoid_ = false, fresh_ = true, empty_ = false; bool over_ = false; size_t depth_ = 0, letters_ = 0; int most_ = 8; std::map<size_t, std::pair<int, int>> points_;  // of each rank: seen, shown
    std::map<size_t, int> gone_;  // and numbers that were left out
    int told_ = 0; std::string said_first_;
};
}
