// The debug tools' window (openly invented, src/_devtools/README.md): F2 opens and closes it, the gamepad's R3 too when
// asked for (RAC2_DEBUG_R3=1, the Game tab).
#pragma once

#include "fly_move.h"

#include <cstdint>

struct SDL_Window;

namespace rac2::host {
class GameThread;
struct Settings;
}

namespace rac2::devtools {

// What the window shows of the host (the Display tab, the stats overlay); set once, before the first draw.
struct HostView {
    SDL_Window* window = nullptr;
    host::Settings* settings = nullptr;
    bool vulkan = false;
    const float* aspect = nullptr;  // the picture's shape this frame (main.cpp window_aspect)
};
void set_host(const HostView& view);
// The switches the Rendering tab keeps for the next start (devtools_env.ini beside settings.ini: the renderer, the MRP's
// paths), set in the environment unless it has them already: first thing at the start, before anything reads them.
void start_env();

// The window opened or closed (F2, R3).
void toggle();
// Opened at the start on that tab (--debug-tools=<tab>, RAC2_DEBUG_TOOLS=<tab>).
void open_at(const char* tab);
bool open();
// The controller's buttons this frame (rc::PadButton bits, the gamepad's and the keyboard's), before the game gets them:
// R3 pressed opens or closes the window (when asked for); while it is open the pad drives it (L1 / R1 the tabs). True when
// the game must get no buttons this frame (the window has the pad, or buttons are still held from its opening or closing).
bool pad_owned(std::uint16_t buttons);
// Moving Ratchet by hand, as rac1-native's F2 / L3 (F2 is this window here): F6, or the controller's L3, once the debug tools
// are in use (--debug-tools, or their window opened in this run: a player's L3 and F6 do nothing).
void fly_key();
// Each host frame, before pad_owned: what the devices hold, L3 pressed turns it on or off
void fly_input(const fly::Held& h, bool l3);
// Each frame, inside the ImGui frame: the window (when open), the stats overlay and the profiler's overlay. `game`: the
// running game, or null (the host shell alone).
void draw(host::GameThread* game);

}  // namespace rac2::devtools
