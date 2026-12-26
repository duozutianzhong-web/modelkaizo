#include "bench_pc.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <random>
#include <stdexcept>
#include <thread>
#include <vector>

#include "kernels.h"
#include "server.h"
#include "system_load.h"

namespace mk {

Buffer ram_to_read() { Buffer b(size_t(3) << 28); std::memset(b.p, 1, b.n); return b; }

// One word of every line, a little ahead of itself as the kernels do. The best of a few rounds.
double ram_rate(const Buffer& b, int threads) {
    constexpr size_t kPart = size_t(1) << 20; constexpr int kRounds = 7; ThreadPool pool(threads); std::atomic<uint64_t> sum{0}; double best = 1e9;
    for (int round = 0; round < kRounds; round++) {
        const double t0 = now_s();
        pool.dynamic(int(b.n / kPart), 1, [&](int a, int e) {
            const auto* p = b.as<const uint64_t>(); uint64_t s = 0;
            for (size_t i = a * kPart / 8, end = e * kPart / 8; i < end; i += 32) { for (int k = 0; k < 32; k += 8) MK_PREFETCH(p + i + k + 256); s += p[i] + p[i + 8] + p[i + 16] + p[i + 24]; }
            sum.fetch_add(s, std::memory_order_relaxed);
        });
        best = std::min(best, now_s() - t0);
    }
    if (sum.load() != kRounds * (b.n / 64) * 0x0101010101010101u) throw std::runtime_error("the RAM returned something else than was written");
    return b.n / best / 1e9;
}

std::vector<Reads> measure_reads(const File& f, size_t size, const std::vector<int>& at_once, double seconds) {
    std::vector<Reads> r; const uint64_t places = (f.size() - size) / kPage + 1; Buffer b(size * *std::max_element(at_once.begin(), at_once.end()));
    for (int n : at_once) {
        std::atomic<uint64_t> got{0}; std::atomic<bool> bad{false}; const double t = now_s(); std::vector<std::thread> th;
        for (int i = 0; i < n; i++) th.emplace_back([&, i] { std::mt19937_64 at(uint64_t(n * 100 + i)); try { while (now_s() < t + seconds) { f.read_at(b.p + i * size, size, at() % places * kPage); got += size; } } catch (...) { bad = true; } });
        for (auto& x : th) x.join();
        if (bad) return {};
        r.push_back({n, double(got) / (now_s() - t)});
    }
    return r;
}

// ---- the calculation
// A pass over n tokens takes (fixed weights + experts of n tokens) / RAM + a share of the kernels' time * n + 1 ms, and the time the SSD does not keep up. Fitted
// to passes of the model on a machine with 4 cores of a Xeon; the shares of right guesses and the experts come from recorded answers.
namespace {
constexpr double kFixed = 2092, kGuess = 101;  // MB read from RAM in every pass, and for every guess
constexpr double kExperts[] = {415.8, 660.1, 862.8, 1012.2, 1170.7, 1294.2, 1428.0, 1532.0};  // MB of different experts for 1 to 8 tokens; 104 for each one more
constexpr double kRamShare = 0.85;  // of the best rate in the test, which is not kept up all the time
constexpr double kExpertMB = 1.299, kSsdShare = 0.6;  // of the best rate in the test: the engine's reads come in bursts, and from a file that was written long ago
constexpr double kToken = 0.65, kGuessWork = 0.16;  // the rest of the kernels' time runs beside the reading from RAM
constexpr int kMostGuesses = 14;
struct Writing {
    double shared;  // how much the experts grow with the tokens, compared with kExperts
    int usual;      // tokens of the passes in the recording
    std::vector<std::pair<double, double>> guesses;  // how often a guess is this sure, and how often it is right then
    double wait[9];  // for each computed token, in times a layer takes: if reading one expert takes 0.05, 0.1, 0.2, ... 12.8 of that time
};
const Writing kText{0.87, 1, {{.1114, .13}, {.1043, .2}, {.09, .29}, {.1351, .54}, {.0995, .52}, {.4597, .8587}}, {.025, .278, 1.705, 6.367, 18.75, 45.52, 99.70, 208.1, 424.8}};
const Writing kCode{1, 3, {{.0197, .0491}, {.0197, .1562}, {.0393, .3951}, {.0562, .3484}, {.0506, .4392}, {.0337, .6432}, {.0562, .4539}, {.0506, .7795}, {.6742, .931}}, {.204, 1.376, 4.813, 13.32, 32.18, 71.48, 150.4, 308.3, 624.0}};
}  // namespace

Expected expected_speed(bool code, double ram, double ssd, double work) {
    ram *= kRamShare; ssd *= kSsdShare;
    const Writing& w = code ? kCode : kText; const double token = kToken * work, guess = kGuess / ram + kGuessWork * work;
    auto pass = [&](int n) { const double mb = n <= 8 ? kExperts[n - 1] : kExperts[7] + 104 * (n - 8); return (kFixed + kExperts[0] + (mb - kExperts[0]) * w.shared) / ram + token * n + 1; };
    const double layer = pass(w.usual) / 40, x = std::log2(kExpertMB / ssd / layer / 0.05); const int at = std::clamp(int(std::floor(x)), 0, 7);
    const double wait = layer * w.wait[at] * std::pow(w.wait[at + 1] / w.wait[at], x - at); double t[kMostGuesses + 3] = {}; for (int n = 1; n < kMostGuesses + 3; n++) t[n] = pass(n) + wait * n;
    // The engine adds a guess as long as what it is likely to save is more than it costs. now[i]: how often the guesses so far are all right with probability exp(-i / 20).
    double best = t[1], kept = 1, size = 1; constexpr int kSteps = 141;
    for (int round = 0; round < 12; round++) {
        double now[kSteps] = {1}, ms = 0; kept = size = 0; auto stop = [&](double share, int n) { size += share * n; ms += share * t[n]; };
        for (int n = 1; n <= kMostGuesses + 1; n++) {
            double next[kSteps] = {}; const double more = t[n + 1] - t[n];
            for (int i = 0; i < kSteps; i++) {
                if (now[i] <= 1e-9) continue;
                const double sure = std::exp(-i / 20.0); kept += now[i] * sure; double gain = 0; for (auto& [share, right] : w.guesses) gain += share * std::max(0.0, sure * right * best - more);
                if (n > kMostGuesses || gain <= guess) { stop(now[i], n); continue; }
                ms += now[i] * guess;
                for (auto& [share, right] : w.guesses) {
                    if (sure * right * best <= more) { stop(now[i] * share, n); continue; }
                    const double to = std::min(kSteps - 1.0, i - 20 * std::log(right)); const int j = int(to); next[j] += now[i] * share * (1 - (to - j)); next[std::min(j + 1, kSteps - 1)] += now[i] * share * (to - j);
                }
            }
            std::copy(std::begin(next), std::end(next), now);
        }
        const double was = best; best = ms / kept; if (std::fabs(best - was) < 0.01) break;
    }
    return {1000 / best, kept, size, wait};
}

// ---- the measurements
namespace {
uint64_t mix(uint64_t x) { x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9u; x = (x ^ (x >> 27)) * 0x94d049bb133111ebu; return x ^ (x >> 31); }  // splitmix64: numbers no disk can compress
void fill(uint8_t* p, size_t n, uint64_t seed) { for (size_t i = 0; i < n; i += 8) { const uint64_t v = mix(seed + i * 0x9e3779b97f4a7c15u); std::memcpy(p + i, &v, 8); } }

// Matrices with random weights, and how long their product with 1 to 8 inputs takes when they are in the caches.
class Matrices {
public:
    explicit Matrices(std::vector<QMat> shapes) : mats_(std::move(shapes)) {
        size_t n = 0; int nc = 0; for (auto& m : mats_) { n += qmat_bytes(m.fmt, m.nr, m.nc); nc = std::max(nc, m.nc); }
        weights_.reset(n); fill(weights_.p, n, 1); uint8_t* p = weights_.p;
        for (auto& m : mats_) {
            const GroupLayout L = group_layout(m.fmt, m.nc); m.data = p; for (int g = 0; g < m.groups(); g += kPiece) pieces_.push_back({&m, g, std::min(g + kPiece, m.groups())});
            for (int g = 0; g < m.groups(); g++, p += L.stride) for (size_t i = m.fmt == Fmt::B8 ? L.scales : L.d; i < L.stride; i++) p[i] &= 0x3f;  // half floats: none is infinite
        }
        const size_t each = qinput_bytes(nc); values_.reset(8 * each); std::vector<float> x(nc);
        for (int i = 0; i < 8; i++) {
            for (int k = 0; k < nc; k++) x[k] = float(int(mix(uint64_t(i) * nc + k) % 1000)) / 500 - 1;
            uint8_t* b = values_.p + i * each; auto *q = reinterpret_cast<int8_t*>(b), *qp = q + align_up(nc, 64); b += 2 * align_up(nc, 64); auto* scale = reinterpret_cast<float*>(b); auto* sum = reinterpret_cast<int32_t*>(b + align_up(nc / 32 * 4, 64));
            kernels().quantize(x.data(), nc, q, qp, scale, sum); inputs_[i] = {nullptr, q, qp, scale, sum};
        }
    }
    double mb() const { return weights_.n / 1e6; }
    // ms for each input, the best of many rounds. A round goes over the same weights again and again, so that all threads have enough to do.
    double time(ThreadPool& pool, int inputs, double seconds) const {
        const int again = 8 * pool.size(), n = (int)pieces_.size(); const double end = now_s() + seconds; double best = 1e9;
        do {
            const double t0 = now_s();
            pool.spread(again * n, 4, [&](int a, int e) { alignas(64) float out[8 * kPiece * kRows]; for (int i = a; i < e; i++) { const Piece& p = pieces_[i % n]; kernels().matmul(*p.m, inputs_, inputs, out, kPiece * kRows, p.from, p.to); } });
            best = std::min(best, (now_s() - t0) * 1000 / again / inputs);
        } while (now_s() < end);
        return best;
    }
private:
    static constexpr int kPiece = 8;  // groups
    struct Piece { const QMat* m; int from, to; };
    std::vector<QMat> mats_; std::vector<Piece> pieces_; Buffer weights_, values_; QInput inputs_[8];
};
QMat shape(Fmt f, int nr, int nc) { QMat m; m.fmt = f; m.lut = LUT_IQ3XXS; m.nr = nr; m.nc = nc; return m; }
// Fills the file with numbers no disk can compress, for at most so many seconds.
void write_test_file(File& f, uint64_t size, double seconds) {
    constexpr size_t kPart = size_t(1) << 20; const double end = now_s() + seconds; Buffer b(64 * kPart); ThreadPool pool(std::min(8, physical_cores()));
    for (uint64_t at = 0; at < size && (!at || now_s() < end); at += b.n) { pool.dynamic(64, 1, [&](int i, int e) { for (; i < e; i++) fill(b.p + i * kPart, kPart, mix(at + i * kPart + 1)); }); f.write_at(b.p, b.n, at); }
    f.sync();
}
void say(const char* text) { std::printf("%s", text); std::fflush(stdout); }
}  // namespace

void bench_pc(const std::string& folder, uint64_t most) {
    constexpr size_t kExpert = 1300000 / kPage * kPage; constexpr uint64_t kReserve = 1000000000, kEnough = 1000000000; if (!std::filesystem::is_directory(fs_path(folder))) throw std::runtime_error("--dir: there is no such folder");
    Working working; SystemLoad load("."); const Machine c = load.machine(); const uint64_t ram_free = available_ram_bytes(); const int cores = std::max(1, std::min(physical_cores(), usable_processors()));
    const uint64_t space = std::filesystem::space(fs_path(folder)).available, room = space > kReserve ? space - kReserve : 0, size = std::min(most, room) >> 26 << 26; const double full = std::clamp(double(size) / 1e9, 0.1, 1.0);
    const bool ssd = size && size >= std::min(most, kEnough) >> 26 << 26;
    say("モデルを使わずに、このPCの速さを約1分で測ります。結果はこの画面に出すだけで、どこにも送りません。\n");
    if (ssd) std::printf("SSDを測るため、%s一時ファイル(最大%.1fGB)を作ります。終わると消えます。途中でCtrl+Cで止めても残りません。\n", folder == "." ? "今のフォルダに" : "指定されたフォルダに", size / 1e9);
    else say("ディスクの空きが足りないので、SSDは測りません(2GB以上必要です。--dir で別のフォルダを選べます)。\n");
    File f; std::string trouble = ssd ? "" : "no room for the test file"; auto careful = [&](auto&& what) { if (trouble.empty()) try { what(); } catch (const std::exception& e) { trouble = e.what(); f.close(); } };
    if (ssd) say("ファイルを書いています...\n");
    uint64_t written = 0; careful([&] { f.create_temporary(folder); write_test_file(f, size, 20); written = f.size(); });

    say("RAMを測っています...\n"); std::vector<int> counts{1, (cores + 1) / 2, cores}; counts.erase(std::unique(counts.begin(), counts.end()), counts.end()); std::vector<double> rates; double ram = 0;
    { const Buffer b = ram_to_read(); for (int n : counts) { rates.push_back(ram_rate(b, n)); ram = std::max(ram, rates.back()); } }
    say("計算を測っています...\n"); ThreadPool one(1), all(cores); const int inputs[] = {1, 2, 4, 8}; double expert[2][4]; constexpr double kSeconds = 0.5;
    { const Matrices e({shape(Fmt::D3, 512, 2048), shape(Fmt::D3, 512, 2048), shape(Fmt::D3, 2048, 512)}); for (int k = 0; k < 4; k++) { expert[0][k] = e.time(one, inputs[k], kSeconds); expert[1][k] = e.time(all, inputs[k], kSeconds); } }
    const struct { Fmt f; double mb; } fixed[] = {{Fmt::K5, 619}, {Fmt::B8, 962}, {Fmt::K6, 417}};  // the weights of every pass, in MB of each layout
    double each[3], work = 320 * expert[1][2]; for (int k = 0; k < 3; k++) { const Matrices m({shape(fixed[k].f, 512, 2048)}); each[k] = m.time(all, 4, kSeconds) / m.mb(); work += fixed[k].mb * each[k]; }

    std::vector<Reads> large, small;  // last, so that the SSD has put away what was written
    if (trouble.empty()) say("SSDを測っています...\n");
    careful([&] {
        if (!f.is_direct()) throw std::runtime_error("this folder can only be read through the cache");
        large = measure_reads(f, kExpert, {1, 4, 8, 16}, 3 * full); small = measure_reads(f, kPage, {1, 16}, 1.5 * full); if (large.empty() || small.empty()) throw std::runtime_error("cannot read the test file");
        if (small[0].rate > kPage / 8e-6) throw std::runtime_error("this folder is kept in RAM, not on a disk");  // no disk answers within 8 microseconds
    });
    f.close(); const Load l = load.measure(); const bool disturbed = l.cpu >= 0 && l.own_cpu >= 0 && (l.cpu - l.own_cpu) * c.threads > 25;

    std::printf("\n---- modelkaizo bench: ここから下をコピーしてください ----\nversion    %s, %s\nsystem     %s\nCPU        %s, %d cores, %d threads\nRAM        %.1f GB, %.1f GB free\n", kVersion, kernels().name, system_name().c_str(), c.cpu.c_str(), c.cores, c.threads, c.ram / 1e9, ram_free / 1e9);
    auto list = [](const auto& v, const char* form, auto&& value) { bool first = true; for (auto& x : v) { if (!first) std::printf(" / "); first = false; std::printf(form, value(x)); } };
    std::printf("RAM read   "); list(rates, "%.1f", [](double x) { return x; }); std::printf(" GB/s with "); list(counts, "%d", [](int n) { return n; }); std::printf(" threads\n");
    if (trouble.empty()) {
        std::printf("SSD        "); list(large, "%.2f", [](auto& r) { return r.rate / 1e9; }); std::printf(" GB/s in reads of 1.3 MB, 1 / 4 / 8 / 16 at once (new file of %.1f GB)\n", written / 1e9);
        std::printf("SSD 4 KB   %.0f us one by one, %.0f thousand reads/s with 16 at once\n", kPage / small[0].rate * 1e6, small[1].rate / kPage / 1000);
    } else std::printf("SSD        not measured: %s\n", trouble.c_str());
    for (int t = 0; t < 2; t++) { std::printf("expert     "); list(expert[t], "%.0f", [](double ms) { return ms * 1000; }); std::printf(" us per input with 1 / 2 / 4 / 8 inputs, %d thread%s\n", t ? cores : 1, t && cores > 1 ? "s" : ""); }
    std::printf("K5, B8, K6 "); list(each, "%.1f", [](double ms) { return ms * 1000; }); std::printf(" us per MB and input with 4 inputs, %d threads\n", cores);
    std::printf("work       %.1f ms of these for one token more in a pass, %d threads\n", work, cores);
    if (disturbed) std::printf("           (other programs were busy)\n");
    if (trouble.empty()) {
        double best = 0; for (auto& r : large) best = std::max(best, r.rate / 1e9);
        const double text = expected_speed(false, ram, best, work).speed, code = expected_speed(true, ram, best, work).speed;
        std::printf("計算した見込み(実測ではありません。誤差は-40〜+20%%ほど。Qwen4-35B-A3B、RAM 5GB):\n           text %.*f tokens/s, code %.*f tokens/s\n", text < 10, text, code < 10, code);
    } else std::printf("見込みは、SSDの速さが分からないので計算できません。\n");
    std::printf("---- ここまで ----\n");
}

}  // namespace mk
