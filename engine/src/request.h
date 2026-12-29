// What a question says outright about a search, read from its words without the model: that one is wanted, and for whom or what.
#pragma once
#include <string>
#include <vector>

namespace mk {

// "調べて", "look it up": the user orders a search, also when a story or another text is to come of it. Not for his own files and programs.
bool wants_search(const std::string& question);
// Whether what somebody is like is asked for, or his life: a model that has nothing before it makes that up.
bool about_someone(const std::string& question);
// Whom such a question names: 架空太郎 in "架空太郎は誰？". Empty if that is not clear. And whether a text speaks of him, written that way or nearly.
std::string someone(const std::string& question);
bool speaks_of(const std::string& text, const std::string& name);
// Whether a question names something else than the words of an earlier search: "大阪の人口は？" after 東京 人口, but not "もっと詳しく" or "この4人の物語".
bool asks_anew(const std::string& question, const std::string& words);
// Whether a text is made up, not looked for: a story, a poem, a role.
bool makes_up(std::string question);
// How a question belongs to the story that is talked about: on: there is one; writes: its answer is the text of the story; anew: what there is of it is to be written once more; blames: because something is wrong with it.
enum class Back { NO, ONE, FIRST }; Back goes_back(const std::string& question);  // it asks for the version before, or the first one, and for nothing else
struct StoryTalk { bool on = false, invents = false, writes = false, anew = false, blames = false, back = false, amends = false, manner = false, further = false, aside = false; };  // aside: it is about a list, a diary, the characters, or a note with one of `titles`; back: it asks for a version that was rejected; amends: the story is to stay, but for one thing, with manner for how its people speak; further: it goes on, and something laid down is changed on the way
StoryTalk story_talk(const std::vector<std::string>& before, const std::string& question, const std::vector<std::string>& titles = {});
bool names_story(const std::string& question);  // 「漁師と人魚の短い物語。」: the story that is wanted is only named, at the beginning of a conversation. Not where one that is there is spoken of
// The lines of speech in a story, 「...」 each. And the story with others in their places: `lines` has "number. 「...」" on a line for each; a line that is missing stays. If a number comes more than once, the last one that is new counts. Empty if there is none at all. Not all: as far as the lines that are whole reach.
constexpr bool kScenes = true;  // a story with people laid down is written scene by scene
constexpr bool kAnewByScenes = true;  // and so is one that is written anew; if not, it is planned first and written at once
constexpr bool kLinesAlone = false;  // where only their speech is blamed, only the lines of speech are written; if not, the story as a whole
std::vector<std::string> spoken(const std::string& story);
std::string to_respeak(const std::string& story);  // "number. (the end of the narration before it) 「...」" on a line for each
struct Respoken { std::string text; size_t last = 0, given = 0, changed = 0; bool whole = false, slipped = false; };  // last: the highest number, given: how many of them came, changed: how many are new, whole: the last number is there. slipped: a line stands in the place of another one, or that is not certain. renewed(): enough of it is new, and in its place
bool renewed(const Respoken& r);
Respoken respoken(const std::string& story, const std::string& lines, bool all = true);
bool lays_people(const std::string& s);  // says of two people or more how they speak
std::string teller_of(const std::string& s);  // the word that the narrator has for themselves where the user lays it down: わたし
std::string secrets_of(const std::string& s, size_t most);  // the lines that say who knows what and who does not
size_t comes_back(const std::string& s, size_t from);  // where a line behind `from` begins that begins like two before it, with 12 letters or more; npos: none
bool outlined(const std::string& s);  // it says what is to happen, one after the other
size_t remark(const std::string& s);  // where a last line begins that speaks about the story and not in it; npos: none
// Takes the lines of a plan or a sheet out of what is to be shown of a story. at_start: it begins with a new line; rest: what cannot be told yet, to be put before the next piece.
// again: the lines before a place where it was told to go on: what it begins with of them goes, too, and then they are forgotten.
std::string without_plan(const std::string& piece, bool at_start, const std::vector<std::string>& noted, bool all, std::string& rest, std::vector<std::string>* again = nullptr);
std::vector<std::string> last_lines(const std::string& s, size_t from);  // twelve at most
size_t end_mark(const std::string& s);  // where a last line begins that says only 「（了）」 or The End; npos: there is none
int letters_in(std::string_view s);       // without spaces and line breaks
int letters_wanted(const std::string& s);  // how long the user wants it, in letters; words count five; 0: not said
// Whether a text is another version of a story: a third of its lines are the same, or as many people speak in it.
bool same_story(const std::string& story, const std::string& text);
// Of what the user laid down about the people of a story, what each of them sounds like and where they stand: a line for each person, those named in `now` first, at most `most` bytes. Empty if nobody's speech was laid down.
std::string cast_of(const std::vector<std::string>& his, const std::string& now, size_t most);
// Whether somebody's settings are to be written down, and not only a story about him. And the line over the story that comes after them:
// "# 全員が出る場面", not "# 設定まとめ".
bool gathers(const std::string& question);
// Whether a turn in which stories are written asks for the text of one: "続きを書け", but not "その小説の作者は？" or "去年書いた小説は？".
bool asks_for_text(const std::string& question);
// Whether the time of day is needed: "いま何時？", "30分後に", "あとで18時に". Not for "30分間煮る".
bool asks_clock(const std::string& question);
// Whether words for a search ask how somebody speaks.
bool speaks(const std::string& words);
bool heads_story(const std::string& line);
// Whether a tale is asked for that is not called a story: "雪の村に届いた荷物の話を書いて", but not "昨日の会議の話を書いて" or "この話を英語で書いて".
bool tale(const std::string& question);
// Where a wish may stand: a short text as it is; of a long one the lines at its beginning and its end, as most of it was pasted.
std::vector<std::string> wishes_in(const std::string& text);
// The one page of the web whose address stands in a question. Empty if there are more, or if it is part of a program. Only to see that there
// is one: it is the user's text and is not sent.
std::string address(const std::string& question);

// The persons, works or things a question lists: A、B、CとD, "A, B and C", or one in a line. None if there are not two of them, or if it is
// not clear that each is meant for itself. These are the user's words: they must not leave this computer.
struct Listed { std::vector<std::string> names, works, fuller; };  // works: titles in the question, which may hold a name themselves, as 葬送のフリーレン does; fuller: another form of each name, or none: 平沢唯 of 唯
Listed listed(const std::string& question);
// The same from what the model wrote: `about`, the names it gave, and the lines it searches with, each found again in the texts of the conversation, the question first.
// サザンオールスターズ is サザン there. Fewer than two: what listed() finds.
Listed asked_about(const std::vector<std::string>& texts, const std::vector<std::string>& about, const std::vector<std::string>& lines);
// Lines a model has written for one search, each about another person without saying so as "name: words": 走れメロス メロス 口調 / 走れメロス ディオニス 性格.
// The name for each line, or "" where it is none; nothing at all if there are not two.
std::vector<std::string> names_in_lines(const std::vector<std::string>& lines);
bool may_list(const std::string& question);  // whether it could be about several, so that it is worth asking the model for their names

// The lines a model has written to search for them, given to the one each is about. Who has none gets the goal without the others. All of it
// is made of what the model wrote: a name it did not write is not put in.
struct Shares { std::vector<std::vector<std::string>> of; std::vector<bool> made; std::vector<std::string> rest; bool any = false; };  // of: for each name, maybe nothing; made: of the goal or a line about several; rest: lines about none of them
Shares share_out(const Listed& who, const std::string& goal, const std::vector<std::string>& lines);

// The lines of one page, each given to the one it is about: whoever it names, or the last one named before it. nobody: what has no clear owner; shown: what of it says at least whom it speaks of.
// works: titles that may hold a name. names: other forms of one stand behind a line break. found_for: whose search brought the page, asked only if the page names none of them.
struct Owned { std::vector<std::vector<std::string>> of; std::vector<std::string> nobody, shown; bool other = false; };  // of: for each name; other: a page about somebody not asked for
bool names_one(const std::string& text, const std::vector<std::string>& names, const std::vector<std::string>& works, size_t which);  // the title of a work does not count
Owned owned(const std::string& title, const std::vector<std::string>& excerpts, const std::vector<std::string>& names, const std::vector<std::string>& works, size_t found_for);

}  // namespace mk
