// same OLD NEW: two model files with the same directory apart from positions, and the same weights
#include "pack.h"
#include <cstdio>
#include <cstring>
using namespace mk;
int main(int, char** v) {
    File a, b; a.open(v[1]); b.open(v[2]); auto x = read_pack_dir(a), y = read_pack_dir(b); uint64_t n = 0; int bad = 0;
    auto eq = [&](const std::string& what, uint64_t p, uint64_t q, uint64_t len) { std::vector<char> s(8 << 20), t(8 << 20); for (uint64_t o = 0; o < len; o += s.size()) { size_t k = std::min<uint64_t>(s.size(), len - o); a.read_at(s.data(), k, p + o); b.read_at(t.data(), k, q + o); if (std::memcmp(s.data(), t.data(), k)) { printf("%s differs\n", what.c_str()); bad++; return; } } n += len; };
    if (x.ints != y.ints || x.reals != y.reals || x.tokens != y.tokens || x.merges != y.merges || x.token_types != y.token_types || x.texts != y.texts || x.token_scores != y.token_scores || x.ngram_file != y.ngram_file || x.expert_bytes != y.expert_bytes || x.mats.size() != y.mats.size() || x.vecs.size() != y.vecs.size() || x.experts.size() != y.experts.size()) { puts("directories differ"); bad++; }
    auto mat = [&](const PackMat& p, const PackMat& q) { return p.fmt == q.fmt && p.lut == q.lut && p.pad == q.pad && p.nr == q.nr && p.nc == q.nc && p.rows == q.rows && p.bytes == q.bytes; };
    for (auto& [k, m] : x.mats) { auto& w = y.mats.at(k); if (!mat(m, w)) { printf("%s\n", k.c_str()); bad++; } eq(k, m.off, w.off, m.bytes); }
    for (auto& [k, m] : x.vecs) { auto& w = y.vecs.at(k); if (m.n != w.n) bad++; eq(k, m.off, w.off, m.n * 4); }
    eq("embedding", x.embed.off, y.embed.off, x.embed.rows * x.embed.row_bytes); if (x.embed.type != y.embed.type || x.ngram.off != y.ngram.off || x.ngram.rows != y.ngram.rows) bad++;
    for (size_t l = 0; l < x.experts.size(); l++) { auto &p = x.experts[l], &q = y.experts[l]; for (int i = 0; i < 3; i++) if (!mat(p.part[i], q.part[i]) || p.part[i].off != q.part[i].off) bad++; if (p.part[0].bytes) eq("experts " + std::to_string(l), p.off, q.off, x.expert_size(l) * x.i("expert_count")); }
    printf("%.1f MB compared, %d differences\n", n / 1e6, bad); return bad != 0;
}
