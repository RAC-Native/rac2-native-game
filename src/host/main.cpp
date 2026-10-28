// rac2-native's entry point: the host shell (SDL3 window, the renderer, the event loop) and, given the player's ISO,
// the recompiled game on its own thread (host/game.h): its picture drawn each frame, the keyboard and the first
// gamepad as the DualShock 2 in port 1.
//
// usage: rac2-native [--frames N] [--debug-tools[=<tab>]] [<iso>]   (--frames: N of the game's vsyncs, then exit)
//   without <iso>: RAC2_ISO, else the disc image the setup was given (assets/iso-path.txt); none: the host shell alone
//   keyboard: WASD left stick, arrows right stick, Space cross, J square, L circle, I triangle,
//             Left Shift R1, Left Ctrl L1, Q L2, E R2, Return or Esc start, Tab select, 1 2 3 4 d-pad up right down left
//   F1 the overlay, F2 or the gamepad's R3 the debug tools (src/_devtools), F11 full screen
#include "host/debug_overlay.h"
#include "host/settings.h"
#include "profiler/host_profiler.h"
#ifdef RAC2_DEVTOOLS
#include "_devtools/dev_menu.h"
#endif
#include "render/backend.h"
#include <platform/platform.h>
#ifdef RAC2_HAVE_GAME
#include "host/game.h"
#include "host/graphics_menu.h"
#include "host/progress.h"
#include "render/gs_renderer.h"

#include <runtime/iop/snd989_iop.h>
#include <runtime/iop/snd989_stream.h>
#include <runtime/ipu/movie_hw.h>
#include <runtime/recomp/rc_game.h>
#include <runtime/recomp/rc_mc.h>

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
// The game's vsyncs paced to the window's refresh (GameThread::display_tick) when it is 59.94 Hz times 1, 2 or 4, with
// V-Sync on. The refresh is measured from one frame to the next (begin_frame waits for it): first the median of 32
// frames, then a slow average of the frames near it. The ticks follow a grid of k refreshes that each tick pulls a
// tenth of the way to its frame: a frame comes up to a millisecond or two off its refresh (more on a busy host), and
// a grid restarted at each tick's frame took on each delay (59.5 vsyncs a second). A tick goes at the first frame from
// half a refresh before its slot: a frame that missed a refresh does not lose it. V-Sync off or RAC2_DISPLAY_PACE=0:
// the game's own clock.
class DisplayPace {
public:
    // Once a frame, after the picture to show was taken.
    void frame(GameThread& game, bool vsync) {
        const double now = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
        const double ms = now - last_;
        last_ = now;
        if (!on_ || !vsync || ms > kVsyncMs * 3.0) {  // (a pause in the frames: a load, minimised, a drag) measured again
            n_ = 0;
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
        const int r = static_cast<int>(std::lround(kVsyncMs / refresh_));
        // (within 2% to start, 6% to stop: an uneven window - a busy host - does not switch it back and forth)
        const double tolerance = k_ == r ? 0.06 : 0.02;
        set_k((r == 1 || r == 2 || r == 4) && std::fabs(refresh_ * r - kVsyncMs) < kVsyncMs * tolerance ? r : 0, game, true);
        if (k_ == 0) return;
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

private:
    void set_k(int k, GameThread& game, bool log) {
        if (k != k_ && log)
            std::fprintf(stderr, "[pace] %s\n", k == 1 ? "the game's vsyncs on the display's refresh" : k == 2 ? "the game's vsyncs on every 2nd refresh of the display" : k == 4 ? "the game's vsyncs on every 4th refresh of the display" : "the game's vsyncs on their own clock");
        if (k != k_) grid_on_ = false;
        if (k == 0) game.display_untick();
        if (log || k == 0) k_ = k;
    }

    static constexpr int kGaps = 32;
    static constexpr double kVsyncMs = 1000.0 / 59.94;
    const bool on_ = std::getenv("RAC2_DISPLAY_PACE") == nullptr || std::atoi(std::getenv("RAC2_DISPLAY_PACE")) != 0;
    double last_ = 0.0, refresh_ = 0.0, grid_ = 0.0;
    bool grid_on_ = false;
    std::array<double, kGaps> gaps_{};
    long n_ = 0;
    int k_ = -1;
};

// The game's sound (ADR 0013): the IOP's mirror played on the default device, 48 kHz stereo, from a thread of its own.
// It takes the game's vsyncs as they come (800 frames each) and, when the game's thread stalls (a load) and the device
// is about to run dry, lets the mirror play alone. RAC2_NO_AUDIO=1: no device (the mirror stays off); RAC2_VOLUME=<0..1>:
// the output's gain.
class Audio {
public:
    // Before the game starts (the mirror records from the first command).
    bool open() {
        if (std::getenv("RAC2_NO_AUDIO") != nullptr) return false;
        const SDL_AudioSpec spec{SDL_AUDIO_S16, 2, 48000};
        stream_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
        if (stream_ == nullptr) {
            std::fprintf(stderr, "rac2-native: no audio device (%s): no sound\n", SDL_GetError());
            return false;
        }
        if (const char* v = std::getenv("RAC2_VOLUME")) SDL_SetAudioStreamGain(stream_, std::strtof(v, nullptr));  // (the device's gain)
        if (const char* d = std::getenv("RAC2_MIRROR_DUMP")) dump_ = std::fopen(d, "wb");  // (testing) what the device gets, raw s16 stereo
        snd989_mirror_enable();
        SDL_ResumeAudioStreamDevice(stream_);
        thread_ = std::thread([this] { run(); });
        return true;
    }
    ~Audio() {
        stop_ = true;
        if (thread_.joinable()) thread_.join();
        if (stream_ != nullptr) {
            snd989_mirror_report();
            snd989_mirror_disable();
            SDL_DestroyAudioStream(stream_);
        }
    }

private:
    static constexpr int kVsyncBytes = 800 * 4;
    void run() {
        prof::thread_name("sound");
        std::int16_t buf[800 * 2];
        bool started = false;  // (nothing played alone before the game's first vsync)
        while (!stop_) {
            const int queued = SDL_GetAudioStreamQueued(stream_);
            if (queued >= 3 * kVsyncBytes) {  // ~50 ms ahead: enough
                SDL_Delay(2);
                continue;
            }
            if (snd989_mirror_next(buf)) {
                started = true;
            } else if (snd989_mirror_wait(queued >= kVsyncBytes ? 8.0 : 2.0)) {
                continue;
            } else if (started && SDL_GetAudioStreamQueued(stream_) < kVsyncBytes) {
                snd989_mirror_alone(buf);  // the game's thread stalled: the IOP goes on
                ++st_alone_;
            } else {
                continue;
            }
            RAC2_PROF_ZONE(kAudioMix);
            if (started && queued == 0) ++st_empty_;
            // the game ahead of the device (a host faster than 59.94 Hz): the extra vsyncs' commands applied, their
            // frames dropped, so the delay stays short
            while (snd989_mirror_queued() > 6) snd989_mirror_next(buf), ++st_dropped_;
            if (stats_ && ++st_n_ == 600) {  // (RAC2_AUDIO_STATS=1) every 10 s
                std::fprintf(stderr, "[audio] 600 vsyncs played: %d alone, %d dropped, %d with the device empty\n", st_alone_, st_dropped_, st_empty_);
                st_n_ = st_alone_ = st_dropped_ = st_empty_ = 0;
            }
            {  // a movie's sound (none: nothing), at the volume the IRX gives its voices (group 5's master volume)
                float gl = 1.0f, gr = 1.0f;
                snd989_movie_gain(gl, gr);
                movie_hw_audio_mix(buf, 800, gl, gr);
            }
            SDL_PutAudioStreamData(stream_, buf, kVsyncBytes);
            if (dump_ != nullptr) std::fwrite(buf, kVsyncBytes, 1, dump_);
        }
    }
    SDL_AudioStream* stream_ = nullptr;
    std::thread thread_;
    std::atomic<bool> stop_{false};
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

#ifdef RAC2_HAVE_GAME
// The controller from the keyboard and the first gamepad (either's presses count; a stick off centre wins).
struct Input {
    SDL_Gamepad* pad = nullptr;

    void open_first() {
        if (pad != nullptr) return;
        int n = 0;
        SDL_JoystickID* ids = SDL_GetGamepads(&n);
        if (ids != nullptr && n > 0) {
            pad = SDL_OpenGamepad(ids[0]);
            if (pad != nullptr) std::fprintf(stderr, "rac2-native: gamepad %s\n", SDL_GetGamepadName(pad));
        }
        SDL_free(ids);
    }
    void closed(SDL_JoystickID id) {
        if (pad != nullptr && SDL_GetGamepadID(pad) == id) {
            SDL_CloseGamepad(pad);
            pad = nullptr;
        }
    }

    // The game's vibration on the gamepad: the DualShock's big motor (0..255) the low-frequency rumble, its small one (on / off) the
    // high-frequency; renewed while it lasts (SDL stops a rumble after its duration). The game pulses the motors (on one vsync,
    // off the next): a motor stays on 100 ms after the game last asked for it.
    rc::PadMotors motors;
    std::uint64_t rumble_at = 0, small_at = 0, big_at = 0;
    std::uint8_t big_held = 0;
    void rumble(const rc::PadMotors& m, bool on) {
        if (pad == nullptr) return;
        const std::uint64_t now = SDL_GetTicks();
        if (m.small) small_at = now;
        if (m.big != 0) {
            big_held = m.big;
            big_at = now;
        }
        rc::PadMotors want;
        if (on) {
            want.small = m.small || (small_at != 0 && now < small_at + 100);
            want.big = m.big != 0 ? m.big : big_at != 0 && now < big_at + 100 ? big_held : 0;
        }
        const bool same = want.small == motors.small && want.big == motors.big;
        if (same && (!(want.small || want.big != 0) || now < rumble_at + 100)) return;
        motors = want;
        rumble_at = now;
        SDL_RumbleGamepad(pad, static_cast<Uint16>(want.big * 257), want.small ? 0xc000 : 0, want.small || want.big != 0 ? 250 : 0);
    }

    static std::uint8_t axis(Sint16 v) { return static_cast<std::uint8_t>((static_cast<int>(v) + 32768) >> 8); }

    rc::PadState state(bool keys_free) const {
        rc::PadState s;
        s.connected = true;
        const bool* k = SDL_GetKeyboardState(nullptr);
        auto key = [&](SDL_Scancode c) { return keys_free && k[c]; };
        struct Map { SDL_Scancode c; std::uint16_t b; };
        static const Map keys[] = {
            {SDL_SCANCODE_SPACE, rc::kPadCross}, {SDL_SCANCODE_J, rc::kPadSquare}, {SDL_SCANCODE_L, rc::kPadCircle},
            {SDL_SCANCODE_I, rc::kPadTriangle}, {SDL_SCANCODE_LSHIFT, rc::kPadR1}, {SDL_SCANCODE_LCTRL, rc::kPadL1},
            {SDL_SCANCODE_Q, rc::kPadL2}, {SDL_SCANCODE_E, rc::kPadR2}, {SDL_SCANCODE_RETURN, rc::kPadStart},
            {SDL_SCANCODE_ESCAPE, rc::kPadStart},
            {SDL_SCANCODE_TAB, rc::kPadSelect}, {SDL_SCANCODE_1, rc::kPadUp}, {SDL_SCANCODE_2, rc::kPadRight},
            {SDL_SCANCODE_3, rc::kPadDown}, {SDL_SCANCODE_4, rc::kPadLeft},
        };
        for (const Map& m : keys)
            if (key(m.c)) s.buttons |= m.b;
        auto stick = [](bool neg, bool pos) -> std::uint8_t { return neg == pos ? 0x80 : neg ? 0x00 : 0xff; };
        s.lx = stick(key(SDL_SCANCODE_A), key(SDL_SCANCODE_D));
        s.ly = stick(key(SDL_SCANCODE_W), key(SDL_SCANCODE_S));
        s.rx = stick(key(SDL_SCANCODE_LEFT), key(SDL_SCANCODE_RIGHT));
        s.ry = stick(key(SDL_SCANCODE_UP), key(SDL_SCANCODE_DOWN));
        if (pad != nullptr) {
            struct PMap { SDL_GamepadButton g; std::uint16_t b; };
            static const PMap buttons[] = {
                {SDL_GAMEPAD_BUTTON_SOUTH, rc::kPadCross}, {SDL_GAMEPAD_BUTTON_EAST, rc::kPadCircle},
                {SDL_GAMEPAD_BUTTON_WEST, rc::kPadSquare}, {SDL_GAMEPAD_BUTTON_NORTH, rc::kPadTriangle},
                {SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, rc::kPadL1}, {SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, rc::kPadR1},
                {SDL_GAMEPAD_BUTTON_START, rc::kPadStart}, {SDL_GAMEPAD_BUTTON_BACK, rc::kPadSelect},
                {SDL_GAMEPAD_BUTTON_LEFT_STICK, rc::kPadL3}, {SDL_GAMEPAD_BUTTON_RIGHT_STICK, rc::kPadR3},
                {SDL_GAMEPAD_BUTTON_DPAD_UP, rc::kPadUp}, {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, rc::kPadRight},
                {SDL_GAMEPAD_BUTTON_DPAD_DOWN, rc::kPadDown}, {SDL_GAMEPAD_BUTTON_DPAD_LEFT, rc::kPadLeft},
            };
            for (const PMap& m : buttons)
                if (SDL_GetGamepadButton(pad, m.g)) s.buttons |= m.b;
            if (SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > 8000) s.buttons |= rc::kPadL2;
            if (SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > 8000) s.buttons |= rc::kPadR2;
            auto merge = [](std::uint8_t& dst, Sint16 v) {
                if (v > 6000 || v < -6000) dst = axis(v);  // (a dead zone: the keyboard's value otherwise)
            };
            merge(s.lx, SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX));
            merge(s.ly, SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY));
            merge(s.rx, SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHTX));
            merge(s.ry, SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHTY));
        }
        return s;
    }
};
#endif

// The picture's shape: the window's (the display's, full screen), between 4:3 (the PS2's) and 21:9. Wider than 4:3, the
// game's view widens (Hor+) and its 2D keeps its shape (rc::set_view_aspect).
float window_aspect(SDL_Window* window, const Settings& settings) {
    if (settings.screen == 1) return 4.0f / 3.0f;  // (Options > Graphics > Screen: 4:3)
    int w = 0, h = 0;
    if (!SDL_GetWindowSizeInPixels(window, &w, &h) || w <= 0 || h <= 0) return 4.0f / 3.0f;
    return std::clamp(static_cast<float>(w) / static_cast<float>(h), 4.0f / 3.0f, 64.0f / 27.0f);
}

int run(const Options& opt) {
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD | SDL_INIT_AUDIO)) {
        std::fprintf(stderr, "rac2-native: SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    // the display's shape (the picture takes the window's), 85% of its usable height; 1280 x 896 when unknown
    int win_w = 1280, win_h = 896;
    if (const SDL_DisplayID d = SDL_GetPrimaryDisplay(); d != 0) {
        const SDL_DisplayMode* mode = SDL_GetDesktopDisplayMode(d);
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
    const render::Api api = render::choose_api();  // (RAC2_RENDERER=metal / vulkan; Metal on macOS, else Vulkan)
    SDL_Window* window = SDL_CreateWindow("Ratchet & Clank: Going Commando — rac2-native", win_w, win_h,
                                          render::window_flags(api) | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!window) {
        std::fprintf(stderr, "rac2-native: SDL_CreateWindow: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }

    int status = 0;
    {
        std::string error;
        std::unique_ptr<render::Renderer> renderer = render::create_renderer(api, window, error);
        if (!renderer) {
            std::fprintf(stderr, "rac2-native: %s: %s\n", render::api_name(api), error.c_str());
            status = 1;
        } else {
            std::fprintf(stderr, "rac2-native: GPU %.*s (%s)\n", static_cast<int>(renderer->device_name().size()),
                         renderer->device_name().data(), render::api_name(api));
            DebugOverlay overlay(window, *renderer);
            if (!overlay.ok()) std::fprintf(stderr, "rac2-native: the debug overlay failed to start\n");
            Settings settings;
            settings.load();
            if (const char* a = std::getenv("RAC2_AA")) settings.aa = std::clamp(std::atoi(a), 0, 1);  // (wins for this run)
            renderer->set_antialias(settings.aa);
            renderer->set_vsync(settings.vsync != 0);
            if (settings.fullscreen != 0) SDL_SetWindowFullscreen(window, true);
            float aspect = window_aspect(window, settings);
            {
                int pw = 0, ph = 0;
                SDL_GetWindowSizeInPixels(window, &pw, &ph);
                std::fprintf(stderr, "rac2-native: window %dx%d, the picture %.3f:1 (%s)\n", pw, ph, aspect,
                             settings.screen == 1 ? "Screen 4:3" : "follows the window");
            }
#ifdef RAC2_HAVE_GAME
            rc::mc_set_rc1_saves(settings.rc1_saves);
            if (const char* h = std::getenv("RAC2_HUD")) settings.hud = std::clamp(std::atoi(h), 0, 3);  // (wins for this run)
            rc::set_view_aspect(aspect);
            rc::set_hud_aspect(settings.hud_aspect());
#endif

            // the settings changed (the overlay's, the game menu's, F11): applied and saved; `apply_gs` the game's GS's part
            std::function<void()> apply_gs;
            auto apply_settings = [&settings, &renderer, &apply_gs, window] {
                if (apply_gs) apply_gs();
                renderer->set_antialias(settings.aa);
                renderer->set_vsync(settings.vsync != 0);
                const bool full = (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) != 0;
                if (full != (settings.fullscreen != 0)) SDL_SetWindowFullscreen(window, settings.fullscreen != 0);
                settings.save();
            };
            overlay.set_settings(&settings, apply_settings, &aspect);
#ifdef RAC2_HAVE_GAME
            std::unique_ptr<render::GsRenderer> gpu_gs;  // (outlives the game's thread)
            Audio audio;  // (outlives the game's thread: declared before it)
            GraphicsMenu graphics_menu(settings);  // (the same: the game's thread filters its pad through it)
            DisplayPace display_pace;
            std::unique_ptr<GameThread> game;
            Input input;
            std::vector<std::uint32_t> picture;
            int pw = 0, ph = 0;
            std::uint64_t serial = 0;
            std::vector<std::uint32_t> movie;  // a movie's picture (runtime/ipu/movie_hw), when one plays
            int mw = 0, mh = 0;
            std::uint64_t movie_serial = 0;
            if (!opt.iso.empty()) {
                audio.open();
                game = std::make_unique<GameThread>();
                std::string game_error;
                if (std::getenv("RAC2_SOFT_GS") == nullptr) {  // (RAC2_SOFT_GS=1: the software GS, the reference)
                    gpu_gs = render::create_gpu_gs(*renderer, game_error);
                    if (!gpu_gs) std::fprintf(stderr, "rac2-native: the GPU GS failed (%s): the software GS draws\n", game_error.c_str());
                    if (gpu_gs) {
                        // the saved resolution (RAC2_SCALE, when set, wins for this run)
                        if (const char* sc = std::getenv("RAC2_SCALE")) settings.scale = std::clamp(std::atoi(sc), 1, Settings::kMaxScale);
                        gpu_gs->set_scale(settings.scale);
                    }
                    game->set_backend(gpu_gs.get());
                }
                // the progress for the launcher (host/progress.h): RAC2_PROGRESS=<file> elsewhere, =0 none
                if (const char* pr = std::getenv("RAC2_PROGRESS"); pr != nullptr) {
                    if (std::strcmp(pr, "0") != 0) progress_enable(pr);
                } else if (const std::filesystem::path d = platform::data_dir(); !d.empty()) {
                    progress_enable((d / "progress.json").string());
                }
                if (!game->start(opt.iso, game_error)) {
                    std::fprintf(stderr, "rac2-native: %s\n", game_error.c_str());
                    status = 1;
                    game.reset();
                }
                input.open_first();
            }
            if (render::GsRenderer* const g = gpu_gs.get(); g != nullptr) apply_gs = [g, &settings] { g->set_scale(settings.scale); };
            if (game) {  // the graphics settings in the game's pause menu (Options, square)
                GraphicsMenu::load_font();
                rc::pad_set_filter(&GraphicsMenu::filter_fn, &graphics_menu);
                overlay.add_draw_hook([&graphics_menu, &aspect, apply_settings] {
                    if (graphics_menu.draw(aspect)) apply_settings();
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
            // (--frames: the game's vsyncs, as rac2-boot's, whatever the window's refresh; no game, the window's frames)
            auto counted = [&]() -> long {
#ifdef RAC2_HAVE_GAME
                if (game) return static_cast<long>(game->vsyncs());
#endif
                return frames;
            };
            while (running && (opt.frames < 0 || counted() < opt.frames)) {
                prof::frame_mark();
                prof::Phases phase;  // (the frame's phases, in order)
                phase.to(prof::kFrameCap);
                cap.wait(settings.fps_cap_applied());
                phase.to(prof::kEvents);
                SDL_Event e;
                while (SDL_PollEvent(&e)) {
                    const bool imgui_keys = overlay.process_event(e);
                    switch (e.type) {
                    case SDL_EVENT_QUIT:
                    case SDL_EVENT_WINDOW_CLOSE_REQUESTED: running = false; break;
                    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED: renderer->resize(e.window.data1, e.window.data2); break;
#ifdef RAC2_HAVE_GAME
                    case SDL_EVENT_GAMEPAD_ADDED: input.open_first(); break;
                    case SDL_EVENT_GAMEPAD_REMOVED: input.closed(e.gdevice.which); break;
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
                    SDL_Delay(16);  // nothing to present into; do not spin
                    continue;
                }
#ifdef RAC2_HAVE_GAME
                if (game) {
                    rc::PadState pad = input.state(!ImGui::GetIO().WantCaptureKeyboard);
#ifdef RAC2_DEVTOOLS
                    if (devtools::pad_owned(pad.buttons)) {  // (R3, when asked for, opens the debug tools; while open the pad drives them)
                        pad = rc::PadState{};
                        pad.connected = true;
                    }
#endif
                    game->set_pad(pad);
                    input.rumble(rc::pad_motors(0), settings.vibration != 0 && !game->exited());
                    if (game->exited()) running = false;
                }
#endif
                aspect = window_aspect(window, settings);  // (resized, full screen: the picture follows)
#ifdef RAC2_HAVE_GAME
                rc::set_view_aspect(aspect);
                rc::set_hud_aspect(settings.hud_aspect());
#endif
                phase.to(prof::kFrameWait);
                if (!renderer->begin_frame()) continue;  // swapchain rebuilt or not drawable: try again
                phase.to(prof::kUi);
                overlay.build_frame();
                phase.to(prof::kPicture);
#ifdef RAC2_HAVE_GAME
                if (game) {
                    render::GpuPicture gpu_picture;
                    const bool on_gpu = gpu_gs && gpu_gs->picture(gpu_picture);
                    if (!gpu_gs) game->picture(picture, pw, ph, serial);
                    display_pace.frame(*game, settings.vsync != 0);
                    if (std::getenv("RAC2_DEBUG_PICTURE") != nullptr && frames % 120 == 0) {
                        std::size_t lit = 0;
                        for (std::uint32_t px : picture) lit += (px & 0xffffff) != 0;
                        std::fprintf(stderr, "[host] frame %ld: vsync %llu picture %dx%d lit %zu\n", frames,
                                     static_cast<unsigned long long>(game->vsyncs()), pw, ph, lit);
                    }
                    renderer->clear({0.0f, 0.0f, 0.0f, 1.0f});
                    if (movie_hw_shown(movie, mw, mh, movie_serial)) renderer->draw_picture(movie.data(), mw, mh, 4.0f / 3.0f);  // a movie
                    else if (on_gpu) renderer->draw_gpu_picture(gpu_picture, aspect);
                    else if (!gpu_gs && !picture.empty()) renderer->draw_picture(picture.data(), pw, ph, aspect);
                    phase.to(prof::kPresent);
                    renderer->end_frame();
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
        }
    }  // the overlay and the renderer go before the window
    prof::shutdown();  // (a pending trace written, the CSV closed)

    SDL_DestroyWindow(window);
    SDL_Quit();
    return status;
}

}  // namespace
}  // namespace rac2::host

int main(int argc, char** argv) {
    rac2::host::Options opt;
    if (!rac2::host::parse_args(argc, argv, opt)) {
        std::fprintf(stderr, "usage: rac2-native [--frames N] [--debug-tools[=<tab>]] [<iso>]\n"
                             "  <iso>  your disc image; without it, RAC2_ISO or the one the setup was given (assets/iso-path.txt)\n"
                             "  --frames N  quit after N of the game's vsyncs (without a game: N frames of the window)\n"
                             "  --debug-tools[=<tab>]  the debug tools (F2, R3) open at the start: Profiler (the default), Game, Rendering,\n"
                             "                         Display, Audio, Input, Engine, Environment\n");
        return 2;
    }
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
