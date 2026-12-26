// Tokenizers of the supported models: byte-level BPE with the various splitting rules in use, and SentencePiece.
#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace mk {

struct PackDir;

class Tokenizer {
public:
    void init(const PackDir& d);
    // Text only: control tokens written inside `text` stay plain text, so user input cannot forge them.
    std::vector<int> encode(std::string_view text) const;
    int special(const std::string& name) const;  // a control or added token; -1 if absent
    int special_at(std::string_view text, size_t& length) const;  // the longest one `text` begins with
    std::string name(int id) const;                               // of a control or added token; "" for others
    bool starts_with_bos() const { return bos_first_; }
    const std::string& bytes(int id) const { return bytes_[id]; }  // empty for control tokens
    bool is_control(int id) const { return control_[id]; }
    std::string decode(const std::vector<int>& ids) const;
    int size() const { return (int)bytes_.size(); }
    bool space_first() const { return spm_ && space_first_; }

private:
    // How text is cut into pieces before merging. Written out by hand instead of using a regular expression engine.
    struct Rule {
        enum Kind { GPT2, MODERN, DEEPSEEK } kind = MODERN;
        int digits = 1;           // longest run of digits kept together; 0 = any
        bool marks = false;       // combining marks count as letters
        bool by_case = false;     // a word also ends where upper case follows lower case
        bool contractions = true; // 's, 've and so on are pieces of their own
        bool suffix = false;      // ... or belong to the word before them
        bool slash = false;       // punctuation takes following slashes along with line breaks
        bool lines = true;        // punctuation and white space take line breaks along; otherwise each is a piece of its own
        bool whole = false;       // a piece that is itself a token is not merged from scratch
    };
    void plain(std::string_view text, std::vector<int>& out) const;
    void split(std::string_view text, std::vector<int>& out) const;
    void bpe(std::string_view piece, std::vector<int>& out) const;
    void spm(std::string_view text, std::vector<int>& out) const;
    Rule rule_;
    bool spm_ = false, space_first_ = true, raw_ = false, bos_first_ = false;
    std::vector<std::string> bytes_;
    std::vector<char> control_;
    std::unordered_map<std::string, int> special_, added_, id_;
    std::vector<std::vector<int>> added_len_;  // by first byte: lengths of added tokens, longest first
    std::vector<float> score_;
    std::unordered_map<uint64_t, std::pair<int, int>> merge_;  // (left id, right id) -> (rank, merged id)
    size_t longest_special_ = 0;
    int byte_id_[256] = {};
};

// Holds back bytes until they form complete UTF-8 characters; what cannot become one is replaced by U+FFFD.
class Utf8Stream {
public:
    std::string push(const std::string& bytes);
    std::string flush();
    bool whole() const { return pend_.empty(); }
private:
    std::string pend_;
};

}  // namespace mk
