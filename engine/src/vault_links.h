// How the notes of an Obsidian vault hang together, and Obsidian's own way to search them: notes shown inside others, who links to whom, and
// queries like tag:work -done. Nothing of it is kept, in memory or on the disk. Files are opened only by the `Read` that is given, by a path
// that is in the list of the vault: where a link wants to lead does not matter.
#pragma once
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace mk {

using Read_note = std::function<std::string(const std::string& path)>;  // throws if it is not to be read: outside, only online, too large

// A note with the text of those it shows, ![[note]], ![[note#heading]] and ![[note#^block]], as a quote below the line. One level only, and
// each once. path: its own. notes: all there are.
std::string with_embeds(const std::string& text, const std::string& path, const std::vector<std::string>& notes, const Read_note& read);

// The files that are no notes and that a text shows or links to, those shown first. page: of [[x.pdf#page=3]], 0: none is named.
struct Linked_file { std::string path; int page = 0; };
std::vector<Linked_file> files_in(const std::string& text, const std::string& path, const std::vector<std::string>& files);

struct Linked { std::set<std::string> notes; size_t unread = 0; };  // unread: how many could not be looked at, or not in time
// The notes that link to `note`, or if that is empty those without a link to another note or from one. files: all of the vault, as a link may mean a picture.
Linked linked(const std::string& note, const std::vector<std::string>& notes, const std::vector<std::string>& files, const Read_note& read, double seconds = 20);

std::vector<std::string> link_targets(const std::string& text);  // as they are written, without what is behind # and |

// Obsidian's syntax: words, "a phrase", -without, OR, ( ), tag: path: file: line:
class Note_query {
public:
    explicit Note_query(const std::string& query);
    ~Note_query();
    bool any = false, strict = false;  // whether there is something of the syntax in it; and more than a phrase or OR, which people and models also write for others
    bool fits(const std::string& path, const std::function<const std::string&()>& text) const;  // text: asked for only if the path does not tell
    struct Part;
private:
    std::unique_ptr<Part> all_;
};

// --- Of vault.cpp
struct Note_line { size_t at, end; int level; bool code, head; };  // end: without the line end. level: of a heading. head: front matter
std::vector<Note_line> note_lines(const std::string& note);
std::set<std::string> tags_of(const std::string& note);  // in small letters, without #
using Link_finder = std::function<std::string(const std::string& link, const std::string& from)>;  // the file that a link means, or nothing
Link_finder link_finder(const std::vector<std::string>& files);

}  // namespace mk
