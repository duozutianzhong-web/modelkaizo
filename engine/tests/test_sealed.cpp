// Encrypted files: what was written comes back, and nothing else ever does.
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <sstream>

#include "kv_store.h"
#include "turn_log.h"

using namespace mk;
namespace fs = std::filesystem;
static int bad = 0;
static void check(bool ok, const char* what) { std::printf("%s %s\n", ok ? "ok  " : "FAIL", what); bad += !ok; }
static std::string load(const std::string& p) { std::ifstream f(fs_path(p), std::ios::binary); std::stringstream s; s << f.rdbuf(); return s.str(); }
static void store(const std::string& p, const std::string& b) { std::ofstream f(fs_path(p), std::ios::binary); f.write(b.data(), (std::streamsize)b.size()); }
template <class F> static bool locked(F&& f) { try { f(); return false; } catch (const Locked&) { return true; } }

int main() {
    const std::string d = utf8(fs::temp_directory_path() / fs_path("mk-sealed-会話-" + std::to_string(std::random_device{}()))); fs::create_directories(fs_path(d)); std::mt19937 rng(3);
    {
        Secret s; for (int i = 0; i < 32; i++) s.b[i] = uint8_t(i);
        const Vault v(s, "1-1"), other(s, "1-2"); const size_t M = size_t(1) << 20; const auto some = [&](size_t n) { std::string r(n, 0); for (char& c : r) c = (char)rng(); return r; };
        const std::string f = d + "/f"; bool same = true, fresh = true, size = true, refused = true, whole = true;
        for (size_t n : {size_t(0), size_t(1), size_t(4000), M - 1, M, M + 1, 2 * M, 2 * M + 77}) {
            const std::string x = some(n); write_sealed(f, v, x); const std::string a = load(f); same &= read_sealed(f, v) == x; write_sealed(f, v, x); fresh &= load(f).substr(8) != a.substr(8); size &= a.size() == 40 + n + 16 * std::max<size_t>(1, (n + M - 1) / M);
            { SealedOut o(f, v); for (size_t i = 0; i < n;) { const size_t k = std::min<size_t>(n - i, rng() % 300000); o.put(x.data() + i, k); i += k; } o.done(); } same &= read_sealed(f, v) == x;
            for (int i = 0; i < 40; i++) {
                std::string b = a; const size_t k = i < 8 ? size_t(i) * 7 : rng() % b.size(); const char* how = "";
                switch (i % 4) { case 0: b[k] ^= char(1 << rng() % 8); how = "a bit"; break; case 1: b.resize(k); how = "cut off"; break; case 2: b += some(1 + rng() % 40); how = "longer"; break; default: if (b.size() < 2 * M) b.erase(k, 1); else { std::string p = b.substr(40, M + 16); b.replace(40, M + 16, b.substr(40 + M + 16, std::min(M + 16, b.size() - 40 - M - 16))); } how = "moved"; }
                store(f, b); if (b != a && !locked([&] { read_sealed(f, v); })) { refused = false; std::printf("     %zu bytes, %s\n", n, how); }
            }
            if (n > M) { store(f, a.substr(0, 40 + M + 16)); whole &= locked([&] { read_sealed(f, v); }); }  // ends with a whole piece
            store(f, a); fs::copy_file(fs_path(f), fs_path(d + "/g"), fs::copy_options::overwrite_existing); refused &= locked([&] { read_sealed(d + "/g", v); }) && locked([&] { read_sealed(f, other); }) && locked([&] { read_sealed(f, Vault()); });
        }
        check(same, "files come back as they were written"); check(fresh, "the same text is written differently each time"); check(size, "and is hardly longer"); check(refused, "damaged, moved or renamed files and other keys are refused"); check(whole, "a missing end is noticed");
        for (int i = 0; i < 300; i++) { std::string b = some(rng() % 200); if (i % 2 && b.size() > 8) std::memcpy(b.data(), "MKseal1\n", 8); store(f, b); refused &= locked([&] { read_sealed(f, v); }); } check(refused, "noise is refused");
        { SealedOut o(f, v); o.put("x", 1); } check(!fs::exists(fs_path(f + ".tmp")), "nothing remains of one that was not finished");
        reseal((write_sealed(f, v, "text"), f), v, d + "/h", other); store(d + "/p", "plain"); seal_plain(d + "/p", d + "/q", v); check(read_sealed(d + "/h", other) == "text" && read_sealed(d + "/q", v) == "plain", "from one key to another, and from none");
    }
    {   // The log of tokens: every place where writing can stop, and every damaged byte.
        const Vault v(Secret{{7}}, "2-2"), other(Secret{{8}}, "2-2"); const std::string f = d + "/tokens"; const std::vector<Turn> t = {{0, {1, 2, 3}, {9}}, {3, {4, 5}, {}}, {5, {}, {6, 7}}}; std::vector<size_t> ends{0};
        { TurnLog l(f, 5, v); l.read(); for (auto& x : t) { l.add(x); ends.push_back((size_t)fs::file_size(fs_path(f))); } } const std::string a = load(f); bool cut = true, bits = true, on = true;
        const auto first = [&](size_t n) { return std::vector<Turn>(t.begin(), t.begin() + n); }; check(TurnLog(f, 5, v).read() == t && TurnLog(f, 6, v).read().empty() && TurnLog(f, 5, other).read().empty(), "tokens come back, for the same model and key only");
#ifdef _WIN32
        if (!std::freopen("NUL", "w", stderr)) return 1;  // a message for each of them
#else
        if (!std::freopen("/dev/null", "w", stderr)) return 1;
#endif
        for (size_t k = 0; k < a.size(); k++) {
            size_t n = 0; while (n < 3 && ends[n + 1] <= k) n++;
            store(f, a.substr(0, k)); TurnLog l(f, 5, v); cut &= l.read() == first(n); l.add({t[n].from, {8}, {}}); auto want = first(n); want.push_back({t[n].from, {8}, {}}); on &= TurnLog(f, 5, v).read() == want;
            std::string b = a; b[k] ^= 1 << k % 8; store(f, b); bits &= TurnLog(f, 5, v).read() == first(k < 8 ? 0 : n);
        }
        { std::string b = a; b.erase(ends[1], ends[2] - ends[1]); store(f, b); bits &= TurnLog(f, 5, v).read() == first(1); }  // one is missing
        check(cut, "a log that was cut off is good up to there"); check(on, "and goes on from there"); check(bits, "the same if it is damaged");
    }
    {   // Attention memory: blocks that are read back one by one and in runs, records, gaps, and another key.
        const Vault v(Secret{{1}}, "3-3"), other(Secret{{2}}, "3-3"), third(Secret{{3}}, "4-4"); const std::string p = d + "/m"; constexpr int L = 3, S = 200; const auto value = [](int l, int s, int i) { return int8_t(l * 31 + s * 7 + i); };
        const auto right = [&](KvStore& k, int l, const std::vector<int>& s) { std::vector<const int8_t*> at(S); k.pin(l, s.data(), (int)s.size(), at.data()); bool ok = true; for (int x : s) for (int i = 0; i < KvStore::kBlock; i++) ok &= at[x][i] == value(l, x, i); k.unpin(l, s.data(), (int)s.size()); return ok; };
        std::vector<int> all, odd; for (int s = 0; s < S; s++) if (s < 90 || s > 120) { all.push_back(s); if (s % 2) odd.push_back(s); }
        const auto fill = [&](bool older) { KvStore k(L, S, 40, p, v, 4); if (older) k.unchecked(); for (int l = 0; l < L; l++) for (size_t i = 0; i < all.size(); i += 16) {
              const std::vector<int> s(all.begin() + i, all.begin() + std::min(all.size(), i + 16)); std::vector<BlockRecord> r(s.size());
              for (size_t j = 0; j < s.size(); j++) { int8_t* b = k.create(l, s[j]); for (int x = 0; x < KvStore::kBlock; x++) b[x] = value(l, s[j], x); std::memset(&r[j], s[j] + 1, kOlderRecord); r[j].sum = k.sum(l, s[j]); k.write(l, s[j]); k.put_records(l, s[j], &r[j], 1); }
              k.finish(l, s.data(), (int)s.size()); if (s.back() - s[0] == (int)s.size() - 1) k.put_records(l, s[0], r.data(), (int)r.size()); }
          k.sync(); };
        // told: whether anything was found to be damaged. The records come first, as they have the checksums of the blocks.
        bool told = false; const auto test = [&](const std::string& path, const Vault& key, bool older = false) { try {
            KvStore k(L, S, 40, path, key, 4); if (older) k.unchecked(); bool ok = true; const int E = k.extent(), n = 4; std::vector<uint8_t> raw; std::vector<BlockRecord> x(E); k.get_extents(0, n, raw); told = false;
            for (int e = 0; e < n * L; e++) { k.open_extent(0, e, raw, x.data()); for (int i = 0; i < E; i++) { const int s = e / L * E + i; const bool is = s < S && (s < 90 || s > 120); ok &= x[i].key[0] == (is ? int8_t(s + 1) : 0); if (is) told |= !k.trust(e % L, s, x[i]); } }
            for (int l = 0; l < L; l++) for (auto* w : {&all, &odd}) for (size_t i = 0; i < w->size(); i += 16) ok &= right(k, l, {w->begin() + i, w->begin() + std::min(w->size(), i + 16)});
            BlockRecord r; k.get_record(1, 77, r); ok &= r.key[5] == 78 && r.scale[3] == 78 * 257; k.get_record(1, 100, r); ok &= Units::empty(&r, sizeof r);
            return ok; } catch (const Spoiled&) { told = true; return false; } };
        fill(true); check(test(p, v, true) && !told, "attention memory of the older form comes back"); for (const char* e : {".kv", ".rec"}) fs::remove(fs_path(p + e));
        fill(false); check(test(p, v) && !told, "attention memory comes back"); check(!test(p, other) && told, "but not with another key");
        bool all_told = true; for (const char* e : {".kv", ".rec"}) {
            const std::string whole = load(p + e); std::vector<size_t> used; for (size_t i = 0; i < whole.size(); i++) if (whole[i]) used.push_back(i);
            for (int i = 0; i < 60; i++) { std::string b = whole; if (i < 50) b[used[rng() % used.size()]] ^= char(1 << i % 8); else b.resize(used[rng() % used.size()]); store(p + e, b); test(p, v); all_told &= told; } store(p + e, whole);
        }
        check(all_told && test(p, v), "one wrong bit in it, or a missing end, is told");
        for (const Memory& m : {Memory{".kv", KvStore::kBlock}, Memory{".rec", sizeof(BlockRecord)}}) { const Units a(v, m.end), b(third, m.end); copy_units(p + m.end, &a, d + "/n" + m.end, b, m.unit); }
        check(test(d + "/n", third) && !test(d + "/n", v), "and can be copied for another conversation");
    }
    std::error_code ec; fs::remove_all(fs_path(d), ec); std::printf(bad ? "%d checks failed\n" : "all passed\n", bad); return bad != 0;
}
