// What the Vulkan backends share inside src/render/vk/: the renderer's device and its one queue.
#pragma once

#include "render/renderer.h"

#include <vulkan/vulkan.h>

#include <mutex>

namespace rac2::render {

struct VkContext {
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    std::uint32_t queue_family = 0;
    VkQueue queue = VK_NULL_HANDLE;
    std::mutex* queue_mutex = nullptr;
    bool local_read = false;  // VK_KHR_dynamic_rendering_local_read enabled (a pixel reads its target's pixel: framebuffer fetch)  // held for every use of `queue` (the window's and the game's threads share it)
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
