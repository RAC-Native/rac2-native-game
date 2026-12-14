// RAC2's tie classes as the engine's meshes (rac-engine src/rac/scene/world_renderer.h), and their colours. Plain data in, plain
// data out: no device, no game state.
//
// An instance has up to 512 colours of its own, which the game lights (world_tie_lighting, L1 0x364060); a vertex' colour is one of
// them or a mean of up to four, which the class names by detail. A class' distinct mixes (up to 2,900) are what the engine's table
// has for each instance, and a vertex one index in them (rac::scene::vertex_colour).
#ifndef RAC2_NATIVE_TIE_MESH_H
#define RAC2_NATIVE_TIE_MESH_H

#include <formats/level_core.h>
#include <formats/tie_class.h>

#include <rac/scene/world_renderer.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <span>
#include <tuple>
#include <utility>
#include <vector>

namespace rac2::native {

inline constexpr uint16_t kSpecialColour = 511;  // in place of this one, a colour the class gives (its +0x3c has 0x10: at its +0x4c) to the instances that take it (+0x1e has 2)
inline constexpr uint16_t kNoColour = 0xffff;    // (a mix of these: black)

// The colour (of[0] + of[1] + of[2] + of[3]) / 4, each channel cut down: one colour four times, (a + b) / 2, (3a + b) / 4, ...
struct TieMix {
    std::array<uint16_t, 4> of{kNoColour, kNoColour, kNoColour, kNoColour};  // in order
    bool operator<(const TieMix& o) const { return of < o.of; }
};
struct TieColours {
    uint32_t count = 0;  // the instance's own
    std::vector<TieMix> mixes;
    // by detail, as the game writes them: the packets' vertices in their order, each packet's up to a multiple of four (the index of
    // a mix; past a packet's vertices one that nothing reads)
    std::array<std::vector<uint32_t>, 3> words;
};
// The recipes of the class at `cls` of `data` (its offset +0x34 counted from `base`: 0 in the game's memory, the class' own on the
// disc) for the details `c` has. False: not as expected
bool read_tie_colours(std::span<const uint8_t> data, size_t cls, size_t base, const formats::TieClass& c, TieColours& out);
// A mix from the instance's colours (R G B A, 0x80 = 1.0); `special`: what takes kSpecialColour's place; null: the instance's own
uint32_t mixed(const TieMix& m, std::span<const uint32_t> own, const uint32_t* special);

// Textures of one size as the layers of one array, and the meshes' triangles by array, clamping and opacity
struct MeshBuilder {
    struct Array {
        uint32_t w = 0, h = 0;
        std::vector<uint32_t> textures;  // in the level's table, by layer
    };
    struct Layer {
        int array = -1;
        uint32_t layer = 0;
        bool opaque = true;
    };
    std::vector<Array> arrays;
    std::vector<Layer> layers;                      // by the level's texture
    std::vector<std::pair<int, int>> textures;      // Range::texture: the array, the clamping (bit 0 u, bit 1 v)
    std::vector<rac::scene::Vertex> vertices;
    std::vector<uint32_t> indices;
    std::vector<rac::scene::Range> ranges;

    void set_textures(const std::vector<formats::Texture>& all);
    // `clamp`: by the class' local texture. False: the colours' words are not the vertices'
    bool add_tie(const formats::TieClass& c, const TieColours& colours, const std::array<uint8_t, 16>& clamp, rac::scene::Mesh& out);

private:
    std::map<std::pair<int, int>, uint16_t> texture_of_;
    std::map<std::tuple<int, int, bool>, std::vector<uint32_t>> part_;
    rac::scene::Mesh::Span end_part();
};

}  // namespace rac2::native

#endif
