// The GS core's device on Vulkan (gs/gs_device.h): images, buffers, the pipelines (one per key: the blend, the write mask,
// the shaders), one command buffer per slot (and one before it, for the textures' uploads), dynamic rendering. A target read
// pixel by pixel (gs_fetch / gs_dst.frag) is an input attachment, with VK_KHR_dynamic_rendering_local_read.
#include "render/gs/gs_core.h"
#include "render/gs_renderer.h"
#include "render/vk/vk_context.h"
#include "render/vk/vk_gpu_timer.h"
#include "render/vk/vk_look.h"
#include "render/vk/vk_tfrag.h"
#include "rac_game/prof.h"
#include <rac/profiler/stall_dump.h>
#include "platform/platform.h"
#include "native/world_cast.h"
#if RAC2_HAS_NATIVE_DRAW
#include "native/world_draw.h"
#if RAC2_MATERIALS
#include "native/materials.h"
#endif
#endif

#include <runtime/mrp/sun_look.h>
#include <runtime/mrp/tfrag_mrp.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <string>
#include <string_view>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <unordered_map>
#include <utility>
#include <vector>

namespace rac2::render {

#if RAC2_HAS_NATIVE_DRAW
std::unique_ptr<rac::gpu::Device> create_engine_device(const VkContext& c);  // (vk_gs_facade.cpp)
#endif
namespace {

const std::uint32_t kGsVert[] = {
#include "gs.vert.spv.inc"
};
const std::uint32_t kGsFrag[] = {
#include "gs.frag.spv.inc"
};
const std::uint32_t kGsFragNoPal[] = {
#include "gs.frag.nopal.spv.inc"
};
const std::uint32_t kGsEarlyFrag[] = {
#include "gs_early.frag.spv.inc"
};
const std::uint32_t kGsEarlyFragNoPal[] = {
#include "gs_early.frag.nopal.spv.inc"
};
const std::uint32_t kGsSimpleFrag[] = {
#include "gs_simple.frag.spv.inc"
};
const std::uint32_t kGsSimpleFragNoPal[] = {
#include "gs_simple.frag.nopal.spv.inc"
};
const std::uint32_t kGsSimpleEarlyFrag[] = {
#include "gs_simple_early.frag.spv.inc"
};
const std::uint32_t kGsSimpleEarlyFragNoPal[] = {
#include "gs_simple_early.frag.nopal.spv.inc"
};
const std::uint32_t kMrpTieVert[] = {
#include "mrp_tie.vert.spv.inc"
};
const std::uint32_t kMrpTieCheckVert[] = {
#include "mrp_tie_check.vert.spv.inc"
};
const std::uint32_t kMrpTieInstVert[] = {
#include "mrp_tie_inst.vert.spv.inc"
};
const std::uint32_t kMrpGsVert[] = {
#include "mrp_gs.vert.spv.inc"
};
const std::uint32_t kMrpGszVert[] = {
#include "mrp_gsz.vert.spv.inc"
};
// (the MRP's ambient occlusion, docs/mrp-ao.md)
const std::uint32_t kMrpAoVert[] = {
#include "mrp_ao.vert.spv.inc"
};
const std::uint32_t kMrpMxaoPyrFrag[] = {
#include "mrp_mxao_pyr.frag.spv.inc"
};
const std::uint32_t kMrpMxaoFrag[] = {
#include "mrp_mxao.frag.spv.inc"
};
const std::uint32_t kMrpAoBlurFrag[] = {
#include "mrp_ao_blur.frag.spv.inc"
};
const std::uint32_t kMrpAoModesFrag[] = {
#include "mrp_ao_modes.frag.spv.inc"
};
// (the sun's shadows, docs/mrp-sun.md: the 3D's vertices into its maps)
const std::uint32_t kMrpCastGsVert[] = {
#include "mrp_cast_gs.vert.spv.inc"
};
const std::uint32_t kMrpCastGszVert[] = {
#include "mrp_cast_gsz.vert.spv.inc"
};
const std::uint32_t kMrpCastTieVert[] = {
#include "mrp_cast_tie.vert.spv.inc"
};
const std::uint32_t kMrpCastTieInstVert[] = {
#include "mrp_cast_tie_inst.vert.spv.inc"
};
const std::uint32_t kGsFetchFrag[] = {
#include "gs_fetch.frag.spv.inc"
};
const std::uint32_t kGsFetchFragNoPal[] = {
#include "gs_fetch.frag.nopal.spv.inc"
};
const std::uint32_t kGsDstFrag[] = {
#include "gs_dst.frag.spv.inc"
};
const std::uint32_t kGsDstFragNoPal[] = {
#include "gs_dst.frag.nopal.spv.inc"
};
const std::uint32_t kTieVert[] = {
#include "tie.vert.spv.inc"
};
const std::uint32_t kTieCheckVert[] = {
#include "tie_check.vert.spv.inc"
};

constexpr VkFormat kColorFormat = VK_FORMAT_R8G8B8A8_UNORM;
constexpr VkFormat kDepthFormat = VK_FORMAT_D32_SFLOAT;
// (caps().ao_marks, RAC2_AO_MOBY set: the MRP's depth with a stencil, the mobys' pixels marked in it -- docs/mrp-ao.md)
constexpr VkFormat kDepthStencilFormat = VK_FORMAT_D32_SFLOAT_S8_UINT;
#if RAC2_MATERIALS
constexpr std::uint32_t kMaterial = 1u << 30;
const std::uint32_t kMaterialFrag[] = {
#include "mrp_material.frag.spv.inc"
};
#endif
constexpr std::uint32_t kPipeStencil = 1u << 31;  // (the device's own pipeline key bit: the depth attachment kDepthStencilFormat)

template <class T>
T vk_struct(VkStructureType type) {
    T t{};
    t.sType = type;
    return t;
}

struct VkImg final : GsImage {
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory mem = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkDescriptorSet set = VK_NULL_HANDLE;    // (sampled images; a target's colour with local read: its input attachment)
    VkDescriptorSet fbset = VK_NULL_HANDLE;  // (a target's colour with local read: its input attachment as set 1, gs_dst.frag's)
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
    bool input_att = false;  // made an input attachment too: drawn in att_layout_ (RENDERING_LOCAL_READ with local read), else COLOR_ATTACHMENT_OPTIMAL
    VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT;
    VkImageView depth_view = VK_NULL_HANDLE, stencil_view = VK_NULL_HANDLE;  // (a depth with a stencil: each aspect's own, sampled)
    VkPicture pic;  // (Present)
    std::uint32_t sub_key = 0;  // (a texture in a shared block, VkGsDevice::sub_alloc: its type and size class; 0 its own memory)
    VkDeviceMemory sub_mem = VK_NULL_HANDLE;  // (the block)
    VkDeviceSize sub_off = 0;
};

struct VkBuf final : GsBuffer {
    VkBuffer buf = VK_NULL_HANDLE;
    VkDeviceMemory mem = VK_NULL_HANDLE;
};

VkImg* img(GsImage* im) { return static_cast<VkImg*>(im); }
const VkImg* img(const GsImage* im) { return static_cast<const VkImg*>(im); }

// (the MRP's tfrags, vk_tfrag.h) VkTfrag as the core's GsTfrag: its output a vertex buffer the device draws from
class VkGsTfrag final : public GsTfrag {
public:
    VkTfrag t;
    VkBuf outs[kGsSlots];  // (not owned: t's)
    bool verify() const override { return t.verify(); }
    std::uint32_t add(int slot, const mrp::TfragDraw& d, std::uint64_t xyoff, bool flat, bool& fresh) override {
        const std::uint32_t r = t.add(slot, d, xyoff, flat, fresh);
        t.st_cpu_ = st_cpu_;
        return r;
    }
    void expect(int slot, const mrp::TfragDraw& d, std::uint32_t group, std::uint32_t first, std::uint64_t xyoff, bool flat) override {
        t.expect(slot, d, group, first, xyoff, flat);
    }
    void fit(const mrp::TfragDraw& d, double sums[5]) override { VkTfrag::fit(d, sums); }
    const GsBuffer* out(int slot) override {
        VkBuf& b = outs[static_cast<std::size_t>(slot)];
        b.buf = t.out(slot);
        return &b;
    }
    void report(std::uint64_t vsync) override {
        t.st_cpu_ = st_cpu_;
        std::copy(std::begin(st_cpu_why_), std::end(st_cpu_why_), std::begin(t.st_cpu_why_));
        t.report(vsync);
    }
};
VkBuffer vbuf(const GsBuffer* b) { return static_cast<const VkBuf*>(b)->buf; }

class VkGsDevice final : public GsDevice {
public:
    explicit VkGsDevice(const VkContext& c) : c_(c), dev_(c.device) {}
    ~VkGsDevice() override;

    bool init(bool tie, bool tie_verify, std::string& error) override;
    const GsCaps& caps() const override { return caps_; }
    const char* tag() const override { return "gs-vk"; }

    GsBuffer* make_buffer(GsBufferKind kind, std::uint64_t size) override;
    void destroy(GsBuffer* b) override;
    GsImage* make_image(GsImageKind kind, std::uint32_t w, std::uint32_t h) override;
    void destroy(GsImage* im) override;
    const void* picture(GsImage* present) override { return &img(present)->pic; }
    bool set_tie_buffers(int slot, GsBuffer* templates, GsBuffer* instances, GsBuffer* check) override;
    void use_tie(bool on) override { tie_on_ = on; }

    void wait_slot(int slot) override;
    void begin_slot(int slot) override;
    std::uint64_t submit_slot(int slot) override;
    void wait_idle() override;

    void clear_texture(GsImage* tex) override;
    void clear_depth(GsImage* depth) override;
    void upload_rows(GsImage* target, GsImage* copy, const GsBuffer* src, std::uint64_t off, std::uint32_t w, std::uint32_t y0, std::uint32_t y1,
                     float sx, float sy) override;
    void copy_regions(GsImage* target, GsImage* copy, const std::vector<GsRect>& regions) override;
    void read_rows(GsImage* target, GsImage* copy, std::uint32_t w, std::uint32_t y0, std::uint32_t y1, float sx, float sy, GsBuffer* dst) override;
    void upload_texture(GsImage* tex, const GsBuffer* src, std::uint64_t off) override;
    void begin_rendering(GsImage* target, GsImage* depth) override;
    void end_rendering() override {
        passes_.mark(cmd_, slot_i_, 0, false);
        vkCmdEndRendering(cmd_);
    }
    bool draw(const GsDrawKey& k, const GsBuffer* vb, std::uint32_t first, std::uint32_t count, const std::uint32_t* pal) override;
    bool draw_indexed(const GsDrawKey& k, const GsBuffer* vb, const GsBuffer* ib, std::uint32_t first, std::uint32_t count, const std::uint32_t* pal) override;
    bool draw_instanced(const GsDrawKey& k, const GsBuffer* refs, const GsBuffer* ib, const GsBuffer* inst, std::uint32_t first, std::uint32_t count,
                        std::int32_t vbase, std::uint32_t first_inst, std::uint32_t ninst, const std::uint32_t* pal) override;
    bool bind_draw(const GsDrawKey& k, const GsBuffer* vb, const std::uint32_t* pal);  // (draw's state: false, no pipeline)
    bool indices_inside(const GsBuffer* ib, std::uint32_t first, std::uint32_t count);
    bool index_range_said_ = false;
    VkBuffer bound_ibuf_ = VK_NULL_HANDLE, bound_vbuf1_ = VK_NULL_HANDLE;  // (vbuf1: binding 1, kGsPipeInst's instances)
    void present_copy(GsImage* target, GsImage* shown, std::int32_t sx, std::int32_t sy, std::int32_t w, std::int32_t h) override;
    void present_upload(GsImage* shown, const GsBuffer* src, std::uint64_t off) override;
    void read_image(GsImage* im, GsBuffer* dst) override;

    bool init_mrp(bool tie_verify, std::string& error) override;
    GsTfrag* tfrag() override { return tfrag_on_ ? &tfrag_ : nullptr; }
    void warm_pipelines() override;
    void clear_target(GsImage* color) override;
    void copy_image(GsImage* src, GsRect s, GsImage* dst, std::int32_t dx, std::int32_t dy) override;
    void blit_image(GsImage* src, GsRect s, GsImage* dst, GsRect d, bool linear) override;
    void sample(GsImage* im) override {
        if (img(im)->layout != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) to_layout(cmd_, *img(im), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }
    bool sampled(const GsImage* im) const override { return img(im)->layout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL; }
    void present_begin(GsImage* shown, bool clear) override;
    bool ambient_occlusion(GsImage* color, GsImage* depth, const GsAo& ao) override;
    bool sun_shadows(GsImage* color, GsImage* depth, const GsShadows& s) override;
#if RAC2_HAS_NATIVE_DRAW
    rac::gpu::Device* scene_device() override;
#endif
    void casters_forget() override { casters_.clear(); }
    bool sun_rays(GsImage* color, GsImage* depth, const GsRays& r) override;
    void present_end(GsImage* shown) override { to_layout(cmd_, *img(shown), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL); }
    bool passes_on() const override { return passes_.on(); }
    void pass_mark(std::uint64_t key, bool inside) override { passes_.mark(cmd_, slot_i_, key, inside); }
    std::uint64_t pass_key() const override { return passes_.key(); }
    void pass_vsync(std::uint64_t vsync, std::string (*name)(std::uint64_t), std::uint64_t (*px)(std::uint64_t)) override {
        passes_.vsync(vsync, name, px);
    }

private:
#if RAC2_MATERIALS
    // Descriptor sets and storage are allocated only for views with marked objects or point lights.
    struct MaterialView {
        GsBuffer* buffer = nullptr;
        VkDescriptorSet set = VK_NULL_HANDLE;
    };
    VkDescriptorSetLayout material_set_ = VK_NULL_HANDLE;
    VkPipelineLayout material_layout_ = VK_NULL_HANDLE;
    VkShaderModule material_frag_ = VK_NULL_HANDLE;
    VkDescriptorPool material_pool_ = VK_NULL_HANDLE;
    VkDescriptorSet material_now_ = VK_NULL_HANDLE;
    bool material_failed_ = false;
    bool prepare_material();
    bool init_material();
#endif
    struct Slot {
        VkCommandPool pool = VK_NULL_HANDLE;
        VkCommandBuffer cmd = VK_NULL_HANDLE, up = VK_NULL_HANDLE;
        VkFence fence = VK_NULL_HANDLE;
        bool submitted = false;
        bool up_used = false;
        VkDescriptorSet tie_set = VK_NULL_HANDLE;
#if RAC2_MATERIALS
        std::vector<MaterialView> materials;
        size_t used = 0;
#endif
    };

    std::uint32_t memory_type(std::uint32_t type_bits, VkMemoryPropertyFlags want) const;
    void to_layout(VkCommandBuffer cmd, VkImg& im, VkImageLayout to);
    VkPipeline pipeline(std::uint32_t key);

    VkContext c_;
    VkDevice dev_;
    GsCaps caps_;
    bool tie_verify_ = false, tie_on_ = false;
    VkPhysicalDeviceMemoryProperties memprops_{};
    VkDescriptorSetLayout set_layout_ = VK_NULL_HANDLE, fb_layout_ = VK_NULL_HANDLE, tie_layout_ = VK_NULL_HANDLE;
    VkPipelineLayout layout_ = VK_NULL_HANDLE;
    VkDescriptorPool pool_ = VK_NULL_HANDLE;
    VkSampler sampler_ = VK_NULL_HANDLE;
    VkShaderModule vert_ = VK_NULL_HANDLE, frag_ = VK_NULL_HANDLE, fetch_frag_ = VK_NULL_HANDLE, dst_frag_ = VK_NULL_HANDLE,
                   tie_vert_ = VK_NULL_HANDLE, early_frag_ = VK_NULL_HANDLE,
                   simple_frag_ = VK_NULL_HANDLE, simple_early_frag_ = VK_NULL_HANDLE;
    // (the MRP's frame) mrp_tie.vert, mrp_gs.vert (the depth from 1 / w), mrp_gsz.vert (from the GS's Z)
    VkShaderModule mrp_tie_inst_vert_ = VK_NULL_HANDLE;  // (kGsPipeInst; none with RAC2_MRP_TIE_VERIFY)
    VkShaderModule mrp_tie_vert_ = VK_NULL_HANDLE, mrp_gs_vert_ = VK_NULL_HANDLE, mrp_gsz_vert_ = VK_NULL_HANDLE;
    VkGsTfrag tfrag_;
    bool tfrag_on_ = false;
    // (the MRP's ambient occlusion, docs/mrp-ao.md) its pipelines (the pyramid's level 1, the occlusion, the blur into the occlusion's
    // copy, the blur multiplying the target), their layout and sets (a ring per slot), its images (the pyramid with its mips and
    // its level 0's view, the occlusion, the first blur's) and samplers
    struct AoImg {
        VkImage image = VK_NULL_HANDLE;
        VkDeviceMemory mem = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE, view0 = VK_NULL_HANDLE;
        std::uint32_t w = 0, h = 0, mips = 0;
        VkFormat fmt = VK_FORMAT_UNDEFINED;
        VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
    };
    bool ao_init();
    bool ao_image(AoImg& im, VkFormat fmt, std::uint32_t w, std::uint32_t h, std::uint32_t mips);
    void ao_free(AoImg& im);
    void ao_layout(AoImg& im, VkImageLayout to);
    void ao_pass(VkImageView view, VkFormat fmt, std::uint32_t w, std::uint32_t h, VkPipeline pipe, VkImageView src, const void* push);
    bool ao_ready_ = false, ao_failed_ = false;
    bool ao_marks_ = false;           // (caps().ao_marks: RAC2_AO_MOBY set, the format supported) the MRP depth with a stencil
    bool rendering_stencil_ = false;  // (the depth attachment being drawn into has one)
    AoImg ao_nomarks_;                // (the blur's marks when the depth has none: an R8_UINT texel, 0)
    VkDescriptorSetLayout ao_set_layout_ = VK_NULL_HANDLE;
    VkPipelineLayout ao_layout_ = VK_NULL_HANDLE;
    VkShaderModule ao_mods_[5] = {};
    VkPipeline ao_pyr_pipe_ = VK_NULL_HANDLE, ao_mx_pipe_ = VK_NULL_HANDLE, ao_blur_pipe_ = VK_NULL_HANDLE, ao_mul_pipe_ = VK_NULL_HANDLE,
               ao_show_pipe_ = VK_NULL_HANDLE;
    VkPipeline ao_mx2_pipe_ = VK_NULL_HANDLE, ao_blur2_pipe_ = VK_NULL_HANDLE;  // (MXAO 1/2's: RG16F, the occlusion and its distance)
    VkPipeline ao_modes_pipe_ = VK_NULL_HANDLE;  // (the engine's other modes, GsAo::shader 1 .. 4: kAoBody, R8 at the region's size)
    VkSampler ao_near_ = VK_NULL_HANDLE, ao_lin_ = VK_NULL_HANDLE;
    // the passes' images, a set per size: the game's 3D and a cutscene's smaller target both take the occlusion each vsync,
    // and one set remade at each size change waited for the GPU twice a vsync and freed images the slot being recorded still
    // drew with (a GPUVM fault, the device lost). A set put out of use is freed kGsSlots + 1 slot starts later.
    struct AoSet {
        AoImg pyr, occ, tmp;
        std::uint64_t used = 0;
    };
    static constexpr int kAoSizes = 4;
    std::array<AoSet, kAoSizes> ao_imgs_{};
    std::uint64_t ao_use_ = 0;
    AoSet& ao_set(std::uint32_t aw, std::uint32_t ah, VkFormat ofmt, std::uint32_t tw, std::uint32_t th, std::uint32_t pmips);
    bool ao_modes(VkImg& color, VkImg& depth, const GsAo& ao);
    struct AoDead {
        AoImg img;
        int starts;  // slot starts left before it is freed
    };
    std::vector<AoDead> ao_dead_;
    VkImageView ao_depth_view_ = VK_NULL_HANDLE;  // (the pass's: the depth image's view)
    VkImageView ao_marks_view_ = VK_NULL_HANDLE;  // (the pass's: the depth's stencil, the mobys' marks; else ao_nomarks_)
    bool ao_marks_bind(VkImg& depth);
    void ao_marks_clear(VkImg& depth);
    static constexpr int kAoSets = 32;  // (a slot's: 4 an application, MXAO 1/2's 5)
    std::array<std::array<VkDescriptorSet, kAoSets>, kGsSlots> ao_sets_{};
    std::array<int, kGsSlots> ao_next_{};
    // (the sun's shadows and rays, docs/mrp-sun.md) their passes, and the frame's casters: the draws with kGsPipeCast, as they were recorded
    VkLook look_;
    struct Caster {
        std::uint32_t pipe = 0;  // (cast_key's)
        const VkImg* target = nullptr;
        VkDescriptorSet tex = VK_NULL_HANDLE, tie = VK_NULL_HANDLE;
        VkBuffer vb = VK_NULL_HANDLE, vb1 = VK_NULL_HANDLE, ib = VK_NULL_HANDLE;
        std::uint32_t first = 0, count = 0, first_inst = 0, ninst = 1;
        std::int32_t vbase = 0;
        int slot = 0;
        GsPush push{};
    };
    static constexpr std::size_t kMostCasters = 1 << 15;
    std::vector<Caster> casters_;
    std::array<int, kGsSlots> lent_{-1, -1, -1};  // (a slot's buffers drawn from by this later one: free once that is done too)
    VkPipelineLayout cast_layout_ = VK_NULL_HANDLE;
    std::array<VkShaderModule, 4> cast_verts_{};  // (gs, gsz, tie, tie_inst)
    bool cast_failed_ = false;
    bool look_init();
    bool cast_init();
    void cast(const GsDrawKey& k, Caster c);
#if RAC2_HAS_NATIVE_DRAW
    std::unique_ptr<native::WorldCaster> world_;  // (the level's own geometry in the maps: made with the first shadows)
    bool world_fresh_ = true;                     // (not used in this slot yet)
    // The engine's device on this one's commands, for the world it draws (native/world_draw.h; made with the first scene)
    struct Scene final : native::SceneHost {
        explicit Scene(VkGsDevice& of) : d(of) {}
        void scene_begin() override;
        bool scene_join() override;
        void scene_end() override;
        VkGsDevice& d;
        std::unique_ptr<rac::gpu::Device> device;
        bool tried = false, fresh = true, joined = false;
    };
    Scene scene_{*this};
#endif
    void unbind();  // (after passes of other layouts: what the GS's draws had bound is bound again at their next)
    VkImageLayout att_layout_ = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;  // a target's colour while drawn
    VkPipelineCache cache_ = VK_NULL_HANDLE;
    // (0.1: solid 60; RAC2_PIPE_WARM, 1 by default: the data folder's gpu-cache/; a path: that folder; 0: none, as before) A pipeline was
    // made the first time a draw wanted it, on the drawing thread: 15 .. 55 ms each for a third of a level's 30 .. 40 (level 9's at vsync
    // 4,353: its frame 28 .. 80 ms). Now each key made is noted in gs-pipelines.keys, the pipeline cache's data kept in gs-pipelines.cache
    // when the device goes, and both read back at the next start: the keys' pipelines made before the first frame, from the cache.
    std::filesystem::path warm_dir_;
    bool warming_ = false, cache_dirty_ = false;
    std::FILE* warm_keys_ = nullptr;  // (the keys file, appended to)
    void warm_note(std::uint32_t key);
    void warm_save();
    // The textures' memory in shared blocks (RAC2_TEX_SUBALLOC, 1 by default; 0: an allocation each, as before). A level makes and
    // frees thousands of small textures; each vkAllocateMemory was a kernel buffer object, dearer as they piled up (0.45 ms on
    // average on level 4, 0.8 s of the drawing thread every 4 s). Power-of-two size classes from 4 KB to 4 MB, each aligned to
    // its size, carved from 32 MB blocks; a freed one kept for the next of its class. The blocks freed with
    // the device; those no texture is in also when an allocation fails (allocate), or nothing else could ever have their memory.
    struct SubBlock {
        VkDeviceMemory mem = VK_NULL_HANDLE;
        VkDeviceSize used = 0;
        std::uint32_t live = 0;  // the textures in it
    };
    static constexpr VkDeviceSize kSubBlock = 32ull << 20, kSubMax = 4ull << 20;
    std::vector<SubBlock> sub_blocks_;
    std::unordered_map<std::uint32_t, std::size_t> sub_cur_;  // (by memory type: the block being carved)
    std::unordered_map<std::uint32_t, std::vector<std::pair<VkDeviceMemory, VkDeviceSize>>> sub_free_;  // (by type << 8 | class)
    bool sub_on_ = [] {
        const char* e = std::getenv("RAC2_TEX_SUBALLOC");
        return e == nullptr || e[0] != '0';
    }();
    bool sub_alloc(const VkMemoryRequirements& req, std::uint32_t type, VkDeviceMemory& mem, VkDeviceSize& off, std::uint32_t& key);
    SubBlock& block_of(VkDeviceMemory mem) {
        return *std::find_if(sub_blocks_.begin(), sub_blocks_.end(), [mem](const SubBlock& b) { return b.mem == mem; });
    }
    bool drop_empty_blocks();
    bool allocate(const VkMemoryAllocateInfo& mai, VkDeviceMemory& mem);
    std::unordered_map<std::uint32_t, VkPipeline> pipes_;
    // (the last pipelines looked up: the next draw's mostly; pipelines live as long as this)
    std::uint32_t pipe_key_[2] = {~0u, ~0u};
    VkPipeline pipe_val_[2] = {VK_NULL_HANDLE, VK_NULL_HANDLE};
    unsigned pipe_next_ = 0;

    std::array<Slot, kGsSlots> slots_{};
    int slot_i_ = 0;
    VkCommandBuffer cmd_ = VK_NULL_HANDLE;
    VkImg* target_ = nullptr;  // (the rendering's)

    // what the command buffer has bound
    VkPipeline bound_pipe_ = VK_NULL_HANDLE;
    VkDescriptorSet bound_set_ = VK_NULL_HANDLE, bound_fbset_ = VK_NULL_HANDLE;
    VkBuffer bound_vbuf_ = VK_NULL_HANDLE;
    GsPush bound_push_{};
    bool push_valid_ = false;
    std::uint32_t bound_pal_ = 0;
    VkRect2D bound_sc_{};
    int bound_cmp_ = -1, bound_dwrite_ = -1;
    float bound_bconst_ = -1.0f;
    GpuTimer timer_;  // (the profiler: each command buffer slot's GPU time)
    GpuPassTimer passes_;  // (RAC2_GPU_PASSES: the GPU's time by rendering instance and by kind)
};

VkGsDevice::~VkGsDevice() {
    if (dev_ == VK_NULL_HANDLE) return;
    wait_idle();
    timer_.destroy();
    passes_.destroy();
    if (tfrag_on_) tfrag_.t.destroy();
    for (AoSet& st : ao_imgs_)
        for (AoImg* im : {&st.pyr, &st.occ, &st.tmp}) ao_free(*im);
    ao_free(ao_nomarks_);
    for (AoDead& d : ao_dead_) ao_free(d.img);
    for (VkPipeline p : {ao_pyr_pipe_, ao_mx_pipe_, ao_blur_pipe_, ao_mx2_pipe_, ao_blur2_pipe_, ao_mul_pipe_, ao_show_pipe_, ao_modes_pipe_})
        if (p) vkDestroyPipeline(dev_, p, nullptr);
    for (VkShaderModule m : ao_mods_)
        if (m) vkDestroyShaderModule(dev_, m, nullptr);
    for (VkSampler sm : {ao_near_, ao_lin_})
        if (sm) vkDestroySampler(dev_, sm, nullptr);
    if (ao_layout_) vkDestroyPipelineLayout(dev_, ao_layout_, nullptr);
    if (ao_set_layout_) vkDestroyDescriptorSetLayout(dev_, ao_set_layout_, nullptr);
#if RAC2_HAS_NATIVE_DRAW
    world_.reset();
    native::scene_gone();
    scene_.device.reset();
#endif
#if RAC2_MATERIALS
    if (material_pool_) vkDestroyDescriptorPool(dev_, material_pool_, nullptr);
    for (auto& s : slots_) for (auto& view : s.materials) destroy(view.buffer);
    if (material_frag_) vkDestroyShaderModule(dev_, material_frag_, nullptr);
    if (material_layout_) vkDestroyPipelineLayout(dev_, material_layout_, nullptr);
    if (material_set_) vkDestroyDescriptorSetLayout(dev_, material_set_, nullptr);
#endif
    look_.destroy();
    for (VkShaderModule m : cast_verts_)
        if (m) vkDestroyShaderModule(dev_, m, nullptr);
    if (cast_layout_) vkDestroyPipelineLayout(dev_, cast_layout_, nullptr);
    for (Slot& s : slots_) {
        if (s.fence) vkDestroyFence(dev_, s.fence, nullptr);
        if (s.pool) vkDestroyCommandPool(dev_, s.pool, nullptr);
    }
    warm_save();
    for (auto& [k, p] : pipes_)
        if (p) vkDestroyPipeline(dev_, p, nullptr);
    if (cache_) vkDestroyPipelineCache(dev_, cache_, nullptr);
    for (VkShaderModule m : {vert_, frag_, fetch_frag_, dst_frag_, tie_vert_, early_frag_, simple_frag_, simple_early_frag_, mrp_tie_vert_, mrp_tie_inst_vert_, mrp_gs_vert_,
                           mrp_gsz_vert_})
        if (m) vkDestroyShaderModule(dev_, m, nullptr);
    if (sampler_) vkDestroySampler(dev_, sampler_, nullptr);
    if (pool_) vkDestroyDescriptorPool(dev_, pool_, nullptr);
    if (layout_) vkDestroyPipelineLayout(dev_, layout_, nullptr);
    for (VkDescriptorSetLayout l : {set_layout_, fb_layout_, tie_layout_})
        if (l) vkDestroyDescriptorSetLayout(dev_, l, nullptr);
    for (SubBlock& b : sub_blocks_)
        if (b.mem) vkFreeMemory(dev_, b.mem, nullptr);
    sub_blocks_.clear();
}

// The shared blocks no texture is in given back; false: none
bool VkGsDevice::drop_empty_blocks() {
    std::vector<SubBlock> left;
    std::unordered_map<std::uint32_t, std::size_t> cur;
    for (std::size_t i = 0; i < sub_blocks_.size(); ++i) {
        const SubBlock& b = sub_blocks_[i];
        if (b.live == 0) {
            for (auto& [k, fl] : sub_free_) std::erase_if(fl, [&b](const auto& f) { return f.first == b.mem; });
            vkFreeMemory(dev_, b.mem, nullptr);
            continue;
        }
        for (const auto& [type, at] : sub_cur_)
            if (at == i) cur[type] = left.size();
        left.push_back(b);
    }
    if (left.size() == sub_blocks_.size()) return false;
    sub_blocks_ = std::move(left);
    sub_cur_ = std::move(cur);
    return true;
}

// Device memory; when there is none, once more without the empty blocks
bool VkGsDevice::allocate(const VkMemoryAllocateInfo& mai, VkDeviceMemory& mem) {
    if (vkAllocateMemory(dev_, &mai, nullptr, &mem) == VK_SUCCESS) return true;
    if (drop_empty_blocks() && vkAllocateMemory(dev_, &mai, nullptr, &mem) == VK_SUCCESS) return true;
    mem = VK_NULL_HANDLE;
    return false;
}

bool VkGsDevice::sub_alloc(const VkMemoryRequirements& req, std::uint32_t type, VkDeviceMemory& mem, VkDeviceSize& off, std::uint32_t& key) {
    VkDeviceSize size = 4096;
    int cls = 12;
    while (size < req.size || size < req.alignment) size <<= 1, ++cls;
    if (size > kSubMax || type > 0xffffffu) return false;
    key = type << 8 | static_cast<std::uint32_t>(cls);
    auto& fl = sub_free_[key];
    if (!fl.empty()) {
        mem = fl.back().first;
        off = fl.back().second;
        fl.pop_back();
        ++block_of(mem).live;
        return true;
    }
    auto cur = sub_cur_.find(type);
    SubBlock* b = cur != sub_cur_.end() ? &sub_blocks_[cur->second] : nullptr;
    if (b == nullptr || ((b->used + size - 1) & ~(size - 1)) + size > kSubBlock) {
        auto mai = vk_struct<VkMemoryAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO);
        mai.allocationSize = kSubBlock;
        mai.memoryTypeIndex = type;
        SubBlock nb;
        if (!allocate(mai, nb.mem)) return false;
        sub_blocks_.push_back(nb);
        sub_cur_[type] = sub_blocks_.size() - 1;
        b = &sub_blocks_.back();
    }
    off = (b->used + size - 1) & ~(size - 1);
    b->used = off + size;
    ++b->live;
    mem = b->mem;
    return true;
}

std::uint32_t VkGsDevice::memory_type(std::uint32_t type_bits, VkMemoryPropertyFlags want) const {
    for (std::uint32_t i = 0; i < memprops_.memoryTypeCount; ++i)
        if ((type_bits >> i & 1u) != 0 && (memprops_.memoryTypes[i].propertyFlags & want) == want) return i;
    return UINT32_MAX;
}

GsBuffer* VkGsDevice::make_buffer(GsBufferKind kind, std::uint64_t size) {
    static constexpr VkBufferUsageFlags kUsage[] = {VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                                     VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                                     VK_BUFFER_USAGE_INDEX_BUFFER_BIT};
    auto b = std::make_unique<VkBuf>();
    auto bci = vk_struct<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO);
    bci.size = size;
    bci.usage = kUsage[static_cast<int>(kind)];
    if (vkCreateBuffer(dev_, &bci, nullptr, &b->buf) != VK_SUCCESS) {
        b->buf = VK_NULL_HANDLE;
        return nullptr;
    }
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(dev_, b->buf, &req);
    auto mai = vk_struct<VkMemoryAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO);
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (mai.memoryTypeIndex == UINT32_MAX || !allocate(mai, b->mem)) {
        b->mem = VK_NULL_HANDLE;
        destroy(b.release());
        return nullptr;
    }
    vkBindBufferMemory(dev_, b->buf, b->mem, 0);
    void* p = nullptr;
    vkMapMemory(dev_, b->mem, 0, VK_WHOLE_SIZE, 0, &p);
    b->ptr = static_cast<std::uint8_t*>(p);
    b->size = size;
    return b.release();
}

void VkGsDevice::destroy(GsBuffer* gb) {
    if (gb == nullptr) return;
    auto* b = static_cast<VkBuf*>(gb);
    if (b->buf) vkDestroyBuffer(dev_, b->buf, nullptr);
    if (b->mem) vkFreeMemory(dev_, b->mem, nullptr);
    delete b;
}

namespace {
double g_img_part_ms[4];  // (RAC2_IMAGE_STATS) vkCreateImage, the memory, the view, the descriptors
std::chrono::steady_clock::time_point g_img_t;
void img_part(int i) {
    const auto now = std::chrono::steady_clock::now();
    g_img_part_ms[i] += std::chrono::duration<double, std::milli>(now - g_img_t).count();
    g_img_t = now;
}
}  // namespace

bool mrp_input_att();

GsImage* VkGsDevice::make_image(GsImageKind kind, std::uint32_t w, std::uint32_t h) {
    // (RAC2_IMAGE_STATS=1, testing: the images made, by kind, their time and their bytes, a line every 4 s)
    static const bool stats = std::getenv("RAC2_IMAGE_STATS") != nullptr;
    struct Timed {
        bool on;
        GsImageKind kind;
        std::uint64_t bytes;
        std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
        ~Timed() {
            if (!on) return;
            static std::uint64_t n[8] = {}, b[8] = {};
            static double ms[8] = {};
            static auto last = std::chrono::steady_clock::now();
            const auto now = std::chrono::steady_clock::now();
            const int k = static_cast<int>(kind) & 7;
            ++n[k], b[k] += bytes, ms[k] += std::chrono::duration<double, std::milli>(now - t0).count();
            if (now - last > std::chrono::seconds(4)) {
                last = now;
                std::fprintf(stderr, "[gs-vk] images made:");
                for (int i = 0; i < 8; ++i)
                    if (n[i] != 0) std::fprintf(stderr, " kind %d: %llu (%.1f MB, %.1f ms)", i, static_cast<unsigned long long>(n[i]), b[i] / 1048576.0, ms[i]);
                std::fprintf(stderr, "; image %.1f, memory %.1f, view %.1f, descriptors %.1f ms\n", g_img_part_ms[0], g_img_part_ms[1],
                             g_img_part_ms[2], g_img_part_ms[3]);
                for (int i = 0; i < 8; ++i) n[i] = b[i] = 0, ms[i] = 0;
                for (double& x : g_img_part_ms) x = 0;
            }
        }
    } timed{stats, kind, static_cast<std::uint64_t>(w) * h * 4};
    VkFormat fmt = kColorFormat;
    VkImageUsageFlags usage = 0;
    bool sampled = false;
    switch (kind) {
    case GsImageKind::Target:
        usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                (caps_.fetch ? VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT : 0u);
        break;
    case GsImageKind::Copy:  // (also the scaled rows' way to and from the target: a transfer's source)
        usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        sampled = true;
        break;
    case GsImageKind::Depth:
        fmt = kDepthFormat;
        usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        break;
    case GsImageKind::Texture:
        usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        sampled = true;
        break;
    case GsImageKind::Present:  // (sampled by the renderer, through its own descriptors; read back: RAC2_DUMP_PICTURE)
        usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        break;
    case GsImageKind::MrpDepth:  // (sampled by the ambient occlusion's own descriptors: no set of its own)
        fmt = ao_marks_ ? kDepthStencilFormat : kDepthFormat;
        usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        break;
    case GsImageKind::MrpTarget:
        usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                (caps_.fetch && mrp_input_att() ? VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT : 0u);
        sampled = true;
        break;
    }
    auto im = std::make_unique<VkImg>();
    im->kind = kind;
    im->input_att = (usage & VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT) != 0;
    im->w = w;
    im->h = h;
    im->aspect = fmt == kDepthFormat           ? VK_IMAGE_ASPECT_DEPTH_BIT
                 : fmt == kDepthStencilFormat ? VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT
                                              : VK_IMAGE_ASPECT_COLOR_BIT;
    auto fail = [&]() -> GsImage* {
        destroy(im.release());
        return nullptr;
    };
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
    g_img_t = std::chrono::steady_clock::now();
    if (vkCreateImage(dev_, &ici, nullptr, &im->image) != VK_SUCCESS) {
        im->image = VK_NULL_HANDLE;
        return fail();
    }
    if (stats) img_part(0);
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(dev_, im->image, &req);
    auto mai = vk_struct<VkMemoryAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO);
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (mai.memoryTypeIndex == UINT32_MAX) return fail();
    VkDeviceMemory shared = VK_NULL_HANDLE;
    if (kind == GsImageKind::Texture && sub_on_ && sub_alloc(req, mai.memoryTypeIndex, shared, im->sub_off, im->sub_key)) {
        im->sub_mem = shared;  // (im->mem stays null: the block is the device's)
        vkBindImageMemory(dev_, im->image, shared, im->sub_off);
    } else {
        im->sub_key = 0;
        if (!allocate(mai, im->mem)) {
            im->mem = VK_NULL_HANDLE;
            return fail();
        }
        vkBindImageMemory(dev_, im->image, im->mem, 0);
    }
    if (stats) img_part(1);
    auto vci = vk_struct<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
    vci.image = im->image;
    vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vci.format = fmt;
    vci.subresourceRange = {im->aspect, 0, 1, 0, 1};
    if (vkCreateImageView(dev_, &vci, nullptr, &im->view) != VK_SUCCESS) {
        im->view = VK_NULL_HANDLE;
        return fail();
    }
    if (fmt == kDepthStencilFormat) {  // (sampled: one aspect a view -- the occlusion's depth, the blur's marks)
        vci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        if (vkCreateImageView(dev_, &vci, nullptr, &im->depth_view) != VK_SUCCESS) {
            im->depth_view = VK_NULL_HANDLE;
            return fail();
        }
        vci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_STENCIL_BIT;
        if (vkCreateImageView(dev_, &vci, nullptr, &im->stencil_view) != VK_SUCCESS) {
            im->stencil_view = VK_NULL_HANDLE;
            return fail();
        }
    }
    if (stats) img_part(2);
    if (!sampled && (usage & VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT) != 0) {
        auto ai = vk_struct<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO);
        ai.descriptorPool = pool_;
        ai.descriptorSetCount = 1;
        ai.pSetLayouts = &set_layout_;
        if (vkAllocateDescriptorSets(dev_, &ai, &im->set) != VK_SUCCESS) {
            im->set = VK_NULL_HANDLE;
            return fail();
        }
        VkDescriptorImageInfo di{VK_NULL_HANDLE, im->view, att_layout_};
        auto wr = vk_struct<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
        wr.dstSet = im->set;
        wr.dstBinding = 1;
        wr.descriptorCount = 1;
        wr.descriptorType = VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT;
        wr.pImageInfo = &di;
        vkUpdateDescriptorSets(dev_, 1, &wr, 0, nullptr);
        ai.pSetLayouts = &fb_layout_;
        if (vkAllocateDescriptorSets(dev_, &ai, &im->fbset) != VK_SUCCESS) {
            im->fbset = VK_NULL_HANDLE;
            return fail();
        }
        wr.dstSet = im->fbset;
        wr.dstBinding = 0;
        vkUpdateDescriptorSets(dev_, 1, &wr, 0, nullptr);
    }
    if (sampled) {
        auto ai = vk_struct<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO);
        ai.descriptorPool = pool_;
        ai.descriptorSetCount = 1;
        ai.pSetLayouts = &set_layout_;
        if (vkAllocateDescriptorSets(dev_, &ai, &im->set) != VK_SUCCESS) {
            im->set = VK_NULL_HANDLE;
            return fail();
        }
        VkDescriptorImageInfo di{sampler_, im->view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        auto wr = vk_struct<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
        wr.dstSet = im->set;
        wr.descriptorCount = 1;
        wr.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        wr.pImageInfo = &di;
        vkUpdateDescriptorSets(dev_, 1, &wr, 0, nullptr);
        if ((usage & VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT) != 0) {  // (an MRP target read pixel by pixel: its input attachment too, as a Target's)
            VkDescriptorImageInfo ia{VK_NULL_HANDLE, im->view, att_layout_};
            wr.dstBinding = 1;
            wr.descriptorType = VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT;
            wr.pImageInfo = &ia;
            vkUpdateDescriptorSets(dev_, 1, &wr, 0, nullptr);
            ai.pSetLayouts = &fb_layout_;
            if (vkAllocateDescriptorSets(dev_, &ai, &im->fbset) != VK_SUCCESS) {
                im->fbset = VK_NULL_HANDLE;
                return fail();
            }
            wr.dstSet = im->fbset;
            wr.dstBinding = 0;
            vkUpdateDescriptorSets(dev_, 1, &wr, 0, nullptr);
        }
    }
    if (stats) img_part(3);
    im->pic.image = im->image;
    im->pic.view = im->view;
    return im.release();
}

void VkGsDevice::destroy(GsImage* gi) {
    if (gi == nullptr) return;
    VkImg* im = img(gi);
    if (im->set) vkFreeDescriptorSets(dev_, pool_, 1, &im->set);
    if (im->fbset) vkFreeDescriptorSets(dev_, pool_, 1, &im->fbset);
    if (im->view) vkDestroyImageView(dev_, im->view, nullptr);
    if (im->depth_view) vkDestroyImageView(dev_, im->depth_view, nullptr);
    if (im->stencil_view) vkDestroyImageView(dev_, im->stencil_view, nullptr);
    if (im->image) vkDestroyImage(dev_, im->image, nullptr);
    if (im->mem) vkFreeMemory(dev_, im->mem, nullptr);
    if (im->sub_key != 0) {  // (kept for the next of its class)
        sub_free_[im->sub_key].push_back({im->sub_mem, im->sub_off});
        --block_of(im->sub_mem).live;
    }
    delete im;
}

// RAC2_VK_TRANSFER_BARRIERS (1 by default; 0 as before): a transfer's write after another into the same image, in the same layout,
// ordered by a barrier -- to_layout put none when the layout did not change (the validation layer's WRITE_AFTER_WRITE: the replica's
// rows uploaded twice into a target, the picture shown cleared then copied; the replica's GPU hang on level 18, docs/mrp-performance.md,
// the ninth round)
// RAC2_VK_MRP_INPUT_ATT (1 by default; 0 as before, for comparison): an MRP target made an input attachment too, its set's binding 1
// and its own framebuffer set written, so the MRP's reads of its target (gs_fetch.frag, gs_dst.frag: the DATE's fetch draws, which
// gs_core.cpp makes of an untextured DATE) read it. Without it they read a descriptor never written (undefined: on level 7 the shadow
// under Ratchet came out lighter, up to 59 a channel, than the GS draws it; the engine's GS module, which binds it, draws it right).
// The core's coverage check splits a batch whose pixels a reading primitive covers twice, so a draw's primitives see what its
// earlier ones wrote. (Off before 2026-12-11, after docs/mrp-performance.md's ninth round saw level 1's shadow on the water drawn in
// blocks with it on; on now, the tours' pictures show Ratchet's shadow drawn whole on levels 1, 2, 7, 11 and 22.)
bool mrp_input_att() {
    static const bool on = [] {
        const char* e = std::getenv("RAC2_VK_MRP_INPUT_ATT");
        return e == nullptr || std::atoi(e) != 0;
    }();
    return on;
}
bool transfer_barriers() {
    static const bool on = [] {
        const char* e = std::getenv("RAC2_VK_TRANSFER_BARRIERS");
        return e == nullptr || std::atoi(e) != 0;
    }();
    return on;
}
void transfer_write_barrier(VkCommandBuffer cmd, VkImage image, VkImageAspectFlags aspect) {
    auto b = vk_struct<VkImageMemoryBarrier>(VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER);
    b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT;
    b.oldLayout = b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image;
    b.subresourceRange = {aspect, 0, 1, 0, 1};
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
}

void VkGsDevice::to_layout(VkCommandBuffer cmd, VkImg& im, VkImageLayout to) {
    if (to == VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL && (im.aspect & VK_IMAGE_ASPECT_STENCIL_BIT) != 0) to = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    if (im.layout == to) {
        if (to == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL && transfer_barriers()) transfer_write_barrier(cmd, im.image, im.aspect);
        return;
    }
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

bool VkGsDevice::init(bool tie, bool tie_verify, std::string& error) {
    tie_verify_ = tie_verify;
    vkGetPhysicalDeviceMemoryProperties(c_.physical, &memprops_);
    timer_.init(c_.physical, dev_, c_.queue_family, kGsSlots, prof::kGpuGs);
    passes_.init(c_.physical, dev_, c_.queue_family, kGsSlots);

    if (c_.local_read) att_layout_ = VK_IMAGE_LAYOUT_RENDERING_LOCAL_READ_KHR;
#if RAC2_HAS_NATIVE_DRAW
    native::scene_ready(&scene_);
#endif
    // set 0: binding 0 the texture (gs.frag), 1 the target's own pixels (gs_fetch.frag); set 1: the target's pixels (gs_dst.frag)
    VkDescriptorSetLayoutBinding binding[2] = {{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
                                               {1, VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}};
    auto dl = vk_struct<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
    dl.bindingCount = 2;
    dl.pBindings = binding;
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(c_.physical, &props);
    caps_.palette = props.limits.maxPushConstantsSize >= kGsPalOffset + kGsPalBytes;
    VkPushConstantRange push{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                             static_cast<std::uint32_t>(caps_.palette ? kGsPalOffset + kGsPalBytes : sizeof(GsPush))};
    VkDescriptorSetLayoutBinding fbb{0, VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    auto fdl = vk_struct<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
    fdl.bindingCount = 1;
    fdl.pBindings = &fbb;
    // set 2: tie.vert's buffers (the templates' vertices, the slot's instances, the check buffer)
    // (bindings 1-3: Metal's buffers 1-3 too, after the push constants' 0 -- cmake/msl.cmake's --msl-decoration-binding)
    VkDescriptorSetLayoutBinding tb[3] = {{1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr},
                                          {2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr},
                                          {3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr}};
    auto tdl = vk_struct<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
    tdl.bindingCount = 3;
    tdl.pBindings = tb;
    if (vkCreateDescriptorSetLayout(dev_, &dl, nullptr, &set_layout_) != VK_SUCCESS ||
        vkCreateDescriptorSetLayout(dev_, &fdl, nullptr, &fb_layout_) != VK_SUCCESS ||
        vkCreateDescriptorSetLayout(dev_, &tdl, nullptr, &tie_layout_) != VK_SUCCESS) {
        error = "GS: creating the descriptor set layouts failed";
        return false;
    }
    const VkDescriptorSetLayout set_layouts[3] = {set_layout_, fb_layout_, tie_layout_};
    auto lci = vk_struct<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
    lci.setLayoutCount = 3;
    lci.pSetLayouts = set_layouts;
    lci.pushConstantRangeCount = 1;
    lci.pPushConstantRanges = &push;
    // (a texture's set holds an input attachment too, a target's a sampler: as many of both as there are sets. With fewer -- 16384
    // and 512 -- RADV handed out sets past the pool's end once the textures filled it, and vkUpdateDescriptorSets wrote there)
    constexpr std::uint32_t kImageSets = 16384 + 512;
    VkDescriptorPoolSize size[3] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kImageSets}, {VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, kImageSets},
                                    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 3 * kGsSlots}};
    auto pci = vk_struct<VkDescriptorPoolCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO);
    pci.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    pci.maxSets = kImageSets + kGsSlots;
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
    fs.codeSize = caps_.palette ? sizeof kGsFrag : sizeof kGsFragNoPal;
    fs.pCode = caps_.palette ? kGsFrag : kGsFragNoPal;
    auto efs = vk_struct<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO);
    efs.codeSize = caps_.palette ? sizeof kGsEarlyFrag : sizeof kGsEarlyFragNoPal;
    efs.pCode = caps_.palette ? kGsEarlyFrag : kGsEarlyFragNoPal;
    auto cci = vk_struct<VkPipelineCacheCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO);
    std::vector<char> cache_data;  // (RAC2_PIPE_WARM: the last run's pipeline cache; the driver checks its header, other data ignored)
    {
        const char* w = std::getenv("RAC2_PIPE_WARM");
        if (w == nullptr || std::strcmp(w, "1") == 0) {
            const std::filesystem::path d = platform::data_dir();
            if (!d.empty()) warm_dir_ = d / "gpu-cache";
        } else if (std::strcmp(w, "0") != 0 && *w != 0) {
            warm_dir_ = w;
        }
        if (!warm_dir_.empty()) {
            if (std::FILE* f = std::fopen((warm_dir_ / "gs-pipelines.cache").string().c_str(), "rb")) {
                std::fseek(f, 0, SEEK_END);
                const long n = std::ftell(f);
                std::fseek(f, 0, SEEK_SET);
                if (n > 32 && n < (64l << 20)) {
                    cache_data.resize(static_cast<size_t>(n));
                    if (std::fread(cache_data.data(), 1, cache_data.size(), f) != cache_data.size()) cache_data.clear();
                }
                std::fclose(f);
            }
            cci.initialDataSize = cache_data.size();
            cci.pInitialData = cache_data.empty() ? nullptr : cache_data.data();
        }
    }
    if (vkCreatePipelineLayout(dev_, &lci, nullptr, &layout_) != VK_SUCCESS || vkCreateDescriptorPool(dev_, &pci, nullptr, &pool_) != VK_SUCCESS ||
        vkCreateSampler(dev_, &sci, nullptr, &sampler_) != VK_SUCCESS || vkCreateShaderModule(dev_, &vs, nullptr, &vert_) != VK_SUCCESS ||
        vkCreateShaderModule(dev_, &fs, nullptr, &frag_) != VK_SUCCESS || vkCreateShaderModule(dev_, &efs, nullptr, &early_frag_) != VK_SUCCESS ||
        vkCreatePipelineCache(dev_, &cci, nullptr, &cache_) != VK_SUCCESS) {
        error = "GS: creating the pipeline objects failed";
        return false;
    }
    if (c_.local_read) {
        auto ffs = vk_struct<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO);
        ffs.codeSize = caps_.palette ? sizeof kGsFetchFrag : sizeof kGsFetchFragNoPal;
        ffs.pCode = caps_.palette ? kGsFetchFrag : kGsFetchFragNoPal;
        if (vkCreateShaderModule(dev_, &ffs, nullptr, &fetch_frag_) != VK_SUCCESS) fetch_frag_ = VK_NULL_HANDLE;
        ffs.codeSize = caps_.palette ? sizeof kGsDstFrag : sizeof kGsDstFragNoPal;
        ffs.pCode = caps_.palette ? kGsDstFrag : kGsDstFragNoPal;
        if (fetch_frag_ != VK_NULL_HANDLE && vkCreateShaderModule(dev_, &ffs, nullptr, &dst_frag_) != VK_SUCCESS) dst_frag_ = VK_NULL_HANDLE;
    }
    caps_.fetch = fetch_frag_ != VK_NULL_HANDLE;
    caps_.early_z = early_frag_ != VK_NULL_HANDLE;
    {
        auto sfs = vk_struct<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO);
        sfs.codeSize = caps_.palette ? sizeof kGsSimpleFrag : sizeof kGsSimpleFragNoPal;
        sfs.pCode = caps_.palette ? kGsSimpleFrag : kGsSimpleFragNoPal;
        if (vkCreateShaderModule(dev_, &sfs, nullptr, &simple_frag_) != VK_SUCCESS) simple_frag_ = VK_NULL_HANDLE;
        sfs.codeSize = caps_.palette ? sizeof kGsSimpleEarlyFrag : sizeof kGsSimpleEarlyFragNoPal;
        sfs.pCode = caps_.palette ? kGsSimpleEarlyFrag : kGsSimpleEarlyFragNoPal;
        if (simple_frag_ != VK_NULL_HANDLE && vkCreateShaderModule(dev_, &sfs, nullptr, &simple_early_frag_) != VK_SUCCESS)
            simple_early_frag_ = VK_NULL_HANDLE;
    }
    caps_.simple = simple_early_frag_ != VK_NULL_HANDLE;
    caps_.indexed = true;
    caps_.dst_read = dst_frag_ != VK_NULL_HANDLE;
    caps_.cell_vertex = true;  // (gs_vert.glsl / gs_main.glsl's v_cell)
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
    if (tie) {
        auto ts = vk_struct<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO);
        ts.codeSize = tie_verify_ ? sizeof kTieCheckVert : sizeof kTieVert;
        ts.pCode = tie_verify_ ? kTieCheckVert : kTieVert;
        if (vkCreateShaderModule(dev_, &ts, nullptr, &tie_vert_) != VK_SUCCESS) tie_vert_ = VK_NULL_HANDLE;
    }
    caps_.tie = tie_vert_ != VK_NULL_HANDLE;
    return true;
}

bool VkGsDevice::init_mrp(bool tie_verify, std::string& error) {
    auto sm = vk_struct<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO);
    sm.codeSize = tie_verify ? sizeof kMrpTieCheckVert : sizeof kMrpTieVert;  // (RAC2_MRP_TIE_VERIFY: the vertices written for the check)
    sm.pCode = tie_verify ? kMrpTieCheckVert : kMrpTieVert;
    bool ok = vkCreateShaderModule(dev_, &sm, nullptr, &mrp_tie_vert_) == VK_SUCCESS;
    sm.codeSize = sizeof kMrpGsVert;
    sm.pCode = kMrpGsVert;
    ok = ok && vkCreateShaderModule(dev_, &sm, nullptr, &mrp_gs_vert_) == VK_SUCCESS;
    sm.codeSize = sizeof kMrpGszVert;
    sm.pCode = kMrpGszVert;
    ok = ok && vkCreateShaderModule(dev_, &sm, nullptr, &mrp_gsz_vert_) == VK_SUCCESS;
    if (!ok) {
        error = "GS: the MRP frame's shaders";
        return false;
    }
    if (!tie_verify) {  // (the instanced draws' vertex shader: RAC2_MRP_TIE_INST, gs_core.cpp)
        sm.codeSize = sizeof kMrpTieInstVert;
        sm.pCode = kMrpTieInstVert;
        if (vkCreateShaderModule(dev_, &sm, nullptr, &mrp_tie_inst_vert_) != VK_SUCCESS) mrp_tie_inst_vert_ = VK_NULL_HANDLE;
        caps_.instanced = mrp_tie_inst_vert_ != VK_NULL_HANDLE;
    }
    caps_.mrp = true;
    caps_.ao = true;  // (its objects made at its first use: ao_init)
    caps_.rays = true;  // (vk_look.h, made at their first use too)
    caps_.shadows = !tie_verify;
    {  // the mobys' marks for the occlusion (RAC2_AO_MOBY=<percent>, the share of it they keep): only when asked, until chosen
        const char* e = std::getenv("RAC2_AO_MOBY");
        VkFormatProperties fp{};
        vkGetPhysicalDeviceFormatProperties(c_.physical, kDepthStencilFormat, &fp);
        const VkFormatFeatureFlags need = VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
        ao_marks_ = e != nullptr && std::atoi(e) < 100 && (fp.optimalTilingFeatures & need) == need;
        caps_.ao_marks = ao_marks_;
    }
    caps_.present_view = true;  // (vk_renderer.cpp's picture.vert / picture.frag: GpuPicture::v1)
    // (the MRP's tfrags: their records worked out by a compute shader, vk_tfrag.h; RAC2_MRP_TFRAG_GPU=0 their packets on the CPU)
    if (mrp::tfrag_mode() == 1 && (std::getenv("RAC2_MRP_TFRAG_GPU") == nullptr || std::atoi(std::getenv("RAC2_MRP_TFRAG_GPU")) != 0)) {
        tfrag_on_ = tfrag_.t.init(c_.physical, dev_, kGsSlots);
        mrp::g_tfrag_gpu = tfrag_on_;
        std::fprintf(stderr, "[gs-vk] the tfrags' vertices: %s%s\n", tfrag_on_ ? "the GPU's (mrp_tfrag.comp)" : "made on the CPU (the compute pipeline failed)",
                     tfrag_on_ && tfrag_.t.verify() ? ", checked" : "");
    }
    return true;
}

bool VkGsDevice::set_tie_buffers(int slot, GsBuffer* templates, GsBuffer* instances, GsBuffer* check) {
    Slot& s = slots_[static_cast<std::size_t>(slot)];
    if (s.tie_set == VK_NULL_HANDLE) {
        auto dai = vk_struct<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO);
        dai.descriptorPool = pool_;
        dai.descriptorSetCount = 1;
        dai.pSetLayouts = &tie_layout_;
        if (vkAllocateDescriptorSets(dev_, &dai, &s.tie_set) != VK_SUCCESS) {
            s.tie_set = VK_NULL_HANDLE;
            return false;
        }
    }
    VkDescriptorBufferInfo bi[3] = {{vbuf(templates), 0, VK_WHOLE_SIZE}, {vbuf(instances), 0, VK_WHOLE_SIZE}, {vbuf(check), 0, VK_WHOLE_SIZE}};
    VkWriteDescriptorSet w[3];
    for (std::uint32_t i = 0; i < 3; ++i) {
        w[i] = vk_struct<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
        w[i].dstSet = s.tie_set;
        w[i].dstBinding = i + 1;
        w[i].descriptorCount = 1;
        w[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        w[i].pBufferInfo = &bi[i];
    }
    vkUpdateDescriptorSets(dev_, 3, w, 0, nullptr);
    return true;
}

// ---- the slots ----

// (RAC2_STALL_DUMP) a fence's state, from the dump's thread
static int stall_fence(const void* dev, std::uint64_t fence) {
    const VkResult r = vkGetFenceStatus(static_cast<VkDevice>(const_cast<void*>(dev)), reinterpret_cast<VkFence>(fence));
    return r == VK_SUCCESS ? 1 : r == VK_NOT_READY ? 0 : -1;
}

void VkGsDevice::wait_slot(int slot) {
    Slot& s = slots_[static_cast<std::size_t>(slot)];
    if (int& by = lent_[static_cast<std::size_t>(slot)]; by >= 0 && slots_[static_cast<std::size_t>(by)].submitted) wait_slot(std::exchange(by, -1));
    if (!s.submitted) return;
    rac::stall::Wait sw("the GS device's slot fence (arg: the slot)", reinterpret_cast<std::uint64_t>(s.fence), static_cast<std::uint64_t>(slot),
                         stall_fence, dev_);
    if (const VkResult r = vkWaitForFences(dev_, 1, &s.fence, VK_TRUE, UINT64_MAX); c_.failure != nullptr) c_.failure->note(r, "the GS device's slot fence");
    vkResetFences(dev_, 1, &s.fence);
    s.submitted = false;
    timer_.collect(slot);
    passes_.collect(slot);
}

void VkGsDevice::begin_slot(int slot) {
    wait_slot(slot);
    slot_i_ = slot;
#if RAC2_MATERIALS
    slots_[static_cast<size_t>(slot)].used = 0;
    material_now_ = VK_NULL_HANDLE;
    native::materials_end();
#endif
    Slot& s = slots_[static_cast<std::size_t>(slot)];
    vkResetCommandPool(dev_, s.pool, 0);
    auto bi = vk_struct<VkCommandBufferBeginInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO);
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(s.cmd, &bi);
    vkBeginCommandBuffer(s.up, &bi);
    timer_.begin(s.cmd, slot);
    passes_.begin(s.cmd, slot);
    if (tfrag_on_) tfrag_.t.begin(slot);
    ao_next_[static_cast<std::size_t>(slot)] = 0;
    look_.begin(slot);
#if RAC2_HAS_NATIVE_DRAW
    world_fresh_ = true;
    scene_.fresh = true;
#endif
    std::erase_if(casters_, [slot](const Caster& c) { return c.slot == slot; });  // (its buffers are written again)
    for (size_t i = 0; i < ao_dead_.size();) {  // (the AO's images put out of use: freed once no slot can still draw with them)
        if (--ao_dead_[i].starts > 0) {
            ++i;
            continue;
        }
        ao_free(ao_dead_[i].img);
        ao_dead_.erase(ao_dead_.begin() + static_cast<std::ptrdiff_t>(i));
    }
    s.up_used = false;
    cmd_ = s.cmd;
    bound_pal_ = 0;
    bound_pipe_ = VK_NULL_HANDLE;
    bound_set_ = bound_fbset_ = VK_NULL_HANDLE;
    bound_vbuf_ = bound_ibuf_ = bound_vbuf1_ = VK_NULL_HANDLE;
    push_valid_ = false;
    bound_sc_ = VkRect2D{};
    bound_cmp_ = bound_dwrite_ = -1;
    bound_bconst_ = -1.0f;
    if (tie_on_ && s.tie_set != VK_NULL_HANDLE) vkCmdBindDescriptorSets(cmd_, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 2, 1, &s.tie_set, 0, nullptr);
}

std::uint64_t VkGsDevice::submit_slot(int slot) {
    Slot& s = slots_[static_cast<std::size_t>(slot)];
    passes_.mark(s.cmd, slot, 0, false);
    timer_.end(s.cmd, slot);
    if (tfrag_on_ && tfrag_.t.record(slot, s.up)) s.up_used = true;  // (the tfrags' vertices, before the drawing)
    vkEndCommandBuffer(s.up);
    vkEndCommandBuffer(s.cmd);
    VkCommandBuffer cbs[2] = {s.up, s.cmd};
    auto si = vk_struct<VkSubmitInfo>(VK_STRUCTURE_TYPE_SUBMIT_INFO);
    si.commandBufferCount = s.up_used ? 2 : 1;
    si.pCommandBuffers = s.up_used ? cbs : &s.cmd;
    std::uint64_t waited = 0;
    {
        const auto t0 = std::chrono::steady_clock::now();
        std::unique_lock<std::mutex> lock(*c_.queue_mutex, std::defer_lock);
        {
            RAC_PROF_ZONE(kDrawQueueWait);  // (the window's present holds it: on Wayland a present can wait for the display)
            rac::stall::Wait sw("the Vulkan queue's lock (the GS device's submit; arg: the slot)", reinterpret_cast<std::uint64_t>(c_.queue_mutex),
                                 static_cast<std::uint64_t>(slot));
            lock.lock();
        }
        rac::stall::submit("the GS device's slot", reinterpret_cast<std::uint64_t>(c_.queue), reinterpret_cast<std::uint64_t>(s.fence),
                            static_cast<std::uint64_t>(slot));
        waited = static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count());
        const VkResult r = vkQueueSubmit(c_.queue, 1, &si, s.fence);
        if (c_.failure != nullptr) c_.failure->note(r, "the GS device's vkQueueSubmit");
        else if (r != VK_SUCCESS) std::fprintf(stderr, "[gs-vk] vkQueueSubmit failed (%d)\n", static_cast<int>(r));
        s.submitted = r == VK_SUCCESS;  // (refused: its fence is never signalled, nothing to wait for)
    }
    return waited;
}

void VkGsDevice::wait_idle() {
    rac::stall::Wait sw("the Vulkan queue's lock, then vkQueueWaitIdle (the GS device's wait_idle)", reinterpret_cast<std::uint64_t>(c_.queue));
    std::lock_guard<std::mutex> lock(*c_.queue_mutex);
    const VkResult r = vkQueueWaitIdle(c_.queue);
    if (c_.failure != nullptr) c_.failure->note(r, "the GS device's vkQueueWaitIdle");
}

// ---- transfers ----

void VkGsDevice::clear_texture(GsImage* gt) {
    VkImg& t = *img(gt);
    to_layout(cmd_, t, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkClearColorValue black{};
    VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdClearColorImage(cmd_, t.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &range);
    to_layout(cmd_, t, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

void VkGsDevice::clear_depth(GsImage* gd) {
    VkImg& d = *img(gd);
    to_layout(cmd_, d, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkClearDepthStencilValue zero{0.0f, 0};
    VkImageSubresourceRange range{d.aspect, 0, 1, 0, 1};  // (and the mobys' marks, with a stencil)
    vkCmdClearDepthStencilImage(cmd_, d.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &zero, 1, &range);
    to_layout(cmd_, d, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);
}

void VkGsDevice::upload_rows(GsImage* gt, GsImage* gc, const GsBuffer* src, std::uint64_t off, std::uint32_t w, std::uint32_t y0, std::uint32_t y1,
                             float sx, float sy) {
    VkImg &color = *img(gt), &copy = *img(gc);
    const std::uint32_t h = y1 - y0;
    to_layout(cmd_, color, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkBufferImageCopy region{};
    region.bufferOffset = off;
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    if (sx == 1.0f && sy == 1.0f) {
        region.imageOffset = {0, static_cast<std::int32_t>(y0), 0};
        region.imageExtent = {w, h, 1};
        vkCmdCopyBufferToImage(cmd_, vbuf(src), color.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
        return;
    }
    // through the copy image (unscaled, at its top), blitted up
    to_layout(cmd_, copy, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    region.imageExtent = {w, h, 1};
    vkCmdCopyBufferToImage(cmd_, vbuf(src), copy.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    to_layout(cmd_, copy, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    VkImageBlit b{};
    b.srcSubresource = b.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    b.srcOffsets[1] = {static_cast<std::int32_t>(w), static_cast<std::int32_t>(h), 1};
    const auto cw = static_cast<std::int32_t>(color.w), ch = static_cast<std::int32_t>(color.h);
    b.dstOffsets[0] = {0, std::clamp(static_cast<std::int32_t>(std::lround(static_cast<float>(y0) * sy)), 0, ch), 0};
    b.dstOffsets[1] = {std::clamp(static_cast<std::int32_t>(std::lround(static_cast<float>(w) * sx)), 0, cw),
                       std::clamp(static_cast<std::int32_t>(std::lround(static_cast<float>(y1) * sy)), 0, ch), 1};
    vkCmdBlitImage(cmd_, copy.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, color.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &b, VK_FILTER_NEAREST);
}

void VkGsDevice::copy_regions(GsImage* gt, GsImage* gc, const std::vector<GsRect>& rects) {
    VkImg &color = *img(gt), &copy = *img(gc);
    to_layout(cmd_, color, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    to_layout(cmd_, copy, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    if (!rects.empty()) {
        std::vector<VkImageCopy> regions(rects.size());
        for (std::size_t i = 0; i < rects.size(); ++i) {
            VkImageCopy& r = regions[i];
            r.srcSubresource = r.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            r.srcOffset = r.dstOffset = {rects[i].x, rects[i].y, 0};
            r.extent = {rects[i].w, rects[i].h, 1};
        }
        vkCmdCopyImage(cmd_, color.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, copy.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                       static_cast<std::uint32_t>(regions.size()), regions.data());
    }
    to_layout(cmd_, copy, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

void VkGsDevice::read_rows(GsImage* gt, GsImage* gc, std::uint32_t w, std::uint32_t y0, std::uint32_t y1, float sx, float sy, GsBuffer* dst) {
    VkImg &color = *img(gt), &copy = *img(gc);
    VkImage src = color.image;
    to_layout(cmd_, color, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    if (sx != 1.0f || sy != 1.0f) {  // down to 1x through the copy image
        to_layout(cmd_, copy, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkImageBlit b{};
        b.srcSubresource = b.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        const auto cw = static_cast<std::int32_t>(color.w), ch = static_cast<std::int32_t>(color.h);
        b.srcOffsets[0] = {0, std::clamp(static_cast<std::int32_t>(std::lround(static_cast<float>(y0) * sy)), 0, ch), 0};
        b.srcOffsets[1] = {std::clamp(static_cast<std::int32_t>(std::lround(static_cast<float>(w) * sx)), 0, cw),
                           std::clamp(static_cast<std::int32_t>(std::lround(static_cast<float>(y1) * sy)), 0, ch), 1};
        b.dstOffsets[0] = {0, static_cast<std::int32_t>(y0), 0};
        b.dstOffsets[1] = {static_cast<std::int32_t>(w), static_cast<std::int32_t>(y1), 1};
        vkCmdBlitImage(cmd_, color.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, copy.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &b, VK_FILTER_NEAREST);
        to_layout(cmd_, copy, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        src = copy.image;
    }
    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageOffset = {0, static_cast<std::int32_t>(y0), 0};
    region.imageExtent = {w, y1 - y0, 1};
    vkCmdCopyImageToBuffer(cmd_, src, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, vbuf(dst), 1, &region);
}

void VkGsDevice::upload_texture(GsImage* gt, const GsBuffer* src, std::uint64_t off) {
    VkImg& t = *img(gt);
    Slot& s = slots_[static_cast<std::size_t>(slot_i_)];
    s.up_used = true;
    to_layout(s.up, t, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkBufferImageCopy region{};
    region.bufferOffset = off;
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {t.w, t.h, 1};
    vkCmdCopyBufferToImage(s.up, vbuf(src), t.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    to_layout(s.up, t, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

void VkGsDevice::present_copy(GsImage* gt, GsImage* gs, std::int32_t sx, std::int32_t sy, std::int32_t w, std::int32_t h) {
    VkImg &color = *img(gt), &shown = *img(gs);
    to_layout(cmd_, color, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    to_layout(cmd_, shown, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkClearColorValue black{};
    VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdClearColorImage(cmd_, shown.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &range);
    if (w > 0 && h > 0) {
        if (transfer_barriers()) transfer_write_barrier(cmd_, shown.image, VK_IMAGE_ASPECT_COLOR_BIT);  // (the clear's, before the copy)
        VkImageCopy region{};
        region.srcSubresource = region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.srcOffset = {sx, sy, 0};
        region.extent = {static_cast<std::uint32_t>(w), static_cast<std::uint32_t>(h), 1};
        vkCmdCopyImage(cmd_, color.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, shown.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    }
    to_layout(cmd_, shown, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

void VkGsDevice::present_upload(GsImage* gs, const GsBuffer* src, std::uint64_t off) {
    VkImg& shown = *img(gs);
    to_layout(cmd_, shown, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkBufferImageCopy region{};
    region.bufferOffset = off;
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {shown.w, shown.h, 1};
    vkCmdCopyBufferToImage(cmd_, vbuf(src), shown.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    to_layout(cmd_, shown, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

void VkGsDevice::read_image(GsImage* gi, GsBuffer* dst) {
    VkImg& im = *img(gi);
    to_layout(cmd_, im, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {im.w, im.h, 1};
    vkCmdCopyImageToBuffer(cmd_, im.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, vbuf(dst), 1, &region);
}

// ---- the MRP's frame ----

void VkGsDevice::clear_target(GsImage* gt) {
    VkImg& t = *img(gt);
    to_layout(cmd_, t, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkClearColorValue black{};
    VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdClearColorImage(cmd_, t.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &range);
}

void VkGsDevice::copy_image(GsImage* gs, GsRect r, GsImage* gd, std::int32_t dx, std::int32_t dy) {
    VkImg &src = *img(gs), &dst = *img(gd);
    to_layout(cmd_, src, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    to_layout(cmd_, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    if (r.w == 0 || r.h == 0) return;
    VkImageCopy cp{};
    cp.srcSubresource = cp.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    cp.srcOffset = {r.x, r.y, 0};
    cp.dstOffset = {dx, dy, 0};
    cp.extent = {r.w, r.h, 1};
    vkCmdCopyImage(cmd_, src.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &cp);
}

void VkGsDevice::blit_image(GsImage* gs, GsRect s, GsImage* gd, GsRect d, bool linear) {
    VkImg &src = *img(gs), &dst = *img(gd);
    to_layout(cmd_, src, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    to_layout(cmd_, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    if (s.w == 0 || s.h == 0 || d.w == 0 || d.h == 0) return;
    VkImageBlit b{};
    b.srcSubresource = b.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    b.srcOffsets[0] = {s.x, s.y, 0};
    b.srcOffsets[1] = {s.x + static_cast<std::int32_t>(s.w), s.y + static_cast<std::int32_t>(s.h), 1};
    b.dstOffsets[0] = {d.x, d.y, 0};
    b.dstOffsets[1] = {d.x + static_cast<std::int32_t>(d.w), d.y + static_cast<std::int32_t>(d.h), 1};
    vkCmdBlitImage(cmd_, src.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &b,
                   linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST);
}

void VkGsDevice::present_begin(GsImage* gs, bool clear) {
    VkImg& shown = *img(gs);
    to_layout(cmd_, shown, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    if (!clear) return;
    VkClearColorValue black{};
    VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdClearColorImage(cmd_, shown.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &range);
}

// ---- the MRP's ambient occlusion (docs/mrp-ao.md) ----

bool VkGsDevice::ao_init() {
    if (ao_ready_ || ao_failed_) return ao_ready_;
    ao_failed_ = true;
    VkDescriptorSetLayoutBinding b[3] = {{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
                                         {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
                                         {2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}};
    auto dl = vk_struct<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
    dl.bindingCount = 3;
    dl.pBindings = b;
    if (vkCreateDescriptorSetLayout(dev_, &dl, nullptr, &ao_set_layout_) != VK_SUCCESS) return false;
    VkPushConstantRange push{VK_SHADER_STAGE_FRAGMENT_BIT, 0, 96};
    auto lci = vk_struct<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
    lci.setLayoutCount = 1;
    lci.pSetLayouts = &ao_set_layout_;
    lci.pushConstantRangeCount = 1;
    lci.pPushConstantRanges = &push;
    if (vkCreatePipelineLayout(dev_, &lci, nullptr, &ao_layout_) != VK_SUCCESS) return false;
    const std::pair<const std::uint32_t*, std::size_t> code[5] = {{kMrpAoVert, sizeof kMrpAoVert}, {kMrpMxaoPyrFrag, sizeof kMrpMxaoPyrFrag},
                                                                  {kMrpMxaoFrag, sizeof kMrpMxaoFrag}, {kMrpAoBlurFrag, sizeof kMrpAoBlurFrag},
                                                                  {kMrpAoModesFrag, sizeof kMrpAoModesFrag}};
    for (int i = 0; i < 5; ++i) {
        auto sm = vk_struct<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO);
        sm.codeSize = code[i].second;
        sm.pCode = code[i].first;
        if (vkCreateShaderModule(dev_, &sm, nullptr, &ao_mods_[i]) != VK_SUCCESS) return false;
    }
    auto sci = vk_struct<VkSamplerCreateInfo>(VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO);
    sci.magFilter = sci.minFilter = VK_FILTER_NEAREST;
    sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    if (vkCreateSampler(dev_, &sci, nullptr, &ao_near_) != VK_SUCCESS) return false;
    sci.magFilter = sci.minFilter = VK_FILTER_LINEAR;  // (bilinear within a level, the level chosen)
    sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sci.maxLod = 16.0f;
    if (vkCreateSampler(dev_, &sci, nullptr, &ao_lin_) != VK_SUCCESS) return false;
    // the pipelines: a triangle over the viewport, no depth; the last multiplies the target's colour (its alpha kept)
    auto make = [&](VkShaderModule fs, VkFormat fmt, bool mul, VkPipeline& out) {
        VkPipelineShaderStageCreateInfo st[2]{};
        st[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, ao_mods_[0], "main", nullptr};
        st[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fs, "main", nullptr};
        auto vi = vk_struct<VkPipelineVertexInputStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO);
        auto ia = vk_struct<VkPipelineInputAssemblyStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO);
        ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        auto vp = vk_struct<VkPipelineViewportStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO);
        vp.viewportCount = vp.scissorCount = 1;
        auto rs = vk_struct<VkPipelineRasterizationStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO);
        rs.polygonMode = VK_POLYGON_MODE_FILL;
        rs.cullMode = VK_CULL_MODE_NONE;
        rs.lineWidth = 1.0f;
        auto ms = vk_struct<VkPipelineMultisampleStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO);
        ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        auto ds = vk_struct<VkPipelineDepthStencilStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO);
        VkPipelineColorBlendAttachmentState ba{};
        ba.blendEnable = mul ? VK_TRUE : VK_FALSE;
        ba.colorBlendOp = ba.alphaBlendOp = VK_BLEND_OP_ADD;
        ba.srcColorBlendFactor = VK_BLEND_FACTOR_ZERO;
        ba.dstColorBlendFactor = VK_BLEND_FACTOR_SRC_COLOR;
        ba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
        ba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        ba.colorWriteMask = mul ? (VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT)
                                : (VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT);
        auto cb = vk_struct<VkPipelineColorBlendStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO);
        cb.attachmentCount = 1;
        cb.pAttachments = &ba;
        const VkDynamicState dyn[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        auto dy = vk_struct<VkPipelineDynamicStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO);
        dy.dynamicStateCount = 2;
        dy.pDynamicStates = dyn;
        auto ri = vk_struct<VkPipelineRenderingCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO);
        ri.colorAttachmentCount = 1;
        ri.pColorAttachmentFormats = &fmt;
        auto ci = vk_struct<VkGraphicsPipelineCreateInfo>(VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO);
        ci.pNext = &ri;
        ci.stageCount = 2;
        ci.pStages = st;
        ci.pVertexInputState = &vi;
        ci.pInputAssemblyState = &ia;
        ci.pViewportState = &vp;
        ci.pRasterizationState = &rs;
        ci.pMultisampleState = &ms;
        ci.pDepthStencilState = &ds;
        ci.pColorBlendState = &cb;
        ci.pDynamicState = &dy;
        ci.layout = ao_layout_;
        return vkCreateGraphicsPipelines(dev_, cache_, 1, &ci, nullptr, &out) == VK_SUCCESS;
    };
    if (!make(ao_mods_[1], VK_FORMAT_R16G16B16A16_SFLOAT, false, ao_pyr_pipe_) || !make(ao_mods_[2], VK_FORMAT_R8_UNORM, false, ao_mx_pipe_) ||
        !make(ao_mods_[3], VK_FORMAT_R8_UNORM, false, ao_blur_pipe_) || !make(ao_mods_[3], kColorFormat, true, ao_mul_pipe_) ||
        !make(ao_mods_[3], kColorFormat, false, ao_show_pipe_) || !make(ao_mods_[2], VK_FORMAT_R16G16_SFLOAT, false, ao_mx2_pipe_) ||
        !make(ao_mods_[3], VK_FORMAT_R16G16_SFLOAT, false, ao_blur2_pipe_) || !make(ao_mods_[4], VK_FORMAT_R8_UNORM, false, ao_modes_pipe_))
        return false;
    for (auto& sets : ao_sets_) {
        std::array<VkDescriptorSetLayout, kAoSets> l;
        l.fill(ao_set_layout_);
        auto ai = vk_struct<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO);
        ai.descriptorPool = pool_;
        ai.descriptorSetCount = kAoSets;
        ai.pSetLayouts = l.data();
        if (vkAllocateDescriptorSets(dev_, &ai, sets.data()) != VK_SUCCESS) return false;
    }
    ao_failed_ = false;
    ao_ready_ = true;
    return true;
}

bool VkGsDevice::ao_image(AoImg& im, VkFormat fmt, std::uint32_t w, std::uint32_t h, std::uint32_t mips) {
    if (im.image != VK_NULL_HANDLE && im.w == w && im.h == h && im.mips == mips && im.fmt == fmt) return true;
    if (im.image != VK_NULL_HANDLE) {  // (another size: the old images freed once no slot draws with them)
        ao_dead_.push_back({im, kGsSlots + 1});
        im = AoImg{};
    }
    auto ici = vk_struct<VkImageCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO);
    ici.imageType = VK_IMAGE_TYPE_2D;
    ici.format = fmt;
    ici.extent = {w, h, 1};
    ici.mipLevels = mips;
    ici.arrayLayers = 1;
    ici.samples = VK_SAMPLE_COUNT_1_BIT;
    ici.tiling = VK_IMAGE_TILING_OPTIMAL;
    ici.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (vkCreateImage(dev_, &ici, nullptr, &im.image) != VK_SUCCESS) return false;
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(dev_, im.image, &req);
    auto mai = vk_struct<VkMemoryAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO);
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (mai.memoryTypeIndex == UINT32_MAX || !allocate(mai, im.mem)) return false;
    vkBindImageMemory(dev_, im.image, im.mem, 0);
    auto vci = vk_struct<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
    vci.image = im.image;
    vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vci.format = fmt;
    vci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, mips, 0, 1};
    if (vkCreateImageView(dev_, &vci, nullptr, &im.view) != VK_SUCCESS) return false;
    vci.subresourceRange.levelCount = 1;
    if (vkCreateImageView(dev_, &vci, nullptr, &im.view0) != VK_SUCCESS) return false;
    im.w = w;
    im.h = h;
    im.mips = mips;
    im.fmt = fmt;
    im.layout = VK_IMAGE_LAYOUT_UNDEFINED;
    return true;
}

void VkGsDevice::ao_free(AoImg& im) {
    if (im.view0) vkDestroyImageView(dev_, im.view0, nullptr);
    if (im.view) vkDestroyImageView(dev_, im.view, nullptr);
    if (im.image) vkDestroyImage(dev_, im.image, nullptr);
    if (im.mem) vkFreeMemory(dev_, im.mem, nullptr);
    im = AoImg{};
}

// (every level of the image)
void VkGsDevice::ao_layout(AoImg& im, VkImageLayout to) {
    if (im.layout == to) return;
    auto b = vk_struct<VkImageMemoryBarrier>(VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER);
    b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    b.oldLayout = im.layout;
    b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = im.image;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, im.mips, 0, 1};
    vkCmdPipelineBarrier(cmd_, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
    im.layout = to;
    passes_.layout();
}

// one full-viewport pass into `view` (w x h, `fmt`): the depth and `src` sampled, the push constants (96 bytes)
void VkGsDevice::ao_pass(VkImageView view, VkFormat, std::uint32_t w, std::uint32_t h, VkPipeline pipe, VkImageView src, const void* push) {
    int& next = ao_next_[static_cast<std::size_t>(slot_i_)];
    if (next >= kAoSets) return;  // (more passes in a slot than its sets: not drawn)
    const VkDescriptorSet set = ao_sets_[static_cast<std::size_t>(slot_i_)][static_cast<std::size_t>(next++)];
    const VkDescriptorImageInfo di[3] = {{ao_near_, ao_depth_view_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                                         {ao_lin_, src, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                                         {ao_near_, ao_marks_view_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}};
    VkWriteDescriptorSet wr[3];
    for (std::uint32_t i = 0; i < 3; ++i) {
        wr[i] = vk_struct<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
        wr[i].dstSet = set;
        wr[i].dstBinding = i;
        wr[i].descriptorCount = 1;
        wr[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        wr[i].pImageInfo = &di[i];
    }
    vkUpdateDescriptorSets(dev_, 3, wr, 0, nullptr);
    auto ca = vk_struct<VkRenderingAttachmentInfo>(VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO);
    ca.imageView = view;
    ca.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    ca.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    auto ri = vk_struct<VkRenderingInfo>(VK_STRUCTURE_TYPE_RENDERING_INFO);
    ri.renderArea = {{0, 0}, {w, h}};
    ri.layerCount = 1;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachments = &ca;
    vkCmdBeginRendering(cmd_, &ri);
    const VkViewport vp{0, 0, static_cast<float>(w), static_cast<float>(h), 0, 1};
    const VkRect2D sc{{0, 0}, {w, h}};
    vkCmdSetViewport(cmd_, 0, 1, &vp);
    vkCmdSetScissor(cmd_, 0, 1, &sc);
    vkCmdBindPipeline(cmd_, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    vkCmdBindDescriptorSets(cmd_, VK_PIPELINE_BIND_POINT_GRAPHICS, ao_layout_, 0, 1, &set, 0, nullptr);
    vkCmdPushConstants(cmd_, ao_layout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0, 96, push);
    vkCmdDraw(cmd_, 3, 1, 0, 0);
    passes_.draw(3);
    vkCmdEndRendering(cmd_);
    unbind();
}

void VkGsDevice::unbind() {
    // (what the GS's draws had bound is no longer: bound again at their next draw)
    bound_pipe_ = VK_NULL_HANDLE;
    bound_set_ = bound_fbset_ = VK_NULL_HANDLE;
    push_valid_ = false;
    bound_pal_ = 0;
    bound_sc_ = VkRect2D{};
    bound_cmp_ = bound_dwrite_ = -1;  // (a pipeline without them as dynamic state: set again)
    bound_bconst_ = -1.0f;
    // (set 0 bound with another layout disturbs the tie's set 2: bound again)
    const Slot& s = slots_[static_cast<std::size_t>(slot_i_)];
    if (tie_on_ && s.tie_set != VK_NULL_HANDLE) vkCmdBindDescriptorSets(cmd_, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 2, 1, &s.tie_set, 0, nullptr);
}

// the passes' images for a size: the set made for it, else an unused one, else the one used longest ago
VkGsDevice::AoSet& VkGsDevice::ao_set(std::uint32_t aw, std::uint32_t ah, VkFormat ofmt, std::uint32_t tw, std::uint32_t th, std::uint32_t pmips) {
    AoSet* set = nullptr;
    for (AoSet& st : ao_imgs_)
        if (st.occ.image != VK_NULL_HANDLE && st.occ.w == aw && st.occ.h == ah && st.occ.fmt == ofmt && st.tmp.w == tw && st.tmp.h == th &&
            st.pyr.mips == pmips)
            set = &st;
    if (set == nullptr)
        for (AoSet& st : ao_imgs_)
            if (set == nullptr || (set->occ.image != VK_NULL_HANDLE && (st.occ.image == VK_NULL_HANDLE || st.used < set->used))) set = &st;
    set->used = ++ao_use_;
    return *set;
}

// The passes' depth and marks: a depth with a stencil sampled through each aspect's own view; without one, the marks a texel of
// ao_nomarks_ (0: no moby), so that binding 2 is always written
bool VkGsDevice::ao_marks_bind(VkImg& depth) {
    if (depth.stencil_view != VK_NULL_HANDLE) {
        ao_depth_view_ = depth.depth_view;
        ao_marks_view_ = depth.stencil_view;
        return true;
    }
    ao_depth_view_ = depth.view;
    if (ao_nomarks_.image == VK_NULL_HANDLE) {
        if (!ao_image(ao_nomarks_, VK_FORMAT_R8_UINT, 1, 1, 1)) return false;
        ao_layout(ao_nomarks_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkClearColorValue zero{};
        VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdClearColorImage(cmd_, ao_nomarks_.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &zero, 1, &range);
    }
    ao_layout(ao_nomarks_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    ao_marks_view_ = ao_nomarks_.view;
    return true;
}

// The marks read, cleared for the next frame's 3D: the game clears its depth by drawing (the EE's Z clears), which leaves the stencil
// as it was -- without this a frame's marks stayed, and the camera's turn spread them over the whole picture
void VkGsDevice::ao_marks_clear(VkImg& depth) {
    if (depth.stencil_view == VK_NULL_HANDLE) return;
    to_layout(cmd_, depth, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkClearDepthStencilValue zero{0.0f, 0};
    VkImageSubresourceRange range{VK_IMAGE_ASPECT_STENCIL_BIT, 0, 1, 0, 1};
    vkCmdClearDepthStencilImage(cmd_, depth.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &zero, 1, &range);
}

// the engine's other modes (GsAo::shader 1 .. 4: SSAO, SSAO+, HBAO, GTAO -- rac/look/glsl.h kAoBody, mrp_ao_modes.frag): the occlusion
// at the region's size from its depth, then MXAO's blur at the target's size, across into the copy and down multiplying the target
bool VkGsDevice::ao_modes(VkImg& color, VkImg& depth, const GsAo& ao) {
    AoSet& set = ao_set(ao.w, ao.h, VK_FORMAT_R8_UNORM, ao.w, ao.h, 1);
    // (no pyramid: a texel, so that the set's match by its levels holds)
    if (!ao_image(set.pyr, VK_FORMAT_R16G16B16A16_SFLOAT, 1, 1, 1) || !ao_image(set.occ, VK_FORMAT_R8_UNORM, ao.w, ao.h, 1) ||
        !ao_image(set.tmp, VK_FORMAT_R8_UNORM, ao.w, ao.h, 1))
        return false;
    if (!ao_marks_bind(depth)) return false;
    to_layout(cmd_, depth, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    ao_layout(set.tmp, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);  // (the occlusion's pass's second binding: unread)
    struct Push {
        float dmap[4], proj[4], param[4], param2[4], lin[4], blur[4];
    } pu{};
    static_assert(sizeof(Push) == 96);
    pu.dmap[2] = static_cast<float>(ao.w) / static_cast<float>(depth.w);
    pu.dmap[3] = static_cast<float>(ao.h) / static_cast<float>(depth.h);
    pu.proj[0] = ao.cx, pu.proj[1] = ao.cy, pu.proj[2] = ao.fx, pu.proj[3] = ao.fy;
    pu.param[0] = ao.radius, pu.param[1] = ao.strength, pu.param[2] = ao.bias, pu.param[3] = static_cast<float>(ao.shader);
    pu.param2[1] = 30.0f;
    pu.lin[0] = ao.depth, pu.lin[2] = static_cast<float>(ao.w), pu.lin[3] = static_cast<float>(ao.h);
    pu.blur[2] = ao.moby;
    ao_layout(set.occ, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    ao_pass(set.occ.view0, VK_FORMAT_R8_UNORM, ao.w, ao.h, ao_modes_pipe_, set.tmp.view, &pu);
    ao_layout(set.occ, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    pu.blur[0] = 1.0f / static_cast<float>(ao.w);
    ao_layout(set.tmp, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    ao_pass(set.tmp.view0, VK_FORMAT_R8_UNORM, ao.w, ao.h, ao_blur_pipe_, set.occ.view, &pu);
    ao_layout(set.tmp, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    pu.blur[0] = 0.0f;
    pu.blur[1] = 1.0f / static_cast<float>(ao.h);
    to_layout(cmd_, color, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    ao_pass(color.view, kColorFormat, ao.w, ao.h, ao.show ? ao_show_pipe_ : ao_mul_pipe_, set.tmp.view, &pu);
    ao_marks_clear(depth);
    return true;
}

bool VkGsDevice::ambient_occlusion(GsImage* gc, GsImage* gd, const GsAo& ao) {
    if (!ao_init() || ao.w < 8 || ao.h < 8) return false;
    VkImg &color = *img(gc), &depth = *img(gd);
    if (ao.shader != 5) return ao_modes(color, depth, ao);
    const std::uint32_t aw = ao.half ? std::max(4u, ao.w / 2) : ao.w, ah = ao.half ? std::max(4u, ao.h / 2) : ao.h;
    // (MXAO 1/2: the blur at the occlusion's size, the distance beside the occlusion, then the upsample onto the target -- the blur's two
    // passes at the target's size, each reading the depth 9 times a pixel, were 1.3 of its 2.4 ms at 5120 x 1440. RAC2_AO_BLUR_FULL=1: the
    // blur at the target's size, as before; 2 (testing) the two by turns)
    static const int blur_full = [] {
        const char* e = std::getenv("RAC2_AO_BLUR_FULL");
        return e != nullptr ? std::atoi(e) : 0;
    }();
    static unsigned turn = 0;
    const bool small = ao.half && (blur_full == 0 || (blur_full == 2 && (++turn & 1) != 0));
    const std::uint32_t tw = small ? aw : ao.w, th = small ? ah : ao.h;
    const VkFormat ofmt = small ? VK_FORMAT_R16G16_SFLOAT : VK_FORMAT_R8_UNORM;
    // the pyramid: levels 1 to 4 of the occlusion's size (fewer for a small one)
    std::uint32_t levels = 1;
    while (levels < 5 && (aw >> levels) >= 4 && (ah >> levels) >= 4) ++levels;
    const std::uint32_t pmips = std::max(1u, levels - 1);
    // this size's set: the one made for it, else an unused one, else the one used longest ago
    AoSet* set = &ao_set(aw, ah, ofmt, tw, th, pmips);
    AoImg &ao_pyr_ = set->pyr, &ao_occ_ = set->occ, &ao_tmp_ = set->tmp;
    if (!ao_image(ao_pyr_, VK_FORMAT_R16G16B16A16_SFLOAT, std::max(1u, aw / 2), std::max(1u, ah / 2), pmips) ||
        !ao_image(ao_occ_, ofmt, aw, ah, 1) || !ao_image(ao_tmp_, ofmt, tw, th, 1))
        return false;
    if (!ao_marks_bind(depth)) return false;
    // (RAC2_GPU_PASSES: the passes apart -- the caller's segment, outside kind 3, is the pyramid's; 4 the occlusion, 5 and 6 the blur at the
    // target's size, 8 and 9 at the occlusion's, 7 the upsample)
    const std::uint64_t pass_base = passes_.key() & ~(15ull << 58);
    auto pass_sub = [&](std::uint64_t kind) {
        if (passes_.on() && (pass_base >> 62) == 1) passes_.mark(cmd_, slot_i_, pass_base | kind << 58, false);
    };
    to_layout(cmd_, depth, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    ao_layout(ao_occ_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);  // (the pyramid's pass's second binding: unread)
    struct Push {
        float dmap[4], proj[4], param[4], param2[4], lin[4], blur[4];
    } pu{};
    static_assert(sizeof(Push) == 96);
    pu.dmap[2] = static_cast<float>(ao.w) / static_cast<float>(depth.w);
    pu.dmap[3] = static_cast<float>(ao.h) / static_cast<float>(depth.h);
    pu.proj[0] = ao.cx, pu.proj[1] = ao.cy, pu.proj[2] = ao.fx, pu.proj[3] = ao.fy;
    pu.param[0] = ao.radius, pu.param[1] = ao.strength, pu.param[2] = ao.bias, pu.param[3] = static_cast<float>(levels - 1);
    pu.param2[0] = ao.bounce, pu.param2[1] = 30.0f, pu.param2[2] = 1.0f / static_cast<float>(aw), pu.param2[3] = 1.0f / static_cast<float>(ah);
    pu.lin[0] = ao.depth, pu.lin[2] = static_cast<float>(aw), pu.lin[3] = static_cast<float>(ah);
    pu.blur[2] = ao.moby;
    // the pyramid's level 1, then its levels below by linear blits
    ao_layout(ao_pyr_, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    ao_pass(ao_pyr_.view0, VK_FORMAT_R16G16B16A16_SFLOAT, ao_pyr_.w, ao_pyr_.h, ao_pyr_pipe_, ao_occ_.view, &pu);
    {
        auto bar = [&](std::uint32_t level, VkImageLayout from, VkImageLayout to) {
            auto b = vk_struct<VkImageMemoryBarrier>(VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER);
            b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
            b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
            b.oldLayout = from;
            b.newLayout = to;
            b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            b.image = ao_pyr_.image;
            b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, level, 1, 0, 1};
            vkCmdPipelineBarrier(cmd_, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
        };
        bar(0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        for (std::uint32_t l = 1; l < pmips; ++l) {
            bar(l, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
            VkImageBlit bl{};
            bl.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, l - 1, 0, 1};
            bl.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, l, 0, 1};
            bl.srcOffsets[1] = {static_cast<std::int32_t>(std::max(1u, ao_pyr_.w >> (l - 1))), static_cast<std::int32_t>(std::max(1u, ao_pyr_.h >> (l - 1))), 1};
            bl.dstOffsets[1] = {static_cast<std::int32_t>(std::max(1u, ao_pyr_.w >> l)), static_cast<std::int32_t>(std::max(1u, ao_pyr_.h >> l)), 1};
            vkCmdBlitImage(cmd_, ao_pyr_.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, ao_pyr_.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bl,
                           VK_FILTER_LINEAR);
            bar(l, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        }
        ao_pyr_.layout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        ao_layout(ao_pyr_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }
    // the occlusion
    pass_sub(4);
    ao_layout(ao_occ_, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    ao_pass(ao_occ_.view0, ofmt, aw, ah, small ? ao_mx2_pipe_ : ao_mx_pipe_, ao_pyr_.view, &pu);
    ao_layout(ao_occ_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    // the blur: across into the copy (at the region's size: MXAO 1/2's upsample), then down multiplying the target's region; MXAO 1/2,
    // across into the copy and down into the occlusion's image (read by the pass before, done) at the occlusion's size -- a texel a step
    // both ways --, then the upsample multiplying the target's region
    pass_sub(small ? 8 : 5);
    pu.blur[0] = 1.0f / static_cast<float>(aw);
    pu.lin[1] = small ? 1.0f : 0.0f;
    ao_layout(ao_tmp_, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    ao_pass(ao_tmp_.view0, ofmt, tw, th, small ? ao_blur2_pipe_ : ao_blur_pipe_, ao_occ_.view, &pu);
    ao_layout(ao_tmp_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    pu.blur[0] = 0.0f;
    pu.blur[1] = 1.0f / static_cast<float>(th);
    pass_sub(small ? 9 : 6);
    if (small) {
        ao_layout(ao_occ_, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        ao_pass(ao_occ_.view0, ofmt, aw, ah, ao_blur2_pipe_, ao_tmp_.view, &pu);
        ao_layout(ao_occ_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        pu.blur[1] = 0.0f;
        pu.blur[3] = 1.0f;
        pu.lin[1] = 0.0f;
        pass_sub(7);
    }
    to_layout(cmd_, color, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    ao_pass(color.view, kColorFormat, ao.w, ao.h, ao.show ? ao_show_pipe_ : ao_mul_pipe_, small ? ao_occ_.view : ao_tmp_.view, &pu);
    ao_marks_clear(depth);
    return true;
}

// ---- the sun's shadows and rays (docs/mrp-sun.md) ----

bool VkGsDevice::look_init() { return look_.init(c_.physical, dev_, cache_, kColorFormat); }

// What the casters' pipelines are made of: the GS's layout with a fourth set (the cascade's matrix), so that a draw's own sets and
// constants bind to it as they are
bool VkGsDevice::cast_init() {
    if (cast_layout_ != VK_NULL_HANDLE || cast_failed_) return !cast_failed_;
    cast_failed_ = true;
    if (!look_init()) return false;
    const VkPushConstantRange push{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                                   static_cast<std::uint32_t>(caps_.palette ? kGsPalOffset + kGsPalBytes : sizeof(GsPush))};
    const VkDescriptorSetLayout sets[4] = {set_layout_, fb_layout_, tie_layout_, look_.cast_layout()};
    auto lci = vk_struct<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
    lci.setLayoutCount = 4;
    lci.pSetLayouts = sets;
    lci.pushConstantRangeCount = 1;
    lci.pPushConstantRanges = &push;
    if (vkCreatePipelineLayout(dev_, &lci, nullptr, &cast_layout_) != VK_SUCCESS) return cast_layout_ = VK_NULL_HANDLE, false;
    const std::pair<const std::uint32_t*, std::size_t> code[4] = {{kMrpCastGsVert, sizeof kMrpCastGsVert}, {kMrpCastGszVert, sizeof kMrpCastGszVert},
                                                                  {kMrpCastTieVert, sizeof kMrpCastTieVert}, {kMrpCastTieInstVert, sizeof kMrpCastTieInstVert}};
    for (std::size_t i = 0; i < 4; ++i) {
        auto sm = vk_struct<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO);
        sm.codeSize = code[i].second;
        sm.pCode = code[i].first;
        if (vkCreateShaderModule(dev_, &sm, nullptr, &cast_verts_[i]) != VK_SUCCESS) return cast_verts_[i] = VK_NULL_HANDLE, false;
    }
    cast_failed_ = false;
    return true;
}

// A caster's pipeline: its vertices' kind, and its fragment shader where the alpha test may discard; nothing of its colours
constexpr std::uint32_t cast_key(std::uint32_t pipe) {
    pipe &= kGsPipeTie | kGsPipeMrp | kGsPipeMrpZ | kGsPipeInst | kGsPipeEarlyZ | kGsPipeSimple;
    if ((pipe & kGsPipeEarlyZ) != 0) pipe &= ~kGsPipeSimple;
    return pipe | kGsPipeCast;
}

void VkGsDevice::cast(const GsDrawKey& k, Caster c) {
    if (casters_.size() >= kMostCasters) return;
    // (its texture read again once the 3D is over: a frame's image or a copy of one is another by then)
    if (k.tex != nullptr && k.tex->kind != GsImageKind::Texture && (k.pipe & kGsPipeEarlyZ) == 0) return;
    const Slot& s = slots_[static_cast<std::size_t>(slot_i_)];
    c.pipe = cast_key(k.pipe);
    c.target = target_;
    c.tex = img(k.tex)->set;
    c.tie = tie_on_ ? s.tie_set : VK_NULL_HANDLE;
    c.slot = slot_i_;
    c.push = k.push;
    casters_.push_back(c);
}

#if RAC2_HAS_NATIVE_DRAW
rac::gpu::Device* VkGsDevice::scene_device() {
    if (std::exchange(scene_.tried, true)) return scene_.device.get();
    const std::vector<rac::gpu::ShaderBlob> shaders = native::scene_shaders();
    rac::gpu::ShaderTable table;
    table.blobs = shaders.data(), table.count = static_cast<std::uint32_t>(shaders.size());
    std::string error = "no device";
    std::unique_ptr<rac::gpu::Device> made = create_engine_device(c_);
    if (made == nullptr || !made->init(table, kGsSlots, error)) {
        std::fprintf(stderr, "[native-world] the engine cannot draw the world: %s\n", error.c_str());
        native::scene_gone();
        return nullptr;
    }
    scene_.device = std::move(made);
    return scene_.device.get();
}

void VkGsDevice::Scene::scene_begin() { device->begin_external(d.cmd_, d.slot_i_, std::exchange(fresh, false)); }
bool VkGsDevice::Scene::scene_join() {
    const VkFormat stencil = d.rendering_stencil_ ? kDepthStencilFormat : VK_FORMAT_UNDEFINED;
    return joined = device->join_rendering(kColorFormat, d.rendering_stencil_ ? kDepthStencilFormat : kDepthFormat, stencil);
}
void VkGsDevice::Scene::scene_end() {
#if RAC2_MATERIALS
    d.material_now_ = VK_NULL_HANDLE;
#endif
    if (std::exchange(joined, false)) device->leave_rendering();
    device->end_external();
    d.bound_vbuf_ = d.bound_vbuf1_ = d.bound_ibuf_ = VK_NULL_HANDLE;
    d.unbind();
}
#endif

bool VkGsDevice::sun_shadows(GsImage* gc, GsImage* gd, const GsShadows& asked) {
    GsShadows s = asked;
    // (the core takes the picture's half height from the target's rows in use, as many as the 3D drew on: its projection's centre is the
    // view's own. The level's geometry needs the exact one, the frame's draws go through the same number twice)
    // (A hundredth and less is a frame moved by half a line, and stays)
    if (const float k = 2.0f * s.view.cy / static_cast<float>(s.view.h); k > 0.0f && std::fabs(k - 1.0f) > 0.01f) s.view.fy *= k;
    // (and a point read from the depth twice as far as it is: under a floor, in the shadow of the floor itself)
    s.view.depth = mrp::depth_scale(mrp::g_look_near);
    VkImg &color = *img(gc), &depth = *img(gd);
    std::erase_if(casters_, [&](const Caster& c) { return c.target != &color; });  // (another picture's, of another view)
    if (!cast_init()) return false;
    bool world = false;
#if RAC2_HAS_NATIVE_DRAW
    if (world_ == nullptr) world_ = std::make_unique<native::WorldCaster>(create_engine_device(c_));
    world = world_->begin(cmd_, slot_i_, world_fresh_);
    world_fresh_ = false;
#endif
    if ((casters_.empty() && !world) || !look_.prepare(cmd_, slot_i_, s, color.w, color.h)) return false;
    for (const Caster& c : casters_)  // (the slots since that one hold their buffers and what they threw away until this one is done)
        for (int i = c.slot; i != slot_i_; i = (i + 1) % kGsSlots) lent_[static_cast<std::size_t>(i)] = slot_i_;
    const VkDescriptorSet cast_set = look_.cast_set();
    constexpr VkShaderStageFlags kStages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    for (int k = 0; k < rac::look::kCascades; ++k) {
        if (!look_.due(k)) continue;
        look_.begin_map(cmd_, k);
        const std::uint32_t at = look_.cast_offset(k);
        VkPipeline pipe = VK_NULL_HANDLE;
        VkDescriptorSet tex = VK_NULL_HANDLE, tie = VK_NULL_HANDLE;
        VkBuffer vb = VK_NULL_HANDLE, vb1 = VK_NULL_HANDLE, ib = VK_NULL_HANDLE;
        const GsPush* push = nullptr;
        vkCmdBindDescriptorSets(cmd_, VK_PIPELINE_BIND_POINT_GRAPHICS, cast_layout_, 3, 1, &cast_set, 1, &at);
        const VkDeviceSize zero = 0;
        for (const Caster& c : casters_) {
            const VkPipeline p = pipeline(c.pipe);
            if (p == VK_NULL_HANDLE || ((c.pipe & kGsPipeTie) != 0 && c.tie == VK_NULL_HANDLE)) continue;
            if (p != pipe) vkCmdBindPipeline(cmd_, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe = p);
            if (c.tex != tex) vkCmdBindDescriptorSets(cmd_, VK_PIPELINE_BIND_POINT_GRAPHICS, cast_layout_, 0, 1, &(tex = c.tex), 0, nullptr);
            if ((c.pipe & kGsPipeTie) != 0 && c.tie != tie) {
                vkCmdBindDescriptorSets(cmd_, VK_PIPELINE_BIND_POINT_GRAPHICS, cast_layout_, 2, 1, &(tie = c.tie), 0, nullptr);
                vkCmdBindDescriptorSets(cmd_, VK_PIPELINE_BIND_POINT_GRAPHICS, cast_layout_, 3, 1, &cast_set, 1, &at);
            }
            if (push == nullptr || std::memcmp(push, &c.push, sizeof(GsPush)) != 0) vkCmdPushConstants(cmd_, cast_layout_, kStages, 0, sizeof(GsPush), push = &c.push);
            if (c.vb != vb) vkCmdBindVertexBuffers(cmd_, 0, 1, &(vb = c.vb), &zero);
            if (c.vb1 != VK_NULL_HANDLE && c.vb1 != vb1) vkCmdBindVertexBuffers(cmd_, 1, 1, &(vb1 = c.vb1), &zero);
            if (c.ib == VK_NULL_HANDLE) {
                vkCmdDraw(cmd_, c.count, 1, c.first, 0);
                continue;
            }
            if (c.ib != ib) vkCmdBindIndexBuffer(cmd_, ib = c.ib, 0, VK_INDEX_TYPE_UINT32);
            vkCmdDrawIndexed(cmd_, c.count, c.ninst, c.first, c.vbase, c.first_inst);
        }
#if RAC2_HAS_NATIVE_DRAW
        if (world) world_->draw(cmd_, slot_i_, VkLook::kMapFormat, look_.held(k), k);
        std::uint64_t own = 0;
        for (const Caster& c : casters_) own += std::uint64_t{c.count} / 3 * (c.ib == VK_NULL_HANDLE ? 1 : c.ninst);
        world_->drew(k, casters_.size(), own);
#endif
        look_.end_map(cmd_);
    }
    casters_.clear();
    to_layout(cmd_, depth, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    to_layout(cmd_, color, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    look_.shade(cmd_, depth.depth_view != VK_NULL_HANDLE ? depth.depth_view : depth.view, color.view, s);
    mrp::g_own_shadows.drawn(true);
    bound_vbuf_ = bound_vbuf1_ = bound_ibuf_ = VK_NULL_HANDLE;
    unbind();
    return true;
}

bool VkGsDevice::sun_rays(GsImage* gc, GsImage* gd, const GsRays& r) {
    if (!look_init()) return false;
    VkImg &color = *img(gc), &depth = *img(gd);
    const VkImageView dv = depth.depth_view != VK_NULL_HANDLE ? depth.depth_view : depth.view;
    to_layout(cmd_, depth, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    to_layout(cmd_, color, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    const bool made = look_.rays_make(cmd_, slot_i_, r, dv, color.view, color.w, color.h);
    if (made) {
        to_layout(cmd_, color, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        look_.rays_add(cmd_, r, dv, color.view);
    }
    unbind();
    return made;
}

#if RAC2_MATERIALS
bool VkGsDevice::init_material() {
    constexpr uint32_t count = 8 * kGsSlots;
    VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 3 * count};
    auto pool = vk_struct<VkDescriptorPoolCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO);
    pool.maxSets = count, pool.poolSizeCount = 1, pool.pPoolSizes = &size;
    if (vkCreateDescriptorPool(dev_, &pool, nullptr, &material_pool_) != VK_SUCCESS) return false;
    const VkDescriptorSetLayoutBinding bindings[] = {
        {6, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {7, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {10, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}};
    auto dl = vk_struct<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
    dl.bindingCount = 3, dl.pBindings = bindings;
    if (vkCreateDescriptorSetLayout(dev_, &dl, nullptr, &material_set_) != VK_SUCCESS) return false;
    const VkDescriptorSetLayout sets[] = {set_layout_, fb_layout_, tie_layout_, material_set_};
    const VkPushConstantRange push{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                                  static_cast<uint32_t>(caps_.palette ? kGsPalOffset + kGsPalBytes : sizeof(GsPush))};
    auto l = vk_struct<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
    l.setLayoutCount = 4, l.pSetLayouts = sets, l.pushConstantRangeCount = 1, l.pPushConstantRanges = &push;
    if (vkCreatePipelineLayout(dev_, &l, nullptr, &material_layout_) != VK_SUCCESS) return false;
    auto sm = vk_struct<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO);
    sm.codeSize = sizeof kMaterialFrag, sm.pCode = kMaterialFrag;
    return vkCreateShaderModule(dev_, &sm, nullptr, &material_frag_) == VK_SUCCESS;
}

bool VkGsDevice::prepare_material() {
    if (material_now_) return true;
    const auto* data = native::material_data();
    if (!data || material_failed_) return false;
    if (!material_frag_ && !init_material()) {
        std::fprintf(stderr, "[materials] cannot create Vulkan object shader and layout\n");
        material_failed_ = true;
        return false;
    }
    auto& slot = slots_[static_cast<size_t>(slot_i_)];
    if (slot.used >= 8) return false;
    if (slot.used == slot.materials.size()) {
        using Data = native::MaterialData;
        MaterialView item;
        item.buffer = make_buffer(GsBufferKind::Storage, sizeof(Data));
        auto ai = vk_struct<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO);
        ai.descriptorPool = material_pool_, ai.descriptorSetCount = 1, ai.pSetLayouts = &material_set_;
        if (!item.buffer || !item.buffer->ptr || vkAllocateDescriptorSets(dev_, &ai, &item.set) != VK_SUCCESS) {
            destroy(item.buffer);
            material_failed_ = true;
            std::fprintf(stderr, "[materials] cannot allocate Vulkan object light data\n");
            return false;
        }
        const VkBuffer b = vbuf(item.buffer);
        VkDescriptorBufferInfo info[] = {{b, offsetof(Data, surfaces), VK_WHOLE_SIZE},
                                         {b, offsetof(Data, points), sizeof(Data::points)},
                                         {b, offsetof(Data, light), sizeof(Data::light)}};
        const uint32_t bindings[] = {6, 7, 10};
        VkWriteDescriptorSet writes[3];
        for (size_t i = 0; i < 3; ++i) {
            auto& w = writes[i];
            w = vk_struct<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
            w.dstSet = item.set, w.dstBinding = bindings[i], w.descriptorCount = 1;
            w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, w.pBufferInfo = &info[i];
        }
        vkUpdateDescriptorSets(dev_, 3, writes, 0, nullptr);
        slot.materials.push_back(item);
    }
    const auto& item = slot.materials[slot.used++];
    std::memcpy(item.buffer->ptr, data, sizeof *data);
    material_now_ = item.set;
    return true;
}
#endif

// ---- drawing ----

VkPipeline VkGsDevice::pipeline(std::uint32_t key) {
    if (key == pipe_key_[0]) return pipe_val_[0];
    if (key == pipe_key_[1]) return pipe_val_[1];
    auto it = pipes_.find(key);
    if (it != pipes_.end()) {
        const unsigned i = pipe_next_++ & 1;
        pipe_key_[i] = key;
        pipe_val_[i] = it->second;
        return it->second;
    }
    const bool tie = (key & kGsPipeTie) != 0;
    const bool cast = (key & kGsPipeCast) != 0;  // (into the sun's maps: the depth alone, cast_key's)
    if (cast && !cast_init()) return VK_NULL_HANDLE;
    VkPipelineShaderStageCreateInfo stages[2]{};
    const bool inst = tie && (key & kGsPipeMrp) != 0 && (key & kGsPipeInst) != 0;
    const VkShaderModule vs = cast                       ? cast_verts_[(key & kGsPipeMrpZ) != 0 ? 1 : !tie ? 0 : inst ? 3 : 2]
                              : (key & kGsPipeMrpZ) != 0 ? mrp_gsz_vert_
                              : (key & kGsPipeMrp) != 0 ? (tie ? (inst ? mrp_tie_inst_vert_ : mrp_tie_vert_) : mrp_gs_vert_)
                              : tie                     ? tie_vert_
                                                        : vert_;
    stages[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vs, "main", nullptr};
    stages[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT,
#if RAC2_MATERIALS
                 (key & kMaterial) != 0 ? material_frag_ :
#endif
                 (key & kGsPipeFetch) != 0 ? fetch_frag_
                 : (key & kGsPipeDst) != 0 ? dst_frag_
                 : (key & kGsPipeSimple) != 0 ? ((key & kGsPipeEarlyZ) != 0 ? simple_early_frag_ : simple_frag_)
                 : (key & kGsPipeEarlyZ) != 0 ? early_frag_
                                              : frag_,
                 "main",
                 nullptr};
    if (vs == VK_NULL_HANDLE || stages[1].module == VK_NULL_HANDLE) {
        pipes_[key] = VK_NULL_HANDLE;
        return VK_NULL_HANDLE;
    }
    VkVertexInputBindingDescription binding{0, tie ? (tie_verify_ ? 12u : 8u) : static_cast<std::uint32_t>(sizeof(GsVertex)), VK_VERTEX_INPUT_RATE_VERTEX};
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
    if (tie) {
        vi.vertexAttributeDescriptionCount = 1;
        vi.pVertexAttributeDescriptions = &tie_attr;
    }
    // (kGsPipeInst: binding 0 the vertices' refs, location 1; binding 1 the instances' records, location 0, one a draw's instance)
    const VkVertexInputBindingDescription inst_bind[2] = {{0, 4, VK_VERTEX_INPUT_RATE_VERTEX}, {1, 4, VK_VERTEX_INPUT_RATE_INSTANCE}};
    const VkVertexInputAttributeDescription inst_attr[2] = {{0, 1, VK_FORMAT_R32_UINT, 0}, {1, 0, VK_FORMAT_R32_UINT, 0}};
    if (inst) {
        vi.vertexBindingDescriptionCount = 2;
        vi.pVertexBindingDescriptions = inst_bind;
        vi.vertexAttributeDescriptionCount = 2;
        vi.pVertexAttributeDescriptions = inst_attr;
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
    if (cast) {  // (rac1-native's offset)
        rs.depthBiasEnable = VK_TRUE;
        rs.depthBiasSlopeFactor = 1.5f;
        rs.depthBiasConstantFactor = 2.0f;
    }
    auto ms = vk_struct<VkPipelineMultisampleStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO);
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    auto ds = vk_struct<VkPipelineDepthStencilStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO);
    ds.depthTestEnable = VK_TRUE;  // (the test, the write and the compare are dynamic)
    if ((key & kPipeStencil) != 0 && (key & kGsPipeMoby) != 0) {  // (a moby's pixels that pass the depth test: bit 0 set)
        ds.stencilTestEnable = VK_TRUE;
        ds.front = {VK_STENCIL_OP_KEEP, VK_STENCIL_OP_REPLACE, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_ALWAYS, 1u, 1u, 1u};
        ds.back = ds.front;
    }
    VkPipelineColorBlendAttachmentState ba{};
    ba.blendEnable = (key & 1u) != 0 ? VK_TRUE : VK_FALSE;
    ba.colorBlendOp = static_cast<VkBlendOp>((key >> 1) & 3u);  // (GsBlendOp, GsBlendFactor: Vulkan's numbers)
    ba.srcColorBlendFactor = static_cast<VkBlendFactor>((key >> 3) & 31u);
    ba.dstColorBlendFactor = static_cast<VkBlendFactor>((key >> 8) & 31u);
    ba.alphaBlendOp = VK_BLEND_OP_ADD;
    ba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    ba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
    ba.colorWriteMask = (key >> 13) & 15u;
    auto cb = vk_struct<VkPipelineColorBlendStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO);
    cb.attachmentCount = cast ? 0 : 1;
    cb.pAttachments = &ba;
    const VkDynamicState dyn[] = {VK_DYNAMIC_STATE_VIEWPORT,          VK_DYNAMIC_STATE_SCISSOR,           VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE,
                                  VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE, VK_DYNAMIC_STATE_DEPTH_COMPARE_OP, VK_DYNAMIC_STATE_BLEND_CONSTANTS};
    auto dy = vk_struct<VkPipelineDynamicStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO);
    dy.dynamicStateCount = cast ? 5 : 6;
    dy.pDynamicStates = dyn;
    const VkFormat color = kColorFormat;
    auto ri = vk_struct<VkPipelineRenderingCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO);
    ri.colorAttachmentCount = cast ? 0 : 1;
    ri.pColorAttachmentFormats = &color;
    ri.depthAttachmentFormat = (key & kPipeStencil) != 0 ? kDepthStencilFormat : kDepthFormat;
    if ((key & kPipeStencil) != 0) ri.stencilAttachmentFormat = kDepthStencilFormat;
    auto ci = vk_struct<VkGraphicsPipelineCreateInfo>(VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO);
    ci.pNext = &ri;
    ci.stageCount = cast && (key & kGsPipeEarlyZ) != 0 ? 1 : 2;  // (no texel discarded: no shader for its pixels)
    ci.pStages = stages;
    ci.pVertexInputState = &vi;
    ci.pInputAssemblyState = &ia;
    ci.pViewportState = &vp;
    ci.pRasterizationState = &rs;
    ci.pMultisampleState = &ms;
    ci.pDepthStencilState = &ds;
    ci.pColorBlendState = &cb;
    ci.pDynamicState = &dy;
    ci.layout = cast ? cast_layout_ : layout_;
#if RAC2_MATERIALS
    if (key & kMaterial) ci.layout = material_layout_;
#endif
    VkPipeline p = VK_NULL_HANDLE;
    const auto t0 = std::chrono::steady_clock::now();
    if (VkResult r = vkCreateGraphicsPipelines(dev_, cache_, 1, &ci, nullptr, &p); r != VK_SUCCESS) {
        std::fprintf(stderr, "[gs-vk] vkCreateGraphicsPipelines failed (%d), key %x\n", static_cast<int>(r), key);
        p = VK_NULL_HANDLE;
    }
    {  // (RAC2_PIPE_STATS=1, testing: each pipeline made on first use, how long it took; the count and the total)
        static const bool stats = std::getenv("RAC2_PIPE_STATS") != nullptr;
        if (stats) {
            static int n = 0;
            static double total = 0;
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            total += ms;
            std::fprintf(stderr, "[gs-vk] pipeline %d (key %08x) made in %.2f ms, %.1f ms in all (vsync %llu)\n", ++n, key, ms, total, static_cast<unsigned long long>(prof::vsyncs_total()));
        }
    }
    pipes_[key] = p;
    if (p != VK_NULL_HANDLE && !warming_) warm_note(key);
    return p;
}

// (RAC2_PIPE_WARM) the keys the boot and levels 1 .. 26 made in the tours and at 5120 x 1440 with the original graphics (polish
// dca5cba): made at the first start too, before any level was seen on this machine
constexpr std::uint32_t kWarmKeys[] = {
    0x0001f209, 0x0015e009, 0x001de009, 0x0020f209, 0x0021f209, 0x00231209, 0x0023ed09, 0x0024f209, 0x0025f209, 0x0040e000,
    0x0040f209, 0x0041e000, 0x0041e109, 0x0041ed09, 0x0041f209, 0x00611209, 0x0061e000, 0x0061f209, 0x0090e109, 0x0090f209,
    0x0091e109, 0x0091f209, 0x0098f209, 0x0099f209, 0x00a0e109, 0x00a0f209, 0x00a1e109, 0x00a1f209, 0x00d0e109, 0x00d0f209,
    0x00d1e009, 0x00d1e109, 0x00d1f209, 0x00d81209, 0x00d8e109, 0x00d8f209, 0x00d9e009, 0x00d9e109, 0x00d9f209, 0x00e0e000,
    0x00e0e009, 0x00e0e109, 0x00e0ed09, 0x00e0f209, 0x00e1e000, 0x00e1e009, 0x00e1e109, 0x00e1ed09, 0x00e1f209, 0x0198f209,
    0x0199f209, 0x01d8f209, 0x01d9e009, 0x01d9e109, 0x01d9f209
};

void VkGsDevice::warm_pipelines() {
    if (warm_dir_.empty()) return;
    std::vector<std::uint32_t> keys(std::begin(kWarmKeys), std::end(kWarmKeys));
    if (std::FILE* f = std::fopen((warm_dir_ / "gs-pipelines.keys").string().c_str(), "r")) {
        unsigned k = 0;
        while (std::fscanf(f, "%x", &k) == 1) keys.push_back(k);
        std::fclose(f);
    }
    const auto t0 = std::chrono::steady_clock::now();
    warming_ = true;
    size_t made = 0;
    for (const std::uint32_t k : keys) {
        if (pipes_.find(k) == pipes_.end()) made += pipeline(k) != VK_NULL_HANDLE;
        // (with the mobys' marks the MRP's depth has a stencil: its pipelines' other format)
        if (ao_marks_ && (k & (kPipeStencil | kGsPipeCast)) == 0 && pipes_.find(k | kPipeStencil) == pipes_.end()) made += pipeline(k | kPipeStencil) != VK_NULL_HANDLE;
    }
    warming_ = false;
    cache_dirty_ = cache_dirty_ || made != 0;  // (the cache's data saved at the end: those made from it or into it)
    if (made != 0)
        std::fprintf(stderr, "[%s] pipelines made before the first frame: %zu of %zu (built in, and noted in %s), %.0f ms\n", tag(), made, keys.size(),
                     (warm_dir_ / "gs-pipelines.keys").string().c_str(), std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
}

void VkGsDevice::warm_note(std::uint32_t key) {
#if RAC2_MATERIALS
    if (key & kMaterial) return;
#endif
    if (warm_dir_.empty()) return;
    cache_dirty_ = true;
    if (warm_keys_ == nullptr) {
        std::error_code ec;
        std::filesystem::create_directories(warm_dir_, ec);
        warm_keys_ = std::fopen((warm_dir_ / "gs-pipelines.keys").string().c_str(), "a");
        if (warm_keys_ == nullptr) {
            warm_dir_.clear();
            return;
        }
    }
    std::fprintf(warm_keys_, "%08x\n", key);
    std::fflush(warm_keys_);
}

void VkGsDevice::warm_save() {
    if (warm_keys_ != nullptr) std::fclose(warm_keys_), warm_keys_ = nullptr;
    if (warm_dir_.empty() || !cache_dirty_ || cache_ == VK_NULL_HANDLE) return;
    size_t n = 0;
    if (vkGetPipelineCacheData(dev_, cache_, &n, nullptr) != VK_SUCCESS || n == 0) return;
    std::vector<char> data(n);
    if (vkGetPipelineCacheData(dev_, cache_, &n, data.data()) != VK_SUCCESS) return;
    std::error_code dir_ec;
    std::filesystem::create_directories(warm_dir_, dir_ec);
    const std::filesystem::path tmp = warm_dir_ / "gs-pipelines.cache.tmp";
    if (std::FILE* f = std::fopen(tmp.string().c_str(), "wb")) {
        const bool ok = std::fwrite(data.data(), 1, n, f) == n;
        std::fclose(f);
        std::error_code ec;
        if (ok) std::filesystem::rename(tmp, warm_dir_ / "gs-pipelines.cache", ec);
    }
}

void VkGsDevice::begin_rendering(GsImage* gt, GsImage* gd) {
    VkImg &color = *img(gt), &depth = *img(gd);
    target_ = &color;
    // (RENDERING_LOCAL_READ wants the image an input attachment, VUID-VkImageMemoryBarrier-srcQueueFamilyIndex-09550: an MRP
    // target is one unless RAC2_VK_MRP_INPUT_ATT=0 or the device has no local read; then nothing reads it as one)
    const VkImageLayout lay = color.input_att ? att_layout_ : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    to_layout(cmd_, color, lay);
    to_layout(cmd_, depth, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);
    auto ca = vk_struct<VkRenderingAttachmentInfo>(VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO);
    ca.imageView = color.view;
    ca.imageLayout = lay;
    ca.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    const bool stencil = (depth.aspect & VK_IMAGE_ASPECT_STENCIL_BIT) != 0;
    rendering_stencil_ = stencil;
    auto da = vk_struct<VkRenderingAttachmentInfo>(VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO);
    da.imageView = depth.view;
    da.imageLayout = stencil ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    da.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    da.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    auto ri = vk_struct<VkRenderingInfo>(VK_STRUCTURE_TYPE_RENDERING_INFO);
    ri.renderArea = {{0, 0}, {std::min(color.w, depth.w), std::min(color.h, depth.h)}};
    ri.layerCount = 1;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachments = &ca;
    ri.pDepthAttachment = &da;
    if (stencil) ri.pStencilAttachment = &da;
    vkCmdBeginRendering(cmd_, &ri);
    VkViewport vp{0, 0, static_cast<float>(color.w), static_cast<float>(color.h), 0, 1};
    vkCmdSetViewport(cmd_, 0, 1, &vp);
}

bool VkGsDevice::draw(const GsDrawKey& k, const GsBuffer* vb, std::uint32_t first, std::uint32_t count, const std::uint32_t* pal) {
    if (!bind_draw(k, vb, pal)) return false;
    vkCmdDraw(cmd_, count, 1, first, 0);
    if ((k.pipe & kGsPipeCast) != 0) {
        Caster c;
        c.vb = vbuf(vb), c.first = first, c.count = count;
        cast(k, c);
    }
    passes_.draw(count);
    return true;
}

// An indexed draw's range must be inside its index buffer: RADV and the other drivers read past it as they like, and the Radeon
// RX 5000s (GFX10) can hang on it (rac1 issue #210). A draw out of it is not sent, and said once.
bool VkGsDevice::indices_inside(const GsBuffer* ib, std::uint32_t first, std::uint32_t count) {
    if (ib != nullptr && count != 0 && (static_cast<std::uint64_t>(first) + count) * sizeof(std::uint32_t) <= ib->size) return true;
    if (count != 0 && !index_range_said_) {
        index_range_said_ = true;
        std::fprintf(stderr, "[gpu] an indexed draw past its index buffer, not sent: first %u, count %u, the buffer's %llu bytes\n", first, count,
                     static_cast<unsigned long long>(ib != nullptr ? ib->size : 0));
    }
    return false;
}

bool VkGsDevice::draw_indexed(const GsDrawKey& k, const GsBuffer* vb, const GsBuffer* ib, std::uint32_t first, std::uint32_t count, const std::uint32_t* pal) {
    if (!indices_inside(ib, first, count) || !bind_draw(k, vb, pal)) return false;
    const VkBuffer ibuf = vbuf(ib);
    if (ibuf != bound_ibuf_) {
        vkCmdBindIndexBuffer(cmd_, ibuf, 0, VK_INDEX_TYPE_UINT32);
        bound_ibuf_ = ibuf;
    }
    vkCmdDrawIndexed(cmd_, count, 1, first, 0, 0);
    if ((k.pipe & kGsPipeCast) != 0) {
        Caster c;
        c.vb = vbuf(vb), c.ib = ibuf, c.first = first, c.count = count;
        cast(k, c);
    }
    passes_.draw(count);
    return true;
}

bool VkGsDevice::draw_instanced(const GsDrawKey& k, const GsBuffer* refs, const GsBuffer* ib, const GsBuffer* inst, std::uint32_t first, std::uint32_t count,
                                std::int32_t vbase, std::uint32_t first_inst, std::uint32_t ninst, const std::uint32_t* pal) {
    if ((k.pipe & kGsPipeInst) == 0 || !indices_inside(ib, first, count) || !bind_draw(k, refs, pal)) return false;
    const VkBuffer ibuf = vbuf(ib), b1 = vbuf(inst);
    if (ibuf != bound_ibuf_) {
        vkCmdBindIndexBuffer(cmd_, ibuf, 0, VK_INDEX_TYPE_UINT32);
        bound_ibuf_ = ibuf;
    }
    if (b1 != bound_vbuf1_) {
        const VkDeviceSize zero = 0;
        vkCmdBindVertexBuffers(cmd_, 1, 1, &b1, &zero);
        bound_vbuf1_ = b1;
    }
    vkCmdDrawIndexed(cmd_, count, ninst, first, vbase, first_inst);
    if ((k.pipe & kGsPipeCast) != 0) {
        Caster c;
        c.vb = vbuf(refs), c.vb1 = b1, c.ib = ibuf, c.first = first, c.count = count, c.vbase = vbase, c.first_inst = first_inst, c.ninst = ninst;
        cast(k, c);
    }
    passes_.draw(count * ninst);
    return true;
}

bool VkGsDevice::bind_draw(const GsDrawKey& k, const GsBuffer* vb, const std::uint32_t* pal) {
    std::uint32_t key = k.pipe & ~kGsPipeCast;
#if RAC2_MATERIALS
    if ((key & kGsPipeSimple) && (k.push.mip >> 16) && prepare_material()) {
        key |= kMaterial;
        vkCmdBindDescriptorSets(cmd_, VK_PIPELINE_BIND_POINT_GRAPHICS, material_layout_, 3, 1, &material_now_, 0, nullptr);
    }
#endif
    const VkPipeline pipe = pipeline(rendering_stencil_ ? key | kPipeStencil : key);
    if (pipe == VK_NULL_HANDLE) return false;
    if (k.pad & 1u) {  // reads its target: after what was drawn before (by region: each pixel its own)
        auto mb = vk_struct<VkMemoryBarrier>(VK_STRUCTURE_TYPE_MEMORY_BARRIER);
        mb.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        mb.dstAccessMask = VK_ACCESS_INPUT_ATTACHMENT_READ_BIT;
        vkCmdPipelineBarrier(cmd_, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_DEPENDENCY_BY_REGION_BIT, 1, &mb, 0,
                             nullptr, 0, nullptr);
        passes_.barrier();
    }
    if (pipe != bound_pipe_) {
        vkCmdBindPipeline(cmd_, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
        bound_pipe_ = pipe;
    }
    const VkDescriptorSet set = img(k.tex)->set;
    if (set != bound_set_) {
        vkCmdBindDescriptorSets(cmd_, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 0, 1, &set, 0, nullptr);
        bound_set_ = set;
    }
    if ((k.pad & 2u) != 0 && target_->fbset != bound_fbset_) {
        vkCmdBindDescriptorSets(cmd_, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 1, 1, &target_->fbset, 0, nullptr);
        bound_fbset_ = target_->fbset;
    }
    if ((k.pad >> 2) != 0 && (k.pad >> 2) != bound_pal_ && pal != nullptr) {
        vkCmdPushConstants(cmd_, layout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, kGsPalOffset, kGsPalBytes, pal);
        bound_pal_ = k.pad >> 2;
    }
    if (!push_valid_ || std::memcmp(&bound_push_, &k.push, sizeof(GsPush)) != 0) {
        vkCmdPushConstants(cmd_, layout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(GsPush), &k.push);
        bound_push_ = k.push;
        push_valid_ = true;
    }
    const VkRect2D sc{{k.sc.x, k.sc.y}, {k.sc.w, k.sc.h}};
    if (std::memcmp(&bound_sc_, &sc, sizeof(VkRect2D)) != 0) {
        vkCmdSetScissor(cmd_, 0, 1, &sc);
        bound_sc_ = sc;
    }
    if (bound_cmp_ != static_cast<int>(k.cmp)) {
        if (bound_cmp_ < 0) vkCmdSetDepthTestEnable(cmd_, VK_TRUE);
        vkCmdSetDepthCompareOp(cmd_, static_cast<VkCompareOp>(k.cmp));  // (GsCompare: Vulkan's numbers)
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
    const VkBuffer buf = vbuf(vb);
    if (buf != bound_vbuf_) {
        const VkDeviceSize zero = 0;
        vkCmdBindVertexBuffers(cmd_, 0, 1, &buf, &zero);
        bound_vbuf_ = buf;
    }
    return true;
}

}  // namespace

// The GS core on rac2's device (VkGsDevice), or with RAC2_GS_DEVICE=facade on the engine's facade over rac::gpu::Device
// (rac-engine docs/gs-g6.md layer 2: the same core, its draws through the engine's Vulkan device and the facade's shaders;
// vk_gs_facade.cpp, apart for the facade's shader files, whose names are rac2's)
std::unique_ptr<GsDevice> create_facade_gs_device(const VkContext& c, std::string& error);
std::unique_ptr<GsRenderer> create_vulkan_gs(const VkContext& c, std::string& error) {
    if (const char* d = std::getenv("RAC2_GS_DEVICE"); d != nullptr && std::string_view(d) == "facade") {
        std::unique_ptr<GsDevice> dev = create_facade_gs_device(c, error);
        return dev ? make_gs_core(std::move(dev), error) : nullptr;
    }
    return make_gs_core(std::make_unique<VkGsDevice>(c), error);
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
