// The game's vsyncs on the display's refresh (src/host/display_pace.h): no window, no display, a clock of the test's own.
#include "host/display_pace.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>

namespace {

int failures = 0;

void check(bool ok, const char* what) {
    if (ok) return;
    std::printf("FAILED: %s\n", what);
    ++failures;
}

struct Game {
    int ticks = 0;
    void display_tick() { ++ticks; }
    void display_untick() {}
};

struct Run {
    Game game;
    rac2::host::DisplayPace<Game> pace;
    double now = 1000.0;
    float hz = 60.0f;
    void frame(double gap, bool vsync = true) { pace.frame(game, vsync, hz, now += gap); }
    void frames(int n, double gap, bool vsync = true) {
        for (int i = 0; i < n; ++i) frame(gap, vsync);
    }
    // the frames until the game is on the display's refresh, `most` at most; -1: it is not
    template <class Gap>
    int until_locked(int most, Gap gap) {
        for (int i = 0; i < most; ++i) {
            if (pace.locked()) return i;
            frame(gap(i));
        }
        return pace.locked() ? most : -1;
    }
};

constexpr double k60 = 1000.0 / 60.0;

}  // namespace

int main() {
    {
        Run r;
        r.frame(1.0);
        r.frames(40, k60);
        check(r.pace.locked(), "60 Hz: locked");
        r.game.ticks = 0;
        r.frames(600, k60);
        check(r.game.ticks == 600, "60 Hz: a vsync a refresh");
        r.frames(100, k60, false);
        check(!r.pace.locked() && !r.pace.free_run(), "V-Sync off: the game's own clock");
        check(r.until_locked(60, [](int) { return k60; }) >= 0, "V-Sync on again: locked within a second");
    }
    {
        Run r;
        r.hz = 240.0f;
        r.frame(1.0);
        r.frames(40, k60 / 4.0);
        r.game.ticks = 0;
        r.frames(2400, k60 / 4.0);
        check(r.pace.locked() && r.game.ticks == 600, "240 Hz: a vsync every 4th refresh");
    }
    {  // the waits return unevenly, one frame a refresh all the same: 10.4 ms at the 5th percentile, 23 at the 95th
        int locked = 0;
        for (unsigned seed = 0; seed < 50; ++seed) {
            std::mt19937 rng(seed);
            std::uniform_real_distribution<double> off(-3.5, 3.5);
            Run r;
            r.frame(1.0);
            double before = 0.0;
            locked += r.until_locked(300, [&](int) {
                const double o = off(rng), gap = k60 + o - before;
                before = o;
                return gap;
            }) >= 0;
            r.game.ticks = 0;
            for (int i = 0; i < 600; ++i) {
                const double o = off(rng);
                r.frame(k60 + o - before);
                before = o;
            }
            check(r.game.ticks >= 597, "uneven waits: a vsync a refresh");
        }
        check(locked == 50, "uneven waits: locked within 5 s");
    }
    {  // V-Sync turned on in a menu whose frames miss a refresh each, closed after 3 s
        Run r;
        r.frames(60, k60, false);
        r.frames(90, k60 * 2.0);
        check(!r.pace.locked(), "every 2nd refresh missed: not locked");
        const int n = r.until_locked(600, [](int) { return k60; });
        check(n >= 0 && n < 300, "the menu closed: locked within 5 s");
    }
    {  // a window that never keeps up: seldom measured (48 frames each time), never locked
        Run r;
        r.hz = 240.0f;
        int free = 0;
        for (int i = 0; i < 120 * 120; ++i) {
            r.frame(k60 / 2.0);
            free += r.pace.free_run();
        }
        check(!r.pace.locked(), "240 Hz, every 2nd refresh shown: not locked");
        check(free < 48 * 10, "240 Hz, every 2nd refresh shown: measured seldom");
    }
    {  // a busy host at 240 Hz: a frame a refresh or so, some at once after another, some refreshes late, the others a little slow
        int locks = 0;
        for (unsigned seed = 0; seed < 10; ++seed) {
            std::mt19937 rng(seed);
            std::uniform_real_distribution<double> one(0.0, 1.0);
            std::normal_distribution<double> near(1.05, 0.15);
            Run r;
            r.hz = 240.0f;
            const double end = r.now + 180000.0;
            while (r.now < end) {
                const double u = one(rng);
                const double gap = u < 0.2 ? 0.3 : u < 0.25 ? 2.0 + std::floor(one(rng) * 4.0) : std::max(near(rng), 0.05);
                const bool was = r.pace.locked();
                r.frame(r.pace.free_run() ? gap * k60 / 4.0 : k60);
                locks += r.pace.locked() && !was;
            }
        }
        check(locks <= 10 * 4, "240 Hz, a busy host: not on and off the display's refresh all the time");
    }
    {
        Run r;
        r.hz = 144.0f;
        r.frame(1.0);
        r.frames(2000, 1000.0 / 144.0);
        check(!r.pace.locked() && !r.pace.free_run(), "144 Hz: the game's own clock");
    }
    if (failures == 0) std::printf("display pace: all passed\n");
    return failures == 0 ? 0 : 1;
}
