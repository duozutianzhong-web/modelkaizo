// An overview of the notes of a theme, a folder or a tag: a note with a link to each, "旅行の目次". The program writes only between two marks in it,
// which Obsidian does not show, and renews what stands there when notes come, go or get another name. Whatever the person writes there stays,
// also behind a link; around the marks nothing is changed.
#pragma once
#include <string>
#include <utility>
#include <vector>

#include "json.h"

namespace mk {
class Notes; class Vault_edit; struct Change;

inline const std::string kMapName = "の目次";  // what the title of each overview ends with, wherever it lies: so they are found
struct Mapped { std::string path, link, group; bool sure = true; };  // link: as Vault_edit::link_to() writes it. group: the folder it is shown under, "": none. sure: false if nobody can tell now whether it belongs here; it stays if it is there

std::string theme_of(const std::string& text);  // of the overview in a note: a folder, or a tag with # before it; "" if there is none, or its marks are not whole
// The text of a note with its overview renewed, or with one at the end. The same notes give the same text again. Throws if the marks are not whole.
std::string with_map(const std::string& was, const std::string& theme, const std::vector<Mapped>& notes);
// Whether nothing but an overview is different, and nothing that the person wrote is missing in it.
bool only_map(const std::string& was, const std::string& now);

// Plans to make or renew the overview of a theme, as those of Vault_edit do; its id is empty if there is nothing to change. Conversations that were
// kept as notes are left out if the theme is not their folder; other overviews and templates always.
Change plan_map(Notes& notes, Vault_edit& vault, const std::string& theme);
// Renews every overview there is. Returns what was changed, as Change::json().
Json keep_maps(Notes& notes, Vault_edit& vault, const std::string& chat = "");

}  // namespace mk
