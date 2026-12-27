// The recompiled game, run by a host: the boot ELF loaded from the player's ISO, the generated code registered, the
// HLE kernel, the host IOP and the graphics replica started, then one vsync at a time.
#pragma once

#include <runtime/recomp/rc_pad.h>
#include "formats/iso9660.h"

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace rac::io {
class IsoImage;
}
namespace rac2::formats {
using Iso = rac::io::IsoImage;  // (formats/iso9660.h)
}
namespace rac::gs_gpu {
class Backend;
}
namespace rac2::gs {
using rac::gs_gpu::Backend;
}

namespace rac2::host {

// Loads and starts the game on the calling thread (the kernel's fibers live on it: every later vsync must run there
// too). `iso` must outlive the game. False with the reason in `error`.
bool game_boot(formats::Iso& iso, const std::string& iso_path, std::string& error);
// One vsync: the controllers' state taken, the picture the PCRTC shows read into `rgba` (w x h, 0xAABBGGRR; false
// when the display is off), the game run to its next vsync. `running` false: the game exited. `drawn` (when set) is
// called once the GS threads have drawn the vsync before (its picture published), before the game's code runs.
bool game_vsync(std::vector<std::uint32_t>& rgba, int& w, int& h, bool& running, void (*drawn)(void*) = nullptr, void* arg = nullptr);
// (the game's thread, after a vsync) Options > Display > Game Speed applies to the next one: the game in play. The menus, the
// loads, the movies and the cutscenes run at full speed (docs/graphics.md, "Game Speed"). RAC2_SPEED_LOG=1: each change on stderr.
bool game_speed_applies();

// The pacing's spin before a vsync's slot (RAC2_PACE_SPIN_US, microseconds, 500 by default): the clock's pacing sleeps to that
// much before the slot, then yields to it -- a sleep alone wakes late. 0.1: solid 60
std::chrono::nanoseconds pace_spin_us();

// The game on a thread of its own, paced to the PS2's 59.94 vsyncs a second (slower when the host cannot keep up), or to
// the display's refresh (display_tick):
// the window's thread reads the latest picture and hands it the controller.
class GameThread {
public:
    GameThread() = default;
    ~GameThread();
    GameThread(const GameThread&) = delete;
    GameThread& operator=(const GameThread&) = delete;

    // The GPU renderer of the GS (null: the software GS and picture()); set before start, it must outlive the thread.
    void set_backend(gs::Backend* backend) { backend_ = backend; }
    bool start(const std::string& iso_path, std::string& error);
    // The latest picture if it is newer than `serial` (which it updates).
    bool picture(std::vector<std::uint32_t>& rgba, int& w, int& h, std::uint64_t& serial);
    // The pictures shown so far (one a vsync: the latest is picture()'s, or the GPU GS's) once above `after`, or after
    // `timeout_ms`. A GPU picture counts once the next vsync's start found it drawn: on the game's clock, so the window
    // that shows each as it counts shows them evenly (the drawing's own end varies with its work).
    std::uint64_t wait_picture(std::uint64_t after, double timeout_ms);
    std::uint64_t pictures() {
        std::lock_guard<std::mutex> lock(m_);
        return shown_;
    }
    void set_pad(const rc::PadState& s, double read_at = 0.0);  // (`read_at`, ms: when the window read it, for pad_of)
    // When the pad was read that the game had as it made the `n`-th picture (rc::gpu_vsyncs_published); 0: not known.
    double pad_of(std::uint64_t n);
    std::uint64_t vsyncs() const { return vsyncs_.load(std::memory_order_relaxed); }
    bool exited() const { return exited_.load(); }

    // (the debug tools) the game held between two vsyncs, one vsync run while held, the pacing off (as fast as it goes)
    // Pause on Focus Loss (main.cpp: rac::ui::FocusHold): held between two vsyncs as the debug tools' pause, apart from it
    void set_held(bool on) { held_.store(on); }
    bool held() const { return held_.load(); }
    void set_paused(bool on) { paused_.store(on); }
    bool paused() const { return paused_.load(); }
    void step() { steps_.fetch_add(1); }
    void set_unpaced(bool on) { unpaced_.store(on); }
    bool unpaced() const { return unpaced_.load(); }
    // the game's speed (1: the console's 59.94 vsyncs a second); not 1, the clock paces the vsyncs (not the display)
    void set_speed(float x) { speed_.store(x); }
    float speed() const { return speed_.load(); }
    // Options > Display > Game Speed (1 .. 0.5): the game's speed in play only (game_speed_applies), times set_speed's
    void set_player_speed(float x) { player_speed_.store(x); }
    // the speed the last vsync was paced at (the two above; 1 out of play)
    float pace_speed() const { return pace_speed_.load(std::memory_order_relaxed); }

    // The display paces the vsyncs (from the window's thread): one vsync starts at each tick - the window presenting with
    // V-Sync on a display of 59.94 Hz times 1, 2 or 4 (60, 120, 240 Hz: 60.00), a tick every that many refreshes, just
    // after it took the picture to show. Each picture is then published before the window's next frame and shown the
    // same number of refreshes; on the game's own clock the two drift and the pictures stay 1, 2 or 3 refreshes of a
    // 120 Hz display. A tick that comes during a vsync starts the next at once (one held, never more); no tick for two
    // vsyncs: the game's clock again. display_untick: the clock from now on.
    void display_tick() {
        {
            std::lock_guard<std::mutex> lock(tick_m_);
            tick_ = true;
        }
        ticking_ = true;
        tick_cv_.notify_one();
    }
    void display_untick() {
        if (!ticking_.exchange(false)) return;
        std::lock_guard<std::mutex> lock(tick_m_);
        tick_cv_.notify_one();
    }

private:
    void run();

    std::unique_ptr<formats::Iso> iso_;
    gs::Backend* backend_ = nullptr;
    std::string iso_path_;
    std::thread thread_;
    std::atomic<bool> stop_{false}, exited_{false};
    std::atomic<bool> paused_{false}, unpaced_{false};
    std::atomic<bool> held_{false};
    std::atomic<int> steps_{0};
    std::atomic<float> speed_{1.0f}, player_speed_{1.0f}, pace_speed_{1.0f};
    std::mutex tick_m_;
    std::condition_variable tick_cv_;
    bool tick_ = false;
    std::atomic<bool> ticking_{false};
    std::atomic<std::uint64_t> vsyncs_{0};
    std::mutex m_;
    std::condition_variable pic_cv_;
    std::vector<std::uint32_t> pic_;
    int pw_ = 0, ph_ = 0;
    std::uint64_t serial_ = 0, shown_ = 0;
    rc::PadState pad_ = [] { rc::PadState s; s.connected = true; return s; }();
    double pad_at_ = 0.0;
    std::array<double, 64> pads_at_{};  // (each vsync's)
    // boot result handed back to start()
    std::mutex boot_m_;
    bool boot_done_ = false, boot_ok_ = false;
    std::string boot_error_;
};

}  // namespace rac2::host
