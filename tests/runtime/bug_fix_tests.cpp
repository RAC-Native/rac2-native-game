// The bug fixes' host calls (runtime/recomp/rc_bug_fixes.cpp) on an empty EE memory: no game data. The order of the calls is the
// one the game makes them in: the shortcuts' menu, the teleporter's first update, its exit.
#include <runtime/recomp/rc_bug_fixes.h>
#include <runtime/recomp/rc_ops.h>
#include <runtime/recomp/rc_runtime.h>

#include <bit>
#include <cfenv>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

// No VU0 code is needed.
namespace rac2::vu0 {
void register_generated_programs() {}
}

using namespace rac2::rc;

namespace {
constexpr uint32_t kArrival = 0x001a7904, kLevel = 0x001a79f0, kMoby = 0x00400000;
int failed = 0;
void check(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL %s\n", what);
        ++failed;
    }
}
float rdf(uint32_t a) { return std::bit_cast<float>(rd<uint32_t>(a)); }
void wrf(uint32_t a, float v) { wr<uint32_t>(a, std::bit_cast<uint32_t>(v)); }
// the shortcuts' menu goes to `to` from `from`
void shortcut(int from, int to) {
    Ctx c{};
    wr<uint32_t>(kLevel, static_cast<uint32_t>(from));
    c.set32(4, to);
    fix_museum_shortcut(c);
    check(static_cast<int>(W(c, 4)) == to, "the shortcut's level changed");
    wr<uint32_t>(kLevel, static_cast<uint32_t>(to));
}
void arrive(uint8_t state) {
    wr<uint8_t>(kMoby + 0x20, state);
    fix_museum_arrival(kMoby);
}
int leave(int to) {
    Ctx c{};
    c.set32(4, to);
    fix_museum_exit(c);
    return static_cast<int>(W(c, 4));
}
int unlock(int level, int owned) {
    Ctx c{};
    wr<uint32_t>(kLevel, static_cast<uint32_t>(level));
    c.set32(2, owned);
    fix_museum_unlock(c);
    return static_cast<int>(W(c, 2));
}
// a floating object's height after `n` updates of the game's sum (its floats rounded towards zero, as the PS2's)
float floating(int n) {
    constexpr uint32_t kObject = 0x00500000, kData = 0x00500100;
    wrf(kObject + 0x18, 57.3f);
    wrf(kData + 0x24, 0.0f);
    Ctx c{};
    c.set32(4, static_cast<int32_t>(kObject));
    for (int i = 0; i < n; ++i) {
        fix_sinking(c, kData + 0x24);
        const float next = std::sin(static_cast<float>(i) * 0.03f) * 0.4f;
        std::fesetround(FE_TOWARDZERO);
        volatile float z = rdf(kObject + 0x18);
        z = z - rdf(kData + 0x24);
        z = z + next;
        std::fesetround(FE_TONEAREST);
        wrf(kObject + 0x18, z);
        wrf(kData + 0x24, next);
    }
    return rdf(kObject + 0x18) - rdf(kData + 0x24);
}
}  // namespace

int main() {
    std::vector<uint8_t> ram(32u << 20);
    rac2::ee_detail::g_ram = ram.data();

    // off: nothing changes, the memory neither
    set_bug_fix(kFixMuseumExit, false);
    wr<uint32_t>(kLevel, 21);
    wr<uint32_t>(kArrival, 1);
    const std::vector<uint8_t> before = ram;
    {
        Ctx c{};
        c.set32(4, 21);
        fix_museum_shortcut(c);
        fix_museum_arrival(kMoby);
        check(leave(13) == 13, "off: the exit changed");
    }
    check(ram == before, "off: the memory changed");
    check(unlock(0, 1) == 1, "off: the shortcut's test changed");

    set_bug_fix(kFixMuseumExit, true);
    std::memset(ram.data(), 0, ram.size());
    shortcut(4, 21);
    check(rd<uint32_t>(kArrival) == 1, "the Museum's shortcut does not say it was used");
    arrive(0);
    check(rd<uint32_t>(kArrival) == 0, "the arrival was not taken");
    arrive(4);  // (the end of an arrival by a teleporter: nothing new)
    check(leave(13) == 4, "the exit does not go back");
    // in by Boldan's entrance: out to Boldan
    arrive(0);
    check(leave(13) == 13, "Boldan's entrance: the exit does not go to Boldan");
    check(leave(21) == 21, "Boldan's entrance goes elsewhere");
    // the shortcut again, from inside the Museum: the way back is still the first one
    shortcut(9, 21);
    shortcut(21, 21);
    arrive(0);
    check(leave(13) == 9, "the way back was lost inside the Museum");
    // another shortcut leaves the arrival to the game
    wr<uint32_t>(kArrival, 7);
    shortcut(9, 23);
    check(rd<uint32_t>(kArrival) == 7, "another shortcut's arrival changed");
    check(unlock(0, 1) == 0 && unlock(1, 1) == 1 && unlock(1, 0) == 0, "the shortcut's test");

    constexpr int kTenMinutes = 60 * 600;
    set_bug_fix(kFixSinking, false);
    const float sunk = floating(kTenMinutes);
    check(sunk < 57.3f - 0.05f, "the original's sum does not sink here: the test shows nothing");
    set_bug_fix(kFixSinking, true);
    const float kept = floating(kTenMinutes);
    check(std::fabs(kept - 57.3f) < 0.001f, "a floating object still sinks");
    std::printf("floating at 57.3, after 10 minutes: %.3f, fixed %.3f\n", sunk, kept);
    {  // moved by something else: it stays where it was put
        wrf(0x00500018, 80.0f);
        Ctx c{};
        c.set32(4, 0x00500000);
        wrf(0x00500124, 0.25f);
        fix_sinking(c, 0x00500124);
        check(rdf(0x00500018) == 80.0f, "a moved object was put back");
    }

    const auto message = [](int owned) {
        Ctx c{};
        c.set32(2, owned);
        fix_outfit_message(c);
        return static_cast<int>(W(c, 2));
    };
    set_bug_fix(kFixOutfitMessage, false);
    check(message(1) == 1 && message(1) == 1 && rd<uint8_t>(0x139663) == 0, "off: the outfit's message changed");
    set_bug_fix(kFixOutfitMessage, true);
    check(message(0) == 0 && rd<uint8_t>(0x139663) == 0, "the outfit's message without the skill point");
    check(message(1) == 1 && message(1) == 0 && message(1) == 0, "the outfit's message is not shown just once");

    // the hero's state set through the level's function: a made-up one in the resident code
    static int calls = 0;
    static const FnEntry fns[] = {{0x00120000, [](Ctx& c) {
        ++calls;
        if (static_cast<int32_t>(W(c, 5)) == 1) wr<uint32_t>(0x00189e20 + 0x2294, W(c, 4));
        c.set32(16, 0);
    }}};
    static const ImageDesc image{"core", 0x00120000, 0x00120010, 0, fns, 1};
    register_image(&image);
    const auto shot = [](uint32_t state, uint32_t nanotech) {
        Ctx c{};
        c.set32(16, 77);
        wr<uint32_t>(0x00189e20 + 0x2294, state);
        wr<uint32_t>(0x00189e20 + 0x24cc, nanotech);
        fix_camera_shot(c, 0x00120000);
        check(W(c, 16) == 77 && W(c, 4) == 0, "the camera shot's call changed the caller's registers");
        return rd<uint32_t>(0x00189e20 + 0x2294);
    };
    set_bug_fix(kFixCameraShots, false);
    check(shot(0x20, 4) == 0x20 && calls == 0, "off: the hero was stopped");
    set_bug_fix(kFixCameraShots, true);
    check(shot(0x20, 4) == 0x6f && calls == 1, "a hero hit during the shot is not stopped again");
    check(shot(0x6f, 4) == 0x6f && calls == 1, "a stopped hero was stopped again");
    check(shot(0x20, 0) == 0x20 && calls == 1, "a death was undone");
    // the wrench's test on Aranos: `slti v0,v0,2` after the call
    const auto wrench = [](int level, uint8_t challenge) {
        Ctx c{};
        wr<uint8_t>(0x001a7a0a, challenge);
        c.set32(2, level);
        fix_aranos_wrench(c);
        return static_cast<int32_t>(W(c, 2)) < 2;
    };
    set_bug_fix(kFixAranosWrench, false);
    check(wrench(1, 0) && !wrench(2, 0) && !wrench(3, 1) && !wrench(4, 1), "off: the wrench's test changed");
    set_bug_fix(kFixAranosWrench, true);
    check(wrench(0, 0) && wrench(1, 0) && !wrench(2, 0) && !wrench(4, 0), "the first game's wrench changed");
    check(wrench(3, 1) && wrench(4, 1) && !wrench(5, 1), "the wrench in Challenge Mode");
    if (!failed) std::puts("Bug fix tests passed");
    return failed != 0;
}
