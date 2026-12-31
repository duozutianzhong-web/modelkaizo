// Building blocks shared by all models.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <stdexcept>

#include "model.h"

namespace mk {

Model::Model(const Options& o) : pool(o.threads > 0 ? o.threads : physical_cores()), K(kernels()), opt(o), crew_(pool.most()), fewer_(o.threads <= 0) {
    ws = o.hollow ? std::make_unique<WeightStore>(*o.hollow, K.compact_below) : std::make_unique<WeightStore>(o.path, K.compact_below, o.io_threads, o.spare ? ~uint64_t(0) : 0);
    auto& d = ws->dir; vocab = (int)d.tokens.size(); tok.init(d); heat_.assign((vocab + kRows - 1) / kRows, 0);
    PackDir none; none.tokens.swap(d.tokens); none.merges.swap(d.merges); none.token_types.swap(d.token_types); none.token_scores.swap(d.token_scores);  // the tokenizer has its own
    none = {}; return_free_memory();
}
static constexpr uint64_t kCardRam = uint64_t(208) << 20, kSightRam = uint64_t(80) << 20;  // the way of the experts, twice where the SSD cannot be read to the driver's memory, and the driver; the way of pictures
void Model::on_card(const std::vector<CardJob>& jobs, int n) const {
    if (!card_error_.empty()) return;
    try {
        struct In { const QInput* at; bool floats; int nc; size_t to, step; }; std::vector<In> ins; std::vector<size_t> from(jobs.size()), to(jobs.size()); size_t one = 0; double products = 0;  // bytes and products for each of the n
        for (auto& j : jobs) {
            const bool f = Gpu::floats(j.m->fmt); size_t i = 0; while (i < ins.size() && !(ins[i].at == j.in && ins[i].floats == f)) i++;
            if (i == ins.size()) { ins.push_back({j.in, f, j.m->nc, 0, align_up(Gpu::input_bytes(j.m->fmt, j.m->nc), 64)}); one += ins[i].step; }
            from[&j - jobs.data()] = i; one += align_up(size_t(j.end - j.first) * kRows * 4, 64); products += double(j.end - j.first) * kRows * j.m->nc;
        }
        const int most = std::max<int>(1, int(kCardWork / one)); card->work(std::max(kCardWork, one)); card->overwrite();
        for (int a = 0, m; a < n; a += m) {
            m = std::min({most, n - a, std::max(1, int(std::min(card_share_.most / products, 1e6)))}); size_t at = 0;
            for (auto& i : ins) { i.to = at; at += i.step * m; for (int t = 0; t < m; t++) Gpu::put_input(i.floats ? Fmt::BF : Fmt::B8, i.nc, i.at[a + t], card->there() + i.to + i.step * t); }
            const size_t sent = at; card->begin(); card->up(0, sent); card->then();
            for (size_t k = 0; k < jobs.size(); k++) { const auto& j = jobs[k]; const auto& i = ins[from[k]]; const size_t step = align_up(size_t(j.end - j.first) * kRows * 4, 64); card->product(j.m->card, i.to, i.step, m, to[k] = at, step, j.first, j.end); at += step * m; }
            card->then(); card->down(sent, at - sent); card->run(); card_share_.ran(products * m, card->took());
            for (size_t k = 0; k < jobs.size(); k++) { const auto& j = jobs[k]; const size_t bytes = size_t(j.end - j.first) * kRows * 4; for (int t = 0; t < m; t++) std::memcpy(j.out + size_t(a + t) * j.stride, card->back() + to[k] + align_up(bytes, 64) * t, bytes); }
        }
    } catch (const std::exception& e) { card_error_ = e.what(); }
}
void Model::open_card() {
    if (opt.card == kNoCard || opt.hollow || card) return;
    std::string why; card = Gpu::open(opt.card, opt.card_memory, why); if (!card) throw std::runtime_error("グラフィックカードを使えません: " + why);
    try { card->work(kCardWork); } catch (const GpuError& e) { throw std::runtime_error(std::string("グラフィックカードを使えません: ") + e.what()); }
}
WeightStore::Paces Model::paces() {
    if (!card->apart()) return {};
    const PackMat* x = nullptr; for (auto& [n, m] : ws->dir.mats) if (n.rfind("blk.", 0) == 0 && Gpu::takes(m.fmt) && (!x || m.bytes > x->bytes)) x = &m;
    if (!x) return {};
    constexpr int kWords = 4; const size_t stride = group_layout(x->fmt, x->nc).stride; QMat m; m.fmt = x->fmt; m.lut = x->lut; m.nc = x->nc; m.nr = int(std::clamp<size_t>((64 << 20) / stride, 1, x->nr / kRows)) * kRows; const size_t bytes = m.groups() * stride;
    Buffer b(align_up(bytes, kPage) + bytes + 2 * 131072); uint8_t* p = reinterpret_cast<uint8_t*>(align_up(reinterpret_cast<uintptr_t>(b.p), 65536)); m.data = p; WeightStore::Paces r;
    const auto best = [](int times, double s, auto&& f) { double least = 1e9, all = 0; for (int i = 0; i < times || all < s; i++) { const double t = f(); least = std::min(least, t); all += t; } return least; };
    const auto now = [] { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); };
    r.disk = best(2, 0, [&] { return ws->read(x->off, p, align_up(bytes, kPage)); }); std::vector<float> in(size_t(kWords) * m.nc, 1), out(size_t(kWords) * m.nr);
    r.here = best(3, 0.05, [&] { const double t = now(); mm(m, in.data(), m.nc, kWords, out.data(), m.nr); return now() - t; });
    // The same weights with their halves exchanged: what stands in a place is never what stood there before.
    uint8_t* const p2 = p + align_up(bytes, 65536); const size_t half = m.groups() / 2 * stride; std::memcpy(p2, p + half, bytes - half); std::memcpy(p2 + bytes - half, p, half);
    std::string wrong; bool apart = false;
    {
    struct End { Gpu& g; ~End() { g.see(nullptr, 0); } } end{*card};
    try {
        const size_t each = align_up(Gpu::input_bytes(m.fmt, m.nc), 64), to = 64 + kWords * each, step = size_t(m.nr) * 4; Gpu::Aside room(*card, to + kWords * step, to, kWords * step, {bytes, bytes}); card->see(b.p, b.n);
        if (!card->sees(p, bytes) || !card->sees(p2, bytes)) return {};
        const int there = card->lend(m, room.more(0)), there2 = card->lend(m, room.more(1));
        std::vector<float> x(size_t(kWords) * m.nc); for (size_t i = 0; i < x.size(); i++) x[i] = float(int(i * 2654435761u >> 20 & 255) - 128) / 64;
        const size_t wide = align_up(m.nc, 64); Buffer q(qinput_bytes(m.nc)); auto* v = reinterpret_cast<int8_t*>(q.p); auto* sc = reinterpret_cast<float*>(v + 2 * wide); auto* su = reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(sc) + align_up(m.nc / 32 * 4, 64));
        for (int i = 0; i < kWords; i++) { const float* f = &x[size_t(i) * m.nc]; K.quantize(f, m.nc, v, v + wide, sc, su); Gpu::put_input(m.fmt, m.nc, {f, v, v + wide, sc, su}, card->there() + 64 + each * i); }
        constexpr int kTimes = 8; const auto compute = [&](int which) { card->then(); for (int i = 0; i < kTimes; i++) { card->product(which ? there2 : there, 64, each, kWords, to, step); card->then(); } card->down(to, kWords * step, 0); card->run(); };
        std::vector<uint8_t> want[2]; for (int k : {0, 1}) { card->begin(); card->up(64, to - 64); card->up_from(room.more(0), k ? p2 : p, bytes); compute(0); want[k].assign(card->back(), card->back() + kWords * step); }
        apart = true;  // from here on the other queue copies: each place gets the one and the other in turn, while what stands in the other place is computed
        const double t0 = now(); card->fetch(0, {{p, room.more(0), bytes}});
        for (int r = 0; r < 8 || (now() - t0 < 0.5 && r < 256); r++) {
            const int w = r & 1; card->fetch(1 - w, {{(r + 1) >> 1 & 1 ? p2 : p, room.more(1 - w), bytes}}); card->begin(); card->await(w); compute(w);
            if (std::memcmp(card->back(), want[r >> 1 & 1].data(), kWords * step)) throw GpuError("something else came");
        }
        r.bus = best(5, 0.15, [&] { const double t = now(); card->fetch(0, {{p, room.more(0), bytes}}); card->begin(); card->await(0); card->then(); card->run(); return now() - t; });  // several, as a link that sleeps is slow at first
        r.card = best(3, 0.05, [&] { card->begin(); for (int i = 0; i < kTimes; i++) { card->product(there, 64, each, kWords, to, step); card->then(); } card->run(); return card->took() / kTimes; });
    } catch (const GpuError& e) { if (!apart) return {}; wrong = e.what(); }
    }
    if (!wrong.empty()) { Gpu::alone(wrong); card.reset(); open_card(); return {}; }  // it may be lost, so anew
    for (double* v : {&r.disk, &r.here, &r.bus, &r.card}) *v /= double(bytes);
    return r;
}
void Model::open_weights(uint64_t work, uint64_t batch, int layers) {
    layers_in_all = layers;
    const bool given = opt.ram > 0; if (!given) opt.ram = usual_ram_bytes();
    open_card();
    const std::vector<uint64_t> beside = card ? card_beside() : std::vector<uint64_t>();     const auto others = [&] { return work + state_bytes() + for_pictures() + (card ? 2 * (kCardWork + card_work()) + kCardRam : 0); };
    if (card) {
        WeightStore::Carry carry{opt.hollow || !card_carries() ? 0 : opt.card_carries, {}, [&](uint64_t weights) { const int all = opt.max_batch; opt.max_batch = std::min(all, kShortBatch); uint64_t o = others(); opt.max_batch = all; if (o + weights > opt.ram) o = others(); return opt.ram - std::min(opt.ram, o) + ws->spare_room(opt.ram); }};
        if (ws->maps()) { const uint64_t o = others() + (uint64_t(64) << 20); carry.own = opt.ram - std::min(opt.ram, o); }
        if (carry.layers < 0 && !(carry.paces = paces()).bus) carry.layers = 0;
        ws->fill_card(*card, layers, beside, carry);
    }
    // The attention memory has room for the tokens of a pass besides those that are looked at. Shorter passes read a long text more slowly if weights come from the SSD each time, so only if then none has to.
    if (!opt.hollow && ws->dir.experts.empty()) {
        const uint64_t weights = ws->here(layers); const auto fits = [&](int batch) { opt.max_batch = batch; return others() + weights <= opt.ram; };
        if (!fits(full_batch_) && !fits(std::min(full_batch_, kShortBatch))) opt.max_batch = full_batch_;
    }
    const uint64_t other = besides_ = others(); const auto load = [&] { ws->load(opt.ram > other ? opt.ram - other : 0, layers, batch, opt.cache, card.get(), beside); };
    try { load(); } catch (const std::exception&) {
        if (need().least <= opt.ram) throw;
        if (const uint64_t more = usual_ram_bytes(need().least); !given && more >= need().least) { opt.ram = more; load(); return; }  // else say what to do about it
        char gb[16]; std::snprintf(gb, sizeof gb, "%.1f", std::ceil(need().least / 1e8) / 10); throw std::runtime_error(std::string("RAMの上限が小さすぎます。このモデルには少なくとも") + gb + "GB必要です。--ram " + gb + " 以上にしてください");
    }
}

Model::Brief::Brief(Model& m) : m(m) {
    struct Back { int64_t& at; int64_t was; ~Back() { at = was; } } back{m.opt.context, m.opt.context}; m.opt.context = std::min<int64_t>(m.opt.context, kBrief);
    m.ws->set_aside(m.state_bytes()); try { s = m.new_state(); } catch (...) { m.ws->take_back(); throw; } s->met = true;
}
float* Model::scratch(int id, size_t floats) {
    if ((size_t)id >= scr_.size()) scr_.resize(id + 1);
    auto& b = scr_[id]; size_t n = align_up(floats * 4, 64); if (b.n >= n) return reinterpret_cast<float*>(b.p);
    if (uint8_t* p = borrow_ && n > size_t(1) << 20 ? ws->borrow(n) : nullptr) b.p = p; else { b.own.reset(n); b.p = b.own.p; }
    b.n = n; return reinterpret_cast<float*>(b.p);
}
uint64_t Model::for_pictures() const { return opt.besides + (card && opt.card_besides ? kSightRam : 0); }
void Model::look(bool on) { if (!for_pictures()) return; const auto l = ws->busy(); if (on) eyes_.claim(); else eyes_.lend(ws, for_pictures()); }
void Model::lend_ram(uint64_t bytes) {
    const std::lock_guard l(limit_); const uint64_t all = bytes ? rss_bytes() + lent_ + for_pictures() - eyes_.bytes() + bytes : 0;
    beside_ = bytes; lent_ = all > opt.ram ? all - opt.ram : 0; ws->make_room(over_ + lent_);
}
void Model::keep_limit(const std::function<uint64_t()>& held) {
    const std::lock_guard l(limit_); const uint64_t most = opt.ram + opt.ram / 100; if (beside_ || tried_ || held() <= most) return;
    return_free_memory(); const uint64_t had = held(); if (had <= most) return;
    over_ += had - (opt.ram - opt.ram / 100); ws->make_room(over_); const uint64_t now = held(); tried_ = now > most;
    std::fprintf(stderr, "%.2f GB of RAM in use with a limit of %.2f: with fewer experts in RAM it is %.2f%s\n", had / 1e9, opt.ram / 1e9, now / 1e9, tried_ ? ", and there is no more to give back" : "");
}
Model::Work::Work(Model& model, int n) : m(model), n_(n) {
    m.borrow_ = n > kFew; if (m.fewer_) m.pool.use(n <= Crew::kTokens ? m.crew_.next() : m.pool.most());
    t0_ = now_s(); wait_ = m.time.io_wait; cpu_ = cpu_seconds();
}
Model::Work::~Work() {
    if (m.fewer_ && n_ <= Crew::kTokens && !m.halt) m.crew_.done(m.pool.size(), n_, now_s() - t0_ - (m.time.io_wait - wait_), cpu_seconds() - cpu_);
    if (m.borrow_) { m.ws->give_back(); for (auto& b : m.scr_) { b.p = b.own.p; b.n = b.own.n; } } m.borrow_ = false; }

uint16_t quantize8(const float* f, int len, int8_t* out) {
    float m = 0; for (int i = 0; i < len; i++) m = std::max(m, std::fabs(f[i]));
    const uint16_t h = float_to_half(m / 127.0f * 1.0005f); const float sc = half_to_float(h), inv = sc > 0 ? 1.0f / sc : 0;
    for (int i = 0; i < len; i++) out[i] = (int8_t)std::lrint(std::clamp(f[i] * inv, -127.0f, 127.0f));
    return h;
}

Model::Inputs Model::places(const float* x, size_t xs, int n, int nc, int pad, int id) {
    const size_t one = qinput_bytes(nc), st = one + (pad ? align_up(nc * 4, 64) : 0); uint8_t* b = reinterpret_cast<uint8_t*>(scratch(id, (n * st + 3) / 4));
    Inputs in{x, xs, nc, pad, std::vector<QInput>(n)};
    for (int i = 0; i < n; i++) {
        uint8_t* p = b + i * st; auto* q = (int8_t*)p; auto* qp = q + align_up(nc, 64); auto* sc = (float*)(qp + align_up(nc, 64));
        in.at[i] = {pad ? (float*)(p + one) : x + i * xs, q, qp, sc, (int32_t*)((uint8_t*)sc + align_up(nc / 32 * 4, 64))};
    }
    return in;
}
Model::Inputs Model::places(const QMat& m, const float* x, size_t xs, int n, int id) {
    if (m.fmt != Fmt::BF && m.fmt != Fmt::FF) return places(x, xs, n, m.nc, m.pad, id);
    Inputs in{x, xs, m.nc, 0, std::vector<QInput>(n)}; for (int i = 0; i < n; i++) in.at[i].x = x + i * xs; return in;
}
void Model::fill(const Inputs& in, int t, int from, int end) const {
    const QInput& o = in.at[t]; if (!o.q) return;
    if (in.pad) { auto* f = const_cast<float*>(o.x); std::memcpy(f + from, in.x + t * in.stride + from, size_t(end - from) * 4); if (end == in.nc - in.pad) { std::memset(f + end, 0, size_t(in.pad) * 4); end = in.nc; } }
    K.quantize(o.x + from, end - from, const_cast<int8_t*>(o.q) + from, const_cast<int8_t*>(o.qp) + from, const_cast<float*>(o.scale) + from / 32, const_cast<int32_t*>(o.sum16) + from / 16);
}
void Model::quantize_all(const float* x, size_t xs, int n, int nc, int id, int pad, bool here) {
    const Inputs in = places(x, xs, n, nc, pad, id); qin_ = in.at;
    if (n == 1 || here) fill_slices(in, 0, n * slices(in)); else pool.steps(nullptr, filling(in));
}
void Model::mm_ready(const QMat& m, const QInput* in, int n, float* out, size_t os) {
    const int g = m.groups(), grain = std::max(1, g / (pool.size() * 4)); if (m.card >= 0) return on_card({{&m, in, out, os, 0, g}}, n);
    pool.spread(g, grain, [&](int a, int e) { K.matmul(m, in, n, out + size_t(a) * kRows, os, a, e); });
}
void Model::inputs(const QMat& m, const float* x, size_t xs, int n, bool here) {
    if (m.fmt == Fmt::BF || m.fmt == Fmt::FF) { if ((int)qin_.size() < n) qin_.resize(n); for (int i = 0; i < n; i++) qin_[i].x = x + i * xs; }
    else quantize_all(x, xs, n, m.nc, S_Q, m.pad, here);
}
void Model::mm(const QMat& m, const float* x, size_t xs, int n, float* out, size_t os) { inputs(m, x, xs, n); mm_ready(m, qin_.data(), n, out, os); }

void Model::mm_heads(const QMat& m, int heads, const float* x, size_t xs, size_t xh, int n, float* out, size_t os, size_t oh) {
    const size_t nc = m.nc, qb = qinput_bytes(m.nc), st = qb + align_up(nc * 4, 64); const int g = m.groups() / heads; const bool floats = m.fmt == Fmt::BF || m.fmt == Fmt::FF; std::vector<std::vector<QInput>> kept(m.card >= 0 ? heads : 0);
    uint8_t* b = floats ? nullptr : reinterpret_cast<uint8_t*>(scratch(S_QHEADS, size_t(heads) * n * st / 4));
    pool.dynamic(heads, 1, [&](int a, int e) { for (int h = a; h < e; h++) {
        std::vector<QInput> in(n);
        for (int t = 0; t < n; t++) {
            const float* from = x + t * xs + h * xh; if (floats) { in[t].x = from; continue; }
            uint8_t* p = b + (size_t(h) * n + t) * st; auto* q = (int8_t*)p; auto* qp = q + align_up(nc, 64); auto* sc = (float*)(qp + align_up(nc, 64)); auto* su = (int32_t*)((uint8_t*)sc + align_up(nc / 32 * 4, 64));
            if (m.pad) { auto* f = (float*)(p + qb); std::memcpy(f, from, (nc - m.pad) * 4); std::memset(f + nc - m.pad, 0, size_t(m.pad) * 4); from = f; }
            K.quantize(from, m.nc, q, qp, sc, su); in[t] = {from, q, qp, sc, su};
        }
        if (m.card >= 0) kept[h] = std::move(in); else K.matmul(m, in.data(), n, out + h * oh, os, h * g, (h + 1) * g);
    } });
    if (m.card >= 0) { std::vector<CardJob> jobs; for (int h = 0; h < heads; h++) jobs.push_back({&m, kept[h].data(), out + h * oh, os, h * g, (h + 1) * g}); on_card(jobs, n); }
}

bool Model::foresee(int il, int n) const {
    if (n <= 16) return ws->missing(il) > 1;
    // The first layer gives the buffers their size, so it goes without. If the experts have to take turns, those read early would be gone again.
    const int E = ws->experts(); if (!il || !ws->holds(il)) return false;
    int gone = 0; for (int i = 0; i < E; i++) gone += !ws->resident(il, i);
    return gone > E / 16;
}
float* Model::spread(int id, float* x, size_t w, int n, int m) {
    if (m == n) return x;
    float* s = scratch(id, m * w); for (int i = 0; i < m; i++) std::memcpy(s + i * w, x + size_t(i) * n / m * w, w * 4);
    return s;
}
std::function<void()> Model::expect(const MoeRule& R, const MoeLayer& L, int il, const float* x, int m, int n) {
    // Only experts that are ahead of the first one left out by this factor: nine of ten of them turn out to be needed. If the pass has
    // more tokens than these, so are those that two of them name.
    constexpr float kClear = 1.3f;
    const int E = R.experts, T = R.top_k, RS = L.router.nr; if (T >= E) return [] {};
    float* rl = scratch(S_ROUTER, size_t(m) * RS); mm(L.router, x, R.router_dim ? R.router_dim : R.dim, m, rl, RS);
    return [=, this, &R, &L] {
        std::vector<float> lead(E, 0.0f); std::vector<int> ids, named(E); std::vector<std::pair<float, int>> p(E);
        for (int t = 0; t < m; t++) {
            float* l = rl + size_t(t) * RS; if (L.tilt) for (int i = 0; i < E; i++) l[i] += L.tilt[i]; if (!R.sigmoid) K.softmax(l, E); for (int i = 0; i < E; i++) p[i] = {(R.sigmoid ? sigmoid(l[i]) : l[i]) + (L.bias ? L.bias[i] : 0.0f), i};
            std::partial_sort(p.begin(), p.begin() + T + 1, p.end(), std::greater<>()); const float next = std::max(p[T].first, 1e-9f);
            for (int j = 0; j < T; j++) { const int e = p[j].second; lead[e] = std::max(lead[e], p[j].first / next); named[e]++; }
        }
        for (int e = 0; e < E; e++) if (lead[e] >= kClear || (m < n && named[e] > 1)) ids.push_back(e);
        std::sort(ids.begin(), ids.end(), [&](int a, int b) { return lead[a] != lead[b] ? lead[a] > lead[b] : a < b; }); ws->prefetch(il, ids.data(), (int)ids.size());
    };
}
// Matrix products inside one parallel region. A thread runs a product of its own with run(); threads without work of their own
// call help() and take over a few rows at a time, so that all finish together.
class Products {
public:
    Products(const Kernels& k, int threads) : K(k), at_(threads) {}
    // a, and b if given, times the same inputs. `large`: the others are busy, so rows can go out in larger shares.
    template <class F> void run(int th, const QMat* a, const QMat* b, const QInput* in, int n, float* to_a, float* to_b, size_t stride, F&& large) {
        One& s = at_[th]; const int all = a->groups() + (b ? b->groups() : 0); s.a = a; s.b = b; s.in = in; s.n = n; s.to_a = to_a; s.to_b = to_b; s.stride = stride; s.done.store(0, std::memory_order_relaxed);
        s.left.store(((s.left.load(std::memory_order_relaxed) >> 32) + 1) << 32 | uint64_t(all), std::memory_order_release);
        while (some(s, large() ? 64 : 8)) {}
        wait_until([&] { return s.done.load(std::memory_order_acquire) == all; });
    }
    bool help(int th) { const int n = (int)at_.size(); for (int i = 1; i < n; i++) if (some(at_[(th + i) % n], 8)) return true; return false; }
private:
    // left: how many products this thread has run | first group nobody has taken | groups. The owner changes the rest only after `done` has reached all groups.
    struct alignas(64) One { std::atomic<uint64_t> left{0}; std::atomic<int> done{0}; const QMat *a, *b; const QInput* in; int n; float *to_a, *to_b; size_t stride; };
    bool some(One& s, int most) {
        for (uint64_t v = s.left.load(std::memory_order_acquire);;) {
            int a = int(v >> 16 & 0xffff); const int k = std::min(int(v & 0xffff) - a, most); if (k <= 0) return false;
            if (!s.left.compare_exchange_weak(v, v + (uint64_t(k) << 16), std::memory_order_acq_rel, std::memory_order_acquire)) continue;
            for (const int e = a + k, half = s.a->groups(); a < e;) {
                const bool second = a >= half; const QMat& m = second ? *s.b : *s.a; const int from = second ? a - half : a, to = std::min(second ? e - half : e, m.groups());
                K.matmul(m, s.in, s.n, (second ? s.to_b : s.to_a) + size_t(from) * kRows, s.stride, from, to); a += to - from;
            }
            s.done.fetch_add(k, std::memory_order_release); return true;
        }
    }
    const Kernels& K; std::vector<One> at_;
};
void Model::moe(const MoeRule& R, const MoeLayer& L, int il, const float* x, int n, float* y, const float* router_x) {
    const int D = R.dim, E = R.experts, T = R.top_k, F = R.ff, RS = L.router.nr;
    auto act = [&](float* g, float* u, int m, Limits l) {
        if (R.square) { for (int i = 0; i < m; i++) { const float a = std::max(u[i], 0.0f); g[i] = a * a; } return; }
        if (l.up > 0) for (int i = 0; i < m; i++) { g[i] = std::min(g[i], l.gate); u[i] = std::clamp(u[i], -l.up, l.up); }
        if (R.situ > 0) {  // b tanh(g / b) sigmoid(g) * c tanh(u / c), where b tanh(x / b) = 2 b sigmoid(2 x / b) - b
            float a[64], s[64], t[64];
            for (int i = 0; i < m; i += 64) {
                const int w = (int)align_up(std::min(64, m - i), 16); auto bounded = [&](const float* x, float b, float* to) { for (int j = 0; j < w; j++) a[j] = 2 * x[j] / b, to[j] = 2 * b; K.sigmoid_mul(to, a, w); for (int j = 0; j < w; j++) to[j] -= b; };
                bounded(g + i, R.situ, s); K.sigmoid_mul(s, g + i, w); bounded(u + i, R.situ_up, t); for (int j = 0; j < w; j++) g[i + j] = s[j] * t[j];
            }
            return;
        }
        if (R.shifted) { for (int i = 0; i < m; i++) { const float a = std::min(g[i], R.clamp), b = std::clamp(u[i], -R.clamp, R.clamp) + 1.0f; g[i] = a * b; u[i] = 1.702f * a; } K.sigmoid_mul(g, u, m); return; }
        R.clamp > 0 ? K.silu_mul_clamped(g, u, R.clamp, m) : R.gelu ? K.gelu_mul(g, u, m) : K.silu_mul(g, u, m);
    };
    float* rl = scratch(S_ROUTER, size_t(n) * RS); const int DP = (int)align_up(D, kSuper), FP = (int)align_up(F, kSuper); const Inputs in = places(x, D, n, DP, DP - D, S_QMOE);  // for the router and the experts
    const Inputs own = router_x ? places(L.router, router_x, R.router_dim ? R.router_dim : D, n, S_Q) : Inputs{};
    std::vector<int> pick(size_t(n) * T); std::vector<float> wt(size_t(n) * T);
    pool.steps(nullptr, filling(in), filling(own), products(router_x ? own : in, Product{&L.router, rl, size_t(RS)}), pool.step(n, n, [&](int a, int e) { for (int t = a; t < e; t++) {
        float* p = rl + size_t(t) * RS; if (L.tilt) for (int i = 0; i < E; i++) p[i] += L.tilt[i]; if (R.sigmoid) for (int i = 0; i < E; i++) p[i] = sigmoid(p[i]); else K.softmax(p, E);
        int* id = &pick[size_t(t) * T]; float* w = &wt[size_t(t) * T]; int m = 0;
        for (int i = 0; i < E; i++) {
            const float v = L.bias ? p[i] + L.bias[i] : p[i]; if (m == T && v <= w[T - 1]) continue;
            int j = m < T ? m++ : T - 1; for (; j > 0 && w[j - 1] < v; j--) { w[j] = w[j - 1]; id[j] = id[j - 1]; }
            w[j] = v; id[j] = i;
        }
        if (L.bias) for (int j = 0; j < T; j++) w[j] = p[id[j]];  // the bias only affects the choice, and may be so large that p cannot be had back from the sum
        float s = 0; for (int j = 0; j < T; j++) s += w[j];
        for (int j = 0; j < T; j++) w[j] = (R.normalize ? w[j] / s : w[j]) * R.scale * (L.factor ? L.factor[id[j]] : 1.0f);
    } }));
    // All buffers first: they may be borrowed from the expert cache, which then has less room, and not around pinned experts.
    const int H = L.su.nr, m0 = std::min(n, kChunk); float *sg = scratch(S_SG, size_t(m0) * H), *su = scratch(S_SU, size_t(m0) * H), *sd = scratch(S_SD, size_t(m0) * D);
    const int wide = n > 128 ? kMost : 16;  // inputs of a job at most
    const size_t qst = qinput_bytes(FP), per = size_t(wide) * (2 * FP + D) + (wide * qst + 3) / 4; float* tb = scratch(S_QEXP, per * pool.size());
    scratch(S_EXP, size_t(std::min(n * T, std::max(n, 2048))) * D); if (L.shared) scratch(S_Q, m0 * (qinput_bytes(L.sd.nc) + align_up(L.sd.nc * 4, 64)) / 4);
    std::vector<std::vector<int>> by(E); std::vector<int> ids; for (int i = 0; i < n * T; i++) by[pick[i]].push_back(i);  // token * T + rank
    for (int i = 0; i < E; i++) if (!by[i].empty()) ids.push_back(i);
    const std::vector<int> order = ids; std::vector<char> ready(E);
    // If the cache cannot hold them all at once they take turns, half a cache at a time, with the next half being loaded meanwhile.
    const std::vector<size_t> cut = ws->turns(il, order); const size_t turns = cut.size() - 1; size_t turn = 0, asked = 0, freed = 0;  // all count turns
    auto ask = [&](size_t to) { for (to = std::min(to, turns); asked < to; asked++) { const int m = int(cut[asked + 1] - cut[asked]), *p = ids.data() + cut[asked]; ws->acquire(il, ids.data() + cut[asked], m); for (int i = 0; i < m; i++) ready[p[i]] = ws->resident(il, p[i]); } };
    auto give = [&](size_t to) { if (to > freed) ws->release(il, order.data() + cut[freed], int(cut[to] - cut[freed])); freed = std::max(freed, to); };
    // With few tokens one parallel region does everything: the first thread asks for the experts while the others start with the shared one.
    const bool together = n <= 16 && turns == 1; if (!together) { ask(1); ws->send(); }
    auto add_shared = [&](int a, int b, int e) { for (int t = b; t < e; t++) {
        const float* p = x + size_t(a + t) * D; float g = 0, *o = y + size_t(a + t) * D; if (L.sgate) for (int i = 0; i < D; i++) g += p[i] * L.sgate[i];
        std::memset(o, 0, D * 4); K.add_scaled(o, sd + size_t(t) * D, L.sgate ? one_sigmoid(K, g) : 1.0f, D);
    } };
    if (!L.shared) std::memset(y, 0, size_t(n) * D * 4);
    for (int a = 0; a < n && L.shared && !together; a += kChunk) {
        const int m = std::min(kChunk, n - a); if (L.sg.data) mm_ready(L.sg, &in.at[a], m, sg, H); mm_ready(L.su, &in.at[a], m, su, H);
        for (int t = 0; t < m; t++) act(sg + size_t(t) * H, su + size_t(t) * H, H, L.shared_limits);
        mm(L.sd, sg, H, m, sd, D);
        pool.split(m, [&](int b, int e) { add_shared(a, b, e); });
    }
    // Experts are added in id order, whatever order they finish in: the result depends neither on timing nor on batching.
    struct Job { int expert, from, count, out; };
    std::vector<double> waited(pool.size() * 8); std::atomic<bool> bad{false}; std::exception_ptr error; Products products(K, pool.size());
    for (size_t e0 = 0; e0 < order.size();) {
        while (cut[turn + 1] <= e0) turn++;
        std::vector<Job> jobs; int outs = 0; size_t e1 = e0; std::vector<int> row(size_t(n) * T, -1); const size_t end = cut[turn + 1];
        for (; e1 < end && (e1 == e0 || outs + (int)by[order[e1]].size() <= 2048); e1++) {
            const int cnt = (int)by[order[e1]].size(), parts = (cnt + wide - 1) / wide, part = (int)align_up((cnt + parts - 1) / parts, 4);
            for (int i = 0; i < cnt; i++) row[by[order[e1]][i]] = outs + i;
            for (int i = 0; i < cnt; i += part) jobs.push_back({order[e1], i, std::min(part, cnt - i), outs + i});
            outs += cnt;
        }
        float* out = scratch(S_EXP, size_t(outs) * D); std::atomic<int> next{0}, left{(int)jobs.size() + (together && L.shared)}, asleep{0}, added{0}; std::atomic<bool> open{false}, taken{!together || !L.shared};  // asleep: threads waiting for the SSD
        auto start = [&] {  // the others begin before the reads are sent, which takes a while
            try { give(turn); ask(turn + 2); std::stable_partition(jobs.begin(), jobs.end(), [&](const Job& j) { return ready[j.expert]; }); }  // compute while the rest loads
            catch (...) { error = std::current_exception(); bad = true; }
            open.store(true, std::memory_order_release); ws->send();
        };
        if (!together) start();
        pool.share([&](int th) {
            auto busy = [&] { return next.load(std::memory_order_relaxed) < (int)jobs.size(); };
            if (together && th == 0) start();
            if (!taken.load(std::memory_order_relaxed) && !taken.exchange(true)) {  // the shared expert
                if (L.su.card >= 0) { std::vector<CardJob> jobs; for (auto [m, to] : {std::pair(&L.sg, sg), std::pair(&L.su, su)}) if (m->nr) jobs.push_back({m, in.at.data(), to, size_t(H), 0, m->groups()}); on_card(jobs, n); }
                else products.run(th, &L.sg, &L.su, in.at.data(), n, sg, su, H, busy);
                for (int t = 0; t < n; t++) act(sg + size_t(t) * H, su + size_t(t) * H, H, L.shared_limits);
                inputs(L.sd, sg, H, n, true); if (L.sd.card >= 0) on_card({{&L.sd, qin_.data(), sd, size_t(D), 0, L.sd.groups()}}, n); else products.run(th, &L.sd, nullptr, qin_.data(), n, sd, nullptr, D, busy);
                add_shared(0, 0, n); left.fetch_sub(1, std::memory_order_release);
            }
            wait_until([&] { return open.load(std::memory_order_acquire) || (products.help(th), false); });
            float *g = tb + per * th, *u = g + wide * FP, *r = u + wide * FP; uint8_t* qb = (uint8_t*)(r + wide * D);
            for (int j; !bad && (j = next.fetch_add(1)) < (int)jobs.size();) {
                const Job& J = jobs[j]; const int m = J.count, *at = &by[J.expert][J.from]; const Expert* e;
                try { if (ws->resident(il, J.expert)) e = &ws->wait(il, J.expert); else { double t0 = now_s(); asleep.fetch_add(1); try { e = &ws->wait(il, J.expert); } catch (...) { asleep.fetch_sub(1); asleep.notify_all(); throw; } asleep.fetch_sub(1); asleep.notify_all(); waited[th * 8] += now_s() - t0; } } catch (...) { bad = true; return; }
                QInput a[kMost], b[kMost]; for (int i = 0; i < m; i++) a[i] = in.at[at[i] / T];
                products.run(th, &e->gate, &e->up, a, m, g, u, FP, busy);
                for (int i = 0; i < m; i++) {
                    float* f = g + i * FP; if (L.gb) { K.add_scaled(f, L.gb + size_t(J.expert) * F, 1, F); K.add_scaled(u + i * FP, L.ub + size_t(J.expert) * F, 1, F); } act(f, u + i * FP, F, L.limits); std::memset(f + F, 0, size_t(FP - F) * 4);
                    uint8_t* p = qb + i * qst; auto* q = (int8_t*)p; auto* qp = q + align_up(FP, 64); auto* sc = (float*)(qp + align_up(FP, 64)); auto* sm = (int32_t*)((uint8_t*)sc + align_up(FP / 32 * 4, 64));
                    K.quantize(f, FP, q, qp, sc, sm); b[i] = {f, q, qp, sc, sm};
                }
                products.run(th, &e->down, nullptr, b, m, r, nullptr, D, busy); if (L.db) for (int i = 0; i < m; i++) K.add_scaled(r + size_t(i) * D, L.db + size_t(J.expert) * D, 1, D); std::memcpy(out + size_t(J.out) * D, r, size_t(m) * D * 4); left.fetch_sub(1, std::memory_order_release);
            }
            for (int i = 0; products.help(th) || (left.load(std::memory_order_acquire) && !bad.load(std::memory_order_relaxed)); i++) {
                if (const int s = asleep.load(); s && i > 300) { const double t0 = now_s(); asleep.wait(s); waited[th * 8] += now_s() - t0; i = 0; } else if (i < 20000) MK_PAUSE(); else std::this_thread::yield();
            }
            // All results are there: every token adds up its own, in the order of the experts.
            for (int t; !bad && (t = added.fetch_add(1)) < n;) {
                std::vector<int> w; for (int i = t * T; i < (t + 1) * T; i++) if (row[i] >= 0) w.push_back(i);
                std::sort(w.begin(), w.end(), [&](int a, int b) { return pick[a] < pick[b]; }); for (int i : w) K.add_scaled(y + size_t(t) * D, out + size_t(row[i]) * D, wt[i], D);
            }
        });
        if (bad) break;
        e0 = e1;
    }
    give(asked); if (error) std::rethrow_exception(error);
    if (bad) throw std::runtime_error("reading an expert from disk failed");
    double w = 0; for (int t = 0; t < pool.size(); t++) w += waited[t * 8];
    time.io_wait += w / pool.size();
}

static const char* const kNoNumber = "the model computed something that is not a number; its file may be damaged";
void Model::check(const float* l) const { card_sound(); uint32_t top = 0, x; for (int i = 0; i < vocab; i++) { std::memcpy(&x, l + i, 4); top = std::max(top, x & 0x7f800000u); } if (top == 0x7f800000u) throw Spoiled(kNoNumber); }
bool better(const std::pair<float, int>& a, const std::pair<float, int>& b) { return a.first != b.first ? a.first > b.first : a.second < b.second; }
void Model::best(const float* l, int n, int most, std::vector<std::pair<float, int>>& top) const {
    constexpr int tile = 4096; int idx[tile + 16]; top.clear();
    for (int a = 0; a < n; a += tile) {
        const int k = K.filter(l + a, std::min(tile, n - a), (int)top.size() < most ? -INFINITY : top.front().first, idx);
        for (int i = 0; i < k; i++) {
            const int id = a + idx[i]; if ((int)top.size() == most && l[id] <= top.front().first) continue;
            top.push_back({l[id], id}); std::push_heap(top.begin(), top.end(), better); if ((int)top.size() > most) { std::pop_heap(top.begin(), top.end(), better); top.pop_back(); }
        }
    }
    if ((int)top.size() < std::min(n, most)) throw Spoiled(kNoNumber);
    std::sort(top.begin(), top.end(), better); if (!top.empty() && !(top[0].first < INFINITY)) throw Spoiled(kNoNumber);
}

// The logits of n tokens. Where they are for writing, the highest bits of the weights, a third or half of the bytes, tell which words can be meant at all;
// only those get their exact logit. The others keep the rough one, but never above those.
void Model::words(const float* x, int n, float* out) {
    const size_t V = head_.nr; if (!writes || rough(head_.fmt) == head_.fmt || head_.card >= 0 || head_.groups() <= kExact * 4) { mm(head_, x, head_.nc - head_.pad, n, out, V); return; }
    QMat upper = head_; upper.fmt = rough(head_.fmt); mm(upper, x, head_.nc - head_.pad, n, out, V);
    for (int t = 0; t < n; t++) for (size_t i = vocab; i < V; i++) out[t * V + i] = -1e30f;  // padding
    std::vector<std::vector<int>> of(n); std::vector<std::vector<std::pair<float, int>>> tops(n); pool.dynamic(n, 1, [&](int a, int e) { for (int t = a; t < e; t++) {
        auto& top = tops[t]; best(out + t * V, (int)V, kExact, top); auto& g = of[t]; for (auto& [l, i] : top) g.push_back(i / kRows);
        std::sort(g.begin(), g.end()); g.erase(std::unique(g.begin(), g.end()), g.end());
    } });
    std::vector<std::pair<int, int>> work; for (int t = 0; t < n; t++) for (int g : of[t]) work.push_back({t, g});
    std::vector<float> sure(work.size() * kRows); pool.dynamic((int)work.size(), 8, [&](int a, int e) { for (int i = a; i < e; i++) K.matmul(head_, &qin_[work[i].first], 1, &sure[size_t(i) * kRows], kRows, work[i].second, work[i].second + 1); });
    std::vector<size_t> from(n + 1, 0); for (int t = 0; t < n; t++) from[t + 1] = from[t] + of[t].size();
    pool.split(n, [&](int a, int e) { for (int t = a; t < e; t++) {
        float *p = out + t * V, least = INFINITY; const auto at = [&](int g) { return &sure[(from[t] + size_t(std::lower_bound(of[t].begin(), of[t].end(), g) - of[t].begin())) * kRows]; };
        for (auto& [l, i] : tops[t]) least = std::min(least, at(i / kRows)[i % kRows]);
        for (size_t i = 0; i < V; i++) p[i] = std::min(p[i], least);
        for (int g : of[t]) std::memcpy(p + size_t(g) * kRows, at(g), kRows * 4);
    } });
}

// The likeliest tokens, for a guess. Only looks at a part of the vocabulary of constant size, and finds the candidates by the top two
// bits of the weights; those are then scored in full.
void Model::quick_head(const float* x, int most, Guess& g, const Rows& rows, const QMat* other) {
    const QMat& head = other ? *other : head_; const int G = head.groups(), D = head.nc; QMat upper = head; upper.fmt = rough(head.fmt);
    if (hot_.empty() || ++hot_age_ >= 32) {
        std::vector<int> pick(G); for (int i = 0; i < G; i++) pick[i] = i;
        if (G > kHot) { std::nth_element(pick.begin(), pick.begin() + kHot, pick.end(), [&](int a, int b) { return heat_[a] != heat_[b] ? heat_[a] > heat_[b] : a < b; }); pick.resize(kHot); std::sort(pick.begin(), pick.end()); }  // low numbers are common tokens
        hot_.clear(); hot_age_ = 0; for (int i : pick) if (!hot_.empty() && hot_.back().second == i && i - hot_.back().first < 64) hot_.back().second++; else hot_.push_back({i, i + 1});
    }
    int n = 0; std::vector<int> at; for (auto& r : hot_) { at.push_back(n); n += (r.second - r.first) * kRows; }
    float* lg = scratch(S_GUESS, size_t(n)); QInput in{}; if (!rows) { quantize_all(x, D - head.pad, 1, D, S_Q, head.pad); in = qin_[0]; }
    if (rows) rows(hot_, lg); else if (head.card >= 0) {  // in full at once
        std::vector<CardJob> jobs; for (size_t i = 0; i < hot_.size(); i++) jobs.push_back({&head, &in, lg + at[i], size_t(n), hot_[i].first, hot_[i].second}); on_card(jobs, 1);
    } else pool.dynamic((int)hot_.size(), 4, [&](int a, int e) { for (int i = a; i < e; i++) K.matmul(upper, &in, 1, lg + at[i], n, hot_[i].first, hot_[i].second); });
    if (hot_.back().second == G) for (int i = vocab - (G - 1) * kRows; i < kRows; i++) lg[n - kRows + i] = -1e30f;  // padding
    auto& top = g.top; best(lg, n, most, top); K.softmax(lg, n); double sum = 1, first = 0;
    for (auto& [l, i] : top) {  // swaps each candidate's rough share of the total for the exact one
        const int r = int(std::upper_bound(at.begin(), at.end(), i) - at.begin()) - 1, id = hot_[r].first * kRows + i - at[r]; alignas(64) float e[kRows]; if (rows || head.card >= 0) { l = lg[i]; i = id; continue; }
        K.matmul(head, &in, 1, e, kRows, id / kRows, id / kRows + 1); const double w = lg[i] * std::exp(double(e[id % kRows]) - l); sum += w - lg[i]; l = (float)w; i = id;
    }
    // The shares are turned back into logits, up to a constant.
    for (auto& [l, i] : top) l = l > 0 ? std::log(l) : -100.0f;
    std::sort(top.begin(), top.end(), better); first = std::exp(double(top[0].first)); g.p = first / sum;
}

}  // namespace mk
