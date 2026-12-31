#include "gpu_pass.h"

#include <cmath>
#include <cstring>

namespace mk {

#include "gpu/pass/words.inl"

std::vector<float> GpuPass::angles(const Config& c, int n, double step) {  // as the constructor of Qwen4 makes them
    std::vector<float> r(size_t(n) * 2 * c.rot);
    for (int i = 0; i < c.rot; i++) { const double f = (double)(float)(1.0 / std::pow(c.rope_theta, 2.0 * i / (2 * c.rot))); for (int p = 0; p < n; p++) { r[(size_t(p) * 2) * c.rot + i] = (float)std::cos(p * step * f); r[(size_t(p) * 2 + 1) * c.rot + i] = (float)std::sin(p * step * f); } }
    return r;
}
static GpuAttention::Shape blocks(const Config& c, const GpuPass::Size& s) { int n = 0; for (char linear : c.linear) n += !linear; return {c.heads, c.ix_heads, c.ix_budget / 4, n, s.slots, s.places, c.eps}; }

GpuNgram::Source GpuPass::source(const Config& c, const WeightStore& ws) {
    const std::string b = "blk." + std::to_string(c.ple_layer) + ".ple_"; const auto V = [&](const char* n) { return ws.vec(b + n + ".weight"); };
    return {ws.mat(b + "key.weight"), ws.mat(b + "value.weight"), V("norm_key"), V("norm_query"), V("norm_conv"), V("conv1d")};
}

GpuPass::GpuPass(Gpu& g, const Config& c, const WeightStore& ws, const Size& s, GpuExperts& experts) : g_(g), c_(c), size_(s), experts_(experts), run_(g),
    linear_(g, shape(c), kTogether * s.most, size_t(s.words) * 4), mix_(g, {c.dim, c.experts, c.top_k, ws.dir.rows("blk.0.ffn_up_shexp.weight")}, kTogether * s.most, linear_.at().end),
    attention_(g, blocks(c, s), uint32_t(align_up(mix_.at().end, 64) / 4), angles(c, 1024, 1).data(), angles(c, 2048, 1024).data()),
    ngram_(g, {c.dim, c.streams, c.ple_dim, c.eps}, source(c, ws), s.most, align_up(align_up(mix_.at().end, 64) + GpuAttention::work(blocks(c, s)), 64)), float_(g), keep_(g.shader(k_keep, sizeof k_keep)), long_(g) {
    if (c.kv_heads != GpuAttention::kKeyHeads || c.head_dim != GpuAttention::kHeadDim || c.rot != GpuAttention::kRot || c.ix_dim != GpuAttention::kIxDim || c.block != 4) throw GpuError("a model of a size the card's programs do not know");
    int attention = 0;
    for (int l = 0; l < int(c.linear.size()); l++) {  // the look-ahead layer comes last
        const std::string b = "blk." + std::to_string(l) + "."; const auto M = [&](const char* n) { return ws.mat(b + n + ".weight"); }; const auto V = [&](const char* n) { return ws.vec(b + n); }; Layer y;
        const LinearLayers::MixSource before{V("hc_attn_norm.weight"), M("hc_attn_down_inject"), M("hc_attn_up")}, after{V("hc_ffn_norm.weight"), M("hc_ffn_down_inject"), M("hc_ffn_up")};
        if (c.linear[l]) y.linear = linear_.put(LinearLayers::Source{before, after, M("attn_qkv_gate"), M("ssm_beta_alpha"), M("ssm_out"), V("ssm_a"), V("ssm_dt.bias"), V("ssm_norm.weight"), V("ssm_conv1d.weight")});
        else {
            y.attention = attention++; y.before = linear_.put(before); y.after = linear_.put(after); y.q = put(M("attn_q")); y.k = put(M("attn_k")); y.v = put(M("attn_v")); y.o = put(M("attn_output")); y.ixq = put(M("indexer.q_proj")); y.ixk = put(M("indexer.k_proj"));
            attention_.norms(y.attention, V("attn_k_norm.weight"), V("attn_q_norm.weight"), V("indexer.q_norm.weight"), V("indexer.k_norm.weight"));
            for (const Matrix* m : {&y.q, &y.k, &y.v, &y.ixq, &y.ixk}) if (m->pad && Gpu::floats(m->fmt)) throw GpuError("a matrix of another shape");
        }
        y.moe = mix_.put(M("ffn_gate_inp"), M("ffn_gate_shexp"), M("ffn_up_shexp"), M("ffn_down_shexp"), V("ffn_gate_inp_shexp.weight")); layers_.push_back(std::move(y));
    }
    last_ = linear_.put(LinearLayers::MixSource{ws.vec("output_hc_norm.weight"), ws.mat("output_hc_down.weight"), ws.mat("output_hc_up.weight")}); head_ = put(ws.mat("output.weight"));
    size_t at = align_up(ngram_.end(), 64) / 4; const auto room = [&](size_t each) { const size_t a = at; at += align_up(each * s.most, 16); return uint32_t(a); };
    const size_t H = size_t(c.heads) * c.head_dim, G = size_t(c.kv_heads) * c.head_dim; record_ = room(Gpu::input_bytes(Fmt::K6, int(align_up(c.dim, kSuper))) / 4);
    q_ = room(2 * H); k_ = room(G); v_ = room(G); ixq_ = room(size_t(c.ix_heads) * c.ix_dim); ixk_ = room(c.ix_dim); o_ = room(H); outs_ = room(size_t(kTogether) * c.top_k * c.dim); logits_ = room(head_.nr); rows_ = room(size_t(kTogether) * c.ple_dim); blocks_ = uint32_t(at); at += size_t(attention) * kDone * GpuAttention::kBlock / 4;
    if (int(c.linear.size()) > c.layers) {
        const std::string b = "blk." + std::to_string(c.layers) + ".nextn."; ahead_ = std::make_unique<GpuAhead>(g, GpuAhead::Source{ws.mat(b + "eh_proj.weight"), ws.vec(b + "enorm.weight"), ws.vec(b + "hnorm.weight")}, c.dim, c.streams, c.eps);
        guess_ = linear_.put(LinearLayers::MixSource{ws.vec(b + "hc_head_norm.weight"), ws.mat(b + "hc_head_down.weight"), ws.mat(b + "hc_head_up.weight")}); embed_ = room(c.dim); joined_ = room(GpuAhead::input_bytes(c.dim, c.streams) / 4);
    }
    long_.share = {2}; g_.work(std::max(at, logits_ + kSlices * back_each() / 4) * 4); state_ = linear_.new_state(); history_ = ngram_.history();
}

uint64_t GpuPass::bytes(const Config& c, const WeightStore& ws, const Size& s) {
    struct : GpuExperts { void look(int, uint32_t, uint32_t, int, uint32_t, uint32_t) override {} void supply(int, const GpuRun::Report&) override {} void compute(int, uint32_t, uint32_t, int, uint32_t) override {} } none;
    const auto g = Gpu::plan(); GpuPass(*g, c, ws, s, none).settle(); return g->used();
}

uint64_t GpuPass::remembers(const Gpu& g, const Config& c, const Size& s) { return GpuAttention::bytes(blocks(c, s), g.widest()); }
void GpuPass::settle(std::optional<Gpu::Block> at) { attention_.settle(at, [this](const GpuAttention::Used& used) { experts_.lend(used); }); }
uint64_t GpuPass::for_blocks(const Config& c, const Size& s) { return GpuAttention::work(blocks(c, s)) + (size_t(10) << 20); }

void GpuPass::open(const Qwen4State& s) {
    if (!s.fresh.empty() || !s.pictures.empty()) throw GpuError("a conversation that the card cannot take over as it is");
    const int64_t P = s.len(), M = s.mem_len; const int tail = int(M & 3); std::vector<float> none;
    for (int i = 0; i < int(s.lin.size()); i++) { int64_t base = s.lin[i].base; linear_.put(state_, i, P, host(s.lin[i], &base)); }
    ngram_.put(history_, P, s.ple.as<float>()); std::vector<GpuAttention::Index> index; for (auto& a : s.attn) index.push_back({a.index.p, a.index_scale.as<float>()});
    attention_.open({s.slots.begin(), s.slots.begin() + (M + 3) / 4}, index);
    if (ahead_ && P) { none.resize(size_t(c_.dim) * c_.streams); ahead_->put(P, s.ahead && s.ahead->ready ? s.ahead->h.as<float>() : none.data()); }
    for (int l = 0; l < int(s.attn.size()); l++) {
        const auto& a = s.attn[l]; if (!tail) continue;
        attention_.put_raw(l, M - tail, tail, &a.raw[size_t((M - tail) % (2 * kChunk)) * c_.ix_dim]);
        attention_.put(l, {s.slots[size_t(M / 4)]}, [&](int slot, uint8_t* to) { std::memcpy(to, s.kv->held(l, slot), KvStore::kBlock); std::memcpy(to + KvStore::kBlock, a.scale.as<uint16_t>() + size_t(slot) * 16, 32); });
    }
}
void GpuPass::close(Qwen4State& s) {
    const int64_t P = s.len(), M = s.mem_len; const int tail = int(M & 3);
    for (int i = 0; i < int(s.lin.size()); i++) { linear_.get(state_, i, P, host(s.lin[i], &s.lin[i].base)); s.lin[i].held = 0; }
    ngram_.get(history_, P, s.ple.as<float>()); s.ple_held = 0; if (ahead_ && s.ahead && P) { ahead_->get(P, s.ahead->h.as<float>()); s.ahead->ready = true; s.ahead->held = 0; }
    if (tail) for (int l = 0; l < int(s.attn.size()); l++) {
        auto& a = s.attn[l]; const int slot = s.slots[size_t(M / 4)]; attention_.get_raw(l, M - tail, tail, &a.raw[size_t((M - tail) % (2 * kChunk)) * c_.ix_dim]);
        uint8_t b[GpuAttention::kBlock]; attention_.get(l, slot, b); std::memcpy(s.kv->create(l, slot), b, KvStore::kBlock); std::memcpy(a.scale.as<uint16_t>() + size_t(slot) * 16, b + KvStore::kBlock, 32);
    }
}

void GpuPass::attend(const Layer& L, int n, uint32_t y, bool asks) {
    const auto& at = linear_.at(); linear_.mix(L.before, y, at.inject, n, at.cur, asks ? at.inject_attn : LinearLayers::kNone, record_, int(align_up(c_.dim, kSuper))); g_.then();
    product(L.k, at.cur, record_, n, k_); product(L.v, at.cur, record_, n, v_); product(L.ixk, at.cur, record_, n, ixk_); if (asks) { product(L.q, at.cur, record_, n, q_); product(L.ixq, at.cur, record_, n, ixq_); }
    g_.then(); attention_.remember(L.attention, k_, v_, ixk_); if (asks) attention_.query(L.attention, q_, ixq_);
    g_.then();
}
void GpuPass::attended(const Layer& L, int n) {
    const auto& at = linear_.at(); attention_.attend(L.attention, o_, uint32_t((Gpu::floats(L.o.fmt) ? size_t(L.o.nc) * 4 : Gpu::input_bytes(L.o.fmt, L.o.nc)) / 4), Gpu::floats(L.o.fmt)); g_.then();
    product(L.o, o_, o_, n, at.y); g_.then(); linear_.mix(L.after, at.y, at.inject_attn, n, at.mid, at.inject, mix_.at().record, mix_.at().nc);
}
void GpuPass::hash(int l, int64_t P, int n) {
    const auto& at = linear_.at(); if (l) { float_.streams(at.res, at.y, at.inject, last_.norm, at.xn, n, c_.streams, c_.dim, c_.eps); g_.then(); }  // for what the streams take up: the norm is not needed
    for (int i = 0, k; i < n; i += k) { k = std::min(n - i, size_.most); ngram_.add(history_, P + i, k, rows_ + uint32_t(i * c_.ple_dim), at.res + uint32_t(i * c_.streams * c_.dim)); g_.then(); }
}
void GpuPass::last(int64_t P, int n, int logits) {
    const auto& at = linear_.at(); const int D = c_.dim, nc = int(align_up(D, kSuper)); linear_.mix(last_, at.y, at.inject, n, at.cur, LinearLayers::kNone, record_, nc); g_.then(); if (ahead_) ahead_->keep(P, n, at.res);
    if (logits) { const uint32_t skip = uint32_t(n - logits); product(head_, at.cur + skip * D, record_ + skip * uint32_t(Gpu::input_bytes(head_.fmt, head_.nc) / 4), logits, logits_); }
    g_.then(); if (logits) g_.down(size_t(logits_) * 4, size_t(logits) * head_.nr * 4);
    if (ahead_) { ahead_->input(P, n, embed_, joined_, at.res); g_.then(); }
}
// The stages of a layer of either kind. y: where the result of the layer before lies, or kNone. done: linear layers up to this one; what comes after a stop is put into the next list anew.
void GpuPass::add(int l, int64_t P, int n, uint32_t y, int done, const Read& block) {
    const Layer& L = layers_[l]; const auto& at = linear_.at();
    const auto choose = [this, &L, &at, l, n](uint32_t stage) { g_.then(); mix_.choose(L.moe, at.mid, n); g_.then(); experts_.look(l, stage, mix_.at().picks, n, at.mid, mix_.at().record); g_.then(); };
    const auto supply = [this, l, done](const GpuRun::Report& r) { linear_.ran(state_, 0, done); experts_.supply(l, r); };
    if (L.linear >= 0) run_.add({[=, this, &L](uint32_t stage) { linear_.add(state_, L.linear, P, n, y, mix_.at().record, mix_.at().nc); choose(stage); }, supply});
    else {
        run_.add({[=, this, &L](uint32_t stage) { attend(L, n, y, true); attention_.choose(L.attention, stage); g_.then(); },
            [this, &L, &block, done](const GpuRun::Report& r) { linear_.ran(state_, 0, done); attention_.bring(L.attention, r, [&](int slot, uint8_t* to) { block(L.attention, slot, to); }); }});
        run_.add({[=, this, &L](uint32_t stage) {
            attended(L, n); choose(stage);
        }, supply});
    }
    run_.add({[=, this, &at, &L](uint32_t) { mix_.shared(L.moe, n); experts_.compute(l, mix_.at().picks, mix_.at().record, n, outs_); g_.then(); mix_.sum(n, outs_, at.y); g_.then(); }, {}});
}
int GpuPass::finish(int n) { const int k = std::max(n, 1); if (k > n_) run_.share.most *= double(n_) / k; n_ = k; try { const int lists = run_.run(); linear_.ran(state_, 0, linear_.layers()); experts_.done(n, true); return lists; } catch (...) { linear_.ran(state_, 0, 0); experts_.done(n, false); throw; } }

int GpuPass::run(const Tokens& t, const Read& block) {
    if (t.n < 1 || t.n > size_.most || t.logits > t.n) throw GpuError("too much at once");
    attention_.reach(t.mem, t.n, t.slots); const int n = t.n, D = c_.dim, S = c_.streams; const auto& at = linear_.at(); const size_t res = size_t(at.res) * 4, W = size_t(D) * S; run_.clear();
    run_.add({[&, n](uint32_t) {
        for (int i = 0; i < n; i++) for (int s = 0; s < S; s++) std::memcpy(g_.there() + res + (size_t(i) * S + s) * D * 4, t.embed + size_t(i) * D, size_t(D) * 4);
        std::memcpy(g_.there() + size_t(rows_) * 4, t.ngram, size_t(n) * c_.ple_dim * 4); g_.up(res, n * W * 4); g_.up(size_t(rows_) * 4, size_t(n) * c_.ple_dim * 4);
        if (ahead_) { std::memcpy(g_.there() + size_t(embed_) * 4, t.embed, size_t(n) * D * 4); g_.up(size_t(embed_) * 4, size_t(n) * D * 4); }
        attention_.start(t.mem, n, t.slots); g_.then();
    }, {}});
    for (int l = 0, done = 0; l < c_.layers; l++) {
        if (l == c_.ple_layer) run_.add({[=, this, &t](uint32_t) { hash(l, t.P, n); }, {}});
        done += layers_[l].linear >= 0; add(l, t.P, n, l && l != c_.ple_layer ? at.y : LinearLayers::kNone, done, block);
    }
    run_.add({[=, this, &t](uint32_t) {
        last(t.P, n, t.logits); if (ahead_) attend(layers_.back(), n, LinearLayers::kNone, false);  // for its guesses it has to remember these tokens
        const int first = int(t.mem / 4), done = int((t.mem + n) / 4) - first; if (chose(t.mem + n)) attention_.down_choices();
        for (const Layer& L : layers_) if (L.attention >= 0) { attention_.down_records(L.attention); for (int i = 0; i < done; i++) attention_.down_block(L.attention, t.slots[i], size_t(blocks_) * 4 + (size_t(L.attention) * kDone + i) * GpuAttention::kBlock); }
    }, {}});
    return finish(n);
}

std::vector<GpuPass::Kept> GpuPass::kept() const {
    const auto& at = linear_.at(); const auto& m = mix_.at(); const uint32_t D = uint32_t(c_.dim), S = uint32_t(c_.streams);
    return {{at.res, S * D}, {at.inject, S}, {m.record, m.step_record}, {m.picks, 2 * uint32_t(c_.top_k)}, {m.low, m.step_low}, {m.share, 1}, {0, D}, {rows_, uint32_t(c_.ple_dim)}, {at.y, D}};
}
size_t GpuPass::waiting() const { size_t n = 0; for (auto& k : kept()) n += k.words * 4; return n; }
void GpuPass::widen(int tokens, bool own) { if (own) for (auto& k : kept()) waits_.push_back(g_.room(size_t(tokens) * k.words * 4, false)); wide_ = tokens; }
void GpuPass::keep(int what, int token, int n, bool out, uint32_t to, int times) {
    const Kept k = kept()[what]; const Gpu::Block b = waits_[what]; const uint32_t push[] = {b.at + uint32_t(token) * k.words, to ? to : k.at, uint32_t(n), k.words, uint32_t(times), out};
    g_.step(keep_, {}, b.arena, push, sizeof push, uint32_t((size_t(n) * k.words * times + 63) / 64));
}

void GpuPass::read(const Long& r, const Read& block) {
    const Tokens& t = r.tokens; const int K = c_.top_k, V = head_.nr, most = size_.most, layers = c_.layers; const auto& at = linear_.at(); const size_t each = back_each(), records = size_t(kDone) * GpuAttention::kBlock, chosen = records + kDone * GpuAttention::kRecord, looks = chosen + size_t(most) * 2 * K * 4;
    if (t.n < 1 || t.n > wide_ || t.logits > t.n) throw GpuError("too much at once");
    struct Slice { int at, n, logits; }; std::vector<Slice> slices; for (int a = 0, n; a < t.n; a += n) { n = (t.n - a) % most ? (t.n - a) % most : most; slices.push_back({a, n, std::clamp(a + n - (t.n - t.logits), 0, n)}); }
    struct Lent { GpuPass& p; bool is; ~Lent() { if (is) p.waits_.clear(), p.g_.lends(0); } } lent{*this, waits_.empty()};
    if (lent.is) { auto to = g_.lends ? g_.lends(size_t(t.n) * waiting()) : std::nullopt; if (!to) { lent.is = false; throw GpuError("no room for a long text"); } for (auto& k : kept()) { waits_.push_back(*to); to->at += uint32_t(t.n) * k.words; } }
    std::vector<uint32_t> picks(size_t(t.n) * 2 * K), made; const int all = int(slices.size());
    try {
        g_.write(waits_[EMBED], t.embed, size_t(t.n) * c_.dim * 4); g_.write(waits_[HASHED], t.ngram, size_t(t.n) * c_.ple_dim * 4); attention_.reach(t.mem, t.n, t.slots); attention_.begin(t.mem, t.n, t.slots);
        for (int l = 0; l <= layers; l++) {  // the experts of the layer before, then this one up to the choice of its own; at the end what comes after all layers
            const bool over = l == layers; const Layer* L = !over ? &layers_[l] : ahead_ ? &layers_.back() : nullptr; const int attention = L ? L->attention : -1; made.assign(over ? 0 : picks.size(), 0);
            for (int from = 0, end; from < all; from = end) {
                end = std::min(all, from + kSlices); if (over) { if (slices[from].logits) end = from + 1; else for (int i = from; i < end; i++) if (slices[i].logits) end = i; }  // logits come back alone
                if (l) { const int a = slices[from].at, have = a + experts_.bring(l - 1, &picks[size_t(a) * 2 * K], slices[end - 1].at + slices[end - 1].n - a); while (end > from && slices[end - 1].at + slices[end - 1].n > have) end--; if (end == from) throw GpuError("too little memory for experts on the graphics card"); }
                if (!over && !from) experts_.expect(l);
                const auto back = [&](int i) { return over && slices[i].logits ? size_t(blocks_) * 4 : size_t(logits_) * 4 + (i - from) * each; };
                int told = from; const auto tell = [&](int to) {  // what the slices before this one have sent back
                    for (; told < to; told++) {
                        const Slice& s = slices[told]; const uint8_t* b = g_.back() + back(told); const int64_t M = t.mem + s.at; if (!over) std::memcpy(&made[size_t(s.at) * 2 * K], b + chosen, size_t(s.n) * 2 * K * 4);
                        if (attention < 0) continue;
                        for (int64_t i = M / 4; i < (M + s.n) / 4; i++) r.done(attention, int(i - t.mem / 4), b + (i - M / 4) * GpuAttention::kBlock, b + records + (i - M / 4) * GpuAttention::kRecord);
                        for (int k = 0; k < s.n && !over; k++) if (chose(M + k + 1)) r.looked(attention, s.at + k, attention_.choice(attention, M + k, b + looks + size_t(k) * (c_.ix_budget / 4) * 4));
                    }
                };
                long_.clear();
                const auto wait = [&](int first, int stop) {  // these slices, which lie one behind the other, for their experts
                    const int token = slices[first].at, n = slices[stop - 1].at + slices[stop - 1].n - token; g_.then(); mix_.choose(L->moe, at.mid, n); g_.then(); for (int k = RES; k < BETWEEN; k++) keep(k, token, n, true);
                    for (int i = first; i < stop; i++) g_.down((size_t(mix_.at().picks) + size_t(slices[i].at - token) * 2 * K) * 4, size_t(slices[i].n) * 2 * K * 4, back(i) + chosen);
                    g_.then();
                };
                for (int first = from, stop; first < end; first = stop) {
                    stop = std::min(end, first + kTogether); const int token = slices[first].at, n = slices[stop - 1].at + slices[stop - 1].n - token; const bool one = !over && attention < 0;  // all of it together
                    long_.add({[=, this, &t, &wait](uint32_t) {
                        if (l) {
                            for (int k = one ? RES : RECORD; k < BETWEEN; k++) keep(k, token, n, false);
                            g_.then(); mix_.shared(layers_[l - 1].moe, n); experts_.compute(l - 1, mix_.at().picks, mix_.at().record, n, outs_); g_.then(); mix_.sum(n, outs_, at.y);
                        } else if (one) keep(EMBED, token, n, false, at.res, c_.streams);
                        if (one && l == c_.ple_layer) keep(HASHED, token, n, false);
                        g_.then(); if (!one) { if (l) keep(MADE, token, n, true), g_.then(); return; }
                        if (l == c_.ple_layer) hash(l, t.P + token, n);
                        linear_.add(state_, L->linear, t.P + token, n, l && l != c_.ple_layer ? at.y : LinearLayers::kNone, mix_.at().record, mix_.at().nc); wait(first, stop);
                    }, {}});
                    for (int i = first; i < stop && !one; i++) {
                        const Slice s = slices[i]; const int n = s.n; const int64_t P = t.P + s.at, M = t.mem + s.at; const uint32_t y = l && l != c_.ple_layer ? at.y : LinearLayers::kNone;
                        const auto blocks = [=, this] { for (int64_t b = M / 4; b < (M + n) / 4; b++) attention_.down_block(attention, t.slots[b - t.mem / 4], back(i) + (b - M / 4) * GpuAttention::kBlock); attention_.down_records(attention, back(i) + records); };
                        long_.add({[=, this, &t](uint32_t stage) {
                            if (l) { for (int k : {RES, INJECT, MADE}) keep(k, s.at, n, false); } else keep(EMBED, s.at, n, false, at.res, c_.streams);
                            if (l == c_.ple_layer) keep(HASHED, s.at, n, false);
                            if (over && ahead_) keep(EMBED, s.at, n, false, embed_);
                            g_.then(); if (l == c_.ple_layer) hash(l, P, n);
                            if (attention >= 0) { attention_.start(attention, M, n, size_t(logits_) * 4 + (i - from) * GpuAttention::kNews); g_.then(); }
                            if (over) { last(P, n, s.logits); if (L) { attend(*L, n, LinearLayers::kNone, false); blocks(); g_.then(); } }
                            else { attend(*L, n, y, true); attention_.choose(attention, stage); g_.then(); }
                        }, over ? std::function<void(const GpuRun::Report&)>() : [&, i, n, M](const GpuRun::Report& report) {
                            tell(i); attention_.back_to(attention, M, n); attention_.bring(attention, report, [&](int slot, uint8_t* to) { block(attention, slot, to); });
                        }});
                        if (!over) long_.add({[=, this, &wait](uint32_t) { blocks(); if (chose(M + n)) attention_.down_choices(attention, back(i) + looks); attended(*L, n); wait(i, i + 1); }, {}});
                    }
                }
                long_.run(); linear_.ran(state_, 0, linear_.layers()); if (over && slices[from].logits) { const Slice& s = slices[from]; std::memcpy(r.logits + size_t(s.at + s.n - s.logits - (t.n - t.logits)) * V, logits(), size_t(s.logits) * V * 4); }
                tell(end);
            }
            picks.swap(made); if (!over) experts_.count(l, picks.data(), t.n); if (r.between) r.between(double(l + 1) / (layers + 1));
        }
        experts_.done(t.n, false);
    } catch (...) { experts_.done(t.n, false); throw; }
}

int GpuPass::guess(const Guess& t, const Read& block) {
    if (!ahead_) throw GpuError("the model has no look-ahead layer");
    const int D = c_.dim, il = c_.layers; const auto& at = linear_.at(); run_.clear(); attention_.reach(t.mem, 1, t.slot);
    run_.add({[&](uint32_t) {
        std::memcpy(g_.there() + size_t(embed_) * 4, t.embed, size_t(D) * 4); g_.up(size_t(embed_) * 4, size_t(D) * 4); attention_.start(t.mem, 1, t.slot); g_.then();
        for (int l = 0; l < il; l++) if (layers_[l].attention >= 0) attention_.follow(layers_[l].attention);
        ahead_->input(t.P, 1, embed_, joined_, at.res); g_.then();
    }, {}});
    add(il, t.P, 1, LinearLayers::kNone, 0, block);
    run_.add({[&](uint32_t) {
        linear_.mix(guess_, at.y, at.inject, 1, at.cur, LinearLayers::kNone, record_, int(align_up(D, kSuper))); g_.then(); ahead_->keep(t.P, 1, at.res); size_t to = logits_;
        for (auto [first, end] : t.rows) { product(head_, at.cur, record_, 1, uint32_t(to), first, end); to += size_t(std::min(end, head_.nr / kRows) - first) * kRows; }
        g_.then(); g_.down(size_t(logits_) * 4, (to - logits_) * 4);
    }, {}});
    return finish(0);
}

}  // namespace mk
