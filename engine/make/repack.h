// Puts finished matrices (see groups.h) into a model file.
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace mk {

struct Repacked { std::vector<std::string> replaced, chosen; size_t tables = 0; uint64_t was = 0, is = 0, mark = 0; };  // one line each, `chosen` for each layer with a choice and for all of them; tables in the new file; bytes; pack_mark() of the new file
// Writes a new model file: `from` with the matrices in `files` instead of its own and everything else unchanged. The order of the files
// makes no difference to it. Of a layer's gates, ups or downs all experts have to be there or none; they may differ in kind, but those of
// one kind have one table. Files called NAME.down3.groups hold a smaller `down` for the experts of another file, with their errors in
// NAME.down3.notes, a line for each: expert, error of gate and up, of the large down, of the small one, and of all three today. An expert
// gets the small one if its error with it is at most `limit` times today's.
// Throws, before anything is written, if a record does not fit or is damaged. The new file is read back before it gets its name.
Repacked repack(const std::string& from, const std::vector<std::string>& files, const std::string& to, const std::function<void(const char* what, double share)>& progress = {}, double limit = 1);
// Writes one file for a layer, in the order of the experts, of NAME.groups and, if there is one, NAME.down3.groups. Each expert gets the small `down` if its
// error with it is at most `limit` times today's, else what NAME.groups has if that is nearer than today, else today's matrices as they are in the model.
// The errors are in NAME.down3.notes, or without a small `down` in NAME.notes: expert, words, two ways, error of ours and of today.
// keep: a file with a line LAYER EXPERT for each that stays as today whatever the notes say. Returns a line about the choice.
// As in repack(), all experts of a layer whose part is of one kind have one table: that of ours and today's must be the same where the kinds are.
std::string merge(const std::string& model, const std::vector<std::string>& files, const std::string& to, double limit = 1, const std::string& keep = "");

}  // namespace mk
