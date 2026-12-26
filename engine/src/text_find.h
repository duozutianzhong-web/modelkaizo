// Finds words in a text the way people type them: upper and lower case, full and half width, hiragana and katakana are the same.
#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace mk {

// The text with those differences removed and white space as blanks. from: where in `s` each of its bytes comes from.
std::string folded(std::string_view s, std::vector<uint32_t>* from = nullptr);

std::vector<std::string> folded_words(std::string_view s);

struct Excerpt { std::string before, hit, after; };  // hit is empty if none of the words is there
Excerpt excerpt(const std::string& text, const std::vector<std::string>& words);

}  // namespace mk
