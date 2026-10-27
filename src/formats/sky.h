// A level's sky as the MRP draws it (docs/formats/level-core.md, "The sky"): its textures and its shells, each shell its
// clusters, each cluster its vertices (s16 x y z, alpha), their s t and its triangles (three indices, a texture). Decoded
// from the level's data on the disc (index +0x10); our own decoder (the layout as Wrench documents Ratchet & Clank and
// Going Commando's, cross-checked on the data).
#pragma once

#include <formats/level_core.h>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace rac2::formats {

struct SkyCluster {
    std::array<float, 4> bsphere{};
    std::vector<std::array<std::int16_t, 4>> verts;  // x y z alpha
    std::vector<std::array<std::int16_t, 2>> st;
    std::vector<std::array<std::uint8_t, 4>> tris;  // three indices, the texture
};
struct SkyShell {
    std::uint32_t flags = 0;
    std::vector<SkyCluster> clusters;
};
struct Sky {
    std::array<std::uint8_t, 4> colour{};
    std::int16_t clear_screen = 0;
    std::vector<Texture> textures;  // (one mip; the palette in index order)
    std::vector<SkyShell> shells;
};

bool decode_sky(const LevelCore& core, Sky& out, std::string& error);
bool write_sky(const std::string& path, const Sky& sky, std::string& error);
bool read_sky(const std::string& path, Sky& sky, std::string& error);

}  // namespace rac2::formats
