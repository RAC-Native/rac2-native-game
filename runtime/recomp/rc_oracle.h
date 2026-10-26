// Hand ports (src/game/, `// orig: 0xADDR`) and the oracle that proves them (docs/oracle.md): the port runs in place
// of the generated function; with RAC2_ORACLE naming it, some of the game's own calls are checked: the original
// function runs first on the EE interpreter from the same registers, its memory writes are kept and undone, then the
// port runs, and the memory and the registers the caller sees must be the same.
#ifndef RAC2_RUNTIME_RECOMP_RC_ORACLE_H
#define RAC2_RUNTIME_RECOMP_RC_ORACLE_H

#include <runtime/recomp/rc_runtime.h>

#include <vector>

namespace rac2::rc {

// What the caller reads back besides the memory: nothing, $v0 (64 bits), or $f0.
enum class Ret { None, Int, Float };

// A hand port in place of the generated function at `addr` in `image` ("core", "front", "level01", ...); the image's
// direct calls to it must go through the dispatch (tools/recomp/overrides.txt). `name` is the oracle's: RAC2_ORACLE=
// <name>[,<name>...] or "all".
void register_port(const char* image, uint32_t addr, Fn port, const char* name, Ret ret);
// The same for a function whose copies in the images differ (their globals at other addresses: no `same` line), the
// copies given (src/game/image_table.h); the first names it in the reports.
void register_port_copies(const std::vector<Site>& sites, Fn port, const char* name, Ret ret);

}  // namespace rac2::rc

#endif
