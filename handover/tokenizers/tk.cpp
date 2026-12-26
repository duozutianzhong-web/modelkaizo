// tk serve MODEL.mkp: batches of texts in, token ids out.   tk time MODEL.mkp FILES...: speed.
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include "pack.h"
#include "tokenizer.h"
using namespace mk;
static double now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
static std::string slurp(const char* p) { std::ifstream f(p, std::ios::binary); std::stringstream s; s << f.rdbuf(); return s.str(); }
struct In { const std::string& b; size_t p = 0; template <class T> T pod() { T v; std::memcpy(&v, b.data() + p, sizeof v); p += sizeof v; return v; } std::string str() { auto n = pod<uint64_t>(); std::string s = b.substr(p, n); p += n; return s; } };
static PackDir dir(const char* path) {
    std::string b; { std::ifstream f(path, std::ios::binary); uint64_t h[3]; f.read((char*)h, 24); b.resize(h[2]); f.seekg(h[1]); f.read(b.data(), h[2]); }
    In r{b}; PackDir d;
    for (auto n = r.pod<uint64_t>(); n--;) { auto k = r.str(); auto& v = d.ints[k]; for (auto m = r.pod<uint64_t>(); m--;) v.push_back(r.pod<int64_t>()); }
    for (auto n = r.pod<uint64_t>(); n--;) { auto k = r.str(); d.reals[k] = r.pod<double>(); }
    for (auto* l : {&d.tokens, &d.merges}) for (auto n = r.pod<uint64_t>(); n--;) l->push_back(r.str());
    for (auto n = r.pod<uint64_t>(); n--;) d.token_types.push_back(r.pod<int64_t>());
    for (auto n = r.pod<uint64_t>(); n--;) { auto k = r.str(); d.mats[k] = r.pod<PackMat>(); }
    for (auto n = r.pod<uint64_t>(); n--;) { auto k = r.str(); d.vecs[k] = r.pod<PackVec>(); }
    for (auto n = r.pod<uint64_t>(); n--;) d.experts.push_back(r.pod<PackExperts>());
    d.expert_bytes = r.pod<uint64_t>(); d.embed = r.pod<PackRows>(); d.ngram = r.pod<PackRows>(); d.ngram_file = r.str();
    if (r.p == b.size()) return d;
    for (auto n = r.pod<uint64_t>(); n--;) { auto k = r.str(); d.texts[k] = r.str(); }
    for (auto n = r.pod<uint64_t>(); n--;) d.token_scores.push_back(r.pod<float>());
    return d;
}
int main(int argc, char** argv) {
    const PackDir d = dir(argv[2]); Tokenizer t; double t0 = now(); t.init(d);
    if (!std::strcmp(argv[1], "time")) {
        std::printf("start %.0f ms\n", (now() - t0) * 1e3);
        for (int i = 3; i < argc; i++) { const std::string s = slurp(argv[i]); double best = 1e9, dec = 1e9; std::vector<int> ids; std::string back; for (int k = 0; k < 3; k++) { t0 = now(); ids = t.encode(s); best = std::min(best, now() - t0); t0 = now(); back = t.decode(ids); dec = std::min(dec, now() - t0); } uint64_t h = 1469598103934665603ull; for (int x : ids) h = (h ^ (uint32_t)x) * 1099511628211ull;
            std::printf("%-34s %6.2f MB %9zu tokens  %8.1f ms = %6.1f MB/s   decode %5.1f ms%s  %016llx\n", std::strrchr(argv[i], '/') ? std::strrchr(argv[i], '/') + 1 : argv[i], s.size() / 1e6, ids.size(), best * 1e3, s.size() / 1e6 / best, dec * 1e3, back == s ? "" : " (not the same text)", (unsigned long long)h); std::fflush(stdout); }
        return 0;
    }
    for (uint32_t n; std::fread(&n, 4, 1, stdin) == 1;) {
        std::vector<int> r; std::string s;
        for (uint32_t i = 0; i < n; i++) { uint32_t l; if (std::fread(&l, 4, 1, stdin) != 1) return 1; s.resize(l); if (l && std::fread(s.data(), 1, l, stdin) != l) return 1; const auto ids = t.encode(s); r.push_back((int)ids.size()); r.insert(r.end(), ids.begin(), ids.end()); }
        const uint32_t m = (uint32_t)r.size(); std::fwrite(&m, 4, 1, stdout); std::fwrite(r.data(), 4, m, stdout); std::fflush(stdout);
    }
}
