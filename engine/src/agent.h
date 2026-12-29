// The agent: a goal instead of a question. Here is what is no matter of the model: the plan and how far it is, what is told at each step, when it goes round
// in circles, and what its report may claim. How it is kept, too: as one text, written after every round. The engine works through it in chat_agent.cpp.
#pragma once
#include <set>
#include <string>
#include <vector>

#include "chat_format.h"
#include "json.h"

namespace mk {

// What it may do. In the settings file: agent_start, agent_pc, agent_web, agent_notes, agent_write, agent_minutes, agent_rounds.
struct AgentRules {
    bool show = true;                                              // its plan is shown first, and waits for a yes
    bool pc = true, web = true, notes = true, write = false;       // the tools; those that are switched off for the conversation stay so
    int minutes = 30, rounds = 40;                                 // of one goal: 5 to 480, 10 to 300
    static AgentRules kept();
    static void change(const Json& to);  // {start: "show" or "go", tools: {pc, web, notes, write}, minutes, rounds}, any part of it. Throws, for people
    Json told() const;                   // the same
};

class AgentWork {
public:
    static const std::vector<Function> kFunctions;  // plan and step_done
    static const char* const kUse;
    enum Phase { PLAN, WORK, CHECK, REPORT, DONE };
    struct Step { std::string text, state = "open", result; int rounds = 0; };  // state: open, now, done, failed

    AgentWork() = default;
    explicit AgentWork(std::string goal) : goal(std::move(goal)) {}
    static AgentWork from(const std::string& kept);  // throws if it is none
    std::string kept() const;

    // --- What is kept
    std::string goal, wait; Phase phase = PLAN;   // wait: why it does not go on by itself: "ask", "paused", "stopped", "limit"; empty: it does
    struct Demand { std::string text, state, by; };  // state: "met", "unmet", or "unshown": said to be met, but no run and no file shows it
    std::vector<Demand> demands; size_t judged = 0;  // what was asked for, as the last check has found it, and how long the log was then
    std::vector<Step> plan; std::vector<std::string> wishes;  // wishes: what the person said meanwhile
    Json now = Json::array();                     // the rounds that the model still sees: {say, call, result}
    Json log = Json::array();                     // all of them, for the page: {step, say, run, search}
    Json of_notes = Json::array();                // those that have read the notes, as steps of an answer
    Json sources = Json::array(), searches = Json::array(); std::string guard;
    int rounds = 0, checks = 0; double seconds = 0; bool ran = false, good = true, over = false, urged = false;  // ran, good: something was run, the last run ended well; urged: it was told to run what it had not; over: the time or the rounds are at their end

    // --- The plan
    int open() const;                              // the number of the step that is open, from 0; -1: none
    // Of what the model wrote, one in a line. Steps that are done stay. False if there is none in it.
    bool lay(const std::string& steps);
    // The answer for the model. The open step ends. Its rounds stay in `now` as long as the memory has room for them; once they are forgotten, its result is what remains.
    std::string step_done(const std::string& result, bool failed = false);
    std::vector<std::string> untried() const;      // programs that it has written and never run
    void add(const std::string& step);             // one that a check has asked for
    Json shown() const;                            // [{text, state, result}]

    // --- What the model is told. files: of /work, as CodeTools::there() tells them
    std::string to_plan(const std::string& files) const;
    std::string to_work(const std::string& files) const;
    std::string to_check(const std::string& contents) const;
    std::string to_report(const std::string& contents) const;
    std::string runs() const;                      // the latest ones by their numbers, for the check
    void judge(const std::string& said, const std::vector<std::string>& files);  // fills `demands` from what a check says: a run it names must have ended well, and after the last change
    bool shows(const std::string& by, const std::vector<std::string>& files) const;
    std::string table() const;                     // of them, for the report; empty if nothing is to be said, or something was done since
    static bool of_web(const std::string& goal);  // it asks for a search
    std::vector<std::string> lacks(const std::string& said) const;  // what a check has found; empty: all is right
    static std::string shorter(const Json& now, size_t i);          // the result of round i, cut if it is an older one

    // --- Whether it gets anywhere
    // How often this call has had this outcome in the open step, this time included.
    int same(const std::string& call, const std::string& outcome);
    // What has to be said behind the report: runs, searches and files that there were not. files: those that lie in /work.
    std::string closing(const std::string& report, const std::vector<std::string>& files) const;
    static std::string summary(const Json& agent);  // of one that has no report yet, for a later question

private:
    std::vector<std::pair<std::string, int>> seen_;
    std::string so_far() const;
};

}  // namespace mk
