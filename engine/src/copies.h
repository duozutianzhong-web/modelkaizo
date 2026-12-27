// Text of a conversation that goes into a note word for word: the model names it, or begins to write it, and the program copies it.
#pragma once
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "json.h"

namespace mk {

class Copies {
public:
    static const char* const kRest;  // stands behind the first words of a text whose rest the program copies
    using File = std::pair<std::string, std::function<std::string()>>;  // its name, and what stands in it
    // words: the person's own message. before: the messages before it. files: of all of them, the oldest first.
    void begin(const std::string& words, const Json& before, std::vector<File> files);
    // Whether `text`, as far as the model has written it, is the beginning of what the person wants kept as it is: then the rest need not be written.
    // Not if an order that goes with it speaks of a part or of a change. again: what was copied already, of which every piece counts.
    bool begun(const std::string& text, const std::vector<std::string>& again = {}) const;
    struct Copy { std::string name, text, left; bool his = true; };  // name "": nothing is to be copied. left: what was left out, as it is no part of it. his: not written by the model
    Copy of(const std::string& text) const;  // of a call: "COPY message", "COPY answer: First heading .. Last heading", "COPY list.md", or a beginning and kRest. Throws if there is no such text
    static std::pair<std::string, std::string> parts(const std::string& message);  // what is said about a pasted text, in the lines before or behind it, and the text
    static std::string section(const std::string& text, const std::string& from, const std::string& to);  // from one heading to the end of what stands under the other; to "": the same one
private:
    struct Text { std::string name, text, left; bool his; };
    std::vector<Text> near() const;  // what an order without a name can mean, the latest first
    Text answer(const Json& m) const;
    std::string words_, order_; Json before_ = Json::array(); std::vector<File> files_;
};

}  // namespace mk
