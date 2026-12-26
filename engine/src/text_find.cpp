#include "text_find.h"

#include <algorithm>
#include <sstream>

namespace mk {

std::string folded(std::string_view s, std::vector<uint32_t>* from) {
    std::string r; r.reserve(s.size()); if (from) { from->clear(); from->reserve(s.size()); }
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = (unsigned char)s[i]; char out[3] = {s[i]}; int n = 1, used = 1;
        if (c >= 'A' && c <= 'Z') out[0] = char(c + 32);
        else if (c <= ' ') out[0] = ' ';
        else if ((c == 0xE3 || c == 0xEF) && i + 2 < s.size()) {
            const int p = (c & 15) << 12 | (s[i + 1] & 63) << 6 | (s[i + 2] & 63), q = p == 0x3000 ? ' ' : p >= 0xFF01 && p <= 0xFF5E ? p - 0xFEE0 : p >= 0x30A1 && p <= 0x30F6 ? p - 0x60 : p; used = 3;
            if (q < 128) out[0] = char(q >= 'A' && q <= 'Z' ? q + 32 : q); else { out[0] = char(0xE0 | q >> 12); out[1] = char(0x80 | (q >> 6 & 63)); out[2] = char(0x80 | (q & 63)); n = 3; }
        }
        for (int k = 0; k < n; k++) { r += out[k]; if (from) from->push_back((uint32_t)i + (n == used ? k : 0)); }
        i += used;
    }
    return r;
}
std::vector<std::string> folded_words(std::string_view s) {
    std::vector<std::string> r; std::istringstream f(folded(s)); for (std::string w; f >> w;) r.push_back(w);
    return r;
}
Excerpt excerpt(const std::string& text, const std::vector<std::string>& words) {
    std::vector<uint32_t> from; const std::string f = folded(text, &from); size_t p = f.size(), n = 0;
    for (auto& w : words) if (const size_t i = f.find(w); i < p) { p = i; n = w.size(); }
    if (!n) return {};
    const size_t a = from[p], b = p + n < from.size() ? from[p + n] : text.size(); auto inside = [&](size_t i) { return i < text.size() && (text[i] & 0xC0) == 0x80; };
    size_t x = a > 45 ? a - 45 : 0, y = std::min(b + 240, text.size()); while (inside(x)) x++; while (inside(y)) y--;  // whole characters
    return {(x ? "…" : "") + text.substr(x, a - x), text.substr(a, b - a), text.substr(b, y - b)};
}

}  // namespace mk
