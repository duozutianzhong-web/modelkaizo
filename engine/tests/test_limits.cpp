// What the program says when it had to keep short how far the model sees.
#include <algorithm>
#include <cstdio>
#include "pc_limits.h"
#include "transformer.h"

using namespace mk;
static int bad = 0;
static void check(const std::string& is, const std::string& want, const char* what) { const bool ok = is == want; std::printf("%s %s%s\n", ok ? "ok  " : "FAIL", what, ok ? "" : (": " + is).c_str()); bad += !ok; }

int main() {
    const auto said = [](double ram, int64_t context, bool shortened, bool guided, bool given = false) {
        auto m = no_model({}); m->opt.ram = uint64_t(ram * 1e9); m->opt.context = context; m->shortened = shortened; std::map<std::string, std::string> o; if (given) o["ram"] = "5";
        limits::given(o, guided); limits::opened(*m, [](int) {}); const Json j = limits::state(); return j.str("view");
    };
    const std::string at = "メモリの上限が1.0GBなので、一度に見渡せる長さを約", more = "トークンにしました。「設定」の「速さと使う量」でメモリの上限を上げると長くなります。", start = "トークンにしました。起動するときの --ram を増やすと長くなります。";
    check(said(1, 4096, true, true), at + "4千" + more, "how long it is, and what to do about it"); check(said(1, 16384, true, true), at + "1万6千" + more, "a longer one");
    check(said(1, 4096, true, false), at + "4千" + start, "started with `serve`"); check(said(1, 4096, true, true, true), at + "4千" + start, "--ram on the command line"); check(said(9000, 8192, true, true), "メモリの上限が9000.0GBなので、一度に見渡せる長さを約8千トークンにしました。", "no advice where there is no more memory");
    check(said(1, 4096, false, true), "", "nothing if somebody wished for it, or the model sees no further"); check(said(1, 32768, true, true), "", "nor if it is long enough");
    { auto m = no_model({}); m->opt.ram = 0; limits::given({}, true); limits::opened(*m, [](int) {}); const Json j = limits::state(), *r = j.find("ram"), *t = j.find("threads"); check(r && t && r->num("now") > 0 && r->num("now") == r->num("usual") && r->num("least") > 0 && t->num("now") == t->num("usual") ? "both" : j.dump(), "both", "without a model: what the next one will get"); }
    // The 26B with experts: 1.5 GB of other weights, 12.6 of experts, 1.8 for the conversation, the guesser and work.
    const auto guesses = [](double ram, double card) { return std::string(Transformer::room_to_guess(uint64_t(ram * 1e9), 1800000000, 1500000000, uint64_t(card * 1e9), 12600000000) ? "guesses" : "none"); };
    check(guesses(5, 0), "none", "with little room experts are worth more than guesses"); check(guesses(5, 6.4), "guesses", "weights on the card take no RAM"); check(guesses(6, 0), "guesses", "a limit with room for both"); check(guesses(5, 0.3), "none", "a card that takes few of them");
    // The 31B in 3 bits, 60 layers of 197 MB, on a card with 7 GB for it: which layers stay there, are computed here, or come for their turn.
    const auto shares = [](double ram, double bus, double disk, double own = 1e9) {
        std::vector<uint64_t> bytes(60, 197500000), beside(60, 17800000); WeightStore::Carry c; c.layers = -1; c.paces = {1 / 200e9, 1 / (bus * 1e9), 1 / 30e9, 1 / (disk * 1e9)}; c.room = [&](uint64_t) { return uint64_t(ram * 1e9); }; c.own = uint64_t(own * 1e9);
        std::string r; for (auto s : WeightStore::shares(bytes, beside, 6960000000, c)) r += "hsc"[s]; return r;
    };
    const auto count = [](const std::string& s, char k) { return std::to_string(std::count(s.begin(), s.end(), k)); };
    const std::string fast = shares(8, 22, 3), slow = shares(8, 12, 3); check(count(fast, 'c'), "16", "layers that come over a fast bus"); check(count(slow, 'c'), "10", "and over a slow one"); check(fast.find("cc") == std::string::npos ? "never" : "twice", "never", "one after the other");
    check(count(shares(8, 22, 3, 1.6), 'c'), "8", "no more than lie in our own memory, if the system keeps the rest"); check(shares(3, 22, 3), "", "none if the SSD holds up the pass"); check(shares(8, 2, 3), "", "none if the bus is slower than the processor");
    return bad != 0;
}
