// Byte-level BPE tokenizer (Qwen4 splitting rule).
#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace mk {

class Tokenizer {
public:
    // tokens: GPT-2 byte-escaped strings; type 3 = control token; merges: "left right" by rank.
    void init(const std::vector<std::string>& tokens, const std::vector<int64_t>& types, const std::vector<std::string>& merges);
    // Text only: control tokens written inside `text` stay plain text, so user input cannot forge them.
    std::vector<int> encode(std::string_view text) const;
    int special(const std::string& name) const;  // -1 if absent
    const std::string& bytes(int id) const { return bytes_[id]; }  // empty for control tokens
    bool is_control(int id) const { return control_[id]; }
    std::string decode(const std::vector<int>& ids) const;
    int size() const { return (int)bytes_.size(); }

private:
    void bpe(std::string_view piece, std::vector<int>& out) const;
    std::vector<std::string> bytes_;
    std::vector<char> control_;
    std::unordered_map<std::string, int> special_;
    std::unordered_map<uint64_t, std::pair<int, int>> merge_;  // (left id, right id) -> (rank, merged id)
    int byte_id_[256] = {};
};

// Holds back bytes until they form complete UTF-8 characters.
class Utf8Stream {
public:
    std::string push(const std::string& bytes);
    std::string flush();
private:
    std::string pend_;
};

}  // namespace mk
