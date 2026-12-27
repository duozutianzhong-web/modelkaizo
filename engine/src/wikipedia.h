// The second way of searching, while the service refuses: the public pages of the Japanese and the English Wikipedia. No key, no account.
#pragma once
#include <string>
#include <vector>

#include "web_search.h"

namespace mk::wikipedia {
constexpr const char* kPlace = "https://{}.wikipedia.org/w/api.php";  // {}: ja or en
// One request has the text of the best pages: the short extracts that Wikipedia offers leave out lists of terms, and with them the persons of a story.
std::string search_address(const std::string& place, const std::string& words);
std::string page_address(const std::string& place, const std::string& url);  // of a page of Wikipedia; "" for any other
// The words that a title or a text there has: without those for what is asked of it. All of the words must be on a page to find it.
std::string fewer_words(const std::string& query);
std::vector<WebSource> parse(const std::string& answer);  // throws if it is no answer
std::string plain(const std::string& wikitext);           // as Markdown
}  // namespace mk::wikipedia
