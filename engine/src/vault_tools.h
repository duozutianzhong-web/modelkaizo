// What the model can do with the user's notes beside searching them (notes.h): the functions it may call, what becomes of a call, whether
// the person asked for it, and the door for what the program keeps by itself. The files are changed by vault.h, which also sees to the rights. All of it belongs to the person whose PC this is, like the notes.
#pragma once
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "chat_format.h"
#include "copies.h"
#include "json.h"
#include "vault.h"

namespace mk {

class VaultTools {
public:
    static const std::vector<Function> kFunctions; static const char* const kUse;  // use: how the model is told of them
    static bool mine(const std::string& function);
    static bool only_reads(const std::string& question);  // it asks for something that is known, and no word of it is about writing: then nothing is written, whatever the model wants
    // What has to be said behind an answer that claims, or promises, what no function did in it. Only when that is sure: the wish orders something for the
    // notes, or to remember, to call at some hour or to book, nothing at all was changed in this answer, and it says so of itself. Else empty.
    static std::string correction(const std::string& wish, const std::string& answer, const Json& made, bool notes_on);
    static bool orders(const std::string& question);  // its words speak of a change of notes, or of a list of them
    static bool adds(const std::string& question);      // it asks for something to be added or made
    static bool of_tasks(const std::string& question);  // what is to be done with a task that is there, or which are left: the notes know, and the web does not. Not if something is to be looked up, too
    static bool means_open(const std::string& question);  // and of the note that is open in Obsidian

    VaultTools(Notes& notes, const std::string& home, const Secret& owner);
    // An answer begins in conversation `chat`: `words` are the person's own message, `before` what was said before it. kept: the changes of the
    // answer that is replaced or goes on; they were made, so they stay with it. files: what the conversation has of them, the oldest first, the last `now` of them with this message. Returns what the model has to know: changes undone since.
    std::string begin(const std::string& chat, const std::string& words, Json& before, const Json& kept, std::vector<Copies::File> files = {}, size_t now = 0);
    bool copies(const ChatFormat::Call& c) const;  // what it has written so far of this call is the beginning of a text that is there already: see Copies::kRest
    // Whether the person has asked for something. Whoever answers that gets to see only what stands in the text it is given: see wish().
    using Asked = std::function<bool(const std::string&)>;
    using Tell = std::function<void(const Json&)>;  // {type: "change", change}, for the page
    struct Result { std::string text; bool notes = false; };  // for the model; notes: something that stands in them is in it
    Result call(const ChatFormat::Call& c, const std::function<std::string(const std::string&)>& numbered, const Asked& asked, const Tell& tell);  // numbered: the path of the note with this number, or what it was given
    void seen(const std::string& text) { std::lock_guard<std::mutex> l(m_); seen_ += text + "\n"; }  // what the model was given to read: a summary of notes may only say what stands there
    Json changes() const { std::lock_guard<std::mutex> l(m_); return changes_; }  // of this answer: [{id, action, file, to, before, after, url, asked, state}], state: "made", "undone", or "refused", which only the next answer has to know
    // The version of a story that counts is another one now: `story`, which stands in the answer `now` of `msgs`, or is new if that is their size. versions: the answers that hold one. The notes the
    // model has made of the others go into the trash. Where one of them held the story itself the new one takes its place, and what was made of `now` comes back. Not touched is what the person has
    // written in since, and what is made of his own words or of what was looked up; what may be about something else is only named, as "left". his: the texts of his files. own: the new answer has
    // written the story into a note itself. Returns the changes, for that answer.
    // amended: it is the version before with something corrected (such an answer has the same mark), so what was made of that one stays; story "": not all of it was told, so its note is only named. renew: gets the notes that are gone, as {file, text}, to be written anew for a new story.
    Json follow(const std::string& chat, Json& msgs, const std::vector<size_t>& versions, size_t now, const std::string& story, const std::string& his, bool own, const Tell& tell, Json* renew = nullptr, bool amended = false);
    Json made_anew(const std::string& chat, const std::string& file, const std::string& text);  // one of those
    static std::vector<std::string> beside(const Json& msgs);  // the titles of the notes that were made in a conversation, but for those that hold its story
    static double share(const std::string& text, const std::string& of);  // how much of a text stands in another one, in pieces of three letters: 0 to 1
    std::string place(const std::string& note);  // of "open" and "today": the path, or nothing

    // For the page. shown: a conversation with the state its changes have now, and as {kept} those that belong to it but to none of its answers.
    void show(Json& chat);
    Json all(int days);                          // the newest first
    Vault_edit& edit() { return edit_; }        // for keep()
    Json undo(const std::vector<std::string>& ids);  // one after the other: [{id, state, error}]

    // --- The rules, for themselves
    // The only text that is looked at to tell whether it was asked for: the person's own message, what is to be done to which note, and whether
    // just that was refused and offered in the answer before, to which the message may say yes.
    static std::string wish(const std::string& words, const std::string& action, const std::string& target, bool offered);
    // "値段を520円にして" names no note. For a change of a line from `before` to `after` in the note with this title and text: the words by which the
    // person's order means just this line, which the line keeps ("値段"), or which are to be taken out of it ("冷蔵庫の卵を消して"). None if it is no order, or if any word or number of it stands neither there nor in what is new.
    static std::vector<std::string> meant(const std::string& words, const std::string& title, const std::string& text, const std::string& before, const std::string& after);
    // Whether the words quote something or have a number that stands neither in the note nor in what is new: then they speak of another text.
    static bool elsewhere(const std::string& words, const std::string& note);
    static std::string made_up(const std::string& text, const std::string& seen);  // the words of a text, if most of them stand nowhere in what was seen
    // The first date of a text whose day of the week is wrong ("12/31(金)" in 2026), and what is right; empty: none. A date without a year is the nearest to `today` (days since 1970). What stands so in `seen` is copied, not reckoned.
    static std::string wrong_day(const std::string& text, const std::string& seen, int today);
    // The only date of a text, if it does not fall on the one day of the week that the person has named ("今度の金曜" and 2026-12-31), and what is right. Empty if there is any doubt: other days in the words or in the text.
    static std::string other_day(const std::string& words, const std::string& text, const std::string& seen, int today);
    enum Source { NONE, PERHAPS, NOTES }; static Source rests_on(const std::string& question);  // whether what it wants written down is to come out of the notes
    static void shorten(std::string& before, std::string& after);  // to the changed place and the lines around it

private:
    Json card(const Change& c, const std::string& action) const;
    bool the_one(const std::string& file, const std::vector<std::string>& by);  // whether the conversation is about this note, or no other has a line with these words
    Result change(const ChatFormat::Call& c, const std::string& note, const Asked& asked, const Tell& tell, std::unique_lock<std::mutex>& l);
    Notes& notes_; Vault_edit edit_; Copies copies_; mutable std::mutex m_;
    std::string chat_, words_, seen_; int unread_ = 0; bool all_of_it_ = false; int other_days_ = 0; std::vector<std::vector<std::string>> shown_; std::string before_; bool left_ = false;  // left: the last answer changed nothing
    // the notes that each of the last answers was made of, the last first, those it names alone if it names some; and the question before
    std::vector<std::string> rejected_;  // changes that wrote down a story which was to be written anew since
    Json changes_ = Json::array(), earlier_ = Json::array(), offered_ = Json::array();  // earlier: of the answers before, the oldest first; offered: what was refused in the last one
};

struct Kept { std::string note, heading, text; int day = 0; bool task = false; };  // note "": the daily note of `day`, counted since 1970
// Adds to a note unasked, or makes it if there is none. Returns Change::json(). Throws if it stands there already, or if it looks like a password, a key or a card number.
Json keep(Vault_edit& v, const Notes& notes, const Kept& k, const std::string& chat = "");
bool looks_secret(const std::string& text);

}  // namespace mk
