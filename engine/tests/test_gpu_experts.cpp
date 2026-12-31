// The experts on the graphics card: with few places and random passes, every pass must find what it needs there, byte for byte as in the file. Without
// a driver there is nothing to test (77).
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <numeric>
#include <random>
#include <set>

#include "gpu_long.h"
using namespace mk;
namespace fs = std::filesystem;
#include "gpu/words.inl"

namespace {
int bad = 0; void expect(bool ok, const std::string& what) { if (ok) return; std::printf("%s: NO\n", what.c_str()); bad++; }
template <class E, class F> std::string thrown(F f) { try { f(); } catch (const E& e) { return e.what(); } return ""; }
struct Kind { Fmt fmt; int rows, nc; };
// A model of nothing but experts; a layer without rows has none. random: so many bytes of each expert are not zero; the others take no space.
void make(const std::string& to, int count, const std::vector<Kind>& layers, uint64_t random) {
    PackLayout l; auto& d = l.dir; d.texts["architecture"] = "qwen3"; d.ints["layers"] = {(int64_t)layers.size()}; d.ints["expert_count"] = {count}; l.table(d.embed, G_Q8_0, 32, 4);
    for (size_t i = 0; i < layers.size(); i++) {
        const auto& k = layers[i]; if (!k.rows) { d.experts.resize(i + 1); continue; }
        PackMat m{}; m.fmt = k.fmt; m.rows = m.nr = k.rows; m.nc = k.nc; m.bytes = qmat_bytes(k.fmt, k.rows, k.nc); l.experts(int(i), std::vector<PackExperts>(count, PackExperts{0, {m, m, m}}));
    }
    l.settle(); PackWriter w(to, l, 1); std::mt19937 r(11); std::vector<uint32_t> x;
    if (random) for (auto& e : l.dir.experts) if (e.part[0].nc) { const uint64_t n = l.dir.expert_size(int(&e - l.dir.experts.data())); x.resize(n / 4); for (int i = 0; i < count; i++) { for (auto& v : x) v = r(); w.write(x.data(), std::min(n, random), e.off + i * n); } }
    w.finish();
}
using Ids = std::vector<uint32_t>;
GpuRun::Report report(const Ids& missing) {
    static GpuRun::Report r; r.stage = 1; r.count = (uint32_t)missing.size(); std::memcpy(r.missing, missing.data(), missing.size() * 4); return r;
}

class Test {
public:
    Test(Gpu& g, const std::string& path, int layers, float compact, uint64_t ram, uint64_t card, ThreadPool* pool, uint64_t ground = 0, uint64_t besides = 0, uint64_t instead = 0) : g(g), ws(path, compact, 2), layers(layers) {
        ws.load(ram, layers); c = std::make_unique<CardExperts>(g, ws, layers, card, pool, ground, besides, instead); file.open(path); shader = g.shader(k_try_experts, sizeof k_try_experts); want.resize(layers); uses.assign(size_t(layers) * 256, {});
        g.work((c->end() + size_t(layers) * 2 * kMost) * 4);
    }
    static Ids picks(const Ids& ids) { Ids r; for (size_t i = 0; i < ids.size(); i += 8) { r.insert(r.end(), &ids[i], &ids[i] + 8); r.insert(r.end(), 8, 0x3e000000u + uint32_t(i)); } return r; }  // with weights behind the numbers
    std::vector<uint8_t> in_file(int l, int id) { std::vector<uint8_t> b(ws.dir.expert_size(l)); file.read_at(b.data(), b.size(), ws.dir.experts[l].off + id * b.size()); return b; }
    uint32_t number(int l, int id) {
        if (want[l].empty()) for (int i = 0; i < ws.experts(); i++) { const auto b = in_file(l, i); uint32_t x = 1, w; for (size_t k = 0; k < b.size(); k += 4) std::memcpy(&w, &b[k], 4), x = x * 31 + w; want[l].push_back(x); }
        return want[l][id];
    }
    // One pass: ids[l] is what the tokens need of layer l. Returns 1 + how often it stopped.
    int pass(std::vector<Ids> ids, int tokens, bool report = false) {
        for (auto& x : ids) while (x.size() % 8) x.push_back(x[0]);
        run.clear(); int stops = 0; const uint32_t end = c->end();
        run.add({[&](uint32_t) { for (int l = 0; l < layers; l++) if (!ids[l].empty()) { auto* p = reinterpret_cast<uint32_t*>(g.there()) + at(l); std::memset(p, 0, 2 * kMost * 4); const auto x = picks(ids[l]); std::memcpy(p, x.data(), x.size() * 4); g.up(at(l) * 4, 2 * kMost * 4); } g.then(); }, {}});
        for (int l = 0; l < layers; l++) if (!ids[l].empty()) {
            run.add({[&, l](uint32_t stage) { c->look(l, stage, at(l), int(ids[l].size() / 8)); }, [&, l](const GpuRun::Report& r) {
                stops++;
                Ids missing; std::set<uint32_t> seen; for (uint32_t i : ids[l]) if (seen.insert(i).second && !c->holds(l, i)) missing.push_back(i);
                expect(r.count == missing.size() && !std::memcmp(r.missing, missing.data(), missing.size() * 4), "the report names each missing expert once"); most = std::max(most, r.count); const auto before = held(); c->supply(l, r); std::set<int> needed; for (int k = 0; k < l; k++) for (uint32_t i : ids[k]) needed.insert(k * 256 + int(i));
                for (uint32_t i : ids[l]) { expect(c->holds(l, i), "all are there after supply()"); }
                // What had to go was used less than what stayed, and nothing the pass has needed went while there was anything else.
                double gone = 0, stays = 1e300; bool early = false, other = false;
                for (int k : before) if (ws.dir.expert_size(k / 256) == ws.dir.expert_size(l) && !(k / 256 == l && seen.count(k % 256))) { const double w = (uses[k][0] + 0.3 * uses[k][1]) * (2 - double((k / 256 - l + layers) % layers) / layers); const bool still = c->holds(k / 256, k % 256), need = needed.count(k); if (!need) { if (still) stays = std::min(stays, w), other = true; else gone = std::max(gone, w); } else if (!still) early = true; }
                expect(gone <= stays * (1 + 1e-9), "the least used goes"); expect(!(early && other), "what the pass needs goes last");
            }});
            run.add({[&, l](uint32_t) { c->head(); for (auto& p : c->shelves(l)) { const uint32_t push[7] = {CardExperts::kTable + uint32_t(l) * 256, at(l), at(l) + kMost, p.at.at, p.first, p.end - p.first, uint32_t(ws.dir.expert_size(l) / 4)}; g.step(shader, {}, p.at.arena, push, sizeof push, (uint32_t)ids[l].size()); } g.then(); }, {}});
        }
        run.add({[&](uint32_t) { g.down(CardExperts::kTable * 4, (end - CardExperts::kTable + size_t(layers) * 2 * kMost) * 4); }, {}});
        run.run(); const auto* b = reinterpret_cast<const uint32_t*>(g.back()); std::vector<uint32_t> table(b + CardExperts::kTable, b + end); bool same = true, right = true;
        for (int l = 0; l < layers; l++) for (size_t i = 0; i < ids[l].size(); i++) right = right && b[at(l) + kMost + i] == number(l, ids[l][i]);
        expect(right, "the programs read the right experts"); std::set<std::pair<uint64_t, uint32_t>> places;
        for (int l = 0; l < layers; l++) for (int i = 0; i < 256; i++) if (const uint32_t p = table[l * 256 + i]; p || c->holds(l, i)) same = same && p && c->holds(l, i) && places.insert({ws.dir.expert_size(l), p}).second && p <= uint32_t(c->places(l));
        expect(same, "the table on the card is the one here, and no place has two experts"); last = std::move(table);
        for (int l = 0; l < layers; l++) if (!ids[l].empty()) { if (!report) c->used(l, picks(ids[l]).data(), int(ids[l].size() / 8)); std::set<uint32_t> once; for (uint32_t i : ids[l]) if (once.insert(i).second) for (double& u : uses[l * 256 + i]) u++; }
        if (report) c->used();
        c->done(); for (int i = 0; i < tokens; i++) ws.tick(); for (auto& [lately, often] : uses) lately *= std::exp(-tokens / 8.0), often *= std::exp(-tokens / 128.0);
        return 1 + stops;
    }
    void compare() {  // everything on the card with the file
        bool same = true; size_t n = 0; for (int l = 0; l < layers; l++) for (int i = 0; i < ws.experts(); i++) if (const uint32_t p = last[l * 256 + i]) for (auto& x : c->shelves(l)) if (p - 1 >= x.first && p - 1 < x.end) {
            const auto w = in_file(l, i); std::vector<uint8_t> h(w.size()); g.read({x.at.arena, x.at.at + (p - 1 - x.first) * uint32_t(w.size() / 4)}, h.data(), h.size()); same = same && h == w; n++;
        }
        expect(same && n == held().size(), "the bytes on the card are those of the file");
    }
    // Every expert in RAM, however it came there, is the one of the file, and none is still on its way. Returns how many there are.
    int in_ram() {
        int n = 0; bool same = true; for (int l = 0; l < layers; l++) if (ws.dir.experts[l].part[0].nc) for (int i = 0; i < ws.experts(); i++) if (ws.resident(l, i)) { n++; if (ws.hold(l, i)) { const auto w = in_file(l, i); same = same && !std::memcmp(ws.stored(l, i), w.data(), w.size()); ws.release(l, &i, 1); } }
        expect(same, "the bytes in RAM are those of the file"); return n;
    }
    std::vector<int> held() const { std::vector<int> r; for (int l = 0; l < layers; l++) for (int i = 0; i < ws.experts(); i++) if (c->holds(l, i)) r.push_back(l * 256 + i); return r; }
    uint32_t at(int l) const { return c->end() + uint32_t(l) * 2 * kMost; }
    static constexpr uint32_t kMost = 512;
    Gpu& g; WeightStore ws; File file; std::unique_ptr<CardExperts> c; GpuRun run{g}; int layers, shader; uint32_t most = 0; std::vector<uint32_t> last; std::vector<std::vector<uint32_t>> want; std::vector<std::array<double, 2>> uses;
};
Ids range(uint32_t a, uint32_t e) { Ids r; for (; a < e; a++) r.push_back(a); return r; }

// Few places, and between the passes the processor uses experts too.
void random_passes(const std::string& path, float compact, uint64_t card, ThreadPool* pool, bool plain = false) {
    std::string why; auto g = Gpu::open(0, 0, why, plain); Test t(*g, path, 5, compact, 14 << 20, card, pool); std::mt19937 r(5); int lists = 0; const int n = 150, E = t.ws.experts();
    for (int i = 0; i < n; i++) {
        std::vector<Ids> ids(5); const int tokens = i % 25 == 7 ? 16 : 1 + r() % 8;
        for (int l : {0, 1, 2, 4}) for (int k = 0; k < tokens * 8; k++) ids[l].push_back(i % 25 == 7 ? (k + i) % E : r() % 4 ? (r() % 40 + i / 30 * 20) % E : r() % E);
        if (i % 20 == 11) t.ws.set_aside(2 << 20); if (i % 20 == 14) t.ws.take_back();
        if (i % 3 == 1) ids[4].clear(); lists += t.pass(ids, tokens, i % 2); if (i % 30 == 0) t.compare(), t.in_ram();
        if (r() % 3 == 0) { const int l = int(r() % 3); int some[8]; for (int k = 0; k < 8; k++) some[k] = int((r() % (E / 8)) * 8 + k); for (int x : some) for (double& u : t.uses[(l == 1 ? 4 : l) * 256 + x]) u++; t.ws.acquire(l == 1 ? 4 : l, some, 8); t.ws.send(); for (int x : some) t.ws.wait(l == 1 ? 4 : l, x); t.ws.release(l == 1 ? 4 : l, some, 8); }
    }
    t.compare(); t.in_ram(); const auto& c = t.c->stats; expect(c.ram && c.disk && c.dropped, "from RAM and from the file");
    expect(c.back && c.back <= c.dropped && g->did.back == double(c.back) && plain == (c.back == c.back_copied), "back to RAM, straight into the cache if the card can");
    expect(plain == (t.c->stats.copied == t.c->stats.ram + t.c->stats.disk), "the card fetches out of the cache itself, if it can");
    std::printf("%d passes, places %d %d %d: %.1f stops each, %llu experts from RAM, %llu from the file, %llu copied, %llu dropped, %llu back to RAM, %llu of them copied\n", n, t.c->places(0), t.c->places(1), t.c->places(4), double(lists) / n - 1, (unsigned long long)t.c->stats.ram, (unsigned long long)t.c->stats.disk, (unsigned long long)t.c->stats.copied, (unsigned long long)t.c->stats.dropped, (unsigned long long)c.back, (unsigned long long)c.back_copied);
}

// What the card drops goes back to RAM while the SSD reads. If that goes wrong, no slot may ever show what did not come as a whole.
void back(const std::string& path, bool plain) {
    std::string why; const Ids none; const uint64_t one = WeightStore(path, 0, 1).dir.expert_size(0); const int kRam = 100;
    const auto start = [&](Gpu& g) { auto t = std::make_unique<Test>(g, path, 1, 0, kRam * one + (64 << 10), 128 * one, nullptr); t->pass({range(0, 128)}, 1); return t; };  // the card is full, and RAM has copies of the first ones
    auto g = Gpu::open(0, 0, why, plain); auto t = start(*g); auto& c = *t->c; const uint64_t ram = g->ram(); expect(c.places(0) == 128 && !c.stats.dropped, "a full card");
    t->pass({range(0, 120)}, 1); const uint64_t read = c.stats.disk; expect(t->pass({range(128, 136)}, 1) == 2 && c.stats.back == 8 && c.stats.disk == read + 8, "eight go back");
    for (int i = 120; i < 128; i++) expect(t->ws.resident(0, i) && !c.holds(0, i), "they lie in RAM now"); t->in_ram();
    expect(t->pass({range(120, 128)}, 1) == 2 && c.stats.disk == read + 8, "and need no reading"); expect(c.stats.back == 8, "with nothing to read at this stop none goes back"); t->compare();
    expect(g->ram() == ram && t->ws.cache_bytes() <= kRam * one + (64 << 10), "it takes no more memory");

    // The first that go up out of RAM are compared at the same stop: they must not lie in the way of what comes back. Until then nothing went straight, as a part of the cache was set aside.
    auto m = Gpu::open(0, 0, why, plain); Test w(*m, path, 1, 0, kRam * one + (64 << 10), 128 * one, nullptr); w.ws.set_aside(one); w.pass({range(0, 128)}, 1); w.pass({range(0, 120)}, 1); w.ws.take_back();
    int six[6]; std::iota(six, six + 6, 130); w.ws.acquire(0, six, 6); w.ws.send(); for (int i : six) w.ws.wait(0, i); w.ws.release(0, six, 6); expect(w.c->stats.copied == 128 && !w.c->stats.back, "nothing went straight");
    w.pass({range(128, 136)}, 1); expect(w.c->stats.ram == 6 && w.c->stats.back == 8 && w.c->stats.back_copied == (plain ? 8 : 0), "what goes up does not lie in the way of what comes back"); w.in_ram(); w.compare();

    auto h = Gpu::open(0, 0, why, plain); auto u = start(*h); u->pass({range(0, 120)}, 1); const int before = u->in_ram(); h->lose();  // between the reads and the list that takes them back
    expect(!thrown<GpuError>([&] { u->c->supply(0, report(range(128, 136))); }).empty(), "a lost card says so"); u->c->done(); for (int i = 120; i < 128; i++) expect(!u->ws.resident(0, i) && !u->ws.hold(0, i), "nothing that did not come is shown"); expect(u->in_ram() <= before && !u->c->stats.back, "and nothing counted");
    int ids[8]; std::iota(ids, ids + 8, 120); u->ws.acquire(0, ids, 8); u->ws.send(); for (int i : ids) u->ws.wait(0, i); u->ws.release(0, ids, 8); for (int i = 120; i < 128; i++) expect(u->ws.resident(0, i), "their slots serve again"); u->in_ram();

    auto k = Gpu::open(0, 0, why, plain); auto v = start(*k); auto& d = *v->c; const std::vector<uint8_t> wrong(one, 0x5a); const auto spoil = [&](int id) { const uint32_t p = v->last[id] - 1; const auto& s = d.shelves(0)[0]; k->write({s.at.arena, s.at.at + (p - s.first) * uint32_t(one / 4)}, wrong.data(), one); };
    v->pass({range(0, 120)}, 1); spoil(123); v->pass({range(128, 136)}, 1); expect(!d.stats.back && !v->ws.resident(0, 123), "other bytes than those of the file: none of them stays"); v->in_ram();
    Ids most = range(0, 104); for (uint32_t i : range(128, 136)) most.push_back(i); v->pass({most}, 1); v->pass({range(136, 152)}, 1); expect(plain ? !d.stats.back : d.stats.back && d.stats.back_copied == d.stats.back, "after that the other way, or none"); v->in_ram(); v->compare();
}

// How many go back, with times made up: the list and the SSD run side by side, and at every stop 6 would like to go back.
void pace() {
    WayBack w; std::mt19937 r(3); int late = 0; const auto stops = [&](int n, double bus, double ssd) {
        double sum = 0; late = 0; for (int i = 0; i < n; i++) {
            const size_t reads = 1 + r() % 4, up = r() % 4, most = w.most(reads, up), back = std::min<size_t>(most, 6); const double list = bus * double(up + back), disk = ssd * double(reads);
            w.moved(list, up + back); w.read(std::max(list, disk), reads, list > disk, back > 1 && back == most); if (i >= n / 2) sum += double(back), late += list > disk + 1e-12;
        }
        return sum / (n - n / 2);
    };
    expect(w.most(1, 3) == WayBack::kAll, "nothing measured yet: all"); expect(stops(200, 0.28e-3, 1.8e-3) == 6, "a slow SSD: all go back");
    const double slow = stops(200, 3e-3, 1.8e-3); expect(slow < 1.5, "a way back that has become slow: hardly any"); expect(stops(200, 0.28e-3, 1.8e-3) == 6, "and all again when it is fast");
    const double some = stops(400, 0.28e-3, 0.65e-3); expect(some > 1.5 && some < 5, "a fast SSD: some"); std::printf("back at a stop: 6 of 6, %.1f with a slow bus, %.1f with a fast SSD, %d of 200 of these waited for\n", slow, some, late);
    w.moved(1, 1); expect(w.most(4, 0) == 1, "one time that is far off"); expect(stops(200, 0.28e-3, 1.8e-3) == 6, "is forgotten"); w.read(1e-9, 1, true, true); expect(w.most(4, 0) == 1 && stops(200, 0.28e-3, 1.8e-3) == 6, "and so is one of the SSD");
    WayBack x; x.moved(1, 1); x.read(1e-6, 1, false, false); w = x; expect(w.most(4, 0) == 1 && stops(200, 0.28e-3, 1.8e-3) == 6, "also if it was the first");
}

void rules(const std::string& path, ThreadPool* pool) {
    std::string why; auto g = Gpu::open(0, 0, why); Test t(*g, path, 5, 0, 14 << 20, 1 << 30, pool); auto& c = *t.c; const Ids none; const int E = t.ws.experts();
    expect(c.places(0) == 2 * E && c.places(1) == E && c.shelves(0)[0].at.arena == c.shelves(4)[0].at.arena, "room for all in one arena");
    Ids twice; for (int i = 0; i < 160; i++) twice.push_back(uint32_t(i * 7 % 20)); expect(t.pass({twice, none, none, none, none}, 20) == 2 && t.most == 20, "repeated ids"); expect(t.pass({twice, none, none, none, none}, 20) == 1, "the table survives");
    expect(t.pass({none, range(0, 160), none, none, range(0, 128)}, 16) == 3, "more than the stage holds"); g->work(8 << 20); expect(t.pass({twice, range(0, 160), none, none, range(3, 9)}, 1) == 1, "the table comes again when the room for vectors is a new one");
    std::memset(g->there(), 0, c.end() * 4); g->overwrite(); g->begin(); g->up(0, c.end() * 4); g->run(); expect(t.pass({twice, range(0, 160), none, none, range(3, 9)}, 1) == 1, "and when somebody wrote over it");
    c.supply(2, report(range(0, 9))); c.supply(2, report(range(20, 30))); expect(t.pass({none, none, range(0, 9), none, none}, 1) == 1, "two of them without a list between"); t.compare();
    expect(!thrown<GpuError>([&] { c.supply(0, report({1})); }).empty() && !thrown<GpuError>([&] { c.supply(0, report({160})); }).empty(), "a report that makes no sense");
    expect(c.stats.dropped == 0, "nothing goes while there is room");

    auto h = Gpu::open(0, 0, why); const uint64_t least = 128 * (t.ws.dir.expert_size(0) + t.ws.dir.expert_size(1) + t.ws.dir.expert_size(4)); expect(thrown<GpuError>([&] { CardExperts x(*h, t.ws, 5, least - 1); }).find("needs at least") != std::string::npos, "a card that is too small");
    Test s(*h, path, 5, 0, 14 << 20, least, pool); expect(s.c->places(0) == 128 && s.c->places(1) == 128, "just enough"); expect(thrown<GpuError>([&] { s.pass({none, range(0, 129), none, none, none}, 17); }).find("a pass needs 129") != std::string::npos, "a pass that is too large"); s.c->done(); s.most = 0;
    s.pass({range(0, 100), none, none, none, none}, 0); s.pass({range(0, 100), none, none, none, none}, 0); s.pass({none, none, range(0, 128), none, none}, 0);
    expect(s.most == 128, "128 missing"); expect(s.held().size() == 128 && s.c->stats.dropped == 100, "one layer takes the place of another"); for (auto& x : s.held()) expect(x / 256 == 2, "only the last layer");
    // In RAM what lies on the card goes first: eight copies make room for eight others.
    auto k = Gpu::open(0, 0, why); Test u(*k, path, 1, 0, 128 * t.ws.dir.expert_size(0) + (64 << 10), 1 << 30, pool); std::vector<int> ids; for (int i = 0; i < E; i++) { ids.push_back(i); if (u.ws.turns(0, ids).size() > 2) { ids.pop_back(); break; } } const int slots = (int)ids.size(); expect(slots < E - 8, "RAM for a part of them");
    u.ws.acquire(0, ids.data(), slots); u.ws.send(); for (int i : ids) u.ws.wait(0, i); u.ws.release(0, ids.data(), slots); u.pass({range(40, 48)}, 1); expect(u.c->stats.ram == 8 && !u.c->stats.disk, "from RAM");
    int more[8]; for (int i = 0; i < 8; i++) more[i] = slots + i; u.ws.acquire(0, more, 8); u.ws.send(); for (int i : more) u.ws.wait(0, i); u.ws.release(0, more, 8);
    for (int i = 0; i < slots + 8; i++) expect(u.ws.resident(0, i) == (i < 40 || i >= 48), "a copy goes first");
    // A place that cannot be read: an error, and the table names nothing that did not come.
    auto& off = u.ws.dir.experts[0].off; const uint64_t right = off; off = uint64_t(1) << 63; std::fprintf(stderr, "(two reads fail now)\n"); expect(!thrown<std::runtime_error>([&] { u.c->supply(0, report({150, 151})); }).empty() && !u.c->holds(0, 150) && !u.c->holds(0, 151), "a read that fails"); u.c->done(); off = right;
    expect(u.pass({range(40, 48)}, 1) == 1 && u.pass({range(140, 160)}, 1) == 2, "goes on after it"); u.compare();
    // The same while those out of RAM are on their way or there: these stay, and the table names no other.
    Ids mixed; for (int i = 0; i < slots && mixed.size() < 6; i++) if (u.ws.resident(0, i) && !u.c->holds(0, i)) mixed.push_back(i); const size_t near = mixed.size(); expect(near == 6, "six in RAM"); for (uint32_t i = 0; mixed.size() < 9; i++) if (!u.ws.resident(0, int(i)) && !u.c->holds(0, int(i))) mixed.push_back(i);
    off = uint64_t(1) << 63; const auto lists = k->did.lists; std::fprintf(stderr, "(three reads fail now)\n"); expect(!thrown<std::runtime_error>([&] { u.c->supply(0, report(mixed)); }).empty(), "a read that fails after others went up"); u.c->done(); off = right;
    expect(k->did.lists == lists + 1, "those out of RAM have a list of their own"); for (size_t i = 0; i < mixed.size(); i++) expect(u.c->holds(0, mixed[i]) == (i < near), "only what came is named");
    expect(u.pass({Ids(mixed.begin(), mixed.begin() + near)}, 1) == 1 && u.pass({mixed}, 2) == 2, "and goes on after that"); u.compare();
}

// Room that something else needs only later: it holds experts until then, and again when nobody needs it any more.
void lends(const std::string& path, ThreadPool* pool) {
    std::string why; auto g = Gpu::open(0, 0, why); const uint64_t ground = 1000000; const uint64_t one = WeightStore(path, 0, 1).dir.expert_size(0); Test t(*g, path, 1, 0, 14 << 20, 140 * one, pool, ground); auto& c = *t.c; const int all = c.places(0), lent = c.lent();
    expect(c.ground() && lent == int((ground + one - 1) / one) && c.open() == all && all - lent >= 128, "places in the ground"); const auto words = c.ground(); std::mt19937 r(5);
    const auto passes = [&](int n) { for (int i = 0; i < n; i++) { Ids ids; for (int k = 0; k < 64; k++) ids.push_back(r() % t.ws.experts()); t.pass({ids}, 8); } t.compare(); }; passes(8);
    for (const uint64_t used : {uint64_t(1), one, one + 1, ground / 2, ground, ground / 3, uint64_t(0)}) {
        c.need({{0, used}}); const int closed = int((used + one - 1) / one); expect(c.open() == all - closed, "so many places are closed"); std::vector<uint8_t> mine(used, 0xa5), is(used); if (used) g->write(*words, mine.data(), used / 4 * 4);
        passes(8); if (used >= 4) { g->read(*words, is.data(), used / 4 * 4); expect(std::equal(is.begin(), is.begin() + long(used / 4 * 4), mine.begin()), "nothing is written over what is needed"); }
    }
    // A long text wants all of them: so many of its tokens at a time that what they chose fits into the places that are open.
    c.need({{0, ground}}); { LongExperts many(c, t.ws, 1); const int n = t.ws.experts() / 8; std::vector<uint32_t> picks(size_t(n) * 16); for (int i = 0; i < n * 8; i++) picks[size_t(i / 8 * 16 + i % 8)] = uint32_t(i); int at = 0, times = 0;
      for (; at < n; times++) { const int k = many.bring(0, &picks[size_t(at) * 16], n - at); expect(k > 0, "not one token fits"); if (k <= 0) break; for (int i = at * 8; i < (at + k) * 8; i++) expect(c.holds(0, i), "what a long text wants is there"); at += k; }
      expect(times > 1, "in turns"); c.done(); many.done(n); t.pass({range(0, 64)}, 8); t.compare(); } c.need({});
    // An aside lies there too, between passes; the attention memory keeps its own.
    { auto m = Gpu::open(0, 0, why); const uint64_t more = 40 * one; Test v(*m, path, 1, 0, 14 << 20, 140 * one, pool, align_up(ground, kPage), more); auto& d = *v.c; const int places = d.open(); std::vector<uint8_t> mine(ground / 2, 0xa5), is(mine);
      d.need({{0, mine.size()}}); m->write(*d.ground(), mine.data(), mine.size()); const int open = d.open(); expect(v.c->places(0) == places && d.lent() >= 88, "both hold experts");
      for (int i = 0; i < 6; i++) {
          std::vector<Ids> ids(1); for (int k = 0; k < 64; k++) ids[0].push_back(r() % v.ws.experts()); v.pass(ids, 8); const uint64_t left = m->left(); const size_t n = (i % 3 + 1) * 6 * one;
          { Gpu::Aside a(*m, n, n, n, {n}); expect(m->left() == left && d.open() < open - 2 * int(n / one) + 2, "an aside takes places, not memory"); std::memset(m->there(), 0x5a + i, n); m->begin(); m->up(0, n); m->up_to(a.more(0), 0, n); m->then(); m->down(0, n); m->run(); expect(m->back()[0] == 0x5a + i && !std::memcmp(m->back(), m->back() + 1, n - 1), "what is written there"); }
          expect(d.open() == open, "and gives them back"); v.pass(ids, 8); v.compare();
      }
      { const uint64_t left = m->left(); Gpu::Aside a(*m, more + one, 4096, 4096); expect(m->left() < left && d.open() == open, "a larger one has its own memory"); }
      { Gpu::Aside a(*m, one, 4096, 4096); const int less = d.open(); { Gpu::Aside b(*m, one, 4096, 4096); expect(d.open() == less, "one at a time"); } expect(d.open() == less, "and it stays with the first one"); }
      m->read(*d.ground(), is.data(), is.size()); expect(is == mine, "the attention memory is not touched"); }
    // If it cannot be lent, as there is room for all or as it is more than the card gives at once, so much stays free.
    for (const bool all : {true, false}) { auto m = Gpu::open(0, 0, why); const uint64_t spare = align_up(30 * one, kPage), room = all ? align_up(uint64_t(t.ws.experts()) * one, kPage) + spare : 140 * one + spare, much = all ? kPage : m->widest(), left = m->left(); Test v(*m, path, 1, 0, 14 << 20, room, pool, kPage, much, spare); expect(!m->lends && (!all || !v.c->lent()), "nothing is lent for that"); expect(left - m->left() <= room - spare + (uint64_t(4) << 20), "room stays free instead"); }
    // Experts of several sizes: the two largest pools share the ground, and every pool keeps what it has without it.
    { auto k = Gpu::open(0, 0, why); uint64_t each = 0; { WeightStore w(path, 0, 1); for (int l : {0, 1, 4}) each += w.dir.expert_size(l); } const uint64_t room = 150 * each, more = align_up(20 * each, kPage);
      std::vector<int> least; { auto m = Gpu::open(0, 0, why); least = Test(*m, path, 5, 0, 60 << 20, room, pool).c->pools(); }
      Test v(*k, path, 5, 0, 60 << 20, room, pool, more); auto& d = *v.c; const auto pools = d.pools(); int own = 0, both = 0; expect(d.ground().has_value(), "a ground for several sizes"); for (size_t i = 0; i < pools.size(); i++) own += least[i], both += pools[i] > least[i] + 3;
      expect(both == 2 && d.open() >= own + 20, "two of them have places there"); std::map<int, std::vector<std::pair<uint64_t, uint64_t>>> lie; for (int l : {0, 1, 4}) for (auto& x : d.shelves(l)) lie[x.at.arena].push_back({uint64_t(x.at.at) * 4, uint64_t(x.at.at) * 4 + (x.end - x.first) * v.ws.dir.expert_size(l)});
      for (auto& [a, s] : lie) { std::sort(s.begin(), s.end()); for (size_t i = 1; i < s.size(); i++) expect(s[i].first >= s[i - 1].second, "no shelf lies in another"); }
      for (const uint64_t used : {uint64_t(4), more / 3 / 4 * 4, more, more / 2 / 4 * 4, uint64_t(0)}) {
          d.need({{0, used / 2 / 4 * 4}, {more - used / 2 / 4 * 4, more}}); if (used == more) expect(d.open() >= own - 2, "with all of it in use each has what it has without");
          const std::vector<uint8_t> mine(used / 2 / 4 * 4, 0xa5); const Gpu::Block at = *d.ground(), end{at.arena, at.at + uint32_t((more - mine.size()) / 4)}; for (const auto& b : {at, end}) if (!mine.empty()) k->write(b, mine.data(), mine.size());
          for (int i = 0; i < 4; i++) { std::vector<Ids> ids(5); for (int l : {0, 1, 4}) for (int j = 0; j < 64; j++) ids[size_t(l)].push_back(r() % v.ws.experts()); v.pass(ids, 8); }
          v.compare(); std::vector<uint8_t> is(mine.size()); for (const auto& b : {at, end}) if (!mine.empty()) { k->read(b, is.data(), is.size()); expect(is == mine, "nor in one of several sizes"); }
      } }
    auto h = Gpu::open(0, 0, why); Test u(*h, path, 1, 0, 14 << 20, 1 << 30, pool, ground); expect(!u.c->ground() && !u.c->lent(), "nothing to lend to if all have a place");
    std::printf("%d places, %d of them in room that is needed later\n", all, lent);
}

// More than one arena, of which each has whole experts, and every size as few of them as it can.
void arenas(const std::string& path) {
    std::string why; auto g = Gpu::open(0, 0, why); const uint64_t widest = std::min<uint64_t>(g->widest(), 1 << 30), all = 2 * widest - (8 << 20); if (g->widest() > uint64_t(1) << 28) { std::printf("one arena is as large as the test\n"); return; }
    Test t(*g, path, 6, 0, 200 << 20, all, nullptr); std::mt19937 r(3); size_t parts = 0; std::map<int, uint64_t> end; uint64_t held = 0; std::printf("%.0f MB in arenas of %.0f:", all / 1e6, widest / 1e6);
    for (int l : {0, 4, 5}) { std::printf("  %d places", t.c->places(l)); uint32_t next = 0; for (auto& p : t.c->shelves(l)) { const uint64_t b = (p.end - p.first) * t.ws.dir.expert_size(l), from = uint64_t(p.at.at) * 4; expect(p.first == next && from >= end[p.at.arena] && from + b <= widest, "an arena"); end[p.at.arena] = from + b; held += b; parts++; next = p.end; std::printf(" [%d: %u-%u]", p.at.arena, p.first, p.end); } expect(next == uint32_t(t.c->places(l)), "the places of a pool"); }
    std::printf("\n"); expect(end.size() == 2 && parts <= 4 && held <= all && held > all - (8 << 20), "few and full arenas");
    for (int i = 0; i < 12; i++) { std::vector<Ids> ids(6); for (int l = 0; l < 6; l++) for (int k = 0; k < 64; k++) ids[l].push_back(r() % 240); t.pass(ids, 8); }
    t.compare(); expect(t.c->stats.dropped, "more than the places");
}

// What supply() itself takes of the processor when all comes from RAM.
void measure(const std::string& path, const char* name, ThreadPool* pool) {
    std::string why; WeightStore ws(path, 0, 2); const uint64_t bytes = ws.dir.expert_size(0); const int E = ws.experts(); ws.load(bytes * E + (4 << 20), 1);
    std::printf("supply() from RAM, %s, %.2f MB each:", name, bytes / 1e6);
    for (int n : {1, 8, 32}) {
        double best = 1e9, wall = 1e9;
        for (int i = 0; i < 5; i++) {
            auto g = Gpu::open(0, 0, why);  // each time anew, as nothing gives back what the experts lie in
            CardExperts c(*g, ws, 1, bytes * E, pool); std::vector<int> ids(n); for (int k = 0; k < n; k++) ids[k] = k; ws.acquire(0, ids.data(), n); ws.send(); for (int k : ids) ws.wait(0, k); ws.release(0, ids.data(), n);
            const auto r = report(range(0, n)); const std::clock_t a = std::clock(); const double t = now_s(); c.supply(0, r); wall = std::min(wall, now_s() - t); best = std::min(best, double(std::clock() - a) / CLOCKS_PER_SEC); expect(c.stats.ram == uint64_t(n), "all from RAM");
        }
        std::printf("  %d: %.3f ms of processor time, %.3f ms", n, best * 1e3, wall * 1e3);
    }
    std::printf("\n");
}
}  // namespace

int main() {
    std::string why; if (!Gpu::open(0, 0, why)) { std::printf("%s\n", why.c_str()); return 77; }
    const fs::path dir = fs::temp_directory_path() / ("mk_gpu_experts_" + std::to_string(std::random_device{}())); fs::create_directories(dir); struct Away { fs::path p; ~Away() { std::error_code e; fs::remove_all(p, e); } } away{dir};
    ThreadPool pool(4); const std::string small = utf8(dir / "small.mkp"), large = utf8(dir / "large.mkp");
    try {
        make(small, 160, {{Fmt::K6, 32, 256}, {Fmt::K5, 48, 256}, {Fmt::K6, 32, 256}, {Fmt::K6, 0, 0}, {Fmt::D3, 16, 256}}, ~uint64_t(0)); const uint64_t least = 128 * (24576 + 28672 + 8192);
        random_passes(small, 0, least, &pool); random_passes(small, 1, least + (2 << 20), nullptr); random_passes(small, 0, least, &pool, true); rules(small, &pool); lends(small, &pool); pace(); back(small, false); back(small, true);
        make(large, 240, {{Fmt::K6, 128, 1024}, {Fmt::K6, 128, 1024}, {Fmt::K6, 128, 1024}, {Fmt::K6, 128, 1024}, {Fmt::K5, 128, 1024}, {Fmt::B8, 16, 1024}}, 4096); arenas(large); fs::remove(large);
        measure(small, "small ones", &pool); make(large, 48, {{Fmt::K6, 512, 2048}}, 0); measure(large, "one thread", nullptr); measure(large, "4 threads", &pool);
    } catch (const std::exception& e) { std::printf("%s\n", e.what()); bad++; }
    std::printf("%s\n", bad ? "FAILED" : "ok"); return bad != 0;
}
