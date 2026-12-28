// What the program puts right in an answer before anybody reads it, because it knows better than the model.
#pragma once
#include <string>
#include <vector>

namespace mk {

// The weekday beside a date is reckoned: 「1月31日（土）」. It stays in programs, in what is quoted, beside a day of the past without a year,
// where another year may be meant, and where the user has named it: then the date may be what is wrong, and closing() says so.
class DayNames {
public:
    DayNames(const std::string& his, int today);  // what the user wrote; days since 1970
    void read(const std::string& result, bool web) { read_ += result + "\n"; web_ = web_ || web; }  // web: pages tell of days in years they do not name
    std::string push(const std::string& s) { held_ += s; return take(false); }
    std::string flush() { return take(true); }  // the text ends here
    std::string closing(bool japanese) const;
private:
    std::string take(bool all);
    std::string his_, read_, held_, said_, doubts_, doubts_en_; int today_; bool web_ = false; size_t code_ = 0; std::vector<std::string> quoted_;
};

// The notes are written by themselves, so nobody is asked whether something should go into them, and in front of a text that was
// ordered nobody needs to hear that the notes say nothing of it. Only for an answer to somebody who did not speak of notes.
class NoteOffers {
public:
    static bool spoken_of(const std::string& question);
    explicit NoteOffers(bool ordered_text) : opening_(ordered_text) {}
    std::string push(const std::string& s) { held_ += s; return take(false); }
    std::string flush() { return take(true); }
private:
    std::string take(bool all);
    std::string held_, blank_; bool opening_, begun_ = false, line_ = true, sentence_ = true, start_ = true, point_ = false, dropped_ = false, code_ = false;  // blank_: empty lines and rules that wait for what follows
};

}  // namespace mk
