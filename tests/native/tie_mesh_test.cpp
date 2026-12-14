// The disc's tie classes as the engine's meshes (src/native/tie_mesh.h), every level: each class' recipes read and each vertex
// given a colour. usage: rac2-tie-mesh-test <iso>
#include "native/tie_mesh.h"

#include <formats/iso9660.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

using namespace rac2;

int main(int argc, char** argv) {
    formats::Iso iso;
    std::string error;
    if (argc < 2 || !iso.open(argv[1])) return 2;
    int bad = 0;
    // a mix's arithmetic: one colour as it is, means cut down, each channel alone
    const uint32_t own[] = {0x80ff01fe, 0x80010203};
    bad += native::mixed({{0, 0, 0, 0}}, own, nullptr) != 0x80ff01fe;
    bad += native::mixed({{0, 0, 1, 1}}, own, nullptr) != 0x80800180;
    bad += native::mixed({{0, 1, 1, 1}}, own, nullptr) != 0x80400141;
    bad += native::mixed({{native::kNoColour, native::kNoColour, native::kNoColour, native::kNoColour}}, own, nullptr) != 0;
    const uint32_t special = 0x80112233;
    bad += native::mixed({{511, 511, 511, 511}}, own, &special) != special;
    if (bad != 0) std::printf("the mixes are wrong\n");
    for (int level = 0; level < 27; ++level) {
        formats::LevelCore core;
        if (!formats::read_level_core(iso, level, core, error)) continue;
        std::vector<formats::Texture> textures;
        for (const auto& r : core.textures[static_cast<int>(formats::TextureKind::Tie)]) {
            formats::Texture t;
            if (!formats::decode_texture(core, r, t, error)) t = {};
            textures.push_back(std::move(t));
        }
        native::MeshBuilder b;
        b.set_textures(textures);
        int classes = 0, failed = 0, unlit = 0;  // (unlit: a vertex takes the special colour, the class gives none)
        size_t most = 0, strange = 0;
        for (const auto& r : core.tie_classes) {
            formats::TieClass c;
            if (r.offset == 0 || !formats::decode_tie_class(core, r, c, error)) continue;
            ++classes;
            native::TieColours colours;
            rac::scene::Mesh mesh;
            if (!native::read_tie_colours(core.data, r.offset, r.offset, c, colours) || !b.add_tie(c, colours, {}, mesh)) {
                ++failed;
                std::printf("level %d class %u: not read\n", level, c.id);
            }
            const bool gives = (core.data[r.offset + 0x3c] & 0x10) != 0 || colours.count > native::kSpecialColour;
            for (const auto& m : colours.mixes) unlit += !gives && (m.of[0] == 511 || m.of[1] == 511 || m.of[2] == 511 || m.of[3] == 511);
            most = std::max(most, colours.mixes.size());
        }
        for (const auto& v : b.vertices) strange += !std::isfinite(v.u) || !std::isfinite(v.v) || !std::isfinite(v.pos.x + v.morph.x);
        for (const uint32_t i : b.indices) strange += i >= b.vertices.size();
        bad += failed + (strange != 0);
        std::printf("level %d: %d classes, %d not read; %zu vertices, %zu triangles, %zu ranges, %zu texture arrays, at most %zu mixes; strange %zu, mixes of no colour %d\n", level, classes, failed, b.vertices.size(),
                    b.indices.size() / 3, b.ranges.size(), b.arrays.size(), most, strange, unlit);
    }
    std::printf(bad == 0 ? "ok\n" : "FAILED\n");
    return bad != 0;
}
