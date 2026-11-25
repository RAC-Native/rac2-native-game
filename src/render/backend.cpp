// The renderer's backend (src/render/backend.h).
#include "render/backend.h"
#include "render/gpu_select.h"

#if RAC2_HAVE_VULKAN
#include "render/vk/vk_renderer.h"
#endif
#ifdef __APPLE__
#include "render/metal/metal_renderer.h"
#endif

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>

namespace rac2::render {

namespace {
std::string g_gpu_name, g_gpu_uuid;  // (set_gpu_choice's)
std::vector<GpuDevice> g_gpus;       // (gpu_set_devices')
int g_gpu_running = -1;
}  // namespace

void set_gpu_choice(const std::string& name, const std::string& uuid) {
    g_gpu_name = name;
    g_gpu_uuid = uuid;
}
void gpu_choice(std::string& name, std::string& uuid) {
    name = g_gpu_name;
    uuid = g_gpu_uuid;
}
void gpu_set_devices(std::vector<GpuDevice> devices, int running) {
    g_gpus = std::move(devices);
    g_gpu_running = running;
}
const std::vector<GpuDevice>& gpu_devices() { return g_gpus; }
int gpu_running() { return g_gpu_running; }

Api default_api() {
#ifdef __APPLE__
    return Api::Metal;
#else
    return Api::Vulkan;
#endif
}

Api choose_api() {
    const char* v = std::getenv("RAC2_RENDERER");
    if (v == nullptr || *v == 0) return default_api();
    // (RAC2_RENDERER=mrp / replica choose the frame, not the API: the GS's MRP frame or its replica, docs/mrp-frame.md --
    // drawn by this build's API)
    if (std::strcmp(v, "mrp") == 0 || std::strcmp(v, "replica") == 0) return default_api();
#if RAC2_HAVE_VULKAN
    if (std::strcmp(v, "vulkan") == 0) return Api::Vulkan;
#endif
#ifdef __APPLE__
    if (std::strcmp(v, "metal") == 0) return Api::Metal;
#endif
    std::fprintf(stderr, "rac2-native: RAC2_RENDERER=%s is not a renderer of this build (%s): %s draws\n", v,
#if defined(__APPLE__)
                 "metal",
#else
                 "vulkan",
#endif
                 api_name(default_api()));
    return default_api();
}

const char* api_name(Api api) { return api == Api::Metal ? "Metal" : "Vulkan"; }

SDL_WindowFlags window_flags(Api api) { return api == Api::Metal ? SDL_WINDOW_METAL : SDL_WINDOW_VULKAN; }

std::unique_ptr<Renderer> create_renderer(Api api, SDL_Window* window, std::string& error) {
#ifdef __APPLE__
    if (api == Api::Metal) return create_metal_renderer(window, error);
#endif
#if RAC2_HAVE_VULKAN
    if (api == Api::Vulkan) return create_vulkan_renderer(window, error);
#endif
    (void)api;
    (void)window;
    error = "this build has no such renderer";
    return nullptr;
}

}  // namespace rac2::render
