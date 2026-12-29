// Every kind of file that this program makes: its name, its folder, who needs it, and when it goes. What nothing needs any more is removed
// at every start and once a day: only what has one of these names, and only if no program that runs has a use for it.
//
// All of it lies in one folder, see data(), unless the user named another place or earlier versions put it there:
//   settings.txt                     what was chosen, see start.h and pc_limits.h   stays
//   downloads.json                   which files belong to a download that is not finished, and where    until none is left
//   temp/                            what `bench` measures with                     until it ends, or a day
//   models/ X.mkp                    a model                                        stays
//           X.mkp.part, X.mkp.part.plan   the same while its files arrive, see fetch.cpp    until it is complete; two weeks after its last byte if nobody goes on
//           X.mkp.piece-N, X.gguf, X.gguf.part   what has arrived for it            until it is in the model; as above
//           X.mkp.part without a plan     made from files of the user               until it is complete. One that was stopped cannot be continued
//           vision.gguf              the encoder for pictures                             stays
//           vision.gguf.part         the same while it arrives, see eyes.h                until it is complete; two weeks after its last byte if nobody goes on
//   pc/     disk.img, disk.txt       the small PC, see workshop.h, and what was added to it   until its button removes it
//           kernel, state-*          what it starts with                            made anew if it is missing or the program is another one
//           *.new, root.part         while it is made                               until that is done
//   chats/  OWNER/ID/                a conversation: chat.json (its text), tokens, files/, and what only saves time: state-N, memory.*, files/N.seen
//                                    and what it has in the small PC: work (its files), agent (how far that is), see work_files.h
//                                                                                   until it is deleted; without chat.json it is what a deletion has left
//           OWNER/.rules, .notes, .notes-index/   what he wants the model to keep to; his choice for Obsidian, and what finds his notes    stays
//           OWNER/.notes-undo/       notes as they were before the chat changed them, see vault.h; which notes it has made    30 days, at most 20 MB; the latter stays
//           OWNER/.files/            files that no question has taken along yet     two days
//           .start-N/, OWNER/.start-N/   what conversations begin with, read already    as long as this version uses it on this day
//           .need.json, .need-own.json, .need-order.json, .need-matters.json   when this model is to search, what it takes for the user's own life, for an order to change notes, and when a note matters    stays; another model writes its own
//           .need.kv, .need.rec      for finding that out                           until that is done
//           .gone/                   what is being deleted                          at once
//           OWNER/.new-ID, .old-ID   a conversation while it is encrypted           see ChatEngine::settle()
//   NAME.tmp                         NAME while it is written                       until it is complete and takes the place of NAME
// Elsewhere: updates/ next to the program (update.h), and in the user's profile the key and what belongs to it (door.h), and folders.json: the
// folders that `start` has used last, for one in a new folder, each until it is gone.
#pragma once
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace mk::places {

using Time = std::filesystem::file_time_type;
constexpr const char* kStart = ".start-";
bool missing(const std::filesystem::path& p);  // false, too, if the system cannot tell. Only what is missing for certain may be made anew
void remove_files(const std::string& folder);    // those of a conversation; what somebody else has put there stays, and the folder then, too
bool is_id(const std::string& name);     // of a conversation or a file
bool is_owner(const std::string& name);  // the folder of a person, see owner_id()
inline double day() { const char* s = std::getenv("MK_DAY"); return s && *s ? std::atof(s) : 86400; }  // seconds from one clean-up to the next. Tests make it shorter

// The one folder: that of the program, if it is one of its own, can be written to and is not copied by OneDrive; else one of the user. One
// with settings from an earlier start comes first, also the current folder, where versions before this one kept them.
struct Data { std::string folder, why, old; };    // why not beside the program, for people; old: a folder whose settings are still to be taken over
const Data& data(const std::string& asked = "");  // asked: the user named it. Only the first call counts; it creates nothing
std::string settings_file();
std::string models();
std::string temp();                               // creates it
bool inside(const std::string& path);             // the one folder
bool writable(const std::string& folder);
std::string existing(const std::string& folder);  // or what it would be created in
std::map<std::string, std::string> settings();    // what the file says; paths in it are complete. An error if it is there and cannot be read
std::string settings_text();
void keep_settings(const std::string& text);
void change_settings(const std::map<std::string, std::string>& to);  // these lines only; an empty value: without that line
void take_over();                                 // the settings from data().old
// What a start in a folder with nothing of ours in it can go on with, so that whoever unpacks a new version beside the old one neither downloads
// the model again nor misses his conversations. All of it stays where it is, and the older version can go on with it, too.
struct Earlier { std::string folder, at, model, chats; };  // at: for people. model, chats: empty if there is none
bool fresh();
std::vector<Earlier> earlier(const std::string& profile);  // the one used last first. What is gone or cannot be read is forgotten
void use(const Earlier& e);                                // from now on the settings of this folder name them
void used(const std::string& profile, const std::string& model);  // for the next new folder. Writes only when something is different
// Where the conversations are: where some lie already, else in the one folder. They are never moved: an older version, too, must find them again.
// model: they used to lie next to it. here: or in the current folder.
std::string chats(const std::string& model, bool here);
// A download begins; when its model is there, or it was given up, its files go. files: names of those that were not there before.
void loading(const std::string& folder, const std::string& model, const std::vector<std::string>& files);
std::vector<std::string> begun();  // the models of such downloads, the last one first
bool claim();       // makes the folder this program's; false if another one works in it, and then it can be asked again
extern std::atomic<int> arriving;  // downloads that go on now, while the chat runs
void clean_data(bool all = false);  // the rest of them, and other remains, if this program has the folder; all: also what could still go on

// What is to go is first put into the folder .gone: that takes no time, however large it is, and happens at one stroke. There it is deleted
// on a thread of its own.
class Bin {
public:
    explicit Bin(const std::string& folder) : at_(folder + "/.gone") {}
    ~Bin() { if (thread_.joinable()) thread_.join(); }
    bool take(const std::filesystem::path& p);  // false: something has it open. Then it stays for the next time
    void empty();
private:
    std::string at_; std::mutex m_, one_; std::thread thread_;
};

// The folder with the conversations. alone: nothing works there yet, neither this program nor another one. Otherwise this program does, but
// not on any conversation besides `open`; then what is being written is only taken for a remainder after an hour. starts: when those beginnings
// were used for the last time that are too old.
void clean_chats(const std::string& folder, Bin& bin, bool alone, const std::string& open, Time starts);
void clean_waiting(const std::string& files, bool alone = false);      // a folder .files
constexpr uint64_t kSeenRoom = 1000000000; constexpr int kSeenDays = 90;  // for all .seen together; those not used for longest go first
void clean_seen(const std::string& folder);
// For people: what there is on the disk. again: what only saves time and can be made anew, as it was.
struct Taken { uint64_t models = 0, chats = 0, again = 0, updates = 0; };
Taken taken(const std::string& folder, const std::string& owner, const std::string& model);  // owner: only what is his, and nothing else; none: all, with the model that is open
std::vector<std::string> spots(const std::string& folder, const std::string& model);         // where that is
// Removes the latter, except of the conversation that is open and of those so long that the model has forgotten parts of them: more than
// `most` tokens. Reading those again would take very long and might leave out other parts.
void clear_again(const std::string& folder, Bin& bin, const std::string& owner, const std::string& open, int64_t most);
// A folder with models.
void clean_models(const std::string& folder);
// The one in the user's profile: a file with a key that was not finished, and codes that are over.
void clean_profile(const std::string& folder);

}  // namespace mk::places
