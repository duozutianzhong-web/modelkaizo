// Changing the notes of an Obsidian vault (notes.h) from the chat: the files themselves, so that it works whether Obsidian runs or not.
// Every change goes in three steps. Planning it writes nothing and says what would be different; apply() makes it, if the notes are still what
// the plan saw; undo() takes it back, if they are still what apply() left. The old state is kept for that, encrypted, for 30 days and at most
// 20 MB (home/.notes-undo). Whatever happens on the way, even that the PC goes off, all notes of one change have it or none, at the latest
// after the next start, and no other file stays. What is not to be changed stays byte for byte as it was.
// What the person did not ask for may only add to what they wrote; apply() sees to that by the text itself, whatever kind of change it is.
#pragma once
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "json.h"
#include "notes.h"
#include "platform.h"
#include "sealed.h"

namespace mk {

struct Change {
    std::string id, file, to;          // file: its path in the vault, with / and .md. to: the new one of a move
    std::string what;                  // create, append, replace, task, property, move, trash
    std::string before, after;         // the lines that are different, as they are and as they will be. A move: the paths, and the lines with links to it
    bool applied = false;
    bool asked = false;                // the person's own message asked for it
    int64_t time = 0; std::string chat;  // when it was applied, in seconds since 1970, and in which conversation
    std::vector<std::string> also;     // other notes that change with it: their links follow a move
    std::vector<std::string> online;   // notes that lie only online, so that nobody could look whether they link to it
    Json json() const;
};

class Vault_edit {
public:
    // home: the folder of the person, as for Notes. Clears up what a change has left that the PC did not finish.
    Vault_edit(Notes& notes, const std::string& home, const Secret& owner);
    ~Vault_edit();

    // Each plans one change. `note`: its path in the vault or its title, also as [[title]], or, if no title fits, one of its `aliases`; "today", "yesterday", "tomorrow" or a date like
    // 2026-12-27: the daily note; "open": the one that is open in Obsidian. A number that the model was given is known only to who gave it:
    // that one passes the path. All throw std::runtime_error with a short English sentence for the model that says what to do instead.
    Change create(const std::string& path_or_title, const std::string& text, const std::string& like = "");  // with a / it is a path from the top of the vault, else a title in the folder for new notes. like: one of templates(), which it begins with; `text` comes behind that and may be empty then
    Change append(const std::string& note, const std::string& heading, const std::string& text);  // heading "": at the end. One that is missing is made. A daily note that is missing, too, by its template
    Change replace(const std::string& note, const std::string& old_text, const std::string& new_text);  // must stand there exactly once, and no ^id for links may get lost with a line that stays, or stand there twice; blanks, line ends and the width of letters are forgiven if only one place fits
    Change task(const std::string& note, const std::string& words, bool done);  // the one task that has these words
    Change property(const std::string& note, const std::string& name, const std::string& value);  // in front of the text (YAML). "" takes it out; "a, b" or "[a, b]" where a list belongs. Written as the type wants it that Obsidian has for this name; one that does not fit is refused
    Change move(const std::string& note, const std::string& to);  // a new title; a path; a folder, with / at its end or if there is one of that name. Links in all notes follow
    Change trash(const std::string& note);
    Change reverse(const std::string& id);  // what one note was before change `id`, byte for byte, as a change of its own; only while the note is as `id` has left it
    // A `note` that ends in .canvas or .base is one of those: create and append take the lines of vault_pages.h, replace the words of a card or of the YAML, trash works as for a note.
    std::string subject(const std::string& name);    // the path of the one note with this title, or else with this other name; "" if there is none, or several
    std::string link_to(const std::string& path);    // the shortest link that leads only there: [[title]], or [[folder/title]]. The note need not be there yet
    // For append and replace `note` can also be a link to a place in it: note#Heading, note#Heading#One below it, or note#^id. append puts the text
    // at its end (also with ^id as the heading), replace looks only there.
    // The link to a line, counted from 1: [[note#Heading]], or [[note#^id]] with what the line ends with. If there is no such ^id yet, the change
    // makes one, at the end of the text the line belongs to; it is to be applied first. Its id is empty if the link can be used as it is.
    std::pair<std::string, Change> link_to(const std::string& note, int line);
    std::pair<std::string, Change> link_to(const std::string& note, const std::string& words);  // to the one line with these words
    std::vector<std::string> links_to(const std::vector<std::string>& paths);                   // as link_to(path), for many
    std::vector<std::string> files(const std::string& end = "");  // the paths of all notes but the templates; with `end` those whose title ends so and that do not lie only online

    // Makes a change that was planned since this program started, and takes back one of the last 30 days. Both return Change::json() with `url`,
    // the address that opens the note in Obsidian. asked: the person's own message asked for it. If not, apply() refuses to delete, to rename and
    // to take away or alter words in every note that is not own(), but for the program's part of an overview (vault_map.h). It may add lines, a property, a tag or a link, and tick a task,
    // but nowhere what loads something from the web when Obsidian shows it.
    Json apply(const std::string& id, bool asked = false, const std::string& chat = "");
    Json undo(const std::string& id);
    std::pair<std::string, std::string> text(const std::string& note);  // the path and all of the text of the note that has just this path or, if it is the only one, this title; else nothing
    // Another text for a note that change `id` has made, as long as nobody else has written in it: still the same change, which takes away all of it when it is taken back.
    void rewrite(const std::string& id, const std::string& text);
    // What was written in a conversation comes out again, the newest first, because the answers it belongs to are gone. stays: which of it is to be kept.
    // Other than undo(), if a note has been changed since: only the lines of the change go, as far as they still stand there; what the person made of them stays.
    std::vector<std::string> withdraw(const std::string& chat, const std::function<bool(const Change&)>& stays);
    std::vector<Change> done(int days);  // what was applied since then and not taken back, the newest first
    bool own(const std::string& note);   // this program made it, and nobody else has written in it or renamed it since

    // What there is. from, to: days in words, like 2026-12-01, 今週, today; a note's day is the one in its name, else in its front matter, else the last change.
    // {notes: [{file, title, day}], all} or, with open_tasks, {tasks: [{file, line, text}], all}, the newest notes first, at most `most`; all: how many there are.
    // online: notes that could not be looked at. links: a note, for those that link to it, or "orphans", for those without links; unread: how many might have some.
    Json list(const std::string& folder, const std::string& tag, const std::string& from, const std::string& to, bool open_tasks, const std::string& links = "", size_t most = 200);
    // The tags and properties of the vault, in how many notes each stands, the most used first: {tags: [{name, notes}], properties: [{name, notes, type}], all, online}.
    // A nested tag counts for those above it, too: with 仕事/A there is 仕事. type: only if Obsidian has one for it. all: how many notes were looked at
    Json used();
    std::vector<std::string> templates();  // the names of the vault's templates, as paths in the folder that Obsidian has for them; none if there is no such folder
    bool keeps_days();              // whether the person has daily notes: Obsidian is set up for them, or one of the last 60 days is there
    std::string daily(int day);     // the path of the daily note as Obsidian is set to; it need not be there yet. day: counted since 1970, see Notes::today()
    std::string open_now();         // the path of the note that is open in Obsidian; "" if nobody knows

    struct Step; struct Plan;  // of vault.cpp
private:
    Change keep(const std::string& vault, Change c, std::vector<Step> steps);  // as a plan
    void settle(const Plan& p, bool back);                                     // whose the notes are now
    void write_record(const Plan& p); std::shared_ptr<Plan> read_record(const std::string& id, bool all = true);
    void clear_up(); void tidy(uint64_t more); void write_own();
    std::string at(const std::string& id) const { return dir_ + "/" + id; }
    Notes& notes_; std::string dir_; Vault key_;
    std::unique_ptr<Claim> claim_;  // on dir_: only one program clears up there
    std::mutex m_, one_; std::deque<std::shared_ptr<Plan>> plans_; std::map<std::string, std::string> own_;  // m_ guards these two: vault and path, and the hash of what we wrote there last. one_: one change after the other
};

extern std::function<void()> before_rename;  // for tests: called when a new state is written and not yet in its place

}  // namespace mk
