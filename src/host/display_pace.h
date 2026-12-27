// The game's vsyncs on the display's refresh, with V-Sync on (docs/pacing.md).
#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <numeric>

namespace rac2::host {

// The game's vsyncs paced to the window's refresh (GameThread::display_tick) when the display's refresh is 59.94 Hz
// times 1, 2, 3 or 4 (60, 120, 180, 240 Hz: within 0.6 %), with V-Sync on, and the window keeps up with it (its frames
// a refresh apart: the present waits for each). The multiple is the display mode's (SDL), not the frames': a window
// that could only show every 2nd refresh of a 240 Hz display measured 120 Hz and took 2 for 4. The refresh is then
// measured from one frame to the next (the frame waits for it): first the median of 32 frames, or their mean where the
// waits return unevenly (10 ms, then 23: none near the refresh, but one frame for each), then a slow average of the
// frames near it. The ticks follow a grid of k refreshes that each tick pulls a tenth of the way to its frame:
// a frame comes up to a millisecond or two off its refresh (more on a busy host), and a grid restarted at each tick's
// frame took on each delay (59.5 vsyncs a second). A tick goes at the first frame from half a refresh before its slot:
// a frame that missed a refresh does not lose it. Otherwise (V-Sync off, 75 / 144 / 165 Hz, a window that misses
// refreshes, RAC2_DISPLAY_PACE=0): the game's own clock, and the window shows each of its pictures as it comes (its
// frames then no measure of the refresh: it runs free for 48 frames to measure it again after 2 s, 4, 8, 16, then every
// 30: V-Sync is turned on in the game's menu, and a frame there is heavier than in play). A window that is taken for one that
// keeps up and is not, again and again (a busy host at 240 Hz), is tried less and less: after a lock lost within half a minute
// 16 s, then twice as long each time, up to 4 minutes. docs/pacing.md.
template <class Game>  // (GameThread; the tests' stand-in)
class DisplayPace {
public:
    // Once a frame, after the picture to show was taken; `hz` the window's display's refresh (0: unknown, measured).
    void frame(Game& game, bool vsync, float hz) {
        frame(game, vsync, hz, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count());
    }
    void frame(Game& game, bool vsync, float hz, double now) {
        const double ms = now - last_;
        last_ = now;
        if (!on_ || !vsync) {
            n_ = 0;
            probing_ = false;
            probe_at_ = 0.0;  // (V-Sync on again: measured at once)
            retry_ = kFirstRetry;
            set_k(0, game, false);
            return;
        }
        // not locked: the window shows the game's pictures as they come (main's loop), its frames no measure of the
        // refresh; now and then (and at the start) it runs free for a while to measure it again - not on a display the game
        // cannot lock to (75, 144, 165 Hz)
        if (k_ <= 0 && !probing_) {
            if (now < probe_at_ || (hz > 0.0f && multiple(1000.0 / hz) == 0)) {
                set_k(0, game, false);
                return;
            }
            probing_ = true;
            n_ = 0;
        }
        if (ms > kVsyncMs * 3.0) {  // (a pause in the frames: a load, minimised, a drag) measured again
            n_ = 0;
            probing_ = true;
            set_k(0, game, false);
            return;
        }
        gaps_[n_++ % kGaps] = ms;
        if (n_ < kGaps) {  // (measuring)
            set_k(0, game, false);
            return;
        }
        const double shown = hz > 0.0f ? 1000.0 / hz : 0.0;  // (the refresh as the display's mode says it)
        if (n_ == kGaps) {  // the median to start with
            std::array<double, kGaps> g = gaps_;
            std::nth_element(g.begin(), g.begin() + kGaps / 2, g.end());
            refresh_ = g[kGaps / 2];
        } else if (std::fabs(ms - refresh_) < refresh_ * 0.3) {
            refresh_ += (ms - refresh_) * 0.02;
        }
        // the display's refresh (else the frames'), a multiple of the game's; the frames that far apart
        const double want = shown > 0.0 ? shown : refresh_;
        const int r = multiple(want);
        // (within 2% to start, 6% to stop: an uneven window - a busy host - does not switch it back and forth)
        const double tolerance = k_ == r ? 0.06 : 0.02;
        // (the mean of the last 32: once a try to start, or one of many would do by chance; and what it started it also keeps)
        if (shown > 0.0 && (k_ > 0 || n_ == kGaps) && std::fabs(refresh_ - want) >= want * tolerance) {
            const double mean = std::accumulate(gaps_.begin(), gaps_.end(), 0.0) / kGaps;
            if (std::fabs(mean - want) < want * tolerance) refresh_ = want;
        }
        const bool was = k_ > 0;
        set_k(r != 0 && std::fabs(refresh_ - want) < want * tolerance ? r : 0, game, true);
        if (!was) locked_at_ = now;
        else if (k_ == 0 && now - locked_at_ < kHeld) retry_ = std::min(std::max(retry_, kLostRetry) * 2.0, kLongestLostRetry);
        if (k_ == 0) {
            if (was || n_ >= kGaps + 16) {  // (the window does not keep up with the refresh: tried again later)
                probing_ = false;
                probe_at_ = now + retry_;
                if (r != 0 && retry_ != kLongestRetry)
                    std::fprintf(stderr, "[pace] the game's vsyncs on their own clock: the window's frames %.2f ms apart, the display's refresh %.2f; measured again in %.0f s\n",
                                 refresh_, want, retry_ / 1000.0);
                retry_ = std::max(retry_, std::min(retry_ * 2.0, kLongestRetry));
            }
            return;
        }
        probing_ = false;
        if (now - locked_at_ >= kHeld) retry_ = kFirstRetry;
        const double slot = k_ * refresh_;
        if (!grid_on_) {
            grid_ = now - slot;
            grid_on_ = true;
        }
        const double late = now - (grid_ + slot);
        if (late < -refresh_ * 0.5) return;
        grid_ = late > slot ? now : grid_ + slot + late * 0.1;  // (far behind: from this frame)
        game.display_tick();
    }
    // Measured again at once (the frames came late for a reason that is gone: FrameQueue).
    void measure_again() {
        n_ = 0;
        probe_at_ = 0.0;
        retry_ = kFirstRetry;
        if (k_ <= 0) probing_ = false;
    }
    // The window's frames as fast as the display takes them: locked (they pace the game's vsyncs), or measuring.
    bool free_run() const { return k_ > 0 || probing_; }
    // The game's vsyncs on the display's refresh (the window's presents pace them).
    bool locked() const { return k_ > 0; }

private:
    // the refreshes a vsync for a refresh of `ms`: 1, 2, 3 or 4 within 0.6 % of the game's 59.94 Hz, else 0
    static int multiple(double ms) {
        const int r = static_cast<int>(std::lround(kVsyncMs / ms));
        return r >= 1 && r <= 4 && std::fabs(ms * r - kVsyncMs) < kVsyncMs * 0.006 ? r : 0;
    }

    void set_k(int k, Game& game, bool log) {
        if (k != k_ && log)
            std::fprintf(stderr, "[pace] %s\n", k == 1 ? "the game's vsyncs on the display's refresh" : k == 2 ? "the game's vsyncs on every 2nd refresh of the display" : k == 3 ? "the game's vsyncs on every 3rd refresh of the display" : k == 4 ? "the game's vsyncs on every 4th refresh of the display" : "the game's vsyncs on their own clock");
        if (k != k_) grid_on_ = false;
        if (k == 0) game.display_untick();
        if (log || k == 0) k_ = k;
    }

    static constexpr int kGaps = 32;
    static constexpr double kVsyncMs = 1000.0 / 60.0;
    static constexpr double kFirstRetry = 2000.0, kLongestRetry = 30000.0;  // ms
    static constexpr double kHeld = 30000.0, kLostRetry = 8000.0, kLongestLostRetry = 240000.0;  // (a lock lost before kHeld: from twice kLostRetry)
    const bool on_ = std::getenv("RAC2_DISPLAY_PACE") == nullptr || std::atoi(std::getenv("RAC2_DISPLAY_PACE")) != 0;
    double last_ = 0.0, refresh_ = 0.0, grid_ = 0.0, probe_at_ = 0.0, retry_ = kFirstRetry, locked_at_ = 0.0;
    bool grid_on_ = false, probing_ = false;
    std::array<double, kGaps> gaps_{};
    long n_ = 0;
    int k_ = -1;
};

}  // namespace rac2::host
