// Text of a conversation that goes into a note word for word: the model names it, or begins to write it, and the program copies it.
#pragma once
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "json.h"

namespace mk {

constexpr bool kNotesFollow = true;  // whether the notes that were made of a rejected version of a story follow the one that counts, and one that stands only in a note is known: see VaultTools::follow()

class Copies {
public:
    static const char* const kRest;  // stands behind the first words of a text whose rest the program copies
    using File = std::pair<std::string, std::function<std::string()>>;  // its name, and what stands in it
    // words: the person's own message. before: the messages before it. files: of all of them, the oldest first, the last `now` of them came with the message.
    void begin(const std::string& words, const Json& before, std::vector<File> files, size_t now = 0);
    enum Wish { WHOLE, PART, OTHER }; Wish wish() const;  // what the order that goes with the text is about. OTHER: something else than what stands there
    // Whether `text`, as far as the model has written it, is the beginning of what the person wants kept as it is: then the rest need not be written.
    // Not if an order that goes with it speaks of a change, or of a part without its heading. again: what was copied already, of which every piece counts.
    bool begun(const std::string& text, const std::vector<std::string>& again = {}) const;
    struct Copy { std::string name, text, left; bool his = true, whole = true; };  // name "": nothing is to be copied. left: what was left out, as it is no part of it. his: not written by the model
    Copy of(const std::string& text) const;  // of a call: "<<message>>", "<<answer: First heading .. Last heading>>", "<<list.md>>", or a beginning and kRest. Throws if there is no such text
    static std::pair<std::string, std::string> parts(const std::string& message);  // what is said about a pasted text, in the lines before or behind it, and the text
    static std::string story(const Json& answer);  // that it tells, without what it says to the person around it; or that it has written into a note and not told. Empty if it only says what it did
    static std::string headings(const std::string& text);
    std::string named(const std::string& text) const;  // the heading of it that the message speaks of, if it is only one
    static std::string section(const std::string& text, const std::string& from, const std::string& to);  // from one heading to the end of what stands under the other; to "": the same one
private:
    struct Text { std::string name, text, left; bool his, whole = true; };
    static void begins(Text& t, const std::string& text = "");  // what the person says to the model in front of it is left out: any request, if `text` begins behind it, else only one that asks what the model thinks
    std::vector<Text> latest() const, near() const;  // what an order without a name can mean, the latest first; near: only the part that is asked for
    static Text answer(const Json& m);
    std::string words_, order_; Json before_ = Json::array(); std::vector<File> files_; size_t now_ = 0;
};

}  // namespace mk
