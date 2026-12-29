#include "agent_rules.h"

#include <cstdlib>
#include <map>
#include <stdexcept>
#include <string>

#include "places.h"

namespace mk {
namespace {
constexpr struct { const char* name; bool AgentRules::*at; } kTools[] = {{"pc", &AgentRules::pc}, {"search", &AgentRules::search}, {"notes", &AgentRules::notes}, {"write", &AgentRules::write}};
constexpr struct { const char *name, *title; int AgentRules::*at; int least, most; } kLimits[] = {{"minutes", "1回の仕事の時間(分)", &AgentRules::minutes, 5, 480}, {"steps", "1回の仕事の手数", &AgentRules::steps, 10, 300}};
AgentRules changed(AgentRules r, const Json& to) {
    if (auto* x = to.find("start")) { if (x->s != "plan" && x->s != "now") throw std::runtime_error("エージェントの設定「任せ方」がわかりません: " + x->s); r.at_once = x->s == "now"; }
    for (auto& t : kTools) if (auto* x = to.find(t.name)) { if (x->type != Json::Bool) throw std::runtime_error(std::string("エージェントの設定がわかりません: ") + t.name); r.*t.at = x->b; }
    for (auto& l : kLimits) if (auto* x = to.find(l.name)) { if (x->type != Json::Number || !(x->n >= l.least && x->n <= l.most)) throw std::runtime_error(std::string("エージェントの設定「") + l.title + "」は" + std::to_string(l.least) + "から" + std::to_string(l.most) + "までです。"); r.*l.at = int(x->n); }
    return r;
}
}  // namespace

AgentRules AgentRules::kept() {
    const auto s = places::settings(); AgentRules r; const auto take = [&](const std::string& name, const auto& as) { if (const auto i = s.find("agent_" + name); i != s.end()) try { r = changed(r, Json::object({{name, as(i->second)}})); } catch (const std::exception&) {} };
    take("start", [](const std::string& v) { return Json(v); }); for (auto& t : kTools) take(t.name, [](const std::string& v) { return v == "on" || v == "off" ? Json(v == "on") : Json(); }); for (auto& l : kLimits) take(l.name, [](const std::string& v) { return Json(std::atof(v.c_str())); });
    return r;
}
Json AgentRules::told() const {
    Json j = Json::object({{"start", at_once ? "now" : "plan"}}); for (auto& t : kTools) j.set(t.name, this->*t.at); for (auto& l : kLimits) j.set(l.name, this->*l.at);
    return j;
}
void AgentRules::change(const Json& to) {
    const AgentRules r = changed(kept(), to), usual; std::map<std::string, std::string> s{{"agent_start", r.at_once ? "now" : ""}};  // no line for what is usual
    for (auto& t : kTools) s[std::string("agent_") + t.name] = r.*t.at == usual.*t.at ? "" : r.*t.at ? "on" : "off";
    for (auto& l : kLimits) s[std::string("agent_") + l.name] = r.*l.at == usual.*l.at ? "" : std::to_string(r.*l.at);
    places::change_settings(s);
}

}  // namespace mk
