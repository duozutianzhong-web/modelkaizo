#include <fstream>
#include <sstream>
#include <string>
#include <map>
#include <vector>
#include <thread>
#include <atomic>
#include <chrono>
#define private public
#include "machine.cpp"
#include <cstdio>
#include <cstdlib>
#include <random>
using namespace mk;
// true speed curves (relative time for each thread count), noise as in real passes
int main() {
    std::mt19937 g(1); std::normal_distribution<double> N; std::uniform_real_distribution<double> U;
    struct Case { const char* name; int fast, all, threads; double (*t)(int); } cs[] = {
        {"4 cores, scales", 4, 4, 4, [](int k) { return 0.1 + 0.9 / k; }},
        {"4 cores 8 threads, SMT hurts", 4, 4, 8, [](int k) { return k <= 4 ? 0.1 + 0.9 / k : 0.40; }},
        {"4 cores 8 threads, SMT helps 15%", 4, 4, 8, [](int k) { return k <= 4 ? 0.1 + 0.9 / k : k == 6 ? 0.30 : 0.28; }},
        {"8 cores, memory full at 4", 8, 8, 16, [](int k) { return k <= 4 ? 0.1 + 0.9 / k : 0.325; }},
        {"2 P + 8 E", 2, 10, 12, [](int k) { return k <= 2 ? 0.1 + 0.9 / k : 0.1 + 0.9 / (2 + 0.45 * (k > 10 ? 8 : k - 2)); }},
        {"16 cores, best 8, slower beyond", 16, 16, 32, [](int k) { return k <= 8 ? 0.05 + 0.95 / k : 0.17 + 0.004 * (k - 8); }}};
    for (auto& c : cs) for (int seed = 0; seed < 4; seed++) {
        Pace p(0, false); p.steps_.clear(); for (int k : {1, 2, 3, 4, 6, 8, 12, 16, 24, 32, c.fast, c.all, c.threads}) if (k <= c.threads) p.steps_.push_back(k);
        std::sort(p.steps_.begin(), p.steps_.end()); p.steps_.erase(std::unique(p.steps_.begin(), p.steps_.end()), p.steps_.end());
        p.at_ = int(std::find(p.steps_.begin(), p.steps_.end(), c.all) - p.steps_.begin()); p.free_ = 64; p.seen_ = 1e300; double used = 0, best = 1e9, still = 0; for (int k : p.steps_) best = std::min(best, c.t(k)); std::string way; int last = -1; double at200 = 0;
        for (int i = 0; i < 6000; i++) { const int n = 1 + int(5 * U(g)); const int k = p.next(n); const double w = 1 + 0.4 * (n - 1); double t = c.t(k) * w * std::exp(0.2 * N(g)); if (U(g) < 0.03) t += 0.5; p.done(n, t); used += c.t(k) * w; still += best * w; if (i == 199) at200 = used / still; if (p.at_ != last) { way += " " + std::to_string(p.steps_[p.at_]) + "@" + std::to_string(i); last = p.at_; } }
        printf("%-34s time against the best number: %.3f in the first 200 passes, %.3f in 6000; %s\n", c.name, at200, used / still, way.c_str());
    }
}
