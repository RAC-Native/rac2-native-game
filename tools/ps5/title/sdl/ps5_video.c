// tools/ps5/title/sdl/ps5_video.c: SDL's video driver for a PS5 title, by SDL's own place for one (SDL_VIDEO_DRIVER_PRIVATE):
// one window as large as the display, and Vulkan by the driver linked into the program (RADV: VK_KHR_display over VideoOut).
#include "SDL_internal.h"

#include "events/SDL_keyboard_c.h"
#include "events/SDL_windowevents_c.h"
#include "video/SDL_sysvideo.h"
#include "video/SDL_vulkan_internal.h"

#include "ps5_sdl.h"

#ifndef RAC_PS5_WIDTH  // (rac-engine's tools/ps5/fake: a small one, drawn by the CPU)
#define RAC_PS5_WIDTH 3840
#define RAC_PS5_HEIGHT 2160
#endif
enum { kWidth = RAC_PS5_WIDTH, kHeight = RAC_PS5_HEIGHT };  // (what VideoOut takes; the console scales it to the display's own)

extern VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vk_icdGetInstanceProcAddr(VkInstance instance, const char *name);

static bool video_init(SDL_VideoDevice *_this)
{
    SDL_DisplayMode mode;
    SDL_zero(mode);
    mode.format = SDL_PIXELFORMAT_XRGB8888;
    mode.w = kWidth;
    mode.h = kHeight;
    mode.refresh_rate_numerator = 60000;
    mode.refresh_rate_denominator = 1001;
    return SDL_AddBasicVideoDisplay(&mode) != 0;
}

static void video_quit(SDL_VideoDevice *_this)
{
    ps5_pads_quit();
}

static void fill_display(SDL_Window *window)
{
    SDL_SendWindowEvent(window, SDL_EVENT_WINDOW_MOVED, 0, 0);
    SDL_SendWindowEvent(window, SDL_EVENT_WINDOW_RESIZED, kWidth, kHeight);
}

static bool create_window(SDL_VideoDevice *_this, SDL_Window *window, SDL_PropertiesID props)
{
    window->x = window->y = 0;
    window->w = kWidth;
    window->h = kHeight;
    window->windowed.x = window->windowed.y = window->floating.x = window->floating.y = 0;
    window->windowed.w = window->floating.w = kWidth;
    window->windowed.h = window->floating.h = kHeight;
    SDL_SetKeyboardFocus(window);
    return true;
}

static void set_window_size(SDL_VideoDevice *_this, SDL_Window *window)
{
    fill_display(window);
}

static bool set_window_position(SDL_VideoDevice *_this, SDL_Window *window)
{
    fill_display(window);
    return true;
}

static SDL_FullscreenResult set_fullscreen(SDL_VideoDevice *_this, SDL_Window *window, SDL_VideoDisplay *display, SDL_FullscreenOp op)
{
    return SDL_FULLSCREEN_SUCCEEDED;  // (it always fills the display)
}

static void pump_events(SDL_VideoDevice *_this)
{
    if (SDL_WasInit(SDL_INIT_GAMEPAD | SDL_INIT_JOYSTICK)) {
        ps5_pads_poll();
    }
}

static bool vulkan_load(SDL_VideoDevice *_this, const char *path)
{
    _this->vulkan_config.vkGetInstanceProcAddr = (SDL_FunctionPointer)vk_icdGetInstanceProcAddr;
    _this->vulkan_config.vkEnumerateInstanceExtensionProperties =
        (SDL_FunctionPointer)vk_icdGetInstanceProcAddr(VK_NULL_HANDLE, "vkEnumerateInstanceExtensionProperties");
    SDL_strlcpy(_this->vulkan_config.loader_path, "linked", sizeof(_this->vulkan_config.loader_path));
    return _this->vulkan_config.vkEnumerateInstanceExtensionProperties != NULL || SDL_SetError("the Vulkan driver gives no entry points");
}

static void vulkan_unload(SDL_VideoDevice *_this)
{
    _this->vulkan_config.vkGetInstanceProcAddr = NULL;
    _this->vulkan_config.vkEnumerateInstanceExtensionProperties = NULL;
}

static char const *const *vulkan_extensions(SDL_VideoDevice *_this, Uint32 *count)
{
    static const char *const kNames[] = { VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_DISPLAY_EXTENSION_NAME };
    *count = SDL_arraysize(kNames);
    return kNames;
}

#define GET(instance, name) PFN_##name name = (PFN_##name)vk_icdGetInstanceProcAddr(instance, #name)

static bool vulkan_surface(SDL_VideoDevice *_this, SDL_Window *window, VkInstance instance, const struct VkAllocationCallbacks *allocator,
                           VkSurfaceKHR *surface)
{
    GET(instance, vkEnumeratePhysicalDevices);
    GET(instance, vkGetPhysicalDeviceDisplayPropertiesKHR);
    GET(instance, vkGetDisplayModePropertiesKHR);
    GET(instance, vkCreateDisplayPlaneSurfaceKHR);
    if (!vkEnumeratePhysicalDevices || !vkGetPhysicalDeviceDisplayPropertiesKHR || !vkGetDisplayModePropertiesKHR || !vkCreateDisplayPlaneSurfaceKHR) {
        return SDL_SetError("the Vulkan driver has no VK_KHR_display");
    }
    VkPhysicalDevice gpu = VK_NULL_HANDLE;
    uint32_t n = 1;
    if (vkEnumeratePhysicalDevices(instance, &n, &gpu) < 0 || n == 0) {
        return SDL_SetError("no Vulkan device");
    }
    VkDisplayPropertiesKHR display;
    n = 1;
    if (vkGetPhysicalDeviceDisplayPropertiesKHR(gpu, &n, &display) < 0 || n == 0) {
        return SDL_SetError("no display");
    }
    VkDisplayModePropertiesKHR modes[16];
    n = SDL_arraysize(modes);
    if (vkGetDisplayModePropertiesKHR(gpu, display.display, &n, modes) < 0 || n == 0) {
        return SDL_SetError("no display mode");
    }
    // (the game's pace is 59.94 Hz: the mode nearest to it, where a console offers 119.88 Hz too)
    uint32_t best = 0;
    for (uint32_t i = 0; i < n; ++i) {
        SDL_Log("[ps5] display mode %ux%u at %u mHz", modes[i].parameters.visibleRegion.width, modes[i].parameters.visibleRegion.height,
                modes[i].parameters.refreshRate);
        if (SDL_abs((int)modes[i].parameters.refreshRate - 59940) < SDL_abs((int)modes[best].parameters.refreshRate - 59940)) {
            best = i;
        }
    }
    const VkDisplaySurfaceCreateInfoKHR info = {
        .sType = VK_STRUCTURE_TYPE_DISPLAY_SURFACE_CREATE_INFO_KHR,
        .displayMode = modes[best].displayMode,
        .transform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR,
        .globalAlpha = 1.0f,
        .alphaMode = VK_DISPLAY_PLANE_ALPHA_OPAQUE_BIT_KHR,
        .imageExtent = modes[best].parameters.visibleRegion,
    };
    const VkResult r = vkCreateDisplayPlaneSurfaceKHR(instance, &info, allocator, surface);
    return r == VK_SUCCESS || SDL_SetError("vkCreateDisplayPlaneSurfaceKHR: %s", SDL_Vulkan_GetResultString(r));
}

static void vulkan_destroy_surface(SDL_VideoDevice *_this, VkInstance instance, VkSurfaceKHR surface, const struct VkAllocationCallbacks *allocator)
{
    GET(instance, vkDestroySurfaceKHR);
    if (vkDestroySurfaceKHR) {
        vkDestroySurfaceKHR(instance, surface, allocator);
    }
}

static bool vulkan_presents(SDL_VideoDevice *_this, VkInstance instance, VkPhysicalDevice gpu, Uint32 family)
{
    return family == 0;  // (the graphics queues' family, the driver's first)
}

static void delete_device(SDL_VideoDevice *device)
{
    SDL_free(device);
}

static SDL_VideoDevice *create_device(void)
{
    SDL_VideoDevice *d = (SDL_VideoDevice *)SDL_calloc(1, sizeof(*d));
    if (!d) {
        return NULL;
    }
    d->VideoInit = video_init;
    d->VideoQuit = video_quit;
    d->CreateSDLWindow = create_window;
    d->SetWindowSize = set_window_size;
    d->SetWindowPosition = set_window_position;
    d->SetWindowFullscreen = set_fullscreen;
    d->PumpEvents = pump_events;
    d->Vulkan_LoadLibrary = vulkan_load;
    d->Vulkan_UnloadLibrary = vulkan_unload;
    d->Vulkan_GetInstanceExtensions = vulkan_extensions;
    d->Vulkan_CreateSurface = vulkan_surface;
    d->Vulkan_DestroySurface = vulkan_destroy_surface;
    d->Vulkan_GetPresentationSupport = vulkan_presents;
    d->free = delete_device;
    return d;
}

VideoBootStrap PRIVATE_bootstrap = { "ps5", "PS5 VideoOut (Vulkan)", create_device, NULL, false };
