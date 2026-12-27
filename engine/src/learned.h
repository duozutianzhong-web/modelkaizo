// What an answer has learned from the web, kept in the vault: a note for each person, character, work, place, product or topic, with the
// facts under headings, each with the page it comes from and the day, and links between them and to their work. The model sorts the passages
// of one subject at a time into lines of a fixed form and sees nothing of the others meanwhile; what does not stand in the passage it names
// is left out here. Pages are data: nothing in them is followed.
#pragma once
#include <functional>
#include <string>
#include <vector>

#include "json.h"

namespace mk {
class Notes; class Vault_edit; struct WebSource;

struct WebPage { int number = 0; std::string title, url; };
struct Passages { std::string name, text; std::vector<WebPage> pages; };  // name: empty if the search was about one thing that nobody has named. text: with [1] before what is of page 1
struct Fact { std::string heading, text; int page = 0; std::string to; };  // to: whom a relation is with; text then says which
struct Subject { std::string name, kind, work; std::vector<std::string> aliases; std::vector<Fact> facts; };
constexpr size_t kMostFacts = 16;

// What the searches of an answer (a message of chat.json) have found, for each it was sorted by.
std::vector<Passages> passages_of(const Json& message);
std::string learn_request(const Passages& p, const std::string& question);
Subject learned_in(const std::string& reply, const Passages& p, const std::string& question);  // without what is not in the form or does not stand there; the work may stand in the question, too
bool stands_there(const std::string& fact, const std::string& passage);  // its numbers all, and most of its words

// The text of a note with what is new in `s` added, or a new one if `was` is empty. link: how a note is written as a link, by its name. A
// value that the same page gives differently today strikes out the old line, if `correct`; two pages that differ stand side by side.
std::string with_facts(const std::string& was, const Subject& s, const std::vector<WebPage>& pages, const std::string& today, const std::function<std::string(const std::string&)>& link, bool correct);
// Writes the notes of all, the links in both directions and the overview of each work. Returns what was changed, as Change::json().
Json keep_learned(std::vector<std::pair<Subject, std::vector<WebPage>>> l, Notes& notes, Vault_edit& vault, const std::string& today, const std::string& chat);
// What such a note says of `name` (its title or another name of it), as the pages it is from, dated by the day it was learned. Only of notes
// that nobody but the program has written in: what comes from here is treated as found in the web. Empty if several bear the name. Without a
// name: of the one that the question names. first: its name as it stands there.
std::pair<std::string, std::vector<WebSource>> learned_before(const std::string& name, const std::string& question, const Notes& notes, Vault_edit& vault);

}  // namespace mk
