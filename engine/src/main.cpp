#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "model.h"
#include "pack.h"
#include "platform.h"

using namespace mk;

namespace {
struct Args {
    std::vector<std::string> pos; std::map<std::string, std::string> opt;
    Args(int n, char** v) { for (int i = 2; i < n; i++) { std::string a = v[i]; if (a.rfind("--", 0) == 0) { auto e = a.find('='); if (e == std::string::npos) opt[a.substr(2)] = i + 1 < n && std::strncmp(v[i + 1], "--", 2) ? v[++i] : "1"; else opt[a.substr(2, e - 2)] = a.substr(e + 1); } else pos.push_back(a); } }
    std::string s(const char* k, const char* d = "") const { auto i = opt.find(k); return i == opt.end() ? d : i->second; }
    double f(const char* k, double d) const { auto i = opt.find(k); return i == opt.end() ? d : std::atof(i->second.c_str()); }
};
Options options(const Args& a) {
    Options o; o.path = a.pos.at(0); o.ram = uint64_t(a.f("ram", 0) * 1e9); o.threads = (int)a.f("threads", 0); o.io_threads = (int)a.f("io", 8);
    o.max_batch = (int)a.f("batch", 512); o.context = (int64_t)a.f("ctx", 32768); return o;
}
int argmax(const float* l, int n) { return int(std::max_element(l, l + n) - l); }
void report(Model& m, const char* what, int n, double s) {
    auto& t = m.time; auto& w = m.ws->stats; const double k = 1000.0 / n;
    std::printf("%s: %d tokens, %.2f tok/s (%.1f ms/token)\n  ms/token: linear %.1f  attention %.1f  moe %.1f (waiting for SSD %.1f)  mix %.1f  ngram %.1f  head %.1f  embed %.1f\n",
        what, n, n / s, s * k, t.linear * k, t.attn * k, t.moe * k, t.io_wait * k, t.mix * k, t.ple * k, t.head * k, t.embed * k);
    std::printf("  experts: %.1f%% from RAM, %.1f MB read per token; peak RSS %.2f GB\n", 100.0 * w.hits / std::max<uint64_t>(1, w.hits + w.misses), w.misses * (double)m.ws->dir.expert_bytes / 1e6 / n, peak_rss_bytes() / 1e9);
    t = {}; w = {};
}
}  // namespace

int main(int argc, char** argv) try {
    std::string cmd = argc > 1 ? argv[1] : ""; Args a(argc, argv);
    if (cmd == "pack") {
        if (a.pos.size() < 2) throw std::runtime_error("usage: modelkaizo pack OUT.mkp IN-1.gguf [IN-2.gguf ...]");
        double t = now_s(); write_pack({a.pos.begin() + 1, a.pos.end()}, a.pos[0], (int)std::thread::hardware_concurrency());
        std::printf("done in %.0f s\n", now_s() - t); return 0;
    }
    if (cmd == "eval") {  // MODEL --ids FILE [--gen N] [--logits OUT.bin] [--chunk N]: raw token ids in, for checking against a reference
        double t = now_s(); Model m(options(a));
        std::printf("loaded in %.1f s: kernels %s, %d threads, %d expert slots (%.2f GB), resident %.2f GB\n", now_s() - t, m.K.name, m.pool.size(), m.ws->slots(), m.ws->slots() * m.ws->slot_bytes() / 1e9, m.ws->resident_bytes() / 1e9);
        std::vector<int> ids; if (FILE* f = std::fopen(a.s("ids").c_str(), "r")) { int x; while (std::fscanf(f, "%d", &x) == 1) ids.push_back(x); std::fclose(f); }
        if (ids.empty()) throw std::runtime_error("--ids FILE is missing or empty");
        auto s = m.new_state(); const int V = m.vocab_out(), chunk = std::min((int)a.f("chunk", 512), m.opt.max_batch), n = (int)ids.size(); FILE* out = a.s("logits").empty() ? nullptr : std::fopen(a.s("logits").c_str(), "wb");
        std::vector<float> lg(size_t(out ? chunk : 1) * V); t = now_s(); int cur = 0;
        for (int i = 0; i < n; i += chunk) {
            const int k = std::min(chunk, n - i), want = out ? k : i + k == n; m.forward(*s, &ids[i], k, lg.data(), want);
            if (out) for (int j = 0; j < k; j++) std::fwrite(&lg[size_t(j) * V], 4, m.c.vocab, out);
            if (want) cur = argmax(&lg[size_t(want - 1) * V], m.c.vocab);
        }
        if (out) std::fclose(out);
        report(m, "prompt", n, now_s() - t); const int gen = (int)a.f("gen", 0); if (!gen) return 0;
        std::printf("gen:"); t = now_s(); std::vector<int> made;
        for (int i = 0; i < gen; i++) { std::printf(" %d", cur); std::fflush(stdout); made.push_back(cur); m.forward(*s, &cur, 1, lg.data(), 1); cur = argmax(lg.data(), m.c.vocab); }
        std::printf("\n"); report(m, "generation", gen, now_s() - t); std::printf("%s\n", m.tok.decode(made).c_str()); return 0;
    }
    if (cmd == "tokenize") {  // MODEL < text
        File f; f.open(a.pos.at(0)); auto d = read_pack_dir(f); Tokenizer t; t.init(d.tokens, d.token_types, d.merges);
        std::string in; char b[65536]; for (size_t n; (n = std::fread(b, 1, sizeof b, stdin)) > 0;) in.append(b, n);
        for (int i : t.encode(in)) std::printf("%d ", i);
        std::printf("\n"); return 0;
    }
    throw std::runtime_error("commands: pack, eval, tokenize");
} catch (const std::exception& e) { std::fprintf(stderr, "error: %s\n", e.what()); return 1; }
