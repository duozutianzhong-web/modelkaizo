// The models of this PC, for the page: what is there, deleting it, loading it (again). Only for the person whose PC it is, never through a relay.
//
// GET /api/models: {folder, free: bytes, list: [{id, name, size, there, part, used, ours, where, missing}], job: {id, step, done, left, why}, why}
//   id      small, large (the standard model with 2 and with 8 bits), eyes (the file for pictures), own (a model of the person's own, only if in use)
//   size    bytes that it takes when it is whole; to be loaded for small, large and eyes
//   there   bytes of it on the disk; 0: not there.   part: bytes of an unfinished download of it
//   used    the program runs with it.   ours: it lies in our folder; if false nothing of it is ever deleted, it is only no longer used; where: its path
//   whole   it can be used as it is: `there` can be other bytes than `size`, being converted
//   can     what can be asked for now: use, delete, part (delete only what is unfinished), forget (delete: something outside our folder stays, unused), load, again (load though it is there)
//   missing bytes that the disk lacks to load it, beside what is there; absent if there is room
//   job     what is being loaded: step loading, checking, waiting (starts again after the answer) or later (from the next start on), done 0 to 1, left: seconds
//   why     why the last thing did not work
// POST /api/models, answered with the same: {delete: id}, {delete: id, part: true} only what is unfinished, {load: id} also if it is there (it is
//   loaded beside it then, and takes its place once it is checked), {stop: true} of the loading; what has come stays.
//   {use: id} starts again with it and deletes nothing. A model that is loaded while another one is in use only lies there; without one it is used at once
// Deleting what is in use ends the answer that is being written, keeps what there is of it, and starts the program again: with the other one of
// small and large if that is whole, else without a model.
// GET /api/status then has none: true. Conversations, notes and settings are all there, but questions, files and early reading are refused (400).
// GET /api/status has job, too, as above, so that nobody has to ask for the list to see how far it is.
#pragma once
#include <functional>
#include <optional>
#include <string>

#include "json.h"

namespace mk { struct Source; }
namespace mk::models_here {

// model: empty if the program runs without one; leave: ends what is being written, and lets nothing new begin.
void opened(const std::string& model, const std::string& chats, const std::function<void()>& leave);
void works();  // the page answers
// Before we load that model there: if nothing of it is there yet, it is ours from now on, until it is deleted (gone).
void loading(const Source& s, const std::string& folder);
void gone(const std::string& file);
bool ours(const std::string& file);  // it lies in our folder or was loaded so: only then it may be deleted
std::optional<Json> job();
Json state();
void change(const Json& wish);
// At the start, before anything is open: deletes and exchanges what was wished for. False: there is to be no model, and the page offers them.
bool settle();

}  // namespace mk::models_here
