#include "pens.h"

namespace mk {

int write_parts(Model& m, State& common, const std::vector<std::vector<int>>& parts, int most, const Sampling& sp, uint64_t seed, const std::function<bool(int, int)>& take) {
    struct Pen { int part, next; std::unique_ptr<State> s; Decoder d; };  // next: written, but not yet part of the state
    struct Aside { WeightStore& w; ~Aside() { w.take_back(); } } aside{*m.ws};  // goes last, after the conversations whose RAM it stands for
    const int N = (int)parts.size(), V = m.vocab_out(); int room = 0, begun = 0; while (room < std::min({most, N, kUndo}) && m.ws->set_aside(m.state_bytes())) room++;
    if (N && !room) throw std::runtime_error("no RAM for a second conversation");
    std::vector<std::unique_ptr<Pen>> pens; std::vector<State*> states; std::vector<int> in; std::vector<float> lg(size_t(std::max(room, 1)) * V);
    for (;;) {
        for (; begun < N && (int)pens.size() < room; begun++) {
            auto p = std::make_unique<Pen>(Pen{begun, 0, m.copy(common), Decoder(m, sp, seed + begun * 0x9e3779b97f4a7c15ull)}); const auto& t = parts[begun];
            for (int i = 0, n = (int)t.size(), k; i < n; i += k) { k = std::min(n - i, m.opt.max_batch); m.forward(*p->s, &t[i], k, lg.data(), i + k == n); }
            m.accept(*p->s, (int)p->s->fresh.size()); p->next = p->d.pick(lg.data()); if (take(p->part, p->next)) pens.push_back(std::move(p));
        }
        if (pens.empty()) return room;
        if (pens.size() == 1) { auto& p = *pens[0]; bool ended = false; p.next = p.d.step(*p.s, p.next, [&](int k) { return take(p.part, k); }, ended); if (ended) pens.clear(); continue; }
        states.clear(); in.clear(); for (auto& p : pens) { states.push_back(p->s.get()); in.push_back(p->next); }
        m.forward(states.data(), in.data(), (int)pens.size(), lg.data());
        for (size_t i = 0; i < pens.size(); i++) { auto& p = *pens[i]; m.accept(*p.s, 1); p.next = p.d.pick(&lg[i * V]); if (!take(p.part, p.next)) pens[i].reset(); }
        std::erase(pens, nullptr);
    }
}

}  // namespace mk
