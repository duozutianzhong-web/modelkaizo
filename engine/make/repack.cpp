#include "repack.h"

#include <array>
#include <cmath>
#include <filesystem>
#include <map>
#include <set>
#include <sstream>

#include "groups.h"

namespace mk {
using namespace groups;
namespace {
constexpr uint64_t kOne = 64 << 20;  // as much is in RAM at once
using Key = std::pair<std::string, int>;  // name, expert or -1
struct Record { GroupHead h; std::string file; uint64_t at; };  // at: of the groups
using Records = std::map<Key, Record>;

std::string gb(uint64_t n) { char s[32]; std::snprintf(s, sizeof s, "%.2f GB", n / 1e9); return s; }
std::string shown(const Key& k) { return k.first + (k.second < 0 ? "" : ", expert " + std::to_string(k.second)); }
std::string ranges(const std::vector<int>& v) {  // 0-3, 7
    std::string s; int n = 0;
    for (size_t i = 0, e; i < v.size(); i = e) { for (e = i + 1; e < v.size() && v[e] == v[e - 1] + 1;) e++; if (n++ == 12) return s + ", ..."; s += (s.empty() ? "" : ", ") + std::to_string(v[i]) + (e - i > 1 ? "-" + std::to_string(v[e - 1]) : ""); }
    return s;
}
struct Problems {
    std::vector<std::string> all;
    void add(const std::string& s) { all.push_back(s); }
    void stop() const { if (all.empty()) return; std::string s; for (size_t i = 0; i < all.size() && i < 20; i++) s += (i ? "\n" : "") + all[i]; if (all.size() > 20) s += "\nand " + std::to_string(all.size() - 20) + " more"; throw std::runtime_error(s); }
};

// Reads a part of a file, a block at a time, and returns its checksum. out: is written there as well.
uint64_t pass(const File& f, uint64_t off, uint64_t n, std::vector<uint8_t>& b, File* out = nullptr, uint64_t to = 0) {
    Digest d; for (uint64_t o = 0; o < n; o += kOne) { const size_t k = size_t(std::min(kOne, n - o)); if (b.size() < k) b.resize(k); f.read_at(b.data(), k, off + o); d.add(b.data(), k); if (out) out->write_at(b.data(), k, to + o); }
    return d.sum();
}

Records read_records(const std::vector<std::string>& files, Places& places, const std::function<void(double)>& progress) {
    Records r; Problems bad; std::vector<uint8_t> b; uint64_t all = 0, done = 0; for (auto& p : files) { File f; f.open(p); all += f.size(); }
    for (auto& p : files) {
        File f; f.open(p); const uint64_t size = f.size(); if (!size) bad.add(p + " is empty");
        for (uint64_t at = 0; at < size;) {
            GroupHead h{}; f.read_at(&h, size_t(std::min<uint64_t>(sizeof h, size - at)), at); const std::string where = p + ", byte " + std::to_string(at);
            if (std::memcmp(h.magic, kGroupMagic, std::min<size_t>(8, size - at))) { bad.add(at ? where + ": no matrix begins here" : p + " is not a file of matrices"); break; }
            if (size - at < sizeof h) { bad.add(p + " is cut off"); break; }
            const Key k{std::string(h.name, std::find(h.name, h.name + sizeof h.name, '\0')), h.expert}; const std::string what = p + ", " + shown(k) + ": ";
            if (const auto s = fault(h, k.first, places); !s.empty()) { bad.add(what + s); if (h.bytes > size - at - sizeof h) break; at += sizeof h + h.bytes; continue; }
            if (h.bytes > size - at - sizeof h) { bad.add(what + "the file is cut off"); break; }
            if (pass(f, at + sizeof h, h.bytes, b) != h.sum) bad.add(what + "damaged, its checksum is another one");
            else if (const auto [it, first] = r.try_emplace(k, Record{h, p, at + sizeof h}); !first && std::memcmp(&it->second.h, &h, sizeof h)) bad.add(what + "another one is in " + it->second.file);
            at += sizeof h + h.bytes; if (progress) progress(double(done + at) / double(all));
        }
        done += size;
    }
    if (files.empty()) bad.add("no file of matrices was named");
    bad.stop(); return r;
}

struct Choice { int layer, small = 0, worse = 0, compared = 0; double error = 0; std::string what = "", other = ""; };  // small: how many experts got the small one; error: the sum of the shares of today's
const std::string kSmaller = ".down3";
bool smaller(const std::string& file) { const std::string end = kSmaller + ".groups"; return file.size() > end.size() && !file.compare(file.size() - end.size(), end.size(), end); }
std::vector<Choice> choose(Records& records, const std::vector<std::string>& files, Places& places, double limit) {
    std::vector<Choice> r; Problems bad; std::set<std::string> had;
    for (auto& p : files) {
        const Records small = read_records({p}, places, {}); if (small.empty()) continue;
        const std::string name = small.begin()->first.first, notes = p.substr(0, p.size() - 6) + "notes"; const auto part = places.parts.find(name);
        if (small.begin()->first.first != small.rbegin()->first.first || part == places.parts.end() || part->second.second != 2) { bad.add(p + ": only the `down` of one layer can be there to choose from"); continue; }
        if (!had.insert(name).second) { bad.add(p + ": another file has the small ones of " + name + " as well"); continue; }
        std::map<int, std::array<double, 4>> errors; File f; f.open(notes); std::string text(f.size(), ' '); f.read_at(text.data(), text.size(), 0); std::istringstream lines(text); bool sound = true;
        for (std::string line; std::getline(lines, line);) {  // the last one counts: the maker adds to the file when it goes on
            if (line.find_first_not_of(" \t\r") == std::string::npos) continue;
            std::istringstream in(line); int e = -1; std::array<double, 4> x{}; std::string more; sound = bool(in >> e >> x[0] >> x[1] >> x[2] >> x[3]) && !(in >> more) && e >= 0 && e < places.each && std::all_of(x.begin() + 1, x.end(), [](double v) { return v >= 0 && std::isfinite(v); }) && std::isfinite(x[0]);
            if (!sound) { bad.add(notes + ": this is not an expert with its four errors: " + line.substr(0, 100)); break; }
            errors[e] = x;
        }
        if (!sound) continue;
        std::vector<int> none, large, quiet; for (int e = 0; e < places.each; e++) { if (!small.count({name, e})) none.push_back(e); if (!records.count({name, e})) large.push_back(e); if (!errors.count(e)) quiet.push_back(e); }
        if (!none.empty()) bad.add(p + ": experts are missing: " + ranges(none));
        if (!large.empty()) bad.add(p + ": no file has the large ones of the experts " + ranges(large));
        if (!quiet.empty()) bad.add(notes + ": experts are missing: " + ranges(quiet));
        if (!none.empty() || !large.empty() || !quiet.empty()) continue;
        Choice c{part->second.first}; c.what = kind(small.begin()->second.h.fmt); c.other = kind(records.at({name, 0}).h.fmt);
        for (auto& [e, x] : errors) {
            const bool take = x[0] + x[2] <= limit * x[3]; const double error = x[0] + (take ? x[2] : x[1]); if (take) { records.at({name, e}) = small.at({name, e}); c.small++; }
            c.worse += error > x[3]; if (x[3] > 0) { c.error += error / x[3]; c.compared++; }
        }
        r.push_back(c);
    }
    bad.stop(); std::sort(r.begin(), r.end(), [](auto& a, auto& b) { return a.layer < b.layer; }); return r;
}

Records chosen(const std::vector<std::string>& files, Places& places, double limit, std::vector<Choice>& choices, const std::function<void(double)>& progress) {
    std::vector<std::string> main, small; for (auto& p : files) (smaller(p) ? small : main).push_back(p);
    auto records = main.empty() && !small.empty() ? Records{} : read_records(main, places, progress); choices = choose(records, small, places, limit); return records;
}

void read_back(const std::string& path, const std::string& dir, const Records& records) {
    if (!verify_pack(path)) throw std::runtime_error(path + " has no checksums");
    File f; f.open(path); PackDir d = read_pack_dir(f); std::vector<uint8_t> b; if (pack_dir_bytes(d) != dir) throw std::runtime_error("the directory of " + path + " is not as it was written");
    Places places(d);
    for (auto& [k, r] : records) {
        const auto at = places.parts.find(k.first); const bool e = at != places.parts.end(); const PackMat& m = e ? d.expert(at->second.first, k.second).part[at->second.second] : *places.find(k.first); const uint64_t off = m.off + (e ? d.expert_off(at->second.first, k.second) : 0);
        bool same = uint32_t(m.fmt) == r.h.fmt && uint32_t(m.rows) == r.h.rows && uint32_t(m.nc) == r.h.nc && m.pad == r.h.pad && m.bytes == r.h.bytes && (ring(r.h) || m.lut == r.h.lut) && pass(f, off, m.bytes, b) == r.h.sum;
        if (same && ring(r.h)) { const RingTable& t = d.rings.at(m.lut); same = std::equal(t.value, t.value + 32, r.h.table) && std::equal(t.step, t.step + 16, r.h.table + 32); }
        if (!same) throw std::runtime_error(shown(k) + " is not in " + path + " as it was handed over");
    }
}
}  // namespace

void merge(const std::string& model, const std::vector<std::string>& files, const std::string& to, double limit) {
    namespace fs = std::filesystem; if (fs::exists(fs_path(to))) throw std::runtime_error(to + " is there already");
    File in; in.open(model); PackDir d = read_pack_dir(in); Places places(d); std::vector<Choice> choices; const auto records = chosen(files, places, limit, choices, {});
    std::map<int, std::vector<const Record*>> each; std::set<std::string> names; std::set<int> layers;
    for (auto& [k, r] : records) { const auto at = places.parts.find(k.first); layers.insert(at == places.parts.end() ? -1 : at->second.first); names.insert(k.first); }
    if (layers.size() != 1 || layers.count(-1)) throw std::runtime_error("a file is for the experts of one layer");
    if (records.size() != names.size() * size_t(places.each)) throw std::runtime_error("experts are missing");
    for (auto* p : kExpertParts) for (int x = 0; x < places.each; x++) if (const auto r = records.find({"blk." + std::to_string(*layers.begin()) + "." + p, x}); r != records.end()) each[x].push_back(&r->second);
    const std::string part = to + ".part"; File out, src; std::vector<uint8_t> b; uint64_t at = 0;
    try {
        out.create(part);
        for (auto& [x, all] : each) for (const Record* r : all) {
            src.open(r->file); out.write_at(&r->h, sizeof r->h, at); at += sizeof r->h;
            if (pass(src, r->at, r->h.bytes, b, &out, at) != r->h.sum) throw std::runtime_error(r->file + " has changed while it was read");
            at += r->h.bytes;
        }
        out.sync(); out.close();
    } catch (...) { std::error_code no; out.close(); fs::remove(fs_path(part), no); throw; }
    replace_file(part, to);
}

Repacked repack(const std::string& from, const std::vector<std::string>& files, const std::string& to_path, const std::function<void(const char*, double)>& progress, double limit) {
    namespace fs = std::filesystem; auto to = fs_path(to_path); if (fs::is_symlink(to) && fs::exists(to)) to = fs::canonical(to);  // the file is replaced, not the link
    const std::string part = utf8(to) + ".part"; auto paths = files; paths.push_back(from); for (auto& p : files) if (smaller(p)) paths.push_back(p.substr(0, p.size() - 6) + "notes");
    check_pack_target(paths, to_path); check_pack_target(paths, part);
    File in; in.open(from); const PackDir old = read_pack_dir(in); const auto had = read_pack_pieces(in); PackDir d = old; Places places(d); Repacked result; std::error_code no;
    if (!d.ngram_file.empty() && !fs::exists(to.parent_path() / fs_path(d.ngram_file))) throw std::runtime_error("the model reads " + d.ngram_file + " as well, which must lie in the folder of the new file");
    std::vector<Choice> choices; const auto records = chosen(files, places, limit, choices, [&](double x) { if (progress) progress("reading the matrices", x); });

    // The numbers of the tables: those of the old file keep theirs, new ones follow in the order of their contents.
    std::vector<Table> tables; std::map<Table, uint16_t> number; std::set<Table> fresh; for (auto& r : old.rings) { Table t; std::copy(r.value, r.value + 32, t.begin()); for (int i = 0; i < 16; i++) t[32 + i] = r.step[i] + 0.f; number.try_emplace(t, uint16_t(tables.size())); tables.push_back(t); }
    for (auto& [k, r] : records) if (ring(r.h)) if (const Table t = table_of(r.h); !number.count(t)) fresh.insert(t);
    if (tables.size() + fresh.size() > 1 << 16) throw std::runtime_error("too many different tables: " + std::to_string(tables.size() + fresh.size()));
    for (auto& t : fresh) { number[t] = uint16_t(tables.size()); tables.push_back(t); }

    auto describe = [&](PackMat& m, const GroupHead& h) { m.fmt = Fmt(h.fmt); m.lut = ring(h) ? number.at(table_of(h)) : uint16_t(h.lut); m.pad = uint16_t(h.pad); m.nc = int(h.nc); m.bytes = h.bytes; };
    auto is_now = [&](const PackMat& m) { return kind(uint32_t(m.fmt)) + (ring_layout(m.fmt) ? " with table " + std::to_string(m.lut) : ""); };
    auto list = [](const std::map<std::string, int>& v) { std::string s; for (auto& [what, n] : v) s += (s.empty() ? "" : ", ") + (v.size() > 1 ? std::to_string(n) + " in " : "") + what; return s; };
    Problems bad; std::vector<std::vector<PackExperts>> each(d.experts.size()); std::vector<std::array<bool, 3>> ours(d.experts.size());  // the parts of the experts that are replaced
    for (auto& [k, r] : records) if (k.second < 0) { PackMat& m = *places.find(k.first); const std::string was = is_now(m); describe(m, r.h); result.replaced.push_back(k.first + ": " + is_now(m) + ", was " + was); }
    for (auto& [name, at] : places.parts) {
        std::vector<int> missing; std::map<std::string, std::vector<int>> kinds; std::map<Fmt, int> tables_of; std::map<std::string, int> now, then; auto& all = each[at.first];
        if (all.empty()) for (int x = 0; x < places.each; x++) all.push_back(old.expert(at.first, x));
        for (int x = 0; x < places.each; x++) if (const auto it = records.find({name, x}); it == records.end()) missing.push_back(x); else { PackMat& m = all[x].part[at.second]; then[is_now(m)]++; describe(m, it->second.h); now[is_now(m)]++; auto& v = kinds[is_now(m) + (m.fmt == Fmt::N4 || m.fmt == Fmt::S4 ? " with lut " + std::to_string(m.lut) : "")]; if (v.empty()) tables_of[m.fmt]++; v.push_back(x); }
        if (kinds.empty()) continue;
        if (!missing.empty()) bad.add(name + ": " + std::to_string(missing.size()) + " of " + std::to_string(places.each) + " experts are missing: " + ranges(missing));
        if (kinds.size() > tables_of.size()) { std::string s = name + ": the experts are not all of one kind, and those of one kind have different tables:"; for (auto& [what, v] : kinds) s += " " + what + ": " + ranges(v) + ";"; s.pop_back(); bad.add(s); }
        ours[at.first][at.second] = true; result.replaced.push_back(name + ": " + std::to_string(places.each) + " experts, " + list(now) + ", was " + list(then));
    }
    bad.stop(); for (size_t l = 0; l < each.size(); l++) if (ours[l][0] || ours[l][1] || ours[l][2]) d.set_experts((int)l, each[l]);
    if (!choices.empty()) {
        Choice sum{-1}; uint64_t is = 0, was = 0; const auto line = [&](const std::string& where, const Choice& c, int of, uint64_t is, uint64_t was) {
            char s[300]; std::snprintf(s, sizeof s, "%s: %d experts with down in %s, %d in %s; %.1f MB, before %.1f; %.3f of today's error on average, %d worse than today", where.c_str(), c.small, c.what.c_str(), of - c.small, c.other.c_str(), double(is) / 1e6, double(was) / 1e6, c.error / std::max(1, c.compared), c.worse); result.chosen.push_back(s); };
        for (auto& c : choices) { const uint64_t a = d.layer_bytes(c.layer), b = old.layer_bytes(c.layer); line("layer " + std::to_string(c.layer), c, places.each, a, b); is += a; was += b; sum.what = c.what; sum.other = c.other; sum.small += c.small; sum.worse += c.worse; sum.error += c.error; sum.compared += c.compared; }
        if (choices.size() > 1) line("these " + std::to_string(choices.size()) + " layers", sum, places.each * int(choices.size()), is, was);
    }

    File out, src; std::vector<uint8_t> b; uint64_t pos = 0, size = 0; size_t piece = 0; std::vector<PackPiece> sums; bool write = false;  // the first time everything only gets its place
    auto put = [&](uint64_t off, uint64_t n, auto&& sum) { if (write) { sums[piece] = {off, n, sum()}; if (progress) progress("writing", double(off + n) / double(size)); } piece++; };
    auto check = [&](const PackPiece& p, uint64_t sum) { if (!had.empty() && sum != p.sum) throw std::runtime_error("damaged model file: " + from); };
    auto pieces = [&](uint64_t off, uint64_t n) {  // of the old file; blocks if it has no checksums
        std::vector<PackPiece> v; uint64_t at = off; const uint64_t end = off + n;
        if (had.empty()) for (; at < end; at += v.back().bytes) v.push_back({at, std::min(kOne, end - at), 0});
        else for (auto it = std::lower_bound(had.begin(), had.end(), off, [](const PackPiece& p, uint64_t o) { return p.off < o; }); it != had.end() && it->off == at && it->bytes && it->bytes <= end - at && at < end; ++it) { v.push_back(*it); at += it->bytes; }
        if (at != end) throw std::runtime_error("damaged model file: " + from);
        return v;
    };
    auto copy = [&](uint64_t off, uint64_t n) { for (auto& p : pieces(off, n)) { const uint64_t at = pos + (p.off - off); put(at, p.bytes, [&] { const uint64_t s = pass(in, p.off, p.bytes, b, &out, at); check(p, s); return s; }); } const uint64_t at = pos; pos += n; return at; };
    auto open = [&](const Record& r) -> const File& { if (!src.is_open() || src.path() != r.file) src.open(r.file); return src; };
    auto changed = [&](const Record& r, uint64_t sum) { if (sum != r.h.sum) throw std::runtime_error(r.file + " has changed while it was read"); return sum; };

    std::multimap<uint64_t, std::function<void()>> items;  // in the order of the old file
    for (auto t : {&PackDir::embed, &PackDir::ngram}) if (const PackRows& o = old.*t; o.dim && (t == &PackDir::embed || old.ngram_file.empty())) items.emplace(o.off, [&, &o = o, t] { (d.*t).off = copy(o.off, o.rows * o.row_bytes); });
    for (auto& [n, v] : old.vecs) if (n != "ring.tables") items.emplace(v.off, [&, &n = n, &v = v] { d.vecs[n].off = copy(v.off, v.n * 4); });
    for (auto& [n, o] : old.mats) items.emplace(o.off, [&, &n = n, &o = o] {
        const auto it = records.find({n, -1}); if (it == records.end()) { d.mats[n].off = copy(o.off, o.bytes); return; }
        const Record& r = it->second; put(pos, r.h.bytes, [&] { return changed(r, pass(open(r), r.at, r.h.bytes, b, &out, pos)); }); d.mats[n].off = pos; pos += r.h.bytes;
    });
    for (int l = 0; l < (int)old.experts.size(); l++) if (old.experts[l].part[0].nc) items.emplace(old.experts[l].off, [&, l] {
        if (!ours[l][0] && !ours[l][1] && !ours[l][2]) { d.experts[l].off = copy(old.experts[l].off, old.layer_bytes(l)); return; }
        std::vector<uint8_t> e, whole; const uint64_t first = pos; d.experts[l].off = first;
        for (int x = 0; x < places.each; x++) if (const uint64_t is = d.expert_size(l, x); true) put(pos = d.expert_off(l, x), is, [&] {
            const PackExperts &O = old.expert(l, x), &E = d.expert(l, x); e.assign(is, 0);
            if (!ours[l][0] || !ours[l][1] || !ours[l][2]) { const uint64_t o = old.expert_off(l, x), was = old.expert_size(l, x); whole.resize(was); in.read_at(whole.data(), was, o); for (auto& p : pieces(o, was)) check(p, digest(&whole[p.off - o], p.bytes)); }
            for (int p = 0; p < 3; p++) if (const PackMat& m = E.part[p]; !ours[l][p]) std::copy_n(whole.begin() + ptrdiff_t(O.part[p].off), m.bytes, e.begin() + ptrdiff_t(m.off));
                else { const Record& r = records.at({"blk." + std::to_string(l) + "." + kExpertParts[p], x}); open(r).read_at(&e[m.off], m.bytes, r.at); changed(r, digest(&e[m.off], m.bytes)); }
            out.write_at(e.data(), is, pos); return digest(e.data(), is);
        });
        pos = first + d.layer_bytes(l);
    });
    if (!tables.empty()) items.emplace(~uint64_t(0), [&] { const uint64_t n = tables.size() * sizeof(Table); put(pos, n, [&] { out.write_at(tables.data(), n, pos); return digest(tables.data(), n); }); d.vecs["ring.tables"] = {pos, n / 4}; pos += n; });
    auto place = [&] { for (auto& i : items) { pos = align_up(pos, kPage); i.second(); } };
    place(); d.expert_bytes = 0; for (size_t l = 0; l < d.experts.size(); l++) if (d.experts[l].part[0].nc) for (int x = 0; x < places.each; x++) d.expert_bytes = std::max(d.expert_bytes, d.expert_size((int)l, x));

    const uint64_t start = kPage + align_up(piece * sizeof(PackPiece), kPage); size = start + align_up(pos, kPage) + pack_dir_bytes(d).size() + kPage; sums.resize(piece); if (fs::exists(fs_path(part))) fs::remove(fs_path(part));  // from a run that was stopped
    const uint64_t free = fs::space(to.has_parent_path() ? to.parent_path() : ".", no).available, need = size + size / 1000 + (1 << 20);  // a little for the drive's own books
    if (!no && free < need) throw std::runtime_error("not enough space for " + to_path + ": it needs " + gb(need) + " and " + gb(free) + " are free");
    try {
        out.create(part); out.write_at(kPartMagic, 8, 0); pos = start; piece = 0; write = true; place();
        const std::string dir = pack_dir_bytes(d); PackHead h{}; std::memcpy(h.magic, pack_magic(d), 8); h.dir = align_up(pos, kPage); h.dir_bytes = dir.size(); h.dir_sum = digest(dir.data(), dir.size()); h.pieces = piece;
        // Conversations of early versions know their model only by the size of its file.
        if (h.dir + h.dir_bytes == in.size() && (digest(sums.data(), piece * sizeof(PackPiece)) ^ h.dir_sum) != pack_mark(in)) h.dir += kPage;
        out.write_at(dir.data(), dir.size(), h.dir); out.write_at(sums.data(), piece * sizeof(PackPiece), kPage); out.sync(); out.write_at(&h, sizeof h, 0); out.sync(); out.close();
        if (progress) progress("reading it back", 0);
        read_back(part, dir, records); if (progress) progress("reading it back", 1);
        File f; f.open(part); result.is = f.size(); result.mark = pack_mark(f); result.was = in.size(); result.tables = tables.size();
    } catch (...) { out.close(); fs::remove(fs_path(part), no); throw; }
    try { replace_file(part, utf8(to)); } catch (const std::exception& e) { throw std::runtime_error("the model is complete, but " + part + " cannot get its name: " + e.what()); }
    return result;
}

}  // namespace mk
