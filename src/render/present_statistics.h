// (testing, RAC2_LATENCY=1) When each present is shown, from DXGI's frame statistics (Direct3D 12; Vulkan asks the driver:
// vk/vk_present_times.h). The statistics are of the last present shown alone: its number, the refresh that showed it, and the
// time of another refresh, near it. docs/pacing.md, "From the pad to the screen". No DXGI in here: tests/host/frame_queue_tests.cpp.
#pragma once

#include "render/renderer.h"

#include <cstdint>
#include <deque>
#include <optional>
#include <vector>

namespace rac2::render {

class PresentStatistics {
public:
    // DXGI_FRAME_STATISTICS, SyncQPCTime as ms of steady_clock (QueryPerformanceCounter's own on Windows).
    struct Sample {
        std::uint32_t present_count, present_refresh, sync_refresh;
        double sync_ms;
    };
    // The present numbered `count` (GetLastPresentCount) went out at `at`, its picture's input read at `input`; `vsync`: it stays on
    // the display for a refresh or more.
    void presented(std::uint32_t count, double input, double at, bool vsync) {
        if (sent_.size() >= kMost) sent_.pop_front();
        sent_.push_back({count, input, at, vsync});
    }
    void sample(const Sample& s, std::vector<Renderer::ShownTime>& out) {
        // a refresh's length: from one sample to another, 64 refreshes apart or as many as there are yet
        if (!from_) from_ = s;
        const auto refreshes = static_cast<std::int32_t>(s.sync_refresh - from_->sync_refresh);
        if (refreshes > 0) refresh_ms_ = (s.sync_ms - from_->sync_ms) / refreshes;
        if (refreshes >= 64) from_ = s;
        const auto off = static_cast<std::int32_t>(s.present_refresh - s.sync_refresh);
        if (off != 0 && (refresh_ms_ <= 0.0 || off > 64 || off < -64)) return;  // (far apart: not counted from the same start)
        const double shown = s.sync_ms + off * refresh_ms_;
        // (more than one shown since the last sample: each for one refresh when as many refreshes went by, else not known when)
        const bool each = last_ && s.present_count - last_->present_count == s.present_refresh - last_->present_refresh;
        while (!sent_.empty()) {
            const Sent p = sent_.front();
            const auto before = static_cast<std::int32_t>(s.present_count - p.count);
            if (before < 0) break;  // (not shown yet)
            sent_.pop_front();
            if (before > 0 && !(each && p.vsync && refresh_ms_ > 0.0)) continue;
            const double t = shown - before * refresh_ms_;
            out.push_back({t - p.input, t - p.at});
        }
        last_ = s;
    }
    // The numbers start again: another swapchain or size, statistics that are "disjoint".
    void reset() {
        sent_.clear();
        from_.reset(), last_.reset();
        refresh_ms_ = 0.0;
    }

private:
    static constexpr std::size_t kMost = 64;
    struct Sent {
        std::uint32_t count;
        double input, at;
        bool vsync;
    };
    std::deque<Sent> sent_;
    std::optional<Sample> from_, last_;
    double refresh_ms_ = 0.0;
};

}  // namespace rac2::render
