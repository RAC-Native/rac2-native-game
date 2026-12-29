#pragma once
#include "translated_calls.h"
#include "update.h"
#include <rac/moby/anim_record.h>
#include <game/image_table.h>
#include <rac/moby/animation.h>
#include <rac/moby/anim_time.h>
#include <rac/moby/set_anim.h>
#include <rac/moby/layout.h>
#include <runtime/recomp/rc_runtime.h>

namespace rac2::game::animation_bridge {

using Object = rac2::moby::Moby<rac2::moby::Rac2>;

// orig: L1 0x003062a8. The 16 captured poses precede their root table
// in all 27 levels. Neither table is present in the two front ends.
inline void frames(rc::Ctx& c) {
    const auto& g = image_row("moby_anim_frames").g;
    const auto p = rac2::moby::moby_anim_frames(Object(c.r32(4)), g.anim_slot_roots - 0x8000);
    c.gpr[8].lo = c.gpr[4].lo;
    c.set32(2, p.second_entry);
    c.set32(3, p.second);
    c.set32(4, p.second_slot);
    c.set32(5, p.second_offset);
    if (!p.captured) {
        c.set32(6, p.first_offset);
        c.set32(7, p.first);
    }
}

// orig: L1 0x00306e90, first step 0x00306b40.
inline void start(rc::Ctx& c) {
    const auto base = image_row("moby_anim_rec_start").f.moby_anim_lerp_slots - 0x360;
    TranslatedCalls calls(c, base);
    TranslatedCalls::Frame frame(calls, 16, 0, 0);
    const auto publish = [&](rac2::moby::AnimationStart s) {
        c.set32(1, 0x3f800000);
        c.set32(2, s.sequence);
        c.set32(3, s.key);
        c.fpr[0] = s.rate;
        c.fpr[1] = 1.0f;
    };
    const bool step = c.gpr[9].lo != 0;
    const auto result = rac2::moby::moby_anim_rec_start(Object(c.r32(4)), rac2::moby::AnimationRecord(c.r32(5)),
        c.r32(6), c.r32(7), int32_t(c.r32(8)), step, [&](auto, auto state) {
            publish(state);
            calls.call(base - 0x350, 0x58);
        });
    if (!step) publish(result);
}

// orig: L1 0x00310060
inline void select_animation(rc::Ctx& c) {
    const auto& t = image_row("moby_set_anim");
    TranslatedCalls calls(c, t.f.fog_region_at + 0xd58);
    TranslatedCalls::Frame frame(calls, 32, 0, 2);
    const auto result = rac2::moby::moby_set_anim(Object(c.r32(4)), c.r32(5), int64_t(c.gpr[6].lo),
                                                   t.g.anim_slot_roots - 0x8000);
    c.gpr[8].lo = c.gpr[4].lo;
    if (result.keys.captured) c.gpr[7].lo = c.gpr[5].lo;
    else c.set32(7, result.keys.first);
    c.set32(6, result.keys.captured ? result.sequence : result.keys.first_offset);
    c.set32(5, result.keys.second_offset);
    c.set32(4, result.root);
    c.set32(3, result.sequence);
    c.set32(2, result.slot);
    c.fpr[0] = result.time;
}

// L1 306448. The sample conversion leaves its signed input in a0.
// The original also preserves f20 in the frame used by the caller.
inline void time(rc::Ctx& c) {
    const auto& t = image_row("moby_anim_time");
    TranslatedCalls calls(c, t.f.moby_sound_update + 0xe0);
    TranslatedCalls::Frame frame(calls, 48, 0, 2);
    ee_write<float>(calls.sp + 32, c.fpr[20]);
    const Object m(c.r32(4));
    const rac2::moby::Animation<rac2::moby::Rac2> a(m);
    const auto result = rac2::moby::moby_anim_time(m);
    using Step = rac2::moby::AnimationTime::Step;
    c.fcr_c = result.step == Step::Exact;
    c.set32(1, 0x3d800000);
    c.set32(4, result.last_sample);
    c.fpr[0] = result.value;
    c.fpr[1] = 0.0625f;
    if (result.step == Step::Exact) {
        c.set32(2, a.sequence(0));
        c.set32(3, 0xff);
        return;
    }
    const bool change = result.step == Step::SequenceChange;
    c.set32(2, change ? uint8_t(a.sequence(1)) : result.step == Step::Wrap);
    c.set32(3, change ? uint8_t(a.sequence(0)) : uint8_t(a.key(0)));
    c.fpr[2] = a.elapsed();
    if (result.step == Step::Blend) {
        c.fpr[1] = a.elapsed();
        c.fpr[2] = 0.0625f;
    }
}

inline void install() {
    register_update_copies([](const ImageTable& t) -> uint32_t {
        return t.g.anim_slot_roots ? t.f.moby_sound_update + 0xe0 : 0;
    }, time, "moby_anim_time", rc::Ret::Float);
    register_update_copies([](const ImageTable& t) -> uint32_t {
        return t.f.fog_region_at ? t.f.fog_region_at + 0xd58 : 0;
    }, select_animation, "moby_set_anim");
    register_update_copies([](const ImageTable& t) -> uint32_t {
        return t.g.anim_slot_roots ? t.f.moby_anim_lerp_slots - 0x360 : 0;
    }, start, "moby_anim_rec_start");
    register_update_copies([](const ImageTable& t) -> uint32_t {
        return t.g.anim_slot_roots ? t.f.moby_retire + 0x58 : 0;
    }, frames, "moby_anim_frames");
}

}  // namespace rac2::game::animation_bridge
