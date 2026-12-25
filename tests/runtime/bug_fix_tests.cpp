// The bug fixes' host calls (runtime/recomp/rc_bug_fixes.cpp) on an empty EE memory: no game data. The order of the calls is the
// one the game makes them in: the shortcuts' menu, the teleporter's first update, its exit.
#include <runtime/recomp/rc_bug_fixes.h>
#include <runtime/recomp/rc_ops.h>
#include <runtime/recomp/rc_runtime.h>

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
    if (!failed) std::puts("Bug fix tests passed");
    return failed != 0;
}
