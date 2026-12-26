// Makes the model file while the files of the hub arrive. They are read once from their beginning to their end, so that their checksum
// can be followed, and every piece goes straight to its places. Next to OUT.mkp.part, which knows how far it has come, lies
// OUT.mkp.part.plan with what decides the places: the headers of the files, and which float matrices are stored as bfloat16.
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <random>
#include <thread>

#include "crypt.h"
#include "hub.h"
#include "pack.h"
#include "platform.h"
#include "threadpool.h"

namespace fs = std::filesystem;
namespace mk {
namespace {
constexpr uint64_t kSpare = 1000000000;  // left for conversations and the system
struct Damaged { size_t file; };         // it is not what the hub says
struct NotExact {};                      // a float matrix does not fit into bfloat16, though its beginning did

struct Plan {
    uint64_t source = 0;
    std::vector<std::string> marks, heads; std::map<std::string, bool> fits;
    std::string bytes() const {
        std::string b = "MKPLAN01"; const auto num = [&](uint64_t v) { b.append(reinterpret_cast<const char*>(&v), 8); }; const auto str = [&](const std::string& s) { num(s.size()); b += s; };
        num(source); num(marks.size()); for (size_t i = 0; i < marks.size(); i++) { str(marks[i]); str(heads[i]); }
        num(fits.size()); for (auto& [k, v] : fits) { str(k); num(v); }
        num(digest(b.data(), b.size())); return b;
    }
    static Plan load(const std::string& path) {
        try {
            File f; f.open(path); std::string b(f.size(), 0); f.read_at(b.data(), b.size(), 0); size_t at = 8; uint64_t sum; if (b.size() < 40 || b.rfind("MKPLAN01", 0)) return {};
            std::memcpy(&sum, &b[b.size() - 8], 8); if (sum != digest(b.data(), b.size() - 8)) return {};
            const auto num = [&] { uint64_t v; std::memcpy(&v, &b[at], 8); at += 8; return v; }; const auto str = [&] { const uint64_t n = num(); at += n; return b.substr(at - n, n); };
            Plan p; p.source = num(); for (uint64_t n = num(); n--;) { p.marks.push_back(str()); p.heads.push_back(str()); }
            for (uint64_t n = num(); n--;) { const std::string k = str(); p.fits[k] = num(); }
            return p;
        } catch (const std::exception&) { return {}; }
    }
};
struct Place { uint64_t file = 0, off = 0; Sha256 sum; };  // all before it is in the model
std::string note_of(const Place& p) { uint8_t b[16 + Sha256::kState]; std::memcpy(b, &p.file, 8); std::memcpy(b + 8, &p.off, 8); p.sum.save(b + 16); return {reinterpret_cast<const char*>(b), sizeof b}; }
Place place_in(const std::string& note) { Place p; if (const auto* b = reinterpret_cast<const uint8_t*>(note.data()); note.size() == 16 + Sha256::kState) { std::memcpy(&p.file, b, 8); std::memcpy(&p.off, b + 8, 8); p.sum.load(b + 16); } return p; }

std::string hash(Sha256 s) { const Hash h = s.done(); return hex(h.data(), h.size()); }
uint64_t source_of(const Source& s) { std::string t = s.repo; for (auto& f : s.files) t += "\n" + f.path + "\n" + std::to_string(f.size) + "\n" + (f.sha256.empty() ? s.commit : f.sha256); return digest(t.data(), t.size()); }
std::string out_of(const Source& s, const std::string& folder) { return utf8(fs_path(folder) / fs_path(s.name() + ".mkp")); }
uint64_t on_disk(const std::string& path) { return std::max(size_of(path), size_of(path + ".part")); }
void remove(const std::string& path) { std::error_code no; fs::remove(fs_path(path), no); }
void check_space(const std::string& folder, uint64_t need) {
    std::error_code no; const uint64_t room = fs::space(fs_path(folder), no).available; if (no || room >= need) return;
    char b[256]; std::snprintf(b, sizeof b, "空きが足りません。あと%.1fGB必要ですが、いまの空きは%.1fGBです。", double(need) / 1e9, double(room) / 1e9); throw NoSpace(b);
}

struct Fetcher {
    const Source& s; const std::string &folder; const Tell& tell; const std::string out, plan_path; const uint64_t all, piece; const size_t n;
    std::string way; Plan plan; std::vector<WebFile> files; std::vector<bool> twice; size_t apart; bool sure = false, parsing = true; double told = 0;  // apart: the file with the table that stays outside the model
    Fetcher(const Source& source, const std::string& dir, const Tell& t, uint64_t one) : s(source), folder(dir), tell(t), out(out_of(source, dir)), plan_path(out + ".part.plan"), all(source.bytes()), piece(one), n(source.files.size()), twice(n), apart(n) {
        sweep(); way = out + ".piece-" + std::to_string(std::random_device()()) + "-";
    }
    // A program that was killed may have left loaders that still write for a moment, so every run has names of its own.
    void sweep() const {
        const std::string mine = utf8(fs_path(out).filename()) + ".piece-"; std::error_code no; std::vector<fs::path> old; for (auto& e : fs::directory_iterator(fs_path(folder), no)) if (utf8(e.path().filename()).rfind(mine, 0) == 0) old.push_back(e.path());
        for (auto& p : old) fs::remove(p, no);
    }
    void begin_anew() { remove(out + ".part"); remove(plan_path); }
    std::string local(size_t i) const { return in_folder(folder, s.files[i]); }
    bool seldom() { if (now_s() - told < 0.5) return false; told = now_s(); return true; }
    uint64_t before(const Place& p, bool with_apart) const { uint64_t r = p.file == apart ? 0 : p.off; for (size_t i = 0; i < n; i++) if (i == apart ? with_apart : i < p.file) r += s.files[i].size; return r; }

    // The beginning of a file is kept as far as its header goes.
    void read(size_t i, uint8_t* dst, uint64_t k, uint64_t off) {
        std::string& h = plan.heads[i]; const auto wait = [&](uint64_t, bool lost) { if (seldom()) tell({lost ? Progress::Waiting : Progress::Loading, 0, all, 0}); };
        while (parsing && h.size() < off + k) { const uint64_t have = h.size(), more = std::min<uint64_t>(have ? 8 << 20 : 1 << 20, files[i].size - have); std::vector<char> b(more); files[i].read(b.data(), more, have, way, wait); h.append(b.data(), more); }
        if (off + k <= h.size()) std::memcpy(dst, &h[off], k); else files[i].read(dst, k, off, way, wait);
    }
    // Looks at the beginning of every float matrix, or at all of it, for whether bfloat16 can hold it. That a beginning is wrong is seen later.
    void look(const Gguf& g) {
        std::vector<WebRange> ranges; std::map<std::pair<size_t, uint64_t>, const GTensor*> at;
        plan_model(g, [&](const GTensor& t) { if (!plan.fits.count(t.name)) { plan.fits[t.name] = true; for (uint64_t o = 0; o < t.bytes() && (!o || sure); o += piece / 4 * 4) { const uint64_t n = std::min<uint64_t>(sure ? piece / 4 * 4 : 1 << 14, t.bytes() - o); ranges.push_back({(size_t)t.file, t.offset + o, n}); at[{(size_t)t.file, t.offset + o}] = &t; } } return true; });
        read_ranges(files, ranges, way, [&](const WebRange& r, const std::vector<uint8_t>& b) { const GTensor& t = *at.at({r.file, r.from}); if (!exact16(t.type, b.data(), b.size())) plan.fits[t.name] = false; }, [&](Progress::Step step, uint64_t, double) { tell({step, 0, all, 0}); });
    }

    // What is still missing of a model of this size, when all before `at` is in it.
    uint64_t space(uint64_t size, const Place& at) const {
#ifdef _WIN32
        const uint64_t taken = size_of(out + ".part"); (void)at;  // there a file takes all of its length
#else
        const uint64_t taken = uint64_t(double(size) * double(before(at, false)) / double(std::max<uint64_t>(1, before({n, 0, {}}, false))));
#endif
        const uint64_t table = apart < n ? s.files[apart].size : 0; return size + size / 1000 + 5 * piece + kSpare - std::min(size, taken) + table - (table ? std::min(table, on_disk(local(apart))) : 0);
    }
    std::string run() {
        plan = Plan::load(plan_path); const bool known = plan.source == source_of(s) && plan.marks.size() == n;
        if (!known) { begin_anew(); plan = {}; plan.source = source_of(s); plan.marks.resize(n); plan.heads.resize(n); }
        else if (whole(out + ".part")) { replace_file(out + ".part", out); clean(); return out; }  // it lacked nothing but its name
        files.clear(); std::vector<GFile> from; parsing = true;
        for (size_t i = 0; i < n; i++) { files.push_back({url_of(s, s.files[i]), s.files[i].size, plan.marks[i], size_of(local(i)) ? local(i) : local(i) + ".part"}); from.push_back({local(i), s.files[i].size, [this, i](void* dst, size_t k, uint64_t off) { read(i, static_cast<uint8_t*>(dst), k, off); }}); }
        const Gguf g(std::move(from)); parsing = false; for (size_t i = 0; i < n; i++) if (plan.marks[i] = files[i].mark; plan.marks[i].size() == 64 && s.files[i].sha256.size() == 64 && plan.marks[i] != s.files[i].sha256) throw Stopped(WebChanged());
        look(g); PackPlan p = plan_model(g, [&](const GTensor& t) { return plan.fits.at(t.name); }); const std::string& table = p.layout.dir.ngram_file; apart = n; for (size_t i = 0; i < n; i++) if (!table.empty() && utf8(fs_path(local(i)).filename()) == table) apart = i;

        check_space(folder, space(p.layout.size(), known ? place_in(PackWriter::kept(out)) : Place{}));
        if (!known) { const std::string b = plan.bytes(), fresh = plan_path + ".new"; File f; f.create(fresh); f.write_at(b.data(), b.size(), 0); f.sync(); f.close(); replace_file(fresh, plan_path); }
        if (apart < n) { const uint64_t loaded = known ? before(place_in(PackWriter::kept(out)), false) : 0; Source one = s; one.files = {s.files[apart]}; files[apart].beside = download(one, folder, [&](const Progress& x) { tell(x.step == Progress::Checking ? x : Progress{x.step, loaded + x.done, all, x.rate}); })[0]; }

        std::string marks; for (auto& m : plan.marks) marks += m + "\n";
        { const uint64_t size = p.layout.size(); PackWriter w(out, std::move(p.layout), plan.source ^ digest(marks.data(), marks.size())); load(p.takes, w); w.finish([&](double x) { if (seldom() || x == 1) tell({Progress::Checking, uint64_t(x * double(size)), size, 0}); }); }
        clean(); return out;
    }
    static bool whole(const std::string& path) { try { File f; f.open(path); read_pack_dir(f); return true; } catch (const std::exception&) { return false; } }
    void clean() {
        sweep(); remove(plan_path); std::string table; { File f; f.open(out); table = read_pack_dir(f).ngram_file; }
        for (size_t i = 0; i < n; i++) if (utf8(fs_path(local(i)).filename()) != table) { remove(local(i)); remove(local(i) + ".part"); }
    }

    void load(std::vector<PackTake>& takes, PackWriter& w) {
        const auto from = [](const PackTake& k) { return k.t->offset + k.first * k.t->row_bytes(); }; const auto to = [&](const PackTake& k) { return from(k) + k.rows * k.t->row_bytes(); };
        const auto grain = [](const PackTake& k) { return k.m.nc ? kRows * k.t->row_bytes() : k.floats ? (uint64_t)gtype_info(k.t->type).bytes : 1; };  // what can be converted by itself
        std::erase_if(takes, [](auto& k) { return !k.rows; }); std::sort(takes.begin(), takes.end(), [&](auto& a, auto& b) { return std::pair(a.t->file, from(a)) < std::pair(b.t->file, from(b)); });
        const auto first_of = [&](size_t file) { return size_t(std::lower_bound(takes.begin(), takes.end(), (int)file, [](auto& k, int f) { return k.t->file < f; }) - takes.begin()); };
        ThreadPool pool((int)std::thread::hardware_concurrency());
        for (Place at = place_in(w.note());;) try {
            std::vector<WebRange> ranges;
            for (size_t i = at.file; i < n; i++) {
                size_t k = first_of(i); const size_t end = first_of(i + 1); if (i == apart && k == end) continue;
                for (uint64_t a = i == at.file ? at.off : 0; a < s.files[i].size;) {
                    while (k < end && to(takes[k]) <= a) k++;
                    const auto cut = [&](uint64_t b) { for (bool again = true; again && b > a;) { again = false; for (size_t j = k; j < end && from(takes[j]) < b; j++) if (to(takes[j]) > b) if (const uint64_t c = b - (b - from(takes[j])) % grain(takes[j]); c < b) { b = c; again = true; } } return b; };
                    uint64_t b = cut(std::min(a + piece, s.files[i].size)); if (b <= a) { for (size_t j = k; j < end && from(takes[j]) <= a; j++) b = std::max(b, std::min(to(takes[j]), a + grain(takes[j]))); b = cut(b); }
                    if (b <= a) throw WebWhole();  // tensors that lie in each other
                    ranges.push_back({i, a, b - a}); a = b;
                }
            }
            size_t k = first_of(at.file); const uint64_t loaded = before(at, true);
            read_ranges(files, ranges, way, [&](const WebRange& r, const std::vector<uint8_t>& data) {
                if (at.file != r.file) at = {r.file, 0, {}};
                const Remote& f = s.files[r.file]; const uint64_t a = r.from, b = a + r.n; if (const std::string& h = plan.heads[r.file]; a < h.size() && std::memcmp(&h[a], data.data(), std::min(b, (uint64_t)h.size()) - a)) throw WebChanged();
                struct Part { const PackTake* k; uint64_t from, n; }; std::vector<Part> parts; while (k < takes.size() && (takes[k].t->file < (int)r.file || (takes[k].t->file == (int)r.file && to(takes[k]) <= a))) k++;
                for (size_t j = k; j < takes.size() && takes[j].t->file == (int)r.file && from(takes[j]) < b; j++) {
                    const uint64_t e = std::min(b, to(takes[j])), one = grain(takes[j]), step = std::max<uint64_t>(1, (1 << 20) / one) * one; for (uint64_t x = std::max(a, from(takes[j])); x < e; x += step) parts.push_back({&takes[j], x, std::min(step, e - x)});
                }
                std::thread sum; if (!f.sha256.empty()) sum = std::thread([&] { at.sum.add(data.data(), data.size()); });
                struct Join { std::thread& t; ~Join() { if (t.joinable()) t.join(); } } join{sum};
                on_all(pool, (int)parts.size(), 1, [&](int x, int y) { for (; x < y; x++) put(w, *parts[x].k, data.data() + (parts[x].from - a), parts[x].from - from(*parts[x].k), parts[x].n); });
                if (sum.joinable()) sum.join();
                const bool last = b == f.size; if (last && !f.sha256.empty() && hash(at.sum) != f.sha256) throw Damaged{r.file};
                if (last) at = {r.file + 1, 0, {}}; else at.off = b;
                w.keep(note_of(at)); if (last && r.file != apart) { remove(local(r.file)); remove(local(r.file) + ".part"); }
            }, [&](Progress::Step step, uint64_t done, double rate) { tell({step, std::min(all, loaded + done), all, rate}); });  // weights in the file with the table are read once more
            return;
        } catch (const Damaged& d) {
            remove(local(d.file)); remove(local(d.file) + ".part"); if (twice[d.file]) throw;
            twice[d.file] = true; at = {d.file, 0, {}}; w.keep(note_of(at)); tell({Progress::Broken, 0, all, 0});
        }
    }
    // Bytes of a tensor, from byte `at` of what is taken from it.
    static void put(PackWriter& w, const PackTake& k, const uint8_t* raw, uint64_t at, uint64_t bytes) {
        if (k.floats) { const auto t = gtype_info(k.t->type); std::vector<float> v(bytes / t.bytes * t.block); dequant_row(k.t->type, raw, v.data(), (int64_t)v.size()); return w.write(v.data(), v.size() * 4, k.off + at / t.bytes * t.block * 4); }
        if (!k.m.nc) return w.write(raw, bytes, k.off + at);
        if (k.m.fmt == Fmt::BF && !exact16(k.t->type, raw, bytes)) throw NotExact();
        const uint64_t row = k.t->row_bytes(); const int rows = int(bytes / row); std::vector<uint8_t> b(qmat_bytes(k.m.fmt, rows, k.m.nc)); pack_rows(k, raw, rows, b.data()); w.write(b.data(), b.size(), k.off + at / row / kRows * group_layout(k.m.fmt, k.m.nc).stride);
    }
};
}  // namespace

uint64_t loaded_before(const Source& s, const std::string& folder) {
    const std::string out = out_of(s, folder); const Place at = Plan::load(out + ".part.plan").source == source_of(s) ? place_in(PackWriter::kept(out)) : Place{}; uint64_t r = 0;
    for (size_t i = 0; i < s.files.size(); i++) r += i < at.file ? s.files[i].size : std::min(s.files[i].size, std::max(i == at.file ? at.off : 0, on_disk(in_folder(folder, s.files[i]))));
    return r;
}
uint64_t space_needed(const Source& s, const std::string& folder) {
    const Tell none = [](const Progress&) {}; const std::string out = out_of(s, folder); Fetcher f(s, folder, none, 32 << 20); if (s.table >= 0) f.apart = (size_t)s.table;
    const Place at = Plan::load(f.plan_path).source == source_of(s) ? place_in(PackWriter::kept(out)) : Place{};
    return f.space(s.table >= 0 ? s.packed : s.bytes() / 2, at);  // only float32 can shrink, to half its size
}

std::string fetch(const Source& s, const std::string& folder, const Tell& tell, uint64_t piece) {
    Working working; const std::string out = out_of(s, folder); if (fs::exists(fs_path(out))) return out;
    Fetcher f(s, folder, tell, piece);
    for (int again = 0;; again++) try { return f.run(); }
    catch (const NotExact&) { f.sure = true; f.begin_anew(); }
    catch (const WebChanged&) { f.begin_anew(); if (again == 2) throw; tell({Progress::Changed, 0, f.all, 0}); }
    catch (const Damaged&) { f.begin_anew(); throw Stopped("届いたファイルが、配布元が示すものと2回とも違っていました。使わずに消しました。時間をおいて、もう一度試してください。"); }
    catch (const WebWhole&) { if (const Place p = place_in(PackWriter::kept(out)); p.file || p.off) throw; break; }  // what has been loaded was loaded in parts, so this passes
    catch (const Stopped&) { throw; }
    catch (const std::exception&) {
        std::error_code no; if (fs::space(fs_path(folder), no).available > 2 * piece || no) throw;
        throw Stopped("ディスクがいっぱいになりました。空きを増やしてからもう一度始めると、続きから進みます。");
    }
    f.begin_anew(); check_space(folder, s.bytes() + s.packed + kSpare - loaded_before(s, folder)); return convert(download(s, folder, tell), true, tell);
}
}  // namespace mk
