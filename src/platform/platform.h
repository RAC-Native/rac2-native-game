#pragma once
// src/platform/platform.h - forwarding header: the host's operating system (the coroutine, the fibers of the recompiled
// game's EE threads, files, the player's folders, processes, threads, the process's resources) lives in the shared engine,
// engine/src/rac/platform/ (rac::platform; docs/native.md, stage A). RAC2's code keeps calling platform::... through the
// alias below, and every variable keeps its name (RAC2_PYTHON ...: the engine's RAC_ENV with RAC2's prefix). RAC2's
// behaviour is the description's knobs (CMakeLists.txt): the hand-written switch on POSIX, the coroutine resumed from the
// thread that started it on Windows, a thread snapshot at each sample, the fibers, RAC2's thread names.
//
// The engine's include path is given to no RAC2 target, so no compile command changes (the generated units' among them):
// the header is reached by its place in the submodule, as rac3's forwarding headers do.
#if __has_include(<rac/platform/platform.h>)
#include <rac/platform/platform.h>
#else
#include "../../engine/src/rac/platform/platform.h"
#endif

namespace rac2 {
namespace platform = ::rac::platform;
}  // namespace rac2
