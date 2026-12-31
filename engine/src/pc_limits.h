// How much of this PC the program may use, as the person chooses it on the page. It is kept in settings.txt (places.h) as ram= (GB, of the whole
// program) and threads=; without such a line the program takes what is recommended. The number of threads changes at once. For another amount
// of memory the program starts again (update.h), and nothing is lost if it cannot: the new values stand there as new-ram= and so on until the next
// start, which makes tried-ram= of them before the model is opened, and ram= once the chat answers. A start that finds tried-ram= knows that the
// one before did not come so far, drops it and goes on with the values from before. What was given on the command line holds, and is not changed here.
// spare=on, off without it: the system may keep the model's file in memory that nobody uses. That is not counted in ram=, and changed as that is.
// The graphics card is off unless gpu= is there: `on`, or how many GB of its memory. Each start with it goes the same way over tried-gpu=, as a
// driver can end the program: the next one is without. gpu-before=: tokens per second without it, until the first answers with it have been
// compared; gpu-read=: the same number and four of tokens read per second, for texts of 256, 512, 1024, 2048 and more, until so much has been read
// with the card that both can be compared; gpu-good=: it was compared and is not slower, as it was used then (kWay). Without either the program
// first runs without the card, until the speed there is known. gpu-why=: what the next start tells the person.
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
bool card_given();                                              // --gpu is on the command line
void without_card(const std::string& why);                      // the model could not be opened with the graphics card, and is now without; what gpu.h said
void opened(Model& m, const std::function<void(int)>& threads);  // threads: has the model use so many from now on
void works();                                                    // the chat answers
// Of this moment: {ram, threads: {now, least, most, usual, given: true if by the command line}, free: GB that this program could have,
// spare: {on, file: GB of the model's file, system: its name, given}, gpu: {on, ready: there is a card that can be used, name, memory, free, now, least, most, usual, used: GB of the model there, compared: it is known
// how fast it is without, offer: so it is, and nobody has switched it on, why: there is none, given}, fixed: true if nothing can be changed here}, step: waiting (starts again after the answer)
// or later (at the next start), why: what went wrong. look: asks the system for the card anew, which takes a moment.
Json state(bool look = false);
void change(const Json& wish);  // {ram: GB, threads: N, spare: true or false, gpu: false, true or GB}, only what is to change; null: as recommended. An error says what is wrong with it
void answered(int tokens, double seconds);        // so fast was an answer written: if the card makes it slower, it is left
void has_read(int tokens, double seconds);        // the same for a text that was read
std::string card_failed(const std::string& why);  // while it computed: goes on without it after a new start. Returns what to say to the person, nothing if that start comes by itself

}  // namespace mk::limits
