#include "pack.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <exception>
#include <filesystem>
#include <mutex>
#include <stdexcept>

#include "threadpool.h"

namespace mk {
namespace {
constexpr const char *kMagic = kPackMagic, *kPart = kPartMagic;
using Head = PackHead; using Sum = PackPiece; using Check = Digest;
uint64_t checksum(const void* p, uint64_t n) { Check c; c.add(p, n); return c.sum(); }
Head read_head(const File& f) { return read_pack_head(f); }
bool is(const Head& h, const char* magic) { return !std::memcmp(h.magic, magic, 8); }
bool is_model(const Head& h) { return is(h, kMagic) || is(h, kMixedMagic); }

struct Out {
    std::string b;
    template <class T> void pod(const T& v) { b.append(reinterpret_cast<const char*>(&v), sizeof v); }
    void str(const std::string& s) { pod<uint64_t>(s.size()); b += s; }
    void mat(const PackMat& m) { char x[sizeof m] = {}; constexpr size_t end = offsetof(PackMat, rows) + sizeof m.rows; std::memcpy(x, &m, end); std::memcpy(x + offsetof(PackMat, off), &m.off, 16); b.append(x, sizeof x); }  // the gap between them is zero, whatever a copy has there
    void experts(const PackExperts& e) { pod(e.off); for (auto& m : e.part) mat(m); }
};
static_assert(sizeof(PackMat) == 40 && offsetof(PackMat, bytes) == offsetof(PackMat, off) + 8 && sizeof(PackExperts) == 128);
struct In {
    const std::string& b; size_t p = 0;
    void need(uint64_t n) { if (n > b.size() - p) throw std::runtime_error("damaged model file"); }
    template <class T> T pod() { need(sizeof(T)); T v; std::memcpy(&v, b.data() + p, sizeof v); p += sizeof v; return v; }
    std::string str() { auto n = pod<uint64_t>(); need(n); std::string s = b.substr(p, n); p += n; return s; }
};
}  // namespace

PackHead read_pack_head(const File& f) { PackHead h{}; f.read_at(&h, std::min<uint64_t>(sizeof h, f.size()), 0); return h; }
std::string pack_dir_bytes(const PackDir& d) {
    Out o;
    o.pod<uint64_t>(d.ints.size()); for (auto& [k, v] : d.ints) { o.str(k); o.pod<uint64_t>(v.size()); for (auto x : v) o.pod(x); }
    o.pod<uint64_t>(d.reals.size()); for (auto& [k, v] : d.reals) { o.str(k); o.pod(v); }
    for (auto* l : {&d.tokens, &d.merges}) { o.pod<uint64_t>(l->size()); for (auto& s : *l) o.str(s); }
    o.pod<uint64_t>(d.token_types.size()); for (auto x : d.token_types) o.pod(x);
    o.pod<uint64_t>(d.mats.size()); for (auto& [k, v] : d.mats) { o.str(k); o.mat(v); }
    o.pod<uint64_t>(d.vecs.size()); for (auto& [k, v] : d.vecs) { o.str(k); o.pod(v); }
    o.pod<uint64_t>(d.experts.size()); for (auto& e : d.experts) o.experts(e);
    o.pod(d.expert_bytes); o.pod(d.embed); o.pod(d.ngram); o.str(d.ngram_file);
    o.pod<uint64_t>(d.texts.size()); for (auto& [k, v] : d.texts) { o.str(k); o.str(v); }
    o.pod<uint64_t>(d.token_scores.size()); for (float x : d.token_scores) o.pod(x);
    if (!d.mixed.empty()) { o.pod<uint64_t>(d.mixed.size()); for (auto& [l, m] : d.mixed) { o.pod<uint64_t>(l); o.pod<uint64_t>(m.ways.size()); for (size_t w = 1; w < m.ways.size(); w++) o.experts(m.ways[w]); o.str({m.of.begin(), m.of.end()}); } }  // the first way is in d.experts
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

static bool alike(const PackExperts& a, const PackExperts& b) {
    for (int p = 0; p < 3; p++) { const PackMat &x = a.part[p], &y = b.part[p]; if (x.fmt != y.fmt || x.lut != y.lut || x.pad != y.pad || x.nr != y.nr || x.nc != y.nc || x.rows != y.rows || x.off != y.off || x.bytes != y.bytes) return false; }
    return true;
}
void PackDir::set_experts(int l, const std::vector<PackExperts>& each) {
    PackMixed m; for (PackExperts e : each) {
        uint64_t at = e.off = 0; for (auto& p : e.part) { p.off = at; at += align_up(p.bytes, 64); }
        size_t w = 0; while (w < m.ways.size() && !alike(m.ways[w], e)) w++;
        if (w == m.ways.size()) m.ways.push_back(e);
        if (w > 255) throw std::runtime_error("too many kinds of experts in layer " + std::to_string(l));
        m.of.push_back(uint8_t(w));
    }
    const uint64_t off = experts[l].off; experts[l] = m.ways.at(0); experts[l].off = off; if (m.ways.size() > 1) { mixed[l] = std::move(m); place_mixed(l); } else mixed.erase(l);
}
void PackDir::place_mixed(int l) { auto& m = mixed.at(l); m.at.assign(1, 0); for (size_t x = 0; x < m.of.size(); x++) m.at.push_back(m.at.back() + expert_size(l, (int)x)); }

// Everything that is read later on must lie inside the file and have the size its shape says.
static void check_places(const PackDir& d, uint64_t end) {
    auto fits = [&](uint64_t off, uint64_t bytes) { return off <= end && bytes <= end - off; };
    const auto rings = d.vecs.find("ring.tables"); const uint64_t tables = rings == d.vecs.end() || rings->second.n % 48 ? 0 : rings->second.n / 48;
    auto sound = [&](const PackMat& m) {
        const bool floats = m.fmt == Fmt::BF || m.fmt == Fmt::FF; constexpr int kMost = 1 << 28;
        return int(m.fmt) < kFmts && !only_read(m.fmt) && m.lut < (ring_layout(m.fmt) ? tables : LUTS) && m.nc > m.pad && m.nc <= kMost && (floats || m.nc % kSuper == 0) && m.rows > 0 && m.rows <= kMost && m.nr == (int)align_up(m.rows, kRows) && m.bytes == qmat_bytes(m.fmt, m.rows, m.nc);
    };
    auto table = [&](const PackRows& t) { const auto k = gtype_info(t.type); return t.dim > 0 && t.dim % k.block == 0 && t.row_bytes == uint64_t(t.dim / k.block) * k.bytes && t.rows > 0 && t.rows <= ~uint64_t(0) / t.row_bytes; };
    bool ok = d.i("layers") > 0 && d.i("layers") <= 4096 && table(d.embed) && fits(d.embed.off, d.embed.rows * d.embed.row_bytes) && (d.ngram_file.empty() && !d.ngram.dim ? true : table(d.ngram) && (!d.ngram_file.empty() || fits(d.ngram.off, d.ngram.rows * d.ngram.row_bytes)));
    for (auto& [n, m] : d.mats) ok = ok && sound(m) && fits(m.off, m.bytes);
    for (auto& [n, v] : d.vecs) ok = ok && v.n <= end / 4 && fits(v.off, v.n * 4);
    const int64_t each = d.experts.empty() ? 0 : d.i("expert_count"); ok = ok && each >= 0 && each <= 1 << 16;
    for (size_t l = 0; l < d.experts.size() && ok; l++) if (const auto& E = d.experts[l]; E.part[0].nc) {
        auto whole = [&](const PackExperts& e) {
            uint64_t at = 0; for (int p = 0; p < 3 && ok; p++) { const PackMat &m = e.part[p], &o = E.part[p]; ok = (sound(m) || (at == 0 && !m.rows && !m.nr && !m.bytes && !p)) && m.off == at && m.rows == o.rows && (!m.rows || m.nc - m.pad == o.nc - o.pad); at += align_up(m.bytes, 64); }
            ok = ok && at <= end;
        };
        whole(E); if (const auto m = d.mixed.find((int)l); m != d.mixed.end()) for (auto& w : m->second.ways) whole(w);
        ok = ok && fits(E.off, d.layer_bytes((int)l));
    }
    for (auto& m : d.mixed) ok = ok && d.experts[m.first].part[0].nc;
    if (!ok) throw std::runtime_error("damaged model file");
}

static void read_mixed(PackDir& d, In& r) {
    const auto wrong = [] { return std::runtime_error("damaged model file: the kinds of its experts"); }; const int64_t each = d.i("expert_count"); int64_t last = -1; auto n = r.pod<uint64_t>(); if (!n) throw wrong();
    for (; n--;) {
        const auto l = r.pod<uint64_t>(), ways = r.pod<uint64_t>(); if (l >= d.experts.size() || int64_t(l) <= last || ways < 2 || ways > 256) throw wrong();
        last = int64_t(l); auto& m = d.mixed[int(l)]; m.ways = {d.experts[l]}; m.ways[0].off = 0; while (m.ways.size() < ways) { m.ways.push_back(r.pod<PackExperts>()); if (m.ways.back().off) throw wrong(); }
        const std::string of = r.str(); m.of.assign(of.begin(), of.end()); size_t seen = 0; for (auto w : m.of) { if (w > seen || w >= ways) throw wrong(); seen += w == seen; }  // in the order of the first of each
        for (size_t a = 0; a < ways; a++) for (size_t b = 0; b < a; b++) if (alike(m.ways[a], m.ways[b])) throw wrong();
        if (seen != ways || int64_t(m.of.size()) != each) throw wrong();
        d.place_mixed(int(l));
    }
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
    if (!is_model(h)) throw std::runtime_error((!std::memcmp(h.magic, "MKPACK", 6) ? "this model file needs a newer version of modelkaizo: " : "not a modelkaizo model file: ") + f.path());
    const bool mixed = is(h, kMixedMagic); if (mixed && !h.pieces) throw std::runtime_error("damaged model file: " + f.path());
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
    if (r.p == b.size() && !mixed) { d.texts["architecture"] = "qwen4exp"; check_places(d, h.dir); read_rings(d, f); return d; }  // the first version knew only one kind of model
    for (auto n = r.pod<uint64_t>(); n--;) { auto k = r.str(); d.texts[k] = r.str(); }
    for (auto n = r.pod<uint64_t>(); n--;) d.token_scores.push_back(r.pod<float>());
    if (mixed) read_mixed(d, r);
    if (r.p != b.size()) throw std::runtime_error("damaged model file: " + f.path());
    check_places(d, h.dir); read_rings(d, f); return d;
}

// Kinds of models the engine can run; the check comes first because packing takes a while.
void check_supported(const std::string& arch) {
    const auto& k = known_architectures(); if (std::find(k.begin(), k.end(), arch) != k.end()) return;
    std::string all; for (auto& x : k) all += (all.empty() ? "" : ", ") + x;
    throw std::runtime_error("unsupported architecture: " + arch + " (supported: " + all + ")");
}

// Writing must not cost anybody a file: only a model file, finished or not, is replaced, and never one that is read.
void check_pack_target(const std::vector<std::string>& paths, const std::string& out_path) {
    namespace fs = std::filesystem; const auto to = fs_path(out_path); if (!fs::exists(to)) return;
    for (auto& p : paths) if (fs::exists(fs_path(p)) && fs::equivalent(to, fs_path(p))) throw std::runtime_error(out_path + " is one of the files to convert, so it is not overwritten: name the new file first");
    Head h{}; if (fs::is_regular_file(to)) { File f; f.open(out_path); h = read_head(f); }
    if (!is_model(h) && !is(h, kPart)) throw std::runtime_error(out_path + " exists and is not a model file of modelkaizo, so it is not overwritten: choose another name or delete it");
}

static std::string gb(uint64_t n) { char s[32]; std::snprintf(s, sizeof s, "%.2f GB", n / 1e9); return s; }

uint64_t PackLayout::add(uint64_t bytes, uint64_t each) {
    const uint64_t at = end = align_up(end, kPage); for (uint64_t o = 0; o < bytes; o += each) pieces.push_back({at + o, std::min(each, bytes - o), 0});
    end += bytes; return at;
}
void PackLayout::mat(const std::string& name, PackMat m) { m.off = add(m.bytes, m.bytes); dir.mats[name] = m; }
void PackLayout::vec(const std::string& name, uint64_t n) { dir.vecs[name] = {add(n * 4, n * 4), n}; }
void PackLayout::table(PackRows& to, uint32_t type, int width, uint64_t rows) { const auto k = gtype_info(type); const std::vector<uint8_t> none(k.bytes); std::vector<float> f(k.block); dequant_row(type, none.data(), f.data(), k.block);  // an error now, not once its rows are needed
    to = {type, width, rows, 0, uint64_t(width) / k.block * k.bytes}; to.off = add(rows * to.row_bytes, 64 << 20); }
void PackLayout::experts(int layer, const std::vector<PackExperts>& each) {
    if (dir.experts.size() <= (size_t)layer) dir.experts.resize(layer + 1);
    dir.set_experts(layer, each); dir.experts[layer].off = add(0, 0); for (size_t x = 0; x < each.size(); x++) { const uint64_t size = dir.expert_size(layer, (int)x); add(size, size); dir.expert_bytes = std::max(dir.expert_bytes, size); }
}
uint64_t PackLayout::settle() {
    const uint64_t more = align_up(pieces.size() * sizeof(Sum), kPage); auto move = [&](uint64_t& off) { if (off) off += more; };
    for (auto& x : dir.mats) move(x.second.off);
    for (auto& x : dir.vecs) move(x.second.off);
    for (auto& x : dir.experts) move(x.off);
    for (auto& x : pieces) move(x.off);
    move(dir.embed.off); if (dir.ngram_file.empty()) move(dir.ngram.off);
    end = align_up(end + more, kPage); return more;
}
uint64_t PackLayout::size() const { return end + pack_dir_bytes(dir).size(); }

bool exact16(uint32_t type, const uint8_t* p, uint64_t bytes) {
    if (type == G_BF16) return true;
    const uint64_t each = gtype_info(type).bytes; float x[1024];
    for (uint64_t i = 0, n = bytes / each; i < n; i += 1024) { const int k = (int)std::min<uint64_t>(1024, n - i); dequant_row(type, p + i * each, x, k); for (int j = 0; j < k; j++) { uint32_t u; std::memcpy(&u, &x[j], 4); if (u & 0xFFFF) return false; } }
    return true;
}

static bool is_expert(const GTensor& t) { const size_t p = t.name.find("_exps."); return p != std::string::npos && t.name.compare(p + 6, std::string::npos, "weight") == 0; }  // stored as densely as they come

// Q8_0 as GGUF defines it: 32 numbers share a scale, with which the largest of them becomes 127.
static void eight_bits(const float* x, int n, uint8_t* to) {
    for (int b = 0; b < n; b += 32, to += 34) {
        float most = 0; for (int i = 0; i < 32; i++) most = std::max(most, std::fabs(x[b + i]));
        const float d = most / 127, by = d ? 1 / d : 0; const uint16_t h = float_to_half(d); std::memcpy(to, &h, 2);
        for (int i = 0; i < 32; i++) to[2 + i] = uint8_t(int8_t(std::round(x[b + i] * by)));
    }
}

void pack_rows(const PackTake& k, const uint8_t* raw, int rows, uint8_t* dst) {
    const GTensor& t = *k.t; const int nc = k.m.nc; const size_t st = group_layout(k.m.fmt, nc).stride, have = t.row_bytes(), rb = std::max<size_t>(have, have * nc / t.ne[0]); std::vector<uint8_t> wide;
    if (rb != have) { wide.resize(rb * rows); for (int r = 0; r < rows; r++) std::memcpy(&wide[r * rb], raw + r * have, have); raw = wide.data(); }
    if (k.m.fmt == Fmt::FF) { std::vector<float> f(nc); for (int r = 0; r < rows; r++) { dequant_row(t.type, raw + r * rb, f.data(), nc); for (int i = 0; i < nc; i++) std::memcpy(dst + r / kRows * st + (size_t(i) * kRows + r % kRows) * 4, &f[i], 4); } return; }
    if (k.m.fmt == Fmt::B8 && t.type == G_BF16) {
        const size_t to = size_t(nc) / 32 * 34; std::vector<uint8_t> q(to * rows); std::vector<float> f(nc); for (int r = 0; r < rows; r++) { dequant_row(t.type, raw + r * rb, f.data(), nc); eight_bits(f.data(), nc, &q[r * to]); }
        for (int r = 0; r < rows; r += kRows) pack_group(G_Q8_0, &q[r * to], to, std::min(kRows, rows - r), nc, dst + r / kRows * st);
        return;
    }
    Dense dense = Dense::NO; for (Dense x : {Dense::EXPERT, Dense::ALL}) if (choose_format(t.type, dense).fmt != k.m.fmt) dense = x;
    for (int r = 0; r < rows; r += kRows) pack_group(t.type, raw + r * rb, rb, std::min(kRows, rows - r), nc, dst + r / kRows * st, dense);
}

static PackPlan plan(const Gguf& g, const std::function<bool(const GTensor&)>& fits16, bool to_run, const OwnExperts& own = {}) {
    if (g.has("split.count") && g.meta("split.count").i > (int64_t)g.from.size()) throw std::runtime_error("the model consists of " + std::to_string(g.meta("split.count").i) + " files, but " + std::to_string(g.from.size()) + " of them were named: name the others too");
    if (g.has("split.tensors.count") && g.meta("split.tensors.count").i != (int64_t)g.tensors.size() - g.extra) throw std::runtime_error("these files do not belong together: they hold " + std::to_string(g.tensors.size()) + " of the model's " + std::to_string(g.meta("split.tensors.count").i) + " tensors");
    PackPlan plan; PackLayout& L = plan.layout; PackDir& d = L.dir;
    const std::string arch = g.meta("general.architecture").s; if (to_run) check_supported(arch); d.texts["architecture"] = arch;
    for (auto& [k, v] : g.kv) if (k.rfind(arch + ".", 0) == 0) {
        std::string s = k.substr(arch.size() + 1);
        if (!v.ai.empty()) d.ints[s] = v.ai; else if (!v.s.empty()) d.texts[s] = v.s; else if (!v.af.empty()) for (size_t i = 0; i < v.af.size(); i++) d.reals[s + "." + std::to_string(i)] = v.af[i]; else if (v.af.empty() && v.as.empty()) { d.ints[s] = {v.i}; d.reals[s] = v.f; }
    }
    for (const char* k : {"temp", "top_p", "top_k"}) if (const std::string n = std::string("general.sampling.") + k; g.has(n)) { const auto& v = g.meta(n); d.reals[std::string("sampling.") + k] = v.f; }
    d.tokens = g.meta("tokenizer.ggml.tokens").as; if (g.has("tokenizer.ggml.token_type")) d.token_types = g.meta("tokenizer.ggml.token_type").ai;
    if (g.has("tokenizer.ggml.merges")) d.merges = g.meta("tokenizer.ggml.merges").as;
    if (g.has("tokenizer.ggml.scores")) for (double x : g.meta("tokenizer.ggml.scores").af) d.token_scores.push_back((float)x);
    for (auto& [k, name] : std::map<std::string, std::string>{{"tokenizer.ggml.model", "tokenizer"}, {"tokenizer.ggml.pre", "splitting"}, {"tokenizer.chat_template", "chat_template"}, {"general.name", "name"}}) if (g.has(k)) d.texts[name] = g.meta(k).s;
    for (const char* k : {"eos_token_id", "eot_token_id", "bos_token_id", "add_bos_token", "add_space_prefix"}) if (g.has("tokenizer.ggml." + std::string(k))) d.ints[k] = {g.meta("tokenizer.ggml." + std::string(k)).i};
    d.ints["eos"] = {d.i("eos_token_id", -1)};
    const int layers = int(d.count("block_count") - std::clamp<int64_t>(d.i("nextn_predict_layers", 0), 0, 1 << 24)); if (layers < 1 || d.i("block_count") > 4096) throw std::runtime_error("unsupported number of layers");
    d.ints["layers"] = {layers}; if (to_run) check_settings(d);

    // Where the experts of all layers come with 8 bits, what comes with 16 is kept in 8, too: it is needed for every token, and in its place the RAM holds more experts.
    // On 3300 places of real text the difference was no larger than that of the last bit of a single weight.
    bool eight = arch == "qwen4exp" && d.i("expert_count", 0) > 0; for (int l = 0; eight && l < layers; l++) { const GTensor* t = g.find("blk." + std::to_string(l) + ".ffn_down_exps.weight"); eight = t && t->type == G_Q8_0; }
    // Who takes a file whose own layers are in 2 or 3 bits wants a large model in little memory: nothing in it grows for the sake of speed.
    const bool small = std::any_of(g.tensors.begin(), g.tensors.end(), [](auto& x) { const GTensor& t = x.second; return t.type == G_IQ2_XXS || (t.type == G_IQ3_XXS && !is_expert(t)); });
    auto desc = [&](const GTensor& t, int rows) {
        if (std::max(t.ne[0], t.rows()) > 1 << 28) throw std::runtime_error("unexpected shape of " + t.name);
        auto c = choose_format(t.type, is_expert(t) ? Dense::EXPERT : small ? Dense::ALL : Dense::NO); if (c.fmt == Fmt::BF && t.type != G_BF16 && !fits16(t)) c.fmt = Fmt::FF;  // float matrices become bfloat16 only where that loses nothing
        if (eight && t.type == G_BF16) c = {Fmt::B8, 0};
        PackMat m{}; m.fmt = c.fmt; m.lut = (uint16_t)c.lut; m.nc = c.fmt == Fmt::BF || c.fmt == Fmt::FF ? (int)t.ne[0] : (int)align_up(t.ne[0], kSuper); m.pad = uint16_t(m.nc - (int)t.ne[0]); m.rows = rows; m.nr = (int)align_up(rows, kRows);
        m.bytes = qmat_bytes(c.fmt, rows, m.nc); return m;
    };
    const bool ahead = arch == "qwen4exp" || arch == "glm5-next";  // these make use of the extra look-ahead layers at the end
    auto extra = [&](const std::string& n) { return !ahead && n.rfind("blk.", 0) == 0 && std::atoi(n.c_str() + 4) >= layers; };
    auto ends = [](const std::string& n, const std::string& with) { return n.size() >= with.size() && n.compare(n.size() - with.size(), std::string::npos, with) == 0; };
    auto is_bias = [](const std::string& n) { return n.find("_exps.") != std::string::npos; };  // of experts: one row for each
    auto add_mat = [&](const std::string& name, const GTensor& t) { L.mat(name, desc(t, (int)t.rows())); plan.takes.push_back({&t, 0, t.rows(), d.mats[name], d.mats[name].off}); };
    for (auto& [name, t] : g.tensors) {
        if (is_expert(t) || extra(name)) continue;
        const bool by_layer = name == "per_layer_token_embd.weight";
        if (by_layer && ahead) {  // too large to be copied
            d.ngram = {t.type, (int)t.ne[0], t.rows(), t.offset, t.row_bytes()};
            d.ngram_file = utf8(fs_path(g.from[t.file].path).filename()); continue;
        }
        if (by_layer || name == "token_embd.weight") { PackRows& to = by_layer ? d.ngram : d.embed; L.table(to, t.type, (int)t.ne[0], t.rows()); plan.takes.push_back({&t, 0, t.rows(), {}, to.off}); continue; }
        const bool small = t.ne.size() == 1 || is_bias(name) || name.find("conv1d") != std::string::npos || ends(name, "conv.weight") || ends(name, "_clip.weight") || ends(name, "_rel_bias.weight") || ends(name, "_query.weight") || ends(name, "ssm_norm.weight") || ends(name, ".ssm_a") || ends(name, ".ssm_d") || name.find("compressor_ape") != std::string::npos || (ahead && ends(name, "ffn_gate_inp_shexp.weight"));  // the last: in some files a table of one row
        if (small) { L.vec(name, t.ne[0] * t.rows()); plan.takes.push_back({&t, 0, t.rows(), {}, d.vecs[name].off, true}); continue; }
        add_mat(name, t);
    }
    if (!g.find("output.weight")) add_mat("output.weight", g.get("token_embd.weight"));  // one table for both ends

    const auto& parts = kExpertParts; const int ne = d.i("expert_count", 0) ? d.count("expert_count") : 0, all = !ne ? 0 : ahead ? (int)d.i("block_count") : layers; d.experts.resize(all);  // the look-ahead layer comes last
    for (int l = 0; l < all; l++) {
        const std::string b = "blk." + std::to_string(l) + "."; const GTensor* both = g.find(b + "ffn_gate_up_exps.weight");  // some files keep the first two in one table, the gate's rows first
        if (!both && !g.find(b + parts[2] + ".weight")) continue;  // a layer without experts
        const GTensor* t[3]; int rows[3]; bool ours[3]; const auto o = own.layers.find(l); std::vector<PackExperts> each = o == own.layers.end() ? std::vector<PackExperts>(ne) : o->second;
        for (int p = 0; p < 3; p++) {
            const bool none = !p && !both && !g.find(b + parts[0] + ".weight");  // experts without a gate: a table without rows
            t[p] = both && p < 2 ? both : &g.get(b + parts[none ? 1 : p] + ".weight"); if (t[p]->ne.size() != 3 || t[p]->ne[2] != (uint64_t)ne || (t[p] == both && t[p]->ne[1] % 2)) throw std::runtime_error("unexpected shape of " + t[p]->name);
            rows[p] = none ? 0 : (int)t[p]->ne[1] / (t[p] == both ? 2 : 1); ours[p] = each[0].part[p].nc; if (!ours[p]) { const PackMat m = desc(*t[p], rows[p]); for (auto& e : each) e.part[p] = m; }
        }
        L.experts(l, each);
        for (int x = 0; x < ne; x++) for (int p = 0; p < 3; p++) if (!ours[p]) plan.takes.push_back({t[p], uint64_t(x) * t[p]->ne[1] + (both && p == 1 ? rows[0] : 0), (uint64_t)rows[p], d.expert(l, x).part[p], d.expert_off(l, x) + d.expert(l, x).part[p].off, false, l});
    }
    if (!own.tables.empty()) L.vec("ring.tables", own.tables.size());
    return plan;
}
PackDir plan_pack(const Gguf& g) { return plan(g, [](const GTensor&) { return false; }, false).layout.dir; }
PackPlan plan_model(const Gguf& g, const std::function<bool(const GTensor&)>& fits16, const OwnExperts& own) {
    PackPlan p = plan(g, fits16, true, own); const uint64_t more = p.layout.settle(); for (auto& k : p.takes) k.off += more; return p;
}

// The end of the work: directory, checksums, and once all of that is on the disk the header, so an interrupted run is never mistaken for a model.
static void complete(File& out, const PackLayout& L, const std::filesystem::path& part, const std::filesystem::path& to) {
    const std::string dir = pack_dir_bytes(L.dir); struct { Head h; char zeros[kPage - sizeof(Head)]; } first{}; Head& h = first.h; std::memcpy(h.magic, pack_magic(L.dir), 8); h.dir = L.end; h.dir_bytes = dir.size(); h.dir_sum = checksum(dir.data(), dir.size()); h.pieces = L.pieces.size();
    out.write_at(dir.data(), dir.size(), h.dir); out.write_at(L.pieces.data(), h.pieces * sizeof(Sum), kPage); out.sync();
    out.write_at(&first, kPage, 0); out.sync(); out.close();
    // On Windows anyone who has it open for a moment, such as a virus scanner, holds this up: hours of loading are not given up for that.
    try { replace_file(utf8(part), utf8(to), 1500); } catch (const std::exception& e) { throw std::runtime_error("the model is complete, but " + utf8(part) + " cannot get the name " + utf8(to) + ": " + e.what() + ". Is the old one in use? Stop what uses it and rename the file yourself"); }
}
// The file itself where out_path is a link to it, which stays.
static std::filesystem::path target(const std::string& out_path) { namespace fs = std::filesystem; const auto to = fs_path(out_path); return fs::is_symlink(to) && fs::exists(to) ? fs::canonical(to) : to; }

void on_all(ThreadPool& pool, int n, int grain, const std::function<void(int, int)>& f) {
    std::exception_ptr bad; std::atomic<bool> failed{false}; std::mutex m;
    pool.dynamic(n, grain, [&](int a, int e) { if (failed) return; try { f(a, e); } catch (...) { std::lock_guard<std::mutex> l(m); if (!failed) bad = std::current_exception(); failed = true; } });
    if (bad) std::rethrow_exception(bad);
}
void write_pack(const std::vector<std::string>& named, const std::string& out_path, int threads, const std::function<void(double)>& progress) {
    namespace fs = std::filesystem; const auto to = target(out_path), part = fs_path(utf8(to) + ".part"); const auto paths = gguf_parts(named); check_pack_target(paths, out_path); check_pack_target(paths, utf8(part));
    const Gguf g(paths); ThreadPool pool(threads);
    PackPlan plan = plan_model(g, [&](const GTensor& t) { std::vector<uint8_t> b(t.bytes()); g.from[t.file].read(b.data(), b.size(), t.offset); return exact16(t.type, b.data(), b.size()); });
    PackLayout& L = plan.layout; const uint64_t size = L.size(); File out;
    if (fs::exists(part)) fs::remove(part);  // from a run that was stopped
    std::error_code no; const uint64_t free = fs::space(to.has_parent_path() ? to.parent_path() : ".", no).available, need = size + size / 1000 + (1 << 20);  // a little for the drive's own books
    if (!no && free < need) throw std::runtime_error("not enough space for " + utf8(to) + ": it needs " + gb(need) + " and " + gb(free) + " are free, so " + gb(need - free) + " are missing" + (fs::exists(to) ? " (the old one stays until the new one is complete)" : ""));

    size_t piece = 0; auto put = [&](size_t i, const void* p) { Sum& s = L.pieces[i]; out.write_at(p, s.bytes, s.off); s.sum = checksum(p, s.bytes); };
    auto read = [&](const PackTake& k, uint64_t row, uint64_t rows) { std::vector<uint8_t> b(rows * k.t->row_bytes()); g.from[k.t->file].read(b.data(), b.size(), k.t->offset + (k.first + row) * k.t->row_bytes()); return b; };
    try {
        out.create(utf8(part)); out.write_at(kPart, 8, 0); int last = -1;
        for (size_t i = 0; i <= plan.takes.size();) {
            if (!progress && last < 0 && (i == plan.takes.size() || plan.takes[i].layer >= 0)) std::printf("resident matrices written: %.2f GB\n", (L.pieces[piece - 1].off + L.pieces[piece - 1].bytes) / 1e9);
            if (i == plan.takes.size()) break;
            const PackTake& k = plan.takes[i]; const PackMat& m = k.m;
            if (k.layer >= 0) {  // all experts of a layer
                last = k.layer; const int ne = (int)L.dir.i("expert_count"); const uint64_t sz = L.pieces[piece].bytes;
                on_all(pool, ne, 4, [&](int a, int e) {
                    Buffer b(sz);
                    for (int x = a; x < e; x++) {
                        for (int p = 0; p < 3; p++) if (const PackTake& q = plan.takes[i + x * 3 + p]; q.rows) pack_rows(q, read(q, 0, q.rows).data(), (int)q.rows, b.p + q.m.off);
                        put(piece + x, b.p);
                    }
                });
                piece += ne; i += size_t(ne) * 3;
                if (!progress) { std::printf("\rexperts: layer %d/%d  %.2f GB", last + 1, (int)L.dir.experts.size(), (L.pieces[piece - 1].off + sz) / 1e9); std::fflush(stdout); }
            } else if (i++; m.nc) {
                Buffer b(m.bytes); const size_t st = group_layout(m.fmt, m.nc).stride;
                on_all(pool, m.nr / kRows, 64, [&](int a, int e) { const int n = std::min(e * kRows, m.rows) - a * kRows; pack_rows(k, read(k, uint64_t(a) * kRows, n).data(), n, b.p + st * a); }); put(piece++, b.p);
            } else if (k.floats) put(piece++, g.read_f32(*k.t).data());
            else for (uint64_t o = 0, all = k.t->bytes(); o < all;) { const uint64_t n = L.pieces[piece].bytes; std::vector<uint8_t> b(n); g.from[k.t->file].read(b.data(), n, k.t->offset + o); put(piece++, b.data()); o += n; }
            if (progress) progress(std::min(1.0, double(L.pieces[piece - 1].off) / size));
        }
        complete(out, L, part, to);
    } catch (...) { const bool whole = !out.is_open(); out.close(); if (!whole) fs::remove(part, no); throw; }
    if (progress) progress(1); else std::printf("\n%s: %.2f GB, one expert = %.2f MB\n", utf8(to).c_str(), size / 1e9, L.dir.expert_bytes / 1e6);
}

// How far such a run has come, twice in the first page: whenever the power fails, one of them is right.
struct Slot { uint64_t sum, turn, whose; uint32_t bytes; char note[1024 - 28]; uint64_t own() const { return checksum(&turn, sizeof(Slot) - 8); } };
static_assert(sizeof(Slot) == 1024);
static Slot last_slot(const File& f) {
    Slot best{}; if (f.size() < kPage || !is(read_head(f), kPart)) return best;
    for (int i = 1; i <= 2; i++) if (Slot s; f.read_at(&s, sizeof s, i * sizeof s), s.sum == s.own() && s.turn > best.turn) best = s;
    return best;
}
std::string PackWriter::kept(const std::string& out_path) { try { File f; f.open(out_path + ".part"); const Slot s = last_slot(f); return {s.note, s.bytes}; } catch (const std::exception&) { return ""; } }
PackWriter::PackWriter(const std::string& out_path, PackLayout layout, uint64_t source) : L(std::move(layout)), to_(utf8(target(out_path))) {
    const std::string part = to_ + ".part"; check_pack_target({}, out_path); check_pack_target({}, part); const std::string dir = pack_dir_bytes(L.dir); whose_ = checksum(dir.data(), dir.size()) ^ source;
    if (std::filesystem::exists(fs_path(part))) { out_.open_rw(part); if (const Slot s = last_slot(out_); s.turn && s.whose == whose_) { turn_ = s.turn; note_.assign(s.note, s.bytes); return; } }
    out_.create(part); const std::vector<uint8_t> none(kPage); out_.write_at(none.data(), kPage, 0); out_.write_at(kPart, 8, 0); keep("");
}
void PackWriter::write(const void* p, uint64_t n, uint64_t off) { out_.write_at(p, n, off); }
void PackWriter::keep(const std::string& note) {
    Slot s{}; if (note.size() > sizeof s.note) throw std::runtime_error("too long a note"); s.turn = ++turn_; s.whose = whose_; s.bytes = (uint32_t)note.size(); std::memcpy(s.note, note.data(), note.size()); s.sum = s.own();
    out_.sync(); out_.write_at(&s, sizeof s, (1 + turn_ % 2) * sizeof s); out_.sync(); note_ = note;
}
void PackWriter::finish(const std::function<void(double)>& progress) {
    constexpr uint64_t kOne = 16 << 20; std::vector<uint8_t> b(kOne); const uint64_t size = L.size(); if (const char zero = 0; out_.size() < L.end) out_.write_at(&zero, 1, L.end - 1);
    for (auto& s : L.pieces) { Check c; for (uint64_t o = 0; o < s.bytes; o += kOne) { const uint64_t n = std::min(kOne, s.bytes - o); out_.read_at(b.data(), n, s.off + o); c.add(b.data(), n); if (progress) progress(double(s.off + o) / size); } s.sum = c.sum(); }
    complete(out_, L, fs_path(to_ + ".part"), fs_path(to_)); if (progress) progress(1);
}

std::vector<PackPiece> read_pack_pieces(const File& f) {
    const Head h = read_head(f);
    if (h.pieces > std::min<uint64_t>(1 << 22, h.dir / sizeof(Sum))) throw std::runtime_error("damaged model file: " + f.path());
    std::vector<Sum> s(h.pieces); f.read_at(s.data(), s.size() * sizeof(Sum), kPage); return s;
}
uint64_t digest(const void* p, uint64_t n) { return checksum(p, n); }
uint64_t pack_mark(const File& f) {
    const Head h = read_head(f); if (h.pieces) { const auto s = read_pack_pieces(f); return checksum(s.data(), s.size() * sizeof(Sum)) ^ h.dir_sum; }
    std::vector<uint8_t> b(h.dir_bytes + 256 * kPage); f.read_at(b.data(), h.dir_bytes, h.dir);  // without checksums the directory and a look at 256 places have to do
    for (uint64_t i = 0; i < 256; i++) f.read_at(&b[h.dir_bytes + i * kPage], kPage, f.size() / kPage * i / 256 * kPage);
    return checksum(b.data(), b.size());
}
bool verify_pack(const std::string& path) {
    File f; f.open(path); const PackDir d = read_pack_dir(f); const Head h = read_head(f); uint64_t bad = 0;
    if (!d.ngram_file.empty()) { File t; t.open(utf8(fs_path(path).parent_path() / fs_path(d.ngram_file))); if (t.size() < d.ngram.off + d.ngram.rows * d.ngram.row_bytes) throw std::runtime_error(t.path() + " is not complete"); }
    if (!h.pieces) return false;
    constexpr uint64_t kOne = 64 << 20; std::vector<uint8_t> b(kOne); uint64_t last = 0;
    for (auto& s : read_pack_pieces(f)) {
        if (s.off < last || s.off > h.dir || s.bytes > h.dir - s.off) throw std::runtime_error("damaged model file: " + path);
        Check c; for (uint64_t o = 0; o < s.bytes; o += kOne) { const uint64_t n = std::min(kOne, s.bytes - o); f.read_at(b.data(), n, s.off + o); c.add(b.data(), n); }
        last = s.off + s.bytes; if (c.sum() != s.sum) bad += s.bytes;
    }
    if (bad) throw std::runtime_error("damaged model file: " + gb(bad) + " of " + path + " are not as they were written: copy it or convert it again");
    return true;
}

}  // namespace mk
