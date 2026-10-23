// The MRP's VU1 side (runtime/mrp/tie_mrp.h), shared by the hand ports whose instances it draws from templates
// (vu1_tie.cpp, vu1_shrub.cpp): a class's template made from VU memory, a class's key, the check of a kicked packet.
#ifndef RAC2_GAME_VU1_MRP_H
#define RAC2_GAME_VU1_MRP_H

#include <runtime/mrp/tie_mrp.h>
#include <runtime/vu/vu_interpreter.h>

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace rac2::game::vu1mrp {

// A class drawn into the buffer at `out`, as a key: its vertices' quadwords (from `v0`, `nq` of them) and its packet's tags and
// their data but the vertex tags' (128 bits of two mixes, word by word)
struct ClassKey {
    uint64_t a, b;
    bool operator==(const ClassKey& o) const { return a == o.a && b == o.b; }
};
struct ClassKeyHash {
    size_t operator()(const ClassKey& k) const { return static_cast<size_t>(k.a ^ (k.b * 0x9e3779b97f4a7c15ull)); }
};
ClassKey class_key(const VUState& s, uint32_t v0, uint32_t nq, uint32_t out);

// The template of the packet at `out` (VU memory) whose vertex `i` (verts[i]) the program writes at slots[i] (quadwords from
// `out`; second: a second copy, -1 none), interned; nullptr when the packet is not one a template can stand for (a quadword of
// a vertex tag no vertex writes, a slot outside the packet or on a tag)
const mrp::TieTemplate* template_from(const VUState& s, std::vector<mrp::TieVertex>&& verts, const std::vector<std::pair<int32_t, int32_t>>& slots,
                                      uint32_t out);

// (testing, RAC2_MRP_*=2) the packet at `addr` against the one expanded from the record's template; counts printed as `what`
void check_packet(const VUState& s, uint32_t addr, const mrp::TieInstance& in, const char* what);

}  // namespace rac2::game::vu1mrp

#endif
