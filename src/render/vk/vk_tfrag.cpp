// See vk_tfrag.h.
#include "render/vk/vk_tfrag.h"

#include <runtime/gs/gs_emu.h>
#include <runtime/mrp/tfrag_mrp.h>
#include <runtime/mrp/tie_mrp.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace rac2::render {

namespace {

const std::uint32_t kTfragComp[] = {
#include "mrp_tfrag.comp.spv.inc"
};

constexpr std::uint32_t kRecQw = 2 + mrp::kTfragImageQw + mrp::kTfragConstQw;  // (mrp_tfrag.comp's record)
constexpr std::uint32_t kMaxRecords = 2048;                                     // a slot's records
constexpr VkDeviceSize kOutBytes = 32ull << 20;                                 // a slot's triangles' vertices
constexpr std::uint32_t kVertexBytes = 32;                                      // (vk_gs.cpp's GsVertex)

template <class T>
T vk_struct(VkStructureType type) {
    T t{};
    t.sType = type;
    return t;
}

}  // namespace

bool VkTfrag::make(Buf& b, VkDeviceSize size, VkBufferUsageFlags usage, bool host) {
    auto bci = vk_struct<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO);
    bci.size = size;
    bci.usage = usage;
    if (vkCreateBuffer(dev_, &bci, nullptr, &b.buf) != VK_SUCCESS) return false;
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(dev_, b.buf, &req);
    // (host: mapped -- cached when it is read back; else the device's own memory)
    const VkMemoryPropertyFlags hv = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    const VkMemoryPropertyFlags wants[2] = {host ? (verify_ ? hv | VK_MEMORY_PROPERTY_HOST_CACHED_BIT : hv) : VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, hv};
    std::uint32_t type = UINT32_MAX;
    for (const VkMemoryPropertyFlags want : wants) {
        for (std::uint32_t i = 0; i < memprops_.memoryTypeCount && type == UINT32_MAX; ++i)
            if ((req.memoryTypeBits >> i & 1u) != 0 && (memprops_.memoryTypes[i].propertyFlags & want) == want) type = i;
        if (type != UINT32_MAX) break;
    }
    auto mai = vk_struct<VkMemoryAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO);
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = type;
    if (type == UINT32_MAX || vkAllocateMemory(dev_, &mai, nullptr, &b.mem) != VK_SUCCESS) return false;
    vkBindBufferMemory(dev_, b.buf, b.mem, 0);
    if ((memprops_.memoryTypes[type].propertyFlags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) != 0) {
        void* p = nullptr;
        vkMapMemory(dev_, b.mem, 0, VK_WHOLE_SIZE, 0, &p);
        b.ptr = static_cast<std::uint8_t*>(p);
    }
    b.size = size;
    return true;
}

void VkTfrag::free(Buf& b) {
    if (b.buf) vkDestroyBuffer(dev_, b.buf, nullptr);
    if (b.mem) vkFreeMemory(dev_, b.mem, nullptr);
    b = Buf{};
}

bool VkTfrag::init(VkPhysicalDevice phys, VkDevice dev, int slots) {
    phys_ = phys;
    dev_ = dev;
    verify_ = std::getenv("RAC2_MRP_TFRAG_GPU_VERIFY") != nullptr && std::atoi(std::getenv("RAC2_MRP_TFRAG_GPU_VERIFY")) != 0;
    vkGetPhysicalDeviceMemoryProperties(phys, &memprops_);
    VkDescriptorSetLayoutBinding b[2] = {{0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
                                         {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}};
    auto dl = vk_struct<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
    dl.bindingCount = 2;
    dl.pBindings = b;
    if (vkCreateDescriptorSetLayout(dev_, &dl, nullptr, &dsl_) != VK_SUCCESS) return false;
    VkPushConstantRange push{VK_SHADER_STAGE_COMPUTE_BIT, 0, 4};
    auto lci = vk_struct<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
    lci.setLayoutCount = 1;
    lci.pSetLayouts = &dsl_;
    lci.pushConstantRangeCount = 1;
    lci.pPushConstantRanges = &push;
    if (vkCreatePipelineLayout(dev_, &lci, nullptr, &layout_) != VK_SUCCESS) return false;
    auto sm = vk_struct<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO);
    sm.codeSize = sizeof kTfragComp;
    sm.pCode = kTfragComp;
    if (vkCreateShaderModule(dev_, &sm, nullptr, &mod_) != VK_SUCCESS) return false;
    auto cp = vk_struct<VkComputePipelineCreateInfo>(VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO);
    cp.stage = vk_struct<VkPipelineShaderStageCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO);
    cp.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    cp.stage.module = mod_;
    cp.stage.pName = "main";
    cp.layout = layout_;
    if (vkCreateComputePipelines(dev_, VK_NULL_HANDLE, 1, &cp, nullptr, &pipe_) != VK_SUCCESS) return false;
    VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, static_cast<std::uint32_t>(2 * slots)};
    auto pci = vk_struct<VkDescriptorPoolCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO);
    pci.maxSets = static_cast<std::uint32_t>(slots);
    pci.poolSizeCount = 1;
    pci.pPoolSizes = &ps;
    if (vkCreateDescriptorPool(dev_, &pci, nullptr, &pool_) != VK_SUCCESS) return false;
    slots_.resize(static_cast<std::size_t>(slots));
    for (Slot& s : slots_) {
        if (!make(s.in, static_cast<VkDeviceSize>(kMaxRecords) * kRecQw * 16, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true) ||
            !make(s.out, kOutBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, verify_))
            return false;
        auto dai = vk_struct<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO);
        dai.descriptorPool = pool_;
        dai.descriptorSetCount = 1;
        dai.pSetLayouts = &dsl_;
        if (vkAllocateDescriptorSets(dev_, &dai, &s.set) != VK_SUCCESS) return false;
        VkDescriptorBufferInfo bi[2] = {{s.in.buf, 0, VK_WHOLE_SIZE}, {s.out.buf, 0, VK_WHOLE_SIZE}};
        VkWriteDescriptorSet w[2];
        for (int i = 0; i < 2; ++i) {
            w[i] = vk_struct<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
            w[i].dstSet = s.set;
            w[i].dstBinding = static_cast<std::uint32_t>(i);
            w[i].descriptorCount = 1;
            w[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            w[i].pBufferInfo = &bi[i];
        }
        vkUpdateDescriptorSets(dev_, 2, w, 0, nullptr);
    }
    return true;
}

void VkTfrag::destroy() {
    if (dev_ == VK_NULL_HANDLE) return;
    for (Slot& s : slots_) {
        free(s.in);
        free(s.out);
    }
    slots_.clear();
    if (pipe_) vkDestroyPipeline(dev_, pipe_, nullptr);
    if (mod_) vkDestroyShaderModule(dev_, mod_, nullptr);
    if (layout_) vkDestroyPipelineLayout(dev_, layout_, nullptr);
    if (pool_) vkDestroyDescriptorPool(dev_, pool_, nullptr);
    if (dsl_) vkDestroyDescriptorSetLayout(dev_, dsl_, nullptr);
    dev_ = VK_NULL_HANDLE;
}

void VkTfrag::begin(int slot) {
    Slot& s = slots_[static_cast<std::size_t>(slot)];
    if (verify_) check(s);
    s.expect.clear();
    s.n = s.verts = 0;
    s.serial = 0;
}

std::uint32_t VkTfrag::add(int slot, const mrp::TfragDraw& d, std::uint64_t xyoff, bool flat, bool& fresh) {
    Slot& s = slots_[static_cast<std::size_t>(slot)];
    fresh = false;
    if (s.serial == d.serial && s.serial != 0) return xyoff == s.xyoff && flat == s.flat ? s.first : UINT32_MAX;
    const std::uint32_t nv = 3 * d.l.ntris;
    if (s.n >= kMaxRecords || (static_cast<VkDeviceSize>(s.verts) + nv) * kVertexBytes > s.out.size) {
        ++st_full_;
        return UINT32_MAX;
    }
    auto* q = reinterpret_cast<std::uint32_t*>(s.in.ptr + static_cast<VkDeviceSize>(s.n) * kRecQw * 16);
    const std::uint32_t head[8] = {d.r.start, d.r.base, s.verts, d.l.ntris, static_cast<std::uint32_t>(xyoff & 0xffff),
                                   static_cast<std::uint32_t>((xyoff >> 32) & 0xffff), flat ? 1u : 0u,
                                   // (the world drawn natively: x y not FTOI4'd -- the checks compare the GS's)
                                   mrp::world_native_on() && !verify() ? 1u : 0u};
    std::memcpy(q, head, sizeof head);
    std::memcpy(q + 8, d.r.image, sizeof d.r.image);
    std::memcpy(q + 8 + sizeof d.r.image / 4, d.r.consts, sizeof d.r.consts);
    s.first = s.verts;
    s.serial = d.serial;
    s.xyoff = xyoff;
    s.flat = flat;
    s.verts += nv;
    ++s.n;
    ++st_records_;
    st_tris_ += d.l.ntris;
    fresh = true;
    return s.first;
}

void VkTfrag::fit(const mrp::TfragDraw& d, double sums[5]) {
    const std::uint32_t* img = d.r.image;
    auto f = [](std::uint32_t u) {
        float x;
        std::memcpy(&x, &u, 4);
        return static_cast<double>(x);
    };
    const std::uint32_t common = img[0] & 0xffff, recs = img[1 * 4 + 2] & 0xffff;
    const double c0x = f(d.r.consts[0]), c5z = f(d.r.consts[5 * 4 + 2]);
    for (std::uint32_t k = 0; k < std::min(common, 4u); ++k) {
        const std::uint32_t a = recs + 2 * k;
        if (a >= mrp::kTfragImageQw) break;
        double p[2];
        for (int l = 0; l < 2; ++l) {  // (the view's z and w lanes)
            const std::uint32_t c = static_cast<std::uint32_t>(2 + l);
            p[l] = f(img[8 * 4 + c]) + f(img[5 * 4 + c]) * static_cast<std::int32_t>(img[a * 4]) + f(img[6 * 4 + c]) * static_cast<std::int32_t>(img[a * 4 + 1]) +
                   f(img[7 * 4 + c]) * static_cast<std::int32_t>(img[a * 4 + 2]);
        }
        const double q = c0x / p[1];
        if (!(q > 0.0) || !std::isfinite(q)) continue;
        const double zx = (p[0] * q + c5z) * 16.0;
        if (!(zx >= 0.0 && zx < 2147483648.0)) continue;
        const double z = static_cast<double>((static_cast<std::uint32_t>(zx) >> 4) & 0xffffff);
        sums[0] += 1;
        sums[1] += q;
        sums[2] += z;
        sums[3] += q * q;
        sums[4] += q * z;
    }
}

void VkTfrag::expect(int slot, const mrp::TfragDraw& d, std::uint32_t group, std::uint32_t first, std::uint64_t xyoff, bool flat) {
    Slot& s = slots_[static_cast<std::size_t>(slot)];
    thread_local std::vector<gs::Vertex> tv;
    thread_local std::vector<std::uint8_t> adc;
    if (!mrp::tfrag_triangles(d, group, xyoff, flat, tv, &adc)) return;
    Expect e;
    e.first = first;
    e.v.resize(tv.size() * 8);
    for (std::size_t i = 0; i < tv.size(); ++i) {
        const gs::Vertex& v = adc[i / 3] != 0 ? tv[i / 3 * 3 + 2] : tv[i];  // (ADC: degenerate, its last vertex thrice)
        std::uint32_t* o = &e.v[i * 8];
        const float fog = static_cast<float>(v.fog);
        std::memcpy(&o[0], &v.x, 4);
        std::memcpy(&o[1], &v.y, 4);
        o[2] = v.z;
        o[3] = static_cast<std::uint32_t>(v.r) | static_cast<std::uint32_t>(v.g) << 8 | static_cast<std::uint32_t>(v.b) << 16 |
               static_cast<std::uint32_t>(v.a) << 24;
        std::memcpy(&o[4], &v.s, 4);
        std::memcpy(&o[5], &v.t, 4);
        std::memcpy(&o[6], &v.q, 4);
        std::memcpy(&o[7], &fog, 4);
    }
    double wlo = 0, whi = 0;
    if (mrp::tfrag_w_bounds(d.r, wlo, whi)) {
        float c0x;
        std::memcpy(&c0x, &d.r.consts[0], 4);
        const double alo = wlo > 0 ? wlo : -whi, ahi = wlo > 0 ? whi : -wlo;
        e.qlo = static_cast<float>(std::fabs(c0x) / ahi);
        e.qhi = static_cast<float>(std::fabs(c0x) / alo);
    }
    s.expect.push_back(std::move(e));
}

void VkTfrag::check(Slot& s) {
    if (s.expect.empty() || s.out.ptr == nullptr) return;
    const auto* g = reinterpret_cast<const std::uint32_t*>(s.out.ptr);
    for (const Expect& e : s.expect) {
        const std::size_t nv = e.v.size() / 8;
        for (std::size_t i = 0; i < nv; ++i) {
            const std::uint32_t* a = g + (static_cast<std::size_t>(e.first) + i) * 8;
            const std::uint32_t* b = &e.v[i * 8];
            ++st_checked_;
            if (std::memcmp(a, b, 32) != 0) {
                if (st_bad_total_ + st_bad_ < 20)
                    std::fprintf(stderr, "[mrp-tfrag-gpu] vertex differs: gpu %08x %08x %06x %08x st %08x %08x %08x fog %08x; cpu %08x %08x %06x %08x st %08x %08x %08x fog %08x\n",
                                 a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7], b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7]);
                ++st_bad_;
            }
            if (e.qlo > 0) {  // (|Q| inside the bounds the mip levels came from)
                float q;
                std::memcpy(&q, &b[6], 4);
                if (!(std::fabs(q) >= e.qlo * (1 - 1e-3f) && std::fabs(q) <= e.qhi * (1 + 1e-3f))) ++st_qout_;
            }
        }
    }
    st_checked_total_ += st_checked_;
    st_bad_total_ += st_bad_;
    static std::uint64_t next = 1;
    if (st_checked_total_ >= next) {
        std::fprintf(stderr, "[mrp-tfrag-gpu] %llu vertices checked, %llu different; %llu with Q outside the record's bounds\n",
                     static_cast<unsigned long long>(st_checked_total_), static_cast<unsigned long long>(st_bad_total_),
                     static_cast<unsigned long long>(st_qout_));
        next = st_checked_total_ * 2;
    }
    st_checked_ = st_bad_ = 0;
}

bool VkTfrag::record(int slot, VkCommandBuffer cmd) {
    Slot& s = slots_[static_cast<std::size_t>(slot)];
    if (s.n == 0) return false;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipe_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, layout_, 0, 1, &s.set, 0, nullptr);
    const std::uint32_t first = 0;
    vkCmdPushConstants(cmd, layout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, 4, &first);
    vkCmdDispatch(cmd, s.n, 1, 1);
    // (its vertices read by the drawing that follows; read back by the host once the slot's fence passed)
    auto mb = vk_struct<VkMemoryBarrier>(VK_STRUCTURE_TYPE_MEMORY_BARRIER);
    mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_HOST_READ_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_VERTEX_INPUT_BIT | VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, nullptr, 0,
                         nullptr);
    return true;
}

void VkTfrag::report(std::uint64_t vsync) {
    std::fprintf(stderr, "[mrp-tfrag-gpu] vsync %llu: %llu records, %llu triangles on the GPU; %llu groups on the CPU (%llu %llu %llu %llu), %llu records without room\n",
                 static_cast<unsigned long long>(vsync), static_cast<unsigned long long>(st_records_), static_cast<unsigned long long>(st_tris_),
                 static_cast<unsigned long long>(st_cpu_), static_cast<unsigned long long>(st_cpu_why_[0]), static_cast<unsigned long long>(st_cpu_why_[1]),
                 static_cast<unsigned long long>(st_cpu_why_[2]), static_cast<unsigned long long>(st_cpu_why_[3]), static_cast<unsigned long long>(st_full_));
    if (verify_)
        std::fprintf(stderr, "[mrp-tfrag-gpu] vsync %llu: %llu vertices checked so far, %llu different; %llu with Q outside the record's bounds\n",
                     static_cast<unsigned long long>(vsync), static_cast<unsigned long long>(st_checked_total_), static_cast<unsigned long long>(st_bad_total_),
                     static_cast<unsigned long long>(st_qout_));
    st_records_ = st_tris_ = st_cpu_ = st_full_ = 0;
    for (std::uint64_t& w : st_cpu_why_) w = 0;
}

}  // namespace rac2::render
