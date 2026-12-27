// The places in the queue in front of the display on Direct3D 12: the swapchain's waitable object is a semaphore, given back one for
// each present shown, and its count is the maximum frame latency it was made with. SetMaximumFrameLatency adds to it when the maximum
// goes up and takes nothing when it goes down: a limit lowered that way leaves the queue as long as it was. So the maximum is set once,
// and a lower limit is kept by holding places back: waited for, and not used by a present.
// docs/pacing.md, "From the pad to the screen". No DXGI in here: tests/host/frame_queue_tests.cpp.
#pragma once

#include <algorithm>

namespace rac2::render {

class QueuePlaces {
public:
    // `all`: the maximum frame latency of the new swapchain.
    void start(int all) {
        all_ = std::max(all, 1);
        held_ = missed_ = 0;
    }
    // Before a frame: afterwards fewer than `most` presents are left to show. `take` waits for one place; false: it had to give up.
    template <class Take>
    void wait(int most, Take&& take) {
        const int need = all_ - std::clamp(most, 1, all_) + 1;  // (one for this frame's present, the others held back)
        while (held_ < need) {
            if (take()) {
                ++held_;
                continue;
            }
            // (nothing shown for a while: the next frames ask for the place too, but not for ever for one that does not come back)
            if (++missed_ < kMissed) return;
            held_ = need;
        }
        missed_ = 0;
    }
    // The frame's present went out, with its place or without.
    void presented() { --held_; }

private:
    static constexpr int kMissed = 3;
    int all_ = 1;
    int held_ = 0;    // the places taken and not used by a present; below 0: presents that went out without one
    int missed_ = 0;  // the frames in a row that went without a place
};

}  // namespace rac2::render
