// Saving and resuming a conversation. Finished attention blocks are already on disk; this file holds everything else.
#include <algorithm>
#include <cstring>
#include <stdexcept>

#include "qwen4.h"
#include "state_file.h"

namespace mk {

void Qwen4::save(State& base, const std::string& file, const Vault& v) {
    auto& s = static_cast<Qwen4State&>(base);
    if (!s.fresh.empty()) accept(s, (int)s.fresh.size());
    const size_t d = c.lin_dim, conv = size_t(2 * c.lin_k_heads + c.lin_v_heads) * d;
    StateOut o(file, v); save_head(o, s); save_slots(o, s);
    for (auto& l : s.lin) {
        settle(l, 0, s.len()); o.floats(l.S[l.cur].as<float>(), size_t(c.lin_v_heads) * d * d); o.one(l.base); o.floats(l.conv.as<float>(), 3 * conv);
        open_group(o, l.k.as<float>(), c.lin_k_heads, d, l.base, s.len()); open_group(o, l.delta.as<float>(), c.lin_v_heads, d, l.base, s.len()); open_group(o, l.decay.data(), c.lin_v_heads, 1, l.base, s.len());
    }
    settle_ple(s, 0); o.floats(s.ple.as<float>(), size_t(9) * c.dim * c.streams);
    for (int l = 0; l < (int)s.attn.size(); l++) save_tail(o, s, l);
    const bool ahead = s.ahead && s.ahead->ready; o.one<uint8_t>(ahead); if (ahead) o.floats(s.ahead->h.as<float>(), size_t(c.dim) * c.streams);
    s.kv->sync(); o.done();
}

std::unique_ptr<State> Qwen4::copy(State& base) {
    auto& s = static_cast<Qwen4State&>(base); if (!s.fresh.empty()) accept(s, (int)s.fresh.size());
    auto r = Model::new_state(); auto& to = static_cast<Qwen4State&>(*r); copy_blocks(s, to); const auto same = [](Buffer& b, const Buffer& a) { std::memcpy(b.p, a.p, a.n); };
    for (size_t i = 0; i < s.lin.size(); i++) { auto &l = s.lin[i], &t = to.lin[i]; same(t.S[0], l.S[l.cur]); t.base = l.base; same(t.k, l.k); same(t.delta, l.delta); t.decay = l.decay; same(t.conv, l.conv); t.held = l.held; }
    same(to.ple, s.ple); to.ple_held = s.ple_held;
    if (s.ahead) { std::memcpy(to.ahead->h.p, s.ahead->h.p, size_t(c.dim) * c.streams * 4); to.ahead->ready = s.ahead->ready; }
    return r;
}

// `s` must come fresh from new_state() with the same attention file the conversation was saved with.
void Qwen4::load(State& base, const std::string& file, const Vault& v) {
    auto& s = static_cast<Qwen4State&>(base);
    const size_t d = c.lin_dim, conv = size_t(2 * c.lin_k_heads + c.lin_v_heads) * d;
    StateIn i(file, v, form_.now, ws->mark(), form_.older, ws->file().size(), form_.unchecked); if (i.one<uint32_t>() != s.attn.size()) throw std::runtime_error("the conversation was saved with a different model or version");
    load_slots(i, s);
    for (auto& l : s.lin) {
        i.floats(l.S[0].as<float>(), size_t(c.lin_v_heads) * d * d); l.cur = 0; l.held = 0; l.base = i.one<int64_t>(); i.floats(l.conv.as<float>(), 3 * conv);
        open_group(i, l.k.as<float>(), c.lin_k_heads, d, l.base, s.len()); open_group(i, l.delta.as<float>(), c.lin_v_heads, d, l.base, s.len()); open_group(i, l.decay.data(), c.lin_v_heads, 1, l.base, s.len(), true);
    }
    i.floats(s.ple.as<float>(), size_t(9) * c.dim * c.streams); s.ple_held = 0;
    for (int l = 0; l < (int)s.attn.size(); l++) load_tail(i, s, l);
    if (i.one<uint8_t>() && s.ahead) { i.floats(s.ahead->h.as<float>(), size_t(c.dim) * c.streams); s.ahead->ready = true; }
    i.done(); rebuild_index(s);
}

void Qwen4::settle_all(State& base) { auto& s = static_cast<Qwen4State&>(base); for (auto& l : s.lin) { settle(l, 0, 0x7fffffffffff); l.base = s.len() / kGroup; } }

}  // namespace mk
