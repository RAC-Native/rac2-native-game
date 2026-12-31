// The MRP's native mobys (docs/mrp-frame.md, "The mobys drawn natively"; rac1-native's mrp_moby_renderer): every moby the draw
// loop drew, skinned, lit and transformed on the GPU from its class's asset (`mobys.mrpm`, the armors', the gadgets') and its
// frame's records (the joints, the light rows, the flat colour), in place of the positions and colours the CPU reference
// (moby_mrp.h) writes into the chain.
//
// How the pieces meet (each on its thread):
// - the game's thread (src/game/ovl/moby_native.cpp): the draw loop's observer and the skinning's give per moby its chain's
//   addresses, its record's parts (each part's vertex data, resolved here into its asset's slots: per slot its bind position,
//   normal, and the VU0 matrix it is skinned with as one joint or a blend of two or three) and its pose; when the DMA sends a
//   moby's chain to VIF1, a mark goes ahead of it into the VU1 stage (rc_gpu.cpp vif1_sink: moby_native_at);
// - the VU1 stage: each moby program start after the mark is the moby's next part (vu1_moby.cpp): its chunk handed on as a
//   record (mrp::TieDraw, a primitive of type 9 per group) whose occurrences carry their slot's geometry and whose moby carries
//   its pose (MobyNativeSkin);
// - the drawing thread (vk_gs.cpp, tie_main.glsl): the vertex shader does the VU0 skinning, the lighting with the EE's rounding
//   (toward zero), then the moby program's transform; the GS's texture function, mip, fog and alpha test in gs.frag.
#pragma once

#include <runtime/mrp/moby_mrp.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

namespace rac2::mrp {

// A moby's pose and lights for its skinning, the frame's: the joints the skinning read (16 floats each, its rows), the record's
// light rows (+0x40..+0xbf) and flat colour (+0xac), the normal table (the scratchpad's 0x3800: 256 pairs)
struct MobyNativeSkin {
    int o_class = -1;
    std::vector<float> joints;
    float light[8][4] = {};
    uint32_t flat = 0;
    std::shared_ptr<const std::array<float, 512>> normals;
};

// One slot of a part (the VU1 vertex the skinning writes) as the shader skins it: the bind position, the normal's angle bytes,
// the VU0 matrix as n joints (1: the joint's own; 2 / 3: M[j0] w0 + M[j1] w1 (+ M[j2] w2)), and whether it takes the record's
// flat colour (the part's tail). Two quadwords on the GPU (geom()).
struct MobyNativeSlot {
    int16_t pos[3] = {};
    uint8_t normal[2] = {};
    uint8_t n = 0;  // (0: not resolved)
    uint8_t tail = 0;
    uint8_t joint[3] = {}, weight[3] = {};
    static constexpr uint32_t kFromMemory = 1u << 24;  // (out[3]: the occurrence's position and colour VU1's memory's, the record's)
    void geom(uint32_t out[8]) const {
        out[0] = static_cast<uint32_t>(static_cast<int32_t>(pos[0]));
        out[1] = static_cast<uint32_t>(static_cast<int32_t>(pos[1]));
        out[2] = static_cast<uint32_t>(static_cast<int32_t>(pos[2]));
        out[3] = normal[0] | static_cast<uint32_t>(normal[1]) << 8 | static_cast<uint32_t>(n) << 16 | static_cast<uint32_t>(tail) << 20;
        out[4] = joint[0] | static_cast<uint32_t>(joint[1]) << 8 | static_cast<uint32_t>(joint[2]) << 16;
        out[5] = weight[0] | static_cast<uint32_t>(weight[1]) << 8 | static_cast<uint32_t>(weight[2]) << 16;
        out[6] = out[7] = 0;
    }
};
// A record's part: its slots, resolved through the parts before it in the record (the VU0 matrices they stored, the vertex
// cache); `ok` false when a slot reads what this record did not write (the part left to the CPU reference's record)
struct MobyNativePart {
    bool ok = false;
    uint64_t head = 0;  // its chunk's index block as VU1 holds it (the VIF list's V4-8 UNPACK at kHead), its first 3 quadwords' hash
    static uint64_t head_hash(const uint32_t* words12) {
        uint64_t h = 0xcbf29ce484222325ull;
        for (int i = 0; i < 12; ++i) h = (h ^ words12[i]) * 0x100000001b3ull;
        return h;
    }
    std::vector<MobyNativeSlot> slots;
};

// A moby drawn this frame, as its mark carries it to the VU1 stage
struct MobyNativeMoby {
    uint64_t serial = 0;
    // the program starts in the codes of the DMA tag its mark came with (the moby before's last MSCAL, sent ahead of this moby's
    // chain): they are still the moby before's parts
    uint32_t starts_before = 0;
    uint32_t shadow = 0;  // (testing: the record's +0x14 | +0x16 << 16)
    bool skipped = false;  // its record's skinning skipped (RAC2_MOBY_SKIP): its vertices in the chain never written
    std::shared_ptr<const MobyNativeSkin> skin;
    // its record's parts (null: the part not drawn natively), shared by every record of the same parts
    std::shared_ptr<const std::vector<std::shared_ptr<const MobyNativePart>>> parts;
    size_t part_count() const { return parts != nullptr ? parts->size() : 0; }
    const MobyNativePart* part(size_t k) const { return k < part_count() ? (*parts)[k].get() : nullptr; }
    // per part the slots its chain sends to VU1 (the positions' UNPACK): a chunk's vertex past them is what VU1's memory held
    // (a chunk before's), drawn so by the game -- natively too, from the record's (geometry flag kFromMemory)
    std::vector<uint16_t> sent;
    // (the VU1 stage, this mark's copy) per part whose index block is not known -- decoded from EE memory --: its chunk's index block
    // as drawn, 0 none yet; a part sent again is told by it
    mutable std::vector<uint64_t> heads_seen;
    // (moby_direct.h) per part its positions' REF tag in the chain, and -- a moby let through VU1 for a class not learnt yet -- its
    // chunk's key (0: none), learnt from the chunk
    std::vector<uint32_t> part_tags;
    std::vector<uint64_t> direct_keys;
    uint32_t chain_first = 0, chain_end = 0;  // (its chain parts in the packet buffer, as the draw observer gave them)
    bool has_ram_head() const {  // (a part whose index block is not known: decoded from EE memory)
        for (size_t k = 0; k < part_count(); ++k)
            if (part(k) != nullptr && part(k)->head == 0) return true;
        return false;
    }
};

// A chunk's native data, with its record (TieDraw::native): the moby's pose, and per occurrence its slot's geometry (8 words)
struct MobyNativeChunk {
    std::shared_ptr<const MobyNativeSkin> skin;
    uint64_t skin_serial = 0;
    uint32_t part = 0, parts = 0;  // (its part, of the moby's: testing)
    bool skipped = false;          // (its record's skinning skipped: the record's vertices never written)
    bool clip = false;  // (the clipping start 0x00a's chunk: its vertices may lie behind the camera, clipped by the GPU)
    uint32_t clip_scale[4] = {};  // (a clipping chunk's: B+650, the clip vector's scale -- 0x00a clips |x k.x|, |y k.y|, |z k.z| to |w k.w|)
    // (a clipping chunk drawn from the chain's vertices, moby_direct.h: 0x00a's fog per vertex -- its w plus the offset's, between B+647.x,
    // `fog_least`, and 255 -- and the triangles 0x00a does not draw, a bit each in the order of its template's plan's triangles -- empty: none)
    bool fog_vertex = false;
    uint32_t fog_least = 0;
    std::vector<uint32_t> cull;
    bool inside = false;  // (and every vertex of it inside the B+650 box: nothing to clip, drawn as 0x00e's records are -- not homogeneous)
    // per occurrence its slot's geometry (MobyNativeSlot::geom), shared by the chunks of a part drawn with the same template
    std::shared_ptr<const std::vector<uint32_t>> geom_shared;
    const std::vector<uint32_t>& geom() const {
        static const std::vector<uint32_t> none;
        return geom_shared != nullptr ? *geom_shared : none;
    }
};

struct TieDraw;
// (the drawing thread: a group drawn from triangles made on the CPU -- VkGs's draw_tie_cpu) a native chunk's occurrences skinned and lit
// here as the vertex shader does it, with the EE's rounding: their positions' integers into `mv` (TieDraw::mv's layout) and their
// colours into `col`. With the skinning skipped the record's own are not written
void moby_native_cpu(const TieDraw& d, std::vector<uint32_t>& mv, std::vector<uint32_t>& col);

// (the VU1 stage: a native chunk of a moby whose skinning was skipped) its record's positions and colours' alphas made the shader's:
// the record's are VU1's memory's, never written (moby_mrp's fixed pattern), and the GS stage reads them -- the mip levels a group
// draws with by its vertices' Q (mrp::moby_group_q), the alpha test's bounds (TieDraw::col_alpha). The alpha is the light rows' (rows
// 3..5's w zero), the flat colour's for the part's tail; else the colours lit here too
void moby_native_fill(TieDraw& d);
// (testing, RAC2_MRP_MOBYS_FILL_CHECK=1 with RAC2_MOBY_SKIP=0) what moby_native_fill makes, positions and colours, against the record's
// (the skinning's), per occurrence
void moby_native_fill_check(const TieDraw& d);

// RAC2_MRP_MOBYS: native (the default in the MRP's frame, RAC2_RENDERER=mrp) or replica (the chunks' records with the CPU
// reference's vertices, as before)
bool moby_native_on();

// (the game's thread, rc_gpu.cpp vif1_sink) the moby whose chain holds EE address `a` (data, or the tag of a REF), drawn and not
// marked yet: its mark (owned by the caller), null when none
MobyNativeMoby* moby_native_at(uint32_t a);
// (the VU1 stage's thread) a moby's mark arrived: the moby program's next starts are its parts
void moby_native_mark(MobyNativeMoby* m);
// (the VU1 stage's thread) a moby program start (0x00a / 0x00e): the current moby and its next part (null: none); the start is that
// part's when its chunk's index block is the part's (MobyNativePart::head), then moby_native_matched moves on to the next. A start
// that is not (a shadow mesh's chunk, between the parts) is drawn from its record
const MobyNativeMoby* moby_native_start(uint32_t& part);
void moby_native_matched();
// (the VU1 stage's thread) the chunk the last start is of its moby's, in the chain's order (moby_direct.h: a moby let through VU1's
// keys are per chunk)
uint32_t moby_native_chunk();
// (the VU1 stage's thread, moby_direct.h) a moby straight from the chain hands a chunk on to VU1: the cursor set as the moby's mark and
// its starts before would have left it
void moby_native_cursor(std::shared_ptr<const MobyNativeMoby> m, uint32_t part, uint32_t chunk);

// The game's side's entry points (src/game/ovl/moby_native.cpp sets them)
using MobyNativeAt = MobyNativeMoby* (*)(uint32_t a);
extern MobyNativeAt g_moby_native_at;

// (testing) the counts: chunks native, left to the records, and why (RAC2_MRP_STATS / at exit)
struct MobyNativeCounts {
    std::atomic<uint64_t> marks{0}, chunks{0}, native{0}, clip{0}, no_moby{0}, no_pose{0}, no_part{0}, from_memory{0}, dropped{0}, unresolved{0}, no_template{0};
    std::atomic<uint64_t> past_skipped{0}, other_skipped{0};  // (of no_part: a skipped moby's chunks past its parts, and between them)
    std::atomic<uint64_t> repeats{0};  // (chunks drawn natively as a part sent again: of native)
    // (clipping chunks drawn from the chain's vertices, moby_direct.h: not of native; with a vertex outside the B+650 box; with triangles culled)
    std::atomic<uint64_t> clip_data{0}, clip_clipped{0}, clip_culled{0}, clip_backface{0};  // (and with back faces culled, moby_direct.h)
};
MobyNativeCounts& moby_native_counts();
void moby_native_report();

}  // namespace rac2::mrp
