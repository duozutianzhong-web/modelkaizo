// What the agent may do by itself, as the person whose PC it is chose it on the page. In the settings file: agent_start, agent_pc, agent_search,
// agent_notes, agent_write, agent_minutes, agent_steps. What the small PC may do stands in WorkshopRules, and holds for the agent, too.
#pragma once
#include "json.h"

namespace mk {

struct AgentRules {
    bool at_once = false;                                       // else it shows its plan first, and begins when the person says so
    bool pc = true, search = true, notes = true, write = true;  // the tools: the small PC, the web, reading notes, changing notes
    int minutes = 30, steps = 40;                               // of one piece of work: 5 to 480, and 10 to 300 rounds of tools

    static AgentRules kept();            // what cannot be read counts as not said
    Json told() const;                   // {start: "plan" or "now", pc, search, notes, write: true or false, minutes, steps}
    static void change(const Json& to);  // as in told(), any part of it; keeps them. Throws, for people, if something in it cannot be
};

}  // namespace mk
