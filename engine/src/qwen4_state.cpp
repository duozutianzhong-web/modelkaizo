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
    for (int il = 0; il < c.layers; il++) if (c.linear[il]) {
        auto& own = s.lin[lin_index_[il]]; Qwen4State::Linear got; const bool there = card_layer(il); auto& l = there ? got : own; if (there) fetch_linear(s, il, got);
        settle(l, 0); if (!there) for (int h = 0; h < c.lin_v_heads; h++) fold(l, h, s.len());
        l.base = s.len() / kGroup; o.floats(l.S.as<float>(), size_t(c.lin_v_heads) * d * d); o.one(l.base); o.floats(l.conv.as<float>(), 3 * conv);
        open_group(o, l.k.as<float>(), c.lin_k_heads, d, l.base, s.len()); open_group(o, l.delta.as<float>(), c.lin_v_heads, d, l.base, s.len()); open_group(o, l.decay.data(), c.lin_v_heads, 1, l.base, s.len());
    }
    settle_ple(s, 0); o.floats(s.ple.as<float>(), size_t(9) * c.dim * c.streams);
    for (int l = 0; l < (int)s.attn.size(); l++) save_tail(o, s, l);
    const bool ahead = s.ahead && s.ahead->ready; o.one<uint8_t>(ahead); if (ahead) o.floats(s.ahead->h.as<float>(), size_t(c.dim) * c.streams);
    s.kv->sync(); o.done();
}

// `s` must come fresh from new_state() with the same attention file the conversation was saved with.
void Qwen4::load(State& base, const std::string& file, const Vault& v) {
    auto& s = static_cast<Qwen4State&>(base);
    const size_t d = c.lin_dim, conv = size_t(2 * c.lin_k_heads + c.lin_v_heads) * d;
    StateIn i(file, v, form_.now, ws->mark(), form_.older, ws->file().size(), form_.unchecked); if (i.one<uint32_t>() != s.attn.size()) throw std::runtime_error("the conversation was saved with a different model or version");
    load_slots(i, s);
    for (int il = 0; il < c.layers; il++) if (c.linear[il]) {
        auto& own = s.lin[lin_index_[il]]; Qwen4State::Linear got; const bool there = card_layer(il); auto& l = there ? got : own;
        if (there) { l.S.reset(size_t(c.lin_v_heads) * d * d * 4); l.conv.reset(3 * conv * 4); l.k.reset(size_t(c.lin_k_heads) * 2 * kGroup * d * 4); l.delta.reset(size_t(c.lin_v_heads) * 2 * kGroup * d * 4); l.decay.assign(size_t(c.lin_v_heads) * 2 * kGroup, 1); }
        i.floats(l.S.as<float>(), size_t(c.lin_v_heads) * d * d); l.held = 0; l.base = i.one<int64_t>(); i.floats(l.conv.as<float>(), 3 * conv);
        open_group(i, l.k.as<float>(), c.lin_k_heads, d, l.base, s.len()); open_group(i, l.delta.as<float>(), c.lin_v_heads, d, l.base, s.len()); open_group(i, l.decay.data(), c.lin_v_heads, 1, l.base, s.len(), true); if (there) send_linear(s, il, l);
    }
    i.floats(s.ple.as<float>(), size_t(9) * c.dim * c.streams); s.ple_held = 0;
    for (int l = 0; l < (int)s.attn.size(); l++) load_tail(i, s, l);
    if (i.one<uint8_t>() && s.ahead) { i.floats(s.ahead->h.as<float>(), size_t(c.dim) * c.streams); s.ahead->ready = true; }
    i.done(); spans_.clear(); rebuild_index(s);
}

void Qwen4::settle_all(State& base, int64_t was) { auto& s = static_cast<Qwen4State&>(base); for (auto& l : s.lin) { settle(l, 0); for (int h = 0; h < c.lin_v_heads; h++) fold(l, h, was); l.base = s.len() / kGroup; } }

}  // namespace mk
