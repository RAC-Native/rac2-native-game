// The MRP's sun shadows and sun rays on Vulkan (docs/mrp-sun.md): the engine's passes (rac/look: shadow_glsl.h, cascades.h, glsl.h, rays.h)
// over a 3D target from its depth, for VkGsDevice, which draws the casters into the maps with its own pipelines. Nothing is made
// before the first use.
#pragma once

#include "render/gs/gs_core.h"

#include <rac/look/cascades.h>
#include <vulkan/vulkan.h>

#include <array>
#include <cstdint>
#include <vector>

namespace rac2::render {

namespace look = rac::look;

class VkLook {
public:
    // The casters' pipelines' formats and the fourth set of their layout: one matrix, a dynamic offset a cascade
    static constexpr VkFormat kMapFormat = VK_FORMAT_D32_SFLOAT;
    bool init(VkPhysicalDevice phys, VkDevice dev, VkPipelineCache cache, VkFormat target);  // (again: whether it is ready)
    void destroy();  // (the GPU done with everything)
    void begin(int slot);  // the slot's fence passed
    VkDescriptorSetLayout cast_layout() const { return cast_layout_; }

    // The maps: `prepare`, then for each cascade that is `due` begin_map (a depth-only rendering, its viewport, scissor and depth state set)
    // and end_map; cast_set and cast_offset(k) for the pipelines' set 3. False: not drawn. The nearest map is drawn every frame, the
    // others by `turn_of`: one left out is read as it was drawn, by its own box, unless what is seen has left that
    // (the middle one every second frame, the farthest, the dearest, every fourth; never both in one frame)
    static constexpr bool turn_of(int k, std::uint32_t frame) { return k == 0 || (k == 1 ? frame % 2 == 1 : frame % 4 == 0); }
    bool due(int k) const { return due_[static_cast<std::size_t>(k)]; }
    const look::Cascade& held(int k) const { return held_[static_cast<std::size_t>(k)]; }
    bool prepare(VkCommandBuffer cmd, int slot, const GsShadows& s, std::uint32_t target_w, std::uint32_t target_h);
    void begin_map(VkCommandBuffer cmd, int k);
    void end_map(VkCommandBuffer cmd) { vkCmdEndRendering(cmd); }
    VkDescriptorSet cast_set() const { return cast_set_; }
    std::uint32_t cast_offset(int k) const { return offset_ + static_cast<std::uint32_t>(k) * kBlock; }
    // The target multiplied by the shadows (`depth` SHADER_READ_ONLY, `color` COLOR_ATTACHMENT)
    void shade(VkCommandBuffer cmd, VkImageView depth, VkImageView color, const GsShadows& s);

    // The rays: rays_make reads the target (`depth`, `color` SHADER_READ_ONLY), rays_add draws onto it (`color` COLOR_ATTACHMENT)
    bool rays_make(VkCommandBuffer cmd, int slot, const GsRays& r, VkImageView depth, VkImageView color, std::uint32_t target_w, std::uint32_t target_h);
    void rays_add(VkCommandBuffer cmd, const GsRays& r, VkImageView depth, VkImageView color);

private:
    struct Img {
        VkImage image = VK_NULL_HANDLE;
        VkDeviceMemory mem = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE;
        std::array<VkImageView, look::kCascades> layer{};
        std::uint32_t w = 0, h = 0, layers = 0;
        VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
    };
    struct Dead {
        Img img;
        int starts;  // slot starts left before it is freed
    };
    struct RaysPush {
        float sun[4], tint[4], blur[4], b[4], more[4], add[4];
    };
    static_assert(sizeof(RaysPush) == 96);
    enum Pipe { kShade, kMask, kBlur, kSplit, kAdd, kPipes };
    static constexpr std::uint32_t kBlock = 512;                      // (a cascade's matrix, the passes' numbers: at any device's offset alignment)
    static constexpr std::uint32_t kUse = kBlock * (look::kCascades + 1), kUses = 8;  // a use's blocks; uses a slot
    static constexpr int kSets = 64;                                  // a slot's sets

    std::uint32_t memory_type(std::uint32_t bits, VkMemoryPropertyFlags want) const;
    bool image(Img& im, VkFormat fmt, VkImageUsageFlags usage, std::uint32_t w, std::uint32_t h, std::uint32_t layers);
    void free_image(Img& im);
    void to(VkCommandBuffer cmd, Img& im, VkImageAspectFlags aspect, VkImageLayout layout);
    bool make_pipe(Pipe p, const std::uint32_t* code, std::size_t size, VkFormat fmt);
    void pass(VkCommandBuffer cmd, Pipe p, VkImageView to, std::uint32_t w, std::uint32_t h, VkImageView depth, VkImageView image, const RaysPush* push);

    VkDevice dev_ = VK_NULL_HANDLE;
    VkPipelineCache cache_ = VK_NULL_HANDLE;
    VkPhysicalDeviceMemoryProperties mem_{};
    bool tried_ = false, ready_ = false;
    int slot_ = 0;
    VkDescriptorSetLayout set_layout_ = VK_NULL_HANDLE, cast_layout_ = VK_NULL_HANDLE;
    VkPipelineLayout layout_ = VK_NULL_HANDLE;
    VkDescriptorPool pool_ = VK_NULL_HANDLE;
    VkSampler near_ = VK_NULL_HANDLE, linear_ = VK_NULL_HANDLE, compare_ = VK_NULL_HANDLE;
    VkShaderModule vert_ = VK_NULL_HANDLE;
    std::array<VkPipeline, kPipes> pipes_{};
    VkBuffer ubo_ = VK_NULL_HANDLE;
    VkDeviceMemory ubo_mem_ = VK_NULL_HANDLE;
    std::uint8_t* ubo_ptr_ = nullptr;
    VkDescriptorSet cast_set_ = VK_NULL_HANDLE;
    std::array<std::array<VkDescriptorSet, kSets>, kGsSlots> sets_{};
    std::array<int, kGsSlots> next_set_{};
    std::array<std::uint32_t, kGsSlots> next_use_{};
    std::uint32_t offset_ = 0;  // (the use's first block in ubo_)
    Img maps_, none_, mask_, blur_;  // (none_: a map of one texel, bound where a pass reads none)
    std::vector<Dead> dead_;
    std::array<look::Cascade, look::kCascades> held_{};  // (each map's box, as it was last drawn)
    std::array<bool, look::kCascades> due_{};
    std::uint32_t turn_ = 0;   // the frames with shadows, for turn_of
    std::uint32_t starts_ = 0, held_at_ = 0;  // slots begun, by the last maps
    bool held_ok_ = false;     // the maps hold what held_ says
};

}  // namespace rac2::render
