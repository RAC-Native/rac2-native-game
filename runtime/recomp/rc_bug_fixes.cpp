// The bug fixes (rc_bug_fixes.h, docs/bug-fixes.md). Their hooks are tools/recomp/fixes.py's `_bug_fixes`: host calls that do nothing
// while their fix is off. What a later disc keeps in words the American one does not have is kept here, not in the game's memory.
#include <runtime/recomp/rc_bug_fix_switches.h>
#include <runtime/recomp/rc_bug_fixes.h>
#include <runtime/recomp/rc_ops.h>
#include <runtime/recomp/rc_runtime.h>

namespace rac2::rc {

namespace {
constexpr rac::settings::BugFix kFixes[] = {
    {kFixMuseumExit, "bugfix_museum_exit", "Museum Exit",
     "Leaving the Insomniac Museum takes you back to the planet you came from (the original always goes to Boldan)."},
};
rac::settings::BugFixes g_fixes(kFixes, "RAC2_BUG_FIXES");

// (the same in every level)
constexpr uint32_t kArrival = 0x001a7904;  // how the level about to load is arrived at; 1: by the shortcuts
constexpr uint32_t kLevel = 0x001a79f0;
constexpr int32_t kBoldan = 13, kMuseum = 21;

int32_t get(uint32_t a) { return static_cast<int32_t>(rd<uint32_t>(a)); }

// (the game's thread) the Museum's exit: the level the shortcut was taken from, and whether the Museum was entered by it
int32_t g_return = -1;
bool g_by_shortcut = false;
}  // namespace

void set_bug_fix(int number, bool on) {
    g_fixes.enable(true);
    g_fixes.set(number, on);
}

// ---- 1: the Museum's exit ----
// The shortcuts' menu opens the Museum from any planet, and the teleporter there always leads to Boldan, where the Museum's real
// entrance is: from an early planet that skips most of the game. The European and Japanese discs bring Ratchet back to the planet
// he came from, and give the shortcut from Oozla on. As there, dying or loading a save in the Museum leaves the way to Boldan.

// the shortcuts' menu goes to a level (a0): the Museum's entry says so, as the other entries do
void fix_museum_shortcut(Ctx& c) {
    if (!g_fixes.on(kFixMuseumExit) || static_cast<int32_t>(W(c, 4)) != kMuseum) return;
    wr<uint32_t>(kArrival, 1);
    if (const int32_t level = get(kLevel); level != kMuseum) g_return = level;
}

// a teleporter's first update (`moby` its object; its state +0x20 not 0: the end of an arrival by another one, not a start)
void fix_museum_arrival(uint32_t moby) {
    if (!g_fixes.on(kFixMuseumExit) || rd<uint8_t>(moby + 0x20) != 0) return;
    g_by_shortcut = get(kArrival) == 1;
    if (g_by_shortcut) wr<uint32_t>(kArrival, 0);
}

// a teleporter goes to a level (a0)
void fix_museum_exit(Ctx& c) {
    if (!g_fixes.on(kFixMuseumExit) || !g_by_shortcut || g_return < 0 || static_cast<int32_t>(W(c, 4)) != kBoldan) return;
    c.set32(4, g_return);
}

// the test that gives the shortcut (v0: every weapon and mod owned)
void fix_museum_unlock(Ctx& c) {
    if (g_fixes.on(kFixMuseumExit) && get(kLevel) <= 0) c.set32(2, 0);
}

}  // namespace rac2::rc
