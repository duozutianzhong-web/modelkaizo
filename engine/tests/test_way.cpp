// The one figure of a download, with the steps and times that the model with 8 bits took on a real machine
#include <cstdio>
#include "way.h"

using namespace mk;
static int bad = 0;
static void check(bool ok, const char* what, double is = 0) { std::printf("%s %s", ok ? "ok  " : "FAIL", what); if (!ok) std::printf(" (%g)", is); std::printf("\n"); bad += !ok; }

int main() {
    const uint64_t G = 1000000000, table = 22 * G, rest = 40 * G, all = table + rest, made = 38 * G; Way w(all, table, made); double now = 100, before = 0, most = 0, worst = 1, jump = 0, last = 0; bool falls = false;
    const auto tell = [&](Progress::Step s, uint64_t done, uint64_t of) { w.at({s, done, of, 0}, now); falls |= w.done < before; most = std::max(most, w.done - before); before = w.done; };
    tell(Progress::Loading, 0, all); check(w.left == 0, "no time before anything has come", w.left);
    for (int i = 1; i <= 160; i++) now += 0.5, tell(Progress::Loading, table * i / 160, all);
    check(w.done > 0.25 && w.done < 0.4 && w.got == table, "the table is there, which is not a third of the way", w.done);
    for (int i = 0; i <= 400; i++) now += 0.5, tell(Progress::Checking, table * i / 400, table);
    const double checked = w.done; check(checked > 0.3 && checked < 0.5, "and checked", checked); const double begun = now;
    for (int i = 1; i <= 1800; i++) {  // it stands for 5 seconds out of 10, while the experts are converted
        now += 0.5; const int k = i / 20 * 20 + std::min(20, i % 20 * 2); tell(Progress::Loading, table + rest * k / 1800, all);
        if (now - begun > 120 && i < 1500) { const double real = begun + 950 - now, x = w.left / real; worst = std::max(worst, std::max(x, 1 / x)); if (last > 0) jump = std::max(jump, std::abs(w.left - last) / last); } last = w.left;
    }
    check(worst < 1.6, "the time left is about right although it comes in bursts", worst); check(jump < 0.05, "and does not jump", jump); check(w.done < 0.97, "all has come, but it is not ready", w.done);
    for (int i = 0; i <= 100; i++) now += 0.5, tell(Progress::Checking, made * i / 100, made);
    check(!falls && most < 0.02 && w.done == 1 && w.left < 1, "it never falls, makes no leap and ends at the whole", most);

    Way on(all, table, made); on.at({Progress::Loading, 0, all, 0}, 1); on.at({Progress::Loading, table + rest / 2, all, 0}, 2); const double half = on.done; check(half > 0.6 && half < 0.8, "it goes on where an earlier one has stopped", half);
    on.at({Progress::Waiting, table + rest / 2, all, 0}, 3); check(on.done == half && on.left == 0, "without a connection it stands, and nobody knows how long", on.left);
    on.at({Progress::Broken, 0, all, 0}, 4); on.at({Progress::Loading, table, all, 0}, 5); check(on.done < half, "a broken file comes again, and it says so", on.done);

    Way eyes(G, G, 0); eyes.at({Progress::Loading, G, G, 0}, 1); check(eyes.done > 0.6 && eyes.done < 1, "one file: loaded, not yet checked", eyes.done); eyes.at({Progress::Checking, G, G, 0}, 2); check(eyes.done == 1, "and checked", eyes.done);
    std::printf(bad ? "%d FAILED\n" : "all ok\n", bad); return bad != 0;
}
