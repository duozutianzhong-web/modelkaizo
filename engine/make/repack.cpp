#include "repack.h"

#include <array>
#include <cmath>
#include <filesystem>
#include <map>
#include <set>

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

void read_back(const std::string& path, const std::string& dir, const Records& records) {
    if (!verify_pack(path)) throw std::runtime_error(path + " has no checksums");
    File f; f.open(path); PackDir d = read_pack_dir(f); std::vector<uint8_t> b; if (pack_dir_bytes(d) != dir) throw std::runtime_error("the directory of " + path + " is not as it was written");
    Places places(d);
    for (auto& [k, r] : records) {
        const PackMat& m = *places.find(k.first); uint64_t off = m.off; if (k.second >= 0) { const int l = places.parts.at(k.first).first; off += d.experts[l].off + d.expert_size(l) * k.second; }
        bool same = uint32_t(m.fmt) == r.h.fmt && uint32_t(m.rows) == r.h.rows && uint32_t(m.nc) == r.h.nc && m.pad == r.h.pad && m.bytes == r.h.bytes && (ring(r.h) || m.lut == r.h.lut) && pass(f, off, m.bytes, b) == r.h.sum;
        if (same && ring(r.h)) { const RingTable& t = d.rings.at(m.lut); same = std::equal(t.value, t.value + 32, r.h.table) && std::equal(t.step, t.step + 16, r.h.table + 32); }
        if (!same) throw std::runtime_error(shown(k) + " is not in " + path + " as it was handed over");
    }
}
}  // namespace

Repacked repack(const std::string& from, const std::vector<std::string>& files, const std::string& to_path, const std::function<void(const char*, double)>& progress) {
    namespace fs = std::filesystem; auto to = fs_path(to_path); if (fs::is_symlink(to) && fs::exists(to)) to = fs::canonical(to);  // the file is replaced, not the link
    const std::string part = utf8(to) + ".part"; auto paths = files; paths.push_back(from); check_pack_target(paths, to_path); check_pack_target(paths, part);
    File in; in.open(from); const PackDir old = read_pack_dir(in); const auto had = read_pack_pieces(in); PackDir d = old; Places places(d); Repacked result; std::error_code no;
    if (!d.ngram_file.empty() && !fs::exists(to.parent_path() / fs_path(d.ngram_file))) throw std::runtime_error("the model reads " + d.ngram_file + " as well, which must lie in the folder of the new file");
    const auto records = read_records(files, places, [&](double x) { if (progress) progress("reading the matrices", x); });

    // The numbers of the tables: those of the old file keep theirs, new ones follow in the order of their contents.
    std::vector<Table> tables; std::map<Table, uint16_t> number; std::set<Table> fresh; for (auto& r : old.rings) { Table t; std::copy(r.value, r.value + 32, t.begin()); for (int i = 0; i < 16; i++) t[32 + i] = r.step[i] + 0.f; number.try_emplace(t, uint16_t(tables.size())); tables.push_back(t); }
    for (auto& [k, r] : records) if (ring(r.h)) if (const Table t = table_of(r.h); !number.count(t)) fresh.insert(t);
    if (tables.size() + fresh.size() > 1 << 16) throw std::runtime_error("too many different tables: " + std::to_string(tables.size() + fresh.size()));
    for (auto& t : fresh) { number[t] = uint16_t(tables.size()); tables.push_back(t); }

    auto describe = [&](PackMat& m, const GroupHead& h) { m.fmt = Fmt(h.fmt); m.lut = ring(h) ? number.at(table_of(h)) : uint16_t(h.lut); m.pad = uint16_t(h.pad); m.nc = int(h.nc); m.bytes = h.bytes; };
    auto is_now = [&](const PackMat& m) { return kind(uint32_t(m.fmt)) + (ring_layout(m.fmt) ? " with table " + std::to_string(m.lut) : ""); };
    Problems bad; std::vector<std::array<bool, 3>> ours(d.experts.size());  // the parts of the experts that are replaced
    for (auto& [k, r] : records) if (k.second < 0) { PackMat& m = *places.find(k.first); const std::string was = is_now(m); describe(m, r.h); result.replaced.push_back(k.first + ": " + is_now(m) + ", was " + was); }
    for (auto& [name, at] : places.parts) {
        std::vector<int> missing; std::map<std::string, std::vector<int>> kinds; PackMat& m = d.experts[at.first].part[at.second]; const std::string was = is_now(m);
        for (int x = 0; x < places.each; x++) if (const auto it = records.find({name, x}); it == records.end()) missing.push_back(x); else { describe(m, it->second.h); kinds[is_now(m) + (m.fmt == Fmt::N4 || m.fmt == Fmt::S4 ? " with lut " + std::to_string(m.lut) : "")].push_back(x); }
        if (kinds.empty()) continue;
        if (!missing.empty()) bad.add(name + ": " + std::to_string(missing.size()) + " of " + std::to_string(places.each) + " experts are missing: " + ranges(missing));
        if (kinds.size() > 1) { std::string s = name + ": the experts are not all of one kind:"; for (auto& [what, v] : kinds) s += " " + what + ": " + ranges(v) + ";"; s.pop_back(); bad.add(s); }
        ours[at.first][at.second] = true; result.replaced.push_back(name + ": " + std::to_string(places.each) + " experts, " + is_now(m) + ", was " + was);
    }
    bad.stop();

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
        const auto& O = old.experts[l]; auto& E = d.experts[l]; const uint64_t was = old.expert_size(l), n = places.each; if (!ours[l][0] && !ours[l][1] && !ours[l][2]) { E.off = copy(O.off, was * n); return; }
        uint64_t at = 0; for (auto& m : E.part) { m.off = at; at += align_up(m.bytes, 64); } const uint64_t is = d.expert_size(l); std::vector<uint8_t> e(write ? is : 0), whole;
        for (uint64_t x = 0; x < n; x++) put(pos + x * is, is, [&] {
            std::fill(e.begin(), e.end(), uint8_t(0));
            if (!ours[l][0] || !ours[l][1] || !ours[l][2]) { const uint64_t o = O.off + x * was; whole.resize(was); in.read_at(whole.data(), was, o); for (auto& p : pieces(o, was)) check(p, digest(&whole[p.off - o], p.bytes)); }
            for (int p = 0; p < 3; p++) if (const PackMat& m = E.part[p]; !ours[l][p]) std::copy_n(whole.begin() + ptrdiff_t(O.part[p].off), m.bytes, e.begin() + ptrdiff_t(m.off));
                else { const Record& r = records.at({"blk." + std::to_string(l) + "." + kExpertParts[p], int(x)}); open(r).read_at(&e[m.off], m.bytes, r.at); changed(r, digest(&e[m.off], m.bytes)); }
            out.write_at(e.data(), is, pos + x * is); return digest(e.data(), is);
        });
        E.off = pos; pos += n * is;
    });
    if (!tables.empty()) items.emplace(~uint64_t(0), [&] { const uint64_t n = tables.size() * sizeof(Table); put(pos, n, [&] { out.write_at(tables.data(), n, pos); return digest(tables.data(), n); }); d.vecs["ring.tables"] = {pos, n / 4}; pos += n; });
    auto place = [&] { for (auto& i : items) { pos = align_up(pos, kPage); i.second(); } };
    place(); d.expert_bytes = 0; for (size_t l = 0; l < d.experts.size(); l++) if (d.experts[l].part[0].nc) d.expert_bytes = std::max(d.expert_bytes, d.expert_size((int)l));

    const uint64_t start = kPage + align_up(piece * sizeof(PackPiece), kPage); size = start + align_up(pos, kPage) + pack_dir_bytes(d).size() + kPage; sums.resize(piece); if (fs::exists(fs_path(part))) fs::remove(fs_path(part));  // from a run that was stopped
    const uint64_t free = fs::space(to.has_parent_path() ? to.parent_path() : ".", no).available, need = size + size / 1000 + (1 << 20);  // a little for the drive's own books
    if (!no && free < need) throw std::runtime_error("not enough space for " + to_path + ": it needs " + gb(need) + " and " + gb(free) + " are free");
    try {
        out.create(part); out.write_at(kPartMagic, 8, 0); pos = start; piece = 0; write = true; place();
        const std::string dir = pack_dir_bytes(d); PackHead h{}; std::memcpy(h.magic, kPackMagic, 8); h.dir = align_up(pos, kPage); h.dir_bytes = dir.size(); h.dir_sum = digest(dir.data(), dir.size()); h.pieces = piece;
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
