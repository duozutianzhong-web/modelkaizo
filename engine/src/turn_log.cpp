#include "turn_log.h"

#include <filesystem>

#include "platform.h"

namespace mk {
// A record: from, number of tokens, number of notes, the tokens, the notes, and a checksum of all this and of the records before it.
static uint64_t checksum(uint64_t h, const int* p, size_t n) { for (size_t i = 0; i < n; i++) h = (h ^ uint32_t(p[i])) * 1099511628211ull; return h; }

std::vector<Turn> TurnLog::read() {
    std::vector<Turn> r; end_ = 0; sum_ = key_; std::error_code ec; if (!std::filesystem::exists(fs_path(file_), ec)) return r;
    File f; f.open(file_); std::vector<int> v(f.size() / 4); if (!v.empty()) f.read_at(v.data(), v.size() * 4, 0);
    for (size_t at = 0; v.size() - at >= 5;) {
        const int* p = &v[at]; const size_t left = v.size() - at - 5; if (p[0] < 0 || p[1] < 0 || p[2] < 0 || size_t(p[1]) > left || size_t(p[2]) > left - p[1]) break;
        const size_t n = 3 + size_t(p[1]) + p[2]; const uint64_t sum = checksum(sum_, p, n); if (p[n] != int(uint32_t(sum)) || p[n + 1] != int(uint32_t(sum >> 32))) break;
        while (!r.empty() && r.back().from >= p[0]) r.pop_back();
        r.push_back({p[0], {p + 3, p + 3 + p[1]}, {p + 3 + p[1], p + n}}); at += n + 2; end_ = at * 4; sum_ = sum;
    }
    return r;
}
void TurnLog::add(const Turn& t) {
    std::vector<int> v{int(t.from), int(t.tokens.size()), int(t.notes.size())}; v.insert(v.end(), t.tokens.begin(), t.tokens.end()); v.insert(v.end(), t.notes.begin(), t.notes.end());
    const uint64_t sum = checksum(sum_, v.data(), v.size()); v.push_back(int(uint32_t(sum))); v.push_back(int(uint32_t(sum >> 32)));
    File f; f.open_rw(file_); f.write_at(v.data(), v.size() * 4, end_); f.sync(); end_ += v.size() * 4; sum_ = sum;
}

}  // namespace mk
