// The tie pass (render_frame's flag 4; rac1-native's world_tie_pass 0x295c80, ovl/world_cull.cpp and its generated
// world_cull.cpp): every image's copy replaced by one port through the images' table (image_table.h).
// docs/port-render-inventory.md, "The world passes" and "The tie pass's stages"; docs/image-table.md, "The world passes".
//
// RC2's tie pass is not rac1's. rac1's cull (0x295fa0) culls the instances and writes the VU1 chain in one go; RC2's cull
// only decides, and writes five lists out of the scratchpad (fromSPR): tie_list_a (the instances drawn), tie_class_marks
// (0x800 bytes, a mark per class), tie_list_b (the instances drawn through the second VU1 chain), tie_list_c and
// tie_list_light (the lighting's), their sizes in tie_list_*_n. Then, after the packet part (the textures' uploads: rac1's
// order is the other way round, and RC2's pass reserves no tag of its own), three stages read the lists back:
//   - world_tie_stage_spr (L1 0x363798): the instances of lists a and c marked on the scratchpad, then a tree over the
//     instances (tie_tree, to the scratchpad's 0x2000) walked to keep each instance's state (its +0x14 halfword and +0x1f
//     byte, the instances' 0x20-byte records): no chain, scratchpad DMA only;
//   - world_tie_chain_a (L1 0x362070): the VU1 chain of list a, per class (tie_class_marks), MSCAL 6 / 8;
//   - world_tie_chain_b (L1 0x362c20): the chain of list b, after the second VU1 program's upload (tie_vu1b), with the
//     same templates (tie_tmpl) and chain_a's subroutines (tie_chain_sub1, tie_chain_sub2, tie_wait_from_spr).
// Then a fixed 0x20-byte tail (tie_tail) at the packet cursor.
//
// The pass and its packet part are compiled C, ported by hand; the cull, the textures' packets, the three stages, the
// lighting and the end routine are hand-written assembly, kept instruction for instruction from RC2's generated code
// (tools/recomp/port_body.py), their own subroutines (DMA waits; chain_a's vertex and matrix helpers) reached by a
// `jal` inside the function and a switch on the return address at its `jr ra`.
#include "game/image_table.h"
#include "game/ovl/moby_draw.h"
#include "game/ports.h"
#include "game/vu_promote.h"
#include "game/ovl/world_pass.h"
#include "native/world_adapter.h"
#include "native/world_draw.h"
#include <runtime/gs/gs_emu.h>

#include <runtime/mrp/world_chain.h>
#include <runtime/mrp/world_direct.h>

#include <runtime/recomp/rc_kernel.h>
#include <runtime/recomp/rc_ops.h>
#include <runtime/vu/vu_native.h>
#include <runtime/vu/vu_native_fast.h>

#include <cstdint>
#include <cstdio>

namespace rac2::game {

using namespace rac2::rc;
using world::Fn;
using world::hi;
using world::lo;

namespace {
// (host) The cull's lists in the scratchpad: 256 instances a class, 1,023 a frame, 64 across the view's edge. The instances a full
// one turned away (the first two counted before the view's test: a class's later instances, seen or not), and a line on stderr,
// at most one every 10 s, when the count grew.
uint64_t g_tie_dropped[3] = {};
void tie_list_check() {
    static uint64_t next = 0, last = 0;
    const uint64_t* d = g_tie_dropped;
    if (d[0] + d[1] + d[2] == last) return;
    const uint64_t v = rc::kernel_vsyncs();
    if (v < next) return;
    next = v + 600, last = d[0] + d[1] + d[2];
    std::fprintf(stderr, "[tie-pass] vsync %llu: instances past a full list so far: the class's %llu, the frame's %llu, at the edge %llu\n",
                 static_cast<unsigned long long>(v), static_cast<unsigned long long>(d[0]), static_cast<unsigned long long>(d[1]),
                 static_cast<unsigned long long>(d[2]));
}
}  // namespace

// The pass: the GS's TEST_1 (register 0x47: the alpha test, >= 0x80, and the depth test), the textures' first free GS word
// reset, the cull, the packet part, then the three stages and the tail.
// orig: L1:0x00361098 (L22 0x36e590, front 0x2f0ef8: every image's copy, image_table.h)
void world_tie_pass(Ctx& c) {
    const ImageTable& t = image_row("world_tie_pass");
    const ImageTable::Globals& G = t.g;
    const Fn f{c, t.f.world_tie_pass};
    const uint64_t ra = c.gpr[31].lo;
    const uint32_t sp = c.r32(29) - 0x10;
    c.set32(29, static_cast<int32_t>(sp));
    wr<uint64_t>(sp, ra);
    f.set(5, 0x5180b), f.set(4, 0x47);
    f.call(0x18, t.f.gs_write);
    const uint32_t base = rd<uint32_t>(G.tex_base_start);
    wr<uint32_t>(G.tex_base, base);
    f.set(2, base), f.set(4, 0);
    f.call(0x2c, t.f.flush_cache);
    native::tie_cull_begin();  // (host: RAC2_NATIVE_WORLD=check, src/native/world_adapter.h)
    f.call(0x34, t.f.world_tie_cull);
    native::tie_cull_end(t);
    const uint32_t scene = native::tie_draw(t);  // (host: RAC2_NATIVE_WORLD=draw, the engine draws the world here: its number; 0, the game does)
    tie_list_check();  // (host)
    f.call(0x3c, t.f.world_tie_packets);
    f.set(4, 0);
    f.call(0x44, t.f.flush_cache);
    f.call(0x4c, t.f.world_tie_stage_spr);
    const uint32_t chain_a = rd<uint32_t>(G.packet_cursor);
    const bool engines = native::world_engines(native::kTies);
    if (!engines) f.call(0x54, t.f.world_tie_chain_a);
    mrp::world_direct_tie_note(chain_a, rd<uint32_t>(G.packet_cursor));  // (host: its instances straight to the MRP, world_direct.h)
    const uint32_t chain_b = rd<uint32_t>(G.packet_cursor);
    if (!engines) f.call(0x5c, t.f.world_tie_chain_b);
    mrp::world_direct_tie_b_note(chain_b, rd<uint32_t>(G.packet_cursor));  // (host: the world off VU1, world_direct.h)
    if (scene != 0) {  // (host: in their place in the chain)
        f.set(5, scene), f.set(4, gs::kSceneMarkerReg);
        f.call(0x5c, t.f.gs_write);
    }
    f.set(4, rd<uint32_t>(G.packet_cursor)), f.set(5, G.tie_tail), f.set(6, 0x20);
    f.call(0x74, t.f.copy_qwords);
    const uint32_t cur = rd<uint32_t>(G.packet_cursor) + 0x20;
    wr<uint32_t>(G.packet_cursor, cur);
    f.set(1, hi(G.packet_cursor)), f.set(2, cur);
    c.gpr[31].lo = ra;
    c.set32(29, static_cast<int32_t>(sp + 0x10));
}

// The packet part: only the textures' upload packets and the REF of the fixed GS packet (no tag of the pass's own, no
// highest offset kept, as rac1's has).
// orig: L1:0x00360fa8 (L22 0x36e4a0, front 0x2f0e08)
void world_tie_packets(Ctx& c) {
    const ImageTable& t = image_row("world_tie_packets");
    const Fn f{c, t.f.world_tie_packets};
    const uint64_t ra = c.gpr[31].lo;
    const uint32_t sp = c.r32(29) - 0x10;
    c.set32(29, static_cast<int32_t>(sp));
    wr<uint64_t>(sp, ra);
    f.set(4, rd<uint32_t>(t.g.tex_base));
    f.call(0x18, t.f.world_tie_texture_packets);
    f.call(0x20, t.f.packet_ref_1c2f00);
    c.gpr[31].lo = ra;
    c.set32(29, static_cast<int32_t>(sp + 0x10));
}

void world_tie_cull_vp(Ctx& c);
// The cull (rac1's world_tie_cull 0x295fa0 without its chain): the instances tested against the view and the visible
// zones on VU0, double buffered through the scratchpad; its five lists written out by fromSPR at its end (the header's
// comment), the end routine's queue (tie_end_queue). Its subroutine: the fromSPR wait (L1 0x362048).
// orig: L1:0x003611f8 (L22 0x36e850, front 0x2f1010)
void world_tie_cull(Ctx& c) {
    if (vp_can()) { world_tie_cull_vp(c); return; }  // (tools/recomp/promote_vu.py: its VU0 registers its own)
    world_lod_tie_begin();  // (host: the level of detail, world_lod.cpp)
    const ImageTable& t = image_row("world_tie_cull");
    const ImageTable::Globals& G = t.g;
    (void)G;
    const uint32_t F = t.f.world_tie_cull;
    bool br = false; (void)br;
    I_LUI(c, 1, 0x7000u);  // 003611f8 lui at,0x7000
    I_SD(c, 31, 1, 16376);  // 003611fc sd ra,0x3ff8(at)
    I_SD(c, 30, 1, 16368);  // 00361200 sd s8,0x3ff0(at)
    I_SD(c, 29, 1, 16360);  // 00361204 sd sp,0x3fe8(at)
    I_SD(c, 23, 1, 16352);  // 00361208 sd s7,0x3fe0(at)
    I_SD(c, 22, 1, 16344);  // 0036120c sd s6,0x3fd8(at)
    I_SD(c, 21, 1, 16336);  // 00361210 sd s5,0x3fd0(at)
    I_SD(c, 20, 1, 16328);  // 00361214 sd s4,0x3fc8(at)
    I_SD(c, 19, 1, 16320);  // 00361218 sd s3,0x3fc0(at)
    I_SD(c, 18, 1, 16312);  // 0036121c sd s2,0x3fb8(at)
    I_SD(c, 17, 1, 16304);  // 00361220 sd s1,0x3fb0(at)
    I_SD(c, 16, 1, 16296);  // 00361224 sd s0,0x3fa8(at)
    I_LW(c, 1, 28, static_cast<int32_t>(G.tie_class_n - t.gp));  // 00361228 lw at,0x3be0(gp)
    c.set32(2, static_cast<int32_t>(hi(G.tie_end_queue)));  // 0036122c lui v0,0x22
    I_ADDIU(c, 2, 2, lo(G.tie_end_queue));  // 00361230 addiu v0,v0,0x6e00
    I_LUI(c, 31, 0x7000u);  // 00361234 lui ra,0x7000
    I_LW(c, 3, 28, static_cast<int32_t>(G.tie_inst_data - t.gp));  // 00361238 lw v1,0x3bec(gp)
    I_SW(c, 1, 31, 16256);  // 0036123c sw at,0x3f80(ra)
    I_SW(c, 2, 31, 16260);  // 00361240 sw v0,0x3f84(ra)
    I_SW(c, 3, 31, 16264);  // 00361244 sw v1,0x3f88(ra)
    I_ADDI(c, 1, 31, 8192);  // 00361248 addi at,ra,0x2000
    I_ADDI(c, 2, 31, 6144);  // 0036124c addi v0,ra,0x1800
    I_ADDI(c, 3, 31, 13312);  // 00361250 addi v1,ra,0x3400
    I_ADDI(c, 4, 31, 14336);  // 00361254 addi a0,ra,0x3800
    I_ADDI(c, 5, 31, 12288);  // 00361258 addi a1,ra,0x3000
    I_ADDI(c, 6, 31, 2048);  // 0036125c addi a2,ra,0x800
    I_SW(c, 1, 31, 16268);  // 00361260 sw at,0x3f8c(ra)
    I_SW(c, 2, 31, 16272);  // 00361264 sw v0,0x3f90(ra)
    I_SW(c, 3, 31, 16276);  // 00361268 sw v1,0x3f94(ra)
    I_SW(c, 4, 31, 16280);  // 0036126c sw a0,0x3f98(ra)
    I_SW(c, 5, 31, 16288);  // 00361270 sw a1,0x3fa0(ra)
    I_SW(c, 6, 31, 16284);  // 00361274 sw a2,0x3f9c(ra)
    I_LW(c, 17, 28, static_cast<int32_t>(G.tie_word_c1c - t.gp));  // 00361278 lw s1,0x3c2c(gp)
    I_ADDI(c, 24, 0, 0);  // 0036127c addi t8,zero,0x0
    I_LW(c, 30, 28, static_cast<int32_t>(G.packet_cursor - t.gp));  // 00361280 lw s8,0x3cd8(gp)
    I_ADDI(c, 29, 31, 0);  // 00361284 addi sp,ra,0x0
    I_SRL(c, 17, 17, 4);  // 00361288 srl s1,s1,0x4
    ;  // 0036128c nop 
    I_ADDI(c, 2, 31, 15360);  // 00361290 addi v0,ra,0x3c00
    c.set32(1, static_cast<int32_t>(hi(G.zone_masks)));  // 00361294 lui at,0x1c
    I_ADDIU(c, 1, 1, lo(G.zone_masks));  // 00361298 addiu at,at,-0x8c0
    I_ADDI(c, 3, 2, 128);  // 0036129c addi v1,v0,0x80
L_003612a0:;
    I_LQ(c, 4, 1, 0);  // 003612a0 lq a0,0x0(at)
    I_LQ(c, 5, 1, 16);  // 003612a4 lq a1,0x10(at)
    I_SQ(c, 4, 2, 0);  // 003612a8 sq a0,0x0(v0)
    I_ADDI(c, 1, 1, 32);  // 003612ac addi at,at,0x20
    I_SQ(c, 5, 2, 16);  // 003612b0 sq a1,0x10(v0)
    I_ADDI(c, 2, 2, 32);  // 003612b4 addi v0,v0,0x20
    br = B_NE(c, 2, 3);  // 003612b8 bne v0,v1,0x003612a0 /003612bc nop
    ;
    if (br) { goto L_003612a0; }
    I_ADDI(c, 2, 31, 15616);  // 003612c0 addi v0,ra,0x3d00
    c.set32(1, static_cast<int32_t>(hi(G.world_spr_tab)));  // 003612c4 lui at,0x29
    I_ADDIU(c, 1, 1, lo(G.world_spr_tab));  // 003612c8 addiu at,at,-0x1740
    I_ADDI(c, 3, 2, 256);  // 003612cc addi v1,v0,0x100
L_003612d0:;
    I_LQ(c, 4, 1, 0);  // 003612d0 lq a0,0x0(at)
    I_LQ(c, 5, 1, 16);  // 003612d4 lq a1,0x10(at)
    I_SQ(c, 4, 2, 0);  // 003612d8 sq a0,0x0(v0)
    I_ADDI(c, 1, 1, 32);  // 003612dc addi at,at,0x20
    I_SQ(c, 5, 2, 16);  // 003612e0 sq a1,0x10(v0)
    I_ADDI(c, 2, 2, 32);  // 003612e4 addi v0,v0,0x20
    br = B_NE(c, 2, 3);  // 003612e8 bne v0,v1,0x003612d0 /003612ec nop
    ;
    if (br) { goto L_003612d0; }
    I_LW(c, 2, 28, static_cast<int32_t>(G.frame_counter - t.gp));  // 003612f0 lw v0,0x2fa8(gp)
    c.set32(1, static_cast<int32_t>(hi(G.world_spr_consts)));  // 003612f4 lui at,0x1b
    I_ADDIU(c, 1, 1, lo(G.world_spr_consts));  // 003612f8 addiu at,at,-0x2dd0
    I_SW(c, 2, 31, 15904);  // 003612fc sw v0,0x3e20(ra)
    I_LQ(c, 2, 1, 0);  // 00361300 lq v0,0x0(at)
    I_LQ(c, 3, 1, 16);  // 00361304 lq v1,0x10(at)
    I_SQ(c, 2, 31, 15872);  // 00361308 sq v0,0x3e00(ra)
    I_SQ(c, 3, 31, 15888);  // 0036130c sq v1,0x3e10(ra)
    native::wind_seen(0x70000000u);  // (the wind as the sway below reads it, for the engine-drawn world: world_draw.h)
    I_LUI(c, 2, 0x4480u);  // 00361310 lui v0,0x4480
    c.set32(1, static_cast<int32_t>(hi(G.camera)));  // 00361314 lui at,0x1c
    I_ADDIU(c, 1, 1, lo(G.camera));  // 00361318 addiu at,at,-0x6c80
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[2]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0036131c qmtc2 v0,vf1
    I_LQC2(c, 24, 1, 320);  // 00361320 lqc2 vf24,0x140(at)
    I_LQC2(c, 25, 1, 0);  // 00361324 lqc2 vf25,0x0(at)
    I_LQC2(c, 26, 1, 16);  // 00361328 lqc2 vf26,0x10(at)
    I_LQC2(c, 27, 1, 32);  // 0036132c lqc2 vf27,0x20(at)
    I_LQC2(c, 28, 1, 128);  // 00361330 lqc2 vf28,0x80(at)
    I_LQC2(c, 29, 1, 144);  // 00361334 lqc2 vf29,0x90(at)
    I_LQC2(c, 30, 1, 160);  // 00361338 lqc2 vf30,0xa0(at)
    I_LQC2(c, 31, 1, 176);  // 0036133c lqc2 vf31,0xb0(at)
    I_LQC2(c, 12, 1, 256);  // 00361340 lqc2 vf12,0x100(at)
    I_LQC2(c, 13, 1, 272);  // 00361344 lqc2 vf13,0x110(at)
    I_LQC2(c, 14, 1, 288);  // 00361348 lqc2 vf14,0x120(at)
    I_LQC2(c, 15, 1, 304);  // 0036134c lqc2 vf15,0x130(at)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vmul(a_, b_)); st4m<8>(s.vf[24], r_); }  // 00361350 vmulx.w vf24,vf0,vf1
    ;  // 00361354 nop 
    I_LQC2(c, 1, 1, 192);  // 00361358 lqc2 vf1,0xc0(at)
    I_LQC2(c, 2, 1, 208);  // 0036135c lqc2 vf2,0xd0(at)
    I_LQC2(c, 3, 1, 224);  // 00361360 lqc2 vf3,0xe0(at)
    I_LQC2(c, 4, 1, 240);  // 00361364 lqc2 vf4,0xf0(at)
    I_SQC2(c, 1, 31, 16192);  // 00361368 sqc2 vf1,0x3f40(ra)
    I_SQC2(c, 2, 31, 16208);  // 0036136c sqc2 vf2,0x3f50(ra)
    I_SQC2(c, 3, 31, 16224);  // 00361370 sqc2 vf3,0x3f60(ra)
    I_SQC2(c, 4, 31, 16240);  // 00361374 sqc2 vf4,0x3f70(ra)
    c.set32(1, static_cast<int32_t>(hi(G.projection)));  // 00361378 lui at,0x1c
    I_ADDIU(c, 1, 1, lo(G.projection));  // 0036137c addiu at,at,-0x2640
    I_LQC2(c, 18, 1, 544);  // 00361380 lqc2 vf18,0x220(at)
    I_LQC2(c, 19, 1, 160);  // 00361384 lqc2 vf19,0xa0(at)
    I_LQC2(c, 20, 1, 176);  // 00361388 lqc2 vf20,0xb0(at)
    I_LQC2(c, 22, 1, 480);  // 0036138c lqc2 vf22,0x1e0(at)
    I_LQC2(c, 23, 1, 496);  // 00361390 lqc2 vf23,0x1f0(at)
    I_LUI(c, 1, 0x3a80u);  // 00361394 lui at,0x3a80
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00361398 qmtc2 at,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[19])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.vf[19], r_); }  // 0036139c vmulx.xy vf19,vf19,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[23])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.vf[23], r_); }  // 003613a0 vmulx.xy vf23,vf23,vf1
    I_LQC2(c, 21, 28, static_cast<int32_t>(G.tie_cull_vec - t.gp));  // 003613a4 lqc2 vf21,-0x1c10(gp)
    I_SQ(c, 0, 29, 0);  // 003613a8 sq zero,0x0(sp)
    c.set32(2, static_cast<int32_t>(hi(G.tie_vu1_size)));  // 003613ac lui v0,0x11
    I_ADDIU(c, 2, 2, lo(G.tie_vu1_size));  // 003613b0 addiu v0,v0,-0x70f0
    c.set32(1, static_cast<int32_t>(hi(G.tie_vu1)));  // 003613b4 lui at,0x11
    I_ADDIU(c, 1, 1, lo(G.tie_vu1));  // 003613b8 addiu at,at,-0x70e0
    I_LW(c, 2, 2, 0);  // 003613bc lw v0,0x0(v0)
    I_SW(c, 1, 29, 4);  // 003613c0 sw at,0x4(sp)
    I_LUI(c, 1, 0x3000u);  // 003613c4 lui at,0x3000
    I_SW(c, 1, 29, 0);  // 003613c8 sw at,0x0(sp)
    I_ADDI(c, 30, 30, 16);  // 003613cc addi s8,s8,0x10
    I_SH(c, 2, 29, 0);  // 003613d0 sh v0,0x0(sp)
    I_ADDI(c, 29, 29, 16);  // 003613d4 addi sp,sp,0x10
    c.set32(1, static_cast<int32_t>(hi(G.tie_depth)));  // 003613d8 lui at,0x29
    I_ADDIU(c, 1, 1, lo(G.tie_depth));  // 003613dc addiu at,at,-0x2e70
    I_LQ(c, 2, 1, 0);  // 003613e0 lq v0,0x0(at)
    I_LQ(c, 3, 1, 16);  // 003613e4 lq v1,0x10(at)
    I_LQ(c, 4, 1, 32);  // 003613e8 lq a0,0x20(at)
    I_LQ(c, 5, 1, 48);  // 003613ec lq a1,0x30(at)
    I_LQ(c, 6, 1, 64);  // 003613f0 lq a2,0x40(at)
    I_LQ(c, 7, 1, 80);  // 003613f4 lq a3,0x50(at)
    I_SQ(c, 2, 29, 0);  // 003613f8 sq v0,0x0(sp)
    I_SQ(c, 3, 29, 16);  // 003613fc sq v1,0x10(sp)
    I_SQ(c, 4, 29, 32);  // 00361400 sq a0,0x20(sp)
    I_SQ(c, 5, 29, 48);  // 00361404 sq a1,0x30(sp)
    I_SQ(c, 6, 29, 64);  // 00361408 sq a2,0x40(sp)
    I_SQ(c, 7, 29, 80);  // 0036140c sq a3,0x50(sp)
    I_ADDI(c, 29, 29, 96);  // 00361410 addi sp,sp,0x60
    I_ADDI(c, 30, 30, 96);  // 00361414 addi s8,s8,0x60
    I_SW(c, 30, 31, 16292);  // 00361418 sw s8,0x3fa4(ra)
    I_ADDI(c, 30, 30, 16);  // 0036141c addi s8,s8,0x10
    I_SW(c, 30, 28, static_cast<int32_t>(G.tie_word_be8 - t.gp));  // 00361420 sw s8,0x3bf8(gp)
    I_ADDI(c, 29, 29, 16);  // 00361424 addi sp,sp,0x10
    I_ADDI(c, 12, 0, 1023);  // 00361428 addi t4,zero,0x3ff
    ;  // 0036142c nop 
L_00361430:;
    I_LW(c, 1, 31, 16256);  // 00361430 lw at,0x3f80(ra)
    I_LW(c, 2, 31, 16260);  // 00361434 lw v0,0x3f84(ra)
    br = B_EQ(c, 1, 0);  // 00361438 beq at,zero,0x00361e50 /0036143c addi at,at,-0x1
    I_ADDI(c, 1, 1, -1);
    if (br) { goto L_00361e50; }
    I_LW(c, 16, 2, 0);  // 00361440 lw s0,0x0(v0)
    I_ADDI(c, 2, 2, 4);  // 00361444 addi v0,v0,0x4
    I_SW(c, 1, 31, 16256);  // 00361448 sw at,0x3f80(ra)
    I_SW(c, 2, 31, 16260);  // 0036144c sw v0,0x3f84(ra)
    I_LHU(c, 1, 16, 60);  // 00361450 lhu at,0x3c(s0)
    I_LUI(c, 2, 0x5000u);  // 00361454 lui v0,0x5000
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[2]; s.vf[17].u[0] = static_cast<uint32_t>(g.lo); s.vf[17].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[17].u[2] = static_cast<uint32_t>(g.hi); s.vf[17].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00361458 qmtc2 v0,vf17
    I_ADDI(c, 11, 0, 0);  // 0036145c addi t3,zero,0x0
    I_LW(c, 22, 16, 32);  // 00361460 lw s6,0x20(s0)
    I_ANDI(c, 2, 1, 0x9u);  // 00361464 andi v0,at,0x9
    I_LHU(c, 23, 16, 62);  // 00361468 lhu s7,0x3e(s0)
    I_ANDI(c, 13, 1, 0x6u);  // 0036146c andi t5,at,0x6
    br = B_NE(c, 2, 0);  // 00361470 bne v0,zero,0x00361d60 /00361474 lqc2 vf16,0x10(s0)
    I_LQC2(c, 16, 16, 16);
    if (br) { goto L_00361d60; }
    world_lod_tie_class(c);  // (host: the class's LOD distances scaled, world_lod.cpp)
    I_DADDU(c, 18, 0, 0);  // 00361478 move s2,zero
    I_DADDU(c, 19, 0, 0);  // 0036147c move s3,zero
    I_DADDU(c, 20, 0, 0);  // 00361480 move s4,zero
    I_ADDI(c, 21, 31, 4096);  // 00361484 addi s5,ra,0x1000
    I_ADDI(c, 22, 22, -32);  // 00361488 addi s6,s6,-0x20
    I_SLL(c, 23, 23, 5);  // 0036148c sll s7,s7,0x5
    I_ADD(c, 23, 23, 22);  // 00361490 add s7,s7,s6
    I_SRL(c, 13, 13, 1);  // 00361494 srl t5,t5,0x1
    br = B_EQ(c, 22, 23);  // 00361498 beq s6,s7,0x00361d60 /0036149c nop
    ;
    if (br) { goto L_00361d60; }
L_003614a0:;
    br = B_EQ(c, 22, 23);  // 003614a0 beq s6,s7,0x00361d60 /003614a4 lbu v0,0x3c(s6)
    I_LBU(c, 2, 22, 60);
    if (br) { goto L_00361d60; }
    I_LQC2(c, 1, 22, 32);  // 003614a8 lqc2 vf1,0x20(s6)
    I_ADDI(c, 22, 22, 32);  // 003614ac addi s6,s6,0x20
    I_PMINW(c, 2, 2, 17);  // 003614b0 pminw v0,v0,s1
    world_lod_tie_inst(c);  // (host: the instance's draw distance scaled)
    I_LBU(c, 1, 22, 17);  // 003614b4 lbu at,0x11(s6)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(ld4(s.vf[24])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[2], r_); }  // 003614b8 vsub.xyz vf2,vf1,vf24
    I_DSLL32(c, 2, 2, 4);  // 003614bc dsll32 v0,v0,0x4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.vf[3], r_); }  // 003614c0 vaddw.x vf3,vf0,vf1
    I_LBU(c, 3, 22, 16);  // 003614c4 lbu v1,0x10(s6)
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[2]; s.vf[4].u[0] = static_cast<uint32_t>(g.lo); s.vf[4].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[4].u[2] = static_cast<uint32_t>(g.hi); s.vf[4].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 003614c8 qmtc2 v0,vf4
    I_ADD(c, 1, 1, 31);  // 003614cc add at,at,ra
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vsub(a_, b_)); st4m<2>(s.vf[3], r_); }  // 003614d0 vsubw.y vf3,vf0,vf1
    I_LBU(c, 1, 1, 15360);  // 003614d4 lbu at,0x3c00(at)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[4].u[1])) * 1.0f); s.vf[4].u[1] = r1; }  // 003614d8 vitof0.y vf4,vf4
    I_LHU(c, 25, 22, 18);  // 003614dc lhu t9,0x12(s6)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[25])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 003614e0 vmulax.xyz ACC,vf25,vf2
    ;  // 003614e4 pref 0x0,0x40(s6)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[26])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.acc, r_); }  // 003614e8 vmadday.xyz ACC,vf26,vf2
    I_AND(c, 1, 1, 3);  // 003614ec and at,at,v1
    br = B_EQ(c, 1, 0);  // 003614f0 beq at,zero,0x003614a0 /003614f4 vmaddz.xyz vf2,vf27,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[27])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.vf[2], r_); }
    if (br) { goto L_003614a0; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[22])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.vf[8], r_); }  // 003614f8 vmulw.xy vf8,vf22,vf1
    I_LW(c, 1, 31, 16264);  // 003614fc lw at,0x3f88(ra)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vsub(a_, b_)); st4m<2>(s.vf[19], r_); }  // 00361500 vsubw.y vf19,vf4,vf1
    I_SLL(c, 15, 25, 6);  // 00361504 sll t7,t9,0x6
    I_ADD(c, 15, 15, 1);  // 00361508 add t7,t7,at
    I_ADDI(c, 14, 0, 1);  // 0036150c addi t6,zero,0x1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 2)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vadd(a_, b_)); st4m<3>(s.vf[1], r_); }  // 00361510 vaddz.xy vf1,vf3,vf2
    I_ADDI(c, 1, 31, 6144);  // 00361514 addi at,ra,0x1800
    br = B_EQ(c, 1, 21);  // 00361518 beq at,s5,0x003614a0 /0036151c vmulz.xy vf5,vf20,vf2
    if (br) ++g_tie_dropped[0];  // (host: the full list, counted)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[20])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 2)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.vf[5], r_); }
    if (br) { goto L_003614a0; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = (s.vf[2].u[0] & 0x7fffffffu); const uint32_t r1 = (s.vf[2].u[1] & 0x7fffffffu); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; }  // 00361520 vabs.xy vf2,vf2
    I_LBU(c, 1, 22, 30);  // 00361524 lbu at,0x1e(s6)
    br = B_LEZ(c, 12);  // 00361528 blez t4,0x003614a0 /0036152c nop
    if (br) ++g_tie_dropped[1];  // (host: the full list, counted)
    ;
    if (br) { goto L_003614a0; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[19])); const I4 b_ = cop4(ld4(s.vf[1])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vsub(a_, b_)); st4m<3>(s.vf[3], r_); }  // 00361530 vsub.xy vf3,vf19,vf1
    I_ANDI(c, 1, 1, 0x4u);  // 00361534 andi at,at,0x4
    br = B_NE(c, 1, 0);  // 00361538 bne at,zero,0x003614a0 /0036153c vsub.xy vf4,vf1,vf23
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(ld4(s.vf[23])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vsub(a_, b_)); st4m<3>(s.vf[4], r_); }
    if (br) { goto L_003614a0; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(ld4(s.vf[8])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vsub(a_, b_)); st4m<3>(s.vf[6], r_); }  // 00361540 vsub.xy vf6,vf2,vf8
    ;  // 00361544 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(ld4(s.vf[8])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vadd(a_, b_)); st4m<3>(s.vf[8], r_); }  // 00361548 vadd.xy vf8,vf2,vf8
    ;  // 0036154c nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r2 = fmax_u(s.vf[0].u[2], s.vf[2].u[2]); s.vf[1].u[2] = r2; }  // 00361550 vmax.z vf1,vf0,vf2
    ;  // 00361554 nop 
    { const VUState& s = rc::vu0_xfer(false); c.gpr[1].lo = (static_cast<uint64_t>(s.vf[3].u[1]) << 32) | s.vf[3].u[0]; c.gpr[1].hi = (static_cast<uint64_t>(s.vf[3].u[3]) << 32) | s.vf[3].u[2]; }  // 00361558 qmfc2 at,vf3
    ;  // 0036155c nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(ld4(s.vf[6])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vsub(a_, b_)); st4m<3>(s.vf[7], r_); }  // 00361560 vsub.xy vf7,vf5,vf6
    I_LUI(c, 5, 0x4000u);  // 00361564 lui a1,0x4000
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(ld4(s.vf[8])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vsub(a_, b_)); st4m<3>(s.vf[8], r_); }  // 00361568 vsub.xy vf8,vf5,vf8
    I_DSLL32(c, 2, 1, 0);  // 0036156c dsll32 v0,at,0x0
    br = B_LTZ(c, 1);  // 00361570 bltz at,0x003614a0 /00361574 qmfc2 a0,vf4
    { const VUState& s = rc::vu0_xfer(false); c.gpr[4].lo = (static_cast<uint64_t>(s.vf[4].u[1]) << 32) | s.vf[4].u[0]; c.gpr[4].hi = (static_cast<uint64_t>(s.vf[4].u[3]) << 32) | s.vf[4].u[2]; }
    if (br) { goto L_003614a0; }
    br = B_GEZ(c, 2);  // 00361578 bgez v0,0x003614a0 /0036157c vmr32.xy vf1,vf1
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[1].u[0], s.vf[1].u[1], s.vf[1].u[2], s.vf[1].u[3]}; s.vf[1].u[0] = f[1]; s.vf[1].u[1] = f[2]; }
    if (br) { goto L_003614a0; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r1 = ftoi(s.vf[3].u[1], 16.0f); s.vf[19].u[1] = r1; }  // 00361580 vftoi4.y vf19,vf3
    ;  // 00361584 nop 
    { const VUState& s = rc::vu0_xfer(false); c.gpr[2].lo = (static_cast<uint64_t>(s.vf[7].u[1]) << 32) | s.vf[7].u[0]; c.gpr[2].hi = (static_cast<uint64_t>(s.vf[7].u[3]) << 32) | s.vf[7].u[2]; }  // 00361588 qmfc2 v0,vf7
    I_DADDU(c, 5, 5, 5);  // 0036158c daddu a1,a1,a1
    { const VUState& s = rc::vu0_xfer(false); c.gpr[3].lo = (static_cast<uint64_t>(s.vf[8].u[1]) << 32) | s.vf[8].u[0]; c.gpr[3].hi = (static_cast<uint64_t>(s.vf[8].u[3]) << 32) | s.vf[8].u[2]; }  // 00361590 qmfc2 v1,vf8
    I_XOR(c, 4, 4, 5);  // 00361594 xor a0,a0,a1
    br = B_LTZ(c, 2);  // 00361598 bltz v0,0x003614a0 /0036159c dsll32 v0,v0,0x0
    I_DSLL32(c, 2, 2, 0);
    if (br) { goto L_003614a0; }
    br = B_LTZ(c, 2);  // 003615a0 bltz v0,0x003614a0 /003615a4 or v1,v1,a0
    I_OR(c, 3, 3, 4);
    if (br) { goto L_003614a0; }
    br = B_LTZ(c, 3);  // 003615a8 bltz v1,0x00361a78 /003615ac dsll32 v1,v1,0x0
    I_DSLL32(c, 3, 3, 0);
    if (br) { goto L_00361a78; }
    br = B_LTZ(c, 3);  // 003615b0 bltz v1,0x00361a78 /003615b4 nop
    ;
    if (br) { goto L_00361a78; }
L_003615b8:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[16])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[2], r_); }  // 003615b8 vsuby.xyz vf2,vf16,vf1
    ;  // 003615bc pref 0x0,0x0(t7)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[24]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(s.vf[3], r_); }  // 003615c0 vmulw.x vf3,vf1,vf24
    I_LBU(c, 1, 22, 30);  // 003615c4 lbu at,0x1e(s6)
    rc::cop2(c, 0x4a9202bcu);  // 003615c8 vadda.y ACC,vf0,vf18
    I_LHU(c, 2, 22, 26);  // 003615cc lhu v0,0x1a(s6)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[18]), 0)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(c_, vmul(a_, b_))); st4m<2>(s.vf[4], r_); }  // 003615d0 vmaddx.y vf4,vf1,vf18
    I_ANDI(c, 1, 1, 0x1u);  // 003615d4 andi at,at,0x1
    br = B_NE(c, 1, 0);  // 003615d8 bne at,zero,0x003615e8 /003615dc ori v1,zero,0xffff
    I_ORI(c, 3, 0, 0xffffu);
    if (br) { goto L_003615e8; }
    br = B_EQ(c, 2, 3);  // 003615e0 beq v0,v1,0x00361608 /003615e4 nop
    ;
    if (br) { goto L_00361608; }
L_003615e8:;
    I_LW(c, 1, 31, 16276);  // 003615e8 lw at,0x3f94(ra)
    ;  // 003615ec nop 
    I_ADDI(c, 2, 31, 14334);  // 003615f0 addi v0,ra,0x37fe
    ;  // 003615f4 nop 
    br = B_EQ(c, 1, 2);  // 003615f8 beq at,v0,0x00361608 /003615fc addi v0,at,0x2
    I_ADDI(c, 2, 1, 2);
    if (br) { goto L_00361608; }
    I_SH(c, 25, 1, 0);  // 00361600 sh t9,0x0(at)
    I_SW(c, 2, 31, 16276);  // 00361604 sw v0,0x3f94(ra)
L_00361608:;
    { const VUState& s = rc::vu0_xfer(false); c.gpr[2].lo = (static_cast<uint64_t>(s.vf[2].u[1]) << 32) | s.vf[2].u[0]; c.gpr[2].hi = (static_cast<uint64_t>(s.vf[2].u[3]) << 32) | s.vf[2].u[2]; }  // 00361608 qmfc2 v0,vf2
    I_ADDI(c, 12, 12, -1);  // 0036160c addi t4,t4,-0x1
    I_LBU(c, 5, 22, 31);  // 00361610 lbu a1,0x1f(s6)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmin_u(s.vf[3].u[0], s.vf[17].u[0]); s.vf[17].u[0] = r0; }  // 00361614 vmini.x vf17,vf3,vf17
    { const VUState& s = rc::vu0_xfer(false); c.gpr[10].lo = (static_cast<uint64_t>(s.vf[19].u[1]) << 32) | s.vf[19].u[0]; c.gpr[10].hi = (static_cast<uint64_t>(s.vf[19].u[3]) << 32) | s.vf[19].u[2]; }  // 00361618 qmfc2 t2,vf19
    I_DSLL32(c, 1, 2, 0);  // 0036161c dsll32 at,v0,0x0
    br = B_GEZ(c, 1);  // 00361620 bgez at,0x003616f8 /00361624 prot3w v1,v0
    I_PROT3W(c, 3, 0, 2);
    if (br) { goto L_003616f8; }
    br = B_LTZ(c, 3);  // 00361628 bltz v1,0x00361738 /0036162c nop
    ;
    if (br) { goto L_00361738; }
    br = B_GEZ(c, 2);  // 00361630 bgez v0,0x00361698 /00361634 nop
    ;
    if (br) { goto L_00361698; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[16])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[16]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<4>(s, vsub(a_, b_)); st4m<4>(s.vf[3], r_); }  // 00361638 vsuby.z vf3,vf16,vf16
    native::tie_chosen(c.r32(22), 1, true);  // (host)
    I_SH(c, 25, 21, 0);  // 0036163c sh t9,0x0(s5)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(ld4(s.vf[2])); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vsub(a_, b_)); st4m<2>(s.vf[3], r_); }  // 00361640 vsub.y vf3,vf0,vf2
    I_SH(c, 24, 21, 2);  // 00361644 sh t8,0x2(s5)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r1 = fmin_u(s.vf[4].u[1], s.vf[18].u[2]); s.vf[4].u[1] = r1; }  // 00361648 vminiz.y vf4,vf4,vf18
    I_SW(c, 19, 21, 4);  // 0036164c sw s3,0x4(s5)
    I_DADDU(c, 19, 21, 0);  // 00361650 move s3,s5
    I_ADDI(c, 21, 21, 8);  // 00361654 addi s5,s5,0x8
    rc::cop2(c, 0x4b231bbcu);  // 00361658 vdiv Q,vf3y,vf3z
    I_XORI(c, 5, 5, 0x1u);  // 0036165c xori a1,a1,0x1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r3 = fmax_u(s.vf[18].u[3], s.vf[4].u[1]); s.vf[4].u[3] = r3; }  // 00361660 vmaxy.w vf4,vf18,vf4
    I_ADDI(c, 6, 0, 1);  // 00361664 addi a2,zero,0x1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<14>(s, vmul(a_, b_)); st4m<14>(s.vf[3], r_); }  // 00361668 vmulx.yzw vf3,vf0,vf0
    ;  // 0036166c nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(ld4(s.vf[0])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[4], r_); }  // 00361670 vadd.xyz vf4,vf0,vf0
    ;  // 00361674 nop 
    rc::cop2(c, 0x4a0003bfu);  // 00361678 vwaitq 
    ;  // 0036167c nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.vf[3], r_); }  // 00361680 vaddq.x vf3,vf0,Q
    ;  // 00361684 nop 
    br = B_EQ(c, 14, 0);  // 00361688 beq t6,zero,0x00361c90 /0036168c sqc2 vf4,0x50(sp)
    I_SQC2(c, 4, 29, 80);
    if (br) { goto L_00361c90; }
    I_SQC2(c, 3, 29, 64);  // 00361690 j 0x00361778 /00361694 sqc2 vf3,0x40(sp)
    goto L_00361778;
L_00361698:;
    native::tie_chosen(c.r32(22), 0, true);  // (host)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[16])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[16]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vsub(a_, b_)); st4m<2>(s.vf[3], r_); }  // 00361698 vsubx.y vf3,vf16,vf16
    I_SH(c, 25, 21, 0);  // 0036169c sh t9,0x0(s5)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(ld4(s.vf[2])); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vsub(a_, b_)); st4m<1>(s.vf[3], r_); }  // 003616a0 vsub.x vf3,vf0,vf2
    I_SH(c, 24, 21, 2);  // 003616a4 sh t8,0x2(s5)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r1 = fmin_u(s.vf[4].u[1], s.vf[18].u[2]); s.vf[4].u[1] = r1; }  // 003616a8 vminiz.y vf4,vf4,vf18
    I_SW(c, 18, 21, 4);  // 003616ac sw s2,0x4(s5)
    I_DADDU(c, 18, 21, 0);  // 003616b0 move s2,s5
    I_ADDI(c, 21, 21, 8);  // 003616b4 addi s5,s5,0x8
    rc::cop2(c, 0x4a831bbcu);  // 003616b8 vdiv Q,vf3x,vf3y
    I_XORI(c, 5, 5, 0x0u);  // 003616bc xori a1,a1,0x0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r3 = fmax_u(s.vf[18].u[3], s.vf[4].u[1]); s.vf[4].u[3] = r3; }  // 003616c0 vmaxy.w vf4,vf18,vf4
    I_ADDI(c, 6, 0, 0);  // 003616c4 addi a2,zero,0x0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<14>(s, vmul(a_, b_)); st4m<14>(s.vf[3], r_); }  // 003616c8 vmulx.yzw vf3,vf0,vf0
    ;  // 003616cc nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(ld4(s.vf[0])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[4], r_); }  // 003616d0 vadd.xyz vf4,vf0,vf0
    ;  // 003616d4 nop 
    rc::cop2(c, 0x4a0003bfu);  // 003616d8 vwaitq 
    ;  // 003616dc nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.vf[3], r_); }  // 003616e0 vaddq.x vf3,vf0,Q
    ;  // 003616e4 nop 
    br = B_EQ(c, 14, 0);  // 003616e8 beq t6,zero,0x00361c70 /003616ec sqc2 vf4,0x50(sp)
    I_SQC2(c, 4, 29, 80);
    if (br) { goto L_00361c70; }
    I_SQC2(c, 3, 29, 64);  // 003616f0 j 0x00361778 /003616f4 sqc2 vf3,0x40(sp)
    goto L_00361778;
L_003616f8:;
    native::tie_chosen(c.r32(22), 0, false);  // (host)
    I_POR(c, 1, 0, 0);  // 003616f8 clear at
    I_SH(c, 25, 21, 0);  // 003616fc sh t9,0x0(s5)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r1 = fmin_u(s.vf[4].u[1], s.vf[18].u[2]); s.vf[4].u[1] = r1; }  // 00361700 vminiz.y vf4,vf4,vf18
    I_SH(c, 24, 21, 2);  // 00361704 sh t8,0x2(s5)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(ld4(s.vf[0])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[3], r_); }  // 00361708 vadd.xyz vf3,vf0,vf0
    I_SW(c, 18, 21, 4);  // 0036170c sw s2,0x4(s5)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r3 = fmax_u(s.vf[18].u[3], s.vf[4].u[1]); s.vf[3].u[3] = r3; }  // 00361710 vmaxy.w vf3,vf18,vf4
    ;  // 00361714 nop 
    I_XORI(c, 5, 5, 0x0u);  // 00361718 xori a1,a1,0x0
    I_ADDI(c, 6, 0, 0);  // 0036171c addi a2,zero,0x0
    I_DADDU(c, 18, 21, 0);  // 00361720 move s2,s5
    I_ADDI(c, 21, 21, 8);  // 00361724 addi s5,s5,0x8
    br = B_EQ(c, 14, 0);  // 00361728 beq t6,zero,0x00361c50 /0036172c sq zero,0x40(sp)
    I_SQ(c, 0, 29, 64);
    if (br) { goto L_00361c50; }
    I_SQC2(c, 3, 29, 80);  // 00361730 j 0x00361778 /00361734 sqc2 vf3,0x50(sp)
    goto L_00361778;
L_00361738:;
    native::tie_chosen(c.r32(22), 2, false);  // (host)
    I_POR(c, 1, 0, 0);  // 00361738 clear at
    I_SH(c, 25, 21, 0);  // 0036173c sh t9,0x0(s5)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r1 = fmin_u(s.vf[4].u[1], s.vf[18].u[2]); s.vf[4].u[1] = r1; }  // 00361740 vminiz.y vf4,vf4,vf18
    I_SH(c, 24, 21, 2);  // 00361744 sh t8,0x2(s5)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(ld4(s.vf[0])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[3], r_); }  // 00361748 vadd.xyz vf3,vf0,vf0
    I_SW(c, 20, 21, 4);  // 0036174c sw s4,0x4(s5)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r3 = fmax_u(s.vf[18].u[3], s.vf[4].u[1]); s.vf[3].u[3] = r3; }  // 00361750 vmaxy.w vf3,vf18,vf4
    ;  // 00361754 nop 
    I_XORI(c, 5, 5, 0x2u);  // 00361758 xori a1,a1,0x2
    I_ADDI(c, 6, 0, 2);  // 0036175c addi a2,zero,0x2
    I_DADDU(c, 20, 21, 0);  // 00361760 move s4,s5
    I_ADDI(c, 21, 21, 8);  // 00361764 addi s5,s5,0x8
    I_SQ(c, 0, 29, 64);  // 00361768 sq zero,0x40(sp)
    ;  // 0036176c nop 
    br = B_EQ(c, 14, 0);  // 00361770 beq t6,zero,0x00361cb0 /00361774 sqc2 vf3,0x50(sp)
    I_SQC2(c, 3, 29, 80);
    if (br) { goto L_00361cb0; }
L_00361778:;
    br = B_NE(c, 5, 0);  // 00361778 bne a1,zero,0x00361a38 /0036177c lqc2 vf4,0x30(t7)
    I_LQC2(c, 4, 15, 48);
    if (br) { goto L_00361a38; }
L_00361780:;
    I_LQC2(c, 1, 15, 0);  // 00361780 lqc2 vf1,0x0(t7)
    I_ADDI(c, 1, 0, 128);  // 00361784 addi at,zero,0x80
    I_LQC2(c, 2, 15, 16);  // 00361788 lqc2 vf2,0x10(t7)
    I_DSRA32(c, 10, 10, 0);  // 0036178c dsra32 t2,t2,0x0
    I_LQC2(c, 3, 15, 32);  // 00361790 lqc2 vf3,0x20(t7)
    I_PMINW(c, 10, 10, 1);  // 00361794 pminw t2,t2,at
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[1], r_); }  // 00361798 vmulw.xyz vf1,vf1,vf4
    I_SW(c, 10, 29, 68);  // 0036179c sw t2,0x44(sp)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[2], r_); }  // 003617a0 vmulw.xyz vf2,vf2,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[3], r_); }  // 003617a4 vmulw.xyz vf3,vf3,vf4
    br = B_NE(c, 13, 0);  // 003617a8 bne t5,zero,0x003618b0 /003617ac vsub.xyz vf4,vf4,vf24
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(ld4(s.vf[24])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[4], r_); }
    if (br) { goto L_003618b0; }
L_003617b0:;
    br = B_EQ(c, 14, 0);  // 003617b0 beq t6,zero,0x00361d08 /003617b4 addi s8,s8,0x60
    I_ADDI(c, 30, 30, 96);
    if (br) { goto L_00361d08; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[28])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 003617b8 vmulax.xyzw ACC,vf28,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[29])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 003617bc vmadday.xyzw ACC,vf29,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[30])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[1], r_); }  // 003617c0 vmaddz.xyzw vf1,vf30,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[24]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[4], r_); }  // 003617c4 vmulw.xyz vf4,vf4,vf24
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[28])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 003617c8 vmulax.xyzw ACC,vf28,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[29])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 003617cc vmadday.xyzw ACC,vf29,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[30])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[2], r_); }  // 003617d0 vmaddz.xyzw vf2,vf30,vf2
    ;  // 003617d4 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[28])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[3]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 003617d8 vmulax.xyzw ACC,vf28,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[29])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[3]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 003617dc vmadday.xyzw ACC,vf29,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[30])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[3]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[3], r_); }  // 003617e0 vmaddz.xyzw vf3,vf30,vf3
    ;  // 003617e4 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[28])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 003617e8 vmulax.xyzw ACC,vf28,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[29])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 003617ec vmadday.xyzw ACC,vf29,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[30])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 003617f0 vmaddaz.xyzw ACC,vf30,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[31])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[4], r_); }  // 003617f4 vmaddw.xyzw vf4,vf31,vf0
L_003617f8:;
    I_LHU(c, 3, 16, 60);  // 003617f8 lhu v1,0x3c(s0)
    ;  // 003617fc nop 
    I_SQC2(c, 1, 29, 0);  // 00361800 sqc2 vf1,0x0(sp)
    I_ANDI(c, 3, 3, 0x20u);  // 00361804 andi v1,v1,0x20
    I_SQC2(c, 2, 29, 16);  // 00361808 sqc2 vf2,0x10(sp)
    I_ADDI(c, 24, 24, 6);  // 0036180c addi t8,t8,0x6
    I_SQC2(c, 3, 29, 32);  // 00361810 sqc2 vf3,0x20(sp)
    I_ANDI(c, 1, 29, 0x600u);  // 00361814 andi at,sp,0x600
    I_SQC2(c, 4, 29, 48);  // 00361818 sqc2 vf4,0x30(sp)
    I_ADDI(c, 2, 0, 1536);  // 0036181c addi v0,zero,0x600
    br = B_EQ(c, 3, 0);  // 00361820 beq v1,zero,0x00361870 /00361824 nop
    ;
    if (br) { goto L_00361870; }
    I_LQC2(c, 1, 15, 0);  // 00361828 lqc2 vf1,0x0(t7)
    I_LQC2(c, 2, 15, 16);  // 0036182c lqc2 vf2,0x10(t7)
    I_LQC2(c, 3, 15, 32);  // 00361830 lqc2 vf3,0x20(t7)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[25])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 00361834 vmulax.xyz ACC,vf25,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[26])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.acc, r_); }  // 00361838 vmadday.xyz ACC,vf26,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[27])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.vf[1], r_); }  // 0036183c vmaddz.xyz vf1,vf27,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[25])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 00361840 vmulax.xyz ACC,vf25,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[26])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.acc, r_); }  // 00361844 vmadday.xyz ACC,vf26,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[27])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.vf[2], r_); }  // 00361848 vmaddz.xyz vf2,vf27,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[25])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[3]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 0036184c vmulax.xyz ACC,vf25,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[26])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[3]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.acc, r_); }  // 00361850 vmadday.xyz ACC,vf26,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[27])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[3]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.vf[3], r_); }  // 00361854 vmaddz.xyz vf3,vf27,vf3
    I_SQC2(c, 1, 29, 96);  // 00361858 sqc2 vf1,0x60(sp)
    I_ADDI(c, 24, 24, 3);  // 0036185c addi t8,t8,0x3
    I_SQC2(c, 2, 29, 112);  // 00361860 sqc2 vf2,0x70(sp)
    I_ADDI(c, 30, 30, 48);  // 00361864 addi s8,s8,0x30
    I_SQC2(c, 3, 29, 128);  // 00361868 sqc2 vf3,0x80(sp)
    I_ADDI(c, 29, 29, 48);  // 0036186c addi sp,sp,0x30
L_00361870:;
    br = B_NE(c, 1, 2);  // 00361870 bne at,v0,0x003614a0 /00361874 addi sp,sp,0x60
    I_ADDI(c, 29, 29, 96);
    if (br) { goto L_003614a0; }
    I_ADDI(c, 2, 31, 0);  // 00361878 addi v0,ra,0x0
    I_LUI(c, 4, 0x1001u);  // 0036187c lui a0,0x1001
    I_SUB(c, 1, 29, 2);  // 00361880 sub at,sp,v0
    ;  // 00361884 nop 
    I_SW(c, 2, 4, -12160);  // 00361888 sw v0,-0x2f80(a0)
    I_SUB(c, 3, 30, 1);  // 0036188c sub v1,s8,at
    I_SW(c, 3, 4, -12272);  // 00361890 sw v1,-0x2ff0(a0)
    I_SRL(c, 3, 1, 4);  // 00361894 srl v1,at,0x4
    I_SW(c, 3, 4, -12256);  // 00361898 sw v1,-0x2fe0(a0)
    I_ORI(c, 3, 0, 0x100u);  // 0036189c ori v1,zero,0x100
    setw(c, 31, F + 0x6b0u);  // 003618a0 jal 0x00362048 /003618a4 sw v1,-0x3000(a0)
    I_SW(c, 3, 4, -12288);
    goto L_00362048;
L_003618a8:;
    I_DADDU(c, 29, 2, 0);  // 003618a8 j 0x003614a0 /003618ac move sp,v0
    goto L_003614a0;
L_003618b0:;
    I_LQC2(c, 9, 31, 15888);  // 003618b0 lqc2 vf9,0x3e10(ra)
    I_LQC2(c, 8, 31, 15872);  // 003618b4 lqc2 vf8,0x3e00(ra)
    I_SQC2(c, 12, 31, 15920);  // 003618b8 sqc2 vf12,0x3e30(ra)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.vf[11], r_); }  // 003618bc vaddw.x vf11,vf0,vf0
    I_LW(c, 5, 31, 15904);  // 003618c0 lw a1,0x3e20(ra)
    I_SRL(c, 1, 13, 1);  // 003618c4 srl at,t5,0x1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(ld4(s.vf[4])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[12], r_); }  // 003618c8 vmul.xyz vf12,vf4,vf4
    I_ORI(c, 6, 31, 0x3d00u);  // 003618cc ori a2,ra,0x3d00
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[12])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[12]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 003618d0 vadday.x ACC,vf12,vf12
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[11])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[12]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[12], r_); }  // 003618d4 vmaddz.x vf12,vf11,vf12
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[9])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[12]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vsub(a_, b_)); }  // 003618d8 vsubx.y vf0,vf9,vf12
    rc::vu0_sync();  // 003618dc vnop 
    rc::vu0_sync();  // 003618e0 vnop 
    rc::vu0_sync();  // 003618e4 vnop 
    rc::vu0_sync();  // 003618e8 vnop 
    rc::cop2(c, 0x48448800u);  // 003618ec cfc2 a0,vc1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[12])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[9]), 2)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(s.vf[12], r_); }  // 003618f0 vmulz.x vf12,vf12,vf9
    I_ANDI(c, 4, 4, 0x40u);  // 003618f4 andi a0,a0,0x40
    br = B_NE(c, 4, 0);  // 003618f8 bne a0,zero,0x00361a28 /003618fc vsubx.w vf12,vf0,vf12
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[12]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vsub(a_, b_)); st4m<8>(s.vf[12], r_); }
    if (br) { goto L_00361a28; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[5], r_); }  // 00361900 vmulx.xyzw vf5,vf0,vf0
    I_SRL(c, 7, 7, 9);  // 00361904 srl a3,a3,0x9
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[6], r_); }  // 00361908 vmulx.xyzw vf6,vf0,vf0
    I_ANDI(c, 7, 7, 0x1ffu);  // 0036190c andi a3,a3,0x1ff
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[0].u[0], s.vf[0].u[1], s.vf[0].u[2], s.vf[0].u[3]}; s.vf[7].u[0] = f[1]; s.vf[7].u[1] = f[2]; s.vf[7].u[2] = f[3]; s.vf[7].u[3] = f[0]; }  // 00361910 vmr32.xyzw vf7,vf0
    I_SLL(c, 2, 7, 6);  // 00361914 sll v0,a3,0x6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.vf[5], r_); }  // 00361918 vaddw.x vf5,vf5,vf0
    I_SLL(c, 4, 7, 1);  // 0036191c sll a0,a3,0x1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(a_, b_)); st4m<2>(s.vf[6], r_); }  // 00361920 vaddw.y vf6,vf6,vf0
    I_ADDU(c, 2, 2, 4);  // 00361924 addu v0,v0,a0
    I_ADDU(c, 2, 2, 7);  // 00361928 addu v0,v0,a3
    I_SLL(c, 3, 7, 7);  // 0036192c sll v1,a3,0x7
    I_SLL(c, 4, 7, 2);  // 00361930 sll a0,a3,0x2
    I_SUBU(c, 3, 3, 4);  // 00361934 subu v1,v1,a0
    I_SUBU(c, 3, 3, 7);  // 00361938 subu v1,v1,a3
    I_ADDU(c, 2, 2, 5);  // 0036193c addu v0,v0,a1
    br = B_EQ(c, 1, 0);  // 00361940 beq at,zero,0x00361950 /00361944 addu v1,v1,a1
    I_ADDU(c, 3, 3, 5);
    if (br) { goto L_00361950; }
    ;  // 00361948 nop 
    I_ADDU(c, 3, 3, 5);  // 0036194c addu v1,v1,a1
L_00361950:;
    I_ANDI(c, 4, 2, 0xffu);  // 00361950 andi a0,v0,0xff
    I_ADDU(c, 4, 4, 6);  // 00361954 addu a0,a0,a2
    I_LB(c, 4, 4, 0);  // 00361958 lb a0,0x0(a0)
    I_SLL(c, 4, 4, 5);  // 0036195c sll a0,a0,0x5
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[4]; s.vf[10].u[0] = static_cast<uint32_t>(g.lo); s.vf[10].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[10].u[2] = static_cast<uint32_t>(g.hi); s.vf[10].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00361960 qmtc2 a0,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[10].u[0])) * (1.0f / 4096.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[10].u[1])) * (1.0f / 4096.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[10].u[2])) * (1.0f / 4096.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[10].u[3])) * (1.0f / 4096.0f)); s.vf[10].u[0] = r0; s.vf[10].u[1] = r1; s.vf[10].u[2] = r2; s.vf[10].u[3] = r3; }  // 00361964 vitof12.xyzw vf10,vf10
    I_SRL(c, 4, 2, 1);  // 00361968 srl a0,v0,0x1
    I_ANDI(c, 4, 4, 0xffu);  // 0036196c andi a0,a0,0xff
    I_ADDU(c, 4, 4, 6);  // 00361970 addu a0,a0,a2
    I_LB(c, 4, 4, 0);  // 00361974 lb a0,0x0(a0)
    I_SLL(c, 4, 4, 5);  // 00361978 sll a0,a0,0x5
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[4]; s.vf[11].u[0] = static_cast<uint32_t>(g.lo); s.vf[11].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[11].u[2] = static_cast<uint32_t>(g.hi); s.vf[11].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0036197c qmtc2 a0,vf11
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[11].u[0])) * (1.0f / 4096.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[11].u[1])) * (1.0f / 4096.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[11].u[2])) * (1.0f / 4096.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[11].u[3])) * (1.0f / 4096.0f)); s.vf[11].u[0] = r0; s.vf[11].u[1] = r1; s.vf[11].u[2] = r2; s.vf[11].u[3] = r3; }  // 00361980 vitof12.xyzw vf11,vf11
    ;  // 00361984 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[10])); const I4 b_ = cop4(ld4(s.vf[11])); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(s.vf[7], r_); }  // 00361988 vmul.x vf7,vf10,vf11
    I_ADDIU(c, 4, 3, 64);  // 0036198c addiu a0,v1,0x40
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[9]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vsub(a_, b_)); st4m<8>(s.vf[7], r_); }  // 00361990 vsubx.w vf7,vf0,vf9
    I_ANDI(c, 4, 4, 0xffu);  // 00361994 andi a0,a0,0xff
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[9]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(s.vf[7], r_); }  // 00361998 vmulx.x vf7,vf7,vf9
    I_ADDU(c, 4, 4, 6);  // 0036199c addu a0,a0,a2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.vf[7], r_); }  // 003619a0 vaddw.x vf7,vf7,vf7
    I_LB(c, 4, 4, 0);  // 003619a4 lb a0,0x0(a0)
    I_SLL(c, 4, 4, 5);  // 003619a8 sll a0,a0,0x5
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[4]; s.vf[10].u[0] = static_cast<uint32_t>(g.lo); s.vf[10].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[10].u[2] = static_cast<uint32_t>(g.hi); s.vf[10].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 003619ac qmtc2 a0,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[10].u[0])) * (1.0f / 4096.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[10].u[1])) * (1.0f / 4096.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[10].u[2])) * (1.0f / 4096.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[10].u[3])) * (1.0f / 4096.0f)); s.vf[10].u[0] = r0; s.vf[10].u[1] = r1; s.vf[10].u[2] = r2; s.vf[10].u[3] = r3; }  // 003619b0 vitof12.xyzw vf10,vf10
    I_SRL(c, 4, 3, 1);  // 003619b4 srl a0,v1,0x1
    I_ANDI(c, 4, 4, 0xffu);  // 003619b8 andi a0,a0,0xff
    I_ADDU(c, 4, 4, 6);  // 003619bc addu a0,a0,a2
    I_LB(c, 4, 4, 0);  // 003619c0 lb a0,0x0(a0)
    I_SLL(c, 4, 4, 5);  // 003619c4 sll a0,a0,0x5
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[4]; s.vf[11].u[0] = static_cast<uint32_t>(g.lo); s.vf[11].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[11].u[2] = static_cast<uint32_t>(g.hi); s.vf[11].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 003619c8 qmtc2 a0,vf11
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[11].u[0])) * (1.0f / 4096.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[11].u[1])) * (1.0f / 4096.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[11].u[2])) * (1.0f / 4096.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[11].u[3])) * (1.0f / 4096.0f)); s.vf[11].u[0] = r0; s.vf[11].u[1] = r1; s.vf[11].u[2] = r2; s.vf[11].u[3] = r3; }  // 003619cc vitof12.xyzw vf11,vf11
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[8]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(s.vf[7], r_); }  // 003619d0 vmulx.x vf7,vf7,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[10])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[8]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(s.acc, r_); }  // 003619d4 vmulay.x ACC,vf10,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[8]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[10], r_); }  // 003619d8 vmaddz.x vf10,vf7,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[10])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[12]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(s.vf[10], r_); }  // 003619dc vmulw.x vf10,vf10,vf12
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[11])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[8]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(s.acc, r_); }  // 003619e0 vmulay.x ACC,vf11,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[8]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[11], r_); }  // 003619e4 vmaddw.x vf11,vf7,vf8
    br = B_NE(c, 1, 0);  // 003619e8 bne at,zero,0x003619f8 /003619ec vmulw.x vf11,vf11,vf12
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[11])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[12]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(s.vf[11], r_); }
    if (br) { goto L_003619f8; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[10])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[9]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(s.vf[10], r_); }  // 003619f0 vmulw.x vf10,vf10,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[11])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[9]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(s.vf[11], r_); }  // 003619f4 vmulw.x vf11,vf11,vf9
L_003619f8:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[10]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.vf[7], r_); }  // 003619f8 vaddx.x vf7,vf0,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[11]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(a_, b_)); st4m<2>(s.vf[7], r_); }  // 003619fc vaddx.y vf7,vf0,vf11
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 00361a00 vmulax.xyz ACC,vf5,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.acc, r_); }  // 00361a04 vmadday.xyz ACC,vf6,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.vf[1], r_); }  // 00361a08 vmaddz.xyz vf1,vf7,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 00361a0c vmulax.xyz ACC,vf5,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.acc, r_); }  // 00361a10 vmadday.xyz ACC,vf6,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.vf[2], r_); }  // 00361a14 vmaddz.xyz vf2,vf7,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[3]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 00361a18 vmulax.xyz ACC,vf5,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[3]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.acc, r_); }  // 00361a1c vmadday.xyz ACC,vf6,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[3]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.vf[3], r_); }  // 00361a20 vmaddz.xyz vf3,vf7,vf3
    ;  // 00361a24 nop 
L_00361a28:;
    I_LQC2(c, 12, 31, 15920);  // 00361a28 lqc2 vf12,0x3e30(ra)
    ;  // 00361a2c nop 
    ;  // 00361a30 j 0x003617b0 /00361a34 nop
    goto L_003617b0;
L_00361a38:;
    I_SRL(c, 5, 5, 7);  // 00361a38 srl a1,a1,0x7
    I_SB(c, 6, 22, 31);  // 00361a3c sb a2,0x1f(s6)
    I_SLTI(c, 5, 5, 1);  // 00361a40 slti a1,a1,0x1
    I_SLL(c, 6, 6, 1);  // 00361a44 sll a2,a2,0x1
    I_LW(c, 1, 31, 16272);  // 00361a48 lw at,0x3f90(ra)
    I_ADD(c, 6, 6, 16);  // 00361a4c add a2,a2,s0
    I_LHU(c, 6, 6, 36);  // 00361a50 lhu a2,0x24(a2)
    I_SLL(c, 5, 5, 15);  // 00361a54 sll a1,a1,0xf
    I_ADDI(c, 2, 31, 8190);  // 00361a58 addi v0,ra,0x1ffe
    I_OR(c, 5, 5, 25);  // 00361a5c or a1,a1,t9
    br = B_EQ(c, 1, 2);  // 00361a60 beq at,v0,0x00361780 /00361a64 sh a2,0x16(s6)
    I_SH(c, 6, 22, 22);
    if (br) { goto L_00361780; }
    I_SH(c, 5, 1, 0);  // 00361a68 sh a1,0x0(at)
    I_ADDI(c, 2, 1, 2);  // 00361a6c addi v0,at,0x2
    I_SW(c, 2, 31, 16272);  // 00361a70 j 0x00361780 /00361a74 sw v0,0x3f90(ra)
    goto L_00361780;
L_00361a78:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[9], r_); }  // 00361a78 vmulw.xyzw vf9,vf1,vf0
    ;  // 00361a7c nop 
    I_LQC2(c, 4, 15, 48);  // 00361a80 lqc2 vf4,0x30(t7)
    I_LQC2(c, 1, 15, 0);  // 00361a84 lqc2 vf1,0x0(t7)
    I_LQC2(c, 2, 15, 16);  // 00361a88 lqc2 vf2,0x10(t7)
    I_LQC2(c, 3, 15, 32);  // 00361a8c lqc2 vf3,0x20(t7)
    I_LQC2(c, 5, 16, 128);  // 00361a90 lqc2 vf5,0x80(s0)
    I_LQC2(c, 6, 16, 144);  // 00361a94 lqc2 vf6,0x90(s0)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[1], r_); }  // 00361a98 vmulw.xyz vf1,vf1,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[2], r_); }  // 00361a9c vmulw.xyz vf2,vf2,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[3], r_); }  // 00361aa0 vmulw.xyz vf3,vf3,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(ld4(s.vf[24])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[4], r_); }  // 00361aa4 vsub.xyz vf4,vf4,vf24
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[12])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 00361aa8 vmulax.xyzw ACC,vf12,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[13])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 00361aac vmadday.xyzw ACC,vf13,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[14])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[1], r_); }  // 00361ab0 vmaddz.xyzw vf1,vf14,vf1
    ;  // 00361ab4 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[24]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[4], r_); }  // 00361ab8 vmulw.xyz vf4,vf4,vf24
    ;  // 00361abc nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[12])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 00361ac0 vmulax.xyzw ACC,vf12,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[13])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 00361ac4 vmadday.xyzw ACC,vf13,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[14])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[2], r_); }  // 00361ac8 vmaddz.xyzw vf2,vf14,vf2
    I_LQC2(c, 7, 16, 160);  // 00361acc lqc2 vf7,0xa0(s0)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[12])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[3]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 00361ad0 vmulax.xyzw ACC,vf12,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[13])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[3]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 00361ad4 vmadday.xyzw ACC,vf13,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[14])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[3]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[3], r_); }  // 00361ad8 vmaddz.xyzw vf3,vf14,vf3
    I_LQC2(c, 8, 16, 176);  // 00361adc lqc2 vf8,0xb0(s0)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[12])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 00361ae0 vmulax.xyzw ACC,vf12,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[13])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 00361ae4 vmadday.xyzw ACC,vf13,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[14])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 00361ae8 vmaddaz.xyzw ACC,vf14,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[15])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[4], r_); }  // 00361aec vmaddw.xyzw vf4,vf15,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[5]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 00361af0 vmulax.xyzw ACC,vf1,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[5]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 00361af4 vmadday.xyzw ACC,vf2,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[5]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 00361af8 vmaddaz.xyzw ACC,vf3,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[5], r_); }  // 00361afc vmaddw.xyzw vf5,vf4,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[6]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 00361b00 vmulax.xyzw ACC,vf1,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[6]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 00361b04 vmadday.xyzw ACC,vf2,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[6]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 00361b08 vmaddaz.xyzw ACC,vf3,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[6], r_); }  // 00361b0c vmaddw.xyzw vf6,vf4,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; clip(s, s.vf[5].u[0], s.vf[5].u[1], s.vf[5].u[2], s.vf[5].u[3]); }  // 00361b10 vclipw.xyz vf5,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 00361b14 vmulax.xyzw ACC,vf1,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 00361b18 vmadday.xyzw ACC,vf2,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 00361b1c vmaddaz.xyzw ACC,vf3,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[7], r_); }  // 00361b20 vmaddw.xyzw vf7,vf4,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; clip(s, s.vf[6].u[0], s.vf[6].u[1], s.vf[6].u[2], s.vf[6].u[3]); }  // 00361b24 vclipw.xyz vf6,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[8]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 00361b28 vmulax.xyzw ACC,vf1,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[8]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 00361b2c vmadday.xyzw ACC,vf2,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[8]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 00361b30 vmaddaz.xyzw ACC,vf3,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[8], r_); }  // 00361b34 vmaddw.xyzw vf8,vf4,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; clip(s, s.vf[7].u[0], s.vf[7].u[1], s.vf[7].u[2], s.vf[7].u[3]); }  // 00361b38 vclipw.xyz vf7,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(ld4(s.vf[21])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.vf[5], r_); }  // 00361b3c vmul.xy vf5,vf5,vf21
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(ld4(s.vf[21])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.vf[6], r_); }  // 00361b40 vmul.xy vf6,vf6,vf21
    { VUState& s = rc::vu0_sync(); using namespace vun; clip(s, s.vf[8].u[0], s.vf[8].u[1], s.vf[8].u[2], s.vf[8].u[3]); }  // 00361b44 vclipw.xyz vf8,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(ld4(s.vf[21])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.vf[7], r_); }  // 00361b48 vmul.xy vf7,vf7,vf21
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(ld4(s.vf[21])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.vf[8], r_); }  // 00361b4c vmul.xy vf8,vf8,vf21
    I_LQC2(c, 10, 16, 192);  // 00361b50 lqc2 vf10,0xc0(s0)
    I_LQC2(c, 11, 16, 208);  // 00361b54 lqc2 vf11,0xd0(s0)
    rc::cop2(c, 0x48419000u);  // 00361b58 cfc2 at,vc2
    { VUState& s = rc::vu0_sync(); using namespace vun; clip(s, s.vf[5].u[0], s.vf[5].u[1], s.vf[5].u[2], s.vf[5].u[3]); }  // 00361b5c vclipw.xyz vf5,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; clip(s, s.vf[6].u[0], s.vf[6].u[1], s.vf[6].u[2], s.vf[6].u[3]); }  // 00361b60 vclipw.xyz vf6,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; clip(s, s.vf[7].u[0], s.vf[7].u[1], s.vf[7].u[2], s.vf[7].u[3]); }  // 00361b64 vclipw.xyz vf7,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; clip(s, s.vf[8].u[0], s.vf[8].u[1], s.vf[8].u[2], s.vf[8].u[3]); }  // 00361b68 vclipw.xyz vf8,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[10]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 00361b6c vmulax.xyzw ACC,vf1,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[10]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 00361b70 vmadday.xyzw ACC,vf2,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[10]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 00361b74 vmaddaz.xyzw ACC,vf3,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[5], r_); }  // 00361b78 vmaddw.xyzw vf5,vf4,vf0
    rc::cop2(c, 0x48439000u);  // 00361b7c cfc2 v1,vc2
    I_LQC2(c, 7, 16, 224);  // 00361b80 lqc2 vf7,0xe0(s0)
    I_LQC2(c, 8, 16, 240);  // 00361b84 lqc2 vf8,0xf0(s0)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[11]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 00361b88 vmulax.xyzw ACC,vf1,vf11
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[11]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 00361b8c vmadday.xyzw ACC,vf2,vf11
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[11]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 00361b90 vmaddaz.xyzw ACC,vf3,vf11
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[6], r_); }  // 00361b94 vmaddw.xyzw vf6,vf4,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; clip(s, s.vf[5].u[0], s.vf[5].u[1], s.vf[5].u[2], s.vf[5].u[3]); }  // 00361b98 vclipw.xyz vf5,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 00361b9c vmulax.xyzw ACC,vf1,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 00361ba0 vmadday.xyzw ACC,vf2,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 00361ba4 vmaddaz.xyzw ACC,vf3,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[7], r_); }  // 00361ba8 vmaddw.xyzw vf7,vf4,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; clip(s, s.vf[6].u[0], s.vf[6].u[1], s.vf[6].u[2], s.vf[6].u[3]); }  // 00361bac vclipw.xyz vf6,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[8]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 00361bb0 vmulax.xyzw ACC,vf1,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[8]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 00361bb4 vmadday.xyzw ACC,vf2,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[8]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 00361bb8 vmaddaz.xyzw ACC,vf3,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[8], r_); }  // 00361bbc vmaddw.xyzw vf8,vf4,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; clip(s, s.vf[7].u[0], s.vf[7].u[1], s.vf[7].u[2], s.vf[7].u[3]); }  // 00361bc0 vclipw.xyz vf7,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(ld4(s.vf[21])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.vf[5], r_); }  // 00361bc4 vmul.xy vf5,vf5,vf21
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(ld4(s.vf[21])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.vf[6], r_); }  // 00361bc8 vmul.xy vf6,vf6,vf21
    { VUState& s = rc::vu0_sync(); using namespace vun; clip(s, s.vf[8].u[0], s.vf[8].u[1], s.vf[8].u[2], s.vf[8].u[3]); }  // 00361bcc vclipw.xyz vf8,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(ld4(s.vf[21])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.vf[7], r_); }  // 00361bd0 vmul.xy vf7,vf7,vf21
    I_SRL(c, 5, 1, 6);  // 00361bd4 srl a1,at,0x6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(ld4(s.vf[21])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.vf[8], r_); }  // 00361bd8 vmul.xy vf8,vf8,vf21
    I_SRL(c, 6, 1, 12);  // 00361bdc srl a2,at,0xc
    I_SRL(c, 7, 1, 18);  // 00361be0 srl a3,at,0x12
    I_AND(c, 1, 1, 5);  // 00361be4 and at,at,a1
    I_AND(c, 6, 6, 7);  // 00361be8 and a2,a2,a3
    ;  // 00361bec nop 
    rc::cop2(c, 0x48429000u);  // 00361bf0 cfc2 v0,vc2
    I_AND(c, 1, 1, 6);  // 00361bf4 and at,at,a2
    { VUState& s = rc::vu0_sync(); using namespace vun; clip(s, s.vf[5].u[0], s.vf[5].u[1], s.vf[5].u[2], s.vf[5].u[3]); }  // 00361bf8 vclipw.xyz vf5,vf5
    ;  // 00361bfc nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; clip(s, s.vf[6].u[0], s.vf[6].u[1], s.vf[6].u[2], s.vf[6].u[3]); }  // 00361c00 vclipw.xyz vf6,vf6
    I_SRL(c, 5, 2, 6);  // 00361c04 srl a1,v0,0x6
    { VUState& s = rc::vu0_sync(); using namespace vun; clip(s, s.vf[7].u[0], s.vf[7].u[1], s.vf[7].u[2], s.vf[7].u[3]); }  // 00361c08 vclipw.xyz vf7,vf7
    I_SRL(c, 6, 2, 12);  // 00361c0c srl a2,v0,0xc
    { VUState& s = rc::vu0_sync(); using namespace vun; clip(s, s.vf[8].u[0], s.vf[8].u[1], s.vf[8].u[2], s.vf[8].u[3]); }  // 00361c10 vclipw.xyz vf8,vf8
    I_SRL(c, 7, 2, 18);  // 00361c14 srl a3,v0,0x12
    I_AND(c, 2, 2, 5);  // 00361c18 and v0,v0,a1
    I_AND(c, 6, 6, 7);  // 00361c1c and a2,a2,a3
    I_AND(c, 2, 2, 6);  // 00361c20 and v0,v0,a2
    ;  // 00361c24 nop 
    I_AND(c, 1, 1, 2);  // 00361c28 and at,at,v0
    ;  // 00361c2c nop 
    I_ANDI(c, 1, 1, 0x3fu);  // 00361c30 andi at,at,0x3f
    ;  // 00361c34 nop 
    br = B_NE(c, 1, 0);  // 00361c38 bne at,zero,0x003614a0 /00361c3c cfc2 a0,vc2
    rc::cop2(c, 0x48449000u);
    if (br) { goto L_003614a0; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[9])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[1], r_); }  // 00361c40 vmulw.xyzw vf1,vf9,vf0
    I_OR(c, 3, 3, 4);  // 00361c44 or v1,v1,a0
    I_SLTI(c, 14, 3, 1);  // 00361c48 j 0x003615b8 /00361c4c slti t6,v1,0x1
    // Keep Chain B independent, but preserve the game's cull decision: any non-zero
    // clip flag (including top/bottom and left/right only) belongs to list B so its
    // clip-space program handles the boundary. The MRP must not promote side-only
    // cases to Chain A. Retain only the bounded-list fallback to avoid writing past
    // Chain B's 64-entry scratchpad list.
    if (mrp::world_native_on() && mrp::world_state_check() == 0 && mrp::world_sides_on() &&
        rd<uint32_t>(0x70003f98u) == 0x70003c00u)
        c.set32(14, 1);
    goto L_003615b8;
L_00361c50:;
    I_LW(c, 18, 18, 4);  // 00361c50 lw s2,0x4(s2)
    I_ADDI(c, 21, 21, -8);  // 00361c54 addi s5,s5,-0x8
    I_LW(c, 3, 16, 0);  // 00361c58 lw v1,0x0(s0)
    ;  // 00361c5c nop 
    I_LBU(c, 4, 16, 12);  // 00361c60 lbu a0,0xc(s0)
    ;  // 00361c64 nop 
    I_SQC2(c, 3, 29, 80);  // 00361c68 j 0x00361cc8 /00361c6c sqc2 vf3,0x50(sp)
    goto L_00361cc8;
L_00361c70:;
    I_LW(c, 18, 18, 4);  // 00361c70 lw s2,0x4(s2)
    I_ADDI(c, 21, 21, -8);  // 00361c74 addi s5,s5,-0x8
    I_LW(c, 3, 16, 0);  // 00361c78 lw v1,0x0(s0)
    ;  // 00361c7c nop 
    I_LBU(c, 4, 16, 12);  // 00361c80 lbu a0,0xc(s0)
    ;  // 00361c84 nop 
    I_SQC2(c, 3, 29, 64);  // 00361c88 j 0x00361cc8 /00361c8c sqc2 vf3,0x40(sp)
    goto L_00361cc8;
L_00361c90:;
    I_LW(c, 19, 19, 4);  // 00361c90 lw s3,0x4(s3)
    I_ADDI(c, 21, 21, -8);  // 00361c94 addi s5,s5,-0x8
    I_LW(c, 3, 16, 4);  // 00361c98 lw v1,0x4(s0)
    ;  // 00361c9c nop 
    I_LBU(c, 4, 16, 13);  // 00361ca0 lbu a0,0xd(s0)
    ;  // 00361ca4 nop 
    I_SQC2(c, 3, 29, 64);  // 00361ca8 j 0x00361cc8 /00361cac sqc2 vf3,0x40(sp)
    goto L_00361cc8;
L_00361cb0:;
    I_LW(c, 20, 20, 4);  // 00361cb0 lw s4,0x4(s4)
    I_ADDI(c, 21, 21, -8);  // 00361cb4 addi s5,s5,-0x8
    I_LW(c, 3, 16, 8);  // 00361cb8 lw v1,0x8(s0)
    ;  // 00361cbc nop 
    I_LBU(c, 4, 16, 14);  // 00361cc0 lbu a0,0xe(s0)
    ;  // 00361cc4 nop 
L_00361cc8:;
    I_LW(c, 1, 31, 16280);  // 00361cc8 lw at,0x3f98(ra)
    I_ADDI(c, 2, 31, 15360);  // 00361ccc addi v0,ra,0x3c00
    br = B_EQ(c, 1, 2);  // 00361cd0 beq at,v0,0x00361778 /00361cd4 lw v0,0x1c(s0)
    if (br) ++g_tie_dropped[2];  // (host: the full list, counted)
    I_LW(c, 2, 16, 28);
    if (br) { goto L_00361778; }
    I_SW(c, 3, 1, 8);  // 00361cd8 sw v1,0x8(at)
    I_ADDI(c, 11, 11, 1);  // 00361cdc addi t3,t3,0x1
    I_SW(c, 4, 1, 12);  // 00361ce0 sw a0,0xc(at)
    ;  // 00361ce4 nop 
    I_LW(c, 3, 21, 0);  // 00361ce8 lw v1,0x0(s5)
    ;  // 00361cec nop 
    I_SW(c, 2, 1, 4);  // 00361cf0 sw v0,0x4(at)
    ;  // 00361cf4 nop 
    I_SW(c, 3, 1, 0);  // 00361cf8 sw v1,0x0(at)
    I_ADDI(c, 1, 1, 16);  // 00361cfc addi at,at,0x10
    I_SW(c, 1, 31, 16280);  // 00361d00 j 0x00361778 /00361d04 sw at,0x3f98(ra)
    goto L_00361778;
L_00361d08:;
    I_LQC2(c, 5, 31, 16192);  // 00361d08 lqc2 vf5,0x3f40(ra)
    I_LQC2(c, 6, 31, 16208);  // 00361d0c lqc2 vf6,0x3f50(ra)
    I_LQC2(c, 7, 31, 16224);  // 00361d10 lqc2 vf7,0x3f60(ra)
    I_LQC2(c, 8, 31, 16240);  // 00361d14 lqc2 vf8,0x3f70(ra)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 00361d18 vmulax.xyzw ACC,vf5,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 00361d1c vmadday.xyzw ACC,vf6,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[1], r_); }  // 00361d20 vmaddz.xyzw vf1,vf7,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[24]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[4], r_); }  // 00361d24 vmulw.xyz vf4,vf4,vf24
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 00361d28 vmulax.xyzw ACC,vf5,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 00361d2c vmadday.xyzw ACC,vf6,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[2], r_); }  // 00361d30 vmaddz.xyzw vf2,vf7,vf2
    ;  // 00361d34 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[3]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 00361d38 vmulax.xyzw ACC,vf5,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[3]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 00361d3c vmadday.xyzw ACC,vf6,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[3]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[3], r_); }  // 00361d40 vmaddz.xyzw vf3,vf7,vf3
    ;  // 00361d44 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 00361d48 vmulax.xyzw ACC,vf5,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 00361d4c vmadday.xyzw ACC,vf6,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 00361d50 vmaddaz.xyzw ACC,vf7,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[4], r_); }  // 00361d54 vmaddw.xyzw vf4,vf8,vf0
    ;  // 00361d58 j 0x003617f8 /00361d5c nop
    goto L_003617f8;
L_00361d60:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = ftoi(s.vf[17].u[0], 1.0f); s.vf[17].u[0] = r0; }  // 00361d60 vftoi0.x vf17,vf17
    I_LW(c, 1, 31, 16284);  // 00361d64 lw at,0x3f9c(ra)
    I_LW(c, 2, 31, 16268);  // 00361d68 lw v0,0x3f8c(ra)
    I_ADDI(c, 3, 21, -4096);  // 00361d6c addi v1,s5,-0x1000
    I_LW(c, 4, 31, 16288);  // 00361d70 lw a0,0x3fa0(ra)
    I_ANDI(c, 3, 3, 0xfffu);  // 00361d74 andi v1,v1,0xfff
    I_SQ(c, 0, 1, 0);  // 00361d78 sq zero,0x0(at)
    I_ADDI(c, 5, 1, 16);  // 00361d7c addi a1,at,0x10
    I_SW(c, 5, 31, 16284);  // 00361d80 sw a1,0x3f9c(ra)
    ;  // 00361d84 nop 
    { const VUState& s = rc::vu0_xfer(false); c.gpr[5].lo = (static_cast<uint64_t>(s.vf[17].u[1]) << 32) | s.vf[17].u[0]; c.gpr[5].hi = (static_cast<uint64_t>(s.vf[17].u[3]) << 32) | s.vf[17].u[2]; }  // 00361d88 qmfc2 a1,vf17
    ;  // 00361d8c nop 
    I_SW(c, 5, 4, 0);  // 00361d90 sw a1,0x0(a0)
    I_ADDI(c, 4, 4, 4);  // 00361d94 addi a0,a0,0x4
    I_SW(c, 4, 31, 16288);  // 00361d98 sw a0,0x3fa0(ra)
    I_ADDI(c, 5, 2, -8192);  // 00361d9c addi a1,v0,-0x2000
    br = B_EQ(c, 3, 0);  // 00361da0 beq v1,zero,0x00361430 /00361da4 sw s0,0x0(at)
    I_SW(c, 16, 1, 0);
    if (br) { goto L_00361430; }
    I_ANDI(c, 5, 5, 0xfffu);  // 00361da8 andi a1,a1,0xfff
    I_SB(c, 11, 1, 15);  // 00361dac sb t3,0xf(at)
    I_SH(c, 5, 1, 8);  // 00361db0 sh a1,0x8(at)
    ;  // 00361db4 nop 
    br = B_EQ(c, 18, 0);  // 00361db8 beq s2,zero,0x00361de8 /00361dbc move v1,zero
    I_DADDU(c, 3, 0, 0);
    if (br) { goto L_00361de8; }
L_00361dc0:;
    I_LW(c, 4, 18, 0);  // 00361dc0 lw a0,0x0(s2)
    ;  // 00361dc4 nop 
    I_LW(c, 18, 18, 4);  // 00361dc8 lw s2,0x4(s2)
    ;  // 00361dcc nop 
    I_SW(c, 4, 2, 0);  // 00361dd0 sw a0,0x0(v0)
    I_ADDI(c, 2, 2, 4);  // 00361dd4 addi v0,v0,0x4
    br = B_NE(c, 18, 0);  // 00361dd8 bne s2,zero,0x00361dc0 /00361ddc addi v1,v1,0x1
    I_ADDI(c, 3, 3, 1);
    if (br) { goto L_00361dc0; }
    I_SB(c, 3, 1, 12);  // 00361de0 sb v1,0xc(at)
    ;  // 00361de4 nop 
L_00361de8:;
    br = B_EQ(c, 19, 0);  // 00361de8 beq s3,zero,0x00361e18 /00361dec move v1,zero
    I_DADDU(c, 3, 0, 0);
    if (br) { goto L_00361e18; }
L_00361df0:;
    I_LW(c, 4, 19, 0);  // 00361df0 lw a0,0x0(s3)
    ;  // 00361df4 nop 
    I_LW(c, 19, 19, 4);  // 00361df8 lw s3,0x4(s3)
    ;  // 00361dfc nop 
    I_SW(c, 4, 2, 0);  // 00361e00 sw a0,0x0(v0)
    I_ADDI(c, 2, 2, 4);  // 00361e04 addi v0,v0,0x4
    br = B_NE(c, 19, 0);  // 00361e08 bne s3,zero,0x00361df0 /00361e0c addi v1,v1,0x1
    I_ADDI(c, 3, 3, 1);
    if (br) { goto L_00361df0; }
    I_SB(c, 3, 1, 13);  // 00361e10 sb v1,0xd(at)
    ;  // 00361e14 nop 
L_00361e18:;
    br = B_EQ(c, 20, 0);  // 00361e18 beq s4,zero,0x00361e48 /00361e1c move v1,zero
    I_DADDU(c, 3, 0, 0);
    if (br) { goto L_00361e48; }
L_00361e20:;
    I_LW(c, 4, 20, 0);  // 00361e20 lw a0,0x0(s4)
    ;  // 00361e24 nop 
    I_LW(c, 20, 20, 4);  // 00361e28 lw s4,0x4(s4)
    ;  // 00361e2c nop 
    I_SW(c, 4, 2, 0);  // 00361e30 sw a0,0x0(v0)
    I_ADDI(c, 2, 2, 4);  // 00361e34 addi v0,v0,0x4
    br = B_NE(c, 20, 0);  // 00361e38 bne s4,zero,0x00361e20 /00361e3c addi v1,v1,0x1
    I_ADDI(c, 3, 3, 1);
    if (br) { goto L_00361e20; }
    I_SB(c, 3, 1, 14);  // 00361e40 sb v1,0xe(at)
    ;  // 00361e44 nop 
L_00361e48:;
    I_SW(c, 2, 31, 16268);  // 00361e48 j 0x00361430 /00361e4c sw v0,0x3f8c(ra)
    goto L_00361430;
L_00361e50:;
    I_ADDI(c, 2, 31, 0);  // 00361e50 addi v0,ra,0x0
    I_LUI(c, 4, 0x1001u);  // 00361e54 lui a0,0x1001
    I_SUB(c, 1, 29, 2);  // 00361e58 sub at,sp,v0
    ;  // 00361e5c nop 
    I_SW(c, 2, 4, -12160);  // 00361e60 sw v0,-0x2f80(a0)
    I_SUB(c, 3, 30, 1);  // 00361e64 sub v1,s8,at
    I_SW(c, 3, 4, -12272);  // 00361e68 sw v1,-0x2ff0(a0)
    I_SRL(c, 3, 1, 4);  // 00361e6c srl v1,at,0x4
    br = B_EQ(c, 3, 0);  // 00361e70 beq v1,zero,0x00361e88 /00361e74 nop
    ;
    if (br) { goto L_00361e88; }
    I_SW(c, 3, 4, -12256);  // 00361e78 sw v1,-0x2fe0(a0)
    I_ORI(c, 3, 0, 0x100u);  // 00361e7c ori v1,zero,0x100
    setw(c, 31, F + 0xc90u);  // 00361e80 jal 0x00362048 /00361e84 sw v1,-0x3000(a0)
    I_SW(c, 3, 4, -12288);
    goto L_00362048;
L_00361e88:;
    I_ADDI(c, 1, 31, 14336);  // 00361e88 addi at,ra,0x3800
    I_LW(c, 2, 31, 16280);  // 00361e8c lw v0,0x3f98(ra)
    br = B_EQ(c, 1, 2);  // 00361e90 beq at,v0,0x00361ec0 /00361e94 lw v1,0x3f8c(ra)
    I_LW(c, 3, 31, 16268);
    if (br) { goto L_00361ec0; }
L_00361e98:;
    I_LW(c, 4, 1, 0);  // 00361e98 lw a0,0x0(at)
    ;  // 00361e9c nop 
    I_ADDI(c, 1, 1, 16);  // 00361ea0 addi at,at,0x10
    ;  // 00361ea4 nop 
    I_SW(c, 4, 3, 0);  // 00361ea8 sw a0,0x0(v1)
    ;  // 00361eac nop 
    br = B_NE(c, 1, 2);  // 00361eb0 bne at,v0,0x00361e98 /00361eb4 addi v1,v1,0x4
    I_ADDI(c, 3, 3, 4);
    if (br) { goto L_00361e98; }
    I_SW(c, 3, 31, 16268);  // 00361eb8 sw v1,0x3f8c(ra)
    ;  // 00361ebc nop 
L_00361ec0:;
    I_LW(c, 1, 31, 16292);  // 00361ec0 lw at,0x3fa4(ra)
    ;  // 00361ec4 nop 
    I_SQ(c, 0, 1, 0);  // 00361ec8 sq zero,0x0(at)
    I_LUI(c, 2, 0x2000u);  // 00361ecc lui v0,0x2000
    I_SW(c, 2, 1, 0);  // 00361ed0 sw v0,0x0(at)
    I_SW(c, 30, 1, 4);  // 00361ed4 sw s8,0x4(at)
    I_LW(c, 1, 31, 16284);  // 00361ed8 lw at,0x3f9c(ra)
    ;  // 00361edc nop 
    I_SQ(c, 0, 1, 0);  // 00361ee0 sq zero,0x0(at)
    ;  // 00361ee4 nop 
    I_SW(c, 30, 28, static_cast<int32_t>(G.packet_cursor - t.gp));  // 00361ee8 sw s8,0x3cd8(gp)
    ;  // 00361eec nop 
    I_LUI(c, 4, 0x1001u);  // 00361ef0 lui a0,0x1001
    I_ORI(c, 5, 0, 0x100u);  // 00361ef4 ori a1,zero,0x100
    I_LHU(c, 16, 31, 16268);  // 00361ef8 lhu s0,0x3f8c(ra)
    I_LHU(c, 17, 31, 16280);  // 00361efc lhu s1,0x3f98(ra)
    I_LHU(c, 18, 31, 16276);  // 00361f00 lhu s2,0x3f94(ra)
    I_LHU(c, 19, 31, 16272);  // 00361f04 lhu s3,0x3f90(ra)
    I_ADDI(c, 16, 16, -8192);  // 00361f08 addi s0,s0,-0x2000
    I_ADDI(c, 17, 17, -14336);  // 00361f0c addi s1,s1,-0x3800
    I_ADDI(c, 18, 18, -13312);  // 00361f10 addi s2,s2,-0x3400
    I_ADDI(c, 19, 19, -6144);  // 00361f14 addi s3,s3,-0x1800
    I_SW(c, 16, 28, static_cast<int32_t>(G.tie_list_a_n - t.gp));  // 00361f18 sw s0,0x3bfc(gp)
    I_SW(c, 17, 28, static_cast<int32_t>(G.tie_list_b_n - t.gp));  // 00361f1c sw s1,0x3c08(gp)
    I_SW(c, 18, 28, static_cast<int32_t>(G.tie_list_light_n - t.gp));  // 00361f20 sw s2,0x3c0c(gp)
    I_SW(c, 19, 28, static_cast<int32_t>(G.tie_list_c_n - t.gp));  // 00361f24 sw s3,0x3c00(gp)
    I_ADDI(c, 1, 31, 2048);  // 00361f28 addi at,ra,0x800
    c.set32(2, static_cast<int32_t>(hi(G.tie_class_marks)));  // 00361f2c lui v0,0x23
    I_ADDIU(c, 2, 2, lo(G.tie_class_marks));  // 00361f30 addiu v0,v0,-0x5700
    I_ADDI(c, 3, 0, 128);  // 00361f34 addi v1,zero,0x80
    I_SW(c, 1, 4, -12160);  // 00361f38 sw at,-0x2f80(a0)
    I_SW(c, 2, 4, -12272);  // 00361f3c sw v0,-0x2ff0(a0)
    I_SW(c, 3, 4, -12256);  // 00361f40 sw v1,-0x2fe0(a0)
    I_SW(c, 5, 4, -12288);  // 00361f44 sw a1,-0x3000(a0)
    setw(c, 31, F + 0xd58u);  // 00361f48 jal 0x00362048 /00361f4c nop
    ;
    goto L_00362048;
L_00361f50:;
    I_ADDI(c, 1, 31, 8192);  // 00361f50 addi at,ra,0x2000
    c.set32(2, static_cast<int32_t>(hi(G.tie_list_a)));  // 00361f54 lui v0,0x23
    I_ADDIU(c, 2, 2, lo(G.tie_list_a));  // 00361f58 addiu v0,v0,-0x6f00
    I_ADDI(c, 16, 16, 12);  // 00361f5c addi s0,s0,0xc
    I_SW(c, 1, 4, -12160);  // 00361f60 sw at,-0x2f80(a0)
    I_SRL(c, 16, 16, 4);  // 00361f64 srl s0,s0,0x4
    br = B_EQ(c, 16, 0);  // 00361f68 beq s0,zero,0x00361f80 /00361f6c sw v0,-0x2ff0(a0)
    I_SW(c, 2, 4, -12272);
    if (br) { goto L_00361f80; }
    I_SW(c, 16, 4, -12256);  // 00361f70 sw s0,-0x2fe0(a0)
    I_SW(c, 5, 4, -12288);  // 00361f74 sw a1,-0x3000(a0)
    setw(c, 31, F + 0xd88u);  // 00361f78 jal 0x00362048 /00361f7c nop
    ;
    goto L_00362048;
L_00361f80:;
    I_ADDI(c, 1, 31, 14336);  // 00361f80 addi at,ra,0x3800
    c.set32(2, static_cast<int32_t>(hi(G.tie_list_b)));  // 00361f84 lui v0,0x23
    I_ADDIU(c, 2, 2, lo(G.tie_list_b));  // 00361f88 addiu v0,v0,-0x4f00
    I_SRL(c, 3, 17, 4);  // 00361f8c srl v1,s1,0x4
    br = B_EQ(c, 3, 0);  // 00361f90 beq v1,zero,0x00361fb0 /00361f94 sw at,-0x2f80(a0)
    I_SW(c, 1, 4, -12160);
    if (br) { goto L_00361fb0; }
    I_SW(c, 2, 4, -12272);  // 00361f98 sw v0,-0x2ff0(a0)
    ;  // 00361f9c nop 
    I_SW(c, 3, 4, -12256);  // 00361fa0 sw v1,-0x2fe0(a0)
    I_SW(c, 5, 4, -12288);  // 00361fa4 sw a1,-0x3000(a0)
    setw(c, 31, F + 0xdb8u);  // 00361fa8 jal 0x00362048 /00361fac nop
    ;
    goto L_00362048;
L_00361fb0:;
    I_ADDI(c, 1, 31, 13312);  // 00361fb0 addi at,ra,0x3400
    c.set32(2, static_cast<int32_t>(hi(G.tie_list_light)));  // 00361fb4 lui v0,0x23
    I_ADDIU(c, 2, 2, lo(G.tie_list_light));  // 00361fb8 addiu v0,v0,-0x4b00
    I_ADDI(c, 3, 18, 14);  // 00361fbc addi v1,s2,0xe
    I_SW(c, 1, 4, -12160);  // 00361fc0 sw at,-0x2f80(a0)
    I_SRL(c, 3, 3, 4);  // 00361fc4 srl v1,v1,0x4
    br = B_EQ(c, 3, 0);  // 00361fc8 beq v1,zero,0x00361fe0 /00361fcc sw v0,-0x2ff0(a0)
    I_SW(c, 2, 4, -12272);
    if (br) { goto L_00361fe0; }
    I_SW(c, 3, 4, -12256);  // 00361fd0 sw v1,-0x2fe0(a0)
    I_SW(c, 5, 4, -12288);  // 00361fd4 sw a1,-0x3000(a0)
    setw(c, 31, F + 0xde8u);  // 00361fd8 jal 0x00362048 /00361fdc nop
    ;
    goto L_00362048;
L_00361fe0:;
    I_ADDI(c, 1, 31, 6144);  // 00361fe0 addi at,ra,0x1800
    c.set32(2, static_cast<int32_t>(hi(G.tie_list_c)));  // 00361fe4 lui v0,0x23
    I_ADDIU(c, 2, 2, lo(G.tie_list_c));  // 00361fe8 addiu v0,v0,-0x5f00
    I_ADDI(c, 3, 19, 14);  // 00361fec addi v1,s3,0xe
    I_SW(c, 1, 4, -12160);  // 00361ff0 sw at,-0x2f80(a0)
    I_SRL(c, 3, 3, 4);  // 00361ff4 srl v1,v1,0x4
    br = B_EQ(c, 3, 0);  // 00361ff8 beq v1,zero,0x00362010 /00361ffc sw v0,-0x2ff0(a0)
    I_SW(c, 2, 4, -12272);
    if (br) { goto L_00362010; }
    I_SW(c, 3, 4, -12256);  // 00362000 sw v1,-0x2fe0(a0)
    I_SW(c, 5, 4, -12288);  // 00362004 sw a1,-0x3000(a0)
    setw(c, 31, F + 0xe18u);  // 00362008 jal 0x00362048 /0036200c nop
    ;
    goto L_00362048;
L_00362010:;
    I_LUI(c, 1, 0x7000u);  // 00362010 lui at,0x7000
    I_LD(c, 31, 1, 16376);  // 00362014 ld ra,0x3ff8(at)
    I_LD(c, 30, 1, 16368);  // 00362018 ld s8,0x3ff0(at)
    I_LD(c, 29, 1, 16360);  // 0036201c ld sp,0x3fe8(at)
    I_LD(c, 23, 1, 16352);  // 00362020 ld s7,0x3fe0(at)
    I_LD(c, 22, 1, 16344);  // 00362024 ld s6,0x3fd8(at)
    I_LD(c, 21, 1, 16336);  // 00362028 ld s5,0x3fd0(at)
    I_LD(c, 20, 1, 16328);  // 0036202c ld s4,0x3fc8(at)
    I_LD(c, 19, 1, 16320);  // 00362030 ld s3,0x3fc0(at)
    I_LD(c, 18, 1, 16312);  // 00362034 ld s2,0x3fb8(at)
    I_LD(c, 17, 1, 16304);  // 00362038 ld s1,0x3fb0(at)
    I_LD(c, 16, 1, 16296);  // 0036203c ld s0,0x3fa8(at)
    { const uint32_t to = W(c, 31);  // 00362040 jr ra /00362044 nop
      ;
      switch (to - F) {
      case 0x6b0u: goto L_003618a8;
      case 0xc90u: goto L_00361e88;
      case 0xd58u: goto L_00361f50;
      case 0xd88u: goto L_00361f80;
      case 0xdb8u: goto L_00361fb0;
      case 0xde8u: goto L_00361fe0;
      case 0xe18u: goto L_00362010;
      default: return; } }
L_00362048:;
    I_LW(c, 1, 4, -12288);  // 00362048 lw at,-0x3000(a0)
    ;  // 0036204c nop 
    ;  // 00362050 nop 
    ;  // 00362054 nop 
    I_ANDI(c, 1, 1, 0x100u);  // 00362058 andi at,at,0x100
    ;  // 0036205c nop 
    br = B_NE(c, 1, 0);  // 00362060 bne at,zero,0x00362048 /00362064 nop
    ;
    if (br) { goto L_00362048; }
    { const uint32_t to = W(c, 31);  // 00362068 jr ra /0036206c lui ra,0x7000
      I_LUI(c, 31, 0x7000u);
      switch (to - F) {
      case 0x6b0u: goto L_003618a8;
      case 0xc90u: goto L_00361e88;
      case 0xd58u: goto L_00361f50;
      case 0xd88u: goto L_00361f80;
      case 0xdb8u: goto L_00361fb0;
      case 0xde8u: goto L_00361fe0;
      case 0xe18u: goto L_00362010;
      default: return; } }
    // (not reached: the last block jumps back or returns)
}

// The textures' upload packets (rac1's 0x297478; as world_shrub_texture_packets). a0 the first free GS word, v0 the
// next.
// orig: L1:0x003634e8 (L22 0x370b40, front 0x2f3300)
void world_tie_texture_packets(Ctx& c) {
    const ImageTable& t = image_row("world_tie_texture_packets");
    const ImageTable::Globals& G = t.g;
    (void)G;
    bool br = false; (void)br;
    I_LUI(c, 1, 0x7000u);  // 003634e8 lui at,0x7000
    c.set32(14, static_cast<int32_t>(hi(G.tie_class_dist)));  // 003634ec lui t6,0x23
    I_ADDIU(c, 14, 14, lo(G.tie_class_dist));  // 003634f0 addiu t6,t6,-0x1f00
    I_ADDI(c, 15, 1, 12288);  // 003634f4 addi t7,at,0x3000
    I_ADDI(c, 13, 1, 15872);  // 003634f8 addi t5,at,0x3e00
    c.set32(12, static_cast<int32_t>(hi(G.tie_end_classes)));  // 003634fc lui t4,0x23
    I_ADDIU(c, 12, 12, lo(G.tie_end_classes));  // 00363500 addiu t4,t4,-0x1d00
    ;  // 00363504 nop 
    I_LW(c, 10, 28, static_cast<int32_t>(G.tie_class_n - t.gp));  // 00363508 lw t2,0x3be0(gp)
    c.set32(11, static_cast<int32_t>(hi(G.tie_class_tex)));  // 0036350c lui t3,0x23
    I_ADDIU(c, 11, 11, lo(G.tie_class_tex));  // 00363510 addiu t3,t3,-0x1b00
    I_LW(c, 24, 28, static_cast<int32_t>(G.packet_cursor - t.gp));  // 00363514 lw t8,0x3cd8(gp)
    I_SRL(c, 25, 4, 8);  // 00363518 srl t9,a0,0x8
    I_LUI(c, 8, 0x7fffu);  // 0036351c lui t0,0x7fff
    I_ORI(c, 8, 8, 0xffffu);  // 00363520 ori t0,t0,0xffff
    I_ADDI(c, 9, 0, 0);  // 00363524 addi t1,zero,0x0
    I_ADDI(c, 1, 13, 0);  // 00363528 addi at,t5,0x0
    I_ADDI(c, 2, 13, 256);  // 0036352c addi v0,t5,0x100
L_00363530:;
    I_SQ(c, 0, 1, 0);  // 00363530 sq zero,0x0(at)
    I_SQ(c, 0, 1, 16);  // 00363534 sq zero,0x10(at)
    I_SQ(c, 0, 1, 32);  // 00363538 sq zero,0x20(at)
    ;  // 0036353c nop 
    I_SQ(c, 0, 1, 48);  // 00363540 sq zero,0x30(at)
    I_ADDI(c, 1, 1, 64);  // 00363544 addi at,at,0x40
    br = B_NE(c, 1, 2);  // 00363548 bne at,v0,0x00363530 /0036354c nop
    ;
    if (br) { goto L_00363530; }
L_00363550:;
    br = B_EQ(c, 9, 10);  // 00363550 beq t1,t2,0x003635c8 /00363554 addi t1,t1,0x1
    I_ADDI(c, 9, 9, 1);
    if (br) { goto L_003635c8; }
    I_LW(c, 1, 15, 0);  // 00363558 lw at,0x0(t7)
    I_ADDI(c, 15, 15, 4);  // 0036355c addi t7,t7,0x4
    I_LW(c, 2, 14, 0);  // 00363560 lw v0,0x0(t6)
    I_ADDI(c, 14, 14, 4);  // 00363564 addi t6,t6,0x4
    br = B_EQ(c, 1, 8);  // 00363568 beq at,t0,0x00363550 /0036356c addi t3,t3,0x10
    I_ADDI(c, 11, 11, 16);
    if (br) { goto L_00363550; }
    I_SLL(c, 3, 2, 1);  // 00363570 sll v1,v0,0x1
    I_ADDI(c, 4, 9, -1);  // 00363574 addi a0,t1,-0x1
    I_SUB(c, 3, 3, 1);  // 00363578 sub v1,v1,at
    I_SW(c, 4, 12, 0);  // 0036357c sw a0,0x0(t4)
    br = B_LEZ(c, 3);  // 00363580 blez v1,0x00363550 /00363584 sub v1,v0,at
    I_SUB(c, 3, 2, 1);
    if (br) { goto L_00363550; }
    br = B_LEZ(c, 3);  // 00363588 blez v1,0x00363598 /0036358c addi v1,zero,0x1
    I_ADDI(c, 3, 0, 1);
    if (br) { goto L_00363598; }
    I_ADDI(c, 3, 0, 3);  // 00363590 addi v1,zero,0x3
    ;  // 00363594 nop 
L_00363598:;
    I_ADDI(c, 12, 12, 4);  // 00363598 addi t4,t4,0x4
    ;  // 0036359c nop 
    I_ADDI(c, 1, 11, -16);  // 003635a0 addi at,t3,-0x10
    I_ADDI(c, 2, 0, 255);  // 003635a4 addi v0,zero,0xff
L_003635a8:;
    I_LBU(c, 4, 1, 0);  // 003635a8 lbu a0,0x0(at)
    I_ADDI(c, 1, 1, 1);  // 003635ac addi at,at,0x1
    br = B_EQ(c, 4, 2);  // 003635b0 beq a0,v0,0x00363550 /003635b4 add a0,a0,t5
    I_ADD(c, 4, 4, 13);
    if (br) { goto L_00363550; }
    I_LBU(c, 5, 4, 0);  // 003635b8 lbu a1,0x0(a0)
    I_OR(c, 5, 5, 3);  // 003635bc or a1,a1,v1
    I_SB(c, 5, 4, 0);  // 003635c0 j 0x003635a8 /003635c4 sb a1,0x0(a0)
    goto L_003635a8;
L_003635c8:;
    I_ADDI(c, 1, 0, -1);  // 003635c8 addi at,zero,-0x1
    I_SW(c, 1, 12, 0);  // 003635cc sw at,0x0(t4)
    I_LQ(c, 11, 28, static_cast<int32_t>(G.tex_tmpl - t.gp));  // 003635d0 lq t3,-0x25e0(gp)
    I_LQ(c, 12, 28, static_cast<int32_t>((G.tex_tmpl + 0x10) - t.gp));  // 003635d4 lq t4,-0x25d0(gp)
    I_LQ(c, 13, 28, static_cast<int32_t>((G.tex_tmpl + 0x20) - t.gp));  // 003635d8 lq t5,-0x25c0(gp)
    I_LQ(c, 14, 28, static_cast<int32_t>((G.tex_tmpl + 0x30) - t.gp));  // 003635dc lq t6,-0x25b0(gp)
    I_LQ(c, 15, 28, static_cast<int32_t>((G.tex_tmpl + 0x40) - t.gp));  // 003635e0 lq t7,-0x25a0(gp)
    c.set32(10, static_cast<int32_t>(hi(G.tie_tex_table)));  // 003635e4 lui t2,0x23
    I_ADDIU(c, 10, 10, lo(G.tie_tex_table));  // 003635e8 addiu t2,t2,-0x2300
    c.set32(7, static_cast<int32_t>(hi(G.tie_tex_info)));  // 003635ec lui a3,0x23
    I_ADDIU(c, 7, 7, lo(G.tie_tex_info));  // 003635f0 addiu a3,a3,-0x2700
    ;  // 003635f4 nop 
    I_LUI(c, 8, 0x7000u);  // 003635f8 lui t0,0x7000
    I_LW(c, 9, 28, static_cast<int32_t>(G.tie_tex_n - t.gp));  // 003635fc lw t1,0x3c20(gp)
    I_ADDI(c, 8, 8, 15872);  // 00363600 addi t0,t0,0x3e00
    I_ADD(c, 9, 9, 8);  // 00363604 add t1,t1,t0
L_00363608:;
    br = B_EQ(c, 8, 9);  // 00363608 beq t0,t1,0x00363788 /0036360c lbu at,0x0(t0)
    I_LBU(c, 1, 8, 0);
    if (br) { goto L_00363788; }
    I_ADDI(c, 8, 8, 1);  // 00363610 addi t0,t0,0x1
    I_LW(c, 4, 7, 0);  // 00363614 lw a0,0x0(a3)
    I_ADDI(c, 7, 7, 4);  // 00363618 addi a3,a3,0x4
    I_SW(c, 0, 10, 0);  // 0036361c sw zero,0x0(t2)
    br = B_EQ(c, 1, 0);  // 00363620 beq at,zero,0x00363608 /00363624 addi t2,t2,0x4
    I_ADDI(c, 10, 10, 4);
    if (br) { goto L_00363608; }
    I_ANDI(c, 2, 1, 0x2u);  // 00363628 andi v0,at,0x2
    ;  // 0036362c nop 
    I_SRL(c, 3, 4, 28);  // 00363630 srl v1,a0,0x1c
    I_SLL(c, 4, 4, 4);  // 00363634 sll a0,a0,0x4
    br = B_EQ(c, 2, 0);  // 00363638 beq v0,zero,0x003636d8 /0036363c srl a0,a0,0x4
    I_SRL(c, 4, 4, 4);
    if (br) { goto L_003636d8; }
    I_SQ(c, 11, 24, 0);  // 00363640 sq t3,0x0(t8)
    I_SQ(c, 12, 24, 16);  // 00363644 sq t4,0x10(t8)
    I_SQ(c, 13, 24, 32);  // 00363648 sq t5,0x20(t8)
    I_SQ(c, 14, 24, 48);  // 0036364c sq t6,0x30(t8)
    I_SQ(c, 0, 24, 64);  // 00363650 sq zero,0x40(t8)
    I_ADDI(c, 1, 0, 83);  // 00363654 addi at,zero,0x53
    I_SQ(c, 15, 24, 80);  // 00363658 sq t7,0x50(t8)
    I_SW(c, 1, 24, 72);  // 0036365c sw at,0x48(t8)
    I_SH(c, 25, 24, 36);  // 00363660 sh t9,0x24(t8)
    I_ADDI(c, 2, 3, -6);  // 00363664 addi v0,v1,-0x6
    br = B_LEZ(c, 2);  // 00363668 blez v0,0x00363678 /0036366c addi at,zero,0x1
    I_ADDI(c, 1, 0, 1);
    if (br) { goto L_00363678; }
    I_SLLV(c, 2, 1, 2);  // 00363670 sllv v0,at,v0
    I_SB(c, 2, 24, 38);  // 00363674 sb v0,0x26(t8)
L_00363678:;
    I_SLLV(c, 1, 1, 3);  // 00363678 sllv at,at,v1
    I_ADDI(c, 2, 0, 1);  // 0036367c addi v0,zero,0x1
    I_SW(c, 1, 24, 48);  // 00363680 sw at,0x30(t8)
    I_SLLV(c, 2, 2, 3);  // 00363684 sllv v0,v0,v1
    I_SW(c, 1, 24, 52);  // 00363688 sw at,0x34(t8)
    I_SLLV(c, 2, 2, 3);  // 0036368c sllv v0,v0,v1
    I_ORI(c, 1, 0, 0x8000u);  // 00363690 ori at,zero,0x8000
    I_SRL(c, 2, 2, 4);  // 00363694 srl v0,v0,0x4
    I_ADD(c, 1, 1, 2);  // 00363698 add at,at,v0
    I_SW(c, 1, 24, 80);  // 0036369c sw at,0x50(t8)
    I_LUI(c, 1, 0x3000u);  // 003636a0 lui at,0x3000
    I_SQ(c, 0, 24, 96);  // 003636a4 sq zero,0x60(t8)
    I_ADD(c, 1, 1, 2);  // 003636a8 add at,at,v0
    I_SW(c, 4, 24, 100);  // 003636ac sw a0,0x64(t8)
    I_SW(c, 1, 24, 96);  // 003636b0 sw at,0x60(t8)
    I_LUI(c, 1, 0x5000u);  // 003636b4 lui at,0x5000
    I_ADD(c, 1, 1, 2);  // 003636b8 add at,at,v0
    I_SRL(c, 2, 2, 4);  // 003636bc srl v0,v0,0x4
    I_SH(c, 25, 10, -4);  // 003636c0 sh t9,-0x4(t2)
    I_ADD(c, 25, 25, 2);  // 003636c4 add t9,t9,v0
    I_SW(c, 1, 24, 108);  // 003636c8 sw at,0x6c(t8)
    I_ADDI(c, 2, 25, -16379);  // 003636cc addi v0,t9,-0x3ffb
    br = B_GTZ(c, 2);  // 003636d0 bgtz v0,0x00363780 /003636d4 addi t8,t8,0x70
    I_ADDI(c, 24, 24, 112);
    if (br) { goto L_00363780; }
L_003636d8:;
    I_SQ(c, 11, 24, 0);  // 003636d8 sq t3,0x0(t8)
    I_SQ(c, 12, 24, 16);  // 003636dc sq t4,0x10(t8)
    I_SQ(c, 13, 24, 32);  // 003636e0 sq t5,0x20(t8)
    I_SQ(c, 14, 24, 48);  // 003636e4 sq t6,0x30(t8)
    I_SQ(c, 0, 24, 64);  // 003636e8 sq zero,0x40(t8)
    I_ADDI(c, 1, 0, 83);  // 003636ec addi at,zero,0x53
    I_SQ(c, 15, 24, 80);  // 003636f0 sq t7,0x50(t8)
    I_ADDI(c, 3, 3, -1);  // 003636f4 addi v1,v1,-0x1
    I_SW(c, 1, 24, 72);  // 003636f8 sw at,0x48(t8)
    ;  // 003636fc nop 
    I_SH(c, 25, 24, 36);  // 00363700 sh t9,0x24(t8)
    I_ADDI(c, 2, 3, -6);  // 00363704 addi v0,v1,-0x6
    br = B_LEZ(c, 2);  // 00363708 blez v0,0x00363718 /0036370c addi at,zero,0x1
    I_ADDI(c, 1, 0, 1);
    if (br) { goto L_00363718; }
    I_SLLV(c, 2, 1, 2);  // 00363710 sllv v0,at,v0
    I_SB(c, 2, 24, 38);  // 00363714 sb v0,0x26(t8)
L_00363718:;
    I_SLLV(c, 1, 1, 3);  // 00363718 sllv at,at,v1
    I_ADDI(c, 2, 0, 1);  // 0036371c addi v0,zero,0x1
    I_SW(c, 1, 24, 48);  // 00363720 sw at,0x30(t8)
    I_SLLV(c, 2, 2, 3);  // 00363724 sllv v0,v0,v1
    I_SW(c, 1, 24, 52);  // 00363728 sw at,0x34(t8)
    I_SLLV(c, 2, 2, 3);  // 0036372c sllv v0,v0,v1
    I_SLL(c, 1, 2, 2);  // 00363730 sll at,v0,0x2
    I_SRL(c, 2, 2, 4);  // 00363734 srl v0,v0,0x4
    I_ADD(c, 4, 4, 1);  // 00363738 add a0,a0,at
    I_ORI(c, 1, 0, 0x8000u);  // 0036373c ori at,zero,0x8000
    I_ADD(c, 1, 1, 2);  // 00363740 add at,at,v0
    I_SW(c, 1, 24, 80);  // 00363744 sw at,0x50(t8)
    I_LUI(c, 1, 0x3000u);  // 00363748 lui at,0x3000
    I_SQ(c, 0, 24, 96);  // 0036374c sq zero,0x60(t8)
    I_ADD(c, 1, 1, 2);  // 00363750 add at,at,v0
    I_SW(c, 4, 24, 100);  // 00363754 sw a0,0x64(t8)
    I_SW(c, 1, 24, 96);  // 00363758 sw at,0x60(t8)
    I_LUI(c, 1, 0x5000u);  // 0036375c lui at,0x5000
    I_ADD(c, 1, 1, 2);  // 00363760 add at,at,v0
    I_SRL(c, 2, 2, 4);  // 00363764 srl v0,v0,0x4
    I_SH(c, 25, 10, -2);  // 00363768 sh t9,-0x2(t2)
    I_ADD(c, 25, 25, 2);  // 0036376c add t9,t9,v0
    I_SW(c, 1, 24, 108);  // 00363770 sw at,0x6c(t8)
    I_ADDI(c, 2, 25, -16379);  // 00363774 addi v0,t9,-0x3ffb
    br = B_LEZ(c, 2);  // 00363778 blez v0,0x00363608 /0036377c addi t8,t8,0x70
    I_ADDI(c, 24, 24, 112);
    if (br) { goto L_00363608; }
L_00363780:;
    I_ADDI(c, 24, 24, -112);  // 00363780 addi t8,t8,-0x70
    ;  // 00363784 nop 
L_00363788:;
    I_SW(c, 24, 28, static_cast<int32_t>(G.packet_cursor - t.gp));  // 00363788 sw t8,0x3cd8(gp)
    ;  // 0036378c nop 
    I_SLL(c, 2, 25, 8);  // 00363790 jr ra /00363794 sll v0,t9,0x8
    return;
    // (not reached: the last block jumps back or returns)
}

// RC2's first stage (the header's comment): lists a and c in (toSPR), a byte per instance marked on the scratchpad's
// 0x1000, then the tree tie_tree walked over them, each instance's state kept. Its subroutines: the toSPR wait (L1
// 0x363ee0) and two over the scratchpad's halfwords (0x363f08, 0x364028).
// orig: L1:0x00363798 (L22 0x370df0, front 0x2f35b0)
void world_tie_stage_spr(Ctx& c) {
    const ImageTable& t = image_row("world_tie_stage_spr");
    const ImageTable::Globals& G = t.g;
    (void)G;
    const uint32_t F = t.f.world_tie_stage_spr;
    bool br = false; (void)br;
    I_PCPYLD(c, 16, 16, 0);  // 00363798 pcpyld s0,s0,zero
    I_PCPYLD(c, 17, 17, 0);  // 0036379c pcpyld s1,s1,zero
    I_PCPYLD(c, 18, 18, 0);  // 003637a0 pcpyld s2,s2,zero
    I_PCPYLD(c, 19, 19, 0);  // 003637a4 pcpyld s3,s3,zero
    I_PCPYLD(c, 20, 20, 0);  // 003637a8 pcpyld s4,s4,zero
    I_PCPYLD(c, 21, 21, 0);  // 003637ac pcpyld s5,s5,zero
    I_PCPYLD(c, 22, 22, 0);  // 003637b0 pcpyld s6,s6,zero
    I_PCPYLD(c, 23, 23, 0);  // 003637b4 pcpyld s7,s7,zero
    I_PCPYLD(c, 29, 29, 0);  // 003637b8 pcpyld sp,sp,zero
    I_PCPYLD(c, 30, 30, 0);  // 003637bc pcpyld s8,s8,zero
    I_PCPYLD(c, 31, 31, 0);  // 003637c0 pcpyld ra,ra,zero
    I_LUI(c, 30, 0x7000u);  // 003637c4 lui s8,0x7000
    I_LW(c, 29, 28, static_cast<int32_t>(G.tie_inst - t.gp));  // 003637c8 lw sp,0x3be4(gp)
    I_LW(c, 23, 28, static_cast<int32_t>(G.tie_tree_a - t.gp));  // 003637cc lw s7,0x3c10(gp)
    I_LW(c, 24, 28, static_cast<int32_t>(G.tie_tree_b - t.gp));  // 003637d0 lw t8,0x3c14(gp)
    I_LW(c, 25, 28, static_cast<int32_t>(G.tie_tree_n - t.gp));  // 003637d4 lw t9,0x3c18(gp)
    I_LUI(c, 4, 0x1001u);  // 003637d8 lui a0,0x1001
    I_ORI(c, 5, 0, 0x100u);  // 003637dc ori a1,zero,0x100
    I_LW(c, 3, 28, static_cast<int32_t>(G.tie_list_a_n - t.gp));  // 003637e0 lw v1,0x3bfc(gp)
    c.set32(2, static_cast<int32_t>(hi(G.tie_list_a)));  // 003637e4 lui v0,0x23
    I_ADDIU(c, 2, 2, lo(G.tie_list_a));  // 003637e8 addiu v0,v0,-0x6f00
    I_ADDI(c, 1, 30, 0);  // 003637ec addi at,s8,0x0
    I_ADDI(c, 3, 3, 12);  // 003637f0 addi v1,v1,0xc
    I_SW(c, 1, 4, -11136);  // 003637f4 sw at,-0x2b80(a0)
    I_SRL(c, 3, 3, 4);  // 003637f8 srl v1,v1,0x4
    I_SW(c, 2, 4, -11248);  // 003637fc sw v0,-0x2bf0(a0)
    br = B_EQ(c, 3, 0);  // 00363800 beq v1,zero,0x00363810 /00363804 sw v1,-0x2be0(a0)
    I_SW(c, 3, 4, -11232);
    if (br) { goto L_00363810; }
    setw(c, 31, F + 0x78u);  // 00363808 jal 0x00363ee0 /0036380c sw a1,-0x2c00(a0)
    I_SW(c, 5, 4, -11264);
    goto L_00363ee0;
L_00363810:;
    I_ADDI(c, 1, 30, 8192);  // 00363810 addi at,s8,0x2000
    c.set32(2, static_cast<int32_t>(hi(G.tie_tree)));  // 00363814 lui v0,0x23
    I_ADDIU(c, 2, 2, lo(G.tie_tree));  // 00363818 addiu v0,v0,-0x4700
    I_ADDI(c, 3, 25, 8);  // 0036381c addi v1,t9,0x8
    br = B_EQ(c, 25, 0);  // 00363820 beq t9,zero,0x003638a8 /00363824 sw at,-0x2b80(a0)
    I_SW(c, 1, 4, -11136);
    if (br) { goto L_003638a8; }
    I_SRL(c, 3, 3, 4);  // 00363828 srl v1,v1,0x4
    I_SW(c, 2, 4, -11248);  // 0036382c sw v0,-0x2bf0(a0)
    I_SW(c, 3, 4, -11232);  // 00363830 sw v1,-0x2be0(a0)
    I_SW(c, 5, 4, -11264);  // 00363834 sw a1,-0x2c00(a0)
    I_ADDI(c, 1, 30, 4096);  // 00363838 addi at,s8,0x1000
    I_ADDI(c, 2, 30, 8192);  // 0036383c addi v0,s8,0x2000
L_00363840:;
    I_SQ(c, 0, 1, 0);  // 00363840 sq zero,0x0(at)
    I_DADDU(c, 3, 1, 0);  // 00363844 move v1,at
    I_SQ(c, 0, 3, 16);  // 00363848 sq zero,0x10(v1)
    ;  // 0036384c nop 
    I_SQ(c, 0, 3, 32);  // 00363850 sq zero,0x20(v1)
    I_ADDI(c, 1, 1, 64);  // 00363854 addi at,at,0x40
    br = B_NE(c, 1, 2);  // 00363858 bne at,v0,0x00363840 /0036385c sq zero,0x30(v1)
    I_SQ(c, 0, 3, 48);
    if (br) { goto L_00363840; }
    I_ADDI(c, 1, 30, 0);  // 00363860 addi at,s8,0x0
    I_LW(c, 2, 28, static_cast<int32_t>(G.tie_list_a_n - t.gp));  // 00363864 lw v0,0x3bfc(gp)
    I_ADDI(c, 3, 30, 4096);  // 00363868 addi v1,s8,0x1000
    I_ADDI(c, 4, 0, 1);  // 0036386c addi a0,zero,0x1
    br = B_EQ(c, 2, 0);  // 00363870 beq v0,zero,0x003638a8 /00363874 add v0,v0,at
    I_ADD(c, 2, 2, 1);
    if (br) { goto L_003638a8; }
L_00363878:;
    I_LHU(c, 5, 1, 0);  // 00363878 lhu a1,0x0(at)
    ;  // 0036387c nop 
    I_LHU(c, 6, 1, 4);  // 00363880 lhu a2,0x4(at)
    ;  // 00363884 nop 
    I_ADDI(c, 1, 1, 4);  // 00363888 addi at,at,0x4
    I_ADD(c, 5, 5, 3);  // 0036388c add a1,a1,v1
    br = B_EQ(c, 1, 2);  // 00363890 beq at,v0,0x003638a8 /00363894 sb a0,0x0(a1)
    I_SB(c, 4, 5, 0);
    if (br) { goto L_003638a8; }
    I_ADDI(c, 1, 1, 4);  // 00363898 addi at,at,0x4
    I_ADD(c, 6, 6, 3);  // 0036389c add a2,a2,v1
    br = B_NE(c, 1, 2);  // 003638a0 bne at,v0,0x00363878 /003638a4 sb a0,0x0(a2)
    I_SB(c, 4, 6, 0);
    if (br) { goto L_00363878; }
L_003638a8:;
    I_LUI(c, 4, 0x1001u);  // 003638a8 lui a0,0x1001
    ;  // 003638ac nop 
    setw(c, 31, F + 0x120u);  // 003638b0 jal 0x00363ee0 /003638b4 ori a1,zero,0x100
    I_ORI(c, 5, 0, 0x100u);
    goto L_00363ee0;
L_003638b8:;
    I_LW(c, 3, 28, static_cast<int32_t>(G.tie_list_c_n - t.gp));  // 003638b8 lw v1,0x3c00(gp)
    c.set32(2, static_cast<int32_t>(hi(G.tie_list_c)));  // 003638bc lui v0,0x23
    I_ADDIU(c, 2, 2, lo(G.tie_list_c));  // 003638c0 addiu v0,v0,-0x5f00
    I_ADDI(c, 1, 30, 0);  // 003638c4 addi at,s8,0x0
    I_ADDI(c, 3, 3, 14);  // 003638c8 addi v1,v1,0xe
    I_SW(c, 1, 4, -11136);  // 003638cc sw at,-0x2b80(a0)
    I_SRL(c, 3, 3, 4);  // 003638d0 srl v1,v1,0x4
    I_SW(c, 2, 4, -11248);  // 003638d4 sw v0,-0x2bf0(a0)
    br = B_EQ(c, 3, 0);  // 003638d8 beq v1,zero,0x003638e8 /003638dc sw v1,-0x2be0(a0)
    I_SW(c, 3, 4, -11232);
    if (br) { goto L_003638e8; }
    setw(c, 31, F + 0x150u);  // 003638e0 jal 0x00363ee0 /003638e4 sw a1,-0x2c00(a0)
    I_SW(c, 5, 4, -11264);
    goto L_00363ee0;
L_003638e8:;
    br = B_EQ(c, 25, 0);  // 003638e8 beq t9,zero,0x00363b58 /003638ec nop
    ;
    if (br) { goto L_00363b58; }
    I_ADDI(c, 1, 30, 0);  // 003638f0 addi at,s8,0x0
    I_LW(c, 2, 28, static_cast<int32_t>(G.tie_list_c_n - t.gp));  // 003638f4 lw v0,0x3c00(gp)
    I_ADDI(c, 3, 30, 4096);  // 003638f8 addi v1,s8,0x1000
    I_ADD(c, 2, 2, 1);  // 003638fc add v0,v0,at
    I_LHU(c, 4, 1, 0);  // 00363900 lhu a0,0x0(at)
    ;  // 00363904 nop 
L_00363908:;
    br = B_EQ(c, 1, 2);  // 00363908 beq at,v0,0x00363930 /0036390c andi a1,a0,0x8000
    I_ANDI(c, 5, 4, 0x8000u);
    if (br) { goto L_00363930; }
    I_ANDI(c, 6, 4, 0x7fffu);  // 00363910 andi a2,a0,0x7fff
    I_ADDI(c, 1, 1, 2);  // 00363914 addi at,at,0x2
    I_LHU(c, 4, 1, 0);  // 00363918 lhu a0,0x0(at)
    I_ADD(c, 6, 6, 30);  // 0036391c add a2,a2,s8
    br = B_EQ(c, 5, 0);  // 00363920 beq a1,zero,0x00363908 /00363924 addi a1,zero,-0x1
    I_ADDI(c, 5, 0, -1);
    if (br) { goto L_00363908; }
    I_SB(c, 5, 6, 4096);  // 00363928 j 0x00363908 /0036392c sb a1,0x1000(a2)
    goto L_00363908;
L_00363930:;
    I_ADDI(c, 1, 30, 8192);  // 00363930 addi at,s8,0x2000
    I_ADD(c, 23, 23, 1);  // 00363934 add s7,s7,at
    I_ADD(c, 24, 24, 1);  // 00363938 add t8,t8,at
    I_ADD(c, 25, 25, 1);  // 0036393c add t9,t9,at
    I_DADDU(c, 1, 23, 0);  // 00363940 move at,s7
    ;  // 00363944 nop 
L_00363948:;
    I_LD(c, 2, 1, 0);  // 00363948 ld v0,0x0(at)
    ;  // 0036394c nop 
    ;  // 00363950 nop 
    ;  // 00363954 nop 
    I_DSRL32(c, 3, 2, 0);  // 00363958 dsrl32 v1,v0,0x0
    I_DSRL32(c, 7, 2, 22);  // 0036395c dsrl32 a3,v0,0x16
    I_ANDI(c, 3, 3, 0xfffu);  // 00363960 andi v1,v1,0xfff
    ;  // 00363964 nop 
    I_SLL(c, 4, 3, 5);  // 00363968 sll a0,v1,0x5
    I_ADD(c, 3, 3, 30);  // 0036396c add v1,v1,s8
    I_LB(c, 3, 3, 4096);  // 00363970 lb v1,0x1000(v1)
    I_ADD(c, 4, 4, 29);  // 00363974 add a0,a0,sp
    I_SLL(c, 7, 7, 3);  // 00363978 sll a3,a3,0x3
    ;  // 0036397c nop 
    br = B_LEZ(c, 3);  // 00363980 blez v1,0x00363998 /00363984 addi a3,a3,0x2000
    I_ADDI(c, 7, 7, 8192);
    if (br) { goto L_00363998; }
    br = B_EQ(c, 1, 24);  // 00363988 beq at,t8,0x00363b78 /0036398c nop
    ;
    if (br) { goto L_00363b78; }
    I_ADD(c, 1, 7, 30);  // 00363990 j 0x00363948 /00363994 add at,a3,s8
    goto L_00363948;
L_00363998:;
    br = B_LTZ(c, 3);  // 00363998 bltz v1,0x003639a8 /0036399c ori v1,zero,0xffff
    I_ORI(c, 3, 0, 0xffffu);
    if (br) { goto L_003639a8; }
    I_SB(c, 3, 4, 31);  // 003639a0 sb v1,0x1f(a0)
    ;  // 003639a4 nop 
L_003639a8:;
    br = B_EQ(c, 23, 24);  // 003639a8 beq s7,t8,0x00363b68 /003639ac sh v1,0x14(a0)
    I_SH(c, 3, 4, 20);
    if (br) { goto L_00363b68; }
    br = B_NE(c, 1, 23);  // 003639b0 bne at,s7,0x003639c8 /003639b4 dsrl32 v1,v0,0x16
    I_DSRL32(c, 3, 2, 22);
    if (br) { goto L_003639c8; }
    I_SLL(c, 3, 3, 3);  // 003639b8 sll v1,v1,0x3
    I_ADDI(c, 23, 30, 8192);  // 003639bc addi s7,s8,0x2000
    I_ADD(c, 23, 23, 3);  // 003639c0 j 0x00363a00 /003639c4 add s7,s7,v1
    goto L_00363a00;
L_003639c8:;
    I_DSRL32(c, 3, 2, 9);  // 003639c8 dsrl32 v1,v0,0x9
    I_ADDI(c, 4, 30, 8192);  // 003639cc addi a0,s8,0x2000
    I_ANDI(c, 3, 3, 0x1ff8u);  // 003639d0 andi v1,v1,0x1ff8
    I_DSRL32(c, 6, 2, 22);  // 003639d4 dsrl32 a2,v0,0x16
    I_ADD(c, 3, 3, 4);  // 003639d8 add v1,v1,a0
    I_DSLL32(c, 6, 6, 22);  // 003639dc dsll32 a2,a2,0x16
    I_LD(c, 4, 3, 0);  // 003639e0 ld a0,0x0(v1)
    I_ORI(c, 5, 0, 0x3ffu);  // 003639e4 ori a1,zero,0x3ff
    I_DSLL32(c, 5, 5, 22);  // 003639e8 dsll32 a1,a1,0x16
    I_AND(c, 5, 4, 5);  // 003639ec and a1,a0,a1
    I_XOR(c, 4, 4, 5);  // 003639f0 xor a0,a0,a1
    I_OR(c, 4, 4, 6);  // 003639f4 or a0,a0,a2
    I_SD(c, 4, 3, 0);  // 003639f8 sd a0,0x0(v1)
    ;  // 003639fc nop 
L_00363a00:;
    br = B_NE(c, 1, 24);  // 00363a00 bne at,t8,0x00363a18 /00363a04 dsrl32 v1,v0,0x9
    I_DSRL32(c, 3, 2, 9);
    if (br) { goto L_00363a18; }
    I_ANDI(c, 3, 3, 0x1ff8u);  // 00363a08 andi v1,v1,0x1ff8
    I_ADDI(c, 24, 30, 8192);  // 00363a0c addi t8,s8,0x2000
    I_ADD(c, 24, 24, 3);  // 00363a10 j 0x00363a50 /00363a14 add t8,t8,v1
    goto L_00363a50;
L_00363a18:;
    I_DSRL32(c, 3, 2, 19);  // 00363a18 dsrl32 v1,v0,0x13
    I_ADDI(c, 4, 30, 8192);  // 00363a1c addi a0,s8,0x2000
    I_ANDI(c, 3, 3, 0x1ff8u);  // 00363a20 andi v1,v1,0x1ff8
    I_DSRL32(c, 6, 2, 12);  // 00363a24 dsrl32 a2,v0,0xc
    I_ADD(c, 3, 3, 4);  // 00363a28 add v1,v1,a0
    I_DSLL32(c, 6, 6, 22);  // 00363a2c dsll32 a2,a2,0x16
    I_LD(c, 4, 3, 0);  // 00363a30 ld a0,0x0(v1)
    I_ORI(c, 5, 0, 0x3ffu);  // 00363a34 ori a1,zero,0x3ff
    I_DSRL(c, 6, 6, 10);  // 00363a38 dsrl a2,a2,0xa
    I_DSLL32(c, 5, 5, 12);  // 00363a3c dsll32 a1,a1,0xc
    I_AND(c, 5, 4, 5);  // 00363a40 and a1,a0,a1
    I_XOR(c, 4, 4, 5);  // 00363a44 xor a0,a0,a1
    I_OR(c, 4, 4, 6);  // 00363a48 or a0,a0,a2
    I_SD(c, 4, 3, 0);  // 00363a4c sd a0,0x0(v1)
L_00363a50:;
    I_ADDI(c, 3, 25, -8);  // 00363a50 addi v1,t9,-0x8
    I_DSRL32(c, 7, 2, 22);  // 00363a54 dsrl32 a3,v0,0x16
    br = B_EQ(c, 1, 3);  // 00363a58 beq at,v1,0x00363b38 /00363a5c sll a3,a3,0x3
    I_SLL(c, 7, 7, 3);
    if (br) { goto L_00363b38; }
    I_LD(c, 2, 3, 0);  // 00363a60 ld v0,0x0(v1)
    I_ADDI(c, 7, 7, 8192);  // 00363a64 addi a3,a3,0x2000
    I_SD(c, 2, 1, 0);  // 00363a68 sd v0,0x0(at)
    I_ADD(c, 7, 7, 30);  // 00363a6c add a3,a3,s8
    br = B_NE(c, 3, 7);  // 00363a70 bne v1,a3,0x00363a80 /00363a74 nop
    ;
    if (br) { goto L_00363a80; }
    I_DADDU(c, 7, 1, 0);  // 00363a78 move a3,at
    ;  // 00363a7c nop 
L_00363a80:;
    br = B_NE(c, 3, 23);  // 00363a80 bne v1,s7,0x00363a90 /00363a84 nop
    ;
    if (br) { goto L_00363a90; }
    I_DADDU(c, 23, 1, 0);  // 00363a88 j 0x00363ac8 /00363a8c move s7,at
    goto L_00363ac8;
L_00363a90:;
    I_DSRL32(c, 3, 2, 9);  // 00363a90 dsrl32 v1,v0,0x9
    I_ADDI(c, 4, 30, 8192);  // 00363a94 addi a0,s8,0x2000
    I_ANDI(c, 3, 3, 0x1ff8u);  // 00363a98 andi v1,v1,0x1ff8
    I_ANDI(c, 6, 1, 0x1ff8u);  // 00363a9c andi a2,at,0x1ff8
    I_ADD(c, 3, 3, 4);  // 00363aa0 add v1,v1,a0
    I_DSLL32(c, 6, 6, 19);  // 00363aa4 dsll32 a2,a2,0x13
    I_LD(c, 4, 3, 0);  // 00363aa8 ld a0,0x0(v1)
    I_ORI(c, 5, 0, 0x3ffu);  // 00363aac ori a1,zero,0x3ff
    I_DSLL32(c, 5, 5, 22);  // 00363ab0 dsll32 a1,a1,0x16
    I_AND(c, 5, 4, 5);  // 00363ab4 and a1,a0,a1
    I_XOR(c, 4, 4, 5);  // 00363ab8 xor a0,a0,a1
    I_OR(c, 4, 4, 6);  // 00363abc or a0,a0,a2
    I_SD(c, 4, 3, 0);  // 00363ac0 sd a0,0x0(v1)
    ;  // 00363ac4 nop 
L_00363ac8:;
    I_ADDI(c, 3, 25, -8);  // 00363ac8 addi v1,t9,-0x8
    ;  // 00363acc nop 
    br = B_NE(c, 3, 24);  // 00363ad0 bne v1,t8,0x00363ae0 /00363ad4 nop
    ;
    if (br) { goto L_00363ae0; }
    I_DADDU(c, 24, 1, 0);  // 00363ad8 j 0x00363b18 /00363adc move t8,at
    goto L_00363b18;
L_00363ae0:;
    I_DSRL32(c, 3, 2, 19);  // 00363ae0 dsrl32 v1,v0,0x13
    I_ADDI(c, 4, 30, 8192);  // 00363ae4 addi a0,s8,0x2000
    I_ANDI(c, 3, 3, 0x1ff8u);  // 00363ae8 andi v1,v1,0x1ff8
    I_ANDI(c, 6, 1, 0x1ff8u);  // 00363aec andi a2,at,0x1ff8
    I_ADD(c, 3, 3, 4);  // 00363af0 add v1,v1,a0
    I_DSLL32(c, 6, 6, 9);  // 00363af4 dsll32 a2,a2,0x9
    I_LD(c, 4, 3, 0);  // 00363af8 ld a0,0x0(v1)
    I_ORI(c, 5, 0, 0x3ffu);  // 00363afc ori a1,zero,0x3ff
    I_DSLL32(c, 5, 5, 12);  // 00363b00 dsll32 a1,a1,0xc
    I_AND(c, 5, 4, 5);  // 00363b04 and a1,a0,a1
    I_XOR(c, 4, 4, 5);  // 00363b08 xor a0,a0,a1
    I_OR(c, 4, 4, 6);  // 00363b0c or a0,a0,a2
    I_SD(c, 4, 3, 0);  // 00363b10 sd a0,0x0(v1)
    ;  // 00363b14 nop 
L_00363b18:;
    I_ADDI(c, 25, 25, -8);  // 00363b18 addi t9,t9,-0x8
    I_DADDU(c, 1, 7, 0);  // 00363b1c move at,a3
    I_ADDI(c, 3, 30, 16376);  // 00363b20 addi v1,s8,0x3ff8
    I_SD(c, 0, 25, 0);  // 00363b24 sd zero,0x0(t9)
    br = B_NE(c, 3, 1);  // 00363b28 bne v1,at,0x00363948 /00363b2c nop
    ;
    if (br) { goto L_00363948; }
    ;  // 00363b30 j 0x00363b78 /00363b34 nop
    goto L_00363b78;
L_00363b38:;
    I_ADDI(c, 25, 25, -8);  // 00363b38 addi t9,t9,-0x8
    I_SD(c, 0, 1, 0);  // 00363b3c sd zero,0x0(at)
    I_ADDI(c, 7, 7, 8192);  // 00363b40 addi a3,a3,0x2000
    I_ADDI(c, 3, 0, 16376);  // 00363b44 addi v1,zero,0x3ff8
    br = B_NE(c, 3, 7);  // 00363b48 bne v1,a3,0x00363948 /00363b4c add at,a3,s8
    I_ADD(c, 1, 7, 30);
    if (br) { goto L_00363948; }
    ;  // 00363b50 j 0x00363b78 /00363b54 nop
    goto L_00363b78;
L_00363b58:;
    I_ADDI(c, 23, 0, -1);  // 00363b58 addi s7,zero,-0x1
    I_ADDI(c, 24, 0, -1);  // 00363b5c addi t8,zero,-0x1
    I_ADDI(c, 25, 30, 8192);  // 00363b60 j 0x00363b78 /00363b64 addi t9,s8,0x2000
    goto L_00363b78;
L_00363b68:;
    I_SD(c, 0, 1, 0);  // 00363b68 sd zero,0x0(at)
    I_ADDI(c, 23, 0, -1);  // 00363b6c addi s7,zero,-0x1
    I_ADDI(c, 24, 0, -1);  // 00363b70 addi t8,zero,-0x1
    I_ADDI(c, 25, 30, 8192);  // 00363b74 addi t9,s8,0x2000
L_00363b78:;
    I_LW(c, 21, 28, static_cast<int32_t>(G.tie_list_c_n - t.gp));  // 00363b78 lw s5,0x3c00(gp)
    I_ADDI(c, 1, 30, 0);  // 00363b7c addi at,s8,0x0
    I_ADDI(c, 3, 30, 2048);  // 00363b80 addi v1,s8,0x800
    ;  // 00363b84 nop 
    br = B_EQ(c, 21, 0);  // 00363b88 beq s5,zero,0x00363e28 /00363b8c add v0,at,s5
    I_ADD(c, 2, 1, 21);
    if (br) { goto L_00363e28; }
    I_SRL(c, 4, 2, 3);  // 00363b90 srl a0,v0,0x3
    I_ADDI(c, 5, 0, -1);  // 00363b94 addi a1,zero,-0x1
    I_SLL(c, 4, 4, 3);  // 00363b98 sll a0,a0,0x3
    I_SD(c, 5, 4, 2048);  // 00363b9c sd a1,0x800(a0)
    I_LHU(c, 4, 1, 0);  // 00363ba0 lhu a0,0x0(at)
    I_ADDI(c, 3, 3, -2);  // 00363ba4 addi v1,v1,-0x2
    I_ANDI(c, 4, 4, 0x7fffu);  // 00363ba8 andi a0,a0,0x7fff
    I_SLL(c, 4, 4, 5);  // 00363bac sll a0,a0,0x5
    I_ADD(c, 4, 4, 29);  // 00363bb0 add a0,a0,sp
    ;  // 00363bb4 nop 
L_00363bb8:;
    I_LHU(c, 5, 4, 22);  // 00363bb8 lhu a1,0x16(a0)
    I_ADDI(c, 1, 1, 2);  // 00363bbc addi at,at,0x2
    I_LHU(c, 4, 1, 0);  // 00363bc0 lhu a0,0x0(at)
    ;  // 00363bc4 nop 
    ;  // 00363bc8 nop 
    ;  // 00363bcc nop 
    I_ANDI(c, 4, 4, 0x7fffu);  // 00363bd0 andi a0,a0,0x7fff
    I_SLL(c, 4, 4, 5);  // 00363bd4 sll a0,a0,0x5
    I_ADD(c, 4, 4, 29);  // 00363bd8 add a0,a0,sp
    I_ADDI(c, 3, 3, 2);  // 00363bdc addi v1,v1,0x2
    br = B_NE(c, 1, 2);  // 00363be0 bne at,v0,0x00363bb8 /00363be4 sh a1,0x0(v1)
    I_SH(c, 5, 3, 0);
    if (br) { goto L_00363bb8; }
    br = B_LTZ(c, 23);  // 00363be8 bltz s7,0x00363d10 /00363bec move s4,s7
    I_DADDU(c, 20, 23, 0);
    if (br) { goto L_00363d10; }
    setw(c, 31, F + 0x460u);  // 00363bf0 jal 0x00364028 /00363bf4 addi s2,zero,0x0
    I_ADDI(c, 18, 0, 0);
    goto L_00364028;
L_00363bf8:;
    I_LHU(c, 1, 20, 0);  // 00363bf8 lhu at,0x0(s4)
    ;  // 00363bfc nop 
    I_SUB(c, 19, 1, 18);  // 00363c00 sub s3,at,s2
    ;  // 00363c04 nop 
L_00363c08:;
    I_SUB(c, 1, 19, 22);  // 00363c08 sub at,s3,s6
    ;  // 00363c0c nop 
    br = B_LTZ(c, 1);  // 00363c10 bltz at,0x00363cc8 /00363c14 nop
    ;
    if (br) { goto L_00363cc8; }
    setw(c, 31, F + 0x488u);  // 00363c18 jal 0x00363f08 /00363c1c move a0,s3
    I_DADDU(c, 4, 19, 0);
    goto L_00363f08;
L_00363c20:;
    I_SH(c, 18, 25, 0);  // 00363c20 sh s2,0x0(t9)
    I_SUB(c, 19, 19, 2);  // 00363c24 sub s3,s3,v0
    I_SH(c, 2, 25, 2);  // 00363c28 sh v0,0x2(t9)
    I_SLL(c, 3, 1, 5);  // 00363c2c sll v1,at,0x5
    I_ADD(c, 3, 3, 29);  // 00363c30 add v1,v1,sp
    I_SRL(c, 4, 20, 3);  // 00363c34 srl a0,s4,0x3
    I_SH(c, 18, 3, 20);  // 00363c38 sh s2,0x14(v1)
    I_LUI(c, 3, 0x3fu);  // 00363c3c lui v1,0x3f
    I_ADD(c, 18, 18, 2);  // 00363c40 add s2,s2,v0
    I_LW(c, 2, 20, 4);  // 00363c44 lw v0,0x4(s4)
    I_ORI(c, 3, 3, 0xf000u);  // 00363c48 ori v1,v1,0xf000
    I_ANDI(c, 4, 4, 0x3ffu);  // 00363c4c andi a0,a0,0x3ff
    I_AND(c, 3, 2, 3);  // 00363c50 and v1,v0,v1
    I_SLL(c, 4, 4, 22);  // 00363c54 sll a0,a0,0x16
    I_OR(c, 1, 1, 3);  // 00363c58 or at,at,v1
    I_OR(c, 1, 1, 4);  // 00363c5c or at,at,a0
    I_SW(c, 1, 25, 4);  // 00363c60 sw at,0x4(t9)
    I_XOR(c, 2, 2, 3);  // 00363c64 xor v0,v0,v1
    br = B_EQ(c, 20, 23);  // 00363c68 beq s4,s7,0x00363c98 /00363c6c srl v1,v1,0x9
    I_SRL(c, 3, 3, 9);
    if (br) { goto L_00363c98; }
    I_ADD(c, 3, 3, 30);  // 00363c70 add v1,v1,s8
    I_SRL(c, 5, 25, 3);  // 00363c74 srl a1,t9,0x3
    I_LD(c, 4, 3, 8192);  // 00363c78 ld a0,0x2000(v1)
    I_ANDI(c, 5, 5, 0x3ffu);  // 00363c7c andi a1,a1,0x3ff
    I_DSLL(c, 4, 4, 10);  // 00363c80 dsll a0,a0,0xa
    I_DSLL32(c, 5, 5, 22);  // 00363c84 dsll32 a1,a1,0x16
    I_DSRL(c, 4, 4, 10);  // 00363c88 dsrl a0,a0,0xa
    I_OR(c, 4, 4, 5);  // 00363c8c or a0,a0,a1
    I_SD(c, 4, 3, 8192);  // 00363c90 j 0x00363ca0 /00363c94 sd a0,0x2000(v1)
    goto L_00363ca0;
L_00363c98:;
    I_DADDU(c, 23, 25, 0);  // 00363c98 move s7,t9
    ;  // 00363c9c nop 
L_00363ca0:;
    I_SRL(c, 3, 25, 3);  // 00363ca0 srl v1,t9,0x3
    I_ANDI(c, 3, 3, 0x3ffu);  // 00363ca4 andi v1,v1,0x3ff
    I_SLL(c, 3, 3, 12);  // 00363ca8 sll v1,v1,0xc
    I_OR(c, 2, 2, 3);  // 00363cac or v0,v0,v1
    I_SW(c, 2, 20, 4);  // 00363cb0 sw v0,0x4(s4)
    I_ADDI(c, 25, 25, 8);  // 00363cb4 addi t9,t9,0x8
    br = B_EQ(c, 21, 0);  // 00363cb8 beq s5,zero,0x00363e28 /00363cbc nop
    ;
    if (br) { goto L_00363e28; }
    ;  // 00363cc0 j 0x00363c08 /00363cc4 nop
    goto L_00363c08;
L_00363cc8:;
    br = B_EQ(c, 20, 24);  // 00363cc8 beq s4,t8,0x00363cf8 /00363ccc lw v0,0x4(s4)
    I_LW(c, 2, 20, 4);
    if (br) { goto L_00363cf8; }
    I_LHU(c, 18, 20, 0);  // 00363cd0 lhu s2,0x0(s4)
    I_SRL(c, 2, 2, 22);  // 00363cd4 srl v0,v0,0x16
    I_SLL(c, 2, 2, 3);  // 00363cd8 sll v0,v0,0x3
    ;  // 00363cdc nop 
    I_LHU(c, 19, 20, 2);  // 00363ce0 lhu s3,0x2(s4)
    I_ADD(c, 20, 30, 2);  // 00363ce4 add s4,s8,v0
    I_ADDI(c, 20, 20, 8192);  // 00363ce8 addi s4,s4,0x2000
    ;  // 00363cec nop 
    I_ADD(c, 18, 18, 19);  // 00363cf0 j 0x00363bf8 /00363cf4 add s2,s2,s3
    goto L_00363bf8;
L_00363cf8:;
    I_LHU(c, 18, 24, 0);  // 00363cf8 lhu s2,0x0(t8)
    I_LHU(c, 19, 24, 2);  // 00363cfc lhu s3,0x2(t8)
    I_ADD(c, 18, 18, 19);  // 00363d00 add s2,s2,s3
    I_LUI(c, 19, 0x1u);  // 00363d04 lui s3,0x1
    I_SUB(c, 19, 19, 18);  // 00363d08 j 0x00363d70 /00363d0c sub s3,s3,s2
    goto L_00363d70;
L_00363d10:;
    I_ADDI(c, 21, 21, -2);  // 00363d10 addi s5,s5,-0x2
    I_ADDI(c, 18, 0, 0);  // 00363d14 addi s2,zero,0x0
    I_ADD(c, 2, 30, 21);  // 00363d18 add v0,s8,s5
    I_LUI(c, 19, 0x1u);  // 00363d1c lui s3,0x1
    I_LHU(c, 1, 2, 0);  // 00363d20 lhu at,0x0(v0)
    I_DADDU(c, 23, 25, 0);  // 00363d24 move s7,t9
    I_LHU(c, 2, 2, 2048);  // 00363d28 lhu v0,0x800(v0)
    I_DADDU(c, 24, 25, 0);  // 00363d2c move t8,t9
    I_ANDI(c, 1, 1, 0x7fffu);  // 00363d30 andi at,at,0x7fff
    ;  // 00363d34 nop 
    I_SH(c, 18, 25, 0);  // 00363d38 sh s2,0x0(t9)
    I_SLL(c, 3, 1, 5);  // 00363d3c sll v1,at,0x5
    I_SH(c, 2, 25, 2);  // 00363d40 sh v0,0x2(t9)
    I_SUB(c, 19, 19, 2);  // 00363d44 sub s3,s3,v0
    I_ADD(c, 3, 3, 29);  // 00363d48 add v1,v1,sp
    I_LUI(c, 4, 0xffffu);  // 00363d4c lui a0,0xffff
    I_SH(c, 18, 3, 20);  // 00363d50 sh s2,0x14(v1)
    I_OR(c, 1, 1, 4);  // 00363d54 or at,at,a0
    I_ADD(c, 18, 18, 2);  // 00363d58 add s2,s2,v0
    I_ORI(c, 1, 1, 0xf000u);  // 00363d5c ori at,at,0xf000
    I_SW(c, 1, 25, 4);  // 00363d60 sw at,0x4(t9)
    I_ADDI(c, 25, 25, 8);  // 00363d64 addi t9,t9,0x8
    br = B_EQ(c, 21, 0);  // 00363d68 beq s5,zero,0x00363e28 /00363d6c nop
    ;
    if (br) { goto L_00363e28; }
L_00363d70:;
    I_ADDI(c, 21, 21, -2);  // 00363d70 addi s5,s5,-0x2
    ;  // 00363d74 nop 
    I_ADD(c, 1, 30, 21);  // 00363d78 add at,s8,s5
    ;  // 00363d7c nop 
    I_LHU(c, 2, 1, 2048);  // 00363d80 lhu v0,0x800(at)
    I_LHU(c, 1, 1, 0);  // 00363d84 lhu at,0x0(at)
    I_SUB(c, 3, 19, 2);  // 00363d88 sub v1,s3,v0
    I_SH(c, 18, 25, 0);  // 00363d8c sh s2,0x0(t9)
    br = B_LTZ(c, 3);  // 00363d90 bltz v1,0x00363e10 /00363d94 sh v0,0x2(t9)
    I_SH(c, 2, 25, 2);
    if (br) { goto L_00363e10; }
    I_ANDI(c, 1, 1, 0x7fffu);  // 00363d98 andi at,at,0x7fff
    ;  // 00363d9c nop 
    I_SLL(c, 3, 1, 5);  // 00363da0 sll v1,at,0x5
    I_SUB(c, 19, 19, 2);  // 00363da4 sub s3,s3,v0
    I_ADD(c, 3, 3, 29);  // 00363da8 add v1,v1,sp
    ;  // 00363dac nop 
    I_SH(c, 18, 3, 20);  // 00363db0 sh s2,0x14(v1)
    I_ADD(c, 18, 18, 2);  // 00363db4 add s2,s2,v0
    I_LW(c, 3, 24, 4);  // 00363db8 lw v1,0x4(t8)
    I_SRL(c, 4, 25, 3);  // 00363dbc srl a0,t9,0x3
    I_ANDI(c, 4, 4, 0x3ffu);  // 00363dc0 andi a0,a0,0x3ff
    I_SLL(c, 3, 3, 10);  // 00363dc4 sll v1,v1,0xa
    I_SLL(c, 4, 4, 22);  // 00363dc8 sll a0,a0,0x16
    I_SRL(c, 3, 3, 10);  // 00363dcc srl v1,v1,0xa
    I_OR(c, 3, 3, 4);  // 00363dd0 or v1,v1,a0
    I_SW(c, 3, 24, 4);  // 00363dd4 sw v1,0x4(t8)
    I_SRL(c, 3, 24, 3);  // 00363dd8 srl v1,t8,0x3
    I_ANDI(c, 3, 3, 0x3ffu);  // 00363ddc andi v1,v1,0x3ff
    I_SLL(c, 3, 3, 12);  // 00363de0 sll v1,v1,0xc
    ;  // 00363de4 nop 
    I_OR(c, 1, 1, 3);  // 00363de8 or at,at,v1
    I_LUI(c, 3, 0xffc0u);  // 00363dec lui v1,0xffc0
    I_OR(c, 1, 1, 3);  // 00363df0 or at,at,v1
    I_DADDU(c, 24, 25, 0);  // 00363df4 move t8,t9
    I_SW(c, 1, 25, 4);  // 00363df8 sw at,0x4(t9)
    I_ADDI(c, 25, 25, 8);  // 00363dfc addi t9,t9,0x8
    br = B_GTZ(c, 21);  // 00363e00 bgtz s5,0x00363d70 /00363e04 nop
    ;
    if (br) { goto L_00363d70; }
    ;  // 00363e08 j 0x00363e28 /00363e0c nop
    goto L_00363e28;
L_00363e10:;
    I_ANDI(c, 3, 1, 0x7fffu);  // 00363e10 andi v1,at,0x7fff
    I_SLL(c, 3, 3, 5);  // 00363e14 sll v1,v1,0x5
    I_ADD(c, 3, 3, 29);  // 00363e18 add v1,v1,sp
    I_ADDI(c, 1, 0, 255);  // 00363e1c addi at,zero,0xff
    br = B_GTZ(c, 21);  // 00363e20 bgtz s5,0x00363d70 /00363e24 sb at,0x1f(v1)
    I_SB(c, 1, 3, 31);
    if (br) { goto L_00363d70; }
L_00363e28:;
    I_LUI(c, 4, 0x1001u);  // 00363e28 lui a0,0x1001
    I_ORI(c, 5, 0, 0x100u);  // 00363e2c ori a1,zero,0x100
    br = B_LTZ(c, 23);  // 00363e30 bltz s7,0x00363e98 /00363e34 nop
    ;
    if (br) { goto L_00363e98; }
    I_ADDI(c, 1, 30, 8192);  // 00363e38 addi at,s8,0x2000
    c.set32(2, static_cast<int32_t>(hi(G.tie_tree)));  // 00363e3c lui v0,0x23
    I_ADDIU(c, 2, 2, lo(G.tie_tree));  // 00363e40 addiu v0,v0,-0x4700
    I_SUB(c, 3, 25, 30);  // 00363e44 sub v1,t9,s8
    I_ADDI(c, 3, 3, -8184);  // 00363e48 addi v1,v1,-0x1ff8
    I_SW(c, 1, 4, -12160);  // 00363e4c sw at,-0x2f80(a0)
    I_SRL(c, 3, 3, 4);  // 00363e50 srl v1,v1,0x4
    I_SW(c, 2, 4, -12272);  // 00363e54 sw v0,-0x2ff0(a0)
    I_SW(c, 3, 4, -12256);  // 00363e58 sw v1,-0x2fe0(a0)
    I_SUB(c, 23, 23, 1);  // 00363e5c sub s7,s7,at
    I_SW(c, 5, 4, -12288);  // 00363e60 sw a1,-0x3000(a0)
    I_SUB(c, 24, 24, 1);  // 00363e64 sub t8,t8,at
    I_SUB(c, 25, 25, 1);  // 00363e68 sub t9,t9,at
    ;  // 00363e6c nop 
L_00363e70:;
    I_LW(c, 1, 4, -12288);  // 00363e70 lw at,-0x3000(a0)
    ;  // 00363e74 nop 
    ;  // 00363e78 nop 
    ;  // 00363e7c nop 
    I_ANDI(c, 1, 1, 0x100u);  // 00363e80 andi at,at,0x100
    ;  // 00363e84 nop 
    br = B_NE(c, 1, 0);  // 00363e88 bne at,zero,0x00363e70 /00363e8c nop
    ;
    if (br) { goto L_00363e70; }
    ;  // 00363e90 j 0x00363ea0 /00363e94 nop
    goto L_00363ea0;
L_00363e98:;
    I_ADDI(c, 25, 0, 0);  // 00363e98 addi t9,zero,0x0
    ;  // 00363e9c nop 
L_00363ea0:;
    I_SW(c, 23, 28, static_cast<int32_t>(G.tie_tree_a - t.gp));  // 00363ea0 sw s7,0x3c10(gp)
    I_SW(c, 24, 28, static_cast<int32_t>(G.tie_tree_b - t.gp));  // 00363ea4 sw t8,0x3c14(gp)
    I_SW(c, 25, 28, static_cast<int32_t>(G.tie_tree_n - t.gp));  // 00363ea8 sw t9,0x3c18(gp)
    ;  // 00363eac nop 
    I_PCPYUD(c, 31, 31, 0);  // 00363eb0 pcpyud ra,ra,zero
    I_PCPYUD(c, 30, 30, 0);  // 00363eb4 pcpyud s8,s8,zero
    I_PCPYUD(c, 29, 29, 0);  // 00363eb8 pcpyud sp,sp,zero
    I_PCPYUD(c, 23, 23, 0);  // 00363ebc pcpyud s7,s7,zero
    I_PCPYUD(c, 22, 22, 0);  // 00363ec0 pcpyud s6,s6,zero
    I_PCPYUD(c, 21, 21, 0);  // 00363ec4 pcpyud s5,s5,zero
    I_PCPYUD(c, 20, 20, 0);  // 00363ec8 pcpyud s4,s4,zero
    I_PCPYUD(c, 19, 19, 0);  // 00363ecc pcpyud s3,s3,zero
    I_PCPYUD(c, 18, 18, 0);  // 00363ed0 pcpyud s2,s2,zero
    I_PCPYUD(c, 17, 17, 0);  // 00363ed4 pcpyud s1,s1,zero
    { const uint32_t to = W(c, 31);  // 00363ed8 jr ra /00363edc pcpyud s0,s0,zero
      I_PCPYUD(c, 16, 16, 0);
      switch (to - F) {
      case 0x78u: goto L_00363810;
      case 0x120u: goto L_003638b8;
      case 0x150u: goto L_003638e8;
      case 0x460u: goto L_00363bf8;
      case 0x488u: goto L_00363c20;
      default: return; } }
L_00363ee0:;
    I_LW(c, 1, 4, -11264);  // 00363ee0 lw at,-0x2c00(a0)
    ;  // 00363ee4 nop 
    ;  // 00363ee8 nop 
    ;  // 00363eec nop 
    I_ANDI(c, 1, 1, 0x100u);  // 00363ef0 andi at,at,0x100
    ;  // 00363ef4 nop 
    br = B_NE(c, 1, 0);  // 00363ef8 bne at,zero,0x00363ee0 /00363efc nop
    ;
    if (br) { goto L_00363ee0; }
    { const uint32_t to = W(c, 31);  // 00363f00 jr ra /00363f04 nop
      ;
      switch (to - F) {
      case 0x78u: goto L_00363810;
      case 0x120u: goto L_003638b8;
      case 0x150u: goto L_003638e8;
      case 0x460u: goto L_00363bf8;
      case 0x488u: goto L_00363c20;
      default: return; } }
L_00363f08:;
    I_ADDI(c, 10, 30, 2048);  // 00363f08 addi t2,s8,0x800
    I_ADDI(c, 11, 21, 6);  // 00363f0c addi t3,s5,0x6
    I_ANDI(c, 11, 11, 0xfff8u);  // 00363f10 andi t3,t3,0xfff8
    I_ADDI(c, 15, 0, -1);  // 00363f14 addi t7,zero,-0x1
    I_ADD(c, 11, 10, 11);  // 00363f18 add t3,t2,t3
    I_LD(c, 1, 10, 0);  // 00363f1c ld at,0x0(t2)
    I_PEXTLH(c, 2, 0, 1);  // 00363f20 pextlh v0,zero,at
    (void)rc::vu0_xfer(false);  // 00363f24 qmtc2 zero,vf0
    I_PCPYLD(c, 14, 0, 0);  // 00363f28 pcpyld t6,zero,zero
    (void)rc::vu0_xfer(false);  // 00363f2c qmtc2 zero,vf0
    I_PEXTLW(c, 13, 4, 4);  // 00363f30 pextlw t5,a0,a0
    I_PEXTLW(c, 13, 13, 13);  // 00363f34 pextlw t5,t5,t5
L_00363f38:;
    I_PMINW(c, 3, 2, 13);  // 00363f38 pminw v1,v0,t5
    (void)rc::vu0_xfer(false);  // 00363f3c qmtc2 zero,vf0
    I_PMAXW(c, 3, 3, 14);  // 00363f40 pmaxw v1,v1,t6
    (void)rc::vu0_xfer(false);  // 00363f44 qmtc2 zero,vf0
    I_DSLL32(c, 4, 2, 0);  // 00363f48 dsll32 a0,v0,0x0
    I_DSLL32(c, 5, 3, 0);  // 00363f4c dsll32 a1,v1,0x0
    br = B_EQ(c, 4, 5);  // 00363f50 beq a0,a1,0x00363fc8 /00363f54 pcpyud a2,v0,zero
    I_PCPYUD(c, 6, 2, 0);
    if (br) { goto L_00363fc8; }
L_00363f58:;
    I_DSRL32(c, 4, 2, 0);  // 00363f58 dsrl32 a0,v0,0x0
    I_DSRL32(c, 5, 3, 0);  // 00363f5c dsrl32 a1,v1,0x0
    br = B_EQ(c, 4, 5);  // 00363f60 beq a0,a1,0x00363fe0 /00363f64 pcpyud a3,v1,zero
    I_PCPYUD(c, 7, 3, 0);
    if (br) { goto L_00363fe0; }
L_00363f68:;
    I_DSLL32(c, 4, 6, 0);  // 00363f68 dsll32 a0,a2,0x0
    I_DSLL32(c, 5, 7, 0);  // 00363f6c dsll32 a1,a3,0x0
    br = B_EQ(c, 4, 5);  // 00363f70 beq a0,a1,0x00363ff8 /00363f74 ld at,0x8(t2)
    I_LD(c, 1, 10, 8);
    if (br) { goto L_00363ff8; }
L_00363f78:;
    I_DSRL32(c, 4, 6, 0);  // 00363f78 dsrl32 a0,a2,0x0
    I_DSRL32(c, 5, 7, 0);  // 00363f7c dsrl32 a1,a3,0x0
    br = B_EQ(c, 4, 5);  // 00363f80 beq a0,a1,0x00364010 /00363f84 addi t2,t2,0x8
    I_ADDI(c, 10, 10, 8);
    if (br) { goto L_00364010; }
L_00363f88:;
    br = B_NE(c, 10, 11);  // 00363f88 bne t2,t3,0x00363f38 /00363f8c pextlh v0,zero,at
    I_PEXTLH(c, 2, 0, 1);
    if (br) { goto L_00363f38; }
    I_LHU(c, 1, 15, 0);  // 00363f90 lhu at,0x0(t7)
    I_ADDI(c, 21, 21, -2);  // 00363f94 addi s5,s5,-0x2
    I_ANDI(c, 2, 14, 0xffffu);  // 00363f98 andi v0,t6,0xffff
    I_ADD(c, 3, 30, 21);  // 00363f9c add v1,s8,s5
    I_LHU(c, 5, 3, 2048);  // 00363fa0 lhu a1,0x800(v1)
    I_LHU(c, 4, 3, 0);  // 00363fa4 lhu a0,0x0(v1)
    I_SH(c, 4, 15, 0);  // 00363fa8 sh a0,0x0(t7)
    I_ANDI(c, 1, 1, 0x7fffu);  // 00363fac andi at,at,0x7fff
    I_SH(c, 5, 15, 2048);  // 00363fb0 sh a1,0x800(t7)
    I_ORI(c, 5, 0, 0xffffu);  // 00363fb4 ori a1,zero,0xffff
    br = B_EQ(c, 2, 22);  // 00363fb8 beq v0,s6,0x00364028 /00363fbc sh a1,0x800(v1)
    I_SH(c, 5, 3, 2048);
    if (br) { goto L_00364028; }
    { const uint32_t to = W(c, 31);  // 00363fc0 jr ra /00363fc4 nop
      ;
      switch (to - F) {
      case 0x78u: goto L_00363810;
      case 0x120u: goto L_003638b8;
      case 0x150u: goto L_003638e8;
      case 0x460u: goto L_00363bf8;
      case 0x488u: goto L_00363c20;
      default: return; } }
L_00363fc8:;
    I_ADDI(c, 15, 10, -2048);  // 00363fc8 addi t7,t2,-0x800
    ;  // 00363fcc nop 
    I_PEXTLW(c, 14, 2, 2);  // 00363fd0 pextlw t6,v0,v0
    I_PEXTLW(c, 14, 14, 14);  // 00363fd4 pextlw t6,t6,t6
    I_PMAXW(c, 3, 3, 14);  // 00363fd8 j 0x00363f58 /00363fdc pmaxw v1,v1,t6
    goto L_00363f58;
L_00363fe0:;
    I_ADDI(c, 15, 10, -2046);  // 00363fe0 addi t7,t2,-0x7fe
    ;  // 00363fe4 nop 
    I_PEXTLW(c, 14, 2, 2);  // 00363fe8 pextlw t6,v0,v0
    I_PCPYUD(c, 14, 14, 14);  // 00363fec pcpyud t6,t6,t6
    I_PMAXW(c, 7, 7, 14);  // 00363ff0 j 0x00363f68 /00363ff4 pmaxw a3,a3,t6
    goto L_00363f68;
L_00363ff8:;
    I_ADDI(c, 15, 10, -2044);  // 00363ff8 addi t7,t2,-0x7fc
    ;  // 00363ffc nop 
    I_PEXTLW(c, 14, 6, 6);  // 00364000 pextlw t6,a2,a2
    I_PEXTLW(c, 14, 14, 14);  // 00364004 pextlw t6,t6,t6
    I_PMAXW(c, 7, 7, 14);  // 00364008 j 0x00363f78 /0036400c pmaxw a3,a3,t6
    goto L_00363f78;
L_00364010:;
    I_ADDI(c, 15, 10, -2050);  // 00364010 addi t7,t2,-0x802
    ;  // 00364014 nop 
    I_PEXTLW(c, 14, 6, 6);  // 00364018 pextlw t6,a2,a2
    (void)rc::vu0_xfer(false);  // 0036401c qmtc2 zero,vf0
    I_PCPYUD(c, 14, 14, 14);  // 00364020 j 0x00363f88 /00364024 pcpyud t6,t6,t6
    goto L_00363f88;
L_00364028:;
    I_ADDI(c, 3, 30, 2048);  // 00364028 addi v1,s8,0x800
    I_DADDU(c, 4, 21, 0);  // 0036402c move a0,s5
    br = B_EQ(c, 21, 0);  // 00364030 beq s5,zero,0x00364058 /00364034 lui t2,0x4000
    I_LUI(c, 10, 0x4000u);
    if (br) { goto L_00364058; }
L_00364038:;
    I_LHU(c, 5, 3, 0);  // 00364038 lhu a1,0x0(v1)
    I_ADDI(c, 4, 4, -4);  // 0036403c addi a0,a0,-0x4
    I_LHU(c, 6, 3, 2);  // 00364040 lhu a2,0x2(v1)
    I_ADDI(c, 3, 3, 4);  // 00364044 addi v1,v1,0x4
    I_PMINW(c, 10, 10, 5);  // 00364048 pminw t2,t2,a1
    (void)rc::vu0_xfer(false);  // 0036404c qmtc2 zero,vf0
    br = B_GTZ(c, 4);  // 00364050 bgtz a0,0x00364038 /00364054 pminw t2,t2,a2
    I_PMINW(c, 10, 10, 6);
    if (br) { goto L_00364038; }
L_00364058:;
    { const uint32_t to = W(c, 31);  // 00364058 jr ra /0036405c move s6,t2
      I_DADDU(c, 22, 10, 0);
      switch (to - F) {
      case 0x78u: goto L_00363810;
      case 0x120u: goto L_003638b8;
      case 0x150u: goto L_003638e8;
      case 0x460u: goto L_00363bf8;
      case 0x488u: goto L_00363c20;
      default: return; } }
    // (not reached: the last block jumps back or returns)
}

// RC2's second stage: the VU1 chain of list a, per marked class: the class's packets (REF), the instances' matrices and
// colours unpacked, MSCAL 6 / 8. Its subroutines: the DMA waits (L1 0x362bcc, 0x362bf4), an instance's vertices
// (tie_chain_sub1, 0x3627f8) and its matrix (tie_chain_sub2, 0x362940), which world_tie_chain_b calls too.
// orig: L1:0x00362070 (L22 0x36f6c8, front 0x2f1e88)
void world_tie_chain_a(Ctx& c) {
    const ImageTable& t = image_row("world_tie_chain_a");
    const ImageTable::Globals& G = t.g;
    (void)G;
    const uint32_t F = t.f.world_tie_chain_a;
    bool br = false; (void)br;
    I_LUI(c, 1, 0x7000u);  // 00362070 lui at,0x7000
    I_SD(c, 31, 1, 16376);  // 00362074 sd ra,0x3ff8(at)
    I_SD(c, 30, 1, 16368);  // 00362078 sd s8,0x3ff0(at)
    I_SD(c, 29, 1, 16360);  // 0036207c sd sp,0x3fe8(at)
    I_SD(c, 23, 1, 16352);  // 00362080 sd s7,0x3fe0(at)
    I_SD(c, 22, 1, 16344);  // 00362084 sd s6,0x3fd8(at)
    I_SD(c, 21, 1, 16336);  // 00362088 sd s5,0x3fd0(at)
    I_SD(c, 20, 1, 16328);  // 0036208c sd s4,0x3fc8(at)
    I_SD(c, 19, 1, 16320);  // 00362090 sd s3,0x3fc0(at)
    I_SD(c, 18, 1, 16312);  // 00362094 sd s2,0x3fb8(at)
    I_SD(c, 17, 1, 16304);  // 00362098 sd s1,0x3fb0(at)
    I_SD(c, 16, 1, 16296);  // 0036209c sd s0,0x3fa8(at)
    I_LUI(c, 4, 0x1001u);  // 003620a0 lui a0,0x1001
    I_ORI(c, 5, 0, 0x100u);  // 003620a4 ori a1,zero,0x100
    I_LUI(c, 31, 0x7000u);  // 003620a8 lui ra,0x7000
    ;  // 003620ac nop 
    I_LW(c, 3, 28, static_cast<int32_t>(G.tie_list_a_n - t.gp));  // 003620b0 lw v1,0x3bfc(gp)
    c.set32(2, static_cast<int32_t>(hi(G.tie_list_a)));  // 003620b4 lui v0,0x23
    I_ADDIU(c, 2, 2, lo(G.tie_list_a));  // 003620b8 addiu v0,v0,-0x6f00
    I_ADDI(c, 1, 31, 4096);  // 003620bc addi at,ra,0x1000
    I_ADDI(c, 3, 3, 12);  // 003620c0 addi v1,v1,0xc
    I_SW(c, 1, 4, -11136);  // 003620c4 sw at,-0x2b80(a0)
    I_SRL(c, 3, 3, 4);  // 003620c8 srl v1,v1,0x4
    I_SW(c, 2, 4, -11248);  // 003620cc sw v0,-0x2bf0(a0)
    br = B_EQ(c, 3, 0);  // 003620d0 beq v1,zero,0x00362b94 /003620d4 sw v1,-0x2be0(a0)
    I_SW(c, 3, 4, -11232);
    if (br) { goto L_00362b94; }
    setw(c, 31, F + 0x70u);  // 003620d8 jal 0x00362bcc /003620dc sw a1,-0x2c00(a0)
    I_SW(c, 5, 4, -11264);
    goto L_00362bcc;
L_003620e0:;
    I_ADDI(c, 1, 31, 8192);  // 003620e0 addi at,ra,0x2000
    c.set32(2, static_cast<int32_t>(hi(G.tie_class_marks)));  // 003620e4 lui v0,0x23
    I_ADDIU(c, 2, 2, lo(G.tie_class_marks));  // 003620e8 addiu v0,v0,-0x5700
    I_ADDI(c, 3, 0, 128);  // 003620ec addi v1,zero,0x80
    I_SW(c, 1, 4, -11136);  // 003620f0 sw at,-0x2b80(a0)
    I_SW(c, 2, 4, -11248);  // 003620f4 sw v0,-0x2bf0(a0)
    I_SW(c, 3, 4, -11232);  // 003620f8 sw v1,-0x2be0(a0)
    I_SW(c, 5, 4, -11264);  // 003620fc sw a1,-0x2c00(a0)
    setw(c, 31, F + 0x98u);  // 00362100 jal 0x00362bcc /00362104 nop
    ;
    goto L_00362bcc;
L_00362108:;
    I_ADDI(c, 25, 31, 8192);  // 00362108 addi t9,ra,0x2000
    I_ADDI(c, 29, 31, 0);  // 0036210c addi sp,ra,0x0
    I_LW(c, 30, 28, static_cast<int32_t>(G.packet_cursor - t.gp));  // 00362110 lw s8,0x3cd8(gp)
    I_ADDI(c, 25, 25, -16);  // 00362114 addi t9,t9,-0x10
    I_LW(c, 1, 28, static_cast<int32_t>(G.tie_inst - t.gp));  // 00362118 lw at,0x3be4(gp)
    I_LW(c, 2, 28, static_cast<int32_t>(G.tie_classes_p - t.gp));  // 0036211c lw v0,0x3bf4(gp)
    I_LW(c, 3, 28, static_cast<int32_t>(G.tie_word_be8 - t.gp));  // 00362120 lw v1,0x3bf8(gp)
    I_SW(c, 1, 31, 16256);  // 00362124 sw at,0x3f80(ra)
    I_SW(c, 2, 31, 16260);  // 00362128 sw v0,0x3f84(ra)
    I_SW(c, 3, 31, 16264);  // 0036212c sw v1,0x3f88(ra)
    I_LQ(c, 10, 28, static_cast<int32_t>((G.tie_tmpl + 0xb0) - t.gp));  // 00362130 lq t2,-0x2270(gp)
    I_LQ(c, 11, 28, static_cast<int32_t>((G.tie_tmpl + 0xc0) - t.gp));  // 00362134 lq t3,-0x2260(gp)
    I_LQ(c, 12, 28, static_cast<int32_t>((G.tie_tmpl + 0xe0) - t.gp));  // 00362138 lq t4,-0x2240(gp)
    I_LQ(c, 13, 28, static_cast<int32_t>((G.tie_tmpl + 0xf0) - t.gp));  // 0036213c lq t5,-0x2230(gp)
    I_LQ(c, 14, 28, static_cast<int32_t>((G.tie_tmpl + 0x100) - t.gp));  // 00362140 lq t6,-0x2220(gp)
    I_LQ(c, 15, 28, static_cast<int32_t>((G.tie_tmpl + 0x110) - t.gp));  // 00362144 lq t7,-0x2210(gp)
    I_SQ(c, 10, 31, 16128);  // 00362148 sq t2,0x3f00(ra)
    I_SQ(c, 11, 31, 16144);  // 0036214c sq t3,0x3f10(ra)
    I_SQ(c, 12, 31, 16160);  // 00362150 sq t4,0x3f20(ra)
    I_SQ(c, 13, 31, 16176);  // 00362154 sq t5,0x3f30(ra)
    I_SQ(c, 14, 31, 16192);  // 00362158 sq t6,0x3f40(ra)
    I_SQ(c, 15, 31, 16208);  // 0036215c sq t7,0x3f50(ra)
    I_LQ(c, 10, 28, static_cast<int32_t>((G.tie_tmpl + 0xd0) - t.gp));  // 00362160 lq t2,-0x2250(gp)
    I_LQ(c, 11, 28, static_cast<int32_t>((G.tie_tmpl + 0x20) - t.gp));  // 00362164 lq t3,-0x2300(gp)
    I_SQ(c, 10, 31, 16224);  // 00362168 sq t2,0x3f60(ra)
    I_SQ(c, 11, 31, 16240);  // 0036216c sq t3,0x3f70(ra)
    I_LQ(c, 10, 28, static_cast<int32_t>(G.tie_tmpl - t.gp));  // 00362170 lq t2,-0x2320(gp)
    I_LQ(c, 11, 28, static_cast<int32_t>((G.tie_tmpl + 0x10) - t.gp));  // 00362174 lq t3,-0x2310(gp)
    I_LQ(c, 12, 28, static_cast<int32_t>((G.tie_tmpl + 0x40) - t.gp));  // 00362178 lq t4,-0x22e0(gp)
    I_LQ(c, 13, 28, static_cast<int32_t>((G.tie_tmpl + 0x60) - t.gp));  // 0036217c lq t5,-0x22c0(gp)
    I_LQ(c, 14, 28, static_cast<int32_t>((G.tie_tmpl + 0x50) - t.gp));  // 00362180 lq t6,-0x22d0(gp)
    I_LQ(c, 15, 28, static_cast<int32_t>((G.tie_tmpl + 0x70) - t.gp));  // 00362184 lq t7,-0x22b0(gp)
    I_MTSAB(c, 0, 0x4u);  // 00362188 mtsab zero,0x4
    ;  // 0036218c nop 
L_00362190:;
    I_LW(c, 24, 25, 16);  // 00362190 lw t8,0x10(t9)
    I_ADDI(c, 25, 25, 16);  // 00362194 addi t9,t9,0x10
    I_LW(c, 1, 25, 12);  // 00362198 lw at,0xc(t9)
    I_ADDI(c, 2, 31, 4096);  // 0036219c addi v0,ra,0x1000
    br = B_EQ(c, 24, 0);  // 003621a0 beq t8,zero,0x00362b3c /003621a4 lh s6,0x8(t9)
    I_LH(c, 22, 25, 8);
    if (br) { goto L_00362b3c; }
    br = B_EQ(c, 1, 0);  // 003621a8 beq at,zero,0x00362190 /003621ac nop
    ;
    if (br) { goto L_00362190; }
    I_ADD(c, 22, 22, 2);  // 003621b0 add s6,s6,v0
    ;  // 003621b4 nop 
    I_LBU(c, 23, 25, 12);  // 003621b8 lbu s7,0xc(t9)
    ;  // 003621bc nop 
    br = B_EQ(c, 23, 0);  // 003621c0 beq s7,zero,0x003621e8 /003621c4 lbu s5,0xc(t8)
    I_LBU(c, 21, 24, 12);
    if (br) { goto L_003621e8; }
    I_LW(c, 20, 24, 0);  // 003621c8 lw s4,0x0(t8)
    ;  // 003621cc nop 
    I_ADDI(c, 19, 0, 0);  // 003621d0 addi s3,zero,0x0
    I_SLL(c, 21, 21, 4);  // 003621d4 sll s5,s5,0x4
    I_ADD(c, 21, 20, 21);  // 003621d8 add s5,s4,s5
    I_LW(c, 18, 20, 0);  // 003621dc lw s2,0x0(s4)
    ;  // 003621e0 j 0x00362240 /003621e4 nop
    goto L_00362240;
L_003621e8:;
    I_LBU(c, 23, 25, 13);  // 003621e8 lbu s7,0xd(t9)
    ;  // 003621ec nop 
    br = B_EQ(c, 23, 0);  // 003621f0 beq s7,zero,0x00362218 /003621f4 lbu s5,0xd(t8)
    I_LBU(c, 21, 24, 13);
    if (br) { goto L_00362218; }
    I_LW(c, 20, 24, 4);  // 003621f8 lw s4,0x4(t8)
    ;  // 003621fc nop 
    I_ADDI(c, 19, 0, 1);  // 00362200 addi s3,zero,0x1
    I_SLL(c, 21, 21, 4);  // 00362204 sll s5,s5,0x4
    I_ADD(c, 21, 20, 21);  // 00362208 add s5,s4,s5
    I_LW(c, 18, 20, 0);  // 0036220c lw s2,0x0(s4)
    ;  // 00362210 j 0x00362240 /00362214 nop
    goto L_00362240;
L_00362218:;
    I_LBU(c, 23, 25, 14);  // 00362218 lbu s7,0xe(t9)
    ;  // 0036221c nop 
    br = B_EQ(c, 23, 0);  // 00362220 beq s7,zero,0x00362190 /00362224 lbu s5,0xe(t8)
    I_LBU(c, 21, 24, 14);
    if (br) { goto L_00362190; }
    I_LW(c, 20, 24, 8);  // 00362228 lw s4,0x8(t8)
    ;  // 0036222c nop 
    I_ADDI(c, 19, 0, 2);  // 00362230 addi s3,zero,0x2
    I_SLL(c, 21, 21, 4);  // 00362234 sll s5,s5,0x4
    I_ADD(c, 21, 20, 21);  // 00362238 add s5,s4,s5
    I_LW(c, 18, 20, 0);  // 0036223c lw s2,0x0(s4)
L_00362240:;
    I_LW(c, 1, 31, 16256);  // 00362240 lw at,0x3f80(ra)
    I_DADDU(c, 4, 22, 0);  // 00362244 move a0,s6
    I_LW(c, 2, 31, 16260);  // 00362248 lw v0,0x3f84(ra)
    I_DADDU(c, 5, 0, 0);  // 0036224c move a1,zero
    I_LW(c, 3, 31, 16264);  // 00362250 lw v1,0x3f88(ra)
    I_ADDI(c, 16, 31, 10240);  // 00362254 addi s0,ra,0x2800
L_00362258:;
    I_LHU(c, 6, 4, 0);  // 00362258 lhu a2,0x0(a0)
    ;  // 0036225c nop 
    I_LHU(c, 7, 4, 2);  // 00362260 lhu a3,0x2(a0)
    I_ADDI(c, 4, 4, 4);  // 00362264 addi a0,a0,0x4
    I_SLL(c, 6, 6, 5);  // 00362268 sll a2,a2,0x5
    ;  // 0036226c nop 
    I_ADD(c, 6, 1, 6);  // 00362270 add a2,at,a2
    I_SLL(c, 7, 7, 4);  // 00362274 sll a3,a3,0x4
    I_LHU(c, 6, 6, 20);  // 00362278 lhu a2,0x14(a2)
    I_ADD(c, 7, 7, 3);  // 0036227c add a3,a3,v1
    I_ORI(c, 8, 0, 0xffffu);  // 00362280 ori t0,zero,0xffff
    I_ADDI(c, 5, 5, 1);  // 00362284 addi a1,a1,0x1
    br = B_EQ(c, 6, 8);  // 00362288 beq a2,t0,0x003622a0 /0036228c sll a2,a2,0x4
    I_SLL(c, 6, 6, 4);
    if (br) { goto L_003622a0; }
    I_ADD(c, 6, 6, 2);  // 00362290 add a2,a2,v0
    I_SW(c, 7, 16, 0);  // 00362294 sw a3,0x0(s0)
    I_SW(c, 6, 16, 4);  // 00362298 sw a2,0x4(s0)
    I_ADDI(c, 16, 16, 8);  // 0036229c addi s0,s0,0x8
L_003622a0:;
    br = B_NE(c, 5, 23);  // 003622a0 bne a1,s7,0x00362258 /003622a4 andi t0,s0,0x7ff
    I_ANDI(c, 8, 16, 0x7ffu);
    if (br) { goto L_00362258; }
    br = B_EQ(c, 8, 0);  // 003622a8 beq t0,zero,0x00362b14 /003622ac srl t0,t0,0x3
    I_SRL(c, 8, 8, 3);
    if (br) { goto L_00362b14; }
L_003622b0:;
    br = B_EQ(c, 20, 21);  // 003622b0 beq s4,s5,0x00362b14 /003622b4 nop
    ;
    if (br) { goto L_00362b14; }
    I_LBU(c, 1, 20, 4);  // 003622b8 lbu at,0x4(s4)
    I_ADDI(c, 4, 18, 16);  // 003622bc addi a0,s2,0x10
    I_SQ(c, 10, 29, 0);  // 003622c0 sq t2,0x0(sp)
    I_ADDI(c, 30, 30, 16);  // 003622c4 addi s8,s8,0x10
    I_SW(c, 18, 29, 4);  // 003622c8 sw s2,0x4(sp)
    I_ADDI(c, 29, 29, 16);  // 003622cc addi sp,sp,0x10
    I_LW(c, 2, 24, 28);  // 003622d0 lw v0,0x1c(t8)
    I_ADDI(c, 3, 0, 1);  // 003622d4 addi v1,zero,0x1
L_003622d8:;
    I_LW(c, 5, 4, 0);  // 003622d8 lw a1,0x0(a0)
    I_ADDI(c, 4, 4, 4);  // 003622dc addi a0,a0,0x4
    I_SQ(c, 10, 29, 0);  // 003622e0 sq t2,0x0(sp)
    I_ADDI(c, 6, 0, 5);  // 003622e4 addi a2,zero,0x5
    I_SB(c, 6, 29, 0);  // 003622e8 sb a2,0x0(sp)
    I_ADD(c, 5, 5, 2);  // 003622ec add a1,a1,v0
    I_SB(c, 6, 29, 14);  // 003622f0 sb a2,0xe(sp)
    I_ADDI(c, 30, 30, 16);  // 003622f4 addi s8,s8,0x10
    I_SH(c, 3, 29, 12);  // 003622f8 sh v1,0xc(sp)
    I_ADDI(c, 3, 3, 5);  // 003622fc addi v1,v1,0x5
    I_SW(c, 5, 29, 4);  // 00362300 sw a1,0x4(sp)
    I_ADDI(c, 1, 1, -1);  // 00362304 addi at,at,-0x1
    br = B_NE(c, 1, 0);  // 00362308 bne at,zero,0x003622d8 /0036230c addi sp,sp,0x10
    I_ADDI(c, 29, 29, 16);
    if (br) { goto L_003622d8; }
    I_LBU(c, 2, 20, 7);  // 00362310 lbu v0,0x7(s4)
    I_ADDI(c, 1, 18, 32);  // 00362314 addi at,s2,0x20
    I_SQ(c, 11, 29, 0);  // 00362318 sq t3,0x0(sp)
    I_ADDI(c, 3, 3, 16384);  // 0036231c addi v1,v1,0x4000
    I_SW(c, 1, 29, 4);  // 00362320 sw at,0x4(sp)
    ;  // 00362324 nop 
    I_SB(c, 2, 29, 0);  // 00362328 sb v0,0x0(sp)
    I_SLL(c, 2, 2, 2);  // 0036232c sll v0,v0,0x2
    I_SB(c, 2, 29, 14);  // 00362330 sb v0,0xe(sp)
    I_ADDI(c, 30, 30, 16);  // 00362334 addi s8,s8,0x10
    I_SH(c, 3, 29, 12);  // 00362338 sh v1,0xc(sp)
    I_ADDI(c, 29, 29, 16);  // 0036233c addi sp,sp,0x10
    I_LBU(c, 1, 20, 8);  // 00362340 lbu at,0x8(s4)
    ;  // 00362344 nop 
    I_LBU(c, 2, 20, 9);  // 00362348 lbu v0,0x9(s4)
    I_ADDI(c, 30, 30, 32);  // 0036234c addi s8,s8,0x20
    I_SQ(c, 12, 29, 0);  // 00362350 sq t4,0x0(sp)
    I_SLL(c, 1, 1, 4);  // 00362354 sll at,at,0x4
    I_SB(c, 2, 29, 0);  // 00362358 sb v0,0x0(sp)
    I_SLL(c, 2, 2, 1);  // 0036235c sll v0,v0,0x1
    I_SB(c, 2, 29, 14);  // 00362360 sb v0,0xe(sp)
    I_ADD(c, 1, 1, 18);  // 00362364 add at,at,s2
    I_SW(c, 1, 29, 4);  // 00362368 sw at,0x4(sp)
    I_ADDI(c, 29, 29, 16);  // 0036236c addi sp,sp,0x10
    I_LBU(c, 6, 20, 14);  // 00362370 lbu a2,0xe(s4)
    I_LUI(c, 3, 0x1000u);  // 00362374 lui v1,0x1000
    I_SQ(c, 0, 29, 0);  // 00362378 sq zero,0x0(sp)
    I_ANDI(c, 2, 6, 0x2u);  // 0036237c andi v0,a2,0x2
    br = B_NE(c, 2, 0);  // 00362380 bne v0,zero,0x00362540 /00362384 lui at,0x1400
    I_LUI(c, 1, 0x1400u);
    if (br) { goto L_00362540; }
    I_SW(c, 3, 29, 0);  // 00362388 sw v1,0x0(sp)
    I_ORI(c, 1, 1, 0x6u);  // 0036238c ori at,at,0x6
    I_SW(c, 1, 29, 12);  // 00362390 sw at,0xc(sp)
    I_ADDI(c, 29, 29, 16);  // 00362394 addi sp,sp,0x10
L_00362398:;
    I_LBU(c, 9, 20, 10);  // 00362398 lbu t1,0xa(s4)
    I_ADDI(c, 16, 31, 10240);  // 0036239c addi s0,ra,0x2800
    I_LW(c, 18, 20, 16);  // 003623a0 lw s2,0x10(s4)
    I_ADDI(c, 17, 0, 0);  // 003623a4 addi s1,zero,0x0
    I_LBU(c, 6, 20, 11);  // 003623a8 lbu a2,0xb(s4)
    I_ADDI(c, 20, 20, 16);  // 003623ac addi s4,s4,0x10
L_003623b0:;
    I_LW(c, 1, 16, 0);  // 003623b0 lw at,0x0(s0)
    I_ADDI(c, 3, 9, 3);  // 003623b4 addi v1,t1,0x3
    I_LW(c, 2, 16, 4);  // 003623b8 lw v0,0x4(s0)
    I_SRL(c, 3, 3, 2);  // 003623bc srl v1,v1,0x2
    I_SQ(c, 13, 29, 0);  // 003623c0 sq t5,0x0(sp)
    ;  // 003623c4 nop 
    I_SW(c, 1, 29, 4);  // 003623c8 sw at,0x4(sp)
    I_ANDI(c, 4, 29, 0xe00u);  // 003623cc andi a0,sp,0xe00
    I_SQ(c, 14, 29, 16);  // 003623d0 sq t6,0x10(sp)
    I_ADDI(c, 5, 0, 3584);  // 003623d4 addi a1,zero,0xe00
    I_SB(c, 3, 29, 16);  // 003623d8 sb v1,0x10(sp)
    I_SLL(c, 3, 3, 4);  // 003623dc sll v1,v1,0x4
    I_SW(c, 2, 29, 20);  // 003623e0 sw v0,0x14(sp)
    I_ADD(c, 2, 2, 3);  // 003623e4 add v0,v0,v1
    I_SB(c, 9, 29, 30);  // 003623e8 sb t1,0x1e(sp)
    I_ADDI(c, 30, 30, 48);  // 003623ec addi s8,s8,0x30
    I_SQ(c, 15, 29, 32);  // 003623f0 sq t7,0x20(sp)
    I_ADDI(c, 29, 29, 48);  // 003623f4 addi sp,sp,0x30
    I_SW(c, 2, 16, 4);  // 003623f8 sw v0,0x4(s0)
    I_ADDI(c, 16, 16, 8);  // 003623fc addi s0,s0,0x8
    br = B_EQ(c, 4, 5);  // 00362400 beq a0,a1,0x00362580 /00362404 addi s1,s1,0x1
    I_ADDI(c, 17, 17, 1);
    if (br) { goto L_00362580; }
    br = B_NE(c, 17, 8);  // 00362408 bne s1,t0,0x003623b0 /0036240c nop
    ;
    if (br) { goto L_003623b0; }
    br = B_EQ(c, 6, 0);  // 00362410 beq a2,zero,0x003622b0 /00362414 nop
    ;
    if (br) { goto L_003622b0; }
L_00362418:;
    I_ADDI(c, 20, 20, -16);  // 00362418 addi s4,s4,-0x10
    I_LBU(c, 9, 20, 14);  // 0036241c lbu t1,0xe(s4)
    I_ANDI(c, 2, 9, 0x1u);  // 00362420 andi v0,t1,0x1
    ;  // 00362424 nop 
    br = B_NE(c, 2, 0);  // 00362428 bne v0,zero,0x003626c0 /0036242c lw s2,0x0(s4)
    I_LW(c, 18, 20, 0);
    if (br) { goto L_003626c0; }
    I_LW(c, 2, 24, 28);  // 00362430 lw v0,0x1c(t8)
    I_ADDI(c, 3, 0, 3);  // 00362434 addi v1,zero,0x3
    I_LBU(c, 1, 20, 11);  // 00362438 lbu at,0xb(s4)
    I_SLL(c, 1, 1, 4);  // 0036243c sll at,at,0x4
    I_LBU(c, 4, 20, 4);  // 00362440 lbu a0,0x4(s4)
    I_ADD(c, 1, 1, 18);  // 00362444 add at,at,s2
L_00362448:;
    I_LW(c, 5, 1, 0);  // 00362448 lw a1,0x0(at)
    I_ADDI(c, 1, 1, 4);  // 0036244c addi at,at,0x4
    I_SQ(c, 10, 29, 0);  // 00362450 sq t2,0x0(sp)
    I_ADDI(c, 6, 0, 5);  // 00362454 addi a2,zero,0x5
    I_SB(c, 6, 29, 0);  // 00362458 sb a2,0x0(sp)
    I_ADD(c, 5, 5, 2);  // 0036245c add a1,a1,v0
    I_SB(c, 6, 29, 14);  // 00362460 sb a2,0xe(sp)
    I_ADDI(c, 30, 30, 16);  // 00362464 addi s8,s8,0x10
    I_SH(c, 3, 29, 12);  // 00362468 sh v1,0xc(sp)
    I_ADDI(c, 3, 3, 5);  // 0036246c addi v1,v1,0x5
    I_SW(c, 5, 29, 4);  // 00362470 sw a1,0x4(sp)
    I_ADDI(c, 4, 4, -1);  // 00362474 addi a0,a0,-0x1
    br = B_NE(c, 4, 0);  // 00362478 bne a0,zero,0x00362448 /0036247c addi sp,sp,0x10
    I_ADDI(c, 29, 29, 16);
    if (br) { goto L_00362448; }
    I_LQ(c, 2, 31, 16128);  // 00362480 lq v0,0x3f00(ra)
    ;  // 00362484 nop 
    I_LBU(c, 1, 20, 11);  // 00362488 lbu at,0xb(s4)
    I_ADDI(c, 30, 30, 16);  // 0036248c addi s8,s8,0x10
    I_SQ(c, 2, 29, 0);  // 00362490 sq v0,0x0(sp)
    I_SLL(c, 1, 1, 4);  // 00362494 sll at,at,0x4
    I_ADD(c, 1, 1, 18);  // 00362498 add at,at,s2
    ;  // 0036249c nop 
    I_ADDI(c, 1, 1, 16);  // 003624a0 addi at,at,0x10
    ;  // 003624a4 nop 
    I_SW(c, 1, 29, 4);  // 003624a8 sw at,0x4(sp)
    I_ADDI(c, 29, 29, 16);  // 003624ac addi sp,sp,0x10
    br = B_NE(c, 9, 0);  // 003624b0 bne t1,zero,0x00362618 /003624b4 lbu v0,0xf(s4)
    I_LBU(c, 2, 20, 15);
    if (br) { goto L_00362618; }
    I_LQ(c, 3, 31, 16144);  // 003624b8 lq v1,0x3f10(ra)
    I_ADDI(c, 30, 30, 32);  // 003624bc addi s8,s8,0x20
    I_LBU(c, 1, 20, 11);  // 003624c0 lbu at,0xb(s4)
    I_SLL(c, 1, 1, 4);  // 003624c4 sll at,at,0x4
    I_SQ(c, 3, 29, 0);  // 003624c8 sq v1,0x0(sp)
    I_ADD(c, 1, 1, 18);  // 003624cc add at,at,s2
    I_SB(c, 2, 29, 0);  // 003624d0 sb v0,0x0(sp)
    I_ADDI(c, 1, 1, 48);  // 003624d4 addi at,at,0x30
    I_LQ(c, 4, 31, 16160);  // 003624d8 lq a0,0x3f20(ra)
    I_SLL(c, 2, 2, 2);  // 003624dc sll v0,v0,0x2
    I_SB(c, 2, 29, 14);  // 003624e0 sb v0,0xe(sp)
    I_ADDI(c, 20, 20, 16);  // 003624e4 addi s4,s4,0x10
    I_SW(c, 1, 29, 4);  // 003624e8 sw at,0x4(sp)
    I_ADDI(c, 16, 31, 10240);  // 003624ec addi s0,ra,0x2800
    I_SQ(c, 4, 29, 16);  // 003624f0 sq a0,0x10(sp)
    I_ADDI(c, 17, 0, 0);  // 003624f4 addi s1,zero,0x0
    I_LW(c, 18, 20, 0);  // 003624f8 lw s2,0x0(s4)
    I_ADDI(c, 29, 29, 32);  // 003624fc addi sp,sp,0x20
L_00362500:;
    I_LW(c, 1, 16, 0);  // 00362500 lw at,0x0(s0)
    I_ADDI(c, 17, 17, 1);  // 00362504 addi s1,s1,0x1
    I_SQ(c, 13, 29, 0);  // 00362508 sq t5,0x0(sp)
    I_ADDI(c, 16, 16, 8);  // 0036250c addi s0,s0,0x8
    I_SW(c, 1, 29, 4);  // 00362510 sw at,0x4(sp)
    I_ANDI(c, 4, 29, 0xe00u);  // 00362514 andi a0,sp,0xe00
    I_ADDI(c, 5, 0, 3584);  // 00362518 addi a1,zero,0xe00
    I_ADDI(c, 30, 30, 32);  // 0036251c addi s8,s8,0x20
    I_SQ(c, 15, 29, 16);  // 00362520 sq t7,0x10(sp)
    I_ADDI(c, 29, 29, 32);  // 00362524 addi sp,sp,0x20
    br = B_EQ(c, 4, 5);  // 00362528 beq a0,a1,0x003625d0 /0036252c nop
    ;
    if (br) { goto L_003625d0; }
    br = B_NE(c, 17, 8);  // 00362530 bne s1,t0,0x00362500 /00362534 nop
    ;
    if (br) { goto L_00362500; }
    ;  // 00362538 j 0x003622b0 /0036253c nop
    goto L_003622b0;
L_00362540:;
    I_LW(c, 3, 28, static_cast<int32_t>(G.tie_vec_a - t.gp));  // 00362540 lw v1,-0x1c20(gp)
    I_ANDI(c, 6, 6, 0xfcu);  // 00362544 andi a2,a2,0xfc
    I_LQ(c, 1, 31, 16240);  // 00362548 lq at,0x3f70(ra)
    I_SLL(c, 6, 6, 4);  // 0036254c sll a2,a2,0x4
    I_SQ(c, 1, 29, 0);  // 00362550 sq at,0x0(sp)
    I_ADD(c, 3, 6, 3);  // 00362554 add v1,a2,v1
    I_SW(c, 3, 29, 4);  // 00362558 sw v1,0x4(sp)
    I_LUI(c, 3, 0x1000u);  // 0036255c lui v1,0x1000
    I_SQ(c, 0, 29, 16);  // 00362560 sq zero,0x10(sp)
    I_LUI(c, 1, 0x1400u);  // 00362564 lui at,0x1400
    I_SW(c, 3, 29, 16);  // 00362568 sw v1,0x10(sp)
    I_ORI(c, 1, 1, 0x8u);  // 0036256c ori at,at,0x8
    I_SW(c, 1, 29, 28);  // 00362570 sw at,0x1c(sp)
    I_ADDI(c, 30, 30, 16);  // 00362574 addi s8,s8,0x10
    I_ADDI(c, 29, 29, 32);  // 00362578 j 0x00362398 /0036257c addi sp,sp,0x20
    goto L_00362398;
L_00362580:;
    I_ADDI(c, 2, 31, 0);  // 00362580 addi v0,ra,0x0
    I_LUI(c, 4, 0x1001u);  // 00362584 lui a0,0x1001
    I_SUB(c, 1, 29, 2);  // 00362588 sub at,sp,v0
    ;  // 0036258c nop 
    I_SW(c, 2, 4, -12160);  // 00362590 sw v0,-0x2f80(a0)
    I_SUB(c, 3, 30, 1);  // 00362594 sub v1,s8,at
    I_SW(c, 3, 4, -12272);  // 00362598 sw v1,-0x2ff0(a0)
    I_SRL(c, 3, 1, 4);  // 0036259c srl v1,at,0x4
    I_SW(c, 3, 4, -12256);  // 003625a0 sw v1,-0x2fe0(a0)
    I_ORI(c, 3, 0, 0x100u);  // 003625a4 ori v1,zero,0x100
    I_SW(c, 3, 4, -12288);  // 003625a8 sw v1,-0x3000(a0)
    I_DADDU(c, 29, 2, 0);  // 003625ac move sp,v0
    setw(c, 31, F + 0x548u);  // 003625b0 jal 0x00362bf4 /003625b4 nop
    ;
    goto L_00362bf4;
L_003625b8:;
    br = B_NE(c, 17, 8);  // 003625b8 bne s1,t0,0x003623b0 /003625bc nop
    ;
    if (br) { goto L_003623b0; }
    br = B_EQ(c, 6, 0);  // 003625c0 beq a2,zero,0x003622b0 /003625c4 nop
    ;
    if (br) { goto L_003622b0; }
    ;  // 003625c8 j 0x00362418 /003625cc nop
    goto L_00362418;
L_003625d0:;
    I_ADDI(c, 2, 31, 0);  // 003625d0 addi v0,ra,0x0
    I_LUI(c, 4, 0x1001u);  // 003625d4 lui a0,0x1001
    I_SUB(c, 1, 29, 2);  // 003625d8 sub at,sp,v0
    ;  // 003625dc nop 
    I_SW(c, 2, 4, -12160);  // 003625e0 sw v0,-0x2f80(a0)
    I_SUB(c, 3, 30, 1);  // 003625e4 sub v1,s8,at
    I_SW(c, 3, 4, -12272);  // 003625e8 sw v1,-0x2ff0(a0)
    I_SRL(c, 3, 1, 4);  // 003625ec srl v1,at,0x4
    I_SW(c, 3, 4, -12256);  // 003625f0 sw v1,-0x2fe0(a0)
    I_ORI(c, 3, 0, 0x100u);  // 003625f4 ori v1,zero,0x100
    I_SW(c, 3, 4, -12288);  // 003625f8 sw v1,-0x3000(a0)
    I_DADDU(c, 29, 2, 0);  // 003625fc move sp,v0
    setw(c, 31, F + 0x598u);  // 00362600 jal 0x00362bf4 /00362604 nop
    ;
    goto L_00362bf4;
L_00362608:;
    br = B_NE(c, 17, 8);  // 00362608 bne s1,t0,0x00362500 /0036260c nop
    ;
    if (br) { goto L_00362500; }
    ;  // 00362610 j 0x003622b0 /00362614 nop
    goto L_003622b0;
L_00362618:;
    I_SLL(c, 4, 2, 4);  // 00362618 sll a0,v0,0x4
    I_ADD(c, 4, 4, 29);  // 0036261c add a0,a0,sp
    I_ANDI(c, 4, 4, 0xffffu);  // 00362620 andi a0,a0,0xffff
    I_ADDI(c, 4, 4, -3584);  // 00362624 addi a0,a0,-0xe00
    br = B_LEZ(c, 4);  // 00362628 blez a0,0x00362660 /0036262c addi a2,ra,0x0
    I_ADDI(c, 6, 31, 0);
    if (br) { goto L_00362660; }
    I_LUI(c, 4, 0x1001u);  // 00362630 lui a0,0x1001
    I_SUB(c, 1, 29, 6);  // 00362634 sub at,sp,a2
    I_SW(c, 6, 4, -12160);  // 00362638 sw a2,-0x2f80(a0)
    I_SUB(c, 3, 30, 1);  // 0036263c sub v1,s8,at
    I_SW(c, 3, 4, -12272);  // 00362640 sw v1,-0x2ff0(a0)
    I_SRL(c, 3, 1, 4);  // 00362644 srl v1,at,0x4
    I_SW(c, 3, 4, -12256);  // 00362648 sw v1,-0x2fe0(a0)
    I_ORI(c, 3, 0, 0x100u);  // 0036264c ori v1,zero,0x100
    I_SW(c, 3, 4, -12288);  // 00362650 sw v1,-0x3000(a0)
    I_DADDU(c, 29, 6, 0);  // 00362654 move sp,a2
    setw(c, 31, F + 0x5f0u);  // 00362658 jal 0x00362bf4 /0036265c nop
    ;
    goto L_00362bf4;
L_00362660:;
    I_LQ(c, 1, 31, 16224);  // 00362660 lq at,0x3f60(ra)
    I_ADDI(c, 30, 30, 16);  // 00362664 addi s8,s8,0x10
    I_SLL(c, 4, 2, 2);  // 00362668 sll a0,v0,0x2
    I_SQ(c, 1, 29, 0);  // 0036266c sq at,0x0(sp)
    I_SLL(c, 1, 2, 4);  // 00362670 sll at,v0,0x4
    I_SB(c, 2, 29, 0);  // 00362674 sb v0,0x0(sp)
    I_LBU(c, 3, 20, 11);  // 00362678 lbu v1,0xb(s4)
    I_ADD(c, 30, 30, 1);  // 0036267c add s8,s8,at
    I_SB(c, 4, 29, 14);  // 00362680 sb a0,0xe(sp)
    I_SLL(c, 1, 3, 4);  // 00362684 sll at,v1,0x4
    I_ADDI(c, 29, 29, 16);  // 00362688 addi sp,sp,0x10
    I_ADDI(c, 1, 1, 48);  // 0036268c addi at,at,0x30
    setw(c, 31, F + 0x628u);  // 00362690 jal 0x003627f8 /00362694 add at,at,s2
    I_ADD(c, 1, 1, 18);
    goto L_003627f8;
L_00362698:;
    I_LQ(c, 4, 31, 16160);  // 00362698 lq a0,0x3f20(ra)
    I_SQ(c, 4, 29, 0);  // 0036269c sq a0,0x0(sp)
    I_ADDI(c, 29, 29, 16);  // 003626a0 addi sp,sp,0x10
    I_ADDI(c, 30, 30, 16);  // 003626a4 addi s8,s8,0x10
    I_ADDI(c, 20, 20, 16);  // 003626a8 addi s4,s4,0x10
    I_ADDI(c, 16, 31, 10240);  // 003626ac addi s0,ra,0x2800
    I_ADDI(c, 17, 0, 0);  // 003626b0 addi s1,zero,0x0
    I_LW(c, 18, 20, 0);  // 003626b4 lw s2,0x0(s4)
    ;  // 003626b8 j 0x00362500 /003626bc nop
    goto L_00362500;
L_003626c0:;
    I_PCPYLD(c, 21, 21, 0);  // 003626c0 pcpyld s5,s5,zero
    I_LBU(c, 1, 20, 11);  // 003626c4 lbu at,0xb(s4)
    I_SLL(c, 1, 1, 4);  // 003626c8 sll at,at,0x4
    I_ADD(c, 1, 1, 18);  // 003626cc add at,at,s2
    I_LW(c, 2, 24, 28);  // 003626d0 lw v0,0x1c(t8)
    I_ADDI(c, 3, 0, 3);  // 003626d4 addi v1,zero,0x3
    I_LBU(c, 4, 20, 4);  // 003626d8 lbu a0,0x4(s4)
    ;  // 003626dc nop 
L_003626e0:;
    I_LW(c, 5, 1, 0);  // 003626e0 lw a1,0x0(at)
    I_ADDI(c, 1, 1, 4);  // 003626e4 addi at,at,0x4
    I_SQ(c, 10, 29, 0);  // 003626e8 sq t2,0x0(sp)
    I_ADDI(c, 9, 0, 5);  // 003626ec addi t1,zero,0x5
    I_SB(c, 9, 29, 0);  // 003626f0 sb t1,0x0(sp)
    I_ADD(c, 5, 5, 2);  // 003626f4 add a1,a1,v0
    I_SB(c, 9, 29, 14);  // 003626f8 sb t1,0xe(sp)
    I_ADDI(c, 30, 30, 16);  // 003626fc addi s8,s8,0x10
    I_SH(c, 3, 29, 12);  // 00362700 sh v1,0xc(sp)
    I_ADDI(c, 3, 3, 5);  // 00362704 addi v1,v1,0x5
    I_SW(c, 5, 29, 4);  // 00362708 sw a1,0x4(sp)
    I_ADDI(c, 4, 4, -1);  // 0036270c addi a0,a0,-0x1
    br = B_NE(c, 4, 0);  // 00362710 bne a0,zero,0x003626e0 /00362714 addi sp,sp,0x10
    I_ADDI(c, 29, 29, 16);
    if (br) { goto L_003626e0; }
    I_LBU(c, 1, 20, 11);  // 00362718 lbu at,0xb(s4)
    ;  // 0036271c nop 
    I_ADDI(c, 17, 0, 0);  // 00362720 addi s1,zero,0x0
    I_ADDI(c, 30, 30, 32);  // 00362724 addi s8,s8,0x20
    I_LQ(c, 2, 31, 16128);  // 00362728 lq v0,0x3f00(ra)
    I_SLL(c, 1, 1, 4);  // 0036272c sll at,at,0x4
    I_SQ(c, 2, 29, 0);  // 00362730 sq v0,0x0(sp)
    I_ADD(c, 1, 1, 18);  // 00362734 add at,at,s2
    I_LQ(c, 4, 31, 16176);  // 00362738 lq a0,0x3f30(ra)
    I_ADDI(c, 2, 1, 16);  // 0036273c addi v0,at,0x10
    I_SW(c, 2, 29, 4);  // 00362740 sw v0,0x4(sp)
    I_ADDI(c, 16, 31, 10240);  // 00362744 addi s0,ra,0x2800
    I_LW(c, 18, 20, 16);  // 00362748 lw s2,0x10(s4)
    I_ADDI(c, 21, 1, 48);  // 0036274c addi s5,at,0x30
    I_SQ(c, 4, 29, 16);  // 00362750 sq a0,0x10(sp)
    I_ADDI(c, 29, 29, 32);  // 00362754 addi sp,sp,0x20
L_00362758:;
    I_LBU(c, 5, 20, 15);  // 00362758 lbu a1,0xf(s4)
    I_SLL(c, 4, 5, 5);  // 0036275c sll a0,a1,0x5
    I_ADD(c, 4, 4, 29);  // 00362760 add a0,a0,sp
    I_ANDI(c, 4, 4, 0xffffu);  // 00362764 andi a0,a0,0xffff
    I_ADDI(c, 4, 4, -3584);  // 00362768 addi a0,a0,-0xe00
    ;  // 0036276c nop 
    br = B_GTZ(c, 4);  // 00362770 bgtz a0,0x00362ad4 /00362774 nop
    ;
    if (br) { goto L_00362ad4; }
L_00362778:;
    I_LW(c, 3, 16, 0);  // 00362778 lw v1,0x0(s0)
    I_ADDI(c, 17, 17, 1);  // 0036277c addi s1,s1,0x1
    I_SQ(c, 13, 29, 0);  // 00362780 sq t5,0x0(sp)
    I_ADDI(c, 30, 30, 48);  // 00362784 addi s8,s8,0x30
    I_LBU(c, 5, 20, 15);  // 00362788 lbu a1,0xf(s4)
    I_SW(c, 3, 29, 4);  // 0036278c sw v1,0x4(sp)
    I_LQ(c, 1, 31, 16208);  // 00362790 lq at,0x3f50(ra)
    I_SLL(c, 4, 5, 2);  // 00362794 sll a0,a1,0x2
    I_SQ(c, 1, 29, 16);  // 00362798 sq at,0x10(sp)
    I_SLL(c, 9, 5, 1);  // 0036279c sll t1,a1,0x1
    I_SLL(c, 1, 5, 5);  // 003627a0 sll at,a1,0x5
    I_SB(c, 9, 29, 16);  // 003627a4 sb t1,0x10(sp)
    I_SB(c, 4, 29, 30);  // 003627a8 sb a0,0x1e(sp)
    I_ADDI(c, 29, 29, 32);  // 003627ac addi sp,sp,0x20
    setw(c, 31, F + 0x748u);  // 003627b0 jal 0x00362940 /003627b4 add s8,s8,at
    I_ADD(c, 30, 30, 1);
    goto L_00362940;
L_003627b8:;
    I_LQ(c, 2, 31, 16192);  // 003627b8 lq v0,0x3f40(ra)
    I_ADDI(c, 16, 16, 8);  // 003627bc addi s0,s0,0x8
    I_SQ(c, 2, 29, 0);  // 003627c0 sq v0,0x0(sp)
    ;  // 003627c4 nop 
    br = B_NE(c, 17, 8);  // 003627c8 bne s1,t0,0x00362758 /003627cc addi sp,sp,0x10
    I_ADDI(c, 29, 29, 16);
    if (br) { goto L_00362758; }
    I_SQ(c, 0, 29, 0);  // 003627d0 sq zero,0x0(sp)
    I_LUI(c, 1, 0x1000u);  // 003627d4 lui at,0x1000
    I_SW(c, 1, 29, 0);  // 003627d8 sw at,0x0(sp)
    I_LUI(c, 1, 0x1000u);  // 003627dc lui at,0x1000
    I_SW(c, 1, 29, 8);  // 003627e0 sw at,0x8(sp)
    I_ADDI(c, 29, 29, 16);  // 003627e4 addi sp,sp,0x10
    I_ADDI(c, 30, 30, 16);  // 003627e8 addi s8,s8,0x10
    I_ADDI(c, 20, 20, 16);  // 003627ec addi s4,s4,0x10
    I_PCPYUD(c, 21, 21, 0);  // 003627f0 j 0x003622b0 /003627f4 pcpyud s5,s5,zero
    goto L_003622b0;
L_003627f8:;
    I_LW(c, 3, 28, static_cast<int32_t>(G.tie_vec_a - t.gp));  // 003627f8 lw v1,-0x1c20(gp)
    I_ANDI(c, 9, 9, 0xfcu);  // 003627fc andi t1,t1,0xfc
    I_SLL(c, 9, 9, 4);  // 00362800 sll t1,t1,0x4
    I_ADD(c, 3, 9, 3);  // 00362804 add v1,t1,v1
    I_LQC2(c, 2, 3, 0);  // 00362808 lqc2 vf2,0x0(v1)
    I_LQC2(c, 3, 3, 16);  // 0036280c lqc2 vf3,0x10(v1)
    I_LQC2(c, 5, 3, 48);  // 00362810 lqc2 vf5,0x30(v1)
L_00362814:;
    I_ADDI(c, 2, 2, -1);  // 00362814 addi v0,v0,-0x1
    I_LQ(c, 5, 1, 0);  // 00362818 lq a1,0x0(at)
    I_SLL(c, 3, 5, 16);  // 0036281c sll v1,a1,0x10
    I_SRA(c, 9, 5, 16);  // 00362820 sra t1,a1,0x10
    ;  // 00362824 pref 0x0,0x20(at)
    I_SRA(c, 3, 3, 16);  // 00362828 sra v1,v1,0x10
    (void)rc::vu0_xfer(false);  // 0036282c qmtc2 zero,vf0
    I_QFSRV(c, 5, 5, 5);  // 00362830 qfsrv a1,a1,a1
    (void)rc::vu0_xfer(false);  // 00362834 qmtc2 zero,vf0
    I_PEXTLW(c, 3, 9, 3);  // 00362838 pextlw v1,t1,v1
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[3]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0036283c qmtc2 v1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[0])) * (1.0f / 4096.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[1])) * (1.0f / 4096.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[2])) * (1.0f / 4096.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[3])) * (1.0f / 4096.0f)); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; s.vf[1].u[3] = r3; }  // 00362840 vitof12.xyzw vf1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.acc, r_); }  // 00362844 vmulax.xy ACC,vf2,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vadd(c_, vmul(a_, b_))); st4m<3>(s.acc, r_); }  // 00362848 vmadday.xy ACC,vf3,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vadd(c_, vmul(a_, b_))); st4m<3>(s.vf[6], r_); }  // 0036284c vmaddw.xy vf6,vf5,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = ftoi(s.vf[6].u[0], 4096.0f); const uint32_t r1 = ftoi(s.vf[6].u[1], 4096.0f); const uint32_t r2 = ftoi(s.vf[6].u[2], 4096.0f); const uint32_t r3 = ftoi(s.vf[6].u[3], 4096.0f); s.vf[6].u[0] = r0; s.vf[6].u[1] = r1; s.vf[6].u[2] = r2; s.vf[6].u[3] = r3; }  // 00362850 vftoi12.xyzw vf6,vf6
    { const VUState& s = rc::vu0_xfer(false); c.gpr[3].lo = (static_cast<uint64_t>(s.vf[6].u[1]) << 32) | s.vf[6].u[0]; c.gpr[3].hi = (static_cast<uint64_t>(s.vf[6].u[3]) << 32) | s.vf[6].u[2]; }  // 00362854 qmfc2 v1,vf6
    I_PPACH(c, 3, 3, 3);  // 00362858 ppach v1,v1,v1
    I_SW(c, 3, 29, 0);  // 0036285c sw v1,0x0(sp)
    I_SLL(c, 3, 5, 16);  // 00362860 sll v1,a1,0x10
    I_SRA(c, 9, 5, 16);  // 00362864 sra t1,a1,0x10
    I_SRA(c, 3, 3, 16);  // 00362868 sra v1,v1,0x10
    ;  // 0036286c nop 
    (void)rc::vu0_xfer(false);  // 00362870 qmtc2 zero,vf0
    I_QFSRV(c, 5, 5, 5);  // 00362874 qfsrv a1,a1,a1
    (void)rc::vu0_xfer(false);  // 00362878 qmtc2 zero,vf0
    I_PEXTLW(c, 3, 9, 3);  // 0036287c pextlw v1,t1,v1
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[3]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00362880 qmtc2 v1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[0])) * (1.0f / 4096.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[1])) * (1.0f / 4096.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[2])) * (1.0f / 4096.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[3])) * (1.0f / 4096.0f)); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; s.vf[1].u[3] = r3; }  // 00362884 vitof12.xyzw vf1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.acc, r_); }  // 00362888 vmulax.xy ACC,vf2,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vadd(c_, vmul(a_, b_))); st4m<3>(s.acc, r_); }  // 0036288c vmadday.xy ACC,vf3,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vadd(c_, vmul(a_, b_))); st4m<3>(s.vf[6], r_); }  // 00362890 vmaddw.xy vf6,vf5,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = ftoi(s.vf[6].u[0], 4096.0f); const uint32_t r1 = ftoi(s.vf[6].u[1], 4096.0f); const uint32_t r2 = ftoi(s.vf[6].u[2], 4096.0f); const uint32_t r3 = ftoi(s.vf[6].u[3], 4096.0f); s.vf[6].u[0] = r0; s.vf[6].u[1] = r1; s.vf[6].u[2] = r2; s.vf[6].u[3] = r3; }  // 00362894 vftoi12.xyzw vf6,vf6
    { const VUState& s = rc::vu0_xfer(false); c.gpr[3].lo = (static_cast<uint64_t>(s.vf[6].u[1]) << 32) | s.vf[6].u[0]; c.gpr[3].hi = (static_cast<uint64_t>(s.vf[6].u[3]) << 32) | s.vf[6].u[2]; }  // 00362898 qmfc2 v1,vf6
    I_PPACH(c, 3, 3, 3);  // 0036289c ppach v1,v1,v1
    I_SW(c, 3, 29, 4);  // 003628a0 sw v1,0x4(sp)
    I_SLL(c, 3, 5, 16);  // 003628a4 sll v1,a1,0x10
    I_SRA(c, 9, 5, 16);  // 003628a8 sra t1,a1,0x10
    I_SRA(c, 3, 3, 16);  // 003628ac sra v1,v1,0x10
    ;  // 003628b0 nop 
    (void)rc::vu0_xfer(false);  // 003628b4 qmtc2 zero,vf0
    I_QFSRV(c, 5, 5, 5);  // 003628b8 qfsrv a1,a1,a1
    (void)rc::vu0_xfer(false);  // 003628bc qmtc2 zero,vf0
    I_PEXTLW(c, 3, 9, 3);  // 003628c0 pextlw v1,t1,v1
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[3]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 003628c4 qmtc2 v1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[0])) * (1.0f / 4096.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[1])) * (1.0f / 4096.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[2])) * (1.0f / 4096.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[3])) * (1.0f / 4096.0f)); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; s.vf[1].u[3] = r3; }  // 003628c8 vitof12.xyzw vf1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.acc, r_); }  // 003628cc vmulax.xy ACC,vf2,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vadd(c_, vmul(a_, b_))); st4m<3>(s.acc, r_); }  // 003628d0 vmadday.xy ACC,vf3,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vadd(c_, vmul(a_, b_))); st4m<3>(s.vf[6], r_); }  // 003628d4 vmaddw.xy vf6,vf5,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = ftoi(s.vf[6].u[0], 4096.0f); const uint32_t r1 = ftoi(s.vf[6].u[1], 4096.0f); const uint32_t r2 = ftoi(s.vf[6].u[2], 4096.0f); const uint32_t r3 = ftoi(s.vf[6].u[3], 4096.0f); s.vf[6].u[0] = r0; s.vf[6].u[1] = r1; s.vf[6].u[2] = r2; s.vf[6].u[3] = r3; }  // 003628d8 vftoi12.xyzw vf6,vf6
    { const VUState& s = rc::vu0_xfer(false); c.gpr[3].lo = (static_cast<uint64_t>(s.vf[6].u[1]) << 32) | s.vf[6].u[0]; c.gpr[3].hi = (static_cast<uint64_t>(s.vf[6].u[3]) << 32) | s.vf[6].u[2]; }  // 003628dc qmfc2 v1,vf6
    I_PPACH(c, 3, 3, 3);  // 003628e0 ppach v1,v1,v1
    I_SW(c, 3, 29, 8);  // 003628e4 sw v1,0x8(sp)
    I_SLL(c, 3, 5, 16);  // 003628e8 sll v1,a1,0x10
    I_SRA(c, 9, 5, 16);  // 003628ec sra t1,a1,0x10
    I_SRA(c, 3, 3, 16);  // 003628f0 sra v1,v1,0x10
    ;  // 003628f4 nop 
    (void)rc::vu0_xfer(false);  // 003628f8 qmtc2 zero,vf0
    I_PEXTLW(c, 3, 9, 3);  // 003628fc pextlw v1,t1,v1
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[3]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00362900 qmtc2 v1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[0])) * (1.0f / 4096.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[1])) * (1.0f / 4096.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[2])) * (1.0f / 4096.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[3])) * (1.0f / 4096.0f)); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; s.vf[1].u[3] = r3; }  // 00362904 vitof12.xyzw vf1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.acc, r_); }  // 00362908 vmulax.xy ACC,vf2,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vadd(c_, vmul(a_, b_))); st4m<3>(s.acc, r_); }  // 0036290c vmadday.xy ACC,vf3,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vadd(c_, vmul(a_, b_))); st4m<3>(s.vf[6], r_); }  // 00362910 vmaddw.xy vf6,vf5,vf0
    { const VUState& s = rc::vu0_xfer(false); c.gpr[3].lo = (static_cast<uint64_t>(s.vf[6].u[1]) << 32) | s.vf[6].u[0]; c.gpr[3].hi = (static_cast<uint64_t>(s.vf[6].u[3]) << 32) | s.vf[6].u[2]; }  // 00362914 qmfc2 v1,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = ftoi(s.vf[6].u[0], 4096.0f); const uint32_t r1 = ftoi(s.vf[6].u[1], 4096.0f); const uint32_t r2 = ftoi(s.vf[6].u[2], 4096.0f); const uint32_t r3 = ftoi(s.vf[6].u[3], 4096.0f); s.vf[6].u[0] = r0; s.vf[6].u[1] = r1; s.vf[6].u[2] = r2; s.vf[6].u[3] = r3; }  // 00362918 vftoi12.xyzw vf6,vf6
    { const VUState& s = rc::vu0_xfer(false); c.gpr[3].lo = (static_cast<uint64_t>(s.vf[6].u[1]) << 32) | s.vf[6].u[0]; c.gpr[3].hi = (static_cast<uint64_t>(s.vf[6].u[3]) << 32) | s.vf[6].u[2]; }  // 0036291c qmfc2 v1,vf6
    I_PPACH(c, 3, 3, 3);  // 00362920 ppach v1,v1,v1
    I_SW(c, 3, 29, 12);  // 00362924 sw v1,0xc(sp)
    I_ADDI(c, 1, 1, 16);  // 00362928 addi at,at,0x10
    ;  // 0036292c nop 
    br = B_NE(c, 2, 0);  // 00362930 bne v0,zero,0x00362814 /00362934 addi sp,sp,0x10
    I_ADDI(c, 29, 29, 16);
    if (br) { goto L_00362814; }
    { const uint32_t to = W(c, 31);  // 00362938 jr ra /0036293c lui ra,0x7000
      I_LUI(c, 31, 0x7000u);
      switch (to - F) {
      case 0x70u: goto L_003620e0;
      case 0x98u: goto L_00362108;
      case 0x548u: goto L_003625b8;
      case 0x598u: goto L_00362608;
      case 0x5f0u: goto L_00362660;
      case 0x628u: goto L_00362698;
      case 0x748u: goto L_003627b8;
      case 0xa9cu: goto L_00362b0c;
      case 0xb1cu: goto L_00362b8c;
      default: return; } }
L_00362940:;
    I_ADDI(c, 3, 3, 96);  // 00362940 addi v1,v1,0x60
    I_ADD(c, 1, 21, 0);  // 00362944 add at,s5,zero
    I_LQC2(c, 2, 3, 0);  // 00362948 lqc2 vf2,0x0(v1)
    I_LQC2(c, 3, 3, 16);  // 0036294c lqc2 vf3,0x10(v1)
    I_LQC2(c, 4, 3, 32);  // 00362950 lqc2 vf4,0x20(v1)
    I_LQC2(c, 10, 28, static_cast<int32_t>(G.tie_vec_b - t.gp));  // 00362954 lqc2 vf10,-0x1c00(gp)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[2], r_); }  // 00362958 vmulw.xyz vf2,vf2,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[3]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[3], r_); }  // 0036295c vmulw.xyz vf3,vf3,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[4], r_); }  // 00362960 vmulw.xyz vf4,vf4,vf4
    ;  // 00362964 nop 
L_00362968:;
    I_ADDI(c, 5, 5, -1);  // 00362968 addi a1,a1,-0x1
    I_LQ(c, 2, 1, 0);  // 0036296c lq v0,0x0(at)
    I_SLL(c, 3, 2, 21);  // 00362970 sll v1,v0,0x15
    I_SLL(c, 4, 2, 10);  // 00362974 sll a0,v0,0xa
    ;  // 00362978 pref 0x0,0x20(at)
    I_SRA(c, 9, 2, 22);  // 0036297c sra t1,v0,0x16
    I_SRA(c, 3, 3, 19);  // 00362980 sra v1,v1,0x13
    ;  // 00362984 nop 
    (void)rc::vu0_xfer(false);  // 00362988 qmtc2 zero,vf0
    I_QFSRV(c, 2, 2, 2);  // 0036298c qfsrv v0,v0,v0
    I_SLL(c, 9, 9, 3);  // 00362990 sll t1,t1,0x3
    I_SRA(c, 4, 4, 19);  // 00362994 sra a0,a0,0x13
    (void)rc::vu0_xfer(false);  // 00362998 qmtc2 zero,vf0
    I_PEXTLW(c, 3, 4, 3);  // 0036299c pextlw v1,a0,v1
    (void)rc::vu0_xfer(false);  // 003629a0 qmtc2 zero,vf0
    I_PCPYLD(c, 3, 9, 3);  // 003629a4 pcpyld v1,t1,v1
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[3]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 003629a8 qmtc2 v1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[0])) * (1.0f / 4096.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[1])) * (1.0f / 4096.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[2])) * (1.0f / 4096.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[3])) * (1.0f / 4096.0f)); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; s.vf[1].u[3] = r3; }  // 003629ac vitof12.xyzw vf1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.acc, r_); }  // 003629b0 vmulax.xy ACC,vf2,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vadd(c_, vmul(a_, b_))); st4m<3>(s.acc, r_); }  // 003629b4 vmadday.xy ACC,vf3,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vadd(c_, vmul(a_, b_))); st4m<3>(s.vf[6], r_); }  // 003629b8 vmaddz.xy vf6,vf4,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[10]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[6], r_); }  // 003629bc vmulx.xyzw vf6,vf6,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[10]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(a_, b_)); st4m<15>(s.vf[6], r_); }  // 003629c0 vaddy.xyzw vf6,vf6,vf10
    { const VUState& s = rc::vu0_xfer(false); c.gpr[3].lo = (static_cast<uint64_t>(s.vf[6].u[1]) << 32) | s.vf[6].u[0]; c.gpr[3].hi = (static_cast<uint64_t>(s.vf[6].u[3]) << 32) | s.vf[6].u[2]; }  // 003629c4 qmfc2 v1,vf6
    I_SD(c, 3, 29, 0);  // 003629c8 sd v1,0x0(sp)
    I_SLL(c, 3, 2, 21);  // 003629cc sll v1,v0,0x15
    I_SLL(c, 4, 2, 10);  // 003629d0 sll a0,v0,0xa
    I_SRA(c, 9, 2, 22);  // 003629d4 sra t1,v0,0x16
    I_SRA(c, 3, 3, 19);  // 003629d8 sra v1,v1,0x13
    (void)rc::vu0_xfer(false);  // 003629dc qmtc2 zero,vf0
    I_QFSRV(c, 2, 2, 2);  // 003629e0 qfsrv v0,v0,v0
    I_SLL(c, 9, 9, 3);  // 003629e4 sll t1,t1,0x3
    I_SRA(c, 4, 4, 19);  // 003629e8 sra a0,a0,0x13
    (void)rc::vu0_xfer(false);  // 003629ec qmtc2 zero,vf0
    I_PEXTLW(c, 3, 4, 3);  // 003629f0 pextlw v1,a0,v1
    (void)rc::vu0_xfer(false);  // 003629f4 qmtc2 zero,vf0
    I_PCPYLD(c, 3, 9, 3);  // 003629f8 pcpyld v1,t1,v1
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[3]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 003629fc qmtc2 v1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[0])) * (1.0f / 4096.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[1])) * (1.0f / 4096.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[2])) * (1.0f / 4096.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[3])) * (1.0f / 4096.0f)); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; s.vf[1].u[3] = r3; }  // 00362a00 vitof12.xyzw vf1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.acc, r_); }  // 00362a04 vmulax.xy ACC,vf2,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vadd(c_, vmul(a_, b_))); st4m<3>(s.acc, r_); }  // 00362a08 vmadday.xy ACC,vf3,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vadd(c_, vmul(a_, b_))); st4m<3>(s.vf[6], r_); }  // 00362a0c vmaddz.xy vf6,vf4,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[10]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[6], r_); }  // 00362a10 vmulx.xyzw vf6,vf6,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[10]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(a_, b_)); st4m<15>(s.vf[6], r_); }  // 00362a14 vaddy.xyzw vf6,vf6,vf10
    { const VUState& s = rc::vu0_xfer(false); c.gpr[3].lo = (static_cast<uint64_t>(s.vf[6].u[1]) << 32) | s.vf[6].u[0]; c.gpr[3].hi = (static_cast<uint64_t>(s.vf[6].u[3]) << 32) | s.vf[6].u[2]; }  // 00362a18 qmfc2 v1,vf6
    I_SD(c, 3, 29, 8);  // 00362a1c sd v1,0x8(sp)
    I_SLL(c, 3, 2, 21);  // 00362a20 sll v1,v0,0x15
    I_SLL(c, 4, 2, 10);  // 00362a24 sll a0,v0,0xa
    I_SRA(c, 9, 2, 22);  // 00362a28 sra t1,v0,0x16
    I_SRA(c, 3, 3, 19);  // 00362a2c sra v1,v1,0x13
    (void)rc::vu0_xfer(false);  // 00362a30 qmtc2 zero,vf0
    I_QFSRV(c, 2, 2, 2);  // 00362a34 qfsrv v0,v0,v0
    I_SLL(c, 9, 9, 3);  // 00362a38 sll t1,t1,0x3
    I_SRA(c, 4, 4, 19);  // 00362a3c sra a0,a0,0x13
    (void)rc::vu0_xfer(false);  // 00362a40 qmtc2 zero,vf0
    I_PEXTLW(c, 3, 4, 3);  // 00362a44 pextlw v1,a0,v1
    (void)rc::vu0_xfer(false);  // 00362a48 qmtc2 zero,vf0
    I_PCPYLD(c, 3, 9, 3);  // 00362a4c pcpyld v1,t1,v1
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[3]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00362a50 qmtc2 v1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[0])) * (1.0f / 4096.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[1])) * (1.0f / 4096.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[2])) * (1.0f / 4096.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[3])) * (1.0f / 4096.0f)); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; s.vf[1].u[3] = r3; }  // 00362a54 vitof12.xyzw vf1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.acc, r_); }  // 00362a58 vmulax.xy ACC,vf2,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vadd(c_, vmul(a_, b_))); st4m<3>(s.acc, r_); }  // 00362a5c vmadday.xy ACC,vf3,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vadd(c_, vmul(a_, b_))); st4m<3>(s.vf[6], r_); }  // 00362a60 vmaddz.xy vf6,vf4,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[10]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[6], r_); }  // 00362a64 vmulx.xyzw vf6,vf6,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[10]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(a_, b_)); st4m<15>(s.vf[6], r_); }  // 00362a68 vaddy.xyzw vf6,vf6,vf10
    { const VUState& s = rc::vu0_xfer(false); c.gpr[3].lo = (static_cast<uint64_t>(s.vf[6].u[1]) << 32) | s.vf[6].u[0]; c.gpr[3].hi = (static_cast<uint64_t>(s.vf[6].u[3]) << 32) | s.vf[6].u[2]; }  // 00362a6c qmfc2 v1,vf6
    I_SD(c, 3, 29, 16);  // 00362a70 sd v1,0x10(sp)
    I_SLL(c, 3, 2, 21);  // 00362a74 sll v1,v0,0x15
    I_SLL(c, 4, 2, 10);  // 00362a78 sll a0,v0,0xa
    I_SRA(c, 9, 2, 22);  // 00362a7c sra t1,v0,0x16
    I_SRA(c, 3, 3, 19);  // 00362a80 sra v1,v1,0x13
    I_SLL(c, 9, 9, 3);  // 00362a84 sll t1,t1,0x3
    I_SRA(c, 4, 4, 19);  // 00362a88 sra a0,a0,0x13
    (void)rc::vu0_xfer(false);  // 00362a8c qmtc2 zero,vf0
    I_PEXTLW(c, 3, 4, 3);  // 00362a90 pextlw v1,a0,v1
    (void)rc::vu0_xfer(false);  // 00362a94 qmtc2 zero,vf0
    I_PCPYLD(c, 3, 9, 3);  // 00362a98 pcpyld v1,t1,v1
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[3]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00362a9c qmtc2 v1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[0])) * (1.0f / 4096.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[1])) * (1.0f / 4096.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[2])) * (1.0f / 4096.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[3])) * (1.0f / 4096.0f)); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; s.vf[1].u[3] = r3; }  // 00362aa0 vitof12.xyzw vf1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.acc, r_); }  // 00362aa4 vmulax.xy ACC,vf2,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vadd(c_, vmul(a_, b_))); st4m<3>(s.acc, r_); }  // 00362aa8 vmadday.xy ACC,vf3,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vadd(c_, vmul(a_, b_))); st4m<3>(s.vf[6], r_); }  // 00362aac vmaddz.xy vf6,vf4,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[10]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[6], r_); }  // 00362ab0 vmulx.xyzw vf6,vf6,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[10]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(a_, b_)); st4m<15>(s.vf[6], r_); }  // 00362ab4 vaddy.xyzw vf6,vf6,vf10
    { const VUState& s = rc::vu0_xfer(false); c.gpr[3].lo = (static_cast<uint64_t>(s.vf[6].u[1]) << 32) | s.vf[6].u[0]; c.gpr[3].hi = (static_cast<uint64_t>(s.vf[6].u[3]) << 32) | s.vf[6].u[2]; }  // 00362ab8 qmfc2 v1,vf6
    I_SD(c, 3, 29, 24);  // 00362abc sd v1,0x18(sp)
    I_ADDI(c, 1, 1, 16);  // 00362ac0 addi at,at,0x10
    br = B_NE(c, 5, 0);  // 00362ac4 bne a1,zero,0x00362968 /00362ac8 addi sp,sp,0x20
    I_ADDI(c, 29, 29, 32);
    if (br) { goto L_00362968; }
    { const uint32_t to = W(c, 31);  // 00362acc jr ra /00362ad0 lui ra,0x7000
      I_LUI(c, 31, 0x7000u);
      switch (to - F) {
      case 0x70u: goto L_003620e0;
      case 0x98u: goto L_00362108;
      case 0x548u: goto L_003625b8;
      case 0x598u: goto L_00362608;
      case 0x5f0u: goto L_00362660;
      case 0x628u: goto L_00362698;
      case 0x748u: goto L_003627b8;
      case 0xa9cu: goto L_00362b0c;
      case 0xb1cu: goto L_00362b8c;
      default: return; } }
L_00362ad4:;
    I_ADDI(c, 2, 31, 0);  // 00362ad4 addi v0,ra,0x0
    I_LUI(c, 4, 0x1001u);  // 00362ad8 lui a0,0x1001
    I_SUB(c, 1, 29, 2);  // 00362adc sub at,sp,v0
    ;  // 00362ae0 nop 
    I_SW(c, 2, 4, -12160);  // 00362ae4 sw v0,-0x2f80(a0)
    I_SUB(c, 3, 30, 1);  // 00362ae8 sub v1,s8,at
    I_SW(c, 3, 4, -12272);  // 00362aec sw v1,-0x2ff0(a0)
    I_SRL(c, 3, 1, 4);  // 00362af0 srl v1,at,0x4
    I_SW(c, 3, 4, -12256);  // 00362af4 sw v1,-0x2fe0(a0)
    I_ORI(c, 3, 0, 0x100u);  // 00362af8 ori v1,zero,0x100
    I_SW(c, 3, 4, -12288);  // 00362afc sw v1,-0x3000(a0)
    I_DADDU(c, 29, 2, 0);  // 00362b00 move sp,v0
    setw(c, 31, F + 0xa9cu);  // 00362b04 jal 0x00362bf4 /00362b08 nop
    ;
    goto L_00362bf4;
L_00362b0c:;
    ;  // 00362b0c j 0x00362778 /00362b10 nop
    goto L_00362778;
L_00362b14:;
    I_SLL(c, 23, 23, 2);  // 00362b14 sll s7,s7,0x2
    ;  // 00362b18 nop 
    I_ADD(c, 22, 22, 23);  // 00362b1c add s6,s6,s7
    I_ADDI(c, 19, 19, -1);  // 00362b20 addi s3,s3,-0x1
    br = B_GTZ(c, 19);  // 00362b24 bgtz s3,0x00362190 /00362b28 nop
    ;
    if (br) { goto L_00362190; }
    br = B_EQ(c, 19, 0);  // 00362b2c beq s3,zero,0x00362218 /00362b30 nop
    ;
    if (br) { goto L_00362218; }
    ;  // 00362b34 j 0x003621e8 /00362b38 nop
    goto L_003621e8;
L_00362b3c:;
    I_SQ(c, 0, 29, 0);  // 00362b3c sq zero,0x0(sp)
    I_LUI(c, 1, 0x1000u);  // 00362b40 lui at,0x1000
    I_SW(c, 1, 29, 0);  // 00362b44 sw at,0x0(sp)
    I_LUI(c, 1, 0x1300u);  // 00362b48 lui at,0x1300
    I_SW(c, 1, 29, 8);  // 00362b4c sw at,0x8(sp)
    I_ADDI(c, 29, 29, 16);  // 00362b50 addi sp,sp,0x10
    I_ADDI(c, 30, 30, 16);  // 00362b54 addi s8,s8,0x10
    ;  // 00362b58 nop 
    I_ADDI(c, 2, 31, 0);  // 00362b5c addi v0,ra,0x0
    I_LUI(c, 4, 0x1001u);  // 00362b60 lui a0,0x1001
    I_SUB(c, 1, 29, 2);  // 00362b64 sub at,sp,v0
    ;  // 00362b68 nop 
    I_SW(c, 2, 4, -12160);  // 00362b6c sw v0,-0x2f80(a0)
    I_SUB(c, 3, 30, 1);  // 00362b70 sub v1,s8,at
    I_SW(c, 3, 4, -12272);  // 00362b74 sw v1,-0x2ff0(a0)
    I_SRL(c, 3, 1, 4);  // 00362b78 srl v1,at,0x4
    I_SW(c, 3, 4, -12256);  // 00362b7c sw v1,-0x2fe0(a0)
    I_ORI(c, 3, 0, 0x100u);  // 00362b80 ori v1,zero,0x100
    setw(c, 31, F + 0xb1cu);  // 00362b84 jal 0x00362bf4 /00362b88 sw v1,-0x3000(a0)
    I_SW(c, 3, 4, -12288);
    goto L_00362bf4;
L_00362b8c:;
    I_SW(c, 30, 28, static_cast<int32_t>(G.packet_cursor - t.gp));  // 00362b8c sw s8,0x3cd8(gp)
    ;  // 00362b90 nop 
L_00362b94:;
    I_LUI(c, 1, 0x7000u);  // 00362b94 lui at,0x7000
    I_LD(c, 31, 1, 16376);  // 00362b98 ld ra,0x3ff8(at)
    I_LD(c, 30, 1, 16368);  // 00362b9c ld s8,0x3ff0(at)
    I_LD(c, 29, 1, 16360);  // 00362ba0 ld sp,0x3fe8(at)
    I_LD(c, 23, 1, 16352);  // 00362ba4 ld s7,0x3fe0(at)
    I_LD(c, 22, 1, 16344);  // 00362ba8 ld s6,0x3fd8(at)
    I_LD(c, 21, 1, 16336);  // 00362bac ld s5,0x3fd0(at)
    I_LD(c, 20, 1, 16328);  // 00362bb0 ld s4,0x3fc8(at)
    I_LD(c, 19, 1, 16320);  // 00362bb4 ld s3,0x3fc0(at)
    I_LD(c, 18, 1, 16312);  // 00362bb8 ld s2,0x3fb8(at)
    I_LD(c, 17, 1, 16304);  // 00362bbc ld s1,0x3fb0(at)
    I_LD(c, 16, 1, 16296);  // 00362bc0 ld s0,0x3fa8(at)
    { const uint32_t to = W(c, 31);  // 00362bc4 jr ra /00362bc8 nop
      ;
      switch (to - F) {
      case 0x70u: goto L_003620e0;
      case 0x98u: goto L_00362108;
      case 0x548u: goto L_003625b8;
      case 0x598u: goto L_00362608;
      case 0x5f0u: goto L_00362660;
      case 0x628u: goto L_00362698;
      case 0x748u: goto L_003627b8;
      case 0xa9cu: goto L_00362b0c;
      case 0xb1cu: goto L_00362b8c;
      default: return; } }
L_00362bcc:;
    I_LW(c, 1, 4, -11264);  // 00362bcc lw at,-0x2c00(a0)
    ;  // 00362bd0 nop 
    ;  // 00362bd4 nop 
    ;  // 00362bd8 nop 
    I_ANDI(c, 1, 1, 0x100u);  // 00362bdc andi at,at,0x100
    ;  // 00362be0 nop 
    br = B_NE(c, 1, 0);  // 00362be4 bne at,zero,0x00362bcc /00362be8 nop
    ;
    if (br) { goto L_00362bcc; }
    { const uint32_t to = W(c, 31);  // 00362bec jr ra /00362bf0 lui ra,0x7000
      I_LUI(c, 31, 0x7000u);
      switch (to - F) {
      case 0x70u: goto L_003620e0;
      case 0x98u: goto L_00362108;
      case 0x548u: goto L_003625b8;
      case 0x598u: goto L_00362608;
      case 0x5f0u: goto L_00362660;
      case 0x628u: goto L_00362698;
      case 0x748u: goto L_003627b8;
      case 0xa9cu: goto L_00362b0c;
      case 0xb1cu: goto L_00362b8c;
      default: return; } }
L_00362bf4:;
    I_LW(c, 1, 4, -12288);  // 00362bf4 lw at,-0x3000(a0)
    ;  // 00362bf8 nop 
    ;  // 00362bfc nop 
    ;  // 00362c00 nop 
    I_ANDI(c, 1, 1, 0x100u);  // 00362c04 andi at,at,0x100
    ;  // 00362c08 nop 
    br = B_NE(c, 1, 0);  // 00362c0c bne at,zero,0x00362bf4 /00362c10 nop
    ;
    if (br) { goto L_00362bf4; }
    { const uint32_t to = W(c, 31);  // 00362c14 jr ra /00362c18 lui ra,0x7000
      I_LUI(c, 31, 0x7000u);
      switch (to - F) {
      case 0x70u: goto L_003620e0;
      case 0x98u: goto L_00362108;
      case 0x548u: goto L_003625b8;
      case 0x598u: goto L_00362608;
      case 0x5f0u: goto L_00362660;
      case 0x628u: goto L_00362698;
      case 0x748u: goto L_003627b8;
      case 0xa9cu: goto L_00362b0c;
      case 0xb1cu: goto L_00362b8c;
      default: return; } }
    ;  // 00362c1c nop 
    // (not reached: the last block jumps back or returns)
}

// RC2's third stage: the second VU1 program's chain (tie_vu1b) and the chain of list b, as world_tie_chain_a's (its
// subroutines through the table: tie_chain_sub1, tie_chain_sub2, tie_wait_from_spr; its own DMA waits L1 0x363494,
// 0x3634bc).
// orig: L1:0x00362c20 (L22 0x370278, front 0x2f2a38)
void world_tie_chain_b(Ctx& c) {
    const ImageTable& t = image_row("world_tie_chain_b");
    const ImageTable::Globals& G = t.g;
    (void)G;
    const uint32_t F = t.f.world_tie_chain_b;
    bool br = false; (void)br;
    I_LUI(c, 1, 0x7000u);  // 00362c20 lui at,0x7000
    I_SD(c, 31, 1, 16376);  // 00362c24 sd ra,0x3ff8(at)
    I_SD(c, 30, 1, 16368);  // 00362c28 sd s8,0x3ff0(at)
    I_SD(c, 29, 1, 16360);  // 00362c2c sd sp,0x3fe8(at)
    I_SD(c, 23, 1, 16352);  // 00362c30 sd s7,0x3fe0(at)
    I_SD(c, 22, 1, 16344);  // 00362c34 sd s6,0x3fd8(at)
    I_SD(c, 21, 1, 16336);  // 00362c38 sd s5,0x3fd0(at)
    I_SD(c, 20, 1, 16328);  // 00362c3c sd s4,0x3fc8(at)
    I_SD(c, 19, 1, 16320);  // 00362c40 sd s3,0x3fc0(at)
    I_SD(c, 18, 1, 16312);  // 00362c44 sd s2,0x3fb8(at)
    I_SD(c, 17, 1, 16304);  // 00362c48 sd s1,0x3fb0(at)
    I_SD(c, 16, 1, 16296);  // 00362c4c sd s0,0x3fa8(at)
    I_LUI(c, 31, 0x7000u);  // 00362c50 lui ra,0x7000
    I_LW(c, 30, 28, static_cast<int32_t>(G.packet_cursor - t.gp));  // 00362c54 lw s8,0x3cd8(gp)
    I_ADDI(c, 29, 31, 0);  // 00362c58 addi sp,ra,0x0
    I_LW(c, 25, 28, static_cast<int32_t>(G.tie_list_b_n - t.gp));  // 00362c5c lw t9,0x3c08(gp)
    I_ADDI(c, 24, 31, 4096);  // 00362c60 addi t8,ra,0x1000
    ;  // 00362c64 nop 
    I_LW(c, 1, 28, static_cast<int32_t>(G.tie_inst - t.gp));  // 00362c68 lw at,0x3be4(gp)
    I_LW(c, 2, 28, static_cast<int32_t>(G.tie_classes_p - t.gp));  // 00362c6c lw v0,0x3bf4(gp)
    I_LW(c, 3, 28, static_cast<int32_t>(G.tie_word_be8 - t.gp));  // 00362c70 lw v1,0x3bf8(gp)
    I_SW(c, 1, 31, 16256);  // 00362c74 sw at,0x3f80(ra)
    I_SW(c, 2, 31, 16260);  // 00362c78 sw v0,0x3f84(ra)
    I_SW(c, 3, 31, 16264);  // 00362c7c sw v1,0x3f88(ra)
    br = B_EQ(c, 25, 0);  // 00362c80 beq t9,zero,0x0036345c /00362c84 add t9,t8,t9
    I_ADD(c, 25, 24, 25);
    if (br) { goto L_0036345c; }
    I_SQ(c, 0, 29, 0);  // 00362c88 sq zero,0x0(sp)
    c.set32(2, static_cast<int32_t>(hi(G.tie_vu1b_size)));  // 00362c8c lui v0,0x11
    I_ADDIU(c, 2, 2, lo(G.tie_vu1b_size));  // 00362c90 addiu v0,v0,-0x5010
    c.set32(1, static_cast<int32_t>(hi(G.tie_vu1b)));  // 00362c94 lui at,0x11
    I_ADDIU(c, 1, 1, lo(G.tie_vu1b));  // 00362c98 addiu at,at,-0x5000
    I_LW(c, 2, 2, 0);  // 00362c9c lw v0,0x0(v0)
    I_SW(c, 1, 29, 4);  // 00362ca0 sw at,0x4(sp)
    I_LUI(c, 1, 0x3000u);  // 00362ca4 lui at,0x3000
    I_SW(c, 1, 29, 0);  // 00362ca8 sw at,0x0(sp)
    I_ADDI(c, 30, 30, 16);  // 00362cac addi s8,s8,0x10
    I_SH(c, 2, 29, 0);  // 00362cb0 sh v0,0x0(sp)
    I_ADDI(c, 29, 29, 16);  // 00362cb4 addi sp,sp,0x10
    c.set32(1, static_cast<int32_t>(hi(G.tie_depth_b)));  // 00362cb8 lui at,0x29
    I_ADDIU(c, 1, 1, lo(G.tie_depth_b));  // 00362cbc addiu at,at,-0x2e10
    I_LQ(c, 2, 1, 0);  // 00362cc0 lq v0,0x0(at)
    I_LQ(c, 3, 1, 16);  // 00362cc4 lq v1,0x10(at)
    I_LQ(c, 4, 1, 32);  // 00362cc8 lq a0,0x20(at)
    I_LQ(c, 5, 1, 48);  // 00362ccc lq a1,0x30(at)
    I_LQ(c, 6, 1, 64);  // 00362cd0 lq a2,0x40(at)
    I_LQ(c, 7, 1, 80);  // 00362cd4 lq a3,0x50(at)
    I_LQ(c, 8, 1, 96);  // 00362cd8 lq t0,0x60(at)
    I_LQ(c, 9, 1, 112);  // 00362cdc lq t1,0x70(at)
    I_LQ(c, 10, 1, 128);  // 00362ce0 lq t2,0x80(at)
    ;  // 00362ce4 nop 
    I_SQ(c, 2, 29, 0);  // 00362ce8 sq v0,0x0(sp)
    I_SQ(c, 3, 29, 16);  // 00362cec sq v1,0x10(sp)
    I_SQ(c, 4, 29, 32);  // 00362cf0 sq a0,0x20(sp)
    I_SQ(c, 5, 29, 48);  // 00362cf4 sq a1,0x30(sp)
    I_SQ(c, 6, 29, 64);  // 00362cf8 sq a2,0x40(sp)
    I_SQ(c, 7, 29, 80);  // 00362cfc sq a3,0x50(sp)
    I_SQ(c, 8, 29, 96);  // 00362d00 sq t0,0x60(sp)
    I_SQ(c, 9, 29, 112);  // 00362d04 sq t1,0x70(sp)
    I_SQ(c, 10, 29, 128);  // 00362d08 sq t2,0x80(sp)
    ;  // 00362d0c nop 
    I_ADDI(c, 29, 29, 144);  // 00362d10 addi sp,sp,0x90
    I_ADDI(c, 30, 30, 144);  // 00362d14 addi s8,s8,0x90
    I_LUI(c, 4, 0x1001u);  // 00362d18 lui a0,0x1001
    I_ORI(c, 5, 0, 0x100u);  // 00362d1c ori a1,zero,0x100
    I_LW(c, 3, 28, static_cast<int32_t>(G.tie_list_b_n - t.gp));  // 00362d20 lw v1,0x3c08(gp)
    c.set32(2, static_cast<int32_t>(hi(G.tie_list_b)));  // 00362d24 lui v0,0x23
    I_ADDIU(c, 2, 2, lo(G.tie_list_b));  // 00362d28 addiu v0,v0,-0x4f00
    I_ADDI(c, 1, 31, 4096);  // 00362d2c addi at,ra,0x1000
    I_SW(c, 1, 4, -11136);  // 00362d30 sw at,-0x2b80(a0)
    I_SRL(c, 3, 3, 4);  // 00362d34 srl v1,v1,0x4
    I_SW(c, 2, 4, -11248);  // 00362d38 sw v0,-0x2bf0(a0)
    ;  // 00362d3c nop 
    I_SW(c, 3, 4, -11232);  // 00362d40 sw v1,-0x2be0(a0)
    I_SW(c, 5, 4, -11264);  // 00362d44 sw a1,-0x2c00(a0)
    setw(c, 31, F + 0x130u);  // 00362d48 jal 0x00363494 /00362d4c nop
    ;
    goto L_00363494;
L_00362d50:;
    I_LQ(c, 10, 28, static_cast<int32_t>((G.tie_tmpl + 0xb0) - t.gp));  // 00362d50 lq t2,-0x2270(gp)
    I_LQ(c, 11, 28, static_cast<int32_t>((G.tie_tmpl + 0xc0) - t.gp));  // 00362d54 lq t3,-0x2260(gp)
    I_LQ(c, 12, 28, static_cast<int32_t>((G.tie_tmpl + 0xe0) - t.gp));  // 00362d58 lq t4,-0x2240(gp)
    I_LQ(c, 13, 28, static_cast<int32_t>((G.tie_tmpl + 0xf0) - t.gp));  // 00362d5c lq t5,-0x2230(gp)
    I_LQ(c, 14, 28, static_cast<int32_t>((G.tie_tmpl + 0x100) - t.gp));  // 00362d60 lq t6,-0x2220(gp)
    I_LQ(c, 15, 28, static_cast<int32_t>((G.tie_tmpl + 0x110) - t.gp));  // 00362d64 lq t7,-0x2210(gp)
    I_SQ(c, 10, 31, 16128);  // 00362d68 sq t2,0x3f00(ra)
    I_SQ(c, 11, 31, 16144);  // 00362d6c sq t3,0x3f10(ra)
    I_SQ(c, 12, 31, 16160);  // 00362d70 sq t4,0x3f20(ra)
    I_SQ(c, 13, 31, 16176);  // 00362d74 sq t5,0x3f30(ra)
    I_SQ(c, 14, 31, 16192);  // 00362d78 sq t6,0x3f40(ra)
    I_SQ(c, 15, 31, 16208);  // 00362d7c sq t7,0x3f50(ra)
    I_LQ(c, 10, 28, static_cast<int32_t>((G.tie_tmpl + 0xd0) - t.gp));  // 00362d80 lq t2,-0x2250(gp)
    c.set32(11, static_cast<int32_t>(hi((G.tie_tmpl + 0x30))));  // 00362d84 lui t3,0x1b
    I_LQ(c, 11, 11, lo((G.tie_tmpl + 0x30)));  // 00362d88 lq t3,-0x3300(t3)
    I_SQ(c, 10, 31, 16224);  // 00362d8c sq t2,0x3f60(ra)
    I_SQ(c, 11, 31, 16240);  // 00362d90 sq t3,0x3f70(ra)
    I_LQ(c, 10, 28, static_cast<int32_t>(G.tie_tmpl - t.gp));  // 00362d94 lq t2,-0x2320(gp)
    I_LQ(c, 11, 28, static_cast<int32_t>((G.tie_tmpl + 0x10) - t.gp));  // 00362d98 lq t3,-0x2310(gp)
    I_LQ(c, 12, 28, static_cast<int32_t>((G.tie_tmpl + 0x40) - t.gp));  // 00362d9c lq t4,-0x22e0(gp)
    I_LQ(c, 13, 28, static_cast<int32_t>((G.tie_tmpl + 0x60) - t.gp));  // 00362da0 lq t5,-0x22c0(gp)
    I_LQ(c, 14, 28, static_cast<int32_t>((G.tie_tmpl + 0x50) - t.gp));  // 00362da4 lq t6,-0x22d0(gp)
    I_LQ(c, 15, 28, static_cast<int32_t>((G.tie_tmpl + 0x70) - t.gp));  // 00362da8 lq t7,-0x22b0(gp)
    I_LQ(c, 16, 28, static_cast<int32_t>((G.tie_tmpl + 0x80) - t.gp));  // 00362dac lq s0,-0x22a0(gp)
    I_MTSAB(c, 0, 0x4u);  // 00362db0 mtsab zero,0x4
L_00362db4:;
    br = B_EQ(c, 24, 25);  // 00362db4 beq t8,t9,0x003633fc /00362db8 lw s3,0x4(t8)
    I_LW(c, 19, 24, 4);
    if (br) { goto L_003633fc; }
    I_LW(c, 1, 31, 16256);  // 00362dbc lw at,0x3f80(ra)
    I_LW(c, 2, 31, 16260);  // 00362dc0 lw v0,0x3f84(ra)
    I_LW(c, 3, 31, 16264);  // 00362dc4 lw v1,0x3f88(ra)
    ;  // 00362dc8 nop 
    I_LW(c, 21, 24, 12);  // 00362dcc lw s5,0xc(t8)
    I_LW(c, 20, 24, 8);  // 00362dd0 lw s4,0x8(t8)
    I_LW(c, 18, 20, 0);  // 00362dd4 lw s2,0x0(s4)
    I_SLL(c, 21, 21, 4);  // 00362dd8 sll s5,s5,0x4
    I_ADD(c, 21, 21, 20);  // 00362ddc add s5,s5,s4
    I_ADDI(c, 23, 31, 5120);  // 00362de0 addi s7,ra,0x1400
L_00362de4:;
    I_LHU(c, 6, 24, 0);  // 00362de4 lhu a2,0x0(t8)
    ;  // 00362de8 nop 
    I_LHU(c, 7, 24, 2);  // 00362dec lhu a3,0x2(t8)
    I_ADDI(c, 24, 24, 16);  // 00362df0 addi t8,t8,0x10
    I_SLL(c, 6, 6, 5);  // 00362df4 sll a2,a2,0x5
    ;  // 00362df8 nop 
    I_ADD(c, 6, 1, 6);  // 00362dfc add a2,at,a2
    I_SLL(c, 7, 7, 4);  // 00362e00 sll a3,a3,0x4
    I_LHU(c, 6, 6, 20);  // 00362e04 lhu a2,0x14(a2)
    I_ADD(c, 7, 7, 3);  // 00362e08 add a3,a3,v1
    I_LW(c, 4, 24, 8);  // 00362e0c lw a0,0x8(t8)
    I_ORI(c, 5, 0, 0xffffu);  // 00362e10 ori a1,zero,0xffff
    br = B_EQ(c, 6, 5);  // 00362e14 beq a2,a1,0x00362e2c /00362e18 sll a2,a2,0x4
    I_SLL(c, 6, 6, 4);
    if (br) { goto L_00362e2c; }
    I_SW(c, 7, 23, 0);  // 00362e1c sw a3,0x0(s7)
    I_ADD(c, 6, 6, 2);  // 00362e20 add a2,a2,v0
    I_SW(c, 6, 23, 4);  // 00362e24 sw a2,0x4(s7)
    I_ADDI(c, 23, 23, 8);  // 00362e28 addi s7,s7,0x8
L_00362e2c:;
    br = B_EQ(c, 24, 25);  // 00362e2c beq t8,t9,0x00362e3c /00362e30 andi a1,s7,0x3ff
    I_ANDI(c, 5, 23, 0x3ffu);
    if (br) { goto L_00362e3c; }
    br = B_EQ(c, 4, 20);  // 00362e34 beq a0,s4,0x00362de4 /00362e38 nop
    ;
    if (br) { goto L_00362de4; }
L_00362e3c:;
    br = B_EQ(c, 5, 0);  // 00362e3c beq a1,zero,0x00362db4 /00362e40 nop
    ;
    if (br) { goto L_00362db4; }
L_00362e44:;
    br = B_EQ(c, 20, 21);  // 00362e44 beq s4,s5,0x00362db4 /00362e48 nop
    ;
    if (br) { goto L_00362db4; }
    I_LBU(c, 1, 20, 4);  // 00362e4c lbu at,0x4(s4)
    I_ADDI(c, 4, 18, 16);  // 00362e50 addi a0,s2,0x10
    I_SQ(c, 10, 29, 0);  // 00362e54 sq t2,0x0(sp)
    I_ADDI(c, 30, 30, 16);  // 00362e58 addi s8,s8,0x10
    I_SW(c, 18, 29, 4);  // 00362e5c sw s2,0x4(sp)
    I_ADDI(c, 29, 29, 16);  // 00362e60 addi sp,sp,0x10
    I_DADDU(c, 2, 19, 0);  // 00362e64 move v0,s3
    I_ADDI(c, 3, 0, 1);  // 00362e68 addi v1,zero,0x1
L_00362e6c:;
    I_LW(c, 5, 4, 0);  // 00362e6c lw a1,0x0(a0)
    I_ADDI(c, 4, 4, 4);  // 00362e70 addi a0,a0,0x4
    I_SQ(c, 10, 29, 0);  // 00362e74 sq t2,0x0(sp)
    I_ADDI(c, 6, 0, 5);  // 00362e78 addi a2,zero,0x5
    I_SB(c, 6, 29, 0);  // 00362e7c sb a2,0x0(sp)
    I_ADD(c, 5, 5, 2);  // 00362e80 add a1,a1,v0
    I_SB(c, 6, 29, 14);  // 00362e84 sb a2,0xe(sp)
    I_ADDI(c, 30, 30, 16);  // 00362e88 addi s8,s8,0x10
    I_SH(c, 3, 29, 12);  // 00362e8c sh v1,0xc(sp)
    I_ADDI(c, 3, 3, 5);  // 00362e90 addi v1,v1,0x5
    I_SW(c, 5, 29, 4);  // 00362e94 sw a1,0x4(sp)
    I_ADDI(c, 1, 1, -1);  // 00362e98 addi at,at,-0x1
    br = B_NE(c, 1, 0);  // 00362e9c bne at,zero,0x00362e6c /00362ea0 addi sp,sp,0x10
    I_ADDI(c, 29, 29, 16);
    if (br) { goto L_00362e6c; }
    I_LBU(c, 2, 20, 7);  // 00362ea4 lbu v0,0x7(s4)
    I_ADDI(c, 1, 18, 32);  // 00362ea8 addi at,s2,0x20
    I_SQ(c, 11, 29, 0);  // 00362eac sq t3,0x0(sp)
    I_ADDI(c, 3, 3, 16384);  // 00362eb0 addi v1,v1,0x4000
    I_SW(c, 1, 29, 4);  // 00362eb4 sw at,0x4(sp)
    ;  // 00362eb8 nop 
    I_SB(c, 2, 29, 0);  // 00362ebc sb v0,0x0(sp)
    I_SLL(c, 2, 2, 2);  // 00362ec0 sll v0,v0,0x2
    I_SB(c, 2, 29, 14);  // 00362ec4 sb v0,0xe(sp)
    I_ADDI(c, 30, 30, 16);  // 00362ec8 addi s8,s8,0x10
    I_SH(c, 3, 29, 12);  // 00362ecc sh v1,0xc(sp)
    I_ADDI(c, 29, 29, 16);  // 00362ed0 addi sp,sp,0x10
    I_LBU(c, 1, 20, 12);  // 00362ed4 lbu at,0xc(s4)
    ;  // 00362ed8 nop 
    I_LBU(c, 2, 20, 13);  // 00362edc lbu v0,0xd(s4)
    I_ADDI(c, 30, 30, 16);  // 00362ee0 addi s8,s8,0x10
    I_SQ(c, 16, 29, 0);  // 00362ee4 sq s0,0x0(sp)
    I_SLL(c, 1, 1, 4);  // 00362ee8 sll at,at,0x4
    I_SB(c, 2, 29, 0);  // 00362eec sb v0,0x0(sp)
    I_SLL(c, 2, 2, 2);  // 00362ef0 sll v0,v0,0x2
    I_SB(c, 2, 29, 14);  // 00362ef4 sb v0,0xe(sp)
    I_ADD(c, 1, 1, 18);  // 00362ef8 add at,at,s2
    I_SW(c, 1, 29, 4);  // 00362efc sw at,0x4(sp)
    I_ADDI(c, 29, 29, 16);  // 00362f00 addi sp,sp,0x10
    I_LBU(c, 1, 20, 8);  // 00362f04 lbu at,0x8(s4)
    ;  // 00362f08 nop 
    I_LBU(c, 2, 20, 9);  // 00362f0c lbu v0,0x9(s4)
    I_ADDI(c, 30, 30, 32);  // 00362f10 addi s8,s8,0x20
    I_SQ(c, 12, 29, 0);  // 00362f14 sq t4,0x0(sp)
    I_SLL(c, 1, 1, 4);  // 00362f18 sll at,at,0x4
    I_SB(c, 2, 29, 0);  // 00362f1c sb v0,0x0(sp)
    I_SLL(c, 2, 2, 1);  // 00362f20 sll v0,v0,0x1
    I_SB(c, 2, 29, 14);  // 00362f24 sb v0,0xe(sp)
    I_ADD(c, 1, 1, 18);  // 00362f28 add at,at,s2
    I_SW(c, 1, 29, 4);  // 00362f2c sw at,0x4(sp)
    I_ADDI(c, 29, 29, 16);  // 00362f30 addi sp,sp,0x10
    I_LBU(c, 6, 20, 14);  // 00362f34 lbu a2,0xe(s4)
    I_LUI(c, 3, 0x1000u);  // 00362f38 lui v1,0x1000
    I_SQ(c, 0, 29, 0);  // 00362f3c sq zero,0x0(sp)
    I_ANDI(c, 2, 6, 0x2u);  // 00362f40 andi v0,a2,0x2
    br = B_NE(c, 2, 0);  // 00362f44 bne v0,zero,0x00363104 /00362f48 lui at,0x1400
    I_LUI(c, 1, 0x1400u);
    if (br) { goto L_00363104; }
    I_SW(c, 3, 29, 0);  // 00362f4c sw v1,0x0(sp)
    I_ORI(c, 1, 1, 0x6u);  // 00362f50 ori at,at,0x6
    I_SW(c, 1, 29, 12);  // 00362f54 sw at,0xc(sp)
    I_ADDI(c, 29, 29, 16);  // 00362f58 addi sp,sp,0x10
L_00362f5c:;
    I_ADDI(c, 22, 31, 5120);  // 00362f5c addi s6,ra,0x1400
    I_LBU(c, 17, 20, 10);  // 00362f60 lbu s1,0xa(s4)
    I_LW(c, 18, 20, 16);  // 00362f64 lw s2,0x10(s4)
    ;  // 00362f68 nop 
    I_LBU(c, 6, 20, 11);  // 00362f6c lbu a2,0xb(s4)
    I_ADDI(c, 20, 20, 16);  // 00362f70 addi s4,s4,0x10
L_00362f74:;
    I_LW(c, 1, 22, 0);  // 00362f74 lw at,0x0(s6)
    I_ADDI(c, 3, 17, 3);  // 00362f78 addi v1,s1,0x3
    I_LW(c, 2, 22, 4);  // 00362f7c lw v0,0x4(s6)
    I_SRL(c, 3, 3, 2);  // 00362f80 srl v1,v1,0x2
    I_SQ(c, 13, 29, 0);  // 00362f84 sq t5,0x0(sp)
    ;  // 00362f88 nop 
    I_SW(c, 1, 29, 4);  // 00362f8c sw at,0x4(sp)
    I_ANDI(c, 4, 29, 0xe00u);  // 00362f90 andi a0,sp,0xe00
    I_SQ(c, 14, 29, 16);  // 00362f94 sq t6,0x10(sp)
    I_ADDI(c, 5, 0, 3584);  // 00362f98 addi a1,zero,0xe00
    I_SB(c, 3, 29, 16);  // 00362f9c sb v1,0x10(sp)
    I_SLL(c, 3, 3, 4);  // 00362fa0 sll v1,v1,0x4
    I_SW(c, 2, 29, 20);  // 00362fa4 sw v0,0x14(sp)
    I_ADD(c, 2, 2, 3);  // 00362fa8 add v0,v0,v1
    I_SB(c, 17, 29, 30);  // 00362fac sb s1,0x1e(sp)
    I_ADDI(c, 30, 30, 48);  // 00362fb0 addi s8,s8,0x30
    I_SQ(c, 15, 29, 32);  // 00362fb4 sq t7,0x20(sp)
    I_ADDI(c, 29, 29, 48);  // 00362fb8 addi sp,sp,0x30
    I_SW(c, 2, 22, 4);  // 00362fbc sw v0,0x4(s6)
    I_ADDI(c, 22, 22, 8);  // 00362fc0 addi s6,s6,0x8
    br = B_EQ(c, 4, 5);  // 00362fc4 beq a0,a1,0x00363144 /00362fc8 nop
    ;
    if (br) { goto L_00363144; }
    br = B_NE(c, 22, 23);  // 00362fcc bne s6,s7,0x00362f74 /00362fd0 nop
    ;
    if (br) { goto L_00362f74; }
    br = B_EQ(c, 6, 0);  // 00362fd4 beq a2,zero,0x00362e44 /00362fd8 nop
    ;
    if (br) { goto L_00362e44; }
L_00362fdc:;
    I_ADDI(c, 20, 20, -16);  // 00362fdc addi s4,s4,-0x10
    I_LBU(c, 9, 20, 14);  // 00362fe0 lbu t1,0xe(s4)
    I_ANDI(c, 2, 9, 0x1u);  // 00362fe4 andi v0,t1,0x1
    ;  // 00362fe8 nop 
    br = B_NE(c, 2, 0);  // 00362fec bne v0,zero,0x00363284 /00362ff0 lw s2,0x0(s4)
    I_LW(c, 18, 20, 0);
    if (br) { goto L_00363284; }
    I_DADDU(c, 2, 19, 0);  // 00362ff4 move v0,s3
    I_ADDI(c, 3, 0, 3);  // 00362ff8 addi v1,zero,0x3
    I_LBU(c, 1, 20, 11);  // 00362ffc lbu at,0xb(s4)
    I_SLL(c, 1, 1, 4);  // 00363000 sll at,at,0x4
    I_LBU(c, 4, 20, 4);  // 00363004 lbu a0,0x4(s4)
    I_ADD(c, 1, 1, 18);  // 00363008 add at,at,s2
L_0036300c:;
    I_LW(c, 5, 1, 0);  // 0036300c lw a1,0x0(at)
    I_ADDI(c, 1, 1, 4);  // 00363010 addi at,at,0x4
    I_SQ(c, 10, 29, 0);  // 00363014 sq t2,0x0(sp)
    I_ADDI(c, 6, 0, 5);  // 00363018 addi a2,zero,0x5
    I_SB(c, 6, 29, 0);  // 0036301c sb a2,0x0(sp)
    I_ADD(c, 5, 5, 2);  // 00363020 add a1,a1,v0
    I_SB(c, 6, 29, 14);  // 00363024 sb a2,0xe(sp)
    I_ADDI(c, 30, 30, 16);  // 00363028 addi s8,s8,0x10
    I_SH(c, 3, 29, 12);  // 0036302c sh v1,0xc(sp)
    I_ADDI(c, 3, 3, 5);  // 00363030 addi v1,v1,0x5
    I_SW(c, 5, 29, 4);  // 00363034 sw a1,0x4(sp)
    I_ADDI(c, 4, 4, -1);  // 00363038 addi a0,a0,-0x1
    br = B_NE(c, 4, 0);  // 0036303c bne a0,zero,0x0036300c /00363040 addi sp,sp,0x10
    I_ADDI(c, 29, 29, 16);
    if (br) { goto L_0036300c; }
    I_LQ(c, 2, 31, 16128);  // 00363044 lq v0,0x3f00(ra)
    ;  // 00363048 nop 
    I_LBU(c, 1, 20, 11);  // 0036304c lbu at,0xb(s4)
    I_ADDI(c, 30, 30, 16);  // 00363050 addi s8,s8,0x10
    I_SQ(c, 2, 29, 0);  // 00363054 sq v0,0x0(sp)
    I_SLL(c, 1, 1, 4);  // 00363058 sll at,at,0x4
    I_ADD(c, 1, 1, 18);  // 0036305c add at,at,s2
    ;  // 00363060 nop 
    I_ADDI(c, 1, 1, 16);  // 00363064 addi at,at,0x10
    ;  // 00363068 nop 
    I_SW(c, 1, 29, 4);  // 0036306c sw at,0x4(sp)
    I_ADDI(c, 29, 29, 16);  // 00363070 addi sp,sp,0x10
    br = B_NE(c, 9, 0);  // 00363074 bne t1,zero,0x003631dc /00363078 lbu v0,0xf(s4)
    I_LBU(c, 2, 20, 15);
    if (br) { goto L_003631dc; }
    I_LQ(c, 3, 31, 16144);  // 0036307c lq v1,0x3f10(ra)
    ;  // 00363080 nop 
    I_LBU(c, 1, 20, 11);  // 00363084 lbu at,0xb(s4)
    I_ADDI(c, 30, 30, 32);  // 00363088 addi s8,s8,0x20
    I_SQ(c, 3, 29, 0);  // 0036308c sq v1,0x0(sp)
    I_SLL(c, 1, 1, 4);  // 00363090 sll at,at,0x4
    I_LBU(c, 2, 20, 15);  // 00363094 lbu v0,0xf(s4)
    I_ADD(c, 1, 1, 18);  // 00363098 add at,at,s2
    I_SB(c, 2, 29, 0);  // 0036309c sb v0,0x0(sp)
    I_ADDI(c, 1, 1, 48);  // 003630a0 addi at,at,0x30
    I_LQ(c, 4, 31, 16160);  // 003630a4 lq a0,0x3f20(ra)
    I_SLL(c, 2, 2, 2);  // 003630a8 sll v0,v0,0x2
    I_SW(c, 1, 29, 4);  // 003630ac sw at,0x4(sp)
    I_ADDI(c, 20, 20, 16);  // 003630b0 addi s4,s4,0x10
    I_SB(c, 2, 29, 14);  // 003630b4 sb v0,0xe(sp)
    I_ADDI(c, 22, 31, 5120);  // 003630b8 addi s6,ra,0x1400
    I_SQ(c, 4, 29, 16);  // 003630bc sq a0,0x10(sp)
    I_ADDI(c, 17, 0, 0);  // 003630c0 addi s1,zero,0x0
    I_LW(c, 18, 20, 0);  // 003630c4 lw s2,0x0(s4)
    I_ADDI(c, 29, 29, 32);  // 003630c8 addi sp,sp,0x20
L_003630cc:;
    I_LW(c, 1, 22, 0);  // 003630cc lw at,0x0(s6)
    I_ADDI(c, 5, 0, 3584);  // 003630d0 addi a1,zero,0xe00
    I_SQ(c, 13, 29, 0);  // 003630d4 sq t5,0x0(sp)
    I_ADDI(c, 22, 22, 8);  // 003630d8 addi s6,s6,0x8
    I_SW(c, 1, 29, 4);  // 003630dc sw at,0x4(sp)
    I_ANDI(c, 4, 29, 0xe00u);  // 003630e0 andi a0,sp,0xe00
    I_SQ(c, 15, 29, 16);  // 003630e4 sq t7,0x10(sp)
    I_ADDI(c, 29, 29, 32);  // 003630e8 addi sp,sp,0x20
    br = B_EQ(c, 4, 5);  // 003630ec beq a0,a1,0x00363194 /003630f0 addi s8,s8,0x20
    I_ADDI(c, 30, 30, 32);
    if (br) { goto L_00363194; }
    br = B_NE(c, 22, 23);  // 003630f4 bne s6,s7,0x003630cc /003630f8 nop
    ;
    if (br) { goto L_003630cc; }
    ;  // 003630fc j 0x00362e44 /00363100 nop
    goto L_00362e44;
L_00363104:;
    I_LW(c, 3, 28, static_cast<int32_t>(G.tie_vec_a - t.gp));  // 00363104 lw v1,-0x1c20(gp)
    I_ANDI(c, 6, 6, 0xfcu);  // 00363108 andi a2,a2,0xfc
    I_LQ(c, 1, 31, 16240);  // 0036310c lq at,0x3f70(ra)
    I_SLL(c, 6, 6, 4);  // 00363110 sll a2,a2,0x4
    I_SQ(c, 1, 29, 0);  // 00363114 sq at,0x0(sp)
    I_ADD(c, 3, 6, 3);  // 00363118 add v1,a2,v1
    I_SW(c, 3, 29, 4);  // 0036311c sw v1,0x4(sp)
    I_LUI(c, 3, 0x1000u);  // 00363120 lui v1,0x1000
    I_SQ(c, 0, 29, 16);  // 00363124 sq zero,0x10(sp)
    I_LUI(c, 1, 0x1400u);  // 00363128 lui at,0x1400
    I_SW(c, 3, 29, 16);  // 0036312c sw v1,0x10(sp)
    I_ORI(c, 1, 1, 0x8u);  // 00363130 ori at,at,0x8
    I_SW(c, 1, 29, 28);  // 00363134 sw at,0x1c(sp)
    I_ADDI(c, 30, 30, 16);  // 00363138 addi s8,s8,0x10
    I_ADDI(c, 29, 29, 32);  // 0036313c j 0x00362f5c /00363140 addi sp,sp,0x20
    goto L_00362f5c;
L_00363144:;
    I_ADDI(c, 2, 31, 0);  // 00363144 addi v0,ra,0x0
    I_LUI(c, 4, 0x1001u);  // 00363148 lui a0,0x1001
    I_SUB(c, 1, 29, 2);  // 0036314c sub at,sp,v0
    ;  // 00363150 nop 
    I_SW(c, 2, 4, -12160);  // 00363154 sw v0,-0x2f80(a0)
    I_SUB(c, 3, 30, 1);  // 00363158 sub v1,s8,at
    I_SW(c, 3, 4, -12272);  // 0036315c sw v1,-0x2ff0(a0)
    I_SRL(c, 3, 1, 4);  // 00363160 srl v1,at,0x4
    I_SW(c, 3, 4, -12256);  // 00363164 sw v1,-0x2fe0(a0)
    I_ORI(c, 3, 0, 0x100u);  // 00363168 ori v1,zero,0x100
    I_SW(c, 3, 4, -12288);  // 0036316c sw v1,-0x3000(a0)
    I_DADDU(c, 29, 2, 0);  // 00363170 move sp,v0
    setw(c, 31, F + 0x55cu);  // 00363174 jal 0x003634bc /00363178 nop
    ;
    goto L_003634bc;
L_0036317c:;
    br = B_NE(c, 22, 23);  // 0036317c bne s6,s7,0x00362f74 /00363180 nop
    ;
    if (br) { goto L_00362f74; }
    br = B_EQ(c, 6, 0);  // 00363184 beq a2,zero,0x00362e44 /00363188 nop
    ;
    if (br) { goto L_00362e44; }
    ;  // 0036318c j 0x00362fdc /00363190 nop
    goto L_00362fdc;
L_00363194:;
    I_ADDI(c, 2, 31, 0);  // 00363194 addi v0,ra,0x0
    I_LUI(c, 4, 0x1001u);  // 00363198 lui a0,0x1001
    I_SUB(c, 1, 29, 2);  // 0036319c sub at,sp,v0
    ;  // 003631a0 nop 
    I_SW(c, 2, 4, -12160);  // 003631a4 sw v0,-0x2f80(a0)
    I_SUB(c, 3, 30, 1);  // 003631a8 sub v1,s8,at
    I_SW(c, 3, 4, -12272);  // 003631ac sw v1,-0x2ff0(a0)
    I_SRL(c, 3, 1, 4);  // 003631b0 srl v1,at,0x4
    I_SW(c, 3, 4, -12256);  // 003631b4 sw v1,-0x2fe0(a0)
    I_ORI(c, 3, 0, 0x100u);  // 003631b8 ori v1,zero,0x100
    I_SW(c, 3, 4, -12288);  // 003631bc sw v1,-0x3000(a0)
    I_DADDU(c, 29, 2, 0);  // 003631c0 move sp,v0
    setw(c, 31, F + 0x5acu);  // 003631c4 jal 0x003634bc /003631c8 nop
    ;
    goto L_003634bc;
L_003631cc:;
    br = B_NE(c, 22, 23);  // 003631cc bne s6,s7,0x003630cc /003631d0 nop
    ;
    if (br) { goto L_003630cc; }
    ;  // 003631d4 j 0x00362e44 /003631d8 nop
    goto L_00362e44;
L_003631dc:;
    I_SLL(c, 4, 2, 4);  // 003631dc sll a0,v0,0x4
    I_ADD(c, 4, 4, 29);  // 003631e0 add a0,a0,sp
    I_ANDI(c, 4, 4, 0xffffu);  // 003631e4 andi a0,a0,0xffff
    I_ADDI(c, 4, 4, -3584);  // 003631e8 addi a0,a0,-0xe00
    br = B_LEZ(c, 4);  // 003631ec blez a0,0x00363224 /003631f0 addi a2,ra,0x0
    I_ADDI(c, 6, 31, 0);
    if (br) { goto L_00363224; }
    I_LUI(c, 4, 0x1001u);  // 003631f4 lui a0,0x1001
    I_SUB(c, 1, 29, 6);  // 003631f8 sub at,sp,a2
    I_SW(c, 6, 4, -12160);  // 003631fc sw a2,-0x2f80(a0)
    I_SUB(c, 3, 30, 1);  // 00363200 sub v1,s8,at
    I_SW(c, 3, 4, -12272);  // 00363204 sw v1,-0x2ff0(a0)
    I_SRL(c, 3, 1, 4);  // 00363208 srl v1,at,0x4
    I_SW(c, 3, 4, -12256);  // 0036320c sw v1,-0x2fe0(a0)
    I_ORI(c, 3, 0, 0x100u);  // 00363210 ori v1,zero,0x100
    I_SW(c, 3, 4, -12288);  // 00363214 sw v1,-0x3000(a0)
    I_DADDU(c, 29, 6, 0);  // 00363218 move sp,a2
    setw(c, 31, F + 0x604u);  // 0036321c jal 0x00362bf4 /00363220 nop
    ;
    rc::call(c, t.f.tie_wait_from_spr);
L_00363224:;
    I_LQ(c, 3, 31, 16224);  // 00363224 lq v1,0x3f60(ra)
    I_ADDI(c, 30, 30, 16);  // 00363228 addi s8,s8,0x10
    I_SQ(c, 3, 29, 0);  // 0036322c sq v1,0x0(sp)
    I_SLL(c, 4, 2, 2);  // 00363230 sll a0,v0,0x2
    I_SB(c, 2, 29, 0);  // 00363234 sb v0,0x0(sp)
    I_SLL(c, 3, 2, 4);  // 00363238 sll v1,v0,0x4
    I_LBU(c, 1, 20, 11);  // 0036323c lbu at,0xb(s4)
    I_ADD(c, 30, 30, 3);  // 00363240 add s8,s8,v1
    I_SB(c, 4, 29, 14);  // 00363244 sb a0,0xe(sp)
    I_SLL(c, 1, 1, 4);  // 00363248 sll at,at,0x4
    I_ADDI(c, 1, 1, 48);  // 0036324c addi at,at,0x30
    I_ADDI(c, 29, 29, 16);  // 00363250 addi sp,sp,0x10
    setw(c, 31, F + 0x63cu);  // 00363254 jal 0x003627f8 /00363258 add at,at,s2
    I_ADD(c, 1, 1, 18);
    rc::call(c, t.f.tie_chain_sub1);
    I_LQ(c, 4, 31, 16160);  // 0036325c lq a0,0x3f20(ra)
    I_SQ(c, 4, 29, 0);  // 00363260 sq a0,0x0(sp)
    I_ADDI(c, 29, 29, 16);  // 00363264 addi sp,sp,0x10
    I_ADDI(c, 30, 30, 16);  // 00363268 addi s8,s8,0x10
    I_ADDI(c, 20, 20, 16);  // 0036326c addi s4,s4,0x10
    I_ADDI(c, 22, 31, 5120);  // 00363270 addi s6,ra,0x1400
    I_ADDI(c, 17, 0, 0);  // 00363274 addi s1,zero,0x0
    I_LW(c, 18, 20, 0);  // 00363278 lw s2,0x0(s4)
    ;  // 0036327c j 0x003630cc /00363280 nop
    goto L_003630cc;
L_00363284:;
    I_PCPYLD(c, 21, 21, 0);  // 00363284 pcpyld s5,s5,zero
    I_LBU(c, 1, 20, 11);  // 00363288 lbu at,0xb(s4)
    I_SLL(c, 1, 1, 4);  // 0036328c sll at,at,0x4
    I_ADD(c, 1, 1, 18);  // 00363290 add at,at,s2
    I_DADDU(c, 2, 19, 0);  // 00363294 move v0,s3
    I_ADDI(c, 3, 0, 3);  // 00363298 addi v1,zero,0x3
    I_LBU(c, 4, 20, 4);  // 0036329c lbu a0,0x4(s4)
    ;  // 003632a0 nop 
L_003632a4:;
    I_LW(c, 5, 1, 0);  // 003632a4 lw a1,0x0(at)
    I_ADDI(c, 1, 1, 4);  // 003632a8 addi at,at,0x4
    I_SQ(c, 10, 29, 0);  // 003632ac sq t2,0x0(sp)
    I_ADDI(c, 9, 0, 5);  // 003632b0 addi t1,zero,0x5
    I_SB(c, 9, 29, 0);  // 003632b4 sb t1,0x0(sp)
    I_ADD(c, 5, 5, 2);  // 003632b8 add a1,a1,v0
    I_SB(c, 9, 29, 14);  // 003632bc sb t1,0xe(sp)
    I_ADDI(c, 30, 30, 16);  // 003632c0 addi s8,s8,0x10
    I_SH(c, 3, 29, 12);  // 003632c4 sh v1,0xc(sp)
    I_ADDI(c, 3, 3, 5);  // 003632c8 addi v1,v1,0x5
    I_SW(c, 5, 29, 4);  // 003632cc sw a1,0x4(sp)
    I_ADDI(c, 4, 4, -1);  // 003632d0 addi a0,a0,-0x1
    br = B_NE(c, 4, 0);  // 003632d4 bne a0,zero,0x003632a4 /003632d8 addi sp,sp,0x10
    I_ADDI(c, 29, 29, 16);
    if (br) { goto L_003632a4; }
    I_LBU(c, 1, 20, 11);  // 003632dc lbu at,0xb(s4)
    ;  // 003632e0 nop 
    I_ADDI(c, 17, 0, 0);  // 003632e4 addi s1,zero,0x0
    I_ADDI(c, 30, 30, 32);  // 003632e8 addi s8,s8,0x20
    I_LQ(c, 2, 31, 16128);  // 003632ec lq v0,0x3f00(ra)
    I_SLL(c, 1, 1, 4);  // 003632f0 sll at,at,0x4
    I_SQ(c, 2, 29, 0);  // 003632f4 sq v0,0x0(sp)
    I_ADD(c, 1, 1, 18);  // 003632f8 add at,at,s2
    I_ADDI(c, 2, 1, 16);  // 003632fc addi v0,at,0x10
    I_LQ(c, 4, 31, 16176);  // 00363300 lq a0,0x3f30(ra)
    I_SW(c, 2, 29, 4);  // 00363304 sw v0,0x4(sp)
    I_ADDI(c, 22, 31, 5120);  // 00363308 addi s6,ra,0x1400
    I_LW(c, 18, 20, 16);  // 0036330c lw s2,0x10(s4)
    I_ADDI(c, 21, 1, 48);  // 00363310 addi s5,at,0x30
    I_SQ(c, 4, 29, 16);  // 00363314 sq a0,0x10(sp)
    I_ADDI(c, 29, 29, 32);  // 00363318 addi sp,sp,0x20
L_0036331c:;
    I_LBU(c, 5, 20, 15);  // 0036331c lbu a1,0xf(s4)
    I_SLL(c, 4, 5, 5);  // 00363320 sll a0,a1,0x5
    I_ADD(c, 4, 4, 29);  // 00363324 add a0,a0,sp
    I_ANDI(c, 4, 4, 0xffffu);  // 00363328 andi a0,a0,0xffff
    I_ADDI(c, 4, 4, -3584);  // 0036332c addi a0,a0,-0xe00
    ;  // 00363330 nop 
    br = B_GTZ(c, 4);  // 00363334 bgtz a0,0x003633bc /00363338 nop
    ;
    if (br) { goto L_003633bc; }
L_0036333c:;
    I_LW(c, 3, 22, 0);  // 0036333c lw v1,0x0(s6)
    I_ADDI(c, 17, 17, 1);  // 00363340 addi s1,s1,0x1
    I_SQ(c, 13, 29, 0);  // 00363344 sq t5,0x0(sp)
    I_ADDI(c, 30, 30, 48);  // 00363348 addi s8,s8,0x30
    I_LBU(c, 5, 20, 15);  // 0036334c lbu a1,0xf(s4)
    I_LQ(c, 1, 31, 16208);  // 00363350 lq at,0x3f50(ra)
    I_SW(c, 3, 29, 4);  // 00363354 sw v1,0x4(sp)
    I_SLL(c, 4, 5, 2);  // 00363358 sll a0,a1,0x2
    I_SQ(c, 1, 29, 16);  // 0036335c sq at,0x10(sp)
    I_SLL(c, 9, 5, 1);  // 00363360 sll t1,a1,0x1
    I_SLL(c, 1, 5, 5);  // 00363364 sll at,a1,0x5
    I_SB(c, 9, 29, 16);  // 00363368 sb t1,0x10(sp)
    I_SB(c, 4, 29, 30);  // 0036336c sb a0,0x1e(sp)
    I_ADDI(c, 29, 29, 32);  // 00363370 addi sp,sp,0x20
    setw(c, 31, F + 0x75cu);  // 00363374 jal 0x00362940 /00363378 add s8,s8,at
    I_ADD(c, 30, 30, 1);
    rc::call(c, t.f.tie_chain_sub2);
    I_LQ(c, 2, 31, 16192);  // 0036337c lq v0,0x3f40(ra)
    I_ADDI(c, 22, 22, 8);  // 00363380 addi s6,s6,0x8
    I_SQ(c, 2, 29, 0);  // 00363384 sq v0,0x0(sp)
    ;  // 00363388 nop 
    br = B_NE(c, 22, 23);  // 0036338c bne s6,s7,0x0036331c /00363390 addi sp,sp,0x10
    I_ADDI(c, 29, 29, 16);
    if (br) { goto L_0036331c; }
    I_SQ(c, 0, 29, 0);  // 00363394 sq zero,0x0(sp)
    I_LUI(c, 1, 0x1000u);  // 00363398 lui at,0x1000
    I_SW(c, 1, 29, 0);  // 0036339c sw at,0x0(sp)
    I_LUI(c, 1, 0x1000u);  // 003633a0 lui at,0x1000
    I_SW(c, 1, 29, 8);  // 003633a4 sw at,0x8(sp)
    I_ADDI(c, 29, 29, 16);  // 003633a8 addi sp,sp,0x10
    I_ADDI(c, 30, 30, 16);  // 003633ac addi s8,s8,0x10
    I_ADDI(c, 20, 20, 16);  // 003633b0 addi s4,s4,0x10
    I_PCPYUD(c, 21, 21, 0);  // 003633b4 j 0x00362e44 /003633b8 pcpyud s5,s5,zero
    goto L_00362e44;
L_003633bc:;
    I_ADDI(c, 2, 31, 0);  // 003633bc addi v0,ra,0x0
    I_LUI(c, 4, 0x1001u);  // 003633c0 lui a0,0x1001
    I_SUB(c, 1, 29, 2);  // 003633c4 sub at,sp,v0
    ;  // 003633c8 nop 
    I_SW(c, 2, 4, -12160);  // 003633cc sw v0,-0x2f80(a0)
    I_SUB(c, 3, 30, 1);  // 003633d0 sub v1,s8,at
    I_SW(c, 3, 4, -12272);  // 003633d4 sw v1,-0x2ff0(a0)
    I_SRL(c, 3, 1, 4);  // 003633d8 srl v1,at,0x4
    I_SW(c, 3, 4, -12256);  // 003633dc sw v1,-0x2fe0(a0)
    I_ORI(c, 3, 0, 0x100u);  // 003633e0 ori v1,zero,0x100
    I_SW(c, 3, 4, -12288);  // 003633e4 sw v1,-0x3000(a0)
    I_DADDU(c, 29, 2, 0);  // 003633e8 move sp,v0
    setw(c, 31, F + 0x7d4u);  // 003633ec jal 0x003634bc /003633f0 nop
    ;
    goto L_003634bc;
L_003633f4:;
    ;  // 003633f4 j 0x0036333c /003633f8 nop
    goto L_0036333c;
L_003633fc:;
    I_SQ(c, 0, 29, 0);  // 003633fc sq zero,0x0(sp)
    I_LUI(c, 1, 0x1000u);  // 00363400 lui at,0x1000
    I_SW(c, 1, 29, 0);  // 00363404 sw at,0x0(sp)
    I_LUI(c, 1, 0x1300u);  // 00363408 lui at,0x1300
    I_SW(c, 1, 29, 8);  // 0036340c sw at,0x8(sp)
    I_ADDI(c, 29, 29, 16);  // 00363410 addi sp,sp,0x10
    I_ADDI(c, 30, 30, 16);  // 00363414 addi s8,s8,0x10
    ;  // 00363418 nop 
    I_ADDI(c, 2, 31, 0);  // 0036341c addi v0,ra,0x0
    I_LUI(c, 4, 0x1001u);  // 00363420 lui a0,0x1001
    I_SUB(c, 1, 29, 2);  // 00363424 sub at,sp,v0
    ;  // 00363428 nop 
    I_SW(c, 2, 4, -12160);  // 0036342c sw v0,-0x2f80(a0)
    I_SUB(c, 3, 30, 1);  // 00363430 sub v1,s8,at
    I_SW(c, 3, 4, -12272);  // 00363434 sw v1,-0x2ff0(a0)
    I_SRL(c, 3, 1, 4);  // 00363438 srl v1,at,0x4
    I_SW(c, 3, 4, -12256);  // 0036343c sw v1,-0x2fe0(a0)
    I_ORI(c, 3, 0, 0x100u);  // 00363440 ori v1,zero,0x100
    I_SW(c, 3, 4, -12288);  // 00363444 sw v1,-0x3000(a0)
    I_LUI(c, 3, 0x2010u);  // 00363448 lui v1,0x2010
    setw(c, 31, F + 0x834u);  // 0036344c jal 0x003634bc /00363450 nop
    ;
    goto L_003634bc;
L_00363454:;
    I_SW(c, 30, 28, static_cast<int32_t>(G.packet_cursor - t.gp));  // 00363454 sw s8,0x3cd8(gp)
    ;  // 00363458 nop 
L_0036345c:;
    I_LUI(c, 1, 0x7000u);  // 0036345c lui at,0x7000
    I_LD(c, 31, 1, 16376);  // 00363460 ld ra,0x3ff8(at)
    I_LD(c, 30, 1, 16368);  // 00363464 ld s8,0x3ff0(at)
    I_LD(c, 29, 1, 16360);  // 00363468 ld sp,0x3fe8(at)
    I_LD(c, 23, 1, 16352);  // 0036346c ld s7,0x3fe0(at)
    I_LD(c, 22, 1, 16344);  // 00363470 ld s6,0x3fd8(at)
    I_LD(c, 21, 1, 16336);  // 00363474 ld s5,0x3fd0(at)
    I_LD(c, 20, 1, 16328);  // 00363478 ld s4,0x3fc8(at)
    I_LD(c, 19, 1, 16320);  // 0036347c ld s3,0x3fc0(at)
    I_LD(c, 18, 1, 16312);  // 00363480 ld s2,0x3fb8(at)
    I_LD(c, 17, 1, 16304);  // 00363484 ld s1,0x3fb0(at)
    I_LD(c, 16, 1, 16296);  // 00363488 ld s0,0x3fa8(at)
    { const uint32_t to = W(c, 31);  // 0036348c jr ra /00363490 nop
      ;
      switch (to - F) {
      case 0x130u: goto L_00362d50;
      case 0x55cu: goto L_0036317c;
      case 0x5acu: goto L_003631cc;
      case 0x7d4u: goto L_003633f4;
      case 0x834u: goto L_00363454;
      default: return; } }
L_00363494:;
    I_LW(c, 1, 4, -11264);  // 00363494 lw at,-0x2c00(a0)
    ;  // 00363498 nop 
    ;  // 0036349c nop 
    ;  // 003634a0 nop 
    I_ANDI(c, 1, 1, 0x100u);  // 003634a4 andi at,at,0x100
    ;  // 003634a8 nop 
    br = B_NE(c, 1, 0);  // 003634ac bne at,zero,0x00363494 /003634b0 nop
    ;
    if (br) { goto L_00363494; }
    { const uint32_t to = W(c, 31);  // 003634b4 jr ra /003634b8 lui ra,0x7000
      I_LUI(c, 31, 0x7000u);
      switch (to - F) {
      case 0x130u: goto L_00362d50;
      case 0x55cu: goto L_0036317c;
      case 0x5acu: goto L_003631cc;
      case 0x7d4u: goto L_003633f4;
      case 0x834u: goto L_00363454;
      default: return; } }
L_003634bc:;
    I_LW(c, 1, 4, -12288);  // 003634bc lw at,-0x3000(a0)
    ;  // 003634c0 nop 
    ;  // 003634c4 nop 
    ;  // 003634c8 nop 
    I_ANDI(c, 1, 1, 0x100u);  // 003634cc andi at,at,0x100
    ;  // 003634d0 nop 
    br = B_NE(c, 1, 0);  // 003634d4 bne at,zero,0x003634bc /003634d8 nop
    ;
    if (br) { goto L_003634bc; }
    { const uint32_t to = W(c, 31);  // 003634dc jr ra /003634e0 lui ra,0x7000
      I_LUI(c, 31, 0x7000u);
      switch (to - F) {
      case 0x130u: goto L_00362d50;
      case 0x55cu: goto L_0036317c;
      case 0x5acu: goto L_003631cc;
      case 0x7d4u: goto L_003633f4;
      case 0x834u: goto L_00363454;
      default: return; } }
    ;  // 003634e4 nop 
    // (not reached: the last block jumps back or returns)
}

// world_tie_chain_a's subroutine (called by world_tie_chain_b too): an instance's part of the chain from its record.
// orig: L1:0x003627f8
void tie_chain_sub1(Ctx& c) {
    const ImageTable& t = image_row("tie_chain_sub1");
    const ImageTable::Globals& G = t.g;
    (void)G;
    bool br = false; (void)br;
    I_LW(c, 3, 28, static_cast<int32_t>(G.tie_vec_a - t.gp));  // 003627f8 lw v1,-0x1c20(gp)
    I_ANDI(c, 9, 9, 0xfcu);  // 003627fc andi t1,t1,0xfc
    I_SLL(c, 9, 9, 4);  // 00362800 sll t1,t1,0x4
    I_ADD(c, 3, 9, 3);  // 00362804 add v1,t1,v1
    I_LQC2(c, 2, 3, 0);  // 00362808 lqc2 vf2,0x0(v1)
    I_LQC2(c, 3, 3, 16);  // 0036280c lqc2 vf3,0x10(v1)
    I_LQC2(c, 5, 3, 48);  // 00362810 lqc2 vf5,0x30(v1)
L_00362814:;
    I_ADDI(c, 2, 2, -1);  // 00362814 addi v0,v0,-0x1
    I_LQ(c, 5, 1, 0);  // 00362818 lq a1,0x0(at)
    I_SLL(c, 3, 5, 16);  // 0036281c sll v1,a1,0x10
    I_SRA(c, 9, 5, 16);  // 00362820 sra t1,a1,0x10
    ;  // 00362824 pref 0x0,0x20(at)
    I_SRA(c, 3, 3, 16);  // 00362828 sra v1,v1,0x10
    (void)rc::vu0_xfer(false);  // 0036282c qmtc2 zero,vf0
    I_QFSRV(c, 5, 5, 5);  // 00362830 qfsrv a1,a1,a1
    (void)rc::vu0_xfer(false);  // 00362834 qmtc2 zero,vf0
    I_PEXTLW(c, 3, 9, 3);  // 00362838 pextlw v1,t1,v1
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[3]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0036283c qmtc2 v1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[0])) * (1.0f / 4096.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[1])) * (1.0f / 4096.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[2])) * (1.0f / 4096.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[3])) * (1.0f / 4096.0f)); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; s.vf[1].u[3] = r3; }  // 00362840 vitof12.xyzw vf1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.acc, r_); }  // 00362844 vmulax.xy ACC,vf2,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vadd(c_, vmul(a_, b_))); st4m<3>(s.acc, r_); }  // 00362848 vmadday.xy ACC,vf3,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vadd(c_, vmul(a_, b_))); st4m<3>(s.vf[6], r_); }  // 0036284c vmaddw.xy vf6,vf5,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = ftoi(s.vf[6].u[0], 4096.0f); const uint32_t r1 = ftoi(s.vf[6].u[1], 4096.0f); const uint32_t r2 = ftoi(s.vf[6].u[2], 4096.0f); const uint32_t r3 = ftoi(s.vf[6].u[3], 4096.0f); s.vf[6].u[0] = r0; s.vf[6].u[1] = r1; s.vf[6].u[2] = r2; s.vf[6].u[3] = r3; }  // 00362850 vftoi12.xyzw vf6,vf6
    { const VUState& s = rc::vu0_xfer(false); c.gpr[3].lo = (static_cast<uint64_t>(s.vf[6].u[1]) << 32) | s.vf[6].u[0]; c.gpr[3].hi = (static_cast<uint64_t>(s.vf[6].u[3]) << 32) | s.vf[6].u[2]; }  // 00362854 qmfc2 v1,vf6
    I_PPACH(c, 3, 3, 3);  // 00362858 ppach v1,v1,v1
    I_SW(c, 3, 29, 0);  // 0036285c sw v1,0x0(sp)
    I_SLL(c, 3, 5, 16);  // 00362860 sll v1,a1,0x10
    I_SRA(c, 9, 5, 16);  // 00362864 sra t1,a1,0x10
    I_SRA(c, 3, 3, 16);  // 00362868 sra v1,v1,0x10
    ;  // 0036286c nop 
    (void)rc::vu0_xfer(false);  // 00362870 qmtc2 zero,vf0
    I_QFSRV(c, 5, 5, 5);  // 00362874 qfsrv a1,a1,a1
    (void)rc::vu0_xfer(false);  // 00362878 qmtc2 zero,vf0
    I_PEXTLW(c, 3, 9, 3);  // 0036287c pextlw v1,t1,v1
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[3]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00362880 qmtc2 v1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[0])) * (1.0f / 4096.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[1])) * (1.0f / 4096.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[2])) * (1.0f / 4096.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[3])) * (1.0f / 4096.0f)); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; s.vf[1].u[3] = r3; }  // 00362884 vitof12.xyzw vf1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.acc, r_); }  // 00362888 vmulax.xy ACC,vf2,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vadd(c_, vmul(a_, b_))); st4m<3>(s.acc, r_); }  // 0036288c vmadday.xy ACC,vf3,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vadd(c_, vmul(a_, b_))); st4m<3>(s.vf[6], r_); }  // 00362890 vmaddw.xy vf6,vf5,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = ftoi(s.vf[6].u[0], 4096.0f); const uint32_t r1 = ftoi(s.vf[6].u[1], 4096.0f); const uint32_t r2 = ftoi(s.vf[6].u[2], 4096.0f); const uint32_t r3 = ftoi(s.vf[6].u[3], 4096.0f); s.vf[6].u[0] = r0; s.vf[6].u[1] = r1; s.vf[6].u[2] = r2; s.vf[6].u[3] = r3; }  // 00362894 vftoi12.xyzw vf6,vf6
    { const VUState& s = rc::vu0_xfer(false); c.gpr[3].lo = (static_cast<uint64_t>(s.vf[6].u[1]) << 32) | s.vf[6].u[0]; c.gpr[3].hi = (static_cast<uint64_t>(s.vf[6].u[3]) << 32) | s.vf[6].u[2]; }  // 00362898 qmfc2 v1,vf6
    I_PPACH(c, 3, 3, 3);  // 0036289c ppach v1,v1,v1
    I_SW(c, 3, 29, 4);  // 003628a0 sw v1,0x4(sp)
    I_SLL(c, 3, 5, 16);  // 003628a4 sll v1,a1,0x10
    I_SRA(c, 9, 5, 16);  // 003628a8 sra t1,a1,0x10
    I_SRA(c, 3, 3, 16);  // 003628ac sra v1,v1,0x10
    ;  // 003628b0 nop 
    (void)rc::vu0_xfer(false);  // 003628b4 qmtc2 zero,vf0
    I_QFSRV(c, 5, 5, 5);  // 003628b8 qfsrv a1,a1,a1
    (void)rc::vu0_xfer(false);  // 003628bc qmtc2 zero,vf0
    I_PEXTLW(c, 3, 9, 3);  // 003628c0 pextlw v1,t1,v1
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[3]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 003628c4 qmtc2 v1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[0])) * (1.0f / 4096.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[1])) * (1.0f / 4096.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[2])) * (1.0f / 4096.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[3])) * (1.0f / 4096.0f)); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; s.vf[1].u[3] = r3; }  // 003628c8 vitof12.xyzw vf1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.acc, r_); }  // 003628cc vmulax.xy ACC,vf2,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vadd(c_, vmul(a_, b_))); st4m<3>(s.acc, r_); }  // 003628d0 vmadday.xy ACC,vf3,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vadd(c_, vmul(a_, b_))); st4m<3>(s.vf[6], r_); }  // 003628d4 vmaddw.xy vf6,vf5,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = ftoi(s.vf[6].u[0], 4096.0f); const uint32_t r1 = ftoi(s.vf[6].u[1], 4096.0f); const uint32_t r2 = ftoi(s.vf[6].u[2], 4096.0f); const uint32_t r3 = ftoi(s.vf[6].u[3], 4096.0f); s.vf[6].u[0] = r0; s.vf[6].u[1] = r1; s.vf[6].u[2] = r2; s.vf[6].u[3] = r3; }  // 003628d8 vftoi12.xyzw vf6,vf6
    { const VUState& s = rc::vu0_xfer(false); c.gpr[3].lo = (static_cast<uint64_t>(s.vf[6].u[1]) << 32) | s.vf[6].u[0]; c.gpr[3].hi = (static_cast<uint64_t>(s.vf[6].u[3]) << 32) | s.vf[6].u[2]; }  // 003628dc qmfc2 v1,vf6
    I_PPACH(c, 3, 3, 3);  // 003628e0 ppach v1,v1,v1
    I_SW(c, 3, 29, 8);  // 003628e4 sw v1,0x8(sp)
    I_SLL(c, 3, 5, 16);  // 003628e8 sll v1,a1,0x10
    I_SRA(c, 9, 5, 16);  // 003628ec sra t1,a1,0x10
    I_SRA(c, 3, 3, 16);  // 003628f0 sra v1,v1,0x10
    ;  // 003628f4 nop 
    (void)rc::vu0_xfer(false);  // 003628f8 qmtc2 zero,vf0
    I_PEXTLW(c, 3, 9, 3);  // 003628fc pextlw v1,t1,v1
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[3]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00362900 qmtc2 v1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[0])) * (1.0f / 4096.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[1])) * (1.0f / 4096.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[2])) * (1.0f / 4096.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[3])) * (1.0f / 4096.0f)); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; s.vf[1].u[3] = r3; }  // 00362904 vitof12.xyzw vf1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.acc, r_); }  // 00362908 vmulax.xy ACC,vf2,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vadd(c_, vmul(a_, b_))); st4m<3>(s.acc, r_); }  // 0036290c vmadday.xy ACC,vf3,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vadd(c_, vmul(a_, b_))); st4m<3>(s.vf[6], r_); }  // 00362910 vmaddw.xy vf6,vf5,vf0
    { const VUState& s = rc::vu0_xfer(false); c.gpr[3].lo = (static_cast<uint64_t>(s.vf[6].u[1]) << 32) | s.vf[6].u[0]; c.gpr[3].hi = (static_cast<uint64_t>(s.vf[6].u[3]) << 32) | s.vf[6].u[2]; }  // 00362914 qmfc2 v1,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = ftoi(s.vf[6].u[0], 4096.0f); const uint32_t r1 = ftoi(s.vf[6].u[1], 4096.0f); const uint32_t r2 = ftoi(s.vf[6].u[2], 4096.0f); const uint32_t r3 = ftoi(s.vf[6].u[3], 4096.0f); s.vf[6].u[0] = r0; s.vf[6].u[1] = r1; s.vf[6].u[2] = r2; s.vf[6].u[3] = r3; }  // 00362918 vftoi12.xyzw vf6,vf6
    { const VUState& s = rc::vu0_xfer(false); c.gpr[3].lo = (static_cast<uint64_t>(s.vf[6].u[1]) << 32) | s.vf[6].u[0]; c.gpr[3].hi = (static_cast<uint64_t>(s.vf[6].u[3]) << 32) | s.vf[6].u[2]; }  // 0036291c qmfc2 v1,vf6
    I_PPACH(c, 3, 3, 3);  // 00362920 ppach v1,v1,v1
    I_SW(c, 3, 29, 12);  // 00362924 sw v1,0xc(sp)
    I_ADDI(c, 1, 1, 16);  // 00362928 addi at,at,0x10
    ;  // 0036292c nop 
    br = B_NE(c, 2, 0);  // 00362930 bne v0,zero,0x00362814 /00362934 addi sp,sp,0x10
    I_ADDI(c, 29, 29, 16);
    if (br) { goto L_00362814; }
    I_LUI(c, 31, 0x7000u);  // 00362938 jr ra /0036293c lui ra,0x7000
    return;
    // (not reached: the last block jumps back or returns)
}

// world_tie_chain_a's subroutine (called by world_tie_chain_b too): an instance's matrix on VU0.
// orig: L1:0x00362940
void tie_chain_sub2(Ctx& c) {
    const ImageTable& t = image_row("tie_chain_sub2");
    const ImageTable::Globals& G = t.g;
    (void)G;
    bool br = false; (void)br;
    I_ADDI(c, 3, 3, 96);  // 00362940 addi v1,v1,0x60
    I_ADD(c, 1, 21, 0);  // 00362944 add at,s5,zero
    I_LQC2(c, 2, 3, 0);  // 00362948 lqc2 vf2,0x0(v1)
    I_LQC2(c, 3, 3, 16);  // 0036294c lqc2 vf3,0x10(v1)
    I_LQC2(c, 4, 3, 32);  // 00362950 lqc2 vf4,0x20(v1)
    I_LQC2(c, 10, 28, static_cast<int32_t>(G.tie_vec_b - t.gp));  // 00362954 lqc2 vf10,-0x1c00(gp)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[2], r_); }  // 00362958 vmulw.xyz vf2,vf2,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[3]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[3], r_); }  // 0036295c vmulw.xyz vf3,vf3,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[4], r_); }  // 00362960 vmulw.xyz vf4,vf4,vf4
    ;  // 00362964 nop 
L_00362968:;
    I_ADDI(c, 5, 5, -1);  // 00362968 addi a1,a1,-0x1
    I_LQ(c, 2, 1, 0);  // 0036296c lq v0,0x0(at)
    I_SLL(c, 3, 2, 21);  // 00362970 sll v1,v0,0x15
    I_SLL(c, 4, 2, 10);  // 00362974 sll a0,v0,0xa
    ;  // 00362978 pref 0x0,0x20(at)
    I_SRA(c, 9, 2, 22);  // 0036297c sra t1,v0,0x16
    I_SRA(c, 3, 3, 19);  // 00362980 sra v1,v1,0x13
    ;  // 00362984 nop 
    (void)rc::vu0_xfer(false);  // 00362988 qmtc2 zero,vf0
    I_QFSRV(c, 2, 2, 2);  // 0036298c qfsrv v0,v0,v0
    I_SLL(c, 9, 9, 3);  // 00362990 sll t1,t1,0x3
    I_SRA(c, 4, 4, 19);  // 00362994 sra a0,a0,0x13
    (void)rc::vu0_xfer(false);  // 00362998 qmtc2 zero,vf0
    I_PEXTLW(c, 3, 4, 3);  // 0036299c pextlw v1,a0,v1
    (void)rc::vu0_xfer(false);  // 003629a0 qmtc2 zero,vf0
    I_PCPYLD(c, 3, 9, 3);  // 003629a4 pcpyld v1,t1,v1
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[3]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 003629a8 qmtc2 v1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[0])) * (1.0f / 4096.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[1])) * (1.0f / 4096.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[2])) * (1.0f / 4096.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[3])) * (1.0f / 4096.0f)); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; s.vf[1].u[3] = r3; }  // 003629ac vitof12.xyzw vf1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.acc, r_); }  // 003629b0 vmulax.xy ACC,vf2,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vadd(c_, vmul(a_, b_))); st4m<3>(s.acc, r_); }  // 003629b4 vmadday.xy ACC,vf3,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vadd(c_, vmul(a_, b_))); st4m<3>(s.vf[6], r_); }  // 003629b8 vmaddz.xy vf6,vf4,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[10]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[6], r_); }  // 003629bc vmulx.xyzw vf6,vf6,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[10]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(a_, b_)); st4m<15>(s.vf[6], r_); }  // 003629c0 vaddy.xyzw vf6,vf6,vf10
    { const VUState& s = rc::vu0_xfer(false); c.gpr[3].lo = (static_cast<uint64_t>(s.vf[6].u[1]) << 32) | s.vf[6].u[0]; c.gpr[3].hi = (static_cast<uint64_t>(s.vf[6].u[3]) << 32) | s.vf[6].u[2]; }  // 003629c4 qmfc2 v1,vf6
    I_SD(c, 3, 29, 0);  // 003629c8 sd v1,0x0(sp)
    I_SLL(c, 3, 2, 21);  // 003629cc sll v1,v0,0x15
    I_SLL(c, 4, 2, 10);  // 003629d0 sll a0,v0,0xa
    I_SRA(c, 9, 2, 22);  // 003629d4 sra t1,v0,0x16
    I_SRA(c, 3, 3, 19);  // 003629d8 sra v1,v1,0x13
    (void)rc::vu0_xfer(false);  // 003629dc qmtc2 zero,vf0
    I_QFSRV(c, 2, 2, 2);  // 003629e0 qfsrv v0,v0,v0
    I_SLL(c, 9, 9, 3);  // 003629e4 sll t1,t1,0x3
    I_SRA(c, 4, 4, 19);  // 003629e8 sra a0,a0,0x13
    (void)rc::vu0_xfer(false);  // 003629ec qmtc2 zero,vf0
    I_PEXTLW(c, 3, 4, 3);  // 003629f0 pextlw v1,a0,v1
    (void)rc::vu0_xfer(false);  // 003629f4 qmtc2 zero,vf0
    I_PCPYLD(c, 3, 9, 3);  // 003629f8 pcpyld v1,t1,v1
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[3]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 003629fc qmtc2 v1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[0])) * (1.0f / 4096.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[1])) * (1.0f / 4096.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[2])) * (1.0f / 4096.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[3])) * (1.0f / 4096.0f)); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; s.vf[1].u[3] = r3; }  // 00362a00 vitof12.xyzw vf1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.acc, r_); }  // 00362a04 vmulax.xy ACC,vf2,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vadd(c_, vmul(a_, b_))); st4m<3>(s.acc, r_); }  // 00362a08 vmadday.xy ACC,vf3,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vadd(c_, vmul(a_, b_))); st4m<3>(s.vf[6], r_); }  // 00362a0c vmaddz.xy vf6,vf4,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[10]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[6], r_); }  // 00362a10 vmulx.xyzw vf6,vf6,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[10]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(a_, b_)); st4m<15>(s.vf[6], r_); }  // 00362a14 vaddy.xyzw vf6,vf6,vf10
    { const VUState& s = rc::vu0_xfer(false); c.gpr[3].lo = (static_cast<uint64_t>(s.vf[6].u[1]) << 32) | s.vf[6].u[0]; c.gpr[3].hi = (static_cast<uint64_t>(s.vf[6].u[3]) << 32) | s.vf[6].u[2]; }  // 00362a18 qmfc2 v1,vf6
    I_SD(c, 3, 29, 8);  // 00362a1c sd v1,0x8(sp)
    I_SLL(c, 3, 2, 21);  // 00362a20 sll v1,v0,0x15
    I_SLL(c, 4, 2, 10);  // 00362a24 sll a0,v0,0xa
    I_SRA(c, 9, 2, 22);  // 00362a28 sra t1,v0,0x16
    I_SRA(c, 3, 3, 19);  // 00362a2c sra v1,v1,0x13
    (void)rc::vu0_xfer(false);  // 00362a30 qmtc2 zero,vf0
    I_QFSRV(c, 2, 2, 2);  // 00362a34 qfsrv v0,v0,v0
    I_SLL(c, 9, 9, 3);  // 00362a38 sll t1,t1,0x3
    I_SRA(c, 4, 4, 19);  // 00362a3c sra a0,a0,0x13
    (void)rc::vu0_xfer(false);  // 00362a40 qmtc2 zero,vf0
    I_PEXTLW(c, 3, 4, 3);  // 00362a44 pextlw v1,a0,v1
    (void)rc::vu0_xfer(false);  // 00362a48 qmtc2 zero,vf0
    I_PCPYLD(c, 3, 9, 3);  // 00362a4c pcpyld v1,t1,v1
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[3]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00362a50 qmtc2 v1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[0])) * (1.0f / 4096.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[1])) * (1.0f / 4096.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[2])) * (1.0f / 4096.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[3])) * (1.0f / 4096.0f)); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; s.vf[1].u[3] = r3; }  // 00362a54 vitof12.xyzw vf1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.acc, r_); }  // 00362a58 vmulax.xy ACC,vf2,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vadd(c_, vmul(a_, b_))); st4m<3>(s.acc, r_); }  // 00362a5c vmadday.xy ACC,vf3,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vadd(c_, vmul(a_, b_))); st4m<3>(s.vf[6], r_); }  // 00362a60 vmaddz.xy vf6,vf4,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[10]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[6], r_); }  // 00362a64 vmulx.xyzw vf6,vf6,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[10]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(a_, b_)); st4m<15>(s.vf[6], r_); }  // 00362a68 vaddy.xyzw vf6,vf6,vf10
    { const VUState& s = rc::vu0_xfer(false); c.gpr[3].lo = (static_cast<uint64_t>(s.vf[6].u[1]) << 32) | s.vf[6].u[0]; c.gpr[3].hi = (static_cast<uint64_t>(s.vf[6].u[3]) << 32) | s.vf[6].u[2]; }  // 00362a6c qmfc2 v1,vf6
    I_SD(c, 3, 29, 16);  // 00362a70 sd v1,0x10(sp)
    I_SLL(c, 3, 2, 21);  // 00362a74 sll v1,v0,0x15
    I_SLL(c, 4, 2, 10);  // 00362a78 sll a0,v0,0xa
    I_SRA(c, 9, 2, 22);  // 00362a7c sra t1,v0,0x16
    I_SRA(c, 3, 3, 19);  // 00362a80 sra v1,v1,0x13
    I_SLL(c, 9, 9, 3);  // 00362a84 sll t1,t1,0x3
    I_SRA(c, 4, 4, 19);  // 00362a88 sra a0,a0,0x13
    (void)rc::vu0_xfer(false);  // 00362a8c qmtc2 zero,vf0
    I_PEXTLW(c, 3, 4, 3);  // 00362a90 pextlw v1,a0,v1
    (void)rc::vu0_xfer(false);  // 00362a94 qmtc2 zero,vf0
    I_PCPYLD(c, 3, 9, 3);  // 00362a98 pcpyld v1,t1,v1
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[3]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00362a9c qmtc2 v1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[0])) * (1.0f / 4096.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[1])) * (1.0f / 4096.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[2])) * (1.0f / 4096.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[3])) * (1.0f / 4096.0f)); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; s.vf[1].u[3] = r3; }  // 00362aa0 vitof12.xyzw vf1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.acc, r_); }  // 00362aa4 vmulax.xy ACC,vf2,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vadd(c_, vmul(a_, b_))); st4m<3>(s.acc, r_); }  // 00362aa8 vmadday.xy ACC,vf3,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vadd(c_, vmul(a_, b_))); st4m<3>(s.vf[6], r_); }  // 00362aac vmaddz.xy vf6,vf4,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[10]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[6], r_); }  // 00362ab0 vmulx.xyzw vf6,vf6,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[10]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(a_, b_)); st4m<15>(s.vf[6], r_); }  // 00362ab4 vaddy.xyzw vf6,vf6,vf10
    { const VUState& s = rc::vu0_xfer(false); c.gpr[3].lo = (static_cast<uint64_t>(s.vf[6].u[1]) << 32) | s.vf[6].u[0]; c.gpr[3].hi = (static_cast<uint64_t>(s.vf[6].u[3]) << 32) | s.vf[6].u[2]; }  // 00362ab8 qmfc2 v1,vf6
    I_SD(c, 3, 29, 24);  // 00362abc sd v1,0x18(sp)
    I_ADDI(c, 1, 1, 16);  // 00362ac0 addi at,at,0x10
    br = B_NE(c, 5, 0);  // 00362ac4 bne a1,zero,0x00362968 /00362ac8 addi sp,sp,0x20
    I_ADDI(c, 29, 29, 32);
    if (br) { goto L_00362968; }
    I_LUI(c, 31, 0x7000u);  // 00362acc jr ra /00362ad0 lui ra,0x7000
    return;
    // (not reached: the last block jumps back or returns)
}

// world_tie_chain_a's subroutine (called by world_tie_chain_b too): the wait for the fromSPR DMA (D8's CHCR at a0 -
// 0x3000), ra put back to the scratchpad's base.
// orig: L1:0x00362bf4
void tie_wait_from_spr(Ctx& c) {
    const ImageTable& t = image_row("tie_wait_from_spr");
    const ImageTable::Globals& G = t.g;
    (void)G;
    bool br = false; (void)br;
L_00362bf4:;
    I_LW(c, 1, 4, -12288);  // 00362bf4 lw at,-0x3000(a0)
    ;  // 00362bf8 nop 
    ;  // 00362bfc nop 
    ;  // 00362c00 nop 
    I_ANDI(c, 1, 1, 0x100u);  // 00362c04 andi at,at,0x100
    ;  // 00362c08 nop 
    br = B_NE(c, 1, 0);  // 00362c0c bne at,zero,0x00362bf4 /00362c10 nop
    ;
    if (br) { goto L_00362bf4; }
    I_LUI(c, 31, 0x7000u);  // 00362c14 jr ra /00362c18 lui ra,0x7000
    return;
    // (not reached: the last block jumps back or returns)
}

// The lighting (rac1's world_tie_lighting 0x297728, render_frame's call after the ties' DMA): lists c and the lighting
// list in, the instances relit from the light block. Its subroutine: the toSPR wait (L1 0x365160).
// orig: L1:0x00364060 (L22 0x3716b8, front 0x2f3e78)
void world_tie_lighting(Ctx& c) {
    const ImageTable& t = image_row("world_tie_lighting");
    const ImageTable::Globals& G = t.g;
    (void)G;
    const uint32_t F = t.f.world_tie_lighting;
    bool br = false; (void)br;
    I_PCPYLD(c, 16, 16, 0);  // 00364060 pcpyld s0,s0,zero
    I_PCPYLD(c, 17, 17, 0);  // 00364064 pcpyld s1,s1,zero
    I_PCPYLD(c, 18, 18, 0);  // 00364068 pcpyld s2,s2,zero
    I_PCPYLD(c, 19, 19, 0);  // 0036406c pcpyld s3,s3,zero
    I_PCPYLD(c, 20, 20, 0);  // 00364070 pcpyld s4,s4,zero
    I_PCPYLD(c, 21, 21, 0);  // 00364074 pcpyld s5,s5,zero
    I_PCPYLD(c, 22, 22, 0);  // 00364078 pcpyld s6,s6,zero
    I_PCPYLD(c, 23, 23, 0);  // 0036407c pcpyld s7,s7,zero
    I_PCPYLD(c, 29, 29, 0);  // 00364080 pcpyld sp,sp,zero
    I_PCPYLD(c, 30, 30, 0);  // 00364084 pcpyld s8,s8,zero
    I_PCPYLD(c, 31, 31, 0);  // 00364088 pcpyld ra,ra,zero
    I_LUI(c, 31, 0x7000u);  // 0036408c lui ra,0x7000
    I_LUI(c, 4, 0x1001u);  // 00364090 lui a0,0x1001
    I_ORI(c, 5, 0, 0x100u);  // 00364094 ori a1,zero,0x100
    I_LW(c, 3, 28, static_cast<int32_t>(G.tie_list_light_n - t.gp));  // 00364098 lw v1,0x3c0c(gp)
    c.set32(2, static_cast<int32_t>(hi(G.tie_list_light)));  // 0036409c lui v0,0x23
    I_ADDIU(c, 2, 2, lo(G.tie_list_light));  // 003640a0 addiu v0,v0,-0x4b00
    I_ADDI(c, 1, 31, 4096);  // 003640a4 addi at,ra,0x1000
    I_ADDI(c, 3, 3, 14);  // 003640a8 addi v1,v1,0xe
    I_SW(c, 1, 4, -11136);  // 003640ac sw at,-0x2b80(a0)
    I_SRL(c, 3, 3, 4);  // 003640b0 srl v1,v1,0x4
    I_SW(c, 2, 4, -11248);  // 003640b4 sw v0,-0x2bf0(a0)
    br = B_EQ(c, 3, 0);  // 003640b8 beq v1,zero,0x003640c8 /003640bc sw v1,-0x2be0(a0)
    I_SW(c, 3, 4, -11232);
    if (br) { goto L_003640c8; }
    setw(c, 31, F + 0x68u);  // 003640c0 jal 0x00365160 /003640c4 sw a1,-0x2c00(a0)
    I_SW(c, 5, 4, -11264);
    goto L_00365160;
L_003640c8:;
    I_LW(c, 3, 28, static_cast<int32_t>(G.tie_list_c_n - t.gp));  // 003640c8 lw v1,0x3c00(gp)
    c.set32(2, static_cast<int32_t>(hi(G.tie_list_c)));  // 003640cc lui v0,0x23
    I_ADDIU(c, 2, 2, lo(G.tie_list_c));  // 003640d0 addiu v0,v0,-0x5f00
    I_ADDI(c, 1, 31, 2048);  // 003640d4 addi at,ra,0x800
    I_ADDI(c, 3, 3, 14);  // 003640d8 addi v1,v1,0xe
    I_SW(c, 1, 4, -11136);  // 003640dc sw at,-0x2b80(a0)
    I_SRL(c, 3, 3, 4);  // 003640e0 srl v1,v1,0x4
    I_SW(c, 2, 4, -11248);  // 003640e4 sw v0,-0x2bf0(a0)
    br = B_EQ(c, 3, 0);  // 003640e8 beq v1,zero,0x003640f8 /003640ec sw v1,-0x2be0(a0)
    I_SW(c, 3, 4, -11232);
    if (br) { goto L_003640f8; }
    setw(c, 31, F + 0x98u);  // 003640f0 jal 0x00365160 /003640f4 sw a1,-0x2c00(a0)
    I_SW(c, 5, 4, -11264);
    goto L_00365160;
L_003640f8:;
    I_ADDI(c, 1, 31, 14336);  // 003640f8 addi at,ra,0x3800
    c.set32(2, static_cast<int32_t>(hi(G.joint_masks)));  // 003640fc lui v0,0x26
    I_ADDIU(c, 2, 2, lo(G.joint_masks));  // 00364100 addiu v0,v0,-0xbf0
    I_ADDI(c, 3, 0, 128);  // 00364104 addi v1,zero,0x80
    I_SW(c, 1, 4, -11136);  // 00364108 sw at,-0x2b80(a0)
    I_SW(c, 2, 4, -11248);  // 0036410c sw v0,-0x2bf0(a0)
    I_SW(c, 3, 4, -11232);  // 00364110 sw v1,-0x2be0(a0)
    I_SW(c, 5, 4, -11264);  // 00364114 sw a1,-0x2c00(a0)
    I_ADDI(c, 1, 31, 4096);  // 00364118 addi at,ra,0x1000
    I_LW(c, 4, 28, static_cast<int32_t>(G.tie_list_light_n - t.gp));  // 0036411c lw a0,0x3c0c(gp)
    I_ADDI(c, 2, 31, 2048);  // 00364120 addi v0,ra,0x800
    I_LW(c, 5, 28, static_cast<int32_t>(G.tie_list_c_n - t.gp));  // 00364124 lw a1,0x3c00(gp)
    I_ADDI(c, 3, 31, 0);  // 00364128 addi v1,ra,0x0
    I_ADDI(c, 6, 0, 16384);  // 0036412c addi a2,zero,0x4000
    I_ADD(c, 7, 4, 5);  // 00364130 add a3,a0,a1
    I_ADD(c, 4, 4, 1);  // 00364134 add a0,a0,at
    br = B_EQ(c, 7, 0);  // 00364138 beq a3,zero,0x00365150 /0036413c add a1,a1,v0
    I_ADD(c, 5, 5, 2);
    if (br) { goto L_00365150; }
    I_SH(c, 6, 4, 0);  // 00364140 sh a2,0x0(a0)
    I_SH(c, 6, 5, 0);  // 00364144 sh a2,0x0(a1)
    I_LH(c, 5, 2, 0);  // 00364148 lh a1,0x0(v0)
    I_ADDI(c, 2, 2, 2);  // 0036414c addi v0,v0,0x2
    I_LH(c, 4, 1, 0);  // 00364150 lh a0,0x0(at)
    I_ADDI(c, 1, 1, 2);  // 00364154 addi at,at,0x2
    I_ANDI(c, 5, 5, 0x7fffu);  // 00364158 andi a1,a1,0x7fff
    ;  // 0036415c nop 
L_00364160:;
    br = B_EQ(c, 4, 5);  // 00364160 beq a0,a1,0x003641a0 /00364164 sub a2,a1,a0
    I_SUB(c, 6, 5, 4);
    if (br) { goto L_003641a0; }
    br = B_LTZ(c, 6);  // 00364168 bltz a2,0x00364188 /0036416c nop
    ;
    if (br) { goto L_00364188; }
    I_SH(c, 4, 3, 0);  // 00364170 sh a0,0x0(v1)
    I_ADDI(c, 3, 3, 2);  // 00364174 addi v1,v1,0x2
    I_LHU(c, 4, 1, 0);  // 00364178 lhu a0,0x0(at)
    I_ADDI(c, 1, 1, 2);  // 0036417c addi at,at,0x2
    ;  // 00364180 j 0x00364160 /00364184 nop
    goto L_00364160;
L_00364188:;
    I_SH(c, 5, 3, 0);  // 00364188 sh a1,0x0(v1)
    I_ADDI(c, 3, 3, 2);  // 0036418c addi v1,v1,0x2
    I_LHU(c, 5, 2, 0);  // 00364190 lhu a1,0x0(v0)
    I_ADDI(c, 2, 2, 2);  // 00364194 addi v0,v0,0x2
    I_ANDI(c, 5, 5, 0x7fffu);  // 00364198 j 0x00364160 /0036419c andi a1,a1,0x7fff
    goto L_00364160;
L_003641a0:;
    I_SH(c, 4, 3, 0);  // 003641a0 sh a0,0x0(v1)
    I_ADDI(c, 6, 0, 16384);  // 003641a4 addi a2,zero,0x4000
    br = B_EQ(c, 4, 6);  // 003641a8 beq a0,a2,0x003641c8 /003641ac addi v1,v1,0x2
    I_ADDI(c, 3, 3, 2);
    if (br) { goto L_003641c8; }
    I_LHU(c, 5, 2, 0);  // 003641b0 lhu a1,0x0(v0)
    I_ADDI(c, 2, 2, 2);  // 003641b4 addi v0,v0,0x2
    I_LHU(c, 4, 1, 0);  // 003641b8 lhu a0,0x0(at)
    I_ADDI(c, 1, 1, 2);  // 003641bc addi at,at,0x2
    I_ANDI(c, 5, 5, 0x7fffu);  // 003641c0 j 0x00364160 /003641c4 andi a1,a1,0x7fff
    goto L_00364160;
L_003641c8:;
    I_LW(c, 1, 28, static_cast<int32_t>(G.tie_inst - t.gp));  // 003641c8 lw at,0x3be4(gp)
    c.set32(3, static_cast<int32_t>(hi(G.tie_end_queue)));  // 003641cc lui v1,0x22
    I_ADDIU(c, 3, 3, lo(G.tie_end_queue));  // 003641d0 addiu v1,v1,0x6e00
    I_LW(c, 2, 28, static_cast<int32_t>(G.tie_inst_data - t.gp));  // 003641d4 lw v0,0x3bec(gp)
    I_LW(c, 4, 28, static_cast<int32_t>(G.tie_classes_p - t.gp));  // 003641d8 lw a0,0x3bf4(gp)
    ;  // 003641dc nop 
    I_SW(c, 1, 31, 3968);  // 003641e0 sw at,0xf80(ra)
    I_SW(c, 2, 31, 3972);  // 003641e4 sw v0,0xf84(ra)
    I_SW(c, 3, 31, 3976);  // 003641e8 sw v1,0xf88(ra)
    I_SW(c, 4, 31, 3980);  // 003641ec sw a0,0xf8c(ra)
    I_LUI(c, 4, 0x1001u);  // 003641f0 lui a0,0x1001
    ;  // 003641f4 nop 
    setw(c, 31, F + 0x1a0u);  // 003641f8 jal 0x00365160 /003641fc ori a1,zero,0x100
    I_ORI(c, 5, 0, 0x100u);
    goto L_00365160;
L_00364200:;
    I_ADDI(c, 1, 31, 2048);  // 00364200 addi at,ra,0x800
    c.set32(2, static_cast<int32_t>(hi(G.light_block)));  // 00364204 lui v0,0x1c
    I_ADDIU(c, 2, 2, lo(G.light_block));  // 00364208 addiu v0,v0,0x7240
    I_ADDI(c, 3, 0, 16);  // 0036420c addi v1,zero,0x10
    I_SW(c, 1, 4, -11136);  // 00364210 sw at,-0x2b80(a0)
    I_SLL(c, 3, 3, 6);  // 00364214 sll v1,v1,0x6
    I_SRL(c, 3, 3, 4);  // 00364218 srl v1,v1,0x4
    I_SW(c, 2, 4, -11248);  // 0036421c sw v0,-0x2bf0(a0)
    I_SW(c, 3, 4, -11232);  // 00364220 sw v1,-0x2be0(a0)
    I_SW(c, 5, 4, -11264);  // 00364224 sw a1,-0x2c00(a0)
    setw(c, 31, F + 0x1d0u);  // 00364228 jal 0x00365160 /0036422c nop
    ;
    goto L_00365160;
L_00364230:;
    I_ADDI(c, 1, 31, 3072);  // 00364230 addi at,ra,0xc00
    c.set32(2, static_cast<int32_t>(hi(G.light_block2)));  // 00364234 lui v0,0x1c
    I_ADDIU(c, 2, 2, lo(G.light_block2));  // 00364238 addiu v0,v0,0x7640
    I_ADDI(c, 3, 0, 8);  // 0036423c addi v1,zero,0x8
    I_SW(c, 1, 4, -11136);  // 00364240 sw at,-0x2b80(a0)
    I_SLL(c, 3, 3, 5);  // 00364244 sll v1,v1,0x5
    I_SRL(c, 3, 3, 4);  // 00364248 srl v1,v1,0x4
    I_SW(c, 2, 4, -11248);  // 0036424c sw v0,-0x2bf0(a0)
    I_SW(c, 3, 4, -11232);  // 00364250 sw v1,-0x2be0(a0)
    I_SW(c, 5, 4, -11264);  // 00364254 sw a1,-0x2c00(a0)
    setw(c, 31, F + 0x200u);  // 00364258 jal 0x00365160 /0036425c nop
    ;
    goto L_00365160;
L_00364260:;
    I_ADDI(c, 30, 31, 0);  // 00364260 addi s8,ra,0x0
    I_ADDI(c, 29, 0, -1);  // 00364264 addi sp,zero,-0x1
L_00364268:;
    I_LHU(c, 25, 30, 0);  // 00364268 lhu t9,0x0(s8)
    I_ADDI(c, 30, 30, 2);  // 0036426c addi s8,s8,0x2
    I_LW(c, 1, 31, 3968);  // 00364270 lw at,0xf80(ra)
    I_ADDI(c, 2, 0, 16384);  // 00364274 addi v0,zero,0x4000
    br = B_EQ(c, 25, 2);  // 00364278 beq t9,v0,0x00365120 /0036427c sll t8,t9,0x5
    I_SLL(c, 24, 25, 5);
    if (br) { goto L_00365120; }
    I_ADD(c, 24, 24, 1);  // 00364280 add t8,t8,at
    I_LW(c, 2, 31, 3976);  // 00364284 lw v0,0xf88(ra)
    I_LBU(c, 23, 24, 29);  // 00364288 lbu s7,0x1d(t8)
    ;  // 0036428c nop 
    I_LHU(c, 4, 24, 20);  // 00364290 lhu a0,0x14(t8)
    I_ORI(c, 5, 0, 0xffffu);  // 00364294 ori a1,zero,0xffff
    I_LBU(c, 21, 24, 31);  // 00364298 lbu s5,0x1f(t8)
    I_SLL(c, 23, 23, 2);  // 0036429c sll s7,s7,0x2
    I_LW(c, 3, 31, 3980);  // 003642a0 lw v1,0xf8c(ra)
    I_ADD(c, 23, 23, 2);  // 003642a4 add s7,s7,v0
    I_LW(c, 23, 23, 0);  // 003642a8 lw s7,0x0(s7)
    I_SLL(c, 20, 4, 4);  // 003642ac sll s4,a0,0x4
    br = B_EQ(c, 4, 5);  // 003642b0 beq a0,a1,0x00364268 /003642b4 add s4,s4,v1
    I_ADD(c, 20, 20, 3);
    if (br) { goto L_00364268; }
    I_LW(c, 2, 23, 32);  // 003642b8 lw v0,0x20(s7)
    ;  // 003642bc nop 
    I_LHU(c, 3, 23, 58);  // 003642c0 lhu v1,0x3a(s7)
    ;  // 003642c4 nop 
    I_LW(c, 16, 23, 48);  // 003642c8 lw s0,0x30(s7)
    I_SUB(c, 2, 2, 1);  // 003642cc sub v0,v0,at
    I_SRL(c, 2, 2, 5);  // 003642d0 srl v0,v0,0x5
    ;  // 003642d4 nop 
    I_SUB(c, 2, 25, 2);  // 003642d8 sub v0,t9,v0
    ;  // 003642dc nop 
    I_MULT(c, 2, 2, 3);  // 003642e0 mult v0,v0,v1
    ;  // 003642e4 nop 
    I_ADD(c, 16, 16, 2);  // 003642e8 add s0,s0,v0
    ;  // 003642ec nop 
    br = B_EQ(c, 29, 23);  // 003642f0 beq sp,s7,0x00364348 /003642f4 lui a0,0x1001
    I_LUI(c, 4, 0x1001u);
    if (br) { goto L_00364348; }
    I_LW(c, 2, 23, 52);  // 003642f8 lw v0,0x34(s7)
    I_ORI(c, 5, 0, 0x100u);  // 003642fc ori a1,zero,0x100
    I_LHU(c, 22, 23, 56);  // 00364300 lhu s6,0x38(s7)
    I_ADDI(c, 1, 31, 4096);  // 00364304 addi at,ra,0x1000
    I_SW(c, 1, 4, -11136);  // 00364308 sw at,-0x2b80(a0)
    I_ADDI(c, 3, 22, 1);  // 0036430c addi v1,s6,0x1
    I_SW(c, 2, 4, -11248);  // 00364310 sw v0,-0x2bf0(a0)
    I_SRL(c, 3, 3, 1);  // 00364314 srl v1,v1,0x1
    I_SW(c, 3, 4, -11232);  // 00364318 sw v1,-0x2be0(a0)
    I_SW(c, 5, 4, -11264);  // 0036431c sw a1,-0x2c00(a0)
    I_LHU(c, 1, 23, 60);  // 00364320 lhu at,0x3c(s7)
    I_ANDI(c, 1, 1, 0x10u);  // 00364324 andi at,at,0x10
    br = B_EQ(c, 1, 0);  // 00364328 beq at,zero,0x00364338 /0036432c addi at,zero,0x0
    I_ADDI(c, 1, 0, 0);
    if (br) { goto L_00364338; }
    I_LW(c, 1, 23, 76);  // 00364330 lw at,0x4c(s7)
    ;  // 00364334 nop 
L_00364338:;
    I_SW(c, 1, 31, 3984);  // 00364338 sw at,0xf90(ra)
    ;  // 0036433c nop 
    setw(c, 31, F + 0x2e8u);  // 00364340 jal 0x00365160 /00364344 nop
    ;
    goto L_00365160;
L_00364348:;
    I_LBU(c, 2, 24, 30);  // 00364348 lbu v0,0x1e(t8)
    I_DADDU(c, 29, 23, 0);  // 0036434c move sp,s7
    I_LHU(c, 1, 24, 24);  // 00364350 lhu at,0x18(t8)
    ;  // 00364354 nop 
    I_ANDI(c, 3, 2, 0xfeu);  // 00364358 andi v1,v0,0xfe
    ;  // 0036435c nop 
    br = B_EQ(c, 2, 3);  // 00364360 beq v0,v1,0x00364370 /00364364 andi v0,at,0xff00
    I_ANDI(c, 2, 1, 0xff00u);
    if (br) { goto L_00364370; }
    I_SB(c, 3, 24, 30);  // 00364368 sb v1,0x1e(t8)
    ;  // 0036436c nop 
L_00364370:;
    I_ANDI(c, 3, 1, 0xfu);  // 00364370 andi v1,at,0xf
    I_ADDI(c, 5, 31, 2048);  // 00364374 addi a1,ra,0x800
    br = B_NE(c, 2, 0);  // 00364378 bne v0,zero,0x003643a0 /0036437c sll v1,v1,0x6
    I_SLL(c, 3, 3, 6);
    if (br) { goto L_003643a0; }
    I_ADD(c, 3, 3, 5);  // 00364380 add v1,v1,a1
    ;  // 00364384 nop 
    I_LQC2(c, 24, 3, 16);  // 00364388 lqc2 vf24,0x10(v1)
    I_LQC2(c, 25, 3, 48);  // 0036438c lqc2 vf25,0x30(v1)
    I_LQC2(c, 27, 3, 0);  // 00364390 lqc2 vf27,0x0(v1)
    ;  // 00364394 nop 
    I_LQC2(c, 28, 3, 32);  // 00364398 j 0x00364448 /0036439c lqc2 vf28,0x20(v1)
    goto L_00364448;
L_003643a0:;
    I_SRL(c, 2, 2, 4);  // 003643a0 srl v0,v0,0x4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[10], r_); }  // 003643a4 vaddw.xyz vf10,vf0,vf0
    I_ADD(c, 3, 3, 5);  // 003643a8 add v1,v1,a1
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[2]; s.vf[9].u[0] = static_cast<uint32_t>(g.lo); s.vf[9].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[9].u[2] = static_cast<uint32_t>(g.hi); s.vf[9].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 003643ac qmtc2 v0,vf9
    I_LQC2(c, 1, 3, 16);  // 003643b0 lqc2 vf1,0x10(v1)
    I_ANDI(c, 4, 1, 0xf0u);  // 003643b4 andi a0,at,0xf0
    I_LQC2(c, 2, 3, 48);  // 003643b8 lqc2 vf2,0x30(v1)
    I_SLL(c, 4, 4, 2);  // 003643bc sll a0,a0,0x2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[9].u[0])) * (1.0f / 4096.0f)); s.vf[9].u[0] = r0; }  // 003643c0 vitof12.x vf9,vf9
    ;  // 003643c4 nop 
    I_LQC2(c, 3, 3, 0);  // 003643c8 lqc2 vf3,0x0(v1)
    I_LQC2(c, 4, 3, 32);  // 003643cc lqc2 vf4,0x20(v1)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[9]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vsub(a_, b_)); st4m<8>(s.vf[9], r_); }  // 003643d0 vsubx.w vf9,vf0,vf9
    I_ADD(c, 4, 4, 5);  // 003643d4 add a0,a0,a1
    I_LQC2(c, 5, 4, 16);  // 003643d8 lqc2 vf5,0x10(a0)
    I_LQC2(c, 6, 4, 48);  // 003643dc lqc2 vf6,0x30(a0)
    I_LQC2(c, 7, 4, 0);  // 003643e0 lqc2 vf7,0x0(a0)
    I_LQC2(c, 8, 4, 32);  // 003643e4 lqc2 vf8,0x20(a0)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[9]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[1], r_); }  // 003643e8 vmulw.xyzw vf1,vf1,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[9]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[2], r_); }  // 003643ec vmulw.xyzw vf2,vf2,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[9]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[3], r_); }  // 003643f0 vmulw.xyzw vf3,vf3,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[9]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[4], r_); }  // 003643f4 vmulw.xyzw vf4,vf4,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[9]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[5], r_); }  // 003643f8 vmulw.xyzw vf5,vf5,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[9]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[6], r_); }  // 003643fc vmulw.xyzw vf6,vf6,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[9]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[7], r_); }  // 00364400 vmulw.xyzw vf7,vf7,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[9]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[8], r_); }  // 00364404 vmulw.xyzw vf8,vf8,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(ld4(s.vf[5])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(a_, b_)); st4m<15>(s.vf[24], r_); }  // 00364408 vadd.xyzw vf24,vf1,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(ld4(s.vf[6])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(a_, b_)); st4m<15>(s.vf[25], r_); }  // 0036440c vadd.xyzw vf25,vf2,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(ld4(s.vf[7])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(a_, b_)); st4m<15>(s.vf[27], r_); }  // 00364410 vadd.xyzw vf27,vf3,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(ld4(s.vf[8])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(a_, b_)); st4m<15>(s.vf[28], r_); }  // 00364414 vadd.xyzw vf28,vf4,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[24])); const I4 b_ = cop4(ld4(s.vf[24])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[1], r_); }  // 00364418 vmul.xyz vf1,vf24,vf24
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 0036441c vadday.x ACC,vf1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[10])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[1], r_); }  // 00364420 vmaddz.x vf1,vf10,vf1
    rc::cop2(c, 0x4a0253beu);  // 00364424 vrsqrt Q,vf10,vf2
    rc::cop2(c, 0x4a0003bfu);  // 00364428 vwaitq 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[24])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[24], r_); }  // 0036442c vmulq.xyz vf24,vf24,Q
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[25])); const I4 b_ = cop4(ld4(s.vf[25])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[1], r_); }  // 00364430 vmul.xyz vf1,vf25,vf25
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 00364434 vadday.x ACC,vf1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[10])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[1], r_); }  // 00364438 vmaddz.x vf1,vf10,vf1
    rc::cop2(c, 0x4a0253beu);  // 0036443c vrsqrt Q,vf10,vf2
    rc::cop2(c, 0x4a0003bfu);  // 00364440 vwaitq 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[25])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[25], r_); }  // 00364444 vmulq.xyz vf25,vf25,Q
L_00364448:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[27]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.vf[30], r_); }  // 00364448 vaddw.x vf30,vf0,vf27
    I_LW(c, 1, 31, 3972);  // 0036444c lw at,0xf84(ra)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[28]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(a_, b_)); st4m<2>(s.vf[30], r_); }  // 00364450 vaddw.y vf30,vf0,vf28
    I_SLL(c, 2, 25, 6);  // 00364454 sll v0,t9,0x6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vsub(a_, b_)); st4m<8>(s.vf[27], r_); }  // 00364458 vsubw.w vf27,vf0,vf0
    I_ADD(c, 1, 1, 2);  // 0036445c add at,at,v0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vsub(a_, b_)); st4m<8>(s.vf[28], r_); }  // 00364460 vsubw.w vf28,vf0,vf0
    ;  // 00364464 nop 
    I_LQC2(c, 1, 1, 0);  // 00364468 lqc2 vf1,0x0(at)
    I_LQC2(c, 2, 1, 16);  // 0036446c lqc2 vf2,0x10(at)
    I_LQC2(c, 3, 1, 32);  // 00364470 lqc2 vf3,0x20(at)
    ;  // 00364474 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[1], r_); }  // 00364478 vmulw.xyz vf1,vf1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[2], r_); }  // 0036447c vmulw.xyz vf2,vf2,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[3]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[3], r_); }  // 00364480 vmulw.xyz vf3,vf3,vf3
    ;  // 00364484 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(ld4(s.vf[1])); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vsub(a_, b_)); st4m<1>(s.vf[4], r_); }  // 00364488 vsub.x vf4,vf0,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(ld4(s.vf[2])); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vsub(a_, b_)); st4m<2>(s.vf[5], r_); }  // 0036448c vsub.y vf5,vf0,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(ld4(s.vf[3])); [[maybe_unused]] const I4 r_ = fin_flags<4>(s, vsub(a_, b_)); st4m<4>(s.vf[6], r_); }  // 00364490 vsub.z vf6,vf0,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vsub(a_, b_)); st4m<1>(s.vf[5], r_); }  // 00364494 vsuby.x vf5,vf0,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 2)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vsub(a_, b_)); st4m<1>(s.vf[6], r_); }  // 00364498 vsubz.x vf6,vf0,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vsub(a_, b_)); st4m<2>(s.vf[4], r_); }  // 0036449c vsubx.y vf4,vf0,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 2)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vsub(a_, b_)); st4m<2>(s.vf[6], r_); }  // 003644a0 vsubz.y vf6,vf0,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[3]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<4>(s, vsub(a_, b_)); st4m<4>(s.vf[4], r_); }  // 003644a4 vsubx.z vf4,vf0,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[3]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<4>(s, vsub(a_, b_)); st4m<4>(s.vf[5], r_); }  // 003644a8 vsuby.z vf5,vf0,vf3
    ;  // 003644ac nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[24]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 003644b0 vmulax.xyz ACC,vf4,vf24
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[24]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.acc, r_); }  // 003644b4 vmadday.xyz ACC,vf5,vf24
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[24]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.vf[1], r_); }  // 003644b8 vmaddz.xyz vf1,vf6,vf24
    ;  // 003644bc nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[25]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 003644c0 vmulax.xyz ACC,vf4,vf25
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[25]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.acc, r_); }  // 003644c4 vmadday.xyz ACC,vf5,vf25
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[25]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.vf[2], r_); }  // 003644c8 vmaddz.xyz vf2,vf6,vf25
    ;  // 003644cc nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.vf[24], r_); }  // 003644d0 vaddx.x vf24,vf0,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.vf[25], r_); }  // 003644d4 vaddy.x vf25,vf0,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 2)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.vf[26], r_); }  // 003644d8 vaddz.x vf26,vf0,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(a_, b_)); st4m<2>(s.vf[24], r_); }  // 003644dc vaddx.y vf24,vf0,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(a_, b_)); st4m<2>(s.vf[25], r_); }  // 003644e0 vaddy.y vf25,vf0,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 2)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(a_, b_)); st4m<2>(s.vf[26], r_); }  // 003644e4 vaddz.y vf26,vf0,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(ld4(s.vf[0])); [[maybe_unused]] const I4 r_ = fin_flags<12>(s, vsub(a_, b_)); st4m<12>(s.vf[24], r_); }  // 003644e8 vsub.zw vf24,vf0,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(ld4(s.vf[0])); [[maybe_unused]] const I4 r_ = fin_flags<12>(s, vsub(a_, b_)); st4m<12>(s.vf[25], r_); }  // 003644ec vsub.zw vf25,vf0,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(ld4(s.vf[0])); [[maybe_unused]] const I4 r_ = fin_flags<12>(s, vsub(a_, b_)); st4m<12>(s.vf[26], r_); }  // 003644f0 vsub.zw vf26,vf0,vf0
    ;  // 003644f4 nop 
    I_ADDI(c, 12, 0, 1799);  // 003644f8 addi t4,zero,0x707
    I_LUI(c, 13, 0xe00u);  // 003644fc lui t5,0xe00
    I_ADDI(c, 13, 13, 3584);  // 00364500 addi t5,t5,0xe00
    I_LUI(c, 14, 0x4780u);  // 00364504 lui t6,0x4780
    I_PEXTLW(c, 14, 14, 14);  // 00364508 pextlw t6,t6,t6
    I_PEXTLW(c, 14, 14, 14);  // 0036450c pextlw t6,t6,t6
    I_ADDI(c, 15, 0, 1);  // 00364510 addi t7,zero,0x1
    I_ADDI(c, 17, 31, 4096);  // 00364514 addi s1,ra,0x1000
    I_ADDI(c, 18, 31, 8192);  // 00364518 addi s2,ra,0x2000
    I_ADDI(c, 19, 22, 3);  // 0036451c addi s3,s6,0x3
    I_ADDI(c, 18, 18, -16);  // 00364520 addi s2,s2,-0x10
    I_SRL(c, 19, 19, 2);  // 00364524 srl s3,s3,0x2
    I_LW(c, 11, 16, 0);  // 00364528 lw t3,0x0(s0)
    I_SLL(c, 19, 19, 4);  // 0036452c sll s3,s3,0x4
    I_LW(c, 4, 16, 4);  // 00364530 lw a0,0x4(s0)
    I_ADD(c, 19, 19, 18);  // 00364534 add s3,s3,s2
    I_LW(c, 5, 16, 8);  // 00364538 lw a1,0x8(s0)
    I_SRL(c, 10, 11, 24);  // 0036453c srl t2,t3,0x18
    I_SLL(c, 11, 11, 8);  // 00364540 sll t3,t3,0x8
    I_ADDI(c, 16, 16, 12);  // 00364544 addi s0,s0,0xc
    I_SRL(c, 11, 11, 8);  // 00364548 srl t3,t3,0x8
    I_LUI(c, 6, 0x8000u);  // 0036454c lui a2,0x8000
    I_OR(c, 11, 11, 6);  // 00364550 or t3,t3,a2
    ;  // 00364554 nop 
    I_PPACW(c, 11, 11, 11);  // 00364558 ppacw t3,t3,t3
    I_PPACW(c, 11, 11, 11);  // 0036455c ppacw t3,t3,t3
    I_PEXTLH(c, 4, 0, 4);  // 00364560 pextlh a0,zero,a0
    I_PEXTLH(c, 5, 0, 5);  // 00364564 pextlh a1,zero,a1
    I_PEXT5(c, 4, 0, 4);  // 00364568 pext5 a0,a0
    I_PEXT5(c, 5, 0, 5);  // 0036456c pext5 a1,a1
    I_DSRLV(c, 4, 4, 10);  // 00364570 dsrlv a0,a0,t2
    I_DSRLV(c, 5, 5, 10);  // 00364574 dsrlv a1,a1,t2
    I_PCPYLD(c, 4, 5, 4);  // 00364578 pcpyld a0,a1,a0
    (void)rc::vu0_xfer(false);  // 0036457c qmtc2 zero,vf0
    I_PADDUB(c, 4, 4, 11);  // 00364580 paddub a0,a0,t3
    ;  // 00364584 pref 0x0,0x40(s0)
L_00364588:;
    I_PEXTLB(c, 2, 0, 4);  // 00364588 pextlb v0,zero,a0
    (void)rc::vu0_xfer(false);  // 0036458c qmtc2 zero,vf0
    I_PEXTUB(c, 4, 0, 4);  // 00364590 pextub a0,zero,a0
    (void)rc::vu0_xfer(false);  // 00364594 qmtc2 zero,vf0
    I_LHU(c, 5, 17, 6);  // 00364598 lhu a1,0x6(s1)
    I_PEXTLH(c, 1, 0, 2);  // 0036459c pextlh at,zero,v0
    I_LHU(c, 6, 17, 14);  // 003645a0 lhu a2,0xe(s1)
    I_PEXTUH(c, 2, 0, 2);  // 003645a4 pextuh v0,zero,v0
    I_LHU(c, 7, 17, 22);  // 003645a8 lhu a3,0x16(s1)
    I_PEXTLH(c, 3, 0, 4);  // 003645ac pextlh v1,zero,a0
    I_LHU(c, 8, 17, 30);  // 003645b0 lhu t0,0x1e(s1)
    I_PEXTUH(c, 4, 0, 4);  // 003645b4 pextuh a0,zero,a0
    I_PADDUW(c, 1, 1, 14);  // 003645b8 padduw at,at,t6
    (void)rc::vu0_xfer(false);  // 003645bc qmtc2 zero,vf0
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[9].u[0] = static_cast<uint32_t>(g.lo); s.vf[9].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[9].u[2] = static_cast<uint32_t>(g.hi); s.vf[9].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 003645c0 qmtc2 at,vf9
    I_PADDUW(c, 2, 2, 14);  // 003645c4 padduw v0,v0,t6
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[2]; s.vf[10].u[0] = static_cast<uint32_t>(g.lo); s.vf[10].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[10].u[2] = static_cast<uint32_t>(g.hi); s.vf[10].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 003645c8 qmtc2 v0,vf10
    I_PADDUW(c, 3, 3, 14);  // 003645cc padduw v1,v1,t6
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[3]; s.vf[11].u[0] = static_cast<uint32_t>(g.lo); s.vf[11].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[11].u[2] = static_cast<uint32_t>(g.hi); s.vf[11].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 003645d0 qmtc2 v1,vf11
    I_PADDUW(c, 4, 4, 14);  // 003645d4 padduw a0,a0,t6
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[4]; s.vf[12].u[0] = static_cast<uint32_t>(g.lo); s.vf[12].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[12].u[2] = static_cast<uint32_t>(g.hi); s.vf[12].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 003645d8 qmtc2 a0,vf12
    I_PEXTLB(c, 5, 12, 5);  // 003645dc pextlb a1,t4,a1
    I_PEXTLH(c, 5, 13, 5);  // 003645e0 pextlh a1,t5,a1
    (void)rc::vu0_xfer(false);  // 003645e4 qmtc2 zero,vf0
    I_PSLLW(c, 5, 5, 3);  // 003645e8 psllw a1,a1,0x3
    (void)rc::vu0_xfer(false);  // 003645ec qmtc2 zero,vf0
    I_LD(c, 9, 5, 0);  // 003645f0 ld t1,0x0(a1)
    I_DSRL32(c, 5, 5, 0);  // 003645f4 dsrl32 a1,a1,0x0
    I_LD(c, 5, 5, 0);  // 003645f8 ld a1,0x0(a1)
    I_PEXTLB(c, 6, 12, 6);  // 003645fc pextlb a2,t4,a2
    I_PEXTLH(c, 6, 13, 6);  // 00364600 pextlh a2,t5,a2
    (void)rc::vu0_xfer(false);  // 00364604 qmtc2 zero,vf0
    I_PCPYLD(c, 5, 5, 9);  // 00364608 pcpyld a1,a1,t1
    (void)rc::vu0_xfer(false);  // 0036460c qmtc2 zero,vf0
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[5]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00364610 qmtc2 a1,vf1
    I_PSLLW(c, 6, 6, 3);  // 00364614 psllw a2,a2,0x3
    I_LD(c, 9, 6, 0);  // 00364618 ld t1,0x0(a2)
    I_DSRL32(c, 6, 6, 0);  // 0036461c dsrl32 a2,a2,0x0
    I_LD(c, 6, 6, 0);  // 00364620 ld a2,0x0(a2)
    I_PEXTLB(c, 7, 12, 7);  // 00364624 pextlb a3,t4,a3
    I_PEXTLH(c, 7, 13, 7);  // 00364628 pextlh a3,t5,a3
    (void)rc::vu0_xfer(false);  // 0036462c qmtc2 zero,vf0
    I_PCPYLD(c, 6, 6, 9);  // 00364630 pcpyld a2,a2,t1
    (void)rc::vu0_xfer(false);  // 00364634 qmtc2 zero,vf0
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[6]; s.vf[2].u[0] = static_cast<uint32_t>(g.lo); s.vf[2].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[2].u[2] = static_cast<uint32_t>(g.hi); s.vf[2].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00364638 qmtc2 a2,vf2
    I_PSLLW(c, 7, 7, 3);  // 0036463c psllw a3,a3,0x3
    I_LD(c, 9, 7, 0);  // 00364640 ld t1,0x0(a3)
    I_DSRL32(c, 7, 7, 0);  // 00364644 dsrl32 a3,a3,0x0
    I_LD(c, 7, 7, 0);  // 00364648 ld a3,0x0(a3)
    I_PEXTLB(c, 8, 12, 8);  // 0036464c pextlb t0,t4,t0
    I_PEXTLH(c, 8, 13, 8);  // 00364650 pextlh t0,t5,t0
    I_LW(c, 4, 16, 0);  // 00364654 lw a0,0x0(s0)
    I_PCPYLD(c, 7, 7, 9);  // 00364658 pcpyld a3,a3,t1
    I_LW(c, 3, 16, 4);  // 0036465c lw v1,0x4(s0)
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[7]; s.vf[3].u[0] = static_cast<uint32_t>(g.lo); s.vf[3].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[3].u[2] = static_cast<uint32_t>(g.hi); s.vf[3].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00364660 qmtc2 a3,vf3
    I_PSLLW(c, 8, 8, 3);  // 00364664 psllw t0,t0,0x3
    I_LD(c, 9, 8, 0);  // 00364668 ld t1,0x0(t0)
    I_PEXTLH(c, 4, 0, 4);  // 0036466c pextlh a0,zero,a0
    I_DSRL32(c, 8, 8, 0);  // 00364670 dsrl32 t0,t0,0x0
    I_ADDI(c, 16, 16, 8);  // 00364674 addi s0,s0,0x8
    I_LD(c, 8, 8, 0);  // 00364678 ld t0,0x0(t0)
    I_PEXTLH(c, 3, 0, 3);  // 0036467c pextlh v1,zero,v1
    I_ADDI(c, 17, 17, 32);  // 00364680 addi s1,s1,0x20
    I_ADDI(c, 18, 18, 16);  // 00364684 addi s2,s2,0x10
    I_PCPYLD(c, 8, 8, 9);  // 00364688 pcpyld t0,t0,t1
    (void)rc::vu0_xfer(false);  // 0036468c qmtc2 zero,vf0
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[8]; s.vf[4].u[0] = static_cast<uint32_t>(g.lo); s.vf[4].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[4].u[2] = static_cast<uint32_t>(g.hi); s.vf[4].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00364690 qmtc2 t0,vf4
    I_PEXT5(c, 4, 0, 4);  // 00364694 pext5 a0,a0
    br = B_NE(c, 15, 0);  // 00364698 bne t7,zero,0x00364848 /0036469c vcallms 0x58
    tie_light_vcallms(c, 0x58u);
    if (br) { goto L_00364848; }
    { const VUState& s = rc::vu0_xfer(false); c.gpr[5].lo = (static_cast<uint64_t>(s.vf[5].u[1]) << 32) | s.vf[5].u[0]; c.gpr[5].hi = (static_cast<uint64_t>(s.vf[5].u[3]) << 32) | s.vf[5].u[2]; }  // 003646a0 qmfc2 a1,vf5
    I_PEXT5(c, 3, 0, 3);  // 003646a4 pext5 v1,v1
    { const VUState& s = rc::vu0_xfer(false); c.gpr[6].lo = (static_cast<uint64_t>(s.vf[6].u[1]) << 32) | s.vf[6].u[0]; c.gpr[6].hi = (static_cast<uint64_t>(s.vf[6].u[3]) << 32) | s.vf[6].u[2]; }  // 003646a8 qmfc2 a2,vf6
    I_DSRLV(c, 4, 4, 10);  // 003646ac dsrlv a0,a0,t2
    I_DSRLV(c, 3, 3, 10);  // 003646b0 dsrlv v1,v1,t2
    ;  // 003646b4 nop 
    { const VUState& s = rc::vu0_xfer(false); c.gpr[7].lo = (static_cast<uint64_t>(s.vf[7].u[1]) << 32) | s.vf[7].u[0]; c.gpr[7].hi = (static_cast<uint64_t>(s.vf[7].u[3]) << 32) | s.vf[7].u[2]; }  // 003646b8 qmfc2 a3,vf7
    I_PCPYLD(c, 4, 3, 4);  // 003646bc pcpyld a0,v1,a0
    { const VUState& s = rc::vu0_xfer(false); c.gpr[8].lo = (static_cast<uint64_t>(s.vf[8].u[1]) << 32) | s.vf[8].u[0]; c.gpr[8].hi = (static_cast<uint64_t>(s.vf[8].u[3]) << 32) | s.vf[8].u[2]; }  // 003646c0 qmfc2 t0,vf8
    I_PPACH(c, 5, 6, 5);  // 003646c4 ppach a1,a2,a1
    I_PADDUB(c, 4, 4, 11);  // 003646c8 paddub a0,a0,t3
    (void)rc::vu0_xfer(false);  // 003646cc qmtc2 zero,vf0
    I_PPACH(c, 7, 8, 7);  // 003646d0 ppach a3,t0,a3
    ;  // 003646d4 pref 0x0,0x40(s0)
    I_PPACB(c, 5, 7, 5);  // 003646d8 ppacb a1,a3,a1
    (void)rc::vu0_xfer(false);  // 003646dc qmtc2 zero,vf0
    br = B_EQ(c, 18, 19);  // 003646e0 beq s2,s3,0x00364870 /003646e4 sq a1,0x0(s2)
    I_SQ(c, 5, 18, 0);
    if (br) { goto L_00364870; }
L_003646e8:;
    I_PEXTLB(c, 2, 0, 4);  // 003646e8 pextlb v0,zero,a0
    (void)rc::vu0_xfer(false);  // 003646ec qmtc2 zero,vf0
    I_PEXTUB(c, 4, 0, 4);  // 003646f0 pextub a0,zero,a0
    (void)rc::vu0_xfer(false);  // 003646f4 qmtc2 zero,vf0
    I_LHU(c, 5, 17, 6);  // 003646f8 lhu a1,0x6(s1)
    I_PEXTLH(c, 1, 0, 2);  // 003646fc pextlh at,zero,v0
    I_LHU(c, 6, 17, 14);  // 00364700 lhu a2,0xe(s1)
    I_PEXTUH(c, 2, 0, 2);  // 00364704 pextuh v0,zero,v0
    I_LHU(c, 7, 17, 22);  // 00364708 lhu a3,0x16(s1)
    I_PEXTLH(c, 3, 0, 4);  // 0036470c pextlh v1,zero,a0
    I_LHU(c, 8, 17, 30);  // 00364710 lhu t0,0x1e(s1)
    I_PEXTUH(c, 4, 0, 4);  // 00364714 pextuh a0,zero,a0
    I_PADDUW(c, 1, 1, 14);  // 00364718 padduw at,at,t6
    (void)rc::vu0_xfer(false);  // 0036471c qmtc2 zero,vf0
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[13].u[0] = static_cast<uint32_t>(g.lo); s.vf[13].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[13].u[2] = static_cast<uint32_t>(g.hi); s.vf[13].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00364720 qmtc2 at,vf13
    I_PADDUW(c, 2, 2, 14);  // 00364724 padduw v0,v0,t6
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[2]; s.vf[14].u[0] = static_cast<uint32_t>(g.lo); s.vf[14].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[14].u[2] = static_cast<uint32_t>(g.hi); s.vf[14].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00364728 qmtc2 v0,vf14
    I_PADDUW(c, 3, 3, 14);  // 0036472c padduw v1,v1,t6
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[3]; s.vf[15].u[0] = static_cast<uint32_t>(g.lo); s.vf[15].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[15].u[2] = static_cast<uint32_t>(g.hi); s.vf[15].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00364730 qmtc2 v1,vf15
    I_PADDUW(c, 4, 4, 14);  // 00364734 padduw a0,a0,t6
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[4]; s.vf[16].u[0] = static_cast<uint32_t>(g.lo); s.vf[16].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[16].u[2] = static_cast<uint32_t>(g.hi); s.vf[16].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00364738 qmtc2 a0,vf16
    I_PEXTLB(c, 5, 12, 5);  // 0036473c pextlb a1,t4,a1
    I_PEXTLH(c, 5, 13, 5);  // 00364740 pextlh a1,t5,a1
    (void)rc::vu0_xfer(false);  // 00364744 qmtc2 zero,vf0
    I_PSLLW(c, 5, 5, 3);  // 00364748 psllw a1,a1,0x3
    (void)rc::vu0_xfer(false);  // 0036474c qmtc2 zero,vf0
    I_LD(c, 9, 5, 0);  // 00364750 ld t1,0x0(a1)
    I_DSRL32(c, 5, 5, 0);  // 00364754 dsrl32 a1,a1,0x0
    I_LD(c, 5, 5, 0);  // 00364758 ld a1,0x0(a1)
    I_PEXTLB(c, 6, 12, 6);  // 0036475c pextlb a2,t4,a2
    I_PEXTLH(c, 6, 13, 6);  // 00364760 pextlh a2,t5,a2
    (void)rc::vu0_xfer(false);  // 00364764 qmtc2 zero,vf0
    I_PCPYLD(c, 5, 5, 9);  // 00364768 pcpyld a1,a1,t1
    (void)rc::vu0_xfer(false);  // 0036476c qmtc2 zero,vf0
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[5]; s.vf[5].u[0] = static_cast<uint32_t>(g.lo); s.vf[5].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[5].u[2] = static_cast<uint32_t>(g.hi); s.vf[5].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00364770 qmtc2 a1,vf5
    I_PSLLW(c, 6, 6, 3);  // 00364774 psllw a2,a2,0x3
    I_LD(c, 9, 6, 0);  // 00364778 ld t1,0x0(a2)
    I_DSRL32(c, 6, 6, 0);  // 0036477c dsrl32 a2,a2,0x0
    I_LD(c, 6, 6, 0);  // 00364780 ld a2,0x0(a2)
    I_PEXTLB(c, 7, 12, 7);  // 00364784 pextlb a3,t4,a3
    I_PEXTLH(c, 7, 13, 7);  // 00364788 pextlh a3,t5,a3
    (void)rc::vu0_xfer(false);  // 0036478c qmtc2 zero,vf0
    I_PCPYLD(c, 6, 6, 9);  // 00364790 pcpyld a2,a2,t1
    (void)rc::vu0_xfer(false);  // 00364794 qmtc2 zero,vf0
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[6]; s.vf[6].u[0] = static_cast<uint32_t>(g.lo); s.vf[6].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[6].u[2] = static_cast<uint32_t>(g.hi); s.vf[6].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00364798 qmtc2 a2,vf6
    I_PSLLW(c, 7, 7, 3);  // 0036479c psllw a3,a3,0x3
    I_LD(c, 9, 7, 0);  // 003647a0 ld t1,0x0(a3)
    I_DSRL32(c, 7, 7, 0);  // 003647a4 dsrl32 a3,a3,0x0
    I_LD(c, 7, 7, 0);  // 003647a8 ld a3,0x0(a3)
    I_PEXTLB(c, 8, 12, 8);  // 003647ac pextlb t0,t4,t0
    I_PEXTLH(c, 8, 13, 8);  // 003647b0 pextlh t0,t5,t0
    I_LW(c, 4, 16, 0);  // 003647b4 lw a0,0x0(s0)
    I_PCPYLD(c, 7, 7, 9);  // 003647b8 pcpyld a3,a3,t1
    I_LW(c, 3, 16, 4);  // 003647bc lw v1,0x4(s0)
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[7]; s.vf[7].u[0] = static_cast<uint32_t>(g.lo); s.vf[7].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[7].u[2] = static_cast<uint32_t>(g.hi); s.vf[7].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 003647c0 qmtc2 a3,vf7
    I_PSLLW(c, 8, 8, 3);  // 003647c4 psllw t0,t0,0x3
    I_LD(c, 9, 8, 0);  // 003647c8 ld t1,0x0(t0)
    I_PEXTLH(c, 4, 0, 4);  // 003647cc pextlh a0,zero,a0
    I_DSRL32(c, 8, 8, 0);  // 003647d0 dsrl32 t0,t0,0x0
    I_ADDI(c, 16, 16, 8);  // 003647d4 addi s0,s0,0x8
    I_LD(c, 8, 8, 0);  // 003647d8 ld t0,0x0(t0)
    I_PEXTLH(c, 3, 0, 3);  // 003647dc pextlh v1,zero,v1
    I_ADDI(c, 17, 17, 32);  // 003647e0 addi s1,s1,0x20
    I_ADDI(c, 18, 18, 16);  // 003647e4 addi s2,s2,0x10
    I_PCPYLD(c, 8, 8, 9);  // 003647e8 pcpyld t0,t0,t1
    (void)rc::vu0_xfer(false);  // 003647ec qmtc2 zero,vf0
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[8]; s.vf[8].u[0] = static_cast<uint32_t>(g.lo); s.vf[8].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[8].u[2] = static_cast<uint32_t>(g.hi); s.vf[8].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 003647f0 qmtc2 t0,vf8
    I_PEXT5(c, 4, 0, 4);  // 003647f4 pext5 a0,a0
    tie_light_vcallms(c, 0x84u);  // 003647f8 vcallms 0x84
    I_PEXT5(c, 3, 0, 3);  // 003647fc pext5 v1,v1
    { const VUState& s = rc::vu0_xfer(false); c.gpr[5].lo = (static_cast<uint64_t>(s.vf[1].u[1]) << 32) | s.vf[1].u[0]; c.gpr[5].hi = (static_cast<uint64_t>(s.vf[1].u[3]) << 32) | s.vf[1].u[2]; }  // 00364800 qmfc2 a1,vf1
    I_DSRLV(c, 4, 4, 10);  // 00364804 dsrlv a0,a0,t2
    { const VUState& s = rc::vu0_xfer(false); c.gpr[6].lo = (static_cast<uint64_t>(s.vf[2].u[1]) << 32) | s.vf[2].u[0]; c.gpr[6].hi = (static_cast<uint64_t>(s.vf[2].u[3]) << 32) | s.vf[2].u[2]; }  // 00364808 qmfc2 a2,vf2
    I_DSRLV(c, 3, 3, 10);  // 0036480c dsrlv v1,v1,t2
    { const VUState& s = rc::vu0_xfer(false); c.gpr[7].lo = (static_cast<uint64_t>(s.vf[3].u[1]) << 32) | s.vf[3].u[0]; c.gpr[7].hi = (static_cast<uint64_t>(s.vf[3].u[3]) << 32) | s.vf[3].u[2]; }  // 00364810 qmfc2 a3,vf3
    I_PCPYLD(c, 4, 3, 4);  // 00364814 pcpyld a0,v1,a0
    { const VUState& s = rc::vu0_xfer(false); c.gpr[8].lo = (static_cast<uint64_t>(s.vf[4].u[1]) << 32) | s.vf[4].u[0]; c.gpr[8].hi = (static_cast<uint64_t>(s.vf[4].u[3]) << 32) | s.vf[4].u[2]; }  // 00364818 qmfc2 t0,vf4
    I_PPACH(c, 5, 6, 5);  // 0036481c ppach a1,a2,a1
    I_PADDUB(c, 4, 4, 11);  // 00364820 paddub a0,a0,t3
    (void)rc::vu0_xfer(false);  // 00364824 qmtc2 zero,vf0
    I_PPACH(c, 7, 8, 7);  // 00364828 ppach a3,t0,a3
    ;  // 0036482c pref 0x0,0x40(s0)
    I_PPACB(c, 5, 7, 5);  // 00364830 ppacb a1,a3,a1
    (void)rc::vu0_xfer(false);  // 00364834 qmtc2 zero,vf0
    br = B_NE(c, 18, 19);  // 00364838 bne s2,s3,0x00364588 /0036483c sq a1,0x0(s2)
    I_SQ(c, 5, 18, 0);
    if (br) { goto L_00364588; }
    ;  // 00364840 j 0x00364870 /00364844 nop
    goto L_00364870;
L_00364848:;
    I_ADDI(c, 18, 18, -16);  // 00364848 addi s2,s2,-0x10
    ;  // 0036484c nop 
    I_PEXT5(c, 3, 0, 3);  // 00364850 pext5 v1,v1
    ;  // 00364854 pref 0x0,0x40(s0)
    I_DSRLV(c, 4, 4, 10);  // 00364858 dsrlv a0,a0,t2
    I_DSRLV(c, 3, 3, 10);  // 0036485c dsrlv v1,v1,t2
    I_PCPYLD(c, 4, 3, 4);  // 00364860 pcpyld a0,v1,a0
    I_PADDUB(c, 4, 4, 11);  // 00364864 paddub a0,a0,t3
    I_ADDI(c, 15, 0, 0);  // 00364868 j 0x003646e8 /0036486c addi t7,zero,0x0
    goto L_003646e8;
L_00364870:;
    I_LHU(c, 9, 24, 26);  // 00364870 lhu t1,0x1a(t8)
    I_ORI(c, 1, 0, 0xffffu);  // 00364874 ori at,zero,0xffff
    I_ADD(c, 1, 0, 1);  // 00364878 add at,zero,at
    br = B_EQ(c, 1, 9);  // 0036487c beq at,t1,0x00364b90 /00364880 nop
    ;
    if (br) { goto L_00364b90; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[25], r_); }  // 00364884 vaddw.xyz vf25,vf0,vf0
    I_LUI(c, 3, 0x3a80u);  // 00364888 lui v1,0x3a80
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[3]; s.vf[24].u[0] = static_cast<uint32_t>(g.lo); s.vf[24].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[24].u[2] = static_cast<uint32_t>(g.hi); s.vf[24].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0036488c qmtc2 v1,vf24
    I_LUI(c, 2, 0x4300u);  // 00364890 lui v0,0x4300
    I_PEXTLW(c, 2, 2, 2);  // 00364894 pextlw v0,v0,v0
    I_LW(c, 1, 31, 3972);  // 00364898 lw at,0xf84(ra)
    I_SLL(c, 3, 25, 6);  // 0036489c sll v1,t9,0x6
    I_ORI(c, 15, 0, 0xffu);  // 003648a0 ori t7,zero,0xff
    I_PEXTLW(c, 2, 2, 2);  // 003648a4 pextlw v0,v0,v0
    I_ADD(c, 1, 1, 3);  // 003648a8 add at,at,v1
    I_LQC2(c, 31, 1, 48);  // 003648ac lqc2 vf31,0x30(at)
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[2]; s.vf[15].u[0] = static_cast<uint32_t>(g.lo); s.vf[15].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[15].u[2] = static_cast<uint32_t>(g.hi); s.vf[15].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 003648b0 qmtc2 v0,vf15
    I_ORI(c, 18, 0, 0x3u);  // 003648b4 ori s2,zero,0x3
    I_LQC2(c, 21, 1, 0);  // 003648b8 lqc2 vf21,0x0(at)
    I_LQC2(c, 22, 1, 16);  // 003648bc lqc2 vf22,0x10(at)
    I_PCPYH(c, 15, 0, 15);  // 003648c0 pcpyh t7,t7
    I_LQC2(c, 23, 1, 32);  // 003648c4 lqc2 vf23,0x20(at)
    ;  // 003648c8 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[31])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[24]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vmul(a_, b_)); st4m<8>(s.vf[31], r_); }  // 003648cc vmulx.w vf31,vf31,vf24
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[31]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[28], r_); }  // 003648d0 vmulw.xyz vf28,vf21,vf31
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[22])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[31]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[29], r_); }  // 003648d4 vmulw.xyz vf29,vf22,vf31
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[23])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[31]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[30], r_); }  // 003648d8 vmulw.xyz vf30,vf23,vf31
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[21]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[21], r_); }  // 003648dc vmulw.xyz vf21,vf21,vf21
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[22])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[22]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[22], r_); }  // 003648e0 vmulw.xyz vf22,vf22,vf22
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[23])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[23]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[23], r_); }  // 003648e4 vmulw.xyz vf23,vf23,vf23
    ;  // 003648e8 nop 
L_003648ec:;
    I_ANDI(c, 4, 9, 0xfu);  // 003648ec andi a0,t1,0xf
    I_ORI(c, 1, 0, 0xfu);  // 003648f0 ori at,zero,0xf
    br = B_EQ(c, 4, 1);  // 003648f4 beq a0,at,0x00364b90 /003648f8 sra t1,t1,0x4
    I_SRA(c, 9, 9, 4);
    if (br) { goto L_00364b90; }
    I_ADDI(c, 1, 31, 3072);  // 003648fc addi at,ra,0xc00
    I_SLL(c, 4, 4, 5);  // 00364900 sll a0,a0,0x5
    I_ADD(c, 11, 1, 4);  // 00364904 add t3,at,a0
    ;  // 00364908 nop 
    I_LQC2(c, 26, 11, 16);  // 0036490c lqc2 vf26,0x10(t3)
    ;  // 00364910 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r3 = fmax_u(s.vf[26].u[3], s.vf[0].u[3]); s.vf[26].u[3] = r3; }  // 00364914 vmax.w vf26,vf26,vf0
    ;  // 00364918 nop 
    I_LQC2(c, 1, 24, 0);  // 0036491c lqc2 vf1,0x0(t8)
    ;  // 00364920 nop 
    I_LQC2(c, 27, 11, 0);  // 00364924 lqc2 vf27,0x0(t3)
    ;  // 00364928 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[27])); const I4 b_ = cop4(ld4(s.vf[15])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[27], r_); }  // 0036492c vmul.xyz vf27,vf27,vf15
    I_ADDI(c, 17, 31, 4096);  // 00364930 addi s1,ra,0x1000
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(ld4(s.vf[26])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[3], r_); }  // 00364934 vsub.xyz vf3,vf1,vf26
    ;  // 00364938 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(ld4(s.vf[26])); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vadd(a_, b_)); st4m<8>(s.vf[4], r_); }  // 0036493c vadd.w vf4,vf1,vf26
    ;  // 00364940 nop 
    rc::cop2(c, 0x4bfa03bcu);  // 00364944 vdiv Q,vf0w,vf26w
    ;  // 00364948 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(ld4(s.vf[3])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[3], r_); }  // 0036494c vmul.xyz vf3,vf3,vf3
    ;  // 00364950 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(ld4(s.vf[4])); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vmul(a_, b_)); st4m<8>(s.vf[4], r_); }  // 00364954 vmul.w vf4,vf4,vf4
    I_LHU(c, 22, 23, 56);  // 00364958 lhu s6,0x38(s7)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[3]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(a_, b_)); st4m<2>(s.acc, r_); }  // 0036495c vaddax.y ACC,vf3,vf3
    I_ADDI(c, 19, 31, 8192);  // 00364960 addi s3,ra,0x2000
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[25])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[3]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(c_, vmul(a_, b_))); st4m<2>(s.acc, r_); }  // 00364964 vmaddaz.y ACC,vf25,vf3
    ;  // 00364968 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[25])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vsub(c_, vmul(a_, b_))); st4m<2>(s.vf[3], r_); }  // 0036496c vmsubw.y vf3,vf25,vf4
    ;  // 00364970 nop 
    { const VUState& s = rc::vu0_xfer(false); c.gpr[2].lo = (static_cast<uint64_t>(s.vf[3].u[1]) << 32) | s.vf[3].u[0]; c.gpr[2].hi = (static_cast<uint64_t>(s.vf[3].u[3]) << 32) | s.vf[3].u[2]; }  // 00364974 qmfc2 v0,vf3
    ;  // 00364978 nop 
    br = B_GEZ(c, 2);  // 0036497c bgez v0,0x00364b88 /00364980 nop
    ;
    if (br) { goto L_00364b88; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[1], r_); }  // 00364984 vmulx.xyzw vf1,vf0,vf0
    I_SLL(c, 1, 22, 2);  // 00364988 sll at,s6,0x2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[27])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[27], r_); }  // 0036498c vmulq.xyzw vf27,vf27,Q
    I_ADD(c, 14, 19, 1);  // 00364990 add t6,s3,at
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vadd(a_, b_)); st4m<8>(s.vf[24], r_); }  // 00364994 vaddq.w vf24,vf1,Q
    I_LD(c, 1, 17, 0);  // 00364998 ld at,0x0(s1)
    I_ADDI(c, 17, 17, 8);  // 0036499c addi s1,s1,0x8
    I_DSRL32(c, 2, 1, 16);  // 003649a0 dsrl32 v0,at,0x10
    I_PEXTLB(c, 2, 12, 2);  // 003649a4 pextlb v0,t4,v0
    I_PEXTLH(c, 1, 1, 0);  // 003649a8 pextlh at,at,zero
    I_PEXTLH(c, 2, 13, 2);  // 003649ac pextlh v0,t5,v0
    I_PSLLW(c, 2, 2, 3);  // 003649b0 psllw v0,v0,0x3
    I_LD(c, 8, 2, 0);  // 003649b4 ld t0,0x0(v0)
    I_DSRL32(c, 2, 2, 0);  // 003649b8 dsrl32 v0,v0,0x0
    I_LD(c, 2, 2, 0);  // 003649bc ld v0,0x0(v0)
    I_PCPYLD(c, 2, 2, 8);  // 003649c0 pcpyld v0,v0,t0
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[2]; s.vf[6].u[0] = static_cast<uint32_t>(g.lo); s.vf[6].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[6].u[2] = static_cast<uint32_t>(g.hi); s.vf[6].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 003649c4 qmtc2 v0,vf6
    I_PSRAW(c, 1, 1, 16);  // 003649c8 psraw at,at,0x10
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[5].u[0] = static_cast<uint32_t>(g.lo); s.vf[5].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[5].u[2] = static_cast<uint32_t>(g.hi); s.vf[5].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 003649cc qmtc2 at,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[5].u[0])) * 1.0f); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[5].u[1])) * 1.0f); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[5].u[2])) * 1.0f); s.vf[5].u[0] = r0; s.vf[5].u[1] = r1; s.vf[5].u[2] = r2; }  // 003649d0 vitof0.xyz vf5,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[6]), 2)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.vf[6], r_); }  // 003649d4 vmulz.xy vf6,vf6,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[28])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[5]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 003649d8 vmulax.xyzw ACC,vf28,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[29])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[5]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 003649dc vmadday.xyzw ACC,vf29,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[30])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[5]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 003649e0 vmaddaz.xyzw ACC,vf30,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[31])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[4], r_); }  // 003649e4 vmaddw.xyzw vf4,vf31,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[17])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[6]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 003649e8 vmulax.xyzw ACC,vf17,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[18])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[6]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 003649ec vmadday.xyzw ACC,vf18,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[19])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[6]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[2], r_); }  // 003649f0 vmaddw.xyzw vf2,vf19,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[26])); const I4 b_ = cop4(ld4(s.vf[4])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[5], r_); }  // 003649f4 vsub.xyz vf5,vf26,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(ld4(s.vf[5])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[4], r_); }  // 003649f8 vmul.xyz vf4,vf5,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 003649fc vadday.x ACC,vf4,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[25])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[4], r_); }  // 00364a00 vmaddz.x vf4,vf25,vf4
    rc::cop2(c, 0x4a04cbbeu);  // 00364a04 vrsqrt Q,vf25,vf4
    I_LD(c, 1, 17, 0);  // 00364a08 ld at,0x0(s1)
    I_ADDI(c, 17, 17, 8);  // 00364a0c addi s1,s1,0x8
    I_DSRL32(c, 2, 1, 16);  // 00364a10 dsrl32 v0,at,0x10
    I_PEXTLB(c, 2, 12, 2);  // 00364a14 pextlb v0,t4,v0
    I_PEXTLH(c, 2, 13, 2);  // 00364a18 pextlh v0,t5,v0
    I_PSLLW(c, 2, 2, 3);  // 00364a1c psllw v0,v0,0x3
    I_LD(c, 8, 2, 0);  // 00364a20 ld t0,0x0(v0)
    I_DSRL32(c, 2, 2, 0);  // 00364a24 dsrl32 v0,v0,0x0
    I_LD(c, 2, 2, 0);  // 00364a28 ld v0,0x0(v0)
    I_PCPYLD(c, 2, 2, 8);  // 00364a2c pcpyld v0,v0,t0
    I_PEXTLH(c, 1, 1, 0);  // 00364a30 pextlh at,at,zero
    I_PSRAW(c, 1, 1, 16);  // 00364a34 psraw at,at,0x10
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[2]; s.vf[12].u[0] = static_cast<uint32_t>(g.lo); s.vf[12].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[12].u[2] = static_cast<uint32_t>(g.hi); s.vf[12].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00364a38 qmtc2 v0,vf12
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[7].u[0] = static_cast<uint32_t>(g.lo); s.vf[7].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[7].u[2] = static_cast<uint32_t>(g.hi); s.vf[7].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00364a3c qmtc2 at,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[7].u[0])) * 1.0f); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[7].u[1])) * 1.0f); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[7].u[2])) * 1.0f); s.vf[7].u[0] = r0; s.vf[7].u[1] = r1; s.vf[7].u[2] = r2; }  // 00364a40 vitof0.xyz vf7,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[12])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[12]), 2)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.vf[12], r_); }  // 00364a44 vmulz.xy vf12,vf12,vf12
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[28])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 00364a48 vmulax.xyzw ACC,vf28,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[29])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 00364a4c vmadday.xyzw ACC,vf29,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[30])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 00364a50 vmaddaz.xyzw ACC,vf30,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[31])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[3], r_); }  // 00364a54 vmaddw.xyzw vf3,vf31,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(s.vf[4], r_); }  // 00364a58 vmulq.x vf4,vf4,Q
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[5], r_); }  // 00364a5c vmulq.xyzw vf5,vf5,Q
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[26])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vsub(a_, b_)); st4m<8>(s.vf[4], r_); }  // 00364a60 vsubx.w vf4,vf26,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[27])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[8], r_); }  // 00364a64 vmulw.xyz vf8,vf27,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[24])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vmul(a_, b_)); st4m<8>(s.vf[6], r_); }  // 00364a68 vmulw.w vf6,vf24,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(ld4(s.vf[2])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[5], r_); }  // 00364a6c vmul.xyz vf5,vf5,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[5]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 00364a70 vadday.x ACC,vf5,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[25])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[5]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[5], r_); }  // 00364a74 vmaddz.x vf5,vf25,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[6]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.vf[11], r_); }  // 00364a78 vaddw.x vf11,vf5,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[12]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 00364a7c vmulax.xyzw ACC,vf21,vf12
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[22])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[12]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 00364a80 vmadday.xyzw ACC,vf22,vf12
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[23])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[12]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[4], r_); }  // 00364a84 vmaddw.xyzw vf4,vf23,vf12
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[26])); const I4 b_ = cop4(ld4(s.vf[3])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[10], r_); }  // 00364a88 vsub.xyz vf10,vf26,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[10])); const I4 b_ = cop4(ld4(s.vf[10])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[9], r_); }  // 00364a8c vmul.xyz vf9,vf10,vf10
    I_LD(c, 1, 17, 0);  // 00364a90 ld at,0x0(s1)
    I_ADDI(c, 17, 17, 8);  // 00364a94 addi s1,s1,0x8
    I_DSRL32(c, 2, 1, 16);  // 00364a98 dsrl32 v0,at,0x10
    I_PEXTLB(c, 2, 12, 2);  // 00364a9c pextlb v0,t4,v0
    I_PEXTLH(c, 2, 13, 2);  // 00364aa0 pextlh v0,t5,v0
    I_PSLLW(c, 2, 2, 3);  // 00364aa4 psllw v0,v0,0x3
    I_LD(c, 8, 2, 0);  // 00364aa8 ld t0,0x0(v0)
    I_DSRL32(c, 2, 2, 0);  // 00364aac dsrl32 v0,v0,0x0
    I_LD(c, 2, 2, 0);  // 00364ab0 ld v0,0x0(v0)
    I_PCPYLD(c, 2, 2, 8);  // 00364ab4 pcpyld v0,v0,t0
    I_PEXTLH(c, 1, 1, 0);  // 00364ab8 pextlh at,at,zero
    I_PSRAW(c, 1, 1, 16);  // 00364abc psraw at,at,0x10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[9])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[9]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 00364ac0 vadday.x ACC,vf9,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[25])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[9]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[9], r_); }  // 00364ac4 vmaddz.x vf9,vf25,vf9
L_00364ac8:;
    I_LD(c, 3, 17, 0);  // 00364ac8 ld v1,0x0(s1)
    ;  // 00364acc nop 
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[2]; s.vf[6].u[0] = static_cast<uint32_t>(g.lo); s.vf[6].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[6].u[2] = static_cast<uint32_t>(g.hi); s.vf[6].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00364ad0 qmtc2 v0,vf6
    I_ADDI(c, 17, 17, 8);  // 00364ad4 addi s1,s1,0x8
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[5].u[0] = static_cast<uint32_t>(g.lo); s.vf[5].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[5].u[2] = static_cast<uint32_t>(g.hi); s.vf[5].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00364ad8 qmtc2 at,vf5
    I_DSRL32(c, 2, 3, 16);  // 00364adc dsrl32 v0,v1,0x10
    tie_light_vcallms(c, 0xb0u);  // 00364ae0 vcallms 0xb0
    ;  // 00364ae4 nop 
    I_PEXTLB(c, 2, 12, 2);  // 00364ae8 pextlb v0,t4,v0
    (void)rc::vu0_xfer(false);  // 00364aec qmtc2 zero,vf0
    I_PEXTLH(c, 2, 13, 2);  // 00364af0 pextlh v0,t5,v0
    (void)rc::vu0_xfer(false);  // 00364af4 qmtc2 zero,vf0
    I_PSLLW(c, 2, 2, 3);  // 00364af8 psllw v0,v0,0x3
    ;  // 00364afc nop 
    I_LD(c, 8, 2, 0);  // 00364b00 ld t0,0x0(v0)
    I_DSRL32(c, 2, 2, 0);  // 00364b04 dsrl32 v0,v0,0x0
    I_LD(c, 2, 2, 0);  // 00364b08 ld v0,0x0(v0)
    I_PEXTLH(c, 1, 3, 0);  // 00364b0c pextlh at,v1,zero
    I_PCPYLD(c, 2, 2, 8);  // 00364b10 pcpyld v0,v0,t0
    (void)rc::vu0_xfer(false);  // 00364b14 qmtc2 zero,vf0
    I_PSRAW(c, 1, 1, 16);  // 00364b18 psraw at,at,0x10
    I_LW(c, 4, 19, 0);  // 00364b1c lw a0,0x0(s3)
    I_PEXTLB(c, 4, 0, 4);  // 00364b20 pextlb a0,zero,a0
    (void)rc::vu0_xfer(false);  // 00364b24 qmtc2 zero,vf0
    ;  // 00364b28 nop 
    ;  // 00364b2c nop 
    ;  // 00364b30 nop 
    ;  // 00364b34 nop 
    ;  // 00364b38 nop 
    ;  // 00364b3c nop 
    I_ADDI(c, 5, 19, 0);  // 00364b40 addi a1,s3,0x0
    ;  // 00364b44 nop 
    I_ADDI(c, 19, 19, 4);  // 00364b48 addi s3,s3,0x4
    ;  // 00364b4c nop 
    { const VUState& s = rc::vu0_xfer(false); c.gpr[3].lo = (static_cast<uint64_t>(s.vf[1].u[1]) << 32) | s.vf[1].u[0]; c.gpr[3].hi = (static_cast<uint64_t>(s.vf[1].u[3]) << 32) | s.vf[1].u[2]; }  // 00364b50 qmfc2 v1,vf1
    ;  // 00364b54 nop 
    I_PMAXH(c, 3, 3, 0);  // 00364b58 pmaxh v1,v1,zero
    (void)rc::vu0_xfer(false);  // 00364b5c qmtc2 zero,vf0
    I_PPACH(c, 3, 0, 3);  // 00364b60 ppach v1,zero,v1
    (void)rc::vu0_xfer(false);  // 00364b64 qmtc2 zero,vf0
    I_PADDH(c, 3, 3, 4);  // 00364b68 paddh v1,v1,a0
    (void)rc::vu0_xfer(false);  // 00364b6c qmtc2 zero,vf0
    I_PMINH(c, 3, 3, 15);  // 00364b70 pminh v1,v1,t7
    (void)rc::vu0_xfer(false);  // 00364b74 qmtc2 zero,vf0
    I_PPACB(c, 3, 0, 3);  // 00364b78 ppacb v1,zero,v1
    (void)rc::vu0_xfer(false);  // 00364b7c qmtc2 zero,vf0
    br = B_NE(c, 19, 14);  // 00364b80 bne s3,t6,0x00364ac8 /00364b84 sw v1,0x0(a1)
    I_SW(c, 3, 5, 0);
    if (br) { goto L_00364ac8; }
L_00364b88:;
    br = B_GTZ(c, 18);  // 00364b88 bgtz s2,0x003648ec /00364b8c addi s2,s2,-0x1
    I_ADDI(c, 18, 18, -1);
    if (br) { goto L_003648ec; }
L_00364b90:;
    I_LW(c, 3, 31, 3984);  // 00364b90 lw v1,0xf90(ra)
    I_SLL(c, 21, 21, 1);  // 00364b94 sll s5,s5,0x1
    I_LW(c, 1, 23, 52);  // 00364b98 lw at,0x34(s7)
    I_ADD(c, 21, 21, 23);  // 00364b9c add s5,s5,s7
    br = B_EQ(c, 3, 0);  // 00364ba0 beq v1,zero,0x00364be0 /00364ba4 lhu s5,0x2a(s5)
    I_LHU(c, 21, 21, 42);
    if (br) { goto L_00364be0; }
    I_LBU(c, 4, 24, 30);  // 00364ba8 lbu a0,0x1e(t8)
    I_ANDI(c, 4, 4, 0x2u);  // 00364bac andi a0,a0,0x2
    br = B_EQ(c, 4, 0);  // 00364bb0 beq a0,zero,0x00364be0 /00364bb4 sw v1,0x27fc(ra)
    I_SW(c, 3, 31, 10236);
    if (br) { goto L_00364be0; }
    I_LBU(c, 4, 24, 0);  // 00364bb8 lbu a0,0x0(t8)
    I_LBU(c, 5, 24, 4);  // 00364bbc lbu a1,0x4(t8)
    I_LBU(c, 6, 24, 8);  // 00364bc0 lbu a2,0x8(t8)
    I_SLL(c, 4, 4, 2);  // 00364bc4 sll a0,a0,0x2
    I_SB(c, 4, 31, 10236);  // 00364bc8 sb a0,0x27fc(ra)
    I_SLL(c, 5, 5, 2);  // 00364bcc sll a1,a1,0x2
    I_SB(c, 5, 31, 10237);  // 00364bd0 sb a1,0x27fd(ra)
    I_SLL(c, 6, 6, 2);  // 00364bd4 sll a2,a2,0x2
    I_SB(c, 6, 31, 10238);  // 00364bd8 sb a2,0x27fe(ra)
    ;  // 00364bdc nop 
L_00364be0:;
    native::tie_lit(c.r32(24), c.r32(31));  // (host)
    I_ADDI(c, 13, 31, 12288);  // 00364be0 addi t5,ra,0x3000
    I_ADDI(c, 14, 31, 10240);  // 00364be4 addi t6,ra,0x2800
    I_ADD(c, 21, 21, 1);  // 00364be8 add s5,s5,at
    I_ADDI(c, 16, 31, 4064);  // 00364bec addi s0,ra,0xfe0
    I_LQ(c, 1, 21, 0);  // 00364bf0 lq at,0x0(s5)
    I_LQ(c, 2, 21, 16);  // 00364bf4 lq v0,0x10(s5)
    I_SQ(c, 1, 16, 0);  // 00364bf8 sq at,0x0(s0)
    I_SQ(c, 2, 16, 16);  // 00364bfc sq v0,0x10(s0)
    I_ADDI(c, 21, 21, 32);  // 00364c00 addi s5,s5,0x20
    ;  // 00364c04 nop 
L_00364c08:;
    I_LBU(c, 1, 16, 0);  // 00364c08 lbu at,0x0(s0)
    I_ADDI(c, 16, 16, 1);  // 00364c0c addi s0,s0,0x1
    I_LUI(c, 4, 0x1001u);  // 00364c10 lui a0,0x1001
    I_ORI(c, 5, 0, 0x100u);  // 00364c14 ori a1,zero,0x100
    br = B_EQ(c, 1, 0);  // 00364c18 beq at,zero,0x00365118 /00364c1c addi t5,ra,0x3000
    I_ADDI(c, 13, 31, 12288);
    if (br) { goto L_00365118; }
    I_SW(c, 13, 4, -11136);  // 00364c20 sw t5,-0x2b80(a0)
    I_SW(c, 21, 4, -11248);  // 00364c24 sw s5,-0x2bf0(a0)
    I_SW(c, 1, 4, -11232);  // 00364c28 sw at,-0x2be0(a0)
    I_SW(c, 5, 4, -11264);  // 00364c2c sw a1,-0x2c00(a0)
    I_SLL(c, 1, 1, 4);  // 00364c30 sll at,at,0x4
    ;  // 00364c34 nop 
    setw(c, 31, F + 0xbe0u);  // 00364c38 jal 0x00365160 /00364c3c add s5,s5,at
    I_ADD(c, 21, 21, 1);
    goto L_00365160;
L_00364c40:;
    I_LQ(c, 15, 13, 0);  // 00364c40 lq t7,0x0(t5)
    I_ADDI(c, 1, 13, 16);  // 00364c44 addi at,t5,0x10
    I_ADDI(c, 3, 31, 10240);  // 00364c48 addi v1,ra,0x2800
    ;  // 00364c4c nop 
    I_ANDI(c, 2, 15, 0xffffu);  // 00364c50 andi v0,t7,0xffff
    ;  // 00364c54 nop 
    br = B_EQ(c, 2, 0);  // 00364c58 beq v0,zero,0x00364cc0 /00364c5c add v0,v0,at
    I_ADD(c, 2, 2, 1);
    if (br) { goto L_00364cc0; }
L_00364c60:;
    I_LHU(c, 4, 1, 0);  // 00364c60 lhu a0,0x0(at)
    I_ADDI(c, 6, 1, 4);  // 00364c64 addi a2,at,0x4
    br = B_EQ(c, 6, 2);  // 00364c68 beq a2,v0,0x00364ca8 /00364c6c lhu a1,0x4(at)
    I_LHU(c, 5, 1, 4);
    if (br) { goto L_00364ca8; }
    I_LHU(c, 6, 1, 2);  // 00364c70 lhu a2,0x2(at)
    I_ADD(c, 4, 4, 31);  // 00364c74 add a0,a0,ra
    I_LHU(c, 7, 1, 6);  // 00364c78 lhu a3,0x6(at)
    I_ADD(c, 5, 5, 31);  // 00364c7c add a1,a1,ra
    I_LW(c, 4, 4, 8192);  // 00364c80 lw a0,0x2000(a0)
    I_ADD(c, 6, 6, 3);  // 00364c84 add a2,a2,v1
    I_LW(c, 5, 5, 8192);  // 00364c88 lw a1,0x2000(a1)
    I_ADD(c, 7, 7, 3);  // 00364c8c add a3,a3,v1
    I_SW(c, 4, 6, 0);  // 00364c90 sw a0,0x0(a2)
    I_ADDI(c, 1, 1, 8);  // 00364c94 addi at,at,0x8
    br = B_NE(c, 1, 2);  // 00364c98 bne at,v0,0x00364c60 /00364c9c sw a1,0x0(a3)
    I_SW(c, 5, 7, 0);
    if (br) { goto L_00364c60; }
    ;  // 00364ca0 j 0x00364cc0 /00364ca4 nop
    goto L_00364cc0;
L_00364ca8:;
    I_LHU(c, 6, 1, 2);  // 00364ca8 lhu a2,0x2(at)
    I_ADD(c, 4, 4, 31);  // 00364cac add a0,a0,ra
    I_LW(c, 4, 4, 8192);  // 00364cb0 lw a0,0x2000(a0)
    I_ADD(c, 6, 6, 3);  // 00364cb4 add a2,a2,v1
    I_SW(c, 4, 6, 0);  // 00364cb8 sw a0,0x0(a2)
    I_ADDI(c, 1, 1, 4);  // 00364cbc addi at,at,0x4
L_00364cc0:;
    I_SRL(c, 2, 15, 16);  // 00364cc0 srl v0,t7,0x10
    ;  // 00364cc4 nop 
    br = B_EQ(c, 2, 0);  // 00364cc8 beq v0,zero,0x00364da0 /00364ccc add v0,v0,at
    I_ADD(c, 2, 2, 1);
    if (br) { goto L_00364da0; }
L_00364cd0:;
    I_LW(c, 4, 1, 0);  // 00364cd0 lw a0,0x0(at)
    I_ADDI(c, 10, 1, 4);  // 00364cd4 addi t2,at,0x4
    I_LW(c, 7, 1, 4);  // 00364cd8 lw a3,0x4(at)
    I_ADDI(c, 1, 1, 8);  // 00364cdc addi at,at,0x8
    I_SRL(c, 5, 4, 21);  // 00364ce0 srl a1,a0,0x15
    I_SRL(c, 6, 4, 12);  // 00364ce4 srl a2,a0,0xc
    I_ANDI(c, 5, 5, 0x7fcu);  // 00364ce8 andi a1,a1,0x7fc
    I_ANDI(c, 6, 6, 0x7fcu);  // 00364cec andi a2,a2,0x7fc
    I_ADD(c, 5, 5, 31);  // 00364cf0 add a1,a1,ra
    I_ADD(c, 6, 6, 31);  // 00364cf4 add a2,a2,ra
    I_SRL(c, 8, 7, 21);  // 00364cf8 srl t0,a3,0x15
    I_SRL(c, 9, 7, 12);  // 00364cfc srl t1,a3,0xc
    I_ANDI(c, 8, 8, 0x7fcu);  // 00364d00 andi t0,t0,0x7fc
    I_ANDI(c, 9, 9, 0x7fcu);  // 00364d04 andi t1,t1,0x7fc
    I_LW(c, 5, 5, 8192);  // 00364d08 lw a1,0x2000(a1)
    I_ADD(c, 8, 8, 31);  // 00364d0c add t0,t0,ra
    I_LW(c, 6, 6, 8192);  // 00364d10 lw a2,0x2000(a2)
    I_ADD(c, 9, 9, 31);  // 00364d14 add t1,t1,ra
    I_LW(c, 8, 8, 8192);  // 00364d18 lw t0,0x2000(t0)
    I_PEXTLB(c, 5, 0, 5);  // 00364d1c pextlb a1,zero,a1
    I_LW(c, 9, 9, 8192);  // 00364d20 lw t1,0x2000(t1)
    I_PEXTLB(c, 6, 0, 6);  // 00364d24 pextlb a2,zero,a2
    I_PADDH(c, 5, 5, 6);  // 00364d28 paddh a1,a1,a2
    (void)rc::vu0_xfer(false);  // 00364d2c qmtc2 zero,vf0
    I_PSRLH(c, 5, 5, 1);  // 00364d30 psrlh a1,a1,0x1
    (void)rc::vu0_xfer(false);  // 00364d34 qmtc2 zero,vf0
    br = B_EQ(c, 10, 2);  // 00364d38 beq t2,v0,0x00364d90 /00364d3c ppacb a1,zero,a1
    I_PPACB(c, 5, 0, 5);
    if (br) { goto L_00364d90; }
    I_PEXTLB(c, 8, 0, 8);  // 00364d40 pextlb t0,zero,t0
    (void)rc::vu0_xfer(false);  // 00364d44 qmtc2 zero,vf0
    I_PEXTLB(c, 9, 0, 9);  // 00364d48 pextlb t1,zero,t1
    (void)rc::vu0_xfer(false);  // 00364d4c qmtc2 zero,vf0
    I_PADDH(c, 8, 8, 9);  // 00364d50 paddh t0,t0,t1
    (void)rc::vu0_xfer(false);  // 00364d54 qmtc2 zero,vf0
    I_PSRLH(c, 8, 8, 1);  // 00364d58 psrlh t0,t0,0x1
    (void)rc::vu0_xfer(false);  // 00364d5c qmtc2 zero,vf0
    I_PPACB(c, 8, 0, 8);  // 00364d60 ppacb t0,zero,t0
    (void)rc::vu0_xfer(false);  // 00364d64 qmtc2 zero,vf0
    I_ANDI(c, 4, 4, 0x3ffcu);  // 00364d68 andi a0,a0,0x3ffc
    I_ANDI(c, 7, 7, 0x3ffcu);  // 00364d6c andi a3,a3,0x3ffc
    I_ADD(c, 4, 4, 3);  // 00364d70 add a0,a0,v1
    I_ADD(c, 7, 7, 3);  // 00364d74 add a3,a3,v1
    I_SW(c, 5, 4, 0);  // 00364d78 sw a1,0x0(a0)
    ;  // 00364d7c nop 
    br = B_NE(c, 1, 2);  // 00364d80 bne at,v0,0x00364cd0 /00364d84 sw t0,0x0(a3)
    I_SW(c, 8, 7, 0);
    if (br) { goto L_00364cd0; }
    ;  // 00364d88 j 0x00364da0 /00364d8c nop
    goto L_00364da0;
L_00364d90:;
    I_ANDI(c, 4, 4, 0x3ffcu);  // 00364d90 andi a0,a0,0x3ffc
    I_ADD(c, 4, 4, 3);  // 00364d94 add a0,a0,v1
    I_SW(c, 5, 4, 0);  // 00364d98 sw a1,0x0(a0)
    I_ADDI(c, 1, 1, -4);  // 00364d9c addi at,at,-0x4
L_00364da0:;
    I_DSRL32(c, 2, 15, 0);  // 00364da0 dsrl32 v0,t7,0x0
    I_ANDI(c, 2, 2, 0xffffu);  // 00364da4 andi v0,v0,0xffff
    br = B_EQ(c, 2, 0);  // 00364da8 beq v0,zero,0x00364ea0 /00364dac add v0,v0,at
    I_ADD(c, 2, 2, 1);
    if (br) { goto L_00364ea0; }
L_00364db0:;
    I_LW(c, 4, 1, 0);  // 00364db0 lw a0,0x0(at)
    I_ADDI(c, 10, 1, 4);  // 00364db4 addi t2,at,0x4
    I_LW(c, 7, 1, 4);  // 00364db8 lw a3,0x4(at)
    I_ADDI(c, 1, 1, 8);  // 00364dbc addi at,at,0x8
    I_SRL(c, 5, 4, 12);  // 00364dc0 srl a1,a0,0xc
    I_SRL(c, 6, 4, 21);  // 00364dc4 srl a2,a0,0x15
    I_ANDI(c, 5, 5, 0x7fcu);  // 00364dc8 andi a1,a1,0x7fc
    I_ANDI(c, 6, 6, 0x7fcu);  // 00364dcc andi a2,a2,0x7fc
    I_ADD(c, 5, 5, 31);  // 00364dd0 add a1,a1,ra
    I_ADD(c, 6, 6, 31);  // 00364dd4 add a2,a2,ra
    I_SRL(c, 8, 7, 12);  // 00364dd8 srl t0,a3,0xc
    I_SRL(c, 9, 7, 21);  // 00364ddc srl t1,a3,0x15
    I_ANDI(c, 8, 8, 0x7fcu);  // 00364de0 andi t0,t0,0x7fc
    I_ANDI(c, 9, 9, 0x7fcu);  // 00364de4 andi t1,t1,0x7fc
    I_LW(c, 5, 5, 8192);  // 00364de8 lw a1,0x2000(a1)
    I_ADD(c, 8, 8, 31);  // 00364dec add t0,t0,ra
    I_LW(c, 6, 6, 8192);  // 00364df0 lw a2,0x2000(a2)
    I_ADD(c, 9, 9, 31);  // 00364df4 add t1,t1,ra
    I_LW(c, 8, 8, 8192);  // 00364df8 lw t0,0x2000(t0)
    I_PEXTLB(c, 5, 0, 5);  // 00364dfc pextlb a1,zero,a1
    I_LW(c, 9, 9, 8192);  // 00364e00 lw t1,0x2000(t1)
    I_PEXTLB(c, 6, 0, 6);  // 00364e04 pextlb a2,zero,a2
    I_PADDH(c, 6, 6, 5);  // 00364e08 paddh a2,a2,a1
    (void)rc::vu0_xfer(false);  // 00364e0c qmtc2 zero,vf0
    I_PADDH(c, 6, 6, 5);  // 00364e10 paddh a2,a2,a1
    (void)rc::vu0_xfer(false);  // 00364e14 qmtc2 zero,vf0
    I_PADDH(c, 6, 6, 5);  // 00364e18 paddh a2,a2,a1
    (void)rc::vu0_xfer(false);  // 00364e1c qmtc2 zero,vf0
    I_PSRLH(c, 5, 6, 2);  // 00364e20 psrlh a1,a2,0x2
    (void)rc::vu0_xfer(false);  // 00364e24 qmtc2 zero,vf0
    br = B_EQ(c, 10, 2);  // 00364e28 beq t2,v0,0x00364e90 /00364e2c ppacb a1,zero,a1
    I_PPACB(c, 5, 0, 5);
    if (br) { goto L_00364e90; }
    I_PEXTLB(c, 8, 0, 8);  // 00364e30 pextlb t0,zero,t0
    (void)rc::vu0_xfer(false);  // 00364e34 qmtc2 zero,vf0
    I_PEXTLB(c, 9, 0, 9);  // 00364e38 pextlb t1,zero,t1
    (void)rc::vu0_xfer(false);  // 00364e3c qmtc2 zero,vf0
    I_PADDH(c, 9, 9, 8);  // 00364e40 paddh t1,t1,t0
    (void)rc::vu0_xfer(false);  // 00364e44 qmtc2 zero,vf0
    I_PADDH(c, 9, 9, 8);  // 00364e48 paddh t1,t1,t0
    (void)rc::vu0_xfer(false);  // 00364e4c qmtc2 zero,vf0
    I_PADDH(c, 9, 9, 8);  // 00364e50 paddh t1,t1,t0
    (void)rc::vu0_xfer(false);  // 00364e54 qmtc2 zero,vf0
    I_PSRLH(c, 8, 9, 2);  // 00364e58 psrlh t0,t1,0x2
    (void)rc::vu0_xfer(false);  // 00364e5c qmtc2 zero,vf0
    I_PPACB(c, 8, 0, 8);  // 00364e60 ppacb t0,zero,t0
    (void)rc::vu0_xfer(false);  // 00364e64 qmtc2 zero,vf0
    I_ANDI(c, 4, 4, 0x3ffcu);  // 00364e68 andi a0,a0,0x3ffc
    I_ANDI(c, 7, 7, 0x3ffcu);  // 00364e6c andi a3,a3,0x3ffc
    I_ADD(c, 4, 4, 3);  // 00364e70 add a0,a0,v1
    I_ADD(c, 7, 7, 3);  // 00364e74 add a3,a3,v1
    I_SW(c, 5, 4, 0);  // 00364e78 sw a1,0x0(a0)
    ;  // 00364e7c nop 
    br = B_NE(c, 1, 2);  // 00364e80 bne at,v0,0x00364db0 /00364e84 sw t0,0x0(a3)
    I_SW(c, 8, 7, 0);
    if (br) { goto L_00364db0; }
    ;  // 00364e88 j 0x00364ea0 /00364e8c nop
    goto L_00364ea0;
L_00364e90:;
    I_ANDI(c, 4, 4, 0x3ffcu);  // 00364e90 andi a0,a0,0x3ffc
    I_ADD(c, 4, 4, 3);  // 00364e94 add a0,a0,v1
    I_SW(c, 5, 4, 0);  // 00364e98 sw a1,0x0(a0)
    I_ADDI(c, 1, 1, -4);  // 00364e9c addi at,at,-0x4
L_00364ea0:;
    I_DSRL32(c, 2, 15, 16);  // 00364ea0 dsrl32 v0,t7,0x10
    ;  // 00364ea4 nop 
    br = B_EQ(c, 2, 0);  // 00364ea8 beq v0,zero,0x00364fd0 /00364eac add v0,v0,at
    I_ADD(c, 2, 2, 1);
    if (br) { goto L_00364fd0; }
L_00364eb0:;
    I_LHU(c, 5, 1, 0);  // 00364eb0 lhu a1,0x0(at)
    I_ADDI(c, 12, 1, 8);  // 00364eb4 addi t4,at,0x8
    I_LHU(c, 6, 1, 2);  // 00364eb8 lhu a2,0x2(at)
    ;  // 00364ebc nop 
    I_LHU(c, 7, 1, 4);  // 00364ec0 lhu a3,0x4(at)
    I_ADD(c, 5, 5, 31);  // 00364ec4 add a1,a1,ra
    I_LHU(c, 4, 1, 6);  // 00364ec8 lhu a0,0x6(at)
    I_ADD(c, 6, 6, 31);  // 00364ecc add a2,a2,ra
    I_LHU(c, 9, 12, 0);  // 00364ed0 lhu t1,0x0(t4)
    I_ADD(c, 7, 7, 31);  // 00364ed4 add a3,a3,ra
    I_LHU(c, 10, 12, 2);  // 00364ed8 lhu t2,0x2(t4)
    I_ADDI(c, 1, 1, 16);  // 00364edc addi at,at,0x10
    I_LHU(c, 11, 12, 4);  // 00364ee0 lhu t3,0x4(t4)
    I_ADD(c, 9, 9, 31);  // 00364ee4 add t1,t1,ra
    I_LHU(c, 8, 12, 6);  // 00364ee8 lhu t0,0x6(t4)
    I_ADD(c, 10, 10, 31);  // 00364eec add t2,t2,ra
    I_LW(c, 5, 5, 8192);  // 00364ef0 lw a1,0x2000(a1)
    I_ADD(c, 11, 11, 31);  // 00364ef4 add t3,t3,ra
    I_LW(c, 6, 6, 8192);  // 00364ef8 lw a2,0x2000(a2)
    I_ADD(c, 4, 4, 3);  // 00364efc add a0,a0,v1
    I_LW(c, 7, 7, 8192);  // 00364f00 lw a3,0x2000(a3)
    I_PEXTLB(c, 5, 0, 5);  // 00364f04 pextlb a1,zero,a1
    br = B_EQ(c, 12, 2);  // 00364f08 beq t4,v0,0x00364f98 /00364f0c pextlb a2,zero,a2
    I_PEXTLB(c, 6, 0, 6);
    if (br) { goto L_00364f98; }
    I_LW(c, 9, 9, 8192);  // 00364f10 lw t1,0x2000(t1)
    I_PEXTLB(c, 7, 0, 7);  // 00364f14 pextlb a3,zero,a3
    I_LW(c, 10, 10, 8192);  // 00364f18 lw t2,0x2000(t2)
    I_PADDH(c, 5, 5, 5);  // 00364f1c paddh a1,a1,a1
    I_LW(c, 11, 11, 8192);  // 00364f20 lw t3,0x2000(t3)
    I_PADDH(c, 5, 5, 6);  // 00364f24 paddh a1,a1,a2
    I_PADDH(c, 5, 5, 7);  // 00364f28 paddh a1,a1,a3
    (void)rc::vu0_xfer(false);  // 00364f2c qmtc2 zero,vf0
    I_PSRLH(c, 5, 5, 2);  // 00364f30 psrlh a1,a1,0x2
    (void)rc::vu0_xfer(false);  // 00364f34 qmtc2 zero,vf0
    I_PPACB(c, 5, 0, 5);  // 00364f38 ppacb a1,zero,a1
    (void)rc::vu0_xfer(false);  // 00364f3c qmtc2 zero,vf0
    I_PEXTLB(c, 9, 0, 9);  // 00364f40 pextlb t1,zero,t1
    (void)rc::vu0_xfer(false);  // 00364f44 qmtc2 zero,vf0
    I_PEXTLB(c, 10, 0, 10);  // 00364f48 pextlb t2,zero,t2
    (void)rc::vu0_xfer(false);  // 00364f4c qmtc2 zero,vf0
    I_PEXTLB(c, 11, 0, 11);  // 00364f50 pextlb t3,zero,t3
    (void)rc::vu0_xfer(false);  // 00364f54 qmtc2 zero,vf0
    I_PADDH(c, 9, 9, 9);  // 00364f58 paddh t1,t1,t1
    (void)rc::vu0_xfer(false);  // 00364f5c qmtc2 zero,vf0
    I_PADDH(c, 9, 9, 10);  // 00364f60 paddh t1,t1,t2
    (void)rc::vu0_xfer(false);  // 00364f64 qmtc2 zero,vf0
    I_PADDH(c, 9, 9, 11);  // 00364f68 paddh t1,t1,t3
    (void)rc::vu0_xfer(false);  // 00364f6c qmtc2 zero,vf0
    I_PSRLH(c, 9, 9, 2);  // 00364f70 psrlh t1,t1,0x2
    (void)rc::vu0_xfer(false);  // 00364f74 qmtc2 zero,vf0
    I_PPACB(c, 9, 0, 9);  // 00364f78 ppacb t1,zero,t1
    (void)rc::vu0_xfer(false);  // 00364f7c qmtc2 zero,vf0
    I_SW(c, 5, 4, 0);  // 00364f80 sw a1,0x0(a0)
    I_ADD(c, 8, 8, 3);  // 00364f84 add t0,t0,v1
    br = B_NE(c, 1, 2);  // 00364f88 bne at,v0,0x00364eb0 /00364f8c sw t1,0x0(t0)
    I_SW(c, 9, 8, 0);
    if (br) { goto L_00364eb0; }
    ;  // 00364f90 j 0x00364fd0 /00364f94 nop
    goto L_00364fd0;
L_00364f98:;
    I_PEXTLB(c, 7, 0, 7);  // 00364f98 pextlb a3,zero,a3
    (void)rc::vu0_xfer(false);  // 00364f9c qmtc2 zero,vf0
    I_PADDH(c, 5, 5, 5);  // 00364fa0 paddh a1,a1,a1
    (void)rc::vu0_xfer(false);  // 00364fa4 qmtc2 zero,vf0
    I_PADDH(c, 5, 5, 6);  // 00364fa8 paddh a1,a1,a2
    (void)rc::vu0_xfer(false);  // 00364fac qmtc2 zero,vf0
    I_PADDH(c, 5, 5, 7);  // 00364fb0 paddh a1,a1,a3
    (void)rc::vu0_xfer(false);  // 00364fb4 qmtc2 zero,vf0
    I_PSRLH(c, 5, 5, 2);  // 00364fb8 psrlh a1,a1,0x2
    (void)rc::vu0_xfer(false);  // 00364fbc qmtc2 zero,vf0
    I_PPACB(c, 5, 0, 5);  // 00364fc0 ppacb a1,zero,a1
    (void)rc::vu0_xfer(false);  // 00364fc4 qmtc2 zero,vf0
    I_SW(c, 5, 4, 0);  // 00364fc8 sw a1,0x0(a0)
    I_ADDI(c, 1, 1, -8);  // 00364fcc addi at,at,-0x8
L_00364fd0:;
    I_PCPYUD(c, 15, 15, 0);  // 00364fd0 pcpyud t7,t7,zero
    (void)rc::vu0_xfer(false);  // 00364fd4 qmtc2 zero,vf0
    I_ANDI(c, 2, 15, 0xffffu);  // 00364fd8 andi v0,t7,0xffff
    ;  // 00364fdc nop 
    br = B_EQ(c, 2, 0);  // 00364fe0 beq v0,zero,0x00365080 /00364fe4 add v0,v0,at
    I_ADD(c, 2, 2, 1);
    if (br) { goto L_00365080; }
L_00364fe8:;
    I_LW(c, 5, 1, 0);  // 00364fe8 lw a1,0x0(at)
    ;  // 00364fec nop 
    I_LHU(c, 8, 1, 4);  // 00364ff0 lhu t0,0x4(at)
    ;  // 00364ff4 nop 
    I_LHU(c, 4, 1, 6);  // 00364ff8 lhu a0,0x6(at)
    I_SRL(c, 6, 5, 9);  // 00364ffc srl a2,a1,0x9
    I_SRL(c, 7, 5, 18);  // 00365000 srl a3,a1,0x12
    I_ANDI(c, 5, 5, 0x7fcu);  // 00365004 andi a1,a1,0x7fc
    I_ANDI(c, 6, 6, 0x7fcu);  // 00365008 andi a2,a2,0x7fc
    I_ANDI(c, 7, 7, 0x7fcu);  // 0036500c andi a3,a3,0x7fc
    I_ADD(c, 5, 5, 31);  // 00365010 add a1,a1,ra
    I_ADD(c, 6, 6, 31);  // 00365014 add a2,a2,ra
    I_LW(c, 5, 5, 8192);  // 00365018 lw a1,0x2000(a1)
    I_ADD(c, 7, 7, 31);  // 0036501c add a3,a3,ra
    I_LW(c, 6, 6, 8192);  // 00365020 lw a2,0x2000(a2)
    I_ADD(c, 8, 8, 31);  // 00365024 add t0,t0,ra
    I_LW(c, 7, 7, 8192);  // 00365028 lw a3,0x2000(a3)
    I_PEXTLB(c, 5, 0, 5);  // 0036502c pextlb a1,zero,a1
    I_LW(c, 8, 8, 8192);  // 00365030 lw t0,0x2000(t0)
    I_PEXTLB(c, 6, 0, 6);  // 00365034 pextlb a2,zero,a2
    I_PEXTLB(c, 7, 0, 7);  // 00365038 pextlb a3,zero,a3
    (void)rc::vu0_xfer(false);  // 0036503c qmtc2 zero,vf0
    I_PEXTLB(c, 8, 0, 8);  // 00365040 pextlb t0,zero,t0
    (void)rc::vu0_xfer(false);  // 00365044 qmtc2 zero,vf0
    I_PADDH(c, 5, 5, 6);  // 00365048 paddh a1,a1,a2
    (void)rc::vu0_xfer(false);  // 0036504c qmtc2 zero,vf0
    I_PADDH(c, 5, 5, 7);  // 00365050 paddh a1,a1,a3
    (void)rc::vu0_xfer(false);  // 00365054 qmtc2 zero,vf0
    I_PADDH(c, 5, 5, 8);  // 00365058 paddh a1,a1,t0
    (void)rc::vu0_xfer(false);  // 0036505c qmtc2 zero,vf0
    I_PSRLH(c, 5, 5, 2);  // 00365060 psrlh a1,a1,0x2
    (void)rc::vu0_xfer(false);  // 00365064 qmtc2 zero,vf0
    I_PPACB(c, 5, 0, 5);  // 00365068 ppacb a1,zero,a1
    (void)rc::vu0_xfer(false);  // 0036506c qmtc2 zero,vf0
    I_ADD(c, 4, 4, 3);  // 00365070 add a0,a0,v1
    I_ADDI(c, 1, 1, 8);  // 00365074 addi at,at,0x8
    br = B_NE(c, 1, 2);  // 00365078 bne at,v0,0x00364fe8 /0036507c sw a1,0x0(a0)
    I_SW(c, 5, 4, 0);
    if (br) { goto L_00364fe8; }
L_00365080:;
    I_SRL(c, 2, 15, 16);  // 00365080 srl v0,t7,0x10
    ;  // 00365084 nop 
    br = B_EQ(c, 2, 0);  // 00365088 beq v0,zero,0x003650c8 /0036508c add v0,v0,at
    I_ADD(c, 2, 2, 1);
    if (br) { goto L_003650c8; }
L_00365090:;
    I_LHU(c, 4, 1, 0);  // 00365090 lhu a0,0x0(at)
    I_ADDI(c, 6, 1, 2);  // 00365094 addi a2,at,0x2
    I_LHU(c, 5, 1, 2);  // 00365098 lhu a1,0x2(at)
    I_ADDI(c, 1, 1, 4);  // 0036509c addi at,at,0x4
    br = B_EQ(c, 6, 2);  // 003650a0 beq a2,v0,0x003650c0 /003650a4 add a0,a0,v1
    I_ADD(c, 4, 4, 3);
    if (br) { goto L_003650c0; }
    I_ADD(c, 5, 5, 3);  // 003650a8 add a1,a1,v1
    I_SW(c, 0, 4, 0);  // 003650ac sw zero,0x0(a0)
    br = B_NE(c, 1, 2);  // 003650b0 bne at,v0,0x00365090 /003650b4 sw zero,0x0(a1)
    I_SW(c, 0, 5, 0);
    if (br) { goto L_00365090; }
    ;  // 003650b8 j 0x003650c8 /003650bc nop
    goto L_003650c8;
L_003650c0:;
    I_SW(c, 0, 4, 0);  // 003650c0 sw zero,0x0(a0)
    I_ADDI(c, 1, 1, -2);  // 003650c4 addi at,at,-0x2
L_003650c8:;
    I_LUI(c, 4, 0x1001u);  // 003650c8 lui a0,0x1001
    I_ORI(c, 5, 0, 0x100u);  // 003650cc ori a1,zero,0x100
    I_LHU(c, 2, 13, 12);  // 003650d0 lhu v0,0xc(t5)
    ;  // 003650d4 nop 
    I_SW(c, 3, 4, -12160);  // 003650d8 sw v1,-0x2f80(a0)
    I_SW(c, 20, 4, -12272);  // 003650dc sw s4,-0x2ff0(a0)
    I_SW(c, 2, 4, -12256);  // 003650e0 sw v0,-0x2fe0(a0)
    I_SW(c, 5, 4, -12288);  // 003650e4 sw a1,-0x3000(a0)
    I_SLL(c, 2, 2, 4);  // 003650e8 sll v0,v0,0x4
    ;  // 003650ec nop 
L_003650f0:;
    I_LW(c, 1, 4, -12288);  // 003650f0 lw at,-0x3000(a0)
    ;  // 003650f4 nop 
    ;  // 003650f8 nop 
    ;  // 003650fc nop 
    I_ANDI(c, 1, 1, 0x100u);  // 00365100 andi at,at,0x100
    ;  // 00365104 nop 
    br = B_NE(c, 1, 0);  // 00365108 bne at,zero,0x003650f0 /0036510c nop
    ;
    if (br) { goto L_003650f0; }
    I_ADD(c, 20, 20, 2);  // 00365110 j 0x00364c08 /00365114 add s4,s4,v0
    goto L_00364c08;
L_00365118:;
    ;  // 00365118 j 0x00364268 /0036511c nop
    goto L_00364268;
L_00365120:;
    I_PCPYUD(c, 31, 31, 0);  // 00365120 pcpyud ra,ra,zero
    I_PCPYUD(c, 30, 30, 0);  // 00365124 pcpyud s8,s8,zero
    I_PCPYUD(c, 29, 29, 0);  // 00365128 pcpyud sp,sp,zero
    I_PCPYUD(c, 23, 23, 0);  // 0036512c pcpyud s7,s7,zero
    I_PCPYUD(c, 22, 22, 0);  // 00365130 pcpyud s6,s6,zero
    I_PCPYUD(c, 21, 21, 0);  // 00365134 pcpyud s5,s5,zero
    I_PCPYUD(c, 20, 20, 0);  // 00365138 pcpyud s4,s4,zero
    I_PCPYUD(c, 19, 19, 0);  // 0036513c pcpyud s3,s3,zero
    I_PCPYUD(c, 18, 18, 0);  // 00365140 pcpyud s2,s2,zero
    I_PCPYUD(c, 17, 17, 0);  // 00365144 pcpyud s1,s1,zero
    { const uint32_t to = W(c, 31);  // 00365148 jr ra /0036514c pcpyud s0,s0,zero
      I_PCPYUD(c, 16, 16, 0);
      switch (to - F) {
      case 0x68u: goto L_003640c8;
      case 0x98u: goto L_003640f8;
      case 0x1a0u: goto L_00364200;
      case 0x1d0u: goto L_00364230;
      case 0x200u: goto L_00364260;
      case 0x2e8u: goto L_00364348;
      case 0xbe0u: goto L_00364c40;
      case 0x10f8u: goto L_00365158;
      default: return; } }
L_00365150:;
    setw(c, 31, F + 0x10f8u);  // 00365150 jal 0x00365160 /00365154 lui a0,0x1001
    I_LUI(c, 4, 0x1001u);
    goto L_00365160;
L_00365158:;
    ;  // 00365158 j 0x00365120 /0036515c nop
    goto L_00365120;
L_00365160:;
    I_LW(c, 1, 4, -11264);  // 00365160 lw at,-0x2c00(a0)
    ;  // 00365164 nop 
    ;  // 00365168 nop 
    ;  // 0036516c nop 
    I_ANDI(c, 1, 1, 0x100u);  // 00365170 andi at,at,0x100
    ;  // 00365174 nop 
    br = B_NE(c, 1, 0);  // 00365178 bne at,zero,0x00365160 /0036517c nop
    ;
    if (br) { goto L_00365160; }
    { const uint32_t to = W(c, 31);  // 00365180 jr ra /00365184 lui ra,0x7000
      I_LUI(c, 31, 0x7000u);
      switch (to - F) {
      case 0x68u: goto L_003640c8;
      case 0x98u: goto L_003640f8;
      case 0x1a0u: goto L_00364200;
      case 0x1d0u: goto L_00364230;
      case 0x200u: goto L_00364260;
      case 0x2e8u: goto L_00364348;
      case 0xbe0u: goto L_00364c40;
      case 0x10f8u: goto L_00365158;
      default: return; } }
    // (not reached: the last block jumps back or returns)
}

// The end routine (rac1's world_tie_end 0x295b38): the classes queued in tie_end_queue get their packets' two VIF words'
// low 14 bits from tie_tex_table.
// orig: L1:0x00360fd8 (L22 0x36e4d0, front 0x2f0e38)
void world_tie_end(Ctx& c) {
    native::tie_draw_end();  // (host: the frame's ties lit)
    const ImageTable& t = image_row("world_tie_end");
    const ImageTable::Globals& G = t.g;
    (void)G;
    bool br = false; (void)br;
    c.set32(2, static_cast<int32_t>(hi(G.tie_end_classes)));  // 00360fd8 lui v0,0x23
    I_LW(c, 3, 2, lo(G.tie_end_classes));  // 00360fdc lw v1,-0x1d00(v0)
    br = B_LTZ(c, 3);  // 00360fe0 bltz v1,0x00361090 /00360fe4 addiu a0,v0,-0x1d00
    I_ADDIU(c, 4, 2, lo(G.tie_end_classes));
    if (br) { goto L_00361090; }
    c.set32(2, static_cast<int32_t>(hi(G.tie_end_queue)));  // 00360fe8 lui v0,0x22
    c.set32(12, static_cast<int32_t>(hi(G.tie_tex_table)));  // 00360fec lui t4,0x23
    I_ADDIU(c, 11, 2, lo(G.tie_end_queue));  // 00360ff0 addiu t3,v0,0x6e00
    I_LW(c, 2, 4, 0);  // 00360ff4 lw v0,0x0(a0)
    I_ADDIU(c, 9, 4, 4);  // 00360ff8 addiu t1,a0,0x4
    ;  // 00360ffc nop 
L_00361000:;
    I_DADDU(c, 7, 0, 0);  // 00361000 move a3,zero
    I_SLL(c, 2, 2, 2);  // 00361004 sll v0,v0,0x2
    I_ADDU(c, 2, 2, 11);  // 00361008 addu v0,v0,t3
    I_LW(c, 8, 2, 0);  // 0036100c lw t0,0x0(v0)
    I_LBU(c, 3, 8, 15);  // 00361010 lbu v1,0xf(t0)
    br = B_EQ(c, 3, 0);  // 00361014 beq v1,zero,0x00361080 /00361018 lw a0,0x1c(t0)
    I_LW(c, 4, 8, 28);
    if (br) { goto L_00361080; }
    I_LUI(c, 6, 0xffffu);  // 0036101c lui a2,0xffff
    I_ADDIU(c, 10, 12, lo(G.tie_tex_table));  // 00361020 addiu t2,t4,-0x2300
    I_ORI(c, 6, 6, 0xc000u);  // 00361024 ori a2,a2,0xc000
L_00361028:;
    I_LBU(c, 2, 4, 51);  // 00361028 lbu v0,0x33(a0)
    I_SLL(c, 2, 2, 2);  // 0036102c sll v0,v0,0x2
    I_ADDU(c, 5, 2, 10);  // 00361030 addu a1,v0,t2
    I_LH(c, 3, 5, 0);  // 00361034 lh v1,0x0(a1)
    if (B_EQ(c, 3, 0)) {  // 00361038 beql v1,zero,0x00361054 /0036103c lh v1,0x2(a1)
      I_LH(c, 3, 5, 2);
      goto L_00361054;
    }
    I_LW(c, 2, 4, 0);  // 00361040 lw v0,0x0(a0)
    I_AND(c, 2, 2, 6);  // 00361044 and v0,v0,a2
    I_OR(c, 2, 2, 3);  // 00361048 or v0,v0,v1
    I_SW(c, 2, 4, 0);  // 0036104c sw v0,0x0(a0)
    I_LH(c, 3, 5, 2);  // 00361050 lh v1,0x2(a1)
L_00361054:;
    if (B_EQ(c, 3, 0)) {  // 00361054 beql v1,zero,0x00361070 /00361058 lbu v0,0xf(t0)
      I_LBU(c, 2, 8, 15);
      goto L_00361070;
    }
    I_LW(c, 2, 4, 32);  // 0036105c lw v0,0x20(a0)
    I_AND(c, 2, 2, 6);  // 00361060 and v0,v0,a2
    I_OR(c, 2, 2, 3);  // 00361064 or v0,v0,v1
    I_SW(c, 2, 4, 32);  // 00361068 sw v0,0x20(a0)
    I_LBU(c, 2, 8, 15);  // 0036106c lbu v0,0xf(t0)
L_00361070:;
    I_ADDIU(c, 7, 7, 1);  // 00361070 addiu a3,a3,0x1
    I_SLT(c, 2, 7, 2);  // 00361074 slt v0,a3,v0
    br = B_NE(c, 2, 0);  // 00361078 bne v0,zero,0x00361028 /0036107c addiu a0,a0,0x50
    I_ADDIU(c, 4, 4, 80);
    if (br) { goto L_00361028; }
L_00361080:;
    I_DADDU(c, 4, 9, 0);  // 00361080 move a0,t1
    I_LW(c, 2, 4, 0);  // 00361084 lw v0,0x0(a0)
    br = B_GEZ(c, 2);  // 00361088 bgez v0,0x00361000 /0036108c addiu t1,a0,0x4
    I_ADDIU(c, 9, 4, 4);
    if (br) { goto L_00361000; }
L_00361090:;
    ;  // 00361090 jr ra /00361094 nop
    return;
    // (not reached: the last block jumps back or returns)
}

void world_tie_register() {
    register_copies([](const ImageTable& t) { return t.f.world_tie_pass; }, world_tie_pass, "world_tie_pass");
    register_copies([](const ImageTable& t) { return t.f.world_tie_cull; }, world_tie_cull, "world_tie_cull");
    register_copies([](const ImageTable& t) { return t.f.world_tie_packets; }, world_tie_packets, "world_tie_packets");
    register_copies([](const ImageTable& t) { return t.f.world_tie_texture_packets; }, world_tie_texture_packets, "world_tie_texture_packets");
    register_copies([](const ImageTable& t) { return t.f.world_tie_stage_spr; }, world_tie_stage_spr, "world_tie_stage_spr");
    register_copies([](const ImageTable& t) { return t.f.world_tie_chain_a; }, world_tie_chain_a, "world_tie_chain_a");
    register_copies([](const ImageTable& t) { return t.f.world_tie_chain_b; }, world_tie_chain_b, "world_tie_chain_b");
    register_copies([](const ImageTable& t) { return t.f.tie_chain_sub1; }, tie_chain_sub1, "tie_chain_sub1");
    register_copies([](const ImageTable& t) { return t.f.tie_chain_sub2; }, tie_chain_sub2, "tie_chain_sub2");
    register_copies([](const ImageTable& t) { return t.f.tie_wait_from_spr; }, tie_wait_from_spr, "tie_wait_from_spr");
    register_copies([](const ImageTable& t) { return t.f.world_tie_lighting; }, world_tie_lighting, "world_tie_lighting");
    register_copies([](const ImageTable& t) { return t.f.world_tie_end; }, world_tie_end, "world_tie_end");
}
// ---- tools/recomp/promote_vu.py: the functions below are made from the ones above it; do not edit ----

void world_tie_cull_vp(Ctx& c) {
    VUState& VS = rc::vu0_xfer(false);
    VUVector VP[33];
    vp_load(VS, VP);
    world_lod_tie_begin();  // (host: the level of detail, world_lod.cpp)
    const ImageTable& t = image_row("world_tie_cull");
    const ImageTable::Globals& G = t.g;
    (void)G;
    const uint32_t F = t.f.world_tie_cull;
    bool br = false; (void)br;
    I_LUI(c, 1, 0x7000u);  // 003611f8 lui at,0x7000
    I_SD(c, 31, 1, 16376);  // 003611fc sd ra,0x3ff8(at)
    I_SD(c, 30, 1, 16368);  // 00361200 sd s8,0x3ff0(at)
    I_SD(c, 29, 1, 16360);  // 00361204 sd sp,0x3fe8(at)
    I_SD(c, 23, 1, 16352);  // 00361208 sd s7,0x3fe0(at)
    I_SD(c, 22, 1, 16344);  // 0036120c sd s6,0x3fd8(at)
    I_SD(c, 21, 1, 16336);  // 00361210 sd s5,0x3fd0(at)
    I_SD(c, 20, 1, 16328);  // 00361214 sd s4,0x3fc8(at)
    I_SD(c, 19, 1, 16320);  // 00361218 sd s3,0x3fc0(at)
    I_SD(c, 18, 1, 16312);  // 0036121c sd s2,0x3fb8(at)
    I_SD(c, 17, 1, 16304);  // 00361220 sd s1,0x3fb0(at)
    I_SD(c, 16, 1, 16296);  // 00361224 sd s0,0x3fa8(at)
    I_LW(c, 1, 28, static_cast<int32_t>(G.tie_class_n - t.gp));  // 00361228 lw at,0x3be0(gp)
    c.set32(2, static_cast<int32_t>(hi(G.tie_end_queue)));  // 0036122c lui v0,0x22
    I_ADDIU(c, 2, 2, lo(G.tie_end_queue));  // 00361230 addiu v0,v0,0x6e00
    I_LUI(c, 31, 0x7000u);  // 00361234 lui ra,0x7000
    I_LW(c, 3, 28, static_cast<int32_t>(G.tie_inst_data - t.gp));  // 00361238 lw v1,0x3bec(gp)
    I_SW(c, 1, 31, 16256);  // 0036123c sw at,0x3f80(ra)
    I_SW(c, 2, 31, 16260);  // 00361240 sw v0,0x3f84(ra)
    I_SW(c, 3, 31, 16264);  // 00361244 sw v1,0x3f88(ra)
    I_ADDI(c, 1, 31, 8192);  // 00361248 addi at,ra,0x2000
    I_ADDI(c, 2, 31, 6144);  // 0036124c addi v0,ra,0x1800
    I_ADDI(c, 3, 31, 13312);  // 00361250 addi v1,ra,0x3400
    I_ADDI(c, 4, 31, 14336);  // 00361254 addi a0,ra,0x3800
    I_ADDI(c, 5, 31, 12288);  // 00361258 addi a1,ra,0x3000
    I_ADDI(c, 6, 31, 2048);  // 0036125c addi a2,ra,0x800
    I_SW(c, 1, 31, 16268);  // 00361260 sw at,0x3f8c(ra)
    I_SW(c, 2, 31, 16272);  // 00361264 sw v0,0x3f90(ra)
    I_SW(c, 3, 31, 16276);  // 00361268 sw v1,0x3f94(ra)
    I_SW(c, 4, 31, 16280);  // 0036126c sw a0,0x3f98(ra)
    I_SW(c, 5, 31, 16288);  // 00361270 sw a1,0x3fa0(ra)
    I_SW(c, 6, 31, 16284);  // 00361274 sw a2,0x3f9c(ra)
    I_LW(c, 17, 28, static_cast<int32_t>(G.tie_word_c1c - t.gp));  // 00361278 lw s1,0x3c2c(gp)
    I_ADDI(c, 24, 0, 0);  // 0036127c addi t8,zero,0x0
    I_LW(c, 30, 28, static_cast<int32_t>(G.packet_cursor - t.gp));  // 00361280 lw s8,0x3cd8(gp)
    I_ADDI(c, 29, 31, 0);  // 00361284 addi sp,ra,0x0
    I_SRL(c, 17, 17, 4);  // 00361288 srl s1,s1,0x4
    ;  // 0036128c nop 
    I_ADDI(c, 2, 31, 15360);  // 00361290 addi v0,ra,0x3c00
    c.set32(1, static_cast<int32_t>(hi(G.zone_masks)));  // 00361294 lui at,0x1c
    I_ADDIU(c, 1, 1, lo(G.zone_masks));  // 00361298 addiu at,at,-0x8c0
    I_ADDI(c, 3, 2, 128);  // 0036129c addi v1,v0,0x80
L_003612a0:;
    I_LQ(c, 4, 1, 0);  // 003612a0 lq a0,0x0(at)
    I_LQ(c, 5, 1, 16);  // 003612a4 lq a1,0x10(at)
    I_SQ(c, 4, 2, 0);  // 003612a8 sq a0,0x0(v0)
    I_ADDI(c, 1, 1, 32);  // 003612ac addi at,at,0x20
    I_SQ(c, 5, 2, 16);  // 003612b0 sq a1,0x10(v0)
    I_ADDI(c, 2, 2, 32);  // 003612b4 addi v0,v0,0x20
    br = B_NE(c, 2, 3);  // 003612b8 bne v0,v1,0x003612a0 /003612bc nop
    ;
    if (br) { goto L_003612a0; }
    I_ADDI(c, 2, 31, 15616);  // 003612c0 addi v0,ra,0x3d00
    c.set32(1, static_cast<int32_t>(hi(G.world_spr_tab)));  // 003612c4 lui at,0x29
    I_ADDIU(c, 1, 1, lo(G.world_spr_tab));  // 003612c8 addiu at,at,-0x1740
    I_ADDI(c, 3, 2, 256);  // 003612cc addi v1,v0,0x100
L_003612d0:;
    I_LQ(c, 4, 1, 0);  // 003612d0 lq a0,0x0(at)
    I_LQ(c, 5, 1, 16);  // 003612d4 lq a1,0x10(at)
    I_SQ(c, 4, 2, 0);  // 003612d8 sq a0,0x0(v0)
    I_ADDI(c, 1, 1, 32);  // 003612dc addi at,at,0x20
    I_SQ(c, 5, 2, 16);  // 003612e0 sq a1,0x10(v0)
    I_ADDI(c, 2, 2, 32);  // 003612e4 addi v0,v0,0x20
    br = B_NE(c, 2, 3);  // 003612e8 bne v0,v1,0x003612d0 /003612ec nop
    ;
    if (br) { goto L_003612d0; }
    I_LW(c, 2, 28, static_cast<int32_t>(G.frame_counter - t.gp));  // 003612f0 lw v0,0x2fa8(gp)
    c.set32(1, static_cast<int32_t>(hi(G.world_spr_consts)));  // 003612f4 lui at,0x1b
    I_ADDIU(c, 1, 1, lo(G.world_spr_consts));  // 003612f8 addiu at,at,-0x2dd0
    I_SW(c, 2, 31, 15904);  // 003612fc sw v0,0x3e20(ra)
    I_LQ(c, 2, 1, 0);  // 00361300 lq v0,0x0(at)
    I_LQ(c, 3, 1, 16);  // 00361304 lq v1,0x10(at)
    I_SQ(c, 2, 31, 15872);  // 00361308 sq v0,0x3e00(ra)
    I_SQ(c, 3, 31, 15888);  // 0036130c sq v1,0x3e10(ra)
    native::wind_seen(0x70000000u);  // (the wind as the sway below reads it, for the engine-drawn world: world_draw.h)
    I_LUI(c, 2, 0x4480u);  // 00361310 lui v0,0x4480
    c.set32(1, static_cast<int32_t>(hi(G.camera)));  // 00361314 lui at,0x1c
    I_ADDIU(c, 1, 1, lo(G.camera));  // 00361318 addiu at,at,-0x6c80
    { VUState& s = VS; const u128 g = c.gpr[2]; VP[1].u[0] = static_cast<uint32_t>(g.lo); VP[1].u[1] = static_cast<uint32_t>(g.lo >> 32); VP[1].u[2] = static_cast<uint32_t>(g.hi); VP[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0036131c qmtc2 v0,vf1
    vp_lqc2(c, VP, 24, 1, 320);  // 00361320 lqc2 vf24,0x140(at)
    vp_lqc2(c, VP, 25, 1, 0);  // 00361324 lqc2 vf25,0x0(at)
    vp_lqc2(c, VP, 26, 1, 16);  // 00361328 lqc2 vf26,0x10(at)
    vp_lqc2(c, VP, 27, 1, 32);  // 0036132c lqc2 vf27,0x20(at)
    vp_lqc2(c, VP, 28, 1, 128);  // 00361330 lqc2 vf28,0x80(at)
    vp_lqc2(c, VP, 29, 1, 144);  // 00361334 lqc2 vf29,0x90(at)
    vp_lqc2(c, VP, 30, 1, 160);  // 00361338 lqc2 vf30,0xa0(at)
    vp_lqc2(c, VP, 31, 1, 176);  // 0036133c lqc2 vf31,0xb0(at)
    vp_lqc2(c, VP, 12, 1, 256);  // 00361340 lqc2 vf12,0x100(at)
    vp_lqc2(c, VP, 13, 1, 272);  // 00361344 lqc2 vf13,0x110(at)
    vp_lqc2(c, VP, 14, 1, 288);  // 00361348 lqc2 vf14,0x120(at)
    vp_lqc2(c, VP, 15, 1, 304);  // 0036134c lqc2 vf15,0x130(at)
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[0])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vmul(a_, b_)); st4m<8>(VP[24], r_); }  // 00361350 vmulx.w vf24,vf0,vf1
    ;  // 00361354 nop 
    vp_lqc2(c, VP, 1, 1, 192);  // 00361358 lqc2 vf1,0xc0(at)
    vp_lqc2(c, VP, 2, 1, 208);  // 0036135c lqc2 vf2,0xd0(at)
    vp_lqc2(c, VP, 3, 1, 224);  // 00361360 lqc2 vf3,0xe0(at)
    vp_lqc2(c, VP, 4, 1, 240);  // 00361364 lqc2 vf4,0xf0(at)
    vp_sqc2(c, VP, 1, 31, 16192);  // 00361368 sqc2 vf1,0x3f40(ra)
    vp_sqc2(c, VP, 2, 31, 16208);  // 0036136c sqc2 vf2,0x3f50(ra)
    vp_sqc2(c, VP, 3, 31, 16224);  // 00361370 sqc2 vf3,0x3f60(ra)
    vp_sqc2(c, VP, 4, 31, 16240);  // 00361374 sqc2 vf4,0x3f70(ra)
    c.set32(1, static_cast<int32_t>(hi(G.projection)));  // 00361378 lui at,0x1c
    I_ADDIU(c, 1, 1, lo(G.projection));  // 0036137c addiu at,at,-0x2640
    vp_lqc2(c, VP, 18, 1, 544);  // 00361380 lqc2 vf18,0x220(at)
    vp_lqc2(c, VP, 19, 1, 160);  // 00361384 lqc2 vf19,0xa0(at)
    vp_lqc2(c, VP, 20, 1, 176);  // 00361388 lqc2 vf20,0xb0(at)
    vp_lqc2(c, VP, 22, 1, 480);  // 0036138c lqc2 vf22,0x1e0(at)
    vp_lqc2(c, VP, 23, 1, 496);  // 00361390 lqc2 vf23,0x1f0(at)
    I_LUI(c, 1, 0x3a80u);  // 00361394 lui at,0x3a80
    { VUState& s = VS; const u128 g = c.gpr[1]; VP[1].u[0] = static_cast<uint32_t>(g.lo); VP[1].u[1] = static_cast<uint32_t>(g.lo >> 32); VP[1].u[2] = static_cast<uint32_t>(g.hi); VP[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00361398 qmtc2 at,vf1
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[19])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(VP[19], r_); }  // 0036139c vmulx.xy vf19,vf19,vf1
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[23])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(VP[23], r_); }  // 003613a0 vmulx.xy vf23,vf23,vf1
    vp_lqc2(c, VP, 21, 28, static_cast<int32_t>(G.tie_cull_vec - t.gp));  // 003613a4 lqc2 vf21,-0x1c10(gp)
    I_SQ(c, 0, 29, 0);  // 003613a8 sq zero,0x0(sp)
    c.set32(2, static_cast<int32_t>(hi(G.tie_vu1_size)));  // 003613ac lui v0,0x11
    I_ADDIU(c, 2, 2, lo(G.tie_vu1_size));  // 003613b0 addiu v0,v0,-0x70f0
    c.set32(1, static_cast<int32_t>(hi(G.tie_vu1)));  // 003613b4 lui at,0x11
    I_ADDIU(c, 1, 1, lo(G.tie_vu1));  // 003613b8 addiu at,at,-0x70e0
    I_LW(c, 2, 2, 0);  // 003613bc lw v0,0x0(v0)
    I_SW(c, 1, 29, 4);  // 003613c0 sw at,0x4(sp)
    I_LUI(c, 1, 0x3000u);  // 003613c4 lui at,0x3000
    I_SW(c, 1, 29, 0);  // 003613c8 sw at,0x0(sp)
    I_ADDI(c, 30, 30, 16);  // 003613cc addi s8,s8,0x10
    I_SH(c, 2, 29, 0);  // 003613d0 sh v0,0x0(sp)
    I_ADDI(c, 29, 29, 16);  // 003613d4 addi sp,sp,0x10
    c.set32(1, static_cast<int32_t>(hi(G.tie_depth)));  // 003613d8 lui at,0x29
    I_ADDIU(c, 1, 1, lo(G.tie_depth));  // 003613dc addiu at,at,-0x2e70
    I_LQ(c, 2, 1, 0);  // 003613e0 lq v0,0x0(at)
    I_LQ(c, 3, 1, 16);  // 003613e4 lq v1,0x10(at)
    I_LQ(c, 4, 1, 32);  // 003613e8 lq a0,0x20(at)
    I_LQ(c, 5, 1, 48);  // 003613ec lq a1,0x30(at)
    I_LQ(c, 6, 1, 64);  // 003613f0 lq a2,0x40(at)
    I_LQ(c, 7, 1, 80);  // 003613f4 lq a3,0x50(at)
    I_SQ(c, 2, 29, 0);  // 003613f8 sq v0,0x0(sp)
    I_SQ(c, 3, 29, 16);  // 003613fc sq v1,0x10(sp)
    I_SQ(c, 4, 29, 32);  // 00361400 sq a0,0x20(sp)
    I_SQ(c, 5, 29, 48);  // 00361404 sq a1,0x30(sp)
    I_SQ(c, 6, 29, 64);  // 00361408 sq a2,0x40(sp)
    I_SQ(c, 7, 29, 80);  // 0036140c sq a3,0x50(sp)
    I_ADDI(c, 29, 29, 96);  // 00361410 addi sp,sp,0x60
    I_ADDI(c, 30, 30, 96);  // 00361414 addi s8,s8,0x60
    I_SW(c, 30, 31, 16292);  // 00361418 sw s8,0x3fa4(ra)
    I_ADDI(c, 30, 30, 16);  // 0036141c addi s8,s8,0x10
    I_SW(c, 30, 28, static_cast<int32_t>(G.tie_word_be8 - t.gp));  // 00361420 sw s8,0x3bf8(gp)
    I_ADDI(c, 29, 29, 16);  // 00361424 addi sp,sp,0x10
    I_ADDI(c, 12, 0, 1023);  // 00361428 addi t4,zero,0x3ff
    ;  // 0036142c nop 
L_00361430:;
    I_LW(c, 1, 31, 16256);  // 00361430 lw at,0x3f80(ra)
    I_LW(c, 2, 31, 16260);  // 00361434 lw v0,0x3f84(ra)
    br = B_EQ(c, 1, 0);  // 00361438 beq at,zero,0x00361e50 /0036143c addi at,at,-0x1
    I_ADDI(c, 1, 1, -1);
    if (br) { goto L_00361e50; }
    I_LW(c, 16, 2, 0);  // 00361440 lw s0,0x0(v0)
    I_ADDI(c, 2, 2, 4);  // 00361444 addi v0,v0,0x4
    I_SW(c, 1, 31, 16256);  // 00361448 sw at,0x3f80(ra)
    I_SW(c, 2, 31, 16260);  // 0036144c sw v0,0x3f84(ra)
    I_LHU(c, 1, 16, 60);  // 00361450 lhu at,0x3c(s0)
    I_LUI(c, 2, 0x5000u);  // 00361454 lui v0,0x5000
    { VUState& s = VS; const u128 g = c.gpr[2]; VP[17].u[0] = static_cast<uint32_t>(g.lo); VP[17].u[1] = static_cast<uint32_t>(g.lo >> 32); VP[17].u[2] = static_cast<uint32_t>(g.hi); VP[17].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00361458 qmtc2 v0,vf17
    I_ADDI(c, 11, 0, 0);  // 0036145c addi t3,zero,0x0
    I_LW(c, 22, 16, 32);  // 00361460 lw s6,0x20(s0)
    I_ANDI(c, 2, 1, 0x9u);  // 00361464 andi v0,at,0x9
    I_LHU(c, 23, 16, 62);  // 00361468 lhu s7,0x3e(s0)
    I_ANDI(c, 13, 1, 0x6u);  // 0036146c andi t5,at,0x6
    br = B_NE(c, 2, 0);  // 00361470 bne v0,zero,0x00361d60 /00361474 lqc2 vf16,0x10(s0)
    vp_lqc2(c, VP, 16, 16, 16);
    if (br) { goto L_00361d60; }
    { vp_store(VS, VP); world_lod_tie_class(c); vp_load(VS, VP); }  // (host: the class's LOD distances scaled, world_lod.cpp)
    I_DADDU(c, 18, 0, 0);  // 00361478 move s2,zero
    I_DADDU(c, 19, 0, 0);  // 0036147c move s3,zero
    I_DADDU(c, 20, 0, 0);  // 00361480 move s4,zero
    I_ADDI(c, 21, 31, 4096);  // 00361484 addi s5,ra,0x1000
    I_ADDI(c, 22, 22, -32);  // 00361488 addi s6,s6,-0x20
    I_SLL(c, 23, 23, 5);  // 0036148c sll s7,s7,0x5
    I_ADD(c, 23, 23, 22);  // 00361490 add s7,s7,s6
    I_SRL(c, 13, 13, 1);  // 00361494 srl t5,t5,0x1
    br = B_EQ(c, 22, 23);  // 00361498 beq s6,s7,0x00361d60 /0036149c nop
    ;
    if (br) { goto L_00361d60; }
L_003614a0:;
    br = B_EQ(c, 22, 23);  // 003614a0 beq s6,s7,0x00361d60 /003614a4 lbu v0,0x3c(s6)
    I_LBU(c, 2, 22, 60);
    if (br) { goto L_00361d60; }
    vp_lqc2(c, VP, 1, 22, 32);  // 003614a8 lqc2 vf1,0x20(s6)
    I_ADDI(c, 22, 22, 32);  // 003614ac addi s6,s6,0x20
    I_PMINW(c, 2, 2, 17);  // 003614b0 pminw v0,v0,s1
    world_lod_tie_inst(c);  // (host: the instance's draw distance scaled)
    I_LBU(c, 1, 22, 17);  // 003614b4 lbu at,0x11(s6)
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[1])); const I4 b_ = cop4(ld4(VP[24])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(VP[2], r_); }  // 003614b8 vsub.xyz vf2,vf1,vf24
    I_DSLL32(c, 2, 2, 4);  // 003614bc dsll32 v0,v0,0x4
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[0])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(VP[3], r_); }  // 003614c0 vaddw.x vf3,vf0,vf1
    I_LBU(c, 3, 22, 16);  // 003614c4 lbu v1,0x10(s6)
    { VUState& s = VS; const u128 g = c.gpr[2]; VP[4].u[0] = static_cast<uint32_t>(g.lo); VP[4].u[1] = static_cast<uint32_t>(g.lo >> 32); VP[4].u[2] = static_cast<uint32_t>(g.hi); VP[4].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 003614c8 qmtc2 v0,vf4
    I_ADD(c, 1, 1, 31);  // 003614cc add at,at,ra
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[0])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vsub(a_, b_)); st4m<2>(VP[3], r_); }  // 003614d0 vsubw.y vf3,vf0,vf1
    I_LBU(c, 1, 1, 15360);  // 003614d4 lbu at,0x3c00(at)
    { VUState& s = VS; using namespace vun; const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(VP[4].u[1])) * 1.0f); VP[4].u[1] = r1; }  // 003614d8 vitof0.y vf4,vf4
    I_LHU(c, 25, 22, 18);  // 003614dc lhu t9,0x12(s6)
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[25])); const I4 b_ = cop4(VUN_BC(ld4(VP[2]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(VP[kVpAcc], r_); }  // 003614e0 vmulax.xyz ACC,vf25,vf2
    ;  // 003614e4 pref 0x0,0x40(s6)
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[26])); const I4 b_ = cop4(VUN_BC(ld4(VP[2]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(VP[kVpAcc], r_); }  // 003614e8 vmadday.xyz ACC,vf26,vf2
    I_AND(c, 1, 1, 3);  // 003614ec and at,at,v1
    br = B_EQ(c, 1, 0);  // 003614f0 beq at,zero,0x003614a0 /003614f4 vmaddz.xyz vf2,vf27,vf2
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[27])); const I4 b_ = cop4(VUN_BC(ld4(VP[2]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(VP[2], r_); }
    if (br) { goto L_003614a0; }
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[22])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(VP[8], r_); }  // 003614f8 vmulw.xy vf8,vf22,vf1
    I_LW(c, 1, 31, 16264);  // 003614fc lw at,0x3f88(ra)
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[4])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vsub(a_, b_)); st4m<2>(VP[19], r_); }  // 00361500 vsubw.y vf19,vf4,vf1
    I_SLL(c, 15, 25, 6);  // 00361504 sll t7,t9,0x6
    I_ADD(c, 15, 15, 1);  // 00361508 add t7,t7,at
    I_ADDI(c, 14, 0, 1);  // 0036150c addi t6,zero,0x1
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[3])); const I4 b_ = cop4(VUN_BC(ld4(VP[2]), 2)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vadd(a_, b_)); st4m<3>(VP[1], r_); }  // 00361510 vaddz.xy vf1,vf3,vf2
    I_ADDI(c, 1, 31, 6144);  // 00361514 addi at,ra,0x1800
    br = B_EQ(c, 1, 21);  // 00361518 beq at,s5,0x003614a0 /0036151c vmulz.xy vf5,vf20,vf2
    if (br) ++g_tie_dropped[0];  // (host: the full list, counted)
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[20])); const I4 b_ = cop4(VUN_BC(ld4(VP[2]), 2)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(VP[5], r_); }
    if (br) { goto L_003614a0; }
    { VUState& s = VS; using namespace vun; const uint32_t r0 = (VP[2].u[0] & 0x7fffffffu); const uint32_t r1 = (VP[2].u[1] & 0x7fffffffu); VP[2].u[0] = r0; VP[2].u[1] = r1; }  // 00361520 vabs.xy vf2,vf2
    I_LBU(c, 1, 22, 30);  // 00361524 lbu at,0x1e(s6)
    br = B_LEZ(c, 12);  // 00361528 blez t4,0x003614a0 /0036152c nop
    if (br) ++g_tie_dropped[1];  // (host: the full list, counted)
    ;
    if (br) { goto L_003614a0; }
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[19])); const I4 b_ = cop4(ld4(VP[1])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vsub(a_, b_)); st4m<3>(VP[3], r_); }  // 00361530 vsub.xy vf3,vf19,vf1
    I_ANDI(c, 1, 1, 0x4u);  // 00361534 andi at,at,0x4
    br = B_NE(c, 1, 0);  // 00361538 bne at,zero,0x003614a0 /0036153c vsub.xy vf4,vf1,vf23
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[1])); const I4 b_ = cop4(ld4(VP[23])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vsub(a_, b_)); st4m<3>(VP[4], r_); }
    if (br) { goto L_003614a0; }
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[2])); const I4 b_ = cop4(ld4(VP[8])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vsub(a_, b_)); st4m<3>(VP[6], r_); }  // 00361540 vsub.xy vf6,vf2,vf8
    ;  // 00361544 nop 
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[2])); const I4 b_ = cop4(ld4(VP[8])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vadd(a_, b_)); st4m<3>(VP[8], r_); }  // 00361548 vadd.xy vf8,vf2,vf8
    ;  // 0036154c nop 
    { VUState& s = VS; using namespace vun; const uint32_t r2 = fmax_u(VP[0].u[2], VP[2].u[2]); VP[1].u[2] = r2; }  // 00361550 vmax.z vf1,vf0,vf2
    ;  // 00361554 nop 
    { const VUState& s = VS; c.gpr[1].lo = (static_cast<uint64_t>(VP[3].u[1]) << 32) | VP[3].u[0]; c.gpr[1].hi = (static_cast<uint64_t>(VP[3].u[3]) << 32) | VP[3].u[2]; }  // 00361558 qmfc2 at,vf3
    ;  // 0036155c nop 
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[5])); const I4 b_ = cop4(ld4(VP[6])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vsub(a_, b_)); st4m<3>(VP[7], r_); }  // 00361560 vsub.xy vf7,vf5,vf6
    I_LUI(c, 5, 0x4000u);  // 00361564 lui a1,0x4000
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[5])); const I4 b_ = cop4(ld4(VP[8])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vsub(a_, b_)); st4m<3>(VP[8], r_); }  // 00361568 vsub.xy vf8,vf5,vf8
    I_DSLL32(c, 2, 1, 0);  // 0036156c dsll32 v0,at,0x0
    br = B_LTZ(c, 1);  // 00361570 bltz at,0x003614a0 /00361574 qmfc2 a0,vf4
    { const VUState& s = VS; c.gpr[4].lo = (static_cast<uint64_t>(VP[4].u[1]) << 32) | VP[4].u[0]; c.gpr[4].hi = (static_cast<uint64_t>(VP[4].u[3]) << 32) | VP[4].u[2]; }
    if (br) { goto L_003614a0; }
    br = B_GEZ(c, 2);  // 00361578 bgez v0,0x003614a0 /0036157c vmr32.xy vf1,vf1
    { VUState& s = VS; const uint32_t f[4] = {VP[1].u[0], VP[1].u[1], VP[1].u[2], VP[1].u[3]}; VP[1].u[0] = f[1]; VP[1].u[1] = f[2]; }
    if (br) { goto L_003614a0; }
    { VUState& s = VS; using namespace vun; const uint32_t r1 = ftoi(VP[3].u[1], 16.0f); VP[19].u[1] = r1; }  // 00361580 vftoi4.y vf19,vf3
    ;  // 00361584 nop 
    { const VUState& s = VS; c.gpr[2].lo = (static_cast<uint64_t>(VP[7].u[1]) << 32) | VP[7].u[0]; c.gpr[2].hi = (static_cast<uint64_t>(VP[7].u[3]) << 32) | VP[7].u[2]; }  // 00361588 qmfc2 v0,vf7
    I_DADDU(c, 5, 5, 5);  // 0036158c daddu a1,a1,a1
    { const VUState& s = VS; c.gpr[3].lo = (static_cast<uint64_t>(VP[8].u[1]) << 32) | VP[8].u[0]; c.gpr[3].hi = (static_cast<uint64_t>(VP[8].u[3]) << 32) | VP[8].u[2]; }  // 00361590 qmfc2 v1,vf8
    I_XOR(c, 4, 4, 5);  // 00361594 xor a0,a0,a1
    br = B_LTZ(c, 2);  // 00361598 bltz v0,0x003614a0 /0036159c dsll32 v0,v0,0x0
    I_DSLL32(c, 2, 2, 0);
    if (br) { goto L_003614a0; }
    br = B_LTZ(c, 2);  // 003615a0 bltz v0,0x003614a0 /003615a4 or v1,v1,a0
    I_OR(c, 3, 3, 4);
    if (br) { goto L_003614a0; }
    br = B_LTZ(c, 3);  // 003615a8 bltz v1,0x00361a78 /003615ac dsll32 v1,v1,0x0
    I_DSLL32(c, 3, 3, 0);
    if (br) { goto L_00361a78; }
    br = B_LTZ(c, 3);  // 003615b0 bltz v1,0x00361a78 /003615b4 nop
    ;
    if (br) { goto L_00361a78; }
L_003615b8:;
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[16])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(VP[2], r_); }  // 003615b8 vsuby.xyz vf2,vf16,vf1
    ;  // 003615bc pref 0x0,0x0(t7)
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[1])); const I4 b_ = cop4(VUN_BC(ld4(VP[24]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(VP[3], r_); }  // 003615c0 vmulw.x vf3,vf1,vf24
    I_LBU(c, 1, 22, 30);  // 003615c4 lbu at,0x1e(s6)
    { vp_store(VS, VP); rc::cop2(c, 0x4a9202bcu); vp_load(VS, VP); }  // 003615c8 vadda.y ACC,vf0,vf18
    I_LHU(c, 2, 22, 26);  // 003615cc lhu v0,0x1a(s6)
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[1])); const I4 b_ = cop4(VUN_BC(ld4(VP[18]), 0)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(c_, vmul(a_, b_))); st4m<2>(VP[4], r_); }  // 003615d0 vmaddx.y vf4,vf1,vf18
    I_ANDI(c, 1, 1, 0x1u);  // 003615d4 andi at,at,0x1
    br = B_NE(c, 1, 0);  // 003615d8 bne at,zero,0x003615e8 /003615dc ori v1,zero,0xffff
    I_ORI(c, 3, 0, 0xffffu);
    if (br) { goto L_003615e8; }
    br = B_EQ(c, 2, 3);  // 003615e0 beq v0,v1,0x00361608 /003615e4 nop
    ;
    if (br) { goto L_00361608; }
L_003615e8:;
    I_LW(c, 1, 31, 16276);  // 003615e8 lw at,0x3f94(ra)
    ;  // 003615ec nop 
    I_ADDI(c, 2, 31, 14334);  // 003615f0 addi v0,ra,0x37fe
    ;  // 003615f4 nop 
    br = B_EQ(c, 1, 2);  // 003615f8 beq at,v0,0x00361608 /003615fc addi v0,at,0x2
    I_ADDI(c, 2, 1, 2);
    if (br) { goto L_00361608; }
    I_SH(c, 25, 1, 0);  // 00361600 sh t9,0x0(at)
    I_SW(c, 2, 31, 16276);  // 00361604 sw v0,0x3f94(ra)
L_00361608:;
    { const VUState& s = VS; c.gpr[2].lo = (static_cast<uint64_t>(VP[2].u[1]) << 32) | VP[2].u[0]; c.gpr[2].hi = (static_cast<uint64_t>(VP[2].u[3]) << 32) | VP[2].u[2]; }  // 00361608 qmfc2 v0,vf2
    I_ADDI(c, 12, 12, -1);  // 0036160c addi t4,t4,-0x1
    I_LBU(c, 5, 22, 31);  // 00361610 lbu a1,0x1f(s6)
    { VUState& s = VS; using namespace vun; const uint32_t r0 = fmin_u(VP[3].u[0], VP[17].u[0]); VP[17].u[0] = r0; }  // 00361614 vmini.x vf17,vf3,vf17
    { const VUState& s = VS; c.gpr[10].lo = (static_cast<uint64_t>(VP[19].u[1]) << 32) | VP[19].u[0]; c.gpr[10].hi = (static_cast<uint64_t>(VP[19].u[3]) << 32) | VP[19].u[2]; }  // 00361618 qmfc2 t2,vf19
    I_DSLL32(c, 1, 2, 0);  // 0036161c dsll32 at,v0,0x0
    br = B_GEZ(c, 1);  // 00361620 bgez at,0x003616f8 /00361624 prot3w v1,v0
    I_PROT3W(c, 3, 0, 2);
    if (br) { goto L_003616f8; }
    br = B_LTZ(c, 3);  // 00361628 bltz v1,0x00361738 /0036162c nop
    ;
    if (br) { goto L_00361738; }
    br = B_GEZ(c, 2);  // 00361630 bgez v0,0x00361698 /00361634 nop
    ;
    if (br) { goto L_00361698; }
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[16])); const I4 b_ = cop4(VUN_BC(ld4(VP[16]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<4>(s, vsub(a_, b_)); st4m<4>(VP[3], r_); }  // 00361638 vsuby.z vf3,vf16,vf16
    native::tie_chosen(c.r32(22), 1, true);  // (host)
    I_SH(c, 25, 21, 0);  // 0036163c sh t9,0x0(s5)
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[0])); const I4 b_ = cop4(ld4(VP[2])); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vsub(a_, b_)); st4m<2>(VP[3], r_); }  // 00361640 vsub.y vf3,vf0,vf2
    I_SH(c, 24, 21, 2);  // 00361644 sh t8,0x2(s5)
    { VUState& s = VS; using namespace vun; const uint32_t r1 = fmin_u(VP[4].u[1], VP[18].u[2]); VP[4].u[1] = r1; }  // 00361648 vminiz.y vf4,vf4,vf18
    I_SW(c, 19, 21, 4);  // 0036164c sw s3,0x4(s5)
    I_DADDU(c, 19, 21, 0);  // 00361650 move s3,s5
    I_ADDI(c, 21, 21, 8);  // 00361654 addi s5,s5,0x8
    { vp_put(VS, VP, 3); rc::cop2(c, 0x4b231bbcu); }  // 00361658 vdiv Q,vf3y,vf3z
    I_XORI(c, 5, 5, 0x1u);  // 0036165c xori a1,a1,0x1
    { VUState& s = VS; using namespace vun; const uint32_t r3 = fmax_u(VP[18].u[3], VP[4].u[1]); VP[4].u[3] = r3; }  // 00361660 vmaxy.w vf4,vf18,vf4
    I_ADDI(c, 6, 0, 1);  // 00361664 addi a2,zero,0x1
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[0])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<14>(s, vmul(a_, b_)); st4m<14>(VP[3], r_); }  // 00361668 vmulx.yzw vf3,vf0,vf0
    ;  // 0036166c nop 
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[0])); const I4 b_ = cop4(ld4(VP[0])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(VP[4], r_); }  // 00361670 vadd.xyz vf4,vf0,vf0
    ;  // 00361674 nop 
    rc::cop2(c, 0x4a0003bfu);  // 00361678 vwaitq 
    ;  // 0036167c nop 
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[0])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(VP[3], r_); }  // 00361680 vaddq.x vf3,vf0,Q
    ;  // 00361684 nop 
    br = B_EQ(c, 14, 0);  // 00361688 beq t6,zero,0x00361c90 /0036168c sqc2 vf4,0x50(sp)
    vp_sqc2(c, VP, 4, 29, 80);
    if (br) { goto L_00361c90; }
    vp_sqc2(c, VP, 3, 29, 64);  // 00361690 j 0x00361778 /00361694 sqc2 vf3,0x40(sp)
    goto L_00361778;
L_00361698:;
    native::tie_chosen(c.r32(22), 0, true);  // (host)
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[16])); const I4 b_ = cop4(VUN_BC(ld4(VP[16]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vsub(a_, b_)); st4m<2>(VP[3], r_); }  // 00361698 vsubx.y vf3,vf16,vf16
    I_SH(c, 25, 21, 0);  // 0036169c sh t9,0x0(s5)
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[0])); const I4 b_ = cop4(ld4(VP[2])); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vsub(a_, b_)); st4m<1>(VP[3], r_); }  // 003616a0 vsub.x vf3,vf0,vf2
    I_SH(c, 24, 21, 2);  // 003616a4 sh t8,0x2(s5)
    { VUState& s = VS; using namespace vun; const uint32_t r1 = fmin_u(VP[4].u[1], VP[18].u[2]); VP[4].u[1] = r1; }  // 003616a8 vminiz.y vf4,vf4,vf18
    I_SW(c, 18, 21, 4);  // 003616ac sw s2,0x4(s5)
    I_DADDU(c, 18, 21, 0);  // 003616b0 move s2,s5
    I_ADDI(c, 21, 21, 8);  // 003616b4 addi s5,s5,0x8
    { vp_put(VS, VP, 3); rc::cop2(c, 0x4a831bbcu); }  // 003616b8 vdiv Q,vf3x,vf3y
    I_XORI(c, 5, 5, 0x0u);  // 003616bc xori a1,a1,0x0
    { VUState& s = VS; using namespace vun; const uint32_t r3 = fmax_u(VP[18].u[3], VP[4].u[1]); VP[4].u[3] = r3; }  // 003616c0 vmaxy.w vf4,vf18,vf4
    I_ADDI(c, 6, 0, 0);  // 003616c4 addi a2,zero,0x0
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[0])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<14>(s, vmul(a_, b_)); st4m<14>(VP[3], r_); }  // 003616c8 vmulx.yzw vf3,vf0,vf0
    ;  // 003616cc nop 
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[0])); const I4 b_ = cop4(ld4(VP[0])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(VP[4], r_); }  // 003616d0 vadd.xyz vf4,vf0,vf0
    ;  // 003616d4 nop 
    rc::cop2(c, 0x4a0003bfu);  // 003616d8 vwaitq 
    ;  // 003616dc nop 
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[0])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(VP[3], r_); }  // 003616e0 vaddq.x vf3,vf0,Q
    ;  // 003616e4 nop 
    br = B_EQ(c, 14, 0);  // 003616e8 beq t6,zero,0x00361c70 /003616ec sqc2 vf4,0x50(sp)
    vp_sqc2(c, VP, 4, 29, 80);
    if (br) { goto L_00361c70; }
    vp_sqc2(c, VP, 3, 29, 64);  // 003616f0 j 0x00361778 /003616f4 sqc2 vf3,0x40(sp)
    goto L_00361778;
L_003616f8:;
    native::tie_chosen(c.r32(22), 0, false);  // (host)
    I_POR(c, 1, 0, 0);  // 003616f8 clear at
    I_SH(c, 25, 21, 0);  // 003616fc sh t9,0x0(s5)
    { VUState& s = VS; using namespace vun; const uint32_t r1 = fmin_u(VP[4].u[1], VP[18].u[2]); VP[4].u[1] = r1; }  // 00361700 vminiz.y vf4,vf4,vf18
    I_SH(c, 24, 21, 2);  // 00361704 sh t8,0x2(s5)
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[0])); const I4 b_ = cop4(ld4(VP[0])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(VP[3], r_); }  // 00361708 vadd.xyz vf3,vf0,vf0
    I_SW(c, 18, 21, 4);  // 0036170c sw s2,0x4(s5)
    { VUState& s = VS; using namespace vun; const uint32_t r3 = fmax_u(VP[18].u[3], VP[4].u[1]); VP[3].u[3] = r3; }  // 00361710 vmaxy.w vf3,vf18,vf4
    ;  // 00361714 nop 
    I_XORI(c, 5, 5, 0x0u);  // 00361718 xori a1,a1,0x0
    I_ADDI(c, 6, 0, 0);  // 0036171c addi a2,zero,0x0
    I_DADDU(c, 18, 21, 0);  // 00361720 move s2,s5
    I_ADDI(c, 21, 21, 8);  // 00361724 addi s5,s5,0x8
    br = B_EQ(c, 14, 0);  // 00361728 beq t6,zero,0x00361c50 /0036172c sq zero,0x40(sp)
    I_SQ(c, 0, 29, 64);
    if (br) { goto L_00361c50; }
    vp_sqc2(c, VP, 3, 29, 80);  // 00361730 j 0x00361778 /00361734 sqc2 vf3,0x50(sp)
    goto L_00361778;
L_00361738:;
    native::tie_chosen(c.r32(22), 2, false);  // (host)
    I_POR(c, 1, 0, 0);  // 00361738 clear at
    I_SH(c, 25, 21, 0);  // 0036173c sh t9,0x0(s5)
    { VUState& s = VS; using namespace vun; const uint32_t r1 = fmin_u(VP[4].u[1], VP[18].u[2]); VP[4].u[1] = r1; }  // 00361740 vminiz.y vf4,vf4,vf18
    I_SH(c, 24, 21, 2);  // 00361744 sh t8,0x2(s5)
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[0])); const I4 b_ = cop4(ld4(VP[0])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(VP[3], r_); }  // 00361748 vadd.xyz vf3,vf0,vf0
    I_SW(c, 20, 21, 4);  // 0036174c sw s4,0x4(s5)
    { VUState& s = VS; using namespace vun; const uint32_t r3 = fmax_u(VP[18].u[3], VP[4].u[1]); VP[3].u[3] = r3; }  // 00361750 vmaxy.w vf3,vf18,vf4
    ;  // 00361754 nop 
    I_XORI(c, 5, 5, 0x2u);  // 00361758 xori a1,a1,0x2
    I_ADDI(c, 6, 0, 2);  // 0036175c addi a2,zero,0x2
    I_DADDU(c, 20, 21, 0);  // 00361760 move s4,s5
    I_ADDI(c, 21, 21, 8);  // 00361764 addi s5,s5,0x8
    I_SQ(c, 0, 29, 64);  // 00361768 sq zero,0x40(sp)
    ;  // 0036176c nop 
    br = B_EQ(c, 14, 0);  // 00361770 beq t6,zero,0x00361cb0 /00361774 sqc2 vf3,0x50(sp)
    vp_sqc2(c, VP, 3, 29, 80);
    if (br) { goto L_00361cb0; }
L_00361778:;
    br = B_NE(c, 5, 0);  // 00361778 bne a1,zero,0x00361a38 /0036177c lqc2 vf4,0x30(t7)
    vp_lqc2(c, VP, 4, 15, 48);
    if (br) { goto L_00361a38; }
L_00361780:;
    vp_lqc2(c, VP, 1, 15, 0);  // 00361780 lqc2 vf1,0x0(t7)
    I_ADDI(c, 1, 0, 128);  // 00361784 addi at,zero,0x80
    vp_lqc2(c, VP, 2, 15, 16);  // 00361788 lqc2 vf2,0x10(t7)
    I_DSRA32(c, 10, 10, 0);  // 0036178c dsra32 t2,t2,0x0
    vp_lqc2(c, VP, 3, 15, 32);  // 00361790 lqc2 vf3,0x20(t7)
    I_PMINW(c, 10, 10, 1);  // 00361794 pminw t2,t2,at
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[1])); const I4 b_ = cop4(VUN_BC(ld4(VP[4]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(VP[1], r_); }  // 00361798 vmulw.xyz vf1,vf1,vf4
    I_SW(c, 10, 29, 68);  // 0036179c sw t2,0x44(sp)
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[2])); const I4 b_ = cop4(VUN_BC(ld4(VP[4]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(VP[2], r_); }  // 003617a0 vmulw.xyz vf2,vf2,vf4
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[3])); const I4 b_ = cop4(VUN_BC(ld4(VP[4]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(VP[3], r_); }  // 003617a4 vmulw.xyz vf3,vf3,vf4
    br = B_NE(c, 13, 0);  // 003617a8 bne t5,zero,0x003618b0 /003617ac vsub.xyz vf4,vf4,vf24
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[4])); const I4 b_ = cop4(ld4(VP[24])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(VP[4], r_); }
    if (br) { goto L_003618b0; }
L_003617b0:;
    br = B_EQ(c, 14, 0);  // 003617b0 beq t6,zero,0x00361d08 /003617b4 addi s8,s8,0x60
    I_ADDI(c, 30, 30, 96);
    if (br) { goto L_00361d08; }
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[28])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[kVpAcc], r_); }  // 003617b8 vmulax.xyzw ACC,vf28,vf1
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[29])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 003617bc vmadday.xyzw ACC,vf29,vf1
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[30])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[1], r_); }  // 003617c0 vmaddz.xyzw vf1,vf30,vf1
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[4])); const I4 b_ = cop4(VUN_BC(ld4(VP[24]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(VP[4], r_); }  // 003617c4 vmulw.xyz vf4,vf4,vf24
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[28])); const I4 b_ = cop4(VUN_BC(ld4(VP[2]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[kVpAcc], r_); }  // 003617c8 vmulax.xyzw ACC,vf28,vf2
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[29])); const I4 b_ = cop4(VUN_BC(ld4(VP[2]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 003617cc vmadday.xyzw ACC,vf29,vf2
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[30])); const I4 b_ = cop4(VUN_BC(ld4(VP[2]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[2], r_); }  // 003617d0 vmaddz.xyzw vf2,vf30,vf2
    ;  // 003617d4 nop 
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[28])); const I4 b_ = cop4(VUN_BC(ld4(VP[3]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[kVpAcc], r_); }  // 003617d8 vmulax.xyzw ACC,vf28,vf3
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[29])); const I4 b_ = cop4(VUN_BC(ld4(VP[3]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 003617dc vmadday.xyzw ACC,vf29,vf3
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[30])); const I4 b_ = cop4(VUN_BC(ld4(VP[3]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[3], r_); }  // 003617e0 vmaddz.xyzw vf3,vf30,vf3
    ;  // 003617e4 nop 
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[28])); const I4 b_ = cop4(VUN_BC(ld4(VP[4]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[kVpAcc], r_); }  // 003617e8 vmulax.xyzw ACC,vf28,vf4
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[29])); const I4 b_ = cop4(VUN_BC(ld4(VP[4]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 003617ec vmadday.xyzw ACC,vf29,vf4
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[30])); const I4 b_ = cop4(VUN_BC(ld4(VP[4]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 003617f0 vmaddaz.xyzw ACC,vf30,vf4
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[31])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 3)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[4], r_); }  // 003617f4 vmaddw.xyzw vf4,vf31,vf0
L_003617f8:;
    I_LHU(c, 3, 16, 60);  // 003617f8 lhu v1,0x3c(s0)
    ;  // 003617fc nop 
    vp_sqc2(c, VP, 1, 29, 0);  // 00361800 sqc2 vf1,0x0(sp)
    I_ANDI(c, 3, 3, 0x20u);  // 00361804 andi v1,v1,0x20
    vp_sqc2(c, VP, 2, 29, 16);  // 00361808 sqc2 vf2,0x10(sp)
    I_ADDI(c, 24, 24, 6);  // 0036180c addi t8,t8,0x6
    vp_sqc2(c, VP, 3, 29, 32);  // 00361810 sqc2 vf3,0x20(sp)
    I_ANDI(c, 1, 29, 0x600u);  // 00361814 andi at,sp,0x600
    vp_sqc2(c, VP, 4, 29, 48);  // 00361818 sqc2 vf4,0x30(sp)
    I_ADDI(c, 2, 0, 1536);  // 0036181c addi v0,zero,0x600
    br = B_EQ(c, 3, 0);  // 00361820 beq v1,zero,0x00361870 /00361824 nop
    ;
    if (br) { goto L_00361870; }
    vp_lqc2(c, VP, 1, 15, 0);  // 00361828 lqc2 vf1,0x0(t7)
    vp_lqc2(c, VP, 2, 15, 16);  // 0036182c lqc2 vf2,0x10(t7)
    vp_lqc2(c, VP, 3, 15, 32);  // 00361830 lqc2 vf3,0x20(t7)
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[25])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(VP[kVpAcc], r_); }  // 00361834 vmulax.xyz ACC,vf25,vf1
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[26])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(VP[kVpAcc], r_); }  // 00361838 vmadday.xyz ACC,vf26,vf1
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[27])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(VP[1], r_); }  // 0036183c vmaddz.xyz vf1,vf27,vf1
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[25])); const I4 b_ = cop4(VUN_BC(ld4(VP[2]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(VP[kVpAcc], r_); }  // 00361840 vmulax.xyz ACC,vf25,vf2
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[26])); const I4 b_ = cop4(VUN_BC(ld4(VP[2]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(VP[kVpAcc], r_); }  // 00361844 vmadday.xyz ACC,vf26,vf2
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[27])); const I4 b_ = cop4(VUN_BC(ld4(VP[2]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(VP[2], r_); }  // 00361848 vmaddz.xyz vf2,vf27,vf2
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[25])); const I4 b_ = cop4(VUN_BC(ld4(VP[3]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(VP[kVpAcc], r_); }  // 0036184c vmulax.xyz ACC,vf25,vf3
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[26])); const I4 b_ = cop4(VUN_BC(ld4(VP[3]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(VP[kVpAcc], r_); }  // 00361850 vmadday.xyz ACC,vf26,vf3
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[27])); const I4 b_ = cop4(VUN_BC(ld4(VP[3]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(VP[3], r_); }  // 00361854 vmaddz.xyz vf3,vf27,vf3
    vp_sqc2(c, VP, 1, 29, 96);  // 00361858 sqc2 vf1,0x60(sp)
    I_ADDI(c, 24, 24, 3);  // 0036185c addi t8,t8,0x3
    vp_sqc2(c, VP, 2, 29, 112);  // 00361860 sqc2 vf2,0x70(sp)
    I_ADDI(c, 30, 30, 48);  // 00361864 addi s8,s8,0x30
    vp_sqc2(c, VP, 3, 29, 128);  // 00361868 sqc2 vf3,0x80(sp)
    I_ADDI(c, 29, 29, 48);  // 0036186c addi sp,sp,0x30
L_00361870:;
    br = B_NE(c, 1, 2);  // 00361870 bne at,v0,0x003614a0 /00361874 addi sp,sp,0x60
    I_ADDI(c, 29, 29, 96);
    if (br) { goto L_003614a0; }
    I_ADDI(c, 2, 31, 0);  // 00361878 addi v0,ra,0x0
    I_LUI(c, 4, 0x1001u);  // 0036187c lui a0,0x1001
    I_SUB(c, 1, 29, 2);  // 00361880 sub at,sp,v0
    ;  // 00361884 nop 
    I_SW(c, 2, 4, -12160);  // 00361888 sw v0,-0x2f80(a0)
    I_SUB(c, 3, 30, 1);  // 0036188c sub v1,s8,at
    I_SW(c, 3, 4, -12272);  // 00361890 sw v1,-0x2ff0(a0)
    I_SRL(c, 3, 1, 4);  // 00361894 srl v1,at,0x4
    I_SW(c, 3, 4, -12256);  // 00361898 sw v1,-0x2fe0(a0)
    I_ORI(c, 3, 0, 0x100u);  // 0036189c ori v1,zero,0x100
    setw(c, 31, F + 0x6b0u);  // 003618a0 jal 0x00362048 /003618a4 sw v1,-0x3000(a0)
    I_SW(c, 3, 4, -12288);
    goto L_00362048;
L_003618a8:;
    I_DADDU(c, 29, 2, 0);  // 003618a8 j 0x003614a0 /003618ac move sp,v0
    goto L_003614a0;
L_003618b0:;
    vp_lqc2(c, VP, 9, 31, 15888);  // 003618b0 lqc2 vf9,0x3e10(ra)
    vp_lqc2(c, VP, 8, 31, 15872);  // 003618b4 lqc2 vf8,0x3e00(ra)
    vp_sqc2(c, VP, 12, 31, 15920);  // 003618b8 sqc2 vf12,0x3e30(ra)
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[0])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(VP[11], r_); }  // 003618bc vaddw.x vf11,vf0,vf0
    I_LW(c, 5, 31, 15904);  // 003618c0 lw a1,0x3e20(ra)
    I_SRL(c, 1, 13, 1);  // 003618c4 srl at,t5,0x1
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[4])); const I4 b_ = cop4(ld4(VP[4])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(VP[12], r_); }  // 003618c8 vmul.xyz vf12,vf4,vf4
    I_ORI(c, 6, 31, 0x3d00u);  // 003618cc ori a2,ra,0x3d00
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[12])); const I4 b_ = cop4(VUN_BC(ld4(VP[12]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(VP[kVpAcc], r_); }  // 003618d0 vadday.x ACC,vf12,vf12
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[11])); const I4 b_ = cop4(VUN_BC(ld4(VP[12]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(VP[12], r_); }  // 003618d4 vmaddz.x vf12,vf11,vf12
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[9])); const I4 b_ = cop4(VUN_BC(ld4(VP[12]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vsub(a_, b_)); }  // 003618d8 vsubx.y vf0,vf9,vf12
    VS;  // 003618dc vnop 
    VS;  // 003618e0 vnop 
    VS;  // 003618e4 vnop 
    VS;  // 003618e8 vnop 
    rc::cop2(c, 0x48448800u);  // 003618ec cfc2 a0,vc1
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[12])); const I4 b_ = cop4(VUN_BC(ld4(VP[9]), 2)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(VP[12], r_); }  // 003618f0 vmulz.x vf12,vf12,vf9
    I_ANDI(c, 4, 4, 0x40u);  // 003618f4 andi a0,a0,0x40
    br = B_NE(c, 4, 0);  // 003618f8 bne a0,zero,0x00361a28 /003618fc vsubx.w vf12,vf0,vf12
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[0])); const I4 b_ = cop4(VUN_BC(ld4(VP[12]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vsub(a_, b_)); st4m<8>(VP[12], r_); }
    if (br) { goto L_00361a28; }
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[0])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[5], r_); }  // 00361900 vmulx.xyzw vf5,vf0,vf0
    I_SRL(c, 7, 7, 9);  // 00361904 srl a3,a3,0x9
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[0])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[6], r_); }  // 00361908 vmulx.xyzw vf6,vf0,vf0
    I_ANDI(c, 7, 7, 0x1ffu);  // 0036190c andi a3,a3,0x1ff
    { VUState& s = VS; const uint32_t f[4] = {VP[0].u[0], VP[0].u[1], VP[0].u[2], VP[0].u[3]}; VP[7].u[0] = f[1]; VP[7].u[1] = f[2]; VP[7].u[2] = f[3]; VP[7].u[3] = f[0]; }  // 00361910 vmr32.xyzw vf7,vf0
    I_SLL(c, 2, 7, 6);  // 00361914 sll v0,a3,0x6
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[5])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(VP[5], r_); }  // 00361918 vaddw.x vf5,vf5,vf0
    I_SLL(c, 4, 7, 1);  // 0036191c sll a0,a3,0x1
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[6])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(a_, b_)); st4m<2>(VP[6], r_); }  // 00361920 vaddw.y vf6,vf6,vf0
    I_ADDU(c, 2, 2, 4);  // 00361924 addu v0,v0,a0
    I_ADDU(c, 2, 2, 7);  // 00361928 addu v0,v0,a3
    I_SLL(c, 3, 7, 7);  // 0036192c sll v1,a3,0x7
    I_SLL(c, 4, 7, 2);  // 00361930 sll a0,a3,0x2
    I_SUBU(c, 3, 3, 4);  // 00361934 subu v1,v1,a0
    I_SUBU(c, 3, 3, 7);  // 00361938 subu v1,v1,a3
    I_ADDU(c, 2, 2, 5);  // 0036193c addu v0,v0,a1
    br = B_EQ(c, 1, 0);  // 00361940 beq at,zero,0x00361950 /00361944 addu v1,v1,a1
    I_ADDU(c, 3, 3, 5);
    if (br) { goto L_00361950; }
    ;  // 00361948 nop 
    I_ADDU(c, 3, 3, 5);  // 0036194c addu v1,v1,a1
L_00361950:;
    I_ANDI(c, 4, 2, 0xffu);  // 00361950 andi a0,v0,0xff
    I_ADDU(c, 4, 4, 6);  // 00361954 addu a0,a0,a2
    I_LB(c, 4, 4, 0);  // 00361958 lb a0,0x0(a0)
    I_SLL(c, 4, 4, 5);  // 0036195c sll a0,a0,0x5
    { VUState& s = VS; const u128 g = c.gpr[4]; VP[10].u[0] = static_cast<uint32_t>(g.lo); VP[10].u[1] = static_cast<uint32_t>(g.lo >> 32); VP[10].u[2] = static_cast<uint32_t>(g.hi); VP[10].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00361960 qmtc2 a0,vf10
    { VUState& s = VS; using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(VP[10].u[0])) * (1.0f / 4096.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(VP[10].u[1])) * (1.0f / 4096.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(VP[10].u[2])) * (1.0f / 4096.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(VP[10].u[3])) * (1.0f / 4096.0f)); VP[10].u[0] = r0; VP[10].u[1] = r1; VP[10].u[2] = r2; VP[10].u[3] = r3; }  // 00361964 vitof12.xyzw vf10,vf10
    I_SRL(c, 4, 2, 1);  // 00361968 srl a0,v0,0x1
    I_ANDI(c, 4, 4, 0xffu);  // 0036196c andi a0,a0,0xff
    I_ADDU(c, 4, 4, 6);  // 00361970 addu a0,a0,a2
    I_LB(c, 4, 4, 0);  // 00361974 lb a0,0x0(a0)
    I_SLL(c, 4, 4, 5);  // 00361978 sll a0,a0,0x5
    { VUState& s = VS; const u128 g = c.gpr[4]; VP[11].u[0] = static_cast<uint32_t>(g.lo); VP[11].u[1] = static_cast<uint32_t>(g.lo >> 32); VP[11].u[2] = static_cast<uint32_t>(g.hi); VP[11].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0036197c qmtc2 a0,vf11
    { VUState& s = VS; using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(VP[11].u[0])) * (1.0f / 4096.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(VP[11].u[1])) * (1.0f / 4096.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(VP[11].u[2])) * (1.0f / 4096.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(VP[11].u[3])) * (1.0f / 4096.0f)); VP[11].u[0] = r0; VP[11].u[1] = r1; VP[11].u[2] = r2; VP[11].u[3] = r3; }  // 00361980 vitof12.xyzw vf11,vf11
    ;  // 00361984 nop 
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[10])); const I4 b_ = cop4(ld4(VP[11])); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(VP[7], r_); }  // 00361988 vmul.x vf7,vf10,vf11
    I_ADDIU(c, 4, 3, 64);  // 0036198c addiu a0,v1,0x40
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[0])); const I4 b_ = cop4(VUN_BC(ld4(VP[9]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vsub(a_, b_)); st4m<8>(VP[7], r_); }  // 00361990 vsubx.w vf7,vf0,vf9
    I_ANDI(c, 4, 4, 0xffu);  // 00361994 andi a0,a0,0xff
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[7])); const I4 b_ = cop4(VUN_BC(ld4(VP[9]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(VP[7], r_); }  // 00361998 vmulx.x vf7,vf7,vf9
    I_ADDU(c, 4, 4, 6);  // 0036199c addu a0,a0,a2
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[7])); const I4 b_ = cop4(VUN_BC(ld4(VP[7]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(VP[7], r_); }  // 003619a0 vaddw.x vf7,vf7,vf7
    I_LB(c, 4, 4, 0);  // 003619a4 lb a0,0x0(a0)
    I_SLL(c, 4, 4, 5);  // 003619a8 sll a0,a0,0x5
    { VUState& s = VS; const u128 g = c.gpr[4]; VP[10].u[0] = static_cast<uint32_t>(g.lo); VP[10].u[1] = static_cast<uint32_t>(g.lo >> 32); VP[10].u[2] = static_cast<uint32_t>(g.hi); VP[10].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 003619ac qmtc2 a0,vf10
    { VUState& s = VS; using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(VP[10].u[0])) * (1.0f / 4096.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(VP[10].u[1])) * (1.0f / 4096.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(VP[10].u[2])) * (1.0f / 4096.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(VP[10].u[3])) * (1.0f / 4096.0f)); VP[10].u[0] = r0; VP[10].u[1] = r1; VP[10].u[2] = r2; VP[10].u[3] = r3; }  // 003619b0 vitof12.xyzw vf10,vf10
    I_SRL(c, 4, 3, 1);  // 003619b4 srl a0,v1,0x1
    I_ANDI(c, 4, 4, 0xffu);  // 003619b8 andi a0,a0,0xff
    I_ADDU(c, 4, 4, 6);  // 003619bc addu a0,a0,a2
    I_LB(c, 4, 4, 0);  // 003619c0 lb a0,0x0(a0)
    I_SLL(c, 4, 4, 5);  // 003619c4 sll a0,a0,0x5
    { VUState& s = VS; const u128 g = c.gpr[4]; VP[11].u[0] = static_cast<uint32_t>(g.lo); VP[11].u[1] = static_cast<uint32_t>(g.lo >> 32); VP[11].u[2] = static_cast<uint32_t>(g.hi); VP[11].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 003619c8 qmtc2 a0,vf11
    { VUState& s = VS; using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(VP[11].u[0])) * (1.0f / 4096.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(VP[11].u[1])) * (1.0f / 4096.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(VP[11].u[2])) * (1.0f / 4096.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(VP[11].u[3])) * (1.0f / 4096.0f)); VP[11].u[0] = r0; VP[11].u[1] = r1; VP[11].u[2] = r2; VP[11].u[3] = r3; }  // 003619cc vitof12.xyzw vf11,vf11
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[7])); const I4 b_ = cop4(VUN_BC(ld4(VP[8]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(VP[7], r_); }  // 003619d0 vmulx.x vf7,vf7,vf8
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[10])); const I4 b_ = cop4(VUN_BC(ld4(VP[8]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(VP[kVpAcc], r_); }  // 003619d4 vmulay.x ACC,vf10,vf8
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[7])); const I4 b_ = cop4(VUN_BC(ld4(VP[8]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(VP[10], r_); }  // 003619d8 vmaddz.x vf10,vf7,vf8
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[10])); const I4 b_ = cop4(VUN_BC(ld4(VP[12]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(VP[10], r_); }  // 003619dc vmulw.x vf10,vf10,vf12
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[11])); const I4 b_ = cop4(VUN_BC(ld4(VP[8]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(VP[kVpAcc], r_); }  // 003619e0 vmulay.x ACC,vf11,vf8
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[7])); const I4 b_ = cop4(VUN_BC(ld4(VP[8]), 3)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(VP[11], r_); }  // 003619e4 vmaddw.x vf11,vf7,vf8
    br = B_NE(c, 1, 0);  // 003619e8 bne at,zero,0x003619f8 /003619ec vmulw.x vf11,vf11,vf12
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[11])); const I4 b_ = cop4(VUN_BC(ld4(VP[12]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(VP[11], r_); }
    if (br) { goto L_003619f8; }
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[10])); const I4 b_ = cop4(VUN_BC(ld4(VP[9]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(VP[10], r_); }  // 003619f0 vmulw.x vf10,vf10,vf9
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[11])); const I4 b_ = cop4(VUN_BC(ld4(VP[9]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(VP[11], r_); }  // 003619f4 vmulw.x vf11,vf11,vf9
L_003619f8:;
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[0])); const I4 b_ = cop4(VUN_BC(ld4(VP[10]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(VP[7], r_); }  // 003619f8 vaddx.x vf7,vf0,vf10
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[0])); const I4 b_ = cop4(VUN_BC(ld4(VP[11]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(a_, b_)); st4m<2>(VP[7], r_); }  // 003619fc vaddx.y vf7,vf0,vf11
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[5])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(VP[kVpAcc], r_); }  // 00361a00 vmulax.xyz ACC,vf5,vf1
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[6])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(VP[kVpAcc], r_); }  // 00361a04 vmadday.xyz ACC,vf6,vf1
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[7])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(VP[1], r_); }  // 00361a08 vmaddz.xyz vf1,vf7,vf1
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[5])); const I4 b_ = cop4(VUN_BC(ld4(VP[2]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(VP[kVpAcc], r_); }  // 00361a0c vmulax.xyz ACC,vf5,vf2
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[6])); const I4 b_ = cop4(VUN_BC(ld4(VP[2]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(VP[kVpAcc], r_); }  // 00361a10 vmadday.xyz ACC,vf6,vf2
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[7])); const I4 b_ = cop4(VUN_BC(ld4(VP[2]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(VP[2], r_); }  // 00361a14 vmaddz.xyz vf2,vf7,vf2
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[5])); const I4 b_ = cop4(VUN_BC(ld4(VP[3]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(VP[kVpAcc], r_); }  // 00361a18 vmulax.xyz ACC,vf5,vf3
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[6])); const I4 b_ = cop4(VUN_BC(ld4(VP[3]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(VP[kVpAcc], r_); }  // 00361a1c vmadday.xyz ACC,vf6,vf3
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[7])); const I4 b_ = cop4(VUN_BC(ld4(VP[3]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(VP[3], r_); }  // 00361a20 vmaddz.xyz vf3,vf7,vf3
    ;  // 00361a24 nop 
L_00361a28:;
    vp_lqc2(c, VP, 12, 31, 15920);  // 00361a28 lqc2 vf12,0x3e30(ra)
    ;  // 00361a2c nop 
    ;  // 00361a30 j 0x003617b0 /00361a34 nop
    goto L_003617b0;
L_00361a38:;
    I_SRL(c, 5, 5, 7);  // 00361a38 srl a1,a1,0x7
    I_SB(c, 6, 22, 31);  // 00361a3c sb a2,0x1f(s6)
    I_SLTI(c, 5, 5, 1);  // 00361a40 slti a1,a1,0x1
    I_SLL(c, 6, 6, 1);  // 00361a44 sll a2,a2,0x1
    I_LW(c, 1, 31, 16272);  // 00361a48 lw at,0x3f90(ra)
    I_ADD(c, 6, 6, 16);  // 00361a4c add a2,a2,s0
    I_LHU(c, 6, 6, 36);  // 00361a50 lhu a2,0x24(a2)
    I_SLL(c, 5, 5, 15);  // 00361a54 sll a1,a1,0xf
    I_ADDI(c, 2, 31, 8190);  // 00361a58 addi v0,ra,0x1ffe
    I_OR(c, 5, 5, 25);  // 00361a5c or a1,a1,t9
    br = B_EQ(c, 1, 2);  // 00361a60 beq at,v0,0x00361780 /00361a64 sh a2,0x16(s6)
    I_SH(c, 6, 22, 22);
    if (br) { goto L_00361780; }
    I_SH(c, 5, 1, 0);  // 00361a68 sh a1,0x0(at)
    I_ADDI(c, 2, 1, 2);  // 00361a6c addi v0,at,0x2
    I_SW(c, 2, 31, 16272);  // 00361a70 j 0x00361780 /00361a74 sw v0,0x3f90(ra)
    goto L_00361780;
L_00361a78:;
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[1])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[9], r_); }  // 00361a78 vmulw.xyzw vf9,vf1,vf0
    ;  // 00361a7c nop 
    vp_lqc2(c, VP, 4, 15, 48);  // 00361a80 lqc2 vf4,0x30(t7)
    vp_lqc2(c, VP, 1, 15, 0);  // 00361a84 lqc2 vf1,0x0(t7)
    vp_lqc2(c, VP, 2, 15, 16);  // 00361a88 lqc2 vf2,0x10(t7)
    vp_lqc2(c, VP, 3, 15, 32);  // 00361a8c lqc2 vf3,0x20(t7)
    vp_lqc2(c, VP, 5, 16, 128);  // 00361a90 lqc2 vf5,0x80(s0)
    vp_lqc2(c, VP, 6, 16, 144);  // 00361a94 lqc2 vf6,0x90(s0)
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[1])); const I4 b_ = cop4(VUN_BC(ld4(VP[4]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(VP[1], r_); }  // 00361a98 vmulw.xyz vf1,vf1,vf4
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[2])); const I4 b_ = cop4(VUN_BC(ld4(VP[4]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(VP[2], r_); }  // 00361a9c vmulw.xyz vf2,vf2,vf4
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[3])); const I4 b_ = cop4(VUN_BC(ld4(VP[4]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(VP[3], r_); }  // 00361aa0 vmulw.xyz vf3,vf3,vf4
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[4])); const I4 b_ = cop4(ld4(VP[24])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(VP[4], r_); }  // 00361aa4 vsub.xyz vf4,vf4,vf24
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[12])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[kVpAcc], r_); }  // 00361aa8 vmulax.xyzw ACC,vf12,vf1
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[13])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 00361aac vmadday.xyzw ACC,vf13,vf1
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[14])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[1], r_); }  // 00361ab0 vmaddz.xyzw vf1,vf14,vf1
    ;  // 00361ab4 nop 
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[4])); const I4 b_ = cop4(VUN_BC(ld4(VP[24]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(VP[4], r_); }  // 00361ab8 vmulw.xyz vf4,vf4,vf24
    ;  // 00361abc nop 
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[12])); const I4 b_ = cop4(VUN_BC(ld4(VP[2]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[kVpAcc], r_); }  // 00361ac0 vmulax.xyzw ACC,vf12,vf2
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[13])); const I4 b_ = cop4(VUN_BC(ld4(VP[2]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 00361ac4 vmadday.xyzw ACC,vf13,vf2
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[14])); const I4 b_ = cop4(VUN_BC(ld4(VP[2]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[2], r_); }  // 00361ac8 vmaddz.xyzw vf2,vf14,vf2
    vp_lqc2(c, VP, 7, 16, 160);  // 00361acc lqc2 vf7,0xa0(s0)
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[12])); const I4 b_ = cop4(VUN_BC(ld4(VP[3]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[kVpAcc], r_); }  // 00361ad0 vmulax.xyzw ACC,vf12,vf3
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[13])); const I4 b_ = cop4(VUN_BC(ld4(VP[3]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 00361ad4 vmadday.xyzw ACC,vf13,vf3
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[14])); const I4 b_ = cop4(VUN_BC(ld4(VP[3]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[3], r_); }  // 00361ad8 vmaddz.xyzw vf3,vf14,vf3
    vp_lqc2(c, VP, 8, 16, 176);  // 00361adc lqc2 vf8,0xb0(s0)
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[12])); const I4 b_ = cop4(VUN_BC(ld4(VP[4]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[kVpAcc], r_); }  // 00361ae0 vmulax.xyzw ACC,vf12,vf4
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[13])); const I4 b_ = cop4(VUN_BC(ld4(VP[4]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 00361ae4 vmadday.xyzw ACC,vf13,vf4
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[14])); const I4 b_ = cop4(VUN_BC(ld4(VP[4]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 00361ae8 vmaddaz.xyzw ACC,vf14,vf4
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[15])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 3)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[4], r_); }  // 00361aec vmaddw.xyzw vf4,vf15,vf0
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[1])); const I4 b_ = cop4(VUN_BC(ld4(VP[5]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[kVpAcc], r_); }  // 00361af0 vmulax.xyzw ACC,vf1,vf5
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[2])); const I4 b_ = cop4(VUN_BC(ld4(VP[5]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 00361af4 vmadday.xyzw ACC,vf2,vf5
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[3])); const I4 b_ = cop4(VUN_BC(ld4(VP[5]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 00361af8 vmaddaz.xyzw ACC,vf3,vf5
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[4])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 3)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[5], r_); }  // 00361afc vmaddw.xyzw vf5,vf4,vf0
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[1])); const I4 b_ = cop4(VUN_BC(ld4(VP[6]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[kVpAcc], r_); }  // 00361b00 vmulax.xyzw ACC,vf1,vf6
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[2])); const I4 b_ = cop4(VUN_BC(ld4(VP[6]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 00361b04 vmadday.xyzw ACC,vf2,vf6
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[3])); const I4 b_ = cop4(VUN_BC(ld4(VP[6]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 00361b08 vmaddaz.xyzw ACC,vf3,vf6
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[4])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 3)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[6], r_); }  // 00361b0c vmaddw.xyzw vf6,vf4,vf0
    { VUState& s = VS; using namespace vun; clip(s, VP[5].u[0], VP[5].u[1], VP[5].u[2], VP[5].u[3]); }  // 00361b10 vclipw.xyz vf5,vf5
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[1])); const I4 b_ = cop4(VUN_BC(ld4(VP[7]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[kVpAcc], r_); }  // 00361b14 vmulax.xyzw ACC,vf1,vf7
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[2])); const I4 b_ = cop4(VUN_BC(ld4(VP[7]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 00361b18 vmadday.xyzw ACC,vf2,vf7
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[3])); const I4 b_ = cop4(VUN_BC(ld4(VP[7]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 00361b1c vmaddaz.xyzw ACC,vf3,vf7
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[4])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 3)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[7], r_); }  // 00361b20 vmaddw.xyzw vf7,vf4,vf0
    { VUState& s = VS; using namespace vun; clip(s, VP[6].u[0], VP[6].u[1], VP[6].u[2], VP[6].u[3]); }  // 00361b24 vclipw.xyz vf6,vf6
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[1])); const I4 b_ = cop4(VUN_BC(ld4(VP[8]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[kVpAcc], r_); }  // 00361b28 vmulax.xyzw ACC,vf1,vf8
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[2])); const I4 b_ = cop4(VUN_BC(ld4(VP[8]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 00361b2c vmadday.xyzw ACC,vf2,vf8
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[3])); const I4 b_ = cop4(VUN_BC(ld4(VP[8]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 00361b30 vmaddaz.xyzw ACC,vf3,vf8
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[4])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 3)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[8], r_); }  // 00361b34 vmaddw.xyzw vf8,vf4,vf0
    { VUState& s = VS; using namespace vun; clip(s, VP[7].u[0], VP[7].u[1], VP[7].u[2], VP[7].u[3]); }  // 00361b38 vclipw.xyz vf7,vf7
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[5])); const I4 b_ = cop4(ld4(VP[21])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(VP[5], r_); }  // 00361b3c vmul.xy vf5,vf5,vf21
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[6])); const I4 b_ = cop4(ld4(VP[21])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(VP[6], r_); }  // 00361b40 vmul.xy vf6,vf6,vf21
    { VUState& s = VS; using namespace vun; clip(s, VP[8].u[0], VP[8].u[1], VP[8].u[2], VP[8].u[3]); }  // 00361b44 vclipw.xyz vf8,vf8
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[7])); const I4 b_ = cop4(ld4(VP[21])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(VP[7], r_); }  // 00361b48 vmul.xy vf7,vf7,vf21
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[8])); const I4 b_ = cop4(ld4(VP[21])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(VP[8], r_); }  // 00361b4c vmul.xy vf8,vf8,vf21
    vp_lqc2(c, VP, 10, 16, 192);  // 00361b50 lqc2 vf10,0xc0(s0)
    vp_lqc2(c, VP, 11, 16, 208);  // 00361b54 lqc2 vf11,0xd0(s0)
    rc::cop2(c, 0x48419000u);  // 00361b58 cfc2 at,vc2
    { VUState& s = VS; using namespace vun; clip(s, VP[5].u[0], VP[5].u[1], VP[5].u[2], VP[5].u[3]); }  // 00361b5c vclipw.xyz vf5,vf5
    { VUState& s = VS; using namespace vun; clip(s, VP[6].u[0], VP[6].u[1], VP[6].u[2], VP[6].u[3]); }  // 00361b60 vclipw.xyz vf6,vf6
    { VUState& s = VS; using namespace vun; clip(s, VP[7].u[0], VP[7].u[1], VP[7].u[2], VP[7].u[3]); }  // 00361b64 vclipw.xyz vf7,vf7
    { VUState& s = VS; using namespace vun; clip(s, VP[8].u[0], VP[8].u[1], VP[8].u[2], VP[8].u[3]); }  // 00361b68 vclipw.xyz vf8,vf8
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[1])); const I4 b_ = cop4(VUN_BC(ld4(VP[10]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[kVpAcc], r_); }  // 00361b6c vmulax.xyzw ACC,vf1,vf10
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[2])); const I4 b_ = cop4(VUN_BC(ld4(VP[10]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 00361b70 vmadday.xyzw ACC,vf2,vf10
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[3])); const I4 b_ = cop4(VUN_BC(ld4(VP[10]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 00361b74 vmaddaz.xyzw ACC,vf3,vf10
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[4])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 3)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[5], r_); }  // 00361b78 vmaddw.xyzw vf5,vf4,vf0
    rc::cop2(c, 0x48439000u);  // 00361b7c cfc2 v1,vc2
    vp_lqc2(c, VP, 7, 16, 224);  // 00361b80 lqc2 vf7,0xe0(s0)
    vp_lqc2(c, VP, 8, 16, 240);  // 00361b84 lqc2 vf8,0xf0(s0)
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[1])); const I4 b_ = cop4(VUN_BC(ld4(VP[11]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[kVpAcc], r_); }  // 00361b88 vmulax.xyzw ACC,vf1,vf11
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[2])); const I4 b_ = cop4(VUN_BC(ld4(VP[11]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 00361b8c vmadday.xyzw ACC,vf2,vf11
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[3])); const I4 b_ = cop4(VUN_BC(ld4(VP[11]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 00361b90 vmaddaz.xyzw ACC,vf3,vf11
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[4])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 3)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[6], r_); }  // 00361b94 vmaddw.xyzw vf6,vf4,vf0
    { VUState& s = VS; using namespace vun; clip(s, VP[5].u[0], VP[5].u[1], VP[5].u[2], VP[5].u[3]); }  // 00361b98 vclipw.xyz vf5,vf5
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[1])); const I4 b_ = cop4(VUN_BC(ld4(VP[7]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[kVpAcc], r_); }  // 00361b9c vmulax.xyzw ACC,vf1,vf7
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[2])); const I4 b_ = cop4(VUN_BC(ld4(VP[7]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 00361ba0 vmadday.xyzw ACC,vf2,vf7
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[3])); const I4 b_ = cop4(VUN_BC(ld4(VP[7]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 00361ba4 vmaddaz.xyzw ACC,vf3,vf7
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[4])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 3)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[7], r_); }  // 00361ba8 vmaddw.xyzw vf7,vf4,vf0
    { VUState& s = VS; using namespace vun; clip(s, VP[6].u[0], VP[6].u[1], VP[6].u[2], VP[6].u[3]); }  // 00361bac vclipw.xyz vf6,vf6
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[1])); const I4 b_ = cop4(VUN_BC(ld4(VP[8]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[kVpAcc], r_); }  // 00361bb0 vmulax.xyzw ACC,vf1,vf8
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[2])); const I4 b_ = cop4(VUN_BC(ld4(VP[8]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 00361bb4 vmadday.xyzw ACC,vf2,vf8
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[3])); const I4 b_ = cop4(VUN_BC(ld4(VP[8]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 00361bb8 vmaddaz.xyzw ACC,vf3,vf8
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[4])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 3)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[8], r_); }  // 00361bbc vmaddw.xyzw vf8,vf4,vf0
    { VUState& s = VS; using namespace vun; clip(s, VP[7].u[0], VP[7].u[1], VP[7].u[2], VP[7].u[3]); }  // 00361bc0 vclipw.xyz vf7,vf7
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[5])); const I4 b_ = cop4(ld4(VP[21])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(VP[5], r_); }  // 00361bc4 vmul.xy vf5,vf5,vf21
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[6])); const I4 b_ = cop4(ld4(VP[21])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(VP[6], r_); }  // 00361bc8 vmul.xy vf6,vf6,vf21
    { VUState& s = VS; using namespace vun; clip(s, VP[8].u[0], VP[8].u[1], VP[8].u[2], VP[8].u[3]); }  // 00361bcc vclipw.xyz vf8,vf8
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[7])); const I4 b_ = cop4(ld4(VP[21])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(VP[7], r_); }  // 00361bd0 vmul.xy vf7,vf7,vf21
    I_SRL(c, 5, 1, 6);  // 00361bd4 srl a1,at,0x6
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[8])); const I4 b_ = cop4(ld4(VP[21])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(VP[8], r_); }  // 00361bd8 vmul.xy vf8,vf8,vf21
    I_SRL(c, 6, 1, 12);  // 00361bdc srl a2,at,0xc
    I_SRL(c, 7, 1, 18);  // 00361be0 srl a3,at,0x12
    I_AND(c, 1, 1, 5);  // 00361be4 and at,at,a1
    I_AND(c, 6, 6, 7);  // 00361be8 and a2,a2,a3
    ;  // 00361bec nop 
    rc::cop2(c, 0x48429000u);  // 00361bf0 cfc2 v0,vc2
    I_AND(c, 1, 1, 6);  // 00361bf4 and at,at,a2
    { VUState& s = VS; using namespace vun; clip(s, VP[5].u[0], VP[5].u[1], VP[5].u[2], VP[5].u[3]); }  // 00361bf8 vclipw.xyz vf5,vf5
    ;  // 00361bfc nop 
    { VUState& s = VS; using namespace vun; clip(s, VP[6].u[0], VP[6].u[1], VP[6].u[2], VP[6].u[3]); }  // 00361c00 vclipw.xyz vf6,vf6
    I_SRL(c, 5, 2, 6);  // 00361c04 srl a1,v0,0x6
    { VUState& s = VS; using namespace vun; clip(s, VP[7].u[0], VP[7].u[1], VP[7].u[2], VP[7].u[3]); }  // 00361c08 vclipw.xyz vf7,vf7
    I_SRL(c, 6, 2, 12);  // 00361c0c srl a2,v0,0xc
    { VUState& s = VS; using namespace vun; clip(s, VP[8].u[0], VP[8].u[1], VP[8].u[2], VP[8].u[3]); }  // 00361c10 vclipw.xyz vf8,vf8
    I_SRL(c, 7, 2, 18);  // 00361c14 srl a3,v0,0x12
    I_AND(c, 2, 2, 5);  // 00361c18 and v0,v0,a1
    I_AND(c, 6, 6, 7);  // 00361c1c and a2,a2,a3
    I_AND(c, 2, 2, 6);  // 00361c20 and v0,v0,a2
    ;  // 00361c24 nop 
    I_AND(c, 1, 1, 2);  // 00361c28 and at,at,v0
    ;  // 00361c2c nop 
    I_ANDI(c, 1, 1, 0x3fu);  // 00361c30 andi at,at,0x3f
    ;  // 00361c34 nop 
    br = B_NE(c, 1, 0);  // 00361c38 bne at,zero,0x003614a0 /00361c3c cfc2 a0,vc2
    { vp_store(VS, VP); rc::cop2(c, 0x48449000u); vp_load(VS, VP); }
    if (br) { goto L_003614a0; }
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[9])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[1], r_); }  // 00361c40 vmulw.xyzw vf1,vf9,vf0
    I_OR(c, 3, 3, 4);  // 00361c44 or v1,v1,a0
    I_SLTI(c, 14, 3, 1);  // 00361c48 j 0x003615b8 /00361c4c slti t6,v1,0x1
    // Keep Chain B independent, but preserve the game's cull decision: any non-zero
    // clip flag (including top/bottom and left/right only) belongs to list B so its
    // clip-space program handles the boundary. The MRP must not promote side-only
    // cases to Chain A. Retain only the bounded-list fallback to avoid writing past
    // Chain B's 64-entry scratchpad list.
    if (mrp::world_native_on() && mrp::world_state_check() == 0 && mrp::world_sides_on() &&
        rd<uint32_t>(0x70003f98u) == 0x70003c00u)
        c.set32(14, 1);
    goto L_003615b8;
L_00361c50:;
    I_LW(c, 18, 18, 4);  // 00361c50 lw s2,0x4(s2)
    I_ADDI(c, 21, 21, -8);  // 00361c54 addi s5,s5,-0x8
    I_LW(c, 3, 16, 0);  // 00361c58 lw v1,0x0(s0)
    ;  // 00361c5c nop 
    I_LBU(c, 4, 16, 12);  // 00361c60 lbu a0,0xc(s0)
    ;  // 00361c64 nop 
    vp_sqc2(c, VP, 3, 29, 80);  // 00361c68 j 0x00361cc8 /00361c6c sqc2 vf3,0x50(sp)
    goto L_00361cc8;
L_00361c70:;
    I_LW(c, 18, 18, 4);  // 00361c70 lw s2,0x4(s2)
    I_ADDI(c, 21, 21, -8);  // 00361c74 addi s5,s5,-0x8
    I_LW(c, 3, 16, 0);  // 00361c78 lw v1,0x0(s0)
    ;  // 00361c7c nop 
    I_LBU(c, 4, 16, 12);  // 00361c80 lbu a0,0xc(s0)
    ;  // 00361c84 nop 
    vp_sqc2(c, VP, 3, 29, 64);  // 00361c88 j 0x00361cc8 /00361c8c sqc2 vf3,0x40(sp)
    goto L_00361cc8;
L_00361c90:;
    I_LW(c, 19, 19, 4);  // 00361c90 lw s3,0x4(s3)
    I_ADDI(c, 21, 21, -8);  // 00361c94 addi s5,s5,-0x8
    I_LW(c, 3, 16, 4);  // 00361c98 lw v1,0x4(s0)
    ;  // 00361c9c nop 
    I_LBU(c, 4, 16, 13);  // 00361ca0 lbu a0,0xd(s0)
    ;  // 00361ca4 nop 
    vp_sqc2(c, VP, 3, 29, 64);  // 00361ca8 j 0x00361cc8 /00361cac sqc2 vf3,0x40(sp)
    goto L_00361cc8;
L_00361cb0:;
    I_LW(c, 20, 20, 4);  // 00361cb0 lw s4,0x4(s4)
    I_ADDI(c, 21, 21, -8);  // 00361cb4 addi s5,s5,-0x8
    I_LW(c, 3, 16, 8);  // 00361cb8 lw v1,0x8(s0)
    ;  // 00361cbc nop 
    I_LBU(c, 4, 16, 14);  // 00361cc0 lbu a0,0xe(s0)
    ;  // 00361cc4 nop 
L_00361cc8:;
    I_LW(c, 1, 31, 16280);  // 00361cc8 lw at,0x3f98(ra)
    I_ADDI(c, 2, 31, 15360);  // 00361ccc addi v0,ra,0x3c00
    br = B_EQ(c, 1, 2);  // 00361cd0 beq at,v0,0x00361778 /00361cd4 lw v0,0x1c(s0)
    if (br) ++g_tie_dropped[2];  // (host: the full list, counted)
    I_LW(c, 2, 16, 28);
    if (br) { goto L_00361778; }
    I_SW(c, 3, 1, 8);  // 00361cd8 sw v1,0x8(at)
    I_ADDI(c, 11, 11, 1);  // 00361cdc addi t3,t3,0x1
    I_SW(c, 4, 1, 12);  // 00361ce0 sw a0,0xc(at)
    ;  // 00361ce4 nop 
    I_LW(c, 3, 21, 0);  // 00361ce8 lw v1,0x0(s5)
    ;  // 00361cec nop 
    I_SW(c, 2, 1, 4);  // 00361cf0 sw v0,0x4(at)
    ;  // 00361cf4 nop 
    I_SW(c, 3, 1, 0);  // 00361cf8 sw v1,0x0(at)
    I_ADDI(c, 1, 1, 16);  // 00361cfc addi at,at,0x10
    I_SW(c, 1, 31, 16280);  // 00361d00 j 0x00361778 /00361d04 sw at,0x3f98(ra)
    goto L_00361778;
L_00361d08:;
    vp_lqc2(c, VP, 5, 31, 16192);  // 00361d08 lqc2 vf5,0x3f40(ra)
    vp_lqc2(c, VP, 6, 31, 16208);  // 00361d0c lqc2 vf6,0x3f50(ra)
    vp_lqc2(c, VP, 7, 31, 16224);  // 00361d10 lqc2 vf7,0x3f60(ra)
    vp_lqc2(c, VP, 8, 31, 16240);  // 00361d14 lqc2 vf8,0x3f70(ra)
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[5])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[kVpAcc], r_); }  // 00361d18 vmulax.xyzw ACC,vf5,vf1
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[6])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 00361d1c vmadday.xyzw ACC,vf6,vf1
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[7])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[1], r_); }  // 00361d20 vmaddz.xyzw vf1,vf7,vf1
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[4])); const I4 b_ = cop4(VUN_BC(ld4(VP[24]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(VP[4], r_); }  // 00361d24 vmulw.xyz vf4,vf4,vf24
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[5])); const I4 b_ = cop4(VUN_BC(ld4(VP[2]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[kVpAcc], r_); }  // 00361d28 vmulax.xyzw ACC,vf5,vf2
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[6])); const I4 b_ = cop4(VUN_BC(ld4(VP[2]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 00361d2c vmadday.xyzw ACC,vf6,vf2
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[7])); const I4 b_ = cop4(VUN_BC(ld4(VP[2]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[2], r_); }  // 00361d30 vmaddz.xyzw vf2,vf7,vf2
    ;  // 00361d34 nop 
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[5])); const I4 b_ = cop4(VUN_BC(ld4(VP[3]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[kVpAcc], r_); }  // 00361d38 vmulax.xyzw ACC,vf5,vf3
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[6])); const I4 b_ = cop4(VUN_BC(ld4(VP[3]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 00361d3c vmadday.xyzw ACC,vf6,vf3
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[7])); const I4 b_ = cop4(VUN_BC(ld4(VP[3]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[3], r_); }  // 00361d40 vmaddz.xyzw vf3,vf7,vf3
    ;  // 00361d44 nop 
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[5])); const I4 b_ = cop4(VUN_BC(ld4(VP[4]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[kVpAcc], r_); }  // 00361d48 vmulax.xyzw ACC,vf5,vf4
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[6])); const I4 b_ = cop4(VUN_BC(ld4(VP[4]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 00361d4c vmadday.xyzw ACC,vf6,vf4
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[7])); const I4 b_ = cop4(VUN_BC(ld4(VP[4]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 00361d50 vmaddaz.xyzw ACC,vf7,vf4
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[8])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 3)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[4], r_); }  // 00361d54 vmaddw.xyzw vf4,vf8,vf0
    ;  // 00361d58 j 0x003617f8 /00361d5c nop
    goto L_003617f8;
L_00361d60:;
    { VUState& s = VS; using namespace vun; const uint32_t r0 = ftoi(VP[17].u[0], 1.0f); VP[17].u[0] = r0; }  // 00361d60 vftoi0.x vf17,vf17
    I_LW(c, 1, 31, 16284);  // 00361d64 lw at,0x3f9c(ra)
    I_LW(c, 2, 31, 16268);  // 00361d68 lw v0,0x3f8c(ra)
    I_ADDI(c, 3, 21, -4096);  // 00361d6c addi v1,s5,-0x1000
    I_LW(c, 4, 31, 16288);  // 00361d70 lw a0,0x3fa0(ra)
    I_ANDI(c, 3, 3, 0xfffu);  // 00361d74 andi v1,v1,0xfff
    I_SQ(c, 0, 1, 0);  // 00361d78 sq zero,0x0(at)
    I_ADDI(c, 5, 1, 16);  // 00361d7c addi a1,at,0x10
    I_SW(c, 5, 31, 16284);  // 00361d80 sw a1,0x3f9c(ra)
    ;  // 00361d84 nop 
    { const VUState& s = VS; c.gpr[5].lo = (static_cast<uint64_t>(VP[17].u[1]) << 32) | VP[17].u[0]; c.gpr[5].hi = (static_cast<uint64_t>(VP[17].u[3]) << 32) | VP[17].u[2]; }  // 00361d88 qmfc2 a1,vf17
    ;  // 00361d8c nop 
    I_SW(c, 5, 4, 0);  // 00361d90 sw a1,0x0(a0)
    I_ADDI(c, 4, 4, 4);  // 00361d94 addi a0,a0,0x4
    I_SW(c, 4, 31, 16288);  // 00361d98 sw a0,0x3fa0(ra)
    I_ADDI(c, 5, 2, -8192);  // 00361d9c addi a1,v0,-0x2000
    br = B_EQ(c, 3, 0);  // 00361da0 beq v1,zero,0x00361430 /00361da4 sw s0,0x0(at)
    I_SW(c, 16, 1, 0);
    if (br) { goto L_00361430; }
    I_ANDI(c, 5, 5, 0xfffu);  // 00361da8 andi a1,a1,0xfff
    I_SB(c, 11, 1, 15);  // 00361dac sb t3,0xf(at)
    I_SH(c, 5, 1, 8);  // 00361db0 sh a1,0x8(at)
    ;  // 00361db4 nop 
    br = B_EQ(c, 18, 0);  // 00361db8 beq s2,zero,0x00361de8 /00361dbc move v1,zero
    I_DADDU(c, 3, 0, 0);
    if (br) { goto L_00361de8; }
L_00361dc0:;
    I_LW(c, 4, 18, 0);  // 00361dc0 lw a0,0x0(s2)
    ;  // 00361dc4 nop 
    I_LW(c, 18, 18, 4);  // 00361dc8 lw s2,0x4(s2)
    ;  // 00361dcc nop 
    I_SW(c, 4, 2, 0);  // 00361dd0 sw a0,0x0(v0)
    I_ADDI(c, 2, 2, 4);  // 00361dd4 addi v0,v0,0x4
    br = B_NE(c, 18, 0);  // 00361dd8 bne s2,zero,0x00361dc0 /00361ddc addi v1,v1,0x1
    I_ADDI(c, 3, 3, 1);
    if (br) { goto L_00361dc0; }
    I_SB(c, 3, 1, 12);  // 00361de0 sb v1,0xc(at)
    ;  // 00361de4 nop 
L_00361de8:;
    br = B_EQ(c, 19, 0);  // 00361de8 beq s3,zero,0x00361e18 /00361dec move v1,zero
    I_DADDU(c, 3, 0, 0);
    if (br) { goto L_00361e18; }
L_00361df0:;
    I_LW(c, 4, 19, 0);  // 00361df0 lw a0,0x0(s3)
    ;  // 00361df4 nop 
    I_LW(c, 19, 19, 4);  // 00361df8 lw s3,0x4(s3)
    ;  // 00361dfc nop 
    I_SW(c, 4, 2, 0);  // 00361e00 sw a0,0x0(v0)
    I_ADDI(c, 2, 2, 4);  // 00361e04 addi v0,v0,0x4
    br = B_NE(c, 19, 0);  // 00361e08 bne s3,zero,0x00361df0 /00361e0c addi v1,v1,0x1
    I_ADDI(c, 3, 3, 1);
    if (br) { goto L_00361df0; }
    I_SB(c, 3, 1, 13);  // 00361e10 sb v1,0xd(at)
    ;  // 00361e14 nop 
L_00361e18:;
    br = B_EQ(c, 20, 0);  // 00361e18 beq s4,zero,0x00361e48 /00361e1c move v1,zero
    I_DADDU(c, 3, 0, 0);
    if (br) { goto L_00361e48; }
L_00361e20:;
    I_LW(c, 4, 20, 0);  // 00361e20 lw a0,0x0(s4)
    ;  // 00361e24 nop 
    I_LW(c, 20, 20, 4);  // 00361e28 lw s4,0x4(s4)
    ;  // 00361e2c nop 
    I_SW(c, 4, 2, 0);  // 00361e30 sw a0,0x0(v0)
    I_ADDI(c, 2, 2, 4);  // 00361e34 addi v0,v0,0x4
    br = B_NE(c, 20, 0);  // 00361e38 bne s4,zero,0x00361e20 /00361e3c addi v1,v1,0x1
    I_ADDI(c, 3, 3, 1);
    if (br) { goto L_00361e20; }
    I_SB(c, 3, 1, 14);  // 00361e40 sb v1,0xe(at)
    ;  // 00361e44 nop 
L_00361e48:;
    I_SW(c, 2, 31, 16268);  // 00361e48 j 0x00361430 /00361e4c sw v0,0x3f8c(ra)
    goto L_00361430;
L_00361e50:;
    I_ADDI(c, 2, 31, 0);  // 00361e50 addi v0,ra,0x0
    I_LUI(c, 4, 0x1001u);  // 00361e54 lui a0,0x1001
    I_SUB(c, 1, 29, 2);  // 00361e58 sub at,sp,v0
    ;  // 00361e5c nop 
    I_SW(c, 2, 4, -12160);  // 00361e60 sw v0,-0x2f80(a0)
    I_SUB(c, 3, 30, 1);  // 00361e64 sub v1,s8,at
    I_SW(c, 3, 4, -12272);  // 00361e68 sw v1,-0x2ff0(a0)
    I_SRL(c, 3, 1, 4);  // 00361e6c srl v1,at,0x4
    br = B_EQ(c, 3, 0);  // 00361e70 beq v1,zero,0x00361e88 /00361e74 nop
    ;
    if (br) { goto L_00361e88; }
    I_SW(c, 3, 4, -12256);  // 00361e78 sw v1,-0x2fe0(a0)
    I_ORI(c, 3, 0, 0x100u);  // 00361e7c ori v1,zero,0x100
    setw(c, 31, F + 0xc90u);  // 00361e80 jal 0x00362048 /00361e84 sw v1,-0x3000(a0)
    I_SW(c, 3, 4, -12288);
    goto L_00362048;
L_00361e88:;
    I_ADDI(c, 1, 31, 14336);  // 00361e88 addi at,ra,0x3800
    I_LW(c, 2, 31, 16280);  // 00361e8c lw v0,0x3f98(ra)
    br = B_EQ(c, 1, 2);  // 00361e90 beq at,v0,0x00361ec0 /00361e94 lw v1,0x3f8c(ra)
    I_LW(c, 3, 31, 16268);
    if (br) { goto L_00361ec0; }
L_00361e98:;
    I_LW(c, 4, 1, 0);  // 00361e98 lw a0,0x0(at)
    ;  // 00361e9c nop 
    I_ADDI(c, 1, 1, 16);  // 00361ea0 addi at,at,0x10
    ;  // 00361ea4 nop 
    I_SW(c, 4, 3, 0);  // 00361ea8 sw a0,0x0(v1)
    ;  // 00361eac nop 
    br = B_NE(c, 1, 2);  // 00361eb0 bne at,v0,0x00361e98 /00361eb4 addi v1,v1,0x4
    I_ADDI(c, 3, 3, 4);
    if (br) { goto L_00361e98; }
    I_SW(c, 3, 31, 16268);  // 00361eb8 sw v1,0x3f8c(ra)
    ;  // 00361ebc nop 
L_00361ec0:;
    I_LW(c, 1, 31, 16292);  // 00361ec0 lw at,0x3fa4(ra)
    ;  // 00361ec4 nop 
    I_SQ(c, 0, 1, 0);  // 00361ec8 sq zero,0x0(at)
    I_LUI(c, 2, 0x2000u);  // 00361ecc lui v0,0x2000
    I_SW(c, 2, 1, 0);  // 00361ed0 sw v0,0x0(at)
    I_SW(c, 30, 1, 4);  // 00361ed4 sw s8,0x4(at)
    I_LW(c, 1, 31, 16284);  // 00361ed8 lw at,0x3f9c(ra)
    ;  // 00361edc nop 
    I_SQ(c, 0, 1, 0);  // 00361ee0 sq zero,0x0(at)
    ;  // 00361ee4 nop 
    I_SW(c, 30, 28, static_cast<int32_t>(G.packet_cursor - t.gp));  // 00361ee8 sw s8,0x3cd8(gp)
    ;  // 00361eec nop 
    I_LUI(c, 4, 0x1001u);  // 00361ef0 lui a0,0x1001
    I_ORI(c, 5, 0, 0x100u);  // 00361ef4 ori a1,zero,0x100
    I_LHU(c, 16, 31, 16268);  // 00361ef8 lhu s0,0x3f8c(ra)
    I_LHU(c, 17, 31, 16280);  // 00361efc lhu s1,0x3f98(ra)
    I_LHU(c, 18, 31, 16276);  // 00361f00 lhu s2,0x3f94(ra)
    I_LHU(c, 19, 31, 16272);  // 00361f04 lhu s3,0x3f90(ra)
    I_ADDI(c, 16, 16, -8192);  // 00361f08 addi s0,s0,-0x2000
    I_ADDI(c, 17, 17, -14336);  // 00361f0c addi s1,s1,-0x3800
    I_ADDI(c, 18, 18, -13312);  // 00361f10 addi s2,s2,-0x3400
    I_ADDI(c, 19, 19, -6144);  // 00361f14 addi s3,s3,-0x1800
    I_SW(c, 16, 28, static_cast<int32_t>(G.tie_list_a_n - t.gp));  // 00361f18 sw s0,0x3bfc(gp)
    I_SW(c, 17, 28, static_cast<int32_t>(G.tie_list_b_n - t.gp));  // 00361f1c sw s1,0x3c08(gp)
    I_SW(c, 18, 28, static_cast<int32_t>(G.tie_list_light_n - t.gp));  // 00361f20 sw s2,0x3c0c(gp)
    I_SW(c, 19, 28, static_cast<int32_t>(G.tie_list_c_n - t.gp));  // 00361f24 sw s3,0x3c00(gp)
    I_ADDI(c, 1, 31, 2048);  // 00361f28 addi at,ra,0x800
    c.set32(2, static_cast<int32_t>(hi(G.tie_class_marks)));  // 00361f2c lui v0,0x23
    I_ADDIU(c, 2, 2, lo(G.tie_class_marks));  // 00361f30 addiu v0,v0,-0x5700
    I_ADDI(c, 3, 0, 128);  // 00361f34 addi v1,zero,0x80
    I_SW(c, 1, 4, -12160);  // 00361f38 sw at,-0x2f80(a0)
    I_SW(c, 2, 4, -12272);  // 00361f3c sw v0,-0x2ff0(a0)
    I_SW(c, 3, 4, -12256);  // 00361f40 sw v1,-0x2fe0(a0)
    I_SW(c, 5, 4, -12288);  // 00361f44 sw a1,-0x3000(a0)
    setw(c, 31, F + 0xd58u);  // 00361f48 jal 0x00362048 /00361f4c nop
    ;
    goto L_00362048;
L_00361f50:;
    I_ADDI(c, 1, 31, 8192);  // 00361f50 addi at,ra,0x2000
    c.set32(2, static_cast<int32_t>(hi(G.tie_list_a)));  // 00361f54 lui v0,0x23
    I_ADDIU(c, 2, 2, lo(G.tie_list_a));  // 00361f58 addiu v0,v0,-0x6f00
    I_ADDI(c, 16, 16, 12);  // 00361f5c addi s0,s0,0xc
    I_SW(c, 1, 4, -12160);  // 00361f60 sw at,-0x2f80(a0)
    I_SRL(c, 16, 16, 4);  // 00361f64 srl s0,s0,0x4
    br = B_EQ(c, 16, 0);  // 00361f68 beq s0,zero,0x00361f80 /00361f6c sw v0,-0x2ff0(a0)
    I_SW(c, 2, 4, -12272);
    if (br) { goto L_00361f80; }
    I_SW(c, 16, 4, -12256);  // 00361f70 sw s0,-0x2fe0(a0)
    I_SW(c, 5, 4, -12288);  // 00361f74 sw a1,-0x3000(a0)
    setw(c, 31, F + 0xd88u);  // 00361f78 jal 0x00362048 /00361f7c nop
    ;
    goto L_00362048;
L_00361f80:;
    I_ADDI(c, 1, 31, 14336);  // 00361f80 addi at,ra,0x3800
    c.set32(2, static_cast<int32_t>(hi(G.tie_list_b)));  // 00361f84 lui v0,0x23
    I_ADDIU(c, 2, 2, lo(G.tie_list_b));  // 00361f88 addiu v0,v0,-0x4f00
    I_SRL(c, 3, 17, 4);  // 00361f8c srl v1,s1,0x4
    br = B_EQ(c, 3, 0);  // 00361f90 beq v1,zero,0x00361fb0 /00361f94 sw at,-0x2f80(a0)
    I_SW(c, 1, 4, -12160);
    if (br) { goto L_00361fb0; }
    I_SW(c, 2, 4, -12272);  // 00361f98 sw v0,-0x2ff0(a0)
    ;  // 00361f9c nop 
    I_SW(c, 3, 4, -12256);  // 00361fa0 sw v1,-0x2fe0(a0)
    I_SW(c, 5, 4, -12288);  // 00361fa4 sw a1,-0x3000(a0)
    setw(c, 31, F + 0xdb8u);  // 00361fa8 jal 0x00362048 /00361fac nop
    ;
    goto L_00362048;
L_00361fb0:;
    I_ADDI(c, 1, 31, 13312);  // 00361fb0 addi at,ra,0x3400
    c.set32(2, static_cast<int32_t>(hi(G.tie_list_light)));  // 00361fb4 lui v0,0x23
    I_ADDIU(c, 2, 2, lo(G.tie_list_light));  // 00361fb8 addiu v0,v0,-0x4b00
    I_ADDI(c, 3, 18, 14);  // 00361fbc addi v1,s2,0xe
    I_SW(c, 1, 4, -12160);  // 00361fc0 sw at,-0x2f80(a0)
    I_SRL(c, 3, 3, 4);  // 00361fc4 srl v1,v1,0x4
    br = B_EQ(c, 3, 0);  // 00361fc8 beq v1,zero,0x00361fe0 /00361fcc sw v0,-0x2ff0(a0)
    I_SW(c, 2, 4, -12272);
    if (br) { goto L_00361fe0; }
    I_SW(c, 3, 4, -12256);  // 00361fd0 sw v1,-0x2fe0(a0)
    I_SW(c, 5, 4, -12288);  // 00361fd4 sw a1,-0x3000(a0)
    setw(c, 31, F + 0xde8u);  // 00361fd8 jal 0x00362048 /00361fdc nop
    ;
    goto L_00362048;
L_00361fe0:;
    I_ADDI(c, 1, 31, 6144);  // 00361fe0 addi at,ra,0x1800
    c.set32(2, static_cast<int32_t>(hi(G.tie_list_c)));  // 00361fe4 lui v0,0x23
    I_ADDIU(c, 2, 2, lo(G.tie_list_c));  // 00361fe8 addiu v0,v0,-0x5f00
    I_ADDI(c, 3, 19, 14);  // 00361fec addi v1,s3,0xe
    I_SW(c, 1, 4, -12160);  // 00361ff0 sw at,-0x2f80(a0)
    I_SRL(c, 3, 3, 4);  // 00361ff4 srl v1,v1,0x4
    br = B_EQ(c, 3, 0);  // 00361ff8 beq v1,zero,0x00362010 /00361ffc sw v0,-0x2ff0(a0)
    I_SW(c, 2, 4, -12272);
    if (br) { goto L_00362010; }
    I_SW(c, 3, 4, -12256);  // 00362000 sw v1,-0x2fe0(a0)
    I_SW(c, 5, 4, -12288);  // 00362004 sw a1,-0x3000(a0)
    setw(c, 31, F + 0xe18u);  // 00362008 jal 0x00362048 /0036200c nop
    ;
    goto L_00362048;
L_00362010:;
    I_LUI(c, 1, 0x7000u);  // 00362010 lui at,0x7000
    I_LD(c, 31, 1, 16376);  // 00362014 ld ra,0x3ff8(at)
    I_LD(c, 30, 1, 16368);  // 00362018 ld s8,0x3ff0(at)
    I_LD(c, 29, 1, 16360);  // 0036201c ld sp,0x3fe8(at)
    I_LD(c, 23, 1, 16352);  // 00362020 ld s7,0x3fe0(at)
    I_LD(c, 22, 1, 16344);  // 00362024 ld s6,0x3fd8(at)
    I_LD(c, 21, 1, 16336);  // 00362028 ld s5,0x3fd0(at)
    I_LD(c, 20, 1, 16328);  // 0036202c ld s4,0x3fc8(at)
    I_LD(c, 19, 1, 16320);  // 00362030 ld s3,0x3fc0(at)
    I_LD(c, 18, 1, 16312);  // 00362034 ld s2,0x3fb8(at)
    I_LD(c, 17, 1, 16304);  // 00362038 ld s1,0x3fb0(at)
    I_LD(c, 16, 1, 16296);  // 0036203c ld s0,0x3fa8(at)
    { const uint32_t to = W(c, 31);  // 00362040 jr ra /00362044 nop
      ;
      switch (to - F) {
      case 0x6b0u: goto L_003618a8;
      case 0xc90u: goto L_00361e88;
      case 0xd58u: goto L_00361f50;
      case 0xd88u: goto L_00361f80;
      case 0xdb8u: goto L_00361fb0;
      case 0xde8u: goto L_00361fe0;
      case 0xe18u: goto L_00362010;
      default: { vp_store(VS, VP); return; } } }
L_00362048:;
    I_LW(c, 1, 4, -12288);  // 00362048 lw at,-0x3000(a0)
    ;  // 0036204c nop 
    ;  // 00362050 nop 
    ;  // 00362054 nop 
    I_ANDI(c, 1, 1, 0x100u);  // 00362058 andi at,at,0x100
    ;  // 0036205c nop 
    br = B_NE(c, 1, 0);  // 00362060 bne at,zero,0x00362048 /00362064 nop
    ;
    if (br) { goto L_00362048; }
    { const uint32_t to = W(c, 31);  // 00362068 jr ra /0036206c lui ra,0x7000
      I_LUI(c, 31, 0x7000u);
      switch (to - F) {
      case 0x6b0u: goto L_003618a8;
      case 0xc90u: goto L_00361e88;
      case 0xd58u: goto L_00361f50;
      case 0xd88u: goto L_00361f80;
      case 0xdb8u: goto L_00361fb0;
      case 0xde8u: goto L_00361fe0;
      case 0xe18u: goto L_00362010;
      default: { vp_store(VS, VP); return; } } }
    // (not reached: the last block jumps back or returns)
    vp_store(VS, VP);
}

// ---- tools/recomp/promote_vu.py: end ----

}  // namespace rac2::game
