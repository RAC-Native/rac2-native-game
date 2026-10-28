// The profiler's GPU times (src/profiler/host_profiler.h): a timestamp at the start and at the end of a command buffer,
// one pair per slot of its ring, read back once the slot's fence has signalled (the results are there: no wait).
// Only while the profiler records; nothing is written otherwise.
#pragma once

#include "profiler/host_profiler.h"

#include <vulkan/vulkan.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <unordered_map>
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


// The GPU's time by rendering instance and by what it draws (RAC2_GPU_PASSES=<n>: every n vsyncs, on stderr): a timestamp at
// each segment's start -- an instance's start, a change of what its draws are (the caller's key: the target and the draws'
// kind), the instance's end -- the time to the next given to the segment; the work outside an instance (copies, uploads,
// barriers, the compute) its own segment. Inside an instance each segment's pipeline statistics too (where the device has
// them): the vertex invocations, the primitives, the fragments shaded. Timestamps at the bottom of the pipe: a segment is the
// time from the work before it done to its own done (the GPU's own overlap of two goes to the later one).
class GpuPassTimer {
public:
    static constexpr std::uint32_t kPerSlot = 4096;
    void init(VkPhysicalDevice physical, VkDevice device, std::uint32_t family, int slots) {
        const char* e = std::getenv("RAC2_GPU_PASSES");
        every_ = e != nullptr ? std::max(1, std::atoi(e)) : 0;
        if (every_ == 0) return;
        dev_ = device;
        std::uint32_t n = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(physical, &n, nullptr);
        std::vector<VkQueueFamilyProperties> qf(n);
        vkGetPhysicalDeviceQueueFamilyProperties(physical, &n, qf.data());
        VkPhysicalDeviceProperties props;
        vkGetPhysicalDeviceProperties(physical, &props);
        const std::uint32_t bits = family < n ? qf[family].timestampValidBits : 0;
        if (bits == 0) return;
        mask_ = bits >= 64 ? ~0ull : (1ull << bits) - 1;
        period_ns_ = props.limits.timestampPeriod;
        VkQueryPoolCreateInfo ci{};
        ci.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
        ci.queryType = VK_QUERY_TYPE_TIMESTAMP;
        ci.queryCount = static_cast<std::uint32_t>(slots) * kPerSlot;
        if (vkCreateQueryPool(dev_, &ci, nullptr, &pool_) != VK_SUCCESS) pool_ = VK_NULL_HANDLE;
        marks_.assign(static_cast<size_t>(slots), {});
        VkPhysicalDeviceFeatures f{};
        vkGetPhysicalDeviceFeatures(physical, &f);
        if (f.pipelineStatisticsQuery) {  // (the device enables it where it has it: vk_headless.cpp, vk_renderer.cpp)
            ci.queryType = VK_QUERY_TYPE_PIPELINE_STATISTICS;
            ci.pipelineStatistics = VK_QUERY_PIPELINE_STATISTIC_VERTEX_SHADER_INVOCATIONS_BIT | VK_QUERY_PIPELINE_STATISTIC_CLIPPING_PRIMITIVES_BIT |
                                    VK_QUERY_PIPELINE_STATISTIC_FRAGMENT_SHADER_INVOCATIONS_BIT;
            if (vkCreateQueryPool(dev_, &ci, nullptr, &stats_) != VK_SUCCESS) stats_ = VK_NULL_HANDLE;
        }
    }
    void destroy() {
        if (pool_ != VK_NULL_HANDLE) vkDestroyQueryPool(dev_, pool_, nullptr);
        if (stats_ != VK_NULL_HANDLE) vkDestroyQueryPool(dev_, stats_, nullptr);
        pool_ = stats_ = VK_NULL_HANDLE;
    }
    bool on() const { return pool_ != VK_NULL_HANDLE; }
    std::uint64_t key() const { return key_; }
    // the slot's command buffer begun (outside an instance)
    void begin(VkCommandBuffer cmd, int slot) {
        if (!on()) return;
        vkCmdResetQueryPool(cmd, pool_, static_cast<std::uint32_t>(slot) * kPerSlot, kPerSlot);
        if (stats_ != VK_NULL_HANDLE) vkCmdResetQueryPool(cmd, stats_, static_cast<std::uint32_t>(slot) * kPerSlot, kPerSlot);
        marks_[static_cast<size_t>(slot)].clear();
        open_ = false;
        key_ = ~0ull;
        mark(cmd, slot, 0, false);
    }
    // a segment begun: `key` 0 outside an instance (the slot's end too), else the caller's; `inside` an instance (its
    // statistics queried: a query begun inside an instance ends inside it -- the instance's last segment is ended by a mark of
    // key 0 before its end)
    void mark(VkCommandBuffer cmd, int slot, std::uint64_t key, bool inside) {
        if (!on()) return;
        auto& m = marks_[static_cast<size_t>(slot)];
        if (m.size() >= kPerSlot) {
            ++overflow_;
            return;
        }
        const std::uint32_t q = static_cast<std::uint32_t>(slot) * kPerSlot + static_cast<std::uint32_t>(m.size());
        if (open_) {
            vkCmdEndQuery(cmd, stats_, open_q_);
            open_ = false;
        }
        vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, pool_, q);
        if (!m.empty()) m.back().draws = draws_, m.back().verts = verts_, m.back().barriers = barriers_;
        draws_ = barriers_ = 0;
        verts_ = 0;
        if (stats_ != VK_NULL_HANDLE && inside) {
            vkCmdBeginQuery(cmd, stats_, q, 0);
            open_ = true;
            open_q_ = q;
        }
        m.push_back({key, 0, 0, 0, open_});
        key_ = key;
    }
    // a draw of `verts` vertices in the current segment; a barrier inside an instance (a draw reading its target)
    void draw(std::uint64_t verts) {
        ++draws_;
        verts_ += verts;
    }
    void barrier() { ++barriers_; }
    // a layout transition recorded (a barrier of all the commands)
    void layout() { ++layouts_; }
    // after the slot's fence signalled
    void collect(int slot) {
        if (!on()) return;
        auto& m = marks_[static_cast<size_t>(slot)];
        if (m.size() < 2) return;
        ts_.resize(m.size());
        if (vkGetQueryPoolResults(dev_, pool_, static_cast<std::uint32_t>(slot) * kPerSlot, static_cast<std::uint32_t>(m.size()), ts_.size() * 8, ts_.data(), 8,
                                  VK_QUERY_RESULT_64_BIT) != VK_SUCCESS)
            return;
        std::uint64_t prev = ~0ull;
        for (size_t i = 0; i + 1 < m.size(); ++i) {
            const std::uint64_t a = ts_[i] & mask_, b = ts_[i + 1] & mask_;
            if (b < a) continue;
            Total& t = totals_[m[i].key];
            if (m[i].query) {
                std::uint64_t st[3] = {};
                if (vkGetQueryPoolResults(dev_, stats_, static_cast<std::uint32_t>(slot) * kPerSlot + static_cast<std::uint32_t>(i), 1, sizeof st, st, sizeof st,
                                          VK_QUERY_RESULT_64_BIT) == VK_SUCCESS)
                    t.vs += st[0], t.clipped += st[1], t.fs += st[2];
            }
            t.ms += static_cast<double>(b - a) * period_ns_ * 1e-6;
            if (m[i].key != prev) ++t.n;
            prev = m[i].key;
            t.draws += m[i].draws, t.verts += m[i].verts, t.barriers += m[i].barriers;
        }
        m.clear();
    }
    // at the vsync: the totals every n vsyncs, the largest first. `name` a key's text, `pixels` its target's pixels.
    template <class Name, class Pixels>
    void vsync(std::uint64_t vsyncs, Name name, Pixels pixels) {
        if (!on() || ++seen_ < static_cast<std::uint64_t>(every_)) return;
        std::vector<std::pair<std::uint64_t, Total>> v(totals_.begin(), totals_.end());
        std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.second.ms > b.second.ms; });
        double all = 0;
        for (const auto& [k, t] : v) all += t.ms;
        const double d = static_cast<double>(seen_);
        std::fprintf(stderr, "[gpu-passes] vsync %llu: %.3f ms a vsync, %.1f layout transitions (%llu timestamps dropped); a vsync:\n",
                     static_cast<unsigned long long>(vsyncs), all / d, static_cast<double>(layouts_) / d, static_cast<unsigned long long>(overflow_));
        std::fprintf(stderr, "[gpu-passes]        ms   runs    draws  vertices barriers  primitives  fragments (a pixel)\n");
        for (size_t i = 0; i < v.size() && i < 24; ++i) {
            const Total& t = v[i].second;
            const double px = v[i].first == 0 ? 0.0 : static_cast<double>(pixels(v[i].first));
            std::fprintf(stderr, "[gpu-passes]   %7.3f %6.1f %8.1f %9.0f %8.1f %11.0f %10.0f (%5.2f)  %s\n", t.ms / d, static_cast<double>(t.n) / d,
                         static_cast<double>(t.draws) / d, static_cast<double>(t.verts) / d, static_cast<double>(t.barriers) / d,
                         static_cast<double>(t.clipped) / d, static_cast<double>(t.fs) / d, px > 0 ? static_cast<double>(t.fs) / d / px : 0.0,
                         v[i].first == 0 ? "(outside an instance)" : name(v[i].first).c_str());
        }
        totals_.clear();
        seen_ = 0;
        overflow_ = layouts_ = 0;
    }

private:
    struct Mark {
        std::uint64_t key;
        std::uint32_t draws;
        std::uint64_t verts;
        std::uint32_t barriers;
        bool query;  // (its statistics queried)
    };
    struct Total {
        double ms = 0;
        std::uint64_t n = 0, draws = 0, verts = 0, barriers = 0, vs = 0, clipped = 0, fs = 0;
    };
    VkDevice dev_ = VK_NULL_HANDLE;
    VkQueryPool pool_ = VK_NULL_HANDLE, stats_ = VK_NULL_HANDLE;
    bool open_ = false;
    std::uint32_t open_q_ = 0, draws_ = 0, barriers_ = 0;
    std::uint64_t key_ = ~0ull, verts_ = 0;
    std::uint64_t mask_ = 0, overflow_ = 0, seen_ = 0, layouts_ = 0;
    double period_ns_ = 1.0;
    int every_ = 0;
    std::vector<std::vector<Mark>> marks_;
    std::vector<std::uint64_t> ts_;
    std::unordered_map<std::uint64_t, Total> totals_;
};

}  // namespace rac2::render
