// The way out of the small PC: it asks for "name, port", and gets a connection if the rules allow the name and it leads to the outer world. This PC and
// its home network cannot be reached this way, whatever name they are given and whatever the rules say.
#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>

#include "workshop.h"

namespace mk {

class Gateway {
public:
    using Send = std::function<void(char kind, std::string body)>;  // frames for the guest, see engine/machine/guest.c. From any thread, never waits; valid as long as any copy of it is
    Gateway(const WorkshopRules& rules, Send send) : rules_(rules), send_(std::move(send)) {}
    ~Gateway();                                         // ends all connections
    bool take(char kind, std::string_view body);        // a frame of the guest: U B X Z W; false if it is none of these
private:
    struct Line;
    WorkshopRules rules_; Send send_; std::map<uint32_t, std::shared_ptr<Line>> lines_;
};
bool allowed(const WorkshopRules& rules, const std::string& name, int port);
bool outer(uint32_t address);  // IPv4, as a number: whether it is one of the open Internet
std::string ports_of(const WorkshopRules& rules);  // those besides the usual ones, as " 8080 9000"
void start_network();          // Windows wants to be asked for sockets first

}  // namespace mk
