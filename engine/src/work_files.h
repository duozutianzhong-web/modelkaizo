// The files that a conversation has in the small PC (workshop.h), and how far its agent is. Both lie sealed in the folder of the conversation, under
// its key, and are deleted with it. Every call opens what lies there, so that the page and the answer that is being written may both use them.
#pragma once
#include <string>
#include <vector>

#include "sealed.h"
#include "workshop.h"

namespace mk {

class WorkFiles {
public:
    WorkFiles(std::string folder, const Vault& vault);  // of a conversation. Creates nothing
    struct Entry { std::string path; uint64_t bytes = 0; };
    std::vector<Entry> list() const;           // in the order of their names; empty if there are none
    std::vector<Workshop::File> all() const;   // as Workshop::Job wants them
    std::string read(const std::string& path) const;  // throws "no such file"
    // Both at one stroke, or not at all. Throws, for people, if a path is none (see proper()) or it would be more than the PC takes: 16 MB a file, 64 MB in all, 2,000 files.
    // And "no such conversation" if it was deleted meanwhile: nothing of it comes back.
    void change(const std::vector<Workshop::File>& made, const std::vector<std::string>& gone = {}) const;
    // What a run has left behind, as much of it as can be kept: a program may give its files names that Windows cannot have, or fill the room. Returns the paths of the rest.
    std::vector<std::string> keep(const Workshop::Outcome& r) const;
    static std::string proper(const std::string& path);  // as it is kept: "./a//b" is "a/b", "/work/a" is "a". Throws, for people, for "..", an empty one, one of more than 200 bytes, signs that nobody sees, and names that Windows cannot have

    // What the agent of this conversation has to know to go on: written after each of its rounds, a text of its own making. Empty: there is none.
    std::string agent() const;
    void keep_agent(const std::string& state) const;  // complete or not at all; empty: removes it

private:
    std::string folder_; Vault vault_;
    std::vector<Workshop::File> open() const; void put(const std::vector<Workshop::File>& made, const std::vector<std::string>& gone, std::vector<std::string>* left) const;  // left: null, or takes what cannot be kept
};

}  // namespace mk
