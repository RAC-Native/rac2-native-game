// The profiler's GPU times (src/profiler/host_profiler.h): a timestamp at the start and at the end of a command buffer,
// one pair per slot of its ring, read back once the slot's fence has signalled (the results are there: no wait).
// Only while the profiler records; nothing is written otherwise.
#pragma once

#include "profiler/host_profiler.h"

#include <vulkan/vulkan.h>

#include <chrono>
#include <cstdint>
#include <vector>

namespace rac2::render {

class GpuTimer {
public:
    // A pool for `slots` command buffers on `family`'s queue; without timestamps there, the timer does nothing.
    void init(VkPhysicalDevice physical, VkDevice device, std::uint32_t family, int slots, prof::GpuLane lane) {
        dev_ = device;
        lane_ = lane;
        std::uint32_t n = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(physical, &n, nullptr);
        std::vector<VkQueueFamilyProperties> qf(n);
        vkGetPhysicalDeviceQueueFamilyProperties(physical, &n, qf.data());
        VkPhysicalDeviceProperties props;
        vkGetPhysicalDeviceProperties(physical, &props);
        const std::uint32_t bits = family < n ? qf[family].timestampValidBits : 0;
        if (bits == 0 || props.limits.timestampPeriod <= 0.0f) {
            prof::gpu_unavailable("the GPU's queue has no timestamps");
            return;
        }
        mask_ = bits >= 64 ? ~0ull : (1ull << bits) - 1;
        period_ns_ = props.limits.timestampPeriod;
        VkQueryPoolCreateInfo ci{};
        ci.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
        ci.queryType = VK_QUERY_TYPE_TIMESTAMP;
        ci.queryCount = static_cast<std::uint32_t>(slots) * 2;
        if (vkCreateQueryPool(dev_, &ci, nullptr, &pool_) != VK_SUCCESS) {
            pool_ = VK_NULL_HANDLE;
            return;
        }
        used_.assign(static_cast<size_t>(slots), false);
        submit_ms_.assign(static_cast<size_t>(slots), 0.0);
    }
    void destroy() {
        if (pool_ != VK_NULL_HANDLE) vkDestroyQueryPool(dev_, pool_, nullptr);
        pool_ = VK_NULL_HANDLE;
    }
    // At the command buffer's start (outside a rendering instance).
    void begin(VkCommandBuffer cmd, int slot) {
        if (pool_ == VK_NULL_HANDLE || !prof::on()) return;
        const auto q = static_cast<std::uint32_t>(slot) * 2;
        vkCmdResetQueryPool(cmd, pool_, q, 2);
        vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, pool_, q);
        used_[static_cast<size_t>(slot)] = true;
    }
    // At its end, before vkEndCommandBuffer; then submitted.
    void end(VkCommandBuffer cmd, int slot) {
        if (pool_ == VK_NULL_HANDLE || !used_[static_cast<size_t>(slot)]) return;
        vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, pool_, static_cast<std::uint32_t>(slot) * 2 + 1);
        submit_ms_[static_cast<size_t>(slot)] =
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }
    // After the slot's fence signalled (before the slot is recorded again): its time to the profiler.
    void collect(int slot) {
        if (pool_ == VK_NULL_HANDLE || !used_[static_cast<size_t>(slot)]) return;
        used_[static_cast<size_t>(slot)] = false;
        std::uint64_t ts[2] = {};
        if (vkGetQueryPoolResults(dev_, pool_, static_cast<std::uint32_t>(slot) * 2, 2, sizeof ts, ts, sizeof ts[0], VK_QUERY_RESULT_64_BIT) != VK_SUCCESS)
            return;
        const double b = static_cast<double>(ts[0] & mask_) * period_ns_ * 1e-6, e = static_cast<double>(ts[1] & mask_) * period_ns_ * 1e-6;
        if (e >= b) prof::gpu_time(lane_, b, e, submit_ms_[static_cast<size_t>(slot)]);
    }

private:
    VkDevice dev_ = VK_NULL_HANDLE;
    VkQueryPool pool_ = VK_NULL_HANDLE;
    prof::GpuLane lane_ = prof::kGpuGs;
    std::uint64_t mask_ = 0;
    double period_ns_ = 1.0;
    std::vector<bool> used_;
    std::vector<double> submit_ms_;
};

}  // namespace rac2::render
