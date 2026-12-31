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
    struct Step { std::string text, state = "open", result; int rounds = 0; bool said = false; };  // state: open, now, done, failed; said: by the person meanwhile

    AgentWork() = default;
    explicit AgentWork(std::string goal) : goal(std::move(goal)) {}
    static AgentWork from(const std::string& kept);  // throws if it is none
    std::string kept() const;

    // --- What is kept
    std::string before;                           // what the person said in the conversation before the goal, and the last answer
    std::string means;                            // the goal in full words, by the model: 「マイクら」 told as it was typed, a step on its own did not know what server was meant
    std::string goal, wait; Phase phase = PLAN;   // wait: why it does not go on by itself: "ask", "paused", "stopped", "limit", "search": the search service refuses more for a while; empty: it does
    std::vector<Step> plan; std::vector<std::string> wishes;  // wishes: what the person said meanwhile
    Json now = Json::array();                     // the rounds that the model still sees: {say, call, result}
    Json log = Json::array();                     // all of them, for the page: {step, say, run, search}
    Json of_notes = Json::array();                // those that have read the notes, as steps of an answer
    Json sources = Json::array(), searches = Json::array(); std::string guard;
    std::vector<std::string> failed;                               // those of `searches` that got no answer from the service
    int rounds = 0, checks = 0; double seconds = 0; bool ran = false, good = true, over = false, urged = false, away = false;  // away: it is about what lies on the person's own PC, and nothing of that is here (not kept); ran, good: something was run, the last run ended well; urged: it was told to run what it had not; over: the time or the rounds are at their end

    // --- The plan
    std::string little_left(int most) const;       // what the model is told once a quarter of its rounds is left. Empty: there are more
    int open() const;                              // the number of the step that is open, from 0; -1: none
    // Of what the model wrote, one in a line. Steps that are done stay. False if there is none in it.
    bool lay(const std::string& steps);  // nor are those lost that the person has asked for
    void lay_away();  // the plan for a goal that is about what is not here: a model planned to search for it, step after step, and made it up in the end
    // The answer for the model. The open step ends. Its rounds stay in `now` as long as the memory has room for them; once they are forgotten, its result is what remains.
    std::string step_done(const std::string& result, bool failed = false);
    bool built() const;  // whether it wrote or changed a program or a page
    std::vector<std::string> untried() const;
    std::vector<std::string> to_try() const;   // those of them that can be tried here: a script that starts a server on the PC of the user cannot
    std::string strewn() const;  // for the model, if its last run has put a data file among the user's files: whether that is only from trying
    std::vector<std::string> tidy(const std::vector<std::string>& there);  // what it made only for trying and is to be deleted at the end: notes that in the record      // programs that it has written and never run
    void add(const std::string& step);             // one that a check has asked for
    void wish(const std::string& what);            // what the person says meanwhile
    bool nothing() const;                          // no step came to a result
    Json shown() const;                            // [{text, state, result}]

    // --- What the model is told. files: of /work, as CodeTools::there() tells them
    std::string to_plan(const std::string& files) const;
    static std::string to_mean(const std::string& goal);  // behind it: first the goal in full words. What comes is given to mean()
    static std::string then_plan(const std::string& goal);
    void mean(const std::string& said);
    std::string to_work(const std::string& files) const;
    std::string to_check(const std::string& contents) const;
    std::string to_report(const std::string& contents) const;
    std::string changed(const std::string& path) const;  // in which step a file of the user was changed last, for the check
    static bool of_web(const std::string& goal);  // it asks for a search
    bool needs_web() const;                       // it does, nothing was found so far, and the person has not said to go on without
    bool no_web() const;                          // the person has said meanwhile that it is to go on without a search
    bool web = false;                             // the web can be searched; not kept
    int shut = 0;                                 // for so many minutes the web cannot be searched; not kept
    static bool of_his(const std::string& goal);  // it is about files that lie on the person's own PC
    std::vector<std::string> lacks(const std::string& said) const;  // what a check has found; empty: all is right
    void mend(const std::vector<std::string>& what);  // a step for what the check has found
    // What was asked for by its name and stands in none of the files (path and text): another thing was made. Empty: all is right, or it is not known.
    std::string missing(const std::string& files) const;
    // What the instructions for a server leave out though it cannot work without: nothing of it can be tried here, and the model passes them as they are.
    std::vector<std::string> gaps(const std::string& files) const;
    // Scripts that the instructions tell to start, and that nobody has written: the real Qwen4 told of a start_server.bat, and its own check found it only by chance.
    std::string unwritten(const std::vector<std::pair<std::string, std::string>>& files) const;
    // Where a text that was to call a function begins to write it in a form of its own, <web_search>, npos: nowhere. Nothing of that is done, and seen once, it is written again and again.
    static size_t like_call(const std::string& said);
    bool enough(const std::string& said) const;  // while a check is written: more of it would not be used, or it says the same again
    // Of what a search is to ask, only what this work has not asked before, each once and 4 at most: a small model asks the same again and again, each time with more
    // of the same behind it. False: there is nothing new in it.
    bool fresh(std::string& goal, std::vector<std::string>& queries) const;
    void went(const std::string& search, bool well);  // whether it reached the service: one that did not may be made again
    static constexpr const char* kAsked = "These words were searched for already";  // so begins the answer to one without
    bool to_look(int step) const;                 // something is to be looked up in this step
    static constexpr int kInStep = 14;           // rounds after which a step is told to come to an end
    int room(int step) const;                     // the rounds that a step may take: more if several were made one
    static std::string way(const std::string& goal);  // an address is to stay hidden from others: how that can be done at all, "" if nothing of the kind is asked for
    bool pass_looking();                          // the open step only looks something up, and the search service refuses more: on with the next one
    bool to_make(int step) const;                 // files are to be made in this step, and none was so far
    static std::string shorter(const Json& now, size_t i);          // the result of round i, cut if it is an older one

    // --- Whether it gets anywhere
    // How often this call has had this outcome in the open step, this time included.
    int same(const std::string& call, const std::string& outcome);
    int went_well(int step) const;    // runs of this step that ended well since a file was last changed; 0 if this work has made no file, for then the runs are the work
    // Whether it has looked things up for long enough in this step: 1: it is told so, 2: it is time to go on. Only where files are to be made, in this step or a later one: research alone takes what it takes.
    int looked_up(int step) const;
    int nothing_new(int step) const;  // runs of this step that ended well and have only shown what an earlier one had, since a file was last changed
    // What has to be said behind the report: runs, searches and files that there were not. files: those that lie in /work.
    std::string closing(const std::string& report, const std::vector<std::string>& files) const;
    static std::string summary(const Json& agent);  // of one that has no report yet, for a later question

private:
    std::vector<std::pair<std::string, int>> seen_;
    std::string so_far() const;
};

}  // namespace mk
