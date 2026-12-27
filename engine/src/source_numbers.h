// Models like to put numbers of sources behind what they say even if nothing was looked up.
#pragma once
#include <functional>
#include <string>
#include <string_view>

namespace mk {

// Takes [1] or [2, 3] out of a text where no search has given these numbers, and marks like <cited>0</cited> that a model writes for itself.
// Programs keep theirs. The text comes in pieces of whole characters; only what may still become one of them is held back.
class SourceNumbers {
public:
    explicit SourceNumbers(std::function<bool(int)> known) : known_(std::move(known)) {}
    std::string push(std::string_view s) { held_ += s; return take(false); }
    std::string flush() { return take(true); }  // the text ends here
private:
    std::string take(bool all);
    bool in_program() const;
    std::function<bool(int)> known_;
    std::string held_, line_, begun_;  // line_: what has been passed on of the present line; begun_: marks that were passed on
    size_t code_ = 0;          // inside of a program: how many ` began it
    bool program_ = false;     // the last bracket belonged to a program
    bool out_ = false;         // a number has just been taken out ...
    bool space_ = false;       // ... and there was a space before it
};

}  // namespace mk
