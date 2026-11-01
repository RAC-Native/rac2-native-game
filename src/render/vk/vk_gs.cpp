// The GS on the GPU (Vulkan): the replica's primitives drawn into images that stand for the frames of the GS's local
// memory, with the semantics of runtime/gs/gs_raster.cpp (the reference) where the GPU can follow them.
//   - A frame (FRAME's FBP / FBW) is a render target: an RGBA8 image FBW x 64 pixels wide, kRtRows high, times the
//     scale; its rows in use (the drawn ones) give the local memory it covers. A ZBUF base is a D32 image (Z / 2^32).
//   - A texture inside a render target (render to texture, the frame read back by a sprite) is read from a copy of the
//     target's image; any other texture is the replica's decode (Gs::texture_at_kick), uploaded once per decode.
//   - The local memory is kept in step: an upload into a target's memory is drawn into its image before the next use, a
//     read of a target's memory (the GS -> EE transfer, a texture of another format) first downloads the image.
//   - The blend equation: the shader computes the source half (A / B / D's Cs terms, C known: As or FIX), the fixed
//     function the destination half (C from SRC1's alpha, the blend constant or the destination alpha).
// Left out: DATE and C = Ad on non-CT32 frames (C = Ad approximated there), COLCLAMP off, FBMSK bits other than whole bytes, the 16-bit
// formats' precision. Without local read: DATE, C = Ad.
//   - AFAIL's two halves: each drawn for the whole batch, the batch broken where its primitives cover a pixel twice (see cover);
//     a primitive whose alpha (the vertices', the texture's) passes or fails the test throughout is one half only.
#include "render/gs_renderer.h"
#include "render/vk/vk_context.h"
#include "render/vk/vk_gpu_timer.h"
#include "render/vk/vk_tfrag.h"

#include <runtime/gs/gs_raster.h>
#include <runtime/mrp/chain_2d.h>
#include <runtime/mrp/moby_native.h>
#include <runtime/mrp/texture_assets.h>
#include <runtime/mrp/tfrag_mrp.h>
#include <runtime/mrp/world_assets.h>
#include <runtime/mrp/tie_mrp.h>
#include <runtime/vu/vu1.h>

#include <algorithm>
#include <atomic>
#include <bit>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <set>
#include <unordered_map>
#include <vector>

namespace rac2::render {

GsStats g_gs_stats;
std::atomic<int> g_tex_detail{0};
namespace {

const std::uint32_t kGsVert[] = {
#include "gs.vert.spv.inc"
};
const std::uint32_t kGsFrag[] = {
#include "gs.frag.spv.inc"
};
const std::uint32_t kGsEarlyFrag[] = {
#include "gs_early.frag.spv.inc"
};
const std::uint32_t kGsFetchFrag[] = {
#include "gs_fetch.frag.spv.inc"
};
const std::uint32_t kGsDstFrag[] = {
#include "gs_dst.frag.spv.inc"
};
const std::uint32_t kTieVert[] = {
#include "tie.vert.spv.inc"
};
const std::uint32_t kTieCheckVert[] = {
#include "tie_check.vert.spv.inc"
};

constexpr std::uint32_t kPipeFetch = 1u << 17;   // (a pipeline's key: gs_fetch.frag)
constexpr std::uint32_t kPipeDst = 1u << 18;     // (a pipeline's key: gs_dst.frag)
constexpr std::uint32_t kPipeTie = 1u << 19;     // (a pipeline's key: tie.vert, the vertices TieRef)
constexpr std::uint32_t kPipeMrp = 1u << 20;     // (with kPipeTie: mrp_tie.vert, the MRP frame's -- docs/mrp-frame.md)
constexpr std::uint32_t kPipeMrpZ = 1u << 21;    // (mrp_gsz.vert: the MRP frame's depth from the GS's Z, the EE's 3D)
constexpr std::uint32_t kPipeEarlyZ = 1u << 22;  // (gs_early.frag: early_fragment_tests where no pixel discards)
constexpr float kMrpDepth = 0.125f;              // (the MRP frame's depth: 1 / w times this)
constexpr std::uint64_t kTfragProgram = 0xf42c16b8b9f7e9f8ull;  // (the tfrag program's code: src/game/ports.cpp)
constexpr std::uint64_t kMobyProgram = 0x7cd6461a1108d0efull, kMobyClipProgram = 0x3da36d8b839afe72ull;  // (the moby program's codes)
const std::uint32_t kMrpTieVert[] = {
#include "mrp_tie.vert.spv.inc"
};
const std::uint32_t kMrpTieCheckVert[] = {
#include "mrp_tie_check.vert.spv.inc"
};
const std::uint32_t kMrpGsVert[] = {
#include "mrp_gs.vert.spv.inc"
};
const std::uint32_t kMrpGszVert[] = {
#include "mrp_gsz.vert.spv.inc"
};

constexpr int kSlots = 3;               // command buffers in flight
constexpr int kPresent = 3;             // the published pictures' ring
constexpr std::uint32_t kRtRows = 1024;  // a render target's rows (GS pixels)
constexpr VkDeviceSize kChunk = 4u << 20;
constexpr VkFormat kColorFormat = VK_FORMAT_R8G8B8A8_UNORM;
constexpr VkFormat kDepthFormat = VK_FORMAT_D32_SFLOAT;
enum : std::uint32_t { CT32 = 0, CT24 = 1, CT16 = 2, CT16S = 0xa, Z32 = 0x30, Z24 = 0x31, Z16 = 0x32, Z16S = 0x3a };

std::uint32_t bits(std::uint64_t v, int lo, int n) { return static_cast<std::uint32_t>((v >> lo) & ((1ull << n) - 1)); }
bool is32(std::uint32_t psm) { return psm == CT32 || psm == CT24 || psm == Z32 || psm == Z24; }
bool is16(std::uint32_t psm) { return psm == CT16 || psm == CT16S || psm == Z16 || psm == Z16S; }

template <class T>
T vk_struct(VkStructureType type) {
    T t{};
    t.sType = type;
    return t;
}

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
struct TieRef {
    std::uint32_t inst, ids, chk;
};

// gs.vert / gs.frag's push constants
struct Push {
    float target[4];
    std::int32_t tsize[4];
    std::int32_t region[4];
    std::int32_t toff[4];
    std::uint32_t flags, fogcol, blend, texa;
    std::uint32_t t8, filter, mip, xyoff;  // (gs_main.glsl's; xyoff: tie.vert's, XYOFFSET x | y << 16)
};
static_assert(sizeof(Push) == 96);
constexpr std::uint32_t kPalOffset = sizeof(Push), kPalBytes = 1024;  // the CLUT of a T8 texture inside a frame: pushed after Push

struct Image {
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory mem = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkDescriptorSet set = VK_NULL_HANDLE;  // (sampled images; a target's colour with local read: its input attachment)
    VkDescriptorSet fbset = VK_NULL_HANDLE;  // (a target's colour with local read: its input attachment as set 1, gs_dst.frag's)
    std::uint32_t w = 0, h = 0;
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT;
};

struct Buffer {
    VkBuffer buf = VK_NULL_HANDLE;
    VkDeviceMemory mem = VK_NULL_HANDLE;
    std::uint8_t* ptr = nullptr;
    VkDeviceSize size = 0;
};

// A frame of the local memory held by the GPU
struct Rt {
    std::uint32_t fbp = 0;  // block
    std::uint32_t fbw = 0;  // x 64 pixels
    std::uint32_t psm = 0;
    std::uint32_t rows = 0;  // in use (a whole number of pages)
    Image color, copy;
    float sx = 0, sy = 0;  // (an MRP target: its own scale, image pixels to a GS pixel; 0 the replica's, scale_)
    bool copy_valid = false;  // `copy` holds what `color` does, but in the `dirty` rectangles
    std::vector<std::array<int, 4>> dirty;  // drawn since the copy: x0, y0, x1, y1 (GS pixels, exclusive ends)
    void add_dirty(int x0, int y0, int x1, int y1) {
        if (!copy_valid) return;
        for (auto& d : dirty) {
            if (x0 >= d[0] && y0 >= d[1] && x1 <= d[2] && y1 <= d[3]) return;  // inside one already
            // (a neighbour of the same height / width: one rectangle -- the strips of a full-screen pass)
            if (y0 == d[1] && y1 == d[3] && x0 <= d[2] && x1 >= d[0]) { d[0] = std::min(d[0], x0); d[2] = std::max(d[2], x1); return; }
            if (x0 == d[0] && x1 == d[2] && y0 <= d[3] && y1 >= d[1]) { d[1] = std::min(d[1], y0); d[3] = std::max(d[3], y1); return; }
        }
        if (dirty.size() >= 32) {  // too many: their bounding box
            std::array<int, 4> b = {x0, y0, x1, y1};
            for (auto& d : dirty) b = {std::min(b[0], d[0]), std::min(b[1], d[1]), std::max(b[2], d[2]), std::max(b[3], d[3])};
            dirty.assign(1, b);
            return;
        }
        dirty.push_back({x0, y0, x1, y1});
    }
    bool dirty_in(int x0, int y0, int x1, int y1) const {
        for (const auto& d : dirty)
            if (x0 < d[2] && x1 > d[0] && y0 < d[3] && y1 > d[1]) return true;
        return false;
    }
    bool gpu_dirty = false;   // drawn since the local memory last got its pixels
    std::uint32_t gd_lo = 0, gd_hi = 0;  // the rows drawn since then (gpu_dirty: gd_hi > gd_lo)
    std::uint32_t pend_lo = 0, pend_hi = 0;  // rows whose pixels the local memory holds newer (an upload)
    std::uint32_t page_rows() const { return is16(psm) ? 64 : 32; }
    std::uint32_t lo() const { return fbp * 256; }
    std::uint32_t hi() const { return fbp * 256 + rows / page_rows() * std::max(1u, fbw) * 8192; }
};

struct DrawKey {
    VkPipeline pipe;
    VkDescriptorSet set;
    Push push;
    VkRect2D sc;
    VkCompareOp cmp;
    std::uint32_t dwrite;
    float bconst;
    std::uint32_t pad;  // bit 0: the pipeline reads the target (gs_fetch / gs_dst.frag); 1: gs_dst.frag (set 1: the target);
                        // >> 2: the CLUT pushed (pals_[n - 1]), 0 none
};

struct TexEntry {
    Image img;
    std::uint64_t last = 0;  // the serial of the last submission that used it
    bool dead = false;       // replaced by a newer decode: freed once the GPU is done with it
};

class VkGs final : public GsRenderer {
public:
    explicit VkGs(const VkContext& c) : c_(c), dev_(c.device) {}
    ~VkGs() override;
    bool init(std::string& error);

    void draw(gs::Gs& gs, const gs::Primitive& p) override;
    void upload(gs::Gs& gs, std::uint32_t bp, std::uint32_t bw, std::uint32_t psm, std::uint32_t x, std::uint32_t y, std::uint32_t w,
                std::uint32_t h) override;
    void store(gs::Gs& gs, std::uint32_t bp, std::uint32_t bw, std::uint32_t psm) override;
    void sync_all(gs::Gs& gs) override {
        for (auto& rt : rts_)
            if (rt->gpu_dirty) download(gs, *rt);
    }
    void vsync(gs::Gs& gs, const gs::Pcrtc& crtc) override;
    bool picture(GpuPicture& out) override;
    // (with the MRP's 2D at the window's resolution the GS's own targets take their scale from the window: mrp_rt_scale, not this)
    void set_scale(int n) override {
        if (!(mrp_ && mrp_2d_rac1_)) want_scale_.store(std::clamp(n, 1, 4));
    }
    void set_full_textures(bool on) override { mrp_full_tex_.store(on, std::memory_order_relaxed); }
    void set_output_size(int w, int h) override {
        if (w > 0 && h > 0) want_out_.store(static_cast<std::uint32_t>(std::min(w, 8192)) | static_cast<std::uint32_t>(std::min(h, 8192)) << 16);
    }
    void set_render_scale(float pc) override {
        want_pc_.store(static_cast<std::uint32_t>(std::lround(std::clamp(pc, 0.25f, 2.0f) * 100.0f)));
    }
    void set_memory_lock(std::mutex* m) override { mem_mu_ = m; }
    std::uint32_t memory_writes() const override { return mem_writes_.load(std::memory_order_acquire); }
    void upload_bytes(gs::Gs&, std::uint32_t lo, const std::uint8_t* p, std::uint32_t n) override {
        if (lo < mem_.size() && n != 0) std::memcpy(mem_.data() + lo, p, std::min<std::size_t>(n, mem_.size() - lo));
    }
    // (draw's paths for a texture from a target: the same layout, 32 or 16 bits; a T8 inside a 32-bit or CT16 frame)
    bool frame_texture(std::uint32_t tpsm, std::uint32_t fpsm) const override {
        if ((tpsm == CT32 || tpsm == CT24) && (fpsm == CT32 || fpsm == CT24)) return true;
        if (tpsm == CT16 || tpsm == CT16S) return tpsm == fpsm && !no_rt16_;
        return tpsm == 0x13 && pal_ok_ && (fpsm == CT32 || fpsm == CT24 || (fpsm == CT16 && !no_rt16_));
    }

private:
    struct Slot {
        VkCommandPool pool = VK_NULL_HANDLE;
        VkCommandBuffer cmd = VK_NULL_HANDLE, up = VK_NULL_HANDLE;
        VkFence fence = VK_NULL_HANDLE;
        bool submitted = false;
        std::uint64_t serial = 0;
        std::vector<Buffer> verts, stage;
        std::size_t vi = 0, si = 0;
        VkDeviceSize voff = 0, soff = 0;
        bool up_used = false;
        std::vector<Image> trash;
        // (the MRP's ties) the instances' records drawn from this slot (tie.vert's set 2), the last written; (testing) the
        // check buffer and the vertices expected there
        Buffer tie_inst, tie_chk;
        VkDescriptorSet tie_set = VK_NULL_HANDLE;
        VkDeviceSize tie_off = 0;
        std::uint64_t tie_serial = 0;
        std::uint32_t tie_index = 0;
        std::vector<gs::Vertex> tie_expect;
        // (the MRP's native mobys) the mobys' poses written into tie_inst (by the moby's serial), the normal table's
        std::unordered_map<std::uint64_t, std::uint32_t> moby_skins;
        const void* moby_normals = nullptr;
        std::uint32_t moby_normals_at = 0;
    };
    struct Present {
        Image img;
        VkPicture pic;
    };

    std::uint32_t memory_type(std::uint32_t type_bits, VkMemoryPropertyFlags want) const;
    bool make_buffer(Buffer& b, VkDeviceSize size, VkBufferUsageFlags usage);
    void destroy_buffer(Buffer& b);
    bool make_image(Image& im, std::uint32_t w, std::uint32_t h, VkFormat fmt, VkImageUsageFlags usage, bool sampled);
    void destroy_image(Image& im);
    void trash(Image& im);
    void to_layout(VkCommandBuffer cmd, Image& im, VkImageLayout to);

    void begin_slot();
    void submit_slot();
    void flush_wait();
    // `bytes` of staging memory in the current slot (its buffer and offset)
    std::uint8_t* stage(VkDeviceSize bytes, VkBuffer& buf, VkDeviceSize& off);

    Rt* rt_at(std::uint32_t addr);
    bool t8_inside(const Rt& rt, std::uint32_t tbp, std::uint32_t tbw, int tw, int th) const;
    bool tex_drawn(gs::Gs& gs, Rt& rt, std::uint32_t tbp, std::uint32_t tbw, std::uint32_t tpsm, int tw, int th);
    Rt* target(gs::Gs& gs, std::uint32_t fbp, std::uint32_t fbw, std::uint32_t psm, std::uint32_t rows);
    void drop_rt(gs::Gs& gs, std::size_t i);
    Image* depth_for(std::uint32_t zbp, std::uint32_t w, std::uint32_t h);
    void apply_pending(gs::Gs& gs, Rt& rt);
    void refresh_copy(gs::Gs& gs, Rt& rt, int x0, int y0, int x1, int y1);
    void download(gs::Gs& gs, Rt& rt, std::uint32_t y0 = 0, std::uint32_t y1 = 0xffffffffu);  // rows [y0, y1): whole pages
    Image* texture(const gs::TexImage& t);
    Image* mip_atlas(const gs::Primitive& p, std::uint32_t& w, std::uint32_t& h);
    // (the MRP's full textures, runtime/mrp/texture_assets.h) the exported texture whose mip `mip` the decode `t` is: its
    // levels in one image (mip_atlas's layout), level 0's size, the levels after the first; nullptr: none
    // (`cls`: the world drawn natively, the group's class's texture, world_assets.h -- in place of the one found by the decode's content)
    Image* mrp_full_texture(const gs::TexImage& t, std::uint32_t& w0, std::uint32_t& h0, std::uint32_t& more, int& mip,
                            const formats::Texture* cls = nullptr, std::uint64_t cls_id = 0);
    std::uint64_t st_cls_tex_[4] = {}, st_cls_kind_[2][3] = {};  // (st_cls_kind_: ties / shrubs: given, not of its sizes, different)  // (RAC2_MRP_STATS: world groups' textures: the class's, the class's not the decode's size, checked same, checked different)
    struct MrpTexHit {
        const formats::Texture* tex = nullptr;  // (nullptr: the decode is no exported texture)
        std::uint64_t id = 0;
        int mip = 0;
        int first = 0;  // (the first level drawn: 0, or the decode's own when the levels above it do not look like it)
    };
    std::unordered_map<std::uint64_t, MrpTexHit> mrp_tex_hits_;  // a decode's id -> its texture
    std::uint64_t st_mrp_full_ = 0, st_mrp_gs_tex_ = 0;
    bool mrp_assets_ = false;                // (the full textures' index: the assets there)
    std::atomic<bool> mrp_full_tex_{true};  // (Texture Detail; RAC2_MRP_MIP=faithful: the GS's textures and mip choice)
    struct ProgStat {
        std::uint64_t prims = 0, zte = 0, zwrite = 0, verts = 0;
        double ratio = 0;  // (the sum of Q over the Q its Z gives)
        std::uint64_t sprites = 0;
        double log_aspect = 0;  // (the sprites' width over height in the target's pixels, logs summed)
    };
    std::map<std::uint64_t, ProgStat> prog_stats_;  // (RAC2_MRP_PROGS)
    std::uint64_t st_tie_cpu_why_[2][4] = {};  // (RAC2_MRP_STATS: groups of type 9 made on the CPU, [0] the world's (ties, shrubs), [1] the moby chunks': a texture from a target or no room, AFAIL, reads, no record room)
    Image* new_texture(std::uint64_t key, std::uint32_t w, std::uint32_t h, const std::uint32_t* px);
    VkPipeline pipeline(std::uint32_t key);

    void set_target(Rt* rt, Image* depth);
    void ensure_rendering();
    void end_rendering();
    void flush_batch();
    bool cover(int type, const gs::Vertex* pv, std::size_t nv, int cx0, int cy0, int cx1, int cy1, int zmode, bool mark);
    void draw_split(gs::Gs& gs, const gs::Primitive& p);
    // (testing, RAC2_RACE_CHECK) a target's rows / a texture's bytes (and CLUT) handed to gs::g_race_check
    static void race_rows(const Rt& rt, std::uint32_t y0, std::uint32_t y1, bool write, const char* what) {
        const std::uint32_t row_bytes = std::max(1u, rt.fbw) * 8192, pr = rt.page_rows();
        gs::g_race_check(rt.lo() + y0 / pr * row_bytes, rt.lo() + (y1 + pr - 1) / pr * row_bytes, write, what);
    }
    static void race_tex(std::uint64_t tex0, const char* what) {
        const std::uint32_t tbp = bits(tex0, 0, 14), tbw = bits(tex0, 14, 6), tpsm = bits(tex0, 20, 6);
        const std::uint32_t tw = 1u << std::min(10u, bits(tex0, 26, 4)), th = 1u << std::min(10u, bits(tex0, 30, 4));
        const std::uint32_t bpp8 = tpsm <= 0x01 || tpsm == 0x1b || tpsm == 0x24 || tpsm == 0x2c ? 8 : tpsm == 0x13 ? 2 : tpsm == 0x14 ? 1 : 4;
        const std::uint32_t lo = tbp * 256;
        gs::g_race_check(lo, lo + std::max(tbw * 64, tw) * th * bpp8 / 2 + 8192, false, what);
        if (tpsm == 0x13 || tpsm == 0x14 || tpsm == 0x1b || tpsm == 0x24 || tpsm == 0x2c)
            gs::g_race_check(bits(tex0, 37, 14) * 256, bits(tex0, 37, 14) * 256 + 1024, false, "redecode clut");
    }
    // (the MRP's ties) a primitive of type 9 drawn from its triangles made here; the template's vertices in tie_tpl_ (its first
    // quadword, UINT32_MAX: no room); the instance's record in the slot's buffer (UINT32_MAX: no room)
    void draw_tie_cpu(gs::Gs& gs, const gs::Primitive& p);
    void draw_inner(gs::Gs& gs, const gs::Primitive& p);
    // (the MRP's tfrags, vk_tfrag.h) a primitive of type 10 drawn from its triangles made here (the CPU's reference)
    void draw_tfrag_cpu(gs::Gs& gs, const gs::Primitive& p);
    VkTfrag tfrag_;
    bool tfrag_gpu_ = false;
    std::uint32_t tie_base(const mrp::TieTemplate& t);
    std::uint32_t tie_record(const mrp::TieDraw& d, std::uint32_t base);
    void tie_check(Slot& s);
    VkDescriptorSetLayout tie_layout_ = VK_NULL_HANDLE;
    VkShaderModule tie_vert_ = VK_NULL_HANDLE;
    // (the MRP's frame, docs/mrp-frame.md; RAC2_RENDERER=mrp) per frame buffer the display shows, its target: the frame's
    // primitives (the 3D with its own depth, 1 / w, D32F; the 2D over it), the picture at the vsync that shows it
    struct MrpTarget {
        std::unique_ptr<Rt> rt;
        Image depth;
        Image snap;  // (a full-resolution copy of rt->color taken when the game reads the frame back with store())
        std::uint32_t snap_lo = 0;
        std::vector<std::uint8_t> snap_bytes;
        bool shown = true;  // (shown since its last clear: the next draw clears it)
        bool drawn = false;
        // (the game's copy of this buffer onto another MRP target stretches it down by 1 / ky -- the 3D drawn on 416 rows and
        // copied onto the display's 448 --: drawn ky times taller, so that the copy is pixel for pixel)
        float ky = 1.0f;
    };
    // (the MRP's 2D: an in-place pass -- a frame read and written back by sprites in strips -- reads the frame as it was when
    // the pass began, not as its strips have left it: the last such pass's state and target, 0 / null after any other draw)
    std::uint64_t mrp_pass_key_ = 0;
    const Rt* mrp_pass_rt_ = nullptr;
    bool mrp_pass_kept_ = false;  // (the last draw was such a strip)
    const bool mrp_ = [] {
        const char* r = std::getenv("RAC2_RENDERER");
        return r != nullptr && std::string(r) == "mrp";
    }();
    std::unordered_map<std::uint32_t, MrpTarget> mrp_targets_;
    VkShaderModule mrp_tie_vert_ = VK_NULL_HANDLE, mrp_gs_vert_ = VK_NULL_HANDLE, mrp_gsz_vert_ = VK_NULL_HANDLE;
    std::uint64_t st_mrp_draws_ = 0, st_mrp_3d_ = 0, st_mrp_eez_ = 0;
    std::set<std::uint32_t> mrp_shown_fbps_;  // (the frame buffers the display showed: their primitives are the MRP's)
    std::set<std::uint32_t> mrp_3d_fbps_;     // (and those the 3D draws into: the game's own back buffers)
    // (the MRP's frame) a texture read from a target the MRP draws instead: its MRP target (the game's copies of its 3D)
    Rt* mrp_source(Rt* src) {
        if (!mrp_ || src == nullptr) return src;
        auto it = mrp_targets_.find(src->fbp);
        return it != mrp_targets_.end() && it->second.rt != nullptr && it->second.drawn ? it->second.rt.get() : src;
    }
    float mrp_num_ = 1.0f;                     // (the last moby record's Q numerator: the clipped mobys' depth)
    // (the EE's 3D: its GS Z to the MRP's depth -- Z = a + b q over a frame's VU primitives, q = 1 / w; the last frame's fit)
    double mrp_fit_[5] = {};  // n, the sums of q, z, q q, q z
    double mrp_za_ = -480.0, mrp_zb_ = 16777216.0;
    bool mrp_zfit_ = true;
    Rt* mrp_target(const Rt& like);
    bool mrp_init();
    // (the MRP's frame at the window's resolution) set_output_size's box (w | h << 16; 0 none: the replica's scale); the
    // targets' scale now (0 none yet), and since which vsync the box or the display's size asked for another
    std::atomic<std::uint32_t> want_out_{0};
    std::atomic<std::uint32_t> want_pc_{100};  // (set_render_scale, percent)
    float mrp_sx_ = 0, mrp_sy_ = 0;  // (the window's: the 2D's)
    float mrp_pc_ = 1.0f;            // (the 3D's share: its targets at mrp_sx_ times it)
    // RAC2_MRP_2D=native (the default with the MRP): a target the 3D is drawn into at the 3D's scale, the others -- the shown buffer:
    // the 3D's copy and the 2D -- at the window's; replica (or 0): every target at the 3D's (the 2D at the Render Resolution)
    const bool mrp_2d_native_ = [] {
        const char* e = std::getenv("RAC2_MRP_2D");
        return e == nullptr || (std::string(e) != "replica" && std::string(e) != "0");
    }();
    // (the MRP's 2D drawn as rac1-native's mrp_2d: the GS's own targets at the window's scale, the glyphs in their cells -- with the
    // MRP's reader, mrp/chain_2d.h; RAC2_MRP_CHAIN=replica as before)
    const bool mrp_2d_rac1_ = mrp_2d_native_ && mrp::chain_2d_mode() != 0;
    std::uint64_t mrp_out_ = 0, mrp_out_new_ = 0;  // (the box | the display's size << 32 that the scale follows; the last one seen)
    std::uint64_t mrp_out_since_ = 0;
    // (the MRP's last picture, its frame buffer and size: shown again while that buffer is, undrawn since)
    Present* mrp_last_ = nullptr;
    std::uint32_t mrp_last_fbp_ = 0, mrp_last_w_ = 0, mrp_last_h_ = 0;
    std::uint64_t st_mrp_again_ = 0, st_mrp_replica_ = 0;
    // (the MRP's full textures and its mip from the screen: Texture Detail, unless RAC2_MRP_MIP=faithful)
    bool mrp_full() const {
        static const bool faithful = std::getenv("RAC2_MRP_MIP") != nullptr && std::strcmp(std::getenv("RAC2_MRP_MIP"), "faithful") == 0;
        return !faithful && mrp_full_tex_.load(std::memory_order_relaxed);
    }
    float rt_sx(const Rt& r) const { return r.sx > 0 ? r.sx : static_cast<float>(scale_); }
    float rt_sy(const Rt& r) const { return r.sy > 0 ? r.sy : static_cast<float>(scale_); }
    bool tie_gpu_ = false;
    const bool tie_verify_ = std::getenv("RAC2_MRP_TIE_VERIFY") != nullptr;  // (testing: the shader's vertices against the CPU's)
    Buffer tie_tpl_;
    VkDeviceSize tie_tpl_off_ = 0;
    std::unordered_map<const void*, std::uint32_t> tie_bases_;
    struct TieGroupRef {
        std::uint32_t first = 0, n = 0;  // (first in vref, n triangles)
    };
    struct TiePlanRef {
        std::vector<TieGroupRef> groups;
        std::vector<std::uint32_t> vref[2];  // (0 gouraud, 1 flat: vertex | colour vertex << 16)
    };
    std::unordered_map<const void*, TiePlanRef> tie_refs_;
    const TiePlanRef& tie_plan_ref(const mrp::TieTemplate& t);
    std::uint64_t st_tie_gpu_ = 0, st_tie_cpu_ = 0, st_tie_checked_ = 0, st_tie_bad_ = 0;
    std::uint64_t st_moby_native_ = 0;  // (the MRP's native mobys: chunks drawn so)
    std::uint64_t st_moby_cpu_checked_ = 0, st_moby_cpu_bad_ = 0;  // (RAC2_MRP_TIE_VERIFY: their vertices made on the CPU, checked)
    gs::Primitive one_;  // (draw_split: one triangle of a run)
    // (the last check's row spans, when it found no pixel covered: the mark that follows it in draw takes them)
    struct CovSpan {
        int y, xs, xe;
        double zr, zx;
    };
    std::vector<CovSpan> cov_spans_;
    bool cov_spans_ok_ = false;
    int cov_spans_y0_ = 0, cov_spans_y1_ = -1;
    std::uint32_t alpha_range(const gs::TexImage& t);
    void record(const DrawKey& k, VkBuffer buf, std::uint32_t first, std::uint32_t count);
    GsVertex* add(const DrawKey& k1, const DrawKey* k2, std::uint32_t n) { return static_cast<GsVertex*>(add_units(k1, k2, n, sizeof(GsVertex))); }
    // n vertices of `unit` bytes each (a GsVertex, or a tie's reference: tie_unit())
    void* add_units(const DrawKey& k1, const DrawKey* k2, std::uint32_t n, std::uint32_t unit);
    std::uint32_t tie_unit() const { return tie_verify_ ? 12u : 8u; }
    void present_rgba(const std::uint32_t* px, int w, int h);
    Present* present_target(std::uint32_t w, std::uint32_t h);
    void publish(Present* p, std::uint32_t w, std::uint32_t h);

    VkContext c_;
    VkDevice dev_;
    int scale_ = 1;
    // (the drawing on its own thread) the local memory's lock (rc_gpu.cpp), held around what reads or writes it here
    std::mutex* mem_mu_ = nullptr;
    std::atomic<std::uint32_t> mem_writes_{0};
    struct MemLock {
        std::mutex* m;
        explicit MemLock(std::mutex* mu) : m(mu) { if (m != nullptr) m->lock(); }
        ~MemLock() { if (m != nullptr) m->unlock(); }
        MemLock(const MemLock&) = delete;
        MemLock& operator=(const MemLock&) = delete;
    };
    std::atomic<int> want_scale_{0};  // (set_scale's, for the next vsync: 0 none)
    void rescale(gs::Gs& gs, int n);
    VkPhysicalDeviceMemoryProperties memprops_{};

    VkDescriptorSetLayout set_layout_ = VK_NULL_HANDLE, fb_layout_ = VK_NULL_HANDLE;
    VkPipelineLayout layout_ = VK_NULL_HANDLE;
    VkDescriptorPool pool_ = VK_NULL_HANDLE;
    VkSampler sampler_ = VK_NULL_HANDLE;
    VkShaderModule vert_ = VK_NULL_HANDLE, frag_ = VK_NULL_HANDLE, early_frag_ = VK_NULL_HANDLE, fetch_frag_ = VK_NULL_HANDLE, dst_frag_ = VK_NULL_HANDLE;
    VkImageLayout att_layout_ = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;  // a target's colour while drawn
    VkPipelineCache cache_ = VK_NULL_HANDLE;
    std::unordered_map<std::uint32_t, VkPipeline> pipes_;
    // (the last pipelines and texture looked up: the next primitive's mostly; pipelines live as long as this, a texture
    // until reclaim_textures frees it)
    std::uint32_t pipe_key_[2] = {~0u, ~0u};
    VkPipeline pipe_val_[2] = {VK_NULL_HANDLE, VK_NULL_HANDLE};
    unsigned pipe_next_ = 0;
    std::uint64_t tex_last_id_ = 0;
    TexEntry* tex_last_ = nullptr;
    Image dummy_;

    std::array<Slot, kSlots> slots_{};
    int slot_i_ = 0;
    VkCommandBuffer cmd_ = VK_NULL_HANDLE;
    std::uint64_t serial_ = 0, completed_ = 0;

    std::vector<std::unique_ptr<Rt>> rts_;
    // the drawing's own copy of the local memory, where its targets are: their bytes when made or grown, each upload's
    // (upload_bytes, in the GS's order), each download's -- the marked rows reloaded from it (apply_pending), not from the
    // replica's memory, which a later transfer may already have rewritten
    std::vector<std::uint8_t> mem_ = std::vector<std::uint8_t>(4u << 20);
    void mem_from_local(gs::Gs& gs, std::uint32_t lo, std::uint32_t hi) {
        hi = std::min<std::uint32_t>(hi, static_cast<std::uint32_t>(mem_.size()));
        if (lo < hi) std::memcpy(mem_.data() + lo, gs.vram() + lo, hi - lo);
    }
    std::map<std::uint32_t, Image> depths_;
    std::unordered_map<std::uint64_t, TexEntry> texs_;
    std::vector<std::uint64_t> dead_;                               // texs_ entries replaced, not yet freed
    // (mip_atlas) the atlases made from a decode, by its id: dead with it once a newer decode replaces it
    std::unordered_map<std::uint64_t, std::vector<std::uint64_t>> atlas_of_;
    // (mip_atlas) an atlas by its levels' decodes -> its key in texs_, by its content: decodes made again with the same texels share it
    std::unordered_map<std::uint64_t, std::uint64_t> atlas_alias_;
    std::uint64_t st_atlas_made_ = 0, st_atlas_shared_ = 0;
    std::unordered_map<std::uint32_t, std::vector<Image>> tex_pool_;  // freed texture images by size, for reuse
    std::size_t tex_pooled_ = 0;
    void reclaim_textures(bool all_old);
    void free_texture(Image& im);
    Buffer readback_;

    Rt* cur_rt_ = nullptr;
    Image* cur_depth_ = nullptr;
    bool rendering_ = false;
    // the batch: primitives with the same state, drawn with one call (two: AFAIL's other half)
    bool batch_open_ = false;
    DrawKey bk1_{}, bk2_{};
    bool b_two_ = false;
    const bool two_exact_ = std::getenv("RAC2_TWO_EXACT") != nullptr;  // (testing: AFAIL's halves primitive by primitive)
    // the pixels the batch's primitives cover (AFAIL's halves: see cover), a bit each, kCovWords words a row; its rows marked
    static constexpr std::uint32_t kCovWords = 32;
    std::vector<std::uint64_t> cov_ = std::vector<std::uint64_t>(kCovWords * kRtRows);
    std::vector<double> cov_z_ = std::vector<double>(kCovWords * 64 * kRtRows);  // (a covered pixel's: the frontmost Z)
    int cov_y0_ = INT32_MAX, cov_y1_ = -1;
    std::uint64_t st_two_breaks_ = 0, st_two_one_ = 0;
    std::unordered_map<std::uint64_t, std::uint32_t> arange_;  // a decode's (TexImage id) alpha: lowest | highest << 8
    VkBuffer b_buf_ = VK_NULL_HANDLE;
    std::uint32_t b_first_ = 0, b_count_ = 0, b_unit_ = 0;
    // what the command buffer has bound
    VkPipeline bound_pipe_ = VK_NULL_HANDLE;
    VkDescriptorSet bound_set_ = VK_NULL_HANDLE, bound_fbset_ = VK_NULL_HANDLE;
    VkBuffer bound_vbuf_ = VK_NULL_HANDLE;
    Push bound_push_{};
    bool push_valid_ = false;
    std::vector<std::array<std::uint32_t, 256>> pals_;  // the CLUTs this command buffer pushes
    std::array<std::uint32_t, 256> t8_pal_{};                 // the last T8 CLUT read (draw), for its key:
    std::array<std::uint64_t, 3> t8_pal_key_ = {~0ull, 0, 0};  // the local memory's generation, CBP / CPSM, TEXA
    std::uint32_t bound_pal_ = 0;
    bool pal_ok_ = false;  // the push constants hold a CLUT
    VkRect2D bound_sc_{};
    int bound_cmp_ = -1, bound_dwrite_ = -1;
    float bound_bconst_ = -1.0f;

    std::vector<std::unique_ptr<Present>> present_;  // the ring (and older sizes' images, never freed: few)
    std::array<Present*, kPresent> ring_{};
    std::uint32_t ring_w_ = 0, ring_h_ = 0;
    int ring_next_ = 0;
    std::mutex pic_m_;
    GpuPicture latest_{};

    // stats (RAC2_GPU_STATS)
    bool stats_ = std::getenv("RAC2_GPU_STATS") != nullptr;
    bool no_rt16_ = std::getenv("RAC2_NO_RT16_TEX") != nullptr;  // (testing) 16-bit textures inside 16-bit frames downloaded
    std::uint64_t st_fence_us_ = 0, st_lock_us_ = 0;  // (stats) the game thread's waits on the GPU
    std::uint64_t st_frame_decodes_ = 0;  // the textures left to a frame (p.tex_frame) decoded at the draw all the same
    std::uint64_t st_break_[9] = {};
    std::uint64_t st_prims_ = 0, st_draws_ = 0, st_tex_up_ = 0, st_copies_ = 0, st_fetches_ = 0, st_t8_ = 0, st_downloads_ = 0, st_rows_up_ = 0;
    std::uint64_t vsyncs_ = 0;
    bool warned_ad_ = false, warned_date_ = false;
    GpuTimer timer_;  // (the profiler: each command buffer slot's GPU time)
    GpuPassTimer passes_;  // (RAC2_GPU_PASSES: the GPU's time by rendering instance and by kind)
    // (RAC2_GPU_PASSES) the kind of the primitive drawn (kPassKinds), set by the outermost draw()
    std::uint64_t pass_kind_ = 0;
    int pass_depth_ = 0;
    static std::uint64_t pass_rt_key(const Rt& rt) {  // (a target's block, format, MRP's or the replica's, size)
        return rt.fbp | static_cast<std::uint64_t>(rt.psm & 0x3f) << 14 | static_cast<std::uint64_t>(rt.sx != 0) << 20 |
               static_cast<std::uint64_t>(rt.color.w) << 24 | static_cast<std::uint64_t>(rt.color.h & 0x3fff) << 44;
    }
    std::uint64_t pass_target_key() const { return 1ull << 63 | pass_rt_key(*cur_rt_); }
    // (outside an instance: a segment of work on `rt`, kPassOutside's `kind`; 0 ends it)
    void pass_outside(std::uint64_t kind, const Rt* rt) {
        if (passes_.on()) passes_.mark(cmd_, slot_i_, kind == 0 ? 0 : 1ull << 62 | kind << 58 | (rt != nullptr ? pass_rt_key(*rt) : 0), false);
    }
};

VkGs::~VkGs() {
    if (dev_ == VK_NULL_HANDLE) return;
    {
        std::lock_guard<std::mutex> lock(*c_.queue_mutex);
        vkQueueWaitIdle(c_.queue);
    }
    timer_.destroy();
    passes_.destroy();
    tfrag_.destroy();
    for (Slot& s : slots_) {
        destroy_buffer(s.tie_inst);
        destroy_buffer(s.tie_chk);
        for (Buffer& b : s.verts) destroy_buffer(b);
        for (Buffer& b : s.stage) destroy_buffer(b);
        for (Image& im : s.trash) destroy_image(im);
        if (s.fence) vkDestroyFence(dev_, s.fence, nullptr);
        if (s.pool) vkDestroyCommandPool(dev_, s.pool, nullptr);
    }
    for (auto& rt : rts_) {
        destroy_image(rt->color);
        destroy_image(rt->copy);
    }
    for (auto& [k, im] : depths_) destroy_image(im);
    for (auto& [k, t] : mrp_targets_) {
        if (t.rt != nullptr) {
            destroy_image(t.rt->color);
            destroy_image(t.rt->copy);
        }
        destroy_image(t.depth);
        destroy_image(t.snap);
    }
    for (VkShaderModule m : {mrp_tie_vert_, mrp_gs_vert_, mrp_gsz_vert_})
        if (m) vkDestroyShaderModule(dev_, m, nullptr);
    for (auto& [k, t] : texs_) destroy_image(t.img);
    for (auto& [k, v] : tex_pool_)
        for (Image& im : v) destroy_image(im);
    for (auto& p : present_) destroy_image(p->img);
    destroy_image(dummy_);
    destroy_buffer(readback_);
    destroy_buffer(tie_tpl_);
    if (tie_vert_) vkDestroyShaderModule(dev_, tie_vert_, nullptr);
    if (tie_layout_) vkDestroyDescriptorSetLayout(dev_, tie_layout_, nullptr);
    for (auto& [k, p] : pipes_) vkDestroyPipeline(dev_, p, nullptr);
    if (cache_) vkDestroyPipelineCache(dev_, cache_, nullptr);
    if (vert_) vkDestroyShaderModule(dev_, vert_, nullptr);
    if (frag_) vkDestroyShaderModule(dev_, frag_, nullptr);
    if (early_frag_) vkDestroyShaderModule(dev_, early_frag_, nullptr);
    if (fetch_frag_) vkDestroyShaderModule(dev_, fetch_frag_, nullptr);
    if (dst_frag_) vkDestroyShaderModule(dev_, dst_frag_, nullptr);
    if (sampler_) vkDestroySampler(dev_, sampler_, nullptr);
    if (pool_) vkDestroyDescriptorPool(dev_, pool_, nullptr);
    if (layout_) vkDestroyPipelineLayout(dev_, layout_, nullptr);
    if (set_layout_) vkDestroyDescriptorSetLayout(dev_, set_layout_, nullptr);
    if (fb_layout_) vkDestroyDescriptorSetLayout(dev_, fb_layout_, nullptr);
}

std::uint32_t VkGs::memory_type(std::uint32_t type_bits, VkMemoryPropertyFlags want) const {
    for (std::uint32_t i = 0; i < memprops_.memoryTypeCount; ++i)
        if ((type_bits >> i & 1u) != 0 && (memprops_.memoryTypes[i].propertyFlags & want) == want) return i;
    return UINT32_MAX;
}

bool VkGs::make_buffer(Buffer& b, VkDeviceSize size, VkBufferUsageFlags usage) {
    auto bci = vk_struct<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO);
    bci.size = size;
    bci.usage = usage;
    if (vkCreateBuffer(dev_, &bci, nullptr, &b.buf) != VK_SUCCESS) return false;
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(dev_, b.buf, &req);
    auto mai = vk_struct<VkMemoryAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO);
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (mai.memoryTypeIndex == UINT32_MAX || vkAllocateMemory(dev_, &mai, nullptr, &b.mem) != VK_SUCCESS) return false;
    vkBindBufferMemory(dev_, b.buf, b.mem, 0);
    void* p = nullptr;
    vkMapMemory(dev_, b.mem, 0, VK_WHOLE_SIZE, 0, &p);
    b.ptr = static_cast<std::uint8_t*>(p);
    b.size = size;
    return true;
}

void VkGs::destroy_buffer(Buffer& b) {
    if (b.buf) vkDestroyBuffer(dev_, b.buf, nullptr);
    if (b.mem) vkFreeMemory(dev_, b.mem, nullptr);
    b = Buffer{};
}

bool VkGs::make_image(Image& im, std::uint32_t w, std::uint32_t h, VkFormat fmt, VkImageUsageFlags usage, bool sampled) {
    im = Image{};
    im.w = w;
    im.h = h;
    im.aspect = fmt == kDepthFormat ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
    auto ici = vk_struct<VkImageCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO);
    ici.imageType = VK_IMAGE_TYPE_2D;
    ici.format = fmt;
    ici.extent = {w, h, 1};
    ici.mipLevels = 1;
    ici.arrayLayers = 1;
    ici.samples = VK_SAMPLE_COUNT_1_BIT;
    ici.tiling = VK_IMAGE_TILING_OPTIMAL;
    ici.usage = usage;
    ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (vkCreateImage(dev_, &ici, nullptr, &im.image) != VK_SUCCESS) return false;
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(dev_, im.image, &req);
    auto mai = vk_struct<VkMemoryAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO);
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (mai.memoryTypeIndex == UINT32_MAX || vkAllocateMemory(dev_, &mai, nullptr, &im.mem) != VK_SUCCESS) return false;
    vkBindImageMemory(dev_, im.image, im.mem, 0);
    auto vci = vk_struct<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
    vci.image = im.image;
    vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vci.format = fmt;
    vci.subresourceRange = {im.aspect, 0, 1, 0, 1};
    if (vkCreateImageView(dev_, &vci, nullptr, &im.view) != VK_SUCCESS) return false;
    if (!sampled && (usage & VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT) != 0) {
        auto ai = vk_struct<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO);
        ai.descriptorPool = pool_;
        ai.descriptorSetCount = 1;
        ai.pSetLayouts = &set_layout_;
        if (vkAllocateDescriptorSets(dev_, &ai, &im.set) != VK_SUCCESS) return false;
        VkDescriptorImageInfo di{VK_NULL_HANDLE, im.view, att_layout_};
        auto wr = vk_struct<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
        wr.dstSet = im.set;
        wr.dstBinding = 1;
        wr.descriptorCount = 1;
        wr.descriptorType = VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT;
        wr.pImageInfo = &di;
        vkUpdateDescriptorSets(dev_, 1, &wr, 0, nullptr);
        ai.pSetLayouts = &fb_layout_;
        if (vkAllocateDescriptorSets(dev_, &ai, &im.fbset) != VK_SUCCESS) return false;
        wr.dstSet = im.fbset;
        wr.dstBinding = 0;
        vkUpdateDescriptorSets(dev_, 1, &wr, 0, nullptr);
    }
    if (sampled) {
        auto ai = vk_struct<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO);
        ai.descriptorPool = pool_;
        ai.descriptorSetCount = 1;
        ai.pSetLayouts = &set_layout_;
        if (vkAllocateDescriptorSets(dev_, &ai, &im.set) != VK_SUCCESS) return false;
        VkDescriptorImageInfo di{sampler_, im.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        auto wr = vk_struct<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
        wr.dstSet = im.set;
        wr.descriptorCount = 1;
        wr.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        wr.pImageInfo = &di;
        vkUpdateDescriptorSets(dev_, 1, &wr, 0, nullptr);
    }
    return true;
}

void VkGs::destroy_image(Image& im) {
    if (im.set) vkFreeDescriptorSets(dev_, pool_, 1, &im.set);
    if (im.fbset) vkFreeDescriptorSets(dev_, pool_, 1, &im.fbset);
    if (im.view) vkDestroyImageView(dev_, im.view, nullptr);
    if (im.image) vkDestroyImage(dev_, im.image, nullptr);
    if (im.mem) vkFreeMemory(dev_, im.mem, nullptr);
    im = Image{};
}

// A texture image the GPU is done with: kept for the next texture of its size (up to a limit), or destroyed.
void VkGs::free_texture(Image& im) {
    if (tex_pooled_ < 512 && im.set != VK_NULL_HANDLE) {
        tex_pool_[im.w << 16 | im.h].push_back(im);
        ++tex_pooled_;
        im = Image{};
    } else {
        destroy_image(im);
    }
}

// The replaced textures the GPU is done with freed; with `all_old`, also those unused for a while.
void VkGs::reclaim_textures(bool all_old) {
    std::size_t keep = 0;
    for (std::uint64_t id : dead_) {
        auto it = texs_.find(id);
        if (it == texs_.end() || !it->second.dead) continue;
        if (it->second.last <= completed_) {
            free_texture(it->second.img);
            tex_last_ = nullptr;
            texs_.erase(it);
        } else {
            dead_[keep++] = id;
        }
    }
    dead_.resize(keep);
    if (!all_old) return;
    for (auto it = texs_.begin(); it != texs_.end();) {
        if (!it->second.dead && it->second.last + 240 < serial_ && it->second.last <= completed_) {
            free_texture(it->second.img);
            tex_last_ = nullptr;
            it = texs_.erase(it);
        } else {
            ++it;
        }
    }
}

// (destroyed when the current slot's commands are done)
void VkGs::trash(Image& im) {
    slots_[slot_i_].trash.push_back(im);
    im = Image{};
}

void VkGs::to_layout(VkCommandBuffer cmd, Image& im, VkImageLayout to) {
    if (im.layout == to) return;
    auto b = vk_struct<VkImageMemoryBarrier>(VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER);
    b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    b.oldLayout = im.layout;
    b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = im.image;
    b.subresourceRange = {im.aspect, 0, 1, 0, 1};
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
    im.layout = to;
    passes_.layout();
}

bool VkGs::init(std::string& error) {
    if (const char* s = std::getenv("RAC2_SCALE")) scale_ = std::clamp(std::atoi(s), 1, 4);
    vkGetPhysicalDeviceMemoryProperties(c_.physical, &memprops_);
    timer_.init(c_.physical, dev_, c_.queue_family, kSlots, prof::kGpuGs);
    passes_.init(c_.physical, dev_, c_.queue_family, kSlots);

    if (c_.local_read) att_layout_ = VK_IMAGE_LAYOUT_RENDERING_LOCAL_READ_KHR;
    // binding 0: the texture (gs.frag); 1: the target's own pixels (gs_fetch.frag)
    VkDescriptorSetLayoutBinding binding[2] = {{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
                                               {1, VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}};
    auto dl = vk_struct<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
    dl.bindingCount = 2;
    dl.pBindings = binding;
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(c_.physical, &props);
    pal_ok_ = props.limits.maxPushConstantsSize >= kPalOffset + kPalBytes;
    VkPushConstantRange push{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, static_cast<std::uint32_t>(pal_ok_ ? kPalOffset + kPalBytes : sizeof(Push))};
    auto lci = vk_struct<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
    // set 0: binding 0 the texture (gs.frag), 1 the target's own pixels (gs_fetch.frag); set 1: the target's pixels (gs_dst.frag)
    VkDescriptorSetLayoutBinding fbb{0, VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    auto fdl = vk_struct<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
    fdl.bindingCount = 1;
    fdl.pBindings = &fbb;
    if (vkCreateDescriptorSetLayout(dev_, &dl, nullptr, &set_layout_) != VK_SUCCESS || vkCreateDescriptorSetLayout(dev_, &fdl, nullptr, &fb_layout_) != VK_SUCCESS) {
        error = "GS: creating the descriptor set layouts failed";
        return false;
    }
    // set 2: tie.vert's buffers (the templates' vertices, the slot's instances, the check buffer)
    VkDescriptorSetLayoutBinding tb[3] = {{0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr},
                                          {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr},
                                          {2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr}};
    auto tdl = vk_struct<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
    tdl.bindingCount = 3;
    tdl.pBindings = tb;
    if (vkCreateDescriptorSetLayout(dev_, &tdl, nullptr, &tie_layout_) != VK_SUCCESS) {
        error = "GS: creating the descriptor set layouts failed";
        return false;
    }
    const VkDescriptorSetLayout set_layouts[3] = {set_layout_, fb_layout_, tie_layout_};
    lci.setLayoutCount = 3;
    lci.pSetLayouts = set_layouts;
    lci.pushConstantRangeCount = 1;
    lci.pPushConstantRanges = &push;
    VkDescriptorPoolSize size[3] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 16384}, {VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, 512},
                                    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 3 * kSlots}};
    auto pci = vk_struct<VkDescriptorPoolCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO);
    pci.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    pci.maxSets = 16384 + 512 + kSlots;
    pci.poolSizeCount = 3;
    pci.pPoolSizes = size;
    auto sci = vk_struct<VkSamplerCreateInfo>(VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO);
    // (linear: texelFetch, the shader's own reads, ignores it; the MRP's bilinear reads through it, gs_main.glsl gpu_bilinear)
    sci.magFilter = sci.minFilter = VK_FILTER_LINEAR;
    sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    auto vs = vk_struct<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO);
    vs.codeSize = sizeof kGsVert;
    vs.pCode = kGsVert;
    auto fs = vk_struct<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO);
    fs.codeSize = sizeof kGsFrag;
    fs.pCode = kGsFrag;
    auto efs = vk_struct<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO);
    efs.codeSize = sizeof kGsEarlyFrag;
    efs.pCode = kGsEarlyFrag;
    auto cci = vk_struct<VkPipelineCacheCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO);
    if (vkCreatePipelineLayout(dev_, &lci, nullptr, &layout_) != VK_SUCCESS || vkCreateDescriptorPool(dev_, &pci, nullptr, &pool_) != VK_SUCCESS ||
        vkCreateSampler(dev_, &sci, nullptr, &sampler_) != VK_SUCCESS || vkCreateShaderModule(dev_, &vs, nullptr, &vert_) != VK_SUCCESS ||
        vkCreateShaderModule(dev_, &fs, nullptr, &frag_) != VK_SUCCESS || vkCreateShaderModule(dev_, &efs, nullptr, &early_frag_) != VK_SUCCESS ||
        vkCreatePipelineCache(dev_, &cci, nullptr, &cache_) != VK_SUCCESS) {
        error = "GS: creating the pipeline objects failed";
        return false;
    }
    if (c_.local_read) {
        auto ffs = vk_struct<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO);
        ffs.codeSize = sizeof kGsFetchFrag;
        ffs.pCode = kGsFetchFrag;
        if (vkCreateShaderModule(dev_, &ffs, nullptr, &fetch_frag_) != VK_SUCCESS) fetch_frag_ = VK_NULL_HANDLE;
        ffs.codeSize = sizeof kGsDstFrag;
        ffs.pCode = kGsDstFrag;
        if (fetch_frag_ != VK_NULL_HANDLE && vkCreateShaderModule(dev_, &ffs, nullptr, &dst_frag_) != VK_SUCCESS) dst_frag_ = VK_NULL_HANDLE;
    }
    for (Slot& s : slots_) {
        auto cp = vk_struct<VkCommandPoolCreateInfo>(VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO);
        cp.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
        cp.queueFamilyIndex = c_.queue_family;
        auto ai = vk_struct<VkCommandBufferAllocateInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO);
        ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ai.commandBufferCount = 2;
        auto fci = vk_struct<VkFenceCreateInfo>(VK_STRUCTURE_TYPE_FENCE_CREATE_INFO);
        VkCommandBuffer two[2];
        if (vkCreateCommandPool(dev_, &cp, nullptr, &s.pool) != VK_SUCCESS ||
            (ai.commandPool = s.pool, vkAllocateCommandBuffers(dev_, &ai, two)) != VK_SUCCESS ||
            vkCreateFence(dev_, &fci, nullptr, &s.fence) != VK_SUCCESS) {
            error = "GS: creating the command buffers failed";
            return false;
        }
        s.cmd = two[0];
        s.up = two[1];
    }
    // (the MRP's ties) tie.vert, its buffers and each slot's set; RAC2_MRP_TIE_GPU=0: their triangles made here
    {
        const char* e = std::getenv("RAC2_MRP_TIE_GPU");
        tie_gpu_ = e == nullptr || std::atoi(e) != 0;
        auto ts = vk_struct<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO);
        ts.codeSize = tie_verify_ ? sizeof kTieCheckVert : sizeof kTieVert;
        ts.pCode = tie_verify_ ? kTieCheckVert : kTieVert;
        if (tie_gpu_ && (vkCreateShaderModule(dev_, &ts, nullptr, &tie_vert_) != VK_SUCCESS ||
                         !make_buffer(tie_tpl_, 32ull << 20, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT)))
            tie_gpu_ = false;
        for (Slot& s : slots_) {
            if (!tie_gpu_) break;
            if (!make_buffer(s.tie_inst, 24ull << 20, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT) ||
                !make_buffer(s.tie_chk, tie_verify_ ? (64ull << 20) : 256, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT)) {
                tie_gpu_ = false;
                break;
            }
            auto dai = vk_struct<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO);
            dai.descriptorPool = pool_;
            dai.descriptorSetCount = 1;
            dai.pSetLayouts = &tie_layout_;
            if (vkAllocateDescriptorSets(dev_, &dai, &s.tie_set) != VK_SUCCESS) {
                tie_gpu_ = false;
                break;
            }
            VkDescriptorBufferInfo bi[3] = {{tie_tpl_.buf, 0, VK_WHOLE_SIZE}, {s.tie_inst.buf, 0, VK_WHOLE_SIZE}, {s.tie_chk.buf, 0, VK_WHOLE_SIZE}};
            VkWriteDescriptorSet w[3];
            for (std::uint32_t i = 0; i < 3; ++i) {
                w[i] = vk_struct<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
                w[i].dstSet = s.tie_set;
                w[i].dstBinding = i;
                w[i].descriptorCount = 1;
                w[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
                w[i].pBufferInfo = &bi[i];
            }
            vkUpdateDescriptorSets(dev_, 3, w, 0, nullptr);
        }
        std::fprintf(stderr, "[gs-vk] the ties' vertices: %s%s\n", tie_gpu_ ? "the GPU's (tie.vert)" : "made on the CPU", tie_gpu_ && tie_verify_ ? ", checked" : "");
    }
    if (mrp_ && !mrp_init()) {
        error = "GS: the MRP frame's pipeline";
        return false;
    }
    // (the MRP's tfrags: their records worked out by a compute shader, vk_tfrag.h; RAC2_MRP_TFRAG_GPU=0 their packets on the CPU)
    if (mrp_ && mrp::tfrag_mode() == 1 && (std::getenv("RAC2_MRP_TFRAG_GPU") == nullptr || std::atoi(std::getenv("RAC2_MRP_TFRAG_GPU")) != 0)) {
        tfrag_gpu_ = tfrag_.init(c_.physical, dev_, kSlots);
        mrp::g_tfrag_gpu = tfrag_gpu_;
        std::fprintf(stderr, "[gs-vk] the tfrags' vertices: %s%s\n", tfrag_gpu_ ? "the GPU's (mrp_tfrag.comp)" : "made on the CPU (the compute pipeline failed)",
                     tfrag_gpu_ && tfrag_.verify() ? ", checked" : "");
    }
    if (!make_buffer(readback_, 2048ull * kRtRows * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT)) {
        error = "GS: the readback buffer";
        return false;
    }
    if (!make_image(dummy_, 1, 1, kColorFormat, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, true)) {
        error = "GS: the dummy texture";
        return false;
    }
    begin_slot();
    to_layout(cmd_, dummy_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkClearColorValue black{};
    VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdClearColorImage(cmd_, dummy_.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &range);
    to_layout(cmd_, dummy_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    std::fprintf(stderr, "[gs-vk] the GS on the GPU, scale %d\n", scale_);
    return true;
}

// ---- command buffers ----

void VkGs::begin_slot() {
    Slot& s = slots_[slot_i_];
    if (s.submitted) {
        const auto t0 = std::chrono::steady_clock::now();
        {
            RAC2_PROF_ZONE(kDrawFenceWait);
            vkWaitForFences(dev_, 1, &s.fence, VK_TRUE, UINT64_MAX);
        }
        st_fence_us_ += static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count());
        vkResetFences(dev_, 1, &s.fence);
        s.submitted = false;
        completed_ = std::max(completed_, s.serial);
        timer_.collect(slot_i_);
        passes_.collect(slot_i_);
    }
    for (Image& im : s.trash) destroy_image(im);
    s.trash.clear();
    if (tie_verify_) tie_check(s);
    if (tfrag_gpu_) tfrag_.begin(slot_i_);
    s.tie_off = 0;
    s.tie_serial = 0;
    s.moby_skins.clear();
    s.moby_normals = nullptr;
    vkResetCommandPool(dev_, s.pool, 0);
    auto bi = vk_struct<VkCommandBufferBeginInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO);
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(s.cmd, &bi);
    vkBeginCommandBuffer(s.up, &bi);
    timer_.begin(s.cmd, slot_i_);
    passes_.begin(s.cmd, slot_i_);
    s.up_used = false;
    s.vi = s.si = 0;
    s.voff = s.soff = 0;
    s.serial = ++serial_;
    cmd_ = s.cmd;
    pals_.clear();
    bound_pal_ = 0;
    bound_pipe_ = VK_NULL_HANDLE;
    bound_set_ = bound_fbset_ = VK_NULL_HANDLE;
    bound_vbuf_ = VK_NULL_HANDLE;
    push_valid_ = false;
    bound_sc_ = VkRect2D{};
    bound_cmp_ = bound_dwrite_ = -1;
    bound_bconst_ = -1.0f;
    if (tie_gpu_) vkCmdBindDescriptorSets(cmd_, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 2, 1, &s.tie_set, 0, nullptr);
}

void VkGs::submit_slot() {
    flush_batch();
    end_rendering();
    Slot& s = slots_[slot_i_];
    passes_.mark(s.cmd, slot_i_, 0, false);
    timer_.end(s.cmd, slot_i_);
    if (tfrag_gpu_ && tfrag_.record(slot_i_, s.up)) s.up_used = true;  // (the tfrags' vertices, before the drawing)
    vkEndCommandBuffer(s.up);
    vkEndCommandBuffer(s.cmd);
    VkCommandBuffer cbs[2] = {s.up, s.cmd};
    auto si = vk_struct<VkSubmitInfo>(VK_STRUCTURE_TYPE_SUBMIT_INFO);
    si.commandBufferCount = s.up_used ? 2 : 1;
    si.pCommandBuffers = s.up_used ? cbs : &s.cmd;
    {
        const auto t0 = std::chrono::steady_clock::now();
        std::unique_lock<std::mutex> lock(*c_.queue_mutex, std::defer_lock);
        {
            RAC2_PROF_ZONE(kDrawQueueWait);  // (the window's present holds it: on Wayland a present can wait for the display)
            lock.lock();
        }
        const auto t1 = std::chrono::steady_clock::now();
        st_lock_us_ += static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count());
        if (VkResult r = vkQueueSubmit(c_.queue, 1, &si, s.fence); r != VK_SUCCESS)
            std::fprintf(stderr, "[gs-vk] vkQueueSubmit failed (%d)\n", static_cast<int>(r));
    }
    s.submitted = true;
}

// Everything recorded so far done on the GPU; the same slot begun again.
void VkGs::flush_wait() {
    submit_slot();
    begin_slot();
}

std::uint8_t* VkGs::stage(VkDeviceSize bytes, VkBuffer& buf, VkDeviceSize& off) {
    Slot& s = slots_[slot_i_];
    bytes = (bytes + 15) & ~VkDeviceSize{15};
    while (s.si < s.stage.size() && s.soff + bytes > s.stage[s.si].size) {
        ++s.si;
        s.soff = 0;
    }
    if (s.si == s.stage.size()) {
        Buffer b;
        if (!make_buffer(b, std::max(kChunk * 4, bytes), VK_BUFFER_USAGE_TRANSFER_SRC_BIT)) return nullptr;
        s.stage.push_back(b);
        s.soff = 0;
    }
    buf = s.stage[s.si].buf;
    off = s.soff;
    s.soff += bytes;
    return s.stage[s.si].ptr + off;
}

// ---- render targets ----

// A T8 texture's pages all inside the target's rows (rows past it are other memory)
bool VkGs::t8_inside(const Rt& rt, std::uint32_t tbp, std::uint32_t tbw, int tw, int th) const {
    const std::uint32_t rel = tbp - rt.fbp, ppr8 = std::max(1u, tbw / 2), fbw = std::max(1u, rt.fbw), page_h = rt.page_rows();
    const std::uint32_t pages = ((static_cast<std::uint32_t>(th) + 63) / 64 - 1) * ppr8 + (static_cast<std::uint32_t>(tw) + 127) / 128;
    const std::uint32_t last = (rel * 256 + pages * 8192 - 1) / 8192;
    return (last / fbw + 1) * page_h <= rt.rows;
}

// A texture inside a target holds the GPU's drawing in some of its rows (the uploads marked there read first): else the
// local memory has it all, and the replica's decode is the texture (no copy of the target, no memory read here)
bool VkGs::tex_drawn(gs::Gs& gs, Rt& rt, std::uint32_t tbp, std::uint32_t tbw, std::uint32_t tpsm, int tw, int th) {
    const bool t32 = tpsm == CT32 || tpsm == CT24 || tpsm == 0x1b || tpsm == 0x24 || tpsm == 0x2c || tpsm == 0x30 || tpsm == 0x31;
    const bool t16 = tpsm == CT16 || tpsm == CT16S || tpsm == Z16 || tpsm == Z16S;
    const std::uint32_t pw = t32 || t16 ? 64 : 128, ph = t32 ? 32 : t16 ? 64 : tpsm == 0x14 ? 128 : 64;
    const std::uint32_t ppr = std::max(1u, tbw * 64 / pw);
    const std::uint32_t lo = tbp * 256 - rt.lo();
    const std::uint32_t hi = lo + ((static_cast<std::uint32_t>(th) + ph - 1) / ph - 1) * ppr * 8192 +
                             std::max(ppr, (static_cast<std::uint32_t>(tw) + pw - 1) / pw) * 8192;
    const std::uint32_t row_bytes = std::max(1u, rt.fbw) * 8192, pr = rt.page_rows();
    const std::uint32_t y0 = lo / row_bytes * pr, y1 = (hi + row_bytes - 1) / row_bytes * pr;
    if (rt.pend_hi > rt.pend_lo && y0 < rt.pend_hi && y1 > rt.pend_lo) {
        flush_batch();
        end_rendering();
        apply_pending(gs, rt);
    }
    return rt.gpu_dirty && y0 < rt.gd_hi && y1 > rt.gd_lo;
}

Rt* VkGs::rt_at(std::uint32_t addr) {
    for (auto& rt : rts_)
        if (rt->rows != 0 && addr >= rt->lo() && addr < rt->hi()) return rt.get();
    return nullptr;
}

void VkGs::drop_rt(gs::Gs& gs, std::size_t i) {
    Rt& rt = *rts_[i];
    if (rt.gpu_dirty) download(gs, rt);
    if (cur_rt_ == &rt) {
        flush_batch();
        end_rendering();
        cur_rt_ = nullptr;
    }
    trash(rt.color);
    trash(rt.copy);
    rts_.erase(rts_.begin() + static_cast<long>(i));
}

Rt* VkGs::target(gs::Gs& gs, std::uint32_t fbp, std::uint32_t fbw, std::uint32_t psm, std::uint32_t rows) {
    Rt* rt = nullptr;
    for (std::size_t i = 0; i < rts_.size(); ++i) {
        Rt& r = *rts_[i];
        if (r.fbp != fbp) continue;
        if (r.fbw == fbw && is16(r.psm) == is16(psm)) {
            rt = &r;
        } else {  // the same memory as another frame: its pixels to the local memory, the new target takes them from there
            drop_rt(gs, i);
        }
        break;
    }
    const std::uint32_t pr = is16(psm) ? 64 : 32;
    rows = std::min(kRtRows, (rows + pr - 1) / pr * pr);
    if (rt == nullptr) {
        auto n = std::make_unique<Rt>();
        n->fbp = fbp;
        n->fbw = fbw;
        n->psm = psm;
        const std::uint32_t w = fbw * 64 * static_cast<std::uint32_t>(scale_), h = kRtRows * static_cast<std::uint32_t>(scale_);
        if (!make_image(n->color, w, h, kColorFormat,
                        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                            (fetch_frag_ != VK_NULL_HANDLE ? VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT : 0u),
                        false) ||
            !make_image(n->copy, w, h, kColorFormat,
                        VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, true)) {
            std::fprintf(stderr, "[gs-vk] a render target could not be made\n");
            destroy_image(n->color);
            destroy_image(n->copy);
            return nullptr;
        }
        std::fprintf(stderr, "[gs-vk] render target: block %x, %u pixels wide, psm %x\n", fbp, fbw * 64, psm);
        rts_.push_back(std::move(n));
        rt = rts_.back().get();
    }
    if (is32(psm) && is32(rt->psm)) rt->psm = psm;  // (CT24 / CT32: the same image)
    if (rows > rt->rows) {
        // the new rows: as the local memory holds them; another target in their memory goes there first
        const std::uint32_t old = rt->rows;
        const std::uint32_t lo = rt->fbp * 256 + old / pr * std::max(1u, fbw) * 8192, hi = rt->fbp * 256 + rows / pr * std::max(1u, fbw) * 8192;
        for (std::size_t i = 0; i < rts_.size();) {
            Rt& o = *rts_[i];
            if (&o != rt && o.rows != 0 && o.lo() < hi && o.hi() > lo) {
                drop_rt(gs, i);
                continue;
            }
            ++i;
        }
        if (cur_rt_ == rt) {
            flush_batch();
            end_rendering();
        }
        rt->rows = rows;
        rt->pend_lo = rt->pend_hi > rt->pend_lo ? std::min(rt->pend_lo, old) : old;
        rt->pend_hi = rows;
        mem_from_local(gs, lo, hi);
    }
    return rt;
}

// (the MRP's frame) its vertex shaders: mrp_tie.vert, mrp_gs.vert (the depth from 1 / w)
bool VkGs::mrp_init() {
    auto sm = vk_struct<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO);
    sm.codeSize = tie_verify_ ? sizeof kMrpTieCheckVert : sizeof kMrpTieVert;  // (RAC2_MRP_TIE_VERIFY: the vertices written for the check)
    sm.pCode = tie_verify_ ? kMrpTieCheckVert : kMrpTieVert;
    if (vkCreateShaderModule(dev_, &sm, nullptr, &mrp_tie_vert_) != VK_SUCCESS) return false;
    sm.codeSize = sizeof kMrpGsVert;
    sm.pCode = kMrpGsVert;
    if (vkCreateShaderModule(dev_, &sm, nullptr, &mrp_gs_vert_) != VK_SUCCESS) return false;
    sm.codeSize = sizeof kMrpGszVert;
    sm.pCode = kMrpGszVert;
    if (vkCreateShaderModule(dev_, &sm, nullptr, &mrp_gsz_vert_) != VK_SUCCESS) return false;
    std::fprintf(stderr, "[gs-vk] the MRP's frame (RAC2_RENDERER=mrp): the shown frame buffers' primitives drawn into its targets, the 3D with its depth\n");
    mrp_assets_ = mrp::texture_assets_start();
    if (mrp::world_native_on()) mrp::world_assets_start();  // (the world's packets by content: the native world's templates)
    return true;
}

// (the MRP's frame) the target for the frame buffer `like` is: made as large; cleared at its first draw after it was shown
Rt* VkGs::mrp_target(const Rt& like) {
    MrpTarget& t = mrp_targets_[like.fbp];
    // (its size: the frame buffer's at the MRP's scale -- the window's, or the replica's before the window gave one)
    const std::uint32_t gw = std::max(1u, like.fbw) * 64;
    // (the 3D's targets at the Render Resolution; the 2D's at the window's)
    const float pc = !mrp_2d_native_ || mrp_3d_fbps_.count(like.fbp) != 0 ? mrp_pc_ : 1.0f;
    const std::uint32_t w = mrp_sx_ > 0 ? static_cast<std::uint32_t>(std::ceil(static_cast<float>(gw) * mrp_sx_ * pc)) : like.color.w;
    const std::uint32_t h = mrp_sy_ > 0 ? static_cast<std::uint32_t>(std::ceil(static_cast<float>(kRtRows) * mrp_sy_ * pc * t.ky)) : like.color.h;
    if (t.rt == nullptr || t.rt->color.w != w || t.rt->color.h != h) {
        if (t.rt != nullptr) {
            if (cur_rt_ == t.rt.get()) {
                flush_batch();
                end_rendering();
                cur_rt_ = nullptr;
                cur_depth_ = nullptr;
            }
            trash(t.rt->color);
            trash(t.rt->copy);
            trash(t.depth);
            trash(t.snap);
            t.snap = {};
            t.snap_bytes.clear();
        }
        t.rt = std::make_unique<Rt>();
        t.rt->fbp = like.fbp;
        t.rt->fbw = like.fbw;
        t.rt->psm = like.psm;
        t.rt->rows = like.rows;
        t.rt->sx = static_cast<float>(w) / static_cast<float>(gw);
        t.rt->sy = static_cast<float>(h) / static_cast<float>(kRtRows);
        if (!make_image(t.rt->color, w, h, kColorFormat,
                        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, true) ||
            !make_image(t.rt->copy, std::max(w, gw), std::max(h, kRtRows), kColorFormat,
                        VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, true) ||
            !make_image(t.depth, w, h, kDepthFormat, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, false)) {
            std::fprintf(stderr, "[gs-vk] the MRP's target could not be made\n");
            mrp_targets_.erase(like.fbp);
            return nullptr;
        }
        t.shown = true;
    }
    t.rt->rows = std::max(t.rt->rows, like.rows);
    if (t.shown) {  // (its picture shown: the next frame's from clear)
        if (cur_rt_ == t.rt.get()) {
            flush_batch();
            end_rendering();
        }
        to_layout(cmd_, t.rt->color, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        to_layout(cmd_, t.depth, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkClearColorValue clear{};
        VkClearDepthStencilValue zero{0.0f, 0};
        VkImageSubresourceRange cr{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}, dr{VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
        vkCmdClearColorImage(cmd_, t.rt->color.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &clear, 1, &cr);
        vkCmdClearDepthStencilImage(cmd_, t.depth.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &zero, 1, &dr);
        t.shown = false;
        t.drawn = true;
    }
    return t.rt.get();
}

Image* VkGs::depth_for(std::uint32_t zbp, std::uint32_t w, std::uint32_t h) {
    Image& d = depths_[zbp];
    if (d.image != VK_NULL_HANDLE && d.w >= w && d.h >= h) return &d;
    if (d.image != VK_NULL_HANDLE) {
        if (cur_depth_ == &d) {
            flush_batch();
            end_rendering();
            cur_depth_ = nullptr;
        }
        trash(d);
    }
    if (!make_image(d, std::max(w, d.w), std::max(h, d.h), kDepthFormat,
                    VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, false)) {
        std::fprintf(stderr, "[gs-vk] a depth buffer could not be made\n");
        depths_.erase(zbp);
        return nullptr;
    }
    flush_batch();
    end_rendering();
    to_layout(cmd_, d, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkClearDepthStencilValue zero{0.0f, 0};
    VkImageSubresourceRange range{VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
    vkCmdClearDepthStencilImage(cmd_, d.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &zero, 1, &range);
    to_layout(cmd_, d, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);
    return &d;
}

// The rows the local memory holds newer drawn into the target's image (outside a rendering).
void VkGs::apply_pending(gs::Gs&, Rt& rt) {
    if (rt.pend_hi <= rt.pend_lo) return;
    const std::uint32_t y0 = rt.pend_lo, y1 = std::min(rt.pend_hi, rt.rows);
    rt.pend_lo = rt.pend_hi = 0;
    if (y1 <= y0) return;
    // (those rows the memory's from here on, on the GPU too: no longer drawn rows the memory lacks)
    if (rt.gpu_dirty && y0 < rt.gd_hi && y1 > rt.gd_lo) {
        if (y0 <= rt.gd_lo && y1 >= rt.gd_hi) rt.gpu_dirty = false;
        else if (y0 <= rt.gd_lo) rt.gd_lo = y1;
        else if (y1 >= rt.gd_hi) rt.gd_hi = y0;
    }
    const float sx = rt_sx(rt), sy = rt_sy(rt);
    if (mrp_) {
        if (auto mt = mrp_targets_.find(rt.fbp); mt != mrp_targets_.end() && mt->second.rt.get() == &rt &&
                                                 mt->second.snap.image != VK_NULL_HANDLE && mt->second.snap.w == rt.color.w &&
                                                 mt->second.snap.h == rt.color.h) {
            const std::uint32_t row_bytes = std::max(1u, rt.fbw) * 8192, pr = rt.page_rows();
            const std::uint32_t blo = rt.lo() + y0 / pr * row_bytes, bhi = rt.lo() + (y1 + pr - 1) / pr * row_bytes;
            if (bhi > blo && blo >= mt->second.snap_lo && bhi <= mt->second.snap_lo + mt->second.snap_bytes.size() &&
                bhi <= mem_.size() &&
                std::memcmp(mem_.data() + blo, mt->second.snap_bytes.data() + (blo - mt->second.snap_lo), bhi - blo) == 0) {
                const std::int32_t iy0 = std::clamp(static_cast<std::int32_t>(std::lround(static_cast<float>(y0) * sy)), 0,
                                                    static_cast<std::int32_t>(rt.color.h));
                const std::int32_t iy1 = std::clamp(static_cast<std::int32_t>(std::lround(static_cast<float>(y1) * sy)), iy0,
                                                    static_cast<std::int32_t>(rt.color.h));
                if (iy1 > iy0) {
                    to_layout(cmd_, mt->second.snap, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
                    to_layout(cmd_, rt.color, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
                    VkImageCopy cp{};
                    cp.srcSubresource = cp.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
                    cp.srcOffset = cp.dstOffset = {0, iy0, 0};
                    cp.extent = {rt.color.w, static_cast<std::uint32_t>(iy1 - iy0), 1};
                    vkCmdCopyImage(cmd_, mt->second.snap.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rt.color.image,
                                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &cp);
                }
                rt.copy_valid = false;
                return;
            }
        }
    }
    const std::uint32_t w = rt.fbw * 64, h = y1 - y0;
    VkBuffer buf;
    VkDeviceSize off;
    auto* px = reinterpret_cast<std::uint32_t*>(stage(static_cast<VkDeviceSize>(w) * h * 4, buf, off));
    if (px == nullptr) return;
    // (from the drawing's copy of the memory, mem_: the replica's may hold a later transfer's bytes already)
    std::vector<std::uint32_t> half(is16(rt.psm) ? w : 0);  // (16-bit pixels read here, not back from the staging memory)
    for (std::uint32_t y = 0; y < h; ++y) {
        // (a 24-bit frame: its alpha the memory's upper byte, which the GS never draws -- a T8 texture inside the frame reads it)
        std::uint32_t* row = px + static_cast<std::size_t>(y) * w;
        if (!is16(rt.psm)) {
            gs::Gs::read_row_in(mem_.data(), rt.psm == CT24 ? CT32 : rt.psm, rt.fbp, rt.fbw, y0 + y, 0, w, row);
            continue;
        }
        gs::Gs::read_row_in(mem_.data(), rt.psm, rt.fbp, rt.fbw, y0 + y, 0, w, half.data());
        for (std::uint32_t x = 0; x < w; ++x) {
            const std::uint32_t v = half[x];
            row[x] = ((v & 0x1f) << 3) | (((v >> 5) & 0x1f) << 11) | (((v >> 10) & 0x1f) << 19) | ((v & 0x8000) ? 0x80000000u : 0u);
        }
    }
    st_rows_up_ += h;
    to_layout(cmd_, rt.color, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkBufferImageCopy region{};
    region.bufferOffset = off;
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    if (sx == 1.0f && sy == 1.0f) {
        region.imageOffset = {0, static_cast<std::int32_t>(y0), 0};
        region.imageExtent = {w, h, 1};
        vkCmdCopyBufferToImage(cmd_, buf, rt.color.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    } else {
        // through the copy image (unscaled, at its top), blitted up
        to_layout(cmd_, rt.copy, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        region.imageExtent = {w, h, 1};
        vkCmdCopyBufferToImage(cmd_, buf, rt.copy.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
        to_layout(cmd_, rt.copy, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        VkImageBlit b{};
        b.srcSubresource = b.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        b.srcOffsets[1] = {static_cast<std::int32_t>(w), static_cast<std::int32_t>(h), 1};
        b.dstOffsets[0] = {0, std::clamp(static_cast<std::int32_t>(std::lround(static_cast<float>(y0) * sy)), 0, static_cast<std::int32_t>(rt.color.h)), 0};
        b.dstOffsets[1] = {std::clamp(static_cast<std::int32_t>(std::lround(static_cast<float>(w) * sx)), 0, static_cast<std::int32_t>(rt.color.w)),
                           std::clamp(static_cast<std::int32_t>(std::lround(static_cast<float>(y1) * sy)), 0, static_cast<std::int32_t>(rt.color.h)), 1};
        vkCmdBlitImage(cmd_, rt.copy.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rt.color.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &b,
                       VK_FILTER_NEAREST);
    }
    rt.copy_valid = false;
}

// The target's copy (the image its textures sample) brought up to date where the rectangle (x0, y0, x1, y1) a primitive samples
// needs it: only what was drawn since the last copy is copied.
void VkGs::refresh_copy(gs::Gs& gs, Rt& rt, int x0, int y0, int x1, int y1) {
    const bool pending = rt.pend_hi > rt.pend_lo;
    if (rt.copy_valid && !pending && !rt.dirty_in(x0, y0, x1, y1)) return;
    flush_batch();
    end_rendering();
    apply_pending(gs, rt);
    pass_outside(1, &rt);
    to_layout(cmd_, rt.color, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    to_layout(cmd_, rt.copy, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    std::vector<VkImageCopy> regions;
    const float fx = rt_sx(rt), fy = rt_sy(rt);
    const int W = static_cast<int>(rt.color.w), H = std::min(static_cast<int>(rt.color.h), static_cast<int>(std::ceil(static_cast<float>(rt.rows) * fy)));
    auto add = [&](int ax0, int ay0, int ax1, int ay1) {
        ax0 = std::max(0, static_cast<int>(std::floor(static_cast<float>(ax0) * fx)));
        ay0 = std::max(0, static_cast<int>(std::floor(static_cast<float>(ay0) * fy)));
        ax1 = std::min(W, static_cast<int>(std::ceil(static_cast<float>(ax1) * fx)));
        ay1 = std::min(H, static_cast<int>(std::ceil(static_cast<float>(ay1) * fy)));
        if (ax1 <= ax0 || ay1 <= ay0) return;
        VkImageCopy r{};
        r.srcSubresource = r.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        r.srcOffset = r.dstOffset = {ax0, ay0, 0};
        r.extent = {static_cast<std::uint32_t>(ax1 - ax0), static_cast<std::uint32_t>(ay1 - ay0), 1};
        regions.push_back(r);
    };
    if (!rt.copy_valid) add(0, 0, static_cast<int>(std::max(1u, rt.fbw) * 64), static_cast<int>(rt.rows));
    else
        for (const auto& d : rt.dirty) add(d[0], d[1], d[2], d[3]);
    if (!regions.empty())
        vkCmdCopyImage(cmd_, rt.color.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rt.copy.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                       static_cast<std::uint32_t>(regions.size()), regions.data());
    to_layout(cmd_, rt.copy, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    rt.copy_valid = true;
    rt.dirty.clear();
    ++st_copies_;
    pass_outside(0, nullptr);
}

// The target's pixels into the local memory (waits for the GPU).
void VkGs::download(gs::Gs& gs, Rt& rt, std::uint32_t y0, std::uint32_t y1) {
    flush_batch();
    end_rendering();
    apply_pending(gs, rt);
    const std::uint32_t prow = rt.page_rows();
    y0 = y0 / prow * prow;
    y1 = std::min(rt.rows, (std::min(y1, rt.rows) + prow - 1) / prow * prow);
    if (rt.gpu_dirty && (y1 <= rt.gd_lo || y0 >= rt.gd_hi)) return;  // (rows the GPU did not draw: the memory has them)
    const bool whole = y0 <= rt.gd_lo && y1 >= rt.gd_hi;
    const std::uint32_t w = rt.fbw * 64, h = y1 > y0 ? y1 - y0 : 0;
    if (w == 0 || h == 0) return;
    VkImage src = rt.color.image;
    const float sx = rt_sx(rt), sy = rt_sy(rt);
    if (sx != 1.0f || sy != 1.0f) {  // down to 1x through the copy image (whose content is then not the target's)
        to_layout(cmd_, rt.color, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        to_layout(cmd_, rt.copy, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkImageBlit b{};
        b.srcSubresource = b.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        b.srcOffsets[0] = {0, std::clamp(static_cast<std::int32_t>(std::lround(static_cast<float>(y0) * sy)), 0, static_cast<std::int32_t>(rt.color.h)), 0};
        b.srcOffsets[1] = {std::clamp(static_cast<std::int32_t>(std::lround(static_cast<float>(w) * sx)), 0, static_cast<std::int32_t>(rt.color.w)),
                           std::clamp(static_cast<std::int32_t>(std::lround(static_cast<float>(y1) * sy)), 0, static_cast<std::int32_t>(rt.color.h)), 1};
        b.dstOffsets[0] = {0, static_cast<std::int32_t>(y0), 0};
        b.dstOffsets[1] = {static_cast<std::int32_t>(w), static_cast<std::int32_t>(y1), 1};
        vkCmdBlitImage(cmd_, rt.color.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rt.copy.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &b,
                       VK_FILTER_NEAREST);
        to_layout(cmd_, rt.copy, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        rt.copy_valid = false;
        src = rt.copy.image;
    } else {
        to_layout(cmd_, rt.color, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    }
    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageOffset = {0, static_cast<std::int32_t>(y0), 0};
    region.imageExtent = {w, h, 1};
    vkCmdCopyImageToBuffer(cmd_, src, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback_.buf, 1, &region);
    flush_wait();
    const auto* px = reinterpret_cast<const std::uint32_t*>(readback_.ptr);
    MemLock lock(mem_mu_);
    mem_writes_.fetch_add(1, std::memory_order_acq_rel);
    if (gs::g_race_check != nullptr) race_rows(rt, y0, y1, true, "download");
    if (is32(rt.psm)) {
        std::vector<std::uint32_t> out(px, px + static_cast<std::size_t>(w) * h);
        if (rt.psm == CT24 || rt.psm == Z24) {  // (the upper byte the frame does not write: the memory's)
            std::vector<std::uint32_t> mem(w);
            for (std::uint32_t y = 0; y < h; ++y) {
                gs.read_row(CT32, rt.fbp, rt.fbw, y0 + y, 0, w, mem.data());
                std::uint32_t* row = out.data() + static_cast<std::size_t>(y) * w;
                for (std::uint32_t x = 0; x < w; ++x) row[x] = (row[x] & 0xffffffu) | (mem[x] & 0xff000000u);
            }
        }
        gs.write_ct32_rect(rt.fbp + y0 / 32 * std::max(1u, rt.fbw) * 32, rt.fbw, w, h, out.data());
    } else {
        for (std::uint32_t y = 0; y < h; ++y)
            for (std::uint32_t x = 0; x < w; ++x) {
                const std::uint32_t c = px[static_cast<std::size_t>(y) * w + x];
                const std::uint32_t v = ((c & 0xff) >> 3) | (((c >> 8) & 0xff) >> 3 << 5) | (((c >> 16) & 0xff) >> 3 << 10) |
                                        ((c & 0x80000000u) ? 0x8000u : 0u);
                gs.write_pixel(rt.psm, rt.fbp, rt.fbw, x, y0 + y, v);
            }
    }
    {
        const std::uint32_t row_bytes = std::max(1u, rt.fbw) * 8192, pr = rt.page_rows();
        mem_from_local(gs, rt.lo() + y0 / pr * row_bytes, rt.lo() + (y1 + pr - 1) / pr * row_bytes);
    }
    if (whole) rt.gpu_dirty = false;
    else if (y0 <= rt.gd_lo) rt.gd_lo = y1;  // (the drawn rows left: still one range)
    else if (y1 >= rt.gd_hi) rt.gd_hi = y0;
    ++st_downloads_;
}

Image* VkGs::texture(const gs::TexImage& t) {
    if (tex_last_ != nullptr && tex_last_id_ == t.id) {
        tex_last_->last = serial_;
        tex_last_->dead = false;
        return &tex_last_->img;
    }
    auto it = texs_.find(t.id);
    if (it != texs_.end()) {
        it->second.last = serial_;
        it->second.dead = false;  // (a decode replaced, then taken again by its content: kept; dead_ skips it)
        tex_last_id_ = t.id;
        tex_last_ = &it->second;
        return &it->second.img;
    }
    if (t.w <= 0 || t.h <= 0 || t.px.size() < static_cast<std::size_t>(t.w) * t.h) return nullptr;
    if (t.prev != 0) {  // the decode it replaces is dead
        auto p = texs_.find(t.prev);
        if (p != texs_.end() && !p->second.dead) {
            p->second.dead = true;
            dead_.push_back(t.prev);
        }
    }
    return new_texture(t.id, static_cast<std::uint32_t>(t.w), static_cast<std::uint32_t>(t.h), t.px.data());
}

// A texture image under `key` in texs_, `w` x `h` RGBA8 pixels uploaded
Image* VkGs::new_texture(std::uint64_t key, std::uint32_t w, std::uint32_t h, const std::uint32_t* px) {
    TexEntry e;
    const std::uint32_t size_key = w << 16 | h;
    auto pooled = tex_pool_.find(size_key);
    if (pooled != tex_pool_.end() && !pooled->second.empty()) {
        e.img = pooled->second.back();
        pooled->second.pop_back();
        --tex_pooled_;
    } else {
        bool ok = false;
        for (int attempt = 0; attempt < 2 && !ok; ++attempt) {
            if (attempt == 1) reclaim_textures(true);  // (out of descriptor sets or memory: free what the GPU is done with)
            ok = make_image(e.img, w, h, kColorFormat,
                            VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, true);
            if (!ok) destroy_image(e.img);
        }
        if (!ok) return nullptr;
    }
    const VkDeviceSize bytes = static_cast<VkDeviceSize>(w) * h * 4;
    VkBuffer buf;
    VkDeviceSize off;
    std::uint8_t* dst = stage(bytes, buf, off);
    if (dst == nullptr) {
        free_texture(e.img);
        return nullptr;
    }
    std::memcpy(dst, px, bytes);
    Slot& s = slots_[slot_i_];
    s.up_used = true;
    to_layout(s.up, e.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkBufferImageCopy region{};
    region.bufferOffset = off;
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {w, h, 1};
    vkCmdCopyBufferToImage(s.up, buf, e.img.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    to_layout(s.up, e.img, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    e.last = serial_;
    ++st_tex_up_;
    return &texs_.emplace(key, e).first->second.img;
}

// A mipmapped primitive's levels in one image: the first (mip_lo's) at the left, the next ones to its right, stacked
// (gs_main.glsl's texel_mip). Keyed by the levels' decodes; replaced ones age out (reclaim_textures).
Image* VkGs::mip_atlas(const gs::Primitive& p, std::uint32_t& w, std::uint32_t& h) {
    const gs::TexImage& t0 = *p.tex;
    std::uint64_t key = t0.id;
    for (int i = 0; i < p.mip_n; ++i) {
        if (!p.mip_tex[i]) return nullptr;
        key = key * 0x9e3779b97f4a7c15ull + p.mip_tex[i]->id;
    }
    key |= 1ull << 63;
    const std::uint32_t bw = static_cast<std::uint32_t>(t0.w), bh = static_cast<std::uint32_t>(t0.h);
    std::uint32_t right = 0, col = 0;
    for (int i = 1; i <= p.mip_n; ++i) {
        right = std::max(right, std::max(bw >> i, 1u));
        col += std::max(bh >> i, 1u);
    }
    w = bw + right;
    h = std::max(bh, col);
    static const bool by_id = [] {  // (testing, RAC2_MRP_ATLAS_BY_ID=1: an atlas by its decodes only, as before)
        const char* e = std::getenv("RAC2_MRP_ATLAS_BY_ID");
        return e != nullptr && std::atoi(e) != 0;
    }();
    if (by_id) {
        auto it = texs_.find(key);
        if (it != texs_.end()) {
            it->second.last = serial_;
            return &it->second.img;
        }
    } else if (auto al = atlas_alias_.find(key); al != atlas_alias_.end()) {
        auto it = texs_.find(al->second);
        if (it != texs_.end()) {
            it->second.last = serial_;
            it->second.dead = false;
            return &it->second.img;
        }
        atlas_alias_.erase(al);
    }
    // (its levels' texels: an atlas of the same content made from other decodes is this one)
    std::uint64_t ck = 0xcbf29ce484222325ull ^ (static_cast<std::uint64_t>(w) << 32 | h);
    auto mix = [&ck](const gs::TexImage& t) {
        for (std::uint32_t v : t.px) ck = (ck ^ v) * 0x100000001b3ull;
        ck = (ck ^ static_cast<std::uint64_t>(t.w) << 20 ^ static_cast<std::uint64_t>(t.h)) * 0x9e3779b97f4a7c15ull;
    };
    if (!by_id) {
        mix(t0);
        for (int i = 0; i < p.mip_n; ++i) mix(*p.mip_tex[i]);
    }
    ck = (ck >> 2) | 1ull << 62 | 1ull << 63;
    if (by_id) ck = key;
    if (atlas_alias_.size() > 65536) atlas_alias_.clear();
    if (!by_id) atlas_alias_[key] = ck;
    if (auto it = texs_.find(ck); !by_id && it != texs_.end()) {
        ++st_atlas_shared_;
        it->second.last = serial_;
        it->second.dead = false;
        return &it->second.img;
    }
    ++st_atlas_made_;
    key = ck;
    // (a level's decode that replaces another: the atlases made from that one are dead -- their images back to the pool once the GPU is
    // done with them, not after 240 vsyncs unused; then this one's noted)
    auto replaced = [&](const gs::TexImage& t) {
        if (t.prev == 0) return;
        auto a = atlas_of_.find(t.prev);
        if (a == atlas_of_.end()) return;
        for (std::uint64_t k : a->second) {
            auto d = texs_.find(k);
            if (d != texs_.end() && !d->second.dead) {
                d->second.dead = true;
                dead_.push_back(k);
            }
        }
        atlas_of_.erase(a);
    };
    if (!by_id) {
        replaced(t0);
        for (int i = 0; i < p.mip_n; ++i) replaced(*p.mip_tex[i]);
    }
    if (atlas_of_.size() > 65536) atlas_of_.clear();  // (stale notes: their atlases age out as before)
    atlas_of_[t0.id].push_back(key);
    for (int i = 0; i < p.mip_n; ++i) atlas_of_[p.mip_tex[i]->id].push_back(key);
    std::vector<std::uint32_t> px(static_cast<std::size_t>(w) * h, 0);
    auto put = [&](const gs::TexImage& t, std::uint32_t x0, std::uint32_t y0, std::uint32_t lw, std::uint32_t lh) {
        if (t.px.size() < static_cast<std::size_t>(t.w) * t.h) return;
        for (std::uint32_t y = 0; y < lh && y < static_cast<std::uint32_t>(t.h); ++y)
            std::memcpy(&px[static_cast<std::size_t>(y0 + y) * w + x0], &t.px[static_cast<std::size_t>(y) * t.w], std::min<std::uint32_t>(lw, t.w) * 4);
    };
    put(t0, 0, 0, bw, bh);
    std::uint32_t y = 0;
    for (int i = 1; i <= p.mip_n; ++i) {
        const std::uint32_t lw = std::max(bw >> i, 1u), lh = std::max(bh >> i, 1u);
        put(*p.mip_tex[i - 1], bw, y, lw, lh);
        y += lh;
    }
    return new_texture(key, w, h, px.data());
}

Image* VkGs::mrp_full_texture(const gs::TexImage& t, std::uint32_t& w0, std::uint32_t& h0, std::uint32_t& more, int& mip,
                               const formats::Texture* cls, std::uint64_t cls_id) {
    // (the class's texture: the decode is its mip m, the one of the decode's size -- what the PS2 had in memory)
    int cls_mip = -1;
    if (cls != nullptr)
        for (int m = 0; m < static_cast<int>(cls->mips.size()); ++m)
            if (std::max(cls->width >> m, 1) == t.w && std::max(cls->height >> m, 1) == t.h) {
                cls_mip = m;
                break;
            }
    const int kind = static_cast<int>((cls_id >> 24) & 1);
    if (cls != nullptr && cls_mip < 0) {
        ++st_cls_tex_[1];
        ++st_cls_kind_[kind][1];
        static const bool check = std::getenv("RAC2_MRP_WORLD_TEX_CHECK") != nullptr;
        if (check && st_cls_tex_[1] <= 12) {
            int cm = 0;
            std::uint64_t cid = 0;
            const formats::Texture* c = t.px.size() >= static_cast<std::size_t>(t.w) * t.h
                                            ? mrp::texture_asset(mrp::image_hash(t.w, t.h, t.px.data(), static_cast<std::size_t>(t.w) * t.h), cm, cid) : nullptr;
            std::fprintf(stderr, "[mrp-world] a group's class texture %dx%d (id %llx) is no mip of the decode's %dx%d; by content: %s %dx%d mip %d (file %llu, %llu)\n",
                         cls->width, cls->height, static_cast<unsigned long long>(cls_id), t.w, t.h, c != nullptr ? "found" : "none", c != nullptr ? c->width : 0,
                         c != nullptr ? c->height : 0, cm, static_cast<unsigned long long>(cid >> 16), static_cast<unsigned long long>(cid & 0xffff));
        }
    }
    if (cls_mip < 0) cls = nullptr;
    const std::uint64_t hkey = cls != nullptr ? (t.id * 0x9e3779b97f4a7c15ull) ^ cls_id : t.id;
    auto hit = mrp_tex_hits_.find(hkey);
    if (hit == mrp_tex_hits_.end()) {
        MrpTexHit h;
        if (t.w > 0 && t.h > 0 && t.px.size() >= static_cast<std::size_t>(t.w) * t.h) {
            const std::uint64_t k = mrp::image_hash(t.w, t.h, t.px.data(), static_cast<std::size_t>(t.w) * t.h);
            bool same = false;
            if (cls != nullptr) {
                // the class's mip against the decode, texel by texel, at its first sight: a group the game draws with another texture
                // than its class's (Aranos's glass floor) keeps the one found by the decode's content
                same = cls->mips[static_cast<std::size_t>(cls_mip)].size() == static_cast<std::size_t>(t.w) * t.h;
                for (std::size_t i = 0; same && i < static_cast<std::size_t>(t.w) * t.h; ++i)
                    same = cls->palette[cls->mips[static_cast<std::size_t>(cls_mip)][i]] == t.px[i];
                if (!same) {
                    ++st_cls_tex_[3];
                    ++st_cls_kind_[kind][2];
                    static const bool check = std::getenv("RAC2_MRP_WORLD_TEX_CHECK") != nullptr;
                    if (check && st_cls_tex_[3] <= 8)
                        std::fprintf(stderr, "[mrp-world] a group's class texture (%dx%d, its mip %d) is not the GS's decode\n", cls->width, cls->height, cls_mip);
                }
            }
            if (same) {
                h.tex = cls;
                h.mip = cls_mip;
                h.id = cls_id;
                ++st_cls_tex_[0];
                ++st_cls_kind_[kind][0];
            } else {
                h.tex = mrp::texture_asset(k, h.mip, h.id);
            }
            // the levels above the decode's (what the PS2 did not have in memory) checked: level 0 scaled down to the decode's
            // size must look like it (some exported levels 0 are not the texture's: a moby's crates came out as noise)
            if (h.tex != nullptr && h.mip > 0 && static_cast<std::size_t>(h.mip) < h.tex->mips.size()) {
                const formats::Texture& a = *h.tex;
                const int f = 1 << h.mip, w0 = a.width, h0 = a.height;
                std::uint64_t diff = 0, n = 0;
                for (int y = 0; y < t.h && y * f < h0; ++y)
                    for (int x = 0; x < t.w && x * f < w0; ++x) {
                        std::uint32_t sum[4] = {};
                        int m = 0;
                        for (int yy = 0; yy < f && y * f + yy < h0; ++yy)
                            for (int xx = 0; xx < f && x * f + xx < w0; ++xx) {
                                const std::size_t i = static_cast<std::size_t>(y * f + yy) * w0 + x * f + xx;
                                if (i >= a.mips[0].size()) continue;
                                const std::uint32_t c = a.palette[a.mips[0][i]];
                                for (int ch = 0; ch < 4; ++ch) sum[ch] += (c >> (8 * ch)) & 0xff;
                                ++m;
                            }
                        if (m == 0) continue;
                        const std::uint32_t g = t.px[static_cast<std::size_t>(y) * t.w + x];
                        for (int ch = 0; ch < 3; ++ch) {
                            const int d = static_cast<int>(sum[ch] / m) - static_cast<int>((g >> (8 * ch)) & 0xff);
                            diff += static_cast<std::uint64_t>(d < 0 ? -d : d);
                        }
                        ++n;
                    }
                if (n == 0 || diff > n * 3 * 20) h.first = h.mip;  // (more than 20 a channel on average: not the texture)
                static std::uint64_t checked = 0, refused = 0;
                ++checked;
                if (h.first != 0 && ++refused <= 8)
                    std::fprintf(stderr, "[mrp] a full texture's upper levels refused (%dx%d, the decode its mip %d: %.1f a channel; %llu of %llu)\n", w0, h0,
                                 h.mip, n != 0 ? static_cast<double>(diff) / static_cast<double>(n * 3) : 0.0, static_cast<unsigned long long>(refused),
                                 static_cast<unsigned long long>(checked));
            }
        }
        if (h.tex == nullptr && !mrp::texture_assets_ready()) return nullptr;  // (the index not built yet: asked again later)
        if (mrp_tex_hits_.size() > 200000) mrp_tex_hits_.clear();
        hit = mrp_tex_hits_.emplace(hkey, h).first;
    }
    const MrpTexHit& h = hit->second;
    if (h.tex == nullptr || h.tex->mips.empty()) return nullptr;
    const formats::Texture& a = *h.tex;
    const int b = h.first;  // (the first level drawn)
    mip = h.mip - b;
    w0 = std::max(a.width >> b, 1);
    h0 = std::max(a.height >> b, 1);
    more = std::min<std::uint32_t>(3, static_cast<std::uint32_t>(std::max(0, static_cast<int>(std::bit_width(std::min(w0, h0))) - 1)));
    const std::uint64_t key = h.id | static_cast<std::uint64_t>(b) << 56 | 3ull << 62;
    if (auto it = texs_.find(key); it != texs_.end()) {
        it->second.last = serial_;
        return &it->second.img;
    }
    // level 0 at the left, the next ones to its right, stacked (gs_main.glsl's texel_mip): level 0 through the palette, the
    // next ones made from it (each texel the average of its four: the exported smaller levels are not always the texture's)
    std::uint32_t right = 0, col = 0;
    for (std::uint32_t i = 1; i <= more; ++i) {
        right = std::max(right, std::max(w0 >> i, 1u));
        col += std::max(h0 >> i, 1u);
    }
    const std::uint32_t w = w0 + right, hh = std::max(h0, col);
    std::vector<std::uint32_t> px(static_cast<std::size_t>(w) * hh, 0);
    std::vector<std::uint32_t> lev(static_cast<std::size_t>(w0) * h0, 0), next;
    {
        const std::vector<std::uint8_t>& idx = a.mips[static_cast<std::size_t>(b)];
        for (std::size_t i = 0; i < lev.size() && i < idx.size(); ++i) lev[i] = a.palette[idx[i]];
    }
    std::uint32_t lw = w0, lh = h0, y = 0;
    for (std::uint32_t i = 0; i <= more; ++i) {
        const std::uint32_t x0 = i == 0 ? 0 : w0, y0 = i == 0 ? 0 : y;
        for (std::uint32_t r = 0; r < lh; ++r)
            std::memcpy(&px[static_cast<std::size_t>(y0 + r) * w + x0], &lev[static_cast<std::size_t>(r) * lw], lw * 4);
        if (i > 0) y += lh;
        if (i == more) break;
        const std::uint32_t nw = std::max(lw >> 1, 1u), nh = std::max(lh >> 1, 1u);
        next.assign(static_cast<std::size_t>(nw) * nh, 0);
        for (std::uint32_t r = 0; r < nh; ++r)
            for (std::uint32_t c = 0; c < nw; ++c) {
                std::uint32_t sum[4] = {};
                for (std::uint32_t k = 0; k < 4; ++k) {
                    const std::uint32_t sx = std::min(lw - 1, 2 * c + (k & 1)), sy = std::min(lh - 1, 2 * r + (k >> 1));
                    const std::uint32_t v = lev[static_cast<std::size_t>(sy) * lw + sx];
                    for (int ch = 0; ch < 4; ++ch) sum[ch] += (v >> (8 * ch)) & 0xff;
                }
                next[static_cast<std::size_t>(r) * nw + c] = ((sum[0] + 2) / 4) | ((sum[1] + 2) / 4) << 8 | ((sum[2] + 2) / 4) << 16 | ((sum[3] + 2) / 4) << 24;
            }
        lev.swap(next);
        lw = nw;
        lh = nh;
    }
    return new_texture(key, w, hh, px.data());
}

// key: bit 0 blend on, 1-2 op, 3-7 source factor, 8-12 destination factor, 13-16 the colour write mask
VkPipeline VkGs::pipeline(std::uint32_t key) {
    if (key == pipe_key_[0]) return pipe_val_[0];
    if (key == pipe_key_[1]) return pipe_val_[1];
    auto it = pipes_.find(key);
    if (it != pipes_.end()) {
        const unsigned i = pipe_next_++ & 1;
        pipe_key_[i] = key;
        pipe_val_[i] = it->second;
        return it->second;
    }
    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT,
                 (key & kPipeMrpZ) != 0 ? mrp_gsz_vert_ : (key & kPipeMrp) != 0 ? ((key & kPipeTie) != 0 ? mrp_tie_vert_ : mrp_gs_vert_) : (key & kPipeTie) != 0 ? tie_vert_ : vert_, "main", nullptr};
    stages[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT,
                 (key & kPipeFetch) != 0 ? fetch_frag_ : (key & kPipeDst) != 0 ? dst_frag_ : (key & kPipeEarlyZ) != 0 ? early_frag_ : frag_, "main", nullptr};
    VkVertexInputBindingDescription binding{0, (key & kPipeTie) != 0 ? tie_unit() : static_cast<std::uint32_t>(sizeof(GsVertex)), VK_VERTEX_INPUT_RATE_VERTEX};
    VkVertexInputAttributeDescription attrs[5] = {
        {0, 0, VK_FORMAT_R32G32_SFLOAT, 0},
        {1, 0, VK_FORMAT_R32_UINT, 8},
        {2, 0, VK_FORMAT_R8G8B8A8_UNORM, 12},
        {3, 0, VK_FORMAT_R32G32B32_SFLOAT, 16},
        {4, 0, VK_FORMAT_R32_SFLOAT, 28},
    };
    auto vi = vk_struct<VkPipelineVertexInputStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO);
    vi.vertexBindingDescriptionCount = 1;
    vi.pVertexBindingDescriptions = &binding;
    vi.vertexAttributeDescriptionCount = 5;
    vi.pVertexAttributeDescriptions = attrs;
    const VkVertexInputAttributeDescription tie_attr{0, 0, tie_verify_ ? VK_FORMAT_R32G32B32_UINT : VK_FORMAT_R32G32_UINT, 0};
    if ((key & kPipeTie) != 0) {
        vi.vertexAttributeDescriptionCount = 1;
        vi.pVertexAttributeDescriptions = &tie_attr;
    }
    auto ia = vk_struct<VkPipelineInputAssemblyStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO);
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    auto vp = vk_struct<VkPipelineViewportStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO);
    vp.viewportCount = 1;
    vp.scissorCount = 1;
    auto rs = vk_struct<VkPipelineRasterizationStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO);
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.lineWidth = 1.0f;
    auto ms = vk_struct<VkPipelineMultisampleStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO);
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    auto ds = vk_struct<VkPipelineDepthStencilStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO);
    ds.depthTestEnable = VK_TRUE;  // (the test, the write and the compare are dynamic)
    VkPipelineColorBlendAttachmentState ba{};
    ba.blendEnable = (key & 1u) != 0 ? VK_TRUE : VK_FALSE;
    ba.colorBlendOp = static_cast<VkBlendOp>((key >> 1) & 3u);
    ba.srcColorBlendFactor = static_cast<VkBlendFactor>((key >> 3) & 31u);
    ba.dstColorBlendFactor = static_cast<VkBlendFactor>((key >> 8) & 31u);
    ba.alphaBlendOp = VK_BLEND_OP_ADD;
    ba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    ba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
    ba.colorWriteMask = (key >> 13) & 15u;
    auto cb = vk_struct<VkPipelineColorBlendStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO);
    cb.attachmentCount = 1;
    cb.pAttachments = &ba;
    const VkDynamicState dyn[] = {VK_DYNAMIC_STATE_VIEWPORT,          VK_DYNAMIC_STATE_SCISSOR,           VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE,
                                  VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE, VK_DYNAMIC_STATE_DEPTH_COMPARE_OP, VK_DYNAMIC_STATE_BLEND_CONSTANTS};
    auto dy = vk_struct<VkPipelineDynamicStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO);
    dy.dynamicStateCount = 6;
    dy.pDynamicStates = dyn;
    const VkFormat color = kColorFormat;
    auto ri = vk_struct<VkPipelineRenderingCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO);
    ri.colorAttachmentCount = 1;
    ri.pColorAttachmentFormats = &color;
    ri.depthAttachmentFormat = kDepthFormat;
    auto ci = vk_struct<VkGraphicsPipelineCreateInfo>(VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO);
    ci.pNext = &ri;
    ci.stageCount = 2;
    ci.pStages = stages;
    ci.pVertexInputState = &vi;
    ci.pInputAssemblyState = &ia;
    ci.pViewportState = &vp;
    ci.pRasterizationState = &rs;
    ci.pMultisampleState = &ms;
    ci.pDepthStencilState = &ds;
    ci.pColorBlendState = &cb;
    ci.pDynamicState = &dy;
    ci.layout = layout_;
    VkPipeline p = VK_NULL_HANDLE;
    if (VkResult r = vkCreateGraphicsPipelines(dev_, cache_, 1, &ci, nullptr, &p); r != VK_SUCCESS)
        std::fprintf(stderr, "[gs-vk] vkCreateGraphicsPipelines failed (%d), key %x\n", static_cast<int>(r), key);
    pipes_[key] = p;
    return p;
}

// ---- drawing ----

void VkGs::set_target(Rt* rt, Image* depth) {
    if (rt == cur_rt_ && depth == cur_depth_) return;
    flush_batch();
    end_rendering();
    cur_rt_ = rt;
    cur_depth_ = depth;
}

void VkGs::end_rendering() {
    if (!rendering_) return;
    passes_.mark(cmd_, slot_i_, 0, false);
    vkCmdEndRendering(cmd_);
    rendering_ = false;
}

void VkGs::ensure_rendering() {
    if (rendering_ || cur_rt_ == nullptr || cur_depth_ == nullptr) return;
    to_layout(cmd_, cur_rt_->color, att_layout_);
    to_layout(cmd_, *cur_depth_, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);
    auto ca = vk_struct<VkRenderingAttachmentInfo>(VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO);
    ca.imageView = cur_rt_->color.view;
    ca.imageLayout = att_layout_;
    ca.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    auto da = vk_struct<VkRenderingAttachmentInfo>(VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO);
    da.imageView = cur_depth_->view;
    da.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    da.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    da.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    auto ri = vk_struct<VkRenderingInfo>(VK_STRUCTURE_TYPE_RENDERING_INFO);
    ri.renderArea = {{0, 0}, {std::min(cur_rt_->color.w, cur_depth_->w), std::min(cur_rt_->color.h, cur_depth_->h)}};
    ri.layerCount = 1;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachments = &ca;
    ri.pDepthAttachment = &da;
    vkCmdBeginRendering(cmd_, &ri);
    if (passes_.on()) passes_.mark(cmd_, slot_i_, pass_target_key() | pass_kind_ << 58, true);
    VkViewport vp{0, 0, static_cast<float>(cur_rt_->color.w), static_cast<float>(cur_rt_->color.h), 0, 1};
    vkCmdSetViewport(cmd_, 0, 1, &vp);
    rendering_ = true;
}

void VkGs::record(const DrawKey& k, VkBuffer buf, std::uint32_t first, std::uint32_t count) {
    if (k.pipe == VK_NULL_HANDLE) return;
    ensure_rendering();
    if (!rendering_) return;
    if (passes_.on() && passes_.key() != (pass_target_key() | pass_kind_ << 58)) passes_.mark(cmd_, slot_i_, pass_target_key() | pass_kind_ << 58, true);
    if (k.pad & 1u) {  // reads its target: after what was drawn before (by region: each pixel its own)
        auto mb = vk_struct<VkMemoryBarrier>(VK_STRUCTURE_TYPE_MEMORY_BARRIER);
        mb.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        mb.dstAccessMask = VK_ACCESS_INPUT_ATTACHMENT_READ_BIT;
        vkCmdPipelineBarrier(cmd_, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_DEPENDENCY_BY_REGION_BIT, 1, &mb, 0, nullptr,
                             0, nullptr);
        passes_.barrier();
    }
    if (k.pipe != bound_pipe_) {
        vkCmdBindPipeline(cmd_, VK_PIPELINE_BIND_POINT_GRAPHICS, k.pipe);
        bound_pipe_ = k.pipe;
    }
    if (k.set != bound_set_) {
        vkCmdBindDescriptorSets(cmd_, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 0, 1, &k.set, 0, nullptr);
        bound_set_ = k.set;
    }
    if ((k.pad & 2u) != 0 && cur_rt_->color.fbset != bound_fbset_) {
        vkCmdBindDescriptorSets(cmd_, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 1, 1, &cur_rt_->color.fbset, 0, nullptr);
        bound_fbset_ = cur_rt_->color.fbset;
    }
    if ((k.pad >> 2) != 0 && (k.pad >> 2) != bound_pal_) {
        vkCmdPushConstants(cmd_, layout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, kPalOffset, kPalBytes, pals_[(k.pad >> 2) - 1].data());
        bound_pal_ = k.pad >> 2;
    }
    if (!push_valid_ || std::memcmp(&bound_push_, &k.push, sizeof(Push)) != 0) {
        vkCmdPushConstants(cmd_, layout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(Push), &k.push);
        bound_push_ = k.push;
        push_valid_ = true;
    }
    if (std::memcmp(&bound_sc_, &k.sc, sizeof(VkRect2D)) != 0) {
        vkCmdSetScissor(cmd_, 0, 1, &k.sc);
        bound_sc_ = k.sc;
    }
    if (bound_cmp_ != static_cast<int>(k.cmp)) {
        if (bound_cmp_ < 0) vkCmdSetDepthTestEnable(cmd_, VK_TRUE);
        vkCmdSetDepthCompareOp(cmd_, k.cmp);
        bound_cmp_ = static_cast<int>(k.cmp);
    }
    if (bound_dwrite_ != static_cast<int>(k.dwrite)) {
        vkCmdSetDepthWriteEnable(cmd_, k.dwrite ? VK_TRUE : VK_FALSE);
        bound_dwrite_ = static_cast<int>(k.dwrite);
    }
    if (bound_bconst_ != k.bconst) {
        const float bc[4] = {k.bconst, k.bconst, k.bconst, k.bconst};
        vkCmdSetBlendConstants(cmd_, bc);
        bound_bconst_ = k.bconst;
    }
    if (buf != bound_vbuf_) {
        const VkDeviceSize zero = 0;
        vkCmdBindVertexBuffers(cmd_, 0, 1, &buf, &zero);
        bound_vbuf_ = buf;
    }
    vkCmdDraw(cmd_, count, 1, first, 0);
    passes_.draw(count);
    ++st_draws_;
}

void VkGs::flush_batch() {
    if (cov_y1_ >= cov_y0_) {
        std::fill(cov_.begin() + static_cast<std::ptrdiff_t>(cov_y0_) * kCovWords, cov_.begin() + static_cast<std::ptrdiff_t>(cov_y1_ + 1) * kCovWords, 0ull);
        cov_y0_ = INT32_MAX;
        cov_y1_ = -1;
    }
    if (!batch_open_) return;
    batch_open_ = false;
    if (b_count_ == 0) return;
    record(bk1_, b_buf_, b_first_, b_count_);
    if (b_two_) record(bk2_, b_buf_, b_first_, b_count_);
}

// AFAIL's two halves are drawn one after the other for the whole batch: exact while its primitives cover no pixel twice (on the
// GS a pixel failing the test writes no Z, and a later primitive behind it still draws over it). The primitive's pixels (the
// software raster's: centres on whole pixels, the top-left rule, the GS's 1/16 pixel steps) are checked against the batch's
// (mark false: true when one was covered already) or marked (mark true).
bool VkGs::cover(int type, const gs::Vertex* pv, std::size_t nv, int cx0, int cy0, int cx1, int cy1, int zmode, bool mark) {
    cx0 = std::max(cx0, 0);
    cy0 = std::max(cy0, 0);
    cx1 = std::min(cx1, static_cast<int>(kCovWords * 64) - 1);
    cy1 = std::min(cy1, static_cast<int>(kRtRows) - 1);
    // zmode: 0 any pixel covered twice counts; 1 (ZTST GEQUAL) / 2 (GREATER): only where the new primitive is behind -- in front,
    // the depth test rejects the failing half's pixels drawn after it, as the GS's order would have it drawn over them
    // a row's span [xs, xe] of a primitive whose Z is zr + zx x: checked (true: a pixel covered already, behind for zmode 1 / 2) or marked
    auto span = [&](int y, int xs, int xe, double zr, double zx) {
        std::uint64_t* row = &cov_[static_cast<std::size_t>(y) * kCovWords];
        const std::size_t zrow = static_cast<std::size_t>(y) * kCovWords * 64;
        for (int wi = xs >> 6; wi <= (xe >> 6); ++wi) {
            const int a = std::max(xs, wi * 64), b = std::min(xe, wi * 64 + 63);
            const std::uint64_t m = (b - a) == 63 ? ~0ull : (((1ull << (b - a + 1)) - 1) << (a & 63));
            std::uint64_t& w = row[wi];
            if (!mark) {
                std::uint64_t hit = w & m;
                if (hit == 0) continue;
                if (zmode == 0) return true;
                while (hit != 0) {
                    const int x = wi * 64 + __builtin_ctzll(hit);
                    hit &= hit - 1;
                    const double z = zr + zx * static_cast<double>(x);
                    const double cz = cov_z_[zrow + static_cast<std::size_t>(x)];
                    if (zmode == 1 ? z < cz : z <= cz) return true;
                }
            } else {
                // (Z kept only for zmode 1 / 2: a batch's primitives share its key, so its zmode -- a new key empties the coverage)
                if (zmode != 0)
                    for (int x = a; x <= b; ++x) {
                        const double z = zr + zx * static_cast<double>(x);
                        double& cz = cov_z_[zrow + static_cast<std::size_t>(x)];
                        cz = (w >> (x & 63) & 1) != 0 ? std::max(cz, z) : z;
                    }
                w |= m;
            }
        }
        return false;
    };
    if (mark && cov_spans_ok_) {
        cov_spans_ok_ = false;
        for (const CovSpan& c : cov_spans_) span(c.y, c.xs, c.xe, c.zr, c.zx);
        if (cov_spans_y0_ <= cov_spans_y1_) {
            cov_y0_ = std::min(cov_y0_, cov_spans_y0_);
            cov_y1_ = std::max(cov_y1_, cov_spans_y1_);
        }
        return false;
    }
    cov_spans_ok_ = false;
    cov_spans_.clear();
    auto row = [&](int y, int xs, int xe, double zr, double zx) {
        if (!mark) cov_spans_.push_back({y, xs, xe, zr, zx});
        return span(y, xs, xe, zr, zx);
    };
    auto fix = [](float f) { return static_cast<std::int64_t>(std::lround(f * 16.0f)); };
    int x0, y0, x1, y1;
    if (type >= 3 && type <= 5) {
        const std::int64_t X[3] = {fix(pv[0].x), fix(pv[1].x), fix(pv[2].x)}, Y[3] = {fix(pv[0].y), fix(pv[1].y), fix(pv[2].y)};
        const std::int64_t area = (X[1] - X[0]) * (Y[2] - Y[0]) - (X[2] - X[0]) * (Y[1] - Y[0]);
        if (area == 0) return false;
        x0 = std::max(cx0, static_cast<int>((std::min({X[0], X[1], X[2]}) + 15) >> 4));
        x1 = std::min(cx1, static_cast<int>((std::max({X[0], X[1], X[2]}) + 15) >> 4) - 1);
        y0 = std::max(cy0, static_cast<int>((std::min({Y[0], Y[1], Y[2]}) + 15) >> 4));
        y1 = std::min(cy1, static_cast<int>((std::max({Y[0], Y[1], Y[2]}) + 15) >> 4) - 1);
        // edge i -> j (oriented for a positive area): w = dx * (py - ay) - dy * (px - ax) > 0 inside; 0 only on a top or left edge
        std::int64_t edx[3], edy[3];
        bool tl[3];
        const int ei[3] = {1, 2, 0}, ej[3] = {2, 0, 1};
        for (int e = 0; e < 3; ++e) {
            edx[e] = X[ej[e]] - X[ei[e]];
            edy[e] = Y[ej[e]] - Y[ei[e]];
            if (area < 0) edx[e] = -edx[e], edy[e] = -edy[e];
            tl[e] = edy[e] < 0 || (edy[e] == 0 && edx[e] > 0);
        }
        // Z: a plane in the pixels
        const double z0 = static_cast<double>(pv[0].z), dz1 = static_cast<double>(pv[1].z) - z0, dz2 = static_cast<double>(pv[2].z) - z0;
        const double ar = static_cast<double>(area);
        const double zx = (dz1 * static_cast<double>(Y[2] - Y[0]) - dz2 * static_cast<double>(Y[1] - Y[0])) / ar * 16.0;
        const double zy = (dz2 * static_cast<double>(X[1] - X[0]) - dz1 * static_cast<double>(X[2] - X[0])) / ar * 16.0;
        // a row's pixels inside: each edge bounds x (w is linear in x), the span the three bounds leave
        auto fdiv = [](std::int64_t a, std::int64_t b) {  // floor(a / b), b > 0
            const std::int64_t q = a / b;
            return (a % b != 0 && a < 0) ? q - 1 : q;
        };
        for (int y = y0; y <= y1; ++y) {
            const std::int64_t py = static_cast<std::int64_t>(y) * 16;
            std::int64_t xs = x0, xe = x1;
            for (int e = 0; e < 3 && xs <= xe; ++e) {
                // w(x) = A - B x, A = edx (py - ay) + edy ax, B = 16 edy
                const std::int64_t A = edx[e] * (py - Y[ei[e]]) + edy[e] * X[ei[e]], B = 16 * edy[e];
                if (B == 0) {
                    if (!(A > 0 || (A == 0 && tl[e]))) xe = xs - 1;
                } else if (B > 0) {  // x < A / B (x <= on a top-left edge)
                    xe = std::min(xe, tl[e] ? fdiv(A, B) : fdiv(A - 1, B));
                } else {  // x > -A / -B (x >= on a top-left edge)
                    const std::int64_t nb = -B, na = -A;
                    xs = std::max(xs, tl[e] ? -fdiv(-na, nb) : fdiv(na, nb) + 1);
                }
            }
            if (xs > xe) continue;
            if (row(y, static_cast<int>(xs), static_cast<int>(xe), z0 + zy * (static_cast<double>(y) - static_cast<double>(Y[0]) / 16.0) - zx * static_cast<double>(X[0]) / 16.0, zx))
                return true;
        }
    } else {
        const float xa = std::min(pv[0].x, pv[nv - 1].x), xb = std::max(pv[0].x, pv[nv - 1].x);
        const float ya = std::min(pv[0].y, pv[nv - 1].y), yb = std::max(pv[0].y, pv[nv - 1].y);
        const bool spr = type == 6;  // (lines and points: their box, a pixel wider)
        x0 = std::max(cx0, static_cast<int>(spr ? std::ceil(xa) : std::floor(xa)));
        x1 = std::min(cx1, static_cast<int>(std::ceil(xb)) - (spr ? 1 : 0));
        y0 = std::max(cy0, static_cast<int>(spr ? std::ceil(ya) : std::floor(ya)));
        y1 = std::min(cy1, static_cast<int>(std::ceil(yb)) - (spr ? 1 : 0));
        const double z = spr ? static_cast<double>(pv[nv - 1].z) : 0.0;
        if (!spr) zmode = 0;
        if (x0 <= x1)
            for (int y = y0; y <= y1; ++y)
                if (row(y, x0, x1, z, 0.0)) return true;
    }
    if (!mark) {
        cov_spans_ok_ = true;
        cov_spans_y0_ = y0;
        cov_spans_y1_ = y1;
    }
    if (mark && y0 <= y1) {
        cov_y0_ = std::min(cov_y0_, y0);
        cov_y1_ = std::max(cov_y1_, y1);
    }
    return false;
}

// A texture's alpha: its lowest | highest << 8
std::uint32_t VkGs::alpha_range(const gs::TexImage& t) {
    auto it = arange_.find(t.id);
    if (it != arange_.end()) return it->second;
    if (arange_.size() >= 16384) arange_.clear();
    std::uint32_t lo = 255, hi = 0;
    for (const std::uint32_t c : t.px) {
        lo = std::min(lo, c >> 24);
        hi = std::max(hi, c >> 24);
    }
    if (t.px.empty()) lo = 0, hi = 255;
    return arange_[t.id] = lo | hi << 8;
}

// Room for `n` vertices of a primitive drawn with `k1` (and `k2`: AFAIL's other half), in the batch.
void* VkGs::add_units(const DrawKey& k1, const DrawKey* k2, std::uint32_t n, std::uint32_t unit) {
    Slot& s = slots_[slot_i_];
    const VkDeviceSize bytes = static_cast<VkDeviceSize>(n) * unit;
    const bool same = batch_open_ && b_unit_ == unit && std::memcmp(&bk1_, &k1, sizeof(DrawKey)) == 0 && b_two_ == (k2 != nullptr) &&
                      (k2 == nullptr || (std::memcmp(&bk2_, k2, sizeof(DrawKey)) == 0 && !two_exact_));
    // (a new batch starts at a multiple of its unit: its first vertex)
    const VkDeviceSize start = same ? s.voff : (s.voff + unit - 1) / unit * unit;
    const bool room = s.vi < s.verts.size() && start + bytes <= s.verts[s.vi].size;
    if (!same || !room) {
        if (stats_ && batch_open_) {  // (testing: what broke the batch)
            const Push& a = bk1_.push;
            const Push& b = k1.push;
            if (!room) ++st_break_[0];
            else if (bk1_.pipe != k1.pipe) ++st_break_[1];
            else if (bk1_.set != k1.set) ++st_break_[2];
            else if (std::memcmp(a.tsize, b.tsize, sizeof a.tsize) != 0 || std::memcmp(a.toff, b.toff, sizeof a.toff) != 0) ++st_break_[3];
            else if (std::memcmp(a.region, b.region, sizeof a.region) != 0) ++st_break_[4];
            else if (a.flags != b.flags) ++st_break_[5];
            else if (a.fogcol != b.fogcol || a.blend != b.blend || a.texa != b.texa || std::memcmp(a.target, b.target, sizeof a.target) != 0) ++st_break_[6];
            else if (std::memcmp(&bk1_.sc, &k1.sc, sizeof(VkRect2D)) != 0) ++st_break_[7];
            else ++st_break_[8];
        }
        flush_batch();
        if (!room) {
            if (s.vi < s.verts.size()) ++s.vi;
            s.voff = 0;
            if (s.vi == s.verts.size()) {
                Buffer b;
                if (!make_buffer(b, kChunk, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT)) return nullptr;
                s.verts.push_back(b);
            }
        }
        batch_open_ = true;
        bk1_ = k1;
        b_two_ = k2 != nullptr;
        if (k2 != nullptr) bk2_ = *k2;
        b_buf_ = s.verts[s.vi].buf;
        b_unit_ = unit;
        s.voff = (s.voff + unit - 1) / unit * unit;
        b_first_ = static_cast<std::uint32_t>(s.voff / unit);
        b_count_ = 0;
    }
    auto* v = s.verts[s.vi].ptr + s.voff;
    s.voff += bytes;
    b_count_ += n;
    return v;
}

void VkGs::draw_tie_cpu(gs::Gs& gs, const gs::Primitive& p) {
    thread_local gs::Primitive t;
    t.type = 3;
    t.st = p.st;
    t.tex = p.tex;
    t.mip_lo = p.mip_lo;
    t.mip_n = p.mip_n;
    for (int l = 0; l < 3; ++l) {
        t.mip_tex0[l] = p.mip_tex0[l];
        t.mip_tex[l] = p.mip_tex[l];
    }
    t.vu = p.vu;
    t.moby = p.moby;
    t.wide = p.wide;
    t.sub = p.sub;
    t.vu_start = p.vu_start;
    t.fx = p.fx;
    t.fx_id = p.fx_id;
    const bool nat_cpu = p.tie->native != nullptr && p.tie->native->skipped;
    if (p.tie->native != nullptr && (nat_cpu || tie_verify_)) {  // (a native moby's chunk with the skinning skipped: its vertices
        // skinned here, as the shader does -- the record's were not written. Otherwise the record's, the reference's: RAC2_MRP_TIE_VERIFY
        // compares the two)
        thread_local mrp::TieDraw nd;
        nd = *p.tie;
        mrp::moby_native_cpu(*p.tie, nd.mv, nd.col);
        if (tie_verify_ && !nat_cpu) {  // (RAC2_MRP_TIE_VERIFY: against the record's, the CPU reference's)
            const std::size_t n = std::min(nd.col.size(), p.tie->col.size());
            for (std::size_t i = 0; i < n; ++i) {
                ++st_moby_cpu_checked_;
                const bool same = nd.col[i] == p.tie->col[i] && std::memcmp(&nd.mv[i * 8], &p.tie->mv[i * 8], 12) == 0;
                if (!same && st_moby_cpu_bad_++ < 40)
                    std::fprintf(stderr, "[mrp-mobys] a CPU vertex differs (moby %llu part %u of %u, occurrence %zu of %zu%s, start %03x): %d %d %d %08x, the record's %d %d %d %08x\n",
                                 static_cast<unsigned long long>(p.tie->native->skin_serial), p.tie->native->part, p.tie->native->parts, i, n,
                                 p.tie->native->clip ? ", clipping" : "", p.vu_start & 0xfff, static_cast<int>(nd.mv[i * 8]),
                                 static_cast<int>(nd.mv[i * 8 + 1]), static_cast<int>(nd.mv[i * 8 + 2]), nd.col[i], static_cast<int>(p.tie->mv[i * 8]),
                                 static_cast<int>(p.tie->mv[i * 8 + 1]), static_cast<int>(p.tie->mv[i * 8 + 2]), p.tie->col[i]);
            }
        }
        mrp::tie_triangles(nat_cpu ? nd : *p.tie, p.tie_group, p.st.xyoffset, bits(p.st.prim, 3, 1) == 0, t.v);
    } else {
        mrp::tie_triangles(*p.tie, p.tie_group, p.st.xyoffset, bits(p.st.prim, 3, 1) == 0, t.v);
    }
    ++st_tie_cpu_;
    if (!t.v.empty()) draw(gs, t);
    t.tex.reset();
    for (auto& m : t.mip_tex) m.reset();
}

void VkGs::draw_tfrag_cpu(gs::Gs& gs, const gs::Primitive& p) {
    thread_local gs::Primitive t;
    thread_local std::vector<gs::Vertex> tv;
    thread_local std::vector<std::uint8_t> adc;
    t.type = 3;
    t.st = p.st;
    t.tex = p.tex;
    t.mip_lo = p.mip_lo;
    t.mip_n = p.mip_n;
    for (int l = 0; l < 3; ++l) {
        t.mip_tex0[l] = p.mip_tex0[l];
        t.mip_tex[l] = p.mip_tex[l];
    }
    t.vu = p.vu;
    t.moby = p.moby;
    t.wide = p.wide;
    t.sub = p.sub;
    t.vu_start = p.vu_start;
    t.fx = p.fx;
    t.fx_id = p.fx_id;
    t.v.clear();
    if (mrp::tfrag_triangles(*p.tfrag, p.tie_group, p.st.xyoffset, bits(p.st.prim, 3, 1) == 0, tv, &adc))
        for (std::size_t i = 0; i < adc.size(); ++i)
            if (adc[i] == 0) t.v.insert(t.v.end(), tv.begin() + static_cast<std::ptrdiff_t>(3 * i), tv.begin() + static_cast<std::ptrdiff_t>(3 * i + 3));
    ++tfrag_.st_cpu_;
    if (!t.v.empty()) draw(gs, t);
    t.tex.reset();
    for (auto& m : t.mip_tex) m.reset();
}

std::uint32_t VkGs::tie_base(const mrp::TieTemplate& t) {
    if (t.moby) return 0;  // (a moby chunk's vertices: its record's)
    auto it = tie_bases_.find(&t);
    if (it != tie_bases_.end()) return it->second;
    const VkDeviceSize bytes = t.verts.size() * 48;
    if (tie_tpl_off_ + bytes > tie_tpl_.size) return UINT32_MAX;
    // (the operands: no denormals, no infinities; the position's w: 1 when it morphs)
    auto* q = reinterpret_cast<std::uint32_t*>(tie_tpl_.ptr + tie_tpl_off_);
    auto op = [](std::uint32_t u) {
        const std::uint32_t e = u & 0x7f800000u;
        return e == 0 ? (u & 0x80000000u) : e == 0x7f800000u ? ((u & 0x80000000u) | 0x7f7fffffu) : u;
    };
    for (const mrp::TieVertex& v : t.verts) {
        for (int c = 0; c < 3; ++c) q[c] = op(v.pos[c]);
        q[3] = v.morph;
        for (int c = 0; c < 3; ++c) q[4 + c] = op(v.delta[c]);
        q[7] = 0;
        for (int c = 0; c < 3; ++c) q[8 + c] = op(v.stq[c]);
        q[11] = 0;
        q += 12;
    }
    const std::uint32_t base = static_cast<std::uint32_t>(tie_tpl_off_ / 16);
    tie_tpl_off_ += bytes;
    tie_bases_.emplace(&t, base);
    return base;
}

const VkGs::TiePlanRef& VkGs::tie_plan_ref(const mrp::TieTemplate& t) {
    auto it = tie_refs_.find(&t);
    if (it != tie_refs_.end()) return it->second;
    TiePlanRef& pr = tie_refs_[&t];
    const mrp::TiePlan& pl = t.plan;
    pr.groups.resize(pl.groups.size());
    std::uint32_t total = 0;
    for (std::size_t gi = 0; gi < pl.groups.size(); ++gi) {
        const mrp::TieGroup& g = pl.groups[gi];
        const bool strip = (g.prim & 7) == 4;
        std::uint32_t n = 0;
        for (std::uint32_t si = g.strip_first; si < g.strip_first + g.strip_n; ++si) n += strip ? pl.strips[si].n - 2 : pl.strips[si].n / 3;
        pr.groups[gi] = {3 * total, n};
        total += n;
    }
    pr.vref[0].resize(3 * total);
    pr.vref[1].resize(3 * total);
    std::uint32_t k = 0;
    for (const mrp::TieGroup& g : pl.groups) {
        const bool strip = (g.prim & 7) == 4;
        for (std::uint32_t si = g.strip_first; si < g.strip_first + g.strip_n; ++si) {
            const mrp::TieStrip& sp = pl.strips[si];
            const std::uint16_t* ix = &pl.vidx[sp.first];
            const std::uint32_t ntri = strip ? sp.n - 2 : sp.n / 3;
            for (std::uint32_t tr = 0; tr < ntri; ++tr) {
                const std::uint32_t i = strip ? tr : 3 * tr;
                const std::uint32_t cf = (ix[i + 2] & 0x7fffu) << 16;
                for (std::uint32_t j = 0; j < 3; ++j, ++k) {
                    const std::uint32_t v = ix[i + j];
                    pr.vref[0][k] = v | (v & 0x7fffu) << 16;
                    pr.vref[1][k] = v | cf;
                }
            }
        }
    }
    return pr;
}

std::uint32_t VkGs::tie_record(const mrp::TieDraw& d, std::uint32_t base) {
    Slot& s = slots_[slot_i_];
    if (s.tie_serial == d.serial) return s.tie_index;
    if (d.t->moby) {  // (rows, header, offset, ADC's fog, then two quadwords per occurrence, then the colours)
        const std::size_t n = d.t->nocc;
        // (natively: then two quadwords per occurrence, its slot's geometry; the header's third word bit 30, the fourth quadword
        // the moby's pose (below) and the geometry's places, bit 0 of its w a clipping chunk)
        const mrp::MobyNativeChunk* nat = d.native.get();
        if (nat != nullptr && (nat->skin == nullptr || nat->skin->normals == nullptr || nat->geom.size() < n * 8)) nat = nullptr;
        std::uint32_t skin_at = 0;
        if (nat != nullptr) {
            // (the normal table, 128 quadwords, once a slot; the pose once a moby: its 8 light rows, (flat colour, joints, the
            // table's place), its joints' rows)
            const mrp::MobyNativeSkin& k = *nat->skin;
            if (s.moby_normals != k.normals.get()) {
                if (s.tie_off + 128 * 16 > s.tie_inst.size) return UINT32_MAX;
                std::memcpy(s.tie_inst.ptr + s.tie_off, k.normals->data(), 128 * 16);
                s.moby_normals = k.normals.get();
                s.moby_normals_at = static_cast<std::uint32_t>(s.tie_off / 16);
                s.tie_off += 128 * 16;
            }
            auto it = s.moby_skins.find(nat->skin_serial);
            if (it == s.moby_skins.end()) {
                const std::size_t nj = k.joints.size() / 16;
                const VkDeviceSize sb = (9 + 4 * nj) * 16;
                if (s.tie_off + sb > s.tie_inst.size) return UINT32_MAX;
                std::uint8_t* q = s.tie_inst.ptr + s.tie_off;
                std::memcpy(q, k.light, 128);
                const std::uint32_t hd[4] = {k.flat, static_cast<std::uint32_t>(nj), s.moby_normals_at, 0};
                std::memcpy(q + 128, hd, 16);
                std::memcpy(q + 144, k.joints.data(), nj * 64);
                skin_at = static_cast<std::uint32_t>(s.tie_off / 16);
                s.moby_skins[nat->skin_serial] = skin_at;
                s.tie_off += sb;
            } else {
                skin_at = it->second;
            }
        }
        const VkDeviceSize bytes = (7 + 2 * n + (n + 3) / 4 + (nat != nullptr ? 1 + 2 * n : 0)) * 16;
        if (s.tie_off + bytes > s.tie_inst.size || d.mv.size() < n * 8 || d.col.size() < n) return UINT32_MAX;
        std::uint8_t* q = s.tie_inst.ptr + s.tie_off;
        _mm_storeu_si128(reinterpret_cast<__m128i*>(q), d.m.r0);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(q + 16), d.m.r1);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(q + 32), d.m.r2);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(q + 48), d.m.r3c);
        const std::uint32_t index = static_cast<std::uint32_t>(s.tie_off / 16);
        const std::uint32_t geom_at = static_cast<std::uint32_t>(index + 7 + 2 * n + (n + 3) / 4);
        const std::uint32_t h[8] = {d.num, d.fog, 0x80000000u | (nat != nullptr ? 0x40000000u : 0u), static_cast<std::uint32_t>((index + 7 + 2 * n) * 4),
                                    d.fog_adc, skin_at, geom_at, nat != nullptr && nat->clip ? 1u : 0u};
        std::memcpy(q + 64, h, 16);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(q + 80), d.off);
        std::memcpy(q + 96, h + 4, 16);
        std::memcpy(q + 112, d.mv.data(), n * 32);
        std::memcpy(q + 112 + n * 32, d.col.data(), n * 4);
        if (nat != nullptr) {
            // (the geometry's first quadword: a clipping chunk's clip scale; then two quadwords an occurrence)
            std::memcpy(s.tie_inst.ptr + std::size_t{geom_at} * 16, nat->clip_scale, 16);
            std::memcpy(s.tie_inst.ptr + std::size_t{geom_at} * 16 + 16, nat->geom.data(), n * 32);
            ++st_moby_native_;
        }
        s.tie_off += bytes;
        s.tie_serial = d.serial;
        s.tie_index = index;
        return index;
    }
    const VkDeviceSize bytes = (5 + (d.col.size() + 3) / 4) * 16;
    if (s.tie_off + bytes > s.tie_inst.size) return UINT32_MAX;
    std::uint8_t* q = s.tie_inst.ptr + s.tie_off;
    _mm_storeu_si128(reinterpret_cast<__m128i*>(q), d.m.r0);
    _mm_storeu_si128(reinterpret_cast<__m128i*>(q + 16), d.m.r1);
    _mm_storeu_si128(reinterpret_cast<__m128i*>(q + 32), d.m.r2);
    _mm_storeu_si128(reinterpret_cast<__m128i*>(q + 48), d.m.r3c);
    const std::uint32_t index = static_cast<std::uint32_t>(s.tie_off / 16);
    const std::uint32_t h[4] = {d.factor, d.fog, base, (index + 5) * 4};
    std::memcpy(q + 64, h, 16);
    std::memcpy(q + 80, d.col.data(), d.col.size() * 4);
    s.tie_off += bytes;
    s.tie_serial = d.serial;
    s.tie_index = index;
    return index;
}

// (testing, RAC2_MRP_TIE_VERIFY=1) the slot's tie vertices as tie.vert worked them out against those expected (the GPU done)
void VkGs::tie_check(Slot& s) {
    const auto* c = reinterpret_cast<const std::uint32_t*>(s.tie_chk.ptr);
    for (std::size_t i = 0; i < s.tie_expect.size(); ++i) {
        const gs::Vertex& v = s.tie_expect[i];
        const std::uint32_t* g = c + i * 8;
        std::uint32_t xb, yb, sb, tb, qb;
        std::memcpy(&xb, &v.x, 4);
        std::memcpy(&yb, &v.y, 4);
        std::memcpy(&sb, &v.s, 4);
        std::memcpy(&tb, &v.t, 4);
        std::memcpy(&qb, &v.q, 4);
        const std::uint32_t col = v.r | v.g << 8 | v.b << 16 | static_cast<std::uint32_t>(v.a) << 24;
        const bool same = g[0] == xb && g[1] == yb && g[2] == v.z && g[3] == v.fog && g[4] == sb && g[5] == tb && g[6] == qb && g[7] == col;
        ++st_tie_checked_;
        if (!same) {
            if (st_tie_bad_ < 20)
                std::fprintf(stderr, "[mrp-tie] vertex differs: gpu %08x %08x %06x %02x st %08x %08x %08x col %08x; cpu %08x %08x %06x %02x st %08x %08x %08x col %08x\n",
                             g[0], g[1], g[2], g[3], g[4], g[5], g[6], g[7], xb, yb, v.z, v.fog, sb, tb, qb, col);
            ++st_tie_bad_;
        }
    }
    if (!s.tie_expect.empty()) {
        static std::uint64_t next = 1;
        if (st_tie_checked_ >= next) {
            std::fprintf(stderr, "[mrp-tie] %llu vertices checked, %llu different; native mobys' made on the CPU: %llu checked, %llu different\n",
                         static_cast<unsigned long long>(st_tie_checked_), static_cast<unsigned long long>(st_tie_bad_),
                         static_cast<unsigned long long>(st_moby_cpu_checked_), static_cast<unsigned long long>(st_moby_cpu_bad_));
            next = st_tie_checked_ * 2;
        }
    }
    s.tie_expect.clear();
}

void VkGs::draw(gs::Gs& gs, const gs::Primitive& p) {
    if (passes_.on()) {  // (RAC2_GPU_PASSES: the primitive's kind, kPassKinds; a primitive drawn from another keeps the other's)
        if (pass_depth_ == 0)
            pass_kind_ = p.type == 9 && p.tie != nullptr && p.tie->t != nullptr ? (p.tie->t->moby ? 2 : 1)
                         : p.type == 10                                       ? 3
                         : p.clip                                             ? 8
                         : p.fx != 0                                          ? 5
                         : p.moby                                             ? 2
                         : p.vu                                               ? 4
                         : p.type == 6                                        ? 7
                         : bits(p.st.test, 14, 1) != 0                        ? 10  // (the EE's: DATE)
                         : bits(p.st.frame, 32, 32) == 0xffffffffu            ? 9   // (its colour masked: the depth only)
                         : bits(p.st.prim, 6, 1) != 0                         ? 11  // (blended)
                                                                              : 6;
        ++pass_depth_;
        draw_inner(gs, p);
        --pass_depth_;
        return;
    }
    draw_inner(gs, p);
}

void VkGs::draw_inner(gs::Gs& gs, const gs::Primitive& p) {
    if (!mrp_pass_kept_) mrp_pass_rt_ = nullptr;  // (an in-place pass ends at any other draw)
    mrp_pass_kept_ = false;
    const bool tie = p.type == 9, tfrag = p.type == 10;
    bool full_tex_drawn = false;  // (the MRP's full texture: its levels the MRP's, the level chosen from the screen)
    if (tie) {  // (a tie's strips, the MRP: tie.vert works their vertices out; or their triangles made here)
        if (p.tie == nullptr) return;
        // (the world drawn natively, and the native mobys' chunks: a texture inside a target sends a group here only when its texels
        // are a copy of the target's, below, as the tfrags' -- not the 8H textures of the 24-bit frame, whose decode is the texture,
        // nor a texture uploaded over a target's rows the GPU did not draw)
        static const bool moby_rt_cpu = [] {  // (testing: RAC2_MRP_MOBY_RT_CPU=1, a moby chunk with a texture in a target made here, as before)
            const char* e = std::getenv("RAC2_MRP_MOBY_RT_CPU");
            return e != nullptr && std::atoi(e) != 0;
        }();
        const bool in_rt = bits(p.st.prim, 4, 1) != 0 && rt_at(bits(p.st.tex0, 0, 14) * 256) != nullptr &&
                           (p.tie->t->moby ? moby_rt_cpu || p.tie->native == nullptr : !mrp::world_native_on());
        if (!tie_gpu_ || in_rt || tie_base(*p.tie->t) == UINT32_MAX) {
            ++st_tie_cpu_why_[p.tie != nullptr && p.tie->t != nullptr && p.tie->t->moby ? 1 : 0][0];
            draw_tie_cpu(gs, p);
            return;
        }
    } else if (tfrag) {  // (a tfrag record's strips, the MRP: mrp_tfrag.comp works their vertices out; or their triangles made here)
        if (p.tfrag == nullptr) return;
        if (!tfrag_gpu_) {
            draw_tfrag_cpu(gs, p);
            return;
        }
    } else if (p.type > 6 || p.v.empty()) {
        return;
    }
    const gs::DrawState& s = p.st;
    const std::uint32_t fbp = bits(s.frame, 0, 9) * 32, fbw = bits(s.frame, 16, 6), fpsm = bits(s.frame, 24, 6);
    const std::uint32_t fbmsk = bits(s.frame, 32, 32);
    if (fbw == 0 || !(is32(fpsm) || is16(fpsm))) return;
    const bool tme_reg = bits(s.prim, 4, 1) != 0;
    if (tme_reg && p.tex == nullptr && !p.tex_frame) return;
    const std::size_t need = p.type == 0 ? 1 : (p.type == 1 || p.type == 2 || p.type == 6) ? 2 : 3;
    if (p.v.size() < need && !tie && !tfrag) return;
    // a run of triangles of one state (Gs::set_batch_runs): drawn as one, except a texture from a target (the texels its
    // vertices sample decide the copy) -- one by one
    const bool run = p.type == 3 && p.v.size() > 3;
    if (run && tme_reg && !p.clip) {
        // (one by one only when the texture is read from the target being drawn -- each triangle's texels after the triangles before
        // it, through the copy --: read from another target, one copy or read of it serves the whole run. RAC2_MRP_SPLIT_ANY=1: any
        // texture in a target's memory, as before)
        static const bool split_any = std::getenv("RAC2_MRP_SPLIT_ANY") != nullptr;
        const Rt* src = rt_at(bits(s.tex0, 0, 14) * 256);
        if (src != nullptr && (split_any || src->fbp == bits(s.frame, 0, 9) * 32)) {
            draw_split(gs, p);
            return;
        }
    }
    ++st_prims_;

    // the pixels it may touch: its box inside the scissor (a run: its triangles' with finite coordinates)
    const int sx0 = static_cast<int>(bits(s.scissor, 0, 11)), sx1 = static_cast<int>(bits(s.scissor, 16, 11));
    const int sy0 = static_cast<int>(bits(s.scissor, 32, 11)), sy1 = static_cast<int>(bits(s.scissor, 48, 11));
    auto finite = [](const gs::Vertex* v, std::size_t n) {
        for (std::size_t i = 0; i < n; ++i)
            if (!std::isfinite(v[i].x) || !std::isfinite(v[i].y)) return false;
        return true;
    };
    float minx = 1e30f, maxx = -1e30f, miny = 1e30f, maxy = -1e30f;
    if (tie || tfrag || p.clip) {  // (anywhere inside the scissor)
        minx = static_cast<float>(sx0), maxx = static_cast<float>(sx1), miny = static_cast<float>(sy0), maxy = static_cast<float>(sy1);
    }
    for (std::size_t t = 0; t + need <= p.v.size() && !p.clip; t += need) {
        if (!finite(&p.v[t], need)) continue;
        for (std::size_t i = t; i < t + need; ++i) {
            minx = std::min(minx, p.v[i].x);
            maxx = std::max(maxx, p.v[i].x);
            miny = std::min(miny, p.v[i].y);
            maxy = std::max(maxy, p.v[i].y);
        }
        if (!run) break;
    }
    if (!(minx <= maxx && miny <= maxy)) return;
    const int bx0 = std::max({sx0, 0, static_cast<int>(std::floor(minx))}), bx1 = std::min({sx1, static_cast<int>(fbw * 64) - 1, static_cast<int>(std::ceil(maxx))});
    const int by0 = std::max({sy0, 0, static_cast<int>(std::floor(miny))}), by1 = std::min({sy1, static_cast<int>(kRtRows) - 1, static_cast<int>(std::ceil(maxy))});
    if (bx0 > bx1 || by0 > by1) return;

    Rt* rt = target(gs, fbp, fbw, fpsm, static_cast<std::uint32_t>(by1) + 1);
    if (rt == nullptr) return;
    // (the MRP's frame, docs/mrp-frame.md: every primitive of a frame buffer the display shows goes into the MRP's target for it --
    // the 3D (the VU programs' and the records') with its own depth, from Q = 1 / w (a moby's: num / w); the 2D over it, untested)
    if (mrp_ && (tie || p.vu || p.clip)) mrp_3d_fbps_.insert(fbp);
    const bool mrp_draw = mrp_ && (mrp_shown_fbps_.count(fbp) != 0 || mrp_3d_fbps_.count(fbp) != 0);
    const bool mrp_moby = tie ? p.tie->t->moby : (p.vu && (vu1::program_hash(p.vu_start >> 12) == kMobyProgram || vu1::program_hash(p.vu_start >> 12) == kMobyClipProgram));
    const bool mrp_3d = mrp_draw && (tie || p.vu || p.clip);
    // (testing, RAC2_MRP_SKIP2D=<prim>/<fbp>,...: the EE's sprites of that PRIM into that frame buffer (hex) not drawn -- the game's
    // full-screen passes one at a time)
    static const std::vector<std::pair<std::uint32_t, std::uint32_t>> skip2d = [] {
        std::vector<std::pair<std::uint32_t, std::uint32_t>> v;
        const char* e = std::getenv("RAC2_MRP_SKIP2D");
        for (const char* q = e; q != nullptr && *q != 0;) {
            unsigned a = 0, b = 0;
            if (std::sscanf(q, "%x/%x", &a, &b) == 2) v.emplace_back(a, b);
            q = std::strchr(q, ',');
            if (q != nullptr) ++q;
        }
        return v;
    }();
    if (mrp_draw && !mrp_3d && p.type == 6)
        for (const auto& [sp, sf] : skip2d)
            if (bits(s.prim, 0, 11) == sp && fbp == sf) return;
    if (mrp_draw) {
        rt = mrp_target(*rt);
        if (rt == nullptr) return;
        ++st_mrp_draws_;
        if (tie && p.tie->t->moby && p.tie->num != 0) {
            float n;
            std::memcpy(&n, &p.tie->num, 4);
            if (std::isfinite(n) && n != 0.0f) mrp_num_ = n;
        }
    }
    const std::uint32_t zbp = bits(s.zbuf, 0, 9) * 32, zpsm = bits(s.zbuf, 24, 4);
    const bool zmsk = bits(s.zbuf, 32, 1) != 0;

    DrawKey k;
    std::memset(&k, 0, sizeof k);
    Push& pu = k.push;
    pu.target[0] = 2.0f / static_cast<float>(fbw * 64);
    pu.target[1] = 2.0f / static_cast<float>(kRtRows);
    pu.target[2] = zpsm == 0 ? 4294967295.0f : zpsm == 1 ? 16777215.0f : 65535.0f;
    k.set = dummy_.set;

    // the texture
    bool cells = false;  // (the MRP's 2D: its triangles' texels each in their own rectangle -- a glyph's quad: below)
    std::shared_ptr<const gs::TexImage> redecoded;
    bool fetch = false;  // read from the target being drawn, pixel by pixel
    bool direct = false;  // (the MRP's) read from another target's own image, not its copy
    const gs::TexImage* arange_img = nullptr;  // the texture whose alpha bounds the fragments' (a decode; mipmapped: its levels too)
    bool arange_mip = false;
    if (tme_reg) {
        const std::uint64_t tex0 = s.tex0;
        const std::uint32_t tbp = bits(tex0, 0, 14), tbw = bits(tex0, 14, 6), tpsm = bits(tex0, 20, 6);
        const int tw = 1 << std::min(10u, bits(tex0, 26, 4)), th = 1 << std::min(10u, bits(tex0, 30, 4));
        // (the MRP's sky: its own texture always, p.tex -- the asset's, or the decode of what the game changed --, not a target over its
        // memory: level 22's frame copy is drawn where its sky textures are uploaded)
        Rt* src = p.clip ? nullptr : mrp_source(rt_at(tbp * 256));
        // (a texture the replica left to the frame -- p.tex_frame, rc_gpu.cpp's tex_frame --: read from the target's image even in rows
        // the GPU did not draw, which hold the memory's bytes, mem_)
        if (src != nullptr && !tex_drawn(gs, *src, tbp, tbw, tpsm, tw, th) && !p.tex_frame) src = nullptr;
        const gs::TexImage* img = p.tex.get();
        bool from_rt = false;
        if (src != nullptr) {
            const bool one_page = tw <= 64 && th <= 32;  // (a texture inside one page: TBW does not matter)
            const std::uint32_t cbp = bits(tex0, 37, 14), cpsm = bits(tex0, 51, 4);
            Rt* clut_rt = tpsm == 0x13 ? rt_at(cbp * 256) : nullptr;
            // (a CLUT inside a target, in rows the GPU did not draw: the local memory's is current)
            // (a CLUT inside a target, in rows the GPU did not draw or the memory's since -- an upload's, applied: the local memory's
            // is current)
            if (clut_rt != nullptr && clut_rt->gpu_dirty) {
                const std::uint32_t lo = cbp * 256 - clut_rt->lo(), hi = lo + (cpsm == CT32 ? 1024u : 512u);
                const std::uint32_t row_bytes = std::max(1u, clut_rt->fbw) * 8192, pr = clut_rt->page_rows();
                const std::uint32_t y0 = lo / row_bytes * pr, y1 = ((hi - 1) / row_bytes + 1) * pr;
                if (y1 > clut_rt->gd_lo && y0 < clut_rt->gd_hi && clut_rt->pend_hi > clut_rt->pend_lo && y0 >= clut_rt->pend_lo &&
                    y1 <= clut_rt->pend_hi) {
                    flush_batch();
                    end_rendering();
                    apply_pending(gs, *clut_rt);
                }
                if (!clut_rt->gpu_dirty || y1 <= clut_rt->gd_lo || y0 >= clut_rt->gd_hi) clut_rt = nullptr;
            }
            // a 16-bit texture inside a 16-bit frame of the same layout: the frame's copy read with the format's conversion (5 bits a
            // channel, alpha from TEXA by bit 15) -- no download
            const bool sixteen = is16(tpsm) && tpsm == src->psm && (tpsm == CT16 || tpsm == CT16S) && !no_rt16_ &&
                                 (tbw == src->fbw || (tw <= 64 && th <= 64)) && (tbp - src->fbp) % 32 == 0 &&
                                 // (all of it inside the target: rows past it are other memory)
                                 (tbp - src->fbp) / 32 % std::max(1u, src->fbw) * 64 + static_cast<std::uint32_t>(tw) <= std::max(1u, src->fbw) * 64 &&
                                 (tbp - src->fbp) / 32 / std::max(1u, src->fbw) * 64 + static_cast<std::uint32_t>(th) <= src->rows;
            if (sixteen || (is32(tpsm) && is32(src->psm) && (tbw == src->fbw || one_page) && (tbp - src->fbp) % 32 == 0)) {
                if (tfrag) {  // (a tfrag group: no vertices here to bound the texels it samples -- its triangles made here)
                    ++tfrag_.st_cpu_why_[0];
                    draw_tfrag_cpu(gs, p);
                    return;
                }
                if (tie) {  // (a tie group, the world drawn natively: the same)
                    ++st_tie_cpu_why_[p.tie != nullptr && p.tie->t != nullptr && p.tie->t->moby ? 1 : 0][0];
                    draw_tie_cpu(gs, p);
                    return;
                }
                from_rt = true;
                const std::uint32_t page = (tbp - src->fbp) / 32;
                const std::uint32_t page_h = sixteen ? 64 : 32;
                {
                    // the texels the primitive may sample (all of the texture when they leave it: a wrap mode then decides)
                    const bool fst_t = bits(s.prim, 8, 1) != 0;
                    float u0 = 1e30f, v0 = 1e30f, u1 = -1e30f, v1 = -1e30f;
                    bool whole = false;
                    for (std::size_t i = 0; i < p.v.size() && (i < 3 || p.type == 3); ++i) {  // (a run: all its triangles')
                        float u, v;
                        if (fst_t) {
                            u = p.v[i].u;
                            v = p.v[i].v;
                        } else {
                            if (!(p.v[i].q > 0.0f)) { whole = true; break; }
                            u = p.v[i].s / p.v[i].q * static_cast<float>(tw);
                            v = p.v[i].t / p.v[i].q * static_cast<float>(th);
                        }
                        if (!std::isfinite(u) || !std::isfinite(v)) { whole = true; break; }
                        u0 = std::min(u0, u); u1 = std::max(u1, u);
                        v0 = std::min(v0, v); v1 = std::max(v1, v);
                    }
                    int x0 = 0, y0 = 0, x1 = tw, y1 = th;
                    if (!whole && u0 >= 0.0f && v0 >= 0.0f && u1 <= static_cast<float>(tw) && v1 <= static_cast<float>(th)) {
                        x0 = std::max(0, static_cast<int>(std::floor(u0)) - 1);
                        y0 = std::max(0, static_cast<int>(std::floor(v0)) - 1);
                        x1 = std::min(tw, static_cast<int>(std::ceil(u1)) + 1);
                        y1 = std::min(th, static_cast<int>(std::ceil(v1)) + 1);
                    }
                    const int ox = static_cast<int>(page % std::max(1u, src->fbw) * 64), oy = static_cast<int>(page / std::max(1u, src->fbw) * page_h);
                    // each pixel sampling its own texel (texel = pixel, as an effect that reworks the frame in place): the shader reads
                    // the target's pixel itself -- no copy, and each primitive sees what the previous ones drew there, as on the GS
                    if (src == rt && !sixteen && fetch_frag_ != VK_NULL_HANDLE && !whole && p.v.size() >= 3) {
                        bool same = true;
                        for (std::size_t i = 0; i < 3 && same; ++i) {
                            const float u = fst_t ? p.v[i].u : p.v[i].s / p.v[i].q * static_cast<float>(tw);
                            const float v = fst_t ? p.v[i].v : p.v[i].t / p.v[i].q * static_cast<float>(th);
                            same = std::fabs(u + static_cast<float>(ox) - p.v[i].x) <= 0.75f && std::fabs(v + static_cast<float>(oy) - p.v[i].y) <= 0.75f;
                        }
                        fetch = same;
                    }
                    if (fetch) ++st_fetches_;
                    // (the MRP's 2D: an in-place pass's strips after the first read the copy made for the first -- on the GS each strip's
                    // edge reads a texel the strip before rewrote: at the window's resolution, seams every strip)
                    const std::uint64_t pass_key = s.tex0 ^ (s.alpha * 0x9e3779b97f4a7c15ull) ^ (s.tex1 << 7) ^ (static_cast<std::uint64_t>(bits(s.prim, 0, 11)) << 52);
                    const bool pass_on = mrp_draw && !mrp_3d && src == rt && !fetch && p.type == 6 && mrp_pass_rt_ == rt && mrp_pass_key_ == pass_key;
                    // (the MRP's: a target read by a primitive drawn into another -- the 3D copied onto the shown buffer -- is read from its
                    // own image, made a texture until it is next drawn, not from a copy of it made first: the copy is only for a target that
                    // reads itself. RAC2_MRP_READ_COPY=1: the copy always, testing)
                    static const bool read_copy = [] {
                        const char* e = std::getenv("RAC2_MRP_READ_COPY");
                        return e != nullptr && std::atoi(e) != 0;
                    }();
                    direct = mrp_draw && src != rt && src->sx > 0 && !fetch && !read_copy && src->color.set != VK_NULL_HANDLE;
                    if (direct) {
                        if (src->color.layout != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL || src->pend_hi > src->pend_lo) {
                            flush_batch();
                            end_rendering();
                            apply_pending(gs, *src);
                            to_layout(cmd_, src->color, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                        }
                    } else if (!fetch && !pass_on) {
                        refresh_copy(gs, *src, x0 + ox, y0 + oy, x1 + ox, y1 + oy);
                    }
                    if (mrp_draw && !mrp_3d && src == rt && !fetch && p.type == 6) {
                        mrp_pass_key_ = pass_key;
                        mrp_pass_rt_ = rt;
                        mrp_pass_kept_ = true;
                    }
                    // (the MRP's 2D: a sprite copying one MRP target onto another, a texel a pixel across and a stretch down -- the
                    // 3D's rows onto the display's --: the source drawn that much taller from its next frame on, the copy 1:1)
                    if (mrp_draw && !mrp_3d && src != rt && src->sx > 0 && p.type == 6 && fst_t && p.v.size() >= 2) {
                        const float dx = p.v[1].x - p.v[0].x, dy = p.v[1].y - p.v[0].y;
                        const float rx = dx != 0.0f ? (p.v[1].u - p.v[0].u) / dx : 0.0f, ry = dy != 0.0f ? (p.v[1].v - p.v[0].v) / dy : 0.0f;
                        auto ms = mrp_targets_.find(src->fbp);
                        auto md = mrp_targets_.find(rt->fbp);
                        if (ms != mrp_targets_.end() && md != mrp_targets_.end() && std::fabs(rx - 1.0f) < 0.01f && ry > 0.75f && ry < 0.99f &&
                            std::fabs(dy) >= 128.0f) {
                            const float ky = std::round(md->second.ky / ry * 1000.0f) / 1000.0f;
                            if (ky != ms->second.ky) {
                                std::fprintf(stderr, "[mrp] the buffer at block %x copied onto %x stretched by %.4f: drawn %.3f times taller\n", src->fbp, rt->fbp,
                                             1.0f / ry, ky);
                                ms->second.ky = ky;
                            }
                        }
                    }
                }
                k.set = fetch || direct ? src->color.set : src->copy.set;
                k.pad = fetch ? 1u : 0u;
                pu.toff[0] = static_cast<std::int32_t>(page % std::max(1u, src->fbw) * 64);
                pu.toff[1] = static_cast<std::int32_t>(page / std::max(1u, src->fbw) * page_h);
                pu.toff[2] = std::bit_cast<std::int32_t>(rt_sx(*src));
                pu.toff[3] = std::bit_cast<std::int32_t>(rt_sy(*src));
                if (tpsm == CT24) pu.flags |= 1u << 20;
                if (sixteen) pu.flags |= 1u << 24;
                pu.texa = bits(s.texa, 0, 8) | (bits(s.texa, 15, 1) << 8) | (bits(s.texa, 32, 8) << 16);
                pu.tsize[0] = tw;
                pu.tsize[1] = th;
            } else if (pal_ok_ && tpsm == 0x13 && (is32(src->psm) || (src->psm == CT16 && !no_rt16_)) && (clut_rt == nullptr || !clut_rt->gpu_dirty) &&
                       (cpsm == CT32 || cpsm == CT16 || cpsm == CT16S) && t8_inside(*src, tbp, tbw, tw, th)) {
                // a T8 texture inside a 32-bit or CT16 frame (its bytes the frame's pixels' channels / halves), from any block: the shader
                // finds each texel's byte in the frame's copy and its colour in the CLUT (read from the local memory: the GPU did not draw it),
                // no download
                from_rt = true;
                const bool f16 = src->psm == CT16;
                const std::uint32_t rel = tbp - src->fbp, ppr8 = std::max(1u, tbw / 2), fbw = std::max(1u, src->fbw), page_h = f16 ? 64 : 32;
                const std::uint32_t pages = ((static_cast<std::uint32_t>(th) + 63) / 64 - 1) * ppr8 + (static_cast<std::uint32_t>(tw) + 127) / 128;
                const std::uint32_t first = rel / 32, last = (rel * 256 + pages * 8192 - 1) / 8192;
                refresh_copy(gs, *src, 0, static_cast<int>(first / fbw * page_h), static_cast<int>(fbw * 64), static_cast<int>((last / fbw + 1) * page_h));
                std::array<std::uint32_t, 256>& pal = t8_pal_;
                const std::uint32_t ta0 = bits(s.texa, 0, 8), aem = bits(s.texa, 15, 1), ta1 = bits(s.texa, 32, 8);
                // (the last CLUT kept while the local memory and its key are the same: a frame reads one CLUT for many primitives)
                const std::array<std::uint64_t, 3> pal_key = {gs.generation(), (static_cast<std::uint64_t>(cbp) << 32) | cpsm,
                                                              cpsm == CT32 ? 0 : ta0 | aem << 8 | ta1 << 16 | 1ull << 32};
                const bool pal_same = pal_key == t8_pal_key_;
                t8_pal_key_ = pal_key;
                if (gs::g_race_check != nullptr && !pal_same) gs::g_race_check(cbp * 256, cbp * 256 + 1024, false, "t8 clut");
                for (std::uint32_t raw = 0; raw < 256 && !pal_same; ++raw) {
                    const std::uint32_t j = (raw & 0xe7) | ((raw & 0x08) << 1) | ((raw & 0x10) >> 1), cx = j & 0xf, cy = j >> 4;
                    if (cpsm == CT32) {
                        pal[raw] = gs.read_pixel_untracked(CT32, cbp, 1, cx, cy);
                    } else {
                        const std::uint32_t v = gs.read_pixel_untracked(cpsm, cbp, 1, cx, cy);
                        std::uint32_t a = (v & 0x8000) ? ta1 : ta0;
                        if (aem && (v & 0x7fff) == 0 && !(v & 0x8000)) a = 0;
                        pal[raw] = ((v & 0x1f) << 3) | (((v >> 5) & 0x1f) << 11) | (((v >> 10) & 0x1f) << 19) | (a << 24);
                    }
                }
                if (pals_.empty() || pals_.back() != pal) pals_.push_back(pal);
                k.set = src->copy.set;
                k.pad = static_cast<std::uint32_t>(pals_.size()) << 2;
                pu.flags |= 1u << 21;
                if (f16) pu.flags |= 1u << 25;
                pu.t8 = ppr8 | (fbw << 8) | (rel << 16);
                pu.toff[2] = std::bit_cast<std::int32_t>(rt_sx(*src));
                pu.toff[3] = std::bit_cast<std::int32_t>(rt_sy(*src));
                pu.tsize[0] = tw;
                pu.tsize[1] = th;
                ++st_t8_;
            } else if (src->gpu_dirty && !(src->psm == CT24 && (tpsm == 0x1b || tpsm == 0x24 || tpsm == 0x2c)) &&
                       !(mrp_ && (mrp_shown_fbps_.count(src->fbp) != 0 || mrp_3d_fbps_.count(src->fbp) != 0))) {
                // (not a frame buffer the MRP draws: the replica's pixels there are not the picture's -- its 3D is the MRP's
                // -- and a download waits for the whole GPU; the local memory's are read as they are)
                // another format: the replica decodes it from the target's pixels (not the 8H / 4HL / 4HH textures inside a 24-bit frame: they
                // live in its upper byte, which the GPU never writes, so the replica's copy is already right)
                if (std::getenv("RAC2_GPU_STATS") != nullptr) {
                    static std::set<std::uint64_t> seen;
                    const std::uint64_t key = (static_cast<std::uint64_t>(tbp) << 32) | (tpsm << 24) | (tbw << 16) | (src->psm << 8) | src->fbw;
                    if (seen.insert(key).second)
                        std::fprintf(stderr, "[gs-vk] texture at block %x (psm %x, %u wide, %dx%d) inside the target at block %x (psm %x, %u wide): downloaded (clut %x psm %x%s)\n", tbp, tpsm,
                                     tbw * 64, tw, th, src->fbp, src->psm, src->fbw * 64, cbp, cpsm, clut_rt != nullptr && clut_rt->gpu_dirty ? ", in a drawn target" : "");
                }
                {
                    // only the target's pages the texture lies in (its pages in its own format, from its first block)
                    const bool t32 = tpsm == CT32 || tpsm == CT24 || tpsm == 0x1b || tpsm == 0x24 || tpsm == 0x2c;
                    const bool t16 = tpsm == CT16 || tpsm == 0xa || tpsm == 0x30 || tpsm == 0x31 || tpsm == 0x32 || tpsm == 0x3a;
                    const std::uint32_t pw = t32 || t16 ? 64 : 128, ph = t32 ? 32 : t16 ? 64 : tpsm == 0x14 ? 128 : 64;
                    const std::uint32_t ppr = std::max(1u, tbw * 64 / pw);
                    const std::uint32_t lo = tbp * 256 - src->fbp * 256;
                    const std::uint32_t hi = lo + (((static_cast<std::uint32_t>(th) + ph - 1) / ph - 1) * ppr + (static_cast<std::uint32_t>(tw) + pw - 1) / pw) * 8192 + 8192;
                    const std::uint32_t sppr = std::max(1u, src->fbw);
                    download(gs, *src, lo / 8192 / sppr * src->page_rows(), (hi / 8192 / sppr + 1) * src->page_rows());
                }
                {
                    MemLock lock(mem_mu_);
                    if (gs::g_race_check != nullptr) race_tex(tex0, "redecode");
                    redecoded = gs.texture_at_kick(tex0, s.texa);
                }
                img = redecoded.get();
            }
        }
        if (p.tex_frame && !from_rt && redecoded == nullptr) {
            // (left to a frame this side does not hold as such -- a target its GS stage knew of and this one never made, or made in
            // another format: decoded here, a read of the memory the GS stage did not keep for it)
            if (st_frame_decodes_++ < 4)
                std::fprintf(stderr, "[gs-vk] a texture left to the frame decoded at the draw (tex0 %llx, target %s)\n", static_cast<unsigned long long>(tex0),
                             src != nullptr ? "of another layout" : "none");
            MemLock lock(mem_mu_);
            redecoded = gs.texture_at_kick(tex0, s.texa);
            img = redecoded.get();
        }
        if (!from_rt && redecoded == nullptr) {
            // a texture that starts outside the targets but runs into one the GPU drew (a T8 texture over a 16-bit render:
            // its pixels as indices): those rows downloaded first, then decoded again
            const bool t32 = tpsm == CT32 || tpsm == CT24 || tpsm == 0x1b || tpsm == 0x24 || tpsm == 0x2c;
            const bool t16 = tpsm == CT16 || tpsm == 0xa || tpsm == 0x30 || tpsm == 0x31 || tpsm == 0x32 || tpsm == 0x3a;
            const std::uint32_t pw = t32 || t16 ? 64 : 128, ph = t32 ? 32 : t16 ? 64 : tpsm == 0x14 ? 128 : 64;
            const std::uint32_t ppr = std::max(1u, tbw * 64 / pw);
            const std::uint32_t lo = tbp * 256;
            const std::uint32_t hi = lo + ((static_cast<std::uint32_t>(th) + ph - 1) / ph - 1) * ppr * 8192 +
                                     std::max(ppr, (static_cast<std::uint32_t>(tw) + pw - 1) / pw) * 8192;
            bool any = false;
            for (auto& r : rts_) {
                Rt& rt2 = *r;
                if (!rt2.gpu_dirty || rt2.rows == 0 || rt2.lo() >= hi || rt2.hi() <= lo) continue;
                if (rt2.psm == CT24 && (tpsm == 0x1b || tpsm == 0x24 || tpsm == 0x2c)) continue;  // (the upper byte: never the GPU's)
                const std::uint32_t row_bytes = std::max(1u, rt2.fbw) * 8192, pr = rt2.page_rows();
                std::uint32_t y0 = (std::max(lo, rt2.lo()) - rt2.lo()) / row_bytes * pr;
                std::uint32_t y1 = (std::min(hi, rt2.hi()) - rt2.lo() + row_bytes - 1) / row_bytes * pr;
                if (y1 <= rt2.gd_lo || y0 >= rt2.gd_hi) continue;  // (rows the GPU did not draw)
                // the target's rows the texture's blocks (and its CLUT's) are in, exactly: the page span above also holds
                // blocks a narrow texture does not use
                {
                    const std::uint32_t bwp = t32 ? 8 : t16 || tpsm == 0x13 ? 16 : 32, bhp = t32 || t16 ? 8 : 16;
                    std::uint32_t r0 = 0xffffffffu, r1 = 0;
                    auto note = [&](std::uint32_t a) {
                        if (a < rt2.lo() || a >= rt2.hi()) return;
                        const std::uint32_t r = (a - rt2.lo()) / row_bytes * pr;
                        r0 = std::min(r0, r);
                        r1 = std::max(r1, r + pr);
                    };
                    const std::uint32_t nbx = (static_cast<std::uint32_t>(tw) + bwp - 1) / bwp, nby = (static_cast<std::uint32_t>(th) + bhp - 1) / bhp;
                    for (std::uint32_t by = 0; by < nby; ++by)
                        for (std::uint32_t bx = 0; bx < nbx; ++bx) {
                            const std::uint32_t x = bx * bwp, y = by * bhp;
                            std::uint32_t a;
                            if (t32) a = gs::Gs::addr32(tbp, tbw, x, y);
                            else if (t16) a = gs::Gs::addr16(tbp, tbw, x, y, tpsm == 0xa || tpsm == 0x3a);
                            else if (tpsm == 0x13) a = gs::Gs::addr8(tbp, tbw, x, y);
                            else a = gs::Gs::addr4(tbp, tbw, x, y) >> 1;
                            note(a & ~255u);
                        }
                    if (tpsm == 0x13 || tpsm == 0x14 || tpsm == 0x1b || tpsm == 0x24 || tpsm == 0x2c) {
                        const std::uint32_t cb = bits(tex0, 37, 14) * 256;
                        for (std::uint32_t k = 0; k < 4; ++k) note(cb + k * 256);
                    }
                    if (r1 <= r0) continue;
                    y0 = std::max(y0, r0);
                    y1 = std::min(y1, r1);
                    if (y1 <= y0) continue;
                    // rows an upload rewrote since (applied now): the memory's
                    if (rt2.pend_hi > rt2.pend_lo && y0 >= rt2.pend_lo && y1 <= rt2.pend_hi) {
                        flush_batch();
                        end_rendering();
                        apply_pending(gs, rt2);
                    }
                    if (!rt2.gpu_dirty || y1 <= rt2.gd_lo || y0 >= rt2.gd_hi) continue;
                }
                if (stats_) {
                    static int n = 0;
                    if (n++ % 50 == 0)
                        std::fprintf(stderr, "[gs-vk] texture at block %x (psm %x, %u wide, %dx%d, clut %x) runs into the target at block %x (psm %x): rows %u..%u downloaded\n", tbp, tpsm, tbw * 64, tw, th,
                                     bits(tex0, 37, 14), rt2.fbp, rt2.psm, y0, y1);
                }
                download(gs, rt2, y0, y1);
                any = true;
            }
            if (any) {
                {
                    MemLock lock(mem_mu_);
                    if (gs::g_race_check != nullptr) race_tex(tex0, "redecode");
                    redecoded = gs.texture_at_kick(tex0, s.texa);
                }
                img = redecoded.get();
            }
        }
        // mipmapped (TEX1 MXL > 0, MMIN 2..5): the levels the pixels may pick in one image (mip_atlas)
        static const bool no_mip_env = std::getenv("RAC2_NO_MIP") != nullptr;
        const bool no_mip = no_mip_env || g_tex_detail.load(std::memory_order_relaxed) >= 1;  // (the debug tools' texture detail)
        const std::uint32_t mmin_m = bits(s.tex1, 6, 3), mxl_m = std::min(bits(s.tex1, 2, 3), 3u);
        const bool mipped = !from_rt && !no_mip && img == p.tex.get() && mxl_m != 0 && mmin_m >= 2 && mmin_m <= 5 && bits(s.prim, 8, 1) == 0;
        bool atlas = false;
        bool full_tex = false;
        std::uint32_t full_tex_more = 0;
        int full_tex_mip = 0;
        if (!from_rt) {
            Image* ti = nullptr;
            // (a tfrag group: the levels a whole record's vertices may pick -- its full texture first, the level from the screen)
            const bool full_first = tfrag && mrp_3d && mrp_full();
            if (mipped && p.mip_n > 0 && !full_first) {
                std::uint32_t aw, ah;
                ti = mip_atlas(p, aw, ah);
                atlas = ti != nullptr;
            }
            // (the MRP's 3D: the exported texture, every mip, in place of the GS's decode -- a T8 / 8H one with a CT32 CLUT, by
            // its content; not with REGION_REPEAT's masks, nor with UV coordinates)
            std::uint32_t full_w = 0, full_h = 0, full_more = 0;
            int full_mip = 0;
            static const bool no_full = std::getenv("RAC2_MRP_NO_FULL") != nullptr;  // (testing: the screen's mip without the exported textures)
            if (ti == nullptr && img != nullptr && mrp_3d && mrp_assets_ && mrp_full() && !no_full && (tpsm == 0x13 || tpsm == 0x1b) &&
                bits(tex0, 51, 4) == 0 && bits(tex0, 55, 1) == 0 && bits(s.prim, 8, 1) == 0 && bits(s.clamp, 0, 2) != 3 && bits(s.clamp, 2, 2) != 3) {
                // (the world drawn natively: a tie's or shrub's group's texture its class's, world_assets.h)
                std::uint64_t cls_id = 0;
                const formats::Texture* cls = tie && p.tie->t != nullptr && !p.tie->t->moby && mrp::world_native_on() && img == p.tex.get()
                                                  ? mrp::world_group_texture(*p.tie->t, p.tie_group, cls_id) : nullptr;
                ti = mrp_full_texture(*img, full_w, full_h, full_more, full_mip, cls, cls_id);
                if (ti != nullptr) ++st_mrp_full_;
                else ++st_mrp_gs_tex_;
            }
            if (ti == nullptr && full_first && mipped && p.mip_n > 0) {
                std::uint32_t aw, ah;
                ti = mip_atlas(p, aw, ah);
                atlas = ti != nullptr;
            }
            if (ti == nullptr && img != nullptr) ti = texture(*img);
            if (ti == nullptr) return;
            arange_img = img;
            arange_mip = mipped;
            k.set = ti->set;
            pu.toff[2] = pu.toff[3] = std::bit_cast<std::int32_t>(1.0f);
            pu.tsize[0] = img->w;
            pu.tsize[1] = img->h;
            if (full_w != 0) {
                pu.tsize[0] = static_cast<std::int32_t>(full_w);
                pu.tsize[1] = static_cast<std::int32_t>(full_h);
                full_tex = true;
                full_tex_drawn = true;
                full_tex_more = full_more;
                full_tex_mip = full_mip;
            }
        }
        pu.tsize[2] = static_cast<std::int32_t>(bits(s.clamp, 0, 2));
        pu.tsize[3] = static_cast<std::int32_t>(bits(s.clamp, 2, 2));
        pu.region[0] = static_cast<std::int32_t>(bits(s.clamp, 4, 10)) << full_tex_mip;
        pu.region[1] = static_cast<std::int32_t>(bits(s.clamp, 14, 10)) << full_tex_mip;
        pu.region[2] = static_cast<std::int32_t>(bits(s.clamp, 24, 10)) << full_tex_mip;
        pu.region[3] = static_cast<std::int32_t>(bits(s.clamp, 34, 10)) << full_tex_mip;
        // (the MRP's 2D, rac1-native's glyph cells, its issue #76: a sprite's texels -- a font's glyph, a HUD element's piece of its
        // atlas -- sampled only inside its own rectangle. The GS drew them 1:1, at its texels' centres; scaled up, the bilinear's outer
        // half texel took in the neighbours' edges in the texture: specks above and under the letters. Not a frame's copy, nor a
        // rectangle that leaves the texture or wraps)
        static const bool no_cells = std::getenv("RAC2_MRP_GLYPH_CELLS") != nullptr && std::atoi(std::getenv("RAC2_MRP_GLYPH_CELLS")) == 0;
        cells = mrp_ && mrp_2d_rac1_ && !mrp_3d && !p.vu && !from_rt && !fetch && full_tex_mip == 0 && !no_cells && pu.tsize[2] <= 1 && pu.tsize[3] <= 1;
        if (cells && p.type == 6 && p.v.size() >= 2) {
            const bool fst_c = bits(s.prim, 8, 1) != 0;
            float u[2], v[2];
            bool ok = true;
            for (int i = 0; i < 2 && ok; ++i) {
                if (fst_c) {
                    u[i] = p.v[static_cast<std::size_t>(i)].u, v[i] = p.v[static_cast<std::size_t>(i)].v;
                } else {
                    const float q = p.v[static_cast<std::size_t>(i)].q;
                    ok = q > 0.0f;
                    u[i] = p.v[static_cast<std::size_t>(i)].s / q * static_cast<float>(pu.tsize[0]);
                    v[i] = p.v[static_cast<std::size_t>(i)].t / q * static_cast<float>(pu.tsize[1]);
                }
                ok = ok && std::isfinite(u[i]) && std::isfinite(v[i]);
            }
            if (ok) {
                const int x0 = static_cast<int>(std::floor(std::min(u[0], u[1]) + 0.001f)), x1 = static_cast<int>(std::ceil(std::max(u[0], u[1]) - 0.001f)) - 1;
                const int y0 = static_cast<int>(std::floor(std::min(v[0], v[1]) + 0.001f)), y1 = static_cast<int>(std::ceil(std::max(v[0], v[1]) - 0.001f)) - 1;
                if (x0 >= 0 && y0 >= 0 && x1 >= x0 && y1 >= y0 && x1 < pu.tsize[0] && y1 < pu.tsize[1] && pu.tsize[2] <= 1 && pu.tsize[3] <= 1) {
                    pu.tsize[2] = pu.tsize[3] = 2;
                    pu.region[0] = x0, pu.region[1] = x1, pu.region[2] = y0, pu.region[3] = y1;
                }
            }
        }
        pu.flags |= 1u;
        if (bits(s.prim, 8, 1) != 0) pu.flags |= 2u;
        pu.flags |= bits(tex0, 35, 2) << 2;
        if (bits(tex0, 34, 1) != 0) pu.flags |= 16u;
        // TEX1's filters (bilinear; no mipmaps: the base level's filter); not the textures read pixel by pixel (a T8 one
        // inside a frame too: the shader's bilinear reads its four texels through the CLUT, as the GS)
        static const bool nearest_env = std::getenv("RAC2_NEAREST") != nullptr;
        const bool nearest = nearest_env || g_tex_detail.load(std::memory_order_relaxed) >= 2;
        const std::uint64_t t1 = s.tex1;
        const std::uint32_t mmag = bits(t1, 5, 1), mmin = bits(t1, 6, 3);
        const std::uint32_t min_lin = mmin == 1 || mmin == 4 || mmin == 5 ? 1u : 0u;
        if (!nearest && (mmag | min_lin) != 0 && !fetch)
            pu.filter = 1u | (mmag << 1) | (min_lin << 2) | (bits(t1, 0, 1) << 3) | (bits(t1, 19, 2) << 4) | (bits(t1, 32, 12) << 8);
        if (full_tex) {  // (the MRP's full texture: bilinear, every level, two blended; the level from the screen)
            pu.filter = 1u | 2u | 4u;
            pu.mip = full_tex_more != 0 ? 128u | full_tex_more | 16u | (full_tex_more << 5) : 0u;
        } else if (mipped) {
            pu.mip = 128u | (atlas ? static_cast<std::uint32_t>(p.mip_n & 3) : 0u) | (static_cast<std::uint32_t>(p.mip_lo & 3) << 2) |
                     ((mmin_m == 3 || mmin_m == 5) ? 16u : 0u) | (mxl_m << 5);
            if (pu.filter == 0) pu.filter = (bits(t1, 0, 1) << 3) | (bits(t1, 19, 2) << 4) | (bits(t1, 32, 12) << 8);  // (the LOD's terms)
        }
    }
    if (bits(s.prim, 5, 1) != 0) {
        pu.flags |= 32u;
        pu.fogcol = bits(s.fogcol, 0, 24);
    }
    if (bits(s.fba, 0, 1) != 0) pu.flags |= 1u << 19;

    // the alpha test (for the MRP's sky with AFAIL 1 / 3, the depth is already sky_depth and the target is 24-bit: both halves
    // write the same RGB, so one pass without the test draws each shell in triangle order)
    const bool ate = bits(s.test, 0, 1) != 0;
    const std::uint32_t atst = bits(s.test, 1, 3), aref = bits(s.test, 4, 8), afail = bits(s.test, 12, 2);
    static const bool sky_two = std::getenv("RAC2_MRP_SKY_TWO") != nullptr && std::atoi(std::getenv("RAC2_MRP_SKY_TWO")) != 0;
    const bool ate_on = ate && atst != 1 && !(p.clip && !sky_two && atst != 0 && (afail == 1 || afail == 3));
    bool two = false;
    if (ate_on) {
        pu.flags |= 64u | (atst << 7) | (aref << 10);
        two = afail != 0;
    }
    // the destination alpha test: the shader reads the target's pixel (local read) and drops those whose alpha's top bit is not DATM
    // (gs_fetch.frag untextured or reading its target; gs_dst.frag with any other texture)
    bool dstread = false;
    if (bits(s.test, 14, 1) != 0) {
        const bool tme_on = (pu.flags & 1u) != 0;
        if (fetch_frag_ != VK_NULL_HANDLE && fpsm == CT32 && (!tme_on || fetch || dst_frag_ != VK_NULL_HANDLE)) {
            if (fetch) {
                // (the target is the texture already: gs_fetch.frag reads both)
            } else if (!tme_on) {
                fetch = true;
                k.set = rt->color.set;
                k.pad |= 1u;
                ++st_fetches_;
            } else {
                dstread = true;
            }
            pu.flags |= (1u << 22) | (bits(s.test, 15, 1) << 23);
        } else if (!warned_date_) {
            warned_date_ = true;
            std::fprintf(stderr, "[gs-vk] DATE (destination alpha test) is not drawn here (psm %x, textured %d)\n", fpsm, tme_on ? 1 : 0);
        }
    }

    // depth
    const bool zte = bits(s.test, 16, 1) != 0;
    const std::uint32_t ztst = bits(s.test, 17, 2);
    k.cmp = !zte ? VK_COMPARE_OP_ALWAYS
            : ztst == 0 ? VK_COMPARE_OP_NEVER
            : ztst == 1 ? VK_COMPARE_OP_ALWAYS
            : ztst == 2 ? VK_COMPARE_OP_GREATER_OR_EQUAL
                        : VK_COMPARE_OP_GREATER;
    k.dwrite = zte && !zmsk ? 1u : 0u;
    // (the MRP's frame) the EE's 3D -- its Z tested, GEQUAL / GREATER --: its Z through the last frame's fit to the MRP's depth;
    // the 2D over the 3D, as drawn
    // (and its Z clears: a Z written, its Z through the fit too)
    const bool mrp_eez = mrp_draw && !mrp_3d && zte && (ztst >= 2 || !zmsk) && mrp_zfit_;
    st_mrp_3d_ += mrp_3d ? 1 : 0;
    st_mrp_eez_ += mrp_eez ? 1 : 0;
    if (mrp_draw && !mrp_3d && !mrp_eez) {
        k.cmp = VK_COMPARE_OP_ALWAYS;
        k.dwrite = 0u;
    }
    // (the MRP's sky: drawn first, untested; the Z it writes -- the EE gives its vertices Z 0 -- as the EE's 3D's goes through the fit, so
    // that what lies past the far plane (Z below 0) stays behind it, as on the GS)
    float sky_depth = 0.0f;
    if (p.clip) {
        k.cmp = VK_COMPARE_OP_ALWAYS;
        k.dwrite = zte && !zmsk && mrp_zfit_ ? 1u : 0u;
        if (k.dwrite != 0u) sky_depth = std::clamp(static_cast<float>((0.0 - mrp_za_) * kMrpDepth / mrp_zb_), 0.0f, 1.0f);
    }
    // (testing, RAC2_MRP_PROGS=1: every 600 vsyncs, per VU1 program and records, the 3D's primitives, their depth test and write,
    // and how far their Q is from what their GS Z says through the tfrags' fit -- a program with another projection stands out)
    static const bool progs_stats = std::getenv("RAC2_MRP_PROGS") != nullptr;
    if (progs_stats && mrp_draw && !mrp_3d && p.type == 6 && p.v.size() >= 2) {  // (keys 3: the EE's 3D sprites, 4: the 2D's)
        ProgStat& ps = prog_stats_[mrp_eez ? 3 : 4];
        const float dx = std::fabs(p.v[1].x - p.v[0].x) * rt_sx(*rt), dy = std::fabs(p.v[1].y - p.v[0].y) * rt_sy(*rt);
        if (dx > 0.0f && dy > 0.0f) ++ps.sprites, ps.log_aspect += std::log(static_cast<double>(dx / dy));
    }
    if (progs_stats && mrp_3d && mrp_zfit_ && !p.v.empty()) {
        const std::uint64_t key = tie ? (p.tie->t->moby ? 2 : 1) : p.clip ? 5 : vu1::program_hash(p.vu_start >> 12);
        ProgStat& ps = prog_stats_[key];
        if (p.type == 6 && p.v.size() >= 2) {
            const float dx = std::fabs(p.v[1].x - p.v[0].x) * rt_sx(*rt), dy = std::fabs(p.v[1].y - p.v[0].y) * rt_sy(*rt);
            if (dx > 0.0f && dy > 0.0f) ++ps.sprites, ps.log_aspect += std::log(static_cast<double>(dx / dy));
        }
        ++ps.prims;
        ps.zte += zte;
        ps.zwrite += k.dwrite;
        for (const gs::Vertex& v : p.v) {
            if (!(v.q > 0.0f) || !std::isfinite(v.q)) continue;
            const double qz = (static_cast<double>(v.z) - mrp_za_) / mrp_zb_;  // (the Q the world's projection gives that Z)
            ps.ratio += qz > 0 ? static_cast<double>(v.q) / qz : 0.0;
            ++ps.verts;
        }
    }
    // (the fit's samples: the tfrags' vertices -- the terrain, the world's projection; Q = 1 / w)
    if (mrp_3d && !tie && p.type == 3 && bits(s.prim, 8, 1) == 0 && zte && vu1::program_hash(p.vu_start >> 12) == kTfragProgram)
        for (const gs::Vertex& v : p.v)
            if (v.q > 0.0f && std::isfinite(v.q)) {
                const double q = v.q, z = static_cast<double>(v.z);
                mrp_fit_[0] += 1;
                mrp_fit_[1] += q;
                mrp_fit_[2] += z;
                mrp_fit_[3] += q * q;
                mrp_fit_[4] += q * z;
            }

    // blending
    std::uint32_t mask = 15u;
    if (fpsm == CT24 || fpsm == Z24) mask &= ~8u;
    for (int i = 0; i < 4; ++i)
        if (((fbmsk >> (8 * i)) & 0xffu) == 0xffu) mask &= ~(1u << i);
    std::uint32_t pkey = 0;
    k.bconst = 0.0f;
    if (bits(s.prim, 6, 1) != 0) {
        const std::uint32_t a = bits(s.alpha, 0, 2), b = bits(s.alpha, 2, 2), c = bits(s.alpha, 4, 2), d = bits(s.alpha, 6, 2);
        const std::uint32_t fix = bits(s.alpha, 32, 8);
        const int ds = static_cast<int>(a == 0) - static_cast<int>(b == 0);
        const int dd = static_cast<int>(a == 1) - static_cast<int>(b == 1);
        const bool sd = d == 0, cd = d == 1;
        const bool neg_s = ds < 0 && !sd;
        VkBlendFactor f = VK_BLEND_FACTOR_SRC1_ALPHA, omf = VK_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA;
        if (c == 1 && (fpsm == CT24 || fpsm == Z24)) {  // a 24-bit frame has no alpha: Ad is 0x80 (1.0)
            f = VK_BLEND_FACTOR_ONE;
            omf = VK_BLEND_FACTOR_ZERO;
        } else if (c == 1 && fpsm == CT32 && (fetch || dst_frag_ != VK_NULL_HANDLE)) {  // Ad read by the shader (SRC1 its factor)
            dstread = dstread || !fetch;
        } else if (c == 1) {
            f = VK_BLEND_FACTOR_DST_ALPHA;
            omf = VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
            if (!warned_ad_) {
                warned_ad_ = true;
                std::fprintf(stderr, "[gs-vk] blending with C = Ad: approximated\n");
            }
        } else if (c == 2) {
            f = VK_BLEND_FACTOR_CONSTANT_ALPHA;
            omf = VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA;
            k.bconst = std::min(1.0f, static_cast<float>(fix) / 128.0f);
        }
        VkBlendFactor dst = VK_BLEND_FACTOR_ZERO;
        bool neg_d = false;
        if (dd == 0) dst = cd ? VK_BLEND_FACTOR_ONE : VK_BLEND_FACTOR_ZERO;
        else if (dd > 0) dst = cd ? VK_BLEND_FACTOR_ONE : f;  // (1 + C: as 1)
        else if (cd) dst = omf;
        else {
            dst = f;
            neg_d = true;
        }
        VkBlendOp op = VK_BLEND_OP_ADD;
        VkBlendFactor srcf = VK_BLEND_FACTOR_ONE;
        if (!neg_s && neg_d) op = VK_BLEND_OP_SUBTRACT;
        else if (neg_s && !neg_d) op = VK_BLEND_OP_REVERSE_SUBTRACT;
        else if (neg_s && neg_d) srcf = dst = VK_BLEND_FACTOR_ZERO;
        const bool ad_read = c == 1 && f == VK_BLEND_FACTOR_SRC1_ALPHA;
        pu.blend = 1u | ((c == 0 ? 0u : c == 2 ? 1u : ad_read ? 3u : 2u) << 1) | ((a == 0) ? 8u : 0u) | ((b == 0) ? 16u : 0u) | (sd ? 32u : 0u) |
                   (neg_s ? 64u : 0u) | (fix << 8);
        if (bits(s.pabe, 0, 1) != 0 && op == VK_BLEND_OP_ADD && dst == VK_BLEND_FACTOR_SRC1_ALPHA) pu.blend |= 128u;
        pkey = 1u | (static_cast<std::uint32_t>(op) << 1) | (static_cast<std::uint32_t>(srcf) << 3) | (static_cast<std::uint32_t>(dst) << 8);
    }
    if (tie) {
        pkey |= kPipeTie;
        pu.xyoff = bits(s.xyoffset, 0, 16) | bits(s.xyoffset, 32, 16) << 16;
    }
    // (the MRP's textures: the mip from the screen, RAC2_MRP_MIP=faithful the GS's)
    if ((mrp_3d || mrp_eez) && mrp_full()) {
        static const bool no_screen = std::getenv("RAC2_MRP_NO_SCREEN_MIP") != nullptr, no_smooth = std::getenv("RAC2_MRP_NO_SMOOTH") != nullptr;  // (testing)
        if (!no_screen && full_tex_drawn) pu.flags |= 1u << 26;  // (the GS's own levels keep its LOD: its atlases' levels are not always a chain)
        if (!no_smooth) pu.flags |= 1u << 27;
        static const bool own_bilinear = [] {  // (testing, RAC2_MRP_GPU_BILINEAR=0: the bilinear filter always gs_main.glsl's own, four fetches)
            const char* e = std::getenv("RAC2_MRP_GPU_BILINEAR");
            return e != nullptr && std::atoi(e) == 0;
        }();
        if (own_bilinear) pu.flags |= 1u << 30;
    }
    // (a moby's primitives from its VU1 program, not a record -- the clipping program's --: their Q's numerator is their own
    // moby's, not the last record's, so their depth from their GS Z through the frame's fit, as the EE's 3D: the GS's Z is
    // the world's and the mobys' alike. With the last record's numerator, crates showed through the walls in front of them)
    static const bool moby_q = std::getenv("RAC2_MRP_MOBY_Q") != nullptr;  // (testing: the last record's numerator, as before)
    // (and any VU1 primitive whose Q is not the world's 1 / w -- its Q over the Q its GS Z gives through the fit outside 0.8 ..
    // 1.25: another projection, the sky's shells and their mountains (Q 270 to 840 times the world's: drawn in front of
    // everything) --: the GS's Z is what the PS2 compared them by)
    bool q_foreign = false;
    if (mrp_3d && !tie && !p.clip && mrp_zfit_ && zte && !p.v.empty()) {
        double r = 0;
        int n = 0;
        for (const gs::Vertex& v : p.v) {
            const double qz = (static_cast<double>(v.z) - mrp_za_) / mrp_zb_;
            if (!(v.q > 0.0f) || !std::isfinite(v.q) || !(qz > 0)) continue;
            r += static_cast<double>(v.q) / qz;
            ++n;
        }
        q_foreign = n == 0 || r < 0.8 * n || r > 1.25 * n;
    }
    // (testing, RAC2_MRP_DEPTH=z: every VU1 primitive's depth from its GS Z, =q: from its Q, the mobys' and the foreign ones' too)
    static const char* const depth_env = std::getenv("RAC2_MRP_DEPTH");
    static const int depth_mode = depth_env == nullptr ? 0 : depth_env[0] == 'z' ? 1 : depth_env[0] == 'q' ? 2 : 0;
    const bool moby_z = mrp_3d && !tie && !p.clip && mrp_zfit_ && zte && !moby_q && depth_mode != 2 && (depth_mode == 1 || mrp_moby || q_foreign);
    if (mrp_3d && !moby_z) {
        pkey |= kPipeMrp;
        pu.target[3] = kMrpDepth;  // (the records' depth from their own w: tie_main.glsl; a VU1 primitive's from its Q, 1 / w)
        if (tie && p.tie->t != nullptr && !p.tie->t->moby && mrp::world_native_on()) pu.flags |= 1u << 28;  // (a tie's or shrub's in clip space)
        // (a moby record's -- the native mobys' too --: its depth from its GS Z through the fit, as the VU1 mobys' (moby_z), not from
        // its w: its w is not the world's (num / w is its Q), and the tfrags' depth is their Q's -- the glass floors over the
        // mobys, the sky's mountains through them. RAC2_MRP_MOBY_DEPTH=w: from its w, as before)
        static const bool moby_w = std::getenv("RAC2_MRP_MOBY_DEPTH") != nullptr && std::getenv("RAC2_MRP_MOBY_DEPTH")[0] == 'w';
        if (tie && p.tie->t != nullptr && p.tie->t->moby && mrp_zfit_ && !moby_w) {
            pu.flags |= 1u << 31;
            pu.target[2] = static_cast<float>(mrp_za_);
            pu.target[3] = static_cast<float>(kMrpDepth / mrp_zb_);
        }
        if (p.clip) {  // (the MRP's sky: gs_vert.glsl, in clip space; its depth in target.z)
            pu.flags |= 1u << 29;
            pu.target[2] = sky_depth;
        }
    } else if (mrp_eez || moby_z) {  // (q = (Z - a) / b: the depth (Z - a) * k / b)
        pkey |= kPipeMrpZ;
        pu.target[2] = static_cast<float>(mrp_za_);
        pu.target[3] = static_cast<float>(kMrpDepth / mrp_zb_);
    }
    if (fetch) pkey |= kPipeFetch;
    else if (dstread) {
        pkey |= kPipeDst;
        k.pad |= 3u;
    }
    // the scissor, in the target's pixels
    const float fx = rt_sx(*rt), fy = rt_sy(*rt);
    const auto ix0 = static_cast<std::int32_t>(std::floor(static_cast<float>(std::max(0, sx0)) * fx));
    const auto iy0 = static_cast<std::int32_t>(std::floor(static_cast<float>(std::max(0, sy0)) * fy));
    k.sc.offset = {ix0, iy0};
    const std::int32_t sw = std::min(static_cast<std::int32_t>(rt->color.w), static_cast<std::int32_t>(std::floor(static_cast<float>(std::min(sx1, static_cast<int>(fbw * 64) - 1) + 1) * fx))) - ix0;
    const std::int32_t sh = std::min(static_cast<std::int32_t>(rt->color.h), static_cast<std::int32_t>(std::floor(static_cast<float>(std::min(sy1, static_cast<int>(kRtRows) - 1) + 1) * fy))) - iy0;
    if (sw <= 0 || sh <= 0) return;
    k.sc.extent = {static_cast<std::uint32_t>(sw), static_cast<std::uint32_t>(sh)};

    // the fragments' alpha bounded (the vertices', the texture's): a test all of them pass, or all fail, is one half only
    int one_half = 0;  // 1 the passing one, 2 the failing one
    static const bool no_one_half = std::getenv("RAC2_NO_ONE_HALF") != nullptr;  // (testing)
    if (ate_on && !no_one_half && (!tme_reg || arange_img != nullptr)) {
        std::uint32_t vlo = 255, vhi = 0;
        for (std::size_t i = 0; i < p.v.size(); ++i) {
            vlo = std::min<std::uint32_t>(vlo, p.v[i].a);
            vhi = std::max<std::uint32_t>(vhi, p.v[i].a);
        }
        if (tie)  // (the instance's colours)
            for (const std::uint32_t c : p.tie->col) {
                vlo = std::min(vlo, c >> 24);
                vhi = std::max(vhi, c >> 24);
            }
        if (tfrag) vlo = 0, vhi = 255;  // (the GPU's colours: any)
        std::uint32_t lo = vlo, hi = vhi;
        const std::uint32_t tfx = bits(s.tex0, 35, 2);
        if (tme_reg && bits(s.tex0, 34, 1) != 0) {
            std::uint32_t r = alpha_range(*arange_img);
            if (arange_mip)
                for (int i = 0; i < p.mip_n && i < 3; ++i)
                    if (p.mip_tex[i]) {
                        const std::uint32_t m = alpha_range(*p.mip_tex[i]);
                        r = std::min(r & 255u, m & 255u) | std::max(r >> 8, m >> 8) << 8;
                    }
            const std::uint32_t tlo = r & 255u, thi = r >> 8;
            if (tfx == 0) lo = std::min(255u, vlo * tlo / 128), hi = std::min(255u, vhi * thi / 128);
            else if (tfx == 2) lo = std::min(255u, tlo + vlo), hi = std::min(255u, thi + vhi);
            else lo = tlo, hi = thi;
        }
        auto pass = [&](std::uint32_t a) {
            switch (atst) {
            case 0: return false;
            case 2: return a < aref;
            case 3: return a <= aref;
            case 4: return a == aref;
            case 5: return a >= aref;
            case 6: return a > aref;
            case 7: return a != aref;
            default: return true;
            }
        };
        const bool in = aref >= lo && aref <= hi;
        bool all_pass, all_fail;
        if (atst == 4) all_pass = lo == hi && lo == aref, all_fail = !in;
        else if (atst == 7) all_pass = !in, all_fail = lo == hi && lo == aref;
        else all_pass = pass(lo) && pass(hi), all_fail = !pass(lo) && !pass(hi);
        one_half = all_pass ? 1 : all_fail ? 2 : 0;
    }

    DrawKey k2;
    std::uint32_t mask1 = mask;
    if (two) {
        k2 = k;
        k2.push.flags |= 1u << 18;
        std::uint32_t mask2 = mask;
        if (afail == 1) k2.dwrite = 0;
        else if (afail == 2) mask2 = 0;
        else {
            mask2 &= 7u;
            k2.dwrite = 0;
        }
        if (one_half != 0) {
            if (one_half == 2) {
                k = k2;
                mask1 = mask2;
            }
            k.push.flags &= ~(64u | (1u << 18));
            two = false;
            ++st_two_one_;
        } else {
            k2.pipe = pipeline(pkey | (mask2 << 13));
        }
    } else if (one_half == 1) {
        k.push.flags &= ~64u;
    }
    static const bool early_z_on = [] {
        const char* e = std::getenv("RAC2_MRP_EARLY_Z");
        return e == nullptr || std::atoi(e) != 0;
    }();
    const std::uint32_t ez = early_z_on && early_frag_ != VK_NULL_HANDLE && (k.push.flags & 64u) == 0 && !fetch && !dstread ? kPipeEarlyZ : 0u;
    k.pipe = pipeline(pkey | ez | (mask1 << 13));

    static const bool no_cover = std::getenv("RAC2_NO_COVER") != nullptr;  // (testing)
    // (a tie's strips whose pixels must be checked against the batch's -- cover: their triangles made here; not AFAIL's two
    // halves in the MRP's 3D, which has a depth buffer of its own: the batch's halves drawn one after the other, as rac1-native's)
    const bool two_cover = two && !mrp_3d;
    if (tie && ((two_cover || (k.pad & 1u) != 0) && !two_exact_ && !no_cover)) {
        ++st_tie_cpu_why_[p.tie != nullptr && p.tie->t != nullptr && p.tie->t->moby ? 1 : 0][two_cover ? 1 : 2];
        draw_tie_cpu(gs, p);
        return;
    }
    Image* depth = mrp_draw ? &mrp_targets_[rt->fbp].depth : depth_for(zbp, rt->color.w, rt->color.h);
    if (depth == nullptr || depth->image == VK_NULL_HANDLE) return;
    if (rt->pend_hi > rt->pend_lo && cur_rt_ == rt) {  // (an upload since: drawn before this primitive)
        flush_batch();
        end_rendering();
    }
    set_target(rt, depth);
    if (!rendering_ && rt->pend_hi > rt->pend_lo) apply_pending(gs, *rt);
    if (!rt->gpu_dirty) rt->gd_lo = rt->gd_hi = static_cast<std::uint32_t>(by0);
    rt->gpu_dirty = true;
    rt->gd_lo = std::min(rt->gd_lo, static_cast<std::uint32_t>(by0));
    rt->gd_hi = std::max(rt->gd_hi, static_cast<std::uint32_t>(by1) + 1);
    rt->add_dirty(bx0, by0, bx1 + 1, by1 + 1);

    // the vertices
    const bool flat = bits(s.prim, 3, 1) == 0;
    const bool fst = bits(s.prim, 8, 1) != 0;
    auto put = [&](GsVertex& o, const gs::Vertex& v, const gs::Vertex& col) {
        o.x = v.x;
        o.y = v.y;
        o.z = v.z;
        o.rgba = static_cast<std::uint32_t>(col.r) | (static_cast<std::uint32_t>(col.g) << 8) | (static_cast<std::uint32_t>(col.b) << 16) |
                 (static_cast<std::uint32_t>(col.a) << 24);
        if (fst) {
            o.s = v.u;
            o.t = v.v;
            o.q = 1.0f;
        } else {
            o.s = v.s;
            o.t = v.t;
            o.q = v.q;
        }
        o.fog = static_cast<float>(v.fog);
    };
    if (tfrag) {  // (mrp_tfrag.comp: the record's triangles, the group's in order; GsVertex as gs.vert / mrp_gs.vert read them)
        const mrp::TfragDraw& d = *p.tfrag;
        const mrp::TfragGroup& g = d.l.groups[p.tie_group];
        const bool reads = (k.pad & 1u) != 0;
        bool fresh = false;
        const std::uint32_t vb = ((two_cover || reads) && !two_exact_ && !no_cover) ? UINT32_MAX : tfrag_.add(slot_i_, d, s.xyoffset, flat, fresh);
        if (vb == UINT32_MAX) {
            ++tfrag_.st_cpu_why_[two_cover ? 1 : reads ? 2 : 3];
            draw_tfrag_cpu(gs, p);
            return;
        }
        // (the fit's samples, as the replica's tfrag vertices gave them: Z = a + b q)
        if (fresh && mrp_3d && zte && !fst) tfrag_.fit(d, mrp_fit_);
        const std::uint32_t first = vb + 3 * g.first_tri;
        if (tfrag_.verify()) tfrag_.expect(slot_i_, d, p.tie_group, first, s.xyoffset, flat);
        flush_batch();
        record(k, tfrag_.out(slot_i_), first, 3 * g.ntri);
        if (two) record(k2, tfrag_.out(slot_i_), first, 3 * g.ntri);
        return;
    }
    if (tie) {  // (tie.vert: per vertex its instance's record and its template's vertex)
        const mrp::TieDraw& d = *p.tie;
        const std::uint32_t ib = tie_record(d, tie_base(*d.t));
        if (ib == UINT32_MAX) {
            ++st_tie_cpu_why_[p.tie != nullptr && p.tie->t != nullptr && p.tie->t->moby ? 1 : 0][3];
            draw_tie_cpu(gs, p);
            return;
        }
        const TiePlanRef& pr = tie_plan_ref(*d.t);
        const TieGroupRef& gr = pr.groups[p.tie_group];
        const std::uint32_t n = gr.n, nv = 3 * n;
        const std::uint32_t unit = tie_unit();
        auto* ob = static_cast<std::uint8_t*>(add_units(k, two ? &k2 : nullptr, nv, unit));
        if (ob == nullptr) return;
        const std::uint32_t* vr = pr.vref[flat ? 1 : 0].data() + gr.first;
        Slot& sl = slots_[slot_i_];
        const std::size_t chk0 = sl.tie_expect.size();
        const bool chk = tie_verify_ && chk0 + nv <= sl.tie_chk.size / 32;
        if (unit == 8) {
            const __m128i vib = _mm_set1_epi32(static_cast<int>(ib));
            std::uint32_t i = 0;
            for (; i + 4 <= nv; i += 4, ob += 32) {
                const __m128i v = _mm_loadu_si128(reinterpret_cast<const __m128i*>(vr + i));
                _mm_storeu_si128(reinterpret_cast<__m128i*>(ob), _mm_unpacklo_epi32(vib, v));
                _mm_storeu_si128(reinterpret_cast<__m128i*>(ob + 16), _mm_unpackhi_epi32(vib, v));
            }
            for (; i < nv; ++i, ob += 8) {
                const std::uint32_t r[2] = {ib, vr[i]};
                std::memcpy(ob, r, 8);
            }
        } else {
            for (std::uint32_t i = 0; i < nv; ++i, ob += unit) {
                const std::uint32_t r[3] = {ib, vr[i], 0};
                std::memcpy(ob, r, unit);
            }
        }
        if (chk) {
            thread_local std::vector<gs::Vertex> ev;
            mrp::tie_triangles(d, p.tie_group, s.xyoffset, flat, ev);
            auto* o = reinterpret_cast<TieRef*>(ob) - nv;  // (checked: 12 bytes each)
            for (std::uint32_t i = 0; i < nv && i < ev.size(); ++i) o[i].chk = static_cast<std::uint32_t>(chk0 + i + 1);
            sl.tie_expect.insert(sl.tie_expect.end(), ev.begin(), ev.end());
        }
        ++st_tie_gpu_;
        return;
    }
    // (a primitive reading its target -- gs_fetch / gs_dst.frag -- sees what the batch's earlier ones drew there only from another
    // draw: any pixel covered twice breaks the batch)
    const bool reads = (k.pad & 1u) != 0;
    const bool cov = (two_cover || reads) && !two_exact_ && !no_cover;
    const int zmode = !zte || ztst == 1 || reads ? 0 : ztst == 2 ? 1 : 2;
    if (p.type == 3) {  // (a run: its triangles in order, those with finite coordinates)
        const std::size_t n = p.v.size() / 3;
        if (cells && fst && !cov && !p.clip) {
            // (the glyph cells, as the sprites' above: each triangle -- half of a glyph's quad, its texels' box the quad's -- sampled only
            // inside the box of its texel coordinates; the two halves of a quad share it, so stay one batch)
            for (std::size_t t = 0; t < n; ++t) {
                const gs::Vertex* v = &p.v[3 * t];
                if (!finite(v, 3)) continue;
                float u0 = v[0].u, u1 = v[0].u, w0 = v[0].v, w1 = v[0].v;
                for (int i = 1; i < 3; ++i) u0 = std::min(u0, v[i].u), u1 = std::max(u1, v[i].u), w0 = std::min(w0, v[i].v), w1 = std::max(w1, v[i].v);
                const int x0 = static_cast<int>(std::floor(u0 + 0.001f)), x1 = static_cast<int>(std::ceil(u1 - 0.001f)) - 1;
                const int y0 = static_cast<int>(std::floor(w0 + 0.001f)), y1 = static_cast<int>(std::ceil(w1 - 0.001f)) - 1;
                DrawKey kt = k, k2t = k2;
                if (x0 >= 0 && y0 >= 0 && x1 >= x0 && y1 >= y0 && x1 < k.push.tsize[0] && y1 < k.push.tsize[1])
                    for (DrawKey* d : {&kt, &k2t}) {
                        d->push.tsize[2] = d->push.tsize[3] = 2;
                        d->push.region[0] = x0, d->push.region[1] = x1, d->push.region[2] = y0, d->push.region[3] = y1;
                    }
                GsVertex* o = add(kt, two ? &k2t : nullptr, 3);
                if (o == nullptr) return;
                for (int i = 0; i < 3; ++i) put(o[i], v[i], flat ? v[2] : v[i]);
            }
            return;
        }
        if (p.clip && two) {
            // (the MRP's sky with AFAIL: each triangle's two halves in the GS's order, one triangle after the other -- its shells'
            // triangles overlap and blend; the two halves of the whole run, as a 3D batch draws them, put a band's faded edge behind
            // what it covers)
            for (std::size_t t = 0; t < n; ++t) {
                GsVertex* o = add(k, &k2, 3);
                if (o == nullptr) return;
                for (int i = 0; i < 3; ++i) put(o[i], p.v[3 * t + i], flat ? p.v[3 * t + 2] : p.v[3 * t + i]);
                flush_batch();
            }
            return;
        }
        if (!cov) {
            std::size_t m = 0;
            for (std::size_t t = 0; t < n; ++t) m += finite(&p.v[3 * t], 3) ? 1 : 0;
            GsVertex* o = add(k, two ? &k2 : nullptr, static_cast<std::uint32_t>(3 * m));
            if (o == nullptr) return;
            for (std::size_t t = 0; t < n; ++t) {
                const gs::Vertex* v = &p.v[3 * t];
                if (!finite(v, 3)) continue;
                for (int i = 0; i < 3; ++i) put(*o++, v[i], flat ? v[2] : v[i]);
            }
            return;
        }
        for (std::size_t t = 0; t < n; ++t) {
            const gs::Vertex* v = &p.v[3 * t];
            if (!finite(v, 3)) continue;
            if (cover(3, v, 3, sx0, sy0, sx1, sy1, zmode, false)) {  // (a pixel the batch covers already: the batch drawn first)
                flush_batch();
                ++st_two_breaks_;
            }
            GsVertex* o = add(k, two ? &k2 : nullptr, 3);
            if (o == nullptr) return;
            for (int i = 0; i < 3; ++i) put(o[i], v[i], flat ? v[2] : v[i]);
            cover(3, v, 3, sx0, sy0, sx1, sy1, zmode, true);
        }
        return;
    }
    if (cov && cover(p.type, p.v.data(), p.v.size(), sx0, sy0, sx1, sy1, zmode, false)) {  // (a pixel the batch covers already: the batch drawn first)
        flush_batch();
        ++st_two_breaks_;
    }
    switch (p.type) {
    case 6: {
        const gs::Vertex& v0 = p.v[0];
        const gs::Vertex& v1 = p.v[1];
        const gs::Vertex& l = v0.x <= v1.x ? v0 : v1;
        const gs::Vertex& r = v0.x <= v1.x ? v1 : v0;
        const gs::Vertex& t = v0.y <= v1.y ? v0 : v1;
        const gs::Vertex& b = v0.y <= v1.y ? v1 : v0;
        auto corner = [&](GsVertex& o, const gs::Vertex& hx, const gs::Vertex& vy) {
            gs::Vertex c = v1;
            c.x = hx.x;
            c.u = hx.u;
            c.s = hx.s;
            c.y = vy.y;
            c.v = vy.v;
            c.t = vy.t;
            put(o, c, v1);
        };
        GsVertex* o = add(k, two ? &k2 : nullptr, 6);
        if (o == nullptr) return;
        corner(o[0], l, t);
        corner(o[1], r, t);
        corner(o[2], l, b);
        corner(o[3], r, t);
        corner(o[4], r, b);
        corner(o[5], l, b);
        break;
    }
    default: {  // lines and points: one pixel wide quads
        const gs::Vertex& v0 = p.v[0];
        const gs::Vertex& v1 = p.type == 0 ? p.v[0] : p.v[1];
        const bool xmajor = std::fabs(v1.x - v0.x) >= std::fabs(v1.y - v0.y);
        const float ox = xmajor ? 0.0f : 1.0f, oy = xmajor ? 1.0f : 0.0f;
        gs::Vertex a = v0, b = v1, c = v0, d = v1;
        if (p.type == 0) {
            b.x += 1.0f;
            d.x += 1.0f;
            c.y += 1.0f;
            d.y += 1.0f;
        } else {
            c.x += ox;
            c.y += oy;
            d.x += ox;
            d.y += oy;
        }
        GsVertex* o = add(k, two ? &k2 : nullptr, 6);
        if (o == nullptr) return;
        const gs::Vertex& last = p.type == 0 ? v0 : v1;
        put(o[0], a, flat ? last : a);
        put(o[1], b, flat ? last : b);
        put(o[2], c, flat ? last : c);
        put(o[3], b, flat ? last : b);
        put(o[4], d, flat ? last : d);
        put(o[5], c, flat ? last : c);
        break;
    }
    }
    if (cov) cover(p.type, p.v.data(), p.v.size(), sx0, sy0, sx1, sy1, zmode, true);
}

// a run's triangles drawn one by one
void VkGs::draw_split(gs::Gs& gs, const gs::Primitive& p) {
    gs::Primitive& o = one_;
    o.type = 3;
    o.st = p.st;
    o.tex = p.tex;
    o.tex_frame = p.tex_frame;
    o.mip_lo = p.mip_lo;
    o.mip_n = p.mip_n;
    for (int l = 0; l < 3; ++l) {
        o.mip_tex0[l] = p.mip_tex0[l];
        o.mip_tex[l] = p.mip_tex[l];
    }
    o.vu = p.vu;
    o.moby = p.moby;
    o.wide = p.wide;
    o.sub = p.sub;
    o.vu_start = p.vu_start;
    o.fx = p.fx;
    o.clip = p.clip;
    o.fx_id = p.fx_id;
    for (std::size_t t = 0; t + 3 <= p.v.size(); t += 3) {
        o.v.assign(p.v.begin() + static_cast<std::ptrdiff_t>(t), p.v.begin() + static_cast<std::ptrdiff_t>(t + 3));
        draw(gs, o);
    }
    o.tex.reset();
    for (auto& m : o.mip_tex) m.reset();
}

void VkGs::upload(gs::Gs& gs, std::uint32_t bp, std::uint32_t bw, std::uint32_t psm, std::uint32_t x, std::uint32_t y, std::uint32_t w,
                  std::uint32_t h) {
    (void)gs;
    if ((rts_.empty() && mrp_targets_.empty()) || h == 0) return;
    // the transfer's blocks: [lo, hi) of the local memory
    const auto [lo, hi] = gs::transfer_bytes(bp, bw, psm, x, y, w, h);
    auto mark = [&](Rt& rt) {
        if (rt.rows == 0 || rt.lo() >= hi || rt.hi() <= lo) return;
        const std::uint32_t row_bytes = std::max(1u, rt.fbw) * 8192, pr = rt.page_rows();
        const std::uint32_t y0 = (std::max(lo, rt.lo()) - rt.lo()) / row_bytes * pr;
        const std::uint32_t y1 = std::min(rt.rows, (std::min(hi, rt.hi()) - rt.lo() + row_bytes - 1) / row_bytes * pr);
        if (y1 <= y0) return;
        if (cur_rt_ == &rt) {  // what was drawn before goes first
            flush_batch();
            end_rendering();
        }
        if (rt.pend_hi > rt.pend_lo) {
            rt.pend_lo = std::min(rt.pend_lo, y0);
            rt.pend_hi = std::max(rt.pend_hi, y1);
        } else {
            rt.pend_lo = y0;
            rt.pend_hi = y1;
        }
        rt.copy_valid = false;
    };
    for (auto& r : rts_) mark(*r);
    if (mrp_)
        for (auto& [fbp, mt] : mrp_targets_)
            if (mt.rt != nullptr) mark(*mt.rt);
}

void VkGs::store(gs::Gs& gs, std::uint32_t bp, std::uint32_t, std::uint32_t) {
    Rt* rt = mrp_source(rt_at(bp * 256));
    if (rt == nullptr || !rt->gpu_dirty) return;
    MrpTarget* mt = nullptr;
    if (mrp_)
        if (auto it = mrp_targets_.find(rt->fbp); it != mrp_targets_.end() && it->second.rt.get() == rt) mt = &it->second;
    if (mt != nullptr) {
        flush_batch();
        end_rendering();
        apply_pending(gs, *rt);
        if (mt->snap.image == VK_NULL_HANDLE || mt->snap.w != rt->color.w || mt->snap.h != rt->color.h) {
            trash(mt->snap);
            mt->snap = {};
            make_image(mt->snap, rt->color.w, rt->color.h, kColorFormat,
                       VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, false);
        }
        if (mt->snap.image != VK_NULL_HANDLE) {
            to_layout(cmd_, rt->color, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            to_layout(cmd_, mt->snap, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
            VkImageCopy cp{};
            cp.srcSubresource = cp.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            cp.extent = {rt->color.w, rt->color.h, 1};
            vkCmdCopyImage(cmd_, rt->color.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, mt->snap.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &cp);
        }
    }
    download(gs, *rt);
    if (mt != nullptr && rt->hi() > rt->lo() && rt->hi() <= mem_.size()) {
        mt->snap_lo = rt->lo();
        mt->snap_bytes.assign(mem_.data() + rt->lo(), mem_.data() + rt->hi());
    }
}

VkGs::Present* VkGs::present_target(std::uint32_t w, std::uint32_t h) {
    if (w != ring_w_ || h != ring_h_) {
        for (int i = 0; i < kPresent; ++i) {
            auto p = std::make_unique<Present>();
            if (!make_image(p->img, w, h, kColorFormat, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, false)) {
                destroy_image(p->img);
                return nullptr;
            }
            p->pic.image = p->img.image;
            p->pic.view = p->img.view;
            ring_[i] = p.get();
            present_.push_back(std::move(p));
        }
        ring_w_ = w;
        ring_h_ = h;
        ring_next_ = 0;
    }
    Present* p = ring_[ring_next_];
    ring_next_ = (ring_next_ + 1) % kPresent;
    return p;
}

void VkGs::publish(Present* p, std::uint32_t w, std::uint32_t h) {
    std::lock_guard<std::mutex> lock(pic_m_);
    latest_.handle = p != nullptr ? &p->pic : nullptr;
    latest_.w = static_cast<int>(w);
    latest_.h = static_cast<int>(h);
}

// A new resolution: every target's pixels to the local memory, the targets and depth buffers dropped; the next draws make
// them again at the new size, from the local memory (the depth buffers cleared: a frame drawn from here on clears its own)
void VkGs::rescale(gs::Gs& gs, int n) {
    flush_batch();
    end_rendering();
    while (!rts_.empty()) drop_rt(gs, rts_.size() - 1);
    cur_depth_ = nullptr;
    for (auto& [k, d] : depths_) trash(d);
    depths_.clear();
    scale_ = n;
    std::fprintf(stderr, "[gs-vk] scale %d\n", scale_);
}

void VkGs::vsync(gs::Gs& gs, const gs::Pcrtc& crtc) {
    ++vsyncs_;
    flush_batch();
    end_rendering();
    static const char* const scale_at = std::getenv("RAC2_SCALE_AT");  // (testing) <vsync>:<n>: set_scale(n) at that vsync
    if (scale_at != nullptr && std::strtoull(scale_at, nullptr, 10) == vsyncs_)
        if (const char* c = std::strchr(scale_at, ':')) set_scale(std::atoi(c + 1));
    if (const int n = want_scale_.exchange(0); n != 0 && n != scale_) rescale(gs, n);
    Present* shown = nullptr;
    std::uint32_t pw = 0, ph = 0;
    const bool en1 = bits(crtc.pmode, 0, 1) != 0, en2 = bits(crtc.pmode, 1, 1) != 0;
    if (en1 || en2) {
        const std::uint64_t fb = en1 ? crtc.dispfb1 : crtc.dispfb2, disp = en1 ? crtc.display1 : crtc.display2;
        const std::uint32_t fbp = bits(fb, 0, 9) * 32;
        const int dbx = static_cast<int>(bits(fb, 32, 11)), dby = static_cast<int>(bits(fb, 43, 11));
        const int magh = static_cast<int>(bits(disp, 23, 4)) + 1, magv = static_cast<int>(bits(disp, 27, 2)) + 1;
        int w = (static_cast<int>(bits(disp, 32, 12)) + 1) / magh, h = (static_cast<int>(bits(disp, 44, 11)) + 1) / magv;
        if (bits(crtc.smode2, 0, 1) != 0 && bits(crtc.smode2, 1, 1) != 0) h /= 2;
        Rt* rt = nullptr;
        for (auto& r : rts_)
            if (r->fbp == fbp && r->rows != 0) rt = r.get();
        if (w > 0 && h > 0 && w <= 2048 && h <= 2048) {
            if (mrp_) {  // (the MRP's frame: its targets' scale, the window's picture box over the display's; a new box once it holds)
                static const char* const out_env = std::getenv("RAC2_MRP_OUTPUT");  // (testing, no window: <w>x<h>)
                if (out_env != nullptr)
                    if (const char* x = std::strchr(out_env, 'x')) set_output_size(std::atoi(out_env), std::atoi(x + 1));
                static const char* const pc_env = std::getenv("RAC2_MRP_RENDER_SCALE");  // (testing, no window: the Render Resolution, percent)
                if (pc_env != nullptr) set_render_scale(static_cast<float>(std::atoi(pc_env)) / 100.0f);
                const std::uint32_t pc = want_pc_.load();
                const std::uint64_t out = (want_out_.load() | static_cast<std::uint64_t>(w) << 32 | static_cast<std::uint64_t>(h) << 48) ^ static_cast<std::uint64_t>(pc) << 56;
                if (out != mrp_out_new_) {
                    mrp_out_new_ = out;
                    mrp_out_since_ = vsyncs_;
                }
                if ((out & 0xffffffff) != 0 && out != mrp_out_ && (mrp_out_ == 0 || vsyncs_ - mrp_out_since_ >= 15)) {
                    mrp_out_ = out;
                    mrp_sx_ = std::clamp(static_cast<float>(out & 0xffff) / static_cast<float>(w), 0.25f, 16.0f);
                    mrp_sy_ = std::clamp(static_cast<float>(out >> 16 & 0xffff) / static_cast<float>(h), 0.25f, 16.0f);
                    mrp_pc_ = static_cast<float>(pc) / 100.0f;
                    // (the MRP's 2D: the targets that are not the MRP's -- the menus' pictures the game draws and then draws onto the
                    // screen, the frames the MRP does not draw -- at the window's height over the frame's, rounded up, as rac1-native's
                    // (4 at 1440 lines): at the replica's whole multiple of 448 lines a menu drawn into a target and scaled onto a 5120 x
                    // 1440 window was pixelated. RAC2_MRP_RT_SCALE=<n> (testing) another)
                    if (mrp_2d_rac1_) {
                        static const char* const rt_env = std::getenv("RAC2_MRP_RT_SCALE");
                        const int n = rt_env != nullptr ? std::clamp(std::atoi(rt_env), 1, 8)
                                                        : std::clamp(static_cast<int>(std::ceil(mrp_sy_ - 0.001f)), 1, 4);
                        if (n != scale_) want_scale_.store(n);
                    }
                    std::fprintf(stderr, "[mrp] its frame at %ux%u (the display's %dx%d: %.3f x %.3f), its 3D at %u %%\n", static_cast<unsigned>(out & 0xffff),
                                 static_cast<unsigned>(out >> 16 & 0xffff), w, h, mrp_sx_, mrp_sy_, pc);
                }
            }
            // (the MRP's frame: its target for this frame buffer, when drawn since it was last shown, is the picture)
            MrpTarget* mrp_shown = nullptr;
            if (mrp_)
                if (auto mt = mrp_targets_.find(fbp); mt != mrp_targets_.end() && mt->second.rt != nullptr && mt->second.drawn && !mt->second.shown)
                    mrp_shown = &mt->second;
            // (the MRP's frame: a buffer it draws shown again -- the game's 30 frames a second, each shown 2 vsyncs --: its
            // last picture again, not the replica's, which has no 3D)
            bool mrp_again = false;
            if (mrp_ && mrp_shown == nullptr && mrp_last_ != nullptr && mrp_last_fbp_ == fbp)
                if (auto mt = mrp_targets_.find(fbp); mt != mrp_targets_.end() && mt->second.drawn) mrp_again = true;
            if (mrp_again) {
                shown = mrp_last_;
                pw = mrp_last_w_;
                ph = mrp_last_h_;
                ++st_mrp_again_;
            } else if (rt != nullptr) {
                apply_pending(gs, *rt);
                if (mrp_shown != nullptr) apply_pending(gs, *mrp_shown->rt);
                // the picture's size: the replica's; the MRP's (its shown target's scale, or the scale its next ones take)
                const float px = mrp_shown != nullptr ? mrp_shown->rt->sx : mrp_sx_ > 0 ? mrp_sx_ : static_cast<float>(scale_);
                const float py = mrp_shown != nullptr ? mrp_shown->rt->sy : mrp_sy_ > 0 ? mrp_sy_ : static_cast<float>(scale_);
                pw = static_cast<std::uint32_t>(std::lround(static_cast<float>(w) * px));
                ph = static_cast<std::uint32_t>(std::lround(static_cast<float>(h) * py));
                shown = present_target(pw, ph);
                mrp_last_ = mrp_shown != nullptr ? shown : nullptr;  // (a picture of the replica's: none to show again)
                mrp_last_fbp_ = fbp;
                mrp_last_w_ = pw;
                mrp_last_h_ = ph;
                if (shown != nullptr) {
                    pass_outside(2, rt);
                    to_layout(cmd_, rt->color, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
                    to_layout(cmd_, shown->img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
                    const std::int32_t sx = dbx * scale_, sy = dby * scale_;
                    const std::int32_t cw = std::min(w * scale_, static_cast<std::int32_t>(rt->color.w) - sx);
                    const std::int32_t ch = std::min(h * scale_, static_cast<std::int32_t>(rt->color.h) - sy);
                    // (the MRP's region, at its scale: when it covers the picture, the picture is not cleared first; RAC2_MRP_CLEAR_SHOWN=1, testing:
                    // always)
                    static const bool clear_shown = std::getenv("RAC2_MRP_CLEAR_SHOWN") != nullptr;
                    std::int32_t mx = 0, my = 0, mw = 0, mh = 0;
                    if (mrp_shown != nullptr) {
                        const Rt& m = *mrp_shown->rt;
                        mx = static_cast<std::int32_t>(std::lround(static_cast<float>(dbx) * m.sx));
                        my = static_cast<std::int32_t>(std::lround(static_cast<float>(dby) * m.sy));
                        mw = std::min(static_cast<std::int32_t>(pw), static_cast<std::int32_t>(m.color.w) - mx);
                        mh = std::min(static_cast<std::int32_t>(ph), static_cast<std::int32_t>(m.color.h) - my);
                    }
                    if (clear_shown || !(cw > 0 && ch > 0 && mrp_shown != nullptr && mw >= static_cast<std::int32_t>(pw) && mh >= static_cast<std::int32_t>(ph))) {
                        VkClearColorValue black{};
                        VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
                        vkCmdClearColorImage(cmd_, shown->img.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &range);
                    }
                    if (cw > 0 && ch > 0 && mrp_shown != nullptr) {
                        Rt& m = *mrp_shown->rt;
                        mrp_shown->shown = true;
                        to_layout(cmd_, m.color, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
                        if (mw > 0 && mh > 0) {
                            VkImageCopy region{};
                            region.srcSubresource = region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
                            region.srcOffset = {mx, my, 0};
                            region.extent = {static_cast<std::uint32_t>(mw), static_cast<std::uint32_t>(mh), 1};
                            vkCmdCopyImage(cmd_, m.color.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, shown->img.image,
                                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
                        }
                    } else if (cw > 0 && ch > 0 && (pw != static_cast<std::uint32_t>(w * scale_) || ph != static_cast<std::uint32_t>(h * scale_))) {
                        ++st_mrp_replica_;
                        // (the replica's picture in the MRP's size: scaled)
                        VkImageBlit b{};
                        b.srcSubresource = b.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
                        b.srcOffsets[0] = {sx, sy, 0};
                        b.srcOffsets[1] = {sx + cw, sy + ch, 1};
                        b.dstOffsets[1] = {static_cast<std::int32_t>(static_cast<std::int64_t>(cw) * pw / (w * scale_)),
                                           static_cast<std::int32_t>(static_cast<std::int64_t>(ch) * ph / (h * scale_)), 1};
                        vkCmdBlitImage(cmd_, rt->color.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, shown->img.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                       1, &b, VK_FILTER_LINEAR);
                    } else if (cw > 0 && ch > 0) {
                        VkImageCopy region{};
                        region.srcSubresource = region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
                        region.srcOffset = {sx, sy, 0};
                        region.extent = {static_cast<std::uint32_t>(cw), static_cast<std::uint32_t>(ch), 1};
                        vkCmdCopyImage(cmd_, rt->color.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, shown->img.image,
                                       VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
                    }
                    if (mrp_ && mrp_fit_[0] >= 64) {  // (the MRP's frame: this frame's fit of Z against q, for the next's EE 3D)
                        const double n = mrp_fit_[0], d = n * mrp_fit_[3] - mrp_fit_[1] * mrp_fit_[1];
                        if (d > 0) {
                            const double b = (n * mrp_fit_[4] - mrp_fit_[1] * mrp_fit_[2]) / d, a = (mrp_fit_[2] - b * mrp_fit_[1]) / n;
                            if (b > 0 && std::isfinite(a) && std::isfinite(b)) {
                                mrp_za_ = a;
                                mrp_zb_ = b;
                                mrp_zfit_ = true;
                            }
                        }
                    }
                    std::fill(std::begin(mrp_fit_), std::end(mrp_fit_), 0.0);
                    // (RAC2_MRP_STATS: every 300 vsyncs, the MRP frame's primitives and its fit)
                    static const bool mrp_stats = std::getenv("RAC2_MRP_STATS") != nullptr;
                    if (mrp_ && vsyncs_ % 300 == 0) {  // (published for the debug tools, printed with RAC2_MRP_STATS)
                        g_gs_stats.mrp_draws = st_mrp_draws_, g_gs_stats.mrp_3d = st_mrp_3d_, g_gs_stats.mrp_eez = st_mrp_eez_;
                        g_gs_stats.mrp_again = st_mrp_again_, g_gs_stats.mrp_replica = st_mrp_replica_, g_gs_stats.mrp_vsync = vsyncs_;
                        if (mrp_stats) {
                            std::fprintf(stderr, "[mrp] vsync %llu: %llu primitives into its targets (%llu 3D, %llu the EE's 3D, the rest 2D); Z = %.6g + %.6g q%s; "
                                         "pictures shown again %llu, the replica's %llu; 3D textures: %llu full, %llu the GS's; groups of type 9 on the CPU: the world's %llu %llu %llu %llu, the mobys' %llu %llu %llu %llu\n",
                                         static_cast<unsigned long long>(vsyncs_), static_cast<unsigned long long>(st_mrp_draws_),
                                         static_cast<unsigned long long>(st_mrp_3d_), static_cast<unsigned long long>(st_mrp_eez_), mrp_za_, mrp_zb_,
                                         mrp_zfit_ ? "" : " (no fit yet)", static_cast<unsigned long long>(st_mrp_again_),
                                         static_cast<unsigned long long>(st_mrp_replica_), static_cast<unsigned long long>(st_mrp_full_),
                                         static_cast<unsigned long long>(st_mrp_gs_tex_), static_cast<unsigned long long>(st_tie_cpu_why_[0][0]),
                                         static_cast<unsigned long long>(st_tie_cpu_why_[0][1]), static_cast<unsigned long long>(st_tie_cpu_why_[0][2]),
                                         static_cast<unsigned long long>(st_tie_cpu_why_[0][3]), static_cast<unsigned long long>(st_tie_cpu_why_[1][0]),
                                         static_cast<unsigned long long>(st_tie_cpu_why_[1][1]), static_cast<unsigned long long>(st_tie_cpu_why_[1][2]),
                                         static_cast<unsigned long long>(st_tie_cpu_why_[1][3]));
                        }
                        if (mrp_stats && mrp::world_native_on())
                            std::fprintf(stderr, "[mrp-world] vsync %llu: world groups' textures: %llu decodes given their class's, %llu not of its sizes; checked: %llu the same, %llu different\n",
                                         static_cast<unsigned long long>(vsyncs_), static_cast<unsigned long long>(st_cls_tex_[0]),
                                         static_cast<unsigned long long>(st_cls_tex_[1]), static_cast<unsigned long long>(st_cls_tex_[2]),
                                         static_cast<unsigned long long>(st_cls_tex_[3]));
                        if (mrp_stats && mrp::world_native_on())
                            std::fprintf(stderr, "[mrp-world]   ties: %llu given, %llu not of its sizes, %llu different; shrubs: %llu, %llu, %llu\n",
                                         static_cast<unsigned long long>(st_cls_kind_[0][0]), static_cast<unsigned long long>(st_cls_kind_[0][1]),
                                         static_cast<unsigned long long>(st_cls_kind_[0][2]), static_cast<unsigned long long>(st_cls_kind_[1][0]),
                                         static_cast<unsigned long long>(st_cls_kind_[1][1]), static_cast<unsigned long long>(st_cls_kind_[1][2]));
                        if (mrp_stats && tfrag_gpu_) tfrag_.report(vsyncs_);
                        std::fill(&st_tie_cpu_why_[0][0], &st_tie_cpu_why_[0][0] + 8, 0);
                        st_mrp_draws_ = st_mrp_3d_ = st_mrp_eez_ = st_mrp_again_ = st_mrp_replica_ = st_mrp_full_ = st_mrp_gs_tex_ = 0;
                    }
                    if (mrp_ && !prog_stats_.empty() && vsyncs_ % 600 == 0) {
                        for (const auto& [h, ps] : prog_stats_)
                            std::fprintf(stderr, "[mrp] program %016llx: %llu primitives (%llu Z tested, %llu Z written); Q / Q(Z) %.4f over %llu vertices; %llu sprites, "
                                                 "their shape on the screen %.3f\n",
                                         static_cast<unsigned long long>(h), static_cast<unsigned long long>(ps.prims), static_cast<unsigned long long>(ps.zte),
                                         static_cast<unsigned long long>(ps.zwrite), ps.verts != 0 ? ps.ratio / static_cast<double>(ps.verts) : 0.0,
                                         static_cast<unsigned long long>(ps.verts), static_cast<unsigned long long>(ps.sprites),
                                         ps.sprites != 0 ? std::exp(ps.log_aspect / static_cast<double>(ps.sprites)) : 0.0);
                        prog_stats_.clear();
                    }
                    if (mrp_) mrp_shown_fbps_.insert(fbp);  // (this frame buffer's primitives the MRP's from now on)
                    // (testing, RAC2_DUMP_PICTURE=<dir>: the published picture every RAC2_DUMP_EVERY-th vsync, as a PPM)
                    static const char* const pic_env = std::getenv("RAC2_DUMP_PICTURE");  // (RAC2_DUMP_FROM: from that vsync)
                    const char* pic_dir = pic_env;
                    static const long pic_every = std::getenv("RAC2_DUMP_EVERY") != nullptr ? std::max(1L, std::atol(std::getenv("RAC2_DUMP_EVERY"))) : 60;
                    static const unsigned long long pic_from = std::getenv("RAC2_DUMP_FROM") != nullptr ? std::strtoull(std::getenv("RAC2_DUMP_FROM"), nullptr, 10) : 0;
                    if (vsyncs_ < pic_from) pic_dir = nullptr;
                    if (pic_dir != nullptr && vsyncs_ % static_cast<std::uint64_t>(pic_every) == 0 && pw * ph * 4 > readback_.size) {
                        flush_wait();  // (a larger picture: a larger buffer)
                        destroy_buffer(readback_);
                        if (!make_buffer(readback_, static_cast<VkDeviceSize>(pw) * ph * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT))
                            std::fprintf(stderr, "[gs-vk] the readback buffer could not be made\n");
                    }
                    if (pic_dir != nullptr && vsyncs_ % static_cast<std::uint64_t>(pic_every) == 0 && pw * ph * 4 <= readback_.size) {
                        to_layout(cmd_, shown->img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
                        VkBufferImageCopy region{};
                        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
                        region.imageExtent = {pw, ph, 1};
                        vkCmdCopyImageToBuffer(cmd_, shown->img.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback_.buf, 1, &region);
                        flush_wait();
                        char path[512];
                        std::snprintf(path, sizeof path, "%s/picture_%llu.ppm", pic_dir, static_cast<unsigned long long>(vsyncs_));
                        if (std::FILE* f = std::fopen(path, "wb")) {
                            std::fprintf(f, "P6\n%u %u\n255\n", pw, ph);
                            const auto* px = reinterpret_cast<const std::uint8_t*>(readback_.ptr);
                            for (std::uint32_t i = 0; i < pw * ph; ++i) std::fwrite(px + 4 * i, 1, 3, f);
                            std::fclose(f);
                        }
                    }
                    to_layout(cmd_, shown->img, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                }
            } else {  // a frame the GPU never drew: the local memory's
                mrp_last_ = nullptr;
                std::vector<std::uint32_t> rgba;
                int rw = 0, rh = 0;
                if (gs::read_display(gs, crtc, rgba, rw, rh)) {
                    pw = static_cast<std::uint32_t>(rw);
                    ph = static_cast<std::uint32_t>(rh);
                    shown = present_target(pw, ph);
                    VkBuffer buf;
                    VkDeviceSize off;
                    std::uint8_t* dst = shown != nullptr ? stage(static_cast<VkDeviceSize>(pw) * ph * 4, buf, off) : nullptr;
                    if (dst != nullptr) {
                        std::memcpy(dst, rgba.data(), static_cast<std::size_t>(pw) * ph * 4);
                        to_layout(cmd_, shown->img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
                        VkBufferImageCopy region{};
                        region.bufferOffset = off;
                        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
                        region.imageExtent = {pw, ph, 1};
                        vkCmdCopyBufferToImage(cmd_, buf, shown->img.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
                        to_layout(cmd_, shown->img, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                    } else {
                        shown = nullptr;
                    }
                }
            }
        }
    }
    pass_outside(0, nullptr);
    submit_slot();
    publish(shown, pw, ph);
    slot_i_ = (slot_i_ + 1) % kSlots;
    begin_slot();
    passes_.vsync(
        vsyncs_,
        [](std::uint64_t k) {
            static const char* const kinds[] = {"?", "world ties, shrubs", "mobys", "tfrags", "VU1, other", "effects", "EE, not sprites", "EE sprites", "sky",
                                                "EE, not sprites, the depth only", "EE, not sprites, DATE", "EE, not sprites, blended"};
            static const char* const outside[] = {"?", "the copy its textures read", "the picture shown (cleared, copied), the vsync's rest"};
            char b[128];
            if ((k >> 63) == 0) {
                std::snprintf(b, sizeof b, "outside: block %04x %llu x %llu, %s", static_cast<unsigned>(k & 0x3fff), static_cast<unsigned long long>((k >> 24) & 0xfffff),
                              static_cast<unsigned long long>((k >> 44) & 0x3fff), outside[std::min<std::uint64_t>((k >> 58) & 15, 2)]);
                return std::string(b);
            }
            std::snprintf(b, sizeof b, "block %04x psm %02x %llu x %llu, %s: %s", static_cast<unsigned>(k & 0x3fff), static_cast<unsigned>((k >> 14) & 0x3f),
                          static_cast<unsigned long long>((k >> 24) & 0xfffff), static_cast<unsigned long long>((k >> 44) & 0x3fff),
                          (k >> 20 & 1) != 0 ? "the MRP's" : "the replica's", kinds[(k >> 58) & 15]);
            return std::string(b);
        },
        [](std::uint64_t k) { return (k >> 63) == 0 ? 0 : ((k >> 24) & 0xfffff) * ((k >> 44) & 0x3fff); });

    // textures unused for a while (and done on the GPU) freed
    reclaim_textures(vsyncs_ % 120 == 0);
    if (vsyncs_ % 60 == 0) {  // (published for the debug tools; printed with RAC2_GPU_STATS)
        GsStats& g = g_gs_stats;
        g.prims = st_prims_, g.draws = st_draws_, g.tex_up = st_tex_up_, g.copies = st_copies_, g.fetches = st_fetches_;
        g.downloads = st_downloads_, g.textures = texs_.size(), g.targets = rts_.size(), g.fence_us = st_fence_us_, g.lock_us = st_lock_us_;
        g.vsync = vsyncs_;
    }
    if (!stats_ && vsyncs_ % 60 == 0) {
        st_fence_us_ = st_lock_us_ = 0;
        st_prims_ = st_draws_ = st_tex_up_ = st_copies_ = st_fetches_ = st_t8_ = st_downloads_ = st_rows_up_ = 0;
    }
    if (stats_ && vsyncs_ % 60 == 0) {
        std::fprintf(stderr, "[gs-vk] waits over 60 vsyncs: fence %.1f ms, queue lock %.1f ms\n", st_fence_us_ / 1000.0, st_lock_us_ / 1000.0);
        st_fence_us_ = st_lock_us_ = 0;
        std::fprintf(stderr, "[gs-vk] vsync %llu: %llu prims, %llu draws, %llu texture uploads, %llu copies, %llu in-place reads, %llu T8-in-frame, %llu downloads, %llu rows up; %zu textures, %zu targets\n",
                     static_cast<unsigned long long>(vsyncs_), static_cast<unsigned long long>(st_prims_), static_cast<unsigned long long>(st_draws_),
                     static_cast<unsigned long long>(st_tex_up_), static_cast<unsigned long long>(st_copies_),
                     static_cast<unsigned long long>(st_fetches_), static_cast<unsigned long long>(st_t8_), static_cast<unsigned long long>(st_downloads_), static_cast<unsigned long long>(st_rows_up_), texs_.size(), rts_.size());
        std::fprintf(stderr, "[gs-vk]   batch breaks: room %llu pipe %llu set %llu tex %llu region %llu flags %llu other-push %llu scissor %llu depth/blend-const %llu; overlaps (AFAIL, reads) %llu, AFAIL one half %llu\n",
                     (unsigned long long)st_break_[0], (unsigned long long)st_break_[1], (unsigned long long)st_break_[2], (unsigned long long)st_break_[3],
                     (unsigned long long)st_break_[4], (unsigned long long)st_break_[5], (unsigned long long)st_break_[6], (unsigned long long)st_break_[7],
                     (unsigned long long)st_break_[8], (unsigned long long)st_two_breaks_, (unsigned long long)st_two_one_);
        for (auto& b : st_break_) b = 0;
        st_two_breaks_ = st_two_one_ = 0;
        st_prims_ = st_draws_ = st_tex_up_ = st_copies_ = st_fetches_ = st_t8_ = st_downloads_ = st_rows_up_ = 0;
    }
}

bool VkGs::picture(GpuPicture& out) {
    std::lock_guard<std::mutex> lock(pic_m_);
    if (latest_.handle == nullptr) return false;
    out = latest_;
    return true;
}

}  // namespace

std::unique_ptr<GsRenderer> create_vulkan_gs(const VkContext& c, std::string& error) {
    auto gs = std::make_unique<VkGs>(c);
    if (!gs->init(error)) return nullptr;
    return gs;
}

std::unique_ptr<GsRenderer> create_vulkan_gs(Renderer& renderer, std::string& error) {
    VkContext c;
    if (!vulkan_context(renderer, c)) {
        error = "not a Vulkan renderer";
        return nullptr;
    }
    return create_vulkan_gs(c, error);
}

}  // namespace rac2::render
