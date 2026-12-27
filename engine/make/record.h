// The inputs of matrices, as the engine computes them on today's model.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace mk {

constexpr int kPassage = 1024;  // tokens read together, starting with a new conversation
// Writes the inputs of each matrix to FOLDER/NAME.f16, tokens x inputs as half floats, for the passages [done before, until) of the text.
// The head gets those of the last 256 tokens of a passage only. A passage is read no further than to the last of these layers. Stops after `seconds`; the next call goes on from there.
void record(const std::string& model, const std::string& text, const std::string& folder, const std::vector<std::string>& mats, int until, double seconds, double ram_gb, int each = kPassage);  // each: tokens of a passage
std::vector<float> recorded(const std::string& folder, const std::string& mat, int nc, int passages, int from = 0, int each = kPassage);  // [token][input]
std::vector<uint8_t> text_kinds(const std::string& model, const std::string& text, int passages, int each = kPassage);  // of every token that record() reads: which document modulo 4 it is from

}  // namespace mk
