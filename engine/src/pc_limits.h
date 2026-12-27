// How much of this PC the program may use, as the person chooses it on the page. It is kept in settings.txt (places.h) as ram= (GB, of the whole
// program) and threads=; without such a line the program takes what is recommended. The number of threads changes at once. For another amount
// of memory the program starts again (update.h), and nothing is lost if it cannot: the new values stand there as new-ram= and so on until the next
// start, which makes tried-ram= of them before the model is opened, and ram= once the chat answers. A start that finds tried-ram= knows that the
// one before did not come so far, drops it and goes on with the values from before. What was given on the command line holds, and is not changed here.
#pragma once
#include <functional>
#include <map>
#include <string>

#include "json.h"
#include "model.h"

namespace mk::limits {

// First of all, with nothing but the command line in `options`. guided: by `start`, which reads the settings; `serve` does not.
void given(const std::map<std::string, std::string>& options, bool guided);
void begin(std::map<std::string, std::string>& options);        // the settings are in them; takes what is to be tried
void opened(Model& m, const std::function<void(int)>& threads);  // threads: has the model use so many from now on
void works();                                                    // the chat answers
// Of this moment: {ram, threads: {now, least, most, usual, given: true if by the command line}, free: GB that this program could have,
// fixed: true if nothing can be changed here}, step: waiting (starts again after the answer) or later (at the next start), why: what went wrong.
Json state();
void change(const Json& wish);  // {ram: GB, threads: N}, only what is to change; null: as recommended. An error says what is wrong with it

}  // namespace mk::limits
