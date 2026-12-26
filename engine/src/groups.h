// The file in which the makers of weights hand over finished matrices: any number of records one after the other, each a head and then
// the matrix's groups as they stand in a model file. No index, little endian. `repack` puts them into a model file.
#pragma once
#include <algorithm>
#include <array>
#include <cstring>
#include <map>
#include <stdexcept>
#include <string>

#include "pack.h"

namespace mk {

inline constexpr char kGroupMagic[] = "MKGROUP1";
struct GroupHead {
    char magic[8];
    uint32_t fmt;     // a Fmt, but not T6
    uint32_t rows;    // without padding
    uint32_t nc;      // inputs, padded to 256; BF and FF have them as they are
    uint32_t pad;     // how many of them are padding
    int32_t expert;   // -1: a fixed matrix
    uint32_t lut;     // of kinds with a table in kLut, otherwise 0
    uint64_t bytes;   // qmat_bytes(fmt, rows, nc)
    uint64_t sum;     // digest(groups, bytes)
    float table[48];  // R2, R3 and R4: RingTable, 32 values and 16 steps; otherwise zeros
    char name[80];    // as in the model file, such as blk.3.attn_q.weight, or blk.3.ffn_gate_exps for an expert; the rest zeros
};
static_assert(sizeof(GroupHead) == 320);

// Adds a record at `at`, which moves on. m.data: all groups; rows: without padding. The head goes last, so a record is never half there.
inline void put_groups(File& f, uint64_t& at, const std::string& name, int expert, int rows, const QMat& m) {
    GroupHead h{}; std::memcpy(h.magic, kGroupMagic, 8); if (name.empty() || name.size() > sizeof h.name) throw std::runtime_error("no name for a record: " + name);
    h.fmt = uint32_t(m.fmt); h.rows = uint32_t(rows); h.nc = uint32_t(m.nc); h.pad = uint32_t(m.pad); h.expert = expert; h.lut = ring_layout(m.fmt) ? 0 : m.lut;
    h.bytes = qmat_bytes(m.fmt, rows, m.nc); h.sum = digest(m.data, h.bytes); std::memcpy(h.name, name.data(), name.size());
    if (ring_layout(m.fmt)) { std::copy(m.ring->value, m.ring->value + 32, h.table); std::copy(m.ring->step, m.ring->step + 16, h.table + 32); }
    f.write_at(m.data, h.bytes, at + sizeof h); f.write_at(&h, sizeof h, at); at += sizeof h + h.bytes;
}

// What it takes to read them.
namespace groups {
using Table = std::array<float, 48>;
Table table_of(const GroupHead& h);  // without negative zeros
bool ring(const GroupHead& h);       // whether the kind has a table of its own
std::string kind(uint32_t f);        // its name
struct Places {  // where in the directory a name belongs
    PackDir& d; int each; std::map<std::string, std::pair<int, int>> parts;  // each: experts of a layer; parts: name -> layer, number of the part
    explicit Places(PackDir& dir);
    PackMat* find(const std::string& name);
};
std::string fault(const GroupHead& h, const std::string& name, Places& places);  // what is wrong with a head, or nothing
}  // namespace groups

}  // namespace mk
