// The exact tokens of a conversation, added to one file turn by turn. A saved state may be older than the conversation: what it
// lacks is read again from here, which gives the same memory down to the last bit as long as the model has not chosen what to
// forget meanwhile (State::choices()).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "sealed.h"

namespace mk {

struct Turn { int64_t from = 0; std::vector<int> tokens, notes; bool operator==(const Turn&) const = default; };  // takes the place of everything after the first `from` tokens; notes: the owner's

class TurnLog {
public:
    TurnLog() = default;
    TurnLog(std::string file, uint64_t mark, const Vault& v);  // mark: a file written with another one counts as empty
    std::vector<Turn> read();  // the turns that make up the conversation, up to the first one not written completely
    void add(const Turn& t);   // returns once it is safely on disk
    static std::vector<Turn> read_plain(const std::string& file, uint64_t mark);  // of the form from before it was encrypted
private:
    std::string file_, label_; uint64_t mark_ = 0, end_ = 0; Secret key_{}; uint8_t last_[Gcm::kTag] = {};  // last_: the seal of the record before, which the next one goes on from
};

}  // namespace mk
