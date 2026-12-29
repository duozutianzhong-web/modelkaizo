// What the page has the small PC (workshop.h) run, beside what the AI does there (chat.cpp): one after the other, each with the files of its
// conversation, its output as lines of JSON. engine/WORKSHOP.md tells what they are.
#pragma once
#include <condition_variable>
#include <functional>
#include <list>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "json.h"
#include "work_files.h"
#include "workshop.h"

namespace mk {

// How a program in this language is started: the name for its file and the command. file: it has a name already. Throws, for people, if that cannot be here.
struct Start { std::string file, command; };
Start start_of(const std::string& language, const std::vector<Workshop::Part>& parts, const std::string& file = "");

class Runs {
public:
    // whose: the person and his conversation. q: {run, files, command or language, code, input, rows, columns}. begin: once it is sure that it can be tried, else
    // it throws. send: a line; false: nobody takes it any more, as !alive(), which is asked ten times a second. That ends the run.
    void run(Workshop& pc, const WorkFiles& files, const std::string& whose, const Json& q, bool far, const std::function<bool()>& begin, const std::function<bool(const std::string&)>& send, const std::function<bool()>& alive);
    // To the run with this number, or without one to the first of the conversation. The first two throw "no such run".
    void input(Workshop& pc, const std::string& whose, const Json& q);  // {run, text} or {run, end: true}
    void resize(Workshop& pc, const std::string& whose, const Json& q);  // {run, rows, columns}
    void stop(const std::string& whose, const std::string& run = "");    // no number: all of them
private:
    struct One; std::shared_ptr<One> find(const std::string& whose, const Json& q) const;
    mutable std::mutex m_; std::condition_variable turn_; std::list<std::shared_ptr<One>> all_;  // the first one has its turn
};

}  // namespace mk
