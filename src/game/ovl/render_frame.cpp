// The frame's drawing (rac1-native's render_frame 0x1f85b8, its src/game/ovl/overlay_entry.cpp): every image's copy
// (front, level00 .. level26) replaced by one port that reads the image's globals and callees from the images' table
// (image_table.h). docs/port-render-inventory.md maps it; docs/image-table.md says how it was proved.
//
// RC2's differences from rac1's: no render-enables table (only the flags and the lists' counts), no profiler marks, no
// PAL tie branch, no baked shadows block; a fifth draw list (callbacks), the mode-2 moby path (game mode 2), the HUD's
// callbacks before the HUD, the bars gated by flags 0x180 and a state test, a debug print of two positions.
//
// It keeps the original's stack frame and the values it leaves in the saved registers and in $ra for its callees (their
// own frames save them), so that EE memory is the generated function's byte for byte. RAC2_GENERATED=render_frame keeps
// the generated copies instead (for comparison).
#include "game/fpu.h"
#include "game/image_table.h"
#include "game/ovl/moby_draw.h"
#include "game/ovl/sun_look.h"
#include "game/ports.h"
#include "native/world_adapter.h"
#include "native/world_cast.h"

#include <runtime/mrp/fx_native.h>
#include <runtime/gs/gs_emu.h>
#include <runtime/mrp/sky_native.h>
#include <runtime/mrp/sun_look.h>
#include <runtime/mrp/world_chain.h>
#include <runtime/recomp/rc_kernel.h>
#include <runtime/recomp/rc_ops.h>
#include <runtime/recomp/rc_oracle.h>
#include <runtime/recomp/rc_stop.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace rac2::game {

namespace {



using rc::rd;
using rc::wr;
using rc::I_MUL_S;
using fpu::lwc1;
using fpu::swc1;

// orig: L1:0x002e3cf8 (mat4_rotate_xyz: rows Rz, then times Ry, then times Rx -- an angle whose bits are 0 skipped; the sine its
// own polynomial, here the library's)
void rotate_xyz(const float ang[3], float m[4][4]) {
    std::memset(m, 0, 16 * sizeof(float));
    m[0][0] = m[1][1] = m[2][2] = m[3][3] = 1.0f;
    auto times = [&](const float r[3][3]) {
        for (int i = 0; i < 3; ++i) {
            const float a = m[i][0], b = m[i][1], c = m[i][2];
            for (int j = 0; j < 3; ++j) m[i][j] = a * r[0][j] + b * r[1][j] + c * r[2][j];
        }
    };
    if (ang[2] != 0.0f || std::signbit(ang[2])) {
        const float c = static_cast<float>(std::cos(static_cast<double>(ang[2]))), s = static_cast<float>(std::sin(static_cast<double>(ang[2])));
        const float r[3][3] = {{c, s, 0}, {-s, c, 0}, {0, 0, 1}};
        times(r);
    }
    if (ang[1] != 0.0f || std::signbit(ang[1])) {
        const float c = static_cast<float>(std::cos(static_cast<double>(ang[1]))), s = static_cast<float>(std::sin(static_cast<double>(ang[1])));
        const float r[3][3] = {{c, 0, -s}, {0, 1, 0}, {s, 0, c}};
        times(r);
    }
    if (ang[0] != 0.0f || std::signbit(ang[0])) {
        const float c = static_cast<float>(std::cos(static_cast<double>(ang[0]))), s = static_cast<float>(std::sin(static_cast<double>(ang[0])));
        const float r[3][3] = {{1, 0, 0}, {0, c, s}, {0, -s, c}};
        times(r);
    }
}

// (the MRP's sky, runtime/mrp/sky_native.h) after sky_render: the frame's record -- each shell's matrix as the pass used it (its
// rotation from the angles sky_shell_rotate left, the first 10 shells; the others none), then the sky's projection (camera +0x100,
// the widened view's while the frame is drawn), the screen's scale and offset (projection +0x190 x 0.25, +0x1a0) -- noted with the
// chain the pass wrote into [first, end). Nothing of the game's is written.
void sky_record(const ImageTable& t, uint32_t first, uint32_t end) {
    if (!mrp::sky_native_on() || t.g.sky_angles == 0) return;
    const uint32_t sky = rd<uint32_t>(t.g.level);
    const char* ov = rc::overlay_name();
    if (sky == 0 || ov == nullptr || std::strncmp(ov, "level", 5) != 0) return;
    mrp::SkyFrame f;
    float a[4][4];
    for (uint32_t k = 0; k < 4; ++k)
        for (uint32_t j = 0; j < 4; ++j) a[k][j] = lwc1(t.g.camera + 0x100 + 16 * k + 4 * j);
    f.sx = lwc1(t.g.projection + 0x190) * 0.25f;
    f.sy = lwc1(t.g.projection + 0x194) * 0.25f;
    f.ox = lwc1(t.g.projection + 0x1a0);
    f.oy = lwc1(t.g.projection + 0x1a4);
    const int16_t n = rd<int16_t>(sky + 6);
    float last[4][4] = {};
    for (int16_t s = 0; s < n && s < 64; ++s) {
        float r[4][4];
        if (s < 10) {
            const uint32_t at = t.g.sky_angles + 12u * static_cast<uint32_t>(s);
            const float ang[3] = {lwc1(at), lwc1(at + 4), lwc1(at + 8)};
            rotate_xyz(ang, r);
        } else {
            std::memset(r, 0, sizeof r);
            r[0][0] = r[1][1] = r[2][2] = r[3][3] = 1.0f;
        }
        std::memcpy(last, r, sizeof r);
        mrp::SkyFrame::Shell sh;
        sh.index = static_cast<uint32_t>(s);
        sh.textured = rd<uint32_t>(rd<uint32_t>(sky + 0x20 + 4u * static_cast<uint32_t>(s)) + 4) == 0;  // (sky_shell_draw's test)
        // (the clip vector, as the cluster's projection (L1:0x353a5c) makes it: row i of the shell's times the projection's rows)
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 4; ++j) sh.m[i][j] = r[i][0] * a[0][j] + r[i][1] * a[1][j] + r[i][2] * a[2][j] + r[i][3] * a[3][j];
        f.shells.push_back(sh);
    }
    // (each sky texture's TEX0 this frame: the first doubleword of its entry, which sky_render's start clears and the pass sets when it
    // uploads the texture)
    const int16_t ntex = rd<int16_t>(sky + 0xc);
    const uint32_t defs = rd<uint32_t>(sky + 0x10);
    for (int16_t k = 0; k < ntex && k < 64 && defs != 0; ++k) f.tex0.push_back(rd<uint64_t>(defs + 16u * static_cast<uint32_t>(k)));
    // (the check: the last shell's rotation against the one the pass left; said once a level)
    static uint32_t said = 0;
    if (n > 0 && said != sky) {
        said = sky;
        float worst = 0;
        for (uint32_t i = 0; i < 4; ++i)
            for (uint32_t j = 0; j < 4; ++j) worst = std::max(worst, std::fabs(last[i][j] - lwc1(t.g.sky_matrix + 16 * i + 4 * j)));
        std::fprintf(stderr, "[mrp-sky] %s: %d shells; the last shell's rotation against the pass's: %g at most\n", ov, n, static_cast<double>(worst));
    }
    mrp::sky_note(first, end, std::move(f), std::atoi(ov + 5), sky);
}

// A call at level01's offset `ret` (the call's return address from render_frame's start: the copies' code has the same
// layout, image_table.py checks it).
struct Frame {
    Ctx& c;
    const ImageTable& t;
    void call(uint32_t ret, uint32_t fn) const {
        c.set32(31, static_cast<int32_t>(t.render_frame + ret));
        rc::call(c, fn);
    }
    void call(uint32_t ret, uint32_t fn, int32_t a0) const {
        c.set32(4, a0);
        call(ret, fn);
    }
    uint32_t flags() const { return rd<uint32_t>(t.g.flags); }
};

// The black / white fade: `fade` (0..1) clamped to 1, then a full-screen tint of alpha fade * 128.
void fade(const Frame& fr, uint32_t at, uint32_t ret_int, uint32_t ret_tint, int32_t rgb) {
    Ctx& c = fr.c;
    const float one = 1.0f;
    if (one < lwc1(at)) swc1(at, one);
    c.fpr[0] = lwc1(at);
    c.fpr[12] = 128.0f;
    I_MUL_S(c, 12, 0, 12);
    fr.call(ret_int, fr.t.f.float_to_int);
    c.gpr[7].lo = c.gpr[2].lo;
    c.set32(4, rgb);
    c.set32(5, rgb);
    c.set32(6, rgb);
    fr.call(ret_tint, fr.t.f.tint_draw);
}

// The debug print of a position (x, y, z at base + off): printed by the format at `fmt` into the stack, drawn at the
// line `line` above the screen's bottom. s0 / s1 / s2 / s3 as the original leaves them.
void debug_position(const Frame& fr, uint32_t base, uint32_t off, uint32_t fmt, uint32_t ret, int32_t line) {
    Ctx& c = fr.c;
    const uint32_t pos = base + off;
    c.set32(16, static_cast<int32_t>(base));
    c.set32(17, static_cast<int32_t>(fmt));
    c.fpr[12] = lwc1(pos);
    fr.call(ret, fr.t.f.float_to_double);
    c.gpr[19].lo = c.gpr[2].lo;
    c.fpr[12] = lwc1(pos + 4);
    fr.call(ret + 0xc, fr.t.f.float_to_double);
    c.gpr[18].lo = c.gpr[2].lo;
    c.fpr[12] = lwc1(pos + 8);
    fr.call(ret + 0x18, fr.t.f.float_to_double);
    c.gpr[8].lo = c.gpr[2].lo;
    c.gpr[4].lo = c.gpr[29].lo;
    c.gpr[5].lo = c.gpr[17].lo;
    c.gpr[6].lo = c.gpr[19].lo;
    c.gpr[7].lo = c.gpr[18].lo;
    fr.call(ret + 0x30, fr.t.f.sprintf);
    c.set32(4, 0x18);
    c.set32(5, rd<int32_t>(fr.t.g.screen_h) + line);
    c.set64(6, 0x80f0f0f0u);
    c.gpr[7].lo = c.gpr[29].lo;
    c.set32(8, -1);
    fr.call(ret + 0x58, fr.t.f.text_draw);
}

void gs_write(const Frame& fr, uint32_t ret, int32_t reg, uint64_t v) {
    fr.c.set32(4, reg);
    fr.c.set64(5, v);
    fr.call(ret, fr.t.f.gs_write);
}

// a draw list in its texture block (the lists after the ties and after the shrubs)
void draw_list_block(const Frame& fr, uint32_t ret, uint32_t list) {
    fr.call(ret, fr.t.f.packet_ref_1c24f0);
    fr.call(ret + 0x8, fr.t.f.texture_block_begin, 1);
    fr.call(ret + 0x10, list);
    fr.call(ret + 0x18, fr.t.f.texture_block_end);
    fr.call(ret + 0x20, fr.t.f.packet_ref_1c24c0);
}

}  // namespace

// orig: L1:0x002db388 (L22 0x2ebe10, front 0x27bd70: every image's copy, image_table.h)
void render_frame(Ctx& c) {
    const ImageTable* tp = image_table();
    if (tp == nullptr) {
        rc::stop("[port] render_frame: no images' table row for the overlay %s", rc::overlay_name() ? rc::overlay_name() : "-");
    }
    const ImageTable& t = *tp;
    static const ImageTable* said = nullptr;
    if (tp != said) {
        said = tp;
        std::fprintf(stderr, "[port] render_frame: %s's (0x%08x), vsync %llu\n", t.image, t.render_frame,
                     static_cast<unsigned long long>(rc::kernel_vsyncs()));
    }
    const ImageTable::Globals& g = t.g;
    const ImageTable::Functions& f = t.f;
    const Frame fr{c, t};
    rc::view_window_open(c);  // (fixes.py _render_window: the widened projection while the frame is drawn)
    const uint32_t sp = c.r32(29) - 0x70u;
    c.set32(29, static_cast<int32_t>(sp));
    for (int r = 16; r <= 19; ++r) wr<uint64_t>(sp + 0x40u + 8u * static_cast<uint32_t>(r - 16), c.gpr[r].lo);
    wr<uint64_t>(sp + 0x60u, c.gpr[31].lo);
    const uint64_t s_saved[4] = {c.gpr[16].lo, c.gpr[17].lo, c.gpr[18].lo, c.gpr[19].lo};
    const uint64_t ra = c.gpr[31].lo;

    const uint32_t lv = rd<uint32_t>(g.level);
    if (lv == 0 || rd<int16_t>(lv + 4) != 0 || (fr.flags() & 1) == 0) fr.call(0x48, f.dma_tag_0, 0);
    fr.call(0x50, f.render_view_setup);
    fr.call(0x58, f.moby_anim_lerp_slots);
    fr.call(0x60, f.zones_update);
    fr.call(0x68, f.render_static_packets);
    wr<uint32_t>(g.vu1_program, 0xffffffffu);
    // (the MRP's native world: where the world passes write their chain, runtime/mrp/world_chain.h; RAC2_MRP_WORLD_SKY=1, testing:
    // the sky's too, as rac1-native's world walk takes it)
    mrp::world_chain_frame();
    static const bool sky_world = std::getenv("RAC2_MRP_WORLD_SKY") != nullptr;
    if (rd<uint32_t>(g.level) != 0 && (fr.flags() & 1) != 0) {
        const uint32_t first = rd<uint32_t>(g.packet_cursor);
        fr.call(0x98, f.sky_render);
        if (sky_world) mrp::world_chain_note(first, rd<uint32_t>(g.packet_cursor));
        sky_record(t, first, rd<uint32_t>(g.packet_cursor));
    }
    auto world_pass = [&](uint32_t ret, uint32_t fn) {
        const uint32_t first = rd<uint32_t>(g.packet_cursor);
        fr.call(ret, fn);
        mrp::world_chain_note(first, rd<uint32_t>(g.packet_cursor));
    };
    native::world_begin(t, ((fr.flags() & 2) != 0 ? native::kGround : 0u) | ((fr.flags() & 4) != 0 ? native::kTies : 0u) |
                               ((fr.flags() & 8) != 0 ? native::kShrubs : 0u));  // (host: RAC2_NATIVE_WORLD=draw)
    if ((fr.flags() & 2) != 0) world_pass(0xb4, f.world_tfrag_pass);
    fr.call(0xbc, f.packet_mark, 0x02010000);
    if ((fr.flags() & 4) != 0) world_pass(0xd8, f.world_tie_pass);
    fr.call(0xe0, f.packet_mark, 0x02020000);
    // (host: with the sun's shadows on and the level's own geometry casting, what the game drew of it need not: docs/mrp-sun.md. A list after
    // the ties keeps its shadows, and the shrubs after it cast twice)
    const bool sun = mrp::sun_look_on() && rd<uint32_t>(g.level) != 0 && (fr.flags() & 1) != 0;
    const bool shines = sun && game::sun_look_step(t);
    const bool casts = sun && (fr.flags() & 0xe) == 0xe && native::world_cast_begin(t, shines), list = rd<uint32_t>(g.list_dc80_n) != 0;
    if (casts && list) gs_write(fr, 0xe0, gs::kSceneMarkerReg, mrp::kForgetWorld);
    if (rd<uint32_t>(g.list_dc80_n) != 0) draw_list_block(fr, 0xf8, f.draw_list_dc80);
    if ((fr.flags() & 8) != 0) world_pass(0x134, f.world_shrub_pass);
    fr.call(0x13c, f.packet_mark, 0x02040000);
    if (casts && !list) gs_write(fr, 0x13c, gs::kSceneMarkerReg, mrp::kForgetWorld);
    if (rd<uint32_t>(g.screen_effects) != 0) fr.call(0x154, f.screen_effects_list, static_cast<int32_t>(g.screen_effects));
    if (rd<uint32_t>(g.list_de80_n) != 0) draw_list_block(fr, 0x16c, f.draw_list_de80);
    if ((fr.flags() & 0x10) != 0) {
        g_moby_no_shadows = mrp::g_own_shadows.hidden() && shines;  // (host: the sun's are in their place)
        if (rd<int32_t>(g.game_mode) == 2) fr.call(0x1b4, f.moby_pass_mode2);
        else fr.call(0x1c4, f.moby_pass);
        g_moby_no_shadows = false;
    }
    fr.call(0x1cc, f.packet_mark, 0x02080000);
    // (host: the solid 3D is all drawn, the sun's shadows and rays go here -- only with one of them on: docs/mrp-sun.md)
    if (sun) gs_write(fr, 0x1cc, gs::kSceneMarkerReg, sun_look_frame(t));

    // the effects and the 2D (rac1's render_frame_overlay); each effect producer's chain noted (runtime/mrp/fx_native.h)
    mrp::fx_frame();
    auto fx = [&](uint8_t kind, uint32_t ret, uint32_t fn) {
        const uint32_t first = rd<uint32_t>(g.packet_cursor);
        fr.call(ret, fn);
        mrp::fx_note(kind, first, rd<uint32_t>(g.packet_cursor));
    };
    fr.call(0x1d4, f.texture_block_begin, 0);
    if ((fr.flags() & 0x20) != 0) {
        c.set32(16, 6);
        if (rd<int32_t>(g.vu1_program) != 6) {  // the moby VU1 programs again (another program was loaded)
            c.set32(4, static_cast<int32_t>(g.moby_vu1));
            c.set32(5, rd<uint16_t>(g.moby_vu1_size));
            fr.call(0x204, f.packet_ref);
            wr<uint32_t>(g.vu1_program, 6);
        }
        if ((fr.flags() & 0x20) != 0) {
            fr.call(0x228, f.packet_ref_1c24f0);
            if (rd<uint32_t>(g.list_d880_n) != 0) fx(mrp::kFxListD880, 0x240, f.draw_list_d880);
            gs_write(fr, 0x254, 0x42, 0x8000000048ull);
            fx(mrp::kFxLensFlare, 0x25c, f.lens_flare_draw);
            fr.call(0x264, f.packet_ref_1c24f0);
            fx(mrp::kFxDecals, 0x26c, f.decals_draw);
            gs_write(fr, 0x278, 8, 5);
            fr.call(0x280, f.packet_ref_1c24f0);
            fr.call(0x288, f.flush_cache, 0);
            fx(mrp::kFxParticles, 0x290, f.particles_draw);
            wr<uint32_t>(g.vu1_program, 9);
            if (rd<uint32_t>(g.list_da80_n) != 0) {
                fr.call(0x2ac, f.packet_ref_1c24f0);
                fx(mrp::kFxListDa80, 0x2b4, f.draw_list_da80);
            }
            fx(mrp::kFxSparkles, 0x2bc, f.sparkles_draw);
            if (rd<uint32_t>(g.callbacks_n) != 0) {  // RC2's fifth list
                fr.call(0x2d4, f.packet_ref_1c24f0);
                fx(mrp::kFxCallbacks, 0x2dc, f.callbacks_draw);
            }
            gs_write(fr, 0x2f0, 0x42, 0x8000000044ull);
            fx(mrp::kFxScreen, 0x2f8, f.screen_effects_draw);
        }
    }
    fr.call(0x300, f.packet_ref_151900);
    fr.call(0x308, f.packet_ref_1c24f0);
    if ((fr.flags() & 0x180) != 0) {
        fr.call(0x324, f.state_test, 3);
        if (c.gpr[2].lo == 0) {
            gs_write(fr, 0x33c, 0x47, 0x33001);
            fr.call(0x344, f.screen_bars);
            if ((fr.flags() & 0x80) != 0) {
                fr.call(0x360, f.hud_callbacks);
                fr.call(0x368, f.hud_draw);
                fr.call(0x370, f.help_draw);
            }
        }
    }
    if (rd<int32_t>(g.game_mode) == 2) fr.call(0x38c, f.cutscene_subtitle_draw);
    if (rd<uint32_t>(g.debug) != 0 && (rd<uint64_t>(g.pad) & 5) == 5) {
        debug_position(fr, g.debug_pos, 0x80, g.debug_fmt1, 0x3c4, -0x36);
        debug_position(fr, g.camera, 0x140, g.debug_fmt2, 0x434, -0x28);
    }
    fr.call(0x494, f.texture_block_end);

    // the tints: the colour, the black and white fades, the flash
    if ((fr.flags() & 0x40) != 0) {
        gs_write(fr, 0x4bc, 0x42, 0x8000000044ull);
        if (rd<uint32_t>(g.tint_on) != 0) {
            c.set32(4, rd<uint8_t>(g.tint_r));
            c.set32(5, rd<uint8_t>(g.tint_g));
            c.set32(6, rd<uint8_t>(g.tint_b));
            c.set32(7, rd<uint8_t>(g.tint_a));
            fr.call(0x4e4, f.tint_draw);
        }
        if (0.0f < lwc1(g.fade_black)) fade(fr, g.fade_black, 0x538, 0x54c, 0);
        if (0.0f < lwc1(g.fade_white)) fade(fr, g.fade_white, 0x5a0, 0x5b4, 0xff);
        if (rd<uint32_t>(g.flash_on) != 0 && rd<uint32_t>(g.flash_arg) != 0) fr.call(0x5d0, f.screen_flash);
    }
    fr.call(0x5dc, f.vif0_send, static_cast<int32_t>(g.vif0_chain));  // the VU0 micro programs
    fr.call(0x5e4, f.flush_cache, 0);
    // the frame's time: TIMER1's count over its rate (NTSC / PAL)
    c.set32(4, rd<int32_t>(g.timer1));
    fr.call(0x5f8, f.int_to_float);
    c.fpr[1] = c.fpr[0];
    const uint32_t rate = rd<uint32_t>(g.pal) == 0 ? 0x38da740eu : 0x38b60b61u;
    std::memcpy(&c.fpr[0], &rate, 4);
    I_MUL_S(c, 0, 1, 0);
    swc1(g.frame_time, c.fpr[0]);

    fr.call(0x63c, f.dma_wait, 2);
    if ((fr.flags() & 2) != 0) {
        fr.call(0x658, f.world_tfrag_lighting, static_cast<int32_t>(g.tfrag_lights));
        fr.call(0x660, f.world_tfrag_end);
    }
    fr.call(0x668, f.dma_wait, 4);
    if ((fr.flags() & 4) != 0) {
        fr.call(0x684, f.world_tie_lighting);
        fr.call(0x68c, f.world_tie_end);
    }
    fr.call(0x694, f.dma_wait, 8);
    if ((fr.flags() & 8) != 0) {
        fr.call(0x6b0, f.world_shrub_lighting, static_cast<int32_t>(g.shrub_lights));
        fr.call(0x6b8, f.world_shrub_end);
    }
    fr.call(0x6c0, f.dma_wait, 0x10);
    if ((fr.flags() & 0x10) != 0 && !g_moby_skip.slots) fr.call(0x6dc, f.moby_texture_slots);  // (host: RAC2_MOBY_SKIP, moby_draw.h)
    fr.call(0x6e4, f.fog_setup);
    packet_tail_check(g);  // (host)

    for (int r = 16; r <= 19; ++r) c.gpr[r].lo = s_saved[r - 16];
    c.gpr[31].lo = ra;
    wr<uint32_t>(g.frame_end, 0);
    rc::view_window_close(c);
    c.set32(29, static_cast<int32_t>(sp + 0x70u));
}

void render_frame_register() { register_copies([](const ImageTable& t) { return t.render_frame; }, render_frame, "render_frame"); }

}  // namespace rac2::game
