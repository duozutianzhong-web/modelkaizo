// Working together with Obsidian: its vault is a folder of Markdown files on this PC. Which folder that is, and new notes written into it.
// All of it belongs to the person whose PC this is; server.cpp lets nobody else come here, and nobody through a relay.
#pragma once
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

#include "json.h"
#include "sealed.h"

namespace mk {

class Notes {
public:
    struct Place { std::string name, path; };
    static std::vector<Place> vaults();  // by Obsidian's own list, the one that was open last first. Of the folders themselves nothing is read

    // home: the folder where the choice is kept, encrypted for `owner`.
    Notes(const std::string& home, const Secret& owner);
    Json settings() const;               // {vault: its name, path, folder: where new notes go}; the first two are empty as long as none is chosen
    // Throws with a message for the user if one of them cannot be used. No path: from now on none.
    void choose(const std::string& path, const std::string& folder);
    // Writes a new note and returns {file, url}. One that is there already is never touched: the new one gets a number.
    Json save(const std::string& title, const std::string& text) const;

    static std::string file_name(const std::string& title);    // what of a title can be a name on every system, without the .md
    static std::string folder_name(const std::string& typed);  // of a folder in the vault, with / between its parts; throws if it cannot be one
    static std::string link(const std::string& vault, const std::string& file);  // the address that opens it in Obsidian
    // `p` without any links in it. Throws if that is not in `root`.
    static std::filesystem::path inside(const std::filesystem::path& root, const std::filesystem::path& p);

private:
    std::string file_; Vault key_;
    mutable std::mutex m_; std::string path_, folder_ = "modelkaizo";
};

}  // namespace mk
