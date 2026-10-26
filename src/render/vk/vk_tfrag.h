// The MRP's tfrags on the GPU (docs/mrp-frame.md, "The tfrags on the GPU"): the terrain's records (runtime/mrp/tfrag_mrp.h) run
// by a compute shader (shaders/mrp_tfrag.comp, as rac1-native's mrp_tfrag_gpu) on VkGs's device, before the slot's drawing; their
// triangles drawn by VkGs from its output (the primitives of type 10, one per group of strips: GsVertex triangles, mrp_gs.vert).
//
// Per command buffer slot: the records drawn from it (their images and constants, host memory the shader reads), one dispatch
// (a workgroup a record) in the slot's upload command buffer, which the queue runs before the drawing, and the triangles' vertices.
// RAC2_MRP_TFRAG_GPU=0: the records' packets made on the GS stage's thread, as before (rc_gpu.cpp). RAC2_MRP_TFRAG_GPU_VERIFY=1
// (testing): every group's vertices read back once the GPU is done with the slot and compared with the CPU reference's
// (tfrag_triangles: tfrag_expand's packets as the GS reads them), bit for bit.
#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <vector>

namespace rac2::mrp {
struct TfragDraw;
}

namespace rac2::render {

class VkTfrag {
public:
    bool init(VkPhysicalDevice phys, VkDevice dev, int slots);
    void destroy();
    bool verify() const { return verify_; }
    // (the slot's fence passed) its records dropped; (verify) their vertices checked
    void begin(int slot);
    // the record's triangles in the slot's output: their first vertex (UINT32_MAX: no room); `fresh` the record new to the slot
    // (its first group drawn). `xyoff` XYOFFSET (x | y << 32, 1/16 pixels), `flat` PRIM's IIP clear.
    std::uint32_t add(int slot, const mrp::TfragDraw& d, std::uint64_t xyoff, bool flat, bool& fresh);
    // (verify) group `group` of the record drawn from `first` (its triangles as the CPU's reference makes them)
    void expect(int slot, const mrp::TfragDraw& d, std::uint32_t group, std::uint32_t first, std::uint64_t xyoff, bool flat);
    // (the MRP's fit of the GS's Z against Q, vk_gs.cpp mrp_fit_: n, the sums of q, z, q q, q z) samples from the record's first
    // records, as its vertices would give them
    static void fit(const mrp::TfragDraw& d, double sums[5]);
    VkBuffer out(int slot) const { return slots_[static_cast<std::size_t>(slot)].out.buf; }
    // the slot's records worked out: the dispatch and its barrier recorded into `cmd` (false: none)
    bool record(int slot, VkCommandBuffer cmd);
    // (RAC2_MRP_STATS) its counts since the last report, printed
    void report(std::uint64_t vsync);
    std::uint64_t st_cpu_ = 0;  // (the groups VkGs drew from the CPU's triangles instead)
    std::uint64_t st_cpu_why_[4] = {};  // (why: a texture from a target, AFAIL outside the MRP's 3D, a pixel read, no room)

private:
    struct Buf {
        VkBuffer buf = VK_NULL_HANDLE;
        VkDeviceMemory mem = VK_NULL_HANDLE;
        std::uint8_t* ptr = nullptr;
        VkDeviceSize size = 0;
    };
    struct Expect {
        std::uint32_t first = 0;
        std::vector<std::uint32_t> v;  // 8 words a vertex, as the shader writes them
        float qlo = 0, qhi = 0;        // (the record's bounds of |Q|, tfrag_w_bounds's: 0 none)
    };
    struct Slot {
        Buf in, out;
        VkDescriptorSet set = VK_NULL_HANDLE;
        std::uint32_t n = 0;           // records
        std::uint32_t verts = 0;       // the output's vertices used
        std::uint64_t serial = 0;      // (the last record added: its groups follow one another)
        std::uint32_t first = 0;
        std::uint64_t xyoff = 0;
        bool flat = false;
        std::vector<Expect> expect;
    };
    bool make(Buf& b, VkDeviceSize size, VkBufferUsageFlags usage, bool host);
    void free(Buf& b);
    void check(Slot& s);

    VkPhysicalDevice phys_ = VK_NULL_HANDLE;
    VkDevice dev_ = VK_NULL_HANDLE;
    VkPhysicalDeviceMemoryProperties memprops_{};
    VkDescriptorSetLayout dsl_ = VK_NULL_HANDLE;
    VkDescriptorPool pool_ = VK_NULL_HANDLE;
    VkPipelineLayout layout_ = VK_NULL_HANDLE;
    VkShaderModule mod_ = VK_NULL_HANDLE;
    VkPipeline pipe_ = VK_NULL_HANDLE;
    std::vector<Slot> slots_;
    bool verify_ = false;
    std::uint64_t st_records_ = 0, st_tris_ = 0, st_full_ = 0;
    std::uint64_t st_checked_ = 0, st_bad_ = 0, st_qout_ = 0, st_checked_total_ = 0, st_bad_total_ = 0;
};

}  // namespace rac2::render
