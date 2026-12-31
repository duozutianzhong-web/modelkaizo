#include "gpu_products.h"

#include <algorithm>
#include <bit>
#include <cstring>

namespace mk {

#include "gpu/words.inl"

ExpertProducts::ExpertProducts(Gpu& g) : g_(g), shader_(g.info().dot ? g.shader(k_expert_dot, sizeof k_expert_dot) : g.shader(k_expert, sizeof k_expert)) {}
bool ExpertProducts::takes(const PackExperts& e) {
    for (auto& m : e.part) if (!m.nr || m.off % 4 || !((m.fmt == Fmt::D3 && m.lut == LUT_IQ3XXS) || (m.fmt == Fmt::Y3 && m.lut == LUT_IQ3S) || (m.fmt == Fmt::N4 && m.lut < 4) || m.fmt == Fmt::K5 || m.fmt == Fmt::K4 || m.fmt == Fmt::K6 || m.fmt == Fmt::B8 || m.fmt == Fmt::Q4 || m.fmt == Fmt::M4)) return false;
    const PackMat &a = e.part[0], &b = e.part[1]; return a.fmt == b.fmt && a.lut == b.lut && a.nr == b.nr && a.nc == b.nc;
}
void ExpertProducts::lie(int layer, std::vector<Shelf> shelves, size_t place_bytes) { layers_[layer] = {std::move(shelves), uint32_t(place_bytes / 4)}; }
void ExpertProducts::gate_up(const Which& e, int n, uint32_t x, uint32_t step, uint32_t gate, uint32_t up) { add(e, 0, 2, n, x, step, gate, up); }
void ExpertProducts::down(const Which& e, int n, uint32_t x, uint32_t step, uint32_t to) { add(e, 2, 1, n, x, step, to, to); }
void ExpertProducts::add(const Which& e, int part, int parts, int n, uint32_t x, uint32_t step, uint32_t to, uint32_t to2) {
    if (n < 1 || n > kTokens) throw GpuError("too many tokens at once");
    const auto lies = layers_.find(e.layer); if (lies == layers_.end()) throw GpuError("nobody has said where the experts of layer " + std::to_string(e.layer) + " are");
    const uint32_t size = lies->second.size;
    const PackMat *m = e.expert.part + part, *last = m + parts - 1; const auto L = group_layout(m->fmt, m->nc); auto w = [](size_t bytes) { return uint32_t(bytes / 4); };
    const bool plain = m->fmt != Fmt::D3 && m->fmt != Fmt::Y3 && m->fmt != Fmt::N4 && m->fmt != Fmt::M4; const uint32_t lut = plain ? 0 : m->lut; const float one = plain ? 1 : kLutUnit[lut]; uint32_t unit, v[4]; std::memcpy(&unit, &one, 4); std::memcpy(v, kLut[lut], 16);
    for (const Shelf& s : lies->second.shelves) {
        const uint32_t push[] = {e.ids, e.table + uint32_t(e.layer) * kIds, s.at.at - s.first * size, size, s.first, s.end, x, step, uint32_t(m->nr), w(L.stride), w(L.extra), w(L.scales), w(L.d), uint32_t(n), w(m->off), w(last->off), to, to2};
        g_.step(shader_, {uint32_t(m->fmt), std::bit_ceil(uint32_t(std::min(n, kShare))), uint32_t(parts == 2 ? kRanks : 1), uint32_t(m->nc), unit, v[0], v[1], v[2], v[3]}, s.at.arena, push, sizeof push, uint32_t(m->nr + 63) / 64, uint32_t(n * kRanks), uint32_t(parts));
    }
}

}  // namespace mk
