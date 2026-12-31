// What the model can do with the small PC (workshop.h): the functions it may call, what becomes of a call, what it is told of it, and the word of
// the program behind an answer that claims a run that there was not. Knows neither the engine nor where the files of a conversation lie.
#pragma once
#include <atomic>
#include <functional>
#include <optional>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "chat_format.h"
#include "json.h"
#include "workshop.h"

namespace mk {

class CodeTools {
public:
    static const std::vector<Function> kFunctions; static const char* const kUse;
    static std::string use(bool tools, const Workshop::State& s, bool far = false);  // one of these two, with what the PC has
    static const char* const kUseBlocks;  // for a model that knows no functions: it marks a code block that is to be run
    static constexpr int kRuns = 5, kCalls = 24, kSlips = 3, kLooks = 4;  // in one answer. kSlips: runs whose program never began, which do not count; kLooks: nor do those that only look at files
    static bool mine(const std::string& function);
    static ChatFormat::Call fit(ChatFormat::Call c);  // with the names of its arguments as they are here: a model calls the text of a file "content" now and then
    static bool runs(const std::string& function);
    static bool needs_pc(const ChatFormat::Call& c);  // something runs for it: a program, or a file in the folder of the user, which only the PC reaches
    static bool about(const std::string& question);  // it wants a program written, mended, tried or run, in a language that the PC knows. Not for what a word of programming means, nor for a search
    // The block that is marked for running, once its closing fence is there: a call of run_code with the language and the code. Without a name: there is none.
    static ChatFormat::Call marked(const std::string& text);

    struct Host {
        std::function<Workshop::Outcome(const Workshop::Job&, const Workshop::Live&)> run;
        std::function<std::vector<Workshop::File>()> files;  // all that lies in /work
        std::function<void(const std::vector<Workshop::File>& made, const std::vector<std::string>& gone)> change;  // throws, for people
        std::function<std::vector<std::string>(const Workshop::Outcome&)> keep;  // what a run has left behind; returns the paths of what cannot be kept
        std::function<std::optional<bool>(const Json& what)> allowed;  // {tool, text, files}: asks the person if that is the rule. Nothing: nobody answered
        std::function<void(const Json&)> tell;               // the page: {type: "run"}, {type: "ran"}, {type: "outcome"}
        bool far = false, asks = false, bounded = true, built = false, many = false, net = false, tries = false; int shown = 0; std::function<bool()> apart;  // bounded: kRuns and kCalls hold; asks: the person is asked before a run; built: what a compiler makes is kept, too, tries: a script may be read through as it is written, as it was asked for; many: and hundreds of files from one run; net: the PC reaches the network; shown: how many of them the page has of this answer already
    };
    explicit CodeTools(Host host) : host_(std::move(host)), shown_(host_.shown) {}
    std::vector<Workshop::File> files() const { return host_.files(); }
    std::string there() const;  // what the model is told of the files that lie in /work; empty: none
    // Does it, and returns what the model reads of it. done: {tool, language, path, text, out, err, code, late, stopped, cut, seconds, why, made, gone}, for the page and the conversation.
    std::string call(const ChatFormat::Call& c, Json& done);
    bool over() const { return (host_.bounded && (beyond_ > 1 || calls_ >= kCalls)) || refused_; }  // the answer has to be written now. After the last run files can still be written: a server of seven files stopped short of them
    std::vector<std::string> unmade() const;  // files that the order names and that are not there
    bool goes_on() const { return !carried_.empty(); }  // with files of an earlier answer
    bool begun() const { return ran_ || refused_ || !done_.empty(); }  // something was run or written, or was to be
    bool beyond() const { return beyond_ > 0; }    // a run was asked for after the last one
    bool wrote() const;                            // a file was made or changed. A look at what is there (ls) is none, and was taken for the beginning of the work
    bool unwritten(const std::string& answer) const;   // it reports files, and there are none
    bool ran() const { return ran_; } bool good() const { return last_good_; }  // the last run ended well
    // What has to be said behind an answer: that it was not run, though it says so; that the last run failed; that the code shown is not the one that ran. Else empty.
    // Such code is run first, just as it is shown, and also if nothing was run at all, unless the person is asked before a run: `done` gets what became of it. Then nothing is said if it ran.
    // It is tried with the blocks before it, too, also with those `above`: what the same answer said before its last run. The program that ran is kept
    // among the files of the conversation if the model has written none itself; `done` is a list then, like that of a step.
    std::string closing(const std::string& answer, bool japanese, Json* done = nullptr, const std::string& above = "");
    std::string close(const std::string& answer, bool japanese, Json* done, const std::string& above);  // the same without not_started()
    // Files that an answer only shows, each under its name, become files of the conversation: whoever orders seven files does not want to copy them out one by one.
    // Only if `wish` orders something to be made and nothing was written with a function. One that is there is replaced only by a whole one, not by a piece.
    void keep_named(const std::string& answer, const std::string& wish, Json& done);
    void saw(std::string said) { said_ = std::move(said); }  // what the person has read of this answer: code that stands there is not written twice

    void wants(const std::string& order);  // what the user has asked for: files that it names have to be there at the end, and a command that deletes one is told so
    void knows(const std::string& text) { known_ += text + "\n"; found_ += text + "\n"; }  // what the user has written and what was found: names that stand there are not doubted
    void own(const std::string& text) { known_ += without_guesses(text) + "\n"; }  // what an earlier answer said. A name of an image may come from what was found then; an address counts only if the user or a page has named it
    static std::string without_guesses(std::string answer);  // without the names that unknown() has warned of

    void cites(const Json& sources) { for (const Json& x : sources.a) if (const int n = (int)x.num("n"); n > 0 && !x.find("note")) sources_[n] = {x.str("title"), x.str("url")}, found_ += x.str("url") + "\n"; }  // what the numbers in a text stand for
    // --- For themselves
    static bool for_windows(const std::string& path);  // a batch file: nothing here can run it
    static std::string line_ends(const std::string& path, const std::string& text);  // as they have to be in such a file
    static std::string with_sources(const std::string& path, const std::string& text, const std::map<int, std::pair<std::string, std::string>>& sources);  // a text with numbers such as [1] gets the list of them at its end: outside of the conversation they say nothing
    // What cannot be right, or was only guessed, in a file for another program: the name of an image that nothing has shown, and ${NAME} where nobody puts the value in. Empty: nothing.
    static std::string doubts(const std::string& path, const std::string& text, const std::vector<Workshop::File>& all, const std::string& known, const std::string* found = nullptr);  // found: where addresses have to stand, else in `known`, too
    static std::string changes(const std::string& was, const std::string& now);  // the lines that differ: "- " is gone, "+ " is new
    static std::string middle_cut(const std::string& s, size_t most);  // the first and the last half of `most` letters, whole letters, with what is missing between them
    static std::string has(const Workshop::State& s, bool far = false);  // the languages that are there and those that are not, and what of the user's, for the model. far: asked through the relay, so without his folder
    static bool walks(const std::string& path, const std::string& text, const std::vector<Workshop::File>& all); static bool serves(const std::string& path, const std::string& text);
    static bool only_says(const std::string& code);  // Python that does nothing but print what stands written in it
    std::string doubt(const std::string& path, const std::string& text);  // doubts(), each of them said once in an answer, and once more if the file is written or changed and it is still so
    std::vector<Workshop::File> beside(const std::string& path = "") const;  // the files that belong to this one, or to those of this answer: of its folder, or written in this answer. What an earlier order has left elsewhere is no part of this one
    std::string unmended(bool once = true);  // what doubt() has said and is still so; once: each of them only once, and what lets nobody in twice
    static std::vector<std::string> ordered(const std::string& order);  // the files to be made that an order names
    std::string left_wrong(const std::set<std::string>& paths);  // what is wrong in files of an earlier answer; from then on they count as files of this one
    std::string absent();  // the ones that were asked for by name and are not there, each once
    static std::vector<std::string> made_up(const std::string& path, const std::string& text, const std::string& known);  // hosts of addresses in instructions and scripts that nobody has named, nothing has shown and that are not known everywhere
    std::string unknown(const std::string& answer, bool japanese) const;  // what is said when a file names an image or an address that nothing has shown, and the answer does not tell
    static std::string unset(const std::string& path, const std::string& text, const std::vector<Workshop::File>& all);  // a name in a shell script that nobody gives a value, or nothing
    std::string agreed(const std::string& answer, bool japanese) const;  // what is said when a file accepts the terms of Mojang and the answer does not tell
    static bool relays(const std::vector<Workshop::File>& all);          // a way from outside that asks nothing of the visitor is among them
    std::string not_started(const std::string& answer, bool japanese) const;  // what is said behind an answer that brings such files and does not tell that nobody has started them
    static std::vector<std::string> untried(const std::vector<Json>& runs);  // programs that were written and then not run once, by the `done` of all calls
    static std::vector<std::string> failing(const std::vector<Json>& runs);  // programs that ended with an error or for their time when they were last started by name
    static bool of_files(const std::string& question);  // it speaks of files or a folder: if one is opened, that is work for the small PC, too
    static bool to_files(const std::string& line);     // a line of an answer that says: now I make the files
    static bool asks_first(const std::string& line);   // one that asks whether to make them
    static bool asks_which(const std::string& said);   // an answer that ends with asking which way is to be taken
    static bool of_making(const std::string& wish);    // files are to be made
    // A call of edit_file that is not through yet and leads nowhere: `old` does not stand in the file, or gets so long that half of the file is copied. What the model is told then; empty: go on.
    std::string vain(const std::string& asked);
    // What has to follow in a call that is just naming an argument, so that a file is named before its text and the old lines before the new ones; "" if that is free.
    static std::string next_name(const std::string& asked);
    const std::string& barred() const { return barred_; }  // the function that the next call cannot be, "" if there is none
    static constexpr int kOldLines = 24, kCopied = 30;
    static std::pair<std::string, int> being_written(const std::string& asked);  // the file that a call which is not through yet writes, and how many lines of it stand there. Empty: none
    static bool only_looks(const std::string& command);  // a command that only looks at what is there
    static std::string not_run(bool ja);  // what is put behind an answer that claims a run without one
    static std::string none_made(bool ja);  // and behind one that reports files which nobody wrote
    static bool claims_run(const std::string& answer);
    static bool claims_files(const std::string& answer);  // that files were made or changed; for an answer in which none was
    static std::vector<std::pair<std::string, std::string>> named(const std::string& answer);  // the blocks that stand under the name of a file: name and text
    static std::string told(const Workshop::Outcome& r);  // for the model

private:
    std::string work(const ChatFormat::Call& c, Json& done);
    std::string more_of(const std::string& path, const std::string& old, const std::string& put, const std::string& text);  // where the same words are still to be changed
    std::string as_written(const std::string& command);  // what is said when a command only shows a file which this answer has just written. Empty: it is run
    std::string meant(std::string path, const std::string& old = "");  // the file that is there and that this path means; with several of that name the one that holds old
    std::string in_folder(const std::string& path);  // where a file belongs that the order wants in a folder of /work, and that is written beside it
    std::string to_and_fro(const std::string& path, const std::string& was, const std::string& text);  // a change brings back a form that the file had before in this answer: what is said the first time; then it throws
    std::map<std::string, std::set<size_t>> forms_; std::map<std::string, int> turns_; std::string barred_;  // forms_: hashes of the texts of each file since a program was run
    bool moved_ = false; std::set<std::string> reread_;
    std::set<std::string> carried_;  // files of earlier answers that this one goes on with
    std::map<std::string, std::string> everywhere_;  // words that edit_file changes wherever they stand, and what they become
    bool shown_above(const Json& done) const;
    std::string reads_well(const std::string& path, const std::string& text) const;  // what sh finds in a script without running it
    Host host_; std::string said_, known_, found_, order_; std::set<std::string> doubted_, again_, pressed_; std::vector<std::string> ordered_; int guesses_ = 0, vains_ = 0, copies_ = 0, looked_at_ = 0, surplus_ = 0; std::map<int, std::pair<std::string, std::string>> sources_; bool wrote_ = false; int runs_ = 0, calls_ = 0, looks_ = 0, beyond_ = 0, shown_;  // beyond_: runs that were asked for after the last one
    bool refused_ = false, last_ = false, ran_ = false, last_good_ = true; int last_code_ = 0; std::string good_; int slips_ = 0; std::vector<Json> done_; std::vector<Workshop::File> built_;  // good_: the code of all runs that ended well, with the files that lay beside it
};

}  // namespace mk
