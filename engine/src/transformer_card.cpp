// The common transformer on the graphics card (gpu_layers.h). A layer runs there whole if all its matrices are there and it has nothing that the card does not know;
// what comes before and after is computed here as ever. The attention memory stays whole on this side: the card gets what it lacks of a conversation at the start of a
// pass, and what the new tokens leave comes back after it. So nothing has to be fetched when another conversation takes its place, or when it fails.
#include <algorithm>
#include <cstring>
#include <utility>

#include "transformer.h"

namespace mk {

struct Transformer::OnCard {
    GpuLayers steps; std::vector<char> whole; const TransformerState* at = nullptr; std::weak_ptr<char> alive; int64_t held = 0;  // whose tokens it has, and how many
    OnCard(Gpu& g, const GpuLayers::Shape& s) : steps(g, s) {}
};
void Transformer::Drop::operator()(OnCard* p) const { delete p; }
int Transformer::card_layers() const { return on_card_ ? (int)std::count(on_card_->whole.begin(), on_card_->whole.end(), 1) : 0; }

bool Transformer::card_knows(int l) const {
    const Layer& L = L_[l]; const auto& d = ws->dir; const std::string b = "blk." + std::to_string(l) + "."; const int Q = L.heads * L.key;
    const auto vec = [&](const char* n) { const auto i = d.vecs.find(b + n); return i == d.vecs.end() ? 0 : int64_t(i->second.n); };
    for (const char* n : {"attn_qkv.bias", "ffn_up.bias", "ffn_down.bias"}) if (vec(n)) return false;
    return L.sort == Layer::Attention && !latent_ && attn_cap_ == 0 && !norm_last_ && !erf_ && !square_ && L.key == L.value && vec("attn_q_norm.weight") <= L.key && vec("attn_k_norm.weight") <= L.key && (L.from == l ? uint64_t(ring(L)) * remembered(l) + (1 << 20) <= card->widest() : card_knows(L.from))
        && (d.mats.count(b + "attn_qkv.weight") || d.rows(b + "attn_q.weight") == Q) && (!d.mats.count(b + "attn_gate.weight") || d.rows(b + "attn_gate.weight") == Q);
}
GpuLayers::Shape Transformer::card_shape() const {
    GpuLayers::Shape s; s.dim = dim_; s.layers = layers_; s.own = own_; for (int i = 0; i < (window_ > 0 ? 2 : 1); i++) s.dims[i] = rope_[i].dims; s.pairs = pairs_; s.gelu = gelu_; s.eps = eps_; s.after_eps = post_eps_; s.by = residual_scale_; s.record = record_;
    for (auto& [n, m] : ws->dir.mats) if (n.rfind("blk.", 0) == 0 && std::stoi(n.substr(4)) < layers_ && card_knows(std::stoi(n.substr(4)))) { s.pads = std::max(s.pads, m.nc); if (n.find("ffn_") != std::string::npos || n.find("inp_gate") != std::string::npos) s.inner = std::max(s.inner, m.nr); }
    for (int l = 0; l < layers_; l++) if (card_knows(l)) { const Layer& L = L_[l]; s.q = std::max(s.q, int(align_up(L.heads * L.key, kRows))); s.kv = std::max(s.kv, int(align_up(L.kv_heads * L.key, kRows))); s.seen = std::max<uint64_t>(s.seen, uint64_t(L.heads) * align_up(window(L) + 1, 16)); }
    s.seen = std::max<uint64_t>(s.seen, ws->dir.rows("output.weight")); return s;
}
uint64_t Transformer::card_work() const {
    bool any = false; for (int l = 0; l < layers_; l++) any |= card_knows(l); if (!any) return 0;
    const uint64_t all = GpuLayers::bytes(card_shape()); return all - std::min<uint64_t>(all, kCardWork); }
std::vector<uint64_t> Transformer::card_beside() const {
    std::vector<uint64_t> r{card_work() + size_t(dim_) * 4}; const uint64_t vectors = uint64_t(8 * dim_ + 8 * 1024) * 4;
    for (int l = 0; l < layers_; l++) { const Layer& L = L_[l]; r.push_back(card_knows(l) ? uint64_t(L.from == l ? ring(L) : 0) * remembered(l) + vectors + uint64_t(L.heads + 2 * L.kv_heads) * L.key * 4 : 0); } return r;
}

void Transformer::settle_on_card() {
    if (!card || opt.hollow) return;
    const auto held = [](const QMat& m) { return !m.data || m.card >= 0 || (m.nr <= kRows && Gpu::takes(m.fmt)); };  // the weight store leaves the smallest here
    std::vector<char> whole; const std::vector<uint64_t> beside = card_beside(); uint64_t left = card->left() - std::min(card->left(), beside[0]);
    for (int l = 0; l < layers_; l++) {
        const Layer& L = L_[l]; whole.push_back(beside[l + 1] <= left && card_knows(l) && (L.from == l || whole[L.from]) && held(L.q) && held(L.k) && held(L.v) && held(L.qkv) && held(L.o) && held(L.og) && held(L.gate) && held(L.up) && held(L.down) && held(L.lgate) && held(L.lproj)); if (whole[l]) left -= beside[l + 1];
    }
    if (std::none_of(whole.begin(), whole.end(), [](char w) { return w; })) return;
    try {
        std::unique_ptr<OnCard, Drop> on(new OnCard(*card, card_shape())); auto& g = *card; const auto put = [&](const QMat& m) { return GpuLayers::Matrix{!m.data ? -1 : m.card >= 0 ? m.card : g.put(m), m.fmt, m.nr, m.nc, m.pad}; };
        for (int l = 0; l < layers_; l++) {
            const Layer& L = L_[l]; GpuLayers::Layer y; y.from = L.from; if (!whole[l]) { on->steps.layer.push_back(y); continue; }
            y.q = put(L.q); y.k = put(L.k); y.v = put(L.v); y.qkv = put(L.qkv); y.o = put(L.o); y.pass = put(L.og); y.gate = put(L.gate); y.up = put(L.up); y.down = put(L.down); y.own_gate = put(L.lgate); y.own = put(L.lproj);
            y.heads = L.heads; y.kv_heads = L.kv_heads; y.len = L.key; y.rope = L.local; y.ring = uint32_t(ring(L)); y.window = uint32_t(window(L)); y.scale = L.scale; y.rotate = L.rotate; y.aside = L.router && L.experts; y.feeds = L.up.data && (y.aside || !L.experts);
            uint32_t at = 0; std::vector<std::pair<uint32_t, std::pair<const float*, int>>> vectors; const auto vec = [&](uint32_t& to, const float* v, int n) { if (v) vectors.push_back({to = at, {v, n}}), at += uint32_t(n); };
            if (L.from == l) { const uint32_t each = uint32_t(uint64_t(y.ring) * L.kv_heads * L.key / 2); y.values = each; at = 2 * each; }
            const int H = L.heads * L.key, G = L.kv_heads * L.key; vec(y.before, L.an, dim_); vec(y.after, L.pan, dim_); vec(y.ffn_before, L.fn, dim_); vec(y.ffn_after, y.aside ? L.pdn : L.pfn, dim_); vec(y.own_after, L.lpn, dim_);
            vec(y.q_norm, L.qn, L.key); vec(y.k_norm, L.kn, L.key); vec(y.v_norm, norm_values_ ? ones_.data() : nullptr, L.key); vec(y.q_bias, L.qb, H); vec(y.k_bias, L.kb, G); vec(y.v_bias, L.vb, G); vec(y.bias, L.ob, dim_); vec(y.sinks, L.sinks, L.heads);
            y.room = g.room(size_t(std::max(at, 1u)) * 4, false); for (auto& [to, v] : vectors) g.write({y.room.arena, y.room.at + to}, v.first, size_t(v.second) * 4);
            on->steps.layer.push_back(y);
        }
        if (whole.back() && head_.card >= 0) { on->steps.end = {put(head_), g.room(size_t(dim_) * 4, false)}; g.write(on->steps.end.norm, out_norm_, size_t(dim_) * 4); }
        on->whole = std::move(whole); on_card_ = std::move(on);
    } catch (const GpuError&) {}  // else only its matrices are there
}

static GpuLayers::Memory memory_of(TransformerState& s) { return [&s](int l, bool values) { return (values ? s.v : s.k)[l].p; }; }
void Transformer::card_meets(TransformerState& s) {
    auto& o = *on_card_; card_sound(); if (o.alive.expired() || o.at != &s) o.held = 0;
    o.at = &s; o.alive = s.alive; const int64_t from = std::exchange(o.held, 0);
    try { for (int l = 0; l < layers_; l++) if (o.whole[l]) o.steps.bring(l, std::min(from, s.len()), s.len(), memory_of(s)); } catch (const GpuError& e) { lose_card(e.what()); throw; }
    card->did.passes++;
}
int Transformer::run_on_card(TransformerState& s, int l, int n, float* x, const float* own, float* side, float* logits, int n_logits, bool& half, bool& made) {
    auto& o = *on_card_; int last = l; if (L_[l].experts) last += o.whole[l]; else while (last < layers_ && o.whole[last] && !L_[last].experts && (last == l || !block_ || !std::count(block_->at.begin(), block_->at.end(), last))) last++;  // the guesser reads between two layers
    if (last == l) return l;
    for (int i = l; i < last && !L_[l].experts; i++) enter(i);
    made = last == layers_ && !L_[l].experts && n_logits > 0 && o.steps.end.head && o.steps.fits(n_logits); std::vector<float> sharp(GpuLayers::kTokens);
    for (int a = 0; a < n;) {
        int m = std::min(GpuLayers::kTokens, n - a); if (made && a + m < n && a + m > n - n_logits) m = n - n_logits - a;  // the last run has all whose logits are wanted
        for (int t = 0; t < m; t++) sharp[t] = sharpness(s.len() + a + t);
        GpuLayers::Tokens t{s.len() + a, m, x + size_t(a) * dim_, {}, sharp.data(), own ? own + size_t(a) * layers_ * own_ : nullptr, side ? side + size_t(a) * dim_ : nullptr, made && a + m == n ? n_logits : 0, logits};
        for (int i = 0; i < 2; i++) if (!rope_[i].at.empty()) t.angles[i] = rope_[i].at.data() + size_t(a) * rope_[i].dims;
        try { o.steps.run(l, last, t, memory_of(s)); } catch (const GpuError& e) { lose_card(e.what()); throw; }
        a += m;
    }
    if (std::none_of(o.whole.begin() + last, o.whole.end(), [](char w) { return w; })) o.held = s.len() + n;
    half = L_[l].experts; return half ? l : last;
}

}  // namespace mk
