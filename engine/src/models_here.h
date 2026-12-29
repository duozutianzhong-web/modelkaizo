// The models of this PC, for the page: what is there, what else can be had, deleting it, loading it (again). Only for the person whose PC it is, never through a relay.
//
// GET /api/models: {folder: that new ones are loaded into, usual: which it is without a choice, free: bytes there, drives: the others of this PC (only Windows): [{name, at: a folder to offer there, free}], list: [{id, name, size, there, part, used, ours, whole, can, missing, where, + what is known of it}], shelf: [...], files, job: {id, step, done, got, left, why}, why}
//   id      small, large (the standard model with 2 and with 8 bits), eyes (the file with which these two see pictures), own (the model in use, if it lies outside our folder),
//           or the name of any other model in our folder, several side by side. The page takes an id as it is and makes none up. One model is in use at a time
//   size    bytes that it takes when it is whole; to be loaded for what comes from the hub, with its file for pictures
//   there   bytes of it on the disk; 0: not there.   part: bytes of an unfinished download of it
//   used    the program runs with it.   ours: it lies in our folder; if false nothing of it is ever deleted, it is only no longer used; where: its path
//   whole   it can be used as it is: `there` can be other bytes than `size`, being converted
//   apart   the other standard model lies in another folder than the one in use, so that /api/model has no part in it
//   can     what can be asked for now: use, delete, part (delete only what is unfinished), forget (delete: something outside our folder stays, unused), load, again (load though it is there)
//   missing bytes that the disk lacks to load it, beside what is there; absent if there is room
//   files   names of model files in our folder that are not made ready yet, for {own: name}
//   job     what is being loaded, one at a time: step loading, checking, converting, waiting (starts again after the answer) or later (from the next start on), done 0 to 1, got: bytes, left: seconds
//   why     why the last thing did not work
// What is known of a model stands in list, shelf, and the files of a look alike; what is not known is absent:
//   title   for people: "Gemma 4 E4B"; else show name.   maker: who made it.   what: one line in Japanese.   licence: as the hub names it.   page: the address of its page, for a link
//   family  what the engine calls its kind: gemma4.   bits: 2 to 16, about.   sees: true if it sees pictures here.   thinks: never, can or always
//   needs   {ram: bytes that it wants in RAM to be fast, disk: bytes on the disk when it is ready}
//   fits    yes, slow (it runs, but reads the SSD for every token) or no.   why: a sentence for slow and no, to be shown before anything is loaded
//   pace    tokens per second to expect on this PC, a rough number (show "約"); absent as long as nothing is measured
//   note    a warning to show with it: an uncensored variant, for example
// shelf: models that we have run and recommend, best for this PC first (best: true on one at most). Each has id, name, size, there, part, can, missing as in list; load it with {load: id}. One that is there
//   stands in both. The list can be short: only what was tried is on it.
//
// POST /api/models, answered with the same as GET: {delete: id}, {delete: id, part: true} only what is unfinished, {load: id} also if it is there (it is
//   loaded beside it then, and takes its place once it is checked), {stop: true} of the loading; what has come stays, and {load: id} goes on from there.
//   {folder: path} is where new ones go from now on, "" the usual one; what lies in the one until now stays and can be used
//   {use: id} starts again with it and deletes nothing. A model that is loaded while another one is in use only lies there; without one it is used at once
//   {get: {repo, commit, path}} loads one file of a look, exactly that one. It is in list from then on, with an id of its own.   {own: path}: a file of the person's own
//
// POST /api/models/find {words, eyes: true only those that see}: searches the model hub (huggingface.co) for GGUF models -> {list: [{repo, title, maker, licence, family, note, params: how many weights, loads: downloads
//   of the last month, likes, changed: "2026-11-30", locked: the hub wants a login, knows: whether the engine can compute it, why: if not, page}], why}. The most loaded first, at most 30. knows is absent if the hub does not say it.
//   Nothing but the words goes out, and this is to stand beside the field: 「入力した言葉だけをHugging Face(huggingface.co)に送って探します。」 Asked only when the person presses the button or Enter, not at every letter.
// POST /api/models/look {repo: "maker/name" or a pasted address}: what one page offers -> {repo, commit, page, title, maker, licence, family, knows, why, thinks, files: [{path, name, size, bits, sees, needs, fits, why, pace, missing,
//   there: true if it is here already, id: then}], best: path of the one that suits this PC, why}. Smallest first. With knows false no file can be loaded.
// Both take seconds and can fail: then the answer has only why, a sentence to show (no connection; the hub asks to wait; no such page). All texts of the hub are strangers' texts: only ever as text on the page, never as HTML.
//
// Deleting what is in use ends the answer that is being written, keeps what there is of it, and starts the program again: with the other one of
// small and large if that is whole, else without a model.
// GET /api/status then has none: true. Conversations, notes and settings are all there, but questions, files and early reading are refused (400).
// pace is absent with a graphics card in use, too: it is reckoned for the processor.
// GET /api/status has title, the one of the model in use beside `model`, for everybody who may ask; absent if there is only that name.
// GET /api/status has job, too, as above, so that nobody has to ask for the list to see how far it is.
#pragma once
#include <functional>
#include <optional>
#include <string>

#include "json.h"

namespace mk { struct Source; }
namespace mk::models_here {

// model: empty if the program runs without one; leave: ends what is being written, and lets nothing new begin.
void opened(const std::string& model, const std::string& chats, const std::function<void()>& leave, const std::function<bool()>& idle);  // idle: nothing is being written, and one may measure
void works();  // the page answers
void failed();  // this start did not come so far
// Before we load that model there: if nothing of it is there yet, it is ours from now on, until it is deleted (gone).
void loading(const Source& s, const std::string& folder);
void gone(const std::string& file);
bool ours(const std::string& file);  // it lies in our folder or was loaded so: only then it may be deleted
std::string title();  // of the model in use, for people; empty: its own name is all there is
std::optional<Json> job();
Json state();
void change(const Json& wish);
Json find(const Json& wish);  // of the hub; both without a lock, as they take seconds
Json look(const Json& wish);
// At the start, before anything is open: deletes and exchanges what was wished for. False: there is to be no model, and the page offers them.
bool settle();
std::string sight(const std::string& model);  // the file with which that one sees pictures, beside it or in another of our folders; or nothing

}  // namespace mk::models_here
