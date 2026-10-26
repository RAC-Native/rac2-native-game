// The graphics settings as a page of the game's own pause menu: Options > Graphics (runtime/recomp/rc_menu.h: the
// entry, the page, how the game draws it). Its rows set the renderer (at the next start), the window (full screen, the
// monitor, its size, V-Sync, the frame-rate cap), the picture (the render resolution, the aspect ratio and fit, the
// anti-aliasing, the HUD, the texture detail) and the vibration: rac1-native's Graphics page's display rows. The rows are a table (graphics_menu.cpp kOptions): a Settings
// field and its values (or a function's: the monitors are the host's).
//
// The game's thread reads the rows and steps them; the host's applies the steps to the settings once a frame (sync),
// and the caller applies and saves them as for any other change.
#pragma once

#include "host/settings.h"

#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include <runtime/recomp/rc_menu.h>

namespace rac2::host {

class GraphicsMenu {
public:
    explicit GraphicsMenu(Settings& settings);

    // The page shown in the game's menu (rc::menu_set_page), before the game runs.
    void attach();

    // (host thread, once a frame) The player's changes applied to the settings: true when one changed (the caller
    // applies and saves them). The settings as they are now, and the displays' names (the Monitor row's values), go to
    // the game's thread.
    bool sync(std::vector<std::string> monitors);

private:
    static void row_fn(void* self, int i, std::string& name, std::string& value);
    static void step_fn(void* self, int i, int dir);

    Settings& settings_;
    rc::MenuPage page_{};
    std::mutex m_;
    Settings shown_;  // (the game's thread's copy, sync's)
    std::vector<std::string> monitors_;
    std::vector<std::pair<int, int>> steps_;  // (row, dir) the player's, for sync
};

}  // namespace rac2::host
