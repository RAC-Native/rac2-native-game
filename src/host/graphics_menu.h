// The graphics settings inside the game's own menu. The pause menu's Options screen gets a "Graphics" entry (a
// button drawn under it, in the game's style: square opens it); its pages (drawn the same way, over the game's paused
// picture; L1 / R1 turn them) set the window (full screen, the monitor, its size, V-Sync, the frame-rate cap), the
// picture (the render resolution, the aspect ratio and fit, the anti-aliasing, the HUD) and the vibration: rac1-native's
// Graphics page's display rows. The options are a table (graphics_menu.cpp kOptions): an option is a row on a page, a
// Settings field and its values (or a function's, the host's: the monitors).
//
// The game's menu is not changed: the Options screen is recognised in the EE's RAM, which every level lays out at
// its own addresses, so everything is found by its contents:
//  - the Options list: 8 items of 0x14 bytes {alpha, text id, kind, page, 0}, the text ids HelpDesk 0x2d93, Save
//    0x2d94, Load 0x2d95, Controls 0x2d61, Sound 0x2d97, Camera 0x2d98, Subtitles 0x2d99, Quit Game 0x2d9b;
//  - the Options page: the parent (+0xe0) of an item's page;
//  - the menu's current page: a word of the game's globals that holds the Options page while it shows (level 0's
//    0x1fec54, level 13's 0x1ff754), told from the pages' own links to it (constant) by changing.
// While the Options screen shows, the game does not get square; while the page is open, it gets nothing.
#pragma once

#include "host/settings.h"

#include <runtime/recomp/rc_pad.h>

#include <atomic>
#include <cstdint>
#include <mutex>
#include <vector>

namespace rac2::host {

class GraphicsMenu {
public:
    // The settings shown; changed on the host's thread, in draw() (the caller applies and saves them after).
    explicit GraphicsMenu(Settings& settings) : settings_(settings) {}

    // (game thread, once a vsync) The pad as read; returns what the game gets.
    rc::PadState filter(const rc::PadState& in);
    static rc::PadState filter_fn(const rc::PadState& in, void* self) { return static_cast<GraphicsMenu*>(self)->filter(in); }

    // (host thread, between ImGui::NewFrame and ImGui::Render) Draws the button or the page over the game's picture
    // (the `aspect` box centred in the window: the button under the game's own, stretched panels; the page in a 4:3
    // box at its centre) and applies what the player changed: true when a setting changed.
    bool draw(float aspect);

    // The font the page draws with (Roboto Medium, large: drawn smaller), added to ImGui's atlas before its first
    // frame; nullptr, ImGui's own.
    static void load_font();

private:
    enum class Shown { kNone, kButton, kPage };
    // the Options screen's state in RAM (the game thread's)
    bool options_shown();
    bool find_list();

    Settings& settings_;
    // the probe (game thread)
    std::uint32_t list_ = 0, options_page_ = 0, current_ = 0;
    std::vector<std::uint32_t> links_;  // the words that held the Options page when it was found
    std::uint32_t candidate_ = 0;  // the current page's word, before it is known: the one seen, for how long
    int candidate_n_ = 0;
    int scan_wait_ = 0;
    // the page (game thread), and what draw() reads of it
    bool open_ = false;
    int page_ = 0, row_ = 0;
    std::uint16_t prev_ = 0, held_mask_ = 0;
    std::mutex m_;
    Shown shown_ = Shown::kNone;
    int shown_page_ = 0, shown_row_ = 0;
    // the player's changes (game thread -> host thread): +1 / -1 an option's value (100: the next, round)
    static constexpr int kMaxOptions = 32;  // (graphics_menu.cpp kOptions: no more)
    std::atomic<int> step_[kMaxOptions]{};
};

}  // namespace rac2::host
