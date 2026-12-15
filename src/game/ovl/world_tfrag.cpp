// The tfrag pass (render_frame's flag 2; rac1-native's world_tfrag_pass 0x294240 and its parts, ovl/world_cull.cpp and
// its generated world_cull.cpp): every image's copy replaced by one port through the images' table (image_table.h).
// docs/port-render-inventory.md, "The world passes"; docs/image-table.md, "The world passes".
//
// As the shrub pass (world_shrub.cpp): the pass and its packet part ported by hand; the cull, the visible textures'
// flags, the textures' packets, the lighting and the end routine kept instruction for instruction from RC2's generated
// code (tools/recomp/port_body.py).
//
// RC2's differences from rac1's: no render-enables test (rac1's EN + 0x10 / 0xc), no profiler marks; the lighting list
// copied out by the scratchpad's DMA (spr_to_ram, 0x40 quadwords from 0x3000) after the packet part, as rac1's.
#include "game/image_table.h"
#include "game/ovl/moby_draw.h"
#include "game/ports.h"
#include "game/vu_promote.h"
#include "game/ovl/world_pass.h"
#include "native/world_adapter.h"

#include <runtime/mrp/world_chain.h>
#include <runtime/mrp/world_direct.h>
#include <runtime/recomp/rc_ops.h>
#include <runtime/vu/vu_native.h>
#include <runtime/vu/vu_native_fast.h>

#include <cstring>

namespace rac2::game {

using namespace rac2::rc;
using world::Fn;
using world::hi;
using world::lo;

// The pass: the tag reserved at the packet cursor (tfrag_chain), the textures' first free GS word reset; the view (an
// identity with the camera's position times -1024 as its last row, times the camera block's +0x40 rotation) unpacked to
// VU1 at 5 and 0x14d; the cull, the packet part, the lighting list copied out of the scratchpad.
// orig: L1:0x0035f550 (L22 0x36ca48, front 0x2ef3b0: every image's copy, image_table.h)
void world_tfrag_pass(Ctx& c) {
    const ImageTable& t = image_row("world_tfrag_pass");
    const ImageTable::Globals& G = t.g;
    const Fn f{c, t.f.world_tfrag_pass};
    const uint64_t ra = c.gpr[31].lo, s0 = c.gpr[16].lo;
    const uint32_t sp = c.r32(29) - 0x50;  // (the view at sp, 0x40 bytes)
    c.set32(29, static_cast<int32_t>(sp));
    wr<uint64_t>(sp + 0x40, s0), wr<uint64_t>(sp + 0x48, ra);
    const uint32_t cur = rd<uint32_t>(G.packet_cursor), base = rd<uint32_t>(G.tex_base_start);
    wr<uint32_t>(G.tfrag_chain, cur);
    wr<uint32_t>(G.tex_base, base);
    wr<uint32_t>(G.packet_cursor, cur + 0x10);
    f.set(1, hi(G.tex_base)), f.set(2, cur + 0x10), f.set(3, base), f.set(4, sp);
    f.call(0x3c, t.f.mat4_identity);
    const uint32_t pos = G.camera + 0x140;
    c.set32(16, static_cast<int32_t>(pos));
    f.set(1, 0xc4800000u);
    c.fpr[12] = -1024.0f;
    f.set(4, sp + 0x30), f.set(5, pos);
    f.call(0x58, t.f.vec3_scale);
    f.set(1, 0x3f800000u);
    c.fpr[0] = 1.0f;
    f.set(4, sp), f.set(6, sp), f.set(5, pos - 0x100);
    wr<uint32_t>(sp + 0x3c, 0x3f800000u);  // (1.0f)
    f.call(0x74, t.f.mat4_mul);
    f.set(5, sp), f.set(4, 5), f.set(6, 4);
    f.call(0x84, t.f.packet_vif_unpack);
    f.set(5, sp), f.set(6, 4), f.set(4, 0x14d);
    f.call(0x94, t.f.packet_vif_unpack);
    f.set(4, 0);
    f.call(0x9c, t.f.flush_cache);
    f.call(0xa4, t.f.world_tfrag_cull);
    f.call(0xac, t.f.world_tfrag_packets);
    f.set(4, G.tfrag_lights), f.set(5, 0x3000), f.set(6, 0x40);
    f.call(0xc0, t.f.spr_to_ram);
    if (native::world_engines(native::kGround)) world::pass_skipped(G, cur);  // (host: RAC2_NATIVE_WORLD=draw)
    else mrp::world_direct_tfrag_note(cur, rd<uint32_t>(G.packet_cursor));  // (host: its records made on the walk, world_tfrag_direct.h)
    c.gpr[16].lo = s0, c.gpr[31].lo = ra;
    c.set32(29, static_cast<int32_t>(sp + 0x50));
}

// The packet part (world_pass.h): the visible tfrags' textures flagged, then their upload packets (a0 the first free GS
// word).
// orig: L1:0x0035f388 (L22 0x36c880, front 0x2ef1e8)
void world_tfrag_packets(Ctx& c) {
    const ImageTable& t = image_row("world_tfrag_packets");
    const Fn f{c, t.f.world_tfrag_packets};
    world::pass_packets(c, t, f, t.g.tfrag_chain, t.g.tfrag_tex_max, t.g.tfrag_tex_msg, 0x78, 0x90, [&] {
        f.call(0x68, t.f.world_tfrag_visible_textures);
        f.set(4, rd<uint32_t>(t.g.tex_base));
        f.call(0x70, t.f.world_tfrag_texture_packets);
    });
}

void world_tfrag_cull_vp(Ctx& c);
// The cull and chain builder (rac1's world_tfrag_cull 0x294368): the entries (tfrag_entries, 0x40 bytes each, their
// bounding sphere first) tested against the view and the visible zones on VU0, double buffered through the scratchpad
// (toSPR in, fromSPR out); per visible entry its LOD's chain (REF tags) into the frame's packet, the lighting list
// (scratchpad 0x3000) and the end routine's records (tfrag_end_queue).
// orig: L1:0x0035f620 (L22 0x36cb18, front 0x2ef480)
void world_tfrag_cull(Ctx& c) {
    if (vp_can()) { world_tfrag_cull_vp(c); return; }  // (tools/recomp/promote_vu.py: its VU0 registers its own)
    world_lod_tfrag_begin();
    const ImageTable& t = image_row("world_tfrag_cull");
    const ImageTable::Globals& G = t.g;
    (void)G;
    bool br = false; (void)br;
    I_LUI(c, 1, 0x7000u);  // 0035f620 lui at,0x7000
    I_SD(c, 31, 1, 16376);  // 0035f624 sd ra,0x3ff8(at)
    I_SD(c, 30, 1, 16368);  // 0035f628 sd s8,0x3ff0(at)
    I_SD(c, 29, 1, 16360);  // 0035f62c sd sp,0x3fe8(at)
    I_SD(c, 23, 1, 16352);  // 0035f630 sd s7,0x3fe0(at)
    I_SD(c, 22, 1, 16344);  // 0035f634 sd s6,0x3fd8(at)
    I_SD(c, 21, 1, 16336);  // 0035f638 sd s5,0x3fd0(at)
    I_SD(c, 20, 1, 16328);  // 0035f63c sd s4,0x3fc8(at)
    I_SD(c, 19, 1, 16320);  // 0035f640 sd s3,0x3fc0(at)
    I_SD(c, 18, 1, 16312);  // 0035f644 sd s2,0x3fb8(at)
    I_SD(c, 17, 1, 16304);  // 0035f648 sd s1,0x3fb0(at)
    I_SD(c, 16, 1, 16296);  // 0035f64c sd s0,0x3fa8(at)
    I_LW(c, 24, 28, static_cast<int32_t>(G.tfrag_entries - t.gp));  // 0035f650 lw t8,0x3ba0(gp)
    I_LUI(c, 31, 0x7000u);  // 0035f654 lui ra,0x7000
    I_LW(c, 25, 28, static_cast<int32_t>(G.tfrag_entry_n - t.gp));  // 0035f658 lw t9,0x3ba4(gp)
    I_LUI(c, 1, 0x1000u);  // 0035f65c lui at,0x1000
    I_SW(c, 24, 31, 16144);  // 0035f660 sw t8,0x3f10(ra)
    I_ORI(c, 1, 1, 0xd400u);  // 0035f664 ori at,at,0xd400
    I_ADDI(c, 2, 0, 4096);  // 0035f668 addi v0,zero,0x1000
    I_ADDI(c, 19, 24, -64);  // 0035f66c addi s3,t8,-0x40
    I_SW(c, 2, 1, 128);  // 0035f670 sw v0,0x80(at)
    I_ADDI(c, 2, 0, 128);  // 0035f674 addi v0,zero,0x80
    I_SW(c, 2, 1, 32);  // 0035f678 sw v0,0x20(at)
    I_ORI(c, 2, 0, 0x100u);  // 0035f67c ori v0,zero,0x100
    I_SW(c, 24, 1, 16);  // 0035f680 sw t8,0x10(at)
    I_ADDI(c, 24, 24, 2048);  // 0035f684 addi t8,t8,0x800
    I_SW(c, 2, 1, 0);  // 0035f688 sw v0,0x0(at)
    I_ADDI(c, 21, 0, 2048);  // 0035f68c addi s5,zero,0x800
    I_LW(c, 30, 28, static_cast<int32_t>(G.packet_cursor - t.gp));  // 0035f690 lw s8,0x3cd8(gp)
    I_ADDI(c, 29, 31, 0);  // 0035f694 addi sp,ra,0x0
    I_ADDI(c, 2, 31, 15104);  // 0035f698 addi v0,ra,0x3b00
    c.set32(1, static_cast<int32_t>(hi(G.zone_masks)));  // 0035f69c lui at,0x1c
    I_ADDIU(c, 1, 1, lo(G.zone_masks));  // 0035f6a0 addiu at,at,-0x8c0
    I_ADDI(c, 3, 2, 128);  // 0035f6a4 addi v1,v0,0x80
L_0035f6a8:;
    I_LQ(c, 4, 1, 0);  // 0035f6a8 lq a0,0x0(at)
    I_LQ(c, 5, 1, 16);  // 0035f6ac lq a1,0x10(at)
    I_SQ(c, 4, 2, 0);  // 0035f6b0 sq a0,0x0(v0)
    I_ADDI(c, 1, 1, 32);  // 0035f6b4 addi at,at,0x20
    I_SQ(c, 5, 2, 16);  // 0035f6b8 sq a1,0x10(v0)
    I_ADDI(c, 2, 2, 32);  // 0035f6bc addi v0,v0,0x20
    br = B_NE(c, 2, 3);  // 0035f6c0 bne v0,v1,0x0035f6a8 /0035f6c4 nop
    ;
    if (br) { goto L_0035f6a8; }
    I_LUI(c, 2, 0x4480u);  // 0035f6c8 lui v0,0x4480
    c.set32(1, static_cast<int32_t>(hi(G.camera)));  // 0035f6cc lui at,0x1c
    I_ADDIU(c, 1, 1, lo(G.camera));  // 0035f6d0 addiu at,at,-0x6c80
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[2]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0035f6d4 qmtc2 v0,vf1
    I_LQC2(c, 28, 1, 320);  // 0035f6d8 lqc2 vf28,0x140(at)
    I_LQC2(c, 29, 1, 0);  // 0035f6dc lqc2 vf29,0x0(at)
    I_LQC2(c, 30, 1, 16);  // 0035f6e0 lqc2 vf30,0x10(at)
    I_LQC2(c, 31, 1, 32);  // 0035f6e4 lqc2 vf31,0x20(at)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[28])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[28], r_); }  // 0035f6e8 vmulx.xyzw vf28,vf28,vf1
    ;  // 0035f6ec nop 
    I_LQC2(c, 12, 1, 256);  // 0035f6f0 lqc2 vf12,0x100(at)
    I_LQC2(c, 13, 1, 272);  // 0035f6f4 lqc2 vf13,0x110(at)
    I_LQC2(c, 14, 1, 288);  // 0035f6f8 lqc2 vf14,0x120(at)
    I_LQC2(c, 15, 1, 304);  // 0035f6fc lqc2 vf15,0x130(at)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(ld4(s.vf[28])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[1], r_); }  // 0035f700 vsub.xyz vf1,vf0,vf28
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[12])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[18], r_); }  // 0035f704 vmulw.xyzw vf18,vf12,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[13])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[19], r_); }  // 0035f708 vmulw.xyzw vf19,vf13,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[14])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[20], r_); }  // 0035f70c vmulw.xyzw vf20,vf14,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[12])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 0035f710 vmulax.xyzw ACC,vf12,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[13])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 0035f714 vmadday.xyzw ACC,vf13,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[14])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 0035f718 vmaddaz.xyzw ACC,vf14,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[15])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[21], r_); }  // 0035f71c vmaddw.xyzw vf21,vf15,vf0
    c.set32(1, static_cast<int32_t>(hi(G.projection)));  // 0035f720 lui at,0x1c
    I_ADDIU(c, 1, 1, lo(G.projection));  // 0035f724 addiu at,at,-0x2640
    I_LQC2(c, 23, 1, 160);  // 0035f728 lqc2 vf23,0xa0(at)
    I_LQC2(c, 24, 1, 176);  // 0035f72c lqc2 vf24,0xb0(at)
    I_LQC2(c, 25, 1, 464);  // 0035f730 lqc2 vf25,0x1d0(at)
    I_LQC2(c, 26, 1, 480);  // 0035f734 lqc2 vf26,0x1e0(at)
    I_LQC2(c, 27, 1, 496);  // 0035f738 lqc2 vf27,0x1f0(at)
    I_LQC2(c, 22, 28, static_cast<int32_t>(G.tfrag_lod_vec - t.gp));  // 0035f73c lqc2 vf22,-0x1c70(gp)
    I_LW(c, 1, 28, static_cast<int32_t>(G.tfrag_word - t.gp));  // 0035f740 lw at,0x3bd0(gp)
    world_lod_tfrag_dist(c);  // (host: the pass's draw distance scaled, world_lod.cpp)
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0035f744 qmtc2 at,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(a_, b_)); st4m<2>(s.vf[23], r_); }  // 0035f748 vaddx.y vf23,vf0,vf1
    ;  // 0035f74c nop 
    I_LQ(c, 1, 28, static_cast<int32_t>(G.tfrag_qword - t.gp));  // 0035f750 lq at,0x3bc0(gp)
    world_lod_tfrag_bands(c);  // (host: the pass's three LOD bands scaled, world_lod.cpp)
    I_SQ(c, 1, 31, 16128);  // 0035f754 sq at,0x3f00(ra)
    I_LQ(c, 12, 28, static_cast<int32_t>(G.tfrag_tmpl - t.gp));  // 0035f758 lq t4,-0x2370(gp)
    I_LQ(c, 13, 28, static_cast<int32_t>((G.tfrag_tmpl + 0x10) - t.gp));  // 0035f75c lq t5,-0x2360(gp)
    I_LQ(c, 14, 28, static_cast<int32_t>((G.tfrag_tmpl + 0x20) - t.gp));  // 0035f760 lq t6,-0x2350(gp)
    I_LQ(c, 15, 28, static_cast<int32_t>((G.tfrag_tmpl + 0x30) - t.gp));  // 0035f764 lq t7,-0x2340(gp)
    I_SQ(c, 0, 29, 0);  // 0035f768 sq zero,0x0(sp)
    c.set32(2, static_cast<int32_t>(hi(G.tfrag_vu1_size)));  // 0035f76c lui v0,0x10
    I_ADDIU(c, 2, 2, lo(G.tfrag_vu1_size));  // 0035f770 addiu v0,v0,0x3660
    c.set32(1, static_cast<int32_t>(hi(G.tfrag_vu1)));  // 0035f774 lui at,0x10
    I_ADDIU(c, 1, 1, lo(G.tfrag_vu1));  // 0035f778 addiu at,at,0x3670
    I_LW(c, 2, 2, 0);  // 0035f77c lw v0,0x0(v0)
    I_SW(c, 1, 29, 4);  // 0035f780 sw at,0x4(sp)
    I_LUI(c, 1, 0x3000u);  // 0035f784 lui at,0x3000
    I_SW(c, 1, 29, 0);  // 0035f788 sw at,0x0(sp)
    I_ADDI(c, 30, 30, 16);  // 0035f78c addi s8,s8,0x10
    I_SH(c, 2, 29, 0);  // 0035f790 sh v0,0x0(sp)
    I_ADDI(c, 29, 29, 16);  // 0035f794 addi sp,sp,0x10
    c.set32(1, static_cast<int32_t>(hi(G.depth_range3)));  // 0035f798 lui at,0x29
    I_ADDIU(c, 1, 1, lo(G.depth_range3));  // 0035f79c addiu at,at,-0x2f80
    I_ADDI(c, 2, 0, 17);  // 0035f7a0 addi v0,zero,0x11
    ;  // 0035f7a4 nop 
L_0035f7a8:;
    I_LQ(c, 3, 1, 0);  // 0035f7a8 lq v1,0x0(at)
    world_lod_tfrag_morph(c);
    I_ADDI(c, 1, 1, 16);  // 0035f7ac addi at,at,0x10
    I_ADDI(c, 2, 2, -1);  // 0035f7b0 addi v0,v0,-0x1
    I_ADDI(c, 30, 30, 16);  // 0035f7b4 addi s8,s8,0x10
    I_SQ(c, 3, 29, 0);  // 0035f7b8 sq v1,0x0(sp)
    I_ADDI(c, 29, 29, 16);  // 0035f7bc addi sp,sp,0x10
    br = B_GTZ(c, 2);  // 0035f7c0 bgtz v0,0x0035f7a8 /0035f7c4 nop
    ;
    if (br) { goto L_0035f7a8; }
    I_ADDI(c, 16, 31, 12288);  // 0035f7c8 addi s0,ra,0x3000
    I_ADDI(c, 17, 31, 15616);  // 0035f7cc addi s1,ra,0x3d00
    I_ADDI(c, 18, 31, 13312);  // 0035f7d0 addi s2,ra,0x3400
    ;  // 0035f7d4 nop 
L_0035f7d8:;
    br = B_EQ(c, 25, 0);  // 0035f7d8 beq t9,zero,0x0035feb0 /0035f7dc nop
    ;
    if (br) { goto L_0035feb0; }
    I_XORI(c, 21, 21, 0x800u);  // 0035f7e0 xori s5,s5,0x800
    I_LUI(c, 2, 0x1000u);  // 0035f7e4 lui v0,0x1000
    I_ADDI(c, 22, 31, 4096);  // 0035f7e8 addi s6,ra,0x1000
    I_ORI(c, 2, 2, 0xd400u);  // 0035f7ec ori v0,v0,0xd400
L_0035f7f0:;
    I_LW(c, 1, 2, 0);  // 0035f7f0 lw at,0x0(v0)
    I_ANDI(c, 1, 1, 0x100u);  // 0035f7f4 andi at,at,0x100
    ;  // 0035f7f8 nop 
    ;  // 0035f7fc nop 
    ;  // 0035f800 nop 
    br = B_NE(c, 1, 0);  // 0035f804 bne at,zero,0x0035f7f0 /0035f808 nop
    ;
    if (br) { goto L_0035f7f0; }
    I_ADD(c, 22, 22, 21);  // 0035f80c add s6,s6,s5
    I_ADDI(c, 1, 0, 32);  // 0035f810 addi at,zero,0x20
    br = B_NE(c, 0, 0);  // 0035f814 bne zero,zero,0x0035f7d8 /0035f818 pminw at,at,t9
    I_PMINW(c, 1, 1, 25);
    if (br) { goto L_0035f7d8; }
    I_SUB(c, 25, 25, 1);  // 0035f81c sub t9,t9,at
    I_SLL(c, 1, 1, 6);  // 0035f820 sll at,at,0x6
    br = B_EQ(c, 25, 0);  // 0035f824 beq t9,zero,0x0035f84c /0035f828 add s7,s6,at
    I_ADD(c, 23, 22, 1);
    if (br) { goto L_0035f84c; }
    I_XORI(c, 3, 22, 0x800u);  // 0035f82c xori v1,s6,0x800
    I_SW(c, 24, 2, 16);  // 0035f830 sw t8,0x10(v0)
    I_SW(c, 3, 2, 128);  // 0035f834 sw v1,0x80(v0)
    I_ADDI(c, 3, 0, 128);  // 0035f838 addi v1,zero,0x80
    I_SW(c, 3, 2, 32);  // 0035f83c sw v1,0x20(v0)
    I_ORI(c, 3, 0, 0x100u);  // 0035f840 ori v1,zero,0x100
    I_SW(c, 3, 2, 0);  // 0035f844 sw v1,0x0(v0)
    I_ADDI(c, 24, 24, 2048);  // 0035f848 addi t8,t8,0x800
L_0035f84c:;
    I_LQC2(c, 1, 22, 0);  // 0035f84c lqc2 vf1,0x0(s6)
    ;  // 0035f850 nop 
    br = B_EQ(c, 22, 23);  // 0035f854 beq s6,s7,0x0035f7d8 /0035f858 addi s4,s6,0x0
    I_ADDI(c, 20, 22, 0);
    if (br) { goto L_0035f7d8; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(ld4(s.vf[28])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[2], r_); }  // 0035f85c vsub.xyz vf2,vf1,vf28
    I_ADDI(c, 22, 22, 64);  // 0035f860 addi s6,s6,0x40
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.vf[3], r_); }  // 0035f864 vaddw.x vf3,vf0,vf1
    I_ADDI(c, 19, 19, 64);  // 0035f868 addi s3,s3,0x40
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vsub(a_, b_)); st4m<2>(s.vf[3], r_); }  // 0035f86c vsubw.y vf3,vf0,vf1
    I_LHU(c, 10, 20, 62);  // 0035f870 lhu t2,0x3e(s4)
    I_LW(c, 11, 20, 16);  // 0035f874 lw t3,0x10(s4)
    ;  // 0035f878 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[29])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 0035f87c vmulax.xyz ACC,vf29,vf2
    I_LBU(c, 6, 20, 59);  // 0035f880 lbu a2,0x3b(s4)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[30])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.acc, r_); }  // 0035f884 vmadday.xyz ACC,vf30,vf2
    I_LBU(c, 7, 20, 58);  // 0035f888 lbu a3,0x3a(s4)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[31])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.vf[2], r_); }  // 0035f88c vmaddz.xyz vf2,vf31,vf2
    I_ADD(c, 6, 6, 31);  // 0035f890 add a2,a2,ra
    I_LBU(c, 6, 6, 15104);  // 0035f894 lbu a2,0x3b00(a2)
    ;  // 0035f898 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[26])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.vf[8], r_); }  // 0035f89c vmulw.xy vf8,vf26,vf1
    ;  // 0035f8a0 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 2)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vadd(a_, b_)); st4m<3>(s.vf[1], r_); }  // 0035f8a4 vaddz.xy vf1,vf3,vf2
    I_AND(c, 7, 7, 6);  // 0035f8a8 and a3,a3,a2
    br = B_EQ(c, 7, 0);  // 0035f8ac beq a3,zero,0x0035f84c /0035f8b0 vmulz.xy vf5,vf24,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[24])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 2)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.vf[5], r_); }
    if (br) { goto L_0035f84c; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = (s.vf[2].u[0] & 0x7fffffffu); const uint32_t r1 = (s.vf[2].u[1] & 0x7fffffffu); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; }  // 0035f8b4 vabs.xy vf2,vf2
    ;  // 0035f8b8 nop 
    ;  // 0035f8bc nop 
    ;  // 0035f8c0 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[23])); const I4 b_ = cop4(ld4(s.vf[1])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vsub(a_, b_)); st4m<3>(s.vf[3], r_); }  // 0035f8c4 vsub.xy vf3,vf23,vf1
    ;  // 0035f8c8 nop 
    ;  // 0035f8cc nop 
    ;  // 0035f8d0 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(ld4(s.vf[8])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vsub(a_, b_)); st4m<3>(s.vf[6], r_); }  // 0035f8d4 vsub.xy vf6,vf2,vf8
    ;  // 0035f8d8 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(ld4(s.vf[8])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vadd(a_, b_)); st4m<3>(s.vf[8], r_); }  // 0035f8dc vadd.xy vf8,vf2,vf8
    ;  // 0035f8e0 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(ld4(s.vf[27])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vsub(a_, b_)); st4m<3>(s.vf[4], r_); }  // 0035f8e4 vsub.xy vf4,vf1,vf27
    ;  // 0035f8e8 nop 
    { const VUState& s = rc::vu0_xfer(false); c.gpr[1].lo = (static_cast<uint64_t>(s.vf[3].u[1]) << 32) | s.vf[3].u[0]; c.gpr[1].hi = (static_cast<uint64_t>(s.vf[3].u[3]) << 32) | s.vf[3].u[2]; }  // 0035f8ec qmfc2 at,vf3
    I_LUI(c, 6, 0x4000u);  // 0035f8f0 lui a2,0x4000
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(ld4(s.vf[6])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vsub(a_, b_)); st4m<3>(s.vf[7], r_); }  // 0035f8f4 vsub.xy vf7,vf5,vf6
    I_DADDU(c, 6, 6, 6);  // 0035f8f8 daddu a2,a2,a2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(ld4(s.vf[8])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vsub(a_, b_)); st4m<3>(s.vf[8], r_); }  // 0035f8fc vsub.xy vf8,vf5,vf8
    I_DSLL32(c, 2, 1, 0);  // 0035f900 dsll32 v0,at,0x0
    br = B_LTZ(c, 1);  // 0035f904 bltz at,0x0035f84c /0035f908 vftoi0.xy vf1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = ftoi(s.vf[1].u[0], 1.0f); const uint32_t r1 = ftoi(s.vf[1].u[1], 1.0f); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; }
    if (br) { goto L_0035f84c; }
    br = B_GEZ(c, 2);  // 0035f90c bgez v0,0x0035f84c /0035f910 qmfc2 a0,vf4
    { const VUState& s = rc::vu0_xfer(false); c.gpr[4].lo = (static_cast<uint64_t>(s.vf[4].u[1]) << 32) | s.vf[4].u[0]; c.gpr[4].hi = (static_cast<uint64_t>(s.vf[4].u[3]) << 32) | s.vf[4].u[2]; }
    if (br) { goto L_0035f84c; }
    { const VUState& s = rc::vu0_xfer(false); c.gpr[2].lo = (static_cast<uint64_t>(s.vf[7].u[1]) << 32) | s.vf[7].u[0]; c.gpr[2].hi = (static_cast<uint64_t>(s.vf[7].u[3]) << 32) | s.vf[7].u[2]; }  // 0035f914 qmfc2 v0,vf7
    ;  // 0035f918 nop 
    { const VUState& s = rc::vu0_xfer(false); c.gpr[3].lo = (static_cast<uint64_t>(s.vf[8].u[1]) << 32) | s.vf[8].u[0]; c.gpr[3].hi = (static_cast<uint64_t>(s.vf[8].u[3]) << 32) | s.vf[8].u[2]; }  // 0035f91c qmfc2 v1,vf8
    I_XOR(c, 4, 4, 6);  // 0035f920 xor a0,a0,a2
    br = B_LTZ(c, 2);  // 0035f924 bltz v0,0x0035f84c /0035f928 dsll32 v0,v0,0x0
    I_DSLL32(c, 2, 2, 0);
    if (br) { goto L_0035f84c; }
    br = B_LTZ(c, 2);  // 0035f92c bltz v0,0x0035f84c /0035f930 or v1,v1,a0
    I_OR(c, 3, 3, 4);
    if (br) { goto L_0035f84c; }
    br = B_LTZ(c, 3);  // 0035f934 bltz v1,0x0035fc30 /0035f938 dsll32 v1,v1,0x0
    I_DSLL32(c, 3, 3, 0);
    if (br) { goto L_0035fc30; }
    br = B_LTZ(c, 3);  // 0035f93c bltz v1,0x0035fc30 /0035f940 qmfc2 at,vf1
    { const VUState& s = rc::vu0_xfer(false); c.gpr[1].lo = (static_cast<uint64_t>(s.vf[1].u[1]) << 32) | s.vf[1].u[0]; c.gpr[1].hi = (static_cast<uint64_t>(s.vf[1].u[3]) << 32) | s.vf[1].u[2]; }
    if (br) { goto L_0035fc30; }
L_0035f944:;
    I_LBU(c, 3, 20, 53);  // 0035f944 lbu v1,0x35(s4)
    ;  // 0035f948 nop 
    I_LHU(c, 4, 20, 54);  // 0035f94c lhu a0,0x36(s4)
    I_ADDI(c, 5, 31, 13310);  // 0035f950 addi a1,ra,0x33fe
    br = B_NE(c, 3, 0);  // 0035f954 bne v1,zero,0x0035f964 /0035f958 ori v1,zero,0xffff
    I_ORI(c, 3, 0, 0xffffu);
    if (br) { goto L_0035f964; }
    br = B_EQ(c, 3, 4);  // 0035f95c beq v1,a0,0x0035f97c /0035f960 nop
    ;
    if (br) { goto L_0035f97c; }
L_0035f964:;
    br = B_EQ(c, 16, 5);  // 0035f964 beq s0,a1,0x0035f97c /0035f968 lw v1,0x3f10(ra)
    I_LW(c, 3, 31, 16144);
    if (br) { goto L_0035f97c; }
    I_SUB(c, 3, 19, 3);  // 0035f96c sub v1,s3,v1
    I_SRL(c, 3, 3, 6);  // 0035f970 srl v1,v1,0x6
    I_SH(c, 3, 16, 0);  // 0035f974 sh v1,0x0(s0)
    I_ADDI(c, 16, 16, 2);  // 0035f978 addi s0,s0,0x2
L_0035f97c:;
    I_LW(c, 3, 31, 16128);  // 0035f97c lw v1,0x3f00(ra)
    ;  // 0035f980 nop 
    I_LW(c, 4, 31, 16132);  // 0035f984 lw a0,0x3f04(ra)
    I_DSRA32(c, 2, 1, 0);  // 0035f988 dsra32 v0,at,0x0
    I_LW(c, 5, 31, 16136);  // 0035f98c lw a1,0x3f08(ra)
    I_ADD(c, 1, 1, 0);  // 0035f990 add at,at,zero
    I_SUB(c, 6, 10, 2);  // 0035f994 sub a2,t2,v0
    I_LBU(c, 9, 20, 39);  // 0035f998 lbu t1,0x27(s4)
    br = B_LTZ(c, 6);  // 0035f99c bltz a2,0x0035f9e4 /0035f9a0 sub a2,v1,v0
    I_SUB(c, 6, 3, 2);
    if (br) { goto L_0035f9e4; }
    I_LHU(c, 7, 20, 46);  // 0035f9a4 lhu a3,0x2e(s4)
    I_ADDI(c, 8, 31, 14200);  // 0035f9a8 addi t0,ra,0x3778
    br = B_EQ(c, 8, 18);  // 0035f9ac beq t0,s2,0x0035f9e4 /0035f9b0 lhu t0,0x2c(s4)
    I_LHU(c, 8, 20, 44);
    if (br) { goto L_0035f9e4; }
    I_ADD(c, 7, 7, 11);  // 0035f9b4 add a3,a3,t3
    ;  // 0035f9b8 nop 
    I_SW(c, 7, 18, 0);  // 0035f9bc sw a3,0x0(s2)
    I_SW(c, 8, 18, 4);  // 0035f9c0 sw t0,0x4(s2)
    I_LHU(c, 7, 20, 28);  // 0035f9c4 lhu a3,0x1c(s4)
    I_LBU(c, 8, 20, 40);  // 0035f9c8 lbu t0,0x28(s4)
    I_ADD(c, 7, 7, 11);  // 0035f9cc add a3,a3,t3
    ;  // 0035f9d0 nop 
    I_SW(c, 7, 18, 896);  // 0035f9d4 sw a3,0x380(s2)
    I_SW(c, 8, 18, 900);  // 0035f9d8 sw t0,0x384(s2)
    I_ADDI(c, 18, 18, 8);  // 0035f9dc addi s2,s2,0x8
    ;  // 0035f9e0 nop 
L_0035f9e4:;
    br = B_NE(c, 9, 0);  // 0035f9e4 bne t1,zero,0x0035fb64 /0035f9e8 nop
    ;
    if (br) { goto L_0035fb64; }
    br = B_LEZ(c, 6);  // 0035f9ec blez a2,0x0035fb64 /0035f9f0 sub a2,v1,at
    I_SUB(c, 6, 3, 1);
    if (br) { goto L_0035fb64; }
    br = B_LEZ(c, 6);  // 0035f9f4 blez a2,0x0035fadc /0035f9f8 sub a2,a0,v0
    I_SUB(c, 6, 4, 2);
    if (br) { goto L_0035fadc; }
    br = B_LEZ(c, 6);  // 0035f9fc blez a2,0x0035fad4 /0035fa00 sub a2,a0,at
    I_SUB(c, 6, 4, 1);
    if (br) { goto L_0035fad4; }
    br = B_LEZ(c, 6);  // 0035fa04 blez a2,0x0035fa2c /0035fa08 sub a2,a1,v0
    I_SUB(c, 6, 5, 2);
    if (br) { goto L_0035fa2c; }
    br = B_LEZ(c, 6);  // 0035fa0c blez a2,0x0035fa24 /0035fa10 sub a2,a1,at
    I_SUB(c, 6, 5, 1);
    if (br) { goto L_0035fa24; }
    br = B_LEZ(c, 6);  // 0035fa14 blez a2,0x0035fa24 /0035fa18 nop
    ;
    if (br) { goto L_0035fa24; }
    I_ADDI(c, 10, 0, 20);  // 0035fa1c j 0x0035fa34 /0035fa20 addi t2,zero,0x14
    goto L_0035fa34;
L_0035fa24:;
    I_ADDI(c, 10, 0, 16);  // 0035fa24 j 0x0035fa34 /0035fa28 addi t2,zero,0x10
    goto L_0035fa34;
L_0035fa2c:;
    I_ADDI(c, 10, 0, 14);  // 0035fa2c addi t2,zero,0xe
    ;  // 0035fa30 nop 
L_0035fa34:;
    I_LHU(c, 2, 20, 22);  // 0035fa34 lhu v0,0x16(s4)
    I_LBU(c, 3, 20, 32);  // 0035fa38 lbu v1,0x20(s4)
    I_LHU(c, 4, 20, 30);  // 0035fa3c lhu a0,0x1e(s4)
    I_LBU(c, 5, 20, 38);  // 0035fa40 lbu a1,0x26(s4)
    I_LBU(c, 6, 20, 42);  // 0035fa44 lbu a2,0x2a(s4)
    ;  // 0035fa48 nop 
    I_SQ(c, 12, 29, 0);  // 0035fa4c sq t4,0x0(sp)
    ;  // 0035fa50 nop 
    I_SB(c, 3, 29, 0);  // 0035fa54 sb v1,0x0(sp)
    I_ADD(c, 2, 2, 11);  // 0035fa58 add v0,v0,t3
    I_SW(c, 2, 29, 4);  // 0035fa5c sw v0,0x4(sp)
    ;  // 0035fa60 nop 
    I_LHU(c, 2, 20, 26);  // 0035fa64 lhu v0,0x1a(s4)
    I_LBU(c, 3, 20, 35);  // 0035fa68 lbu v1,0x23(s4)
    I_SQ(c, 12, 29, 16);  // 0035fa6c sq t4,0x10(sp)
    ;  // 0035fa70 nop 
    I_SB(c, 3, 29, 16);  // 0035fa74 sb v1,0x10(sp)
    I_ADD(c, 2, 2, 11);  // 0035fa78 add v0,v0,t3
    I_SW(c, 2, 29, 20);  // 0035fa7c sw v0,0x14(sp)
    ;  // 0035fa80 nop 
    I_SQ(c, 13, 29, 32);  // 0035fa84 sq t5,0x20(sp)
    I_SRL(c, 5, 5, 2);  // 0035fa88 srl a1,a1,0x2
    I_SB(c, 5, 29, 32);  // 0035fa8c sb a1,0x20(sp)
    I_ADD(c, 4, 4, 11);  // 0035fa90 add a0,a0,t3
    I_SW(c, 4, 29, 36);  // 0035fa94 sw a0,0x24(sp)
    I_SLL(c, 5, 5, 2);  // 0035fa98 sll a1,a1,0x2
    I_SB(c, 5, 29, 46);  // 0035fa9c sb a1,0x2e(sp)
    ;  // 0035faa0 nop 
    I_SB(c, 6, 29, 44);  // 0035faa4 sb a2,0x2c(sp)
    ;  // 0035faa8 nop 
    I_SQ(c, 15, 29, 48);  // 0035faac sq t7,0x30(sp)
    I_ADDI(c, 30, 30, 64);  // 0035fab0 addi s8,s8,0x40
    I_SB(c, 10, 29, 60);  // 0035fab4 sb t2,0x3c(sp)
    I_ADDI(c, 29, 29, 64);  // 0035fab8 addi sp,sp,0x40
    I_ANDI(c, 1, 29, 0x700u);  // 0035fabc andi at,sp,0x700
    I_ADDI(c, 2, 0, 1792);  // 0035fac0 addi v0,zero,0x700
    br = B_NE(c, 1, 2);  // 0035fac4 bne at,v0,0x0035f84c /0035fac8 nop
    ;
    if (br) { goto L_0035f84c; }
    ;  // 0035facc j 0x0035fbdc /0035fad0 nop
    goto L_0035fbdc;
L_0035fad4:;
    I_ADDI(c, 10, 0, 10);  // 0035fad4 j 0x0035fae4 /0035fad8 addi t2,zero,0xa
    goto L_0035fae4;
L_0035fadc:;
    I_ADDI(c, 10, 0, 8);  // 0035fadc addi t2,zero,0x8
    ;  // 0035fae0 nop 
L_0035fae4:;
    I_LHU(c, 2, 20, 22);  // 0035fae4 lhu v0,0x16(s4)
    I_LBU(c, 3, 20, 34);  // 0035fae8 lbu v1,0x22(s4)
    I_LHU(c, 4, 20, 30);  // 0035faec lhu a0,0x1e(s4)
    I_LBU(c, 5, 20, 37);  // 0035faf0 lbu a1,0x25(s4)
    I_LBU(c, 6, 20, 42);  // 0035faf4 lbu a2,0x2a(s4)
    ;  // 0035faf8 nop 
    I_SQ(c, 12, 29, 0);  // 0035fafc sq t4,0x0(sp)
    ;  // 0035fb00 nop 
    I_SB(c, 3, 29, 0);  // 0035fb04 sb v1,0x0(sp)
    I_ADD(c, 2, 2, 11);  // 0035fb08 add v0,v0,t3
    I_SW(c, 2, 29, 4);  // 0035fb0c sw v0,0x4(sp)
    ;  // 0035fb10 nop 
    I_SQ(c, 14, 29, 16);  // 0035fb14 sq t6,0x10(sp)
    I_SRL(c, 5, 5, 2);  // 0035fb18 srl a1,a1,0x2
    I_SB(c, 5, 29, 16);  // 0035fb1c sb a1,0x10(sp)
    I_ADD(c, 4, 4, 11);  // 0035fb20 add a0,a0,t3
    I_SW(c, 4, 29, 20);  // 0035fb24 sw a0,0x14(sp)
    I_SLL(c, 5, 5, 2);  // 0035fb28 sll a1,a1,0x2
    I_SB(c, 5, 29, 30);  // 0035fb2c sb a1,0x1e(sp)
    ;  // 0035fb30 nop 
    I_SB(c, 6, 29, 28);  // 0035fb34 sb a2,0x1c(sp)
    ;  // 0035fb38 nop 
    I_SQ(c, 15, 29, 32);  // 0035fb3c sq t7,0x20(sp)
    I_ADDI(c, 30, 30, 48);  // 0035fb40 addi s8,s8,0x30
    I_SB(c, 10, 29, 44);  // 0035fb44 sb t2,0x2c(sp)
    I_ADDI(c, 29, 29, 48);  // 0035fb48 addi sp,sp,0x30
    I_ANDI(c, 1, 29, 0x700u);  // 0035fb4c andi at,sp,0x700
    I_ADDI(c, 2, 0, 1792);  // 0035fb50 addi v0,zero,0x700
    br = B_NE(c, 1, 2);  // 0035fb54 bne at,v0,0x0035f84c /0035fb58 nop
    ;
    if (br) { goto L_0035f84c; }
    ;  // 0035fb5c j 0x0035fbdc /0035fb60 nop
    goto L_0035fbdc;
L_0035fb64:;
    I_LHU(c, 2, 20, 20);  // 0035fb64 lhu v0,0x14(s4)
    I_LBU(c, 3, 20, 33);  // 0035fb68 lbu v1,0x21(s4)
    I_LHU(c, 4, 20, 30);  // 0035fb6c lhu a0,0x1e(s4)
    I_LBU(c, 5, 20, 36);  // 0035fb70 lbu a1,0x24(s4)
    I_LBU(c, 6, 20, 42);  // 0035fb74 lbu a2,0x2a(s4)
    ;  // 0035fb78 nop 
    I_SQ(c, 12, 29, 0);  // 0035fb7c sq t4,0x0(sp)
    I_ADDI(c, 10, 0, 6);  // 0035fb80 addi t2,zero,0x6
    I_SB(c, 3, 29, 0);  // 0035fb84 sb v1,0x0(sp)
    I_ADD(c, 2, 2, 11);  // 0035fb88 add v0,v0,t3
    I_SW(c, 2, 29, 4);  // 0035fb8c sw v0,0x4(sp)
    ;  // 0035fb90 nop 
    I_SQ(c, 13, 29, 16);  // 0035fb94 sq t5,0x10(sp)
    I_SRL(c, 5, 5, 2);  // 0035fb98 srl a1,a1,0x2
    I_SB(c, 5, 29, 16);  // 0035fb9c sb a1,0x10(sp)
    I_ADD(c, 4, 4, 11);  // 0035fba0 add a0,a0,t3
    I_SW(c, 4, 29, 20);  // 0035fba4 sw a0,0x14(sp)
    I_SLL(c, 5, 5, 2);  // 0035fba8 sll a1,a1,0x2
    I_SB(c, 5, 29, 30);  // 0035fbac sb a1,0x1e(sp)
    ;  // 0035fbb0 nop 
    I_SB(c, 6, 29, 28);  // 0035fbb4 sb a2,0x1c(sp)
    ;  // 0035fbb8 nop 
    I_SQ(c, 15, 29, 32);  // 0035fbbc sq t7,0x20(sp)
    I_ADDI(c, 30, 30, 48);  // 0035fbc0 addi s8,s8,0x30
    I_SB(c, 10, 29, 44);  // 0035fbc4 sb t2,0x2c(sp)
    I_ADDI(c, 29, 29, 48);  // 0035fbc8 addi sp,sp,0x30
    I_ANDI(c, 1, 29, 0x700u);  // 0035fbcc andi at,sp,0x700
    I_ADDI(c, 2, 0, 1792);  // 0035fbd0 addi v0,zero,0x700
    br = B_NE(c, 1, 2);  // 0035fbd4 bne at,v0,0x0035f84c /0035fbd8 nop
    ;
    if (br) { goto L_0035f84c; }
L_0035fbdc:;
    I_ANDI(c, 1, 29, 0x7ffu);  // 0035fbdc andi at,sp,0x7ff
    I_LUI(c, 4, 0x1000u);  // 0035fbe0 lui a0,0x1000
    I_ORI(c, 4, 4, 0xd000u);  // 0035fbe4 ori a0,a0,0xd000
    I_SUB(c, 2, 29, 1);  // 0035fbe8 sub v0,sp,at
L_0035fbec:;
    I_LW(c, 3, 4, 0);  // 0035fbec lw v1,0x0(a0)
    I_ANDI(c, 3, 3, 0x100u);  // 0035fbf0 andi v1,v1,0x100
    ;  // 0035fbf4 nop 
    ;  // 0035fbf8 nop 
    ;  // 0035fbfc nop 
    br = B_NE(c, 3, 0);  // 0035fc00 bne v1,zero,0x0035fbec /0035fc04 nop
    ;
    if (br) { goto L_0035fbec; }
    I_SW(c, 2, 4, 128);  // 0035fc08 sw v0,0x80(a0)
    I_SUB(c, 2, 30, 1);  // 0035fc0c sub v0,s8,at
    I_SW(c, 2, 4, 16);  // 0035fc10 sw v0,0x10(a0)
    I_SRL(c, 2, 1, 4);  // 0035fc14 srl v0,at,0x4
    I_SW(c, 2, 4, 32);  // 0035fc18 sw v0,0x20(a0)
    I_ORI(c, 2, 0, 0x100u);  // 0035fc1c ori v0,zero,0x100
    I_SW(c, 2, 4, 0);  // 0035fc20 sw v0,0x0(a0)
    I_SUB(c, 29, 29, 1);  // 0035fc24 sub sp,sp,at
    I_XORI(c, 29, 29, 0x800u);  // 0035fc28 j 0x0035f84c /0035fc2c xori sp,sp,0x800
    goto L_0035f84c;
L_0035fc30:;
    I_LHU(c, 1, 20, 56);  // 0035fc30 lhu at,0x38(s4)
    I_ADDI(c, 2, 31, 15328);  // 0035fc34 addi v0,ra,0x3be0
    I_ADD(c, 1, 1, 11);  // 0035fc38 add at,at,t3
    I_ADDI(c, 3, 0, 8);  // 0035fc3c addi v1,zero,0x8
    I_LD(c, 4, 1, 0);  // 0035fc40 ld a0,0x0(at)
    I_LD(c, 5, 1, 8);  // 0035fc44 ld a1,0x8(at)
    I_PEXTLH(c, 4, 4, 0);  // 0035fc48 pextlh a0,a0,zero
    I_PEXTLH(c, 5, 5, 0);  // 0035fc4c pextlh a1,a1,zero
L_0035fc50:;
    I_PSRAW(c, 4, 4, 10);  // 0035fc50 psraw a0,a0,0xa
    I_PSRAW(c, 5, 5, 10);  // 0035fc54 psraw a1,a1,0xa
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[4]; s.vf[4].u[0] = static_cast<uint32_t>(g.lo); s.vf[4].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[4].u[2] = static_cast<uint32_t>(g.hi); s.vf[4].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0035fc58 qmtc2 a0,vf4
    I_ADDI(c, 1, 1, 16);  // 0035fc5c addi at,at,0x10
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[5]; s.vf[5].u[0] = static_cast<uint32_t>(g.lo); s.vf[5].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[5].u[2] = static_cast<uint32_t>(g.hi); s.vf[5].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0035fc60 qmtc2 a1,vf5
    I_ADDI(c, 2, 2, 32);  // 0035fc64 addi v0,v0,0x20
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[4].u[0])) * 1.0f); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[4].u[1])) * 1.0f); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[4].u[2])) * 1.0f); s.vf[4].u[0] = r0; s.vf[4].u[1] = r1; s.vf[4].u[2] = r2; }  // 0035fc68 vitof0.xyz vf4,vf4
    I_LD(c, 4, 1, 0);  // 0035fc6c ld a0,0x0(at)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[5].u[0])) * 1.0f); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[5].u[1])) * 1.0f); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[5].u[2])) * 1.0f); s.vf[5].u[0] = r0; s.vf[5].u[1] = r1; s.vf[5].u[2] = r2; }  // 0035fc70 vitof0.xyz vf5,vf5
    I_LD(c, 5, 1, 8);  // 0035fc74 ld a1,0x8(at)
    I_PEXTLH(c, 4, 4, 0);  // 0035fc78 pextlh a0,a0,zero
    I_PEXTLH(c, 5, 5, 0);  // 0035fc7c pextlh a1,a1,zero
    I_SQC2(c, 4, 2, 0);  // 0035fc80 sqc2 vf4,0x0(v0)
    I_ADDI(c, 3, 3, -2);  // 0035fc84 addi v1,v1,-0x2
    br = B_GTZ(c, 3);  // 0035fc88 bgtz v1,0x0035fc50 /0035fc8c sqc2 vf5,0x10(v0)
    I_SQC2(c, 5, 2, 16);
    if (br) { goto L_0035fc50; }
    I_LQC2(c, 5, 31, 15360);  // 0035fc90 lqc2 vf5,0x3c00(ra)
    I_LQC2(c, 6, 31, 15376);  // 0035fc94 lqc2 vf6,0x3c10(ra)
    I_LQC2(c, 7, 31, 15392);  // 0035fc98 lqc2 vf7,0x3c20(ra)
    I_LQC2(c, 8, 31, 15408);  // 0035fc9c lqc2 vf8,0x3c30(ra)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[18])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[5]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 0035fca0 vmulax.xyzw ACC,vf18,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[19])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[5]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 0035fca4 vmadday.xyzw ACC,vf19,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[20])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[5]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 0035fca8 vmaddaz.xyzw ACC,vf20,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[5], r_); }  // 0035fcac vmaddw.xyzw vf5,vf21,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[18])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[6]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 0035fcb0 vmulax.xyzw ACC,vf18,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[19])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[6]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 0035fcb4 vmadday.xyzw ACC,vf19,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[20])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[6]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 0035fcb8 vmaddaz.xyzw ACC,vf20,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[6], r_); }  // 0035fcbc vmaddw.xyzw vf6,vf21,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; clip(s, s.vf[5].u[0], s.vf[5].u[1], s.vf[5].u[2], s.vf[5].u[3]); }  // 0035fcc0 vclipw.xyz vf5,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[18])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 0035fcc4 vmulax.xyzw ACC,vf18,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[19])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 0035fcc8 vmadday.xyzw ACC,vf19,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[20])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 0035fccc vmaddaz.xyzw ACC,vf20,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[7], r_); }  // 0035fcd0 vmaddw.xyzw vf7,vf21,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; clip(s, s.vf[6].u[0], s.vf[6].u[1], s.vf[6].u[2], s.vf[6].u[3]); }  // 0035fcd4 vclipw.xyz vf6,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[18])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[8]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 0035fcd8 vmulax.xyzw ACC,vf18,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[19])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[8]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 0035fcdc vmadday.xyzw ACC,vf19,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[20])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[8]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 0035fce0 vmaddaz.xyzw ACC,vf20,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[8], r_); }  // 0035fce4 vmaddw.xyzw vf8,vf21,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; clip(s, s.vf[7].u[0], s.vf[7].u[1], s.vf[7].u[2], s.vf[7].u[3]); }  // 0035fce8 vclipw.xyz vf7,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(ld4(s.vf[22])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.vf[5], r_); }  // 0035fcec vmul.xy vf5,vf5,vf22
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(ld4(s.vf[22])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.vf[6], r_); }  // 0035fcf0 vmul.xy vf6,vf6,vf22
    { VUState& s = rc::vu0_sync(); using namespace vun; clip(s, s.vf[8].u[0], s.vf[8].u[1], s.vf[8].u[2], s.vf[8].u[3]); }  // 0035fcf4 vclipw.xyz vf8,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(ld4(s.vf[22])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.vf[7], r_); }  // 0035fcf8 vmul.xy vf7,vf7,vf22
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(ld4(s.vf[22])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.vf[8], r_); }  // 0035fcfc vmul.xy vf8,vf8,vf22
    I_LQC2(c, 10, 31, 15424);  // 0035fd00 lqc2 vf10,0x3c40(ra)
    I_LQC2(c, 11, 31, 15440);  // 0035fd04 lqc2 vf11,0x3c50(ra)
    rc::cop2(c, 0x48419000u);  // 0035fd08 cfc2 at,vc2
    ;  // 0035fd0c nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; clip(s, s.vf[5].u[0], s.vf[5].u[1], s.vf[5].u[2], s.vf[5].u[3]); }  // 0035fd10 vclipw.xyz vf5,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; clip(s, s.vf[6].u[0], s.vf[6].u[1], s.vf[6].u[2], s.vf[6].u[3]); }  // 0035fd14 vclipw.xyz vf6,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; clip(s, s.vf[7].u[0], s.vf[7].u[1], s.vf[7].u[2], s.vf[7].u[3]); }  // 0035fd18 vclipw.xyz vf7,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; clip(s, s.vf[8].u[0], s.vf[8].u[1], s.vf[8].u[2], s.vf[8].u[3]); }  // 0035fd1c vclipw.xyz vf8,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[18])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[10]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 0035fd20 vmulax.xyzw ACC,vf18,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[19])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[10]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 0035fd24 vmadday.xyzw ACC,vf19,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[20])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[10]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 0035fd28 vmaddaz.xyzw ACC,vf20,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[5], r_); }  // 0035fd2c vmaddw.xyzw vf5,vf21,vf0
    rc::cop2(c, 0x48439000u);  // 0035fd30 cfc2 v1,vc2
    ;  // 0035fd34 nop 
    I_LQC2(c, 7, 31, 15456);  // 0035fd38 lqc2 vf7,0x3c60(ra)
    I_LQC2(c, 8, 31, 15472);  // 0035fd3c lqc2 vf8,0x3c70(ra)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[18])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[11]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 0035fd40 vmulax.xyzw ACC,vf18,vf11
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[19])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[11]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 0035fd44 vmadday.xyzw ACC,vf19,vf11
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[20])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[11]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 0035fd48 vmaddaz.xyzw ACC,vf20,vf11
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[6], r_); }  // 0035fd4c vmaddw.xyzw vf6,vf21,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; clip(s, s.vf[5].u[0], s.vf[5].u[1], s.vf[5].u[2], s.vf[5].u[3]); }  // 0035fd50 vclipw.xyz vf5,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[18])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 0035fd54 vmulax.xyzw ACC,vf18,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[19])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 0035fd58 vmadday.xyzw ACC,vf19,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[20])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 0035fd5c vmaddaz.xyzw ACC,vf20,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[7], r_); }  // 0035fd60 vmaddw.xyzw vf7,vf21,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; clip(s, s.vf[6].u[0], s.vf[6].u[1], s.vf[6].u[2], s.vf[6].u[3]); }  // 0035fd64 vclipw.xyz vf6,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[18])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[8]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 0035fd68 vmulax.xyzw ACC,vf18,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[19])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[8]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 0035fd6c vmadday.xyzw ACC,vf19,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[20])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[8]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 0035fd70 vmaddaz.xyzw ACC,vf20,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[8], r_); }  // 0035fd74 vmaddw.xyzw vf8,vf21,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; clip(s, s.vf[7].u[0], s.vf[7].u[1], s.vf[7].u[2], s.vf[7].u[3]); }  // 0035fd78 vclipw.xyz vf7,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(ld4(s.vf[22])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.vf[5], r_); }  // 0035fd7c vmul.xy vf5,vf5,vf22
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(ld4(s.vf[22])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.vf[6], r_); }  // 0035fd80 vmul.xy vf6,vf6,vf22
    { VUState& s = rc::vu0_sync(); using namespace vun; clip(s, s.vf[8].u[0], s.vf[8].u[1], s.vf[8].u[2], s.vf[8].u[3]); }  // 0035fd84 vclipw.xyz vf8,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(ld4(s.vf[22])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.vf[7], r_); }  // 0035fd88 vmul.xy vf7,vf7,vf22
    I_SRL(c, 5, 1, 6);  // 0035fd8c srl a1,at,0x6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(ld4(s.vf[22])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.vf[8], r_); }  // 0035fd90 vmul.xy vf8,vf8,vf22
    I_SRL(c, 6, 1, 12);  // 0035fd94 srl a2,at,0xc
    I_SRL(c, 7, 1, 18);  // 0035fd98 srl a3,at,0x12
    I_AND(c, 1, 1, 5);  // 0035fd9c and at,at,a1
    I_AND(c, 6, 6, 7);  // 0035fda0 and a2,a2,a3
    ;  // 0035fda4 nop 
    rc::cop2(c, 0x48429000u);  // 0035fda8 cfc2 v0,vc2
    I_AND(c, 1, 1, 6);  // 0035fdac and at,at,a2
    { VUState& s = rc::vu0_sync(); using namespace vun; clip(s, s.vf[5].u[0], s.vf[5].u[1], s.vf[5].u[2], s.vf[5].u[3]); }  // 0035fdb0 vclipw.xyz vf5,vf5
    ;  // 0035fdb4 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; clip(s, s.vf[6].u[0], s.vf[6].u[1], s.vf[6].u[2], s.vf[6].u[3]); }  // 0035fdb8 vclipw.xyz vf6,vf6
    I_SRL(c, 5, 2, 6);  // 0035fdbc srl a1,v0,0x6
    { VUState& s = rc::vu0_sync(); using namespace vun; clip(s, s.vf[7].u[0], s.vf[7].u[1], s.vf[7].u[2], s.vf[7].u[3]); }  // 0035fdc0 vclipw.xyz vf7,vf7
    I_SRL(c, 6, 2, 12);  // 0035fdc4 srl a2,v0,0xc
    { VUState& s = rc::vu0_sync(); using namespace vun; clip(s, s.vf[8].u[0], s.vf[8].u[1], s.vf[8].u[2], s.vf[8].u[3]); }  // 0035fdc8 vclipw.xyz vf8,vf8
    I_SRL(c, 7, 2, 18);  // 0035fdcc srl a3,v0,0x12
    I_AND(c, 2, 2, 5);  // 0035fdd0 and v0,v0,a1
    I_AND(c, 6, 6, 7);  // 0035fdd4 and a2,a2,a3
    I_AND(c, 2, 2, 6);  // 0035fdd8 and v0,v0,a2
    ;  // 0035fddc nop 
    I_AND(c, 1, 1, 2);  // 0035fde0 and at,at,v0
    ;  // 0035fde4 nop 
    I_ANDI(c, 1, 1, 0x3fu);  // 0035fde8 andi at,at,0x3f
    ;  // 0035fdec nop 
    br = B_NE(c, 1, 0);  // 0035fdf0 bne at,zero,0x0035f84c /0035fdf4 cfc2 a0,vc2
    rc::cop2(c, 0x48449000u);
    if (br) { goto L_0035f84c; }
    I_OR(c, 3, 3, 4);  // 0035fdf8 or v1,v1,a0
    ;  // 0035fdfc nop 
    br = B_EQ(c, 3, 0);  // 0035fe00 beq v1,zero,0x0035f944 /0035fe04 qmfc2 at,vf1
    { const VUState& s = rc::vu0_xfer(false); c.gpr[1].lo = (static_cast<uint64_t>(s.vf[1].u[1]) << 32) | s.vf[1].u[0]; c.gpr[1].hi = (static_cast<uint64_t>(s.vf[1].u[3]) << 32) | s.vf[1].u[2]; }
    if (!br && mrp::world_native_on() && mrp::world_state_check() == 0 && mrp::world_sides_on() && (c.gpr[3].lo & 0x820820u) == 0 &&
        (c.r32(17) == 0x70003efcu ||
         (rd<uint8_t>(c.r32(20) + 0x27u) == 0 && static_cast<int32_t>(c.gpr[1].lo) > rd<int32_t>(0x70003f00u))))
        br = true;
    if (br) { goto L_0035f944; }
    I_LBU(c, 3, 20, 53);  // 0035fe08 lbu v1,0x35(s4)
    ;  // 0035fe0c nop 
    I_LHU(c, 4, 20, 54);  // 0035fe10 lhu a0,0x36(s4)
    I_ADDI(c, 5, 31, 13310);  // 0035fe14 addi a1,ra,0x33fe
    br = B_NE(c, 3, 0);  // 0035fe18 bne v1,zero,0x0035fe28 /0035fe1c ori v1,zero,0xffff
    I_ORI(c, 3, 0, 0xffffu);
    if (br) { goto L_0035fe28; }
    br = B_EQ(c, 3, 4);  // 0035fe20 beq v1,a0,0x0035fe40 /0035fe24 nop
    ;
    if (br) { goto L_0035fe40; }
L_0035fe28:;
    br = B_EQ(c, 16, 5);  // 0035fe28 beq s0,a1,0x0035fe40 /0035fe2c lw v1,0x3f10(ra)
    I_LW(c, 3, 31, 16144);
    if (br) { goto L_0035fe40; }
    I_SUB(c, 3, 19, 3);  // 0035fe30 sub v1,s3,v1
    I_SRL(c, 3, 3, 6);  // 0035fe34 srl v1,v1,0x6
    I_SH(c, 3, 16, 0);  // 0035fe38 sh v1,0x0(s0)
    I_ADDI(c, 16, 16, 2);  // 0035fe3c addi s0,s0,0x2
L_0035fe40:;
    { const VUState& s = rc::vu0_xfer(false); c.gpr[1].lo = (static_cast<uint64_t>(s.vf[1].u[1]) << 32) | s.vf[1].u[0]; c.gpr[1].hi = (static_cast<uint64_t>(s.vf[1].u[3]) << 32) | s.vf[1].u[2]; }  // 0035fe40 qmfc2 at,vf1
    I_ADDI(c, 2, 31, 16124);  // 0035fe44 addi v0,ra,0x3efc
    br = B_EQ(c, 2, 17);  // 0035fe48 beq v0,s1,0x0035f84c /0035fe4c sw s3,0x0(s1)
    I_SW(c, 19, 17, 0);
    if (br) { goto L_0035f84c; }
    I_ADDI(c, 17, 17, 4);  // 0035fe50 addi s1,s1,0x4
    I_DSRA32(c, 2, 1, 0);  // 0035fe54 dsra32 v0,at,0x0
    I_SUB(c, 6, 10, 2);  // 0035fe58 sub a2,t2,v0
    ;  // 0035fe5c nop 
    br = B_LTZ(c, 6);  // 0035fe60 bltz a2,0x0035fea8 /0035fe64 nop
    ;
    if (br) { goto L_0035fea8; }
    I_LHU(c, 7, 20, 46);  // 0035fe68 lhu a3,0x2e(s4)
    I_ADDI(c, 8, 31, 14200);  // 0035fe6c addi t0,ra,0x3778
    br = B_EQ(c, 8, 18);  // 0035fe70 beq t0,s2,0x0035fea8 /0035fe74 lhu t0,0x2c(s4)
    I_LHU(c, 8, 20, 44);
    if (br) { goto L_0035fea8; }
    I_ADD(c, 7, 7, 11);  // 0035fe78 add a3,a3,t3
    ;  // 0035fe7c nop 
    I_SW(c, 7, 18, 0);  // 0035fe80 sw a3,0x0(s2)
    I_SW(c, 8, 18, 4);  // 0035fe84 sw t0,0x4(s2)
    I_LHU(c, 7, 20, 28);  // 0035fe88 lhu a3,0x1c(s4)
    I_LBU(c, 8, 20, 40);  // 0035fe8c lbu t0,0x28(s4)
    I_ADD(c, 7, 7, 11);  // 0035fe90 add a3,a3,t3
    ;  // 0035fe94 nop 
    I_SW(c, 7, 18, 896);  // 0035fe98 sw a3,0x380(s2)
    I_SW(c, 8, 18, 900);  // 0035fe9c sw t0,0x384(s2)
    I_ADDI(c, 18, 18, 8);  // 0035fea0 addi s2,s2,0x8
    ;  // 0035fea4 nop 
L_0035fea8:;
    ;  // 0035fea8 j 0x0035f84c /0035feac nop
    goto L_0035f84c;
L_0035feb0:;
    c.set32(1, static_cast<int32_t>(hi(G.tfrag_chain_tmpl)));  // 0035feb0 lui at,0x1b
    I_ADDIU(c, 1, 1, lo(G.tfrag_chain_tmpl));  // 0035feb4 addiu at,at,-0x37c0
    I_LQ(c, 2, 1, 0);  // 0035feb8 lq v0,0x0(at)
    I_LQ(c, 3, 1, 16);  // 0035febc lq v1,0x10(at)
    I_LQ(c, 4, 1, 32);  // 0035fec0 lq a0,0x20(at)
    I_LQ(c, 5, 1, 48);  // 0035fec4 lq a1,0x30(at)
    I_SQ(c, 2, 29, 0);  // 0035fec8 sq v0,0x0(sp)
    I_SQ(c, 3, 29, 16);  // 0035fecc sq v1,0x10(sp)
    I_SQ(c, 4, 29, 32);  // 0035fed0 sq a0,0x20(sp)
    I_SQ(c, 5, 29, 48);  // 0035fed4 sq a1,0x30(sp)
    I_ADDI(c, 29, 29, 64);  // 0035fed8 addi sp,sp,0x40
    I_ADDI(c, 30, 30, 64);  // 0035fedc addi s8,s8,0x40
    I_ANDI(c, 1, 29, 0x7ffu);  // 0035fee0 andi at,sp,0x7ff
    I_LUI(c, 4, 0x1000u);  // 0035fee4 lui a0,0x1000
    I_ORI(c, 4, 4, 0xd000u);  // 0035fee8 ori a0,a0,0xd000
    I_SUB(c, 2, 29, 1);  // 0035feec sub v0,sp,at
L_0035fef0:;
    I_LW(c, 3, 4, 0);  // 0035fef0 lw v1,0x0(a0)
    I_ANDI(c, 3, 3, 0x100u);  // 0035fef4 andi v1,v1,0x100
    ;  // 0035fef8 nop 
    ;  // 0035fefc nop 
    ;  // 0035ff00 nop 
    br = B_NE(c, 3, 0);  // 0035ff04 bne v1,zero,0x0035fef0 /0035ff08 nop
    ;
    if (br) { goto L_0035fef0; }
    I_SW(c, 2, 4, 128);  // 0035ff0c sw v0,0x80(a0)
    I_SUB(c, 2, 30, 1);  // 0035ff10 sub v0,s8,at
    I_SW(c, 2, 4, 16);  // 0035ff14 sw v0,0x10(a0)
    I_SRL(c, 2, 1, 4);  // 0035ff18 srl v0,at,0x4
    I_SW(c, 2, 4, 32);  // 0035ff1c sw v0,0x20(a0)
    I_ORI(c, 2, 0, 0x100u);  // 0035ff20 ori v0,zero,0x100
    I_SW(c, 2, 4, 0);  // 0035ff24 sw v0,0x0(a0)
    I_SUB(c, 29, 29, 1);  // 0035ff28 sub sp,sp,at
    I_XORI(c, 29, 29, 0x800u);  // 0035ff2c xori sp,sp,0x800
    ;  // 0035ff30 nop 
    I_SW(c, 0, 18, 0);  // 0035ff34 sw zero,0x0(s2)
    I_SW(c, 0, 18, 896);  // 0035ff38 sw zero,0x380(s2)
    I_ADDI(c, 1, 0, -1);  // 0035ff3c addi at,zero,-0x1
    I_SH(c, 1, 16, 0);  // 0035ff40 sh at,0x0(s0)
    I_LUI(c, 4, 0x1000u);  // 0035ff44 lui a0,0x1000
    I_ORI(c, 4, 4, 0xd000u);  // 0035ff48 ori a0,a0,0xd000
L_0035ff4c:;
    I_LW(c, 3, 4, 0);  // 0035ff4c lw v1,0x0(a0)
    I_ANDI(c, 3, 3, 0x100u);  // 0035ff50 andi v1,v1,0x100
    br = B_EQ(c, 3, 0);  // 0035ff54 beq v1,zero,0x0035ff80 /0035ff58 addi v1,zero,0x10
    I_ADDI(c, 3, 0, 16);
    if (br) { goto L_0035ff80; }
L_0035ff5c:;
    ;  // 0035ff5c nop 
    I_ADDI(c, 3, 3, -1);  // 0035ff60 addi v1,v1,-0x1
    ;  // 0035ff64 nop 
    ;  // 0035ff68 nop 
    ;  // 0035ff6c nop 
    br = B_NE(c, 3, 0);  // 0035ff70 bne v1,zero,0x0035ff5c /0035ff74 nop
    ;
    if (br) { goto L_0035ff5c; }
    ;  // 0035ff78 j 0x0035ff4c /0035ff7c nop
    goto L_0035ff4c;
L_0035ff80:;
    c.set32(2, static_cast<int32_t>(hi(G.tfrag_end_queue)));  // 0035ff80 lui v0,0x22
    I_ADDIU(c, 2, 2, lo(G.tfrag_end_queue));  // 0035ff84 addiu v0,v0,0x6600
    I_SW(c, 2, 4, 16);  // 0035ff88 sw v0,0x10(a0)
    I_ADDI(c, 2, 0, 14208);  // 0035ff8c addi v0,zero,0x3780
    I_SW(c, 2, 4, 128);  // 0035ff90 sw v0,0x80(a0)
    I_ADDI(c, 2, 0, 56);  // 0035ff94 addi v0,zero,0x38
    I_SW(c, 2, 4, 32);  // 0035ff98 sw v0,0x20(a0)
    I_ORI(c, 2, 0, 0x100u);  // 0035ff9c ori v0,zero,0x100
    I_SW(c, 2, 4, 0);  // 0035ffa0 sw v0,0x0(a0)
    ;  // 0035ffa4 nop 
L_0035ffa8:;
    I_LW(c, 3, 4, 0);  // 0035ffa8 lw v1,0x0(a0)
    I_ANDI(c, 3, 3, 0x100u);  // 0035ffac andi v1,v1,0x100
    br = B_EQ(c, 3, 0);  // 0035ffb0 beq v1,zero,0x0035ffdc /0035ffb4 addi v1,zero,0x10
    I_ADDI(c, 3, 0, 16);
    if (br) { goto L_0035ffdc; }
L_0035ffb8:;
    ;  // 0035ffb8 nop 
    I_ADDI(c, 3, 3, -1);  // 0035ffbc addi v1,v1,-0x1
    ;  // 0035ffc0 nop 
    ;  // 0035ffc4 nop 
    ;  // 0035ffc8 nop 
    br = B_NE(c, 3, 0);  // 0035ffcc bne v1,zero,0x0035ffb8 /0035ffd0 nop
    ;
    if (br) { goto L_0035ffb8; }
    ;  // 0035ffd4 j 0x0035ffa8 /0035ffd8 nop
    goto L_0035ffa8;
L_0035ffdc:;
    I_ADDI(c, 16, 31, 15616);  // 0035ffdc addi s0,ra,0x3d00
    ;  // 0035ffe0 nop 
    br = B_EQ(c, 16, 17);  // 0035ffe4 beq s0,s1,0x00360208 /0035ffe8 nop
    ;
    if (br) { goto L_00360208; }
    I_SQ(c, 0, 29, 0);  // 0035ffec sq zero,0x0(sp)
    c.set32(2, static_cast<int32_t>(hi(G.tfrag_vu1b_size)));  // 0035fff0 lui v0,0x10
    I_ADDIU(c, 2, 2, lo(G.tfrag_vu1b_size));  // 0035fff4 addiu v0,v0,0x7110
    c.set32(1, static_cast<int32_t>(hi(G.tfrag_vu1b)));  // 0035fff8 lui at,0x10
    I_ADDIU(c, 1, 1, lo(G.tfrag_vu1b));  // 0035fffc addiu at,at,0x7120
    I_LW(c, 2, 2, 0);  // 00360000 lw v0,0x0(v0)
    I_SW(c, 1, 29, 4);  // 00360004 sw at,0x4(sp)
    I_LUI(c, 1, 0x3000u);  // 00360008 lui at,0x3000
    I_SW(c, 1, 29, 0);  // 0036000c sw at,0x0(sp)
    I_ADDI(c, 30, 30, 16);  // 00360010 addi s8,s8,0x10
    I_SH(c, 2, 29, 0);  // 00360014 sh v0,0x0(sp)
    I_ADDI(c, 29, 29, 16);  // 00360018 addi sp,sp,0x10
    c.set32(1, static_cast<int32_t>(hi(G.depth_range3)));  // 0036001c lui at,0x29
    I_ADDIU(c, 1, 1, lo(G.depth_range3));  // 00360020 addiu at,at,-0x2f80
    I_ADDI(c, 2, 0, 17);  // 00360024 addi v0,zero,0x11
    ;  // 00360028 nop 
L_0036002c:;
    I_LQ(c, 3, 1, 0);  // 0036002c lq v1,0x0(at)
    world_lod_tfrag_morph(c);
    I_ADDI(c, 1, 1, 16);  // 00360030 addi at,at,0x10
    I_ADDI(c, 2, 2, -1);  // 00360034 addi v0,v0,-0x1
    I_ADDI(c, 30, 30, 16);  // 00360038 addi s8,s8,0x10
    I_SQ(c, 3, 29, 0);  // 0036003c sq v1,0x0(sp)
    I_ADDI(c, 29, 29, 16);  // 00360040 addi sp,sp,0x10
    br = B_GTZ(c, 2);  // 00360044 bgtz v0,0x0036002c /00360048 nop
    ;
    if (br) { goto L_0036002c; }
L_0036004c:;
    br = B_EQ(c, 16, 17);  // 0036004c beq s0,s1,0x00360148 /00360050 lw s4,0x0(s0)
    I_LW(c, 20, 16, 0);
    if (br) { goto L_00360148; }
    I_ADDI(c, 16, 16, 4);  // 00360054 addi s0,s0,0x4
    I_ADDI(c, 10, 0, 2);  // 00360058 addi t2,zero,0x2
    I_LW(c, 11, 20, 16);  // 0036005c lw t3,0x10(s4)
    I_LHU(c, 2, 20, 22);  // 00360060 lhu v0,0x16(s4)
    I_LBU(c, 3, 20, 32);  // 00360064 lbu v1,0x20(s4)
    I_LHU(c, 4, 20, 30);  // 00360068 lhu a0,0x1e(s4)
    I_LBU(c, 5, 20, 38);  // 0036006c lbu a1,0x26(s4)
    I_LBU(c, 6, 20, 42);  // 00360070 lbu a2,0x2a(s4)
    I_SQ(c, 12, 29, 0);  // 00360074 sq t4,0x0(sp)
    ;  // 00360078 nop 
    I_SB(c, 3, 29, 0);  // 0036007c sb v1,0x0(sp)
    I_ADD(c, 2, 2, 11);  // 00360080 add v0,v0,t3
    I_SW(c, 2, 29, 4);  // 00360084 sw v0,0x4(sp)
    ;  // 00360088 nop 
    I_LHU(c, 2, 20, 26);  // 0036008c lhu v0,0x1a(s4)
    I_LBU(c, 3, 20, 35);  // 00360090 lbu v1,0x23(s4)
    I_SQ(c, 12, 29, 16);  // 00360094 sq t4,0x10(sp)
    ;  // 00360098 nop 
    I_SB(c, 3, 29, 16);  // 0036009c sb v1,0x10(sp)
    I_ADD(c, 2, 2, 11);  // 003600a0 add v0,v0,t3
    I_SW(c, 2, 29, 20);  // 003600a4 sw v0,0x14(sp)
    ;  // 003600a8 nop 
    I_SQ(c, 13, 29, 32);  // 003600ac sq t5,0x20(sp)
    I_SRL(c, 5, 5, 2);  // 003600b0 srl a1,a1,0x2
    I_SB(c, 5, 29, 32);  // 003600b4 sb a1,0x20(sp)
    I_ADD(c, 4, 4, 11);  // 003600b8 add a0,a0,t3
    I_SW(c, 4, 29, 36);  // 003600bc sw a0,0x24(sp)
    I_SLL(c, 5, 5, 2);  // 003600c0 sll a1,a1,0x2
    I_SB(c, 5, 29, 46);  // 003600c4 sb a1,0x2e(sp)
    ;  // 003600c8 nop 
    I_SB(c, 6, 29, 44);  // 003600cc sb a2,0x2c(sp)
    ;  // 003600d0 nop 
    I_SQ(c, 15, 29, 48);  // 003600d4 sq t7,0x30(sp)
    I_ADDI(c, 30, 30, 64);  // 003600d8 addi s8,s8,0x40
    I_SB(c, 10, 29, 60);  // 003600dc sb t2,0x3c(sp)
    I_ADDI(c, 29, 29, 64);  // 003600e0 addi sp,sp,0x40
    I_ANDI(c, 1, 29, 0x700u);  // 003600e4 andi at,sp,0x700
    I_ADDI(c, 2, 0, 1792);  // 003600e8 addi v0,zero,0x700
    br = B_NE(c, 1, 2);  // 003600ec bne at,v0,0x0036004c /003600f0 nop
    ;
    if (br) { goto L_0036004c; }
    I_ANDI(c, 1, 29, 0x7ffu);  // 003600f4 andi at,sp,0x7ff
    I_LUI(c, 4, 0x1000u);  // 003600f8 lui a0,0x1000
    I_ORI(c, 4, 4, 0xd000u);  // 003600fc ori a0,a0,0xd000
    I_SUB(c, 2, 29, 1);  // 00360100 sub v0,sp,at
L_00360104:;
    I_LW(c, 3, 4, 0);  // 00360104 lw v1,0x0(a0)
    I_ANDI(c, 3, 3, 0x100u);  // 00360108 andi v1,v1,0x100
    ;  // 0036010c nop 
    ;  // 00360110 nop 
    ;  // 00360114 nop 
    br = B_NE(c, 3, 0);  // 00360118 bne v1,zero,0x00360104 /0036011c nop
    ;
    if (br) { goto L_00360104; }
    I_SW(c, 2, 4, 128);  // 00360120 sw v0,0x80(a0)
    I_SUB(c, 2, 30, 1);  // 00360124 sub v0,s8,at
    I_SW(c, 2, 4, 16);  // 00360128 sw v0,0x10(a0)
    I_SRL(c, 2, 1, 4);  // 0036012c srl v0,at,0x4
    I_SW(c, 2, 4, 32);  // 00360130 sw v0,0x20(a0)
    I_ORI(c, 2, 0, 0x100u);  // 00360134 ori v0,zero,0x100
    I_SW(c, 2, 4, 0);  // 00360138 sw v0,0x0(a0)
    I_SUB(c, 29, 29, 1);  // 0036013c sub sp,sp,at
    I_XORI(c, 29, 29, 0x800u);  // 00360140 j 0x0036004c /00360144 xori sp,sp,0x800
    goto L_0036004c;
L_00360148:;
    c.set32(1, static_cast<int32_t>(hi(G.tfrag_chain_tmpl)));  // 00360148 lui at,0x1b
    I_ADDIU(c, 1, 1, lo(G.tfrag_chain_tmpl));  // 0036014c addiu at,at,-0x37c0
    I_LQ(c, 2, 1, 0);  // 00360150 lq v0,0x0(at)
    I_LQ(c, 3, 1, 16);  // 00360154 lq v1,0x10(at)
    I_LQ(c, 4, 1, 32);  // 00360158 lq a0,0x20(at)
    I_LQ(c, 5, 1, 48);  // 0036015c lq a1,0x30(at)
    I_SQ(c, 2, 29, 0);  // 00360160 sq v0,0x0(sp)
    I_SQ(c, 3, 29, 16);  // 00360164 sq v1,0x10(sp)
    I_SQ(c, 4, 29, 32);  // 00360168 sq a0,0x20(sp)
    I_SQ(c, 5, 29, 48);  // 0036016c sq a1,0x30(sp)
    I_ADDI(c, 29, 29, 64);  // 00360170 addi sp,sp,0x40
    I_ADDI(c, 30, 30, 64);  // 00360174 addi s8,s8,0x40
    I_ANDI(c, 1, 29, 0x7ffu);  // 00360178 andi at,sp,0x7ff
    I_LUI(c, 4, 0x1000u);  // 0036017c lui a0,0x1000
    I_ORI(c, 4, 4, 0xd000u);  // 00360180 ori a0,a0,0xd000
    I_SUB(c, 2, 29, 1);  // 00360184 sub v0,sp,at
L_00360188:;
    I_LW(c, 3, 4, 0);  // 00360188 lw v1,0x0(a0)
    I_ANDI(c, 3, 3, 0x100u);  // 0036018c andi v1,v1,0x100
    ;  // 00360190 nop 
    ;  // 00360194 nop 
    ;  // 00360198 nop 
    br = B_NE(c, 3, 0);  // 0036019c bne v1,zero,0x00360188 /003601a0 nop
    ;
    if (br) { goto L_00360188; }
    I_SW(c, 2, 4, 128);  // 003601a4 sw v0,0x80(a0)
    I_SUB(c, 2, 30, 1);  // 003601a8 sub v0,s8,at
    I_SW(c, 2, 4, 16);  // 003601ac sw v0,0x10(a0)
    I_SRL(c, 2, 1, 4);  // 003601b0 srl v0,at,0x4
    I_SW(c, 2, 4, 32);  // 003601b4 sw v0,0x20(a0)
    I_ORI(c, 2, 0, 0x100u);  // 003601b8 ori v0,zero,0x100
    I_SW(c, 2, 4, 0);  // 003601bc sw v0,0x0(a0)
    I_SUB(c, 29, 29, 1);  // 003601c0 sub sp,sp,at
    I_XORI(c, 29, 29, 0x800u);  // 003601c4 xori sp,sp,0x800
    ;  // 003601c8 nop 
    I_LUI(c, 4, 0x1000u);  // 003601cc lui a0,0x1000
    I_ORI(c, 4, 4, 0xd000u);  // 003601d0 ori a0,a0,0xd000
L_003601d4:;
    I_LW(c, 3, 4, 0);  // 003601d4 lw v1,0x0(a0)
    I_ANDI(c, 3, 3, 0x100u);  // 003601d8 andi v1,v1,0x100
    br = B_EQ(c, 3, 0);  // 003601dc beq v1,zero,0x00360208 /003601e0 addi v1,zero,0x10
    I_ADDI(c, 3, 0, 16);
    if (br) { goto L_00360208; }
L_003601e4:;
    ;  // 003601e4 nop 
    I_ADDI(c, 3, 3, -1);  // 003601e8 addi v1,v1,-0x1
    ;  // 003601ec nop 
    ;  // 003601f0 nop 
    ;  // 003601f4 nop 
    br = B_NE(c, 3, 0);  // 003601f8 bne v1,zero,0x003601e4 /003601fc nop
    ;
    if (br) { goto L_003601e4; }
    ;  // 00360200 j 0x003601d4 /00360204 nop
    goto L_003601d4;
L_00360208:;
    I_SW(c, 30, 28, static_cast<int32_t>(G.packet_cursor - t.gp));  // 00360208 sw s8,0x3cd8(gp)
    ;  // 0036020c nop 
    I_LUI(c, 1, 0x7000u);  // 00360210 lui at,0x7000
    I_LD(c, 31, 1, 16376);  // 00360214 ld ra,0x3ff8(at)
    I_LD(c, 30, 1, 16368);  // 00360218 ld s8,0x3ff0(at)
    I_LD(c, 29, 1, 16360);  // 0036021c ld sp,0x3fe8(at)
    I_LD(c, 23, 1, 16352);  // 00360220 ld s7,0x3fe0(at)
    I_LD(c, 22, 1, 16344);  // 00360224 ld s6,0x3fd8(at)
    I_LD(c, 21, 1, 16336);  // 00360228 ld s5,0x3fd0(at)
    I_LD(c, 20, 1, 16328);  // 0036022c ld s4,0x3fc8(at)
    I_LD(c, 19, 1, 16320);  // 00360230 ld s3,0x3fc0(at)
    I_LD(c, 18, 1, 16312);  // 00360234 ld s2,0x3fb8(at)
    I_LD(c, 17, 1, 16304);  // 00360238 ld s1,0x3fb0(at)
    I_LD(c, 16, 1, 16296);  // 0036023c ld s0,0x3fa8(at)
    ;  // 00360240 jr ra /00360244 nop
    return;
    // (not reached: the last block jumps back or returns)
}

// The visible entries' textures (rac1's 0x294f90): a flag per texture (scratchpad 0x3c00) for each entry of the
// visible list that passes VU0's depth test.
// orig: L1:0x00360248 (L22 0x36d740, front 0x2f00a8)
void world_tfrag_visible_textures(Ctx& c) {
    const ImageTable& t = image_row("world_tfrag_visible_textures");
    const ImageTable::Globals& G = t.g;
    (void)G;
    bool br = false; (void)br;
    I_LUI(c, 1, 0x7000u);  // 00360248 lui at,0x7000
    ;  // 0036024c nop 
    I_ADDI(c, 14, 1, 13312);  // 00360250 addi t6,at,0x3400
    I_ADDI(c, 15, 1, 15360);  // 00360254 addi t7,at,0x3c00
    I_LUI(c, 1, 0x3f00u);  // 00360258 lui at,0x3f00
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[22].u[0] = static_cast<uint32_t>(g.lo); s.vf[22].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[22].u[2] = static_cast<uint32_t>(g.hi); s.vf[22].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0036025c qmtc2 at,vf22
    I_ADDI(c, 1, 15, 0);  // 00360260 addi at,t7,0x0
    I_ADDI(c, 2, 15, 192);  // 00360264 addi v0,t7,0xc0
L_00360268:;
    I_SQ(c, 0, 1, 0);  // 00360268 sq zero,0x0(at)
    ;  // 0036026c nop 
    I_SQ(c, 0, 1, 16);  // 00360270 sq zero,0x10(at)
    I_ADDI(c, 1, 1, 32);  // 00360274 addi at,at,0x20
    ;  // 00360278 nop 
    br = B_NE(c, 1, 2);  // 0036027c bne at,v0,0x00360268 /00360280 nop
    ;
    if (br) { goto L_00360268; }
L_00360284:;
    I_LW(c, 12, 14, 0);  // 00360284 lw t4,0x0(t6)
    I_LW(c, 13, 14, 4);  // 00360288 lw t5,0x4(t6)
    br = B_EQ(c, 12, 0);  // 0036028c beq t4,zero,0x003603ac /00360290 addi t6,t6,0x8
    I_ADDI(c, 14, 14, 8);
    if (br) { goto L_003603ac; }
    I_SLL(c, 13, 13, 4);  // 00360294 sll t5,t5,0x4
    I_ADD(c, 13, 13, 12);  // 00360298 add t5,t5,t4
L_0036029c:;
    br = B_EQ(c, 12, 13);  // 0036029c beq t4,t5,0x00360284 /003602a0 lqc2 vf1,0x0(t4)
    I_LQC2(c, 1, 12, 0);
    if (br) { goto L_00360284; }
    I_LHU(c, 3, 12, 12);  // 003602a4 lhu v1,0xc(t4)
    I_ADDI(c, 12, 12, 16);  // 003602a8 addi t4,t4,0x10
    I_LBU(c, 2, 12, -2);  // 003602ac lbu v0,-0x2(t4)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(ld4(s.vf[28])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[2], r_); }  // 003602b0 vsub.xyz vf2,vf1,vf28
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[3]; s.vf[3].u[0] = static_cast<uint32_t>(g.lo); s.vf[3].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[3].u[2] = static_cast<uint32_t>(g.hi); s.vf[3].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 003602b4 qmtc2 v1,vf3
    I_LBU(c, 1, 12, -1);  // 003602b8 lbu at,-0x1(t4)
    I_DSLL32(c, 2, 2, 7);  // 003602bc dsll32 v0,v0,0x7
    ;  // 003602c0 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[3].u[0])) * 1.0f); s.vf[3].u[0] = r0; }  // 003602c4 vitof0.x vf3,vf3
    I_ADD(c, 1, 1, 15);  // 003602c8 add at,at,t7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[29])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 003602cc vmulax.xyz ACC,vf29,vf2
    I_LB(c, 4, 1, 0);  // 003602d0 lb a0,0x0(at)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[30])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.acc, r_); }  // 003602d4 vmadday.xyz ACC,vf30,vf2
    ;  // 003602d8 nop 
    br = B_LTZ(c, 4);  // 003602dc bltz a0,0x0036029c /003602e0 vmaddz.xyz vf2,vf31,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[31])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.vf[2], r_); }
    if (br) { goto L_0036029c; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[3]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vsub(a_, b_)); st4m<2>(s.vf[3], r_); }  // 003602e4 vsubx.y vf3,vf0,vf3
    ;  // 003602e8 nop 
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[2]; s.vf[10].u[0] = static_cast<uint32_t>(g.lo); s.vf[10].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[10].u[2] = static_cast<uint32_t>(g.hi); s.vf[10].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 003602ec qmtc2 v0,vf10
    ;  // 003602f0 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[26])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[3]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.vf[6], r_); }  // 003602f4 vmulx.xy vf6,vf26,vf3
    ;  // 003602f8 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[10].u[1])) * 1.0f); s.vf[10].u[1] = r1; }  // 003602fc vitof0.y vf10,vf10
    ;  // 00360300 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 2)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vadd(a_, b_)); st4m<3>(s.vf[4], r_); }  // 00360304 vaddz.xy vf4,vf3,vf2
    ;  // 00360308 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[24])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 2)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.vf[5], r_); }  // 0036030c vmulz.xy vf5,vf24,vf2
    ;  // 00360310 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = (s.vf[2].u[0] & 0x7fffffffu); const uint32_t r1 = (s.vf[2].u[1] & 0x7fffffffu); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; }  // 00360314 vabs.xy vf2,vf2
    ;  // 00360318 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[10])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[22]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vmul(a_, b_)); st4m<2>(s.vf[11], r_); }  // 0036031c vmulx.y vf11,vf10,vf22
    ;  // 00360320 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(ld4(s.vf[10])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vsub(a_, b_)); st4m<3>(s.vf[3], r_); }  // 00360324 vsub.xy vf3,vf4,vf10
    ;  // 00360328 nop 
    ;  // 0036032c nop 
    ;  // 00360330 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(ld4(s.vf[6])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vsub(a_, b_)); st4m<3>(s.vf[2], r_); }  // 00360334 vsub.xy vf2,vf2,vf6
    ;  // 00360338 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(ld4(s.vf[11])); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vsub(a_, b_)); st4m<2>(s.vf[4], r_); }  // 0036033c vsub.y vf4,vf4,vf11
    ;  // 00360340 nop 
    ;  // 00360344 nop 
    ;  // 00360348 nop 
    { const VUState& s = rc::vu0_xfer(false); c.gpr[2].lo = (static_cast<uint64_t>(s.vf[3].u[1]) << 32) | s.vf[3].u[0]; c.gpr[2].hi = (static_cast<uint64_t>(s.vf[3].u[3]) << 32) | s.vf[3].u[2]; }  // 0036034c qmfc2 v0,vf3
    ;  // 00360350 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(ld4(s.vf[2])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vsub(a_, b_)); st4m<3>(s.vf[2], r_); }  // 00360354 vsub.xy vf2,vf5,vf2
    ;  // 00360358 nop 
    br = B_GEZ(c, 2);  // 0036035c bgez v0,0x0036029c /00360360 dsll32 v0,v0,0x0
    I_DSLL32(c, 2, 2, 0);
    if (br) { goto L_0036029c; }
    br = B_LTZ(c, 2);  // 00360364 bltz v0,0x0036029c /00360368 nop
    ;
    if (br) { goto L_0036029c; }
    { const VUState& s = rc::vu0_xfer(false); c.gpr[3].lo = (static_cast<uint64_t>(s.vf[4].u[1]) << 32) | s.vf[4].u[0]; c.gpr[3].hi = (static_cast<uint64_t>(s.vf[4].u[3]) << 32) | s.vf[4].u[2]; }  // 0036036c qmfc2 v1,vf4
    ;  // 00360370 nop 
    ;  // 00360374 nop 
    ;  // 00360378 nop 
    { const VUState& s = rc::vu0_xfer(false); c.gpr[2].lo = (static_cast<uint64_t>(s.vf[2].u[1]) << 32) | s.vf[2].u[0]; c.gpr[2].hi = (static_cast<uint64_t>(s.vf[2].u[3]) << 32) | s.vf[2].u[2]; }  // 0036037c qmfc2 v0,vf2
    ;  // 00360380 nop 
    I_ADDI(c, 4, 0, 1);  // 00360384 addi a0,zero,0x1
    I_ADDI(c, 5, 0, -1);  // 00360388 addi a1,zero,-0x1
    br = B_LTZ(c, 2);  // 0036038c bltz v0,0x0036029c /00360390 dsll32 v0,v0,0x0
    I_DSLL32(c, 2, 2, 0);
    if (br) { goto L_0036029c; }
    br = B_LTZ(c, 2);  // 00360394 bltz v0,0x0036029c /00360398 addi v0,zero,0x1
    I_ADDI(c, 2, 0, 1);
    if (br) { goto L_0036029c; }
    br = B_GTZ(c, 3);  // 0036039c bgtz v1,0x0036029c /003603a0 sb a0,0x0(at)
    I_SB(c, 4, 1, 0);
    if (br) { goto L_0036029c; }
    I_SB(c, 5, 1, 0);  // 003603a4 j 0x0036029c /003603a8 sb a1,0x0(at)
    goto L_0036029c;
L_003603ac:;
    ;  // 003603ac jr ra /003603b0 nop
    return;
    // (not reached: the last block jumps back or returns)
}

// The textures' upload packets (rac1's 0x295100): for each flagged texture its GS packet into the frame's chain, the
// GS word offset advanced; the per-texture table (tfrag_tex_table) the end routine reads. a0 the first free GS word, v0
// the next (in 256-word blocks). Its last block (L1 0x360600) lies after its return.
// orig: L1:0x003603b8 (L22 0x36d8b0, front 0x2f0218)
void world_tfrag_texture_packets(Ctx& c) {
    const ImageTable& t = image_row("world_tfrag_texture_packets");
    const ImageTable::Globals& G = t.g;
    (void)G;
    bool br = false; (void)br;
    I_SRL(c, 9, 4, 8);  // 003603b8 srl t1,a0,0x8
    I_LW(c, 24, 28, static_cast<int32_t>(G.packet_cursor - t.gp));  // 003603bc lw t8,0x3cd8(gp)
    I_LQ(c, 11, 28, static_cast<int32_t>(G.tex_tmpl - t.gp));  // 003603c0 lq t3,-0x25e0(gp)
    I_LQ(c, 12, 28, static_cast<int32_t>((G.tex_tmpl + 0x10) - t.gp));  // 003603c4 lq t4,-0x25d0(gp)
    I_LQ(c, 13, 28, static_cast<int32_t>((G.tex_tmpl + 0x20) - t.gp));  // 003603c8 lq t5,-0x25c0(gp)
    I_LQ(c, 14, 28, static_cast<int32_t>((G.tex_tmpl + 0x30) - t.gp));  // 003603cc lq t6,-0x25b0(gp)
    I_LQ(c, 15, 28, static_cast<int32_t>((G.tex_tmpl + 0x40) - t.gp));  // 003603d0 lq t7,-0x25a0(gp)
    I_LUI(c, 1, 0x7000u);  // 003603d4 lui at,0x7000
    I_ADDI(c, 7, 1, 15360);  // 003603d8 addi a3,at,0x3c00
    I_ADDI(c, 10, 1, 8192);  // 003603dc addi t2,at,0x2000
    I_LW(c, 6, 28, static_cast<int32_t>(G.tfrag_tex_n - t.gp));  // 003603e0 lw a2,0x3ba8(gp)
    c.set32(5, static_cast<int32_t>(hi(G.tfrag_tex_info)));  // 003603e4 lui a1,0x22
    I_ADDIU(c, 5, 5, lo(G.tfrag_tex_info));  // 003603e8 addiu a1,a1,0x6000
    I_ADD(c, 6, 6, 7);  // 003603ec add a2,a2,a3
    I_ADDI(c, 1, 10, 0);  // 003603f0 addi at,t2,0x0
    I_ADDI(c, 2, 10, 768);  // 003603f4 addi v0,t2,0x300
L_003603f8:;
    I_SQ(c, 0, 1, 0);  // 003603f8 sq zero,0x0(at)
    I_ADDI(c, 1, 1, 32);  // 003603fc addi at,at,0x20
    ;  // 00360400 nop 
    ;  // 00360404 nop 
    ;  // 00360408 nop 
    br = B_NE(c, 1, 2);  // 0036040c bne at,v0,0x003603f8 /00360410 sq zero,-0x10(at)
    I_SQ(c, 0, 1, -16);
    if (br) { goto L_003603f8; }
L_00360414:;
    br = B_EQ(c, 7, 6);  // 00360414 beq a3,a2,0x0036058c /00360418 addi t2,t2,0x4
    I_ADDI(c, 10, 10, 4);
    if (br) { goto L_0036058c; }
    I_LB(c, 8, 7, 0);  // 0036041c lb t0,0x0(a3)
    I_ADDI(c, 7, 7, 1);  // 00360420 addi a3,a3,0x1
    I_LW(c, 4, 5, 0);  // 00360424 lw a0,0x0(a1)
    I_ADDI(c, 5, 5, 4);  // 00360428 addi a1,a1,0x4
    br = B_EQ(c, 8, 0);  // 0036042c beq t0,zero,0x00360414 /00360430 andi at,t0,0x2
    I_ANDI(c, 1, 8, 0x2u);
    if (br) { goto L_00360414; }
    I_SRL(c, 3, 4, 28);  // 00360434 srl v1,a0,0x1c
    I_SLL(c, 4, 4, 4);  // 00360438 sll a0,a0,0x4
    br = B_EQ(c, 1, 0);  // 0036043c beq at,zero,0x003604dc /00360440 srl a0,a0,0x4
    I_SRL(c, 4, 4, 4);
    if (br) { goto L_003604dc; }
    I_SQ(c, 11, 24, 0);  // 00360444 sq t3,0x0(t8)
    I_SQ(c, 12, 24, 16);  // 00360448 sq t4,0x10(t8)
    I_SQ(c, 13, 24, 32);  // 0036044c sq t5,0x20(t8)
    I_SQ(c, 14, 24, 48);  // 00360450 sq t6,0x30(t8)
    I_SQ(c, 0, 24, 64);  // 00360454 sq zero,0x40(t8)
    I_ADDI(c, 1, 0, 83);  // 00360458 addi at,zero,0x53
    I_SQ(c, 15, 24, 80);  // 0036045c sq t7,0x50(t8)
    I_SW(c, 1, 24, 72);  // 00360460 sw at,0x48(t8)
    I_SH(c, 9, 24, 36);  // 00360464 sh t1,0x24(t8)
    I_ADDI(c, 2, 3, -6);  // 00360468 addi v0,v1,-0x6
    br = B_LEZ(c, 2);  // 0036046c blez v0,0x0036047c /00360470 addi at,zero,0x1
    I_ADDI(c, 1, 0, 1);
    if (br) { goto L_0036047c; }
    I_SLLV(c, 2, 1, 2);  // 00360474 sllv v0,at,v0
    I_SB(c, 2, 24, 38);  // 00360478 sb v0,0x26(t8)
L_0036047c:;
    I_SLLV(c, 1, 1, 3);  // 0036047c sllv at,at,v1
    I_ADDI(c, 2, 0, 1);  // 00360480 addi v0,zero,0x1
    I_SW(c, 1, 24, 48);  // 00360484 sw at,0x30(t8)
    I_SLLV(c, 2, 2, 3);  // 00360488 sllv v0,v0,v1
    I_SW(c, 1, 24, 52);  // 0036048c sw at,0x34(t8)
    I_SLLV(c, 2, 2, 3);  // 00360490 sllv v0,v0,v1
    I_ORI(c, 1, 0, 0x8000u);  // 00360494 ori at,zero,0x8000
    I_SRL(c, 2, 2, 4);  // 00360498 srl v0,v0,0x4
    I_ADD(c, 1, 1, 2);  // 0036049c add at,at,v0
    I_SW(c, 1, 24, 80);  // 003604a0 sw at,0x50(t8)
    I_LUI(c, 1, 0x3000u);  // 003604a4 lui at,0x3000
    I_SQ(c, 0, 24, 96);  // 003604a8 sq zero,0x60(t8)
    I_ADD(c, 1, 1, 2);  // 003604ac add at,at,v0
    I_SW(c, 4, 24, 100);  // 003604b0 sw a0,0x64(t8)
    I_SW(c, 1, 24, 96);  // 003604b4 sw at,0x60(t8)
    I_LUI(c, 1, 0x5000u);  // 003604b8 lui at,0x5000
    I_ADD(c, 1, 1, 2);  // 003604bc add at,at,v0
    I_SRL(c, 2, 2, 4);  // 003604c0 srl v0,v0,0x4
    I_SH(c, 9, 10, -4);  // 003604c4 sh t1,-0x4(t2)
    I_ADD(c, 9, 9, 2);  // 003604c8 add t1,t1,v0
    I_SW(c, 1, 24, 108);  // 003604cc sw at,0x6c(t8)
    I_ADDI(c, 2, 9, -16379);  // 003604d0 addi v0,t1,-0x3ffb
    br = B_GTZ(c, 2);  // 003604d4 bgtz v0,0x00360600 /003604d8 addi t8,t8,0x70
    I_ADDI(c, 24, 24, 112);
    if (br) { goto L_00360600; }
L_003604dc:;
    I_SQ(c, 11, 24, 0);  // 003604dc sq t3,0x0(t8)
    I_SQ(c, 12, 24, 16);  // 003604e0 sq t4,0x10(t8)
    I_SQ(c, 13, 24, 32);  // 003604e4 sq t5,0x20(t8)
    I_SQ(c, 14, 24, 48);  // 003604e8 sq t6,0x30(t8)
    I_SQ(c, 0, 24, 64);  // 003604ec sq zero,0x40(t8)
    I_ADDI(c, 1, 0, 83);  // 003604f0 addi at,zero,0x53
    I_SQ(c, 15, 24, 80);  // 003604f4 sq t7,0x50(t8)
    I_ADDI(c, 3, 3, -1);  // 003604f8 addi v1,v1,-0x1
    I_SW(c, 1, 24, 72);  // 003604fc sw at,0x48(t8)
    ;  // 00360500 nop 
    I_SH(c, 9, 24, 36);  // 00360504 sh t1,0x24(t8)
    I_ADDI(c, 2, 3, -6);  // 00360508 addi v0,v1,-0x6
    br = B_LEZ(c, 2);  // 0036050c blez v0,0x0036051c /00360510 addi at,zero,0x1
    I_ADDI(c, 1, 0, 1);
    if (br) { goto L_0036051c; }
    I_SLLV(c, 2, 1, 2);  // 00360514 sllv v0,at,v0
    I_SB(c, 2, 24, 38);  // 00360518 sb v0,0x26(t8)
L_0036051c:;
    I_SLLV(c, 1, 1, 3);  // 0036051c sllv at,at,v1
    I_ADDI(c, 2, 0, 1);  // 00360520 addi v0,zero,0x1
    I_SW(c, 1, 24, 48);  // 00360524 sw at,0x30(t8)
    I_SLLV(c, 2, 2, 3);  // 00360528 sllv v0,v0,v1
    I_SW(c, 1, 24, 52);  // 0036052c sw at,0x34(t8)
    I_SLLV(c, 2, 2, 3);  // 00360530 sllv v0,v0,v1
    I_SLL(c, 1, 2, 2);  // 00360534 sll at,v0,0x2
    I_SRL(c, 2, 2, 4);  // 00360538 srl v0,v0,0x4
    I_ADD(c, 4, 4, 1);  // 0036053c add a0,a0,at
    I_ORI(c, 1, 0, 0x8000u);  // 00360540 ori at,zero,0x8000
    I_ADD(c, 1, 1, 2);  // 00360544 add at,at,v0
    I_SW(c, 1, 24, 80);  // 00360548 sw at,0x50(t8)
    I_LUI(c, 1, 0x3000u);  // 0036054c lui at,0x3000
    I_SQ(c, 0, 24, 96);  // 00360550 sq zero,0x60(t8)
    I_ADD(c, 1, 1, 2);  // 00360554 add at,at,v0
    I_SW(c, 4, 24, 100);  // 00360558 sw a0,0x64(t8)
    I_SW(c, 1, 24, 96);  // 0036055c sw at,0x60(t8)
    I_LUI(c, 1, 0x5000u);  // 00360560 lui at,0x5000
    I_ADD(c, 1, 1, 2);  // 00360564 add at,at,v0
    I_SRL(c, 2, 2, 4);  // 00360568 srl v0,v0,0x4
    I_SH(c, 9, 10, -2);  // 0036056c sh t1,-0x2(t2)
    I_ADD(c, 9, 9, 2);  // 00360570 add t1,t1,v0
    I_SW(c, 1, 24, 108);  // 00360574 sw at,0x6c(t8)
    I_ADDI(c, 2, 9, -16379);  // 00360578 addi v0,t1,-0x3ffb
    br = B_GTZ(c, 2);  // 0036057c bgtz v0,0x00360600 /00360580 addi t8,t8,0x70
    I_ADDI(c, 24, 24, 112);
    if (br) { goto L_00360600; }
    ;  // 00360584 j 0x00360414 /00360588 nop
    goto L_00360414;
L_0036058c:;
    I_SW(c, 24, 28, static_cast<int32_t>(G.packet_cursor - t.gp));  // 0036058c sw t8,0x3cd8(gp)
    ;  // 00360590 nop 
    I_LUI(c, 4, 0x1000u);  // 00360594 lui a0,0x1000
    c.set32(2, static_cast<int32_t>(hi(G.tfrag_tex_table)));  // 00360598 lui v0,0x22
    I_ADDIU(c, 2, 2, lo(G.tfrag_tex_table));  // 0036059c addiu v0,v0,0x6300
    I_ORI(c, 4, 4, 0xd000u);  // 003605a0 ori a0,a0,0xd000
    I_SW(c, 2, 4, 16);  // 003605a4 sw v0,0x10(a0)
    I_ADDI(c, 2, 0, 8192);  // 003605a8 addi v0,zero,0x2000
    I_SW(c, 2, 4, 128);  // 003605ac sw v0,0x80(a0)
    I_ADDI(c, 2, 0, 48);  // 003605b0 addi v0,zero,0x30
    I_SW(c, 2, 4, 32);  // 003605b4 sw v0,0x20(a0)
    I_ORI(c, 2, 0, 0x100u);  // 003605b8 ori v0,zero,0x100
    I_SW(c, 2, 4, 0);  // 003605bc sw v0,0x0(a0)
    ;  // 003605c0 nop 
L_003605c4:;
    I_LW(c, 3, 4, 0);  // 003605c4 lw v1,0x0(a0)
    I_ANDI(c, 3, 3, 0x100u);  // 003605c8 andi v1,v1,0x100
    br = B_EQ(c, 3, 0);  // 003605cc beq v1,zero,0x003605f8 /003605d0 addi v1,zero,0x10
    I_ADDI(c, 3, 0, 16);
    if (br) { goto L_003605f8; }
L_003605d4:;
    ;  // 003605d4 nop 
    I_ADDI(c, 3, 3, -1);  // 003605d8 addi v1,v1,-0x1
    ;  // 003605dc nop 
    ;  // 003605e0 nop 
    ;  // 003605e4 nop 
    br = B_NE(c, 3, 0);  // 003605e8 bne v1,zero,0x003605d4 /003605ec nop
    ;
    if (br) { goto L_003605d4; }
    ;  // 003605f0 j 0x003605c4 /003605f4 nop
    goto L_003605c4;
L_003605f8:;
    I_SLL(c, 2, 9, 8);  // 003605f8 jr ra /003605fc sll v0,t1,0x8
    return;
L_00360600:;
    I_ADDI(c, 24, 24, -112);  // 00360600 j 0x0036058c /00360604 addi t8,t8,-0x70
    goto L_0036058c;
    // (not reached: the last block jumps back or returns)
}

// The lighting (rac1's world_tfrag_lighting 0x295350, render_frame's call after the tfrags' DMA): the entries of the
// list (a0: the scratchpad's list copied to tfrag_lights) relit from the light block, through the scratchpad's DMA.
// orig: L1:0x00360608 (L22 0x36db00, front 0x2f0468)
void world_tfrag_lighting(Ctx& c) {
    const ImageTable& t = image_row("world_tfrag_lighting");
    const ImageTable::Globals& G = t.g;
    (void)G;
    bool br = false; (void)br;
    I_LUI(c, 1, 0x7000u);  // 00360608 lui at,0x7000
    I_ORI(c, 1, 1, 0x800u);  // 0036060c ori at,at,0x800
    I_SD(c, 30, 1, 0);  // 00360610 sd s8,0x0(at)
    I_SD(c, 16, 1, 8);  // 00360614 sd s0,0x8(at)
    I_SD(c, 17, 1, 16);  // 00360618 sd s1,0x10(at)
    I_SD(c, 18, 1, 24);  // 0036061c sd s2,0x18(at)
    I_SD(c, 19, 1, 32);  // 00360620 sd s3,0x20(at)
    I_SD(c, 20, 1, 40);  // 00360624 sd s4,0x28(at)
    I_SD(c, 21, 1, 48);  // 00360628 sd s5,0x30(at)
    I_SD(c, 22, 1, 56);  // 0036062c sd s6,0x38(at)
    I_LW(c, 10, 28, static_cast<int32_t>(G.tfrag_entries - t.gp));  // 00360630 lw t2,0x3ba0(gp)
    I_DADDU(c, 30, 4, 0);  // 00360634 move s8,a0
    I_LUI(c, 18, 0x4780u);  // 00360638 lui s2,0x4780
    I_ORI(c, 16, 0, 0xffffu);  // 0036063c ori s0,zero,0xffff
    I_PEXTLW(c, 18, 18, 18);  // 00360640 pextlw s2,s2,s2
    ;  // 00360644 nop 
    c.set32(14, static_cast<int32_t>(hi(G.light_block)));  // 00360648 lui t6,0x1c
    I_ADDIU(c, 14, 14, lo(G.light_block));  // 0036064c addiu t6,t6,0x7240
    c.set32(17, static_cast<int32_t>(hi(G.light_block2)));  // 00360650 lui s1,0x1c
    I_ADDIU(c, 17, 17, lo(G.light_block2));  // 00360654 addiu s1,s1,0x7640
    c.set32(1, static_cast<int32_t>(hi(G.light_word)));  // 00360658 lui at,0x1b
    I_ADDIU(c, 1, 1, lo(G.light_word));  // 0036065c addiu at,at,-0x6b80
    I_LQC2(c, 21, 1, 0);  // 00360660 lqc2 vf21,0x0(at)
    I_PEXTLW(c, 18, 18, 18);  // 00360664 pextlw s2,s2,s2
    I_LUI(c, 1, 0x4780u);  // 00360668 lui at,0x4780
    I_ORI(c, 1, 1, 0xffu);  // 0036066c ori at,at,0xff
    I_ADDI(c, 19, 0, 1799);  // 00360670 addi s3,zero,0x707
    I_LUI(c, 20, 0xe00u);  // 00360674 lui s4,0xe00
    I_ADDI(c, 20, 20, 3584);  // 00360678 addi s4,s4,0xe00
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[22].u[0] = static_cast<uint32_t>(g.lo); s.vf[22].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[22].u[2] = static_cast<uint32_t>(g.hi); s.vf[22].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0036067c qmtc2 at,vf22
    I_LUI(c, 22, 0x7000u);  // 00360680 lui s6,0x7000
    I_ORI(c, 22, 22, 0x1000u);  // 00360684 ori s6,s6,0x1000
    I_LUI(c, 1, 0x1000u);  // 00360688 lui at,0x1000
    I_ORI(c, 1, 1, 0xd400u);  // 0036068c ori at,at,0xd400
    I_ADDIU(c, 5, 0, 14336);  // 00360690 li a1,0x3800
    I_ADDIU(c, 6, 0, 128);  // 00360694 li a2,0x80
    c.set32(4, static_cast<int32_t>(hi(G.joint_masks)));  // 00360698 lui a0,0x26
    I_ADDIU(c, 4, 4, lo(G.joint_masks));  // 0036069c addiu a0,a0,-0xbf0
    I_SW(c, 5, 1, 128);  // 003606a0 sw a1,0x80(at)
    ;  // 003606a4 nop 
    I_SW(c, 4, 1, 16);  // 003606a8 sw a0,0x10(at)
    I_ORI(c, 2, 0, 0x100u);  // 003606ac ori v0,zero,0x100
    I_SW(c, 6, 1, 32);  // 003606b0 sw a2,0x20(at)
    I_SW(c, 2, 1, 0);  // 003606b4 sw v0,0x0(at)
L_003606b8:;
    I_LW(c, 2, 1, 0);  // 003606b8 lw v0,0x0(at)
    I_ANDI(c, 2, 2, 0x100u);  // 003606bc andi v0,v0,0x100
    ;  // 003606c0 nop 
    ;  // 003606c4 nop 
    ;  // 003606c8 nop 
    br = B_NE(c, 2, 0);  // 003606cc bne v0,zero,0x003606b8 /003606d0 nop
    ;
    if (br) { goto L_003606b8; }
L_003606d4:;
    I_LHU(c, 6, 30, 0);  // 003606d4 lhu a2,0x0(s8)
    I_ADDIU(c, 30, 30, 2);  // 003606d8 addiu s8,s8,0x2
    br = B_EQ(c, 6, 16);  // 003606dc beq a2,s0,0x00360cc0 /003606e0 nop
    ;
    if (br) { goto L_00360cc0; }
    I_SLL(c, 1, 6, 6);  // 003606e4 sll at,a2,0x6
    I_ADDU(c, 7, 10, 1);  // 003606e8 addu a3,t2,at
    I_LW(c, 21, 7, 16);  // 003606ec lw s5,0x10(a3)
    I_LH(c, 3, 7, 48);  // 003606f0 lh v1,0x30(a3)
    I_ADDU(c, 11, 21, 3);  // 003606f4 addu t3,s5,v1
    I_DADDU(c, 12, 22, 0);  // 003606f8 move t4,s6
    I_ADDIU(c, 11, 11, 16);  // 003606fc addiu t3,t3,0x10
    I_LUI(c, 13, 0x7000u);  // 00360700 lui t5,0x7000
    I_LB(c, 1, 7, 52);  // 00360704 lb at,0x34(a3)
    ;  // 00360708 nop 
    br = B_LTZ(c, 1);  // 0036070c bltz at,0x003608a4 /00360710 nop
    ;
    if (br) { goto L_003608a4; }
    I_SLL(c, 1, 1, 6);  // 00360714 sll at,at,0x6
    I_ADDU(c, 8, 14, 1);  // 00360718 addu t0,t6,at
    I_LB(c, 9, 7, 41);  // 0036071c lb t1,0x29(a3)
    I_SLL(c, 9, 9, 1);  // 00360720 sll t1,t1,0x1
    I_LQC2(c, 27, 8, 0);  // 00360724 lqc2 vf27,0x0(t0)
    I_LQC2(c, 28, 8, 32);  // 00360728 lqc2 vf28,0x20(t0)
    I_LQC2(c, 24, 8, 16);  // 0036072c lqc2 vf24,0x10(t0)
    I_LQC2(c, 25, 8, 48);  // 00360730 lqc2 vf25,0x30(t0)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[27]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.vf[31], r_); }  // 00360734 vaddw.x vf31,vf0,vf27
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[28]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(a_, b_)); st4m<2>(s.vf[31], r_); }  // 00360738 vaddw.y vf31,vf0,vf28
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vsub(a_, b_)); st4m<8>(s.vf[27], r_); }  // 0036073c vsubw.w vf27,vf0,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vsub(a_, b_)); st4m<8>(s.vf[28], r_); }  // 00360740 vsubw.w vf28,vf0,vf0
L_00360744:;
    I_LH(c, 3, 11, 2);  // 00360744 lh v1,0x2(t3)
    ;  // 00360748 nop 
    I_PEXTLB(c, 3, 19, 3);  // 0036074c pextlb v1,s3,v1
    I_LH(c, 2, 11, 4);  // 00360750 lh v0,0x4(t3)
    I_PEXTLH(c, 3, 20, 3);  // 00360754 pextlh v1,s4,v1
    I_LH(c, 5, 11, 10);  // 00360758 lh a1,0xa(t3)
    I_PSLLW(c, 3, 3, 3);  // 0036075c psllw v1,v1,0x3
    (void)rc::vu0_xfer(false);  // 00360760 qmtc2 zero,vf0
    I_PEXTLB(c, 5, 19, 5);  // 00360764 pextlb a1,s3,a1
    I_LH(c, 4, 11, 12);  // 00360768 lh a0,0xc(t3)
    I_PEXTLH(c, 5, 20, 5);  // 0036076c pextlh a1,s4,a1
    (void)rc::vu0_xfer(false);  // 00360770 qmtc2 zero,vf0
    I_LD(c, 1, 3, 0);  // 00360774 ld at,0x0(v1)
    I_PEXT5(c, 2, 0, 2);  // 00360778 pext5 v0,v0
    I_PSLLW(c, 5, 5, 3);  // 0036077c psllw a1,a1,0x3
    (void)rc::vu0_xfer(false);  // 00360780 qmtc2 zero,vf0
    I_DSRL32(c, 3, 3, 0);  // 00360784 dsrl32 v1,v1,0x0
    (void)rc::vu0_xfer(false);  // 00360788 qmtc2 zero,vf0
    I_LD(c, 6, 5, 0);  // 0036078c ld a2,0x0(a1)
    I_PEXT5(c, 4, 0, 4);  // 00360790 pext5 a0,a0
    I_LD(c, 3, 3, 0);  // 00360794 ld v1,0x0(v1)
    I_PEXTLB(c, 2, 0, 2);  // 00360798 pextlb v0,zero,v0
    I_DSRL32(c, 5, 5, 0);  // 0036079c dsrl32 a1,a1,0x0
    I_ADDIU(c, 11, 11, 16);  // 003607a0 addiu t3,t3,0x10
    I_PCPYLD(c, 3, 3, 1);  // 003607a4 pcpyld v1,v1,at
    (void)rc::vu0_xfer(false);  // 003607a8 qmtc2 zero,vf0
    I_LD(c, 5, 5, 0);  // 003607ac ld a1,0x0(a1)
    I_PEXTLB(c, 4, 0, 4);  // 003607b0 pextlb a0,zero,a0
    I_PEXTLH(c, 2, 0, 2);  // 003607b4 pextlh v0,zero,v0
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[3]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 003607b8 qmtc2 v1,vf1
    I_PADDUW(c, 2, 2, 18);  // 003607bc padduw v0,v0,s2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 2)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.vf[1], r_); }  // 003607c0 vmulz.xy vf1,vf1,vf1
    I_PCPYLD(c, 5, 5, 6);  // 003607c4 pcpyld a1,a1,a2
    (void)rc::vu0_xfer(false);  // 003607c8 qmtc2 zero,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<4>(s, vadd(a_, b_)); st4m<4>(s.vf[1], r_); }  // 003607cc vaddw.z vf1,vf0,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(ld4(s.vf[1])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[1], r_); }  // 003607d0 vsub.xyz vf1,vf0,vf1
    I_PEXTLH(c, 4, 0, 4);  // 003607d4 pextlh a0,zero,a0
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[5]; s.vf[6].u[0] = static_cast<uint32_t>(g.lo); s.vf[6].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[6].u[2] = static_cast<uint32_t>(g.hi); s.vf[6].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 003607d8 qmtc2 a1,vf6
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[2]; s.vf[30].u[0] = static_cast<uint32_t>(g.lo); s.vf[30].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[30].u[2] = static_cast<uint32_t>(g.hi); s.vf[30].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 003607dc qmtc2 v0,vf30
    I_SQC2(c, 1, 13, 0);  // 003607e0 sqc2 vf1,0x0(t5)
    I_PADDUW(c, 4, 4, 18);  // 003607e4 padduw a0,a0,s2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[6]), 2)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.vf[6], r_); }  // 003607e8 vmulz.xy vf6,vf6,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[6]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<4>(s, vadd(a_, b_)); st4m<4>(s.vf[6], r_); }  // 003607ec vaddw.z vf6,vf0,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(ld4(s.vf[6])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[6], r_); }  // 003607f0 vsub.xyz vf6,vf0,vf6
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[4]; s.vf[23].u[0] = static_cast<uint32_t>(g.lo); s.vf[23].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[23].u[2] = static_cast<uint32_t>(g.hi); s.vf[23].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 003607f4 qmtc2 a0,vf23
    I_SQC2(c, 6, 13, 16);  // 003607f8 sqc2 vf6,0x10(t5)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(ld4(s.vf[25])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[2], r_); }  // 003607fc vmul.xyz vf2,vf1,vf25
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(ld4(s.vf[24])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[1], r_); }  // 00360800 vmul.xyz vf1,vf1,vf24
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(ld4(s.vf[25])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[7], r_); }  // 00360804 vmul.xyz vf7,vf6,vf25
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(ld4(s.vf[24])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[6], r_); }  // 00360808 vmul.xyz vf6,vf6,vf24
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 0036080c vadday.x ACC,vf2,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[5], r_); }  // 00360810 vmaddz.x vf5,vf21,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 00360814 vadday.x ACC,vf1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[4], r_); }  // 00360818 vmaddz.x vf4,vf21,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 0036081c vadday.x ACC,vf7,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[9], r_); }  // 00360820 vmaddz.x vf9,vf21,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[6]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 00360824 vadday.x ACC,vf6,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[6]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[8], r_); }  // 00360828 vmaddz.x vf8,vf21,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[31]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(s.vf[1], r_); }  // 0036082c vmulx.x vf1,vf4,vf31
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[31]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(s.vf[2], r_); }  // 00360830 vmuly.x vf2,vf5,vf31
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[31]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(s.vf[6], r_); }  // 00360834 vmulx.x vf6,vf8,vf31
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[9])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[31]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(s.vf[7], r_); }  // 00360838 vmuly.x vf7,vf9,vf31
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmax_u(s.vf[4].u[0], s.vf[1].u[0]); s.vf[4].u[0] = r0; }  // 0036083c vmax.x vf4,vf4,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmax_u(s.vf[5].u[0], s.vf[2].u[0]); s.vf[5].u[0] = r0; }  // 00360840 vmax.x vf5,vf5,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmax_u(s.vf[8].u[0], s.vf[6].u[0]); s.vf[8].u[0] = r0; }  // 00360844 vmax.x vf8,vf8,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmax_u(s.vf[9].u[0], s.vf[7].u[0]); s.vf[9].u[0] = r0; }  // 00360848 vmax.x vf9,vf9,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[30])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 0036084c vmulaw.xyzw ACC,vf30,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[27])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 0)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 00360850 vmaddax.xyzw ACC,vf27,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[28])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[5]), 0)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[1], r_); }  // 00360854 vmaddx.xyzw vf1,vf28,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[23])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 00360858 vmulaw.xyzw ACC,vf23,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[27])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[8]), 0)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 0036085c vmaddax.xyzw ACC,vf27,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[28])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[9]), 0)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[6], r_); }  // 00360860 vmaddx.xyzw vf6,vf28,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmin_u(s.vf[1].u[0], s.vf[22].u[0]); const uint32_t r1 = fmin_u(s.vf[1].u[1], s.vf[22].u[0]); const uint32_t r2 = fmin_u(s.vf[1].u[2], s.vf[22].u[0]); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; }  // 00360864 vminix.xyz vf1,vf1,vf22
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmin_u(s.vf[6].u[0], s.vf[22].u[0]); const uint32_t r1 = fmin_u(s.vf[6].u[1], s.vf[22].u[0]); const uint32_t r2 = fmin_u(s.vf[6].u[2], s.vf[22].u[0]); s.vf[6].u[0] = r0; s.vf[6].u[1] = r1; s.vf[6].u[2] = r2; }  // 00360868 vminix.xyz vf6,vf6,vf22
    { const VUState& s = rc::vu0_xfer(false); c.gpr[1].lo = (static_cast<uint64_t>(s.vf[1].u[1]) << 32) | s.vf[1].u[0]; c.gpr[1].hi = (static_cast<uint64_t>(s.vf[1].u[3]) << 32) | s.vf[1].u[2]; }  // 0036086c qmfc2 at,vf1
    I_ADDIU(c, 13, 13, 32);  // 00360870 addiu t5,t5,0x20
    I_PPACH(c, 1, 0, 1);  // 00360874 ppach at,zero,at
    { const VUState& s = rc::vu0_xfer(false); c.gpr[2].lo = (static_cast<uint64_t>(s.vf[6].u[1]) << 32) | s.vf[6].u[0]; c.gpr[2].hi = (static_cast<uint64_t>(s.vf[6].u[3]) << 32) | s.vf[6].u[2]; }  // 00360878 qmfc2 v0,vf6
    I_PPACH(c, 2, 0, 2);  // 0036087c ppach v0,zero,v0
    I_ADDI(c, 9, 9, -1);  // 00360880 addi t1,t1,-0x1
    I_PPACB(c, 1, 0, 1);  // 00360884 ppacb at,zero,at
    I_SW(c, 1, 12, 0);  // 00360888 sw at,0x0(t4)
    I_PPACB(c, 2, 0, 2);  // 0036088c ppacb v0,zero,v0
    I_SW(c, 2, 12, 4);  // 00360890 sw v0,0x4(t4)
    br = B_NE(c, 9, 0);  // 00360894 bne t1,zero,0x00360744 /00360898 addiu t4,t4,0x8
    I_ADDIU(c, 12, 12, 8);
    if (br) { goto L_00360744; }
    ;  // 0036089c b 0x00360a84 /003608a0 nop
    goto L_00360a84;
L_003608a4:;
    I_LB(c, 9, 7, 60);  // 003608a4 lb t1,0x3c(a3)
    ;  // 003608a8 nop 
L_003608ac:;
    I_LH(c, 4, 11, 6);  // 003608ac lh a0,0x6(t3)
    I_ANDI(c, 1, 4, 0xff00u);  // 003608b0 andi at,a0,0xff00
    br = B_EQ(c, 1, 0);  // 003608b4 beq at,zero,0x00360974 /003608b8 nop
    ;
    if (br) { goto L_00360974; }
    I_SRL(c, 1, 4, 4);  // 003608bc srl at,a0,0x4
    I_ANDI(c, 1, 1, 0xff0u);  // 003608c0 andi at,at,0xff0
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 003608c4 qmtc2 at,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[0])) * (1.0f / 4096.0f)); s.vf[1].u[0] = r0; }  // 003608c8 vitof12.x vf1,vf1
    I_ANDI(c, 1, 4, 0xfu);  // 003608cc andi at,a0,0xf
    I_SLL(c, 1, 1, 6);  // 003608d0 sll at,at,0x6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vsub(a_, b_)); st4m<8>(s.vf[1], r_); }  // 003608d4 vsubx.w vf1,vf0,vf1
    I_ADDU(c, 1, 1, 14);  // 003608d8 addu at,at,t6
    I_LQC2(c, 2, 1, 0);  // 003608dc lqc2 vf2,0x0(at)
    I_SRL(c, 2, 4, 4);  // 003608e0 srl v0,a0,0x4
    I_LQC2(c, 3, 1, 16);  // 003608e4 lqc2 vf3,0x10(at)
    I_ANDI(c, 2, 2, 0xfu);  // 003608e8 andi v0,v0,0xf
    I_LQC2(c, 4, 1, 32);  // 003608ec lqc2 vf4,0x20(at)
    I_SLL(c, 2, 2, 6);  // 003608f0 sll v0,v0,0x6
    I_LQC2(c, 5, 1, 48);  // 003608f4 lqc2 vf5,0x30(at)
    I_ADDU(c, 2, 2, 14);  // 003608f8 addu v0,v0,t6
    I_LQC2(c, 6, 2, 0);  // 003608fc lqc2 vf6,0x0(v0)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[2], r_); }  // 00360900 vmulw.xyzw vf2,vf2,vf1
    I_LQC2(c, 7, 2, 16);  // 00360904 lqc2 vf7,0x10(v0)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[3], r_); }  // 00360908 vmulw.xyz vf3,vf3,vf1
    I_LQC2(c, 8, 2, 32);  // 0036090c lqc2 vf8,0x20(v0)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[4], r_); }  // 00360910 vmulw.xyzw vf4,vf4,vf1
    I_LQC2(c, 9, 2, 48);  // 00360914 lqc2 vf9,0x30(v0)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[5], r_); }  // 00360918 vmulw.xyz vf5,vf5,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[7], r_); }  // 0036091c vmulx.xyz vf7,vf7,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[9])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[9], r_); }  // 00360920 vmulx.xyz vf9,vf9,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[6], r_); }  // 00360924 vmulx.xyzw vf6,vf6,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[8], r_); }  // 00360928 vmulx.xyzw vf8,vf8,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(ld4(s.vf[7])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(a_, b_)); st4m<15>(s.vf[24], r_); }  // 0036092c vadd.xyzw vf24,vf3,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(ld4(s.vf[9])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(a_, b_)); st4m<15>(s.vf[25], r_); }  // 00360930 vadd.xyzw vf25,vf5,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(ld4(s.vf[6])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(a_, b_)); st4m<15>(s.vf[27], r_); }  // 00360934 vadd.xyzw vf27,vf2,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(ld4(s.vf[8])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(a_, b_)); st4m<15>(s.vf[28], r_); }  // 00360938 vadd.xyzw vf28,vf4,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[24])); const I4 b_ = cop4(ld4(s.vf[24])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[1], r_); }  // 0036093c vmul.xyzw vf1,vf24,vf24
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 00360940 vadday.x ACC,vf1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[1], r_); }  // 00360944 vmaddz.x vf1,vf21,vf1
    rc::cop2(c, 0x4a6103beu);  // 00360948 vrsqrt Q,vf0,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[25])); const I4 b_ = cop4(ld4(s.vf[25])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[1], r_); }  // 0036094c vmul.xyzw vf1,vf25,vf25
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 00360950 vadday.x ACC,vf1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[1], r_); }  // 00360954 vmaddz.x vf1,vf21,vf1
    rc::cop2(c, 0x4a0003bfu);  // 00360958 vwaitq 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[24])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[24], r_); }  // 0036095c vmulq.xyz vf24,vf24,Q
    rc::cop2(c, 0x4a6103beu);  // 00360960 vrsqrt Q,vf0,vf1
    rc::cop2(c, 0x4a0003bfu);  // 00360964 vwaitq 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[25])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[25], r_); }  // 00360968 vmulq.xyz vf25,vf25,Q
    ;  // 0036096c b 0x00360994 /00360970 nop
    goto L_00360994;
L_00360974:;
    I_ANDI(c, 1, 4, 0xfu);  // 00360974 andi at,a0,0xf
    I_SLL(c, 1, 1, 6);  // 00360978 sll at,at,0x6
    I_ADDU(c, 1, 1, 14);  // 0036097c addu at,at,t6
    I_LQC2(c, 27, 1, 0);  // 00360980 lqc2 vf27,0x0(at)
    I_LQC2(c, 24, 1, 16);  // 00360984 lqc2 vf24,0x10(at)
    I_LQC2(c, 28, 1, 32);  // 00360988 lqc2 vf28,0x20(at)
    I_LQC2(c, 25, 1, 48);  // 0036098c lqc2 vf25,0x30(at)
    ;  // 00360990 nop 
L_00360994:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[27]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.vf[31], r_); }  // 00360994 vaddw.x vf31,vf0,vf27
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[28]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(a_, b_)); st4m<2>(s.vf[31], r_); }  // 00360998 vaddw.y vf31,vf0,vf28
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vsub(a_, b_)); st4m<8>(s.vf[27], r_); }  // 0036099c vsubw.w vf27,vf0,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vsub(a_, b_)); st4m<8>(s.vf[28], r_); }  // 003609a0 vsubw.w vf28,vf0,vf0
    I_LH(c, 4, 11, 2);  // 003609a4 lh a0,0x2(t3)
    ;  // 003609a8 nop 
    I_PEXTLB(c, 4, 19, 4);  // 003609ac pextlb a0,s3,a0
    (void)rc::vu0_xfer(false);  // 003609b0 qmtc2 zero,vf0
    I_PEXTLH(c, 4, 20, 4);  // 003609b4 pextlh a0,s4,a0
    (void)rc::vu0_xfer(false);  // 003609b8 qmtc2 zero,vf0
    I_PSLLW(c, 4, 4, 3);  // 003609bc psllw a0,a0,0x3
    (void)rc::vu0_xfer(false);  // 003609c0 qmtc2 zero,vf0
    I_LD(c, 6, 4, 0);  // 003609c4 ld a2,0x0(a0)
    I_DSRL32(c, 4, 4, 0);  // 003609c8 dsrl32 a0,a0,0x0
    I_LD(c, 4, 4, 0);  // 003609cc ld a0,0x0(a0)
    ;  // 003609d0 nop 
    ;  // 003609d4 nop 
    ;  // 003609d8 nop 
    I_PCPYLD(c, 4, 4, 6);  // 003609dc pcpyld a0,a0,a2
    (void)rc::vu0_xfer(false);  // 003609e0 qmtc2 zero,vf0
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[4]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 003609e4 qmtc2 a0,vf1
    ;  // 003609e8 nop 
    ;  // 003609ec nop 
    ;  // 003609f0 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 2)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.vf[1], r_); }  // 003609f4 vmulz.xy vf1,vf1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<4>(s, vadd(a_, b_)); st4m<4>(s.vf[1], r_); }  // 003609f8 vaddw.z vf1,vf0,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(ld4(s.vf[1])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[1], r_); }  // 003609fc vsub.xyz vf1,vf0,vf1
    I_SQC2(c, 1, 13, 0);  // 00360a00 sqc2 vf1,0x0(t5)
    I_LH(c, 4, 11, 4);  // 00360a04 lh a0,0x4(t3)
    I_PEXT5(c, 4, 0, 4);  // 00360a08 pext5 a0,a0
    I_PEXTLB(c, 4, 0, 4);  // 00360a0c pextlb a0,zero,a0
    I_PEXTLH(c, 4, 0, 4);  // 00360a10 pextlh a0,zero,a0
    I_PADDUW(c, 4, 4, 18);  // 00360a14 padduw a0,a0,s2
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[4]; s.vf[30].u[0] = static_cast<uint32_t>(g.lo); s.vf[30].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[30].u[2] = static_cast<uint32_t>(g.hi); s.vf[30].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00360a18 qmtc2 a0,vf30
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(ld4(s.vf[25])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[2], r_); }  // 00360a1c vmul.xyz vf2,vf1,vf25
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(ld4(s.vf[24])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[1], r_); }  // 00360a20 vmul.xyz vf1,vf1,vf24
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 00360a24 vadday.x ACC,vf1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[4], r_); }  // 00360a28 vmaddz.x vf4,vf21,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 00360a2c vadday.x ACC,vf2,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[5], r_); }  // 00360a30 vmaddz.x vf5,vf21,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[31]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(s.vf[1], r_); }  // 00360a34 vmulx.x vf1,vf4,vf31
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[31]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(s.vf[2], r_); }  // 00360a38 vmuly.x vf2,vf5,vf31
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmax_u(s.vf[4].u[0], s.vf[1].u[0]); s.vf[4].u[0] = r0; }  // 00360a3c vmax.x vf4,vf4,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmax_u(s.vf[5].u[0], s.vf[2].u[0]); s.vf[5].u[0] = r0; }  // 00360a40 vmax.x vf5,vf5,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[30])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 00360a44 vmulaw.xyzw ACC,vf30,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[27])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 0)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 00360a48 vmaddax.xyzw ACC,vf27,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[28])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[5]), 0)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[1], r_); }  // 00360a4c vmaddx.xyzw vf1,vf28,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmin_u(s.vf[1].u[0], s.vf[22].u[0]); const uint32_t r1 = fmin_u(s.vf[1].u[1], s.vf[22].u[0]); const uint32_t r2 = fmin_u(s.vf[1].u[2], s.vf[22].u[0]); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; }  // 00360a50 vminix.xyz vf1,vf1,vf22
    { const VUState& s = rc::vu0_xfer(false); c.gpr[1].lo = (static_cast<uint64_t>(s.vf[1].u[1]) << 32) | s.vf[1].u[0]; c.gpr[1].hi = (static_cast<uint64_t>(s.vf[1].u[3]) << 32) | s.vf[1].u[2]; }  // 00360a54 qmfc2 at,vf1
    I_PPACH(c, 1, 0, 1);  // 00360a58 ppach at,zero,at
    I_PPACB(c, 1, 0, 1);  // 00360a5c ppacb at,zero,at
    I_SW(c, 1, 12, 0);  // 00360a60 sw at,0x0(t4)
    I_ADDIU(c, 13, 13, 16);  // 00360a64 addiu t5,t5,0x10
    I_ADDIU(c, 12, 12, 4);  // 00360a68 addiu t4,t4,0x4
    I_ADDI(c, 9, 9, -1);  // 00360a6c addi t1,t1,-0x1
    I_ADDIU(c, 11, 11, 8);  // 00360a70 addiu t3,t3,0x8
    br = B_NE(c, 9, 0);  // 00360a74 bne t1,zero,0x003608ac /00360a78 nop
    ;
    if (br) { goto L_003608ac; }
    ;  // 00360a7c b 0x00360a84 /00360a80 nop
    goto L_00360a84;
L_00360a84:;
    I_LUI(c, 2, 0x4300u);  // 00360a84 lui v0,0x4300
    ;  // 00360a88 nop 
    I_LUI(c, 1, 0xfu);  // 00360a8c lui at,0xf
    I_PEXTLW(c, 2, 2, 2);  // 00360a90 pextlw v0,v0,v0
    I_LHU(c, 5, 7, 54);  // 00360a94 lhu a1,0x36(a3)
    I_PEXTLW(c, 2, 2, 2);  // 00360a98 pextlw v0,v0,v0
    I_ORI(c, 15, 0, 0xffu);  // 00360a9c ori t7,zero,0xff
    I_OR(c, 5, 5, 1);  // 00360aa0 or a1,a1,at
    I_PCPYH(c, 15, 0, 15);  // 00360aa4 pcpyh t7,t7
    I_SB(c, 0, 7, 53);  // 00360aa8 sb zero,0x35(a3)
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[2]; s.vf[15].u[0] = static_cast<uint32_t>(g.lo); s.vf[15].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[15].u[2] = static_cast<uint32_t>(g.hi); s.vf[15].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00360aac qmtc2 v0,vf15
    I_ADDI(c, 6, 0, -2);  // 00360ab0 addi a2,zero,-0x2
L_00360ab4:;
    I_ORI(c, 2, 0, 0xfu);  // 00360ab4 ori v0,zero,0xf
    I_AND(c, 1, 5, 2);  // 00360ab8 and at,a1,v0
    br = B_EQ(c, 1, 2);  // 00360abc beq at,v0,0x00360c54 /00360ac0 sra a1,a1,0x4
    I_SRA(c, 5, 5, 4);
    if (br) { goto L_00360c54; }
    I_SLL(c, 1, 1, 5);  // 00360ac4 sll at,at,0x5
    I_LH(c, 3, 7, 48);  // 00360ac8 lh v1,0x30(a3)
    I_ADDU(c, 1, 1, 17);  // 00360acc addu at,at,s1
    I_DADDU(c, 12, 22, 0);  // 00360ad0 move t4,s6
    I_LQC2(c, 26, 1, 16);  // 00360ad4 lqc2 vf26,0x10(at)
    I_ADDU(c, 11, 21, 3);  // 00360ad8 addu t3,s5,v1
    rc::cop2(c, 0x4bfa03bcu);  // 00360adc vdiv Q,vf0w,vf26w
    I_LQ(c, 3, 11, 0);  // 00360ae0 lq v1,0x0(t3)
    I_LQC2(c, 29, 1, 0);  // 00360ae4 lqc2 vf29,0x0(at)
    I_PSLLW(c, 3, 3, 2);  // 00360ae8 psllw v1,v1,0x2
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[3]; s.vf[20].u[0] = static_cast<uint32_t>(g.lo); s.vf[20].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[20].u[2] = static_cast<uint32_t>(g.hi); s.vf[20].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00360aec qmtc2 v1,vf20
    I_LUI(c, 13, 0x7000u);  // 00360af0 lui t5,0x7000
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[20].u[0])) * (1.0f / 4096.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[20].u[1])) * (1.0f / 4096.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[20].u[2])) * (1.0f / 4096.0f)); s.vf[20].u[0] = r0; s.vf[20].u[1] = r1; s.vf[20].u[2] = r2; }  // 00360af4 vitof12.xyz vf20,vf20
    I_LB(c, 9, 7, 60);  // 00360af8 lb t1,0x3c(a3)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[29])); const I4 b_ = cop4(ld4(s.vf[15])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[29], r_); }  // 00360afc vmul.xyzw vf29,vf29,vf15
    I_SLL(c, 9, 9, 2);  // 00360b00 sll t1,t1,0x2
    I_ADDIU(c, 11, 11, 16);  // 00360b04 addiu t3,t3,0x10
    I_ADDU(c, 9, 9, 12);  // 00360b08 addu t1,t1,t4
    I_LHU(c, 3, 11, 0);  // 00360b0c lhu v1,0x0(t3)
    ;  // 00360b10 nop 
    I_ADDU(c, 3, 21, 3);  // 00360b14 addu v1,s5,v1
    I_ADDIU(c, 11, 11, 8);  // 00360b18 addiu t3,t3,0x8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vmul(a_, b_)); st4m<8>(s.vf[16], r_); }  // 00360b1c vmulq.w vf16,vf0,Q
    I_LH(c, 1, 3, 0);  // 00360b20 lh at,0x0(v1)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[29])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[29], r_); }  // 00360b24 vmulq.xyzw vf29,vf29,Q
    I_LH(c, 2, 3, 2);  // 00360b28 lh v0,0x2(v1)
    I_PEXTLW(c, 1, 2, 1);  // 00360b2c pextlw at,v0,at
    I_LH(c, 2, 3, 4);  // 00360b30 lh v0,0x4(v1)
    I_PCPYLD(c, 1, 2, 1);  // 00360b34 pcpyld at,v0,at
    I_PSLLW(c, 1, 1, 2);  // 00360b38 psllw at,at,0x2
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[10].u[0] = static_cast<uint32_t>(g.lo); s.vf[10].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[10].u[2] = static_cast<uint32_t>(g.hi); s.vf[10].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00360b3c qmtc2 at,vf10
    ;  // 00360b40 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[10].u[0])) * (1.0f / 4096.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[10].u[1])) * (1.0f / 4096.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[10].u[2])) * (1.0f / 4096.0f)); s.vf[10].u[0] = r0; s.vf[10].u[1] = r1; s.vf[10].u[2] = r2; }  // 00360b44 vitof12.xyz vf10,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[10])); const I4 b_ = cop4(ld4(s.vf[20])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[10], r_); }  // 00360b48 vadd.xyz vf10,vf10,vf20
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[10])); const I4 b_ = cop4(ld4(s.vf[26])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[2], r_); }  // 00360b4c vsub.xyz vf2,vf10,vf26
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(ld4(s.vf[2])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[4], r_); }  // 00360b50 vmul.xyz vf4,vf2,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 00360b54 vadday.x ACC,vf4,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[4], r_); }  // 00360b58 vmaddz.x vf4,vf21,vf4
    rc::cop2(c, 0x4a6403beu);  // 00360b5c vrsqrt Q,vf0,vf4
    ;  // 00360b60 nop 
    I_LQC2(c, 1, 13, 0);  // 00360b64 lqc2 vf1,0x0(t5)
    ;  // 00360b68 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(ld4(s.vf[2])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[5], r_); }  // 00360b6c vmul.xyz vf5,vf1,vf2
    I_ADDIU(c, 13, 13, 16);  // 00360b70 addiu t5,t5,0x10
L_00360b74:;
    I_LHU(c, 3, 11, 0);  // 00360b74 lhu v1,0x0(t3)
    ;  // 00360b78 nop 
    I_ADDIU(c, 11, 11, 8);  // 00360b7c addiu t3,t3,0x8
    I_ADDU(c, 3, 21, 3);  // 00360b80 addu v1,s5,v1
    I_AND(c, 3, 3, 6);  // 00360b84 and v1,v1,a2
    ;  // 00360b88 nop 
    I_LH(c, 1, 3, 0);  // 00360b8c lh at,0x0(v1)
    ;  // 00360b90 nop 
    I_LH(c, 2, 3, 2);  // 00360b94 lh v0,0x2(v1)
    ;  // 00360b98 nop 
    I_PEXTLW(c, 1, 2, 1);  // 00360b9c pextlw at,v0,at
    I_LH(c, 2, 3, 4);  // 00360ba0 lh v0,0x4(v1)
    I_PCPYLD(c, 1, 2, 1);  // 00360ba4 pcpyld at,v0,at
    (void)rc::vu0_xfer(false);  // 00360ba8 qmtc2 zero,vf0
    I_PSLLW(c, 1, 1, 2);  // 00360bac psllw at,at,0x2
    I_LQC2(c, 1, 13, 0);  // 00360bb0 lqc2 vf1,0x0(t5)
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[10].u[0] = static_cast<uint32_t>(g.lo); s.vf[10].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[10].u[2] = static_cast<uint32_t>(g.hi); s.vf[10].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00360bb4 qmtc2 at,vf10
    I_LW(c, 4, 12, 0);  // 00360bb8 lw a0,0x0(t4)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[10].u[0])) * (1.0f / 4096.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[10].u[1])) * (1.0f / 4096.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[10].u[2])) * (1.0f / 4096.0f)); s.vf[10].u[0] = r0; s.vf[10].u[1] = r1; s.vf[10].u[2] = r2; }  // 00360bbc vitof12.xyz vf10,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(s.vf[4], r_); }  // 00360bc0 vmulq.x vf4,vf4,Q
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[5], r_); }  // 00360bc4 vmulq.xyz vf5,vf5,Q
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[26])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vsub(a_, b_)); st4m<8>(s.vf[4], r_); }  // 00360bc8 vsubx.w vf4,vf26,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[10])); const I4 b_ = cop4(ld4(s.vf[20])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[10], r_); }  // 00360bcc vadd.xyz vf10,vf10,vf20
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[29])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[8], r_); }  // 00360bd0 vmulw.xyzw vf8,vf29,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[16])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vmul(a_, b_)); st4m<8>(s.vf[6], r_); }  // 00360bd4 vmulw.w vf6,vf16,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[10])); const I4 b_ = cop4(ld4(s.vf[26])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[2], r_); }  // 00360bd8 vsub.xyz vf2,vf10,vf26
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[5]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 00360bdc vadday.x ACC,vf5,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[5]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[4], r_); }  // 00360be0 vmaddz.x vf4,vf21,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[6]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.vf[4], r_); }  // 00360be4 vaddw.x vf4,vf4,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmax_u(s.vf[4].u[0], s.vf[0].u[0]); s.vf[4].u[0] = r0; }  // 00360be8 vmaxx.x vf4,vf4,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[6], r_); }  // 00360bec vmulx.xyzw vf6,vf8,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(ld4(s.vf[2])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[4], r_); }  // 00360bf0 vmul.xyz vf4,vf2,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(ld4(s.vf[2])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[5], r_); }  // 00360bf4 vmul.xyz vf5,vf1,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = ftoi(s.vf[6].u[0], 1.0f); const uint32_t r1 = ftoi(s.vf[6].u[1], 1.0f); const uint32_t r2 = ftoi(s.vf[6].u[2], 1.0f); const uint32_t r3 = ftoi(s.vf[6].u[3], 1.0f); s.vf[6].u[0] = r0; s.vf[6].u[1] = r1; s.vf[6].u[2] = r2; s.vf[6].u[3] = r3; }  // 00360bf8 vftoi0.xyzw vf6,vf6
    { const VUState& s = rc::vu0_xfer(false); c.gpr[2].lo = (static_cast<uint64_t>(s.vf[6].u[1]) << 32) | s.vf[6].u[0]; c.gpr[2].hi = (static_cast<uint64_t>(s.vf[6].u[3]) << 32) | s.vf[6].u[2]; }  // 00360bfc qmfc2 v0,vf6
    I_PEXTLB(c, 4, 0, 4);  // 00360c00 pextlb a0,zero,a0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 00360c04 vadday.x ACC,vf4,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[4], r_); }  // 00360c08 vmaddz.x vf4,vf21,vf4
    I_PPACH(c, 2, 0, 2);  // 00360c0c ppach v0,zero,v0
    (void)rc::vu0_xfer(false);  // 00360c10 qmtc2 zero,vf0
    I_PMAXH(c, 2, 2, 0);  // 00360c14 pmaxh v0,v0,zero
    (void)rc::vu0_xfer(false);  // 00360c18 qmtc2 zero,vf0
    I_PADDH(c, 2, 2, 4);  // 00360c1c paddh v0,v0,a0
    (void)rc::vu0_xfer(false);  // 00360c20 qmtc2 zero,vf0
    rc::cop2(c, 0x4a6403beu);  // 00360c24 vrsqrt Q,vf0,vf4
    ;  // 00360c28 nop 
    I_PMINH(c, 2, 2, 15);  // 00360c2c pminh v0,v0,t7
    (void)rc::vu0_xfer(false);  // 00360c30 qmtc2 zero,vf0
    I_PPACB(c, 2, 0, 2);  // 00360c34 ppacb v0,zero,v0
    (void)rc::vu0_xfer(false);  // 00360c38 qmtc2 zero,vf0
    I_SW(c, 2, 12, 0);  // 00360c3c sw v0,0x0(t4)
    I_ADDIU(c, 12, 12, 4);  // 00360c40 addiu t4,t4,0x4
    br = B_NE(c, 12, 9);  // 00360c44 bne t4,t1,0x00360b74 /00360c48 addiu t5,t5,0x10
    I_ADDIU(c, 13, 13, 16);
    if (br) { goto L_00360b74; }
    ;  // 00360c4c b 0x00360ab4 /00360c50 nop
    goto L_00360ab4;
L_00360c54:;
    I_LUI(c, 1, 0x1000u);  // 00360c54 lui at,0x1000
    I_ORI(c, 1, 1, 0xd000u);  // 00360c58 ori at,at,0xd000
L_00360c5c:;
    I_LW(c, 2, 1, 0);  // 00360c5c lw v0,0x0(at)
    I_ANDI(c, 2, 2, 0x100u);  // 00360c60 andi v0,v0,0x100
    ;  // 00360c64 nop 
    ;  // 00360c68 nop 
    ;  // 00360c6c nop 
    br = B_NE(c, 2, 0);  // 00360c70 bne v0,zero,0x00360c5c /00360c74 nop
    ;
    if (br) { goto L_00360c5c; }
    I_ANDI(c, 5, 22, 0xffffu);  // 00360c78 andi a1,s6,0xffff
    I_LB(c, 6, 7, 41);  // 00360c7c lb a2,0x29(a3)
    I_LW(c, 4, 7, 16);  // 00360c80 lw a0,0x10(a3)
    I_LH(c, 3, 7, 30);  // 00360c84 lh v1,0x1e(a3)
    I_ADDU(c, 4, 4, 3);  // 00360c88 addu a0,a0,v1
    I_SW(c, 5, 1, 128);  // 00360c8c sw a1,0x80(at)
    I_SW(c, 4, 1, 16);  // 00360c90 sw a0,0x10(at)
    I_ORI(c, 2, 0, 0x100u);  // 00360c94 ori v0,zero,0x100
    I_SW(c, 6, 1, 32);  // 00360c98 sw a2,0x20(at)
    I_SW(c, 2, 1, 0);  // 00360c9c sw v0,0x0(at)
    I_ORI(c, 1, 0, 0x2000u);  // 00360ca0 ori at,zero,0x2000
    I_ANDI(c, 22, 22, 0xffffu);  // 00360ca4 andi s6,s6,0xffff
    I_SUB(c, 1, 1, 22);  // 00360ca8 sub at,at,s6
    I_LUI(c, 22, 0x7000u);  // 00360cac lui s6,0x7000
    I_ADDI(c, 1, 1, 4096);  // 00360cb0 addi at,at,0x1000
    I_OR(c, 22, 22, 1);  // 00360cb4 or s6,s6,at
    ;  // 00360cb8 b 0x003606d4 /00360cbc nop
    goto L_003606d4;
L_00360cc0:;
    I_LUI(c, 1, 0x1000u);  // 00360cc0 lui at,0x1000
    I_ORI(c, 1, 1, 0xd000u);  // 00360cc4 ori at,at,0xd000
L_00360cc8:;
    I_LW(c, 2, 1, 0);  // 00360cc8 lw v0,0x0(at)
    I_ANDI(c, 2, 2, 0x100u);  // 00360ccc andi v0,v0,0x100
    ;  // 00360cd0 nop 
    ;  // 00360cd4 nop 
    ;  // 00360cd8 nop 
    br = B_NE(c, 2, 0);  // 00360cdc bne v0,zero,0x00360cc8 /00360ce0 nop
    ;
    if (br) { goto L_00360cc8; }
    I_LUI(c, 1, 0x7000u);  // 00360ce4 lui at,0x7000
    I_ORI(c, 1, 1, 0x800u);  // 00360ce8 ori at,at,0x800
    I_LD(c, 30, 1, 0);  // 00360cec ld s8,0x0(at)
    I_LD(c, 16, 1, 8);  // 00360cf0 ld s0,0x8(at)
    I_LD(c, 17, 1, 16);  // 00360cf4 ld s1,0x10(at)
    I_LD(c, 18, 1, 24);  // 00360cf8 ld s2,0x18(at)
    I_LD(c, 19, 1, 32);  // 00360cfc ld s3,0x20(at)
    I_LD(c, 20, 1, 40);  // 00360d00 ld s4,0x28(at)
    I_LD(c, 21, 1, 48);  // 00360d04 ld s5,0x30(at)
    I_LD(c, 22, 1, 56);  // 00360d08 ld s6,0x38(at)
    ;  // 00360d0c jr ra /00360d10 nop
    return;
    // (not reached: the last block jumps back or returns)
}

// The end routine (rac1's world_tfrag_end 0x2941a0): the records the cull queued (tfrag_end_queue: address, count
// pairs, ended by a zero address; 0x50-byte records) get their two VIF words' low 14 bits from tfrag_tex_table (by the
// record's byte +0x23).
// orig: L1:0x0035f4b0 (L22 0x36c9a8, front 0x2ef310)
void world_tfrag_end(Ctx& c) {
    const ImageTable& t = image_row("world_tfrag_end");
    const ImageTable::Globals& G = t.g;
    (void)G;
    bool br = false; (void)br;
    c.set32(2, static_cast<int32_t>(hi(G.tfrag_end_queue)));  // 0035f4b0 lui v0,0x22
    I_LW(c, 3, 2, lo(G.tfrag_end_queue));  // 0035f4b4 lw v1,0x6600(v0)
    br = B_EQ(c, 3, 0);  // 0035f4b8 beq v1,zero,0x0035f544 /0035f4bc addiu a0,v0,0x6600
    I_ADDIU(c, 4, 2, lo(G.tfrag_end_queue));
    if (br) { goto L_0035f544; }
    c.set32(10, static_cast<int32_t>(hi(G.tfrag_tex_table)));  // 0035f4c0 lui t2,0x22
    I_LW(c, 2, 4, 4);  // 0035f4c4 lw v0,0x4(a0)
L_0035f4c8:;
    I_ADDIU(c, 8, 4, 8);  // 0035f4c8 addiu t0,a0,0x8
    br = B_LEZ(c, 2);  // 0035f4cc blez v0,0x0035f534 /0035f4d0 lw a0,0x0(a0)
    I_LW(c, 4, 4, 0);
    if (br) { goto L_0035f534; }
    I_LUI(c, 6, 0xffffu);  // 0035f4d4 lui a2,0xffff
    I_DADDU(c, 7, 2, 0);  // 0035f4d8 move a3,v0
    I_ADDIU(c, 9, 10, lo(G.tfrag_tex_table));  // 0035f4dc addiu t1,t2,0x6300
    I_ORI(c, 6, 6, 0xc000u);  // 0035f4e0 ori a2,a2,0xc000
    ;  // 0035f4e4 nop 
L_0035f4e8:;
    I_LBU(c, 2, 4, 35);  // 0035f4e8 lbu v0,0x23(a0)
    I_SLL(c, 2, 2, 2);  // 0035f4ec sll v0,v0,0x2
    I_ADDU(c, 5, 2, 9);  // 0035f4f0 addu a1,v0,t1
    I_LH(c, 3, 5, 0);  // 0035f4f4 lh v1,0x0(a1)
    if (B_EQ(c, 3, 0)) {  // 0035f4f8 beql v1,zero,0x0035f514 /0035f4fc lh v1,0x2(a1)
      I_LH(c, 3, 5, 2);
      goto L_0035f514;
    }
    I_LW(c, 2, 4, 0);  // 0035f500 lw v0,0x0(a0)
    I_AND(c, 2, 2, 6);  // 0035f504 and v0,v0,a2
    I_OR(c, 2, 2, 3);  // 0035f508 or v0,v0,v1
    I_SW(c, 2, 4, 0);  // 0035f50c sw v0,0x0(a0)
    I_LH(c, 3, 5, 2);  // 0035f510 lh v1,0x2(a1)
L_0035f514:;
    br = B_EQ(c, 3, 0);  // 0035f514 beq v1,zero,0x0035f52c /0035f518 addiu a3,a3,-0x1
    I_ADDIU(c, 7, 7, -1);
    if (br) { goto L_0035f52c; }
    I_LW(c, 2, 4, 48);  // 0035f51c lw v0,0x30(a0)
    I_AND(c, 2, 2, 6);  // 0035f520 and v0,v0,a2
    I_OR(c, 2, 2, 3);  // 0035f524 or v0,v0,v1
    I_SW(c, 2, 4, 48);  // 0035f528 sw v0,0x30(a0)
L_0035f52c:;
    br = B_NE(c, 7, 0);  // 0035f52c bne a3,zero,0x0035f4e8 /0035f530 addiu a0,a0,0x50
    I_ADDIU(c, 4, 4, 80);
    if (br) { goto L_0035f4e8; }
L_0035f534:;
    I_DADDU(c, 4, 8, 0);  // 0035f534 move a0,t0
    I_LW(c, 2, 4, 0);  // 0035f538 lw v0,0x0(a0)
    if (B_NE(c, 2, 0)) {  // 0035f53c bnel v0,zero,0x0035f4c8 /0035f540 lw v0,0x4(a0)
      I_LW(c, 2, 4, 4);
      goto L_0035f4c8;
    }
L_0035f544:;
    ;  // 0035f544 jr ra /0035f548 nop
    return;
    // (not reached: the last block jumps back or returns)
}

void world_tfrag_register() {
    register_copies([](const ImageTable& t) { return t.f.world_tfrag_pass; }, world_tfrag_pass, "world_tfrag_pass");
    register_copies([](const ImageTable& t) { return t.f.world_tfrag_cull; }, world_tfrag_cull, "world_tfrag_cull");
    register_copies([](const ImageTable& t) { return t.f.world_tfrag_packets; }, world_tfrag_packets, "world_tfrag_packets");
    register_copies([](const ImageTable& t) { return t.f.world_tfrag_visible_textures; }, world_tfrag_visible_textures, "world_tfrag_visible_textures");
    register_copies([](const ImageTable& t) { return t.f.world_tfrag_texture_packets; }, world_tfrag_texture_packets, "world_tfrag_texture_packets");
    register_copies([](const ImageTable& t) { return t.f.world_tfrag_lighting; }, world_tfrag_lighting, "world_tfrag_lighting");
    register_copies([](const ImageTable& t) { return t.f.world_tfrag_end; }, world_tfrag_end, "world_tfrag_end");
}
// ---- tools/recomp/promote_vu.py: the functions below are made from the ones above it; do not edit ----

void world_tfrag_cull_vp(Ctx& c) {
    VUState& VS = rc::vu0_xfer(false);
    VUVector VP[33];
    vp_load(VS, VP);
    world_lod_tfrag_begin();
    const ImageTable& t = image_row("world_tfrag_cull");
    const ImageTable::Globals& G = t.g;
    (void)G;
    bool br = false; (void)br;
    I_LUI(c, 1, 0x7000u);  // 0035f620 lui at,0x7000
    I_SD(c, 31, 1, 16376);  // 0035f624 sd ra,0x3ff8(at)
    I_SD(c, 30, 1, 16368);  // 0035f628 sd s8,0x3ff0(at)
    I_SD(c, 29, 1, 16360);  // 0035f62c sd sp,0x3fe8(at)
    I_SD(c, 23, 1, 16352);  // 0035f630 sd s7,0x3fe0(at)
    I_SD(c, 22, 1, 16344);  // 0035f634 sd s6,0x3fd8(at)
    I_SD(c, 21, 1, 16336);  // 0035f638 sd s5,0x3fd0(at)
    I_SD(c, 20, 1, 16328);  // 0035f63c sd s4,0x3fc8(at)
    I_SD(c, 19, 1, 16320);  // 0035f640 sd s3,0x3fc0(at)
    I_SD(c, 18, 1, 16312);  // 0035f644 sd s2,0x3fb8(at)
    I_SD(c, 17, 1, 16304);  // 0035f648 sd s1,0x3fb0(at)
    I_SD(c, 16, 1, 16296);  // 0035f64c sd s0,0x3fa8(at)
    I_LW(c, 24, 28, static_cast<int32_t>(G.tfrag_entries - t.gp));  // 0035f650 lw t8,0x3ba0(gp)
    I_LUI(c, 31, 0x7000u);  // 0035f654 lui ra,0x7000
    I_LW(c, 25, 28, static_cast<int32_t>(G.tfrag_entry_n - t.gp));  // 0035f658 lw t9,0x3ba4(gp)
    I_LUI(c, 1, 0x1000u);  // 0035f65c lui at,0x1000
    I_SW(c, 24, 31, 16144);  // 0035f660 sw t8,0x3f10(ra)
    I_ORI(c, 1, 1, 0xd400u);  // 0035f664 ori at,at,0xd400
    I_ADDI(c, 2, 0, 4096);  // 0035f668 addi v0,zero,0x1000
    I_ADDI(c, 19, 24, -64);  // 0035f66c addi s3,t8,-0x40
    I_SW(c, 2, 1, 128);  // 0035f670 sw v0,0x80(at)
    I_ADDI(c, 2, 0, 128);  // 0035f674 addi v0,zero,0x80
    I_SW(c, 2, 1, 32);  // 0035f678 sw v0,0x20(at)
    I_ORI(c, 2, 0, 0x100u);  // 0035f67c ori v0,zero,0x100
    I_SW(c, 24, 1, 16);  // 0035f680 sw t8,0x10(at)
    I_ADDI(c, 24, 24, 2048);  // 0035f684 addi t8,t8,0x800
    I_SW(c, 2, 1, 0);  // 0035f688 sw v0,0x0(at)
    I_ADDI(c, 21, 0, 2048);  // 0035f68c addi s5,zero,0x800
    I_LW(c, 30, 28, static_cast<int32_t>(G.packet_cursor - t.gp));  // 0035f690 lw s8,0x3cd8(gp)
    I_ADDI(c, 29, 31, 0);  // 0035f694 addi sp,ra,0x0
    I_ADDI(c, 2, 31, 15104);  // 0035f698 addi v0,ra,0x3b00
    c.set32(1, static_cast<int32_t>(hi(G.zone_masks)));  // 0035f69c lui at,0x1c
    I_ADDIU(c, 1, 1, lo(G.zone_masks));  // 0035f6a0 addiu at,at,-0x8c0
    I_ADDI(c, 3, 2, 128);  // 0035f6a4 addi v1,v0,0x80
L_0035f6a8:;
    I_LQ(c, 4, 1, 0);  // 0035f6a8 lq a0,0x0(at)
    I_LQ(c, 5, 1, 16);  // 0035f6ac lq a1,0x10(at)
    I_SQ(c, 4, 2, 0);  // 0035f6b0 sq a0,0x0(v0)
    I_ADDI(c, 1, 1, 32);  // 0035f6b4 addi at,at,0x20
    I_SQ(c, 5, 2, 16);  // 0035f6b8 sq a1,0x10(v0)
    I_ADDI(c, 2, 2, 32);  // 0035f6bc addi v0,v0,0x20
    br = B_NE(c, 2, 3);  // 0035f6c0 bne v0,v1,0x0035f6a8 /0035f6c4 nop
    ;
    if (br) { goto L_0035f6a8; }
    I_LUI(c, 2, 0x4480u);  // 0035f6c8 lui v0,0x4480
    c.set32(1, static_cast<int32_t>(hi(G.camera)));  // 0035f6cc lui at,0x1c
    I_ADDIU(c, 1, 1, lo(G.camera));  // 0035f6d0 addiu at,at,-0x6c80
    { VUState& s = VS; const u128 g = c.gpr[2]; VP[1].u[0] = static_cast<uint32_t>(g.lo); VP[1].u[1] = static_cast<uint32_t>(g.lo >> 32); VP[1].u[2] = static_cast<uint32_t>(g.hi); VP[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0035f6d4 qmtc2 v0,vf1
    vp_lqc2(c, VP, 28, 1, 320);  // 0035f6d8 lqc2 vf28,0x140(at)
    vp_lqc2(c, VP, 29, 1, 0);  // 0035f6dc lqc2 vf29,0x0(at)
    vp_lqc2(c, VP, 30, 1, 16);  // 0035f6e0 lqc2 vf30,0x10(at)
    vp_lqc2(c, VP, 31, 1, 32);  // 0035f6e4 lqc2 vf31,0x20(at)
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[28])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[28], r_); }  // 0035f6e8 vmulx.xyzw vf28,vf28,vf1
    ;  // 0035f6ec nop 
    vp_lqc2(c, VP, 12, 1, 256);  // 0035f6f0 lqc2 vf12,0x100(at)
    vp_lqc2(c, VP, 13, 1, 272);  // 0035f6f4 lqc2 vf13,0x110(at)
    vp_lqc2(c, VP, 14, 1, 288);  // 0035f6f8 lqc2 vf14,0x120(at)
    vp_lqc2(c, VP, 15, 1, 304);  // 0035f6fc lqc2 vf15,0x130(at)
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[0])); const I4 b_ = cop4(ld4(VP[28])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(VP[1], r_); }  // 0035f700 vsub.xyz vf1,vf0,vf28
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[12])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[18], r_); }  // 0035f704 vmulw.xyzw vf18,vf12,vf0
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[13])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[19], r_); }  // 0035f708 vmulw.xyzw vf19,vf13,vf0
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[14])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[20], r_); }  // 0035f70c vmulw.xyzw vf20,vf14,vf0
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[12])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[kVpAcc], r_); }  // 0035f710 vmulax.xyzw ACC,vf12,vf1
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[13])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 0035f714 vmadday.xyzw ACC,vf13,vf1
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[14])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 0035f718 vmaddaz.xyzw ACC,vf14,vf1
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[15])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 3)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[21], r_); }  // 0035f71c vmaddw.xyzw vf21,vf15,vf0
    c.set32(1, static_cast<int32_t>(hi(G.projection)));  // 0035f720 lui at,0x1c
    I_ADDIU(c, 1, 1, lo(G.projection));  // 0035f724 addiu at,at,-0x2640
    vp_lqc2(c, VP, 23, 1, 160);  // 0035f728 lqc2 vf23,0xa0(at)
    vp_lqc2(c, VP, 24, 1, 176);  // 0035f72c lqc2 vf24,0xb0(at)
    vp_lqc2(c, VP, 25, 1, 464);  // 0035f730 lqc2 vf25,0x1d0(at)
    vp_lqc2(c, VP, 26, 1, 480);  // 0035f734 lqc2 vf26,0x1e0(at)
    vp_lqc2(c, VP, 27, 1, 496);  // 0035f738 lqc2 vf27,0x1f0(at)
    vp_lqc2(c, VP, 22, 28, static_cast<int32_t>(G.tfrag_lod_vec - t.gp));  // 0035f73c lqc2 vf22,-0x1c70(gp)
    I_LW(c, 1, 28, static_cast<int32_t>(G.tfrag_word - t.gp));  // 0035f740 lw at,0x3bd0(gp)
    world_lod_tfrag_dist(c);  // (host: the pass's draw distance scaled, world_lod.cpp)
    { VUState& s = VS; const u128 g = c.gpr[1]; VP[1].u[0] = static_cast<uint32_t>(g.lo); VP[1].u[1] = static_cast<uint32_t>(g.lo >> 32); VP[1].u[2] = static_cast<uint32_t>(g.hi); VP[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0035f744 qmtc2 at,vf1
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[0])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(a_, b_)); st4m<2>(VP[23], r_); }  // 0035f748 vaddx.y vf23,vf0,vf1
    ;  // 0035f74c nop 
    I_LQ(c, 1, 28, static_cast<int32_t>(G.tfrag_qword - t.gp));  // 0035f750 lq at,0x3bc0(gp)
    world_lod_tfrag_bands(c);  // (host: the pass's three LOD bands scaled, world_lod.cpp)
    I_SQ(c, 1, 31, 16128);  // 0035f754 sq at,0x3f00(ra)
    I_LQ(c, 12, 28, static_cast<int32_t>(G.tfrag_tmpl - t.gp));  // 0035f758 lq t4,-0x2370(gp)
    I_LQ(c, 13, 28, static_cast<int32_t>((G.tfrag_tmpl + 0x10) - t.gp));  // 0035f75c lq t5,-0x2360(gp)
    I_LQ(c, 14, 28, static_cast<int32_t>((G.tfrag_tmpl + 0x20) - t.gp));  // 0035f760 lq t6,-0x2350(gp)
    I_LQ(c, 15, 28, static_cast<int32_t>((G.tfrag_tmpl + 0x30) - t.gp));  // 0035f764 lq t7,-0x2340(gp)
    I_SQ(c, 0, 29, 0);  // 0035f768 sq zero,0x0(sp)
    c.set32(2, static_cast<int32_t>(hi(G.tfrag_vu1_size)));  // 0035f76c lui v0,0x10
    I_ADDIU(c, 2, 2, lo(G.tfrag_vu1_size));  // 0035f770 addiu v0,v0,0x3660
    c.set32(1, static_cast<int32_t>(hi(G.tfrag_vu1)));  // 0035f774 lui at,0x10
    I_ADDIU(c, 1, 1, lo(G.tfrag_vu1));  // 0035f778 addiu at,at,0x3670
    I_LW(c, 2, 2, 0);  // 0035f77c lw v0,0x0(v0)
    I_SW(c, 1, 29, 4);  // 0035f780 sw at,0x4(sp)
    I_LUI(c, 1, 0x3000u);  // 0035f784 lui at,0x3000
    I_SW(c, 1, 29, 0);  // 0035f788 sw at,0x0(sp)
    I_ADDI(c, 30, 30, 16);  // 0035f78c addi s8,s8,0x10
    I_SH(c, 2, 29, 0);  // 0035f790 sh v0,0x0(sp)
    I_ADDI(c, 29, 29, 16);  // 0035f794 addi sp,sp,0x10
    c.set32(1, static_cast<int32_t>(hi(G.depth_range3)));  // 0035f798 lui at,0x29
    I_ADDIU(c, 1, 1, lo(G.depth_range3));  // 0035f79c addiu at,at,-0x2f80
    I_ADDI(c, 2, 0, 17);  // 0035f7a0 addi v0,zero,0x11
    ;  // 0035f7a4 nop 
L_0035f7a8:;
    I_LQ(c, 3, 1, 0);  // 0035f7a8 lq v1,0x0(at)
    world_lod_tfrag_morph(c);
    I_ADDI(c, 1, 1, 16);  // 0035f7ac addi at,at,0x10
    I_ADDI(c, 2, 2, -1);  // 0035f7b0 addi v0,v0,-0x1
    I_ADDI(c, 30, 30, 16);  // 0035f7b4 addi s8,s8,0x10
    I_SQ(c, 3, 29, 0);  // 0035f7b8 sq v1,0x0(sp)
    I_ADDI(c, 29, 29, 16);  // 0035f7bc addi sp,sp,0x10
    br = B_GTZ(c, 2);  // 0035f7c0 bgtz v0,0x0035f7a8 /0035f7c4 nop
    ;
    if (br) { goto L_0035f7a8; }
    I_ADDI(c, 16, 31, 12288);  // 0035f7c8 addi s0,ra,0x3000
    I_ADDI(c, 17, 31, 15616);  // 0035f7cc addi s1,ra,0x3d00
    I_ADDI(c, 18, 31, 13312);  // 0035f7d0 addi s2,ra,0x3400
    ;  // 0035f7d4 nop 
L_0035f7d8:;
    br = B_EQ(c, 25, 0);  // 0035f7d8 beq t9,zero,0x0035feb0 /0035f7dc nop
    ;
    if (br) { goto L_0035feb0; }
    I_XORI(c, 21, 21, 0x800u);  // 0035f7e0 xori s5,s5,0x800
    I_LUI(c, 2, 0x1000u);  // 0035f7e4 lui v0,0x1000
    I_ADDI(c, 22, 31, 4096);  // 0035f7e8 addi s6,ra,0x1000
    I_ORI(c, 2, 2, 0xd400u);  // 0035f7ec ori v0,v0,0xd400
L_0035f7f0:;
    I_LW(c, 1, 2, 0);  // 0035f7f0 lw at,0x0(v0)
    I_ANDI(c, 1, 1, 0x100u);  // 0035f7f4 andi at,at,0x100
    ;  // 0035f7f8 nop 
    ;  // 0035f7fc nop 
    ;  // 0035f800 nop 
    br = B_NE(c, 1, 0);  // 0035f804 bne at,zero,0x0035f7f0 /0035f808 nop
    ;
    if (br) { goto L_0035f7f0; }
    I_ADD(c, 22, 22, 21);  // 0035f80c add s6,s6,s5
    I_ADDI(c, 1, 0, 32);  // 0035f810 addi at,zero,0x20
    br = B_NE(c, 0, 0);  // 0035f814 bne zero,zero,0x0035f7d8 /0035f818 pminw at,at,t9
    I_PMINW(c, 1, 1, 25);
    if (br) { goto L_0035f7d8; }
    I_SUB(c, 25, 25, 1);  // 0035f81c sub t9,t9,at
    I_SLL(c, 1, 1, 6);  // 0035f820 sll at,at,0x6
    br = B_EQ(c, 25, 0);  // 0035f824 beq t9,zero,0x0035f84c /0035f828 add s7,s6,at
    I_ADD(c, 23, 22, 1);
    if (br) { goto L_0035f84c; }
    I_XORI(c, 3, 22, 0x800u);  // 0035f82c xori v1,s6,0x800
    I_SW(c, 24, 2, 16);  // 0035f830 sw t8,0x10(v0)
    I_SW(c, 3, 2, 128);  // 0035f834 sw v1,0x80(v0)
    I_ADDI(c, 3, 0, 128);  // 0035f838 addi v1,zero,0x80
    I_SW(c, 3, 2, 32);  // 0035f83c sw v1,0x20(v0)
    I_ORI(c, 3, 0, 0x100u);  // 0035f840 ori v1,zero,0x100
    I_SW(c, 3, 2, 0);  // 0035f844 sw v1,0x0(v0)
    I_ADDI(c, 24, 24, 2048);  // 0035f848 addi t8,t8,0x800
L_0035f84c:;
    vp_lqc2(c, VP, 1, 22, 0);  // 0035f84c lqc2 vf1,0x0(s6)
    ;  // 0035f850 nop 
    br = B_EQ(c, 22, 23);  // 0035f854 beq s6,s7,0x0035f7d8 /0035f858 addi s4,s6,0x0
    I_ADDI(c, 20, 22, 0);
    if (br) { goto L_0035f7d8; }
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[1])); const I4 b_ = cop4(ld4(VP[28])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(VP[2], r_); }  // 0035f85c vsub.xyz vf2,vf1,vf28
    I_ADDI(c, 22, 22, 64);  // 0035f860 addi s6,s6,0x40
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[0])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(VP[3], r_); }  // 0035f864 vaddw.x vf3,vf0,vf1
    I_ADDI(c, 19, 19, 64);  // 0035f868 addi s3,s3,0x40
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[0])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vsub(a_, b_)); st4m<2>(VP[3], r_); }  // 0035f86c vsubw.y vf3,vf0,vf1
    I_LHU(c, 10, 20, 62);  // 0035f870 lhu t2,0x3e(s4)
    I_LW(c, 11, 20, 16);  // 0035f874 lw t3,0x10(s4)
    ;  // 0035f878 nop 
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[29])); const I4 b_ = cop4(VUN_BC(ld4(VP[2]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(VP[kVpAcc], r_); }  // 0035f87c vmulax.xyz ACC,vf29,vf2
    I_LBU(c, 6, 20, 59);  // 0035f880 lbu a2,0x3b(s4)
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[30])); const I4 b_ = cop4(VUN_BC(ld4(VP[2]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(VP[kVpAcc], r_); }  // 0035f884 vmadday.xyz ACC,vf30,vf2
    I_LBU(c, 7, 20, 58);  // 0035f888 lbu a3,0x3a(s4)
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[31])); const I4 b_ = cop4(VUN_BC(ld4(VP[2]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(VP[2], r_); }  // 0035f88c vmaddz.xyz vf2,vf31,vf2
    I_ADD(c, 6, 6, 31);  // 0035f890 add a2,a2,ra
    I_LBU(c, 6, 6, 15104);  // 0035f894 lbu a2,0x3b00(a2)
    ;  // 0035f898 nop 
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[26])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(VP[8], r_); }  // 0035f89c vmulw.xy vf8,vf26,vf1
    ;  // 0035f8a0 nop 
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[3])); const I4 b_ = cop4(VUN_BC(ld4(VP[2]), 2)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vadd(a_, b_)); st4m<3>(VP[1], r_); }  // 0035f8a4 vaddz.xy vf1,vf3,vf2
    I_AND(c, 7, 7, 6);  // 0035f8a8 and a3,a3,a2
    br = B_EQ(c, 7, 0);  // 0035f8ac beq a3,zero,0x0035f84c /0035f8b0 vmulz.xy vf5,vf24,vf2
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[24])); const I4 b_ = cop4(VUN_BC(ld4(VP[2]), 2)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(VP[5], r_); }
    if (br) { goto L_0035f84c; }
    { VUState& s = VS; using namespace vun; const uint32_t r0 = (VP[2].u[0] & 0x7fffffffu); const uint32_t r1 = (VP[2].u[1] & 0x7fffffffu); VP[2].u[0] = r0; VP[2].u[1] = r1; }  // 0035f8b4 vabs.xy vf2,vf2
    ;  // 0035f8b8 nop 
    ;  // 0035f8bc nop 
    ;  // 0035f8c0 nop 
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[23])); const I4 b_ = cop4(ld4(VP[1])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vsub(a_, b_)); st4m<3>(VP[3], r_); }  // 0035f8c4 vsub.xy vf3,vf23,vf1
    ;  // 0035f8c8 nop 
    ;  // 0035f8cc nop 
    ;  // 0035f8d0 nop 
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[2])); const I4 b_ = cop4(ld4(VP[8])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vsub(a_, b_)); st4m<3>(VP[6], r_); }  // 0035f8d4 vsub.xy vf6,vf2,vf8
    ;  // 0035f8d8 nop 
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[2])); const I4 b_ = cop4(ld4(VP[8])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vadd(a_, b_)); st4m<3>(VP[8], r_); }  // 0035f8dc vadd.xy vf8,vf2,vf8
    ;  // 0035f8e0 nop 
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[1])); const I4 b_ = cop4(ld4(VP[27])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vsub(a_, b_)); st4m<3>(VP[4], r_); }  // 0035f8e4 vsub.xy vf4,vf1,vf27
    ;  // 0035f8e8 nop 
    { const VUState& s = VS; c.gpr[1].lo = (static_cast<uint64_t>(VP[3].u[1]) << 32) | VP[3].u[0]; c.gpr[1].hi = (static_cast<uint64_t>(VP[3].u[3]) << 32) | VP[3].u[2]; }  // 0035f8ec qmfc2 at,vf3
    I_LUI(c, 6, 0x4000u);  // 0035f8f0 lui a2,0x4000
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[5])); const I4 b_ = cop4(ld4(VP[6])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vsub(a_, b_)); st4m<3>(VP[7], r_); }  // 0035f8f4 vsub.xy vf7,vf5,vf6
    I_DADDU(c, 6, 6, 6);  // 0035f8f8 daddu a2,a2,a2
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[5])); const I4 b_ = cop4(ld4(VP[8])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vsub(a_, b_)); st4m<3>(VP[8], r_); }  // 0035f8fc vsub.xy vf8,vf5,vf8
    I_DSLL32(c, 2, 1, 0);  // 0035f900 dsll32 v0,at,0x0
    br = B_LTZ(c, 1);  // 0035f904 bltz at,0x0035f84c /0035f908 vftoi0.xy vf1,vf1
    { VUState& s = VS; using namespace vun; const uint32_t r0 = ftoi(VP[1].u[0], 1.0f); const uint32_t r1 = ftoi(VP[1].u[1], 1.0f); VP[1].u[0] = r0; VP[1].u[1] = r1; }
    if (br) { goto L_0035f84c; }
    br = B_GEZ(c, 2);  // 0035f90c bgez v0,0x0035f84c /0035f910 qmfc2 a0,vf4
    { const VUState& s = VS; c.gpr[4].lo = (static_cast<uint64_t>(VP[4].u[1]) << 32) | VP[4].u[0]; c.gpr[4].hi = (static_cast<uint64_t>(VP[4].u[3]) << 32) | VP[4].u[2]; }
    if (br) { goto L_0035f84c; }
    { const VUState& s = VS; c.gpr[2].lo = (static_cast<uint64_t>(VP[7].u[1]) << 32) | VP[7].u[0]; c.gpr[2].hi = (static_cast<uint64_t>(VP[7].u[3]) << 32) | VP[7].u[2]; }  // 0035f914 qmfc2 v0,vf7
    ;  // 0035f918 nop 
    { const VUState& s = VS; c.gpr[3].lo = (static_cast<uint64_t>(VP[8].u[1]) << 32) | VP[8].u[0]; c.gpr[3].hi = (static_cast<uint64_t>(VP[8].u[3]) << 32) | VP[8].u[2]; }  // 0035f91c qmfc2 v1,vf8
    I_XOR(c, 4, 4, 6);  // 0035f920 xor a0,a0,a2
    br = B_LTZ(c, 2);  // 0035f924 bltz v0,0x0035f84c /0035f928 dsll32 v0,v0,0x0
    I_DSLL32(c, 2, 2, 0);
    if (br) { goto L_0035f84c; }
    br = B_LTZ(c, 2);  // 0035f92c bltz v0,0x0035f84c /0035f930 or v1,v1,a0
    I_OR(c, 3, 3, 4);
    if (br) { goto L_0035f84c; }
    br = B_LTZ(c, 3);  // 0035f934 bltz v1,0x0035fc30 /0035f938 dsll32 v1,v1,0x0
    I_DSLL32(c, 3, 3, 0);
    if (br) { goto L_0035fc30; }
    br = B_LTZ(c, 3);  // 0035f93c bltz v1,0x0035fc30 /0035f940 qmfc2 at,vf1
    { const VUState& s = VS; c.gpr[1].lo = (static_cast<uint64_t>(VP[1].u[1]) << 32) | VP[1].u[0]; c.gpr[1].hi = (static_cast<uint64_t>(VP[1].u[3]) << 32) | VP[1].u[2]; }
    if (br) { goto L_0035fc30; }
L_0035f944:;
    I_LBU(c, 3, 20, 53);  // 0035f944 lbu v1,0x35(s4)
    ;  // 0035f948 nop 
    I_LHU(c, 4, 20, 54);  // 0035f94c lhu a0,0x36(s4)
    I_ADDI(c, 5, 31, 13310);  // 0035f950 addi a1,ra,0x33fe
    br = B_NE(c, 3, 0);  // 0035f954 bne v1,zero,0x0035f964 /0035f958 ori v1,zero,0xffff
    I_ORI(c, 3, 0, 0xffffu);
    if (br) { goto L_0035f964; }
    br = B_EQ(c, 3, 4);  // 0035f95c beq v1,a0,0x0035f97c /0035f960 nop
    ;
    if (br) { goto L_0035f97c; }
L_0035f964:;
    br = B_EQ(c, 16, 5);  // 0035f964 beq s0,a1,0x0035f97c /0035f968 lw v1,0x3f10(ra)
    I_LW(c, 3, 31, 16144);
    if (br) { goto L_0035f97c; }
    I_SUB(c, 3, 19, 3);  // 0035f96c sub v1,s3,v1
    I_SRL(c, 3, 3, 6);  // 0035f970 srl v1,v1,0x6
    I_SH(c, 3, 16, 0);  // 0035f974 sh v1,0x0(s0)
    I_ADDI(c, 16, 16, 2);  // 0035f978 addi s0,s0,0x2
L_0035f97c:;
    I_LW(c, 3, 31, 16128);  // 0035f97c lw v1,0x3f00(ra)
    ;  // 0035f980 nop 
    I_LW(c, 4, 31, 16132);  // 0035f984 lw a0,0x3f04(ra)
    I_DSRA32(c, 2, 1, 0);  // 0035f988 dsra32 v0,at,0x0
    I_LW(c, 5, 31, 16136);  // 0035f98c lw a1,0x3f08(ra)
    I_ADD(c, 1, 1, 0);  // 0035f990 add at,at,zero
    I_SUB(c, 6, 10, 2);  // 0035f994 sub a2,t2,v0
    I_LBU(c, 9, 20, 39);  // 0035f998 lbu t1,0x27(s4)
    br = B_LTZ(c, 6);  // 0035f99c bltz a2,0x0035f9e4 /0035f9a0 sub a2,v1,v0
    I_SUB(c, 6, 3, 2);
    if (br) { goto L_0035f9e4; }
    I_LHU(c, 7, 20, 46);  // 0035f9a4 lhu a3,0x2e(s4)
    I_ADDI(c, 8, 31, 14200);  // 0035f9a8 addi t0,ra,0x3778
    br = B_EQ(c, 8, 18);  // 0035f9ac beq t0,s2,0x0035f9e4 /0035f9b0 lhu t0,0x2c(s4)
    I_LHU(c, 8, 20, 44);
    if (br) { goto L_0035f9e4; }
    I_ADD(c, 7, 7, 11);  // 0035f9b4 add a3,a3,t3
    ;  // 0035f9b8 nop 
    I_SW(c, 7, 18, 0);  // 0035f9bc sw a3,0x0(s2)
    I_SW(c, 8, 18, 4);  // 0035f9c0 sw t0,0x4(s2)
    I_LHU(c, 7, 20, 28);  // 0035f9c4 lhu a3,0x1c(s4)
    I_LBU(c, 8, 20, 40);  // 0035f9c8 lbu t0,0x28(s4)
    I_ADD(c, 7, 7, 11);  // 0035f9cc add a3,a3,t3
    ;  // 0035f9d0 nop 
    I_SW(c, 7, 18, 896);  // 0035f9d4 sw a3,0x380(s2)
    I_SW(c, 8, 18, 900);  // 0035f9d8 sw t0,0x384(s2)
    I_ADDI(c, 18, 18, 8);  // 0035f9dc addi s2,s2,0x8
    ;  // 0035f9e0 nop 
L_0035f9e4:;
    br = B_NE(c, 9, 0);  // 0035f9e4 bne t1,zero,0x0035fb64 /0035f9e8 nop
    ;
    if (br) { goto L_0035fb64; }
    br = B_LEZ(c, 6);  // 0035f9ec blez a2,0x0035fb64 /0035f9f0 sub a2,v1,at
    I_SUB(c, 6, 3, 1);
    if (br) { goto L_0035fb64; }
    br = B_LEZ(c, 6);  // 0035f9f4 blez a2,0x0035fadc /0035f9f8 sub a2,a0,v0
    I_SUB(c, 6, 4, 2);
    if (br) { goto L_0035fadc; }
    br = B_LEZ(c, 6);  // 0035f9fc blez a2,0x0035fad4 /0035fa00 sub a2,a0,at
    I_SUB(c, 6, 4, 1);
    if (br) { goto L_0035fad4; }
    br = B_LEZ(c, 6);  // 0035fa04 blez a2,0x0035fa2c /0035fa08 sub a2,a1,v0
    I_SUB(c, 6, 5, 2);
    if (br) { goto L_0035fa2c; }
    br = B_LEZ(c, 6);  // 0035fa0c blez a2,0x0035fa24 /0035fa10 sub a2,a1,at
    I_SUB(c, 6, 5, 1);
    if (br) { goto L_0035fa24; }
    br = B_LEZ(c, 6);  // 0035fa14 blez a2,0x0035fa24 /0035fa18 nop
    ;
    if (br) { goto L_0035fa24; }
    I_ADDI(c, 10, 0, 20);  // 0035fa1c j 0x0035fa34 /0035fa20 addi t2,zero,0x14
    goto L_0035fa34;
L_0035fa24:;
    I_ADDI(c, 10, 0, 16);  // 0035fa24 j 0x0035fa34 /0035fa28 addi t2,zero,0x10
    goto L_0035fa34;
L_0035fa2c:;
    I_ADDI(c, 10, 0, 14);  // 0035fa2c addi t2,zero,0xe
    ;  // 0035fa30 nop 
L_0035fa34:;
    I_LHU(c, 2, 20, 22);  // 0035fa34 lhu v0,0x16(s4)
    I_LBU(c, 3, 20, 32);  // 0035fa38 lbu v1,0x20(s4)
    I_LHU(c, 4, 20, 30);  // 0035fa3c lhu a0,0x1e(s4)
    I_LBU(c, 5, 20, 38);  // 0035fa40 lbu a1,0x26(s4)
    I_LBU(c, 6, 20, 42);  // 0035fa44 lbu a2,0x2a(s4)
    ;  // 0035fa48 nop 
    I_SQ(c, 12, 29, 0);  // 0035fa4c sq t4,0x0(sp)
    ;  // 0035fa50 nop 
    I_SB(c, 3, 29, 0);  // 0035fa54 sb v1,0x0(sp)
    I_ADD(c, 2, 2, 11);  // 0035fa58 add v0,v0,t3
    I_SW(c, 2, 29, 4);  // 0035fa5c sw v0,0x4(sp)
    ;  // 0035fa60 nop 
    I_LHU(c, 2, 20, 26);  // 0035fa64 lhu v0,0x1a(s4)
    I_LBU(c, 3, 20, 35);  // 0035fa68 lbu v1,0x23(s4)
    I_SQ(c, 12, 29, 16);  // 0035fa6c sq t4,0x10(sp)
    ;  // 0035fa70 nop 
    I_SB(c, 3, 29, 16);  // 0035fa74 sb v1,0x10(sp)
    I_ADD(c, 2, 2, 11);  // 0035fa78 add v0,v0,t3
    I_SW(c, 2, 29, 20);  // 0035fa7c sw v0,0x14(sp)
    ;  // 0035fa80 nop 
    I_SQ(c, 13, 29, 32);  // 0035fa84 sq t5,0x20(sp)
    I_SRL(c, 5, 5, 2);  // 0035fa88 srl a1,a1,0x2
    I_SB(c, 5, 29, 32);  // 0035fa8c sb a1,0x20(sp)
    I_ADD(c, 4, 4, 11);  // 0035fa90 add a0,a0,t3
    I_SW(c, 4, 29, 36);  // 0035fa94 sw a0,0x24(sp)
    I_SLL(c, 5, 5, 2);  // 0035fa98 sll a1,a1,0x2
    I_SB(c, 5, 29, 46);  // 0035fa9c sb a1,0x2e(sp)
    ;  // 0035faa0 nop 
    I_SB(c, 6, 29, 44);  // 0035faa4 sb a2,0x2c(sp)
    ;  // 0035faa8 nop 
    I_SQ(c, 15, 29, 48);  // 0035faac sq t7,0x30(sp)
    I_ADDI(c, 30, 30, 64);  // 0035fab0 addi s8,s8,0x40
    I_SB(c, 10, 29, 60);  // 0035fab4 sb t2,0x3c(sp)
    I_ADDI(c, 29, 29, 64);  // 0035fab8 addi sp,sp,0x40
    I_ANDI(c, 1, 29, 0x700u);  // 0035fabc andi at,sp,0x700
    I_ADDI(c, 2, 0, 1792);  // 0035fac0 addi v0,zero,0x700
    br = B_NE(c, 1, 2);  // 0035fac4 bne at,v0,0x0035f84c /0035fac8 nop
    ;
    if (br) { goto L_0035f84c; }
    ;  // 0035facc j 0x0035fbdc /0035fad0 nop
    goto L_0035fbdc;
L_0035fad4:;
    I_ADDI(c, 10, 0, 10);  // 0035fad4 j 0x0035fae4 /0035fad8 addi t2,zero,0xa
    goto L_0035fae4;
L_0035fadc:;
    I_ADDI(c, 10, 0, 8);  // 0035fadc addi t2,zero,0x8
    ;  // 0035fae0 nop 
L_0035fae4:;
    I_LHU(c, 2, 20, 22);  // 0035fae4 lhu v0,0x16(s4)
    I_LBU(c, 3, 20, 34);  // 0035fae8 lbu v1,0x22(s4)
    I_LHU(c, 4, 20, 30);  // 0035faec lhu a0,0x1e(s4)
    I_LBU(c, 5, 20, 37);  // 0035faf0 lbu a1,0x25(s4)
    I_LBU(c, 6, 20, 42);  // 0035faf4 lbu a2,0x2a(s4)
    ;  // 0035faf8 nop 
    I_SQ(c, 12, 29, 0);  // 0035fafc sq t4,0x0(sp)
    ;  // 0035fb00 nop 
    I_SB(c, 3, 29, 0);  // 0035fb04 sb v1,0x0(sp)
    I_ADD(c, 2, 2, 11);  // 0035fb08 add v0,v0,t3
    I_SW(c, 2, 29, 4);  // 0035fb0c sw v0,0x4(sp)
    ;  // 0035fb10 nop 
    I_SQ(c, 14, 29, 16);  // 0035fb14 sq t6,0x10(sp)
    I_SRL(c, 5, 5, 2);  // 0035fb18 srl a1,a1,0x2
    I_SB(c, 5, 29, 16);  // 0035fb1c sb a1,0x10(sp)
    I_ADD(c, 4, 4, 11);  // 0035fb20 add a0,a0,t3
    I_SW(c, 4, 29, 20);  // 0035fb24 sw a0,0x14(sp)
    I_SLL(c, 5, 5, 2);  // 0035fb28 sll a1,a1,0x2
    I_SB(c, 5, 29, 30);  // 0035fb2c sb a1,0x1e(sp)
    ;  // 0035fb30 nop 
    I_SB(c, 6, 29, 28);  // 0035fb34 sb a2,0x1c(sp)
    ;  // 0035fb38 nop 
    I_SQ(c, 15, 29, 32);  // 0035fb3c sq t7,0x20(sp)
    I_ADDI(c, 30, 30, 48);  // 0035fb40 addi s8,s8,0x30
    I_SB(c, 10, 29, 44);  // 0035fb44 sb t2,0x2c(sp)
    I_ADDI(c, 29, 29, 48);  // 0035fb48 addi sp,sp,0x30
    I_ANDI(c, 1, 29, 0x700u);  // 0035fb4c andi at,sp,0x700
    I_ADDI(c, 2, 0, 1792);  // 0035fb50 addi v0,zero,0x700
    br = B_NE(c, 1, 2);  // 0035fb54 bne at,v0,0x0035f84c /0035fb58 nop
    ;
    if (br) { goto L_0035f84c; }
    ;  // 0035fb5c j 0x0035fbdc /0035fb60 nop
    goto L_0035fbdc;
L_0035fb64:;
    I_LHU(c, 2, 20, 20);  // 0035fb64 lhu v0,0x14(s4)
    I_LBU(c, 3, 20, 33);  // 0035fb68 lbu v1,0x21(s4)
    I_LHU(c, 4, 20, 30);  // 0035fb6c lhu a0,0x1e(s4)
    I_LBU(c, 5, 20, 36);  // 0035fb70 lbu a1,0x24(s4)
    I_LBU(c, 6, 20, 42);  // 0035fb74 lbu a2,0x2a(s4)
    ;  // 0035fb78 nop 
    I_SQ(c, 12, 29, 0);  // 0035fb7c sq t4,0x0(sp)
    I_ADDI(c, 10, 0, 6);  // 0035fb80 addi t2,zero,0x6
    I_SB(c, 3, 29, 0);  // 0035fb84 sb v1,0x0(sp)
    I_ADD(c, 2, 2, 11);  // 0035fb88 add v0,v0,t3
    I_SW(c, 2, 29, 4);  // 0035fb8c sw v0,0x4(sp)
    ;  // 0035fb90 nop 
    I_SQ(c, 13, 29, 16);  // 0035fb94 sq t5,0x10(sp)
    I_SRL(c, 5, 5, 2);  // 0035fb98 srl a1,a1,0x2
    I_SB(c, 5, 29, 16);  // 0035fb9c sb a1,0x10(sp)
    I_ADD(c, 4, 4, 11);  // 0035fba0 add a0,a0,t3
    I_SW(c, 4, 29, 20);  // 0035fba4 sw a0,0x14(sp)
    I_SLL(c, 5, 5, 2);  // 0035fba8 sll a1,a1,0x2
    I_SB(c, 5, 29, 30);  // 0035fbac sb a1,0x1e(sp)
    ;  // 0035fbb0 nop 
    I_SB(c, 6, 29, 28);  // 0035fbb4 sb a2,0x1c(sp)
    ;  // 0035fbb8 nop 
    I_SQ(c, 15, 29, 32);  // 0035fbbc sq t7,0x20(sp)
    I_ADDI(c, 30, 30, 48);  // 0035fbc0 addi s8,s8,0x30
    I_SB(c, 10, 29, 44);  // 0035fbc4 sb t2,0x2c(sp)
    I_ADDI(c, 29, 29, 48);  // 0035fbc8 addi sp,sp,0x30
    I_ANDI(c, 1, 29, 0x700u);  // 0035fbcc andi at,sp,0x700
    I_ADDI(c, 2, 0, 1792);  // 0035fbd0 addi v0,zero,0x700
    br = B_NE(c, 1, 2);  // 0035fbd4 bne at,v0,0x0035f84c /0035fbd8 nop
    ;
    if (br) { goto L_0035f84c; }
L_0035fbdc:;
    I_ANDI(c, 1, 29, 0x7ffu);  // 0035fbdc andi at,sp,0x7ff
    I_LUI(c, 4, 0x1000u);  // 0035fbe0 lui a0,0x1000
    I_ORI(c, 4, 4, 0xd000u);  // 0035fbe4 ori a0,a0,0xd000
    I_SUB(c, 2, 29, 1);  // 0035fbe8 sub v0,sp,at
L_0035fbec:;
    I_LW(c, 3, 4, 0);  // 0035fbec lw v1,0x0(a0)
    I_ANDI(c, 3, 3, 0x100u);  // 0035fbf0 andi v1,v1,0x100
    ;  // 0035fbf4 nop 
    ;  // 0035fbf8 nop 
    ;  // 0035fbfc nop 
    br = B_NE(c, 3, 0);  // 0035fc00 bne v1,zero,0x0035fbec /0035fc04 nop
    ;
    if (br) { goto L_0035fbec; }
    I_SW(c, 2, 4, 128);  // 0035fc08 sw v0,0x80(a0)
    I_SUB(c, 2, 30, 1);  // 0035fc0c sub v0,s8,at
    I_SW(c, 2, 4, 16);  // 0035fc10 sw v0,0x10(a0)
    I_SRL(c, 2, 1, 4);  // 0035fc14 srl v0,at,0x4
    I_SW(c, 2, 4, 32);  // 0035fc18 sw v0,0x20(a0)
    I_ORI(c, 2, 0, 0x100u);  // 0035fc1c ori v0,zero,0x100
    I_SW(c, 2, 4, 0);  // 0035fc20 sw v0,0x0(a0)
    I_SUB(c, 29, 29, 1);  // 0035fc24 sub sp,sp,at
    I_XORI(c, 29, 29, 0x800u);  // 0035fc28 j 0x0035f84c /0035fc2c xori sp,sp,0x800
    goto L_0035f84c;
L_0035fc30:;
    I_LHU(c, 1, 20, 56);  // 0035fc30 lhu at,0x38(s4)
    I_ADDI(c, 2, 31, 15328);  // 0035fc34 addi v0,ra,0x3be0
    I_ADD(c, 1, 1, 11);  // 0035fc38 add at,at,t3
    I_ADDI(c, 3, 0, 8);  // 0035fc3c addi v1,zero,0x8
    I_LD(c, 4, 1, 0);  // 0035fc40 ld a0,0x0(at)
    I_LD(c, 5, 1, 8);  // 0035fc44 ld a1,0x8(at)
    I_PEXTLH(c, 4, 4, 0);  // 0035fc48 pextlh a0,a0,zero
    I_PEXTLH(c, 5, 5, 0);  // 0035fc4c pextlh a1,a1,zero
L_0035fc50:;
    I_PSRAW(c, 4, 4, 10);  // 0035fc50 psraw a0,a0,0xa
    I_PSRAW(c, 5, 5, 10);  // 0035fc54 psraw a1,a1,0xa
    { VUState& s = VS; const u128 g = c.gpr[4]; VP[4].u[0] = static_cast<uint32_t>(g.lo); VP[4].u[1] = static_cast<uint32_t>(g.lo >> 32); VP[4].u[2] = static_cast<uint32_t>(g.hi); VP[4].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0035fc58 qmtc2 a0,vf4
    I_ADDI(c, 1, 1, 16);  // 0035fc5c addi at,at,0x10
    { VUState& s = VS; const u128 g = c.gpr[5]; VP[5].u[0] = static_cast<uint32_t>(g.lo); VP[5].u[1] = static_cast<uint32_t>(g.lo >> 32); VP[5].u[2] = static_cast<uint32_t>(g.hi); VP[5].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0035fc60 qmtc2 a1,vf5
    I_ADDI(c, 2, 2, 32);  // 0035fc64 addi v0,v0,0x20
    { VUState& s = VS; using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(VP[4].u[0])) * 1.0f); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(VP[4].u[1])) * 1.0f); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(VP[4].u[2])) * 1.0f); VP[4].u[0] = r0; VP[4].u[1] = r1; VP[4].u[2] = r2; }  // 0035fc68 vitof0.xyz vf4,vf4
    I_LD(c, 4, 1, 0);  // 0035fc6c ld a0,0x0(at)
    { VUState& s = VS; using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(VP[5].u[0])) * 1.0f); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(VP[5].u[1])) * 1.0f); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(VP[5].u[2])) * 1.0f); VP[5].u[0] = r0; VP[5].u[1] = r1; VP[5].u[2] = r2; }  // 0035fc70 vitof0.xyz vf5,vf5
    I_LD(c, 5, 1, 8);  // 0035fc74 ld a1,0x8(at)
    I_PEXTLH(c, 4, 4, 0);  // 0035fc78 pextlh a0,a0,zero
    I_PEXTLH(c, 5, 5, 0);  // 0035fc7c pextlh a1,a1,zero
    vp_sqc2(c, VP, 4, 2, 0);  // 0035fc80 sqc2 vf4,0x0(v0)
    I_ADDI(c, 3, 3, -2);  // 0035fc84 addi v1,v1,-0x2
    br = B_GTZ(c, 3);  // 0035fc88 bgtz v1,0x0035fc50 /0035fc8c sqc2 vf5,0x10(v0)
    vp_sqc2(c, VP, 5, 2, 16);
    if (br) { goto L_0035fc50; }
    vp_lqc2(c, VP, 5, 31, 15360);  // 0035fc90 lqc2 vf5,0x3c00(ra)
    vp_lqc2(c, VP, 6, 31, 15376);  // 0035fc94 lqc2 vf6,0x3c10(ra)
    vp_lqc2(c, VP, 7, 31, 15392);  // 0035fc98 lqc2 vf7,0x3c20(ra)
    vp_lqc2(c, VP, 8, 31, 15408);  // 0035fc9c lqc2 vf8,0x3c30(ra)
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[18])); const I4 b_ = cop4(VUN_BC(ld4(VP[5]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[kVpAcc], r_); }  // 0035fca0 vmulax.xyzw ACC,vf18,vf5
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[19])); const I4 b_ = cop4(VUN_BC(ld4(VP[5]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 0035fca4 vmadday.xyzw ACC,vf19,vf5
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[20])); const I4 b_ = cop4(VUN_BC(ld4(VP[5]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 0035fca8 vmaddaz.xyzw ACC,vf20,vf5
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[21])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 3)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[5], r_); }  // 0035fcac vmaddw.xyzw vf5,vf21,vf0
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[18])); const I4 b_ = cop4(VUN_BC(ld4(VP[6]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[kVpAcc], r_); }  // 0035fcb0 vmulax.xyzw ACC,vf18,vf6
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[19])); const I4 b_ = cop4(VUN_BC(ld4(VP[6]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 0035fcb4 vmadday.xyzw ACC,vf19,vf6
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[20])); const I4 b_ = cop4(VUN_BC(ld4(VP[6]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 0035fcb8 vmaddaz.xyzw ACC,vf20,vf6
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[21])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 3)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[6], r_); }  // 0035fcbc vmaddw.xyzw vf6,vf21,vf0
    { VUState& s = VS; using namespace vun; clip(s, VP[5].u[0], VP[5].u[1], VP[5].u[2], VP[5].u[3]); }  // 0035fcc0 vclipw.xyz vf5,vf5
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[18])); const I4 b_ = cop4(VUN_BC(ld4(VP[7]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[kVpAcc], r_); }  // 0035fcc4 vmulax.xyzw ACC,vf18,vf7
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[19])); const I4 b_ = cop4(VUN_BC(ld4(VP[7]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 0035fcc8 vmadday.xyzw ACC,vf19,vf7
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[20])); const I4 b_ = cop4(VUN_BC(ld4(VP[7]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 0035fccc vmaddaz.xyzw ACC,vf20,vf7
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[21])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 3)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[7], r_); }  // 0035fcd0 vmaddw.xyzw vf7,vf21,vf0
    { VUState& s = VS; using namespace vun; clip(s, VP[6].u[0], VP[6].u[1], VP[6].u[2], VP[6].u[3]); }  // 0035fcd4 vclipw.xyz vf6,vf6
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[18])); const I4 b_ = cop4(VUN_BC(ld4(VP[8]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[kVpAcc], r_); }  // 0035fcd8 vmulax.xyzw ACC,vf18,vf8
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[19])); const I4 b_ = cop4(VUN_BC(ld4(VP[8]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 0035fcdc vmadday.xyzw ACC,vf19,vf8
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[20])); const I4 b_ = cop4(VUN_BC(ld4(VP[8]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 0035fce0 vmaddaz.xyzw ACC,vf20,vf8
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[21])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 3)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[8], r_); }  // 0035fce4 vmaddw.xyzw vf8,vf21,vf0
    { VUState& s = VS; using namespace vun; clip(s, VP[7].u[0], VP[7].u[1], VP[7].u[2], VP[7].u[3]); }  // 0035fce8 vclipw.xyz vf7,vf7
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[5])); const I4 b_ = cop4(ld4(VP[22])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(VP[5], r_); }  // 0035fcec vmul.xy vf5,vf5,vf22
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[6])); const I4 b_ = cop4(ld4(VP[22])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(VP[6], r_); }  // 0035fcf0 vmul.xy vf6,vf6,vf22
    { VUState& s = VS; using namespace vun; clip(s, VP[8].u[0], VP[8].u[1], VP[8].u[2], VP[8].u[3]); }  // 0035fcf4 vclipw.xyz vf8,vf8
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[7])); const I4 b_ = cop4(ld4(VP[22])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(VP[7], r_); }  // 0035fcf8 vmul.xy vf7,vf7,vf22
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[8])); const I4 b_ = cop4(ld4(VP[22])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(VP[8], r_); }  // 0035fcfc vmul.xy vf8,vf8,vf22
    vp_lqc2(c, VP, 10, 31, 15424);  // 0035fd00 lqc2 vf10,0x3c40(ra)
    vp_lqc2(c, VP, 11, 31, 15440);  // 0035fd04 lqc2 vf11,0x3c50(ra)
    rc::cop2(c, 0x48419000u);  // 0035fd08 cfc2 at,vc2
    ;  // 0035fd0c nop 
    { VUState& s = VS; using namespace vun; clip(s, VP[5].u[0], VP[5].u[1], VP[5].u[2], VP[5].u[3]); }  // 0035fd10 vclipw.xyz vf5,vf5
    { VUState& s = VS; using namespace vun; clip(s, VP[6].u[0], VP[6].u[1], VP[6].u[2], VP[6].u[3]); }  // 0035fd14 vclipw.xyz vf6,vf6
    { VUState& s = VS; using namespace vun; clip(s, VP[7].u[0], VP[7].u[1], VP[7].u[2], VP[7].u[3]); }  // 0035fd18 vclipw.xyz vf7,vf7
    { VUState& s = VS; using namespace vun; clip(s, VP[8].u[0], VP[8].u[1], VP[8].u[2], VP[8].u[3]); }  // 0035fd1c vclipw.xyz vf8,vf8
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[18])); const I4 b_ = cop4(VUN_BC(ld4(VP[10]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[kVpAcc], r_); }  // 0035fd20 vmulax.xyzw ACC,vf18,vf10
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[19])); const I4 b_ = cop4(VUN_BC(ld4(VP[10]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 0035fd24 vmadday.xyzw ACC,vf19,vf10
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[20])); const I4 b_ = cop4(VUN_BC(ld4(VP[10]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 0035fd28 vmaddaz.xyzw ACC,vf20,vf10
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[21])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 3)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[5], r_); }  // 0035fd2c vmaddw.xyzw vf5,vf21,vf0
    rc::cop2(c, 0x48439000u);  // 0035fd30 cfc2 v1,vc2
    ;  // 0035fd34 nop 
    vp_lqc2(c, VP, 7, 31, 15456);  // 0035fd38 lqc2 vf7,0x3c60(ra)
    vp_lqc2(c, VP, 8, 31, 15472);  // 0035fd3c lqc2 vf8,0x3c70(ra)
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[18])); const I4 b_ = cop4(VUN_BC(ld4(VP[11]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[kVpAcc], r_); }  // 0035fd40 vmulax.xyzw ACC,vf18,vf11
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[19])); const I4 b_ = cop4(VUN_BC(ld4(VP[11]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 0035fd44 vmadday.xyzw ACC,vf19,vf11
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[20])); const I4 b_ = cop4(VUN_BC(ld4(VP[11]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 0035fd48 vmaddaz.xyzw ACC,vf20,vf11
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[21])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 3)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[6], r_); }  // 0035fd4c vmaddw.xyzw vf6,vf21,vf0
    { VUState& s = VS; using namespace vun; clip(s, VP[5].u[0], VP[5].u[1], VP[5].u[2], VP[5].u[3]); }  // 0035fd50 vclipw.xyz vf5,vf5
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[18])); const I4 b_ = cop4(VUN_BC(ld4(VP[7]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[kVpAcc], r_); }  // 0035fd54 vmulax.xyzw ACC,vf18,vf7
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[19])); const I4 b_ = cop4(VUN_BC(ld4(VP[7]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 0035fd58 vmadday.xyzw ACC,vf19,vf7
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[20])); const I4 b_ = cop4(VUN_BC(ld4(VP[7]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 0035fd5c vmaddaz.xyzw ACC,vf20,vf7
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[21])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 3)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[7], r_); }  // 0035fd60 vmaddw.xyzw vf7,vf21,vf0
    { VUState& s = VS; using namespace vun; clip(s, VP[6].u[0], VP[6].u[1], VP[6].u[2], VP[6].u[3]); }  // 0035fd64 vclipw.xyz vf6,vf6
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[18])); const I4 b_ = cop4(VUN_BC(ld4(VP[8]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[kVpAcc], r_); }  // 0035fd68 vmulax.xyzw ACC,vf18,vf8
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[19])); const I4 b_ = cop4(VUN_BC(ld4(VP[8]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 0035fd6c vmadday.xyzw ACC,vf19,vf8
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[20])); const I4 b_ = cop4(VUN_BC(ld4(VP[8]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 0035fd70 vmaddaz.xyzw ACC,vf20,vf8
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[21])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 3)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[8], r_); }  // 0035fd74 vmaddw.xyzw vf8,vf21,vf0
    { VUState& s = VS; using namespace vun; clip(s, VP[7].u[0], VP[7].u[1], VP[7].u[2], VP[7].u[3]); }  // 0035fd78 vclipw.xyz vf7,vf7
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[5])); const I4 b_ = cop4(ld4(VP[22])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(VP[5], r_); }  // 0035fd7c vmul.xy vf5,vf5,vf22
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[6])); const I4 b_ = cop4(ld4(VP[22])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(VP[6], r_); }  // 0035fd80 vmul.xy vf6,vf6,vf22
    { VUState& s = VS; using namespace vun; clip(s, VP[8].u[0], VP[8].u[1], VP[8].u[2], VP[8].u[3]); }  // 0035fd84 vclipw.xyz vf8,vf8
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[7])); const I4 b_ = cop4(ld4(VP[22])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(VP[7], r_); }  // 0035fd88 vmul.xy vf7,vf7,vf22
    I_SRL(c, 5, 1, 6);  // 0035fd8c srl a1,at,0x6
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[8])); const I4 b_ = cop4(ld4(VP[22])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(VP[8], r_); }  // 0035fd90 vmul.xy vf8,vf8,vf22
    I_SRL(c, 6, 1, 12);  // 0035fd94 srl a2,at,0xc
    I_SRL(c, 7, 1, 18);  // 0035fd98 srl a3,at,0x12
    I_AND(c, 1, 1, 5);  // 0035fd9c and at,at,a1
    I_AND(c, 6, 6, 7);  // 0035fda0 and a2,a2,a3
    ;  // 0035fda4 nop 
    rc::cop2(c, 0x48429000u);  // 0035fda8 cfc2 v0,vc2
    I_AND(c, 1, 1, 6);  // 0035fdac and at,at,a2
    { VUState& s = VS; using namespace vun; clip(s, VP[5].u[0], VP[5].u[1], VP[5].u[2], VP[5].u[3]); }  // 0035fdb0 vclipw.xyz vf5,vf5
    ;  // 0035fdb4 nop 
    { VUState& s = VS; using namespace vun; clip(s, VP[6].u[0], VP[6].u[1], VP[6].u[2], VP[6].u[3]); }  // 0035fdb8 vclipw.xyz vf6,vf6
    I_SRL(c, 5, 2, 6);  // 0035fdbc srl a1,v0,0x6
    { VUState& s = VS; using namespace vun; clip(s, VP[7].u[0], VP[7].u[1], VP[7].u[2], VP[7].u[3]); }  // 0035fdc0 vclipw.xyz vf7,vf7
    I_SRL(c, 6, 2, 12);  // 0035fdc4 srl a2,v0,0xc
    { VUState& s = VS; using namespace vun; clip(s, VP[8].u[0], VP[8].u[1], VP[8].u[2], VP[8].u[3]); }  // 0035fdc8 vclipw.xyz vf8,vf8
    I_SRL(c, 7, 2, 18);  // 0035fdcc srl a3,v0,0x12
    I_AND(c, 2, 2, 5);  // 0035fdd0 and v0,v0,a1
    I_AND(c, 6, 6, 7);  // 0035fdd4 and a2,a2,a3
    I_AND(c, 2, 2, 6);  // 0035fdd8 and v0,v0,a2
    ;  // 0035fddc nop 
    I_AND(c, 1, 1, 2);  // 0035fde0 and at,at,v0
    ;  // 0035fde4 nop 
    I_ANDI(c, 1, 1, 0x3fu);  // 0035fde8 andi at,at,0x3f
    ;  // 0035fdec nop 
    br = B_NE(c, 1, 0);  // 0035fdf0 bne at,zero,0x0035f84c /0035fdf4 cfc2 a0,vc2
    { vp_store(VS, VP); rc::cop2(c, 0x48449000u); vp_load(VS, VP); }
    if (br) { goto L_0035f84c; }
    I_OR(c, 3, 3, 4);  // 0035fdf8 or v1,v1,a0
    ;  // 0035fdfc nop 
    br = B_EQ(c, 3, 0);  // 0035fe00 beq v1,zero,0x0035f944 /0035fe04 qmfc2 at,vf1
    { const VUState& s = VS; c.gpr[1].lo = (static_cast<uint64_t>(VP[1].u[1]) << 32) | VP[1].u[0]; c.gpr[1].hi = (static_cast<uint64_t>(VP[1].u[3]) << 32) | VP[1].u[2]; }
    if (!br && mrp::world_native_on() && mrp::world_state_check() == 0 && mrp::world_sides_on() && (c.gpr[3].lo & 0x820820u) == 0 &&
        (c.r32(17) == 0x70003efcu ||
         (rd<uint8_t>(c.r32(20) + 0x27u) == 0 && static_cast<int32_t>(c.gpr[1].lo) > rd<int32_t>(0x70003f00u))))
        br = true;
    if (br) { goto L_0035f944; }
    I_LBU(c, 3, 20, 53);  // 0035fe08 lbu v1,0x35(s4)
    ;  // 0035fe0c nop 
    I_LHU(c, 4, 20, 54);  // 0035fe10 lhu a0,0x36(s4)
    I_ADDI(c, 5, 31, 13310);  // 0035fe14 addi a1,ra,0x33fe
    br = B_NE(c, 3, 0);  // 0035fe18 bne v1,zero,0x0035fe28 /0035fe1c ori v1,zero,0xffff
    I_ORI(c, 3, 0, 0xffffu);
    if (br) { goto L_0035fe28; }
    br = B_EQ(c, 3, 4);  // 0035fe20 beq v1,a0,0x0035fe40 /0035fe24 nop
    ;
    if (br) { goto L_0035fe40; }
L_0035fe28:;
    br = B_EQ(c, 16, 5);  // 0035fe28 beq s0,a1,0x0035fe40 /0035fe2c lw v1,0x3f10(ra)
    I_LW(c, 3, 31, 16144);
    if (br) { goto L_0035fe40; }
    I_SUB(c, 3, 19, 3);  // 0035fe30 sub v1,s3,v1
    I_SRL(c, 3, 3, 6);  // 0035fe34 srl v1,v1,0x6
    I_SH(c, 3, 16, 0);  // 0035fe38 sh v1,0x0(s0)
    I_ADDI(c, 16, 16, 2);  // 0035fe3c addi s0,s0,0x2
L_0035fe40:;
    { const VUState& s = VS; c.gpr[1].lo = (static_cast<uint64_t>(VP[1].u[1]) << 32) | VP[1].u[0]; c.gpr[1].hi = (static_cast<uint64_t>(VP[1].u[3]) << 32) | VP[1].u[2]; }  // 0035fe40 qmfc2 at,vf1
    I_ADDI(c, 2, 31, 16124);  // 0035fe44 addi v0,ra,0x3efc
    br = B_EQ(c, 2, 17);  // 0035fe48 beq v0,s1,0x0035f84c /0035fe4c sw s3,0x0(s1)
    I_SW(c, 19, 17, 0);
    if (br) { goto L_0035f84c; }
    I_ADDI(c, 17, 17, 4);  // 0035fe50 addi s1,s1,0x4
    I_DSRA32(c, 2, 1, 0);  // 0035fe54 dsra32 v0,at,0x0
    I_SUB(c, 6, 10, 2);  // 0035fe58 sub a2,t2,v0
    ;  // 0035fe5c nop 
    br = B_LTZ(c, 6);  // 0035fe60 bltz a2,0x0035fea8 /0035fe64 nop
    ;
    if (br) { goto L_0035fea8; }
    I_LHU(c, 7, 20, 46);  // 0035fe68 lhu a3,0x2e(s4)
    I_ADDI(c, 8, 31, 14200);  // 0035fe6c addi t0,ra,0x3778
    br = B_EQ(c, 8, 18);  // 0035fe70 beq t0,s2,0x0035fea8 /0035fe74 lhu t0,0x2c(s4)
    I_LHU(c, 8, 20, 44);
    if (br) { goto L_0035fea8; }
    I_ADD(c, 7, 7, 11);  // 0035fe78 add a3,a3,t3
    ;  // 0035fe7c nop 
    I_SW(c, 7, 18, 0);  // 0035fe80 sw a3,0x0(s2)
    I_SW(c, 8, 18, 4);  // 0035fe84 sw t0,0x4(s2)
    I_LHU(c, 7, 20, 28);  // 0035fe88 lhu a3,0x1c(s4)
    I_LBU(c, 8, 20, 40);  // 0035fe8c lbu t0,0x28(s4)
    I_ADD(c, 7, 7, 11);  // 0035fe90 add a3,a3,t3
    ;  // 0035fe94 nop 
    I_SW(c, 7, 18, 896);  // 0035fe98 sw a3,0x380(s2)
    I_SW(c, 8, 18, 900);  // 0035fe9c sw t0,0x384(s2)
    I_ADDI(c, 18, 18, 8);  // 0035fea0 addi s2,s2,0x8
    ;  // 0035fea4 nop 
L_0035fea8:;
    ;  // 0035fea8 j 0x0035f84c /0035feac nop
    goto L_0035f84c;
L_0035feb0:;
    c.set32(1, static_cast<int32_t>(hi(G.tfrag_chain_tmpl)));  // 0035feb0 lui at,0x1b
    I_ADDIU(c, 1, 1, lo(G.tfrag_chain_tmpl));  // 0035feb4 addiu at,at,-0x37c0
    I_LQ(c, 2, 1, 0);  // 0035feb8 lq v0,0x0(at)
    I_LQ(c, 3, 1, 16);  // 0035febc lq v1,0x10(at)
    I_LQ(c, 4, 1, 32);  // 0035fec0 lq a0,0x20(at)
    I_LQ(c, 5, 1, 48);  // 0035fec4 lq a1,0x30(at)
    I_SQ(c, 2, 29, 0);  // 0035fec8 sq v0,0x0(sp)
    I_SQ(c, 3, 29, 16);  // 0035fecc sq v1,0x10(sp)
    I_SQ(c, 4, 29, 32);  // 0035fed0 sq a0,0x20(sp)
    I_SQ(c, 5, 29, 48);  // 0035fed4 sq a1,0x30(sp)
    I_ADDI(c, 29, 29, 64);  // 0035fed8 addi sp,sp,0x40
    I_ADDI(c, 30, 30, 64);  // 0035fedc addi s8,s8,0x40
    I_ANDI(c, 1, 29, 0x7ffu);  // 0035fee0 andi at,sp,0x7ff
    I_LUI(c, 4, 0x1000u);  // 0035fee4 lui a0,0x1000
    I_ORI(c, 4, 4, 0xd000u);  // 0035fee8 ori a0,a0,0xd000
    I_SUB(c, 2, 29, 1);  // 0035feec sub v0,sp,at
L_0035fef0:;
    I_LW(c, 3, 4, 0);  // 0035fef0 lw v1,0x0(a0)
    I_ANDI(c, 3, 3, 0x100u);  // 0035fef4 andi v1,v1,0x100
    ;  // 0035fef8 nop 
    ;  // 0035fefc nop 
    ;  // 0035ff00 nop 
    br = B_NE(c, 3, 0);  // 0035ff04 bne v1,zero,0x0035fef0 /0035ff08 nop
    ;
    if (br) { goto L_0035fef0; }
    I_SW(c, 2, 4, 128);  // 0035ff0c sw v0,0x80(a0)
    I_SUB(c, 2, 30, 1);  // 0035ff10 sub v0,s8,at
    I_SW(c, 2, 4, 16);  // 0035ff14 sw v0,0x10(a0)
    I_SRL(c, 2, 1, 4);  // 0035ff18 srl v0,at,0x4
    I_SW(c, 2, 4, 32);  // 0035ff1c sw v0,0x20(a0)
    I_ORI(c, 2, 0, 0x100u);  // 0035ff20 ori v0,zero,0x100
    I_SW(c, 2, 4, 0);  // 0035ff24 sw v0,0x0(a0)
    I_SUB(c, 29, 29, 1);  // 0035ff28 sub sp,sp,at
    I_XORI(c, 29, 29, 0x800u);  // 0035ff2c xori sp,sp,0x800
    ;  // 0035ff30 nop 
    I_SW(c, 0, 18, 0);  // 0035ff34 sw zero,0x0(s2)
    I_SW(c, 0, 18, 896);  // 0035ff38 sw zero,0x380(s2)
    I_ADDI(c, 1, 0, -1);  // 0035ff3c addi at,zero,-0x1
    I_SH(c, 1, 16, 0);  // 0035ff40 sh at,0x0(s0)
    I_LUI(c, 4, 0x1000u);  // 0035ff44 lui a0,0x1000
    I_ORI(c, 4, 4, 0xd000u);  // 0035ff48 ori a0,a0,0xd000
L_0035ff4c:;
    I_LW(c, 3, 4, 0);  // 0035ff4c lw v1,0x0(a0)
    I_ANDI(c, 3, 3, 0x100u);  // 0035ff50 andi v1,v1,0x100
    br = B_EQ(c, 3, 0);  // 0035ff54 beq v1,zero,0x0035ff80 /0035ff58 addi v1,zero,0x10
    I_ADDI(c, 3, 0, 16);
    if (br) { goto L_0035ff80; }
L_0035ff5c:;
    ;  // 0035ff5c nop 
    I_ADDI(c, 3, 3, -1);  // 0035ff60 addi v1,v1,-0x1
    ;  // 0035ff64 nop 
    ;  // 0035ff68 nop 
    ;  // 0035ff6c nop 
    br = B_NE(c, 3, 0);  // 0035ff70 bne v1,zero,0x0035ff5c /0035ff74 nop
    ;
    if (br) { goto L_0035ff5c; }
    ;  // 0035ff78 j 0x0035ff4c /0035ff7c nop
    goto L_0035ff4c;
L_0035ff80:;
    c.set32(2, static_cast<int32_t>(hi(G.tfrag_end_queue)));  // 0035ff80 lui v0,0x22
    I_ADDIU(c, 2, 2, lo(G.tfrag_end_queue));  // 0035ff84 addiu v0,v0,0x6600
    I_SW(c, 2, 4, 16);  // 0035ff88 sw v0,0x10(a0)
    I_ADDI(c, 2, 0, 14208);  // 0035ff8c addi v0,zero,0x3780
    I_SW(c, 2, 4, 128);  // 0035ff90 sw v0,0x80(a0)
    I_ADDI(c, 2, 0, 56);  // 0035ff94 addi v0,zero,0x38
    I_SW(c, 2, 4, 32);  // 0035ff98 sw v0,0x20(a0)
    I_ORI(c, 2, 0, 0x100u);  // 0035ff9c ori v0,zero,0x100
    I_SW(c, 2, 4, 0);  // 0035ffa0 sw v0,0x0(a0)
    ;  // 0035ffa4 nop 
L_0035ffa8:;
    I_LW(c, 3, 4, 0);  // 0035ffa8 lw v1,0x0(a0)
    I_ANDI(c, 3, 3, 0x100u);  // 0035ffac andi v1,v1,0x100
    br = B_EQ(c, 3, 0);  // 0035ffb0 beq v1,zero,0x0035ffdc /0035ffb4 addi v1,zero,0x10
    I_ADDI(c, 3, 0, 16);
    if (br) { goto L_0035ffdc; }
L_0035ffb8:;
    ;  // 0035ffb8 nop 
    I_ADDI(c, 3, 3, -1);  // 0035ffbc addi v1,v1,-0x1
    ;  // 0035ffc0 nop 
    ;  // 0035ffc4 nop 
    ;  // 0035ffc8 nop 
    br = B_NE(c, 3, 0);  // 0035ffcc bne v1,zero,0x0035ffb8 /0035ffd0 nop
    ;
    if (br) { goto L_0035ffb8; }
    ;  // 0035ffd4 j 0x0035ffa8 /0035ffd8 nop
    goto L_0035ffa8;
L_0035ffdc:;
    I_ADDI(c, 16, 31, 15616);  // 0035ffdc addi s0,ra,0x3d00
    ;  // 0035ffe0 nop 
    br = B_EQ(c, 16, 17);  // 0035ffe4 beq s0,s1,0x00360208 /0035ffe8 nop
    ;
    if (br) { goto L_00360208; }
    I_SQ(c, 0, 29, 0);  // 0035ffec sq zero,0x0(sp)
    c.set32(2, static_cast<int32_t>(hi(G.tfrag_vu1b_size)));  // 0035fff0 lui v0,0x10
    I_ADDIU(c, 2, 2, lo(G.tfrag_vu1b_size));  // 0035fff4 addiu v0,v0,0x7110
    c.set32(1, static_cast<int32_t>(hi(G.tfrag_vu1b)));  // 0035fff8 lui at,0x10
    I_ADDIU(c, 1, 1, lo(G.tfrag_vu1b));  // 0035fffc addiu at,at,0x7120
    I_LW(c, 2, 2, 0);  // 00360000 lw v0,0x0(v0)
    I_SW(c, 1, 29, 4);  // 00360004 sw at,0x4(sp)
    I_LUI(c, 1, 0x3000u);  // 00360008 lui at,0x3000
    I_SW(c, 1, 29, 0);  // 0036000c sw at,0x0(sp)
    I_ADDI(c, 30, 30, 16);  // 00360010 addi s8,s8,0x10
    I_SH(c, 2, 29, 0);  // 00360014 sh v0,0x0(sp)
    I_ADDI(c, 29, 29, 16);  // 00360018 addi sp,sp,0x10
    c.set32(1, static_cast<int32_t>(hi(G.depth_range3)));  // 0036001c lui at,0x29
    I_ADDIU(c, 1, 1, lo(G.depth_range3));  // 00360020 addiu at,at,-0x2f80
    I_ADDI(c, 2, 0, 17);  // 00360024 addi v0,zero,0x11
    ;  // 00360028 nop 
L_0036002c:;
    I_LQ(c, 3, 1, 0);  // 0036002c lq v1,0x0(at)
    world_lod_tfrag_morph(c);
    I_ADDI(c, 1, 1, 16);  // 00360030 addi at,at,0x10
    I_ADDI(c, 2, 2, -1);  // 00360034 addi v0,v0,-0x1
    I_ADDI(c, 30, 30, 16);  // 00360038 addi s8,s8,0x10
    I_SQ(c, 3, 29, 0);  // 0036003c sq v1,0x0(sp)
    I_ADDI(c, 29, 29, 16);  // 00360040 addi sp,sp,0x10
    br = B_GTZ(c, 2);  // 00360044 bgtz v0,0x0036002c /00360048 nop
    ;
    if (br) { goto L_0036002c; }
L_0036004c:;
    br = B_EQ(c, 16, 17);  // 0036004c beq s0,s1,0x00360148 /00360050 lw s4,0x0(s0)
    I_LW(c, 20, 16, 0);
    if (br) { goto L_00360148; }
    I_ADDI(c, 16, 16, 4);  // 00360054 addi s0,s0,0x4
    I_ADDI(c, 10, 0, 2);  // 00360058 addi t2,zero,0x2
    I_LW(c, 11, 20, 16);  // 0036005c lw t3,0x10(s4)
    I_LHU(c, 2, 20, 22);  // 00360060 lhu v0,0x16(s4)
    I_LBU(c, 3, 20, 32);  // 00360064 lbu v1,0x20(s4)
    I_LHU(c, 4, 20, 30);  // 00360068 lhu a0,0x1e(s4)
    I_LBU(c, 5, 20, 38);  // 0036006c lbu a1,0x26(s4)
    I_LBU(c, 6, 20, 42);  // 00360070 lbu a2,0x2a(s4)
    I_SQ(c, 12, 29, 0);  // 00360074 sq t4,0x0(sp)
    ;  // 00360078 nop 
    I_SB(c, 3, 29, 0);  // 0036007c sb v1,0x0(sp)
    I_ADD(c, 2, 2, 11);  // 00360080 add v0,v0,t3
    I_SW(c, 2, 29, 4);  // 00360084 sw v0,0x4(sp)
    ;  // 00360088 nop 
    I_LHU(c, 2, 20, 26);  // 0036008c lhu v0,0x1a(s4)
    I_LBU(c, 3, 20, 35);  // 00360090 lbu v1,0x23(s4)
    I_SQ(c, 12, 29, 16);  // 00360094 sq t4,0x10(sp)
    ;  // 00360098 nop 
    I_SB(c, 3, 29, 16);  // 0036009c sb v1,0x10(sp)
    I_ADD(c, 2, 2, 11);  // 003600a0 add v0,v0,t3
    I_SW(c, 2, 29, 20);  // 003600a4 sw v0,0x14(sp)
    ;  // 003600a8 nop 
    I_SQ(c, 13, 29, 32);  // 003600ac sq t5,0x20(sp)
    I_SRL(c, 5, 5, 2);  // 003600b0 srl a1,a1,0x2
    I_SB(c, 5, 29, 32);  // 003600b4 sb a1,0x20(sp)
    I_ADD(c, 4, 4, 11);  // 003600b8 add a0,a0,t3
    I_SW(c, 4, 29, 36);  // 003600bc sw a0,0x24(sp)
    I_SLL(c, 5, 5, 2);  // 003600c0 sll a1,a1,0x2
    I_SB(c, 5, 29, 46);  // 003600c4 sb a1,0x2e(sp)
    ;  // 003600c8 nop 
    I_SB(c, 6, 29, 44);  // 003600cc sb a2,0x2c(sp)
    ;  // 003600d0 nop 
    I_SQ(c, 15, 29, 48);  // 003600d4 sq t7,0x30(sp)
    I_ADDI(c, 30, 30, 64);  // 003600d8 addi s8,s8,0x40
    I_SB(c, 10, 29, 60);  // 003600dc sb t2,0x3c(sp)
    I_ADDI(c, 29, 29, 64);  // 003600e0 addi sp,sp,0x40
    I_ANDI(c, 1, 29, 0x700u);  // 003600e4 andi at,sp,0x700
    I_ADDI(c, 2, 0, 1792);  // 003600e8 addi v0,zero,0x700
    br = B_NE(c, 1, 2);  // 003600ec bne at,v0,0x0036004c /003600f0 nop
    ;
    if (br) { goto L_0036004c; }
    I_ANDI(c, 1, 29, 0x7ffu);  // 003600f4 andi at,sp,0x7ff
    I_LUI(c, 4, 0x1000u);  // 003600f8 lui a0,0x1000
    I_ORI(c, 4, 4, 0xd000u);  // 003600fc ori a0,a0,0xd000
    I_SUB(c, 2, 29, 1);  // 00360100 sub v0,sp,at
L_00360104:;
    I_LW(c, 3, 4, 0);  // 00360104 lw v1,0x0(a0)
    I_ANDI(c, 3, 3, 0x100u);  // 00360108 andi v1,v1,0x100
    ;  // 0036010c nop 
    ;  // 00360110 nop 
    ;  // 00360114 nop 
    br = B_NE(c, 3, 0);  // 00360118 bne v1,zero,0x00360104 /0036011c nop
    ;
    if (br) { goto L_00360104; }
    I_SW(c, 2, 4, 128);  // 00360120 sw v0,0x80(a0)
    I_SUB(c, 2, 30, 1);  // 00360124 sub v0,s8,at
    I_SW(c, 2, 4, 16);  // 00360128 sw v0,0x10(a0)
    I_SRL(c, 2, 1, 4);  // 0036012c srl v0,at,0x4
    I_SW(c, 2, 4, 32);  // 00360130 sw v0,0x20(a0)
    I_ORI(c, 2, 0, 0x100u);  // 00360134 ori v0,zero,0x100
    I_SW(c, 2, 4, 0);  // 00360138 sw v0,0x0(a0)
    I_SUB(c, 29, 29, 1);  // 0036013c sub sp,sp,at
    I_XORI(c, 29, 29, 0x800u);  // 00360140 j 0x0036004c /00360144 xori sp,sp,0x800
    goto L_0036004c;
L_00360148:;
    c.set32(1, static_cast<int32_t>(hi(G.tfrag_chain_tmpl)));  // 00360148 lui at,0x1b
    I_ADDIU(c, 1, 1, lo(G.tfrag_chain_tmpl));  // 0036014c addiu at,at,-0x37c0
    I_LQ(c, 2, 1, 0);  // 00360150 lq v0,0x0(at)
    I_LQ(c, 3, 1, 16);  // 00360154 lq v1,0x10(at)
    I_LQ(c, 4, 1, 32);  // 00360158 lq a0,0x20(at)
    I_LQ(c, 5, 1, 48);  // 0036015c lq a1,0x30(at)
    I_SQ(c, 2, 29, 0);  // 00360160 sq v0,0x0(sp)
    I_SQ(c, 3, 29, 16);  // 00360164 sq v1,0x10(sp)
    I_SQ(c, 4, 29, 32);  // 00360168 sq a0,0x20(sp)
    I_SQ(c, 5, 29, 48);  // 0036016c sq a1,0x30(sp)
    I_ADDI(c, 29, 29, 64);  // 00360170 addi sp,sp,0x40
    I_ADDI(c, 30, 30, 64);  // 00360174 addi s8,s8,0x40
    I_ANDI(c, 1, 29, 0x7ffu);  // 00360178 andi at,sp,0x7ff
    I_LUI(c, 4, 0x1000u);  // 0036017c lui a0,0x1000
    I_ORI(c, 4, 4, 0xd000u);  // 00360180 ori a0,a0,0xd000
    I_SUB(c, 2, 29, 1);  // 00360184 sub v0,sp,at
L_00360188:;
    I_LW(c, 3, 4, 0);  // 00360188 lw v1,0x0(a0)
    I_ANDI(c, 3, 3, 0x100u);  // 0036018c andi v1,v1,0x100
    ;  // 00360190 nop 
    ;  // 00360194 nop 
    ;  // 00360198 nop 
    br = B_NE(c, 3, 0);  // 0036019c bne v1,zero,0x00360188 /003601a0 nop
    ;
    if (br) { goto L_00360188; }
    I_SW(c, 2, 4, 128);  // 003601a4 sw v0,0x80(a0)
    I_SUB(c, 2, 30, 1);  // 003601a8 sub v0,s8,at
    I_SW(c, 2, 4, 16);  // 003601ac sw v0,0x10(a0)
    I_SRL(c, 2, 1, 4);  // 003601b0 srl v0,at,0x4
    I_SW(c, 2, 4, 32);  // 003601b4 sw v0,0x20(a0)
    I_ORI(c, 2, 0, 0x100u);  // 003601b8 ori v0,zero,0x100
    I_SW(c, 2, 4, 0);  // 003601bc sw v0,0x0(a0)
    I_SUB(c, 29, 29, 1);  // 003601c0 sub sp,sp,at
    I_XORI(c, 29, 29, 0x800u);  // 003601c4 xori sp,sp,0x800
    ;  // 003601c8 nop 
    I_LUI(c, 4, 0x1000u);  // 003601cc lui a0,0x1000
    I_ORI(c, 4, 4, 0xd000u);  // 003601d0 ori a0,a0,0xd000
L_003601d4:;
    I_LW(c, 3, 4, 0);  // 003601d4 lw v1,0x0(a0)
    I_ANDI(c, 3, 3, 0x100u);  // 003601d8 andi v1,v1,0x100
    br = B_EQ(c, 3, 0);  // 003601dc beq v1,zero,0x00360208 /003601e0 addi v1,zero,0x10
    I_ADDI(c, 3, 0, 16);
    if (br) { goto L_00360208; }
L_003601e4:;
    ;  // 003601e4 nop 
    I_ADDI(c, 3, 3, -1);  // 003601e8 addi v1,v1,-0x1
    ;  // 003601ec nop 
    ;  // 003601f0 nop 
    ;  // 003601f4 nop 
    br = B_NE(c, 3, 0);  // 003601f8 bne v1,zero,0x003601e4 /003601fc nop
    ;
    if (br) { goto L_003601e4; }
    ;  // 00360200 j 0x003601d4 /00360204 nop
    goto L_003601d4;
L_00360208:;
    I_SW(c, 30, 28, static_cast<int32_t>(G.packet_cursor - t.gp));  // 00360208 sw s8,0x3cd8(gp)
    ;  // 0036020c nop 
    I_LUI(c, 1, 0x7000u);  // 00360210 lui at,0x7000
    I_LD(c, 31, 1, 16376);  // 00360214 ld ra,0x3ff8(at)
    I_LD(c, 30, 1, 16368);  // 00360218 ld s8,0x3ff0(at)
    I_LD(c, 29, 1, 16360);  // 0036021c ld sp,0x3fe8(at)
    I_LD(c, 23, 1, 16352);  // 00360220 ld s7,0x3fe0(at)
    I_LD(c, 22, 1, 16344);  // 00360224 ld s6,0x3fd8(at)
    I_LD(c, 21, 1, 16336);  // 00360228 ld s5,0x3fd0(at)
    I_LD(c, 20, 1, 16328);  // 0036022c ld s4,0x3fc8(at)
    I_LD(c, 19, 1, 16320);  // 00360230 ld s3,0x3fc0(at)
    I_LD(c, 18, 1, 16312);  // 00360234 ld s2,0x3fb8(at)
    I_LD(c, 17, 1, 16304);  // 00360238 ld s1,0x3fb0(at)
    I_LD(c, 16, 1, 16296);  // 0036023c ld s0,0x3fa8(at)
    ;  // 00360240 jr ra /00360244 nop
    { vp_store(VS, VP); return; }
    // (not reached: the last block jumps back or returns)
    vp_store(VS, VP);
}

// ---- tools/recomp/promote_vu.py: end ----

}  // namespace rac2::game
