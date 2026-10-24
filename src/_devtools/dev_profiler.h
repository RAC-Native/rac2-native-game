// The debug tools' Profiler tab and its overlay (openly invented): what src/profiler/host_profiler.h measured.
#pragma once

namespace rac2::devtools {

void tab_profiler();
// The overlay (the tab's checkbox, or RAC2_PROFILER_OVERLAY=1): drawn every frame while on, the window closed or not.
void profiler_overlay();

}  // namespace rac2::devtools
