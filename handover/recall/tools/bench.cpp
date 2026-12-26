// bench PACK LENGTH [dev|test|both] [v = show misses] [index file]
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <unordered_map>
#include <filesystem>
#include "chat_format.h"
#include "pack.h"
#include "platform.h"
#include "recall.h"
using namespace mk;
#ifdef NEW
namespace mk { extern std::string* g_dump; extern double P[16]; }
#endif
int main(int c, char** v) {
    File f; f.open(v[1]); PackDir d = read_pack_dir(f); Tokenizer tok; tok.init(d); const std::string dir = std::string(v[0]).substr(0, std::string(v[0]).rfind('/')) + "/../", L = v[2], split = c > 3 ? v[3] : "both"; const bool show = c > 4 && v[4][0] == 'v';
    std::vector<int> t; int64_t mark = 0; {
        std::ifstream in(dir + "ids_" + L + ".bin", std::ios::binary | std::ios::ate);
        if (in) { t.resize(size_t(in.tellg()) / 4); in.seekg(0); in.read((char*)t.data(), std::streamsize(t.size() * 4)); mark = t.back(); t.pop_back(); }
        else {
            std::ifstream x(dir + "conv_" + L + ".txt", std::ios::binary); std::string head; const int a = tok.special("<|im_start|>"), b = tok.special("<|im_end|>"); auto add = [&](const std::string& s) { auto e = tok.encode(s); t.insert(t.end(), e.begin(), e.end()); };
            while (std::getline(x, head)) { std::string s((size_t)std::stoul(head.substr(3)), 0); x.read(s.data(), (std::streamsize)s.size()); x.get(); if (head[1] == 'm') mark = (int64_t)t.size(); t.push_back(a); add(head[0] == 'u' ? "user\n" : "assistant\n"); add(s); t.push_back(b); add("\n"); }
            t.push_back((int)mark); std::ofstream(dir + "ids_" + L + ".bin", std::ios::binary).write((const char*)t.data(), std::streamsize(t.size() * 4)); t.pop_back();
        }
    }
    ThreadPool pool(4); std::vector<char> gone(t.size() / 4); std::fill(gone.begin(), gone.begin() + mark / 4, 1); auto known = [](int64_t, int64_t) { return false; };
    struct Sum { double hit = 0, keys = 0, n = 0, tokens = 0, any = 0, good = 0; }; std::map<std::string, Sum> sum; std::vector<double> times; const std::string file = dir + "bench_" + L + ".idx"; 

    std::unordered_map<std::string, std::vector<std::pair<std::string, float>>> near; { std::ifstream x(dir + "near_q4.tsv"); for (std::string l; std::getline(x, l);) { std::stringstream y(l); std::string w, a, b; std::getline(y, w, '\t'); auto& n = near[w]; while (std::getline(y, a, '\t') && std::getline(y, b, '\t')) n.push_back({a, std::stof(b)}); } }
#ifdef NEW
    std::remove(file.c_str()); { const double a = now_s(); find_passages(tok, pool, t, gone, known, "hello", {}, 768, file); std::printf("first question %.3f s, index %.1f MB\n", now_s() - a, double(std::filesystem::file_size(file)) / 1e6); }
    double lo = 0.2, hi = 0.5; auto alike = [&](const std::vector<int>& t) { std::vector<Alike> r; for (int i = 0; i < (int)t.size(); i++) if (auto x = near.find(tok.bytes(t[i])); x != near.end()) { r.push_back({i, {}}); for (auto& [w, s] : x->second) if (s > lo) r.back().words.push_back({w, float(std::min(1.0, (s - lo) / (hi - lo)))}); } return r; };
    std::vector<std::string> sets{""}; if (std::getenv("SETS")) { sets.clear(); std::stringstream x(std::getenv("SETS")); for (std::string y; std::getline(x, y, ';');) sets.push_back(y); } const double before[7] = {P[0], P[1], P[2], P[3], P[4], P[5], P[6]};
    for (auto& set : sets) { sum.clear(); times.clear(); for (int i = 0; i < 7; i++) P[i] = before[i]; lo = 0.2; hi = 0.5; { std::stringstream x(set); int i; double y; while (x >> i >> y) (i == 10 ? lo : i == 11 ? hi : P[i]) = y; }
#endif
    std::ifstream q(dir + "q_" + L + ".tsv"); double none_tokens = 0;
    for (std::string l; std::getline(q, l);) {
        std::vector<std::string> x; std::stringstream s(l); for (std::string y; std::getline(s, y, '\t');) x.push_back(y);
        if (split != "both" && x[0] != split) continue;
        for (size_t p = 0; (p = x[2].find("\\n", p)) != std::string::npos;) x[2].replace(p, 2, "\n");
        const double a = now_s();
#ifdef NEW
        std::string dump; if (std::getenv("DUMP")) g_dump = &dump;
        auto r = find_passages(tok, pool, t, gone, known, x[2], alike, 768, file);
        if (g_dump) { static std::ofstream o(std::getenv("DUMP") + L); o << "Q " << x[1] << "\t" << x[2].substr(0, 200) << "\x1f"; for (size_t p = 0; p < dump.size();) { if (dump[p] == 'w') { const size_t e = dump.find('\n', p); o << dump.substr(p, e - p) << "\x1f"; p = e + 1; } else { const size_t e = dump.find('\x1e', p); std::string y = dump.substr(p, e - p); p = e + 1; int k = 0; for (size_t i = 3; i < x.size(); i++) k |= (y.find(x[i]) != std::string::npos) << (i - 3); o << y[0] << " " << k << y.substr(1) << "\x1f"; } } o << "\x1d"; }
#else
        auto r = find_passages(tok, pool, t, gone, known, x[2], 768);
#endif
        times.push_back(now_s() - a); std::string all; Sum& m = sum[x[1]]; m.n++; m.any += !r.empty(); size_t got = 0; double tokens = 0, good = 0;
        for (auto& p : r) { all += p.text + "\n\n"; tokens += double(p.end - p.at); for (size_t k = 3; k < x.size(); k++) if (p.text.find(x[k]) != std::string::npos) { good += double(p.end - p.at); break; } } m.tokens += tokens; m.good += good;
        for (size_t k = 3; k < x.size(); k++) got += all.find(x[k]) != std::string::npos; m.keys += x.size() > 3 ? double(got) / double(x.size() - 3) : 0; m.hit += x.size() > 3 && got == x.size() - 3;
        const bool wrong = x.size() > 3 ? got < x.size() - 3 : !r.empty();
        if (show && wrong && (c < 6 || std::string(v[5]).find(x[1]) != std::string::npos)) { std::printf("%s %s %s |", x[1].c_str(), x[2].substr(0, 150).c_str(), x.size() > 3 ? x[3].c_str() : ""); for (auto& p : r) std::printf(" (%.1f %lld) %s", p.score, (long long)(p.end - p.at), p.text.substr(0, 90).c_str()); std::printf("\n"); }
    }
#ifdef NEW
    if (sets.size() > 1) { double h = 0, n = 0, u = 0; std::string line; char b[100]; for (auto& [k, m] : sum) { const bool none = k == "n" || k == "p" || k == "r"; std::snprintf(b, sizeof b, none ? " %s:%.0f%%/%.0f" : " %s:%.0f/%.0f", k.c_str(), none ? 100 * m.any / m.n : 100 * m.hit / m.n, m.tokens / m.n); line += b; if (!none) { h += m.hit; n += m.n; u += m.tokens; } } std::printf("%s M [%s] found %.1f%% %.0f tokens |%s\n", L.c_str(), set.c_str(), 100 * h / n, u / n, line.c_str()); std::fflush(stdout); continue; }
#endif
    double kh = 0, kn = 0; std::printf("%s M (%zu tokens) %s\nkind  questions  found  keys  any  tokens  useful\n", L.c_str(), t.size(), split.c_str());
    for (auto& [k, m] : sum) { std::printf("%s %4.0f  %5.1f%% %5.1f%% %5.1f%% %6.0f %5.0f%%\n", k.c_str(), m.n, 100 * m.hit / m.n, 100 * m.keys / m.n, 100 * m.any / m.n, m.tokens / m.n, m.tokens ? 100 * m.good / m.tokens : 0); if (k != "n" && k != "p" && k != "r") { kh += m.hit; kn += m.n; } }
    (void)none_tokens; std::sort(times.begin(), times.end()); double all = 0; for (double x : times) all += x;
    std::printf("found %.1f%% of %.0f | ms median %.1f mean %.1f max %.1f | peak %.0f MB\n", 100 * kh / kn, kn, times[times.size() / 2] * 1e3, all / double(times.size()) * 1e3, times.back() * 1e3, double(peak_rss_bytes()) / 1e6);
#ifdef NEW
    }
#endif
}
