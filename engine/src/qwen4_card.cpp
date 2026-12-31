// Passes of Qwen4 as a whole on the graphics card (gpu_pass.h), if it has room for everything but the experts. Those are computed there too
// if enough of them have room (gpu_moe.h), else here.
// One conversation at a time is there. What it needs of the attention memory comes back after each pass; the rest comes back with
// leave(), before anything that only the processor does: long passes, pictures, dropping blocks, saving.
#include <cstring>
#include <utility>

#include "gpu_moe.h"

namespace mk {

#include "gpu/pass/words.inl"

namespace {
class HostExperts : public GpuExperts {
public:
    HostExperts(Gpu& g, const Config& c, WeightStore& ws, ThreadPool& pool, const Kernels& k) : g_(g), c_(c), ws_(ws), pool_(pool), K(k), stop_(g.shader(k_stop, sizeof k_stop)) {}
    void look(int, uint32_t stage, uint32_t picks, int n, uint32_t x, uint32_t) override {
        n_ = n; picks_ = picks; x_ = x; g_.down(size_t(picks) * 4, size_t(n) * 2 * c_.top_k * 4); g_.down(size_t(x) * 4, size_t(n) * c_.dim * 4); g_.step(stop_, {}, 0, &stage, 4, 1);
    }
    void supply(int layer, const GpuRun::Report&) override {
        const int D = c_.dim, T = c_.top_k, nc = int(align_up(D, kSuper)), nf = int(align_up(c_.ff, kSuper)); const auto* x = reinterpret_cast<const float*>(g_.back()) + x_; const auto* pick = reinterpret_cast<const uint32_t*>(g_.back()) + picks_;
        std::vector<Ready> in(n_); for (int t = 0; t < n_; t++) in[t].make(K, x + size_t(t) * D, D, nc);
        std::vector<std::vector<int>> by(c_.experts); std::vector<int> all; for (int i = 0; i < n_ * T; i++) by[pick[i / T * 2 * T + i % T]].push_back(i);
        for (int e = 0; e < c_.experts; e++) if (!by[e].empty()) all.push_back(e);
        outs_.resize(size_t(n_) * T * D); const std::vector<size_t> cut = ws_.turns(layer, all);
        for (size_t k = 0; k + 1 < cut.size(); k++) {
            std::vector<int> ids(all.begin() + cut[k], all.begin() + cut[k + 1]); const std::vector<int> held = ids; ws_.acquire(layer, ids.data(), (int)ids.size()); ws_.send(); std::vector<std::pair<int, int>> jobs; for (int e : ids) for (int i : by[e]) jobs.push_back({e, i});
            std::atomic<bool> bad{false};
            pool_.dynamic((int)jobs.size(), 1, [&](int a, int end) { std::vector<float> f, u, d; Ready r; for (; a < end && !bad; a++) try {
                const auto [e, i] = jobs[a]; const Expert& w = ws_.wait(layer, e); f.assign(std::max(w.gate.nr, nf), 0); u.assign(w.up.nr, 0); d.resize(w.down.nr); const QInput& q = in[i / T].at;
                K.matmul(w.gate, &q, 1, f.data(), w.gate.nr, 0, w.gate.groups()); K.matmul(w.up, &q, 1, u.data(), w.up.nr, 0, w.up.groups()); K.silu_mul(f.data(), u.data(), c_.ff);
                r.make(K, f.data(), c_.ff, nf); K.matmul(w.down, &r.at, 1, d.data(), w.down.nr, 0, w.down.groups()); std::memcpy(&outs_[size_t(i) * D], d.data(), size_t(D) * 4);
            } catch (const std::exception&) { bad = true; } });
            ws_.release(layer, held.data(), (int)held.size()); if (bad) throw std::runtime_error("reading an expert from disk failed");
        }
        fresh_ = true;
    }
    void compute(int, uint32_t, uint32_t, int, uint32_t to) override {
        if (!fresh_) return;  // a later layer, whose turn comes after its own stop
        fresh_ = false; std::memcpy(g_.there() + size_t(to) * 4, outs_.data(), outs_.size() * 4); g_.up(size_t(to) * 4, outs_.size() * 4);
    }

private:
    struct Ready {  // an input with zeros up to nc, quantised
        std::vector<float> x, s; std::vector<int8_t> q, p; std::vector<int32_t> sum; QInput at{};
        void make(const Kernels& K, const float* from, int n, int nc) { x.assign(nc, 0); std::copy_n(from, n, x.begin()); s.resize(nc / 32); q.resize(nc); p.resize(nc); sum.resize(nc / 16); K.quantize(x.data(), nc, q.data(), p.data(), s.data(), sum.data()); at = {x.data(), q.data(), p.data(), s.data(), sum.data()}; }
    };
    Gpu& g_; const Config& c_; WeightStore& ws_; ThreadPool& pool_; const Kernels& K; int stop_, n_ = 0; uint32_t picks_ = 0, x_ = 0; std::vector<float> outs_; bool fresh_ = false;
};
}  // namespace

struct Qwen4::OnCard : GpuExperts {
    std::unique_ptr<GpuExperts> experts; GpuPass pass; Qwen4State* at = nullptr; std::weak_ptr<char> alive;
    static GpuPass::Size size(const Qwen4& m) { return {kUndo, GpuMoe::words(m.c, (int)m.ws->dir.experts.size()), int((m.opt.context + 3) / 4), m.c.ix_budget / 4 * kUndo + 12}; }
    OnCard(Qwen4& m, const GpuPass::Size& s) : pass(*m.card, m.c, *m.ws, s, *this) {
        // For long texts what waits between two layers takes a thirty-second of what experts could have, if that leaves them more than enough.
        uint64_t largest = 0; for (int l = 0; l < int(m.ws->dir.experts.size()); l++) largest = std::max<uint64_t>(largest, m.ws->dir.expert_size(l));
        const uint64_t ground = align_up(GpuPass::remembers(*m.card, m.c, s), kPage), taken = m.opt.card_besides + ground, left = m.card->left() - std::min(m.card->left(), taken); std::optional<Gpu::Block> at; const int most = int(std::min<uint64_t>(m.opt.max_batch, left / 32 / pass.waiting())) / kUndo * kUndo;
        const uint64_t waits = most > kUndo && left > 4 * GpuAttention::kTokens * uint64_t(m.c.top_k) * largest ? align_up(most * pass.waiting(), kPage) : 0, besides = std::max(m.opt.card_besides, waits);  // where pictures are looked at, as never both is done at once
        try { auto e = std::make_unique<GpuMoe>(*m.card, *m.ws, m.c, left - std::min(left, besides - m.opt.card_besides), &m.pool, ground, besides, waits + m.opt.card_besides - besides); for (int p : e->store.pools()) m.card_experts += p; m.card_experts -= m.card_lent = e->store.lent(); at = e->store.ground(); experts = std::move(e); } catch (const GpuError&) { experts = std::make_unique<HostExperts>(*m.card, m.c, *m.ws, m.pool, m.K); }
        if (waits) try { pass.widen(most, !m.card->lends); } catch (const GpuError&) {}  // then they are read in slices
        pass.settle(at);
    }
    void look(int layer, uint32_t stage, uint32_t picks, int n, uint32_t x, uint32_t record) override { experts->look(layer, stage, picks, n, x, record); }
    void supply(int layer, const GpuRun::Report& r) override { experts->supply(layer, r); }
    void compute(int layer, uint32_t picks, uint32_t record, int n, uint32_t outs) override { experts->compute(layer, picks, record, n, outs); }
    int bring(int layer, const uint32_t* picks, int n) override { return experts->bring(layer, picks, n); }
    void count(int layer, const uint32_t* picks, int n) override { experts->count(layer, picks, n); }
    void expect(int layer) override { experts->expect(layer); }
    void done(int tokens, bool whole) override { experts->done(tokens, whole); }
    void lend(const GpuAttention::Used& used) override { experts->lend(used); }
    int reads() const { return dynamic_cast<GpuMoe*>(experts.get()) ? pass.wide() : 0; }  // tokens at a time, layer by layer
    Qwen4State* owner() const { return alive.expired() ? nullptr : at; }
    static constexpr size_t kDone = GpuAttention::kBlock + 33 * 4; std::vector<uint8_t> done_blocks;  // of the latest pass, or the latest slice: [attention][block it completed]: as GpuPass::block(), then record()
    void forget() { at = nullptr; alive.reset(); }
};
void Qwen4::Drop::operator()(OnCard* p) const { delete p; }

uint64_t Qwen4::card_work() const { return GpuPass::for_blocks(c, OnCard::size(*this)); }
void Qwen4::settle_on_card() {
    if (!card || ws->streamed()) return;
    try { if (const auto size = OnCard::size(*this); GpuPass::bytes(c, *ws, size) <= card->left()) card_pass_.reset(new OnCard(*this, size)); } catch (const GpuError&) {}  // else only its matrices are there
}
bool Qwen4::holds(const State& s) const { return card_pass_ && card_pass_->owner() == &s; }
void Qwen4::lose(Qwen4State& s, const char* why) { card_pass_->forget(); s.lost = true; if (why) lose_card(why); }
void Qwen4::leave(State& base) {
    if (!holds(base)) return;
    auto& s = static_cast<Qwen4State&>(base); if (s.rest.bytes()) { s.rest.claim(); for (auto& l : s.lin) make(l); }
    try { card_pass_->pass.close(s); } catch (const GpuError& e) { lose(s, e.what()); throw; }
    card_pass_->forget();
}
void Qwen4::step_aside(Qwen4State& s) {
    const std::vector<int> fresh = s.fresh; const int early = std::exchange(s.early, 0);
    if (!fresh.empty()) { s.fresh.erase(s.fresh.begin(), s.fresh.begin() + early); accept(s, 0); s.again = true; }
    leave(s); s.fresh = fresh; s.early = early;
}
GpuPass::Read Qwen4::blocks(Qwen4State& s) {
    return [this, &s](int l, int slot, uint8_t* to) {
        thread_local std::vector<const int8_t*> at; if (at.size() < s.pos.size()) at.resize(s.pos.size());
        s.kv->pin(l, &slot, 1, at.data()); std::memcpy(to, at[slot], KvStore::kBlock); s.kv->unpin(l, &slot, 1); std::memcpy(to + KvStore::kBlock, s.attn[l].scale.as<uint16_t>() + size_t(slot) * 16, 32);
    };
}

void Qwen4::forward_on_card(Qwen4State& s, const int* tokens, int n, float* logits, int n_logits) {
    if (halt) throw std::runtime_error("halted");
    auto& o = *card_pass_; const int64_t M = s.mem_len;
    if (auto* other = o.owner(); other != &s) { if (other) step_aside(*other); try { o.pass.open(s); } catch (const GpuError& e) { lose_card(e.what()); throw; }
        o.at = &s; o.alive = s.alive; uint64_t n = 0; for (auto& l : s.lin) for (Buffer* b : {&l.S, &l.k, &l.delta, &l.conv}) n += b->n, b->reset(0);
        s.rest.lend(ws, n);
    }
    float* embed = scratch(S_X, size_t(n) * c.dim); const std::vector<uint64_t> r(tokens, tokens + n); ws->read_rows(ws->dir.embed, ws->file(), r.data(), n, embed, c.dim);
    const float* hashed = ngram_embed(s, tokens, 0, n); const GpuPass::Tokens all{s.len(), M, n, n_logits, embed, hashed, s.slots.data() + M / 4};
    if (n > kUndo) return read_on_card(s, tokens, n, embed, hashed, logits, n_logits);
    try { o.pass.run(all, blocks(s)); }
    catch (const GpuError& e) { lose(s, e.what()); throw; }
    catch (...) { lose(s, nullptr); throw; }
    card->did.passes++; const int done = int((M + n) / 4 - M / 4); o.done_blocks.resize(s.attn.size() * done * OnCard::kDone);  // now, as others may use the card before accept()
    for (size_t l = 0; l < s.attn.size(); l++) for (int i = 0; i < done; i++) { uint8_t* to = &o.done_blocks[(l * done + i) * OnCard::kDone]; std::memcpy(to, o.pass.block((int)l, i), GpuAttention::kBlock); std::memcpy(to + GpuAttention::kBlock, o.pass.attention().record((int)l, i), c.ix_dim + 2); }
    if (n_logits) std::memcpy(logits, o.pass.logits(), size_t(n_logits) * head_.nr * 4);
    for (int l = 0; l < c.layers; l++) if (!c.linear[l]) for (int t = 0; t < n; t++) if (o.pass.chose(M + t + 1)) {  // as BlockModel::select() counts
        const bool firm = t < n - kUndo; for (int v : o.pass.attention().choice(attn_index_[l], t)) if (firm) s.use[v] += 1; else s.looked.push_back({M + t, v});
    }
}

// Many tokens. All but the last slice are accepted at once.
int Qwen4::open_on_card() const { const auto* e = card_pass_ ? dynamic_cast<const GpuMoe*>(card_pass_->experts.get()) : nullptr; return e ? e->store.open() : 0; }
int Qwen4::reads_on_card() const { return card_pass_ ? card_pass_->reads() : 0; }
void Qwen4::read_on_card(Qwen4State& s, const int* tokens, int n, const float* embed, const float* hashed, float* logits, int n_logits) {
    auto& o = *card_pass_; const int64_t M = s.mem_len; const int early = n - kUndo, first = int((M + early) / 4), each = int((M + n) / 4) - first; o.done_blocks.resize(s.attn.size() * each * OnCard::kDone); std::vector<std::pair<int64_t, int>> looked;
    try {
        o.pass.read({{s.len(), M, n, n_logits, embed, hashed, s.slots.data() + M / 4}, logits, [&](int l, int i, const uint8_t* block, const uint8_t* record) {
            const int b = int(M / 4) + i; if (b < first) return take_block(s, l, b, block, record);
            uint8_t* to = &o.done_blocks[(size_t(l) * each + b - first) * OnCard::kDone]; std::memcpy(to, block, GpuAttention::kBlock); std::memcpy(to + GpuAttention::kBlock, record, c.ix_dim + 2);
        }, [&](int, int token, const std::vector<int>& slots) { for (int v : slots) if (token < early) s.use[v] += 1; else looked.push_back({M + token, v}); },
        [&](double part) { card_sound(); if (halt) throw std::runtime_error("halted"); if (on_layer) on_layer(part); }}, blocks(s));
    } catch (const GpuError& e) { lose(s, e.what()); throw; } catch (...) { lose(s, nullptr); throw; }
    card->did.passes++; s.fresh.assign(tokens, tokens + early); accept_blocks(s, early); add_blocks(s, kUndo); s.looked = std::move(looked);
}

// The blocks that the first n of the latest tokens complete go to where the processor keeps them.
void Qwen4::take_blocks(Qwen4State& s, int n) {
    if (!holds(s)) return;
    spans_.clear();  // those of another conversation; this one has no pictures
    auto& o = *card_pass_; const int first = int(s.mem_len / 4), done = int((s.mem_len + n) / 4) - first; const size_t each = o.done_blocks.size() / OnCard::kDone / std::max<size_t>(1, s.attn.size());
    for (int l = 0; l < (int)s.attn.size(); l++) for (int i = 0; i < done; i++) {
        const uint8_t* b = &o.done_blocks[(l * each + i) * OnCard::kDone]; take_block(s, l, first + i, b, b + GpuAttention::kBlock);
    }
}

void Qwen4::take_block(Qwen4State& s, int l, int rank, const uint8_t* b, const uint8_t* key) {
    const int slot = s.slots[size_t(rank)]; BlockRecord r{}; uint16_t* scale = s.attn[l].scale.as<uint16_t>() + size_t(slot) * 16;
    std::memcpy(s.kv->create(l, slot), b, KvStore::kBlock); std::memcpy(scale, b + KvStore::kBlock, 32); std::memcpy(r.scale, scale, 32); std::memcpy(r.key, key, c.ix_dim); std::memcpy(&r.key_scale, key + c.ix_dim, 2);
    r.sum = s.kv->sum(l, slot); index_put(s.attn[l], slot, r, rank); s.kv->put_records(l, slot, &r, 1);
}

bool Qwen4::guess_on_card(Qwen4State& s, int i, int token, Guess& g) {
    const int64_t M = s.mem_len + i; const size_t block = size_t(M / 4), had = s.slots.size(); if (block >= had + s.free_slots.size()) return false;
    const int32_t slot = block < had ? s.slots[block] : s.free_slots[s.free_slots.size() - 1 - (block - had)];  // the one that add_blocks() will take
    std::vector<float> embed(c.dim); const uint64_t row = uint64_t(token); ws->read_rows(ws->dir.embed, ws->file(), &row, 1, embed.data(), c.dim); auto& o = *card_pass_;
    try {
        quick_head(nullptr, 32, g, [&](const std::vector<std::pair<int, int>>& rows, float* to) {
            o.pass.guess({s.len() + i, M, embed.data(), &slot, rows}, blocks(s)); int k = 0; for (auto [a, e] : rows) k += e - a;
            std::memcpy(to, o.pass.logits(), size_t(k) * kRows * 4);
        });
    } catch (const GpuError& e) { lose(s, e.what()); throw; } catch (...) { lose(s, nullptr); throw; }
    return true;
}

}  // namespace mk
