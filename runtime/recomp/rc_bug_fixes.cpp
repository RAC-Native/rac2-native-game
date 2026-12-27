// The bug fixes (rc_bug_fixes.h, docs/bug-fixes.md). Their hooks are tools/recomp/fixes.py's `_bug_fixes`: host calls that do nothing
// while their fix is off (6 has none: it changes what the disc gives). What a later disc keeps in words the American one does not
// have is kept here, not in the game's memory.
#include <runtime/kernel/aiff_line.h>
#include <runtime/kernel/disc.h>
#include <runtime/recomp/rc_bug_fix_switches.h>
#include <runtime/recomp/rc_bug_fixes.h>
#include <runtime/recomp/rc_ops.h>
#include <runtime/recomp/rc_runtime.h>

#include <bit>
#include <cmath>
#include <unordered_map>

namespace rac2::rc {

namespace {
constexpr rac::settings::BugFix kFixes[] = {
    {kFixMuseumExit, "bugfix_museum_exit", "Museum Exit",
     "Leaving the Insomniac Museum takes you back to the planet you came from (the original always goes to Boldan)."},
    {kFixSinking, "bugfix_sinking", "Sinking Objects",
     "Things that float up and down keep their height (in the original they sink, slowly, for as long as you stay)."},
    {kFixOutfitMessage, "bugfix_outfit_message", "Outfit Message",
     "The message that you unlocked a new outfit is shown once (the original shows it again with every skill point)."},
    {kFixCameraShots, "bugfix_camera_shots", "Camera Shots",
     "Ratchet stays still while the camera shows another place (in the original a hit or a fall can move him meanwhile)."},
    {kFixAranosWrench, "bugfix_aranos_wrench", "Aranos Wrench",
     "In Challenge Mode Aranos gives the last OmniWrench (in the original it is never handed over)."},
    {kFixSilentLines, "bugfix_silent_lines", "Silent Lines",
     "The few lines that the disc has in a format the game cannot play are heard (Joba's arena, the Insomniac Museum)."},
};
rac::settings::BugFixes g_fixes(kFixes, "RAC2_BUG_FIXES");

// (the same in every level)
constexpr uint32_t kArrival = 0x001a7904;  // how the level about to load is arrived at; 1: by the shortcuts
constexpr uint32_t kLevel = 0x001a79f0;
constexpr int32_t kBoldan = 13, kMuseum = 21;

float rdf(uint32_t a) { return std::bit_cast<float>(rd<uint32_t>(a)); }
void wrf(uint32_t a, float v) { wr<uint32_t>(a, std::bit_cast<uint32_t>(v)); }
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

// ---- 2: the floating things that sink ----
// Two classes (2503, 3174) float by a sine: each update takes the last offset off the height and adds the new one. The PS2's
// floats round towards zero, so a little is lost each time and the object goes down: by the numbers up to 6 units in half an hour
// (Grelbin). The later discs keep the height it started at. Here it is kept on the host's side, and the height given back to the
// game without the loss before its own sum.

// the sum is about to run on the object a0 (its height at +0x18; the last offset at `offset_at`)
void fix_sinking(Ctx& c, uint32_t offset_at) {
    if (!g_fixes.on(kFixSinking)) return;
    static std::unordered_map<uint32_t, float> base;  // (the game's thread) an object's height without the offset
    const uint32_t at = W(c, 4) + 0x18;
    const float z = rdf(at), offset = rdf(offset_at), now = z - offset;
    if (!std::isfinite(now)) return;
    // (what is lost in one update is far smaller: more than this is another object there, or one that was moved)
    const auto [it, added] = base.try_emplace(W(c, 4), now);
    if (!added && std::fabs(it->second - now) > 0.01f) it->second = now;
    if (const float kept = it->second + offset; kept != z) wrf(at, kept);
}

// ---- 3: the new outfit's message ----
// After any skill point the game tests whether the first one is owned and, if it is, says that a new outfit is unlocked: so it says
// it again with every later skill point. The later discs note in the save that it was said; this is the Japanese disc's byte, in the
// part of the save the American one has too and never uses. A save made with it loads on any disc.

// the test (v0: the first skill point is owned) before the message
void fix_outfit_message(Ctx& c) {
    constexpr uint32_t kSaid = 0x00139663;
    if (!g_fixes.on(kFixOutfitMessage) || W(c, 2) == 0) return;
    if (rd<uint8_t>(kSaid) != 0) c.set32(2, 0);
    else wr<uint8_t>(kSaid, 1);
}

// ---- 4: the hero during a camera shot ----
// An object (class 737; levels 1, 18, 19, 20) shows another place for a time. It stops the hero once, as the shot starts: a hit or a
// fall then takes him out of that state while the player sees something else and, in some shots, has no controls. The later discs
// stop him again at every frame of the shot. Here only when he is not stopped (their way starts his idle animation again each
// frame), and never without nanotech left: a death is not undone.

// a frame of the shot; `set_state` the level's function (a0 the state, a1 1)
void fix_camera_shot(Ctx& c, uint32_t set_state) {
    constexpr uint32_t kHero = 0x00189e20, kState = kHero + 0x2294, kNanotech = kHero + 0x24cc;
    constexpr int32_t kStopped = 0x6f;
    if (!g_fixes.on(kFixCameraShots) || get(kState) == kStopped || get(kNanotech) <= 0) return;
    Ctx sub = c;  // (the caller's registers stay)
    sub.set32(4, kStopped);
    sub.set32(5, 1);
    call(sub, set_state);
}

// ---- 5: the OmniWrench of Aranos in Challenge Mode ----
// The wrench has five levels: Tabora gives the second OmniWrench and Aranos the third, and in Challenge Mode, which starts with
// what one has, again a better one each. The object on Aranos asks whether the wrench is below the level it gives (1) and gives 2,
// or 4 in Challenge Mode: but it always asks for the first game's level, so in Challenge Mode it never gives anything. The later
// discs ask for the level it gives; Tabora's object does so on every disc.

// the test, `slti v0,v0,2`, is about to run on the wrench's level (v0): in Challenge Mode a level below the one given passes it
void fix_aranos_wrench(Ctx& c) {
    constexpr uint32_t kChallenge = 0x001a7a0a;
    if (!g_fixes.on(kFixAranosWrench) || rd<uint8_t>(kChallenge) == 0) return;
    if (const int32_t level = static_cast<int32_t>(W(c, 2)); level >= 2 && level < 5) c.set32(2, 1);
}

// ---- 6: the lines that are AIFF files ----
// (asked by the sound's readers, the host's audio thread among them: the switches are atomic)
void fix_silent_lines_start() {
    aiff_line_set([] { return g_fixes.on(kFixSilentLines); }, disc_read_image);
}

}  // namespace rac2::rc
