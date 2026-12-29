// Takes one file out of an archive, .zip or .tar.gz, in memory.
#pragma once
#include <string>

namespace mk {
std::string unpack(const std::string& archive, const std::string& name);  // name: with its folders. Throws if it is not there or damaged
std::string expand(const std::string& gz);  // a .gz, all of it
}  // namespace mk
