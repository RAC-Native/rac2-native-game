// The world's frames on their way from the game's thread to the one that draws (the scene's marker in the GS's order, the hooks
// scene_prepare and scene_draw of rac-engine src/rac/gs_gpu/gs_hooks.h). A marker may never arrive (a frame dropped before the
// core, a device that calls no hook), and the colours a frame changed are needed by every later one: prepare() gives the changes of
// all the frames up to its own, and when too many wait, the whole table once in their place.
#ifndef RAC2_NATIVE_WORLD_FRAMES_H
#define RAC2_NATIVE_WORLD_FRAMES_H

#include "native/tie_light.h"

#include <rac/scene/world_cull.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>

namespace rac2::native {

// A level's geometry, made once by the game's side and never changed: what the drawing loads when a frame brings another
struct WorldModel {
    std::vector<rac::scene::WorldClass> classes;
    std::vector<rac::scene::WorldInstance> instances;
    std::vector<rac::scene::Placement> placements;
    std::vector<rac::scene::Mesh> meshes;
    MeshBuilder mesh;
    std::vector<uint32_t> colours;  // the table as it was when the level was made: every frame's changes come after
    std::shared_ptr<const std::vector<formats::Texture>> textures;
};

struct WorldFrame {
    uint32_t id = 0;  // the marker's
    std::shared_ptr<const WorldModel> model;
    rac::scene::View view;
    std::vector<uint8_t> zones;  // (view.zones' bytes, if it has any)
    float w_scale = 1;           // the GS's w of a point over its depth in the view
    rac::scene::DrawList list;
    TieLight::Changes changes;
};

class WorldFrames {
public:
    static constexpr size_t kMost = 8;
    struct Prepared {
        WorldFrame frame;
        std::vector<TieLight::Changes> before;  // of the frames that were not drawn, oldest first; then the frame's own
    };
    // The game's: a frame, its changes taken from `light`
    void put(WorldFrame f, TieLight& light) {
        const std::lock_guard lock(mutex_);
        f.changes = light.take();
        if (waiting_.size() >= kMost) {  // (nobody draws: what waits is in the table too)
            waiting_.clear();
            f.changes = {};
            f.changes.rgba = light.table();
            if (!f.changes.rgba.empty()) f.changes.relit.push_back({0, f.changes.rgba});
        }
        waiting_.push_back(std::move(f));
    }
    // The drawing's, once for each marker. Nothing: the frame is not there (any more), and what waits goes with a later one
    std::optional<Prepared> prepare(uint32_t id) {
        const std::lock_guard lock(mutex_);
        const auto at = std::find_if(waiting_.begin(), waiting_.end(), [&](const WorldFrame& f) { return f.id == id; });
        if (at == waiting_.end()) return std::nullopt;
        Prepared p;
        for (auto i = waiting_.begin(); i != at; ++i) p.before.push_back(std::move(i->changes));
        p.frame = std::move(*at);
        if (!p.frame.zones.empty()) p.frame.view.zones = p.frame.zones;
        waiting_.erase(waiting_.begin(), at + 1);
        return p;
    }
    // Another level: what waits is the old one's
    void clear() {
        const std::lock_guard lock(mutex_);
        waiting_.clear();
    }

private:
    std::mutex mutex_;
    std::deque<WorldFrame> waiting_;
};

}  // namespace rac2::native

#endif
