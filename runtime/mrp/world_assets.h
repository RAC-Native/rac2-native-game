// The world's assets for the MRP's native world (docs/mrp-world.md): every level's `world.mrpw` (src/formats/mrp_world.h) indexed
// by content -- a tie or shrub packet's vertices and strips (formats::tie_packet_key) -- so that a template the VU1 stage meets is
// drawn with its class's exported geometry, as rac1-native draws its world from its assets.
#ifndef RAC2_RUNTIME_MRP_WORLD_ASSETS_H
#define RAC2_RUNTIME_MRP_WORLD_ASSETS_H

#include <cstdint>

namespace rac::formats {
struct Texture;
}
namespace rac2::formats {
struct TieClassPacket;
}

namespace rac2::mrp {

struct TieTemplate;

// the index built on a thread of its own (once; false: no assets)
bool world_assets_start();

// Where a template's geometry comes from: its exported packet (kind 0 a tie class's, at `lod`; 1 a shrub class's), the level's
// file, the class's index and id in it, the packet's index
struct WorldAssetRef {
    uint8_t level = 0, kind = 0, lod = 0;
    uint16_t cls = 0, packet = 0;
    uint32_t id = 0;  // the class's id (its o_class)
};

// the exported packet whose vertices and strips are `t`'s (the plan's), its geometry put into `t` (the vertices' x y z, deltas,
// s t q and morph flags: the asset's bits; their w, the VU's slots, kept). Waits for the index. false: none (t as it was)
bool world_asset_geometry(TieTemplate& t, WorldAssetRef& ref);

// the exported texture a template's group `group` draws with (TieTemplate::group_tex: its class's), `id` its own for a cache's
// key; null: none known
const rac::formats::Texture* world_group_texture(const TieTemplate& t, uint32_t group, uint64_t& id);

// (RAC2_MRP_STATS) the templates so far: from the assets, not found
void world_asset_counts(uint64_t& found, uint64_t& missed);

}  // namespace rac2::mrp

#endif
