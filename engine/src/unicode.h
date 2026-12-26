// Characters: what kind they are, UTF-8, and the composed form (NFC) some tokenizers expect.
#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace mk {

enum CharKind : uint8_t { LETTER = 1, MARK = 2, NUMBER = 4, SPACE = 8, PUNCTUATION = 16, SYMBOL = 32, UPPER = 64, LOWER = 128 };  // UPPER and LOWER besides LETTER

class CharKinds {
public:
    static const CharKinds& get();
    uint8_t operator[](uint32_t c) const { return kind_[size_t(page_[c >> 8]) << 8 | (c & 255)]; }
private:
    CharKinds();
    uint16_t page_[0x1100] = {};
    std::vector<uint8_t> kind_;
};

inline int utf8_length(char first) { const auto c = (uint8_t)first; return c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4; }
inline uint32_t utf8_char(const char* p) {  // of valid text
    const auto b = [&](int i) { return uint32_t((uint8_t)p[i]); };
    switch (utf8_length(*p)) { case 1: return b(0); case 2: return (b(0) & 31) << 6 | (b(1) & 63); case 3: return (b(0) & 15) << 12 | (b(1) & 63) << 6 | (b(2) & 63); default: return (b(0) & 7) << 18 | (b(1) & 63) << 12 | (b(2) & 63) << 6 | (b(3) & 63); }
}
bool valid_utf8(std::string_view s);
bool is_composed(std::string_view s);         // false if composing may change it
std::string composed(std::string_view s);

// Holds back bytes until they form complete UTF-8 characters; what cannot become one is replaced by U+FFFD.
class Utf8Stream {
public:
    std::string push(std::string_view bytes);
    std::string flush();
    bool whole() const { return pend_.empty(); }
private:
    std::string pend_;
};

}  // namespace mk
