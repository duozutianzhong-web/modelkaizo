#include "tune.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <fstream>
#include <random>
#include <thread>

#include "system_load.h"

namespace mk {
namespace {
constexpr int kMostThreads = 1024, kMostReads = 16;

double median(std::vector<double> v) { std::sort(v.begin(), v.end()); return v.empty() ? 0 : v[v.size() / 2]; }

// Runs the same passes on different numbers of threads, taking turns, and takes them back each time.
std::vector<Tuning::Passes> measure_threads(Model& m, double seconds) {
    struct One { int threads; std::vector<double> ms[std::size(kPassSizes)], cpu; };
    const double end = now_s() + seconds; const int all = std::min(usable_processors(), kMostThreads), cores = std::clamp(physical_cores(), 1, all);
    std::vector<int> ids = m.tok.encode("A lighthouse keeper once wrote down everything that passed his window: ships, storms, birds, and the slow change of the light. def mean(values): return sum(values) / len(values)");
    while (ids.size() < 48) ids.push_back(ids.empty() ? 0 : ids[ids.size() % 7 % ids.size()]);
    auto s = m.new_state(); std::vector<float> lg(size_t(16) * m.vocab_out()); m.forward(*s, ids.data(), 32, lg.data(), 1); m.accept(*s, 32);
    auto pass = [&](int n) { const double t = now_s(); m.forward(*s, &ids[32], n, lg.data(), n); const double ms = (now_s() - t) * 1000; m.accept(*s, 0); return ms; };
    std::vector<One> tried; auto of = [&](int n) -> One& { for (auto& x : tried) if (x.threads == n) return x; tried.push_back({n, {}, {}}); return tried.back(); };
    auto visit = [&](int n) {
        One& x = of(n); m.set_threads(n, false); pass(1); const double c = cpu_seconds();
        for (size_t k = 0; k < std::size(kPassSizes); k++) x.ms[k].push_back(pass(kPassSizes[k]));
        x.cpu.push_back((cpu_seconds() - c) * 1000);
    };
    auto result = [&] { std::vector<Tuning::Passes> r; for (auto& x : tried) { r.push_back({x.threads, {}, median(x.cpu)}); for (auto& v : x.ms) r.back().ms.push_back(median(v)); } return r; };
    auto total = [&](int n) { double sum = 0; for (auto& v : of(n).ms) sum += median(v); return sum; };
    pass(16); pass(16);  // the experts they need are in RAM from now on
    std::vector<int> go; if (all > cores) go.push_back(all); for (int n = cores; n > 0; n -= std::max(1, n / 4)) go.push_back(n);
    double best = 1e30; for (int n : go) { if (now_s() > end) break; visit(n); const double t = total(n); if (n < cores && t > 1.25 * best) break; best = std::min(best, t); }  // fewer will be slower still
    for (int round = 0; now_s() < end && round < 8; round++) {
        const int b = choose_threads(result()); go.clear(); best = 1e30; for (auto& x : tried) best = std::min(best, total(x.threads));
        for (int n = 1; n <= all; n++) if (std::abs(n - b) <= 1 || (std::any_of(tried.begin(), tried.end(), [&](const One& x) { return x.threads == n; }) && total(n) < 1.1 * best)) go.push_back(n);
        if (round % 2) std::reverse(go.begin(), go.end());
        for (int n : go) if (now_s() < end) visit(n);
    }
    auto r = result(); std::sort(r.begin(), r.end(), [](auto& a, auto& b) { return a.threads < b.threads; }); return r;
}

std::string key_of(const Options& o) {
    const Machine c = SystemLoad(".").machine(); std::string s = "1 " + c.cpu + " " + std::to_string(c.cores) + "/" + std::to_string(usable_processors()) + " " + kernels().name + " " + std::to_string(c.cpu_limit) + " " + std::to_string(std::filesystem::file_size(fs_path(o.path))) + " " + std::to_string(o.ram);
    for (char& x : s) if (x == '\n' || x == '\r') x = ' ';
    return s;
}
}  // namespace

std::vector<Tuning::Reads> measure_reads(const File& f, size_t size, const std::vector<int>& at_once, double seconds) {
    std::vector<Tuning::Reads> r; const uint64_t places = (f.size() - size) / kPage + 1; Buffer b(size * *std::max_element(at_once.begin(), at_once.end()));
    for (int n : at_once) {
        std::atomic<uint64_t> got{0}; std::atomic<bool> bad{false}; const double t = now_s(); std::vector<std::thread> th;
        for (int i = 0; i < n; i++) th.emplace_back([&, i] { std::mt19937_64 at(uint64_t(n * 100 + i)); try { while (now_s() < t + seconds) { f.read_at(b.p + i * size, size, at() % places * kPage); got += size; } } catch (...) { bad = true; } });
        for (auto& x : th) x.join();
        if (bad) return {};
        r.push_back({n, double(got) / (now_s() - t)});
    }
    return r;
}
std::vector<Tuning::Reads> measure_reads(const std::string& path) {
    constexpr size_t kRead = 1300000 / kPage * kPage; File f; f.open(path, true); if (f.size() < 64 * kRead) return {};
    return measure_reads(f, kRead, {1, 2, 4, 8, kMostReads}, 0.4);
}
// The fewest that are nearly as fast as any. At least 4, for the short reads of the attention memory gain more from company.
int choose_reads(const std::vector<Tuning::Reads>& r) {
    double best = 0; for (auto& x : r) best = std::max(best, x.rate);
    for (auto& x : r) if (x.at_once >= 4 && x.rate >= 0.95 * best) return x.at_once;
    return 8;
}
// The fastest, all lengths of a pass counting the same; one less if that costs under 3%: a thread less leaves more to other programs.
int choose_threads(const std::vector<Tuning::Passes>& p) {
    if (p.empty()) return 0;
    std::vector<double> least(p[0].ms.size(), 1e30); for (auto& x : p) for (size_t k = 0; k < least.size(); k++) least[k] = std::min(least[k], x.ms[k]);
    auto slow = [&](const Tuning::Passes& x) { double s = 0; for (size_t k = 0; k < least.size(); k++) s += x.ms[k] / std::max(1e-9, least[k]); return s; };
    const auto& best = *std::min_element(p.begin(), p.end(), [&](auto& a, auto& b) { return slow(a) < slow(b); });
    for (auto& x : p) if (x.threads == best.threads - 1 && slow(x) < 1.03 * slow(best)) return x.threads;
    return best.threads;
}

bool keep_tuning(const std::string& path, const std::string& key, const Tuning& t) { std::ofstream f(fs_path(path + ".tune")); f << key << "\n" << t.threads << " " << t.io_threads << "\n"; f.close(); return !f.fail(); }
Tuning kept_tuning(const std::string& path, const std::string& key) {
    std::ifstream f(fs_path(path + ".tune")); std::string line(key.size() + 1, 0); f.read(line.data(), (std::streamsize)line.size()); Tuning t;
    if (!f || line != key + "\n" || !(f >> t.threads >> t.io_threads) || t.threads < 1 || t.threads > usable_processors() || t.io_threads < 1 || t.io_threads > kMostReads) return {};
    return t;
}

std::unique_ptr<Model> open_tuned(Options o, Tune when, Tuning* used) {
    const bool free = o.threads <= 0; const std::string key = free ? key_of(o) : ""; Tuning t; if (free && when != Tune::AGAIN) t = kept_tuning(o.path, key);
    const bool measure = free && !t.threads && when != Tune::NEVER;
    if (measure) { std::printf("このPCに合う設定を測っています(このモデルでは初回だけ、最長30秒)...\n"); std::fflush(stdout); }
    if (measure || when == Tune::AGAIN) { t.reads = measure_reads(o.path); t.io_threads = choose_reads(t.reads); }
    if (o.io_threads <= 0) o.io_threads = t.io_threads ? t.io_threads : 8;
    if (free) o.threads = t.threads;
    auto m = open_model(o);
    if (measure) {
        SystemLoad load("."); t.passes = measure_threads(*m, 15); const Load l = load.measure(); t.threads = choose_threads(t.passes); m->time = {}; m->ws->stats = {};
        t.disturbed = l.cpu >= 0 && l.own_cpu >= 0 && (l.cpu - l.own_cpu) * load.machine().threads > 25;  // others used more than a quarter of a processor: good for now, but not for ever
        if (!t.disturbed) keep_tuning(o.path, key, t);
    }
    if (free) m->set_threads(t.threads > 0 ? t.threads : m->pool.most(), true);
    t.threads = m->pool.most(); t.io_threads = o.io_threads; if (used) *used = t;
    return m;
}

}  // namespace mk
