#include "groups.h"

#include <cmath>

namespace mk::groups {

std::string kind(uint32_t f) { static const char* const names[] = {"X3", "N4", "K5", "K6", "B8", "BF", "FF", "T6", "X2", "S4", "K2", "D3", "Y3", "R2", "R3", "R4", "Q4", "K4", "M4", "X1", "K3", "Y2", "P8", "H8"}; return f < uint32_t(kFmts) ? names[f] : "kind " + std::to_string(f); }
Table table_of(const GroupHead& h) { Table t; for (int i = 0; i < 48; i++) t[i] = h.table[i] + 0.f; return t; }  // no negative zeros
bool ring(const GroupHead& h) { return ring_layout(Fmt(h.fmt)); }

Places::Places(PackDir& dir) : d(dir), each(dir.experts.empty() ? 0 : (int)dir.i("expert_count")) {
    for (int l = 0; l < (int)d.experts.size(); l++) for (int p = 0; p < 3; p++) if (d.experts[l].part[p].rows) parts["blk." + std::to_string(l) + "." + kExpertParts[p]] = {l, p};
}
PackMat* Places::find(const std::string& name) {
    if (const auto it = parts.find(name); it != parts.end()) return &d.experts[it->second.first].part[it->second.second];
    const auto it = d.mats.find(name); return it == d.mats.end() ? nullptr : &it->second;
}

std::string fault(const GroupHead& h, const std::string& name, Places& places) {
    if (std::any_of(h.name + name.size(), h.name + sizeof h.name, [](char c) { return c != 0; })) return "its name is not followed by zeros";
    const PackMat* m = places.find(name); if (!m) return "the model has no such matrix";
    if (const bool e = places.parts.count(name) != 0; e ? h.expert < 0 || h.expert >= places.each : h.expert != -1) return e ? "the number of the expert must be 0 to " + std::to_string(places.each - 1) : "it is not a matrix of experts";
    if (h.fmt > uint32_t(Fmt::R4) || Fmt(h.fmt) == Fmt::T6) return "matrices are not stored as " + kind(h.fmt);
    const Fmt f = Fmt(h.fmt); const uint64_t inputs = uint64_t(m->nc - m->pad), nc = f == Fmt::BF || f == Fmt::FF ? inputs : align_up(inputs, kSuper);
    if (h.rows != (uint32_t)m->rows || h.nc != nc || h.pad != nc - inputs) return "its shape is " + std::to_string(h.rows) + " x " + std::to_string(h.nc) + " with " + std::to_string(h.pad) + " inputs of padding, not " + std::to_string(m->rows) + " x " + std::to_string(nc) + " with " + std::to_string(nc - inputs);
    if (h.bytes != qmat_bytes(f, m->rows, (int)nc)) return "it has " + std::to_string(h.bytes) + " bytes, not " + std::to_string(qmat_bytes(f, m->rows, (int)nc));
    // Some kernels have the table of a kind built in.
    const bool any = f == Fmt::N4 || f == Fmt::S4; const uint32_t lut = f == Fmt::X3 || f == Fmt::D3 ? LUT_IQ3XXS : f == Fmt::Y3 ? LUT_IQ3S : two_bit_book(f) ? uint32_t(LUT_IQ2) : 0;
    if (any ? h.lut > 3 : h.lut != lut) return kind(h.fmt) + " does not go with lut " + std::to_string(h.lut);
    for (int i = 0; i < 48; i++) if (const float v = h.table[i]; !ring(h) ? v != 0 : i < 32 ? !(std::fabs(v) <= 127 && std::fmod(std::fabs(v), 2.f) == 1) : !(v >= 0 && std::isfinite(v))) return !ring(h) ? kind(h.fmt) + " has no table of its own" : "its table has the " + std::string(i < 32 ? "value " : "step ") + std::to_string(v);
    return "";
}

}  // namespace mk::groups
