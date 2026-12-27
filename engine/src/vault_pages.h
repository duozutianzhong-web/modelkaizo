// What Obsidian keeps beside plain Markdown, written for the model (vault.h changes the files): canvases (.canvas, JSON Canvas 1.0) and bases
// (.base, YAML) from short lines, as a small model gets neither ids and places nor nested YAML right; and Markdown as Obsidian reads it.
// Nothing here opens a file. All throw std::runtime_error with a short English sentence for the model.
#pragma once
#include <functional>
#include <string>
#include <vector>

namespace mk {

bool of_canvas(const std::string& path);
bool of_base(const std::string& path);
inline bool of_page(const std::string& path) { return of_canvas(path) || of_base(path); }

// The path of a file by its title, its path or a link's inside; "" if there is none.
using Find = std::function<std::string(const std::string&)>;

// Lines, each a card, an arrow or the beginning of a group, or JSON Canvas, which is checked and completed:
//   # Group          - text        - [[note]]       - https://...      A -> B: words on the arrow      (indented: goes on with the card above)
// A card is named by its first line, a note by its title; what an arrow names and nobody made becomes a card. was: the canvas as it is, or "":
// everything in it stays where it is, and the new things come below it, or into the group that has this name already.
std::string canvas_with(const std::string& was, const std::string& text, const Find& find);
std::string canvas_replace(const std::string& was, const std::string& old_text, const std::string& new_text);  // in the one card, arrow or group that has it; one with nothing left goes, with its arrows
bool canvas_only_adds(const std::string& was, const std::string& now);  // a group may have grown
std::string canvas_lines(const std::string& json);  // back as such lines, to be read
bool canvas_is_right(const std::string& json);

// Lines "name: value": folder, tag, where, columns, sort, group, image, limit, formula, name, view; each view begins a new one after the first.
// Or YAML with the keys that a base has, which is checked. was: the views are added to it.
std::string base_with(const std::string& was, const std::string& text);
void check_base(const std::string& yaml);

// Addresses that Obsidian would load by itself, as soon as the page is shown. In `text` those that `words` does not name become plain text.
// Whether a text can only be meant for one of them.
bool is_canvas(const std::string& text);
bool is_base(const std::string& text);
std::string page_without_web(const std::string& path, const std::string& text, const std::string& words);
size_t page_fetches(const std::string& path, const std::string& page);

// Markdown as Obsidian shows it: \( \) and \[ \] become $ and $$, a callout keeps all of its lines, a footnote that says nothing goes and one
// whose name `there`, the note it is added to, has already gets another, words with brackets in a mermaid drawing get quotes, a code block that is open is closed.
std::string mended(const std::string& text, const std::string& there = "");

// The links [[...]] of a text outside of code, as they stand between the brackets, each once.
std::vector<std::string> links_in(const std::string& text);

}  // namespace mk
