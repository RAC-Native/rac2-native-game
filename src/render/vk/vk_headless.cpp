// The Vulkan GS without a window (rac2-boot RAC2_GPU_GS=1): its own instance and device, nothing presented. Tests
// draw the game's frames on the GPU this way while the screen is locked or the window hidden (a window that cannot
// present stalls its drawing).
#include "render/gs_renderer.h"
#include "render/vk/vk_context.h"
#include "render/gpu_select.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <vector>

#include <rac/texture_packs/vk_memory.h>

namespace rac2::render {

std::unique_ptr<GsRenderer> create_vulkan_gs(const VkContext& c, std::string& error);  // (vk_gs_device.cpp)

namespace {

bool has_ext(const std::vector<VkExtensionProperties>& v, const char* name) {
    for (const auto& e : v)
        if (std::strcmp(e.extensionName, name) == 0) return true;
    return false;
}

class HeadlessGs final : public GsRenderer {
public:
    ~HeadlessGs() override {
        gs_.reset();
        rac::packs::clear_query(c_.physical);
        if (c_.device != VK_NULL_HANDLE) vkDestroyDevice(c_.device, nullptr);
        if (c_.instance != VK_NULL_HANDLE) vkDestroyInstance(c_.instance, nullptr);
    }

    bool init(std::string& error) {
        std::uint32_t n = 0;
        vkEnumerateInstanceExtensionProperties(nullptr, &n, nullptr);
        std::vector<VkExtensionProperties> avail(n);
        vkEnumerateInstanceExtensionProperties(nullptr, &n, avail.data());
        std::vector<const char*> exts;
        VkInstanceCreateFlags flags = 0;
        if (has_ext(avail, VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME)) {  // (a portability driver: not fully conformant)
            exts.push_back(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
            flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
        }
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.pApplicationName = "rac2-boot";
        app.apiVersion = VK_API_VERSION_1_3;
        VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        ici.flags = flags;
        ici.pApplicationInfo = &app;
        ici.enabledExtensionCount = static_cast<std::uint32_t>(exts.size());
        ici.ppEnabledExtensionNames = exts.data();
        if (vkCreateInstance(&ici, nullptr, &c_.instance) != VK_SUCCESS) {
            error = "vkCreateInstance failed";
            return false;
        }
        std::uint32_t pn = 0;
        vkEnumeratePhysicalDevices(c_.instance, &pn, nullptr);
        std::vector<VkPhysicalDevice> pds(pn);
        vkEnumeratePhysicalDevices(c_.instance, &pn, pds.data());
        // (the window's order, vk_renderer.cpp pick_device: a discrete GPU, an integrated one, the rest)
        std::stable_sort(pds.begin(), pds.end(), [](VkPhysicalDevice a, VkPhysicalDevice b) {
            const auto rank = [](VkPhysicalDevice pd) {
                VkPhysicalDeviceProperties p;
                vkGetPhysicalDeviceProperties(pd, &p);
                return p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 0 : p.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 1 : 2;
            };
            return rank(a) < rank(b);
        });
        // RAC2_GPU=<part of a name, or a UUID> (render/gpu_select.h): the first such device with Vulkan 1.3; none, or "auto": the first
        // of that order
        const char* want = std::getenv("RAC2_GPU");
        if (want != nullptr && (*want == '\0' || std::strcmp(want, "auto") == 0)) want = nullptr;
        for (int pass = want != nullptr ? 0 : 1; pass < 2 && c_.physical == VK_NULL_HANDLE; ++pass)
        for (VkPhysicalDevice pd : pds) {
            VkPhysicalDeviceIDProperties idp{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES, nullptr, {}, {}, {}, 0, VK_FALSE};
            VkPhysicalDeviceProperties2 p2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &idp, {}};
            vkGetPhysicalDeviceProperties2(pd, &p2);
            const VkPhysicalDeviceProperties& props = p2.properties;
            if (props.apiVersion < VK_API_VERSION_1_3) continue;
            if (pass == 0 && !gpu_contains(props.deviceName, want) && !gpu_contains(gpu_uuid_text(idp.deviceUUID), want)) continue;
            std::uint32_t qn = 0;
            vkGetPhysicalDeviceQueueFamilyProperties(pd, &qn, nullptr);
            std::vector<VkQueueFamilyProperties> qf(qn);
            vkGetPhysicalDeviceQueueFamilyProperties(pd, &qn, qf.data());
            for (std::uint32_t i = 0; i < qn; ++i)
                if (qf[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) {
                    c_.physical = pd;
                    c_.queue_family = i;
                    break;
                }
            if (c_.physical != VK_NULL_HANDLE) break;
        }
        if (c_.physical != VK_NULL_HANDLE) {
            VkPhysicalDeviceIDProperties idp{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES, nullptr, {}, {}, {}, 0, VK_FALSE};
            VkPhysicalDeviceProperties2 p2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &idp, {}};
            vkGetPhysicalDeviceProperties2(c_.physical, &p2);
            const char* name = p2.properties.deviceName;
            if (want == nullptr)
                std::fprintf(stderr, "[gpu] rac2-boot: %s (Automatic)\n", name);
            else if (gpu_contains(name, want) || gpu_contains(gpu_uuid_text(idp.deviceUUID), want))
                std::fprintf(stderr, "[gpu] rac2-boot: RAC2_GPU=%s: %s\n", want, name);
            else
                std::fprintf(stderr, "[gpu] rac2-boot: RAC2_GPU=%s: not found, Automatic instead: %s\n", want, name);
        }
        if (c_.physical == VK_NULL_HANDLE) {
            error = "no Vulkan 1.3 GPU";
            return false;
        }
        std::uint32_t en = 0;
        vkEnumerateDeviceExtensionProperties(c_.physical, nullptr, &en, nullptr);
        std::vector<VkExtensionProperties> davail(en);
        vkEnumerateDeviceExtensionProperties(c_.physical, nullptr, &en, davail.data());
        std::vector<const char*> dexts;
        if (has_ext(davail, "VK_KHR_portability_subset")) dexts.push_back("VK_KHR_portability_subset");
        // (the same features as the window's renderer: vk_renderer.cpp)
        VkPhysicalDeviceVulkan13Features f13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
        f13.dynamicRendering = VK_TRUE;
        f13.synchronization2 = VK_TRUE;  // (the engine's device on this one: vk_gs_facade.cpp)
        VkPhysicalDeviceFeatures supported{};
        vkGetPhysicalDeviceFeatures(c_.physical, &supported);
        VkPhysicalDeviceFeatures features{};
        features.samplerAnisotropy = supported.samplerAnisotropy;
        c_.anisotropy = supported.samplerAnisotropy == VK_TRUE;
        features.dualSrcBlend = supported.dualSrcBlend;
        features.vertexPipelineStoresAndAtomics = supported.vertexPipelineStoresAndAtomics;  // (testing: tie_check.vert)
        features.shaderClipDistance = supported.shaderClipDistance;  // (the MRP's native mobys' clipping chunks: mrp_tie.vert)
        features.pipelineStatisticsQuery = supported.pipelineStatisticsQuery;  // (RAC2_GPU_PASSES: the fragments a target's instance shaded)
        VkPhysicalDeviceDynamicRenderingLocalReadFeaturesKHR lr{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_LOCAL_READ_FEATURES_KHR};
        if (has_ext(davail, VK_KHR_DYNAMIC_RENDERING_LOCAL_READ_EXTENSION_NAME) && std::getenv("RAC2_NO_LOCAL_READ") == nullptr) {
            VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
            f2.pNext = &lr;
            vkGetPhysicalDeviceFeatures2(c_.physical, &f2);
            if (lr.dynamicRenderingLocalRead) {
                dexts.push_back(VK_KHR_DYNAMIC_RENDERING_LOCAL_READ_EXTENSION_NAME);
                f13.pNext = &lr;
                c_.local_read = true;
            }
        }
        float priority = 1.0f;
        VkDeviceQueueCreateInfo qci{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        qci.queueFamilyIndex = c_.queue_family;
        qci.queueCount = 1;
        qci.pQueuePriorities = &priority;
        VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        dci.pNext = &f13;
        dci.pEnabledFeatures = &features;
        dci.queueCreateInfoCount = 1;
        dci.pQueueCreateInfos = &qci;
        dci.enabledExtensionCount = static_cast<std::uint32_t>(dexts.size());
        dci.ppEnabledExtensionNames = dexts.data();
        if (vkCreateDevice(c_.physical, &dci, nullptr, &c_.device) != VK_SUCCESS) {
            error = "vkCreateDevice failed";
            return false;
        }
        rac::packs::use_vk_memory(c_.physical);
        vkGetDeviceQueue(c_.device, c_.queue_family, 0, &c_.queue);
        c_.queue_mutex = &queue_mutex_;
        gs_ = create_vulkan_gs(c_, error);
        return gs_ != nullptr;
    }

    void draw(rac::gs::Gs& gs, const gs::Primitive& p) override { gs_->draw(gs, p); }
    void upload(rac::gs::Gs& gs, uint32_t bp, uint32_t bw, uint32_t psm, uint32_t x, uint32_t y, uint32_t w, uint32_t h) override {
        gs_->upload(gs, bp, bw, psm, x, y, w, h);
    }
    void upload_bytes(rac::gs::Gs& gs, uint32_t lo, const uint8_t* p, uint32_t n) override { gs_->upload_bytes(gs, lo, p, n); }
    bool frame_texture(uint32_t tpsm, uint32_t fpsm) const override { return gs_->frame_texture(tpsm, fpsm); }
    void store(rac::gs::Gs& gs, uint32_t bp, uint32_t bw, uint32_t psm) override { gs_->store(gs, bp, bw, psm); }
    void vsync(rac::gs::Gs& gs, const gs::Pcrtc& crtc) override { gs_->vsync(gs, crtc); }
    void vsync_capture(rac::gs::Gs& gs, const gs::Pcrtc& crtc, rac::gs::TexImage* out) override { gs_->vsync_capture(gs, crtc, out); }
    void sync_all(rac::gs::Gs& gs) override { gs_->sync_all(gs); }
    bool picture(GpuPicture& out) override { return gs_->picture(out); }
    void set_scale(int n) override { gs_->set_scale(n); }
    void set_output_size(int w, int h) override { gs_->set_output_size(w, h); }
    void set_render_scale(float pc) override { gs_->set_render_scale(pc); }
    void set_full_textures(bool on) override { gs_->set_full_textures(on); }
    void set_ambient_occlusion(int mode, int intensity) override { gs_->set_ambient_occlusion(mode, intensity); }
    void set_sun_rays(int level) override { gs_->set_sun_rays(level); }
    void set_sun_shadows(int level) override { gs_->set_sun_shadows(level); }

private:
    VkContext c_;
    std::mutex queue_mutex_;
    std::unique_ptr<GsRenderer> gs_;
};

}  // namespace

std::unique_ptr<GsRenderer> create_headless_vulkan_gs(std::string& error) {
    auto gs = std::make_unique<HeadlessGs>();
    if (!gs->init(error)) return nullptr;
    return gs;
}

}  // namespace rac2::render
