// From an address on the model hub (huggingface.co) to a model that is ready to open. Nothing here prints or asks.
#pragma once
#include <cstdint>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

namespace mk {

struct Stopped : std::runtime_error { using std::runtime_error::runtime_error; };  // meant for the user: what() says all there is to say

struct Remote { std::string path; uint64_t size; std::string sha256; };  // sha256 empty: the hub does not say
struct Source {
    std::string repo, commit, licence; std::vector<Remote> files; uint64_t packed;  // packed: size after conversion, estimated from above
    uint64_t bytes() const { uint64_t n = 0; for (auto& f : files) n += f.size; return n; }
    std::string name() const;
};
extern const Source kQwen4;
std::vector<Source> look_up(std::string address);  // what a page or one file of it offers, smallest first; never empty

struct Progress { enum Step { Loading, Waiting, Checking, Broken, Converting } step; uint64_t done, all; double rate; };  // Waiting: for the connection; Broken: a file was damaged and is loaded again
using Tell = std::function<void(const Progress&)>;  // called about twice a second; may throw, which stops the work and leaves what can be continued

uint64_t loaded_before(const Source& s, const std::string& folder);  // bytes an earlier attempt has left
uint64_t space_needed(const Source& s, const std::string& folder);   // free space it takes from here to the converted model
std::vector<std::string> download(const Source& s, const std::string& folder, const Tell& tell);  // returns the files, all of them checked
// Returns the model, which is written next to the files. ours: those that are not needed any more are removed.
std::string convert(const std::vector<std::string>& files, bool ours, const Tell& tell);

std::vector<std::string> pieces(const std::string& path);   // all files of the same model: x-00001-of-00003.gguf and so on
std::string packed_name(const std::string& path);           // of the model made from it
std::string default_folder();                               // for models: next to the program, or in the user's own folders where that does not do
bool takes_large_files(const std::string& folder);          // more than 4GB, which FAT32 does not
uint64_t size_of(const std::string& path);                  // 0 if there is no such file

}  // namespace mk
