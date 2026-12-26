// Fits the program to the computer: how many threads compute and how many reads run at once. Measured when a model is started for the
// first time and kept beside it. Nothing here can change what is written, only how fast.
#pragma once
#include <memory>
#include <vector>

#include "model.h"

namespace mk {

struct Tuning {
    int threads = 0, io_threads = 0;                                   // 0 = not known
    struct Reads { int at_once; double rate; };                        // bytes per second
    struct Passes { int threads; std::vector<double> ms; double cpu; };  // for each of kPassSizes; processor time of one of each, ms
    std::vector<Reads> reads; std::vector<Passes> passes;              // what was measured, if it was
    bool disturbed = false;                                            // other programs were busy meanwhile, so nothing was kept
};
constexpr int kPassSizes[] = {1, 2, 4, 8, 16};

enum class Tune { NEVER, ONCE, AGAIN };  // whether to measure what is not chosen by an option; NEVER still uses what is known
// Opens the model with the settings that suit this computer. Threads and reads that `o` names (not 0) stay as they are.
std::unique_ptr<Model> open_tuned(Options o, Tune when, Tuning* used = nullptr);

std::vector<Tuning::Reads> measure_reads(const std::string& path);
// Reads of `size` bytes, whole pages, from anywhere in the file, so many at once and for so long each. Empty if a read fails.
std::vector<Tuning::Reads> measure_reads(const File& f, size_t size, const std::vector<int>& at_once, double seconds);
int choose_reads(const std::vector<Tuning::Reads>& r);
int choose_threads(const std::vector<Tuning::Passes>& p);
bool keep_tuning(const std::string& path, const std::string& key, const Tuning& t);  // false if it cannot be written
Tuning kept_tuning(const std::string& path, const std::string& key);                 // empty unless it was measured for the same key

}  // namespace mk
