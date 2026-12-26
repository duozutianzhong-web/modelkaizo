// Every kind of file that this program makes: its name, its folder, who needs it, and when it goes. What nothing needs any more is removed
// at every start and once a day: only what has one of these names, and only if no program that runs has a use for it.
//
//   models/ X.mkp                    a model                                        stays
//           X.mkp.part               its conversion                                 until it ends. One that was stopped cannot be continued
//           X.gguf, X.gguf.part      what is downloaded for it                      until it is converted; two weeks after its last byte if nobody goes on
//   chats/  OWNER/ID/                a conversation: chat.json (its text), tokens, files/, and what only saves time: state-N, memory.*, files/N.seen
//                                                                                   until it is deleted; without chat.json it is what a deletion has left
//           OWNER/.rules, .notes     what he wants the model to keep to; his choice for Obsidian    stays
//           OWNER/.files/            files that no question has taken along yet     two days
//           .start-N/, OWNER/.start-N/   what conversations begin with, read already    as long as this version uses it on this day
//           .need.json               when this model is to search                   stays; another model writes its own
//           .need.kv, .need.rec      for finding that out                           until that is done
//           .gone/                   what is being deleted                          at once
//           OWNER/.new-ID, .old-ID   a conversation while it is encrypted           see ChatEngine::settle()
//   NAME.tmp                         NAME while it is written                       until it is complete and takes the place of NAME
// Elsewhere: updates (update.h), and the key and what belongs to it in the user's profile (door.h).
#pragma once
#include <chrono>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>

namespace mk::places {

using Time = std::filesystem::file_time_type;
constexpr const char* kStart = ".start-";
bool is_id(const std::string& name);     // of a conversation or a file
bool is_owner(const std::string& name);  // the folder of a person, see owner_id()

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
// A folder with models.
void clean_models(const std::string& folder);
// The one in the user's profile: a file with a key that was not finished, and codes that are over.
void clean_profile(const std::string& folder);

}  // namespace mk::places
