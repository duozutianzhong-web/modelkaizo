#include "unpack.h"

#include <cstdint>
#include <cstdlib>
#include <stdexcept>
#include <vector>

namespace mk {
namespace {
constexpr size_t kMost = size_t(512) << 20;  // nothing we publish comes near
[[noreturn]] void damaged() { throw std::runtime_error("the archive is damaged"); }

// RFC 1951. A code is read bit by bit: for the few megabytes of a program that takes a fraction of a second.
class Inflate {
public:
    Inflate(const std::string& in, size_t at, size_t end) : in_(in), at_(at), end_(end) { if (at > end || end > in.size()) damaged(); }
    std::string run() {
        for (bool last = false; !last;) {
            last = bits(1); const int kind = bits(2);
            if (kind == 0) stored(); else if (kind == 3) damaged(); else coded(kind == 2);
        }
        return std::move(out_);
    }
private:
    struct Code { int count[16] = {}; std::vector<int> symbols; };  // how many codes there are of each length, and what they mean, in their order
    static Code code(const std::vector<int>& lengths) {
        Code c; for (int l : lengths) if (l) c.count[l]++;
        for (int l = 1; l < 16; l++) for (size_t i = 0; i < lengths.size(); i++) if (lengths[i] == l) c.symbols.push_back((int)i);
        return c;
    }
    int bits(int n) {
        while (have_ < n) { if (at_ == end_) damaged(); held_ |= uint32_t((unsigned char)in_[at_++]) << have_; have_ += 8; }
        const int r = int(held_ & ((1u << n) - 1)); held_ >>= n; have_ -= n; return r;
    }
    int symbol(const Code& c) {
        for (int l = 1, code = 0, first = 0, index = 0; l < 16; l++) {
            code |= bits(1); const int n = c.count[l]; if (code - first < n) return c.symbols[size_t(index + code - first)];
            index += n; first = (first + n) << 1; code <<= 1;
        }
        damaged();
    }
    void stored() {
        held_ = 0; have_ = 0; const int n = bits(16), check = bits(16); if ((n ^ check) != 0xFFFF || end_ - at_ < size_t(n)) damaged();
        out_.append(in_, at_, size_t(n)); at_ += size_t(n);
    }
    void coded(bool own) {
        std::vector<int> l(288, 8), d(30, 5);
        if (!own) { for (int i = 144; i < 280; i++) l[size_t(i)] = i < 256 ? 9 : 7; }
        else {
            const int nl = bits(5) + 257, nd = bits(5) + 1, n = bits(4) + 4; std::vector<int> c(19, 0);
            static const int order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
            for (int i = 0; i < n; i++) c[size_t(order[i])] = bits(3);
            const Code lengths = code(c); std::vector<int> all;
            while ((int)all.size() < nl + nd) {
                const int s = symbol(lengths); if (s < 16) { all.push_back(s); continue; }
                if (s == 16 && all.empty()) damaged();
                const int what = s == 16 ? all.back() : 0, times = s == 16 ? 3 + bits(2) : s == 17 ? 3 + bits(3) : 11 + bits(7); all.insert(all.end(), size_t(times), what);
            }
            if ((int)all.size() != nl + nd) damaged();
            l.assign(all.begin(), all.begin() + nl); d.assign(all.begin() + nl, all.end());
        }
        const Code text = code(l), far = code(d);
        static const int size[] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258}, size_bits[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
        for (int s; (s = symbol(text)) != 256;) {
            if (s < 256) { out_ += (char)s; continue; }
            if ((s -= 257) > 28) damaged();
            const int n = size[s] + bits(size_bits[s]), t = symbol(far); if (t > 29) damaged();
            const int more = t < 4 ? 0 : t / 2 - 1; const size_t back = size_t(t < 4 ? t + 1 : ((2 + t % 2) << more) + 1 + bits(more));
            if (back > out_.size() || out_.size() > kMost) damaged();
            for (int i = 0; i < n; i++) out_ += out_[out_.size() - back];
        }
    }
    const std::string& in_; size_t at_, end_; uint32_t held_ = 0; int have_ = 0; std::string out_;
};

size_t number(const std::string& s, size_t at, int bytes) {
    if (at > s.size() || s.size() - at < size_t(bytes)) damaged();
    size_t r = 0; for (int i = bytes; i--;) r = r << 8 | (unsigned char)s[at + size_t(i)];
    return r;
}
std::string from_zip(const std::string& z, const std::string& name) {
    size_t end = z.rfind("PK\5\6"); if (end == std::string::npos) damaged();
    size_t at = number(z, end + 16, 4); for (size_t left = number(z, end + 10, 2); left--;) {
        if (number(z, at, 4) != 0x02014b50) damaged();
        const size_t how = number(z, at + 10, 2), packed = number(z, at + 20, 4), size = number(z, at + 24, 4), n = number(z, at + 28, 2), from = number(z, at + 42, 4);
        if (z.compare(at + 46, n, name) == 0) {
            const size_t data = from + 30 + number(z, from + 26, 2) + number(z, from + 28, 2); if (data > z.size() || packed > z.size() - data) damaged();
            std::string r = how == 0 ? z.substr(data, packed) : how == 8 ? Inflate(z, data, data + packed).run() : ""; if (r.size() != size) damaged();
            return r;
        }
        at += 46 + n + number(z, at + 30, 2) + number(z, at + 32, 2);
    }
    throw std::runtime_error("not in the archive: " + name);
}
std::string from_gz(const std::string& z) {
    const size_t flags = number(z, 3, 1); size_t at = 10; if (flags & 4) at += 2 + number(z, at, 2);
    for (size_t f : {8, 16}) if (flags & f) { at = z.find('\0', at); if (at == std::string::npos) damaged(); at++; }  // the name it had, a remark
    if (flags & 2) at += 2;
    if (z.size() < 18) damaged();
    std::string t = Inflate(z, at, z.size() - 8).run(); if (number(z, z.size() - 4, 4) != t.size()) damaged();
    return t;
}
std::string from_tar_gz(const std::string& z, const std::string& name) {
    const std::string t = from_gz(z);
    for (size_t p = 0; p + 512 <= t.size() && t[p];) {
        const size_t size = std::strtoull(t.substr(p + 124, 12).c_str(), nullptr, 8); if (size > t.size() - p - 512) damaged();
        if ((t[p + 156] == '0' || !t[p + 156]) && t.substr(p, 100).c_str() == name) return t.substr(p + 512, size);
        p += 512 + (size + 511) / 512 * 512;
    }
    throw std::runtime_error("not in the archive: " + name);
}
}  // namespace

std::string unpack(const std::string& z, const std::string& name) {
    if (z.compare(0, 2, "PK") == 0) return from_zip(z, name);
    if (z.compare(0, 3, "\x1f\x8b\x08") == 0) return from_tar_gz(z, name);
    damaged();
}
std::string expand(const std::string& z) { if (z.compare(0, 3, "\x1f\x8b\x08")) damaged(); return from_gz(z); }
}  // namespace mk
