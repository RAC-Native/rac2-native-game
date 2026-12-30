// The Vulkan backend of the renderer: instance, device, swapchain, frames in flight, the test pipeline.
#include "render/vk/vk_renderer.h"
#include <rac/gs_gpu/gs_renderer.h>
#include "render/gpu_select.h"
#include "render/vk/vk_context.h"
#include "render/vk/vk_gpu_timer.h"
#include "render/vk/vk_present_times.h"
#include <rac/profiler/stall_dump.h>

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
#include <map>
#include <mutex>
#include <vector>

#include <rac/texture_packs/vk_memory.h>

namespace rac2::render {
namespace {

// The test pipeline's SPIR-V, compiled by glslc at build time (cmake/spirv.cmake).
const std::uint32_t kTriangleVert[] = {
#include "triangle.vert.spv.inc"
};
const std::uint32_t kTriangleFrag[] = {
#include "triangle.frag.spv.inc"
};
const std::uint32_t kPictureVert[] = {
#include "picture.vert.spv.inc"
};
const std::uint32_t kPictureFrag[] = {
#include "picture.frag.spv.inc"
};

// Two frames in flight: the CPU records frame N+1 while the GPU draws frame N.
constexpr int kFramesInFlight = 2;
constexpr int kGpuSetsPerFrame = 8;  // (draw_gpu_picture's calls in one frame, at most; the pool: 1 + 2 x 8 sets)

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

    void wait_frame(int max_queued) override;
    bool time_shown(double input_ms) override { return timed_input_ = input_ms, wait_for_present_ != nullptr; }
    std::vector<ShownTime> shown_times() override { return present_times_.take(); }
    std::string untimed() const override { return wait_for_present_ != nullptr ? "" : "the driver does not say when a picture is shown (it has no VK_KHR_present_wait)"; }
    bool limits_queue() const override { return wait_for_present_ != nullptr; }
    bool begin_frame() override;
    void clear(Color c) override;
    void draw_picture(const std::uint32_t* rgba, int w, int h, float aspect) override;
    void draw_gpu_picture(const GpuPicture& pic, float aspect) override;
    void draw_test_triangle(Color c) override;
    void end_frame() override;
    void resize(int, int) override { swapchain_dirty_ = true; }
    void set_antialias(int mode) override { aa_mode_ = mode; }
    void set_vsync(bool on) override {
        if (on == vsync_) return;
        vsync_ = on;
        swapchain_dirty_ = true;
    }

    bool imgui_init() override;
    void imgui_shutdown() override;
    void imgui_new_frame() override;

    std::string_view device_name() const override { return device_name_; }
    std::string driver_text() const override;
    Api api() const override { return Api::Vulkan; }

    VkContext context() {
        VkContext c;
        c.instance = instance_;
        c.physical = physical_;
        c.device = device_;
        c.queue_family = queue_family_;
        c.queue = queue_;
        c.queue_mutex = &queue_mutex_;
        c.local_read = local_read_;
        c.anisotropy = anisotropy_;
        c.failure = &failure_;
        return c;
    }
    std::string failure() const override { return failure_.failed() ? failure_.text() : std::string(); }

private:
    GpuFailure failure_;
    int fail_frames_ = 0;  // (testing, RAC2_VK_FAIL)
    void wait_idle() {
        std::lock_guard<std::mutex> lock(queue_mutex_);
        vkDeviceWaitIdle(device_);
    }
    // the picture pipeline's quad over `set`'s w x h image, `aspect` boxed in the frame
    void draw_picture_quad(VkDescriptorSet set, float aspect, int w, int h, float v1 = 1.0f);
    int aa_mode_ = 0;  // set_antialias's
    bool vsync_ = true;  // set_vsync's
    // One frame slot: what frame N needs until the GPU has finished with it.
    struct Frame {
        VkCommandPool pool = VK_NULL_HANDLE;
        VkCommandBuffer cmd = VK_NULL_HANDLE;
        VkSemaphore image_acquired = VK_NULL_HANDLE;
        VkFence done = VK_NULL_HANDLE;  // signalled when the GPU finished the frame's commands
        // the picture's upload (host-visible, mapped while it lives)
        VkBuffer staging = VK_NULL_HANDLE;
        VkDeviceMemory staging_mem = VK_NULL_HANDLE;
        void* staging_ptr = nullptr;
        VkDeviceSize staging_size = 0;
        // draw_gpu_picture's descriptor sets: written again each frame (the frame's fence waited for, none in use);
        // a cache by image view ran out of sets after a few dozen window sizes, and could meet a freed view's handle
        std::array<VkDescriptorSet, kGpuSetsPerFrame> gpu_sets{};
        int gpu_sets_used = 0;
        // the GS's pictures its commands sample, in use until `done`: the GS thread destroys or draws into none of them
        std::vector<std::shared_ptr<const void>> pictures;
    };

    bool create_instance(std::string& error);
    bool pick_device(std::string& error);
    // (pick_device's) the device chosen is the one asked for (RAC2_GPU, the GPU row); its index among the instance's; the devices
    // whose vkCreateDevice failed (a second pick leaves them out)
    bool chose_wanted_ = false;
    int physical_index_ = -1;
    std::vector<bool> excluded_;
    bool create_device(std::string& error);
    bool create_frames(std::string& error);
    bool create_pipeline(std::string& error);
    bool create_picture_pipeline(std::string& error);
    // The picture's image (and the frames' staging buffers) for a w x h picture; false on failure.
    bool ensure_picture(int w, int h);
    void destroy_picture_image();
    std::uint32_t memory_type(std::uint32_t bits, VkMemoryPropertyFlags want) const;
    // (Re)builds the swapchain at the window's current size. False when the size is zero (minimised).
    bool create_swapchain();
    void destroy_swapchain_images();
    // The next frame's slot and image (begin_frame's waits); true at once when wait_frame() took them already.
    bool acquire();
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
    bool local_read_ = false;  // VK_KHR_dynamic_rendering_local_read and its feature enabled
    bool anisotropy_ = false;  // samplerAnisotropy enabled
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
    // VK_KHR_present_id and VK_KHR_present_wait (null: the device has not both): the last present's id, and the last one of the
    // swapchains before this one, which are not waited for; the one whose wait ran out (0: none)
    PFN_vkWaitForPresentKHR wait_for_present_ = nullptr;
    std::uint64_t present_id_ = 0, present_id_before_ = 0, present_stalled_ = 0;
    PresentTimes present_times_;
    double timed_input_ = 0.0;  // (time_shown, for the next present; 0: not timed)

    std::array<Frame, kFramesInFlight> frames_{};
    int frame_index_ = 0;
    std::uint32_t image_index_ = 0;
    bool acquired_ = false;  // (acquire: the slot and the image are this frame's, nothing recorded yet)
    bool in_frame_ = false;
    bool rendering_ = false;  // inside vkCmdBeginRendering
    Color clear_color_{};

    VkPipelineLayout pipeline_layout_ = VK_NULL_HANDLE;
    VkPipeline triangle_pipeline_ = VK_NULL_HANDLE;

    // the game picture
    VkDescriptorSetLayout picture_set_layout_ = VK_NULL_HANDLE;
    VkPipelineLayout picture_layout_ = VK_NULL_HANDLE;
    VkPipeline picture_pipeline_ = VK_NULL_HANDLE;
    VkDescriptorPool picture_pool_ = VK_NULL_HANDLE;
    VkDescriptorSet picture_set_ = VK_NULL_HANDLE;
    VkSampler picture_sampler_ = VK_NULL_HANDLE;
    VkImage picture_image_ = VK_NULL_HANDLE;
    VkDeviceMemory picture_mem_ = VK_NULL_HANDLE;
    VkImageView picture_view_ = VK_NULL_HANDLE;
    int picture_w_ = 0, picture_h_ = 0;
    bool picture_used_ = false;  // its layout: shader-read after the first upload, undefined before

    VkDescriptorPool imgui_pool_ = VK_NULL_HANDLE;
    bool imgui_ready_ = false;

    std::mutex queue_mutex_;

    // the profiler (src/profiler): the frames' GPU time, the device's names and memory
    GpuTimer timer_;
    bool memory_budget_ = false;  // VK_EXT_memory_budget enabled
    static void gpu_info(prof::Resources* r, void* self);
};

VulkanRenderer::~VulkanRenderer() {
    present_times_.stop();
    if (device_) wait_idle();
    imgui_shutdown();
    if (device_) {
        if (imgui_pool_) vkDestroyDescriptorPool(device_, imgui_pool_, nullptr);
        destroy_picture_image();
        if (picture_sampler_) vkDestroySampler(device_, picture_sampler_, nullptr);
        if (picture_pool_) vkDestroyDescriptorPool(device_, picture_pool_, nullptr);
        if (picture_pipeline_) vkDestroyPipeline(device_, picture_pipeline_, nullptr);
        if (picture_layout_) vkDestroyPipelineLayout(device_, picture_layout_, nullptr);
        if (picture_set_layout_) vkDestroyDescriptorSetLayout(device_, picture_set_layout_, nullptr);
        if (triangle_pipeline_) vkDestroyPipeline(device_, triangle_pipeline_, nullptr);
        if (pipeline_layout_) vkDestroyPipelineLayout(device_, pipeline_layout_, nullptr);
        for (Frame& f : frames_) {
            if (f.staging) vkDestroyBuffer(device_, f.staging, nullptr);
            if (f.staging_mem) vkFreeMemory(device_, f.staging_mem, nullptr);
            if (f.done) vkDestroyFence(device_, f.done, nullptr);
            if (f.image_acquired) vkDestroySemaphore(device_, f.image_acquired, nullptr);
            if (f.pool) vkDestroyCommandPool(device_, f.pool, nullptr);
        }
        destroy_swapchain_images();
        if (swapchain_) vkDestroySwapchainKHR(device_, swapchain_, nullptr);
        prof::set_gpu_info(nullptr, nullptr);
        timer_.destroy();
        rac::packs::clear_query(physical_);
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
    if (!create_instance(error) || !pick_device(error)) return false;
    if (!create_device(error)) {
        // the device chosen (RAC2_GPU, the GPU row) failed: Automatic among the others
        if (!chose_wanted_ || physical_index_ < 0) return false;
        std::fprintf(stderr, "[gpu] %s: %s, Automatic instead\n", device_name_.c_str(), error.c_str());
        excluded_[physical_index_] = true;
        physical_ = VK_NULL_HANDLE;
        error.clear();
        if (!pick_device(error) || !create_device(error)) return false;
    }
    if (!create_frames(error)) return false;
    create_swapchain();  // a zero size (window minimised at start) is retried at begin_frame()
    if (!swapchain_) {
        int w = 0, h = 0;
        SDL_GetWindowSizeInPixels(window_, &w, &h);
        if (w > 0 && h > 0) {
            error = "vkCreateSwapchainKHR failed";
            return false;
        }
    }
    return create_pipeline(error) && create_picture_pipeline(error);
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

    // A "portability" driver, not fully conformant, is hidden by the loader unless the instance asks for portability
    // drivers explicitly.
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

// The device: the player's (RAC2_GPU, else Options > Display > GPU: render/gpu_select.h) when it is there and can run the
// renderer, else Automatic -- the best device with Vulkan 1.3, swapchain support and one queue family that both draws and
// presents: a discrete GPU before an integrated one before anything else (software rasterisers). The [gpu] lines say which and why.
bool VulkanRenderer::pick_device(std::string& error) {
    std::uint32_t n = 0;
    vkEnumeratePhysicalDevices(instance_, &n, nullptr);
    std::vector<VkPhysicalDevice> devices(n);
    vkEnumeratePhysicalDevices(instance_, &n, devices.data());
    if (excluded_.size() < n) excluded_.resize(n, false);

    struct Cand {
        std::uint32_t family = 0;
        int score = -1;  // (-1: cannot run the renderer)
        bool khr_dynamic_rendering = false;
        std::string why;  // (why it cannot)
    };
    std::vector<GpuDevice> infos(n);
    std::vector<Cand> cands(n);
    for (std::uint32_t d = 0; d < n; ++d) {
        VkPhysicalDevice pd = devices[d];
        auto idp = vk_struct<VkPhysicalDeviceIDProperties>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES);
        auto p2 = vk_struct<VkPhysicalDeviceProperties2>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2);
        p2.pNext = &idp;
        vkGetPhysicalDeviceProperties2(pd, &p2);
        const VkPhysicalDeviceProperties& props = p2.properties;
        GpuDevice& info = infos[d];
        info.name = props.deviceName;
        info.uuid = gpu_uuid_text(idp.deviceUUID);
        info.type = props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU     ? "discrete"
                    : props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? "integrated"
                    : props.deviceType == VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU    ? "virtual"
                    : props.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU            ? "cpu"
                                                                                 : "other";
        Cand& c = cands[d];
        if (props.apiVersion < VK_API_VERSION_1_3) {
            c.why = "it has no Vulkan 1.3";
            continue;
        }
        std::uint32_t en = 0;
        vkEnumerateDeviceExtensionProperties(pd, nullptr, &en, nullptr);
        std::vector<VkExtensionProperties> exts(en);
        vkEnumerateDeviceExtensionProperties(pd, nullptr, &en, exts.data());
        if (!has_extension(exts, VK_KHR_SWAPCHAIN_EXTENSION_NAME)) {
            c.why = "it has no swapchain";
            continue;
        }
        std::uint32_t qn = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(pd, &qn, nullptr);
        std::vector<VkQueueFamilyProperties> qf(qn);
        vkGetPhysicalDeviceQueueFamilyProperties(pd, &qn, qf.data());
        for (std::uint32_t i = 0; i < qn; ++i) {
            VkBool32 present = VK_FALSE;
            vkGetPhysicalDeviceSurfaceSupportKHR(pd, i, surface_, &present);
            if (!(qf[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) || !present) continue;
            c.family = i;
            c.score = props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU     ? 2
                      : props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 1
                                                                                   : 0;
            c.khr_dynamic_rendering = has_extension(exts, VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME);
            break;
        }
        if (c.score < 0) c.why = "no queue of it can show the window";
        info.usable = c.score >= 0 && !excluded_[d];
        if (c.score >= 0 && excluded_[d]) c.why = "its device could not be made";
    }

    // the device asked for: RAC2_GPU (a part of a name, or a UUID; "auto": Automatic), else the row's (the UUID, then the name)
    std::string want_text;  // (what was asked, for the log)
    int want = -1;
    bool want_absent = false;
    std::string choice_name, choice_uuid;
    gpu_choice(choice_name, choice_uuid);
    if (const char* env = std::getenv("RAC2_GPU"); env != nullptr && *env != '\0') {
        want_text = std::string("RAC2_GPU=") + env;
        if (std::strcmp(env, "auto") != 0) {
            for (std::uint32_t d = 0; d < n && want < 0; ++d)
                if (infos[d].uuid == env) want = static_cast<int>(d);
            for (std::uint32_t d = 0; d < n && want < 0; ++d)
                if (gpu_contains(infos[d].name, env) || gpu_contains(infos[d].uuid, env)) want = static_cast<int>(d);
            want_absent = want < 0;
        }
    } else if (!choice_name.empty() || !choice_uuid.empty()) {
        want_text = "the GPU row's '" + choice_name + "'";
        for (std::uint32_t d = 0; d < n && want < 0; ++d)
            if (!choice_uuid.empty() && infos[d].uuid == choice_uuid) want = static_cast<int>(d);
        for (std::uint32_t d = 0; d < n && want < 0; ++d)
            if (!choice_name.empty() && infos[d].name == choice_name) want = static_cast<int>(d);
        want_absent = want < 0;
    }

    int chosen = -1;
    if (want >= 0 && cands[want].score >= 0 && !excluded_[want]) {
        chosen = want;
    } else {
        for (std::uint32_t d = 0; d < n; ++d)
            if (cands[d].score >= 0 && !excluded_[d] && (chosen < 0 || cands[d].score > cands[chosen].score)) chosen = static_cast<int>(d);
    }
    chose_wanted_ = chosen >= 0 && chosen == want;
    if (chosen >= 0) {
        physical_ = devices[chosen];
        physical_index_ = chosen;
        queue_family_ = cands[chosen].family;
        device_name_ = infos[chosen].name;
        khr_dynamic_rendering_ = cands[chosen].khr_dynamic_rendering;
    }

    {  // the log: every device, the one running, and why
        std::string line;
        for (std::uint32_t d = 0; d < n; ++d)
            line += (d > 0 ? "; " : "") + std::to_string(d) + " " + infos[d].name + " (" + infos[d].type + ", " + infos[d].uuid + ")" +
                    (static_cast<int>(d) == chosen ? " [chosen]" : cands[d].score < 0 ? " [cannot run the renderer]" : "");
        std::fprintf(stderr, "[gpu] Vulkan devices: %s\n", n > 0 ? line.c_str() : "none");
        const char* got = chosen >= 0 ? infos[chosen].name.c_str() : "none";
        if (chose_wanted_)
            std::fprintf(stderr, "[gpu] %s: %s\n", want_text.c_str(), got);
        else if (want_absent)
            std::fprintf(stderr, "[gpu] %s: not found (not connected), Automatic instead: %s\n", want_text.c_str(), got);
        else if (want >= 0)
            std::fprintf(stderr, "[gpu] %s: %s cannot run the renderer (%s), Automatic instead: %s\n", want_text.c_str(), infos[want].name.c_str(),
                         cands[want].why.c_str(), got);
        else
            std::fprintf(stderr, "[gpu] %sAutomatic (the best device that can run the renderer: discrete before integrated): %s\n",
                         want_text.empty() ? "" : (want_text + ": ").c_str(), got);
    }
    gpu_set_devices(infos, chosen);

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
    // A portability driver lists this extension and then must have it enabled by the application:
    // it acknowledges the parts of Vulkan its platform cannot do (the spec requires it whenever it is present).
    if (has_extension(available, "VK_KHR_portability_subset")) exts.push_back("VK_KHR_portability_subset");
    if (khr_dynamic_rendering_) exts.push_back(VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME);
    // (the profiler's GPU memory: the driver's budget for this process and its use)
    memory_budget_ = has_extension(available, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
    if (memory_budget_) exts.push_back(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);

    float priority = 1.0f;
    auto qci = vk_struct<VkDeviceQueueCreateInfo>(VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO);
    qci.queueFamilyIndex = queue_family_;
    qci.queueCount = 1;
    qci.pQueuePriorities = &priority;

    // Dynamic rendering (core in 1.3): no VkRenderPass / VkFramebuffer objects to keep in step with the
    // swapchain.
    auto f13 = vk_struct<VkPhysicalDeviceVulkan13Features>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES);
    f13.dynamicRendering = VK_TRUE;
    f13.synchronization2 = VK_TRUE;  // (the engine's device on this one: vk_gs_facade.cpp)

    // dual-source blending: the GS's blend factors (src/render/vk/vk_gs_device.cpp)
    VkPhysicalDeviceFeatures supported{};
    vkGetPhysicalDeviceFeatures(physical_, &supported);
    VkPhysicalDeviceFeatures features{};
    features.samplerAnisotropy = supported.samplerAnisotropy;
    anisotropy_ = supported.samplerAnisotropy == VK_TRUE;
    features.dualSrcBlend = supported.dualSrcBlend;
    features.vertexPipelineStoresAndAtomics = supported.vertexPipelineStoresAndAtomics;  // (testing: tie_check.vert)
    features.shaderClipDistance = supported.shaderClipDistance;  // (the MRP's native mobys' clipping chunks: mrp_tie.vert)
    features.pipelineStatisticsQuery = supported.pipelineStatisticsQuery;  // (RAC2_GPU_PASSES: the fragments a target's instance shaded)

    // local read (framebuffer fetch): the GS's primitives that sample their own target pixel by pixel (src/render/vk/vk_gs_device.cpp)
    auto lr = vk_struct<VkPhysicalDeviceDynamicRenderingLocalReadFeaturesKHR>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_LOCAL_READ_FEATURES_KHR);
    if (has_extension(available, VK_KHR_DYNAMIC_RENDERING_LOCAL_READ_EXTENSION_NAME) && std::getenv("RAC2_NO_LOCAL_READ") == nullptr) {
        auto f2 = vk_struct<VkPhysicalDeviceFeatures2>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2);
        f2.pNext = &lr;
        vkGetPhysicalDeviceFeatures2(physical_, &f2);
        if (lr.dynamicRenderingLocalRead) {
            exts.push_back(VK_KHR_DYNAMIC_RENDERING_LOCAL_READ_EXTENSION_NAME);
            f13.pNext = &lr;
            local_read_ = true;
        }
    }

    // a present waited for until it is shown (wait_frame)
    auto pid = vk_struct<VkPhysicalDevicePresentIdFeaturesKHR>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_FEATURES_KHR);
    auto pwait = vk_struct<VkPhysicalDevicePresentWaitFeaturesKHR>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_WAIT_FEATURES_KHR);
    bool present_wait = false;
    if (has_extension(available, VK_KHR_PRESENT_ID_EXTENSION_NAME) && has_extension(available, VK_KHR_PRESENT_WAIT_EXTENSION_NAME)) {
        auto f2 = vk_struct<VkPhysicalDeviceFeatures2>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2);
        pid.pNext = &pwait;
        f2.pNext = &pid;
        vkGetPhysicalDeviceFeatures2(physical_, &f2);
        if (pid.presentId && pwait.presentWait) {
            exts.push_back(VK_KHR_PRESENT_ID_EXTENSION_NAME);
            exts.push_back(VK_KHR_PRESENT_WAIT_EXTENSION_NAME);
            pwait.pNext = f13.pNext;
            f13.pNext = &pid;
            present_wait = true;
        }
    }

    auto ci = vk_struct<VkDeviceCreateInfo>(VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO);
    ci.pNext = &f13;
    ci.pEnabledFeatures = &features;
    ci.queueCreateInfoCount = 1;
    ci.pQueueCreateInfos = &qci;
    ci.enabledExtensionCount = static_cast<std::uint32_t>(exts.size());
    ci.ppEnabledExtensionNames = exts.data();
    if (VkResult r = vkCreateDevice(physical_, &ci, nullptr, &device_); r != VK_SUCCESS) {
        error = "vkCreateDevice failed (" + std::to_string(r) + ")";
        return false;
    }
    rac::packs::use_vk_memory(physical_);
    vkGetDeviceQueue(device_, queue_family_, 0, &queue_);
    if (present_wait) wait_for_present_ = reinterpret_cast<PFN_vkWaitForPresentKHR>(vkGetDeviceProcAddr(device_, "vkWaitForPresentKHR"));
    timer_.init(physical_, device_, queue_family_, kFramesInFlight, prof::kGpuWindow);
    prof::set_gpu_info(&VulkanRenderer::gpu_info, this);
    return true;
}

std::string VulkanRenderer::driver_text() const {
    auto drv = vk_struct<VkPhysicalDeviceDriverProperties>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES);
    auto p2 = vk_struct<VkPhysicalDeviceProperties2>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2);
    p2.pNext = &drv;
    vkGetPhysicalDeviceProperties2(physical_, &p2);
    return std::string(drv.driverName) + " " + drv.driverInfo + ", Vulkan " + std::to_string(VK_API_VERSION_MAJOR(p2.properties.apiVersion)) + "." +
           std::to_string(VK_API_VERSION_MINOR(p2.properties.apiVersion));
}

// (the window's thread, when the profiler samples its resources)
void VulkanRenderer::gpu_info(prof::Resources* r, void* self) {
    auto* vk = static_cast<VulkanRenderer*>(self);
    if (r->gpu_name.empty()) {
        r->gpu_name = vk->device_name_;
        r->gpu_driver = vk->driver_text();
    }
    if (!vk->memory_budget_) return;
    auto budget = vk_struct<VkPhysicalDeviceMemoryBudgetPropertiesEXT>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT);
    auto mp = vk_struct<VkPhysicalDeviceMemoryProperties2>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2);
    mp.pNext = &budget;
    vkGetPhysicalDeviceMemoryProperties2(vk->physical_, &mp);
    r->vk_budget = true;
    r->vk_heap_size = r->vk_heap_budget = r->vk_heap_usage = 0;
    for (std::uint32_t h = 0; h < mp.memoryProperties.memoryHeapCount; ++h) {
        if (!(mp.memoryProperties.memoryHeaps[h].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)) continue;
        r->vk_heap_size += mp.memoryProperties.memoryHeaps[h].size;
        r->vk_heap_budget += budget.heapBudget[h];
        r->vk_heap_usage += budget.heapUsage[h];
    }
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
    VkSurfaceCapabilitiesKHR caps{};
    if (failure_.note(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical_, surface_, &caps), "the window's surface")) return false;
    VkExtent2D extent = caps.currentExtent;
    if (extent.width == 0xFFFFFFFFu) {  // the surface takes the swapchain's size: use the window's pixels
        int w = 0, h = 0;
        SDL_GetWindowSizeInPixels(window_, &w, &h);
        extent.width = std::clamp(static_cast<std::uint32_t>(w), caps.minImageExtent.width, caps.maxImageExtent.width);
        extent.height = std::clamp(static_cast<std::uint32_t>(h), caps.minImageExtent.height, caps.maxImageExtent.height);
    }
    if (extent.width == 0 || extent.height == 0) return false;

    wait_idle();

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
    // V-Sync: FIFO (always supported); off: mailbox (no tearing, no wait), else immediate, else FIFO
    ci.presentMode = VK_PRESENT_MODE_FIFO_KHR;
    if (!vsync_) {
        std::uint32_t pn = 0;
        vkGetPhysicalDeviceSurfacePresentModesKHR(physical_, surface_, &pn, nullptr);
        std::vector<VkPresentModeKHR> modes(pn);
        vkGetPhysicalDeviceSurfacePresentModesKHR(physical_, surface_, &pn, modes.data());
        for (VkPresentModeKHR want : {VK_PRESENT_MODE_MAILBOX_KHR, VK_PRESENT_MODE_IMMEDIATE_KHR})
            if (std::find(modes.begin(), modes.end(), want) != modes.end()) {
                ci.presentMode = want;
                break;
            }
    }
    ci.clipped = VK_TRUE;
    ci.oldSwapchain = swapchain_;
    const auto timed = present_times_.hold();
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
    present_id_before_ = present_id_;
    present_stalled_ = 0;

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

// (RAC2_STALL_DUMP) a fence's state, from the dump's thread
static int stall_fence(const void* dev, std::uint64_t fence) {
    const VkResult r = vkGetFenceStatus(static_cast<VkDevice>(const_cast<void*>(dev)), reinterpret_cast<VkFence>(fence));
    return r == VK_SUCCESS ? 1 : r == VK_NOT_READY ? 0 : -1;
}

void VulkanRenderer::wait_frame(int max_queued) {
    if (in_frame_ || acquired_ || failure_.failed()) return;
    // (as many as the swapchain's images or more: the acquire's own wait is the limit)
    if (wait_for_present_ != nullptr && swapchain_ != VK_NULL_HANDLE && !swapchain_dirty_ && max_queued > 0 &&
        static_cast<std::size_t>(max_queued) < images_.size() && present_id_ >= present_id_before_ + static_cast<std::uint64_t>(max_queued)) {
        // Mesa on X11 (its 25.2.8 and 26.2.4) says VK_ERROR_DEVICE_LOST when the time runs out, not VK_TIMEOUT: a timeout here. A device
        // that is lost says so at the next fence, submit or present
        const auto wait = [this](std::uint64_t present, std::uint64_t ns) {
            const VkResult r = wait_for_present_(device_, swapchain_, present, ns);
            return r == VK_ERROR_DEVICE_LOST ? VK_TIMEOUT : r;
        };
        // (a wait that ran out: none until that present is shown)
        if (present_stalled_ != 0 && wait(present_stalled_, 0) == VK_TIMEOUT) {
            acquire();
            return;
        }
        const std::uint64_t id = present_id_ + 1 - static_cast<std::uint64_t>(max_queued);
        rac::stall::Wait sw("a present to be shown (vkWaitForPresentKHR)", id);
        // (at most 100 ms: a window nobody sees may show none)
        const VkResult r = wait(id, 100'000'000);
        present_stalled_ = r == VK_TIMEOUT ? id : 0;
        if (r == VK_ERROR_OUT_OF_DATE_KHR) swapchain_dirty_ = true;
        else if (r != VK_TIMEOUT && r != VK_SUBOPTIMAL_KHR) failure_.note(r, "vkWaitForPresentKHR");
    }
    acquire();
}

bool VulkanRenderer::acquire() {
    if (acquired_) return true;
    if (failure_.failed()) return false;  // (also: a frame whose submit was refused never signals its fence)
    if (swapchain_dirty_ || !swapchain_) {
        if (!create_swapchain()) return false;
    }
    Frame& f = frames_[frame_index_];
    {
        rac::stall::Wait sw("the window's frame fence (arg: the frame)", reinterpret_cast<std::uint64_t>(f.done), static_cast<std::uint64_t>(frame_index_),
                             stall_fence, device_);
        if (failure_.note(vkWaitForFences(device_, 1, &f.done, VK_TRUE, UINT64_MAX), "the window's frame fence")) return false;
    }
    timer_.collect(frame_index_);

    VkResult r;
    {
        rac::stall::Wait sw("the swapchain's next image (vkAcquireNextImageKHR)", reinterpret_cast<std::uint64_t>(swapchain_));
        r = vkAcquireNextImageKHR(device_, swapchain_, UINT64_MAX, f.image_acquired, VK_NULL_HANDLE, &image_index_);
    }
    if (r == VK_ERROR_OUT_OF_DATE_KHR) {
        swapchain_dirty_ = true;  // the semaphore was not signalled: the slot stays as it was
        return false;
    }
    if (failure_.note(r, "vkAcquireNextImageKHR") || (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR)) return false;
    if (r == VK_SUBOPTIMAL_KHR) swapchain_dirty_ = true;  // draw this one, rebuild before the next
    acquired_ = true;
    return true;
}

bool VulkanRenderer::begin_frame() {
    if (in_frame_) return true;
    if (failure_.failed() || !acquire()) return false;
    acquired_ = false;
    Frame& f = frames_[frame_index_];
    vkResetFences(device_, 1, &f.done);  // only now: a skipped frame must leave the fence signalled
    f.gpu_sets_used = 0;
    f.pictures.clear();
    vkResetCommandPool(device_, f.pool, 0);
    auto bi = vk_struct<VkCommandBufferBeginInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO);
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(f.cmd, &bi);
    timer_.begin(f.cmd, frame_index_);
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

std::uint32_t VulkanRenderer::memory_type(std::uint32_t bits, VkMemoryPropertyFlags want) const {
    VkPhysicalDeviceMemoryProperties mp;
    vkGetPhysicalDeviceMemoryProperties(physical_, &mp);
    for (std::uint32_t i = 0; i < mp.memoryTypeCount; ++i)
        if ((bits >> i & 1u) != 0 && (mp.memoryTypes[i].propertyFlags & want) == want) return i;
    return UINT32_MAX;
}

bool VulkanRenderer::create_picture_pipeline(std::string& error) {
    auto module = [&](const std::uint32_t* code, std::size_t bytes) {
        auto ci = vk_struct<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO);
        ci.codeSize = bytes;
        ci.pCode = code;
        VkShaderModule m = VK_NULL_HANDLE;
        vkCreateShaderModule(device_, &ci, nullptr, &m);
        return m;
    };
    VkDescriptorSetLayoutBinding binding{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    auto dl = vk_struct<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
    dl.bindingCount = 1;
    dl.pBindings = &binding;
    if (vkCreateDescriptorSetLayout(device_, &dl, nullptr, &picture_set_layout_) != VK_SUCCESS) {
        error = "picture: descriptor set layout";
        return false;
    }
    VkPushConstantRange push{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 48};
    auto lci = vk_struct<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
    lci.setLayoutCount = 1;
    lci.pSetLayouts = &picture_set_layout_;
    lci.pushConstantRangeCount = 1;
    lci.pPushConstantRanges = &push;
    vkCreatePipelineLayout(device_, &lci, nullptr, &picture_layout_);

    VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 65};  // (1 + draw_gpu_picture's)
    auto pci = vk_struct<VkDescriptorPoolCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO);
    pci.maxSets = 65;
    pci.poolSizeCount = 1;
    pci.pPoolSizes = &size;
    vkCreateDescriptorPool(device_, &pci, nullptr, &picture_pool_);
    auto ai = vk_struct<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO);
    ai.descriptorPool = picture_pool_;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &picture_set_layout_;
    if (vkAllocateDescriptorSets(device_, &ai, &picture_set_) != VK_SUCCESS) {
        error = "picture: descriptor set";
        return false;
    }
    // Linear filtering: the 512 x 448 picture scaled to the window.
    auto sci = vk_struct<VkSamplerCreateInfo>(VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO);
    sci.magFilter = VK_FILTER_LINEAR;
    sci.minFilter = VK_FILTER_LINEAR;
    sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    vkCreateSampler(device_, &sci, nullptr, &picture_sampler_);

    VkShaderModule vert = module(kPictureVert, sizeof kPictureVert);
    VkShaderModule frag = module(kPictureFrag, sizeof kPictureFrag);
    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vert, "main", nullptr};
    stages[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, frag, "main", nullptr};
    auto vertex_input = vk_struct<VkPipelineVertexInputStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO);
    auto assembly = vk_struct<VkPipelineInputAssemblyStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO);
    assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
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
    blend_att.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    auto blend = vk_struct<VkPipelineColorBlendStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO);
    blend.attachmentCount = 1;
    blend.pAttachments = &blend_att;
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
    ci.layout = picture_layout_;
    VkResult r = vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &ci, nullptr, &picture_pipeline_);
    vkDestroyShaderModule(device_, vert, nullptr);
    vkDestroyShaderModule(device_, frag, nullptr);
    if (r != VK_SUCCESS) {
        error = "picture: vkCreateGraphicsPipelines failed (" + std::to_string(r) + ")";
        return false;
    }
    return true;
}

void VulkanRenderer::destroy_picture_image() {
    if (picture_view_) vkDestroyImageView(device_, picture_view_, nullptr);
    if (picture_image_) vkDestroyImage(device_, picture_image_, nullptr);
    if (picture_mem_) vkFreeMemory(device_, picture_mem_, nullptr);
    picture_view_ = VK_NULL_HANDLE;
    picture_image_ = VK_NULL_HANDLE;
    picture_mem_ = VK_NULL_HANDLE;
    picture_w_ = picture_h_ = 0;
    picture_used_ = false;
}

bool VulkanRenderer::ensure_picture(int w, int h) {
    const VkDeviceSize bytes = static_cast<VkDeviceSize>(w) * static_cast<VkDeviceSize>(h) * 4;
    if (w != picture_w_ || h != picture_h_) {
        wait_idle();  // (rare: the game changed its display size)
        destroy_picture_image();
        auto ici = vk_struct<VkImageCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO);
        ici.imageType = VK_IMAGE_TYPE_2D;
        ici.format = VK_FORMAT_R8G8B8A8_UNORM;  // (0xAABBGGRR little-endian: R, G, B, A bytes)
        ici.extent = {static_cast<std::uint32_t>(w), static_cast<std::uint32_t>(h), 1};
        ici.mipLevels = 1;
        ici.arrayLayers = 1;
        ici.samples = VK_SAMPLE_COUNT_1_BIT;
        ici.tiling = VK_IMAGE_TILING_OPTIMAL;
        ici.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        if (vkCreateImage(device_, &ici, nullptr, &picture_image_) != VK_SUCCESS) return false;
        VkMemoryRequirements req;
        vkGetImageMemoryRequirements(device_, picture_image_, &req);
        auto mai = vk_struct<VkMemoryAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO);
        mai.allocationSize = req.size;
        mai.memoryTypeIndex = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (mai.memoryTypeIndex == UINT32_MAX || vkAllocateMemory(device_, &mai, nullptr, &picture_mem_) != VK_SUCCESS) return false;
        vkBindImageMemory(device_, picture_image_, picture_mem_, 0);
        auto vci = vk_struct<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
        vci.image = picture_image_;
        vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vci.format = VK_FORMAT_R8G8B8A8_UNORM;
        vci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCreateImageView(device_, &vci, nullptr, &picture_view_);
        VkDescriptorImageInfo di{picture_sampler_, picture_view_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        auto wr = vk_struct<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
        wr.dstSet = picture_set_;
        wr.descriptorCount = 1;
        wr.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        wr.pImageInfo = &di;
        vkUpdateDescriptorSets(device_, 1, &wr, 0, nullptr);
        picture_w_ = w;
        picture_h_ = h;
    }
    Frame& f = frames_[frame_index_];  // (its fence waited for in begin_frame: its staging buffer is free)
    if (f.staging_size < bytes) {
        if (f.staging) vkDestroyBuffer(device_, f.staging, nullptr);
        if (f.staging_mem) vkFreeMemory(device_, f.staging_mem, nullptr);
        f.staging = VK_NULL_HANDLE;
        f.staging_mem = VK_NULL_HANDLE;
        f.staging_ptr = nullptr;
        f.staging_size = 0;
        auto bci = vk_struct<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO);
        bci.size = bytes;
        bci.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
        bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if (vkCreateBuffer(device_, &bci, nullptr, &f.staging) != VK_SUCCESS) return false;
        VkMemoryRequirements req;
        vkGetBufferMemoryRequirements(device_, f.staging, &req);
        auto mai = vk_struct<VkMemoryAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO);
        mai.allocationSize = req.size;
        mai.memoryTypeIndex = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        if (mai.memoryTypeIndex == UINT32_MAX || vkAllocateMemory(device_, &mai, nullptr, &f.staging_mem) != VK_SUCCESS) return false;
        vkBindBufferMemory(device_, f.staging, f.staging_mem, 0);
        vkMapMemory(device_, f.staging_mem, 0, VK_WHOLE_SIZE, 0, &f.staging_ptr);
        f.staging_size = bytes;
    }
    return true;
}

void VulkanRenderer::draw_picture(const std::uint32_t* rgba, int w, int h, float aspect) {
    if (!in_frame_ || rgba == nullptr || w <= 0 || h <= 0) return;
    if (rendering_) {  // (the upload must go before the rendering: called late, it is dropped)
        std::fprintf(stderr, "[vk] draw_picture after other draws: skipped\n");
        return;
    }
    if (!ensure_picture(w, h)) {
        std::fprintf(stderr, "[vk] the picture's image could not be made\n");
        return;
    }
    Frame& f = frames_[frame_index_];
    std::memcpy(f.staging_ptr, rgba, static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4);
    // the previous frame's reads of the image done before the copy, the copy done before this frame's reads
    image_barrier(picture_image_, picture_used_ ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
                  VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                  VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {static_cast<std::uint32_t>(w), static_cast<std::uint32_t>(h), 1};
    vkCmdCopyBufferToImage(f.cmd, f.staging, picture_image_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    image_barrier(picture_image_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                  VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                  VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    picture_used_ = true;
    draw_picture_quad(picture_set_, aspect, w, h);
}

void VulkanRenderer::draw_gpu_picture(const GpuPicture& pic, float aspect) {
    if (!in_frame_ || pic.handle == nullptr || pic.w <= 0 || pic.h <= 0) return;
    const VkPicture& vp = *static_cast<const VkPicture*>(pic.handle);
    if (vp.view == VK_NULL_HANDLE) return;  // (an image not made yet: nothing to sample)
    Frame& f = frames_[frame_index_];
    if (f.gpu_sets_used >= kGpuSetsPerFrame) {
        std::fprintf(stderr, "[vk] draw_gpu_picture: more than %d pictures in a frame\n", kGpuSetsPerFrame);
        return;
    }
    VkDescriptorSet& set = f.gpu_sets[f.gpu_sets_used];
    if (set == VK_NULL_HANDLE) {
        auto ai = vk_struct<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO);
        ai.descriptorPool = picture_pool_;
        ai.descriptorSetCount = 1;
        ai.pSetLayouts = &picture_set_layout_;
        if (vkAllocateDescriptorSets(device_, &ai, &set) != VK_SUCCESS) {
            set = VK_NULL_HANDLE;
            std::fprintf(stderr, "[vk] draw_gpu_picture: no descriptor set left\n");
            return;
        }
    }
    ++f.gpu_sets_used;
    f.pictures.push_back(pic.hold);
    {
        VkDescriptorImageInfo di{picture_sampler_, vp.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        auto wr = vk_struct<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
        wr.dstSet = set;
        wr.descriptorCount = 1;
        wr.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        wr.pImageInfo = &di;
        vkUpdateDescriptorSets(device_, 1, &wr, 0, nullptr);
    }
    draw_picture_quad(set, aspect, pic.w, pic.h, pic.v1);
}

void VulkanRenderer::draw_picture_quad(VkDescriptorSet set, float aspect, int w, int h, float v1) {
    Frame& f = frames_[frame_index_];
    begin_rendering();
    // the largest `aspect` box in the frame, centred
    const float fw = static_cast<float>(extent_.width), fh = static_cast<float>(extent_.height);
    float sx = 1.0f, sy = 1.0f;
    if (fw / fh > aspect) sx = (fh * aspect) / fw;
    else sy = (fw / aspect) / fh;
    // the vertex shader's placement, then the fragment shader's anti-aliasing: FXAA on, the picture's pixels a screen
    // pixel spans (the larger axis), 1 / the picture's size
    const float span = std::max(static_cast<float>(w) / (sx * fw), static_cast<float>(h) / (sy * fh));
    // (v1: the picture the image's top rows -- the texel's height the image's, the samples kept above the picture's last row's centre)
    const float th = v1 / static_cast<float>(h);
    const float push[12] = {sx, sy, 0.0f, 0.0f, aa_mode_ != 0 ? 1.0f : 0.0f, span, 1.0f / static_cast<float>(w), th, v1, v1 - 0.5f * th, 0.0f, 0.0f};
    VkCommandBuffer cmd = f.cmd;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, picture_pipeline_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, picture_layout_, 0, 1, &set, 0, nullptr);
    vkCmdPushConstants(cmd, picture_layout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof push, push);
    vkCmdDraw(cmd, 4, 1, 0, 0);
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
    timer_.end(f.cmd, frame_index_);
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
    rac::stall::Wait sw("the Vulkan queue's lock, then the window's submit and present", reinterpret_cast<std::uint64_t>(&queue_mutex_),
                         static_cast<std::uint64_t>(frame_index_));
    std::unique_lock<std::mutex> lock(queue_mutex_);
    rac::stall::submit("the window's frame", reinterpret_cast<std::uint64_t>(queue_), reinterpret_cast<std::uint64_t>(f.done),
                        static_cast<std::uint64_t>(frame_index_));
    in_frame_ = false;
    rendering_ = false;
    frame_index_ = (frame_index_ + 1) % kFramesInFlight;
    if (failure_.note(vkQueueSubmit(queue_, 1, &si, f.done), "the window's vkQueueSubmit")) return;  // (nothing to present)
    // (testing) RAC2_VK_FAIL=lost: the device taken as lost at the 120th frame (rac-engine's RAC1_VK_FAIL / RAC3_VK_FAIL)
    static const char* const fail = std::getenv("RAC2_VK_FAIL");
    if (fail != nullptr && std::strcmp(fail, "lost") == 0 && ++fail_frames_ == 120) failure_.note(VK_ERROR_DEVICE_LOST, "RAC2_VK_FAIL=lost, a test");

    auto pi = vk_struct<VkPresentInfoKHR>(VK_STRUCTURE_TYPE_PRESENT_INFO_KHR);
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &render_finished_[image_index_];
    pi.swapchainCount = 1;
    pi.pSwapchains = &swapchain_;
    pi.pImageIndices = &image_index_;
    const std::uint64_t id = present_id_ + 1;
    auto pids = vk_struct<VkPresentIdKHR>(VK_STRUCTURE_TYPE_PRESENT_ID_KHR);
    pids.swapchainCount = 1;
    pids.pPresentIds = &id;
    if (wait_for_present_ != nullptr) pi.pNext = &pids;
    const double at = timed_input_ > 0.0 ? PresentTimes::now() : 0.0;
    VkResult r = vkQueuePresentKHR(queue_, &pi);
    lock.unlock();
    if (r == VK_SUCCESS || r == VK_SUBOPTIMAL_KHR) {
        present_id_ = id;
        if (timed_input_ > 0.0 && wait_for_present_ != nullptr) present_times_.presented(device_, wait_for_present_, swapchain_, id, timed_input_, at);
    }
    timed_input_ = 0.0;
    if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_SUBOPTIMAL_KHR) swapchain_dirty_ = true;
    else failure_.note(r, "vkQueuePresentKHR");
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
    if (imgui_ready_) {
        std::lock_guard<std::mutex> lock(queue_mutex_);  // (its first call uploads the font: a submit)
        ImGui_ImplVulkan_NewFrame();
    }
}

}  // namespace

bool vulkan_context(Renderer& renderer, VkContext& out) {
    auto* vk = dynamic_cast<VulkanRenderer*>(&renderer);
    if (vk == nullptr) return false;
    out = vk->context();
    return true;
}

std::unique_ptr<Renderer> create_vulkan_renderer(SDL_Window* window, std::string& error) {
    auto r = std::make_unique<VulkanRenderer>(window);
    if (!r->init(error)) return nullptr;
    return r;
}

}  // namespace rac2::render
