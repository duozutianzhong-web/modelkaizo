// Saving and resuming a conversation. Finished attention blocks are already on disk; this file holds everything else.
#include <algorithm>
#include <cstring>
#include <stdexcept>

#include "qwen4.h"
#include "state_file.h"

namespace mk {
namespace {
constexpr uint64_t kMagic = 0x3353534b4dull;  // "MKSS3"
}  // namespace

void Qwen4::save(State& base, const std::string& file) {
    auto& s = static_cast<Qwen4State&>(base);
    if (!s.fresh.empty()) accept(s, (int)s.fresh.size());
    const size_t d = c.lin_dim, conv = size_t(2 * c.lin_k_heads + c.lin_v_heads) * d * 4;
    Out o(file); o.one(kMagic); o.one<uint64_t>(ws->file().size()); o.one<uint32_t>((uint32_t)s.attn.size());
    save_slots(o, s);
    for (auto& l : s.lin) {
        settle(l, 0, s.len()); o.raw(l.S[l.cur].p, size_t(c.lin_v_heads) * d * d * 4); o.one(l.base); o.raw(l.conv.p, 3 * conv);
        o.raw(l.k.p, size_t(c.lin_k_heads) * 2 * kGroup * d * 4); o.raw(l.delta.p, size_t(c.lin_v_heads) * 2 * kGroup * d * 4); o.vec(l.decay);
    }
    settle_ple(s, 0); o.raw(s.ple.p, size_t(9) * c.dim * c.streams * 4);
    for (int l = 0; l < (int)s.attn.size(); l++) save_tail(o, s, l);
    const bool ahead = s.ahead && s.ahead->ready; o.one<uint8_t>(ahead); if (ahead) o.raw(s.ahead->h.p, size_t(c.dim) * c.streams * 4);
    o.one(kMagic); s.kv->sync(); o.done();
}

// `s` must come fresh from new_state() with the same attention file the conversation was saved with.
void Qwen4::load(State& base, const std::string& file) {
    auto& s = static_cast<Qwen4State&>(base);
    const size_t d = c.lin_dim, conv = size_t(2 * c.lin_k_heads + c.lin_v_heads) * d * 4;
    In i(file); if (i.one<uint64_t>() != kMagic || i.one<uint64_t>() != ws->file().size() || i.one<uint32_t>() != s.attn.size()) throw std::runtime_error("the conversation was saved with a different model or version");
    load_slots(i, s);
    for (auto& l : s.lin) {
        i.raw(l.S[0].p, size_t(c.lin_v_heads) * d * d * 4); l.cur = 0; l.held = 0; l.base = i.one<int64_t>(); i.raw(l.conv.p, 3 * conv);
        i.raw(l.k.p, size_t(c.lin_k_heads) * 2 * kGroup * d * 4); i.raw(l.delta.p, size_t(c.lin_v_heads) * 2 * kGroup * d * 4); i.vec(l.decay);
        if ((int)l.decay.size() != c.lin_v_heads * 2 * kGroup || l.base < 0 || l.base > s.len() / kGroup) throw std::runtime_error("saved conversation is damaged");
    }
    i.raw(s.ple.p, size_t(9) * c.dim * c.streams * 4); s.ple_held = 0;
    for (int l = 0; l < (int)s.attn.size(); l++) load_tail(i, s, l);
    if (i.one<uint8_t>() && s.ahead) { i.raw(s.ahead->h.p, size_t(c.dim) * c.streams * 4); s.ahead->ready = true; }
    if (i.one<uint64_t>() != kMagic) throw std::runtime_error("saved conversation is damaged");
    rebuild_index(s);
}

void Qwen4::settle_all(State& base) { auto& s = static_cast<Qwen4State&>(base); for (auto& l : s.lin) { settle(l, 0, 0x7fffffffffff); l.base = s.len() / kGroup; } }

}  // namespace mk
