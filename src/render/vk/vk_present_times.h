// (testing, RAC2_LATENCY=1) When each present is shown, by VK_KHR_present_wait: a thread waits for one after the other, so that
// the window's own thread is not changed by the measure (docs/pacing.md, "From the pad to the screen").
#pragma once

#include "render/renderer.h"

#include <vulkan/vulkan.h>

#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace rac2::render {

class PresentTimes {
public:
    ~PresentTimes() { stop(); }
    static double now() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

    // The present `id` of `swapchain` went out at `at`, its picture's input read at `input` (ms, now()'s clock).
    void presented(VkDevice device, PFN_vkWaitForPresentKHR wait, VkSwapchainKHR swapchain, std::uint64_t id, double input, double at) {
        {
            std::lock_guard<std::mutex> lock(m_);
            queue_.push_back({device, wait, swapchain, id, input, at});
            if (!thread_.joinable()) thread_ = std::thread([this] { run(); });
        }
        cv_.notify_one();
    }
    std::vector<Renderer::ShownTime> take() {
        std::lock_guard<std::mutex> lock(m_);
        return std::exchange(shown_, {});
    }
    // Held while a swapchain is retired or destroyed: no wait is on it, and none begins (its presents are forgotten).
    [[nodiscard]] std::unique_lock<std::mutex> hold() {
        std::unique_lock<std::mutex> waiting(waiting_);
        std::lock_guard<std::mutex> lock(m_);
        queue_.clear();
        return waiting;
    }
    void stop() {
        {
            std::lock_guard<std::mutex> lock(m_);
            stop_ = true;
        }
        cv_.notify_one();
        if (thread_.joinable()) thread_.join();
    }

private:
    struct Present {
        VkDevice device;
        PFN_vkWaitForPresentKHR wait;
        VkSwapchainKHR swapchain;
        std::uint64_t id;
        double input, at;
    };
    void run() {
        for (;;) {
            {
                std::unique_lock<std::mutex> lock(m_);
                cv_.wait(lock, [this] { return stop_ || !queue_.empty(); });
                if (stop_) return;
            }
            std::lock_guard<std::mutex> waiting(waiting_);
            Present p;
            {
                std::lock_guard<std::mutex> lock(m_);
                if (queue_.empty()) continue;  // (hold() forgot it)
                p = queue_.front();
                queue_.pop_front();
            }
            const VkResult r = p.wait(p.device, p.swapchain, p.id, 100'000'000);
            const double t = now();
            std::lock_guard<std::mutex> lock(m_);
            if (r == VK_SUCCESS || r == VK_SUBOPTIMAL_KHR) shown_.push_back({t - p.input, t - p.at});
        }
    }
    std::mutex m_, waiting_;  // (waiting_ taken first)
    std::condition_variable cv_;
    std::deque<Present> queue_;
    std::vector<Renderer::ShownTime> shown_;
    std::thread thread_;
    bool stop_ = false;
};

}  // namespace rac2::render
