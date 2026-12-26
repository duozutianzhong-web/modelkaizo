// Broken UTF-8 in random portions: whole characters only, and the same text as Python's 'replace'
#include <cstdio>
#include <random>
#include "unicode.h"
using namespace mk;
int main() {
    std::mt19937 r(7); long cut = 0; for (uint32_t l; std::fread(&l, 4, 1, stdin) == 1;) {
        std::string s(l, 0), o; if (l && std::fread(s.data(), 1, l, stdin) != l) return 1;
        Utf8Stream u; for (size_t p = 0; p < l;) { const size_t n = r() % 4; const std::string x = u.push(std::string_view(s).substr(p, n)); p += n; if (!valid_utf8(x)) cut++; o += x; }
        o += u.flush(); l = (uint32_t)o.size(); std::fwrite(&l, 4, 1, stdout); std::fwrite(o.data(), 1, l, stdout);
    }
    std::fprintf(stderr, "%ld portions with cut characters\n", cut);
}
