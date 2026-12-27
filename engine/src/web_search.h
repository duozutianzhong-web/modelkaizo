// Searching the web for the model: asks a search service, and keeps of what comes back only the passages that bear on the question,
// because every token has to be read by the model. No web site is contacted from this computer, only the search service,
// and Wikipedia while that service refuses or cannot be reached.
#pragma once
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <vector>

#include "tokenizer.h"

namespace mk {

struct WebSource { std::string url, title, date; std::vector<std::string> excerpts; int number = 0; std::string place; };  // place: of one of the user's own notes, its path in the vault

class WebSearch {
public:
    // The service is reached by the Model Context Protocol. An empty url turns searching off. The key may be empty.
    static constexpr const char* kService = "https://mcp.parallel.ai/mcp";
    // `reserve`: the pages of Wikipedia (see wikipedia.h), asked while the service refuses or cannot be reached. Empty: nothing else is asked.
    explicit WebSearch(std::string url = kService, std::string key = "", std::string reserve = "") : url_(std::move(url)), key_(std::move(key)), reserve_(std::move(reserve)) {}
    bool on() const { return !url_.empty(); }
    int minutes() const;  // until the service may be asked again, 0: at once
    using Cancel = std::function<bool()>;
    // When the service asks for at most kPatience seconds, `wait` is to let them pass and the same is asked once more, unless it returns false.
    using Wait = std::function<bool(double seconds)>;
    static constexpr double kPatience = 65;
    // Best results first. Both throw with a message for the user.
    std::vector<WebSource> search(const std::string& goal, const std::vector<std::string>& queries, const Cancel& cancel, const Wait& wait = {}) const;
    // whole: all of the page, not the parts that the service finds fitting, between which names are lost. A page that is too long comes in parts.
    std::vector<WebSource> open(const std::string& url, const std::string& goal, const Cancel& cancel, const Wait& wait = {}, bool whole = false) const;

    // Turns the service's answer into results; for tests.
    static std::vector<WebSource> parse(const std::string& answer);
    // Seconds to wait by a Retry-After header, which holds a number or a date; a minute if it says nothing. `now`: seconds since 1970.
    static double retry_after(const std::string& header, int64_t now);

    std::vector<WebSource> from_reserve(const std::string& address, const Cancel& cancel) const;  // throws with what came instead of pages
private:
    std::vector<WebSource> call(const std::string& body, const Cancel& cancel, const Wait& wait, size_t most = 8000000) const;
    struct TooLong : std::runtime_error { using std::runtime_error::runtime_error; };
    struct Unavailable : std::runtime_error { using std::runtime_error::runtime_error; };
    std::string url_, key_, reserve_;
    struct Reserve { std::mutex one; double closed = 0; }; std::shared_ptr<Reserve> second_ = std::make_shared<Reserve>();  // one request at a time, as Wikipedia asks for
    std::shared_ptr<std::atomic<double>> closed_ = std::make_shared<std::atomic<double>>(0);  // the service has asked not to be asked before then
};

// The passages that say most about `question`, at most about `most` tokens of them, under the number, title and date of their source.
// Sources of which nothing is kept are removed; those without a number are numbered from `first` on. What `shown` says already is left out.
// Whether everything of a kind is wanted: a list, each of them, a summary of a page.
bool wants_all(const std::string& question);
std::string condense(const Tokenizer& tok, std::vector<WebSource>& sources, const std::string& question, int most, int first, const std::string& shown = "");

// What of a text counts when two are compared: no spaces, no punctuation, no capitals.
std::string letters(const std::string& s);
// Whether a text is only one word or name, like 大谷翔平 or iPhone17: no space or mark in it, one script apart from digits.
bool one_word(const std::string& s);
// Whether search words repeat what the user wrote, both as letters() gives them: all of it, or a piece as long as a sentence.
// Shorter pieces may be in both: they are what is searched for.
bool copied(const std::string& words, const std::string& written);
// Whether a text holds what must not leave this computer, whoever wrote it: an e-mail address, a house number with its street or
// place, or seven digits and more in a row as in a telephone number. Dates and years are none of these.
bool personal(const std::string& words);
// All of them in a text, and the text without them.
std::vector<std::string> personal_in(const std::string& text);
std::string without_personal(const std::string& text);
// Whether search words hold pieces of such things: four digits of a number in any order of its parts or backwards, the name of an
// e-mail address, or two parts of an address. Numbers that stand in `spared` too may be sent.
bool reveals(const std::string& words, const std::vector<std::string>& things, const std::string& spared = "");
std::vector<std::string> nouns(const std::string& s, size_t least = 2);  // what is written in kanji, katakana, letters and digits, `least` signs and more
// What a question of several nouns is about, if the first of them and all others but one are missing in the search words.
std::vector<std::string> left_out(const std::string& question, const std::string& words);

}  // namespace mk
