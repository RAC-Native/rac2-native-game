// The MRP's tfrags (docs/mrp-roadmap.md, phase 1): the terrain's VU1 program (micro image c7b7978a49046dbd, the same
// program as Ratchet & Clank 1's: rac1-native's src/formats/world_mrp.cpp tfrag_kick) as a record and its expansion.
//
// A record is what one start of the program reads: the piece's image (the input buffer at XTOP, 0x148 quadwords: the
// header, the view matrix at +5..+8, the records, the vertex infos, the parent and index lists, the strip list, the
// texture table) and the pass's constants (0x290..0x29d). tfrag_expand makes the GIF packets the program kicks for it,
// with the VU's arithmetic (vu_native_fast.h: operands clamped, IEEE single rounding, no fused multiply-add, results
// clamped), so the program's own run can be left out where the record is drawn.
//
// The starts (the program's jump table): 0x008 / 0x00a / 0x00e / 0x010 the morphed levels of detail (the emitter 0x45d),
// 0x006 / 0x00c / 0x014 the far image with the guard band (0x652). 0x004 (0x51d) and 0x012 (0x382) were never met; they
// stay with the generated port.
#ifndef RAC2_RUNTIME_MRP_TFRAG_MRP_H
#define RAC2_RUNTIME_MRP_TFRAG_MRP_H

#include <cstdint>
#include <vector>

namespace rac::gs {
struct Vertex;
}
namespace rac2::gs {
using rac::gs::Vertex;
}

namespace rac2::mrp {

constexpr uint32_t kTfragImageQw = 0x148;  // an input buffer (the double buffer's halves: 0x000, 0x148)
constexpr uint32_t kTfragConstQw = 14;     // 0x290..0x29d

struct TfragRecord {
    uint32_t start = 0;  // the program's start (micro address)
    uint32_t base = 0;   // XTOP: 0x000 or 0x148
    uint32_t image[kTfragImageQw * 4] = {};
    uint32_t consts[kTfragConstQw * 4] = {};
};

// The packet one kick sends: its quadwords, and per quadword what it is (for a comparison: the ST quadwords' w is the
// program's leftover, the GS reads it not).
struct TfragPacket {
    std::vector<uint32_t> q;     // four words a quadword
    std::vector<uint8_t> part;   // 0 a GIF tag, 1 an A+D quadword, 2 ST, 3 RGBAQ, 4 XYZF2
};

// Whether the record's start is one tfrag_expand stands for.
bool tfrag_start_known(uint32_t start);
// The packets the program kicks for `r`, in order; false when the start is not one it stands for, or the image is not one
// it can walk (a list past the buffer: the generated port then).
bool tfrag_expand(const TfragRecord& r, std::vector<TfragPacket>& out);
// The input buffer as the program leaves it for `r` (its transform, morphs and fixes write into it; the next starts' records read
// what their unpacks do not write over): into `image` (kTfragImageQw quadwords); false as tfrag_expand
bool tfrag_after(const TfragRecord& r, uint32_t* image);

// The quadwords tfrag_expand reads or writes of the record's memory (`touched`: 0x400 flags by VU address, the image at r.base, the
// constants at 0x290): what a record made elsewhere must hold as VU1's memory does (runtime/mrp/world_tfrag_direct.h)
bool tfrag_touched(const TfragRecord& r, uint8_t* touched);
// tfrag_after, and what the start reads or writes (its steps', then its emission's walk: the same quadwords as tfrag_touched, without
// the emission's arithmetic); false as tfrag_after or a walk past the buffer
bool tfrag_after_reads(const TfragRecord& r, uint32_t* image, uint8_t* touched);

// What the GS reads of a record's packets that is not the program's arithmetic (the strip list, the texture table, the two GIF
// tags), for the record drawn without its packets (the MRP's tfrags on the GPU, src/render/vk/vk_tfrag.cpp): the texture
// switches and the strips' triangles. A group: the strips after a texture switch (its five A+D quadwords), up to the next one.
struct TfragGroup {
    uint32_t tex = 0;                  // the switch's A+D quadwords (image-relative, five)
    uint32_t first_tri = 0, ntri = 0;  // its strips' triangles: a strip of n vertices n - 2 of them, in the emission's order
};
struct TfragLayout {
    std::vector<TfragGroup> groups;
    uint32_t nverts = 0, ntris = 0;  // (the vertices sent, the triangles: those whose last vertex has ADC included)
    uint64_t strip_prim = 0;         // the strips' tag's PRIM (its PRE)
    bool tex_pre = false;            // (the texture switches' tag writes PRIM too: tex_prim)
    uint64_t tex_prim = 0;
    // the bounds of the alpha of the colours mrp_tfrag.comp works out (0 .. 255: not known): the records' own, as the morph (its
    // factors f0 f0 f1 summing to 1) mixes them -- one less for the truncation of a mix. The alpha test is then known to pass or fail
    // for a whole group whose texture's alphas are known too: one half, its depth tested before the shader (gs_core.cpp)
    uint8_t alpha_lo = 0, alpha_hi = 255;
};
// false: a start or an image it does not stand for (tfrag_expand's), or tags the GS would read otherwise (the packets then)
bool tfrag_layout(const TfragRecord& r, TfragLayout& out);

// A record as the GS draws it (a primitive of type 10 per group, gs_emu.h)
struct TfragDraw {
    TfragRecord r;
    TfragLayout l;
    uint64_t serial = 0;  // (unique per record)
};
// The triangles of group `group` as the GS makes them from the record's packets (tfrag_expand): per triangle its three vertices
// (x / y with XYOFFSET `xyoff` removed; flat: the colour of the last), `adc` per triangle whether its last vertex has ADC (the
// GS draws it not). False: the record not expanded.
bool tfrag_triangles(const TfragDraw& d, uint32_t group, uint64_t xyoff, bool flat, std::vector<gs::Vertex>& out, std::vector<uint8_t>* adc);

// The bounds of the clip w of the record's vertices (from its records' positions through the view, a margin added; the morphed
// ones lie between their own and their parents'): false when they reach 0 or are not finite
bool tfrag_w_bounds(const TfragRecord& r, double& lo, double& hi);

// (the GS threads, rc_gpu.cpp) where the program's starts hand their records instead of kicking their packets; null: the
// packets kicked
using TfragSink = void (*)(const TfragRecord& r);
extern TfragSink g_tfrag_sink;

// RAC2_MRP_TFRAG: 0 off (the default with the GS replica), 1 on (the records drawn; the default in the MRP's frame,
// RAC2_RENDERER=mrp), 2 check: every start's packets expanded from its record and compared with the program's (testing; the
// program's packets drawn)
int tfrag_mode();
// (set by the renderer: the MRP's frame draws the records' groups -- primitives of type 10 -- on the GPU, vk_tfrag.cpp)
extern bool g_tfrag_gpu;
// (testing) each record a start makes, the MRP's asset check's (runtime/mrp/asset_check.cpp)
using TfragRecordHook = void (*)(const TfragRecord& r);
extern TfragRecordHook g_tfrag_record_hook;
// (testing, mode 2) a comparison: `program` the kicks the generated port made; counted, the first differences printed
void tfrag_check(const TfragRecord& r, const std::vector<std::vector<uint32_t>>& program);
// (testing) the comparisons' counts on stderr (at exit)
void tfrag_check_report();

}  // namespace rac2::mrp

#endif
