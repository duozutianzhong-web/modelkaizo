// Converts small random models. What must never happen: that a file is overwritten which is not a converted model, or that a good
// model is lost because a new one fails.
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <random>
#include <sstream>

#ifndef _WIN32
#include <csignal>
#include <sys/resource.h>
#endif

#include "pack.h"

using namespace mk;
namespace fs = std::filesystem;

static int bad = 0;
static void check(const std::string& what, bool ok) { if (!ok) { std::printf("%s FAILED\n", what.c_str()); bad++; } }
template <class F> static void refuses(const std::string& what, const std::string& reason, F&& f) {
    try { f(); check(what + ": not refused", false); } catch (const std::exception& e) { check(what + ": " + e.what(), std::string(e.what()).find(reason) != std::string::npos); }
}
static std::string bytes_of(const std::string& p) { std::ifstream f(fs_path(p), std::ios::binary); std::stringstream s; s << f.rdbuf(); return s.str(); }
static void put(const std::string& p, const std::string& b) { std::ofstream(fs_path(p), std::ios::binary) << b; }

struct Tensor { std::string name; std::vector<uint64_t> ne; uint32_t type; };
struct Writer {
    std::string b; template <class T> void pod(T v) { b.append(reinterpret_cast<const char*>(&v), sizeof v); }
    void str(const std::string& s) { pod<uint64_t>(s.size()); b += s; }
    void number(const std::string& k, uint32_t v) { str(k); pod<uint32_t>(4); pod(v); }
    void text(const std::string& k, const std::string& v) { str(k); pod<uint32_t>(8); str(v); }
};
static std::string gguf(const std::vector<Tensor>& ts, bool one_place = false) {  // with random contents
    Writer w; w.b = "GGUF"; w.pod<uint32_t>(3); w.pod<uint64_t>(ts.size()); w.pod<uint64_t>(5);
    w.text("general.architecture", "qwen3"); w.number("qwen3.block_count", 1); w.number("qwen3.expert_count", 40); w.number("tokenizer.ggml.eos_token_id", 1); w.str("tokenizer.ggml.tokens"); w.pod<uint32_t>(9); w.pod<uint32_t>(8); w.pod<uint64_t>(2); w.str("a"); w.str("b");
    uint64_t off = 0; GTensor t;
    for (auto& x : ts) { w.str(x.name); w.pod<uint32_t>((uint32_t)x.ne.size()); for (auto n : x.ne) w.pod(n); w.pod(x.type); w.pod(one_place ? 0 : off); t.ne = x.ne; t.type = x.type; off = align_up((one_place ? 0 : off) + t.bytes(), 32); }
    w.b.resize(align_up(w.b.size(), 32)); static std::mt19937 r(3); const size_t at = w.b.size(); w.b.resize(at + off); for (size_t i = at; i < w.b.size(); i++) w.b[i] = char(r() & 0xBF);  // so that no half float is infinite
    return w.b;
}

int main() {
    const auto dir = fs::temp_directory_path() / ("mk-pack-" + std::to_string(std::random_device()())); fs::create_directories(dir / "sub"); auto in = [&](const char* n) { return utf8(dir / fs_path(n)); };
    const std::string A = gguf({{"token_embd.weight", {512, 100}, G_Q8_0}, {"output_norm.weight", {512}, G_F32}, {"blk.0.attn_q.weight", {512, 300}, G_Q4_K}, {"blk.0.ffn_gate_exps.weight", {512, 64, 40}, G_Q4_K}, {"blk.0.ffn_up_exps.weight", {512, 64, 40}, G_Q4_K}, {"blk.0.ffn_down_exps.weight", {512, 64, 40}, G_Q4_K}}), a = in("a.gguf"), b = in("b.gguf"), out = in("モデル.mkp"), part = out + ".part"; put(a, A); put(b, A);
    write_pack({a}, out, 2); const std::string whole = bytes_of(out); check("a model", whole.substr(0, 8) == "MKPACK01"); write_pack({a}, out, 2); check("an older model is replaced", bytes_of(out) == whole);
    put(part, "MKPART01" + std::string(9999, '\0')); write_pack({a}, out, 2); check("what a stopped run left is replaced", bytes_of(out) == whole && !fs::exists(fs_path(part)));
    put(part, A); refuses("another file in the way", "is not a model file", [&] { write_pack({a}, out, 2); }); check("it stays", bytes_of(part) == A); fs::remove(fs_path(part));

    // A run that fails: the old model stays and nothing else is left.
    auto kept = [&](const std::string& what) { check(what + ": the old model stays", bytes_of(out) == whole && !fs::exists(fs_path(part))); };
    {   // Many large matrices that all lie in the same place of the file. Sixteen rows are stored for the one that each has.
        const uint64_t wide = 1 << 23, free = fs::space(dir).available, n = free / (wide * 17) + 2; std::vector<Tensor> ts{{"token_embd.weight", {wide, 1}, G_Q8_0}}; for (uint64_t i = 0; i < n; i++) ts.push_back({"blk.0.m" + std::to_string(i) + ".weight", {wide, 1}, G_Q8_0});
        if (n < 100000) { put(in("large.gguf"), gguf(ts, true)); refuses("no space", "are missing", [&] { write_pack({in("large.gguf")}, out, 2); }); kept("no space"); fs::remove(dir / "large.gguf"); }
    }
#ifdef _WIN32
    { File f; f.open(out); refuses("a model in use", "in use", [&] { write_pack({a}, out, 2); }); } check("the new one is complete", bytes_of(part) == whole && bytes_of(out) == whole); fs::remove(fs_path(part));
#else
    { rlimit was; getrlimit(RLIMIT_FSIZE, &was); rlimit l = was; l.rlim_cur = whole.size() / 2; std::signal(SIGXFSZ, SIG_IGN); setrlimit(RLIMIT_FSIZE, &l); refuses("a write that fails", "write", [&] { write_pack({a}, out, 2); }); setrlimit(RLIMIT_FSIZE, &was); kept("a write that fails"); }
    { File f; f.open(out); write_pack({a}, out, 2); check("a model in use is replaced", bytes_of(out) == whole); }
#endif

    refuses("wrong order", "not overwritten", [&] { write_pack({out}, a, 2); }); refuses("a missing file", "cannot open", [&] { write_pack({in("none")}, out, 2); });
    const std::string other[] = {"", "text", std::string(9999, '\0'), A, "MKPACK0"};
    for (auto& x : other) { put(in("other"), x); refuses("another file", "is not a model file", [&] { write_pack({a}, in("other"), 2); }); check("another file stays", bytes_of(in("other")) == x); }
    refuses("a folder", "is not a model file", [&] { write_pack({a}, in("sub"), 2); });
    // The file to convert under another name, even if it looks like a model file.
    auto itself = [&](const std::string& what, const std::string& to) { refuses(what, "one of the files to convert", [&] { write_pack({a, b}, to, 2); }); check(what + " stays", bytes_of(a) == A && bytes_of(b) == A); };
    itself("the same name", a); itself("the second file", b); itself("another spelling", in("sub/../b.gguf")); refuses("a model as its own source", "one of the files to convert", [&] { write_pack({out}, out, 2); });
    std::error_code e; fs::create_symlink(fs_path(b), dir / "link", e); if (!e) itself("a link", in("link")); e.clear(); fs::create_hard_link(fs_path(b), dir / "hard", e); if (!e) itself("a second name", in("hard"));
    e.clear(); fs::create_symlink(fs_path(out), dir / "to model", e); if (!e) { write_pack({a}, in("to model"), 2); check("a link to a model stays a link", fs::is_symlink(dir / "to model") && !fs::is_symlink(fs_path(out))); }
    check("the model is as it was", bytes_of(out) == whole); fs::remove_all(dir); std::printf(bad ? "%d failed\n" : "all passed\n", bad); return bad != 0;
}
