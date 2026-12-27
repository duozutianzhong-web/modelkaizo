#include "record.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "model.h"

namespace fs = std::filesystem;
namespace mk {
namespace {
struct Tap { std::string name; int nc, per, at = 0; File f; };
std::map<const uint8_t*, Tap> taps; int passage, length; size_t full; Model* reading;  // full: matrices with all inputs of the passage
const Kernels* real;
// The thread that takes the first rows of a product keeps its inputs.
void listen(const QMat& m, const QInput* in, int n, float* out, size_t stride, int g0, int g1) {
    if (!g0) if (auto it = taps.find(m.data); it != taps.end()) {
        Tap& t = it->second; const bool router = t.name.find("ffn_gate_inp") != std::string::npos;
        if (!router || n == length) {  // fewer: the engine only looks ahead for experts to load
            const bool again = router && t.at == t.per; if (again) t.at = 0;  // short passages: the engine may have looked ahead with as many; what it computes with comes last
            std::vector<uint16_t> h(size_t(n) * t.nc); for (int i = 0; i < n; i++) real->to_half(in[i].x, &h[size_t(i) * t.nc], t.nc);
            t.f.write_at(h.data(), h.size() * 2, (uint64_t(passage) * t.per + t.at) * t.nc * 2); t.at += n; if (t.at == t.per && !again && ++full == taps.size() && length > kChunk) reading->halt = true;
        }
    }
    real->matmul(m, in, n, out, stride, g0, g1);
}
std::vector<int> tokens(const Tokenizer& tok, const std::string& s) {
    std::vector<int> v; size_t from = 0; auto text = [&](size_t to) { if (to > from) { const auto t = tok.encode(std::string_view(s).substr(from, to - from)); v.insert(v.end(), t.begin(), t.end()); } };
    for (size_t i = 0; i < s.size();) { size_t n = 0; const int id = s[i] == '<' ? tok.special_at(std::string_view(s).substr(i), n) : -1; if (id < 0) { i++; continue; } text(i); v.push_back(id); from = i += n; }
    text(s.size()); return v;
}
}  // namespace
}  // namespace mk

extern "C" const mk::Kernels& __real__ZN2mk7kernelsEv();
extern "C" const mk::Kernels& __wrap__ZN2mk7kernelsEv() {
    static const mk::Kernels k = [] { mk::real = &__real__ZN2mk7kernelsEv(); mk::Kernels c = *mk::real; c.matmul = mk::listen; return c; }(); return k;
}

namespace mk {

void record(const std::string& model, const std::string& text, const std::string& folder, const std::vector<std::string>& mats, int until, double seconds, double ram_gb, int each) {
    const double t0 = now_s(); fs::create_directories(fs_path(folder)); const std::string state = folder + "/done"; passage = 0; length = each; std::ifstream(fs_path(state)) >> passage; if (passage >= until) return;
    Options o; o.path = model; o.ram = uint64_t(ram_gb * double(1 << 30)); o.context = 4096; o.max_batch = kPassage; o.draft = false; const auto m = open_model(o);
    for (auto& n : mats) { const QMat q = m->ws->mat(n); if (q.pad) throw std::runtime_error(n + " has padded inputs"); Tap& t = taps[q.data]; t.name = n; t.nc = q.nc; t.per = n == "output.weight" ? std::min(kChunk, length) : length; t.f.open_rw(folder + "/" + n + ".f16"); }
    std::stringstream all; all << std::ifstream(fs_path(text), std::ios::binary).rdbuf(); std::vector<int> ids; int at = 0; std::vector<float> lg(size_t(kChunk) * m->vocab_out()); const int end = m->tok.special("<|endoftext|>");
    for (std::string doc; at < until && now_s() - t0 < seconds && std::getline(all, doc, '\f');) {  // a document ends with its passage; short ones share one
        for (int t : tokens(m->tok, doc)) if ((int)ids.size() < length) ids.push_back(t);
        if ((int)ids.size() < length) { ids.push_back(end); if ((int)ids.size() < length) continue; }
        if (at++ < passage) { ids.clear(); continue; }
        auto s = m->new_state(); reading = m.get(); full = 0; m->halt = false;
        try { m->forward(*s, ids.data(), length, lg.data(), std::min(kChunk, length)); } catch (const std::exception&) { if (full < taps.size()) throw; }
        ids.clear();
        for (auto& [p, t] : taps) { if (t.at != t.per) throw std::runtime_error(t.name + ": " + std::to_string(t.at) + " inputs of a passage"); t.at = 0; }
        { std::ofstream(fs_path(state + ".new")) << ++passage; } replace_file(state + ".new", state);
    }
    if (at < until && all.eof()) throw std::runtime_error(text + " has only " + std::to_string(at) + " passages of " + std::to_string(length) + " tokens");
    std::printf("%d passages of %d tokens, %.0f s, %.1f GB of RAM\n", passage, length, now_s() - t0, double(peak_rss_bytes()) / 1e9); taps.clear();
}

std::vector<uint8_t> text_kinds(const std::string& model, const std::string& text, int passages, int each) {
    File f; f.open(model); Tokenizer tok; tok.init(read_pack_dir(f)); std::ifstream all(fs_path(text), std::ios::binary); std::vector<uint8_t> v; const size_t end = size_t(passages) * each; size_t n = 0; int number = 0;
    for (std::string doc; v.size() < end && std::getline(all, doc, '\f'); number++) {
        const size_t add = std::min(tokens(tok, doc).size(), size_t(each) - n); v.insert(v.end(), add, uint8_t(number % 4)); n += add;
        if (n < size_t(each)) { v.push_back(uint8_t(number % 4)); n++; }
        if (n == size_t(each)) n = 0;
    }
    return v;
}

std::vector<float> recorded(const std::string& folder, const std::string& mat, int nc, int passages, int from, int length) {
    File f; f.open(folder + "/" + mat + ".f16"); const size_t per = mat == "output.weight" ? std::min(kChunk, length) : length; std::vector<uint16_t> h(per * size_t(passages) * nc); f.read_at(h.data(), h.size() * 2, uint64_t(from) * per * nc * 2);
    std::vector<float> x(h.size()); for (size_t i = 0; i < h.size(); i++) x[i] = half_to_float(h[i]); return x;
}

}  // namespace mk
