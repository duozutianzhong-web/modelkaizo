// Tokenizers of the supported models: byte pairs with the various splitting rules in use, and SentencePiece.
#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "unicode.h"

namespace mk {

struct PackDir;

class Tokenizer {
public:
    void init(const PackDir& d);
    // Text only: what marks the parts of a conversation stays plain text in `text`, so nobody can forge it.
    std::vector<int> encode(std::string_view text) const;
    int special(std::string_view name) const;                     // a control or added token; -1 if absent
    int special_at(std::string_view text, size_t& length) const;  // the longest one `text` begins with
    std::string name(int id) const { return std::string(id < size() && (is_mark(id) || role_[id] == ADDED) ? text(id) : ""); }  // of a control or added token
    bool starts_with_bos() const { return bos_first_; }
    std::string_view bytes(int id) const { return role_[id] == CONTROL || role_[id] == UNUSED ? std::string_view() : text(id); }  // empty for control tokens
    bool is_control(int id) const { return role_[id] == CONTROL || role_[id] == UNUSED; }
    bool is_mark(int id) const { return role_[id] == CONTROL || role_[id] == LAYOUT; }  // of the layout; the latter can be seen, like <think>
    bool space_first() const { return space_first_; }                                 // encode() puts a space before the text
    std::string decode(const std::vector<int>& ids) const;
    int size() const { return (int)role_.size(); }

private:
    enum Role : uint8_t { PIECE, ADDED, LAYOUT, CONTROL, UNUSED };
    // Text is cut into pieces before merging, in one or more steps, each cutting further what the ones before it left.
    struct Step {
        enum Kind : uint8_t {
            WORDS, GPT2, DEEPSEEK,                          // whole patterns, see match()
            NUMBERS, KANA_KANJI, PUNCTUATION_RUN, BREAK,    // runs of one kind; BREAK is a single line break
            SPACED_CASED, SPACED_LETTERS, SPACED_PUNCTUATION, SPACED_SIGNS, TRAILING_SPACE, EAST, DIGIT_BYTES
        } kind = WORDS;
        int digits = 1;            // longest run of digits kept together
        bool marks = false;        // combining marks count as letters
        bool by_case = false;      // a word also ends where upper case follows lower case; marks count as letters
        bool contractions = true;  // 's, 've and so on are pieces of their own
        bool suffix = false;       // ... or belong to the word before them
        bool breaks = true;        // punctuation takes the line breaks after it along
        bool slash = false;        // ... and slashes
    };
    // Token ids by their text, or by its beginnings too.
    struct Index {
        struct Slot { uint32_t tag = 0; int id = -1; };
        std::vector<Slot> slots; std::vector<int> lengths;  // lengths: of all texts, longest first
        std::vector<uint64_t> starts;                       // which first two bytes occur
        bool may_start(std::string_view s) const { const size_t k = size_t((uint8_t)s[0]) << 8 | (s.size() > 1 ? (uint8_t)s[1] : 0); return starts[k >> 6] >> (k & 63) & 1; }
    };
    struct Merge { int left = -1, right, rank, made; };
    struct Work;  // buffers of one encode() call
    std::string_view text(int id) const { return std::string_view(text_).substr(at_[id], at_[id + 1] - at_[id]); }
    void index(Index& x, const std::vector<int>& ids) const;
    int find(const Index& x, std::string_view s, uint64_t hash) const;
    int longest(const Index& x, std::string_view s, size_t& length) const;
    const Merge* merge_of(int left, int right) const;
    void set_rule(const std::string& name);
    const char* match(const Step& s, const char* p, const char* end) const;
    void plain(std::string_view text, Work& w, std::vector<int>& out) const;
    void split(const char* p, const char* end, size_t step, Work& w, std::vector<int>& out) const;
    void piece(std::string_view s, Work& w, std::vector<int>& out) const;
    void merge(std::string_view s, Work& w, std::vector<int>& out) const;
    void likeliest(std::string_view s, Work& w, std::vector<int>& out) const;
    std::vector<Step> steps_;
    enum Method : uint8_t { BYTES, CHARACTERS, SCORES, LIKELIEST } method_ = BYTES;  // see merge() and likeliest()
    bool whole_ = false;      // a piece that is itself a token is not merged from scratch
    bool compose_ = false;    // text is brought into its composed form first
    bool space_first_ = false, bos_first_ = false;
    std::string text_; std::vector<uint32_t> at_; std::vector<Role> role_;  // what every token stands for, one after the other
    Index pieces_, added_, special_;
    std::vector<Merge> merges_; std::vector<uint64_t> joins_;  // by their hash, and which hashes occur
    std::vector<int> character_;                               // tokens of whole characters, see init()
    std::vector<int> rank_; std::vector<float> score_; float worst_ = 0;
    std::vector<uint64_t> inside_;  // pairs of neighbouring characters found in tokens; elsewhere text can always be cut
    int byte_id_[256];
};

}  // namespace mk
