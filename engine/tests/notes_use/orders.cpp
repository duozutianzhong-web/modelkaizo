// Asks the model of each wish in a file [[set, asked, _, action, words, wish], ...] whether the change was asked for: orders MODEL FILE.json. MK_DEBUG_SEARCH=1 shows the two scores.
#include <cstdio>
#include <fstream>
#include <sstream>
#include "chat.h"
#include "json.h"
#include "platform.h"
using namespace mk;
int main(int, char** v) {
    Options o; o.path = v[1]; o.ram = 5ull << 30; o.context = 4096; const auto model = open_model(o); Model& m = *model; ChatFormat f = ChatFormat::of(m.ws->dir, m.tok);
    SearchNeed n(m, f, SearchNeed::ORDER); n.learn("/dev/null"); std::ifstream in(v[2]); std::stringstream s; s << in.rdbuf(); const Json j = Json::parse(s.str());
    for (size_t i = 0; i < j.a.size(); i++) { std::fprintf(stderr, "#%zu ", i); { const bool y = n.alone(j.a[i].a[5].s), k = j.a[i].a[1].n > 0; std::printf("%s asked %d said %d sounds %d  %s | %s\n", y == k ? "ok   " : "WRONG", k, y, SearchNeed::sounds(j.a[i].a[4].s), j.a[i].a[4].s.c_str(), j.a[i].a[3].s.c_str()); std::fflush(stdout); } }
}
