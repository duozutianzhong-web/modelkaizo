// Working together with Obsidian: its vault is a folder of Markdown files on this PC. Which folder that is, new notes written into it, and
// finding what stands in the others. All of it belongs to the person whose PC this is; server.cpp lets nobody else come here, and nobody
// through a relay.
#pragma once
#include <algorithm>
#include <condition_variable>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "json.h"
#include "sealed.h"
#include "web_search.h"

namespace mk {

class Notes {
public:
    struct Place { std::string name, path; };
    static std::vector<Place> vaults();  // by Obsidian's own list, the one that was open last first. Of the folders themselves nothing is read

    // home: the folder where the choice is kept, encrypted for `owner`.
    // busy: whether the model is at work, which must not be held up.
    Notes(const std::string& home, const Secret& owner, std::function<bool()> busy = {});
    const std::string owner;             // Owner::id
    ~Notes();
    Json settings() const;               // {vault: its name, path, folder: where new notes go}; the first two are empty as long as none is chosen
    // Throws with a message for the user if one of them cannot be used. No path: from now on none.
    void choose(const std::string& path, const std::string& folder);
    // Writes a new note and returns {file, url}. One that is there already is never touched: the new one gets a number.
    Json save(const std::string& title, const std::string& text) const;

    // What the notes say. An index knows which words stand in which of them; the best ones are read again when they are needed. It is brought
    // up to date by a thread of its own, one changed file after the other, and lies on the disk as numbers, encrypted like the choice.
    using Cancel = std::function<bool()>;
    struct Found { std::vector<WebSource> notes; int read = 0, all = 0; std::vector<std::string> out; };  // the best first; read, all: how many are in the index and in the vault; out: those that never will be, larger than 2 MB or only online
    bool on() const { std::lock_guard<std::mutex> l(m_); return !path_.empty(); }
    // Notes made of the conversation that is answered now: what stands in them has been said there. search(), hint() and fit() pass over them, open() does not.
    void leave_out(std::vector<std::string> files) { std::lock_guard<std::mutex> l(m_); left_out_ = std::move(files); }
    bool left_out(const std::string& file) const { std::lock_guard<std::mutex> l(m_); return std::find(left_out_.begin(), left_out_.end(), file) != left_out_.end(); }
    void refresh();                                        // looks for changed files, soon
    // How long changes are waited for. SOON: where the web may be asked too, not for a vault that is read for the first time. ASIDE: the web is
    // about to be asked: hardly at all, and what is only about the queries does not count.
    enum Pace { PATIENT, SOON, ASIDE };
    Found search(const std::string& question, const std::vector<std::string>& queries, const Cancel& cancel = {}, Pace pace = PATIENT);  // queries: also in Obsidian's syntax (vault_links.h), but for the last of several, which is a sentence
    Found open(const std::string& note, const std::string& goal);  // also a canvas or a base (vault_views.h), whose view the goal may name; its path in the vault or its title; nothing but what the index knows is ever opened
    // Pictures and PDFs in the vault (note_files.cpp). The engine cannot read them, the page can. They are known by name, and looked for with the notes.
    struct File { std::string path; int page = 0; bool picture = false; uint64_t size = 0; };  // page: only that one, 0: all
    std::optional<File> file(const std::string& name);     // as a link or a person writes it
    static bool names_file(const std::string& name);       // it ends like one
    std::vector<File> files_of(const WebSource& note);     // what the passages of a note show or link to
    std::vector<File> files_named(const std::string& text);  // whose whole name stands in a text
    bool of_talk(const std::string& path);  // a note that the program wrote of a conversation
    std::vector<File> files_like(const std::vector<std::string>& queries);  // whose name has the words of one of them
    std::string file_at(File& f) const;                    // where it lies, with its size. Throws with a sentence for the model if it is not to be read
    WebSource of_file(const File& f, std::string text, const std::string& about) const;
    std::vector<WebSource> hint(const std::string& question);  // the one note with a word of the question that hardly any other has, or none
    // What is kept about the user himself in the folder of new notes: 本人/本人.md, then the others in 本人/ that the question is about; title and
    // text, without the lines that are struck out as no longer true. Read from the disk, nothing is waited for.
    static bool where_he_lives(const std::string& question);     // it is about the place of somebody of his own, and does not name it: 妹の町の天気は？
    static bool names_one_of(const std::string& question, const std::string& passage);  // a food of such a passage
    std::vector<WebSource> must_not_eat();  // the passages that tell of an allergy or the like
    std::vector<std::pair<std::string, std::string>> himself(const std::string& question);
    struct Fit { double any = 0, sure = 0; bool past = false, named = false, called = false, whole = false; };
    // 0 to 1: how much of what a question is about stands in one note. sure: in one that has two things of it, or one in its title, as single
    // words are in many notes. past: it names nothing but days that are over, and there are notes of them.
    // named: it has the name of a note. called: of somebody the notes speak of. whole: all notes are in the index; it waits a moment for that.
    Fit fit(const std::string& question, Pace pace = PATIENT);
    // Where the answer to a question is looked for. FIRST: in the notes first, as it may be about the user's own life or something in them fits.
    // ANYWHERE: as if there were no notes. words: what the model would search the web for.
    // general: the model does not take the question for one about the user's own life; then the name of a note alone does not count.
    enum Where { ANYWHERE, FIRST };
    Where where(const std::string& question, const std::string& words = "", bool general = false, Pace pace = PATIENT);
    static bool is_own(const std::string& question);       // it has signs of the user's own life
    static bool of_now(const std::string& question);       // it asks how things stand in the world: the weather, the news
    static bool about_eating(const std::string& question);  // it is about food or a meal: what somebody must not eat may matter
    static bool asks_web(const std::string& question);     // it asks for the web itself
    static bool only_web(const std::string& question);     // and names nothing: the question before is meant
    static bool only_on(const std::string& question);      // 「進めろ」「続けて」「はい、お願いします」: nothing but that the question before is to be done
    // The conversation is a story or a role play, and this message is a part of it, not a question about the user's own life or notes. asked: his messages before.
    static bool in_story(const std::vector<std::string>& asked, const std::string& text);
    // Whether a short question or order between the parts of a story is none of it: the notes speak of what it names, and the story does not.
    // after: the answer before it came out of the notes, too.
    static bool to_be_done(const std::string& text);  // an order put politely: "直してくれる？", "変更をお願いできる？", but "教えてくれる？", too
    static bool only_asks(const std::string& text);  // a question, and nothing is to be done: "本番はいつ？", "名前を教えて", but not "直してくれる？"
    bool leaves(const std::string& story, const std::string& text, bool after);
    // Whether a text calls somebody of his own by this name, 井上さん or 妹の真理子は, or a project. A place, a firm, a work or its characters are no such names, wherever they stand.
    enum Kind { WORLD, PERSON, PROJECT };
    static Kind names(const std::string& text, const std::string& word);
    bool asks_of_own(const std::string& question);  // about what no web knows: asks_who(), or somebody whom his own notes name so, or his project and nothing of the world. Not if it asks to search
    static bool points_at(const std::string& question);     // what it asks belongs to a thing that was named before: その車の燃費は？ そこの定休日は？
    // It is about the way from where he is, or what is near it, and does not say where that is. home: from home, else from here, which he may have said before.
    static bool from_here(const std::string& question, bool& home);
    static bool points_there(const std::string& question);  // to a place that was named before: そこの天気, その近くの店
    static bool asks_who(const std::string& question);     // a name, a number or an address of somebody around him, or of a thing of his: no web knows it
    static bool about_notes(const std::string& question);  // it speaks of notes itself
    static std::vector<std::string> subjects(const std::string& question);  // its nouns, without those that only ask
    static std::vector<std::pair<int, int>> days(const std::string& question, int today);  // the days it means, from and to, counted since 1970
    static int day_of(const std::string& text);            // the first whole date in a text, 0: none
    static int today();

    static std::string file_name(const std::string& title);    // what of a title can be a name on every system, without the .md
    static std::string folder_name(const std::string& typed);  // of a folder in the vault, with / between its parts; throws if it cannot be one
    static std::string link(const std::string& vault, const std::string& file);  // the address that opens it in Obsidian
    // `p` without any links in it. Throws if that is not in `root`.
    static std::filesystem::path inside(const std::filesystem::path& root, const std::filesystem::path& p);

private:
    struct Note { std::string path; int64_t changed = 0; uint32_t id = 0, size = 0, terms = 0, part = 0; int day = 0; };  // changed: as the system counts. part: the file of the index that has its words, 0: still in fresh_
    struct Scored { int note; double score, fit, sure = 0; };
    void work(); void update(); void load(); void drop(); void flush(); void tidy(); void write_table(); void pause(); void start();
    std::string part_file(uint32_t n) const { return dir_ + "/" + std::to_string(n); }
    std::vector<Scored> rank(const std::string& question, const std::vector<std::string>& queries, Fit* names = nullptr, double least = 0.2, bool talks = true);  // m_ is held. talks: with the notes of conversations: they hold what was asked, so that the same question again would look like one about the notes.
    bool talk(const Note& n);  // the program wrote it down of a conversation, also while another folder was chosen for new notes
    bool begins(const Note& n, const char* with);  // whether that stands in front of it
    // least: of the question that has to stand in a note
    WebSource read(const Note& n, const std::string& about) const;
    static std::vector<std::string> cut(std::string s, const std::string& about);  // the parts of a long text that say most about it
    std::vector<std::string> files(bool wait = false, bool fresh = false);  // wait: a moment, until they are known; fresh: and looked for again
    static bool of_kind(const std::string& path, bool& picture);
    bool of_web(const Note& n);  // the program wrote it down from pages (learned.h): no reason to look into the notes instead of the web

    std::string file_, dir_; Vault key_; std::function<bool()> busy_;
    std::map<std::string, std::pair<int64_t, bool>> begins_;  // of notes that may be the program's own: when each was looked at, and what it was
    mutable std::mutex m_; std::vector<std::string> left_out_; std::string path_, folder_ = "modelkaizo";  // m_ guards all that follows
    std::condition_variable turn_; std::thread thread_; bool end_ = false, loaded_ = false, whole_ = false;  // whole_: all of the vault has been read since it was chosen
    uint64_t wanted_ = 0, done_ = 0, choice_ = 0; double hurry_ = 0, since_ = 0; int all_ = 0; std::vector<std::string> out_;  // how often it was to look for changes and has; which choice this is; until when it need not wait for the model; when the first reading began; files in the vault
    std::vector<std::string> files_; bool listed_ = false;  // pictures and PDFs; whether they have been looked for
    std::vector<Note> notes_; uint32_t next_ = 1; std::vector<uint32_t> parts_, fresh_;  // by id. A record: id, how many words, and for each 26 bits of its hash and 6 of its weight
};

}  // namespace mk
