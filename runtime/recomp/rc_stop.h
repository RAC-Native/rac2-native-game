#pragma once
// The game cannot go on: why, in the log and in the crash report's first line (engine docs/crash-reports.md), then abort().
namespace rac2::rc {
[[noreturn]]
#if defined(__MINGW32__)
__attribute__((format(gnu_printf, 1, 2)))
#else
__attribute__((format(printf, 1, 2)))
#endif
void stop(const char* fmt, ...);
}  // namespace rac2::rc
