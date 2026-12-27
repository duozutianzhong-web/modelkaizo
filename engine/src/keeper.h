// What stays of a conversation in the notes. Every one gets a note of its own, written by the program as soon as an answer is there: what was
// asked, and, once the conversation has rested, what the model says of it in lines of a fixed form, in the state that the conversation has
// already. What it says is only taken if the program finds nothing against it here. Facts about the person go into lasting notes by subject,
// days and tasks into the daily note, and vault.h lets such changes add to what the person wrote, never take away.
#pragma once
#include <string>
#include <vector>

#include "json.h"

namespace mk {
class Notes; class Vault_edit;

struct Proposal { std::string note, heading, text, date; };  // note: a title, or "today". heading: of a fact what it is about: 好きな飲み物. date: 2026-12-30, or empty
struct Talk {  // what a conversation was about
    std::string topic; std::vector<std::string> points, decided, open; std::vector<Proposal> days, facts;
    Json json() const; static Talk of(const Json& j);
    void add(const Talk& before);  // what it does not say itself: of a conversation whose beginning the model has forgotten
};
constexpr const char* kTalks = "会話";  // the folders in the one for new notes: of conversations, and of what is known about the person
constexpr const char* kPerson = "本人";

// What the model is asked. day: today in words. known: the lasting notes that may be about the same, with what they have already, "本人: 好きな飲み物, 住まい".
std::string talk_request(const std::string& day, const std::vector<std::string>& known);
Talk talk_in(const std::string& reply);  // what does not have the form is left out
// Without all that must not be written: see may_be_kept(); and without what most words of stand nowhere in the conversation, or of a fact in what the person said. today: 2026-12-27.
void check(Talk& t, const std::string& conversation, const std::string& said, const std::string& today);
// "来月8日" is wrong in a month: the program puts the date behind it, counted from the day `today` (since 1970). Not where it stands in `older`, which may have been said on
// another day. on: gets the date of the last one that is a single day.
std::string dated(const std::string& text, int today, const std::string& older = "", std::string* on = nullptr);
void date_all(Talk& t, int today, const std::string& older);  // a plan gets its day by that, too, whatever the model has counted
bool same_task(const std::string& now, const std::string& known);  // both of one day: whether all that `now` tells stands in `known`, in other words or not
// The note of a conversation: `asked` by the person, one after the other. Of what has a secret in it nothing is there, not even that it was left out.
std::string talk_note(const Talk& t, const std::vector<std::string>& asked, const std::string& begun, const std::string& today);
std::string talk_title(const std::string& title, const std::string& day);  // the name of its file
bool not_to_be_kept(const std::string& message);  // the person does not want this conversation in the notes

// The passwords, keys and numbers of cards or accounts in a text, and whether a text has any or speaks of one.
std::vector<std::string> secrets_in(const std::string& text);
bool has_secret(const std::string& text);
// Whether nothing speaks against it: no secret, now or in the conversation, and no number or address that nobody has written there. today: 2026-12-27.
bool may_be_kept(const Proposal& k, const std::string& conversation, const std::string& today);

// Writes facts, days and tasks into the notes unless they stand there already; an outdated one in a note that is the program's own is struck
// through. from: the file of the conversation's note. Returns what was changed, as Change::json(). One that fails is left out.
// What could not be written stands in the result as {"state": "failed"}, and in `done` below.
Json keep(const Talk& t, Notes& notes, Vault_edit& vault, const std::string& chat, const std::string& from, const std::string& today);
// Writes the note of a conversation, or brings it up to date. note: {id, file} of it as this left it the last time, or empty. In one that the person has written in
// nothing is taken away, and one that is gone stays gone. Adds to `done` what was changed.
void write_talk(Json& note, const std::string& title, const std::string& text, Notes& notes, Vault_edit& vault, const std::string& chat, Json& done);
std::vector<std::string> known_facts(const std::string& about, Notes& notes, Vault_edit& vault);  // for talk_request()

}  // namespace mk
