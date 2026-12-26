// bench PACK LENGTH [dev|test|both] [v = show misses] [index file]
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include "chat_format.h"
#include "pack.h"
#include "platform.h"
#include "recall.h"
using namespace mk;
#ifdef NEW
namespace mk { extern std::string* g_dump; }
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
#ifdef NEW
    std::remove(file.c_str()); { const double a = now_s(); find_passages(tok, pool, t, gone, known, "hello", 768, file); std::printf("first question %.3f s\n", now_s() - a); }
#endif
    std::ifstream q(dir + "q_" + L + ".tsv"); double none_tokens = 0;
    for (std::string l; std::getline(q, l);) {
        std::vector<std::string> x; std::stringstream s(l); for (std::string y; std::getline(s, y, '\t');) x.push_back(y);
        if (split != "both" && x[0] != split) continue;
        for (size_t p = 0; (p = x[2].find("\\n", p)) != std::string::npos;) x[2].replace(p, 2, "\n");
        const double a = now_s();
#ifdef NEW
        std::string dump; if (std::getenv("DUMP")) g_dump = &dump;
        auto r = find_passages(tok, pool, t, gone, known, x[2], 768, file);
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
    double kh = 0, kn = 0; std::printf("%s M (%zu tokens) %s\nkind  questions  found  keys  any  tokens  useful\n", L.c_str(), t.size(), split.c_str());
    for (auto& [k, m] : sum) { std::printf("%s %4.0f  %5.1f%% %5.1f%% %5.1f%% %6.0f %5.0f%%\n", k.c_str(), m.n, 100 * m.hit / m.n, 100 * m.keys / m.n, 100 * m.any / m.n, m.tokens / m.n, m.tokens ? 100 * m.good / m.tokens : 0); if (k != "n" && k != "p" && k != "r") { kh += m.hit; kn += m.n; } }
    (void)none_tokens; std::sort(times.begin(), times.end()); double all = 0; for (double x : times) all += x;
    std::printf("found %.1f%% of %.0f | ms median %.1f mean %.1f max %.1f | peak %.0f MB\n", 100 * kh / kn, kn, times[times.size() / 2] * 1e3, all / double(times.size()) * 1e3, times.back() * 1e3, double(peak_rss_bytes()) / 1e6);
}
