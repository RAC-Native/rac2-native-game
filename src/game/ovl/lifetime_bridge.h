#pragma once
#include "animation_bridge.h"
#include "translated_calls.h"
#include <rac/moby/init.h>
#include <rac/moby/spawn.h>
#include "update.h"
#include <game/image_table.h>
#include <rac/moby/layout.h>
#include <rac/moby/lifetime.h>

namespace rac2::game::lifetime_bridge {

using Object = rac2::moby::Moby<rac2::moby::Rac2>;

struct RetireCalls {
    TranslatedCalls& calls;
    void move_grid(Object m, uint32_t rect, uint32_t frame) {
        auto& c = calls.cpu;
        c.set32(2, int32_t(frame));
        c.gpr[3].lo = c.gpr[4].lo;
        c.set32(4, m.address());
        c.set32(5, int32_t(rect));
        calls.link(0x4c);
        moby_grid_move(c);
    }
};

// L1 306250. The first dynamic slot follows the list pointer at 1b255c.
inline void retire(rc::Ctx& c) {
    const auto& t = image_row("moby_retire");
    TranslatedCalls calls(c, t.f.moby_retire);
    TranslatedCalls::Frame frame(calls, 16, 0, 0);
    RetireCalls hooks{calls};
    rac2::moby::moby_retire(Object(c.r32(4)), {t.g.moby_list + 4, t.g.anim_sound_frame}, hooks);
}

// L1 305fe0. All five tables move with the roots in each level.
inline rac2::moby::ClassTables class_tables(const ImageTable& t) {
    const auto roots = t.g.anim_slot_roots;
    return {t.g.moby_list, roots + 0xfa0, roots + 0x640, roots + 0xa00, roots + 0xdc0, roots + 0x2fa0};
}

struct InitCalls {
    TranslatedCalls& calls;
    void clear(uint32_t p, uint32_t size) {
        for (unsigned i = 0; i < size; i += 4)
            ee_write<uint32_t>(p + i, 0);
    }
    void frames(Object m) {
        calls.cpu.set32(4, m.address());
        calls.link(0x1f0);
        animation_bridge::frames(calls.cpu);
    }
};

inline void init(rc::Ctx& c) {
    const auto& t = image_row("moby_init");
    const auto tables = class_tables(t);
    const Object m(c.r32(4));
    TranslatedCalls calls(c, t.f.moby_retire - 0x270);
    TranslatedCalls::Frame frame(calls, 32, 0, 2);
    InitCalls hooks{calls};
    rac2::moby::moby_init(m, c.r32(5), tables, hooks);

    // Caller-visible outputs of the short fallback and the animation tail.
    const auto slot = ee_read<uint8_t>(m.address() + 0x22);
    const auto model = m.class_record();
    c.set32(9, 0x7f);
    c.set32(10, slot);
    if (!model || !ee_read<uint32_t>(model + 0x48)) {
        c.set32(6, 0x80);
        c.gpr[7].lo = 0x0040404000000000ull;
        c.set32(8, 0x7f80);
    }
    if (!model) {
        const auto update = ee_read<uint32_t>(m.address() + 0x64);
        c.set32(2, update ? tables.fallback + slot * 4 : 7);
        c.set32(3, update);
        c.set32(4, tables.fallback);
        c.set32(5, 5);
        return;
    }
    c.set32(1, 0x3f800000);
    c.fpr[0] = ee_read<float>(m.address() + 0x2c);
    c.fpr[1] = 1.f;
    const auto seq = ee_read<uint32_t>(model + 0x48);
    if (!seq) {
        c.set32(2, model);
        c.set32(3, 0);
        c.set32(4, ee_read<uint16_t>(model + 0x44) | (ee_read<uint32_t>(m.address() + 0x64) ? 0u : 2u));
        c.set32(5, model);
        return;
    }
    c.set32(4, model);
    const auto count = ee_read<uint8_t>(model + 0xc);
    if (count != 1) {
        c.set32(2, count);
        c.set32(3, 1);
    } else if (ee_read<uint8_t>(seq + 0x10) >= 2) {
        c.set32(2, 0);
        c.set32(3, seq);
    } else {
        const auto tail = ee_read<int8_t>(seq + 0x11);
        c.set32(2, tail < 0 ? ee_read<uint16_t>(m.address() + 0x34) : seq);
        c.set32(3, tail);
    }
}

// L1 305ee8. The reservation count is 0xdc before the list pointer
// and the array of fixed-size blocks is four words after it.
inline rac2::moby::SpawnPool pool(const ImageTable& t) {
    const auto list = t.g.moby_list;
    return {{list + 4, t.g.anim_sound_frame}, list + 8, list - 0xdc, list + 16};
}

struct SpawnCalls {
    TranslatedCalls& calls;
    const ImageTable& t;
    void init(Object m, uint32_t kind) {
        auto& c = calls.cpu;
        c.set32(16, m.address());
        c.set32(2, 0);
        c.set32(3, rac2::moby::reuse_frame(m));
        c.set32(7, 0xff);
        calls.call(t.f.moby_retire - 0x270, 0x70, {m.address(), kind});
    }
    void clear(uint32_t p, uint32_t size) {
        InitCalls{calls}.clear(p, size);
        auto& c = calls.cpu;
        c.set32(3, p);
        c.set32(4, p + size);
        c.set32(5, 0);
        c.set32(6, 0);
    }
    void exhausted() {
        const auto slots = pool(t);
        const auto end = ee_read<uint32_t>(slots.end);
        if (ee_read<uint32_t>(slots.slots.first_dynamic) < end)
            calls.cpu.set32(7, 0xff);
        calls.call(t.f.debug_printf, 0xe4, {t.g.moby_overflow - 0x80, ee_read<uint32_t>(slots.slots.frame)});
    }
};

inline void spawn(rc::Ctx& c) {
    const auto& t = image_row("moby_spawn");
    TranslatedCalls calls(c, t.f.moby_retire - 0x368);
    TranslatedCalls::Frame frame(calls, 16, 0, 1);
    SpawnCalls hooks{calls, t};
    const auto slots = pool(t);
    const auto count = ee_read<uint32_t>(slots.available);
    c.gpr[6].lo = c.gpr[4].lo;
    const uint32_t result = rac2::moby::moby_spawn<rac2::moby::Rac2>(c.r32(4), 0, slots, hooks);
    if (result && count) c.set32(1, (slots.available + 0x8000) & 0xffff0000u);
    c.gpr[16].lo = ee_read<uint64_t>(calls.sp);
    c.set32(2, result);
}

// The scan leaves the first address past the tail and the last counted
// state in the caller's registers, even when no end marker was found.
inline void count_slots(rc::Ctx& c) {
    const auto slots = pool(image_row("moby_free_slots_count"));
    const auto first = ee_read<uint32_t>(slots.slots.first_dynamic);
    const auto scan = rac2::moby::moby_free_slots_count<rac2::moby::Rac2>(slots);
    c.set32(2, 0);
    c.set32(3, scan.end);
    c.set32(4, scan.next);
    c.set32(5, scan.past_end);
    if (first < scan.end) {
        c.set32(6, scan.end);
        c.set32(7, scan.frame);
        c.set32(8, 1);
    }
    if (scan.last_counted) {
        c.set32(1, (slots.available + 0x8000) & 0xffff0000u);
        c.set32(3, ee_read<uint8_t>(scan.last_counted + 0x20) ^ 0xff);
    }
}

inline void install() {
    register_update_copies([](const ImageTable& t) { return t.g.anim_slot_roots ? t.f.moby_retire - 0x3f8 : 0; }, count_slots,
                           "moby_free_slots_count");
    register_update_copies([](const ImageTable& t) { return t.g.anim_slot_roots ? t.f.moby_retire - 0x368 : 0; }, spawn, "moby_spawn",
                           rc::Ret::Int);
    register_update_copies([](const ImageTable& t) { return t.g.anim_slot_roots ? t.f.moby_retire - 0x270 : 0; }, init, "moby_init");
    register_update_copies([](const ImageTable& t) { return t.g.anim_slot_roots ? t.f.moby_retire : 0; }, retire, "moby_retire");
}

}  // namespace rac2::game::lifetime_bridge
