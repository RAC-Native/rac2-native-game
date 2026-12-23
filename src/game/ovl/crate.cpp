#include "game/ovl/update.h"
#include <rac/logic/crate_fields.h>

namespace rac2::game {
namespace {
// Extra targets of the level's crate update and settle. The nine columns move
// independently between images. The other targets are in the main image table.
struct Sites {
    uint32_t update, random, first, floor, hit, damage, platform, reset, companion;
};
constexpr Sites levels[] = {{0x39b440, 0x31a728, 0x31b760, 0x31bba8, 0x31ca70, 0x31cc80, 0x320db0, 0x3294a0, 0x39eb20},
                            {0x391080, 0x3104e8, 0x311658, 0x311a00, 0x312b68, 0x312d78, 0x316d00, 0x31f058, 0x394e90},
                            {0x3a52b8, 0x31e770, 0x31f8e0, 0x31fd28, 0x320d48, 0x320f58, 0x325128, 0x32f098, 0x3a86e8},
                            {0x3a1288, 0x31b9f0, 0x31ca68, 0x31ceb0, 0x31dd78, 0x31df88, 0x322158, 0x32aaa0, 0x3a4988},
                            {0x3c0bb8, 0x33ba80, 0x33d260, 0x33d678, 0x33e6b0, 0x33e8c0, 0x342d90, 0x34c458, 0x3c5110},
                            {0x3b1288, 0x332ab8, 0x333a68, 0x333eb0, 0x334cb8, 0x334d20, 0x3387a8, 0x33dfb8, 0x3b4250},
                            {0x3de070, 0x35a620, 0x35b878, 0x35bcc0, 0x35cba0, 0x35cdb0, 0x361cc8, 0x36a228, 0x3e1df0},
                            {0x391a68, 0x310a98, 0x311c08, 0x311fb0, 0x312fa8, 0x3131b8, 0x316fd8, 0x31fa60, 0x395068},
                            {0x3ab1e8, 0x327858, 0x328c40, 0x328fe8, 0x32a170, 0x32a380, 0x32fb80, 0x338040, 0x3ae7e8},
                            {0x398d00, 0x316a28, 0x317c00, 0x317fa8, 0x318fb8, 0x3191c8, 0x31d2f8, 0x325df8, 0x39cba0},
                            {0x3b39a8, 0x3351c0, 0x336170, 0x3365b8, 0x337518, 0x337580, 0x33b008, 0x33fd18, 0x3b6970},
                            {0x3b0598, 0x32cab0, 0x32dbb0, 0x32dfc8, 0x32f000, 0x32f210, 0x333578, 0x33c290, 0x3b3c98},
                            {0x3a1268, 0x31e2a0, 0x31f370, 0x31f718, 0x3205f8, 0x320808, 0x324938, 0x32d918, 0x3a4598},
                            {0x3a5050, 0x3249b0, 0x325960, 0x325da8, 0x326c70, 0x326e80, 0x32aca0, 0x332438, 0x3a8d80},
                            {0x3a73d0, 0x322028, 0x323060, 0x3234a8, 0x324388, 0x324598, 0x328768, 0x3322a0, 0x3aa700},
                            {0x3b7428, 0x3332e0, 0x334290, 0x3346d8, 0x3355a0, 0x3357b0, 0x3395d0, 0x341558, 0x3ba3f0},
                            {0x396558, 0x313ea0, 0x314e50, 0x315298, 0x3162b8, 0x3164c8, 0x31a3b8, 0x321930, 0x399b58},
                            {0x39e788, 0x31b160, 0x31c910, 0x31cd58, 0x31dc38, 0x31de48, 0x322d30, 0x32c418, 0x3a2788},
                            {0x3b8e70, 0x335738, 0x336758, 0x336ba0, 0x337bb0, 0x337dc0, 0x33bc38, 0x3445a0, 0x3bcba0},
                            {0x398b28, 0x318340, 0x319510, 0x3198b8, 0x31a8c8, 0x31aad8, 0x31ea08, 0x326800, 0x39d4e0},
                            {0x3b8638, 0x32f680, 0x330728, 0x330c60, 0x331bb8, 0x331dc8, 0x336008, 0x33e788, 0x3bc468},
                            {0x39bd88, 0x3210d0, 0x322080, 0x3224c8, 0x3232d0, 0x323338, 0x327038, 0x32c070, 0x39f020},
                            {0x3a6c20, 0x31fc88, 0x320c38, 0x321080, 0x321f48, 0x322158, 0x325f78, 0x32dd18, 0x3a9c50},
                            {0x3ab218, 0x3243a0, 0x325350, 0x325798, 0x326660, 0x326870, 0x32a690, 0x332430, 0x3ae248},
                            {0x390dc0, 0x3189a8, 0x319958, 0x319da0, 0x31aba8, 0x31ac10, 0x31e698, 0x323230, 0x393d88},
                            {0x3a9f28, 0x32cdd8, 0x32dd88, 0x32e1d0, 0x32efd8, 0x32f040, 0x332ac8, 0x338160, 0x3acef0},
                            {0x39a010, 0x31a860, 0x31b898, 0x31bce0, 0x31cba8, 0x31cdb8, 0x320ee8, 0x328a00, 0x39d340}};
const Sites& sites(const ImageTable& t) { return levels[10 * (t.image[5] - '0') + t.image[6] - '0']; }

// L1 391080, 3918d0. The path table and slot words have fixed deltas
// from these globals over all 27 images.
struct Game : logic::CrateFields {
    static constexpr moby::Field<uint16_t> top_flags{0x3e};
    static constexpr uint32_t kLinks = 0xa0, kSlots = 0x1a73e0, kPaths = 0x1fe180;
    static constexpr uint32_t kQuarterTurn = 0x3fc90fdc, kKill = 0x01000000;
    static uint32_t at(uint32_t ref) {
        const auto& g = image_table()->g;
        return ref == kSlots ? g.screen_h + 0x9c : g.debug - 0x12e4;
    }
    static uint32_t frame() { return ee_read<uint32_t>(image_table()->g.anim_sound_frame); }
    static Path path(int i) { return {ee_read<uint32_t>(at(kPaths) + 4 * i)}; }
    struct Calls;
};
using Box = moby::Moby<Game>;
using Vars = logic::Crate<Game>::Vars;
struct LocalCrate final : logic::CrateBehaviour<Game> {
    using logic::CrateBehaviour<Game>::Hit;
    void update(Object m, Calls& calls) const override { active(m, calls); }
    static void start(Object m, Calls& calls) { initialize(m, calls); }
};

// Keep stack arguments in EE memory. Helpers can pass these pointers on to
// collision code. Return addresses below are relative to the update entry.
struct Game::Calls : logic::CrateStack<Game> {
    rc::Ctx& cpu;
    const ImageTable& t;
    const Sites& s;
    uint32_t sp;
    explicit Calls(rc::Ctx& c) : cpu(c), t(image_row("crate_update")), s(sites(t)), sp(c.r32(29)) {}

    struct Frame {
        Calls& calls;
        uint64_t ra;
        Frame(Calls& c, int size, int saved) : calls(c), ra(c.cpu.gpr[31].lo), size_(size) {
            c.sp -= size;
            c.cpu.set32(29, c.sp);
            for (int i = 0; i < saved; ++i)
                ee_write(c.sp + 0x50 + 8 * i, c.cpu.gpr[16 + i].lo);
            ee_write(c.sp + 0x50 + 8 * saved, ra);
        }
        ~Frame() {
            calls.sp += size_;
            calls.cpu.set32(29, calls.sp);
            calls.cpu.gpr[31].lo = ra;
        }
        int size_;
    };
    uint32_t call(uint32_t target, uint32_t next, std::initializer_list<uint32_t> args = {}) {
        int i = 4;
        for (auto arg : args)
            cpu.set32(i++, arg);
        cpu.set32(31, s.update + next - 0x1080);
        rc::call(cpu, target);
        return cpu.r32(2);
    }
    void settle(Box m) {
        group_pass = true;
        alone = m.group() == 0xff;
        cpu.set32(31, s.update + 0x11dc - 0x1080);
        Frame frame(*this, 0xa0, 8);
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
    void initial_state(Box m) { LocalCrate::start(m, *this); }
    void clear_motion(uint32_t v) { call(t.f.vec_clear, 0x1188, {v}); }
    void place(Box, Vars) {}
    uint32_t companion(Box m, bool alt) { return call(s.companion, 0x1228, {m.address(), alt}); }
    void special_companion(Box, Vars) {}
    bool moving(uint32_t) { return false; }
    void stack(Box m) { call(s.update + 0x1768, 0x10d4, {m.address()}); }
    uint32_t take_hit(Box m) { return call(s.hit, 0x10fc, {m.address(), 0x05830001, 0}); }
    int state = 0;
    void enter_state(Box m, uint32_t, bool) { state = m.state(); }
    bool reset_age(Box m) { return call(s.reset, 0x1238, {m.address()}); }
    uint32_t hero(uint32_t off) { return ee_read<uint32_t>(t.g.debug_pos + off); }
    bool hero_touches(Box m) { return touches(m, t.g.debug_pos, 0x270, 0x588); }
    uint32_t hero_substate() { return hero(0x229c); }
    bool breaks(Box m, LocalCrate::Hit h) { return m.kind() != 502 || (h.kind() & 0x20000); }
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
    void hide(Box) {}
    uint8_t respawn_time() { return call(s.random + 0x40, 0x153c, {30, 60}); }
    bool off_screen(Box m) {
        top(m, sp);
        cpu.fpr[12] = m.radius();
        return call(t.f.float_to_int + 0xc8, 0x15b4, {sp}) == 0xffffffffu;
    }
    void prepare_respawn(Box) {}
    void show(Box m) { call(t.f.fog_region_at + 0x1110, 0x15ec, {m.address(), 1, 0xffffffffu}); }
    uint16_t visible_flags(Box) { return 0x1000; }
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
    void flash(Box m) { call(t.f.mode2_307ea8 + 0x20, 0x181c, {m.address(), 200, 64, 64}); }
};

// orig: L1 0x00391080
void crate_update(rc::Ctx& cpu) {
    static const LocalCrate behaviour;
    Game::Calls calls(cpu);
    Game::Calls::Frame frame(calls, 0x90, 5);
    const auto saved = cpu.fpr[20];
    ee_write(calls.sp + 0x80, saved);
    behaviour.update(Box(cpu.r32(4)), calls);
    cpu.fpr[20] = saved;
}
} // namespace

void crate_register() {
    register_update_copies([](const ImageTable& row) -> uint32_t { return row.image[0] == 'l' ? sites(row).update : 0; },
                           crate_update, "crate_update");
}
} // namespace rac2::game
