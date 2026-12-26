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
// Writes the experts of one layer that repack() would take from these files, its own and that with the smaller `down`, as one file, in the order
// of their numbers. repack() makes the same model of it.
void merge(const std::string& model, const std::vector<std::string>& files, const std::string& to, double limit = 1);

}  // namespace mk
