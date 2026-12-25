// Saving and resuming a conversation. Finished attention blocks are already on disk; this file holds everything else.
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <random>
#include <stdexcept>

#include "qwen4.h"

namespace mk {
namespace {
constexpr uint64_t kMagic = 0x3353534b4dull;  // "MKSS3"

struct Out {
    File f; uint64_t at = 0; std::vector<uint8_t> buf;
    void raw(const void* p, size_t n) { auto* b = (const uint8_t*)p; buf.insert(buf.end(), b, b + n); if (buf.size() > (size_t(4) << 20)) flush(); }
    void flush() { if (!buf.empty()) f.write_at(buf.data(), buf.size(), at); at += buf.size(); buf.clear(); }
    template <class T> void one(const T& v) { raw(&v, sizeof v); }
    template <class T> void vec(const std::vector<T>& v) { one<uint64_t>(v.size()); raw(v.data(), v.size() * sizeof(T)); }
};
struct In {
    File f; uint64_t at = 0;
    void raw(void* p, size_t n) { if (at + n > f.size()) throw std::runtime_error("saved conversation is damaged"); if (n) f.read_at(p, n, at); at += n; }
    template <class T> T one() { T v; raw(&v, sizeof v); return v; }
    template <class T> void vec(std::vector<T>& v) { const uint64_t n = one<uint64_t>(); if (n * sizeof(T) > f.size()) throw std::runtime_error("saved conversation is damaged"); v.resize(n); raw(v.data(), n * sizeof(T)); }
};
}  // namespace

void Qwen4::save(State& base, const std::string& file) {
    auto& s = static_cast<Qwen4State&>(base);
    if (!s.fresh.empty()) accept(s, (int)s.fresh.size());
    const size_t d = c.lin_dim, conv = size_t(2 * c.lin_k_heads + c.lin_v_heads) * d * 4, xd = c.ix_dim, ring = 2 * kChunk; const int tail = int(s.mem_len & 3);
    Out o; o.f.create(file + ".tmp"); o.one(kMagic); o.one<uint64_t>(ws->file().size()); o.one<uint32_t>((uint32_t)s.attn.size());
    o.vec(s.tokens); o.one(s.mem_len); o.vec(s.slots); o.vec(s.evicted); o.one(s.high); o.vec(s.meta);
    std::vector<int32_t> org; std::vector<float> use; for (int v : s.slots) { org.push_back(s.origin[v]); use.push_back(s.use[v]); }
    o.vec(org); o.vec(use);
    for (auto& l : s.lin) {
        settle(l, 0, s.len()); o.raw(l.S[l.cur].p, size_t(c.lin_v_heads) * d * d * 4); o.one(l.base); o.raw(l.conv.p, 3 * conv);
        o.raw(l.k.p, size_t(c.lin_k_heads) * 2 * kGroup * d * 4); o.raw(l.delta.p, size_t(c.lin_v_heads) * 2 * kGroup * d * 4); o.vec(l.decay);
    }
    settle_ple(s, 0); o.raw(s.ple.p, size_t(9) * c.dim * c.streams * 4);
    for (int l = 0; l < (int)s.attn.size(); l++) {
        auto& a = s.attn[l]; o.one(a.hint); if (!tail) continue;
        const int v = s.slots.back(); s.kv->write(l, v); o.raw(a.scale.as<uint16_t>() + size_t(v) * 16, 32);
        for (int j = 0; j < tail; j++) o.raw(&a.raw[size_t((s.mem_len - tail + j) % ring) * xd], xd * 4);
    }
    const bool ahead = s.ahead && s.ahead->ready; o.one<uint8_t>(ahead); if (ahead) o.raw(s.ahead->h.p, size_t(c.dim) * c.streams * 4);
    o.one(kMagic); o.flush(); s.kv->sync(); o.f.sync(); o.f.close(); std::filesystem::rename(fs_path(file + ".tmp"), fs_path(file));
}

// `s` must come fresh from new_state() with the same attention file the conversation was saved with.
void Qwen4::load(State& base, const std::string& file) {
    auto& s = static_cast<Qwen4State&>(base);
    const size_t d = c.lin_dim, conv = size_t(2 * c.lin_k_heads + c.lin_v_heads) * d * 4, xd = c.ix_dim, ring = 2 * kChunk;
    In i; i.f.open(file); if (i.one<uint64_t>() != kMagic || i.one<uint64_t>() != ws->file().size() || i.one<uint32_t>() != s.attn.size()) throw std::runtime_error("the conversation was saved with a different model or version");
    i.vec(s.tokens); s.mem_len = i.one<int64_t>(); i.vec(s.slots); i.vec(s.evicted); s.high = i.one<int>(); i.vec(s.meta);
    if (s.high > (int)s.pos.size() || (int64_t)s.slots.size() != (s.mem_len + 3) / 4) throw std::runtime_error("the conversation needs a larger context setting");
    std::vector<int32_t> org; std::vector<float> use; i.vec(org); i.vec(use); const int tail = int(s.mem_len & 3);
    for (size_t b = 0; b < s.slots.size(); b++) { const int v = s.slots[b]; s.pos.at(v) = (int)b; s.origin[v] = org.at(b); s.use[v] = use.at(b); }
    s.free_slots.clear(); for (int v = (int)s.pos.size() - 1; v >= 0; v--) if (s.pos[v] < 0) s.free_slots.push_back(v);
    for (auto& l : s.lin) {
        i.raw(l.S[0].p, size_t(c.lin_v_heads) * d * d * 4); l.cur = 0; l.held = 0; l.base = i.one<int64_t>(); i.raw(l.conv.p, 3 * conv);
        i.raw(l.k.p, size_t(c.lin_k_heads) * 2 * kGroup * d * 4); i.raw(l.delta.p, size_t(c.lin_v_heads) * 2 * kGroup * d * 4); i.vec(l.decay);
        if ((int)l.decay.size() != c.lin_v_heads * 2 * kGroup) throw std::runtime_error("saved conversation is damaged");
    }
    i.raw(s.ple.p, size_t(9) * c.dim * c.streams * 4); s.ple_held = 0;
    for (int l = 0; l < (int)s.attn.size(); l++) {
        auto& a = s.attn[l]; a.open_from = s.mem_len / 4; a.hint = i.one<float>(); if (!tail) continue;
        const int v = s.slots.back(); s.kv->reopen(l, v); i.raw(a.scale.as<uint16_t>() + size_t(v) * 16, 32);
        for (int j = 0; j < tail; j++) i.raw(&a.raw[size_t((s.mem_len - tail + j) % ring) * xd], xd * 4);
    }
    if (i.one<uint8_t>()) { i.raw(s.ahead->h.p, size_t(c.dim) * c.streams * 4); s.ahead->ready = true; }
    if (i.one<uint64_t>() != kMagic) throw std::runtime_error("saved conversation is damaged");
    rebuild_index(s);
}

// Test aid: lengthens a conversation without computing, by repeating blocks of its attention memory in random order with
// slightly altered index keys. What the model would say is meaningless afterwards; what it costs is not.
void Qwen4::stretch(State& base, int64_t len, uint64_t seed) {
    auto& s = static_cast<Qwen4State&>(base);
    if (!s.fresh.empty()) accept(s, (int)s.fresh.size());
    if (s.mem_len % 4 || s.mem_len < 4) throw std::runtime_error("stretch needs whole blocks");
    std::mt19937_64 rng(seed); std::vector<const int8_t*> at(s.pos.size());
    while (s.len() + 4 <= len) {
        make_room(s, 1); const int m = (int)std::min<int64_t>({(len - s.len()) / 4, (int64_t)s.free_slots.size(), 1024}); std::vector<int> from(m), to(m), need;
        for (int i = 0; i < m; i++) {
            from[i] = s.slots[rng() % s.slots.size()]; const int v = to[i] = s.free_slots.back(); s.free_slots.pop_back();
            s.origin[v] = int32_t(s.len() / 4 + i); s.use[v] = float(rng() % 8); s.high = std::max(s.high, v + 1);
        }
        need = from; std::sort(need.begin(), need.end()); need.erase(std::unique(need.begin(), need.end()), need.end());
        for (int l = 0; l < (int)s.attn.size(); l++) {
            s.kv->pin(l, need.data(), (int)need.size(), at.data());
            for (int i = 0; i < m; i++) {
                std::memcpy(s.kv->create(l, to[i]), at[from[i]], KvStore::kBlock); BlockRecord r; s.kv->get_records(l, from[i], &r, 1);
                for (auto& k : r.key) k = (int8_t)std::clamp(int(k) + int(rng() % 21) - 10, -127, 127);
                s.kv->put_records(l, to[i], &r, 1);
            }
            s.kv->finish(l, to.data(), m); s.kv->unpin(l, need.data(), (int)need.size());
        }
        for (int i = 0; i < m; i++) { s.pos[to[i]] = (int)s.slots.size(); s.slots.push_back(to[i]); const size_t o = size_t(rng() % (s.tokens.size() / 4)) * 4; for (int j = 0; j < 4; j++) { const int t = s.tokens[o + j]; s.tokens.push_back(t); } }
        s.mem_len += int64_t(m) * 4; for (auto& a : s.attn) a.open_from = s.mem_len / 4;
    }
    for (auto& l : s.lin) { settle(l, 0, 0x7fffffffffff); l.base = s.len() / kGroup; }  // the fixed-size layers just carry on
    rebuild_index(s); s.kv->sync();
}
}  // namespace mk
