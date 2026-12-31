#pragma once

#ifdef RAC2_LOOK_TOOLS
#include <rac/level/world_frames.h>
#include <rac/look/look.h>
namespace rac2::game {
struct ImageTable;
}
#endif

namespace rac2::native {
#ifdef RAC2_LOOK_TOOLS
void look_draw(bool textures, float aspect);
void look_hide();

using Files = std::vector<rac::look::File>(const char*);
struct Edits {
    std::shared_ptr<const rac::look::Look> preview;
    bool visible = false;
};
Edits look_frame(const game::ImageTable&, const rac::level::GcLevel&, const rac::level::WorldFrame&, Files&);
#else
inline void look_draw(bool, float) {}
inline void look_hide() {}
#endif
} // namespace rac2::native
