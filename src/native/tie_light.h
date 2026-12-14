// The level's table of colours for the engine's renderer (WorldMeshes::colours, WorldInstance::colours), kept up with the game's
// lighting: an instance's lit colours in, its class' mixes of them in the table (tie_mesh.h), and what changed out as a frame's
// Relit. Plain data, no game state. One thread's; a frame taken from it is its own and may go to another.
#ifndef RAC2_NATIVE_TIE_LIGHT_H
#define RAC2_NATIVE_TIE_LIGHT_H

#include "native/tie_mesh.h"

#include <rac/facade/scene.h>

#include <cstdint>
#include <span>
#include <vector>

namespace rac2::native {

class TieLight {
public:
    // What a frame changed, with its own copy of the colours
    struct Changes {
        std::vector<uint32_t> rgba;
        std::vector<rac::scene::Relit> relit;  // (into rgba: moved with it, not copied)
        Changes() = default;
        Changes(Changes&&) = default;
        Changes& operator=(Changes&&) = default;
        Changes(const Changes&) = delete;
        Changes& operator=(const Changes&) = delete;
    };
    void clear();
    // The next instance, of a class with these colours (kept by the caller): its first colour in the table
    uint32_t add(const TieColours& colours);
    // The instance's lit colours, as many as its class has; `special`: what takes kSpecialColour's place (null: nothing). True: its
    // part of the table changed
    bool light(uint32_t instance, std::span<const uint32_t> own, const uint32_t* special);
    bool lit(uint32_t instance) const { return instance < instances_.size() && instances_[instance].lit; }  // (ever)
    const std::vector<uint32_t>& table() const { return table_; }
    Changes take();  // since the last one

private:
    struct Instance {
        const TieColours* colours;
        uint32_t first;  // in table_
        uint32_t own;    // in own_
        uint32_t special = 0;
        bool has_special = false, lit = false, changed = false;
    };
    std::vector<Instance> instances_;
    std::vector<uint32_t> own_;    // as last lit
    std::vector<uint32_t> table_;
    std::vector<uint32_t> changed_;  // instances
};

}  // namespace rac2::native

#endif
