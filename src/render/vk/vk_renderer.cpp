// The Vulkan backend of the renderer: instance, device, swapchain, frames in flight, the test pipeline.
#include "render/vk/vk_renderer.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <vulkan/vulkan.h>

#include <imgui.h>
#include <imgui_impl_vulkan.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace rac2::render {
namespace {

// The test pipeline's SPIR-V, compiled by glslc at build time (cmake/spirv.cmake).
const std::uint32_t kTriangleVert[] = {
#include "triangle.vert.spv.inc"
};
const std::uint32_t kTriangleFrag[] = {
#include "triangle.frag.spv.inc"
};

// Two frames in flight: the CPU records frame N+1 while the GPU draws frame N.
constexpr int kFramesInFlight = 2;

// The test pipeline's push constants (both shaders read the same block).
struct TrianglePush {
    float color[4];
    float xform[4];
};

// A zeroed Vulkan struct with its sType set (brace-initialising only sType warns about the other fields).
template <class T>
T vk_struct(VkStructureType type) {
    T t{};
    t.sType = type;
    return t;
}

bool has_extension(const std::vector<VkExtensionProperties>& list, const char* name) {
    return std::any_of(list.begin(), list.end(),
                       [&](const VkExtensionProperties& e) { return std::strcmp(e.extensionName, name) == 0; });
}

bool env_flag(const char* name) {
    const char* v = std::getenv(name);
    return v && v[0] == '1';
}

VKAPI_ATTR VkBool32 VKAPI_CALL debug_callback(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                              VkDebugUtilsMessageTypeFlagsEXT,
                                              const VkDebugUtilsMessengerCallbackDataEXT* data, void*) {
    const char* level = (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT)     ? "error"
                        : (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) ? "warning"
                                                                                       : "info";
    std::fprintf(stderr, "[vk] validation %s: %s\n", level, data->pMessage);
    return VK_FALSE;
}

void imgui_check(VkResult r) {
    if (r != VK_SUCCESS) std::fprintf(stderr, "[vk] imgui: VkResult %d\n", static_cast<int>(r));
}

class VulkanRenderer final : public Renderer {
public:
    explicit VulkanRenderer(SDL_Window* window) : window_(window) {}
    ~VulkanRenderer() override;

    bool init(std::string& error);

    bool begin_frame() override;
    void clear(Color c) override;
    void draw_test_triangle(Color c) override;
    void end_frame() override;
    void resize(int, int) override { swapchain_dirty_ = true; }

    bool imgui_init() override;
    void imgui_shutdown() override;
    void imgui_new_frame() override;

    std::string_view device_name() const override { return device_name_; }

private:
    // One frame slot: what frame N needs until the GPU has finished with it.
    struct Frame {
        VkCommandPool pool = VK_NULL_HANDLE;
        VkCommandBuffer cmd = VK_NULL_HANDLE;
        VkSemaphore image_acquired = VK_NULL_HANDLE;
        VkFence done = VK_NULL_HANDLE;  // signalled when the GPU finished the frame's commands
    };

    bool create_instance(std::string& error);
    bool pick_device(std::string& error);
    bool create_device(std::string& error);
    bool create_frames(std::string& error);
    bool create_pipeline(std::string& error);
    // (Re)builds the swapchain at the window's current size. False when the size is zero (minimised).
    bool create_swapchain();
    void destroy_swapchain_images();
    void begin_rendering();
    void image_barrier(VkImage image, VkImageLayout from, VkImageLayout to, VkAccessFlags src_access,
                       VkAccessFlags dst_access, VkPipelineStageFlags src_stage, VkPipelineStageFlags dst_stage);

    SDL_Window* window_;
    std::string device_name_;

    VkInstance instance_ = VK_NULL_HANDLE;
    VkDebugUtilsMessengerEXT messenger_ = VK_NULL_HANDLE;
    VkSurfaceKHR surface_ = VK_NULL_HANDLE;
    VkPhysicalDevice physical_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    std::uint32_t queue_family_ = 0;
    VkQueue queue_ = VK_NULL_HANDLE;
    bool khr_dynamic_rendering_ = false;  // the device has the extension (ImGui asks for it even on 1.3)

    VkSwapchainKHR swapchain_ = VK_NULL_HANDLE;
    VkFormat format_ = VK_FORMAT_B8G8R8A8_UNORM;
    VkColorSpaceKHR color_space_ = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    VkExtent2D extent_{};
    std::uint32_t min_image_count_ = 2;
    std::vector<VkImage> images_;
    std::vector<VkImageView> views_;
    // Signalled when an image's commands are done, waited by its present: one per image, since an image's
    // present may still hold its semaphore while another frame slot is recorded.
    std::vector<VkSemaphore> render_finished_;
    bool swapchain_dirty_ = false;

    std::array<Frame, kFramesInFlight> frames_{};
    int frame_index_ = 0;
    std::uint32_t image_index_ = 0;
    bool in_frame_ = false;
    bool rendering_ = false;  // inside vkCmdBeginRendering
    Color clear_color_{};

    VkPipelineLayout pipeline_layout_ = VK_NULL_HANDLE;
    VkPipeline triangle_pipeline_ = VK_NULL_HANDLE;

    VkDescriptorPool imgui_pool_ = VK_NULL_HANDLE;
    bool imgui_ready_ = false;
};

VulkanRenderer::~VulkanRenderer() {
    if (device_) vkDeviceWaitIdle(device_);
    imgui_shutdown();
    if (device_) {
        if (imgui_pool_) vkDestroyDescriptorPool(device_, imgui_pool_, nullptr);
        if (triangle_pipeline_) vkDestroyPipeline(device_, triangle_pipeline_, nullptr);
        if (pipeline_layout_) vkDestroyPipelineLayout(device_, pipeline_layout_, nullptr);
        for (Frame& f : frames_) {
            if (f.done) vkDestroyFence(device_, f.done, nullptr);
            if (f.image_acquired) vkDestroySemaphore(device_, f.image_acquired, nullptr);
            if (f.pool) vkDestroyCommandPool(device_, f.pool, nullptr);
        }
        destroy_swapchain_images();
        if (swapchain_) vkDestroySwapchainKHR(device_, swapchain_, nullptr);
        vkDestroyDevice(device_, nullptr);
    }
    if (instance_) {
        if (surface_) SDL_Vulkan_DestroySurface(instance_, surface_, nullptr);
        if (messenger_) {
            auto destroy = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
                vkGetInstanceProcAddr(instance_, "vkDestroyDebugUtilsMessengerEXT"));
            if (destroy) destroy(instance_, messenger_, nullptr);
        }
        vkDestroyInstance(instance_, nullptr);
    }
}

bool VulkanRenderer::init(std::string& error) {
    if (!create_instance(error) || !pick_device(error) || !create_device(error) || !create_frames(error))
        return false;
    create_swapchain();  // a zero size (window minimised at start) is retried at begin_frame()
    if (!swapchain_) {
        int w = 0, h = 0;
        SDL_GetWindowSizeInPixels(window_, &w, &h);
        if (w > 0 && h > 0) {
            error = "vkCreateSwapchainKHR failed";
            return false;
        }
    }
    return create_pipeline(error);
}

bool VulkanRenderer::create_instance(std::string& error) {
    // SDL's surface extensions (VK_KHR_surface + VK_EXT_metal_surface on macOS).
    Uint32 sdl_count = 0;
    const char* const* sdl_exts = SDL_Vulkan_GetInstanceExtensions(&sdl_count);
    if (!sdl_exts) {
        error = std::string("SDL_Vulkan_GetInstanceExtensions: ") + SDL_GetError();
        return false;
    }
    std::vector<const char*> exts(sdl_exts, sdl_exts + sdl_count);

    std::uint32_t n = 0;
    vkEnumerateInstanceExtensionProperties(nullptr, &n, nullptr);
    std::vector<VkExtensionProperties> available(n);
    vkEnumerateInstanceExtensionProperties(nullptr, &n, available.data());

    // MoltenVK is a "portability" driver, not fully conformant: the loader hides it unless the instance asks
    // for portability drivers explicitly.
    VkInstanceCreateFlags flags = 0;
    if (has_extension(available, VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME)) {
        exts.push_back(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
        flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
    }

    std::vector<const char*> layers;
    if (env_flag("RAC2_VK_VALIDATION")) {
        std::uint32_t ln = 0;
        vkEnumerateInstanceLayerProperties(&ln, nullptr);
        std::vector<VkLayerProperties> lp(ln);
        vkEnumerateInstanceLayerProperties(&ln, lp.data());
        bool found = std::any_of(lp.begin(), lp.end(), [](const VkLayerProperties& l) {
            return std::strcmp(l.layerName, "VK_LAYER_KHRONOS_validation") == 0;
        });
        if (found && has_extension(available, VK_EXT_DEBUG_UTILS_EXTENSION_NAME)) {
            layers.push_back("VK_LAYER_KHRONOS_validation");
            exts.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
        } else {
            std::fprintf(stderr, "[vk] RAC2_VK_VALIDATION=1 but VK_LAYER_KHRONOS_validation is not installed\n");
        }
    }

    auto app = vk_struct<VkApplicationInfo>(VK_STRUCTURE_TYPE_APPLICATION_INFO);
    app.pApplicationName = "rac2-native";
    app.applicationVersion = VK_MAKE_VERSION(0, 0, 1);
    app.pEngineName = "rac2-native";
    app.apiVersion = VK_API_VERSION_1_3;

    auto dbg = vk_struct<VkDebugUtilsMessengerCreateInfoEXT>(VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT);
    dbg.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    dbg.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                      VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    dbg.pfnUserCallback = debug_callback;

    auto ci = vk_struct<VkInstanceCreateInfo>(VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO);
    ci.pNext = layers.empty() ? nullptr : &dbg;  // also reports problems of vkCreateInstance itself
    ci.flags = flags;
    ci.pApplicationInfo = &app;
    ci.enabledLayerCount = static_cast<std::uint32_t>(layers.size());
    ci.ppEnabledLayerNames = layers.data();
    ci.enabledExtensionCount = static_cast<std::uint32_t>(exts.size());
    ci.ppEnabledExtensionNames = exts.data();
    if (VkResult r = vkCreateInstance(&ci, nullptr, &instance_); r != VK_SUCCESS) {
        error = "vkCreateInstance failed (" + std::to_string(r) + ")";
        return false;
    }

    if (!layers.empty()) {
        auto create = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(instance_, "vkCreateDebugUtilsMessengerEXT"));
        if (create) create(instance_, &dbg, nullptr, &messenger_);
        std::fprintf(stderr, "[vk] validation layer on\n");
    }

    if (!SDL_Vulkan_CreateSurface(window_, instance_, nullptr, &surface_)) {
        error = std::string("SDL_Vulkan_CreateSurface: ") + SDL_GetError();
        return false;
    }
    return true;
}

bool VulkanRenderer::pick_device(std::string& error) {
    std::uint32_t n = 0;
    vkEnumeratePhysicalDevices(instance_, &n, nullptr);
    std::vector<VkPhysicalDevice> devices(n);
    vkEnumeratePhysicalDevices(instance_, &n, devices.data());

    // The first device with Vulkan 1.3, swapchain support and one queue family that both draws and presents;
    // a discrete or integrated GPU is preferred over anything else (software rasterisers).
    int best_score = -1;
    for (VkPhysicalDevice pd : devices) {
        VkPhysicalDeviceProperties props;
        vkGetPhysicalDeviceProperties(pd, &props);
        if (props.apiVersion < VK_API_VERSION_1_3) continue;

        std::uint32_t en = 0;
        vkEnumerateDeviceExtensionProperties(pd, nullptr, &en, nullptr);
        std::vector<VkExtensionProperties> exts(en);
        vkEnumerateDeviceExtensionProperties(pd, nullptr, &en, exts.data());
        if (!has_extension(exts, VK_KHR_SWAPCHAIN_EXTENSION_NAME)) continue;

        std::uint32_t qn = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(pd, &qn, nullptr);
        std::vector<VkQueueFamilyProperties> qf(qn);
        vkGetPhysicalDeviceQueueFamilyProperties(pd, &qn, qf.data());
        for (std::uint32_t i = 0; i < qn; ++i) {
            VkBool32 present = VK_FALSE;
            vkGetPhysicalDeviceSurfaceSupportKHR(pd, i, surface_, &present);
            if (!(qf[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) || !present) continue;
            int score = props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU     ? 2
                        : props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 1
                                                                                     : 0;
            if (score > best_score) {
                best_score = score;
                physical_ = pd;
                queue_family_ = i;
                device_name_ = props.deviceName;
                khr_dynamic_rendering_ = has_extension(exts, VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME);
            }
            break;
        }
    }
    if (!physical_) {
        error = "no Vulkan 1.3 GPU that can present to the window";
        return false;
    }
    return true;
}

bool VulkanRenderer::create_device(std::string& error) {
    std::uint32_t en = 0;
    vkEnumerateDeviceExtensionProperties(physical_, nullptr, &en, nullptr);
    std::vector<VkExtensionProperties> available(en);
    vkEnumerateDeviceExtensionProperties(physical_, nullptr, &en, available.data());

    std::vector<const char*> exts{VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    // A portability driver (MoltenVK) lists this extension and then must have it enabled by the application:
    // it acknowledges the parts of Vulkan Metal cannot do (the spec requires it whenever it is present).
    if (has_extension(available, "VK_KHR_portability_subset")) exts.push_back("VK_KHR_portability_subset");
    if (khr_dynamic_rendering_) exts.push_back(VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME);

    float priority = 1.0f;
    auto qci = vk_struct<VkDeviceQueueCreateInfo>(VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO);
    qci.queueFamilyIndex = queue_family_;
    qci.queueCount = 1;
    qci.pQueuePriorities = &priority;

    // Dynamic rendering (core in 1.3): no VkRenderPass / VkFramebuffer objects to keep in step with the
    // swapchain.
    auto f13 = vk_struct<VkPhysicalDeviceVulkan13Features>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES);
    f13.dynamicRendering = VK_TRUE;

    auto ci = vk_struct<VkDeviceCreateInfo>(VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO);
    ci.pNext = &f13;
    ci.queueCreateInfoCount = 1;
    ci.pQueueCreateInfos = &qci;
    ci.enabledExtensionCount = static_cast<std::uint32_t>(exts.size());
    ci.ppEnabledExtensionNames = exts.data();
    if (VkResult r = vkCreateDevice(physical_, &ci, nullptr, &device_); r != VK_SUCCESS) {
        error = "vkCreateDevice failed (" + std::to_string(r) + ")";
        return false;
    }
    vkGetDeviceQueue(device_, queue_family_, 0, &queue_);
    return true;
}

bool VulkanRenderer::create_frames(std::string& error) {
    for (Frame& f : frames_) {
        auto pci = vk_struct<VkCommandPoolCreateInfo>(VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO);
        pci.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
        pci.queueFamilyIndex = queue_family_;
        auto ai = vk_struct<VkCommandBufferAllocateInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO);
        ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ai.commandBufferCount = 1;
        auto sci = vk_struct<VkSemaphoreCreateInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO);
        auto fci = vk_struct<VkFenceCreateInfo>(VK_STRUCTURE_TYPE_FENCE_CREATE_INFO);
        fci.flags = VK_FENCE_CREATE_SIGNALED_BIT;  // the first wait on a slot returns at once
        if (vkCreateCommandPool(device_, &pci, nullptr, &f.pool) != VK_SUCCESS ||
            (ai.commandPool = f.pool, vkAllocateCommandBuffers(device_, &ai, &f.cmd)) != VK_SUCCESS ||
            vkCreateSemaphore(device_, &sci, nullptr, &f.image_acquired) != VK_SUCCESS ||
            vkCreateFence(device_, &fci, nullptr, &f.done) != VK_SUCCESS) {
            error = "creating the frame slots failed";
            return false;
        }
    }
    return true;
}

void VulkanRenderer::destroy_swapchain_images() {
    for (VkImageView v : views_) vkDestroyImageView(device_, v, nullptr);
    for (VkSemaphore s : render_finished_) vkDestroySemaphore(device_, s, nullptr);
    views_.clear();
    render_finished_.clear();
    images_.clear();
}

bool VulkanRenderer::create_swapchain() {
    VkSurfaceCapabilitiesKHR caps;
    vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical_, surface_, &caps);
    VkExtent2D extent = caps.currentExtent;
    if (extent.width == 0xFFFFFFFFu) {  // the surface takes the swapchain's size: use the window's pixels
        int w = 0, h = 0;
        SDL_GetWindowSizeInPixels(window_, &w, &h);
        extent.width = std::clamp(static_cast<std::uint32_t>(w), caps.minImageExtent.width, caps.maxImageExtent.width);
        extent.height = std::clamp(static_cast<std::uint32_t>(h), caps.minImageExtent.height, caps.maxImageExtent.height);
    }
    if (extent.width == 0 || extent.height == 0) return false;

    vkDeviceWaitIdle(device_);

    // An 8-bit UNORM format: the colours go out as written (see Color).
    std::uint32_t fn = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(physical_, surface_, &fn, nullptr);
    std::vector<VkSurfaceFormatKHR> formats(fn);
    vkGetPhysicalDeviceSurfaceFormatsKHR(physical_, surface_, &fn, formats.data());
    VkSurfaceFormatKHR chosen = formats.empty() ? VkSurfaceFormatKHR{format_, color_space_} : formats[0];
    for (const VkSurfaceFormatKHR& f : formats) {
        if ((f.format == VK_FORMAT_B8G8R8A8_UNORM || f.format == VK_FORMAT_R8G8B8A8_UNORM) &&
            f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            chosen = f;
            break;
        }
    }
    if (triangle_pipeline_ && chosen.format != format_) {
        // The pipelines are built for one format; the surface's formats do not change in practice.
        std::fprintf(stderr, "[vk] surface format changed; keeping the old one\n");
        chosen.format = format_;
    }
    format_ = chosen.format;
    color_space_ = chosen.colorSpace;

    // One image more than the minimum, so acquiring rarely waits on the presentation engine.
    std::uint32_t count = caps.minImageCount + 1;
    if (caps.maxImageCount && count > caps.maxImageCount) count = caps.maxImageCount;

    auto ci = vk_struct<VkSwapchainCreateInfoKHR>(VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR);
    ci.surface = surface_;
    ci.minImageCount = count;
    ci.imageFormat = format_;
    ci.imageColorSpace = color_space_;
    ci.imageExtent = extent;
    ci.imageArrayLayers = 1;
    ci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    ci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ci.preTransform = caps.currentTransform;
    ci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    ci.presentMode = VK_PRESENT_MODE_FIFO_KHR;  // vsync; always supported
    ci.clipped = VK_TRUE;
    ci.oldSwapchain = swapchain_;
    VkSwapchainKHR fresh = VK_NULL_HANDLE;
    VkResult r = vkCreateSwapchainKHR(device_, &ci, nullptr, &fresh);
    destroy_swapchain_images();
    if (swapchain_) vkDestroySwapchainKHR(device_, swapchain_, nullptr);
    swapchain_ = fresh;
    if (r != VK_SUCCESS) {
        std::fprintf(stderr, "[vk] vkCreateSwapchainKHR failed (%d)\n", static_cast<int>(r));
        swapchain_ = VK_NULL_HANDLE;
        return false;
    }
    extent_ = extent;
    min_image_count_ = count;

    std::uint32_t n = 0;
    vkGetSwapchainImagesKHR(device_, swapchain_, &n, nullptr);
    images_.resize(n);
    vkGetSwapchainImagesKHR(device_, swapchain_, &n, images_.data());
    for (VkImage img : images_) {
        auto vci = vk_struct<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
        vci.image = img;
        vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vci.format = format_;
        vci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VkImageView view = VK_NULL_HANDLE;
        vkCreateImageView(device_, &vci, nullptr, &view);
        views_.push_back(view);
        auto sci = vk_struct<VkSemaphoreCreateInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO);
        VkSemaphore s = VK_NULL_HANDLE;
        vkCreateSemaphore(device_, &sci, nullptr, &s);
        render_finished_.push_back(s);
    }
    if (imgui_ready_) ImGui_ImplVulkan_SetMinImageCount(min_image_count_);
    swapchain_dirty_ = false;
    return true;
}

bool VulkanRenderer::create_pipeline(std::string& error) {
    auto module = [&](const std::uint32_t* code, std::size_t bytes) {
        auto ci = vk_struct<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO);
        ci.codeSize = bytes;
        ci.pCode = code;
        VkShaderModule m = VK_NULL_HANDLE;
        vkCreateShaderModule(device_, &ci, nullptr, &m);
        return m;
    };
    VkShaderModule vert = module(kTriangleVert, sizeof kTriangleVert);
    VkShaderModule frag = module(kTriangleFrag, sizeof kTriangleFrag);

    VkPushConstantRange push{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(TrianglePush)};
    auto lci = vk_struct<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
    lci.pushConstantRangeCount = 1;
    lci.pPushConstantRanges = &push;
    vkCreatePipelineLayout(device_, &lci, nullptr, &pipeline_layout_);

    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vert, "main", nullptr};
    stages[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, frag, "main", nullptr};

    auto vertex_input = vk_struct<VkPipelineVertexInputStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO);
    auto assembly = vk_struct<VkPipelineInputAssemblyStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO);
    assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    auto viewport = vk_struct<VkPipelineViewportStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO);
    viewport.viewportCount = 1;
    viewport.scissorCount = 1;
    auto raster = vk_struct<VkPipelineRasterizationStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO);
    raster.polygonMode = VK_POLYGON_MODE_FILL;
    raster.cullMode = VK_CULL_MODE_NONE;
    raster.lineWidth = 1.0f;
    auto msaa = vk_struct<VkPipelineMultisampleStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO);
    msaa.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState blend_att{};
    blend_att.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT |
                               VK_COLOR_COMPONENT_A_BIT;
    auto blend = vk_struct<VkPipelineColorBlendStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO);
    blend.attachmentCount = 1;
    blend.pAttachments = &blend_att;
    // Viewport and scissor are set per frame, so a resize does not rebuild the pipeline.
    VkDynamicState dyn_states[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    auto dynamic = vk_struct<VkPipelineDynamicStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO);
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = dyn_states;
    auto rendering = vk_struct<VkPipelineRenderingCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO);
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachmentFormats = &format_;

    auto ci = vk_struct<VkGraphicsPipelineCreateInfo>(VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO);
    ci.pNext = &rendering;
    ci.stageCount = 2;
    ci.pStages = stages;
    ci.pVertexInputState = &vertex_input;
    ci.pInputAssemblyState = &assembly;
    ci.pViewportState = &viewport;
    ci.pRasterizationState = &raster;
    ci.pMultisampleState = &msaa;
    ci.pColorBlendState = &blend;
    ci.pDynamicState = &dynamic;
    ci.layout = pipeline_layout_;
    VkResult r = vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &ci, nullptr, &triangle_pipeline_);
    vkDestroyShaderModule(device_, vert, nullptr);
    vkDestroyShaderModule(device_, frag, nullptr);
    if (r != VK_SUCCESS) {
        error = "vkCreateGraphicsPipelines failed (" + std::to_string(r) + ")";
        return false;
    }
    return true;
}

void VulkanRenderer::image_barrier(VkImage image, VkImageLayout from, VkImageLayout to, VkAccessFlags src_access,
                                   VkAccessFlags dst_access, VkPipelineStageFlags src_stage,
                                   VkPipelineStageFlags dst_stage) {
    auto b = vk_struct<VkImageMemoryBarrier>(VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER);
    b.srcAccessMask = src_access;
    b.dstAccessMask = dst_access;
    b.oldLayout = from;
    b.newLayout = to;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdPipelineBarrier(frames_[frame_index_].cmd, src_stage, dst_stage, 0, 0, nullptr, 0, nullptr, 1, &b);
}

bool VulkanRenderer::begin_frame() {
    if (in_frame_) return true;
    if (swapchain_dirty_ || !swapchain_) {
        if (!create_swapchain()) return false;
    }
    Frame& f = frames_[frame_index_];
    vkWaitForFences(device_, 1, &f.done, VK_TRUE, UINT64_MAX);

    VkResult r = vkAcquireNextImageKHR(device_, swapchain_, UINT64_MAX, f.image_acquired, VK_NULL_HANDLE, &image_index_);
    if (r == VK_ERROR_OUT_OF_DATE_KHR) {
        swapchain_dirty_ = true;  // the semaphore was not signalled: the slot stays as it was
        return false;
    }
    if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) {
        std::fprintf(stderr, "[vk] vkAcquireNextImageKHR failed (%d)\n", static_cast<int>(r));
        return false;
    }
    if (r == VK_SUBOPTIMAL_KHR) swapchain_dirty_ = true;  // draw this one, rebuild before the next

    vkResetFences(device_, 1, &f.done);  // only now: a skipped frame must leave the fence signalled
    vkResetCommandPool(device_, f.pool, 0);
    auto bi = vk_struct<VkCommandBufferBeginInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO);
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(f.cmd, &bi);
    image_barrier(images_[image_index_], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, 0,
                  VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                  VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
    clear_color_ = Color{};
    in_frame_ = true;
    rendering_ = false;
    return true;
}

// Rendering starts at the first draw, so a clear() before it becomes the attachment's load clear.
void VulkanRenderer::begin_rendering() {
    if (rendering_) return;
    auto att = vk_struct<VkRenderingAttachmentInfo>(VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO);
    att.imageView = views_[image_index_];
    att.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    att.clearValue.color = {{clear_color_.r, clear_color_.g, clear_color_.b, clear_color_.a}};
    auto ri = vk_struct<VkRenderingInfo>(VK_STRUCTURE_TYPE_RENDERING_INFO);
    ri.renderArea = {{0, 0}, extent_};
    ri.layerCount = 1;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachments = &att;
    VkCommandBuffer cmd = frames_[frame_index_].cmd;
    vkCmdBeginRendering(cmd, &ri);
    VkViewport vp{0, 0, static_cast<float>(extent_.width), static_cast<float>(extent_.height), 0, 1};
    VkRect2D sc{{0, 0}, extent_};
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &sc);
    rendering_ = true;
}

void VulkanRenderer::clear(Color c) {
    if (!in_frame_) return;
    if (!rendering_) {
        clear_color_ = c;
        return;
    }
    VkClearAttachment ca{VK_IMAGE_ASPECT_COLOR_BIT, 0, {}};
    ca.clearValue.color = {{c.r, c.g, c.b, c.a}};
    VkClearRect rect{{{0, 0}, extent_}, 0, 1};
    vkCmdClearAttachments(frames_[frame_index_].cmd, 1, &ca, 1, &rect);
}

void VulkanRenderer::draw_test_triangle(Color c) {
    if (!in_frame_) return;
    begin_rendering();
    // The full-screen triangle scaled down to a right triangle in the middle of the screen.
    TrianglePush push{{c.r, c.g, c.b, c.a}, {0.4f, 0.4f, -0.2f, -0.2f}};
    VkCommandBuffer cmd = frames_[frame_index_].cmd;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, triangle_pipeline_);
    vkCmdPushConstants(cmd, pipeline_layout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                       sizeof push, &push);
    vkCmdDraw(cmd, 3, 1, 0, 0);
}

void VulkanRenderer::end_frame() {
    if (!in_frame_) return;
    Frame& f = frames_[frame_index_];
    begin_rendering();
    if (imgui_ready_) {
        if (ImDrawData* dd = ImGui::GetDrawData(); dd && dd->Valid) ImGui_ImplVulkan_RenderDrawData(dd, f.cmd);
    }
    vkCmdEndRendering(f.cmd);
    image_barrier(images_[image_index_], VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                  VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, 0, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                  VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
    vkEndCommandBuffer(f.cmd);

    VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    auto si = vk_struct<VkSubmitInfo>(VK_STRUCTURE_TYPE_SUBMIT_INFO);
    si.waitSemaphoreCount = 1;
    si.pWaitSemaphores = &f.image_acquired;
    si.pWaitDstStageMask = &wait_stage;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &f.cmd;
    si.signalSemaphoreCount = 1;
    si.pSignalSemaphores = &render_finished_[image_index_];
    if (VkResult r = vkQueueSubmit(queue_, 1, &si, f.done); r != VK_SUCCESS)
        std::fprintf(stderr, "[vk] vkQueueSubmit failed (%d)\n", static_cast<int>(r));

    auto pi = vk_struct<VkPresentInfoKHR>(VK_STRUCTURE_TYPE_PRESENT_INFO_KHR);
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &render_finished_[image_index_];
    pi.swapchainCount = 1;
    pi.pSwapchains = &swapchain_;
    pi.pImageIndices = &image_index_;
    VkResult r = vkQueuePresentKHR(queue_, &pi);
    if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_SUBOPTIMAL_KHR) swapchain_dirty_ = true;
    else if (r != VK_SUCCESS) std::fprintf(stderr, "[vk] vkQueuePresentKHR failed (%d)\n", static_cast<int>(r));

    in_frame_ = false;
    rendering_ = false;
    frame_index_ = (frame_index_ + 1) % kFramesInFlight;
}

bool VulkanRenderer::imgui_init() {
    if (imgui_ready_) return true;
    if (!imgui_pool_) {
        // ImGui's font texture and any texture the debug tools show each take one combined image sampler.
        VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 64};
        auto ci = vk_struct<VkDescriptorPoolCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO);
        ci.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
        ci.maxSets = 64;
        ci.poolSizeCount = 1;
        ci.pPoolSizes = &size;
        if (vkCreateDescriptorPool(device_, &ci, nullptr, &imgui_pool_) != VK_SUCCESS) return false;
    }
    ImGui_ImplVulkan_InitInfo info{};
    info.Instance = instance_;
    info.PhysicalDevice = physical_;
    info.Device = device_;
    info.QueueFamily = queue_family_;
    info.Queue = queue_;
    info.DescriptorPool = imgui_pool_;
    info.MinImageCount = std::max<std::uint32_t>(min_image_count_, 2);
    info.ImageCount = std::max<std::uint32_t>(static_cast<std::uint32_t>(images_.size()), info.MinImageCount);
    info.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
    info.UseDynamicRendering = true;
    info.PipelineRenderingCreateInfo = vk_struct<VkPipelineRenderingCreateInfoKHR>(VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO_KHR);
    info.PipelineRenderingCreateInfo.colorAttachmentCount = 1;
    info.PipelineRenderingCreateInfo.pColorAttachmentFormats = &format_;
    info.CheckVkResultFn = imgui_check;
    imgui_ready_ = ImGui_ImplVulkan_Init(&info);
    return imgui_ready_;
}

void VulkanRenderer::imgui_shutdown() {
    if (!imgui_ready_) return;
    vkDeviceWaitIdle(device_);
    ImGui_ImplVulkan_Shutdown();
    imgui_ready_ = false;
}

void VulkanRenderer::imgui_new_frame() {
    if (imgui_ready_) ImGui_ImplVulkan_NewFrame();
}

}  // namespace

std::unique_ptr<Renderer> create_vulkan_renderer(SDL_Window* window, std::string& error) {
    auto r = std::make_unique<VulkanRenderer>(window);
    if (!r->init(error)) return nullptr;
    return r;
}

}  // namespace rac2::render
