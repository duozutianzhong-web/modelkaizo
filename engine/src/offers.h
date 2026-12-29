// Models that can be had: those we recommend, and what the hub offers. What is told about them, and how well each would run on this PC.
#pragma once
#include <string>
#include <vector>

#include "hub.h"
#include "json.h"

namespace mk {

struct Offer {
    std::string id; Source source; std::string title, maker, what, family, thinks, note;  // as in models_here.h, which says it to the page
    double weights = 0; bool sees = false;  // how many there are; 0: not known
    Json kept() const; static Offer of(const Json& j);  // for the settings. An error if it was not written by kept()
};
const std::vector<Offer>& shelf();  // the best first; only what we have run. The two standard ones have the ids small and large
Offer offer_of(const HubPage& p, const Source& s);

// What this PC has: bytes that the program may use now, and at most if the person allows it; bytes of the card's memory that hold weights, 0 without it; bytes a second that the disk and the RAM give, 0: not measured; bytes of memory that nobody uses, besides `ram`, and whether the system keeps the model's file there (spare= in the settings).
struct Pc { double ram = 0, most = 0, card = 0, disk = 0, copies = 0, spare = 0; bool keeps = false; };
struct Fit { double ram = 0; std::string fits, why; double pace = 0; bool waits = false; };  // pace: 0 if it cannot be told. waits: less than a token a second, minutes until the first answer
Fit fit_of(double bytes, double weights, const std::string& name, const std::string& family, const Pc& pc);
double used_share(const std::string& name, const std::string& family, double weights, bool& mixed);  // of the weights, for one token. mixed: which ones changes from token to token

}  // namespace mk
