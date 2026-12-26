// `modelkaizo bench` without a model: what this computer can do, in about a minute, and the speed that can be expected from it.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "platform.h"

namespace mk {

Buffer ram_to_read();                                   // far more than the caches hold
double ram_rate(const Buffer& b, int threads);          // GB/s, reading it as the kernels do

struct Reads { int at_once; double rate; };             // bytes per second
// Reads of `size` bytes, whole pages, from anywhere in the file, so many at once and for so long each. Empty if a read fails.
std::vector<Reads> measure_reads(const File& f, size_t size, const std::vector<int>& at_once, double seconds);

// Writing with Qwen4-35B-A3B in 5 GB of RAM, calculated. ram, ssd: GB/s that were measured, ssd in reads of one expert. work: ms the
// kernels need for one token more in a pass, on all cores.
struct Expected { double speed, kept, computed, wait; };  // tokens per second; per pass: tokens kept and computed; ms per computed token spent waiting for the SSD
Expected expected_speed(bool code, double ram, double ssd, double work);

// Measures and prints. The SSD is read in a temporary file of at most `most` bytes in `folder`, which never stays behind.
void bench_pc(const std::string& folder, uint64_t most);

}  // namespace mk
