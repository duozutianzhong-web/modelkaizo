// What is worth keeping of a conversation, written into the notes by the program itself after it has rested. The model proposes in lines of
// a fixed form, in the state that the conversation has already; what it says is only taken if the program finds nothing against it here,
// and vault.h lets such changes add, never take away.
#pragma once
#include <string>
#include <vector>

#include "json.h"

namespace mk {
class Notes; class Vault_edit;

struct Proposal { std::string note, heading, text, date; bool task = false; };  // note: a title, or "today". date: 2026-12-30, or empty. task: something to be done or a day not to be missed
constexpr size_t kMostKept = 3;

// What the model is asked. day: today in words, notes: titles of those that may be about the same, before: what was kept earlier.
std::string keep_request(const std::string& day, const std::vector<std::string>& notes, const std::vector<std::string>& before);
std::vector<Proposal> kept_in(const std::string& reply);  // at most kMostKept; what does not have the form is left out
// The passwords, keys and numbers of cards or accounts in a text, and whether a text has any or speaks of one.
std::vector<std::string> secrets_in(const std::string& text);
bool has_secret(const std::string& text);
// Whether nothing speaks against it: no secret, now or in the conversation, and no number or address that nobody has written there. today: 2026-12-27.
bool may_be_kept(const Proposal& k, const std::string& conversation, const std::string& today);
// Writes it into the notes unless it stands there already; returns what was changed, as Change::json(). One that fails is left out.
Json keep(const std::vector<Proposal>& l, Notes& notes, Vault_edit& vault, const std::string& chat);

}  // namespace mk
