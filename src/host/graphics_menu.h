// The graphics settings as two pages of the game's own pause menu, Options > Display and Options > Graphics
// (runtime/recomp/rc_menu.h: the entries, the pages, how the game draws them). Graphics holds the switch Original /
// Enhanced, a preset and the additions (rac1-native's Graphics page). Its rows set the renderer (at the next start), the window (full screen, the
// monitor, its size, V-Sync, the frame-rate cap), the picture (the render resolution, the aspect ratio and fit, the
// anti-aliasing, the HUD, the texture detail) and the vibration: rac1-native's Graphics page's display rows. The rows are a table (graphics_menu.cpp kOptions): a Settings
// field and its values (or a function's: the monitors are the host's).
//
// The game's thread reads the rows and steps them; the host's applies the steps to the settings once a frame (sync),
// and the caller applies and saves them as for any other change.
#pragma once

#include "host/settings.h"
#include "render/gpu_select.h"

#include <chrono>
#include <initializer_list>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include <runtime/recomp/rc_menu.h>

namespace rac2::host {

class GraphicsMenu {
public:
    explicit GraphicsMenu(Settings& settings);

    // The pages shown in the game's menu (rc::menu_set_pages), with `more` after them, then Language and Advanced, then `last`, before the game runs.
    void attach(std::initializer_list<const rc::MenuPage*> more = {}, const rc::MenuPage* last = nullptr);

    // (host thread, once a frame) The player's changes applied to the settings: true when one changed (the caller
    // applies and saves them). The settings as they are now, and the displays' names (the Monitor row's values), go to
    // the game's thread.
    bool sync(std::vector<std::string> monitors, float picture_aspect = 0.0f);

    // (host thread, once, after the renderer's start) the GPU row's values: Automatic, then the devices that can run the renderer
    // (render::gpu_devices()), and the saved choice placed among them. The row's value at the start is kept: another one
    // shows "GPU (next start)", as it applies from the next start only.
    void set_gpus(const std::vector<render::GpuDevice>& devices);
    // (the same) the graphics API that draws (Settings::graphics_api's values): the Renderer row names it when it is not the chosen
    // one ("DirectX 12 (Vulkan)": it could not start)
    void set_running_api(int api);

    // a GPU row's value: its text, and the device's full name and UUID (empty: Automatic)
    struct GpuValue {
        std::string label, name, uuid;
    };
    // the rows' values that are not the settings' own (the rows' text functions)
    struct Lists {
        std::vector<std::string> monitors;
        std::vector<GpuValue> gpus{GpuValue{"Automatic", {}, {}}};
        float aspect = 0.0f;  // (the picture's shape, sync's: the HUD row offers the widths narrower than it; 0: all)
        int gpu_start = 0;  // (the GPU row's value when the game started)
        int video_driver_start = 0;  // (the Video Driver row's)
        int api_start = 0, api_running = 0;  // (the Renderer row's, and the API that draws)
        bool marked = false;  // (a level has lights or materials: Surface Detail and Placed Lights are shown)
    };

private:
    template <int P>
    static void row_fn(void* self, int i, std::string& name, std::string& value);
    template <int P>
    static void step_fn(void* self, int i, int dir);
    template <int P>
    static int count_fn(void* self);

    struct Step {
        int page, row, dir;
    };
    Settings& settings_;
    rc::MenuPage pages_[4]{};  // Display, Graphics, Language, Advanced
    std::mutex m_;
    Settings shown_;  // (the game's thread's copy, sync's)
    Lists lists_;  // (the monitors: sync's; the GPUs: set_gpus')
    std::chrono::steady_clock::time_point marked_at_{};  // (when Lists::marked was last read)
    std::vector<Step> steps_;  // the player's, for sync
};

}  // namespace rac2::host
