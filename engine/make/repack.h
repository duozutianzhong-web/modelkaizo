// Puts finished matrices (see groups.h) into a model file.
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace mk {

struct Repacked { std::vector<std::string> replaced; size_t tables = 0; uint64_t was = 0, is = 0, mark = 0; };  // one line each; tables in the new file; bytes; pack_mark() of the new file
// Writes a new model file: `from` with the matrices in `files` instead of its own and everything else unchanged. The order of the files
// makes no difference to it. Of a layer's gates, ups or downs all experts have to be there, in one kind and with one table, or none.
// Throws, before anything is written, if a record does not fit or is damaged. The new file is read back before it gets its name.
Repacked repack(const std::string& from, const std::vector<std::string>& files, const std::string& to, const std::function<void(const char* what, double share)>& progress = {});

}  // namespace mk
