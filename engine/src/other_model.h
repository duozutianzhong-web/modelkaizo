// The standard model comes in two sizes. Whoever has one can change to the other on the page: it is fetched beside the first while the chat goes
// on, also over new starts, then the program starts itself again with it (update.h). The first one is deleted once the new one has completed an
// answer; until then the program goes back to it by itself if the new one does not start, or ends the program under its first answer twice.
// What is kept of that in the settings, as names of models in the folder of the one in use:
//   model-load=   is being fetched         model-next=   to be tried by the next start      model-tried=   is being tried
//   model-self=   whether it has begun by itself (1) or somebody has decided on the page (0): either way it does not do so again
//   model-old=    goes when the new one has answered      model-asked=   answers of the new one that were begun      model-drop=   is being deleted
//   model-doubt=   has failed: what is there of it is checked before it is tried again, and loaded anew if it is broken
#pragma once
#include <optional>
#include <string>

#include "json.h"

namespace mk { struct Source; }
namespace mk::other_model {

extern bool kBySelf;  // whether who has the small one gets the other one without asking for it: at a start, if there is room, and only once. Stopped or failed, it is left to the page. Only the program for tests changes it
const Source& for_new(const std::string& folder);  // the one that a new installation gets
std::string to_open(const std::string& model);     // instead of the one in the settings
void opened(const std::string& model);
void works();             // the page answers
void asked();             // an answer begins
void ended(bool whole);   // it is over
// {now, sizes, step, done, left, self, have, missing, reads, pace, why, old}; nothing if the model in use is neither of the two. now: 0 the small one, 1 the one with 8 bits.
// step: offered, loading, checking, waiting (starts again after the answer) or later (from the next start on). left: seconds. self: nobody has asked for it. have: bytes that are here
// already; missing: those that the disk lacks. old: the one before is still there and goes after the first answer. stays: what would go does not, as it lies outside our folder and is not loaded by us
std::optional<Json> state();
// reads: bytes that the disk gives in a second, pace: tokens in a second to expect of each of the two; all once measured, while the small one is in use.
void measure();                 // takes half a second; not while an answer is being written
double pace(bool large, double reads);  // tokens in a second to expect of either with 5 GB of RAM, if the disk gives so many bytes in a second
void change(const Json& wish);  // {load: true or false}: what has arrived when it is stopped stays, and the next time goes on from there. {drop: true}: it goes

}  // namespace mk::other_model
