#include "gpu_pass.h"

#include <cmath>
#include <cstring>

namespace mk {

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
    linear_(g, shape(c), s.most, size_t(s.words) * 4), mix_(g, {c.dim, c.experts, c.top_k, ws.dir.rows("blk.0.ffn_up_shexp.weight")}, s.most, linear_.at().end),
    attention_(g, blocks(c, s), uint32_t(align_up(mix_.at().end, 64) / 4), angles(c, 1024, 1).data(), angles(c, 2048, 1024).data()),
    ngram_(g, {c.dim, c.streams, c.ple_dim, c.eps}, source(c, ws), s.most, align_up(align_up(mix_.at().end, 64) + GpuAttention::work(blocks(c, s)), 64)), float_(g) {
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
    q_ = room(2 * H); k_ = room(G); v_ = room(G); ixq_ = room(size_t(c.ix_heads) * c.ix_dim); ixk_ = room(c.ix_dim); o_ = room(H); outs_ = room(size_t(c.top_k) * c.dim); logits_ = room(head_.nr); rows_ = room(c.ple_dim); blocks_ = uint32_t(at); at += size_t(attention) * kDone * GpuAttention::kBlock / 4;
    if (int(c.linear.size()) > c.layers) {
        const std::string b = "blk." + std::to_string(c.layers) + ".nextn."; ahead_ = std::make_unique<GpuAhead>(g, GpuAhead::Source{ws.mat(b + "eh_proj.weight"), ws.vec(b + "enorm.weight"), ws.vec(b + "hnorm.weight")}, c.dim, c.streams, c.eps);
        guess_ = linear_.put(LinearLayers::MixSource{ws.vec(b + "hc_head_norm.weight"), ws.mat(b + "hc_head_down.weight"), ws.mat(b + "hc_head_up.weight")}); embed_ = room(c.dim); joined_ = room(GpuAhead::input_bytes(c.dim, c.streams) / 4);
    }
    g_.work(at * 4); state_ = linear_.new_state(); history_ = ngram_.history();
}

uint64_t GpuPass::bytes(const Config& c, const WeightStore& ws, const Size& s) {
    struct : GpuExperts { void look(int, uint32_t, uint32_t, int, uint32_t, uint32_t) override {} void supply(int, const GpuRun::Report&) override {} void compute(int, uint32_t, uint32_t, int, uint32_t) override {} } none;
    const auto g = Gpu::plan(); GpuPass(*g, c, ws, s, none); return g->used();
}

uint64_t GpuPass::for_blocks(const Config& c, const Size& s) { return GpuAttention::work(blocks(c, s)); }

void GpuPass::open(const Qwen4State& s) {
    if (!s.fresh.empty() || !s.pictures.empty()) throw GpuError("a conversation that the card cannot take over as it is");
    const int64_t P = s.len(), M = s.mem_len; const int tail = int(M & 3); std::vector<float> none;
    for (int i = 0; i < int(s.lin.size()); i++) { int64_t base = s.lin[i].base; linear_.put(state_, i, P, host(s.lin[i], &base)); }
    ngram_.put(history_, P, s.ple.as<float>()); attention_.open({s.slots.begin(), s.slots.begin() + (M + 3) / 4});
    if (ahead_ && P) { none.resize(size_t(c_.dim) * c_.streams); ahead_->put(P, s.ahead && s.ahead->ready ? s.ahead->h.as<float>() : none.data()); }
    for (int l = 0; l < int(s.attn.size()); l++) {
        const auto& a = s.attn[l]; if (s.high) attention_.put_index(l, 0, int(align_up(s.high, 16)), a.index.p, a.index_scale.as<float>()); if (!tail) continue;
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
// The stages of a layer of either kind. y: where the result of the layer before lies, or kNone. done: linear layers up to this one; what comes after a stop is put into the next list anew.
void GpuPass::add(int l, int64_t P, int n, uint32_t y, int done, const Read& block) {
    const Layer& L = layers_[l]; const auto& at = linear_.at();
    const auto choose = [this, &L, &at, l, n](uint32_t stage) { g_.then(); mix_.choose(L.moe, at.mid, n); g_.then(); experts_.look(l, stage, mix_.at().picks, n, at.mid, mix_.at().record); g_.then(); };
    const auto supply = [this, l, done](const GpuRun::Report& r) { linear_.ran(state_, 0, done); experts_.supply(l, r); };
    if (L.linear >= 0) run_.add({[=, this, &L](uint32_t stage) { linear_.add(state_, L.linear, P, n, y, mix_.at().record, mix_.at().nc); choose(stage); }, supply});
    else {
        run_.add({[=, this, &L](uint32_t stage) { attend(L, n, y, true); attention_.choose(L.attention, stage); g_.then(); },
            [this, &L, &block, done](const GpuRun::Report& r) { linear_.ran(state_, 0, done); attention_.bring(L.attention, r, [&](int slot, uint8_t* to) { block(L.attention, slot, to); }); }});
        run_.add({[=, this, &at, &L](uint32_t stage) {
            attention_.attend(L.attention, o_, uint32_t((Gpu::floats(L.o.fmt) ? size_t(L.o.nc) * 4 : Gpu::input_bytes(L.o.fmt, L.o.nc)) / 4), Gpu::floats(L.o.fmt)); g_.then();
            product(L.o, o_, o_, n, at.y); g_.then(); linear_.mix(L.after, at.y, at.inject_attn, n, at.mid, at.inject, mix_.at().record, mix_.at().nc); choose(stage);
        }, supply});
    }
    run_.add({[=, this, &at, &L](uint32_t) { mix_.shared(L.moe, n); experts_.compute(l, mix_.at().picks, mix_.at().record, n, outs_); g_.then(); mix_.sum(n, outs_, at.y); g_.then(); }, {}});
}
int GpuPass::finish(int n) { const int k = std::max(n, 1); if (k > n_) run_.share.most *= double(n_) / k; n_ = k; try { const int lists = run_.run(); linear_.ran(state_, 0, linear_.layers()); experts_.done(n, true); return lists; } catch (...) { linear_.ran(state_, 0, 0); experts_.done(n, false); throw; } }

int GpuPass::run(const Tokens& t, const Read& block) {
    if (t.n < 1 || t.n > size_.most || t.logits > t.n) throw GpuError("too much at once");
    const int n = t.n, D = c_.dim, S = c_.streams, nc = int(align_up(D, kSuper)); const auto& at = linear_.at(); const size_t res = size_t(at.res) * 4, W = size_t(D) * S; run_.clear();
    run_.add({[&, n](uint32_t) {
        for (int i = 0; i < n; i++) for (int s = 0; s < S; s++) std::memcpy(g_.there() + res + (size_t(i) * S + s) * D * 4, t.embed + size_t(i) * D, size_t(D) * 4);
        std::memcpy(g_.there() + size_t(rows_) * 4, t.ngram, size_t(n) * c_.ple_dim * 4); g_.up(res, n * W * 4); g_.up(size_t(rows_) * 4, size_t(n) * c_.ple_dim * 4);
        if (ahead_) { std::memcpy(g_.there() + size_t(embed_) * 4, t.embed, size_t(n) * D * 4); g_.up(size_t(embed_) * 4, size_t(n) * D * 4); }
        attention_.start(t.mem, n, t.slots); g_.then();
    }, {}});
    for (int l = 0, done = 0; l < c_.layers; l++) {
        if (l == c_.ple_layer) run_.add({[=, this, &t, &at](uint32_t) {
            if (l) { float_.streams(at.res, at.y, at.inject, last_.norm, at.xn, n, S, D, c_.eps); g_.then(); }  // for what the streams take up: the norm is not needed
            ngram_.add(history_, t.P, n, rows_, at.res); g_.then();
        }, {}});
        done += layers_[l].linear >= 0; add(l, t.P, n, l && l != c_.ple_layer ? at.y : LinearLayers::kNone, done, block);
    }
    run_.add({[=, this, &t, &at](uint32_t) {
        linear_.mix(last_, at.y, at.inject, n, at.cur, LinearLayers::kNone, record_, nc); g_.then(); if (ahead_) ahead_->keep(t.P, n, at.res);
        if (t.logits) { const uint32_t skip = uint32_t(n - t.logits); product(head_, at.cur + skip * D, record_ + skip * uint32_t(Gpu::input_bytes(head_.fmt, head_.nc) / 4), t.logits, logits_); }
        g_.then(); if (t.logits) g_.down(size_t(logits_) * 4, size_t(t.logits) * head_.nr * 4);
        if (ahead_) { ahead_->input(t.P, n, embed_, joined_, at.res); g_.then(); attend(layers_.back(), n, LinearLayers::kNone, false); }  // for its guesses it has to remember these tokens
        const int first = int(t.mem / 4), done = int((t.mem + n) / 4) - first; if (chose(t.mem + n)) attention_.down_choices();
        for (const Layer& L : layers_) if (L.attention >= 0) { attention_.down_records(L.attention); for (int i = 0; i < done; i++) attention_.down_block(L.attention, t.slots[i], size_t(blocks_) * 4 + (size_t(L.attention) * kDone + i) * GpuAttention::kBlock); }
    }, {}});
    return finish(n);
}

int GpuPass::guess(const Guess& t, const Read& block) {
    if (!ahead_) throw GpuError("the model has no look-ahead layer");
    const int D = c_.dim, il = c_.layers; const auto& at = linear_.at(); run_.clear();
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
