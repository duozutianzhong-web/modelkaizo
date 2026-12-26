// `modelkaizo start`: everything between a double click and the open chat page, for people who do not use a command line.
#pragma once
#include <map>
#include <string>

namespace mk {
// Returns the model to open: the one in settings.txt, see places.h, or else what an earlier folder has, if
// he agrees, or else it asks which one, and downloads, checks and converts it. What else that file says is added to `options`. Empty: the chat is running already and its page has been opened.
std::string model_to_start(std::map<std::string, std::string>& options);
std::string chats_to_open(const std::string& model, const std::map<std::string, std::string>& options);  // the folder with the conversations
void remember(const std::string& model, const std::string& chats);  // for the next start, once the model has proved to work. chats: empty if they lie where they are looked for anyway
std::string chat_at(const std::string& url);   // what a chat that runs there on this PC says about itself, or nothing
}  // namespace mk
