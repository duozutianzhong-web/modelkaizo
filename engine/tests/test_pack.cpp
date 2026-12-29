// Converts small random models. What must never happen: that a file is overwritten which is not a converted model, or that a good
// model is lost because a new one fails.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <sstream>
#include <thread>

#ifndef _WIN32
#include <csignal>
#include <sys/resource.h>
#endif

#include "weight_store.h"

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
static std::string gguf(const std::vector<Tensor>& ts, bool one_place = false, uint32_t files = 0) {  // with random contents
    Writer w; w.b = "GGUF"; w.pod<uint32_t>(3); w.pod<uint64_t>(ts.size()); w.pod<uint64_t>(files ? 7 : 5);
    const std::string arch = files ? "qwen4exp" : "qwen3";  // the first reads a table from its GGUF file
    w.text("general.architecture", arch); uint32_t layers = 1; for (auto& x : ts) if (x.name.starts_with("blk.")) layers = std::max(layers, uint32_t(std::atoi(&x.name[4])) + 1); w.number(arch + ".block_count", layers); w.number(arch + ".expert_count", files ? 0 : 40); w.number("tokenizer.ggml.eos_token_id", 1); w.str("tokenizer.ggml.tokens"); w.pod<uint32_t>(9); w.pod<uint32_t>(8); w.pod<uint64_t>(2); w.str("a"); w.str("b");
    if (files) { w.number("split.count", files); w.number("split.tensors.count", 2); }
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

    check("checksums", verify_pack(out)); auto changed = [&](size_t at) { std::string x = whole; x[at] ^= 4; put(in("changed.mkp"), x); }; PackDir places; { File f; f.open(out); places = read_pack_dir(f); }
    std::vector<size_t> bytes{4096, whole.size() - 1, places.embed.off + 9, places.vecs.at("output_norm.weight").off + 9, places.experts[0].off + 39 * places.expert_size(0) + 9}; for (auto& [n, m] : places.mats) bytes.push_back(m.off + m.bytes - 1);
    for (size_t at : bytes) { changed(at); refuses("a changed byte", "damaged", [&] { verify_pack(in("changed.mkp")); }); }
    put(in("changed.mkp"), whole.substr(0, whole.size() - 9)); refuses("a model cut off", "incomplete", [&] { verify_pack(in("changed.mkp")); });
    { std::string x = whole; std::fill(x.begin() + 24, x.begin() + 40, '\0'); put(in("changed.mkp"), x); check("a model without checksums", !verify_pack(in("changed.mkp"))); }

    {   // The same model laid out by hand, as a maker of weights would, and written in another order by two writers
        const Gguf g({a}); const PackPlan p = plan_model(g, [](const GTensor&) { return false; }); PackLayout l; l.dir = p.layout.dir; l.dir.mats.clear(); l.dir.vecs.clear(); l.dir.experts.clear(); l.dir.expert_bytes = 0; const PackDir& was = p.layout.dir;
        std::map<uint64_t, std::string> order; for (auto& [n, m] : was.mats) order[m.off] = n;
        for (auto& [n, v] : was.vecs) order[v.off] = n;
        order[was.embed.off] = "";
        for (auto& [off, n] : order) if (n.empty()) l.table(l.dir.embed, was.embed.type, was.embed.dim, was.embed.rows); else if (was.mats.count(n)) l.mat(n, was.mats.at(n)); else l.vec(n, was.vecs.at(n).n);
        l.experts(0, std::vector<PackExperts>(40, was.experts[0])); l.settle(); check("the same places", l.size() == whole.size()); const std::string to = in("own.mkp"); const auto n = l.pieces.size();
        auto some = [&](PackWriter& w, size_t from, size_t end) { for (size_t i = end; i-- > from;) w.write(&whole[l.pieces[i].off], l.pieces[i].bytes, l.pieces[i].off); };
        { PackWriter w(to, l, 7); check("nothing yet", w.note().empty()); some(w, n / 2, n); w.keep("half"); } refuses("half a model", "not finished", [&] { File f; f.open(to + ".part"); read_pack_dir(f); }); check("the note", PackWriter::kept(to) == "half" && !fs::exists(fs_path(to)));
        { PackWriter w(to, l, 7); check("goes on", w.note() == "half"); some(w, 0, n / 2); w.finish(); } check("the same model", bytes_of(to) == whole && !fs::exists(fs_path(to + ".part")));
        { PackWriter w(to, l, 7); w.keep("half"); } { PackWriter w(to, l, 8); check("another source begins anew", w.note().empty()); } fs::remove(fs_path(to + ".part")); fs::remove(fs_path(to));
    }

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

    {   // Split files, of which one is named, and files that cannot be read.
        const std::string one = in("s-00001-of-00002.gguf"), other = in("s-00002-of-00002.gguf"), to = in("s.mkp"); const std::vector<Tensor> ts{{"token_embd.weight", {512, 100}, G_Q8_0}}, table{{"per_layer_token_embd.weight", {64, 50}, G_Q8_0}};
        put(one, gguf(ts, false, 2)); refuses("a missing part", "s-00002-of-00002.gguf is not there", [&] { write_pack({one}, to, 2); });
        put(other, gguf(table, false, 2)); refuses("a part as target", "one of the files to convert", [&] { write_pack({one}, other, 2); }); write_pack({one, other}, to, 2); const std::string both = bytes_of(to); File f; f.open(to); const PackDir d = read_pack_dir(f); check("both parts are read", d.ngram_file == "s-00002-of-00002.gguf" && d.ngram.rows == 50 && d.embed.rows == 100); f.close();
        for (auto& p : {one, other}) { fs::remove(fs_path(to)); write_pack({p}, to, 2); check("one part is enough", bytes_of(to) == both); }
        fs::rename(fs_path(other), fs_path(in("table.gguf"))); refuses("a part under another name", "is not there", [&] { write_pack({one}, to, 2); }); write_pack({one, in("table.gguf")}, to, 2); f.open(to); check("it can be named", read_pack_dir(f).ngram_file == "table.gguf"); f.close(); const std::string last = bytes_of(to);
        put(in("alone.gguf"), gguf(ts, false, 2)); refuses("a part alone", "name the others", [&] { write_pack({in("alone.gguf")}, to, 2); }); refuses("parts of two models", "do not belong together", [&] { write_pack({in("alone.gguf"), a}, to, 2); });
        auto broken = [&](const std::string& what, const std::string& reason, const std::string& content) { put(in("x.gguf"), content); refuses(what, reason, [&] { write_pack({in("x.gguf")}, to, 2); }); };
        broken("cut", "not complete", A.substr(0, A.size() - 99)); broken("cut header", "within its header", A.substr(0, 200)); broken("empty", "is empty", ""); broken("not started", "not complete", std::string(9999, '\0')); broken("something else", "not a GGUF", "Hello, world");
        broken("reference", "Git LFS", "version https://git-lfs.github.com/spec/v1\noid sha256:0\n"); broken("web page", "web page", "<!DOCTYPE html>"); broken("model", "converted already", whole); check("the model stays", bytes_of(to) == last);
    }

    {   // What comes in 16 bits, kept in 8: no number is off by more than half a step, of which the largest of 32 has 127.
        GTensor t; t.name = "blk.0.attn_q.weight"; t.ne = {300, 20}; t.type = G_BF16; std::mt19937 r(9); std::vector<uint16_t> raw(300 * 20); for (auto& x : raw) x = uint16_t((r() & 1) << 15 | (110 + r() % 12) << 7 | (r() & 127));
        PackMat m{}; m.fmt = Fmt::B8; m.nc = 512; m.pad = 212; m.rows = 20; m.nr = 32; m.bytes = qmat_bytes(m.fmt, 20, 512); std::vector<uint8_t> b(m.bytes); pack_rows({&t, 0, 20, m, 0}, reinterpret_cast<const uint8_t*>(raw.data()), 20, b.data());
        const auto L = group_layout(Fmt::B8, 512); double worst = 0; bool none = true;
        for (int row = 0; row < 20; row++) for (int c = 0; c < 512; c++) {
            const uint8_t* g = &b[row / kRows * L.stride]; uint16_t h; std::memcpy(&h, g + L.scales + (c / 32 * kRows + row % kRows) * 2, 2); const float d = half_to_float(h), x = d * int8_t(g[L.codes + size_t(c / 4) * 64 + row % kRows * 4 + c % 4]);
            float was = 0; if (c < 300) { const uint32_t u = uint32_t(raw[row * 300 + c]) << 16; std::memcpy(&was, &u, 4); } else none &= x == 0;
            worst = std::max(worst, std::fabs(double(x) - was) / d);
        }
        check("16 bits kept in 8: " + std::to_string(worst), worst < 0.57 && none);
    }

    {   // A model in our own layouts, fixed matrices and experts, each with a table of its own.
        std::mt19937 r(5); PackDir d; d.texts["architecture"] = "qwen3"; d.ints["layers"] = {1}; d.ints["expert_count"] = {4}; std::string file(4096, '\0');
        auto put_in = [&](uint64_t n) { const uint64_t at = align_up(file.size(), kPage); file.resize(at + n); for (uint64_t i = at; i < file.size(); i++) file[i] = char(r()); return at; };
        d.embed = {G_Q8_0, 256, 4, 0, 272}; d.embed.off = put_in(4 * 272);
        std::vector<float> t(144); for (int i = 0; i < 144; i++) t[i] = i % 48 < 32 ? float(int(r() % 128) * 2 - 127) : 1 + i % 48 * .1f; const uint64_t tables = put_in(144 * 4); d.vecs["ring.tables"] = {tables, 144}; auto set = [&](std::string& f, int i, float v) { std::memcpy(&f[tables + i * 4], &v, 4); }; for (int i = 0; i < 144; i++) set(file, i, t[i]);
        auto mat = [&](Fmt f, int lut, int rows, int nc, int pad) { PackMat m{}; m.fmt = f; m.lut = uint16_t(lut); m.pad = uint16_t(pad); m.rows = rows; m.nr = (int)align_up(rows, kRows); m.nc = nc; m.bytes = qmat_bytes(f, rows, nc); return m; };
        for (int k = 0; k < 3; k++) { auto& m = d.mats["blk.0.m" + std::to_string(k)] = mat(Fmt(int(Fmt::R2) + k), 2 - k, 40, 512, 12); m.off = put_in(m.bytes); }
        d.experts.resize(1); auto& E = d.experts[0]; uint64_t sz = 0; for (int p = 0; p < 3; p++) { E.part[p] = mat(Fmt(int(Fmt::R2) + p), p, p < 2 ? 64 : 256, p < 2 ? 256 : 512, 0); E.part[p].off = sz; sz += align_up(E.part[p].bytes, 64); } d.expert_bytes = d.expert_size(0); E.off = put_in(4 * d.expert_bytes);
        file.resize(align_up(file.size(), kPage)); const std::string p = in("rings.mkp"); auto save = [&](std::string f, const PackDir& d) { const std::string b = pack_dir_bytes(d); const uint64_t h[4] = {f.size(), b.size(), 0, 0}; std::memcpy(&f[0], "MKPACK01", 8); std::memcpy(&f[8], h, sizeof h); put(p, f + b); }; save(file, d);
        for (float compact : {0.f, .25f, 1.f}) {
            WeightStore w(p, compact, 2); w.load(64 << 20, 1); auto same = [&](const QMat& m, const PackMat& f, uint64_t off) { return m.fmt == f.fmt && m.nr == f.nr && m.nc == f.nc && !std::memcmp(m.data, &file[off], f.bytes) && m.ring->value[3] == t[f.lut * 48 + 3] && m.ring->step[15] == t[f.lut * 48 + 47]; };
            for (auto& [n, m] : d.mats) check("a fixed matrix in a ring layout", same(w.mat(n), m, m.off) && w.asked("ring.tables"));
            int ids[4] = {0, 1, 2, 3}; w.acquire(0, ids, 4); w.send(); for (int x = 0; x < 4; x++) { const Expert& e = w.wait(0, x); const QMat* q[3] = {&e.gate, &e.up, &e.down}; for (int k = 0; k < 3; k++) check("an expert in a ring layout", same(*q[k], E.part[k], E.off + x * d.expert_size(0) + E.part[k].off)); } w.release(0, ids, 4);
        }
        auto wrong = [&](const std::string& what, const std::string& f, const PackDir& d) { save(f, d); refuses(what, "damaged model file", [&] { WeightStore w(p, 1, 1); }); };
        for (float v : {2.f, 0.f, 1.5f, 129.f, -129.f, NAN}) { std::string f = file; set(f, 48 + 31, v); wrong("a table with the value " + std::to_string(v), f, d); }
        for (float v : {-1.f, INFINITY, NAN}) { std::string f = file; set(f, 47, v); wrong("a table with the step " + std::to_string(v), f, d); }
        PackDir x = d; x.mats["blk.0.m1"].lut = 3; wrong("a table that is not there", file, x); x = d; x.experts[0].part[2].lut = 3; wrong("a table of experts that is not there", file, x); x = d; x.vecs.erase("ring.tables"); wrong("no tables", file, x); x = d; x.vecs["ring.tables"].n = 143; wrong("part of a table", file, x);
    }

    {   // Room for another program: large matrices leave the RAM, last layer first, and each is there while its layer is computed.
        std::vector<Tensor> ts{{"token_embd.weight", {512, 100}, G_Q3_K}}; for (int l = 0; l < 4; l++) for (const char* n : {"a", "b"}) ts.push_back({"blk." + std::to_string(l) + "." + n + ".weight", {512, 4096}, G_IQ4_XS});
        put(in("large.gguf"), gguf(ts)); write_pack({in("large.gguf")}, in("large.mkp"), 2); WeightStore w(in("large.mkp"), 0, 2); w.load(64 << 20, 4); const std::string file = bytes_of(in("large.mkp"));
        const auto there = [&](int l) { bool r = true; for (const char* n : {"a", "b"}) { const std::string name = "blk." + std::to_string(l) + "." + n + ".weight"; const auto& m = w.dir.mats.at(name); r = r && !std::memcmp(w.mat(name).data, &file[m.off], m.bytes); } return r; };
        const auto all = [&] { std::string r; for (int l = 0; l < 4; l++) r += there(l) ? '1' : '0'; return r; }; uint64_t layer = 0; for (auto& [n, m] : w.dir.mats) if (n.starts_with("blk.0.")) layer += align_up(m.bytes, kPage);
        check("all in RAM", all() == "1111"); check("room for less than a layer", w.make_room(1000) == layer);
#ifndef _WIN32  // Windows only says that it may be lost
        check("and its layers are gone", all() == "1100"); check("more room", w.make_room(2 * layer) == 2 * layer && all() == "1000"); check("as much as there is", w.make_room(uint64_t(1) << 40) == 3 * layer && all() == "0000");
#endif
        for (int pass = 0; pass < 2; pass++) for (int l = 0; l < 4; l++) { w.use(l); check("there when it is computed", there(l)); }
        check("nothing is missing afterwards", w.make_room(0) == 0 && all() == "1111");
        { auto l = std::make_unique<WeightStore::Busy>(w.pass()); std::atomic<bool> done{false}; std::thread t([&] { w.make_room(layer); done = true; }); std::this_thread::sleep_for(std::chrono::milliseconds(50)); check("not within a pass", !done && all() == "1111"); l.reset(); t.join(); check("but after it", done); w.make_room(0); }
    }

    // A file whose own layers are in 2 or 3 bits is one for little memory: nothing in it grows for the sake of speed, and it is held in RAM as it is stored.
    for (const uint32_t most : {G_IQ2_XXS, G_IQ3_XXS, G_IQ2_XS}) {
        const bool small = most != G_IQ2_XS;
        const std::pair<uint32_t, Fmt> forms[] = {{most, most == G_IQ2_XXS ? Fmt::X1 : small ? Fmt::D3 : Fmt::X2}, {G_IQ3_S, small ? Fmt::Y3 : Fmt::N4}, {G_Q3_K, small ? Fmt::K3 : Fmt::K6}, {G_Q2_K, Fmt::K2}, {G_IQ2_S, small ? Fmt::Y2 : Fmt::S4}, {G_IQ4_XS, Fmt::N4}};
        std::vector<Tensor> ts{{"token_embd.weight", {512, 100}, G_Q3_K}}; for (auto& [t, f] : forms) ts.push_back({"blk.0.m" + std::to_string(t) + ".weight", {512, 40}, t});
        put(in("two.gguf"), gguf(ts)); write_pack({in("two.gguf")}, in("two.mkp"), 2); WeightStore w(in("two.mkp"), 0, 2); w.load(64 << 20, 1); const Gguf g({in("two.gguf")});
        for (auto& [t, f] : forms) {
            const std::string name = "blk.0.m" + std::to_string(t) + ".weight"; const QMat m = w.mat(name); check(name + " in its form", m.fmt == f); const GTensor& is = g.tensors.at(name);
            const std::vector<float> was = g.read_f32(is); std::vector<float> now(512 * kRows); bool same = true;
            for (int r = 0; r < 40; r++) { if (r % kRows == 0) decode_group(m, r / kRows, now.data()); for (int c = 0; c < 512; c++) { const float x = was[r * 512 + c]; same = same && (!std::isfinite(x) || std::fabs(x - now[r % kRows * 512 + c]) <= 1e-6f * std::fabs(x)); } }
            check(name + " has the weights of the file", same);
        }
    }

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
