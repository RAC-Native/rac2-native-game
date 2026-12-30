#pragma once
#include "update.h"
#include <rac/moby/flag.h>
#include <rac/moby/hit_record.h>
#include <rac/moby/layout.h>
#include <rac/moby/lookup.h>

namespace rac2::game::contact_bridge {

using Object = rac2::moby::Moby<rac2::moby::Rac2>;

inline void collision_flag(rc::Ctx& c) {
    const Object m(c.r32(4));
    uint32_t word = c.r32(3);
    c.set32(2, rac2::moby::moby_coll_flag8(m, word));
    if (m.collision()) c.set32(3, word);
}

// L1 311e60 spills the return address around its vector clear.
inline void init_record(rc::Ctx& c) {
    ee_write(c.r32(29) - 16, c.gpr[31].lo);
    c.gpr[2].lo = c.gpr[4].lo;
    rac2::moby::hit_rec_init({c.r32(4)}, c.r32(5), c.r32(6), c.fpr[12]);
}

// L1 311e90
inline void directed_record(rc::Ctx& c) {
    const auto direction = rac2::moby::hit_rec_direction(rac2::moby::HitRecord{c.r32(4)}, c.r32(5), c.r32(6), c.fpr[12], c.r32(7));
    c.gpr[2] = std::bit_cast<u128>(direction);
    c.set32(3, 1);
}

inline void take_hit(rc::Ctx& c) {
    const auto& g = image_row("moby_take_hit").g;
    const Object m(c.r32(4));
    const auto hit = rac2::moby::moby_take_hit(m, {g.coll_hits, g.coll_out + 0x14}, c.r32(5), c.r32(6) != 0);
    c.set32(2, hit.match);
    c.set32(3, hit.candidate);
    if (hit.candidate != 0xff) c.set32(7, hit.owner);
    c.set32(8, 0xff);
}

inline void install() {
    register_update_copies([](const ImageTable& t) { return t.f.hit_rec_init; }, init_record, "hit_rec_init", rc::Ret::Int);
    register_update_copies([](const ImageTable& t) { return t.f.hit_rec_direction; }, directed_record, "hit_rec_direction", rc::Ret::Int);
    register_update_copies([](const ImageTable& t) { return t.f.moby_coll_flag8; }, collision_flag, "moby_coll_flag8", rc::Ret::Int);
    register_update_copies([](const ImageTable& t) { return t.f.moby_take_hit; }, take_hit, "moby_take_hit", rc::Ret::Int);
}

}  // namespace rac2::game::contact_bridge
