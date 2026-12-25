// See vk_look.h.
#include "render/vk/vk_look.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace rac2::render {
namespace {

const std::uint32_t kVert[] = {
#include "mrp_ao.vert.spv.inc"
};
const std::uint32_t kShadeFrag[] = {
#include "mrp_sun_shade.frag.spv.inc"
};
const std::uint32_t kMaskFrag[] = {
#include "mrp_rays_mask.frag.spv.inc"
};
const std::uint32_t kBlurFrag[] = {
#include "mrp_rays_blur.frag.spv.inc"
};
const std::uint32_t kSplitFrag[] = {
#include "mrp_rays_split.frag.spv.inc"
};
const std::uint32_t kAddFrag[] = {
#include "mrp_rays_add.frag.spv.inc"
};

constexpr VkFormat kRaysFormat = VK_FORMAT_R16G16B16A16_SFLOAT;

// (mrp_sun_view.glsl's SunView)
struct SunView {
    look::Mat4 casc[look::kCascades];
    float region[4], proj[4], eye[4], right[4], down[4], ahead[4], to[4], key[4], part[4], texel[4], fog[4];
};

template <class T>
T vk_struct(VkStructureType type) {
    T t{};
    t.sType = type;
    return t;
}

// The MRP's clip space of a target (w x h) to a cascade's: a vertex's (x, y, z, w) is its point times z (mrp_cast.glsl)
look::Mat4 cast_matrix(const GsLookView& v, const look::Cascade& c, float w, float h) {
    const float ax = 0.5f * w / v.fx, bx = (0.5f * w - v.cx) / v.fx, ay = 0.5f * h / v.fy, by = (0.5f * h - v.cy) / v.fy;
    float at[4][4];  // (columns: what x, y, z and w give of the point times z, and of z)
    for (int i = 0; i < 3; ++i) {
        at[0][i] = v.depth * ax * v.right[i];
        at[1][i] = v.depth * ay * v.down[i];
        at[2][i] = v.eye[i];
        at[3][i] = v.depth * (bx * v.right[i] + by * v.down[i] + v.ahead[i]);
    }
    at[0][3] = at[1][3] = at[3][3] = 0.0f, at[2][3] = 1.0f;
    look::Mat4 r;
    for (int k = 0; k < 4; ++k)
        for (int j = 0; j < 4; ++j) {
            float sum = 0.0f;
            for (int i = 0; i < 4; ++i) sum += (j == 2 ? c.to_map : c.clip).m[4 * i + j] * at[k][i];  // (the depth 0 .. 1)
            r.m[4 * k + j] = sum;
        }
    return r;
}

// Whether a map drawn a frame ago for `was` still serves `now`: the same size, the sun hardly moved, the middles nearer than what the
// slice's sphere can lose at the box's side. (The next cascade covers what a corner lacks)
bool still_holds(const look::Cascade& was, const look::Cascade& now) {
    if (was.side != now.side || was.texels != now.texels) return false;
    float off = 0.0f;
    for (int r = 0; r < 3; ++r) {  // (both boxes' middles in the new one's clip space: x and y -1 .. 1 over the side)
        for (int c = 0; c < 3; ++c)
            if (std::fabs(was.clip.m[4 * c + r] - now.clip.m[4 * c + r]) * now.side > 0.02f) return false;
        const float d = (r == 0 ? was.middle.x - now.middle.x : r == 1 ? was.middle.y - now.middle.y : was.middle.z - now.middle.z) / now.side;
        off += d * d;
    }
    return off <= 0.05f * 0.05f;
}

}  // namespace

std::uint32_t VkLook::memory_type(std::uint32_t type_bits, VkMemoryPropertyFlags want) const {
    for (std::uint32_t i = 0; i < mem_.memoryTypeCount; ++i)
        if ((type_bits >> i & 1u) != 0 && (mem_.memoryTypes[i].propertyFlags & want) == want) return i;
    return UINT32_MAX;
}

bool VkLook::init(VkPhysicalDevice phys, VkDevice dev, VkPipelineCache cache, VkFormat target) {
    if (tried_) return ready_;
    tried_ = true;
    dev_ = dev, cache_ = cache;
    vkGetPhysicalDeviceMemoryProperties(phys, &mem_);
    VkDescriptorSetLayoutBinding b[4] = {{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
                                         {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
                                         {2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
                                         {3, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}};
    auto dl = vk_struct<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
    dl.bindingCount = 4;
    dl.pBindings = b;
    if (vkCreateDescriptorSetLayout(dev_, &dl, nullptr, &set_layout_) != VK_SUCCESS) return false;
    const VkDescriptorSetLayoutBinding cb{0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr};
    dl.bindingCount = 1;
    dl.pBindings = &cb;
    if (vkCreateDescriptorSetLayout(dev_, &dl, nullptr, &cast_layout_) != VK_SUCCESS) return false;
    const VkPushConstantRange push{VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(RaysPush)};
    auto lci = vk_struct<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
    lci.setLayoutCount = 1;
    lci.pSetLayouts = &set_layout_;
    lci.pushConstantRangeCount = 1;
    lci.pPushConstantRanges = &push;
    if (vkCreatePipelineLayout(dev_, &lci, nullptr, &layout_) != VK_SUCCESS) return false;
    constexpr std::uint32_t kAll = kSets * kGsSlots;
    const VkDescriptorPoolSize sizes[3] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 3 * kAll}, {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, kAll},
                                           {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1}};
    auto pci = vk_struct<VkDescriptorPoolCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO);
    pci.maxSets = kAll + 1;
    pci.poolSizeCount = 3;
    pci.pPoolSizes = sizes;
    if (vkCreateDescriptorPool(dev_, &pci, nullptr, &pool_) != VK_SUCCESS) return false;
    auto ai = vk_struct<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO);
    ai.descriptorPool = pool_;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &cast_layout_;
    if (vkAllocateDescriptorSets(dev_, &ai, &cast_set_) != VK_SUCCESS) return false;
    std::array<VkDescriptorSetLayout, kSets> all;
    all.fill(set_layout_);
    ai.descriptorSetCount = kSets;
    ai.pSetLayouts = all.data();
    for (auto& s : sets_)
        if (vkAllocateDescriptorSets(dev_, &ai, s.data()) != VK_SUCCESS) return false;

    auto sci = vk_struct<VkSamplerCreateInfo>(VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO);
    sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    if (vkCreateSampler(dev_, &sci, nullptr, &near_) != VK_SUCCESS) return false;
    sci.magFilter = sci.minFilter = VK_FILTER_LINEAR;
    if (vkCreateSampler(dev_, &sci, nullptr, &linear_) != VK_SUCCESS) return false;
    VkFormatProperties fp{};
    vkGetPhysicalDeviceFormatProperties(phys, kMapFormat, &fp);
    if ((fp.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT) == 0) sci.magFilter = sci.minFilter = VK_FILTER_NEAREST;
    sci.compareEnable = VK_TRUE;
    sci.compareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
    if (vkCreateSampler(dev_, &sci, nullptr, &compare_) != VK_SUCCESS) return false;

    auto bci = vk_struct<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO);
    bci.size = VkDeviceSize{kUse} * kUses * kGsSlots;
    bci.usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
    if (vkCreateBuffer(dev_, &bci, nullptr, &ubo_) != VK_SUCCESS) return false;
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(dev_, ubo_, &req);
    auto mai = vk_struct<VkMemoryAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO);
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (mai.memoryTypeIndex == UINT32_MAX || vkAllocateMemory(dev_, &mai, nullptr, &ubo_mem_) != VK_SUCCESS) return false;
    vkBindBufferMemory(dev_, ubo_, ubo_mem_, 0);
    void* p = nullptr;
    if (vkMapMemory(dev_, ubo_mem_, 0, VK_WHOLE_SIZE, 0, &p) != VK_SUCCESS) return false;
    ubo_ptr_ = static_cast<std::uint8_t*>(p);
    const VkDescriptorBufferInfo bi{ubo_, 0, sizeof(look::Mat4)};
    auto w = vk_struct<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
    w.dstSet = cast_set_;
    w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
    w.pBufferInfo = &bi;
    vkUpdateDescriptorSets(dev_, 1, &w, 0, nullptr);

    auto sm = vk_struct<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO);
    sm.codeSize = sizeof kVert;
    sm.pCode = kVert;
    if (vkCreateShaderModule(dev_, &sm, nullptr, &vert_) != VK_SUCCESS) return false;
    ready_ = make_pipe(kShade, kShadeFrag, sizeof kShadeFrag, target) && make_pipe(kMask, kMaskFrag, sizeof kMaskFrag, kRaysFormat) &&
             make_pipe(kBlur, kBlurFrag, sizeof kBlurFrag, kRaysFormat) && make_pipe(kSplit, kSplitFrag, sizeof kSplitFrag, kRaysFormat) &&
             make_pipe(kAdd, kAddFrag, sizeof kAddFrag, target) &&
             image(none_, kMapFormat, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, 1, 1, look::kCascades);
    return ready_;
}

bool VkLook::make_pipe(Pipe p, const std::uint32_t* code, std::size_t size, VkFormat fmt) {
    auto sm = vk_struct<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO);
    sm.codeSize = size;
    sm.pCode = code;
    VkShaderModule frag = VK_NULL_HANDLE;
    if (vkCreateShaderModule(dev_, &sm, nullptr, &frag) != VK_SUCCESS) return false;
    VkPipelineShaderStageCreateInfo st[2]{};
    st[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vert_, "main", nullptr};
    st[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, frag, "main", nullptr};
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
    // (onto the target: multiplied by the shadows, the rays blended as a screen; its alpha, the game's, left as it is)
    VkPipelineColorBlendAttachmentState ba{};
    constexpr VkColorComponentFlags kRgb = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT;
    const bool onto = p == kShade || p == kAdd;
    ba.colorWriteMask = onto ? kRgb : kRgb | VK_COLOR_COMPONENT_A_BIT;
    ba.blendEnable = onto ? VK_TRUE : VK_FALSE;
    ba.colorBlendOp = ba.alphaBlendOp = VK_BLEND_OP_ADD;
    ba.srcColorBlendFactor = p == kShade ? VK_BLEND_FACTOR_ZERO : VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
    ba.dstColorBlendFactor = p == kShade ? VK_BLEND_FACTOR_SRC_COLOR : VK_BLEND_FACTOR_ONE;
    ba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
    ba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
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
    ci.layout = layout_;
    const bool ok = vkCreateGraphicsPipelines(dev_, cache_, 1, &ci, nullptr, &pipes_[p]) == VK_SUCCESS;
    vkDestroyShaderModule(dev_, frag, nullptr);
    return ok;
}

void VkLook::destroy() {
    if (dev_ == VK_NULL_HANDLE) return;
    for (Img* im : {&maps_, &none_, &mask_, &blur_}) free_image(*im);
    for (Dead& d : dead_) free_image(d.img);
    dead_.clear();
    for (VkPipeline p : pipes_)
        if (p) vkDestroyPipeline(dev_, p, nullptr);
    if (vert_) vkDestroyShaderModule(dev_, vert_, nullptr);
    if (ubo_) vkDestroyBuffer(dev_, ubo_, nullptr);
    if (ubo_mem_) vkFreeMemory(dev_, ubo_mem_, nullptr);
    for (VkSampler s : {near_, linear_, compare_})
        if (s) vkDestroySampler(dev_, s, nullptr);
    if (pool_) vkDestroyDescriptorPool(dev_, pool_, nullptr);
    if (layout_) vkDestroyPipelineLayout(dev_, layout_, nullptr);
    for (VkDescriptorSetLayout l : {set_layout_, cast_layout_})
        if (l) vkDestroyDescriptorSetLayout(dev_, l, nullptr);
    dev_ = VK_NULL_HANDLE;
    ready_ = false;
}

void VkLook::begin(int slot) {
    next_set_[static_cast<std::size_t>(slot)] = 0;
    next_use_[static_cast<std::size_t>(slot)] = 0;
    ++starts_;
    for (std::size_t i = 0; i < dead_.size();) {
        if (--dead_[i].starts > 0) {
            ++i;
            continue;
        }
        free_image(dead_[i].img);
        dead_.erase(dead_.begin() + static_cast<std::ptrdiff_t>(i));
    }
}

bool VkLook::image(Img& im, VkFormat fmt, VkImageUsageFlags usage, std::uint32_t w, std::uint32_t h, std::uint32_t layers) {
    if (im.view != VK_NULL_HANDLE && im.w == w && im.h == h && im.layers == layers) return true;
    if (im.image != VK_NULL_HANDLE) dead_.push_back({im, kGsSlots + 1});
    im = Img{};
    auto ici = vk_struct<VkImageCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO);
    ici.imageType = VK_IMAGE_TYPE_2D;
    ici.format = fmt;
    ici.extent = {w, h, 1};
    ici.mipLevels = 1;
    ici.arrayLayers = layers;
    ici.samples = VK_SAMPLE_COUNT_1_BIT;
    ici.tiling = VK_IMAGE_TILING_OPTIMAL;
    ici.usage = usage;
    if (vkCreateImage(dev_, &ici, nullptr, &im.image) != VK_SUCCESS) return im.image = VK_NULL_HANDLE, false;
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(dev_, im.image, &req);
    auto mai = vk_struct<VkMemoryAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO);
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (mai.memoryTypeIndex == UINT32_MAX || vkAllocateMemory(dev_, &mai, nullptr, &im.mem) != VK_SUCCESS) return free_image(im), false;
    vkBindImageMemory(dev_, im.image, im.mem, 0);
    const bool map = fmt == kMapFormat;
    auto vci = vk_struct<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
    vci.image = im.image;
    vci.viewType = map ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D;
    vci.format = fmt;
    vci.subresourceRange = {map ? VkImageAspectFlags{VK_IMAGE_ASPECT_DEPTH_BIT} : VkImageAspectFlags{VK_IMAGE_ASPECT_COLOR_BIT}, 0, 1, 0, layers};
    if (vkCreateImageView(dev_, &vci, nullptr, &im.view) != VK_SUCCESS) return im.view = VK_NULL_HANDLE, free_image(im), false;
    vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vci.subresourceRange.layerCount = 1;
    for (std::uint32_t l = 0; map && l < layers; ++l) {
        vci.subresourceRange.baseArrayLayer = l;
        if (vkCreateImageView(dev_, &vci, nullptr, &im.layer[l]) != VK_SUCCESS) return im.layer[l] = VK_NULL_HANDLE, free_image(im), false;
    }
    im.w = w, im.h = h, im.layers = layers;
    return true;
}

void VkLook::free_image(Img& im) {
    for (VkImageView v : im.layer)
        if (v) vkDestroyImageView(dev_, v, nullptr);
    if (im.view) vkDestroyImageView(dev_, im.view, nullptr);
    if (im.image) vkDestroyImage(dev_, im.image, nullptr);
    if (im.mem) vkFreeMemory(dev_, im.mem, nullptr);
    im = Img{};
}

void VkLook::to(VkCommandBuffer cmd, Img& im, VkImageAspectFlags aspect, VkImageLayout layout) {
    if (im.layout == layout) return;
    auto b = vk_struct<VkImageMemoryBarrier>(VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER);
    b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    b.oldLayout = im.layout;
    b.newLayout = layout;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = im.image;
    b.subresourceRange = {aspect, 0, 1, 0, im.layers};
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
    im.layout = layout;
}

// A triangle over `to` (w x h, a colour attachment): the depth and `image` sampled
void VkLook::pass(VkCommandBuffer cmd, Pipe p, VkImageView target, std::uint32_t w, std::uint32_t h, VkImageView depth, VkImageView image, const RaysPush* push) {
    int& next = next_set_[static_cast<std::size_t>(slot_)];
    if (next >= kSets) return;  // (more passes in a slot than its sets: not drawn)
    const VkDescriptorSet set = sets_[static_cast<std::size_t>(slot_)][static_cast<std::size_t>(next++)];
    Img& map = p == kShade ? maps_ : none_;
    to(cmd, map, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    const VkDescriptorImageInfo di[3] = {{near_, depth, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                                         {linear_, image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                                         {compare_, map.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}};
    const VkDescriptorBufferInfo bi{ubo_, p == kShade ? cast_offset(look::kCascades) : 0u, sizeof(SunView)};
    VkWriteDescriptorSet wr[4];
    for (std::uint32_t i = 0; i < 4; ++i) {
        wr[i] = vk_struct<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
        wr[i].dstSet = set;
        wr[i].dstBinding = i;
        wr[i].descriptorCount = 1;
        wr[i].descriptorType = i < 3 ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        if (i < 3) wr[i].pImageInfo = &di[i];
        else wr[i].pBufferInfo = &bi;
    }
    vkUpdateDescriptorSets(dev_, 4, wr, 0, nullptr);
    auto ca = vk_struct<VkRenderingAttachmentInfo>(VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO);
    ca.imageView = target;
    ca.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    ca.loadOp = p == kShade || p == kAdd ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    auto ri = vk_struct<VkRenderingInfo>(VK_STRUCTURE_TYPE_RENDERING_INFO);
    ri.renderArea = {{0, 0}, {w, h}};
    ri.layerCount = 1;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachments = &ca;
    vkCmdBeginRendering(cmd, &ri);
    const VkViewport vp{0, 0, static_cast<float>(w), static_cast<float>(h), 0, 1};
    const VkRect2D sc{{0, 0}, {w, h}};
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &sc);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipes_[p]);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 0, 1, &set, 0, nullptr);
    const RaysPush none{};
    vkCmdPushConstants(cmd, layout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(RaysPush), push != nullptr ? push : &none);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    vkCmdEndRendering(cmd);
}

// ---- the shadows ----

bool VkLook::prepare(VkCommandBuffer cmd, int slot, const GsShadows& s, std::uint32_t target_w, std::uint32_t target_h) {
    slot_ = slot;
    std::uint32_t& use = next_use_[static_cast<std::size_t>(slot)];
    const auto n = static_cast<std::uint32_t>(s.texels);
    if (!ready_ || use >= kUses || !image(maps_, kMapFormat, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, n, n, look::kCascades)) return false;
    offset_ = (static_cast<std::uint32_t>(slot) * kUses + use++) * kUse;
    const GsLookView& v = s.view;
    static const bool every = std::getenv("RAC2_SUN_EVERY_MAP") != nullptr;  // (testing: no map left out)
    const bool kept = held_ok_ && !every && starts_ - held_at_ <= 2 * kGsSlots;  // (not after a while without shadows)
    turn_ = turn_ == 1 ? 2 : 1;
    for (int k = 0; k < look::kCascades; ++k) {
        due_[static_cast<std::size_t>(k)] = k == 0 || k == turn_ || !kept || !still_holds(held_[static_cast<std::size_t>(k)], s.at[k]);
        if (due(k)) held_[static_cast<std::size_t>(k)] = s.at[k];
    }
    held_ok_ = true, held_at_ = starts_;
    SunView u{};
    for (int k = 0; k < look::kCascades; ++k) {
        const look::Cascade& c = held_[static_cast<std::size_t>(k)];
        const look::Mat4 m = cast_matrix(v, c, static_cast<float>(target_w), static_cast<float>(target_h));
        std::memcpy(ubo_ptr_ + cast_offset(k), &m, sizeof m);
        u.casc[k] = c.to_map;
        u.part[k] = c.part, u.texel[k] = c.texel;
    }
    const auto four = [](float* to, const float* xyz, float w) { std::copy(xyz, xyz + 3, to), to[3] = w; };
    u.region[0] = static_cast<float>(v.w), u.region[1] = static_cast<float>(v.h);
    u.region[2] = 1.0f / static_cast<float>(target_w), u.region[3] = 1.0f / static_cast<float>(target_h);
    u.proj[0] = v.cx, u.proj[1] = v.cy, u.proj[2] = v.fx, u.proj[3] = v.fy;
    four(u.eye, v.eye, v.depth), four(u.right, v.right, v.sky), four(u.down, v.down, 0.0f), four(u.ahead, v.ahead, 0.0f);
    u.to[0] = s.to.x, u.to[1] = s.to.y, u.to[2] = s.to.z, u.to[3] = s.weight;
    four(u.key, s.key, s.away);
    u.part[3] = s.strength, u.texel[3] = s.fog_near;
    u.fog[0] = s.fog_far, u.fog[1] = s.clear_near, u.fog[2] = s.clear_far;
    static_assert(sizeof(SunView) <= kBlock);
    std::memcpy(ubo_ptr_ + cast_offset(look::kCascades), &u, sizeof u);
    to(cmd, maps_, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);
    return true;
}

void VkLook::begin_map(VkCommandBuffer cmd, int k) {
    auto da = vk_struct<VkRenderingAttachmentInfo>(VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO);
    da.imageView = maps_.layer[static_cast<std::size_t>(k)];
    da.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    da.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    da.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    da.clearValue.depthStencil = {1.0f, 0};
    auto ri = vk_struct<VkRenderingInfo>(VK_STRUCTURE_TYPE_RENDERING_INFO);
    ri.renderArea = {{0, 0}, {maps_.w, maps_.h}};
    ri.layerCount = 1;
    ri.pDepthAttachment = &da;
    vkCmdBeginRendering(cmd, &ri);
    const VkViewport vp{0, 0, static_cast<float>(maps_.w), static_cast<float>(maps_.h), 0, 1};
    const VkRect2D sc{{0, 0}, {maps_.w, maps_.h}};
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &sc);
    vkCmdSetDepthTestEnable(cmd, VK_TRUE);
    vkCmdSetDepthWriteEnable(cmd, VK_TRUE);
    vkCmdSetDepthCompareOp(cmd, VK_COMPARE_OP_LESS_OR_EQUAL);
}

void VkLook::shade(VkCommandBuffer cmd, VkImageView depth, VkImageView color, const GsShadows& s) {
    pass(cmd, kShade, color, s.view.w, s.view.h, depth, maps_.view, nullptr);
}

// ---- the rays ----

namespace {
void rays_numbers(const GsRays& r, float target_w, float target_h, float (&sun)[4], float (&tint)[4], float (&blur)[4], float (&b)[4], float (&more)[4],
                  float (&add)[4]) {
    const look::RaysPass& p = r.pass;
    constexpr look::RaysShape shape;
    sun[0] = p.sun[0], sun[1] = p.sun[1], sun[2] = p.aspect, sun[3] = 1.0f;
    std::copy(p.tint, p.tint + 3, tint), tint[3] = r.view.sky;
    std::copy(p.blur, p.blur + 4, blur);
    b[0] = p.aspect, b[1] = shape.open_near, b[2] = shape.open_far, b[3] = shape.fall;
    more[0] = static_cast<float>(r.view.w) / target_w, more[1] = static_cast<float>(r.view.h) / target_h, more[2] = static_cast<float>(p.taps), more[3] = 0;
    add[0] = p.add, add[1] = p.cap, add[2] = add[3] = 0;
}
}  // namespace

bool VkLook::rays_make(VkCommandBuffer cmd, int slot, const GsRays& r, VkImageView depth, VkImageView color, std::uint32_t target_w, std::uint32_t target_h) {
    slot_ = slot;
    const auto w = static_cast<std::uint32_t>(r.pass.w), h = static_cast<std::uint32_t>(r.pass.h);
    constexpr VkImageUsageFlags kUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    if (!ready_ || next_set_[static_cast<std::size_t>(slot)] + 4 > kSets || !image(mask_, kRaysFormat, kUsage, w, h, 1) || !image(blur_, kRaysFormat, kUsage, w, h, 1)) return false;
    RaysPush pu;
    rays_numbers(r, static_cast<float>(target_w), static_cast<float>(target_h), pu.sun, pu.tint, pu.blur, pu.b, pu.more, pu.add);
    constexpr VkImageAspectFlags kColor = VK_IMAGE_ASPECT_COLOR_BIT;
    to(cmd, mask_, kColor, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    pass(cmd, kMask, mask_.view, w, h, depth, color, &pu);
    to(cmd, mask_, kColor, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    to(cmd, blur_, kColor, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    pass(cmd, kBlur, blur_.view, w, h, depth, mask_.view, &pu);
    to(cmd, blur_, kColor, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    to(cmd, mask_, kColor, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    pass(cmd, kSplit, mask_.view, w, h, depth, blur_.view, &pu);
    to(cmd, mask_, kColor, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    return true;
}

void VkLook::rays_add(VkCommandBuffer cmd, const GsRays& r, VkImageView depth, VkImageView color) {
    RaysPush pu;
    rays_numbers(r, 1.0f, 1.0f, pu.sun, pu.tint, pu.blur, pu.b, pu.more, pu.add);
    pass(cmd, kAdd, color, r.view.w, r.view.h, depth, mask_.view, &pu);
}

}  // namespace rac2::render
