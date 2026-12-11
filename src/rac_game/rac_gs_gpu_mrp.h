// docs/gs.md section 13, G4.3: rac2's MRP names for the module's core compiled with RAC_GS_GPU_MRP=1 (gs_hooks.h includes this
// game header then). The records' types and the functions that read them stay rac2's (section 10: out whole, behind one seam);
// the core names them as rac::gs_gpu::mrp:: and rac::gs_gpu::formats::, which this brings in. Functions taking rac2's GS vertex
// take the module's: rac2's GS types are the module's (rac2::gs::Vertex is rac::gs::Vertex).
#pragma once

#include <runtime/gs/gs_emu.h>
#include <runtime/mrp/moby_native.h>
#include <runtime/mrp/texture_assets.h>
#include <runtime/mrp/tfrag_mrp.h>
#include <runtime/mrp/tie_mrp.h>
#include <runtime/mrp/world_assets.h>
#include <formats/level_core.h>

#include <rac/gs/gs_replica.h>

#include <cstdint>
#include <vector>

namespace rac::gs_gpu::formats {
using rac2::formats::Texture;
}  // namespace rac::gs_gpu::formats

namespace rac::gs_gpu::mrp {
using Texture = rac2::formats::Texture;  // (an exported texture)
using rac2::mrp::MobyNativeChunk;
using rac2::mrp::MobyNativeSkin;
using rac2::mrp::TfragDraw;
using rac2::mrp::kTfragConstQw;  // (a record's, mrp_tfrag.comp's: the facade's GsTfrag)
using rac2::mrp::kTfragImageQw;
using rac2::mrp::TfragGroup;
using rac2::mrp::TieDraw;
using rac2::mrp::TieGroup;
using rac2::mrp::TiePlan;
using rac2::mrp::TieStrip;
using rac2::mrp::TieTemplate;
using rac2::mrp::TieVertex;
using rac2::mrp::image_hash;  // (inline in rac2's header: no symbol)


}  // namespace rac::gs_gpu::mrp

// rac2's answers to the module's MRP hooks (gs_gpu::Hooks, docs/gs-g6.md 0c), for the game's Hooks to call: the vertices in the
// module's layout
namespace rac::gs_gpu::mrp {
inline void tie_triangles_rac2(const TieDraw& d, std::uint32_t group, std::uint64_t xyoffset, bool flat, std::vector<rac::gs::Vertex>& out) {
    out.clear();
    rac2::mrp::tie_triangles(d, group, xyoffset, flat, out);
}
inline bool tfrag_triangles_rac2(const TfragDraw& d, std::uint32_t group, std::uint64_t xyoff, bool flat, std::vector<rac::gs::Vertex>& out,
                            std::vector<std::uint8_t>* adc) {
    out.clear();
    return rac2::mrp::tfrag_triangles(d, group, xyoff, flat, out, adc);
}
}  // namespace rac::gs_gpu::mrp
