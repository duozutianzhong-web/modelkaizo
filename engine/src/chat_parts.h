// What the files of the chat engine share beside its class: small things that are said in every conversation.
#pragma once
#include <ctime>
#include <string>

#include "json.h"

namespace mk {

// What the model is told when CallRounds (answer.h) has stopped it
inline const char* const kEndless = "That call wrote the same lines over and over, so it was broken off, and nothing was done with it: every file is as it was before. Do it in small pieces now. To change a file: edit_file with only the few lines that change, once for each place. For a new file: write each part once and then end the call.";

constexpr int kLight = 2000;                       // tokens of thought with "low": it is to be a light one
constexpr double kFromPages = 0.2;                 // the highest temperature for what is made of pages, and for calls
int effort_of(const Json& options);                // 0: no thinking, to 3
std::tm local_day(int& number);                    // number: of the day, another one for each
std::string today(const std::tm& day);             // for the model
std::string in_force(const std::string& rules);    // what the user wants to be kept to always, as the model is told
std::string tidy(std::string told);                // without line breaks at its beginning
bool in_japanese(const std::string& text);

}  // namespace mk
