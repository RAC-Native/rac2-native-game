// The limit of the window's frames in the queue (src/host/frame_queue.h): no window, no display.
#include "host/frame_queue.h"

#include <cstdio>

namespace {

int failures = 0;

void check(bool ok, const char* what) {
    if (ok) return;
    std::printf("FAILED: %s\n", what);
    ++failures;
}

struct Run {
    rac2::host::FrameQueue queue;
    double now = 1000.0;
    int limit = 0;
    // `n` frames `gap` ms apart
    int frames(int n, double gap, double hz, double period = 0.0) {
        for (int i = 0; i < n; ++i) limit = queue.limit(now += gap, hz, period);
        return limit;
    }
};

constexpr double k60 = 1000.0 / 60.0;

}  // namespace

int main() {
    {  // one of the game's vsyncs, whatever the refresh
        check(Run().frames(600, k60, 60.0) == 1, "60 Hz: 1 frame");
        check(Run().frames(600, 1000.0 / 59.94, 59.94) == 1, "59.94 Hz: 1 frame");
        check(Run().frames(600, 1000.0 / 120.0, 120.0) == 2, "120 Hz: 2 frames");
        check(Run().frames(600, 1000.0 / 240.0, 240.0) == 4, "240 Hz: 4 frames");
        check(Run().frames(600, 1000.0 / 360.0, 360.0) == 4, "360 Hz: never more than 4");
        check(Run().frames(600, k60, 0.0) == 2, "a refresh not known: 2 frames");
    }
    {  // frames that are not one a refresh
        check(Run().frames(600, k60, 144.0, k60) == 2, "144 Hz, a frame a vsync: none late");
        check(Run().frames(600, 2.0 * k60, 60.0, 2.0 * k60) == 1, "the 30 cap at 60 Hz: none late");
    }
    {  // a display that shows every other refresh with 1 frame in the queue
        Run r;
        check(r.frames(1, k60, 60.0) == 1, "starts at 1");
        check(r.frames(4, 2.0 * k60, 60.0) == 2, "one more after a few late frames");
        check(r.frames(3000, k60, 60.0) == 2, "kept for a while");
        check(r.frames(601, k60, 60.0) == 1, "1 again after a minute");
        check(r.frames(4, 2.0 * k60, 60.0) == 2, "late at once: 2");
        check(r.frames(60 * 3600, k60, 60.0) == 2, "and not tried any more");
        r.queue.reset();
        check(r.frames(1, k60, 60.0) == 1, "the window changed: 1 again");
    }
    {  // a busy minute, then none
        Run r;
        r.frames(1, k60, 60.0);
        check(r.frames(12, 2.0 * k60, 60.0) == 4, "always late: no limit");
        check(r.frames(60 * 1200, k60, 60.0) == 1, "back to 1 when the frames are on time");
    }
    {  // a late frame now and then, a load
        Run r;
        for (int i = 0; i < 100; ++i) r.frames(20, k60, 60.0), r.frames(1, 2.0 * k60, 60.0);
        check(r.limit == 1, "one late in 21: still 1");
        for (int i = 0; i < 50; ++i) r.frames(1, 200.0, 60.0);
        check(r.limit == 1, "pauses are not late frames");
    }
    if (failures == 0) std::printf("frame_queue_tests: all passed\n");
    return failures == 0 ? 0 : 1;
}
