// who MODEL SCRATCH SET.json OUT.json: the program's own look_up() with a written-down call of the model; the result as the model gets it.
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <set>
#include <map>
#include <deque>
#include <iostream>
#include <thread>
#include <condition_variable>
#include <mutex>
#include <algorithm>
#define private public
#include "chat.h"
#undef private
#include "json.h"
#include "request.h"
using namespace mk;
int main(int argc, char** argv) try {
    Options o; o.path = argv[1]; o.ram = 2000000000; o.context = 4096; auto m = open_model(o); std::stringstream s; s << std::ifstream(argv[3]).rdbuf(); const Json set = Json::parse(s.str()); Json out = Json::array(); const std::string W = std::string(std::getenv("WHO")) + "/";
    for (const Json& c : set.a) {
        { std::ofstream f(W + "now.json"); f << c.dump(); }
        ChatEngine e(*m, argv[2]); e.reading_ = 100; ChatEngine::Call x; x.name = "web_search"; x.goal = c.str("goal"); for (auto& q : c.find("queries")->a) x.queries.push_back(q.s);
        Json sources = Json::array(), who = Json::array(), works = Json::array(); const Listed l = listed(c.str("q")); for (auto& n : l.names) who.a.push_back(n); for (auto& n : l.works) works.a.push_back(n); std::string guard; const std::vector<std::string> read; const ChatEngine::Reach may{true, false, guard, read, ""};
        const std::string r = e.look_up({x}, c.str("q"), Json::array(), Json::array(), sources, false, {}, may, [](const Json&) {});
        out.a.push_back(Json::object({{"id", c.str("id")}, {"listed", who}, {"works", works}, {"result", r}}));
    }
    std::ofstream(argv[4]) << out.dump(); return 0;
} catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); return 1; }
