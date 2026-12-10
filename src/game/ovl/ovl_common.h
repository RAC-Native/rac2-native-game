// The EE memory accesses by rac1-native's names (its game/ee_memory.h and ovl_common.h), for the ported bodies that
// keep rac1's text (docs/native.md stage C): one per MIPS load / store, on RAC2's run time (rc::rd / rc::wr; the floats
// through fpu.h).
#ifndef RAC2_GAME_OVL_OVL_COMMON_H
#define RAC2_GAME_OVL_OVL_COMMON_H

#include "game/fpu.h"

#include <runtime/recomp/rc_runtime.h>

#include <cstdint>

namespace rac2::game {

[[gnu::always_inline]] inline int32_t lw(uint32_t a) { return rc::rd<int32_t>(a); }
[[gnu::always_inline]] inline uint32_t lwu(uint32_t a) { return rc::rd<uint32_t>(a); }
[[gnu::always_inline]] inline int32_t lh(uint32_t a) { return rc::rd<int16_t>(a); }
[[gnu::always_inline]] inline uint32_t lhu(uint32_t a) { return rc::rd<uint16_t>(a); }
[[gnu::always_inline]] inline int32_t lb(uint32_t a) { return rc::rd<int8_t>(a); }
[[gnu::always_inline]] inline uint32_t lbu(uint32_t a) { return rc::rd<uint8_t>(a); }
[[gnu::always_inline]] inline void sw(uint32_t a, uint32_t v) { rc::wr<uint32_t>(a, v); }
[[gnu::always_inline]] inline void sh(uint32_t a, uint32_t v) { rc::wr<uint16_t>(a, static_cast<uint16_t>(v)); }
[[gnu::always_inline]] inline void sb(uint32_t a, uint32_t v) { rc::wr<uint8_t>(a, static_cast<uint8_t>(v)); }
using fpu::lwc1;
using fpu::swc1;

}  // namespace rac2::game

#endif
