// What an Obsidian vault has beside its notes, as text to be read: canvases (JSON Canvas 1.0), bases (the notes that a view selects) and the
// bookmarks. None of it is ever written. Broken and huge files give a sentence that says so. What is not understood of a base is named: there
// is no list then, as one that is only nearly right would be taken for right.
#pragma once
#include <filesystem>
#include <string>

#include "vault_links.h"

namespace mk {

enum class Vault_kind { NONE, NOTE, CANVAS, BASE };
Vault_kind vault_kind(const std::string& path);  // by the end of its name

std::string canvas_text(const std::string& json);  // groups with their cards, then the arrows
std::string base_names(const std::string& yaml);   // of its views: what the index knows of a base
// The view whose name stands in `about`, else the first. root: of the vault, canonical. read: for the notes, one after the other.
std::string base_text(const std::string& yaml, const std::string& path, const std::string& about, const std::filesystem::path& root, const Read_note& read, double seconds = 5);
std::string bookmarks_text(const std::string& json);
std::string bookmarks_of(const std::filesystem::path& vault);  // the only file of .obsidian that is opened here. Throws if it cannot be

}  // namespace mk
