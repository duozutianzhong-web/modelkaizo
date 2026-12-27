#include "block_memory.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>
#include <numeric>
#include <random>
#include <stdexcept>

#include "state_file.h"

namespace mk {

bool BlockState::sound() const {
    bool ok = mem_len <= capacity && (int64_t)evicted.size() * 4 + mem_len == len();
    for (size_t b = 0; b < slots.size(); b++) ok = ok && pos[slots[b]] == (int)b && (!b || origin[slots[b]] > origin[slots[b - 1]]);
    return ok;
}

uint64_t BlockModel::block_bytes(int layers) const {
    // By layer and block: the scales, the key and its scale, where the block is in RAM, its checksum. By block: its places in the lists of BlockState.
    const uint64_t blocks = align_up(opt.context, 64) / 4; return blocks * (layers * (32 + ix_.dim + 4 + 4 + 4) + 5 * 4) + std::min<uint64_t>(opt.kv_ram, blocks * layers * KvStore::kBlock);
}
void BlockModel::init_blocks(BlockState& s, int layers, const std::string& kv_path, const Vault& v) const {
    s.key = ix_.dim; s.capacity = align_up(opt.context, 64); const size_t blocks = s.capacity / 4;
    for (int l = 0; l < layers; l++) {
        BlockState::Attn a; a.scale.reset(blocks * 16 * 2); a.index.reset(blocks * ix_.dim); a.index_scale.reset(blocks * 4);
        a.raw.resize(size_t(2 * kChunk) * ix_.raw); touch(a.scale); touch(a.index); touch(a.index_scale); s.attn.push_back(std::move(a));
    }
    s.pos.assign(blocks, -1); s.origin.assign(blocks, 0); s.use.assign(blocks, 0); s.slots.reserve(blocks);
    for (int i = (int)blocks - 1; i >= 0; i--) s.free_slots.push_back(i);
    s.kv = std::make_unique<KvStore>(layers, (int)blocks, kv_path.empty() ? SIZE_MAX : opt.kv_ram / KvStore::kBlock, kv_path, v, 32);
    // Most conversations never fill it, so until then it holds experts.
    for (auto& a : s.attn) { a.of_scale.lend(ws, a.scale.p, a.scale.n); a.of_index.lend(ws, a.index.p, a.index.n); }  // first: it stays unused the longest
    BlockState::Lent kv; kv.lend(ws, s.kv->ram(), std::min<uint64_t>(s.kv->ram_bytes(), opt.kv_ram));
    s.kv->lend([kv](const uint8_t* end, bool over) mutable { kv.claim(end, over); });
}
void BlockState::reach(int n, bool over) {
    if (n <= high && !over) return;
    high = std::max(high, n); const size_t last = align_up(high, 16);  // keys lie in groups of 16
    for (auto& a : attn) { a.of_index.claim(a.index.p + last * key, over); a.of_scale.claim(a.scale.p + last * 32, over); }
}
void BlockModel::copy_blocks(BlockState& s, BlockState& to) const {
    to.tokens = s.tokens; to.older_notes = s.older_notes; to.mem_len = s.mem_len; to.pictures = s.pictures; to.met = s.met; to.batch = s.batch;
    to.slots = s.slots; to.pos = s.pos; to.origin = s.origin; to.use = s.use; to.free_slots = s.free_slots; to.evicted = s.evicted; to.reach(s.high);
    const size_t used = align_up(s.high, 16); const int all = (int)s.slots.size(), whole = int(s.mem_len / 4), most = (int)std::clamp<size_t>(s.kv->ram_blocks() / 2, 1, 1024); std::vector<const int8_t*> at(s.pos.size());
    for (int l = 0; l < (int)s.attn.size(); l++) {
        auto &a = s.attn[l], &b = to.attn[l]; b.raw = a.raw; b.open_from = a.open_from;
        std::memcpy(b.scale.p, a.scale.p, used * 32); std::memcpy(b.index.p, a.index.p, used * ix_.dim); std::memcpy(b.index_scale.p, a.index_scale.p, used * 4);
        for (int i = 0, n; i < all; i += n) {
            n = std::min(most, all - i); const int* v = &s.slots[i]; s.kv->pin(l, v, n, at.data());
            for (int j = 0; j < n; j++) { std::memcpy(to.kv->create(l, v[j]), at[v[j]], KvStore::kBlock); if (i + j < whole) { BlockRecord r; s.kv->get_record(l, v[j], r); to.kv->put_records(l, v[j], &r, 1); } }
            s.kv->unpin(l, v, n); to.kv->finish(l, v, std::clamp(whole - i, 0, n));
        }
    }
}
// Gives n new tokens their slots. May drop old blocks, so mem_len can shrink.
void BlockModel::add_blocks(BlockState& s, int n) {
    make_room(s, int((s.mem_len + n + 3) / 4 - (int64_t)s.slots.size()));
    const int64_t P = s.mem_len;
    for (int64_t b = (int64_t)s.slots.size(); b <= (P + n - 1) / 4; b++) {
        const int v = s.free_slots.back(); s.free_slots.pop_back(); s.slots.push_back(v); s.pos[v] = (int)b; s.use[v] = 0; s.reach(v + 1);
        s.origin[v] = int32_t((s.len() + b * 4 - P) / 4); for (auto& a : s.attn) { a.index_scale.as<float>()[v] = 0; std::memset(a.scale.p + size_t(v) * 32, 0, 32); }
    }
    s.batch = n;
}
// The first n of the latest tokens stay, the rest are undone.
void BlockModel::accept_blocks(BlockState& s, int n) {
    for (auto [p, v] : s.looked) if (p < s.mem_len + n) s.use[v] += 1;
    s.looked.clear();
    s.mem_len += n; const int64_t keep = (s.mem_len + 3) / 4, done = s.mem_len / 4;
    for (int l = 0; l < (int)s.attn.size(); l++) {
        auto& a = s.attn[l]; if (done > a.open_from) { s.kv->finish(l, &s.slots[a.open_from], int(done - a.open_from)); a.open_from = done; }
        for (int64_t b = keep; b < (int64_t)s.slots.size(); b++) s.kv->discard(l, s.slots[b]);
        for (int64_t b = done; b < (int64_t)s.slots.size(); b++) a.index_scale.as<float>()[s.slots[b]] = 0;
    }
    while ((int64_t)s.slots.size() > keep) { const int v = s.slots.back(); s.slots.pop_back(); s.pos[v] = -1; s.free_slots.push_back(v); }
    s.tokens.insert(s.tokens.end(), s.fresh.begin(), s.fresh.begin() + n); s.fresh.clear();
}

void BlockModel::index_put(BlockState::Attn& a, int slot, const BlockRecord& r, int64_t block) const {
    alignas(64) float m[128]; int8_t t[128]; const float s = half_to_float(r.key_scale); const int xd = ix_.dim;
    for (int i = 0; i < xd; i++) m[i] = r.key[i] * s;
    place(m, block); a.index_scale.as<float>()[slot] = half_to_float(quantize8(m, xd, t));
    uint8_t* g = a.index.p + size_t(slot / 16) * 16 * xd; for (int i = 0; i < xd; i++) g[(i / 4) * 64 + (slot % 16) * 4 + (i & 3)] = uint8_t(t[i] + 128);
}
// Recomputes everything derived from the block records: after loading, or after positions have moved.
void BlockModel::rebuild_index(BlockState& s) {
    const int64_t done = s.mem_len / 4; const int layers = (int)s.attn.size(); std::vector<int32_t> slot;  // of the complete blocks, by place on disk
    for (int v = 0; v < s.high; v++)
        if (s.pos[v] >= 0 && s.pos[v] < done) { const size_t p = s.kv->place(v); if (slot.size() <= p) slot.resize(p + 1, -1); slot[p] = v; }
        else for (auto& a : s.attn) a.index_scale.as<float>()[v] = 0;
    const int size = s.kv->extent(), most = 1024 / size; const int extents = int((slot.size() + size - 1) / size); std::vector<uint8_t> read; std::atomic<bool> bad{false}; slot.resize(size_t(extents) * size, -1);
    for (int from = 0; from < extents; from += most) {
        const int n = std::min(most, extents - from); s.kv->get_extents(from, n, read);
        pool.dynamic(n * layers, 1, [&](int x, int e) { std::vector<BlockRecord> r(size); for (; x < e; x++) { s.kv->open_extent(from, x, read, r.data()); for (int i = 0; i < size; i++) if (const int v = slot[size_t(from + x / layers) * size + i]; v >= 0) {
            auto& a = s.attn[x % layers]; const BlockRecord& b = r[i]; if (!s.kv->trust(x % layers, v, b)) bad = true; std::memcpy(a.scale.as<uint16_t>() + size_t(v) * 16, b.scale, 32); index_put(a, v, b, s.pos[v]);
        } } });
    }
    if (bad) throw Spoiled("the index of the attention memory on disk is damaged");
}
// Frees at least `blocks` slots by dropping the blocks recent tokens looked at least, not the oldest ones.
void BlockModel::make_room(BlockState& s, int blocks) {
    if ((int)s.free_slots.size() >= blocks) return;
    const int64_t total = s.mem_len / 4; const int want = std::max<int>(blocks, int(s.capacity / 4 / 16));
    const int64_t first = std::min<int64_t>(64, total / 16), last = total - total / 8;  // the opening and the latest part always stay
    if (last - first < want) throw std::runtime_error("the attention memory is too small for this much input at once");
    std::vector<int32_t> cand(s.slots.begin() + first, s.slots.begin() + last);
    std::nth_element(cand.begin(), cand.begin() + want - 1, cand.end(), [&](int a, int b) { return s.use[a] != s.use[b] ? s.use[a] < s.use[b] : s.pos[a] < s.pos[b]; });
    std::vector<int> moved(cand.begin(), cand.begin() + want); std::sort(moved.begin(), moved.end()); if (const int64_t n = s.kv->move(moved, s.len()); n && s.before_eviction) s.before_eviction(n);
    std::vector<int32_t> gone;
    for (int i = 0; i < want; i++) { const int v = cand[i]; gone.push_back(s.origin[v]); s.pos[v] = -1; s.use[v] = 0; s.free_slots.push_back(v); for (int l = 0; l < (int)s.attn.size(); l++) { s.kv->discard(l, v); s.attn[l].index_scale.as<float>()[v] = 0; } }
    std::sort(gone.begin(), gone.end()); s.evicted.insert(s.evicted.end(), gone.begin(), gone.end());
    std::sort(s.free_slots.begin(), s.free_slots.end(), std::greater<>());
    s.slots.erase(std::remove_if(s.slots.begin(), s.slots.end(), [&](int v) { return s.pos[v] < 0; }), s.slots.end());
    for (size_t i = 0; i < s.slots.size(); i++) s.pos[s.slots[i]] = (int)i;
    for (float& u : s.use) u *= 0.5f;
    s.mem_len -= int64_t(want) * 4; for (auto& a : s.attn) a.open_from = s.mem_len / 4;
    rebuild_index(s);
}

// The best-scoring complete blocks for each token. Every block is scored; tiles keep the index in cache across tokens.
void BlockModel::select(BlockState& s, int al, int64_t P, const int8_t* qi, const float* qs, int n, std::vector<std::vector<int>>& out, int64_t limit_blocks) {
    auto blocks = [&](int t) { return std::min<int64_t>((P + t + 1) / 4, limit_blocks); };
    auto& a = s.attn[al]; auto& store = *s.kv; const int xh = ix_.heads, xd = ix_.dim, top = ix_.top, tile = 128;  // tile in groups of 16 blocks
    std::vector<int> todo; for (int t = 0; t < n; t++) { out[t].clear(); const int64_t nb = blocks(t); if (nb > top) todo.push_back(t); else out[t].assign(s.slots.begin(), s.slots.begin() + nb); }
    if (todo.empty()) return;
    struct Hit { float score; int slot; };
    auto better = [&](const Hit& x, const Hit& y) { return x.score != y.score ? x.score > y.score : s.pos[x.slot] < s.pos[y.slot]; };
    const int threads = pool.size(), groups = (s.high + 15) / 16, full = 2 * top; auto* keys = a.index.p; auto* scales = a.index_scale.as<float>();
    auto score = [&](int t, int g, int m, float* sc) { K.index_scan(qi + size_t(t) * xh * xd, qs + size_t(t) * xh, xh, xd, keys + size_t(g) * 16 * xd, scales + size_t(g) * 16, m, sc); };
    // A thread's top-th best score is a limit that the choice cannot fall below, so blocks under it need no further thought.
    std::vector<std::atomic<float>> limit(n); for (int t : todo) limit[t] = -INFINITY;
    // With few tokens at hand, blocks that will most likely be chosen are read from disk while the scan goes on: each thread
    // looks at tiles from everywhere, so the best of what it has seen so far tell where the choice will end.
    const int tiles = (groups + tile - 1) / tile; const bool early = store.on_disk() && n < 2 * threads && tiles > 2 * threads;
    int stride = early ? int(tiles * 0.618) | 1 : 1; while (std::gcd(stride, tiles) > 1) stride += 2;
    std::vector<std::vector<Hit>> hits(size_t(threads) * n); std::atomic<int> next{0}; std::vector<int> found; std::mutex m;
    pool.share([&](int th) {
        alignas(64) float sc[tile * 16]; int idx[tile * 16 + 16], seen = 0; std::vector<int> want; std::vector<float> f; std::vector<float> asked(n, INFINITY);
        for (int i; (i = next.fetch_add(1)) < tiles;) {
            const int g = int(int64_t(i) * stride % tiles) * tile, m1 = std::min(tile, groups - g); seen += m1;
            for (int t : todo) {
                const int nb = (int)blocks(t); score(t, g, m1, sc); auto& h = hits[size_t(th) * n + t]; const size_t had = h.size();
                const int k = K.filter(sc, m1 * 16, std::nextafter(limit[t].load(std::memory_order_relaxed), -INFINITY), idx);
                for (int j = 0; j < k; j++) { const int slot = g * 16 + idx[j]; if (slot < s.high && s.pos[slot] >= 0 && s.pos[slot] < nb) h.push_back({sc[idx[j]], slot}); }
                if (const float share = float(top) * seen / groups, sure = share - std::sqrt(share); early && sure >= 4 && h.size() > (size_t)sure) {
                    f.clear(); for (auto& x : h) f.push_back(x.score);
                    std::nth_element(f.begin(), f.begin() + int(sure), f.end(), std::greater<float>()); const float now = f[int(sure)], was = asked[t];
                    for (size_t j = 0; j < h.size(); j++) if (h[j].score >= now && (j >= had || h[j].score < was)) want.push_back(h[j].slot);
                    asked[t] = std::min(now, was);
                }
                if ((int)h.size() >= full) {
                    std::nth_element(h.begin(), h.begin() + top - 1, h.end(), better); h.resize(top); const float low = h[top - 1].score;
                    for (float old = limit[t]; old < low && !limit[t].compare_exchange_weak(old, low);) {}
                }
            }
            if (th && !want.empty()) { std::lock_guard<std::mutex> l(m); found.insert(found.end(), want.begin(), want.end()); want.clear(); }
            else if (!th && early) { { std::lock_guard<std::mutex> l(m); want.insert(want.end(), found.begin(), found.end()); found.clear(); } store.expect(al, want.data(), (int)want.size()); want.clear(); }
        }
    });
    pool.dynamic((int)todo.size(), 1, [&](int b, int e) { std::vector<Hit> all; std::vector<int64_t> order; for (; b < e; b++) {
        const int t = todo[b]; all.clear(); const float low = limit[t]; for (int th = 0; th < threads; th++) for (auto& x : hits[size_t(th) * n + t]) if (x.score >= low) all.push_back(x);
        if ((int)all.size() < top) continue;
        std::nth_element(all.begin(), all.begin() + top - 1, all.end(), better); order.clear();
        for (int i = 0; i < top; i++) order.push_back(int64_t(s.pos[all[i].slot]) << 32 | all[i].slot);
        std::sort(order.begin(), order.end()); for (int64_t o : order) out[t].push_back(int(o));
    } });
    for (int t : todo) if ((int)out[t].size() != top) throw std::runtime_error("block index is inconsistent");
    if (limit_blocks != INT64_MAX) return;  // guesses must not influence which blocks are kept
    for (int t = 0; t < n; t++) if (blocks(t) > top) { const bool firm = P + t < s.mem_len + s.batch - kUndo; for (int v : out[t]) if (firm) s.use[v] += 1; else s.looked.push_back({P + t, v}); }
}

// Blocks stay open while a rejected token could still change them. Fills `fresh` with the blocks n new tokens go to.
void BlockModel::open_blocks(BlockState& s, int al, int64_t P, int n, const int8_t** at, std::vector<int8_t*>& fresh) {
    auto& a = s.attn[al]; auto& store = *s.kv; if (P / 4 > a.open_from) { store.finish(al, &s.slots[a.open_from], int(P / 4 - a.open_from)); a.open_from = P / 4; }
    const int64_t b0 = P / 4, b1 = (P + n - 1) / 4; fresh.assign(b1 - b0 + 1, nullptr);
    for (int64_t b = b0; b <= b1; b++) {
        const int slot = s.slots[b];
        if (b == b0 && P % 4) { store.pin(al, &slot, 1, at); store.unpin(al, &slot, 1); fresh[0] = const_cast<int8_t*>(at[slot]); } else fresh[b - b0] = store.create(al, slot);
    }
}
// Puts the blocks completed by n new tokens into the index. key(block, m) computes a block's index key.
void BlockModel::close_blocks(BlockState& s, int al, int64_t P, int n, const std::function<void(int64_t, float*)>& key) {
    auto& a = s.attn[al]; std::vector<BlockRecord> rec; const int64_t b0 = P / 4;
    for (int64_t b = b0; b < (P + n) / 4; b++) {
        alignas(64) float m[128] = {}; BlockRecord r{}; const int slot = s.slots[b]; key(b, m);
        r.key_scale = quantize8(m, ix_.dim, r.key); std::memcpy(r.scale, a.scale.as<uint16_t>() + size_t(slot) * 16, 32); r.sum = s.kv->sum(al, slot); index_put(a, slot, r, b); rec.push_back(r);
    }
    for (size_t i = 0; i < rec.size();) { size_t m = 1; const int slot = s.slots[b0 + i]; while (i + m < rec.size() && s.slots[b0 + i + m] == slot + (int)m) m++; s.kv->put_records(al, slot, &rec[i], (int)m); i += m; }
}

// Attention of n tokens over the blocks picked for them and the unfinished block at the end.
void BlockModel::gather(BlockState& s, int al, int64_t P, int n, const std::vector<std::vector<int>>& picked, const std::vector<int8_t*>& fresh, const int8_t** at, const Look& f) {
    static thread_local std::vector<uint32_t> stamp; static thread_local uint32_t mark = 0; if (stamp.size() < s.pos.size()) stamp.resize(s.pos.size());
    auto& store = *s.kv; const uint16_t* ks = s.attn[al].scale.as<uint16_t>(); bool waiting = false; const int64_t b0 = P / 4;
    auto view = [&](int t, std::vector<Seen>& z) {
        z.clear(); const int64_t end = P + t + 1;
        for (int slot : picked[t]) { const bool late = waiting && store.late(al, slot); for (int r = 0; r < 4; r++) z.push_back({at[slot], ks + size_t(slot) * 16, int64_t(s.pos[slot]) * 4 + r, r, slot, late}); }
        for (int64_t p = end / 4 * 4; p < end; p++) { const int slot = s.slots[p / 4]; z.push_back({at[slot], ks + size_t(slot) * 16, p, int(p & 3), slot, false}); }
    };
    const bool few = n < 2 * pool.size();  // then the threads share each token instead of taking one each
    const size_t each = size_t(f.heads) * seen_max(); const int by = few || !f.together ? 1 : std::clamp(n / (2 * pool.size()), 1, kTogether); float* p = scratch(S_THREAD, few ? each : each * by * pool.size()); std::vector<int> need; std::vector<Seen> one; const size_t room = store.ram_blocks() / 2;
    for (int t0 = 0; t0 < n;) {  // as many tokens at a time as the block cache can hold together
        need.clear(); mark++; int t1 = t0;
        for (; t1 < n; t1++) { const size_t had = need.size(); for (int v : picked[t1]) if (stamp[v] != mark) { stamp[v] = mark; need.push_back(v); } if (need.size() > room && t1 > t0) { need.resize(had); break; } }
        waiting = few && store.start(al, need.data(), (int)need.size(), at); if (!few) store.pin(al, need.data(), (int)need.size(), at);
        for (size_t b = 0; b < fresh.size(); b++) at[s.slots[b0 + b]] = fresh[b];
        if (few) for (int t = t0; t < t1; t++) { view(t, one); look(t, one, f, p, waiting ? &store : nullptr, al); waiting = false; }
        else {
            std::atomic<int> next{t0};
            pool.share([&](int th) { std::vector<Seen> zs[kTogether], &z = zs[0]; float* q = p + each * by * th; for (int t; (t = next.fetch_add(by)) < t1;) {
                if (by > 1) { const int m = std::min(by, t1 - t); for (int i = 0; i < m; i++) view(t + i, zs[i]); f.together(t, zs, m, q); continue; }
                view(t, z); f.scores(t, z.data(), 0, (int)z.size(), q, false); for (int h = 0; h < f.heads; h += 8) f.mix(t, z.data(), (int)z.size(), q, h, std::min(8, f.heads - h));
            } });
        }
        store.unpin(al, need.data(), (int)need.size()); t0 = t1;
    }
}
void BlockModel::gather_guess(BlockState& s, int al, int i, const int8_t* qi, const float* qs, const uint8_t* own, const uint16_t* own_scale, const Look& f) {
    static thread_local std::vector<const int8_t*> at; if (at.size() < s.pos.size()) at.resize(s.pos.size());
    auto& store = *s.kv; const int64_t N = s.mem_len; const uint16_t* ks = s.attn[al].scale.as<uint16_t>(); std::vector<Seen> z;
    std::vector<std::vector<int>> picked(1); select(s, al, N + i, qi, qs, 1, picked, N / 4); auto& pick = picked[0]; const size_t complete = pick.size(); if (N % 4) pick.push_back(s.slots[N / 4]);
    const bool wait = store.start(al, pick.data(), (int)pick.size(), at.data());
    for (size_t b = 0; b < pick.size(); b++) for (int j = 0; j < (b < complete ? 4 : int(N % 4)); j++) z.push_back({at[pick[b]], ks + size_t(pick[b]) * 16, int64_t(s.pos[pick[b]]) * 4 + j, j, pick[b], wait && store.late(al, pick[b])});
    for (int j = 0; j <= i; j++) z.push_back({(const int8_t*)own + size_t(j / 4) * KvStore::kBlock, own_scale + j / 4 * 16, N + j, j & 3, -1, false});
    look(0, z, f, scratch(S_THREAD, size_t(f.heads) * seen_max()), wait ? &store : nullptr, al); store.unpin(al, pick.data(), (int)pick.size());
}
// One token on all threads. Blocks still to be read from disk (late) come last, each as soon as it is there.
void BlockModel::look(int t, const std::vector<Seen>& z, const Look& f, float* p, KvStore* reading, int al) {
    const int m = (int)z.size(); std::vector<int> late; if (reading) for (int i = 0; i < m; i++) if (z[i].late) late.push_back(i);
    const int nl = (int)late.size(), by = f.heads <= 16 ? 4 : 8; std::atomic<bool> asked{false};
    pool.steps([&] { if (reading) reading->submit(); asked = true; },
        pool.step(m, 64, [&](int a, int e) { f.scores(t, z.data(), a, e, p, reading != nullptr); }),
        pool.step(nl, 4, [&](int a, int e) { wait_until([&] { return asked.load(); }); for (; a < e; a++) { reading->await(al, z[late[a]].slot); f.scores(t, z.data(), late[a], late[a] + 1, p, false); } }),
        pool.step((f.heads + by - 1) / by, 1, [&](int a, int e) { for (; a < e; a++) f.mix(t, z.data(), m, p, a * by, std::min(by, f.heads - a * by)); }));
    if (reading) reading->finish_reads();
}

void BlockModel::save_head(StateOut& o, const BlockState& s) const { o.one(s.kv->checked() ? form_.now : form_.unchecked); o.one<uint64_t>(ws->mark()); o.one<uint32_t>((uint32_t)s.attn.size()); }
void BlockModel::save_slots(StateOut& o, const BlockState& s) const {
    o.vec(s.tokens); o.one(s.mem_len); o.vec(s.slots); o.vec(s.evicted); o.one(s.high);
    std::vector<int32_t> org; std::vector<float> use; for (int v : s.slots) { org.push_back(s.origin[v]); use.push_back(s.use[v]); }
    o.vec(org); o.vec(use); s.kv->save_places(o);
}
void BlockModel::load_slots(StateIn& i, BlockState& s) const {
    if (i.form != form_.now) s.kv->unchecked();
    i.vec(s.tokens); s.mem_len = i.one<int64_t>(); i.vec(s.slots); i.vec(s.evicted); const int high = i.one<int>(); if (i.older) i.vec(s.older_notes);
    if (high > (int)s.pos.size()) throw std::runtime_error("the conversation needs a larger context setting");
    s.reach(high);
    std::vector<int32_t> org; std::vector<float> use; i.vec(org); i.vec(use); if (i.older) s.kv->older_order(); else s.kv->load_places(i); const size_t n = s.slots.size(), whole = s.kv->checked() ? size_t(std::max<int64_t>(0, s.mem_len) / 4) : n; const int last = n ? *std::max_element(s.slots.begin(), s.slots.end()) : -1;
    bool ok = s.mem_len >= 0 && (int64_t)n == (s.mem_len + 3) / 4 && org.size() == n && use.size() == n && last < s.high && (!n || *std::min_element(s.slots.begin(), s.slots.end()) >= 0);
    for (size_t b = 0; ok && b < n; b++) { const int v = s.slots[b]; s.pos[v] = (int)b; s.origin[v] = org[b]; s.use[v] = use[b]; ok = use[b] >= 0; }
    if (ok && whole) ok = s.kv->holds((int)s.attn.size() - 1, *std::max_element(s.slots.begin(), s.slots.begin() + whole, [&](int a, int b) { return s.kv->place(a) < s.kv->place(b); }));  // the one that lies last in the file
    if (!ok || !s.sound()) throw std::runtime_error("saved conversation is damaged");
    s.free_slots.clear(); for (int v = (int)s.pos.size() - 1; v >= 0; v--) if (s.pos[v] < 0) s.free_slots.push_back(v);
}
// The unfinished block of a layer, if there is one. Finished ones are on disk already. The state holds all of it, as its place on disk
// gets other contents when the conversation goes on, and no checksum would fit both. The older form keeps it there, without one.
void BlockModel::save_tail(StateOut& o, BlockState& s, int al) const {
    auto& a = s.attn[al]; const int tail = int(s.mem_len & 3); if (!tail) return;
    const int v = s.slots.back(); if (s.kv->checked()) o.raw(s.kv->held(al, v), KvStore::kBlock); else s.kv->write(al, v);
    o.raw(a.scale.as<uint16_t>() + size_t(v) * 16, 32);
    for (int j = 0; j < tail; j++) o.raw(&a.raw[size_t((s.mem_len - tail + j) % (2 * kChunk)) * ix_.raw], size_t(ix_.raw) * 4);
}
void BlockModel::load_tail(StateIn& i, BlockState& s, int al) const {
    auto& a = s.attn[al]; a.open_from = s.mem_len / 4; if (i.older) i.one<float>(); const int tail = int(s.mem_len & 3); if (!tail) return;
    const int v = s.slots.back(); if (s.kv->checked()) i.raw(s.kv->create(al, v), KvStore::kBlock); else s.kv->reopen(al, v);
    i.raw(a.scale.as<uint16_t>() + size_t(v) * 16, 32);
    for (int j = 0; j < tail; j++) i.raw(&a.raw[size_t((s.mem_len - tail + j) % (2 * kChunk)) * ix_.raw], size_t(ix_.raw) * 4);
}

// Test aid: lengthens a conversation without computing, by repeating blocks of its attention memory in random order with
// slightly altered index keys. What the model would say is meaningless afterwards; what it costs is not.
void BlockModel::stretch(State& base, int64_t len, uint64_t seed) {
    auto& s = static_cast<BlockState&>(base);
    if (!s.fresh.empty()) accept(s, (int)s.fresh.size());
    if (s.mem_len % 4 || s.mem_len < 4) throw std::runtime_error("stretch needs whole blocks");
    std::mt19937_64 rng(seed); std::vector<const int8_t*> at(s.pos.size());
    while (s.len() + 4 <= len) {
        make_room(s, 1); const int m = (int)std::min<int64_t>({(len - s.len()) / 4, (int64_t)s.free_slots.size(), 1024}); std::vector<int> from(m), to(m), need;
        for (int i = 0; i < m; i++) {
            from[i] = s.slots[rng() % s.slots.size()]; const int v = to[i] = s.free_slots.back(); s.free_slots.pop_back();
            s.origin[v] = int32_t(s.len() / 4 + i); s.use[v] = float(rng() % 8); s.reach(v + 1);
        }
        need = from; std::sort(need.begin(), need.end()); need.erase(std::unique(need.begin(), need.end()), need.end());
        for (int l = 0; l < (int)s.attn.size(); l++) {
            s.kv->pin(l, need.data(), (int)need.size(), at.data());
            for (int i = 0; i < m; i++) {
                std::memcpy(s.kv->create(l, to[i]), at[from[i]], KvStore::kBlock); BlockRecord r; s.kv->get_record(l, from[i], r);
                r.sum = s.kv->sum(l, to[i]); for (auto& k : r.key) k = (int8_t)std::clamp(int(k) + int(rng() % 21) - 10, -127, 127);
                s.kv->put_records(l, to[i], &r, 1);
            }
            s.kv->finish(l, to.data(), m); s.kv->unpin(l, need.data(), (int)need.size());
        }
        for (int i = 0; i < m; i++) { s.pos[to[i]] = (int)s.slots.size(); s.slots.push_back(to[i]); const size_t o = size_t(rng() % (s.tokens.size() / 4)) * 4; for (int j = 0; j < 4; j++) { const int t = s.tokens[o + j]; s.tokens.push_back(t); } }
        s.mem_len += int64_t(m) * 4; for (auto& a : s.attn) a.open_from = s.mem_len / 4;
    }
    settle_all(s);
    rebuild_index(s); s.kv->sync();
}

}  // namespace mk
