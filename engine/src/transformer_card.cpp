// The common transformer on the graphics card (gpu_layers.h). A layer runs there whole if all its matrices are there and it has nothing that the card does not know;
// what comes before and after is computed here as ever. The attention memory stays whole on this side: the card gets what it lacks of a conversation at the start of a
// pass, and what the new tokens leave comes back after it. So nothing has to be fetched when another conversation takes its place, or when it fails.
#include <algorithm>
#include <cstring>
#include <optional>
#include <utility>

#include "drafter.h"
#include "transformer.h"

namespace mk {

// Layers whose weights lie in RAM and come to the card for their turn, two at a time: when one has been computed, the next but one starts on its way to the same place, while others compute.
struct Carrier {
    struct One { int layer; std::vector<Gpu::Piece> pieces; }; Gpu& g; std::vector<One> all; int in[Gpu::kWays] = {-1, -1}; bool met[Gpu::kWays] = {};
    explicit Carrier(Gpu& g) : g(g) {}
    ~Carrier() { g.see(nullptr, 0); }
    int which(int l) const { for (int i = 0; i < int(all.size()); i++) if (all[i].layer == l) return i; return -1; }
    void bring(int i) { const int w = i % Gpu::kWays; in[w] = -1; g.fetch(w, all[i].pieces); in[w] = i; met[w] = false; }
    void need(int i) { const int w = i % Gpu::kWays; if (in[w] != i) bring(i); if (!std::exchange(met[w], true)) g.await(w); }  // the next list waits for it
    void done(int i) { if (const int next = (i + Gpu::kWays) % int(all.size()); next != i) bring(next); }
};
struct Transformer::OnCard {
    std::unique_ptr<Carrier> comes;
    GpuLayers steps; std::vector<char> whole; const TransformerState* at = nullptr; std::weak_ptr<char> alive; int64_t held = 0, top = 0;  // whose tokens it has, how many, and the end of the last ones that were written
    // The small model that guesses: behind the memories its layers look at, those of which `lent` lie there for it alone.
    std::unique_ptr<GpuLayers> guess; std::vector<int> looked; std::vector<char> lent; int64_t lent_held = 0, lent_top = 0; QMat guess_head;
    Gpu::Block ground{}; bool lends = false;  // where the rooms of the layers lie, and whether they hold experts until the conversation needs them
    OnCard(Gpu& g, const GpuLayers::Shape& s) : steps(g, s) {}
};
void Transformer::Drop::operator()(OnCard* p) const { delete p; }
bool Transformer::card_guesses() const { return on_card_ && on_card_->guess; }
int Transformer::card_layers() const { return on_card_ ? (int)std::count(on_card_->whole.begin(), on_card_->whole.end(), 1) : 0; }

bool Transformer::card_knows(int l) const {
    const Layer& L = L_[l]; const auto& d = ws->dir; const std::string b = "blk." + std::to_string(l) + "."; const int Q = L.heads * L.key;
    const auto vec = [&](const char* n) { const auto i = d.vecs.find(b + n); return i == d.vecs.end() ? 0 : int64_t(i->second.n); };
    for (const char* n : {"attn_qkv.bias", "ffn_up.bias", "ffn_down.bias"}) if (vec(n)) return false;
    return L.sort == Layer::Attention && !latent_ && attn_cap_ == 0 && !norm_last_ && !erf_ && !square_ && L.key == L.value && vec("attn_q_norm.weight") <= L.key && vec("attn_k_norm.weight") <= L.key && (L.from == l ? uint64_t(card_ring(L)) * remembered(l) + (1 << 20) <= card->widest() : card_knows(L.from))
        && (d.mats.count(b + "attn_qkv.weight") || d.rows(b + "attn_q.weight") == Q) && (!d.mats.count(b + "attn_gate.weight") || d.rows(b + "attn_gate.weight") == Q);
}
bool Transformer::card_knows_experts() const {
    if (std::none_of(L_.begin(), L_.end(), [](const Layer& L) { return L.experts; }) || !ws->dir.mixed.empty() || rule_.sigmoid || rule_.situ > 0 || rule_.square || rule_.router_dim || rule_.top_k > ExpertProducts::kRanks || rule_.experts > int(CardExperts::kEach) || (rule_.shifted ? rule_.clamp != 7 : rule_.clamp > 0)) return false;
    for (int l = 0; l < layers_; l++) if (const auto& m = L_[l].moe; L_[l].experts && (!card_knows(l) || m.shared || m.bias || m.limits.up > 0 || !ExpertProducts::takes(ws->dir.experts[l]) || !m.gb != !m.db)) return false;
    return true;
}
GpuLayers::Shape Transformer::card_shape() const {
    GpuLayers::Shape s; s.dim = dim_; s.layers = layers_; s.own = own_; for (int i = 0; i < (window_ > 0 ? 2 : 1); i++) s.dims[i] = rope_[i].dims; s.pairs = pairs_; s.gelu = gelu_; s.eps = eps_; s.after_eps = post_eps_; s.by = residual_scale_; s.record = record_;
    for (auto& [n, m] : ws->dir.mats) if (n.rfind("blk.", 0) == 0 && std::stoi(n.substr(4)) < layers_ && card_knows(std::stoi(n.substr(4)))) { s.pads = std::max(s.pads, m.nc); if (n.find("ffn_") != std::string::npos || n.find("inp_gate") != std::string::npos) s.inner = std::max(s.inner, m.nr); }
    for (int l = 0; l < layers_; l++) if (card_knows(l)) { const Layer& L = L_[l]; s.q = std::max(s.q, int(align_up(L.heads * L.key, kRows))); s.kv = std::max(s.kv, int(align_up(L.kv_heads * L.key, kRows))); s.seen = std::max<uint64_t>(s.seen, uint64_t(L.heads) * align_up(window(L) + 1, 16)); }
    if (card_knows_experts()) { s.experts = rule_.experts; s.top = rule_.top_k; s.ff = rule_.ff; s.shifted = rule_.shifted; s.shares = rule_.normalize; s.share = rule_.scale; }
    s.seen = std::max<uint64_t>(s.seen, ws->dir.rows("output.weight")); return s;
}
uint64_t Transformer::card_work() const {
    bool any = false; for (int l = 0; l < layers_; l++) any |= card_knows(l); if (!any) return 0;
    const uint64_t all = GpuLayers::bytes(card_shape()); return all - std::min<uint64_t>(all, kCardWork); }
int64_t Transformer::card_ring(const Layer& L) const { return align_up(window(L) + GpuLayers::kTokens, 64); }  // so many are written there at once, not a whole pass as in RAM
std::vector<uint64_t> Transformer::card_beside() const {
    std::vector<uint64_t> r{card_work() + size_t(dim_) * 4};
    if (draft_ && draft_->order.empty()) { r[0] += draft_->bytes + (uint64_t(1) << 20); for (const bool local : {false, true}) for (int l = layers_ - 1; l >= 0; l--) if (L_[l].from == l && L_[l].local == local) { r[0] += uint64_t(card_ring(L_[l])) * remembered(l); break; } }  // the guesser, with memories to look at
    const uint64_t vectors = (uint64_t(12 * dim_ + 8 * 1024) + (card_knows_experts() ? uint64_t(rule_.experts) * (2 * rule_.ff + dim_ + 2) : 0)) * 4;
    for (int l = 0; l < layers_; l++) { const Layer& L = L_[l]; r.push_back(card_knows(l) ? uint64_t(L.from == l ? card_ring(L) : 0) * remembered(l) + vectors + uint64_t(L.heads + 2 * L.kv_heads) * L.key * 4 : 0); } return r;
}

bool Transformer::card_carries() const {
    if (!ws->dir.experts.empty() || block_ || recurrent_) return false;
    for (int l = 0; l < layers_; l++) {
        const std::string b = "blk." + std::to_string(l) + "."; if (!card_knows(l) || L_[l].from != l) return false;
        for (auto i = ws->dir.mats.lower_bound(b); i != ws->dir.mats.end() && i->first.rfind(b, 0) == 0; ++i) if (!Gpu::takes(i->second.fmt)) return false;
    }
    return true;
}
void Transformer::settle_on_card() {
    if (!card || opt.hollow) return;
    const auto held = [](const QMat& m) { return !m.data || m.card >= 0 || (m.nr <= kRows && Gpu::takes(m.fmt)); };  // the weight store leaves the smallest here
    const auto matrices = [&](int l) { Layer& L = L_[l]; std::vector<QMat*> r; for (QMat* m : {&L.q, &L.k, &L.v, &L.qkv, &L.o, &L.og, &L.gate, &L.up, &L.down, &L.lgate, &L.lproj}) if (m->data && m->nr > kRows) r.push_back(m); return r; };
    std::unique_ptr<Carrier> comes; const auto stay = [&] { for (int l : ws->carried()) for (QMat* m : matrices(l)) m->card = -1; };  // here, where they lie, too
    if (!ws->carried().empty()) try {
        comes = std::make_unique<Carrier>(*card); const auto [from, bytes] = ws->weights(); card->see(from, bytes); size_t most = 0;
        for (int l : ws->carried()) { size_t n = 0; for (QMat* m : matrices(l)) n += m->groups() * group_layout(m->fmt, m->nc).stride; most = std::max(most, n); }
        Gpu::Block place[Gpu::kWays]; for (auto& p : place) p = card->room(most, false);
        for (int l : ws->carried()) {
            Gpu::Block at = place[comes->all.size() % Gpu::kWays]; Carrier::One one{l, {}};
            for (QMat* m : matrices(l)) {
                const size_t n = m->groups() * group_layout(m->fmt, m->nc).stride; if (!card->sees(m->data, n)) throw GpuError("it cannot fetch this");
                m->card = card->lend(*m, at); one.pieces.push_back({m->data, at, n}); at.at += uint32_t(n / 4);
            }
            comes->all.push_back(std::move(one));
        }
    } catch (const GpuError&) { stay(); comes.reset(); }
    std::vector<char> whole; const std::vector<uint64_t> beside = card_beside(); uint64_t left = card->left() - std::min(card->left(), beside[0]);
    for (int l = 0; l < layers_; l++) {
        const Layer& L = L_[l]; whole.push_back(beside[l + 1] <= left && card_knows(l) && (L.from == l || whole[L.from]) && held(L.q) && held(L.k) && held(L.v) && held(L.qkv) && held(L.o) && held(L.og) && held(L.gate) && held(L.up) && held(L.down) && held(L.lgate) && held(L.lproj)); if (whole[l]) left -= beside[l + 1];
    }
    if (comes && std::any_of(ws->carried().begin(), ws->carried().end(), [&](int l) { return !whole[l]; })) { stay(); comes.reset(); for (int l : ws->carried()) whole[l] = 0; }
    if (std::none_of(whole.begin(), whole.end(), [](char w) { return w; })) return;
    try {
        std::unique_ptr<OnCard, Drop> on(new OnCard(*card, card_shape())); auto& g = *card; const auto put = [&](const QMat& m) { return GpuLayers::Matrix{!m.data ? -1 : m.card >= 0 ? m.card : g.put(m), m.fmt, m.nr, m.nc, m.pad}; };
        bool experts = card_knows_experts(); for (int l = 0; l < layers_; l++) experts &= !L_[l].experts || (whole[l] && held(L_[l].moe.router));
        struct Vector { int layer; uint32_t at; const float* from; int n; }; std::vector<Vector> vectors; uint64_t ground = 0;  // all rooms lie one behind the other
        for (int l = 0; l < layers_; l++) {
            const Layer& L = L_[l]; GpuLayers::Layer y; y.from = L.from; if (!whole[l]) { on->steps.layer.push_back(y); continue; }
            y.q = put(L.q); y.k = put(L.k); y.v = put(L.v); y.qkv = put(L.qkv); y.o = put(L.o); y.pass = put(L.og); y.gate = put(L.gate); y.up = put(L.up); y.down = put(L.down); y.own_gate = put(L.lgate); y.own = put(L.lproj);
            y.heads = L.heads; y.kv_heads = L.kv_heads; y.len = L.key; y.rope = L.local; y.ring = uint32_t(card_ring(L)); y.home = uint32_t(ring(L)); y.window = uint32_t(window(L)); y.scale = L.scale; y.rotate = L.rotate; y.aside = L.router && L.experts; y.feeds = L.up.data && (y.aside || !L.experts);
            uint32_t at = 0; const auto vec = [&](uint32_t& to, const float* v, int n) { if (v) vectors.push_back({l, to = at, v, n}), at += uint32_t(n); };
            if (L.from == l) { const uint32_t each = uint32_t(uint64_t(y.ring) * L.kv_heads * L.key / 2); y.values = each; at = 2 * each; }
            const int H = L.heads * L.key, G = L.kv_heads * L.key; vec(y.before, L.an, dim_); vec(y.after, L.pan, dim_); vec(y.ffn_before, L.fn, dim_); vec(y.ffn_after, y.aside ? L.pdn : L.pfn, dim_); vec(y.own_after, L.lpn, dim_);
            vec(y.q_norm, L.qn, L.key); vec(y.k_norm, L.kn, L.key); vec(y.v_norm, norm_values_ ? ones_.data() : nullptr, L.key); vec(y.q_bias, L.qb, H); vec(y.k_bias, L.kb, G); vec(y.v_bias, L.vb, G); vec(y.bias, L.ob, dim_); vec(y.sinks, L.sinks, L.heads);
            if (experts && L.experts) {
                const auto& m = L.moe; y.experts = true; y.router = put(m.router); vec(y.expert_norm, L.router ? L.en : L.fn, dim_); if (L.router) vec(y.route_norm, L.router, dim_), vec(y.expert_after, L.pen, dim_); else y.route_norm = y.expert_norm;
                const int E = rule_.experts; vec(y.factor, m.factor, E); vec(y.tilt, m.tilt, E); vec(y.gate_bias, m.gb, E * rule_.ff); vec(y.up_bias, m.ub, E * rule_.ff); vec(y.down_bias, m.db, E * dim_);
                if (y.aside) vec(y.sum_after, L.pfn, dim_);
            }
            y.bytes = uint64_t(std::max(at, 1u)) * 4; y.room = {0, uint32_t(ground / 4)}; ground += y.bytes;
            on->steps.layer.push_back(y);
        }
        if (whole.back() && head_.card >= 0) { on->steps.end = {put(head_), g.room(size_t(dim_) * 4, false)}; g.write(on->steps.end.norm, out_norm_, size_t(dim_) * 4); }
        ground = align_up(ground, kPage); on->whole = std::move(whole); guesser_on_card(*on, ground); std::optional<Gpu::Block> at;  // whole pages, as what is left for experts is counted in those
        if (experts) try {
            const uint64_t taken = opt.card_besides + ground; on->steps.take_experts(*ws, g.left() - std::min(g.left(), taken), &pool, ground, opt.card_besides); const auto& s = *on->steps.store; at = s.ground();
            for (int p : s.pools()) card_experts += p; card_experts -= card_lent = s.lent(); with_experts_ = card_experts == rule_.experts * std::count_if(L_.begin(), L_.begin() + layers_, [](const Layer& L) { return L.experts; }) ? opt.max_batch : GpuLayers::kFew;  // a longer pass goes layer by layer if experts have to take turns, see run_on_card()
        } catch (const GpuError&) {}  // else they are computed here
        on->lends = at.has_value(); if (!at) at = g.room(ground, false); on->ground = *at;
        const auto settle = [&](GpuLayers::Layer& y) { y.room = {at->arena, at->at + y.room.at}; }; for (int l = 0; l < layers_; l++) if (on->whole[l]) settle(on->steps.layer[l]);
        if (on->guess) for (size_t i = 0; i < on->looked.size(); i++) if (!on->lent[i]) on->guess->layer[i].room = on->steps.layer[on->looked[i]].room;
        for (auto& v : vectors) g.write({at->arena, on->steps.layer[v.layer].room.at + v.at}, v.from, size_t(v.n) * 4);
        card_comes = comes ? int(comes->all.size()) : 0; on->comes = std::move(comes); on_card_ = std::move(on);
    } catch (const GpuError&) { stay(); }  // else only its matrices are there
}

// The small model that the makers publish beside theirs, if it looks through all words: reading it for every guess would cost more here than a pass there.
void Transformer::guesser_on_card(OnCard& o, uint64_t ground) {
    if (!draft_ || !draft_->order.empty() || card->left() < ground + draft_->bytes) return;
    const Drafter& d = *draft_; auto& g = *card; const auto put = [&](const QMat& m) { return GpuLayers::Matrix{g.put(m), m.fmt, m.nr, m.nc, m.pad}; };
    GpuLayers::Shape s; s.dim = d.dim; s.layers = layers_; s.experts = rule_.experts; for (int i = 0; i < (window_ > 0 ? 2 : 1); i++) s.dims[i] = rope_[i].dims; s.pairs = pairs_; s.gelu = true; s.eps = eps_; s.after_eps = post_eps_; s.pads = std::max(d.in.nc, d.dim);
    for (size_t j = 0; j < d.layers.size(); j++) { const Layer& L = L_[layers_ + j]; if (!card_knows(L.from)) return; const auto& y = d.layers[j]; s.pads = std::max({s.pads, y.o.nc, y.down.nc}); s.q = std::max(s.q, y.q.nr); s.inner = std::max(s.inner, y.up.nr); s.seen = std::max<uint64_t>(s.seen, uint64_t(y.heads) * align_up(window(L) + 1, 16)); }
    try {
        auto c = std::make_unique<GpuLayers>(g, s); std::vector<int> looked; std::vector<char> lent;
        for (size_t j = 0; j < d.layers.size(); j++) if (const int l = L_[layers_ + j].from; !std::count(looked.begin(), looked.end(), l)) {
            const Layer& L = L_[l]; GpuLayers::Layer y; if (o.whole[l]) y = o.steps.layer[l]; else { y.kv_heads = L.kv_heads; y.len = L.key; y.ring = uint32_t(card_ring(L)); y.home = uint32_t(ring(L)); y.window = uint32_t(window(L)); y.values = uint32_t(uint64_t(y.ring) * L.kv_heads * L.key / 2); y.room = g.room(size_t(y.values) * 8, false); }
            y.from = int(looked.size()); looked.push_back(l); lent.push_back(!o.whole[l]); c->layer.push_back(y);
        }
        for (size_t j = 0; j < d.layers.size(); j++) {
            const auto& L = d.layers[j]; const int l = L_[layers_ + j].from; GpuLayers::Layer y; y.from = int(std::find(looked.begin(), looked.end(), l) - looked.begin()); const auto& m = c->layer[y.from];
            y.q = put(L.q); y.o = put(L.o); y.gate = put(L.gate); y.up = put(L.up); y.down = put(L.down); y.heads = L.heads; y.kv_heads = m.kv_heads; y.len = L.key; y.rope = L.local; y.ring = m.ring; y.window = m.window; y.scale = L.scale; y.rotate = y.feeds = true;
            std::vector<float> all; const auto vec = [&](uint32_t& to, const std::vector<float>& v) { to = uint32_t(all.size()); all.insert(all.end(), v.begin(), v.end()); };
            vec(y.before, L.an); vec(y.after, L.pan); vec(y.ffn_before, L.fn); vec(y.ffn_after, L.pfn); vec(y.q_norm, L.qn); y.room = g.room(all.size() * 4, false); g.write(y.room, all.data(), all.size() * 4); c->layer.push_back(y);
        }
        c->ends = {put(d.in), put(d.out), g.room(d.norm.size() * 4, false)}; g.write(c->ends.norm, d.norm.data(), d.norm.size() * 4); QMat head = d.head; head.card = g.put(d.head);
        o.guess_head = head; o.looked = std::move(looked); o.lent = std::move(lent); o.guess = std::move(c);
    } catch (const GpuError&) {}  // else it guesses here
}
const QMat* Transformer::guess_head() const { return &on_card_->guess_head; }
// What comes before the words; false: the card has not got what the guesser looks at.
bool Transformer::guess_on_card(TransformerState& s, const float* in, float* normed, float* angles[2]) {
    auto& o = *on_card_; if (!o.guess || o.at != &s || o.alive.expired() || o.held < s.len() || o.top - s.len() > GpuLayers::kTokens) return false; card_sound(); s.drafted.resize(o.guess->ends.next.nr);
    if (o.lent_top - s.len() > GpuLayers::kTokens) o.lent_held = 0;
    try {
        for (size_t i = 0; i < o.looked.size(); i++) if (o.lent[i]) o.guess->bring(int(i), o.lent_held, s.len(), [&](int, bool values) { return (values ? s.v : s.k)[o.looked[i]].p; });
        o.lent_top = o.lent_held ? std::max(o.lent_top, s.len()) : s.len(); o.lent_held = s.len(); o.guess->guess(int(o.looked.size()), in, s.len(), angles, normed, s.drafted.data());
    } catch (const GpuError& e) { lose_card(e.what()); throw; }
    return true;
}

static GpuLayers::Memory memory_of(TransformerState& s) { return [&s](int l, bool values) { return (values ? s.v : s.k)[l].p; }; }
void Transformer::card_meets(TransformerState& s, int n) {
    auto& o = *on_card_; card_sound(); if (o.lends) o.steps.reach(o.ground, s.len() + n); if (o.alive.expired() || o.at != &s) o.held = o.lent_held = 0;
    o.at = &s; o.alive = s.alive; int64_t from = std::exchange(o.held, 0); if (o.top - s.len() > GpuLayers::kTokens) from = 0;  // the last ones lie where tokens were that are looked at again
    if (!from) o.top = s.len();
    o.lent_held = std::min(o.lent_held, s.len());
    try { for (int l = 0; l < layers_; l++) if (o.whole[l]) o.steps.bring(l, std::min(from, s.len()), s.len(), memory_of(s)); } catch (const GpuError& e) { lose_card(e.what()); throw; }
    card->did.passes++;
}
int Transformer::run_on_card(TransformerState& s, int l, int n, float* x, const float* own, float* side, float* logits, int n_logits, bool& half, bool& made, bool read) {
    auto& o = *on_card_; const bool all = n <= with_experts_, alone = L_[l].experts && !all;  // alone: up to its experts
    int last = l, came = 0; const auto comes = [&](int i) { return o.comes ? o.comes->which(i) : -1; }; if (alone) last += o.whole[l]; else while (last < layers_ && o.whole[last] && (came += comes(last) >= 0) <= Gpu::kWays && (all || !L_[last].experts) && (last == l || !block_ || !std::count(block_->at.begin(), block_->at.end(), last))) last++;  // the guesser reads between two layers
    if (last == l) return l;
    std::vector<uint32_t> picks; if (read &= alone) { enter(l); o.steps.many->expect(l); picks.resize(size_t(n) * 16); if (L_[l].router) side = scratch(S_SIDE, size_t(n) * dim_); }
    for (int i = l; i < last && !alone; i++) enter(i);
    const int most = all && with_experts_ < opt.max_batch ? GpuLayers::kFew : GpuLayers::kTokens; made = last == layers_ && !alone && n_logits > 0 && n_logits <= most && o.steps.end.head && o.steps.fits(n_logits); std::vector<float> sharp(GpuLayers::kTokens);
    try { for (int i = l; i < last; i++) if (const int c = comes(i); c >= 0) o.comes->need(c); } catch (const GpuError& e) { lose_card(e.what()); throw; }
    for (int a = 0; a < n;) {
        int m = std::min(most, n - a); if (made && a + m < n && a + m > n - n_logits) m = n - n_logits - a;  // the last run has all whose logits are wanted
        for (int t = 0; t < m; t++) sharp[t] = sharpness(s.len() + a + t);
        GpuLayers::Tokens t{s.len() + a, m, x + size_t(a) * dim_, {}, sharp.data(), own ? own + size_t(a) * layers_ * own_ : nullptr, all, side ? side + size_t(a) * dim_ : nullptr, made && a + m == n ? n_logits : 0, logits, read ? &picks[size_t(a) * 16] : nullptr};
        for (int i = 0; i < 2; i++) if (!rope_[i].at.empty()) t.angles[i] = rope_[i].at.data() + size_t(a) * rope_[i].dims;
        try { o.steps.run(l, last, t, memory_of(s)); } catch (const GpuError& e) { lose_card(e.what()); throw; }
        a += m;
    }
    try { for (int i = l; i < last; i++) if (const int c = comes(i); c >= 0) o.comes->done(c); } catch (const GpuError& e) { lose_card(e.what()); throw; }
    if (std::none_of(o.whole.begin() + last, o.whole.end(), [](char w) { return w; })) o.held = s.len() + n, o.top = std::max(o.top, o.held);
    if (read) try {
        o.steps.many->count(l, picks.data(), n);
        for (int a = 0, have = 0; a < n;) {
            if (a == have && !(have += o.steps.many->bring(l, &picks[size_t(a) * 16], n - a), have > a)) throw GpuError("too little memory for experts on the graphics card");
            GpuLayers::Tokens t{0, std::min(GpuLayers::kTokens, have - a), x + size_t(a) * dim_}; t.own = own ? own + size_t(a) * layers_ * own_ : nullptr; t.aside = side ? side + size_t(a) * dim_ : nullptr; t.picks = &picks[size_t(a) * 16];
            o.steps.experts(l, t); a += t.n;
        }
    } catch (const GpuError& e) { lose_card(e.what()); throw; }
    half = alone && !read; return half ? l : last;
}

void Transformer::has_read(int n) { on_card_->steps.store->done(); on_card_->steps.many->done(n); }
bool Transformer::card_reads() const { return on_card_ && on_card_->steps.store && with_experts_ < opt.max_batch; }

}  // namespace mk
