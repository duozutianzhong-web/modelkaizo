// The exact tokens of a conversation, added to one file turn by turn. A saved state may be older than the conversation: what it
// lacks is read again from here, which gives the same memory down to the last bit as long as the model has not chosen what to
// forget meanwhile (State::choices()).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace mk {

struct Turn { int64_t from = 0; std::vector<int> tokens, notes; };  // takes the place of everything after the first `from` tokens; notes: the owner's

class TurnLog {
public:
    TurnLog() = default;
    TurnLog(std::string file, uint64_t key) : file_(std::move(file)), key_(key), sum_(key) {}  // key: a file written with another one counts as empty
    std::vector<Turn> read();  // the turns that make up the conversation, up to the first one not written completely
    void add(const Turn& t);   // returns once it is safely on disk
private:
    std::string file_; uint64_t key_ = 0, end_ = 0, sum_ = 0;
};

}  // namespace mk
