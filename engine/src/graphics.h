// What graphics card could compute here (gpu.h), for the page. A process of its own looks, `modelkaizo cards`: a driver that breaks then takes
// nothing else with it, and the memory it needs is gone again.
#pragma once
#include <string>

namespace mk::graphics {

struct Card { std::string name; double memory = 0, free = 0; };  // in GB
constexpr double kLeast = 0.5;   // GB of its memory: with less, hardly anything fits there
// The card that --gpu on would take (number: that one instead), or in `why` one line for the person why there is none that can be used.
bool look(int number, Card& card, std::string& why);
std::string in_words(const std::string& why);  // what gpu.h says of a card, for the person
int print_cards();               // the other side: as JSON

}  // namespace mk::graphics
