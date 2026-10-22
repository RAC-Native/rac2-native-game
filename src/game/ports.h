// The hand ports (docs/plan.md, rule 2): one original function each, `// orig: 0xADDR`, proved by the oracle
// (runtime/recomp/rc_oracle.h). Each is listed in ports.cpp and in tools/recomp/overrides.txt.
#ifndef RAC2_GAME_PORTS_H
#define RAC2_GAME_PORTS_H

#include <runtime/recomp/rc_runtime.h>

namespace rac2::game {

using rc::Ctx;

// libc.cpp: the C library (newlib) the game links
void rand_(Ctx& c);

// vec_math.cpp: the engine's vector math
void vec3_set_length(Ctx& c);

// All of them in place of the generated functions (after the images are registered).
void ports_register();

}  // namespace rac2::game

#endif
