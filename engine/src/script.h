// In which script a token is written. Strongly compressed models know the right word but waver between languages: in the middle of
// a Japanese sentence an English or Chinese word for the same thing gets a share of the probability, and is drawn now and then.
#pragma once
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace mk {

class Tokenizer;

enum class Script { NONE, LATIN, JAPANESE, OTHER };  // NONE: digits, punctuation, spaces, parts of characters
Script script_of(std::string_view token);
Script script_of_question(std::string_view text);  // the one to stay in; NONE if that is not clear, or if another language or code is asked for
// Whether a text is Japanese, if only by its Chinese characters, and asks for nothing in another language: then signs that Japanese
// does not use are slips.
bool only_japanese(std::string_view text);
// Marks those of the k best candidates that leave the script `home` unless they are kSure times as likely as going on in it, all such
// candidates taken together. Names, code and translations are not affected: there the other script is nearly all that the model wants.
constexpr double kSure = 4, kSureProse = 20, kNeverProse = 1000;  // the text of a Japanese story has hardly any letters, and nothing Chinese
void strangers(const Tokenizer& tok, const std::vector<std::pair<float, int>>& top, int k, Script home, std::vector<char>& out, bool latin = true, const std::unordered_set<int>& own = {}, bool prose = false);  // latin: letters are strange too; own: tokens that never are; prose: a comma goes on in it, too

}  // namespace mk
