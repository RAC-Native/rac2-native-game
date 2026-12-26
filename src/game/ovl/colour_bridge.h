#pragma once
#include <rac/moby/colour.h>
#include <runtime/recomp/rc_oracle.h>
#include <runtime/recomp/rc_runtime.h>

namespace rac2::game::colour_bridge {

inline auto field(const rc::Ctx& c) {
    return rac2::moby::Moby<rac2::moby::ObjectFields>(c.r32(4)).colour();
}

// Preserve the shifted arguments for translated callers as well as v0.
// orig: L1:0x00307ea8
inline void packed(rc::Ctx& c) {
    auto* r = &c.gpr[0];
    const auto parts = rac2::moby::moby_set_color_packed(field(c), r[5].lo, r[6].lo, r[7].lo, r[8].lo);
    r[5].lo = parts.first;
    r[7].lo = parts.second;
    r[8].lo = parts.third;
    r[2].lo = parts.word();
}

inline void publish_high(rc::Ctx& c, rac2::moby::ColourParts parts) {
    auto* r = &c.gpr[0];
    r[5].lo = parts.first;
    r[6].lo = parts.second;
    r[7].lo = parts.third;
    r[2].lo = parts.word();
}

// orig: L1:0x00307ec8
inline void set_high(rc::Ctx& c) {
    auto* r = &c.gpr[0];
    const auto parts = rac2::moby::moby_set_color_hi(field(c), r[5].lo, r[6].lo, r[7].lo);
    publish_high(c, parts);
}

// orig: L1:0x00307ef8
inline void get_high(rc::Ctx& c) {
    const auto hi = rac2::moby::moby_get_color_hi(field(c));
    hi.store(c.r32(5), c.r32(6), c.r32(7));
    c.gpr[4].lo = hi.word;
    c.set32(1, hi.first());
    c.set32(2, hi.second());
    c.set32(3, hi.third());
}

inline void install() {
    rc::register_port("level01", 0x307ea8, packed, "moby_set_color_packed", rc::Ret::Int);
    rc::register_port("level01", 0x307ec8, set_high, "moby_set_color_hi", rc::Ret::Int);
    rc::register_port("level01", 0x307ef8, get_high, "moby_get_color_hi", rc::Ret::Int);
}

}  // namespace rac2::game::colour_bridge
