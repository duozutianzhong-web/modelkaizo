#include "pack.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <exception>
#include <filesystem>
#include <mutex>
#include <stdexcept>

#include "threadpool.h"

namespace mk {
namespace {
constexpr char kMagic[] = "MKPACK01", kPart[] = "MKPART01";  // the second while it is being written

// The first page of the file. Then come the checksums and the weights, and at the end the directory. Earlier versions had no checksums
// and wrote only the first three fields.
struct Head { char magic[8]; uint64_t dir, dir_bytes, dir_sum, pieces; };
struct Sum { uint64_t off, bytes, sum; };  // of a piece

struct Check {  // XXH64, but the last 32 bytes are filled up with zeros
    static constexpr uint64_t a = 0x9E3779B185EBCA87u, b = 0xC2B2AE3D27D4EB4Fu, c = 0x165667B19E3779F9u, d = 0x85EBCA77C2B2AE63u;
    uint64_t v[4] = {a + b, b, 0, 0 - a}, n = 0;
    static uint64_t turn(uint64_t x, int k) { return x << k | x >> (64 - k); }
    static uint64_t mix(uint64_t h, uint64_t x) { return turn(h + x * b, 31) * a; }
    void add(const void* data, uint64_t more) {  // a multiple of 32 bytes, except the last time
        const auto* p = static_cast<const uint8_t*>(data); n += more;
        for (uint64_t i = 0; i < more; i += 32) { uint64_t x[4] = {}; if (more - i >= 32) std::memcpy(x, p + i, 32); else std::memcpy(x, p + i, more - i); for (int k = 0; k < 4; k++) v[k] = mix(v[k], x[k]); }
    }
    uint64_t sum() const {
        uint64_t h = turn(v[0], 1) + turn(v[1], 7) + turn(v[2], 12) + turn(v[3], 18); for (uint64_t x : v) h = (h ^ mix(0, x)) * a + d;
        h += n; h = (h ^ h >> 33) * b; h = (h ^ h >> 29) * c; return h ^ h >> 32;
    }
};
uint64_t checksum(const void* p, uint64_t n) { Check c; c.add(p, n); return c.sum(); }
Head read_head(const File& f) { Head h{}; f.read_at(&h, std::min<uint64_t>(sizeof h, f.size()), 0); return h; }
bool is(const Head& h, const char* magic) { return !std::memcmp(h.magic, magic, 8); }

struct Out {
    std::string b;
    template <class T> void pod(const T& v) { b.append(reinterpret_cast<const char*>(&v), sizeof v); }
    void str(const std::string& s) { pod<uint64_t>(s.size()); b += s; }
};
struct In {
    const std::string& b; size_t p = 0;
    void need(uint64_t n) { if (n > b.size() - p) throw std::runtime_error("damaged model file"); }
    template <class T> T pod() { need(sizeof(T)); T v; std::memcpy(&v, b.data() + p, sizeof v); p += sizeof v; return v; }
    std::string str() { auto n = pod<uint64_t>(); need(n); std::string s = b.substr(p, n); p += n; return s; }
};
}  // namespace

std::string pack_dir_bytes(const PackDir& d) {
    Out o;
    o.pod<uint64_t>(d.ints.size()); for (auto& [k, v] : d.ints) { o.str(k); o.pod<uint64_t>(v.size()); for (auto x : v) o.pod(x); }
    o.pod<uint64_t>(d.reals.size()); for (auto& [k, v] : d.reals) { o.str(k); o.pod(v); }
    for (auto* l : {&d.tokens, &d.merges}) { o.pod<uint64_t>(l->size()); for (auto& s : *l) o.str(s); }
    o.pod<uint64_t>(d.token_types.size()); for (auto x : d.token_types) o.pod(x);
    o.pod<uint64_t>(d.mats.size()); for (auto& [k, v] : d.mats) { o.str(k); o.pod(v); }
    o.pod<uint64_t>(d.vecs.size()); for (auto& [k, v] : d.vecs) { o.str(k); o.pod(v); }
    o.pod<uint64_t>(d.experts.size()); for (auto& e : d.experts) o.pod(e);
    o.pod(d.expert_bytes); o.pod(d.embed); o.pod(d.ngram); o.str(d.ngram_file);
    o.pod<uint64_t>(d.texts.size()); for (auto& [k, v] : d.texts) { o.str(k); o.str(v); }
    o.pod<uint64_t>(d.token_scores.size()); for (float x : d.token_scores) o.pod(x);
    return o.b;
}

int64_t PackDir::i(const std::string& k) const {
    auto it = ints.find(k); if (it == ints.end() || it->second.empty()) throw std::runtime_error("model file lacks " + k); return it->second[0];
}

const std::vector<int64_t>& PackDir::list(const std::string& k) const { auto it = ints.find(k); if (it == ints.end()) throw std::runtime_error("model file lacks " + k); return it->second; }
double PackDir::real(const std::string& k) const { auto it = reals.find(k); if (it == reals.end()) throw std::runtime_error("model file lacks " + k); return it->second; }
int PackDir::count(const std::string& k, int64_t otherwise) const {
    const int64_t n = i(k, otherwise); if (n < 1 || n > 1 << 24) throw std::runtime_error("the model file has no usable value for " + k); return (int)n;
}
void PackDir::check(const std::string& prefix, std::initializer_list<Shape> shapes) const {
    for (auto& s : shapes) {
        const std::string n = prefix + s.name; const auto m = mats.find(n); const auto v = vecs.find(n);
        if (s.inputs ? m != mats.end() && (m->second.rows != s.rows || m->second.nc - m->second.pad != s.inputs) : v != vecs.end() && v->second.n != (uint64_t)s.rows) throw std::runtime_error("unexpected shape of " + n);
    }
}
void PackDir::check_experts(int l, int dim, int ff) const {
    if ((size_t)l < experts.size()) for (int p = 0; p < 3; p++) if (const auto& m = experts[l].part[p]; m.nc && (p || m.rows) && (m.rows != (p < 2 ? ff : dim) || m.nc - m.pad != (p < 2 ? dim : ff))) throw std::runtime_error("unexpected shape of the experts in layer " + std::to_string(l));
}

// Everything that is read later on must lie inside the file and have the size its shape says.
static void check_places(const PackDir& d, uint64_t end) {
    auto fits = [&](uint64_t off, uint64_t bytes) { return off <= end && bytes <= end - off; };
    const auto rings = d.vecs.find("ring.tables"); const uint64_t tables = rings == d.vecs.end() || rings->second.n % 48 ? 0 : rings->second.n / 48;
    auto sound = [&](const PackMat& m) {
        const bool floats = m.fmt == Fmt::BF || m.fmt == Fmt::FF; constexpr int kMost = 1 << 28;
        return m.fmt <= Fmt::R4 && m.fmt != Fmt::T6 && m.lut < (ring_layout(m.fmt) ? tables : 4) && m.nc > m.pad && m.nc <= kMost && (floats || m.nc % kSuper == 0) && m.rows > 0 && m.rows <= kMost && m.nr == (int)align_up(m.rows, kRows) && m.bytes == qmat_bytes(m.fmt, m.rows, m.nc);
    };
    auto table = [&](const PackRows& t) { const auto k = gtype_info(t.type); return t.dim > 0 && t.dim % k.block == 0 && t.row_bytes == uint64_t(t.dim / k.block) * k.bytes && t.rows > 0 && t.rows <= ~uint64_t(0) / t.row_bytes; };
    bool ok = d.i("layers") > 0 && d.i("layers") <= 4096 && table(d.embed) && fits(d.embed.off, d.embed.rows * d.embed.row_bytes) && (d.ngram_file.empty() && !d.ngram.dim ? true : table(d.ngram) && (!d.ngram_file.empty() || fits(d.ngram.off, d.ngram.rows * d.ngram.row_bytes)));
    for (auto& [n, m] : d.mats) ok = ok && sound(m) && fits(m.off, m.bytes);
    for (auto& [n, v] : d.vecs) ok = ok && v.n <= end / 4 && fits(v.off, v.n * 4);
    const int64_t each = d.experts.empty() ? 0 : d.i("expert_count"); ok = ok && each >= 0 && each <= 1 << 16;
    for (size_t l = 0; l < d.experts.size() && ok; l++) if (const auto& E = d.experts[l]; E.part[0].nc) {
        uint64_t at = 0; for (auto& m : E.part) { ok = ok && (sound(m) || (at == 0 && !m.rows && !m.nr && !m.bytes && &m == E.part)) && m.off == at; at += align_up(m.bytes, 64); }
        ok = ok && at <= end && fits(E.off, d.expert_size((int)l) * each);
    }
    if (!ok) throw std::runtime_error("damaged model file");
}

static void read_rings(PackDir& d, const File& f) {
    const auto it = d.vecs.find("ring.tables"); if (it == d.vecs.end()) return;
    std::vector<float> x(it->second.n); f.read_at(x.data(), x.size() * 4, it->second.off); bool ok = !x.empty() && x.size() % 48 == 0; d.rings.resize(x.size() / 48);
    for (size_t t = 0; t < d.rings.size(); t++) {
        const float* v = &x[t * 48]; for (int i = 0; i < 32; i++) { ok = ok && v[i] >= -127 && v[i] <= 127 && std::fmod(std::fabs(v[i]), 2.f) == 1; d.rings[t].value[i] = ok ? int8_t(v[i]) : 1; }
        for (int i = 0; i < 16; i++) { ok = ok && v[32 + i] >= 0 && std::isfinite(v[32 + i]); d.rings[t].step[i] = v[32 + i]; }
    }
    if (!ok) throw std::runtime_error("damaged model file: ring.tables");
}

PackDir read_pack_dir(const File& f) {
    const Head h = read_head(f); if (is(h, kPart)) throw std::runtime_error("the conversion of this model was not finished: " + f.path());
    if (!is(h, kMagic)) throw std::runtime_error("not a modelkaizo model file: " + f.path());
    if (h.dir > f.size() || h.dir_bytes != f.size() - h.dir) throw std::runtime_error("incomplete model file (was copying interrupted?): " + f.path());
    std::string b(h.dir_bytes <= 1 << 28 ? h.dir_bytes : 0, 0); f.read_at(b.data(), b.size(), h.dir); if (h.pieces && checksum(b.data(), b.size()) != h.dir_sum) throw std::runtime_error("damaged model file: " + f.path());
    In r{b}; PackDir d;
    for (auto n = r.pod<uint64_t>(); n--;) { auto k = r.str(); auto& v = d.ints[k]; for (auto m = r.pod<uint64_t>(); m--;) v.push_back(r.pod<int64_t>()); }
    for (auto n = r.pod<uint64_t>(); n--;) { auto k = r.str(); d.reals[k] = r.pod<double>(); }
    for (auto* l : {&d.tokens, &d.merges}) for (auto n = r.pod<uint64_t>(); n--;) l->push_back(r.str());
    for (auto n = r.pod<uint64_t>(); n--;) d.token_types.push_back(r.pod<int64_t>());
    for (auto n = r.pod<uint64_t>(); n--;) { auto k = r.str(); d.mats[k] = r.pod<PackMat>(); }
    for (auto n = r.pod<uint64_t>(); n--;) { auto k = r.str(); d.vecs[k] = r.pod<PackVec>(); }
    for (auto n = r.pod<uint64_t>(); n--;) d.experts.push_back(r.pod<PackExperts>());
    d.expert_bytes = r.pod<uint64_t>(); d.embed = r.pod<PackRows>(); d.ngram = r.pod<PackRows>(); d.ngram_file = r.str();
    if (r.p == b.size()) { d.texts["architecture"] = "qwen4exp"; check_places(d, h.dir); read_rings(d, f); return d; }  // the first version knew only one kind of model
    for (auto n = r.pod<uint64_t>(); n--;) { auto k = r.str(); d.texts[k] = r.str(); }
    for (auto n = r.pod<uint64_t>(); n--;) d.token_scores.push_back(r.pod<float>());
    check_places(d, h.dir); read_rings(d, f); return d;
}

// Kinds of models the engine can run; the check comes first because packing takes a while.
void check_supported(const std::string& arch) {
    const auto& k = known_architectures(); if (std::find(k.begin(), k.end(), arch) != k.end()) return;
    std::string all; for (auto& x : k) all += (all.empty() ? "" : ", ") + x;
    throw std::runtime_error("unsupported architecture: " + arch + " (supported: " + all + ")");
}

// Writing must not cost anybody a file: only a model file, finished or not, is replaced, and never one that is read.
static void check_target(const std::vector<std::string>& paths, const std::string& out_path) {
    namespace fs = std::filesystem; const auto to = fs_path(out_path); if (!fs::exists(to)) return;
    for (auto& p : paths) if (fs::exists(fs_path(p)) && fs::equivalent(to, fs_path(p))) throw std::runtime_error(out_path + " is one of the files to convert, so it is not overwritten: name the new file first");
    Head h{}; if (fs::is_regular_file(to)) { File f; f.open(out_path); h = read_head(f); }
    if (!is(h, kMagic) && !is(h, kPart)) throw std::runtime_error(out_path + " exists and is not a model file of modelkaizo, so it is not overwritten: choose another name or delete it");
}

static std::string gb(uint64_t n) { char s[32]; std::snprintf(s, sizeof s, "%.2f GB", n / 1e9); return s; }

static PackDir pack(const Gguf& g, const std::filesystem::path& to, const std::filesystem::path& part, int threads, const std::function<void(double)>& progress);  // without a name nothing is read or written

PackDir plan_pack(const Gguf& g) { return pack(g, {}, {}, 1, {}); }
void write_pack(const std::vector<std::string>& named, const std::string& out_path, int threads, const std::function<void(double)>& progress) {
    namespace fs = std::filesystem; auto to = fs_path(out_path); if (fs::is_symlink(to) && fs::exists(to)) to = fs::canonical(to);  // the file is replaced, not the link
    const auto part = fs_path(utf8(to) + ".part"); const auto paths = gguf_parts(named); check_target(paths, out_path); check_target(paths, utf8(part));
    const Gguf g(paths); pack(g, to, part, threads, progress);
}

PackDir pack(const Gguf& g, const std::filesystem::path& to, const std::filesystem::path& part, int threads, const std::function<void(double)>& progress) {
    namespace fs = std::filesystem; const std::string out_path = utf8(to);
    if (g.has("split.count") && g.meta("split.count").i > (int64_t)g.files.size()) throw std::runtime_error("the model consists of " + std::to_string(g.meta("split.count").i) + " files, but " + std::to_string(g.files.size()) + " of them were named: name the others too");
    if (g.has("split.tensors.count") && g.meta("split.tensors.count").i != (int64_t)g.tensors.size() - g.extra) throw std::runtime_error("these files do not belong together: they hold " + std::to_string(g.tensors.size()) + " of the model's " + std::to_string(g.meta("split.tensors.count").i) + " tensors");
    PackDir d; ThreadPool pool(threads);
    const std::string arch = g.meta("general.architecture").s; if (!to.empty()) check_supported(arch); d.texts["architecture"] = arch;
    for (auto& [k, v] : g.kv) if (k.rfind(arch + ".", 0) == 0) {
        std::string s = k.substr(arch.size() + 1);
        if (!v.ai.empty()) d.ints[s] = v.ai; else if (!v.s.empty()) d.texts[s] = v.s; else if (!v.af.empty()) for (size_t i = 0; i < v.af.size(); i++) d.reals[s + "." + std::to_string(i)] = v.af[i]; else if (v.af.empty() && v.as.empty()) { d.ints[s] = {v.i}; d.reals[s] = v.f; }
    }
    d.tokens = g.meta("tokenizer.ggml.tokens").as; if (g.has("tokenizer.ggml.token_type")) d.token_types = g.meta("tokenizer.ggml.token_type").ai;
    if (g.has("tokenizer.ggml.merges")) d.merges = g.meta("tokenizer.ggml.merges").as;
    if (g.has("tokenizer.ggml.scores")) for (double x : g.meta("tokenizer.ggml.scores").af) d.token_scores.push_back((float)x);
    for (auto& [k, name] : std::map<std::string, std::string>{{"tokenizer.ggml.model", "tokenizer"}, {"tokenizer.ggml.pre", "splitting"}, {"tokenizer.chat_template", "chat_template"}, {"general.name", "name"}}) if (g.has(k)) d.texts[name] = g.meta(k).s;
    for (const char* k : {"eos_token_id", "eot_token_id", "bos_token_id", "add_bos_token", "add_space_prefix"}) if (g.has("tokenizer.ggml." + std::string(k))) d.ints[k] = {g.meta("tokenizer.ggml." + std::string(k)).i};
    d.ints["eos"] = {d.i("eos_token_id", -1)};
    const int layers = int(d.count("block_count") - std::clamp<int64_t>(d.i("nextn_predict_layers", 0), 0, 1 << 24)); if (layers < 1 || d.i("block_count") > 4096) throw std::runtime_error("unsupported number of layers");
    d.ints["layers"] = {layers}; if (!to.empty()) check_settings(d);

    File out; uint64_t pos = kPage; bool write = false;  // the first time everything only gets its place
    std::map<std::string, FmtChoice> chosen;
    auto is_expert = [](const GTensor& t) { const size_t p = t.name.find("_exps."); return p != std::string::npos && t.name.compare(p + 6, std::string::npos, "weight") == 0; };  // stored as densely as they come
    auto format_of = [&](const GTensor& t) {  // float matrices become bfloat16 only where that loses nothing
        auto it = chosen.find(t.name); if (it != chosen.end()) return it->second;
        auto c = choose_format(t.type, is_expert(t));
        if (c.fmt == Fmt::BF && t.type != G_BF16) { if (to.empty()) c.fmt = Fmt::FF; else { auto v = g.read_f32(t); for (float x : v) { uint32_t u; std::memcpy(&u, &x, 4); if (u & 0xFFFF) { c.fmt = Fmt::FF; break; } } } }
        return chosen[t.name] = c;
    };
    auto inputs = [](const GTensor& t, Fmt f) { return f == Fmt::BF || f == Fmt::FF ? (int)t.ne[0] : (int)align_up(t.ne[0], kSuper); };
    auto pack_mat = [&](const GTensor& t, uint64_t first_row, int rows, uint8_t* dst) {
        auto c = format_of(t); const int nc = inputs(t, c.fmt); const size_t st = group_layout(c.fmt, nc).stride, have = t.row_bytes(), rb = std::max<size_t>(have, have * nc / t.ne[0]);
        std::vector<uint8_t> raw(rb * rows); g.files[t.file]->read_at(raw.data(), have * rows, t.offset + first_row * have);
        if (rb != have) for (int r = rows - 1; r >= 0; r--) { std::memmove(&raw[r * rb], &raw[r * have], have); std::memset(&raw[r * rb + have], 0, rb - have); }
        if (c.fmt == Fmt::FF) { std::vector<float> f(nc); for (int r = 0; r < rows; r++) { dequant_row(t.type, &raw[r * rb], f.data(), nc); for (int i = 0; i < nc; i++) std::memcpy(dst + r / kRows * st + (size_t(i) * kRows + r % kRows) * 4, &f[i], 4); } return; }
        for (int r = 0; r < rows; r += kRows) pack_group(t.type, raw.data() + r * rb, rb, std::min(kRows, rows - r), nc, dst + r / kRows * st, is_expert(t));
    };
    auto desc = [&](const GTensor& t, int rows) {
        if (std::max(t.ne[0], t.rows()) > 1 << 28) throw std::runtime_error("unexpected shape of " + t.name);
        auto c = format_of(t); PackMat m{}; m.fmt = c.fmt; m.lut = (uint16_t)c.lut; m.nc = inputs(t, c.fmt); m.pad = uint16_t(m.nc - (int)t.ne[0]); m.rows = rows; m.nr = (int)align_up(rows, kRows);
        m.bytes = qmat_bytes(c.fmt, rows, m.nc); return m;
    };

    const bool ahead = arch == "qwen4exp" || arch == "glm5-next";  // these make use of the extra look-ahead layers at the end
    auto extra = [&](const std::string& n) { return !ahead && n.rfind("blk.", 0) == 0 && std::atoi(n.c_str() + 4) >= layers; };
    auto ends = [](const std::string& n, const std::string& with) { return n.size() >= with.size() && n.compare(n.size() - with.size(), std::string::npos, with) == 0; };
    auto is_bias = [](const std::string& n) { return n.find("_exps.") != std::string::npos; };  // of experts: one row for each
    auto each = [&](int n, int grain, auto&& f) {  // on all threads; what one of them throws comes out here
        std::exception_ptr bad; std::atomic<bool> failed{false}; std::mutex m;
        pool.dynamic(n, grain, [&](int a, int e) { if (failed) return; try { f(a, e); } catch (...) { std::lock_guard<std::mutex> l(m); if (!failed) bad = std::current_exception(); failed = true; } });
        if (bad) std::rethrow_exception(bad);
    };
    uint64_t size = 0; size_t piece = 0; std::vector<Sum> sums;
    auto put = [&](size_t i, const void* p, uint64_t n, uint64_t off) { out.write_at(p, n, off); sums[i] = {off, n, checksum(p, n)}; };
    auto pieces = [&](size_t n, auto&& f) {  // the next n of them, which end at pos: f(number of the first)
        const size_t i = piece; piece += n; if (!write) return;
        f(i); if (progress) progress(std::min(1.0, double(pos) / size));
    };
    auto add_mat = [&](const std::string& name, const GTensor& t) {
        PackMat m = desc(t, (int)t.rows()); m.off = pos; d.mats[name] = m; pos += m.bytes;
        pieces(1, [&](size_t i) {
            Buffer b(m.bytes); const size_t st = group_layout(m.fmt, m.nc).stride;
            each(m.nr / kRows, 64, [&](int a, int e) { pack_mat(t, uint64_t(a) * kRows, std::min(e * kRows, m.rows) - a * kRows, b.p + st * a); });
            put(i, b.p, m.bytes, m.off);
        });
    };
    auto place = [&] {
        for (auto& [name, t] : g.tensors) {
            if (is_expert(t) || extra(name)) continue;
            const bool by_layer = name == "per_layer_token_embd.weight";
            if (by_layer && ahead) {  // too large to be copied
                d.ngram = {t.type, (int)t.ne[0], t.rows(), t.offset, t.row_bytes()};
                d.ngram_file = utf8(fs_path(g.files[t.file]->path()).filename()); continue;
            }
            pos = align_up(pos, kPage);
            if (by_layer || name == "token_embd.weight") {
                (by_layer ? d.ngram : d.embed) = PackRows{t.type, (int)t.ne[0], t.rows(), pos, t.row_bytes()};
                const uint64_t from = pos; constexpr uint64_t kOne = 64 << 20; pos += t.bytes();
                pieces((t.bytes() + kOne - 1) / kOne, [&](size_t i) { std::vector<uint8_t> b(kOne); for (uint64_t o = 0; o < t.bytes(); o += kOne) { const size_t n = std::min(kOne, t.bytes() - o); g.files[t.file]->read_at(b.data(), n, t.offset + o); put(i++, b.data(), n, from + o); } });
                continue;
            }
            const bool small = t.ne.size() == 1 || is_bias(name) || name.find("conv1d") != std::string::npos || ends(name, "conv.weight") || ends(name, "_clip.weight") || ends(name, "_rel_bias.weight") || ends(name, "_query.weight") || ends(name, "ssm_norm.weight") || ends(name, ".ssm_a") || ends(name, ".ssm_d") || name.find("compressor_ape") != std::string::npos;
            if (small) { const uint64_t n = t.ne[0] * t.rows(), from = pos; d.vecs[name] = {from, n}; pos += n * 4; pieces(1, [&](size_t i) { put(i, g.read_f32(t).data(), n * 4, from); }); continue; }
            add_mat(name, t);
        }
        if (!g.find("output.weight")) { pos = align_up(pos, kPage); add_mat("output.weight", g.get("token_embd.weight")); }  // one table for both ends
        if (write && !progress) std::printf("resident matrices written: %.2f GB\n", pos / 1e9);

        const auto& parts = kExpertParts; const int ne = d.i("expert_count", 0) ? d.count("expert_count") : 0, all = !ne ? 0 : ahead ? (int)d.i("block_count") : layers; d.experts.resize(all);  // the look-ahead layer comes last
        for (int l = 0; l < all; l++) {
            const std::string b = "blk." + std::to_string(l) + "."; const GTensor* both = g.find(b + "ffn_gate_up_exps.weight");  // some files keep the first two in one table, the gate's rows first
            if (!both && !g.find(b + parts[2] + ".weight")) continue;  // a layer without experts
            const GTensor* t[3]; int rows[3]; uint64_t sz = 0; auto& E = d.experts[l];
            for (int p = 0; p < 3; p++) {
                const bool none = !p && !both && !g.find(b + parts[0] + ".weight");  // experts without a gate: a table without rows
                t[p] = both && p < 2 ? both : &g.get(b + parts[none ? 1 : p] + ".weight"); if (t[p]->ne.size() != 3 || t[p]->ne[2] != (uint64_t)ne || (t[p] == both && t[p]->ne[1] % 2)) throw std::runtime_error("unexpected shape of " + t[p]->name);
                rows[p] = none ? 0 : (int)t[p]->ne[1] / (t[p] == both ? 2 : 1);
                E.part[p] = desc(*t[p], rows[p]); E.part[p].off = sz; sz += align_up(E.part[p].bytes, 64);
            }
            sz = align_up(sz, kPage);
            d.expert_bytes = std::max(d.expert_bytes, sz); pos = align_up(pos, kPage); E.off = pos; pos += sz * ne;
            pieces(ne, [&](size_t i) {
                each(ne, 4, [&](int a, int e) {
                    Buffer b(sz);
                    for (int x = a; x < e; x++) {
                        for (int p = 0; p < 3; p++) pack_mat(*t[p], uint64_t(x) * t[p]->ne[1] + (both && p == 1 ? rows[0] : 0), rows[p], b.p + E.part[p].off);
                        put(i + x, b.p, sz, E.off + uint64_t(x) * sz);
                    }
                });
            });
            if (write && !progress) { std::printf("\rexperts: layer %d/%d  %.2f GB", l + 1, all, pos / 1e9); std::fflush(stdout); }
        }
    };
    place(); if (to.empty()) return d;
    sums.resize(piece); const uint64_t start = kPage + align_up(piece * sizeof(Sum), kPage); size = start - kPage + align_up(pos, kPage) + pack_dir_bytes(d).size();
    if (fs::exists(part)) fs::remove(part);  // from a run that was stopped
    std::error_code no; const uint64_t free = fs::space(to.has_parent_path() ? to.parent_path() : ".", no).available, need = size + size / 1000 + (1 << 20);  // a little for the drive's own books
    if (!no && free < need) throw std::runtime_error("not enough space for " + out_path + ": it needs " + gb(need) + " and " + gb(free) + " are free, so " + gb(need - free) + " are missing" + (fs::exists(to) ? " (the old one stays until the new one is complete)" : ""));

    try {
        out.create(utf8(part)); out.write_at(kPart, 8, 0); pos = start; piece = 0; write = true; place();
        const std::string dir = pack_dir_bytes(d); Head h{}; std::memcpy(h.magic, kMagic, 8); h.dir = align_up(pos, kPage); h.dir_bytes = dir.size(); h.dir_sum = checksum(dir.data(), dir.size()); h.pieces = piece;
        out.write_at(dir.data(), dir.size(), h.dir); out.write_at(sums.data(), piece * sizeof(Sum), kPage); out.sync();
        out.write_at(&h, sizeof h, 0); out.sync(); out.close();  // the header goes last, so an interrupted run is never mistaken for a model
    } catch (...) { out.close(); fs::remove(part, no); throw; }
    fs::rename(part, to, no); if (no) throw std::runtime_error("the model is complete, but " + utf8(part) + " cannot get the name " + out_path + ": " + no.message() + ". Is the old one in use? Stop what uses it and rename the file yourself");
    if (progress) progress(1); else std::printf("\n%s: %.2f GB, one expert = %.2f MB\n", out_path.c_str(), size / 1e9, d.expert_bytes / 1e6);
    return d;
}

static std::vector<Sum> read_sums(const File& f, const Head& h) {
    if (h.pieces > std::min<uint64_t>(1 << 22, h.dir / sizeof(Sum))) throw std::runtime_error("damaged model file: " + f.path());
    std::vector<Sum> s(h.pieces); f.read_at(s.data(), s.size() * sizeof(Sum), kPage); return s;
}
uint64_t digest(const void* p, uint64_t n) { return checksum(p, n); }
uint64_t pack_mark(const File& f) {
    const Head h = read_head(f); if (h.pieces) { const auto s = read_sums(f, h); return checksum(s.data(), s.size() * sizeof(Sum)) ^ h.dir_sum; }
    std::vector<uint8_t> b(h.dir_bytes + 256 * kPage); f.read_at(b.data(), h.dir_bytes, h.dir);  // without checksums the directory and a look at 256 places have to do
    for (uint64_t i = 0; i < 256; i++) f.read_at(&b[h.dir_bytes + i * kPage], kPage, f.size() / kPage * i / 256 * kPage);
    return checksum(b.data(), b.size());
}
bool verify_pack(const std::string& path) {
    File f; f.open(path); const PackDir d = read_pack_dir(f); const Head h = read_head(f); uint64_t bad = 0;
    if (!d.ngram_file.empty()) { File t; t.open(utf8(fs_path(path).parent_path() / fs_path(d.ngram_file))); if (t.size() < d.ngram.off + d.ngram.rows * d.ngram.row_bytes) throw std::runtime_error(t.path() + " is not complete"); }
    if (!h.pieces) return false;
    constexpr uint64_t kOne = 64 << 20; std::vector<uint8_t> b(kOne); uint64_t last = 0;
    for (auto& s : read_sums(f, h)) {
        if (s.off < last || s.off > h.dir || s.bytes > h.dir - s.off) throw std::runtime_error("damaged model file: " + path);
        Check c; for (uint64_t o = 0; o < s.bytes; o += kOne) { const uint64_t n = std::min(kOne, s.bytes - o); f.read_at(b.data(), n, s.off + o); c.add(b.data(), n); }
        last = s.off + s.bytes; if (c.sum() != s.sum) bad += s.bytes;
    }
    if (bad) throw std::runtime_error("damaged model file: " + gb(bad) + " of " + path + " are not as they were written: copy it or convert it again");
    return true;
}

}  // namespace mk
