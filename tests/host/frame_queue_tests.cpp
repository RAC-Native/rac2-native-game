// The window's frames in the queue: their limit (src/host/frame_queue.h), and when each is shown by DXGI's frame statistics
// (src/render/present_statistics.h), and the queue's places on Direct3D 12 (src/render/queue_places.h). No window, no display.
#include "host/frame_queue.h"
#include "render/present_statistics.h"
#include "render/queue_places.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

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

// A 60 Hz display that shows present n at refresh n + `queued`, the input read 5 ms before the present, the present 3 ms after a
// refresh; the statistics asked for after every `every`-th present, their time that of a refresh `off` before the last.
struct Shown {
    rac2::render::PresentStatistics statistics;
    std::vector<rac2::render::Renderer::ShownTime> out;
    std::uint32_t n = 0;
    void presents(int count, int queued, int every, int off, bool vsync = true) {
        for (int i = 0; i < count; ++i) {
            ++n;
            const double at = 5000.0 + n * k60 + 3.0;
            statistics.presented(n, at - 5.0, at, vsync);
            if (n % static_cast<std::uint32_t>(every) != 0) continue;
            // (refresh n is the last: it shows present n - queued)
            const std::uint32_t sync = n - static_cast<std::uint32_t>(off);
            statistics.sample({n - static_cast<std::uint32_t>(queued), n, sync, 5000.0 + sync * k60}, out);
        }
    }
    bool all(double present) const {
        for (const auto& t : out)
            if (std::fabs(t.present - present) > 0.01 || std::fabs(t.input - present - 5.0) > 0.01) return false;
        return true;
    }
};

// A swapchain's semaphore of 3 and a display that shows one present a refresh; a wait passes refreshes until there is a place.
struct Places {
    rac2::render::QueuePlaces places;
    int count = 3, queued = 0, given_up = 0, stopped = 0;
    bool refresh() {
        if (queued == 0) return false;
        --queued, ++count;
        return true;
    }
    bool take() {
        if (stopped > 0) return --stopped, ++given_up, false;
        while (count == 0)
            if (!refresh()) return ++given_up, false;
        return --count, true;
    }
    void stop(int waits) { stopped = waits; }
    // the most presents in the queue just after a present, in the last of `n` frames as fast as the waits let them
    int frames(int n, int most) {
        int longest = 0;
        for (int i = 0; i < n; ++i) {
            places.wait(most, [this] { return take(); });
            places.presented();
            ++queued;
            if (i >= n / 2) longest = std::max(longest, queued);
        }
        return longest;
    }
};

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
    {  // the presents' times
        Shown a, b, c, d, e;
        a.presents(600, 1, 1, 0);
        check(a.out.size() == 599 && a.all(k60 - 3.0), "one waits: shown at the next refresh");
        b.presents(600, 3, 1, 0);
        check(b.out.size() == 597 && b.all(3.0 * k60 - 3.0), "three wait");
        c.presents(600, 2, 1, 1);
        check(c.out.size() >= 595 && c.all(2.0 * k60 - 3.0), "the time of a refresh before the one that showed it");
        d.presents(600, 2, 3, 0);
        check(d.out.size() >= 594 && d.all(2.0 * k60 - 3.0), "asked for every third present: the two between them too");
        e.presents(600, 2, 3, 0, false);
        check(e.out.size() == 200 && e.all(2.0 * k60 - 3.0), "V-Sync off: only the last shown");
        a.statistics.reset();
        a.out.clear(), a.n = 0;
        a.presents(60, 1, 1, 0);
        check(a.out.size() == 59 && a.all(k60 - 3.0), "the numbers from the start again");
    }
    {  // the queue's places
        Places p;
        p.places.start(3);
        check(p.frames(60, 3) == 3, "no lower limit: as many as the swapchain allows");
        check(p.frames(60, 1) == 1, "lowered with the queue full: 1");
        check(p.frames(60, 2) == 2, "raised: 2");
        check(p.frames(60, 1) == 1, "lowered again: 1");
        check(p.frames(60, 4) == 3, "never more than the swapchain allows");
        check(p.given_up == 0, "no wait given up");
        p.frames(60, 1);
        p.stop(2);
        check(p.frames(60, 1) == 1 && p.given_up <= 2, "the display stopped for two waits: 1 again after it");
        const int before = p.given_up;
        --p.queued;  // (shown, its place not given back)
        check(p.frames(60, 1) == 1 && p.given_up - before == 3, "a place lost: not waited for for ever");
    }
    if (failures == 0) std::printf("frame_queue_tests: all passed\n");
    return failures == 0 ? 0 : 1;
}
