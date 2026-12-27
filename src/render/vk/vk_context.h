// What the Vulkan backends share inside src/render/vk/: the renderer's device and its one queue.
#pragma once

#include "render/renderer.h"

#include <vulkan/vulkan.h>

#include <atomic>
#include <cstdio>
#include <mutex>
#include <string>

namespace rac2::render {

// What ends the drawing for good: the device lost (the driver stopped the GPU's work), its surface lost, a submit refused. The
// first one is said and kept; the host then closes the game with a message (Renderer::failure).
class GpuFailure {
public:
    // `r` of a queue, fence or swapchain call at `where` (any thread): true when it is an error
    bool note(VkResult r, const char* where) {
        if (r >= VK_SUCCESS) return false;  // (VK_TIMEOUT, VK_SUBOPTIMAL_KHR ...: not errors)
        std::lock_guard<std::mutex> lock(m_);
        if (failed_.load(std::memory_order_relaxed)) return true;
        const char* what = r == VK_ERROR_DEVICE_LOST ? "VK_ERROR_DEVICE_LOST"
                           : r == VK_ERROR_SURFACE_LOST_KHR ? "VK_ERROR_SURFACE_LOST_KHR"
                           : r == VK_ERROR_OUT_OF_DEVICE_MEMORY ? "VK_ERROR_OUT_OF_DEVICE_MEMORY"
                           : r == VK_ERROR_OUT_OF_HOST_MEMORY ? "VK_ERROR_OUT_OF_HOST_MEMORY" : "VkResult";
        text_ = std::string(what) + " (" + std::to_string(static_cast<int>(r)) + ") at " + where;
        std::fprintf(stderr, "[vk] %s: nothing more can be drawn\n", text_.c_str());
        failed_.store(true, std::memory_order_release);
        return true;
    }
    bool failed() const { return failed_.load(std::memory_order_acquire); }
    std::string text() const {
        std::lock_guard<std::mutex> lock(m_);
        return text_;
    }

private:
    mutable std::mutex m_;
    std::atomic<bool> failed_{false};
    std::string text_;
};

struct VkContext {
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    std::uint32_t queue_family = 0;
    VkQueue queue = VK_NULL_HANDLE;
    std::mutex* queue_mutex = nullptr;  // held for every use of `queue` (the window's and the game's threads share it)
    bool local_read = false;  // VK_KHR_dynamic_rendering_local_read enabled (a pixel reads its target's pixel: framebuffer fetch)
    bool anisotropy = false;  // samplerAnisotropy enabled (the engine's world asks for it: a ground seen at a slant is blurred without)
    GpuFailure* failure = nullptr;  // the renderer's (null: a headless context)
};

// The device of a renderer made by create_vulkan_renderer; false for another renderer.
bool vulkan_context(Renderer& renderer, VkContext& out);

// What GpuPicture::handle points at for the Vulkan renderer: an image in SHADER_READ_ONLY_OPTIMAL whose writes were
// submitted (on the same queue) before the frame that draws it.
struct VkPicture {
    VkImage image = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
};

}  // namespace rac2::render
