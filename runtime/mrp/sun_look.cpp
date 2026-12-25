// See sun_look.h.
#include "sun_look.h"

#include <array>
#include <cstdlib>
#include <mutex>

namespace rac2::mrp {

namespace {
std::mutex g_lock;
std::array<SunFrame, 16> g_frames;  // (by the number's low bits: the drawing is a few frames behind at most)
}  // namespace

bool sun_look_on() {
    static const bool env = [] {
        const auto on = [](const char* name) {
            const char* v = std::getenv(name);
            return v != nullptr && std::atoi(v) > 0;
        };
        return on("RAC2_SUN_SHADOWS") || on("RAC2_SUN_RAYS");
    }();
    return env || g_sun_wanted.load(std::memory_order_relaxed);
}

void sun_frame_put(const SunFrame& f) {
    const std::lock_guard hold(g_lock);
    g_frames[f.id % g_frames.size()] = f;
}

bool sun_frame(uint32_t id, SunFrame& out) {
    const std::lock_guard hold(g_lock);
    out = g_frames[id % g_frames.size()];
    return id != 0 && out.id == id;
}

}  // namespace rac2::mrp
