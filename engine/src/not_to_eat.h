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
    // What the program itself has to say first. BODY: medicine, a vaccination, cosmetics: ask the doctor. FORM: whether the food is all right in some form, only the broth, only a little: no.
    enum About { MEAL, BODY, FORM };
    static About about(const std::string& question);  // by its words alone
    static bool to_write(const std::string& question);   // a text, a translation or a program is wanted: there is nothing to eat in it
    // Between the parts of a story: it asks whether he himself may eat, drink, take or put on something, and speaks of nobody in the story.
    static bool of_himself(const std::string& question, const std::string& story);
    bool certain() const { return about_ != MEAL; }      // after ask(): the notes matter for it, whatever a model thinks
    bool empty() const { return foods_.empty(); }
    // Whom the meal of the question is for. Somebody else who may eat it, or a note about somebody who is not there: it is told, and nothing is held back.
    // spoken: the allergy was spoken of before, so that a question may leave out the food: 出汁だけなら？
    void ask(const std::string& question, bool spoken = false);
    std::string opening(int number, bool japanese);  // the first sentences of the answer. number: of the source
    // The answer as it is written: whole sentences and lines come back, but none that offers such a food. all: nothing follows.
    std::string pass(const std::string& s, bool all);
    bool enough() const { return over_; }  // a list that went on and on ended before its next point: with such a beginning a model may find no end
    std::string closing(bool japanese) const;  // what was left out, what usually has it, and who can tell
    std::vector<std::string> offers(const std::string& sentence) const;  // names in it that are such a food or made of it, and not to warn of it
private:
    std::string first(int number, bool japanese) const;
    struct Food { std::string name; const void* known = nullptr; };  // known: its line in the table
    void lose(const std::string& u, size_t level);  // it is held back
    void usual_in(const std::string& sentence);
    std::vector<Food> foods_; std::string said_, rest_; std::vector<std::pair<std::string, std::string>> usual_;  // a dish, and what it usually has
    std::string whose_; bool only_tell_ = false; size_t told_of_ = 0;  // whose allergy it is, if not his own; how much of the answer was shown
    About about_ = MEAL; bool pet_ = false, out_ = false, wording_ = false;  // for an animal; at a shop; it asks how to say it in another language
    std::vector<std::pair<size_t, std::string>> heads_; bool lost_ = false; int own_ = 2, open_ = 0;  // headings that wait for something below them, whether something was held back since; sentences of the opening; brackets that were opened in what was held back
    bool left_out_ = false, skipping_ = false, gap_ = false, to_avoid_ = false, fresh_ = true, empty_ = false; bool over_ = false; size_t depth_ = 0, letters_ = 0; int most_ = 8; std::map<size_t, std::pair<int, int>> points_;  // of each rank: seen, shown
    std::vector<const void*> kitchens_; bool phrase_ = false;  // the cooking or the shop that the question names; a phrase for the waiter was left out
    std::map<size_t, int> gone_;  // and numbers that were left out
    int told_ = 0; std::string said_first_;
};
}
