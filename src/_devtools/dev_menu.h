// The debug tools' window (openly invented, src/_devtools/README.md): F2 opens and closes it.
#pragma once

namespace rac2::host {
class GameThread;
}

namespace rac2::devtools {

// The window opened or closed (F2).
void toggle();
// Opened at the start on that tab (--debug-tools=<tab>, RAC2_DEBUG_TOOLS=<tab>).
void open_at(const char* tab);
bool open();
// Each frame, inside the ImGui frame: the window (when open) and the profiler's overlay. `game`: the running game, or
// null (the host shell alone).
void draw(host::GameThread* game);

}  // namespace rac2::devtools
