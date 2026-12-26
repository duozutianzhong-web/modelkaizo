// Searching the web for the model: asks a search service, and keeps of what comes back only the passages that bear on the question,
// because every token has to be read by the model. No web site is contacted from this computer, only the search service.
#pragma once
#include <functional>
#include <string>
#include <vector>

#include "tokenizer.h"

namespace mk {

struct WebSource { std::string url, title, date; std::vector<std::string> excerpts; int number = 0; };

class WebSearch {
public:
    // The service is reached by the Model Context Protocol. An empty url turns searching off. The key may be empty.
    static constexpr const char* kService = "https://mcp.parallel.ai/mcp";
    explicit WebSearch(std::string url = kService, std::string key = "") : url_(std::move(url)), key_(std::move(key)) {}
    bool on() const { return !url_.empty(); }
    using Cancel = std::function<bool()>;
    // Best results first. Both throw with a message for the user.
    std::vector<WebSource> search(const std::string& goal, const std::vector<std::string>& queries, const Cancel& cancel) const;
    std::vector<WebSource> open(const std::string& url, const std::string& goal, const Cancel& cancel) const;

    // Turns the service's answer into results; for tests.
    static std::vector<WebSource> parse(const std::string& answer);

private:
    std::vector<WebSource> call(const std::string& body, const Cancel& cancel) const;
    std::string url_, key_;
};

// The passages that say most about `question`, at most about `most` tokens of them, under the number, title and date of their source.
// Sources of which nothing is kept are removed; the others are numbered from `first` on.
std::string condense(const Tokenizer& tok, std::vector<WebSource>& sources, const std::string& question, int most, int first);

}  // namespace mk
