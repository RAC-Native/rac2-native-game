// The sky drawn by the MRP from its own data (docs/mrp-sky-fx-hud.md, "The sky"): the level's `sky.mrps` (its shells' clusters and
// their textures) in the frame's widened view, each vertex in clip space (the GPU clips), at the far plane -- in place of the
// triangles the EE projects (sky_render: 1/16 of a GS pixel, Q 1, the triangles past a side or behind the camera the GS's to
// cope with).
//
// - The game's thread (render_frame, after sky_render): a frame's record -- each shell's matrix (the shell's rotation from the
//   angles sky_shell_rotate left, then the sky's projection, camera +0x100), the screen's scale and offset, the TEX0 each sky
//   texture was given this frame -- noted with the packet buffer's range the pass wrote its chain into.
// - The DMA's sink (rc_gpu.cpp): the sky's chain met: a mark through the stages, with the record, and one at its end.
// - The GS stage (Gs::sky_begin / sky_end): the replica reads the sky's GIF data as before (its register writes, the textures'
//   uploads) but its triangles are not drawn; their drawing state (one textured, one not) is kept, and at the end each shell's
//   triangles are made from the asset with it (sky_primitives): primitives of type 3, Primitive::clip. The EE's choice of triangles is
//   kept (one wholly past a side of the clip volume, the far one too, is not drawn); the texture stays affine on the screen, as the
//   EE's (Q 1).
//
// RAC2_MRP_SKY=replica (or 0) keeps the replica's triangles (the default without the MRP).
#ifndef RAC2_RUNTIME_MRP_SKY_NATIVE_H
#define RAC2_RUNTIME_MRP_SKY_NATIVE_H

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

namespace rac::gs {
struct DrawState;
struct Primitive;
struct TexImage;
}  // namespace rac::gs
namespace rac2::gs {
using rac::gs::DrawState;
using rac::gs::Primitive;
using rac::gs::TexImage;
}

namespace rac2::mrp {

struct SkyAsset;

// a frame's sky (the game's thread makes it, the GS stage draws it)
struct SkyFrame {
    std::shared_ptr<const SkyAsset> asset;
    struct Shell {
        uint32_t index = 0;
        bool textured = false;
        float m[4][4] = {};  // the clip vector: x m[0] + y m[1] + z m[2] + m[3] (the cluster's vertex, s16 as floats)
    };
    std::vector<Shell> shells;
    float sx = 0, sy = 0, ox = 0, oy = 0;  // the screen: X = clip.x / w * sx + ox (GS pixels, XYOFFSET in), Y the same
    std::vector<uint64_t> tex0;            // each sky texture's TEX0 this frame (0: not uploaded)
};

// (asked for every transfer the DMA's sink hands on: inline, made at the first call, as fx_marks_on)
bool sky_native_env();
inline bool sky_native_on() {
    static const bool on = sky_native_env();
    return on;
}

// (the game's thread) the sky pass wrote its chain into [first, end) of the packet buffer: `f` its record (level `level`'s sky,
// the sky header at EE address `sky`); false when the level's sky.mrps is not the sky in memory (the replica draws it)
bool sky_note(uint32_t first, uint32_t end, SkyFrame&& f, int level, uint32_t sky);
// the record of the sky's chain a tag at `addr` belongs to (the last frames' notes), null none
std::shared_ptr<const SkyFrame> sky_at(uint32_t addr);
void sky_done(const SkyFrame* f);
void sky_vsync();

// (the GS stage) the frame's sky as primitives (type 3, clip): textured shells with `textured` (its TEX0's size the texture's),
// the others with `flat`; a state not given (null) draws none of its kind. `xyoffset` the context's XYOFFSET
// `decodes`: the replica's decodes of the textures the EE's triangles read, by TEX0 -- a sky texture the game changed (its decode not
// the asset's; none seen on the levels checked) is drawn with the decode
void sky_primitives(const SkyFrame& f, const gs::DrawState* textured, const gs::DrawState* flat, uint64_t xyoffset,
                    const std::vector<std::pair<uint64_t, std::shared_ptr<const gs::TexImage>>>& decodes,
                    const std::function<void(gs::Primitive&)>& out);

}  // namespace rac2::mrp

#endif
