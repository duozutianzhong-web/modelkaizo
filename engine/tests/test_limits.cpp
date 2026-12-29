// What the program says when it had to keep short how far the model sees.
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
    // The 26B with experts: 1.5 GB of other weights, 12.6 of experts, 1.8 for the conversation, the guesser and work.
    const auto guesses = [](double ram, double card) { return std::string(Transformer::room_to_guess(uint64_t(ram * 1e9), 1800000000, 1500000000, uint64_t(card * 1e9), 12600000000) ? "guesses" : "none"); };
    check(guesses(5, 0), "none", "with little room experts are worth more than guesses"); check(guesses(5, 6.4), "guesses", "weights on the card take no RAM"); check(guesses(6, 0), "guesses", "a limit with room for both"); check(guesses(5, 0.3), "none", "a card that takes few of them");
    return bad != 0;
}
