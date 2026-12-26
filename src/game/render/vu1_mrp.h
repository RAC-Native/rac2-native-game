// The MRP's VU1 side (runtime/mrp/tie_mrp.h), shared by the hand ports whose instances it draws from templates
// (vu1_tie.cpp, vu1_shrub.cpp): a class's template made from VU memory, a class's key, the check of a kicked packet.
#ifndef RAC2_GAME_VU1_MRP_H
#define RAC2_GAME_VU1_MRP_H

#include <runtime/mrp/tie_mrp.h>
#include <runtime/vu/vu_interpreter.h>

#include <algorithm>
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
// The classes met, by key (one thread's): open addressing in one array, a lookup one cache line (a node map's lookups missed the
// cache, half as much again as the key). Emptied when half full. A template let go (runtime/mrp/template_life.h) leaves its key's place
// for the next of that key.
class ClassTable {
public:
    ClassTable() : e_(kSize) {}
    const mrp::TieTemplate* const* find(const ClassKey& k) const {
        for (size_t i = k.a & (kSize - 1);; i = (i + 1) & (kSize - 1)) {
            const Entry& e = e_[i];
            if (e.k.a == 0) return nullptr;
            if (e.k == k) return e.t == gone() ? nullptr : &e.t;
        }
    }
    const mrp::TieTemplate* insert(const ClassKey& k, const mrp::TieTemplate* t) {
        size_t i = slot(k);
        if (e_[i].k.a == 0 && ++n_ > kSize / 2) {
            std::fill(e_.begin(), e_.end(), Entry{});
            n_ = 1;
            i = slot(k);
        }
        e_[i] = {k, t};
        if (t != nullptr) {
            auto& c = t->life.classes;
            if (std::find(c.begin(), c.end(), std::pair{k.a, k.b}) == c.end()) c.emplace_back(k.a, k.b);
        }
        return t;
    }
    // the templates of `dead` out of it
    void forget(const mrp::TieDead& dead) {
        for (const auto& t : dead)
            for (const auto& [a, b] : t->life.classes) {
                Entry& e = e_[slot({a, b})];
                if (e.k.a != 0 && e.t == t.get()) e.t = gone();
            }
    }

private:
    static constexpr size_t kSize = 131072;
    struct Entry {
        ClassKey k{0, 0};
        const mrp::TieTemplate* t = nullptr;
    };
    // (an entry whose template was let go: an address no template has)
    static const mrp::TieTemplate* gone() {
        alignas(mrp::TieTemplate) static const char none = 0;
        return reinterpret_cast<const mrp::TieTemplate*>(&none);
    }
    // `k`'s place, or the empty one it would take
    size_t slot(const ClassKey& k) const {
        size_t i = k.a & (kSize - 1);
        while (e_[i].k.a != 0 && !(e_[i].k == k)) i = (i + 1) & (kSize - 1);
        return i;
    }
    std::vector<Entry> e_;
    size_t n_ = 0;
};

// The template of the packet at `out` (VU memory) whose vertex `i` (verts[i]) the program writes at slots[i] (quadwords from
// `out`; second: a second copy, -1 none), interned; nullptr when the packet is not one a template can stand for (a quadword of
// a vertex tag no vertex writes, a slot outside the packet or on a tag)
const mrp::TieTemplate* template_from(const VUState& s, std::vector<mrp::TieVertex>&& verts, const std::vector<std::pair<int32_t, int32_t>>& slots,
                                      uint32_t out);

// (testing, RAC2_MRP_*=2) the packet at `addr` against the one expanded from the record's template; counts printed as `what`
void check_packet(const VUState& s, uint32_t addr, const mrp::TieInstance& in, const char* what);

}  // namespace rac2::game::vu1mrp

#endif
