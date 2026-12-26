// `modelkaizo start`: everything between a double click and the open chat page, for people who do not use a command line.
#pragma once
#include <map>
#include <string>

namespace mk {
// Returns the model to open: the one in settings.txt in the current folder, or else it asks which one, and downloads, checks and converts
// it. What else that file says is added to `options`. Empty: the chat is running already and its page has been opened.
std::string model_to_start(std::map<std::string, std::string>& options);
std::string chat_at(const std::string& url);   // what a chat that runs there on this PC says about itself, or nothing
void remember_model(const std::string& path);  // for the next start, once it has proved to work
}  // namespace mk
