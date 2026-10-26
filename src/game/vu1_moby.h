// The moby program's draw without clipping (VU1, start 0x00e): see vu1_moby.cpp.
#ifndef RAC2_GAME_VU1_MOBY_H
#define RAC2_GAME_VU1_MOBY_H

#include <runtime/vu/vu_interpreter.h>

#include <cstdint>
#include <functional>

namespace rac2::game::moby {

using Kick = std::function<void(uint32_t)>;
// the original program (start 0x00e) run on a state, its kicks handed to the function
using Original = std::function<void(VUState&, const Kick&)>;

// The draw of the moby chunk VU1 memory holds, as the program would make it; false: left to the original (nothing done)
bool draw_e(VUState& s, const Kick& kick, const Original& original);
// the original run from another start (vu1::run_original_at)
using OriginalAt = std::function<void(VUState&, uint32_t, const Kick&)>;
// (the MRP's native mobys) the clipping start 0x00a: a marked moby's chunk drawn natively; false: left to the original
bool draw_a(VUState& s, const Kick& kick, const Original& original, const OriginalAt& original_at);

// (testing) templates made, calls drawn from one, structures the original was left with
struct Counts {
    uint64_t built = 0, drawn = 0, refused = 0;
};
Counts counts();

}  // namespace rac2::game::moby

#endif
