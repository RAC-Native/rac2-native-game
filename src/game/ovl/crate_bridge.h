#pragma once
#include "crate_types.h"
#include "crate_sites.h"
#include "colour_bridge.h"
#include "translated_calls.h"
#include "update.h"

namespace rac2::game::crate {

// L1 0x391080 and 0x3918d0. Return offsets use the 0x390000 page
// of the reference image. Keep the two EE frames visible to the helpers.
struct Game::Calls : logic::CrateStack<Game>, TranslatedCalls {
    const ImageTable& t;
    const Sites& s;
    explicit Calls(rc::Ctx& c) : Calls(c, image_row("crate_update")) {}
    Calls(rc::Ctx& c, const ImageTable& row) : TranslatedCalls(c, sites(row).update - 0x1080), t(row), s(sites(row)) {}

    void settle(Box m) {
        group_pass = true;
        alone = m.group() == 0xff;
        link(0x11dc);
        Frame frame(*this, 0xa0, 0x50, 8);
        logic::Crate<Game>::crate_settle(m, *this);
        group_pass = false;
    }
    void begin_settle(Box m) { stack_cursor(m.address()); }
    void stack_cursor(uint32_t ptr) { ee_write(sp + 0x40, ptr); }
    bool alone = false;
    bool group_pass = false;
    int rand_mod(int n) { return call(s.random, alone ? 0x1934 : 0x1b54, {uint32_t(n)}); }
    float angle_add(float a, float b) {
        cpu.fpr[12] = a;
        cpu.fpr[13] = b;
        call(t.f.angle_add, alone ? 0x197c : 0x1b9c);
        return cpu.fpr[0];
    }
    void retire(Box m) { call(t.f.moby_retire, group_pass ? (alone ? 0x19dc : 0x1bf8) : 0x154c, {m.address()}); }
    bool is_crate(uint32_t a, logic::CrateCheck site) {
        constexpr uint32_t returns[] = {0x115c, 0x1178, 0x1a90, 0x1b34, 0x1cac, 0x1d10, 0x1d54, 0x1ddc, 0x20a0, 0x20d0};
        return call(t.f.mat_to_euler_r + 0x4e8, returns[static_cast<unsigned>(site)], {a});
    }
    bool platform_data(uint32_t a) { return call(s.platform, alone ? 0x1ab0 : 0x1e6c, {a}); }
    uint32_t hit() { return ee_read<uint32_t>(t.g.coll_out + 0x18); }
    float hit_z() { return ee_read<float>(t.g.coll_out + 0x28); }
    bool ray_down(Box m, float dz, bool second) {
        const auto from = sp + (second ? 32 : 0);
        ray(m, from, dz);
        return call(t.f.segment_collide_v, second ? 0x1e4c : (alone ? 0x1a58 : 0x1c78), {from, from + 16, 2, 0, 0});
    }
    void attach(Box m, uint32_t target, uint32_t pos, uint32_t angles, bool single) {
        call(s.platform + 0x548, single ? 0x1ae4 : 0x1e9c,
             {ee_read<uint32_t>(sp + 0x44), target, m.position(), m.angles(), pos, angles});
    }
    void add_up(Box a, Box b) { call(t.f.vec3_add, 0x1d44, {a.position(), a.position(), b.up()}); }
    void distance(Box a, Box b) { call(t.f.vec3_length + 0x78, 0x20e8, {a.position(), b.position()}); }
    void invalid_link() { call(t.f.memcpy - 0x88, 0x1d6c); }
    uint32_t cursor(int slot, uint32_t arg, bool start, uint32_t ra) {
        const auto addr = sp + 0x40 + 4 * slot;
        call(s.first + (start ? 0 : 0xe8), ra, {addr, arg, 0, 0});
        return ee_read<uint32_t>(addr);
    }
    int pass = 0;
    uint32_t first(int slot, uint32_t group) {
        ++pass;
        return cursor(slot, group, true, pass == 1 ? 0x1b0c : pass == 2 ? 0x1db4 : 0x2088);
    }
    uint32_t next(int slot, uint32_t a) {
        return cursor(slot, a, false,
                      pass == 1   ? 0x1d94
                      : pass == 2 ? 0x2068
                      : slot == 2 ? (ee_read<uint32_t>(sp + 0x40) == a ? 0x20b8 : 0x20fc)
                                  : 0x211c);
    }
    void initial_state(Box m);
    void clear_motion(uint32_t v) { call(t.f.vec_clear, 0x1188, {v}); }
    void place(Box, Vars);
    uint32_t companion(Box m, bool alt) { return call(s.companion, 0x1228, {m.address(), alt}); }
    void special_companion(Box, Vars);
    bool moving(uint32_t);
    void stack(Box m) { call(s.update + 0x1768, 0x10d4, {m.address()}); }
    uint32_t take_hit(Box m) { return call(s.hit, 0x10fc, {m.address(), 0x05830001, 0}); }
    int state = 0;
    void enter_state(Box m, uint32_t, bool) { state = m.state(); }
    bool reset_age(Box m) { return call(s.reset, 0x1238, {m.address()}); }
    uint32_t hero(uint32_t off);
    bool hero_touches(Box m);
    uint32_t hero_substate();
    bool breaks(Box m, LocalCrate::Hit h);
    void destroy(Box m, bool contact, uint32_t damage, uint32_t ra) {
        call(s.update + 0x1230, ra, {m.address(), contact, damage});
        call(s.update + 0x10d8, ra + 8, {m.address()});
    }
    void break_on_contact(Box m) { destroy(m, true, 0, 0x12c0); }
    void break_on_hit(Box m, uint32_t h) { destroy(m, false, h, 0x1390); }
    void blow_up(Box m) { destroy(m, true, 0, 0x1860); }
    void blast(Box m, Vars p) {
        blast_record(m, sp);
        const auto center = sp + 0x30;
        cpu.fpr[12] = 0.5f;
        call(t.f.vec3_set_length, 0x141c, {center, m.up()});
        call(t.f.vec3_add, 0x142c, {center, center, m.position()});
        call(t.f.int_to_float, 0x1434, {p.blast_age()});
        const float radius = cpu.fpr[0] * 0.05f;
        ee_write(sp + 0x14, 1u);
        cpu.fpr[12] = radius + radius;
        call(t.f.mobys_in_sphere, 0x1464, {center, 16, m.address(), sp});
        ee_write(sp + 0x14, 0x30000u);
        cpu.fpr[12] = radius * 3;
        const auto count = call(t.f.mobys_in_sphere, 0x1494, {center, 16, hero(0x2290), 0});
        if (count) {
            cpu.fpr[12] = 4;
            cpu.fpr[13] = cpu.fpr[14] = 1;
            call(s.damage, 0x14d4, {m.address(), center, t.g.grid_query_out, count, hero(0x2290), 0x10000, 0, 0x30000});
        }
    }
    void hide(Box);
    uint8_t respawn_time() { return call(s.random + 0x40, 0x153c, {30, 60}); }
    bool off_screen(Box m) {
        top(m, sp);
        cpu.fpr[12] = m.radius();
        return call(t.f.float_to_int + 0xc8, 0x15b4, {sp}) == 0xffffffffu;
    }
    void prepare_respawn(Box);
    void show(Box m) { call(t.f.fog_region_at + 0x1110, 0x15ec, {m.address(), 1, 0xffffffffu}); }
    uint16_t visible_flags(Box);
    uint32_t respawn_first(Box m) { return cursor(0, m.group(), true, 0x167c); }
    uint32_t respawn_next(uint32_t a) { return cursor(0, a, false, 0x16ec); }
    float distance_xy(Box a, Box b) {
        call(t.f.vec3_length + 0xb0, 0x16a8, {a.position(), b.position()});
        return cpu.fpr[0];
    }
    float floor(Box m) {
        cpu.fpr[12] = 0.5f;
        call(s.floor, 0x171c, {m.position(), 0});
        return cpu.fpr[0];
    }
    bool countdown(uint32_t timer) { return call(t.f.timer_tick_i16 + 0x30, state == 6 ? 0x15c8 : 0x1888, {timer}); }
    uint8_t short_fuse() {
        cpu.fpr[12] = 5;
        cpu.fpr[13] = 15;
        call(s.random + 0x98, state == 1 ? 0x135c : 0x1794);
        cpu.fpr[12] = cpu.fpr[0];
        return call(t.f.float_to_int, state == 1 ? 0x1364 : 0x179c);
    }
    void beep(Box m) { call(t.f.sound_event_start, 0x17dc, {1, 32, m.address()}); }
    void colour_written(Box m, moby::ColourParts parts) {
        cpu.set32(4, m.address());
        colour_bridge::publish_high(cpu, parts);
    }
};

// orig: L1 0x00391080
inline void crate_update(rc::Ctx& cpu) {
    static const LocalCrate behaviour;
    Game::Calls calls(cpu);
    Game::Calls::Frame frame(calls, 0x90, 0x50, 5);
    const auto saved = cpu.fpr[20];
    ee_write(calls.sp + 0x80, saved);
    behaviour.update(Box(cpu.r32(4)), calls);
    cpu.fpr[20] = saved;
}
inline void install() {
    register_update_copies([](const ImageTable& row) -> uint32_t { return row.image[0] == 'l' ? sites(row).update : 0; },
                           crate_update, "crate_update");
}

} // namespace rac2::game::crate
