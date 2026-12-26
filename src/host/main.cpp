// rac2-native's entry point: the host shell (SDL3 window, the renderer, the event loop) and, given the player's ISO,
// the recompiled game on its own thread (host/game.h): its picture drawn each frame, the keyboard, the mouse and the
// gamepads as the DualShock 2 in port 1 (host/controls.h, docs/controls.md).
//
// usage: rac2-native [--frames N] [--debug-tools[=<tab>]] [<iso>]   (--frames: N of the game's vsyncs, then exit)
//   without <iso>: RAC2_ISO, else the disc image the setup was given (assets/iso-path.txt); none: the host shell alone
//   the controls: controls.txt beside settings.ini, Options > PC Controls (by default WASD, the mouse, Space cross,
//             F square, left click circle, E triangle: docs/controls.md)
//   F1 the overlay, F2 or the gamepad's R3 the debug tools (src/_devtools), F11 full screen
#include "host/debug_overlay.h"
#include "host/frame_queue.h"
#include "host/settings.h"
#include "rac_game/prof.h"
#ifdef RAC2_DEVTOOLS
#include "_devtools/dev_menu.h"
#endif
#include "render/backend.h"
#include "render/gpu_select.h"  // (set_gpu_choice: with the game or without, as the renderer is)
#include <platform/platform.h>
#include <rac/crash/crash.h>
#ifdef RAC2_HAVE_GAME
#include "game/control_style.h"
#include "game/hero/fireboots.h"
#include "game/hero/laser_mines.h"
#include "game/hero/weapon_step.h"
#include "game/mouse_look.h"
#include "game/ovl/moby_draw.h"
#include "host/game.h"
#include "host/controls.h"
#include "host/controls_menu.h"
#include "host/kept_settings.h"
#include "host/exit_menu.h"
#include "host/graphics_menu.h"
#include <runtime/mrp/sun_look.h>
#include <runtime/recomp/rc_menu_screen.h>
#include <runtime/recomp/rc_font.h>
#include "host/progress.h"
#include "host/menu_mouse.h"
#include "render/gs_renderer.h"

#include <rac/pad/dualsense.h>
#include <rac/ui/focus.h>
#include <runtime/kernel/corrected_texts.h>
#include <runtime/kernel/languages.h>
#include <rac/audio/vsync_mix.h>
#include <rac/ps2/snd989_iop.h>
#include <rac/ps2/snd989_stream.h>
#include <rac/ps2/movie_hw.h>
#include <runtime/recomp/rc_bug_fixes.h>
#include <runtime/recomp/rc_game.h>
#include <runtime/recomp/rc_mc.h>
#include <rac/ps2_card/transfer.h>

#include <atomic>
#include <thread>
#endif

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <imgui.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <functional>
#include <iostream>
#include <thread>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace rac2::host {
namespace {

struct Options {
    long frames = -1;  // --frames N: exit 0 after N of the game's vsyncs (no game: N frames; non-interactive checks); -1 runs until quit
    std::string iso;   // the player's disc: the game runs
    std::string debug_tools;  // --debug-tools[=<tab>]: the debug tools open at the start (on that tab)
};

#ifdef RAC2_HAVE_GAME
// The game's vsyncs paced to the window's refresh (GameThread::display_tick) when the display's refresh is 59.94 Hz
// times 1, 2, 3 or 4 (60, 120, 180, 240 Hz: within 0.6 %), with V-Sync on, and the window keeps up with it (its frames
// a refresh apart: the present waits for each). The multiple is the display mode's (SDL), not the frames': a window
// that could only show every 2nd refresh of a 240 Hz display measured 120 Hz and took 2 for 4. The refresh is then
// measured from one frame to the next (begin_frame waits for it): first the median of 32 frames, then a slow average
// of the frames near it. The ticks follow a grid of k refreshes that each tick pulls a tenth of the way to its frame:
// a frame comes up to a millisecond or two off its refresh (more on a busy host), and a grid restarted at each tick's
// frame took on each delay (59.5 vsyncs a second). A tick goes at the first frame from half a refresh before its slot:
// a frame that missed a refresh does not lose it. Otherwise (V-Sync off, 75 / 144 / 165 Hz, a window that misses
// refreshes, RAC2_DISPLAY_PACE=0): the game's own clock, and the window shows each of its pictures as it comes (its
// frames then no measure of the refresh: every 30 s it runs free for 48 frames to measure it again). docs/pacing.md.
class DisplayPace {
public:
    // Once a frame, after the picture to show was taken; `hz` the window's display's refresh (0: unknown, measured).
    void frame(GameThread& game, bool vsync, float hz) {
        const double now = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
        const double ms = now - last_;
        last_ = now;
        if (!on_ || !vsync) {
            n_ = 0;
            probing_ = false;
            probe_at_ = 0.0;  // (V-Sync on again: measured at once)
            set_k(0, game, false);
            return;
        }
        // not locked: the window shows the game's pictures as they come (main's loop), its frames no measure of the
        // refresh; every 30 s (and at the start) it runs free for a while to measure it again - not on a display the game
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
        if (n_ == kGaps) {  // the median to start with
            std::array<double, kGaps> g = gaps_;
            std::nth_element(g.begin(), g.begin() + kGaps / 2, g.end());
            refresh_ = g[kGaps / 2];
        } else if (std::fabs(ms - refresh_) < refresh_ * 0.3) {
            refresh_ += (ms - refresh_) * 0.02;
        }
        // the display's refresh (else the frames'), a multiple of the game's; the frames that far apart
        const double want = hz > 0.0f ? 1000.0 / hz : refresh_;
        const int r = multiple(want);
        // (within 2% to start, 6% to stop: an uneven window - a busy host - does not switch it back and forth)
        const double tolerance = k_ == r ? 0.06 : 0.02;
        set_k(r != 0 && std::fabs(refresh_ - want) < want * tolerance ? r : 0, game, true);
        if (k_ == 0) {
            if (n_ >= kGaps + 16) {  // (the window does not keep up with the refresh: tried again in 30 s)
                probing_ = false;
                probe_at_ = now + 30000.0;
            }
            return;
        }
        probing_ = false;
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

    void set_k(int k, GameThread& game, bool log) {
        if (k != k_ && log)
            std::fprintf(stderr, "[pace] %s\n", k == 1 ? "the game's vsyncs on the display's refresh" : k == 2 ? "the game's vsyncs on every 2nd refresh of the display" : k == 3 ? "the game's vsyncs on every 3rd refresh of the display" : k == 4 ? "the game's vsyncs on every 4th refresh of the display" : "the game's vsyncs on their own clock");
        if (k != k_) grid_on_ = false;
        if (k == 0) game.display_untick();
        if (log || k == 0) k_ = k;
    }

    static constexpr int kGaps = 32;
    static constexpr double kVsyncMs = 1000.0 / 60.0;
    const bool on_ = std::getenv("RAC2_DISPLAY_PACE") == nullptr || std::atoi(std::getenv("RAC2_DISPLAY_PACE")) != 0;
    double last_ = 0.0, refresh_ = 0.0, grid_ = 0.0, probe_at_ = 0.0;
    bool grid_on_ = false, probing_ = false;
    std::array<double, kGaps> gaps_{};
    long n_ = 0;
    int k_ = -1;
};

// The game's sound (ADR 0013): the IOP's mirror played on the default device, 48 kHz, from a thread of its own.
// It takes the game's vsyncs as they come (800 frames each) and, when the game's thread stalls (a load) and the device
// is about to run dry, lets the mirror play alone. The game slowed (Options > Display > Game Speed: fewer vsyncs a second than
// the device plays) the mirror plays alone between them by design, kept 2 vsyncs ahead instead of 1 (at 1 the device ran dry
// about once a second at x0.50: a click). RAC2_NO_AUDIO=1: no device (the mirror stays off); RAC2_VOLUME=<0..1>:
// the output's gain.
// The Speakers and Audio Mix rows (docs/graphics.md "Sound"): the mirror renders beside its stereo s16 the voices on 6 or 8
// speakers and / or in float (the engine's Synth::Tick), and the device gets that form; the float mix through the engine's
// limiter. A change opens the device again (a moment of silence). The game's own IOP is never asked for either.
class Audio {
public:
    // Before the game starts (the mirror records from the first command).
    bool open(int channels, bool hp) {
        if (std::getenv("RAC2_NO_AUDIO") != nullptr) return false;
        if (const char* d = std::getenv("RAC2_MIRROR_DUMP")) dump_ = std::fopen(d, "wb");  // (testing) what the device gets, raw, in its form
        if (!device_open(channels, hp)) return false;
        snd989_mirror_enable();
        playing_ = true;
        start();
        return true;
    }
    // (the window's thread, each frame) the rows' values; nothing when the game started without a device. A device that does not
    // open again: no sound, the mirror still follows the game, and the rows' next change tries again.
    void set(int channels, bool hp) {
        if (!playing_ || (channels == asked_ && hp == hp_)) return;
        stop();
        SDL_DestroyAudioStream(stream_);
        stream_ = nullptr;
        device_open(channels, hp);
        start();
    }
    // (the window's thread) the game paced slower than its 59.94 vsyncs a second (GameThread::pace_speed below 1)
    void set_slowed(bool on) { slowed_.store(on, std::memory_order_relaxed); }
    ~Audio() {
        stop();
        if (playing_) {
            snd989_mirror_report();
            snd989_mirror_disable();
        }
        if (stream_ != nullptr) SDL_DestroyAudioStream(stream_);
        if (dump_ != nullptr) std::fclose(dump_);
    }

private:
    // SDL's orders for 6 and 8 channels are the engine's (WAVE's: FL FR FC LFE, then the surrounds; BL BR SL SR). A device with
    // fewer channels gets the game's stereo, not SDL's mix down of the speakers.
    bool device_open(int channels, bool hp) {
        asked_ = channels;
        hp_ = hp;
        ch_ = channels;
        SDL_AudioSpec have{};
        if (channels > 2 && SDL_GetAudioDeviceFormat(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &have, nullptr) && have.channels < channels) {
            std::fprintf(stderr, "[audio] the device has %d channels, not %d: stereo\n", have.channels, channels);
            ch_ = 2;
        }
        const SDL_AudioSpec spec{hp ? SDL_AUDIO_F32 : SDL_AUDIO_S16, ch_, 48000};
        stream_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
        if (stream_ == nullptr) {
            std::fprintf(stderr, "rac2-native: no audio device (%s): no sound\n", SDL_GetError());
            return false;
        }
        mix_.set(ch_, hp);
        vsync_bytes_ = static_cast<int>(mix_.bytes());
        if (const char* v = std::getenv("RAC2_VOLUME")) SDL_SetAudioStreamGain(stream_, std::strtof(v, nullptr));  // (the device's gain)
        if (ch_ > 2 || hp) std::fprintf(stderr, "[audio] %d channels, %s\n", ch_, hp ? "the high-precision mix" : "the original mix");
        return true;
    }
    void start() {
        stop_ = false;
        if (stream_ != nullptr) SDL_ResumeAudioStreamDevice(stream_);
        thread_ = std::thread([this] { run(); });
    }
    void stop() {
        stop_ = true;
        if (thread_.joinable()) thread_.join();
    }
    void run() {
        prof::thread_name("sound");
        auto next = [&] { return mix_.next(snd989_mirror_next); };
        while (!stop_) {
            if (stream_ == nullptr) {  // (the device did not open again: the game's vsyncs taken as they come, unheard)
                if (!next()) snd989_mirror_wait(8.0);
                continue;
            }
            const int queued = SDL_GetAudioStreamQueued(stream_);
            if (queued >= 3 * vsync_bytes_) {  // ~50 ms ahead: enough
                SDL_Delay(2);
                continue;
            }
            if (next()) {
                started_ = true;
            } else if (snd989_mirror_wait(queued >= vsync_bytes_ ? 8.0 : 2.0)) {
                continue;
            } else if (started_ && SDL_GetAudioStreamQueued(stream_) < (slowed_.load(std::memory_order_relaxed) ? 2 : 1) * vsync_bytes_) {
                mix_.alone(snd989_mirror_alone);  // the game's thread stalled: the IOP goes on
                ++st_alone_;
            } else {
                continue;
            }
            RAC_PROF_ZONE(kAudioMix);
            if (started_ && queued == 0) ++st_empty_;
            // the game ahead of the device (a host faster than 59.94 Hz): the extra vsyncs' commands applied, their
            // frames dropped, so the delay stays short
            while (snd989_mirror_queued() > 6) next(), ++st_dropped_;
            if (stats_ && ++st_n_ == 600) {  // (RAC2_AUDIO_STATS=1) every 10 s
                std::fprintf(stderr, "[audio] 600 vsyncs played: %d alone, %d dropped, %d with the device empty\n", st_alone_, st_dropped_, st_empty_);
                st_n_ = st_alone_ = st_dropped_ = st_empty_ = 0;
            }
            // (a movie's sound: in the mirror's vsync already, the engine's group iop)
            const void* const out = mix_.device();
            SDL_PutAudioStreamData(stream_, out, vsync_bytes_);
            if (dump_ != nullptr) std::fwrite(out, static_cast<std::size_t>(vsync_bytes_), 1, dump_);
        }
    }
    SDL_AudioStream* stream_ = nullptr;
    std::thread thread_;
    std::atomic<bool> stop_{false}, slowed_{false};
    int asked_ = 2, ch_ = 2, vsync_bytes_ = 0;  // (the channels asked for, and the device's; changed with the thread stopped)
    bool hp_ = false;
    bool playing_ = false;  // (open() found a device: the mirror records)
    bool started_ = false;  // (nothing played alone before the game's first vsync)
    ::rac::audio::VsyncMix mix_;  // (one vsync in the device's form, limited)
    std::FILE* dump_ = nullptr;
    const bool stats_ = std::getenv("RAC2_AUDIO_STATS") != nullptr;
    int st_n_ = 0, st_alone_ = 0, st_dropped_ = 0, st_empty_ = 0;
};
#endif

bool parse_args(int argc, char** argv, Options& opt) {
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--frames") == 0 && i + 1 < argc) {
            char* end = nullptr;
            opt.frames = std::strtol(argv[++i], &end, 10);
            if (!end || *end || opt.frames < 0) return false;
        } else if (std::strcmp(argv[i], "--debug-tools") == 0) {
            opt.debug_tools = "Profiler";
        } else if (std::strncmp(argv[i], "--debug-tools=", 14) == 0) {
            opt.debug_tools = argv[i] + 14;
        } else if (argv[i][0] != '-' && opt.iso.empty()) {
            opt.iso = argv[i];
        } else {
            return false;
        }
    }
    return true;
}

// The disc image when none is given: RAC2_ISO, else the one the setup was given (assets/iso-path.txt, tools/setup.py),
// looked up from the working directory and from the repository the program was built in (build/'s parent).
std::string default_iso() {
    if (const char* e = std::getenv("RAC2_ISO"); e != nullptr && *e != 0) return e;
    std::vector<std::filesystem::path> roots{std::filesystem::current_path()};
    if (const std::filesystem::path exe = platform::executable_path(); !exe.empty()) roots.push_back(exe.parent_path().parent_path());
    for (const std::filesystem::path& root : roots) {
        std::FILE* f = platform::open_file(root / "assets" / "iso-path.txt", "rb");
        if (f == nullptr) continue;
        char line[4096] = {};
        const bool got = std::fgets(line, sizeof line, f) != nullptr;
        std::fclose(f);
        if (!got) continue;
        std::string p(line);
        while (!p.empty() && (p.back() == '\n' || p.back() == '\r')) p.pop_back();
        std::error_code ec;
        if (!p.empty() && std::filesystem::is_regular_file(std::filesystem::path(p), ec)) return p;
    }
    return {};
}

// The window's frame-rate cap (Options > Graphics > Frame Rate Cap): the frame's slot slept to 0.5 ms before it, then
// yielded to (as the game's pacing, game.cpp); late by more than a frame, the slots start again from now.
class FrameCap {
public:
    void wait(int fps) {
        using clock = std::chrono::steady_clock;
        const auto now = clock::now();
        if (fps <= 0) {
            next_ = now;
            return;
        }
        const auto period = std::chrono::nanoseconds(1000000000LL / fps);
        next_ += period;
        if (now > next_) {
            if (now > next_ + period) next_ = now;
            return;
        }
        if (next_ - now > std::chrono::microseconds(1000)) std::this_thread::sleep_until(next_ - std::chrono::microseconds(500));
        while (clock::now() < next_) std::this_thread::yield();
    }

private:
    std::chrono::steady_clock::time_point next_ = std::chrono::steady_clock::now();
};

// The window's presents measured, as rac1-native's "[display] presents": one line from 2 s to 22 s after the start and
// after each change of V-Sync or the cap - the presents a second, the time between them (median, 5th and 95th
// percentile), how long the present took (a present that waits for the display holds the queue the GS's drawing submits
// to: docs/pacing.md), the game's pictures shown twice and never shown (V-Sync off, or at the cap of 30: every 2nd one
// is meant to be skipped), the game's vsyncs a second and what paces them.
class PresentReport {
public:
    void presented(std::chrono::steady_clock::time_point t0, std::uint64_t vsyncs, std::uint64_t pictures, bool vsync, int cap, bool locked,
                   float speed = 1.0f, int queued = 0, double wait_ms = 0.0) {
        using clock = std::chrono::steady_clock;
        const auto now = clock::now();
        if (vsync != vsync_ || cap != cap_ || speed != speed_) {
            vsync_ = vsync;
            cap_ = cap;
            speed_ = speed;
            start_ = now;
            done_ = false;
            gaps_.clear();
            waits_.clear();
            before_ = 0.0;
            held_.fill(0);
            run_ = 0;
        }
        const double since = std::chrono::duration<double>(now - start_).count();
        if (!done_ && since >= 2.0) {
            if (gaps_.empty() && waits_.empty()) {
                vsyncs0_ = vsyncs;
                again_ = skipped_ = 0;
            } else {
                gaps_.push_back(std::chrono::duration<double, std::milli>(now - last_).count());
                again_ += pictures == pictures_;
                skipped_ += pictures > pictures_ + 1 ? pictures - pictures_ - 1 : 0;
                if (pictures != pictures_) {  // (a picture's presents: how evenly the pictures stay, beyond the counts)
                    if (run_ > 0) ++held_[std::min(run_, kHeld) - 1];
                    run_ = 0;
                }
                ++run_;
            }
            waits_.push_back(std::chrono::duration<double, std::milli>(now - t0).count());
            before_ += wait_ms;
            if (since >= 22.0 && !gaps_.empty()) {
                done_ = true;
                std::vector<double> g = gaps_;
                std::sort(g.begin(), g.end());
                double wsum = 0.0, wmax = 0.0;
                for (double w : waits_) wsum += w, wmax = std::max(wmax, w);
                const double secs = std::chrono::duration<double>(now - start_).count() - 2.0;
                std::fprintf(stderr, "[display] V-Sync %s, cap %d, game speed %.2f: %.1f presents a second, between them median %.2f ms, p5 %.2f, p95 %.2f; "
                             "the present took %.2f ms mean, %.2f max; the game's pictures %llu shown again, %llu never shown; the game %.2f vsyncs a second, %s\n",
                             vsync ? "on" : "off", cap, static_cast<double>(speed_), static_cast<double>(waits_.size()) / secs, g[g.size() / 2], g[g.size() * 5 / 100],
                             g[g.size() * 95 / 100], wsum / static_cast<double>(waits_.size()), wmax, static_cast<unsigned long long>(again_),
                             static_cast<unsigned long long>(skipped_),
                             static_cast<double>(vsyncs - vsyncs0_) / secs, locked ? "on the display's refresh" : "on its own clock");
                std::fprintf(stderr, "[display] before the input was read the frame waited %.2f ms mean; %s\n", before_ / static_cast<double>(waits_.size()),
                             queued > 0 ? ("at most " + std::to_string(queued) + " frames in the queue").c_str() : "no limit to the frames in the queue");
                std::fprintf(stderr, "[display] each picture presented 1, 2, .. %d or more times:", kHeld);
                for (const std::uint64_t n : held_) std::fprintf(stderr, " %llu", static_cast<unsigned long long>(n));
                std::fprintf(stderr, "\n");
            }
        }
        last_ = now;
        pictures_ = pictures;
    }

private:
    std::chrono::steady_clock::time_point start_ = std::chrono::steady_clock::now(), last_{};
    bool vsync_ = false, done_ = false;
    int cap_ = -1;
    float speed_ = 1.0f;
    static constexpr int kHeld = 8;
    std::array<std::uint64_t, kHeld> held_{};
    int run_ = 0;
    std::uint64_t vsyncs0_ = 0, pictures_ = 0, again_ = 0, skipped_ = 0;
    std::vector<double> gaps_, waits_;
    double before_ = 0.0;  // (the waits before the input was read, summed: Renderer::wait_frame)
};

// The window's frames on the game's pictures (main's loop: V-Sync off, or a display the game is not locked to). At full
// speed they come evenly, on the game's clock, and each is shown as it comes. When the host cannot keep up they come as
// the GS threads finish them, unevenly - the game's 30 frames a second: 30 ms of drawing for a frame, 5 ms for its second
// vsync -: each is then held until the average interval since the previous one was shown (at most that long after it
// came), so a slower game is shown at an even rate, up to an interval later. Never faster than the game's vsyncs.
class PictureSlot {
public:
    // The picture `count` (every `every` vsyncs) taken; `fresh` false: none came in time (a load).
    void wait(std::uint64_t count, int every, bool fresh) {
        using clock = std::chrono::steady_clock;
        const auto now = clock::now();
        const double floor = kVsyncMs * every;
        if (!fresh || count == count_ || !on_) {
            ema_ = floor;
            have_ = false;
            count_ = count;
            return;
        }
        if (have_) {
            const double gap = std::chrono::duration<double, std::milli>(now - came_).count() / static_cast<double>(std::max<std::uint64_t>(1, (count - count_ + every - 1) / every));
            ema_ += (std::min(gap, floor * 4.0) - ema_) * 0.0625;
        }
        const double e = std::max(ema_, floor);
        auto target = now;
        if (have_) {
            const auto slot = shown_ + std::chrono::duration_cast<clock::duration>(std::chrono::duration<double, std::milli>(e));
            const auto latest = now + std::chrono::duration_cast<clock::duration>(std::chrono::duration<double, std::milli>(e));
            target = std::max(now, std::min(slot, latest));
        }
        if (target - now > std::chrono::microseconds(1000)) std::this_thread::sleep_until(target - std::chrono::microseconds(500));
        while (clock::now() < target) std::this_thread::yield();
        came_ = now;
        shown_ = target;
        count_ = count;
        have_ = true;
    }

private:
    static constexpr double kVsyncMs = 1000.0 / 60.0;
    const bool on_ = std::getenv("RAC2_WINDOW_SMOOTH") == nullptr || std::atoi(std::getenv("RAC2_WINDOW_SMOOTH")) != 0;
    std::chrono::steady_clock::time_point came_{}, shown_{};
    std::uint64_t count_ = 0;
    double ema_ = kVsyncMs;
    bool have_ = false;
};

#ifdef RAC2_HAVE_GAME
// The controller from the keyboard, the mouse and every gamepad, through the bindings (host/controls.h, Options > PC
// Controls). The vibration goes to the pad last used.
struct Input {
    // Every gamepad is opened (at the start and when one is plugged in, whenever: in play, paused, in a menu, in a movie:
    // the host's frame reads them all) and read (merged: controls::merge_pad). `pad` is the one whose labels the PC
    // Controls page shows and which vibrates: the one plugged in last, then the last one that started being used
    // (controls::follow_pad); a pad removed gives it to the first left.
    std::vector<SDL_Gamepad*> pads;
    std::vector<bool> held;      // by pads' index: whether it held anything the last frame (controls::pad_held)
    SDL_Gamepad* pad = nullptr;  // the one last used (its vibration, its labels on the PC Controls page)
    std::vector<SDL_GUID> unmapped;  // the joysticks with no gamepad mapping already logged (once each)
    bool captured = false;       // the cursor captured (Mouse Look): its movement is the mouse's stick bindings
    bool swallow_click = false;  // the click that captured it, not passed to the game until released
    float mouse_x = 0.0f, mouse_y = 0.0f;  // the captured cursor's movement since the last frame (pixels)
    controls::WheelPulse wheel;  // the wheel's notches, as presses

    void open_all() {
        int n = 0;
        SDL_JoystickID* ids = SDL_GetGamepads(&n);
        for (int i = 0; ids != nullptr && i < n; ++i) {
            bool have = false;
            for (SDL_Gamepad* g : pads) have |= SDL_GetGamepadID(g) == ids[i];
            if (have) continue;
            if (SDL_Gamepad* g = SDL_OpenGamepad(ids[i])) {
                std::fprintf(stderr, "rac2-native: gamepad %s\n", SDL_GetGamepadName(g));
                pads.push_back(g);
                held.push_back(true);  // (taken by a press only once let go: a button held as it is plugged in is not one)
                if (pad == nullptr) pad = g;
            }
        }
        SDL_free(ids);
        ids = SDL_GetJoysticks(&n);  // (the joysticks SDL does not know as gamepads: said once)
        for (int i = 0; ids != nullptr && i < n; ++i) joystick_added(ids[i]);
        SDL_free(ids);
    }
    // A gamepad plugged in (SDL_EVENT_GAMEPAD_ADDED): opened, and the one used from now
    void added(SDL_JoystickID id) {
        open_all();
        for (SDL_Gamepad* g : pads)
            if (SDL_GetGamepadID(g) == id) pad = g;
    }
    // A joystick plugged in (SDL_EVENT_JOYSTICK_ADDED, also sent for gamepads): one with no gamepad mapping cannot be read
    // (the bindings name the gamepad's buttons); logged once (a mapping for it: gamecontrollerdb.txt, load_mappings)
    void joystick_added(SDL_JoystickID id) {
        if (SDL_IsGamepad(id)) return;
        const SDL_GUID guid = SDL_GetJoystickGUIDForID(id);
        for (const SDL_GUID& u : unmapped)
            if (std::memcmp(u.data, guid.data, sizeof guid.data) == 0) return;
        unmapped.push_back(guid);
        char text[33];
        SDL_GUIDToString(guid, text, sizeof text);
        const char* name = SDL_GetJoystickNameForID(id);
        std::fprintf(stderr, "rac2-native: joystick %s has no gamepad mapping (GUID %s; a line for it in gamecontrollerdb.txt, docs/controls.md)\n",
                     name != nullptr ? name : "?", text);
    }
    // Extra gamepad mappings (SDL's controller database format, one line a pad): gamecontrollerdb.txt in the settings'
    // folder, when there is one. Before the pads are opened.
    static void load_mappings() {
        const std::string f = controls::gamepad_db_path();
        std::error_code ec;
        if (!std::filesystem::exists(f, ec)) return;
        const int n = SDL_AddGamepadMappingsFromFile(f.c_str());
        if (n < 0) std::fprintf(stderr, "rac2-native: %s: %s\n", f.c_str(), SDL_GetError());
        else std::fprintf(stderr, "rac2-native: %d gamepad mappings from %s\n", n, f.c_str());
    }
    void closed(SDL_JoystickID id) {
        for (size_t i = 0; i < pads.size(); ++i)
            if (SDL_GetGamepadID(pads[i]) == id) {
                if (pad == pads[i]) pad = nullptr;
                if (rumbled == pads[i]) {  // (its address may be the next pad's)
                    rumbled = nullptr;
                    motors = rc::PadMotors{};
                }
                SDL_CloseGamepad(pads[i]);
                pads.erase(pads.begin() + static_cast<std::ptrdiff_t>(i));
                held.erase(held.begin() + static_cast<std::ptrdiff_t>(i));
                break;
            }
        if (pad == nullptr && !pads.empty()) pad = pads.front();
    }
    controls::PadStyle style() const {
        return pad != nullptr ? controls::pad_style(SDL_GetGamepadName(pad) != nullptr ? SDL_GetGamepadName(pad) : "") : controls::PadStyle::kPlayStation;
    }

    void capture(SDL_Window* window, bool on) {
        if (captured == on) return;
        SDL_SetWindowRelativeMouseMode(window, on);
        captured = on;
        mouse_x = mouse_y = 0.0f;
    }

    // The game's vibration on the gamepad: the DualShock's big motor (0..255) the low-frequency rumble, its small one (on / off) the
    // high-frequency; renewed while it lasts (SDL stops a rumble after its duration). The game pulses the motors (on one vsync,
    // off the next): a motor stays on 100 ms after the game last asked for it.
    rc::PadMotors motors;
    std::uint64_t rumble_at = 0, small_at = 0, big_at = 0;
    std::uint8_t big_held = 0;
    // The Modern style's adaptive triggers on a DualSense (rac/control/feel.h), by SDL's effects packet (DS5EffectsState_t: +0 the parts
    // taken, 0x04 R2 and 0x08 L2; +10 R2's effect, +21 L2's, a mode and its parameters each); sent on a change, off given back once
    bool dualsense() const { return pad != nullptr && SDL_GetGamepadType(pad) == SDL_GAMEPAD_TYPE_PS5; }
    std::array<std::uint8_t, 47> effects{};
    SDL_Gamepad* effects_pad = nullptr;
    ~Input() { triggers({}); }
    void triggers(const rac::control::TriggerFeel& f) {
        if (!dualsense()) {
            effects_pad = nullptr;
            return;
        }
        if (effects_pad != pad && !f.on) return;  // (never taken: left as they are)
        std::array<std::uint8_t, 47> e{};
        e[0] = 0x04 | 0x08;
        const auto put = [&e](std::size_t at, const rac::rumble::Trigger& t) {
            const rac::dualsense::Trigger d = rac::dualsense::trigger(t.kind, t.a, t.b, t.c);
            e[at] = d.mode;
            std::copy(std::begin(d.p), std::end(d.p), e.begin() + static_cast<std::ptrdiff_t>(at) + 1);
        };
        put(10, f.on ? f.r2 : rac::rumble::Trigger{});
        put(21, f.on ? f.l2 : rac::rumble::Trigger{});
        if (effects_pad == pad && e == effects) return;
        effects = e;
        effects_pad = f.on ? pad : nullptr;
        SDL_SendGamepadEffect(pad, e.data(), static_cast<int>(e.size()));
    }

    SDL_Gamepad* rumbled = nullptr;
    void rumble(const rc::PadMotors& m, int percent) {  // (percent: Options > Display > Vibration; 0 off)
        if (pad == nullptr) return;
        if (rumbled != nullptr && rumbled != pad) {  // (the pad changed: the old one stilled)
            for (SDL_Gamepad* g : pads)
                if (g == rumbled) SDL_RumbleGamepad(g, 0, 0, 0);
            motors = rc::PadMotors{};
        }
        rumbled = pad;
        const std::uint64_t now = SDL_GetTicks();
        if (m.small) small_at = now;
        if (m.big != 0) {
            big_held = m.big;
            big_at = now;
        }
        rc::PadMotors want;
        if (percent > 0) {
            want.small = m.small || (small_at != 0 && now < small_at + 100);
            want.big = m.big != 0 ? m.big : big_at != 0 && now < big_at + 100 ? big_held : 0;
        }
        const bool same = want.small == motors.small && want.big == motors.big;
        if (same && (!(want.small || want.big != 0) || now < rumble_at + 100)) return;
        motors = want;
        rumble_at = now;
        SDL_RumbleGamepad(pad, static_cast<Uint16>(want.big * 257 * percent / 100), static_cast<Uint16>(want.small ? 0xc000 * percent / 100 : 0), want.small || want.big != 0 ? 250 : 0);
    }

    // The devices now (dt_ms since the last frame: the mouse's movement taken to a game frame's, 1/60 s). keys_free /
    // mouse_free: the debug tools' window does not have them. `chooser` (the PC Controls page's Controller row, engine
    // docs/pad-choose.md; 2026-12-15): which pads play and which leads; null, every pad merged and the last used leading.
    controls::HostState sample(bool keys_free, bool mouse_free, double dt_ms, [[maybe_unused]] void* chooser = nullptr) {
        controls::HostState s;
        if (keys_free) {
            int n = 0;
            const bool* k = SDL_GetKeyboardState(&n);
            for (int i = 0; i < n && i < static_cast<int>(s.keys.size()); ++i) s.keys[i] = k[i];
        }
        const SDL_MouseButtonFlags mb = SDL_GetMouseState(nullptr, nullptr);
        if (swallow_click && mb == 0) swallow_click = false;
        if (mouse_free && !swallow_click)
            for (int i = 0; i < controls::kMouseButtonCodes; ++i) s.mouse_buttons[i] = (mb & SDL_BUTTON_MASK(i + 1)) != 0;
        if (captured && dt_ms > 0.0) {
            const float k = static_cast<float>((1000.0 / 60.0) / std::max(dt_ms, 1.0));
            s.mouse_dx = mouse_x * k;
            s.mouse_dy = mouse_y * k;
            s.mouse_px = mouse_x;
            s.mouse_py = mouse_y;
        }
        mouse_x = mouse_y = 0.0f;
        if (mouse_free) wheel.frame(s, dt_ms);
        else wheel.clear();
        static const SDL_GamepadButton kButtons[controls::kPadButtonCodes] = {
            SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_WEST, SDL_GAMEPAD_BUTTON_NORTH,
            SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, SDL_GAMEPAD_BUTTON_BACK,
            SDL_GAMEPAD_BUTTON_START, SDL_GAMEPAD_BUTTON_GUIDE, SDL_GAMEPAD_BUTTON_LEFT_STICK,
            SDL_GAMEPAD_BUTTON_RIGHT_STICK, SDL_GAMEPAD_BUTTON_DPAD_UP, SDL_GAMEPAD_BUTTON_DPAD_RIGHT,
            SDL_GAMEPAD_BUTTON_DPAD_DOWN, SDL_GAMEPAD_BUTTON_DPAD_LEFT,
        };
        static const SDL_GamepadAxis kAxes[controls::kPadAxisCodes] = {
            SDL_GAMEPAD_AXIS_LEFTX, SDL_GAMEPAD_AXIS_LEFTY, SDL_GAMEPAD_AXIS_RIGHTX, SDL_GAMEPAD_AXIS_RIGHTY,
            SDL_GAMEPAD_AXIS_LEFT_TRIGGER, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER,
        };
        std::vector<bool> now(pads.size(), false);
#if RAC2_PAD_CHOOSE
        std::vector<rac::pad::Present> present;
#endif
        for (size_t p = 0; p < pads.size(); ++p) {
            SDL_Gamepad* g = pads[p];
            bool b[controls::kPadButtonCodes];
            float a[controls::kPadAxisCodes];
            for (int i = 0; i < controls::kPadButtonCodes; ++i) b[i] = SDL_GetGamepadButton(g, kButtons[i]);
            for (int i = 0; i < controls::kPadAxisCodes; ++i) {
                const float v = static_cast<float>(SDL_GetGamepadAxis(g, kAxes[i])) / 32767.0f;
                a[i] = i >= controls::kAxisLeftTrigger ? std::clamp(v, 0.0f, 1.0f) * 2.0f - 1.0f : std::clamp(v, -1.0f, 1.0f);
            }
            now[p] = controls::pad_held(b, a);
#if RAC2_PAD_CHOOSE
            if (chooser != nullptr) {  // (the chooser's layout is this one: GLFW's buttons and axes, triggers -1 .. 1)
                rac::pad::Present pr;
                pr.handle = static_cast<int>(SDL_GetGamepadID(g));
                char guid[33];
                SDL_GUIDToString(SDL_GetGamepadGUIDForID(SDL_GetGamepadID(g)), guid, sizeof guid);
                pr.guid = guid;
                if (const char* nm = SDL_GetGamepadName(g)) pr.name = nm;
                std::copy(std::begin(b), std::end(b), pr.buttons);
                std::copy(std::begin(a), std::end(a), pr.axes);
                present.push_back(std::move(pr));
                continue;
            }
#endif
            controls::merge_pad(s, b, a);
        }
#if RAC2_PAD_CHOOSE
        if (chooser != nullptr) {
            auto& ch = *static_cast<rac::pad::Chooser*>(chooser);
            ch.update(present);
            for (const int h : ch.pads(1))
                for (const rac::pad::Present& pr : present)
                    if (pr.handle == h) controls::merge_pad(s, pr.buttons, pr.axes);
            pad = nullptr;
            for (SDL_Gamepad* g : pads)
                if (static_cast<int>(SDL_GetGamepadID(g)) == ch.lead(1)) pad = g;
            held = std::move(now);
            return s;
        }
#endif
        int current = -1;
        for (size_t p = 0; p < pads.size(); ++p)
            if (pads[p] == pad) current = static_cast<int>(p);
        current = controls::follow_pad(current, held, now);  // (the one last used)
        pad = current >= 0 ? pads[static_cast<size_t>(current)] : nullptr;
        held = std::move(now);
        return s;
    }

    static rc::PadState to_pad(const controls::PadOutput& o) {
        rc::PadState p;
        p.connected = true;
        p.buttons = o.held;
        p.lx = controls::axis_byte(o.lx);
        p.ly = controls::axis_byte(o.ly);
        p.rx = controls::axis_byte(o.rx);
        p.ry = controls::axis_byte(o.ry);
        p.next_weapon = o.next_weapon;
        p.prev_weapon = o.prev_weapon;
        return p;
    }
};
#endif

// The view's shape (Options > Graphics > Aspect Ratio): 4:3 (the PS2's), 16:9, or the window's (the display's, full
// screen) between 4:3 and 32:9. Wider than 4:3, the game's view widens (Hor+) and its 2D keeps its shape
// (rc::set_view_aspect).
void setenv_portable(const char* name, const char* value) {
#ifdef _WIN32
    _putenv_s(name, value);
#else
    setenv(name, value, 0);
#endif
}

float window_aspect(SDL_Window* window, const Settings& settings) {
    if (settings.aspect == 0) return 4.0f / 3.0f;
    if (settings.aspect == 1) return 16.0f / 9.0f;
    int w = 0, h = 0;
    if (!SDL_GetWindowSizeInPixels(window, &w, &h) || w <= 0 || h <= 0) return 4.0f / 3.0f;
    return std::clamp(static_cast<float>(w) / static_cast<float>(h), 4.0f / 3.0f, 32.0f / 9.0f);
}

// The picture's box in the window: the view's shape (black bars), or the window's own (Fit to Screen: Stretch).
float picture_aspect(SDL_Window* window, const Settings& settings, float view) {
    int w = 0, h = 0;
    if (settings.fit == 0 || !SDL_GetWindowSizeInPixels(window, &w, &h) || w <= 0 || h <= 0) return view;
    return static_cast<float>(w) / static_cast<float>(h);
}

// The display of Options > Graphics > Monitor (the saved name's, else the primary): its index in SDL's list, its id.
int monitor_index(const Settings& settings, SDL_DisplayID& id) {
    int n = 0, at = -1, primary = 0;
    SDL_DisplayID* ids = SDL_GetDisplays(&n);
    for (int i = 0; i < n; ++i) {
        if (ids[i] == SDL_GetPrimaryDisplay()) primary = i;
        const char* name = SDL_GetDisplayName(ids[i]);
        if (at < 0 && !settings.monitor_name.empty() && name != nullptr && settings.monitor_name == name) at = i;
    }
    if (at < 0) at = primary;
    id = ids != nullptr && at < n ? ids[at] : SDL_GetPrimaryDisplay();
    SDL_free(ids);
    return at;
}

// The window's size in a window (Options > Graphics > Window Size): the chosen one, else the display's shape at 85% of
// its usable height (1280 x 896 when unknown).
void window_size(const Settings& settings, SDL_DisplayID d, int& win_w, int& win_h) {
    if (settings.window_size >= 0 && settings.window_size < Settings::kSizeCount) {
        win_w = Settings::kSizes[settings.window_size].w;
        win_h = Settings::kSizes[settings.window_size].h;
        return;
    }
    win_w = 1280;
    win_h = 896;
    const SDL_DisplayMode* mode = d != 0 ? SDL_GetDesktopDisplayMode(d) : nullptr;
    SDL_Rect usable{};
    if (mode != nullptr && mode->w > 0 && mode->h > 0 && SDL_GetDisplayUsableBounds(d, &usable) && usable.h > 0) {
        const float shape = static_cast<float>(mode->w) / static_cast<float>(mode->h);
        win_h = static_cast<int>(static_cast<float>(usable.h) * 0.85f);
        win_w = static_cast<int>(static_cast<float>(win_h) * shape);
        if (win_w > usable.w * 95 / 100) {
            win_w = usable.w * 95 / 100;
            win_h = static_cast<int>(static_cast<float>(win_w) / shape);
        }
    }
}

int run(const Options& opt) {
    Settings settings;
#ifdef RAC2_HAVE_GAME
    // a new install starts in the system's language (Options > Audio and Language changes it); not in a test's run (--frames),
    // which stays in English on any PC
    if (!settings.load() && opt.frames < 0 && !opt.iso.empty() &&
        settings.first_start(controls::controls_path(), rac2::platform::system_language())) {
        std::fprintf(stderr, "rac2-native: first start: the texts in %s (the system's language: %s)\n",
                     language_code(settings.text_language_value()), rac2::platform::system_language().c_str());
        settings.save();
    }
#else
    settings.load();
#endif
    // (Linux: Options > Display > Video Driver, before SDL starts; SDL_VIDEO_DRIVER wins)
#ifdef __linux__
    if (settings.video_driver != 0) SDL_SetHint(SDL_HINT_VIDEO_DRIVER, Settings::kVideoDrivers[std::clamp(settings.video_driver, 0, 2)]);
#endif
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD | SDL_INIT_AUDIO)) {
        std::fprintf(stderr, "rac2-native: SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    std::fprintf(stderr, "rac2-native: video driver %s\n", SDL_GetCurrentVideoDriver() != nullptr ? SDL_GetCurrentVideoDriver() : "?");
    // the window on its display (Options > Graphics: Monitor, Window Size), centred
    if (std::getenv("RAC2_RENDERER") == nullptr) setenv_portable("RAC2_RENDERER", settings.renderer != 0 ? "mrp" : "replica");
    SDL_DisplayID display = 0;
    settings.monitor = monitor_index(settings, display);
    int win_w = 1280, win_h = 896;
    window_size(settings, display, win_w, win_h);
    render::Api api = render::choose_api(settings.graphics_api != 0);  // (RAC2_RENDERER, Options > Display > Renderer; else Metal on macOS, Vulkan)
    // (vulkan, d3d12, metal name the API alone: the frame, which the GS core and the game's draws read in this variable, is the settings')
    if (const char* r = std::getenv("RAC2_RENDERER"); r == nullptr || (std::strcmp(r, "mrp") != 0 && std::strcmp(r, "replica") != 0))
        setenv_portable("RAC2_RENDERER", settings.renderer != 0 ? "mrp" : "replica");
    // (the engine's device, Direct3D 12's, draws MXAO alone: HBAO's place is taken by it there; docs/d3d12.md)
    const auto ao_mode = [&] { return api == render::Api::D3D12 && settings.ao_applied() > 2 ? 1 : settings.ao_applied(); };
    const auto make_window = [&](render::Api for_api) -> SDL_Window* {
        SDL_PropertiesID wp = SDL_CreateProperties();
        SDL_SetStringProperty(wp, SDL_PROP_WINDOW_CREATE_TITLE_STRING, "Ratchet & Clank: Going Commando — rac2-native");
        SDL_SetNumberProperty(wp, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, win_w);
        SDL_SetNumberProperty(wp, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, win_h);
        SDL_SetNumberProperty(wp, SDL_PROP_WINDOW_CREATE_X_NUMBER, SDL_WINDOWPOS_CENTERED_DISPLAY(display));
        SDL_SetNumberProperty(wp, SDL_PROP_WINDOW_CREATE_Y_NUMBER, SDL_WINDOWPOS_CENTERED_DISPLAY(display));
        SDL_SetNumberProperty(wp, SDL_PROP_WINDOW_CREATE_FLAGS_NUMBER,
                              static_cast<Sint64>(render::window_flags(for_api) | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY));
        // full screen from its creation, not made so after it: on GNOME's Wayland a window made full screen once the renderer
        // has drawn into it commits a frame of its old size before the compositor's new configuration is acknowledged, and
        // the compositor closes the connection ("Wayland display connection closed by server")
        SDL_SetBooleanProperty(wp, SDL_PROP_WINDOW_CREATE_FULLSCREEN_BOOLEAN, settings.fullscreen != 0);
        SDL_Window* w = SDL_CreateWindowWithProperties(wp);
        SDL_DestroyProperties(wp);
        if (w == nullptr) {
            std::fprintf(stderr, "rac2-native: SDL_CreateWindow: %s\n", SDL_GetError());
            return nullptr;
        }
        // (X11 through XWayland may take the creation's full screen as a maximized window: asked again, before any drawing)
        if (settings.fullscreen != 0) SDL_SetWindowFullscreen(w, true);
        SDL_SyncWindow(w);  // (its size and state as the compositor has them, before the renderer's swap chain)
        return w;
    };
    SDL_Window* window = make_window(api);
    if (window == nullptr) {
        SDL_Quit();
        return 1;
    }

    int status = 0;
    std::string gpu_failure;  // why nothing can be drawn any more (Renderer::failure)
    std::filesystem::path gpu_report;  // (and the file that says so, for us)
    {
        std::string error;
        render::set_gpu_choice(settings.gpu_name, settings.gpu_uuid);  // (Options > Display > GPU; RAC2_GPU wins)
        std::unique_ptr<render::Renderer> renderer = render::create_renderer(api, window, error);
        if (!renderer && api == render::Api::D3D12) {  // (Vulkan then, in a window of its own; the saved choice stays)
            std::fprintf(stderr, "rac2-native: Vulkan instead of Direct3D 12: %s\n", error.c_str());
            error.clear();
            SDL_DestroyWindow(window);
            api = render::Api::Vulkan;
            window = make_window(api);
            if (window != nullptr) renderer = render::create_renderer(api, window, error);
            else error = "no window";
        }
        if (!renderer) {
            std::fprintf(stderr, "rac2-native: %s: %s\n", render::api_name(api), error.c_str());
            status = 1;
        } else {
            std::fprintf(stderr, "rac2-native: GPU %.*s (%s)\n", static_cast<int>(renderer->device_name().size()),
                         renderer->device_name().data(), render::api_name(api));
            rac::crash::set(rac::crash::Field::kRenderer, render::api_name(api));
            rac::crash::set(rac::crash::Field::kGpu, std::string(renderer->device_name()).c_str());
            rac::crash::set(rac::crash::Field::kDriver, renderer->driver_text().c_str());
            DebugOverlay overlay(window, *renderer);
            if (!overlay.ok()) std::fprintf(stderr, "rac2-native: the debug overlay failed to start\n");
            if (const char* a = std::getenv("RAC2_AA")) settings.aa = std::clamp(std::atoi(a), 0, 1);  // (wins for this run)
            renderer->set_antialias(settings.aa);
            renderer->set_vsync(settings.vsync != 0);
            float view_aspect = window_aspect(window, settings);  // (the game's view)
            float aspect = picture_aspect(window, settings, view_aspect);  // (the picture's box)
            {
                int pw = 0, ph = 0;
                SDL_GetWindowSizeInPixels(window, &pw, &ph);
                static const char* const kAspectNames[] = {"4:3", "16:9", "Fill Screen"};
                std::fprintf(stderr, "rac2-native: window %dx%d on %s, the view %.3f:1 (%s), %s\n", pw, ph, SDL_GetDisplayName(display), view_aspect,
                             kAspectNames[std::clamp(settings.aspect, 0, 2)], settings.fit != 0 ? "stretched" : "black bars");
            }
#ifdef RAC2_HAVE_GAME
            rc::mc_set_rc1_saves(settings.rc1_saves);
            rc::mc_want_rc1_saves(settings.earlier_saves != 0);
            rc::mc_use_player_card();
            rac::kept::Kept kept(kKeptMagic);  // (the settings kept with each save; outlives the game's thread)
            rc::mc_keep_settings(&kept);
            if (const char* h = std::getenv("RAC2_HUD")) settings.hud = Settings::hud_number(std::atoi(h));  // (wins for this run)
            rc::set_view_aspect(view_aspect);
            rc::set_view_fov(settings.fov_scale());
            rc::set_skip_intro(settings.skip_intro != 0);
            rc::set_skip_scenes(settings.skip_cutscenes != 0); rc::set_fast_fades(settings.fades != 0); rc::set_vendor_buy_all(settings.vendor_buy_all != 0); rc::set_quick_rings(settings.quick_rings != 0);
            game::quick_tap_set(settings.quick_tap_slots());
            game::laser_mines_set(settings.laser_mines != 0);
            rc::set_bug_fix(rc::kFixMuseumExit, settings.bugfix_museum_exit != 0);
            rc::set_bug_fix(rc::kFixSinking, settings.bugfix_sinking != 0);
            rc::set_bug_fix(rc::kFixOutfitMessage, settings.bugfix_outfit_message != 0);
            rc::set_bug_fix(rc::kFixCameraShots, settings.bugfix_camera_shots != 0);
            rc::set_bug_fix(rc::kFixAranosWrench, settings.bugfix_aranos_wrench != 0);
            game::fireboots_set(settings.fireboots != 0);
            rc::set_hud_aspect(settings.hud_aspect());
            languages_set(settings.text_language_value(), settings.voice_language_value()); corrected_texts_set(settings.corrected_texts != 0);
#endif

            // the settings changed (the overlay's, the game menu's, F11): applied and saved (the resolution: each frame, below)
            int shown_monitor = settings.monitor, shown_size = settings.window_size;
            std::function<void(bool)> full_textures;  // (the game's GPU GS's Texture Detail, once it is made)
            std::function<void(int, int)> ambient_occlusion;  // (and its Ambient Occlusion)
            std::function<void(int, int)> sun_look;  // (and its Dynamic Shadows and Sun Rays)
            auto apply_settings = [&] {
                if (full_textures) full_textures(settings.texture_detail == 0);
                if (ambient_occlusion) ambient_occlusion(ao_mode(), settings.ao_intensity_value());
                if (sun_look) sun_look(settings.sun_shadows_applied(), settings.sun_rays_applied());
                renderer->set_antialias(settings.aa);
                renderer->set_vsync(settings.vsync != 0);
                const bool full = (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) != 0;
                // another display: the window over there (out of full screen for the move, back after); its name kept
                if (settings.monitor != shown_monitor) {
                    int n = 0;
                    SDL_DisplayID* ids = SDL_GetDisplays(&n);
                    if (ids != nullptr && settings.monitor >= 0 && settings.monitor < n) {
                        const SDL_DisplayID d = ids[settings.monitor];
                        if (const char* name = SDL_GetDisplayName(d)) settings.monitor_name = name;
                        if (full) SDL_SetWindowFullscreen(window, false);
                        int w = 0, h = 0;
                        window_size(settings, d, w, h);
                        SDL_SetWindowSize(window, w, h);
                        SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED_DISPLAY(d), SDL_WINDOWPOS_CENTERED_DISPLAY(d));
                        if (full) SDL_SetWindowFullscreen(window, true);
                    }
                    SDL_free(ids);
                    shown_monitor = settings.monitor;
                }
                if (settings.window_size != shown_size) {  // (the window's size, kept for when it leaves full screen)
                    int w = 0, h = 0;
                    window_size(settings, SDL_GetDisplayForWindow(window), w, h);
                    SDL_SetWindowSize(window, w, h);
                    if (!full) {
                        const SDL_DisplayID d = SDL_GetDisplayForWindow(window);
                        SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED_DISPLAY(d), SDL_WINDOWPOS_CENTERED_DISPLAY(d));
                    }
                    shown_size = settings.window_size;
                }
                if (full != (settings.fullscreen != 0)) SDL_SetWindowFullscreen(window, settings.fullscreen != 0);
#ifdef RAC2_HAVE_GAME
                // (the file holds the player's general settings, not those of the save loaded: host/kept_settings.h)
                kept.choose(kept_values(settings));
                Settings file = settings;
                kept_apply(kept.general(), file);
                file.save();
#else
                settings.save();
#endif
            };
            overlay.set_settings(&settings, apply_settings, &aspect);
#ifdef RAC2_HAVE_GAME
            std::unique_ptr<render::GsRenderer> gpu_gs;  // (outlives the game's thread)
            Audio audio;  // (outlives the game's thread: declared before it)
            const char* const env_mix = std::getenv("RAC2_AUDIO_MIX");
            const char* const env_channels = std::getenv("RAC2_AUDIO_CHANNELS");
            auto audio_hp = [&] { return env_mix != nullptr ? std::strcmp(env_mix, "hp") == 0 : settings.audio_mix != 0; };
            auto audio_channels = [&] {
                const int n = env_channels != nullptr ? std::atoi(env_channels) : settings.audio_channels();
                return n == 6 || n == 8 ? n : 2;
            };
            ExitMenu exit_menu;  // (before the game: its thread reads the page)
            GraphicsMenu graphics_menu(settings);  // (the same: the game's thread reads its rows)
            graphics_menu.set_gpus(render::gpu_devices());  // (the GPU row's values: the devices the renderer saw)
            graphics_menu.set_running_api(api == render::Api::D3D12 ? 1 : 0);
            ControlsMenu controls_menu;            // (Options > PC Controls: the same)
            const auto kept_now = [&settings, &controls_menu] {
                rac::kept::Values v = kept_values(settings);
                v.merge(kept_values(controls_menu.control_settings()));
                return v;
            };
            kept.start(kept_now());
            controls_menu.keep_with(&kept);
            DisplayPace display_pace;
            std::unique_ptr<GameThread> game;
            Input input;
            rc::MenuPicture menu_picture;
            MenuMouse menu_mouse;  // (the mouse in the game's menus: docs/menu-mouse.md)
            std::vector<std::uint32_t> picture;
            int pw = 0, ph = 0;
            std::uint64_t serial = 0;
            std::vector<std::uint32_t> movie;  // a movie's picture (runtime/ipu/movie_hw), when one plays
            int mw = 0, mh = 0;
            std::uint64_t movie_serial = 0;
            if (!opt.iso.empty()) {
                // (testing) RAC2_MOVIES=0: the movies skipped, as rac2-boot does, so that the tests' pad scripts keep their timing
                if (const char* m = std::getenv("RAC2_MOVIES"); m != nullptr && std::strcmp(m, "0") == 0) movie_hw_enable(false);
                audio.open(audio_channels(), audio_hp());
                game = std::make_unique<GameThread>();
                std::string game_error;
                // (Options > Graphics > Renderer, taken here: the runtime reads RAC2_RENDERER, which wins when set)
                if (std::getenv("RAC2_RENDERER") == nullptr) setenv_portable("RAC2_RENDERER", settings.renderer != 0 ? "mrp" : "replica");
                if (std::getenv("RAC2_SOFT_GS") == nullptr) {  // (RAC2_SOFT_GS=1: the software GS, the reference)
                    gpu_gs = render::create_gpu_gs(*renderer, game_error);
                    if (!gpu_gs) std::fprintf(stderr, "rac2-native: the GPU GS failed (%s): the software GS draws\n", game_error.c_str());
                    if (render::GsRenderer* const g = gpu_gs.get()) {
                        full_textures = [g](bool on) { g->set_full_textures(on); };
                        ambient_occlusion = [g](int mode, int intensity) { g->set_ambient_occlusion(mode, intensity); };
                        sun_look = [g](int shadows, int rays) {
                            g->set_sun_shadows(shadows), g->set_sun_rays(rays);
                            mrp::g_sun_wanted.store(shadows != 0 || rays != 0, std::memory_order_relaxed);
                        };
                    }
                    if (gpu_gs) {  // (RAC2_SCALE, when set, the replica's resolution for this run; else the Render Resolution's: below)
                        if (const char* sc = std::getenv("RAC2_SCALE")) gpu_gs->set_scale(std::clamp(std::atoi(sc), 1, 5));
                        gpu_gs->set_full_textures(settings.texture_detail == 0);
                        gpu_gs->set_ambient_occlusion(ao_mode(), settings.ao_intensity_value());
                        sun_look(settings.sun_shadows_applied(), settings.sun_rays_applied());
                    }
                    game->set_backend(gpu_gs.get());
                }
                // the progress for the launcher (host/progress.h): RAC2_PROGRESS=<file> elsewhere, =0 none
                if (const char* pr = std::getenv("RAC2_PROGRESS"); pr != nullptr) {
                    if (std::strcmp(pr, "0") != 0) progress_enable(pr);
                } else if (const std::filesystem::path d = platform::data_dir(); !d.empty()) {
                    progress_enable((d / "progress.json").string());
                }
                graphics_menu.attach({controls_menu.page()}, exit_menu.page());  // (Options > Display, Graphics, PC Controls, Language, Exit to Desktop in the game's pause menu)
                if (!game->start(opt.iso, game_error)) {
                    std::fprintf(stderr, "rac2-native: %s\n", game_error.c_str());
                    status = 1;
                    game.reset();
                }
                Input::load_mappings();
                input.open_all();
            }
            if (game) {  // the player's changes in the game's Options > Graphics, once a frame
                overlay.add_draw_hook([&graphics_menu, &aspect, apply_settings] {
                    std::vector<std::string> monitors;  // (the Monitor row's values)
                    int n = 0;
                    SDL_DisplayID* ids = SDL_GetDisplays(&n);
                    for (int i = 0; ids != nullptr && i < n; ++i) {
                        const char* name = SDL_GetDisplayName(ids[i]);
                        monitors.emplace_back(name != nullptr ? name : "?");
                    }
                    SDL_free(ids);
                    if (graphics_menu.sync(std::move(monitors), aspect)) apply_settings();
                });
            }
#else
            if (!opt.iso.empty()) std::fprintf(stderr, "rac2-native: built without the generated code (tools/recomp/recomp.py): no game\n");
#endif
#ifdef RAC2_DEVTOOLS
            devtools::set_host({window, &settings, &aspect});
            if (!opt.debug_tools.empty()) devtools::open_at(opt.debug_tools.c_str());
#ifdef RAC2_HAVE_GAME
            overlay.add_draw_hook([&game] { devtools::draw(game.get()); });
#else
            overlay.add_draw_hook([] { devtools::draw(nullptr); });
#endif
#endif
            long frames = 0;
            bool running = status == 0;
            FrameCap cap;
            FrameQueue frame_queue;
            int queued = 0;  // (its limit; 0: none)
            double wait_ms = 0.0;  // (this frame's wait before the input was read)
#ifdef RAC2_HAVE_GAME
            PresentReport presents;
            std::uint64_t shown_pic = 0;  // (the game's last picture shown: its serial)
            PictureSlot picture_slot;
#endif
            // (--frames: the game's vsyncs, as rac2-boot's, whatever the window's refresh; no game, the window's frames)
            auto counted = [&]() -> long {
#ifdef RAC2_HAVE_GAME
                if (game) return static_cast<long>(game->vsyncs());
#endif
                return frames;
            };
            while (running && (opt.frames < 0 || counted() < opt.frames)) {
                gpu_failure = renderer->failure();
                if (!gpu_failure.empty()) {  // (nothing more can be drawn: closed as by the player, then said - never a frozen picture)
                    std::fprintf(stderr, "rac2-native: the graphics driver stopped (%s): closing the game\n", gpu_failure.c_str());
                    status = 1;
                    gpu_report = rac::crash::report(gpu_failure.c_str());
                    break;
                }
                prof::frame_mark();
                prof::Phases phase;  // (the frame's phases, in order)
#ifdef RAC2_HAVE_GAME
                if (game) {  // Pause on Focus Loss (settings.h focus_pause; held only once the window has had the focus)
                    static rac::ui::FocusHold focus_hold;
                    const bool held = focus_hold.step(settings.focus_pause != 0, (SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS) != 0);
                    if (focus_hold.changed())
                        std::fprintf(stderr, held ? "rac2-native: the window lost the focus, the game held (Pause on Focus Loss)\n"
                                                  : "rac2-native: the focus back, the game goes on\n");
                    game->set_held(held);
                }
#endif
                const int cap_fps = settings.fps_cap_applied();
                // V-Sync on: the wait for the display first, then the picture to show and the input, both as new as they can be
                // (waited for after them, they were a refresh older when the frame went out and the game's vsync began), and no
                // more frames in the queue than FrameQueue says. RAC2_FRAME_QUEUE=0: neither, as before; =<n>: that many frames
                static const int ask_queue = std::getenv("RAC2_FRAME_QUEUE") != nullptr ? std::atoi(std::getenv("RAC2_FRAME_QUEUE")) : -1;
                wait_ms = 0.0;
                if (settings.vsync != 0 && ask_queue != 0) {
                    phase.to(prof::kFrameWait);
                    const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(window));
                    const auto ms = [] { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); };
                    const double t0 = ms();
                    double period = 0.0;
#ifdef RAC2_HAVE_GAME
                    if (game && !display_pace.free_run()) period = 1000.0 / (cap_fps > 0 && cap_fps < 60 ? cap_fps : 60);
#endif
                    const int was = queued;
                    queued = ask_queue > 0 ? ask_queue : frame_queue.limit(t0, mode != nullptr ? mode->refresh_rate : 0.0f, period);
                    if (queued != was && renderer->limits_queue()) {
                        std::fprintf(stderr, "[pace] at most %d of the window's frames wait to be shown\n", queued);
#ifdef RAC2_HAVE_GAME
                        display_pace.measure_again();
#endif
                    }
                    renderer->wait_frame(queued);
                    wait_ms = ms() - t0;
                } else {
                    queued = 0;
                }
                phase.to(prof::kPacing);
#ifdef RAC2_HAVE_GAME
                // the frame's slot. The game on its own clock (V-Sync off; V-Sync on with a display it is not locked to, at
                // the 30 FPS cap): each of its pictures as it comes (GameThread::wait_picture: at the next vsync's start,
                // on the game's clock; every 2nd at the cap of 30), not on a timer of the window's own - two clocks of about
                // 60 Hz beat (a picture shown twice, the next never), and Unlimited showed the same picture hundreds of
                // times a second. V-Sync on, no cap, the game locked to the display or measuring it (DisplayPace): the
                // display paces the frames. No picture for 100 ms (a load): the frame anyway, the UI goes on; the game
                // held (the debug tools): the cap. RAC2_WINDOW_PACE=0: the cap's timer, as before (for comparison).
                static const bool follow = std::getenv("RAC2_WINDOW_PACE") == nullptr || std::atoi(std::getenv("RAC2_WINDOW_PACE")) != 0;
                const bool follow_pictures = follow && game && !game->paused() && !game->held() && (settings.vsync == 0 || (cap_fps > 0 && cap_fps < 60) || !display_pace.free_run());
                const int every = cap_fps > 0 && cap_fps < 60 ? (60 + cap_fps - 1) / cap_fps : 1;
                bool fresh = false;
                if (follow_pictures) {
                    const std::uint64_t got = game->wait_picture(shown_pic + static_cast<std::uint64_t>(every) - 1, 100.0);
                    fresh = got >= shown_pic + static_cast<std::uint64_t>(every);
                    shown_pic = got;
                    cap.wait(0);
                } else {
                    cap.wait(cap_fps);
                }
#else
                cap.wait(cap_fps);
#endif
#ifdef RAC2_HAVE_GAME
                // the picture to show taken now, the one counted (the GS publishes the next some milliseconds after the
                // vsync's start: taken after the frame's waits below, it was at times that one, shown early)
                render::GpuPicture gpu_picture;
                bool on_gpu = false;
                std::uint64_t pic_count = 0;
                if (game) {
                    pic_count = game->pictures();
                    on_gpu = gpu_gs && gpu_gs->picture(gpu_picture);
                    if (!gpu_gs) game->picture(picture, pw, ph, serial);
                    if (follow_pictures) picture_slot.wait(pic_count, every, fresh);  // (an uneven game shown evenly)
                }
#endif
                phase.to(prof::kEvents);
                SDL_Event e;
                while (SDL_PollEvent(&e)) {
                    const bool imgui_keys = overlay.process_event(e);
                    switch (e.type) {
                    case SDL_EVENT_QUIT:
                    case SDL_EVENT_WINDOW_CLOSE_REQUESTED: running = false; break;
                    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED: renderer->resize(e.window.data1, e.window.data2), frame_queue.reset(); break;
#ifdef RAC2_HAVE_GAME
                    case SDL_EVENT_GAMEPAD_ADDED: input.added(e.gdevice.which); break;
                    case SDL_EVENT_JOYSTICK_ADDED: input.joystick_added(e.jdevice.which); break;
                    case SDL_EVENT_GAMEPAD_REMOVED: input.closed(e.gdevice.which); break;
                    case SDL_EVENT_MOUSE_MOTION:
                        if (input.captured) {
                            input.mouse_x += e.motion.xrel;
                            input.mouse_y += e.motion.yrel;
                        }
                        break;
                    case SDL_EVENT_MOUSE_WHEEL:
                        if (ImGui::GetIO().WantCaptureMouse) break;
                        if (menu_mouse.takes()) menu_mouse.wheel(e.wheel.y);
                        else input.wheel.scroll(e.wheel.y);
                        break;
                    case SDL_EVENT_MOUSE_BUTTON_DOWN: {  // Mouse Look: a click in the window captures the cursor (that click not the game's)
                        const controls::Bindings& cb = controls_menu.bindings();
                        bool tools = false;
#ifdef RAC2_DEVTOOLS
                        tools = devtools::open();
#endif
                        if (game && !input.captured && !menu_mouse.open() && cb.mouse_look && controls::uses_mouse_axes(cb) && !tools && !ImGui::GetIO().WantCaptureMouse) {
                            input.capture(window, true);
                            input.swallow_click = true;
                        }
                        break;
                    }
                    case SDL_EVENT_WINDOW_FOCUS_LOST: input.capture(window, false); break;
#endif
                    case SDL_EVENT_KEY_DOWN:
#ifdef RAC2_DEVTOOLS
                        if (e.key.key == SDLK_F2 && !e.key.repeat) {  // (also while the debug tools have the keyboard)
                            devtools::toggle();
                            break;
                        }
#endif
                        if (imgui_keys || e.key.repeat) break;
                        if (e.key.key == SDLK_ESCAPE) {
#ifdef RAC2_HAVE_GAME
                            if (game) break;  // (the game's Start: its pause menu; the window's close button quits)
#endif
                            running = false;
                        }
                        else if (e.key.key == SDLK_F11 || (e.key.key == SDLK_RETURN && (e.key.mod & SDL_KMOD_GUI))) {
                            settings.fullscreen = (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) != 0 ? 0 : 1;
                            apply_settings();  // (kept: Options > Graphics > Display)
                        }
                        else if (e.key.key == SDLK_F1) overlay.toggle();
                        break;
                    default: break;
                    }
                }
                if (!running) break;
                if (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) {
#ifdef RAC2_HAVE_GAME
                    if (game) {  // (the game runs on: nothing held, or a key held at Alt-Tab stays held while minimized)
                        rc::PadState idle{};
                        idle.connected = true;
                        game->set_pad(idle);
                    }
#endif
                    SDL_Delay(16);  // nothing to present into; do not spin
                    continue;
                }
#ifdef RAC2_HAVE_GAME
                if (game) {
                    static std::uint64_t last_ns = SDL_GetTicksNS();
                    const std::uint64_t now_ns = SDL_GetTicksNS();
                    const double dt_ms = static_cast<double>(now_ns - last_ns) / 1.0e6;
                    last_ns = now_ns;
                    bool tools = false;
#ifdef RAC2_DEVTOOLS
                    tools = devtools::open();
#endif
                    if (tools || !controls_menu.bindings().mouse_look) input.capture(window, false);  // (the debug tools take the cursor)
                    static bool rebinding = false;
                    {  // (a menu of the game's open: the mouse is its pointer, not captured; docs/menu-mouse.md)
                        const bool look = controls_menu.bindings().mouse_look && controls::uses_mouse_axes(controls_menu.bindings());
                        const bool take = menu_mouse.frame(window, controls_menu.bindings().menu_mouse, !tools && !ImGui::GetIO().WantCaptureMouse, input.captured, look, rebinding, aspect, view_aspect);
                        if (take && !input.captured) input.swallow_click = true;
                        input.capture(window, take);
                    }
                    void* chooser = nullptr;  // (the Controller row's pads: controls_menu.h)
#if RAC2_PAD_CHOOSE
                    chooser = &controls_menu.chooser();
#endif
                    controls::HostState hs = input.sample(!ImGui::GetIO().WantCaptureKeyboard, !ImGui::GetIO().WantCaptureMouse, dt_ms, chooser);
                    menu_mouse.take(hs);
                    if (rac::kept::Values v; kept.take(v)) {  // (a save loaded, a new game)
                        kept_apply(v, settings);
                        rac::control::Settings style = controls_menu.control_settings();
                        kept_apply(v, style);
                        controls_menu.put_control(style);
                        kept.settle(kept_now());
                    }
                    const bool remapping = controls_menu.frame(hs, dt_ms, input.style());
                    rebinding = remapping;
                    const bool aim = game::control_style_mouse_direct();  // (the Modern aim takes the Direct mouse as the follow camera does)
                    const bool direct = controls_menu.bindings().mouse_direct && (aim || game::mouse_look_direct());
                    const controls::PadOutput out = remapping ? controls::PadOutput{}
                        : controls::compute(controls_menu.bindings(), hs, direct, controls_menu.control_style());
                    menu_mouse.pad(out);
                    // (the Modern aim at the Aim Sensitivity; the Lock-Strafe Mode's camera at the look's, as rac1-native's)
                    const bool modern = aim && controls_menu.control_style() == rac::control::Style::kModern;
                    const float look_x = modern ? out.aim_x : out.look_x, look_y = modern ? out.aim_y : out.look_y;
                    if (look_x != 0.0f || look_y != 0.0f) (aim ? game::control_style_mouse_add : game::mouse_look_add)(look_x, look_y);
                    rc::PadState pad = Input::to_pad(out);
                    // Both keys normally open Pause. Only modal questions
                    // distinguish accept from cancel.
                    static bool captured = false;
                    const bool asking = !remapping && rc::menu_asking();
                    const bool cancel = hs.keys[SDL_SCANCODE_ESCAPE];
                    const bool accept = hs.keys[SDL_SCANCODE_RETURN] || hs.keys[SDL_SCANCODE_KP_ENTER];
                    captured = (asking || captured) && (cancel || accept);
                    if (captured) pad.buttons &= ~0x800;
                    if (asking) {
                        if (cancel || accept) pad.buttons |= cancel ? 0x10 : 0x40;
                        if (hs.keys[SDL_SCANCODE_LEFT] || hs.keys[SDL_SCANCODE_UP]) pad.buttons |= 0x8000;
                        if (hs.keys[SDL_SCANCODE_RIGHT] || hs.keys[SDL_SCANCODE_DOWN]) pad.buttons |= 0x2000;
                    }
#ifdef RAC2_DEVTOOLS
                    if (devtools::pad_owned(pad.buttons)) {  // (R3, when asked for, opens the debug tools; while open the pad drives them)
                        pad = rc::PadState{};
                        pad.connected = true;
                    }
#endif
                    game->set_pad(pad);
                    input.rumble(rc::pad_motors(0), game->exited() || game->held() ? 0 : settings.vibration_percent());  // (held by Pause on Focus Loss: still)
                    input.triggers(running && !game->exited() ? game::control_style_triggers() : rac::control::TriggerFeel{});
                    controls_menu.set_dualsense(input.dualsense());
                    if (game->exited()) running = false;
                    if (exit_menu.chosen()) {
                        std::fprintf(stderr, "rac2-native: Exit to Desktop chosen in the game's menu\n");
                        running = false;
                    }
                }
#endif
                view_aspect = window_aspect(window, settings);  // (resized, full screen: the picture follows)
                aspect = picture_aspect(window, settings, view_aspect);
#ifdef RAC2_HAVE_GAME
                rc::set_view_aspect(view_aspect);
                rc::set_view_fov(settings.fov_scale());
                rc::set_skip_intro(settings.skip_intro != 0);
                rc::set_skip_scenes(settings.skip_cutscenes != 0); rc::set_fast_fades(settings.fades != 0); rc::set_vendor_buy_all(settings.vendor_buy_all != 0); rc::set_quick_rings(settings.quick_rings != 0);
                game::quick_tap_set(settings.quick_tap_slots());
                game::laser_mines_set(settings.laser_mines != 0);
                rc::set_bug_fix(rc::kFixMuseumExit, settings.bugfix_museum_exit != 0);
                rc::set_bug_fix(rc::kFixSinking, settings.bugfix_sinking != 0);
                rc::set_bug_fix(rc::kFixOutfitMessage, settings.bugfix_outfit_message != 0);
                rc::set_bug_fix(rc::kFixCameraShots, settings.bugfix_camera_shots != 0);
                rc::set_bug_fix(rc::kFixAranosWrench, settings.bugfix_aranos_wrench != 0);
                game::fireboots_set(settings.fireboots != 0);
                rc::set_hud_aspect(settings.hud_aspect());
                audio.set(audio_channels(), audio_hp());  // (Options > Audio and Language > Speakers, Audio Mix)
                languages_set(settings.text_language_value(), settings.voice_language_value()); corrected_texts_set(settings.corrected_texts != 0);  // (Options > Language)
                {  // (Level of Detail: when the setting changes -- the debug tools' slider sets it between; RAC2_LOD wins)
                    static int applied = -1;
                    if (settings.lod_value() != applied && std::getenv("RAC2_LOD") == nullptr) game::set_lod(settings.lod_value());
                    applied = settings.lod_value();
                }
                if (game) {  // (Options > Display > Game Speed)
                    game->set_player_speed(static_cast<float>(settings.game_speed_value()) / 100.0f);
                    audio.set_slowed(game->pace_speed() < 1.0f);
                }
#endif
                phase.to(prof::kFrameWait);
                if (!renderer->begin_frame()) continue;  // swapchain rebuilt or not drawable: try again
                phase.to(prof::kUi);
                overlay.build_frame();
                phase.to(prof::kPicture);
#ifdef RAC2_HAVE_GAME
                if (game) {
                    int ww = 0, wh = 0;
                    SDL_GetWindowSizeInPixels(window, &ww, &wh);
                    if (gpu_gs) {  // (the window's picture box times the Render Resolution: the MRP's frame is drawn at its size)
                        if (ww > 0 && wh > 0) {
                            const bool wide = static_cast<float>(ww) / static_cast<float>(wh) > aspect;
                            const float bw = wide ? static_cast<float>(wh) * aspect : static_cast<float>(ww);
                            const float bh = wide ? static_cast<float>(wh) : static_cast<float>(ww) / aspect;
                            const float pc = static_cast<float>(Settings::kRenderScales[std::clamp(settings.render_scale, 0, 6)]) / 100.0f;
                            rc::font_output_height(static_cast<int>(bh + 0.5f));
                            gpu_gs->set_output_size(static_cast<int>(bw + 0.5f), static_cast<int>(bh + 0.5f));
                            gpu_gs->set_render_scale(pc);
                            // the replica's: the nearest whole multiple of the GS's 448 lines (with the MRP too: what it draws into
                            // textures and the frames the MRP does not draw -- the menus' pictures, the main menu -- are its)
                            static const bool fixed = std::getenv("RAC2_SCALE") != nullptr;
                            if (!fixed) gpu_gs->set_scale(std::clamp(static_cast<int>(std::lround(bh * pc / 448.0f)), 1, 4));
                        }
                    }
                    const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(window));
                    display_pace.frame(*game, settings.vsync != 0, mode != nullptr ? mode->refresh_rate : 0.0f);
                    if (std::getenv("RAC2_DEBUG_PICTURE") != nullptr && frames % 120 == 0) {
                        std::size_t lit = 0;
                        for (std::uint32_t px : picture) lit += (px & 0xffffff) != 0;
                        std::fprintf(stderr, "[host] frame %ld: vsync %llu picture %dx%d lit %zu\n", frames,
                                     static_cast<unsigned long long>(game->vsyncs()), pw, ph, lit);
                    }
                    renderer->clear({0.0f, 0.0f, 0.0f, 1.0f});
                    if (movie_hw_shown(movie, mw, mh, movie_serial)) renderer->draw_picture(movie.data(), mw, mh, 4.0f / 3.0f);  // a movie
                    else if (const auto* menu = menu_picture.get(ww, wh, aspect)) renderer->draw_picture(menu, ww, wh, float(ww) / wh);
                    else if (on_gpu) renderer->draw_gpu_picture(gpu_picture, aspect);
                    else if (!gpu_gs && !picture.empty()) renderer->draw_picture(picture.data(), pw, ph, aspect);
                    phase.to(prof::kPresent);
                    const auto t0 = std::chrono::steady_clock::now();
                    renderer->end_frame();
                    presents.presented(t0, game->vsyncs(), pic_count, settings.vsync != 0, cap_fps, display_pace.locked(), game->pace_speed(),
                                       renderer->limits_queue() ? queued : 0, wait_ms);
                    ++frames;
                    continue;
                }
#endif
                renderer->clear({0.08f, 0.10f, 0.16f, 1.0f});
                renderer->draw_test_triangle({0.95f, 0.55f, 0.10f, 1.0f});
                phase.to(prof::kPresent);
                renderer->end_frame();
                ++frames;
            }
            rac::crash::closing();
        }
    }  // the overlay and the renderer go before the window
    prof::shutdown();  // (a pending trace written, the CSV closed)

    if (!gpu_failure.empty() && opt.frames < 0) {  // (not in a test's run: nobody there to close it)
        std::string text = "The graphics driver stopped working, so the game had to close. What you did after the last save is lost.\n\n"
                           "Start the game again. If it happens again, update the graphics driver or lower Options > Graphics.\n\n" + gpu_failure;
        if (!gpu_report.empty()) {
            const auto file = gpu_report.u8string();
            text += "\n\nWhat happened is written in this file (nothing has been sent):\n" + std::string(file.begin(), file.end());
        }
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "RAC2 Native", text.c_str(), window);
    }
    SDL_DestroyWindow(window);
    SDL_Quit();
    return status;
}

}  // namespace
}  // namespace rac2::host

int main(int argc, char** argv) {
#ifdef RAC2_HAVE_GAME
    // the player's saves to and from a PS2 memory card (--save-list, --save-import, --save-export: docs/setup.md): no disc, no
    // window. (SDL's main gives the arguments in UTF-8 on Windows)
    if (argc > 1 && rac::ps2_card::is_transfer_command(argv[1])) {
        const rac::ps2_card::TransferGame saves{"rac2-native",
                                                {{"BASCUS-97268", "SCUS-97268", "ntsc-u", true},
                                                 {"BESCES-51607", "SCES-51607", "pal", false},
                                                 {"BISCPS-15056", "SCPS-15056", "ntsc-j", false},
                                                 {"BASCKA-20011", "SCKA-20011", "ntsc-k", false}},
                                                rac2::rc::mc_player_card_dir(),
                                                {},
                                                {".pc", ".rings"}};  // (kept beside the card for each save: an import puts them away)
        return rac::ps2_card::transfer_run(saves, {argv + 1, argv + argc}, std::cout, std::cerr);
    }
#endif
    rac2::host::Options opt;
    const bool args = rac2::host::parse_args(argc, argv, opt);
    // (a crash: a report in a file and a message, engine docs/crash-reports.md)
    rac::crash::Options crash;
    crash.title = "Ratchet & Clank: Going Commando";
    crash.version = RAC2_VERSION;
    crash.report_url = "https://github.com/RAC-Native/rac2-native-game/issues";
    crash.message = opt.frames < 0;  // (not in a test's run: nobody there to close it)
    if (rac::crash::start(crash)) return 0;
    if (!args) {
        std::fprintf(stderr, "usage: rac2-native [--frames N] [--debug-tools[=<tab>]] [<iso>]\n"
                             "  <iso>  your disc image; without it, RAC2_ISO or the one the setup was given (assets/iso-path.txt)\n"
                             "  --frames N  quit after N of the game's vsyncs (without a game: N frames of the window)\n"
                             "  --debug-tools[=<tab>]  the debug tools (F2; R3 with RAC2_DEBUG_R3=1) open at the start: Profiler (the default),\n"
                             "                         Game, Player, Mobys, Levels, Unlocks, Rendering, Display, Audio, Input, Engine, Environment\n");
        return 2;
    }
#ifdef RAC2_DEVTOOLS
    rac2::devtools::start_env();  // (the debug tools' switches for this start: the renderer, the MRP's paths)
#endif
    if (opt.iso.empty()) {
        opt.iso = rac2::host::default_iso();
        if (!opt.iso.empty()) std::fprintf(stderr, "rac2-native: the disc image %s\n", opt.iso.c_str());
        else std::fprintf(stderr, "rac2-native: no disc image (rac2-native <your image>.iso, or ./setup.sh): the host shell alone\n");
    }
    rac2::platform::process_begin();  // (Windows: the 1 ms timer the frame pacing's sleeps need)
    const int status = rac2::host::run(opt);
    rac2::platform::process_end();
    return status;
}
