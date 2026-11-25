// The GS on the GPU in two halves: the core (gs_core.cpp) holds the GS's semantics -- which frames of the local memory
// the GPU holds, the memory kept in step with them, each primitive's state, the batches -- and a device, one per
// graphics API (vk/vk_gs_device.cpp, metal/metal_gs_device.mm), owns the GPU's objects and records the few operations the core asks of it.
//
// Everything here runs on the drawing's thread. The core decides what to draw and when; a device decides nothing:
// it only turns each call into its API's commands, in the order the calls come.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace rac2::render {

constexpr int kGsSlots = 3;  // command buffers in flight (the core's slots: a device keeps its own objects per slot)

// gs.vert's vertex (32 bytes)
struct GsVertex {
    float x, y;
    std::uint32_t z;
    std::uint32_t rgba;
    float s, t, q;
    float fog;
};
static_assert(sizeof(GsVertex) == 32);

// (tie.vert) a tie's vertex, in the vertex buffer as its own stream (8 bytes; 12 checked): its instance's record (its first
// quadword in the slot's buffer), the template's vertex | the vertex whose colour it takes << 16, (RAC2_MRP_TIE_VERIFY only) its
// place in the check buffer (from 1; 0 none)
struct GsTieRef {
    std::uint32_t inst, ids, chk;
};

// gs.vert / gs.frag's push constants (gs_main.glsl's Push, without the CLUT)
struct GsPush {
    float target[4];
    std::int32_t tsize[4];
    std::int32_t region[4];
    std::int32_t toff[4];
    std::uint32_t flags, fogcol, blend, texa;
    std::uint32_t t8, filter, mip, xyoff;  // (gs_main.glsl's; xyoff: tie.vert's, XYOFFSET x | y << 16)
};
static_assert(sizeof(GsPush) == 96);
constexpr std::uint32_t kGsPalOffset = sizeof(GsPush), kGsPalBytes = 1024;  // the CLUT of a T8 texture inside a frame: after GsPush

// A pipeline's key: bit 0 blend on, 1-2 the operation (GsBlendOp), 3-7 the source factor, 8-12 the destination factor
// (GsBlendFactor), 13-16 the colour write mask (R G B A); then the shaders
constexpr std::uint32_t kGsPipeFetch = 1u << 17;  // gs_fetch.frag (the texture is the target's pixel)
constexpr std::uint32_t kGsPipeDst = 1u << 18;    // gs_dst.frag (any texture, and the target's pixel)
constexpr std::uint32_t kGsPipeTie = 1u << 19;    // tie.vert (the vertices GsTieRef)
// (the MRP's frame, docs/mrp-frame.md; caps().mrp) the 3D with its own depth
constexpr std::uint32_t kGsPipeMrp = 1u << 20;     // with kGsPipeTie mrp_tie.vert, else mrp_gs.vert: the depth from 1 / w
constexpr std::uint32_t kGsPipeMrpZ = 1u << 21;    // mrp_gsz.vert: the depth from the GS's Z (through the frame's fit)
constexpr std::uint32_t kGsPipeEarlyZ = 1u << 22;  // gs_early.frag: the depth tested before the shader (no pixel discarded)
constexpr std::uint32_t kGsPipeInst = 1u << 24;    // (with kGsPipeTie and kGsPipeMrp; caps().instanced) mrp_tie_inst.vert: draw_instanced's
                                                   // two bindings, the vertices' refs (one word each) and the instances' records (one word each)
constexpr std::uint32_t kGsPipeSimple = 1u << 23;  // gs_simple.frag (with kGsPipeEarlyZ gs_simple_early.frag): the MRP's 3D, a texture of its own

// (the numbers Vulkan's: a device maps them to its own)
enum GsBlendOp : std::uint32_t { kGsAdd = 0, kGsSubtract = 1, kGsReverseSubtract = 2 };
enum GsBlendFactor : std::uint32_t {
    kGsZero = 0,
    kGsOne = 1,
    kGsDstAlpha = 8,
    kGsOneMinusDstAlpha = 9,
    kGsConstantAlpha = 12,
    kGsOneMinusConstantAlpha = 13,
    kGsSrc1Alpha = 17,
    kGsOneMinusSrc1Alpha = 18,
};
enum GsCompare : std::uint32_t { kGsNever = 0, kGsGreater = 4, kGsGreaterOrEqual = 6, kGsAlways = 7 };

// (the MRP's ambient occlusion, docs/mrp-ao.md) ambient_occlusion's: the region (the target's and its depth's pixels from their
// top-left), the projection there (a point at tangents (x, y) of the view's axis is at (cx + x fx, cy + y fy)), MXAO's terms
struct GsAo {
    bool half = false;  // the occlusion at half the region's width and height (MXAO 1/2)
    std::uint32_t w = 0, h = 0;
    float cx = 0, cy = 0, fx = 1, fy = 1;
    float depth = 0.125f;  // the depth's scale: a point's depth is depth / its distance along the view's axis
    float radius = 2.5f, strength = 2.1f, bias = 0.3f, bounce = 0.0f;
    bool show = false;  // (testing, RAC2_AO_SHOW: the occlusion itself written over the target, grey)
};

struct GsRect {
    std::int32_t x = 0, y = 0;
    std::uint32_t w = 0, h = 0;
};

// An image the device holds: the core sees its size only
enum class GsImageKind {
    Target,   // a frame drawn into (RGBA8): a colour attachment, copied from and to, read by its own pixels (caps().fetch)
    Copy,     // a frame's copy, sampled (its textures), and the frame's way to and from other scales
    Depth,    // a Z buffer (32-bit float, Z / 2^32)
    Texture,  // a texture (RGBA8), sampled
    Present,  // a picture published to the window (RGBA8)
    MrpTarget,  // (the MRP's frame) a frame at its own scale: a colour attachment, copied from and to, sampled (sample()), not read
                // pixel by pixel
    MrpDepth,   // (the MRP's frame) its 3D's depth, read by the ambient occlusion too
};
struct GsImage {
    GsImageKind kind = GsImageKind::Texture;
    std::uint32_t w = 0, h = 0;

protected:
    GsImage() = default;
    ~GsImage() = default;
};

// Memory the CPU writes or reads directly (mapped while it lives)
enum class GsBufferKind { Vertex, Staging, Storage, Readback, Index };
struct GsBuffer {
    std::uint8_t* ptr = nullptr;
    std::uint64_t size = 0;

protected:
    GsBuffer() = default;
    ~GsBuffer() = default;
};

// What a draw needs besides its vertices; two draws with the same key (byte for byte) are one batch
struct GsDrawKey {
    std::uint32_t pipe;  // the pipeline's key
    std::uint32_t pad;   // bit 0: the pipeline reads the target (gs_fetch / gs_dst.frag); 1: gs_dst.frag (the target as its
                         // second input); >> 2: the CLUT pushed (its number in the slot), 0 none
    GsImage* tex;        // the texture (a target, when it is read pixel by pixel: gs_fetch.frag)
    GsPush push;
    GsRect sc;           // the scissor, in the target's pixels
    std::uint32_t cmp;   // the depth test (GsCompare)
    std::uint32_t dwrite;
    float bconst;        // the blend constant
    std::uint32_t pad2;
};

struct GsCaps {
    bool fetch = false;    // a pixel reads its target's pixel (gs_fetch.frag)
    bool dst_read = false;  // any texture, and the target's pixel (gs_dst.frag)
    bool palette = false;   // a CLUT pushed with the draw (kGsPalOffset)
    bool tie = false;       // tie.vert (init's tie)
    bool moby_light = false;  // tie.vert lights a moby chunk's vertices from their normals (mrp::MobyLight)
    bool mrp = false;         // (init_mrp) the MRP's frame: its pipelines, MrpTarget images, the operations below
    bool early_z = false;     // kGsPipeEarlyZ
    bool simple = false;      // kGsPipeSimple
    bool indexed = false;     // draw_indexed (the MRP's ties and shrubs: RAC2_MRP_TIE_INDEXED)
    bool instanced = false;   // draw_instanced, kGsPipeInst (the MRP's ties and shrubs: RAC2_MRP_TIE_INST)
    bool ao = false;          // ambient_occlusion
    bool cell_vertex = false;  // (the MRP's 2D) a glyph cell in the vertices' fog (gs_main.glsl's v_cell) and the crisp filter: GsPush::filter bits 30, 31
    bool present_view = false;  // an MrpTarget image published as the picture, its top rows (GpuPicture::v1): the window's renderer samples only those
};

// (the MRP's tfrags, a device's: their records worked out on the GPU before the slot's drawing, mrp_tfrag.comp) runtime/mrp/tfrag_mrp.h
}  // namespace rac2::render
namespace rac2::mrp {
struct TfragDraw;
}
namespace rac2::render {
class GsTfrag {
public:
    virtual ~GsTfrag() = default;
    virtual bool verify() const = 0;
    // the record's triangles in the slot's output (GsVertex): their first vertex (UINT32_MAX: no room); `fresh` the record new to
    // the slot. `xyoff` XYOFFSET (x | y << 32), `flat` PRIM's IIP clear
    virtual std::uint32_t add(int slot, const mrp::TfragDraw& d, std::uint64_t xyoff, bool flat, bool& fresh) = 0;
    // (verify) group `group` of the record drawn from `first`
    virtual void expect(int slot, const mrp::TfragDraw& d, std::uint32_t group, std::uint32_t first, std::uint64_t xyoff, bool flat) = 0;
    // (the MRP's fit of the GS's Z against Q: n, the sums of q, z, q q, q z) samples from the record, as its vertices would give them
    virtual void fit(const mrp::TfragDraw& d, double sums[5]) = 0;
    virtual const GsBuffer* out(int slot) = 0;  // the slot's output: a vertex buffer
    virtual void report(std::uint64_t vsync) = 0;  // (RAC2_MRP_STATS) its counts since the last report, printed
    std::uint64_t st_cpu_ = 0;  // (the groups the core drew from the CPU's triangles instead)
    std::uint64_t st_cpu_why_[4] = {};  // (why: a texture from a target, AFAIL outside the MRP's 3D, a pixel read, no room)
};

class GsDevice {
public:
    virtual ~GsDevice() = default;
    // tie: tie.vert wanted (tie_verify: its checking variant, the references 12 bytes, the check buffer written)
    virtual bool init(bool tie, bool tie_verify, std::string& error) = 0;
    virtual const GsCaps& caps() const = 0;
    virtual const char* tag() const = 0;  // the logs' prefix ("gs-vk")

    // ---- resources (null: failed) ----
    virtual GsBuffer* make_buffer(GsBufferKind kind, std::uint64_t size) = 0;
    virtual void destroy(GsBuffer* b) = 0;
    virtual GsImage* make_image(GsImageKind kind, std::uint32_t w, std::uint32_t h) = 0;
    virtual void destroy(GsImage* im) = 0;  // (the GPU done with it)
    // What GpuPicture::handle points at for a Present image (the renderer's own type: VkPicture, MtlPicture)
    virtual const void* picture(GsImage* present) = 0;
    // tie.vert's buffers for a slot: the templates' vertices, the slot's instances, the check buffer; use_tie: bound from
    // each slot's start on (false: tie.vert is not used)
    virtual bool set_tie_buffers(int slot, GsBuffer* templates, GsBuffer* instances, GsBuffer* check) = 0;
    virtual void use_tie(bool on) = 0;

    // ---- the slots: a slot's commands recorded between begin_slot and submit_slot ----
    virtual void wait_slot(int slot) = 0;  // its last submission done on the GPU
    virtual void begin_slot(int slot) = 0;
    virtual std::uint64_t submit_slot(int slot) = 0;  // (the microseconds waiting for the queue)
    virtual void wait_idle() = 0;

    // ---- commands, into the current slot ----
    virtual void clear_texture(GsImage* tex) = 0;  // black, then sampled
    virtual void clear_depth(GsImage* depth) = 0;  // 0, then a depth attachment
    // A frame's rows [y0, y1) from `src` at `off` (w x (y1 - y0) RGBA8 pixels, GS pixels): scaled up through `copy`
    // (its top-left, unscaled) when `scale` > 1
    virtual void upload_rows(GsImage* target, GsImage* copy, const GsBuffer* src, std::uint64_t off, std::uint32_t w, std::uint32_t y0,
                             std::uint32_t y1, float sx, float sy) = 0;
    // The target's rectangles (its pixels) into the copy, then the copy sampled
    virtual void copy_regions(GsImage* target, GsImage* copy, const std::vector<GsRect>& regions) = 0;
    // A frame's rows [y0, y1) (GS pixels, w wide) into `dst` from its start, scaled down through `copy` when `scale` > 1 (the
    // copy's content then not the frame's): read when the slot is done
    virtual void read_rows(GsImage* target, GsImage* copy, std::uint32_t w, std::uint32_t y0, std::uint32_t y1, float sx, float sy, GsBuffer* dst) = 0;
    // A texture's pixels (all of it, RGBA8) from `src` at `off`: before every draw of the slot
    virtual void upload_texture(GsImage* tex, const GsBuffer* src, std::uint64_t off) = 0;
    virtual void begin_rendering(GsImage* target, GsImage* depth) = 0;
    virtual void end_rendering() = 0;
    // `count` vertices from `first` (of the key's unit: GsVertex, or GsTieRef with kGsPipeTie) in `vb`; `pal`: the key's CLUT
    // (pad >> 2 not 0). False: not drawn (no pipeline)
    virtual bool draw(const GsDrawKey& k, const GsBuffer* vb, std::uint32_t first, std::uint32_t count, const std::uint32_t* pal) = 0;
    // (caps().indexed) `count` 32-bit indices from `first` in `ib` into the key's units in `vb` (from its start)
    virtual bool draw_indexed(const GsDrawKey&, const GsBuffer*, const GsBuffer*, std::uint32_t, std::uint32_t, const std::uint32_t*) { return false; }
    // (caps().instanced, a kGsPipeInst key) `count` 32-bit indices from `first` in `ib`, plus `vbase`, into the words of `refs` (the
    // vertices' refs), for `ninst` instances whose words are `inst`'s from `first_inst` -- instance after instance
    virtual bool draw_instanced(const GsDrawKey&, const GsBuffer* /*refs*/, const GsBuffer* /*ib*/, const GsBuffer* /*inst*/, std::uint32_t /*first*/,
                                std::uint32_t /*count*/, std::int32_t /*vbase*/, std::uint32_t /*first_inst*/, std::uint32_t /*ninst*/, const std::uint32_t*) {
        return false;
    }
    // The picture shown: cleared to black, then the target's rectangle (sx, sy, w, h) at its top-left (none when w or h is 0);
    // then sampled
    virtual void present_copy(GsImage* target, GsImage* shown, std::int32_t sx, std::int32_t sy, std::int32_t w, std::int32_t h) = 0;
    // The picture shown from `src` at `off` (all of it), then sampled
    virtual void present_upload(GsImage* shown, const GsBuffer* src, std::uint64_t off) = 0;
    // An image's pixels (all of it, RGBA8) into `dst` from its start: read when the slot is done (testing: RAC2_DUMP_PICTURE)
    virtual void read_image(GsImage*, GsBuffer*) {}

    // ---- the MRP's frame (docs/mrp-frame.md): caps().mrp after init_mrp; a device without it keeps these defaults ----
    // its pipelines' shaders, MrpTarget images (tie_verify: mrp_tie.vert's checking variant)
    virtual bool init_mrp(bool, std::string& error) {
        error = "this graphics API draws no MRP frame";
        return false;
    }
    virtual GsTfrag* tfrag() { return nullptr; }  // (the tfrags' records on the GPU; null: their triangles made by the core)
    // (0.1: solid 60) the pipelines earlier runs made, made now, before the first frame (RAC2_PIPE_WARM; a device without: nothing)
    virtual void warm_pipelines() {}
    virtual void clear_target(GsImage*) {}       // a target black, then drawn into
    // The rectangle `s` of `src` into `dst` at (dx, dy), as it is
    virtual void copy_image(GsImage*, GsRect, GsImage*, std::int32_t, std::int32_t) {}
    // The rectangle `s` of `src` scaled into `d` of `dst`, linear or nearest
    virtual void blit_image(GsImage*, GsRect, GsImage*, GsRect, bool) {}
    // An MrpTarget sampled by the draws that follow (until drawn into or copied again); whether it is now
    virtual void sample(GsImage*) {}
    virtual bool sampled(const GsImage*) const { return false; }
    // The picture shown: begun (cleared to black, or kept), copied into (copy_image, blit_image), ended (then sampled)
    // The ambient occlusion (docs/mrp-ao.md: MXAO) over a target's 3D from its depth (an MrpDepth): the target's pixels multiplied;
    // outside a rendering. False: not drawn
    virtual bool ambient_occlusion(GsImage*, GsImage*, const GsAo&) { return false; }
    virtual void present_begin(GsImage*, bool) {}
    virtual void present_end(GsImage*) {}
    // (RAC2_GPU_PASSES: the GPU's time by rendering instance and kind) a segment of work begun (0: ended), inside a rendering
    // or not; the key the last began; the report at each vsync (the keys' names and pixels)
    virtual bool passes_on() const { return false; }
    virtual void pass_mark(std::uint64_t, bool) {}
    virtual std::uint64_t pass_key() const { return 0; }
    virtual void pass_vsync(std::uint64_t, std::string (*)(std::uint64_t), std::uint64_t (*)(std::uint64_t)) {}
};

}  // namespace rac2::render
