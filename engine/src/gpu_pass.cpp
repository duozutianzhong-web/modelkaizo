#include "gpu_pass.h"

#include <cmath>
#include <cstring>

namespace mk {

std::vector<float> GpuPass::angles(const Config& c, int n, double step) {  // as the constructor of Qwen4 makes them
    std::vector<float> r(size_t(n) * 2 * c.rot);
    for (int i = 0; i < c.rot; i++) { const double f = (double)(float)(1.0 / std::pow(c.rope_theta, 2.0 * i / (2 * c.rot))); for (int p = 0; p < n; p++) { r[(size_t(p) * 2) * c.rot + i] = (float)std::cos(p * step * f); r[(size_t(p) * 2 + 1) * c.rot + i] = (float)std::sin(p * step * f); } }
    return r;
}
static GpuAttention::Shape blocks(const Config& c, const GpuPass::Size& s) { int n = 0; for (int l = 0; l < c.layers; l++) n += !c.linear[l]; return {c.heads, c.ix_heads, c.ix_budget / 4, n, s.slots, s.places, c.eps}; }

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
    for (int l = 0; l < c.layers; l++) {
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
    q_ = room(2 * H); k_ = room(G); v_ = room(G); ixq_ = room(size_t(c.ix_heads) * c.ix_dim); ixk_ = room(c.ix_dim); o_ = room(H); outs_ = room(size_t(c.top_k) * c.dim); logits_ = room(head_.nr); rows_ = room(c.ple_dim); g_.work(at * 4);
}

// The part of a layer of attention up to its choice of blocks: from the streams to everything that needs only the new tokens.
void GpuPass::attend(int layer, const Tokens& t, uint32_t y) {
    const Layer& L = layers_[layer]; const auto& at = linear_.at(); const int nc = int(align_up(c_.dim, kSuper)); const uint32_t each = uint32_t(Gpu::input_bytes(Fmt::K6, nc) / 4);
    linear_.mix(L.before, y, at.inject, t.n, at.cur, at.inject_attn); g_.then(); float_.quantize(at.cur, c_.dim, nc, nc - c_.dim, t.n, record_, each); g_.then();
    product(L.q, at.cur, record_, t.n, q_); product(L.k, at.cur, record_, t.n, k_); product(L.v, at.cur, record_, t.n, v_); product(L.ixq, at.cur, record_, t.n, ixq_); product(L.ixk, at.cur, record_, t.n, ixk_); g_.then();
    attention_.remember(L.attention, k_, v_, ixk_); attention_.query(L.attention, q_, ixq_); g_.then();
}

int GpuPass::run(const Tokens& t, const std::function<void(int, int, uint8_t*)>& block) {
    if (t.n < 1 || t.n > size_.most || t.logits > t.n) throw GpuError("too much at once");
    const int n = t.n, D = c_.dim, S = c_.streams; const auto& at = linear_.at(); const size_t res = size_t(at.res) * 4, W = size_t(D) * S; run_.clear();
    run_.add({[&, n](uint32_t) {
        for (int i = 0; i < n; i++) for (int s = 0; s < S; s++) std::memcpy(g_.there() + res + (size_t(i) * S + s) * D * 4, t.embed + size_t(i) * D, size_t(D) * 4);
        std::memcpy(g_.there() + size_t(rows_) * 4, t.ngram, size_t(n) * c_.ple_dim * 4);
        g_.up(res, n * W * 4); g_.up(size_t(rows_) * 4, size_t(n) * c_.ple_dim * 4); attention_.start(t.mem, n, t.slots); g_.then();
    }, {}});
    for (int l = 0, done = 0; l < c_.layers; l++) {  // done: layers of the linear kind up to this one. What comes after a stop is put into the next list anew
        const Layer& L = layers_[l]; done += L.linear >= 0; const uint32_t y = l && l != c_.ple_layer ? at.y : LinearLayers::kNone;
        if (l == c_.ple_layer) run_.add({[=, this, &t, &at](uint32_t) {
            if (l) { float_.streams(at.res, at.y, at.inject, last_.norm, at.xn, n, S, D, c_.eps); g_.then(); }  // for what the streams take up: the norm is not needed
            ngram_.add(history, t.P, n, rows_, at.res); g_.then();
        }, {}});
        const auto choose = [this, &L, &at, l, n](uint32_t stage) { g_.then(); mix_.choose(L.moe, at.mid, n); g_.then(); experts_.look(l, stage, mix_.at().picks, n, at.mid, mix_.at().record); g_.then(); };
        const auto supply = [this, l, done](const GpuRun::Report& r) { linear_.ran(state, 0, done); experts_.supply(l, r); };
        if (L.linear >= 0) run_.add({[=, this, &t, &L](uint32_t stage) { linear_.add(state, L.linear, t.P, n, y); choose(stage); }, supply});
        else {
            run_.add({[=, this, &t, &L](uint32_t stage) { attend(l, t, y); attention_.choose(L.attention, stage); g_.then(); },
                [&, done](const GpuRun::Report& r) { linear_.ran(state, 0, done); attention_.bring(L.attention, r, [&](int slot, uint8_t* to) { block(L.attention, slot, to); }); }});
            run_.add({[=, this, &at, &L](uint32_t stage) {
                attention_.attend(L.attention, o_, uint32_t((Gpu::floats(L.o.fmt) ? size_t(L.o.nc) * 4 : Gpu::input_bytes(L.o.fmt, L.o.nc)) / 4), Gpu::floats(L.o.fmt)); g_.then();
                product(L.o, o_, o_, n, at.y); g_.then(); linear_.mix(L.after, at.y, at.inject_attn, n, at.mid, at.inject); choose(stage);
            }, supply});
        }
        run_.add({[=, this, &at, &L](uint32_t) { experts_.compute(l, mix_.at().picks, mix_.at().record, n, outs_); mix_.shared(L.moe, n); g_.then(); mix_.sum(n, outs_, at.y); g_.then(); }, {}});
    }
    run_.add({[=, this, &t, &at](uint32_t) {
        linear_.mix(last_, at.y, at.inject, n, at.cur, LinearLayers::kNone); g_.then(); g_.down(res, n * W * 4); if (!t.logits) return;
        const uint32_t from = at.cur + uint32_t(n - t.logits) * D, each = uint32_t(Gpu::input_bytes(Fmt::K6, head_.nc) / 4);
        if (!Gpu::floats(head_.fmt)) { float_.quantize(from, D, head_.nc, head_.pad, t.logits, record_, each); g_.then(); }
        product(head_, from, record_, t.logits, logits_); g_.then(); g_.down(size_t(logits_) * 4, size_t(t.logits) * head_.nr * 4);
    }, {}});
    try { const int lists = run_.run(); linear_.ran(state, 0, linear_.layers()); return lists; } catch (...) { linear_.ran(state, 0, 0); throw; }
}

}  // namespace mk
