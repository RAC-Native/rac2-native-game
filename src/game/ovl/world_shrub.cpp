// The shrub pass (render_frame's flag 8; rac1-native's world_shrub_pass 0x286e60 and its parts, ovl/world_cull.cpp and
// its generated world_cull.cpp): every image's copy replaced by one port through the images' table (image_table.h).
// docs/port-render-inventory.md, "The world passes"; docs/image-table.md, "The shrub pass".
//
// The pass and its packet part are compiled C, ported by hand (as rac1's). The cull, the textures' packets, the lighting
// and the end routine are hand-written assembly (the cull: VU0 macro code woven into the EE's, the scratchpad double
// buffered by its DMA registers, sp and ra used as scratchpad pointers), kept instruction for instruction from RC2's
// generated code as the moby draw loop is (tools/recomp/port_body.py writes their bodies: each line's MIPS as its
// comment, labels by level01's address, the addresses from the table: G. the globals, t.f. the callees, F the function's
// own copy).
//
// RC2's differences from rac1's: no render-enables test (rac1's EN + 0x20 / 0x1c); the lighting list copied out by the
// scratchpad's DMA (spr_to_ram, 0x40 quadwords from 0x3200) before the packet part, not after; two VU1 chains in the
// cull (shrub_vu1, shrub_vu1b); the textures' count in shrub_tex_n.
#include "game/image_table.h"
#include "game/ovl/moby_draw.h"
#include "game/ports.h"
#include "game/vu_promote.h"
#include "game/ovl/world_pass.h"
#include "native/world_adapter.h"

#include <runtime/mrp/world_direct.h>
#include <runtime/recomp/rc_kernel.h>
#include <runtime/recomp/rc_ops.h>
#include <runtime/vu/vu_native.h>
#include <runtime/vu/vu_native_fast.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace rac2::game {

using namespace rac2::rc;
using world::Fn;
using world::hi;
using world::lo;

namespace {
// (host) The cull's four lists of visible instances, in the scratchpad 256 (the near ones, per class), 256 (the fading ones), 768
// (the far ones' quads) and 128 entries (those across the view's edge): a full list drops the instance, an object missing from the
// picture. The original's view and distances fit; at 32:9 with the distances scaled (world_lod.cpp) they do not. The lists are
// kept in the host's memory above the EE's 32 MB, past the moby pass's packets (moby_pass.cpp). A class's block of instances (0x50
// bytes each, the near and the fading) is skipped by a tag the original makes from a 16-bit length, 819 instances at most (level 3
// shows over 1,000 of one class at 32:9): the host keeps the whole length.
// RAC2_SHRUB_ROOM=0: in the scratchpad, as the original.
enum ShrubList { kNear, kFading, kFar, kEdge };
struct ShrubListAt { uint32_t spr, spr_n, room, room_n; };
constexpr ShrubListAt kShrubLists[4] = {
    {0x70002c00u, 256, 0x0280a000u, 4096},
    {0x70003700u, 256, 0x02801000u, 2048},
    {0x70002000u, 768, 0x02804000u, 4096},
    {0x70003d00u, 128, 0x02808000u, 1024},
};
uint32_t g_shrub_block[64] = {};  // (by class, as the table at 0x3000: its block's bytes)
const bool g_shrub_room = std::getenv("RAC2_SHRUB_ROOM") == nullptr || std::atoi(std::getenv("RAC2_SHRUB_ROOM")) != 0;
uint64_t g_shrub_dropped[4] = {};

int32_t shrub_list(ShrubList l) { return static_cast<int32_t>(g_shrub_room ? kShrubLists[l].room : kShrubLists[l].spr); }

// v0 for the loop's `beq at,v0` (at: the list's next entry): at itself when the list is full
void shrub_list_end(Ctx& c, ShrubList l) {
    const ShrubListAt& k = kShrubLists[l];
    const uint32_t at = c.r32(1);
    const uint32_t end = g_shrub_room ? k.room + 4 * k.room_n : k.spr + 4 * k.spr_n;
    const bool full = at == end;
    if (full) ++g_shrub_dropped[l];
    c.set32(2, static_cast<int32_t>(full ? at : end));
}

// the class's block, from a0 to the cursor s8, noted as its word goes to the table (at: its entry less 0x3000)
void shrub_block_note(Ctx& c) { g_shrub_block[((c.r32(1) - c.r32(31)) / 4) & 63u] = c.r32(30) - c.r32(4); }
// a0: the block's bytes (at: past its entry in the table)
void shrub_block_bytes(Ctx& c) { c.set32(4, static_cast<int32_t>(g_shrub_block[((c.r32(1) - c.r32(31) - 0x3004u) / 4) & 63u])); }

// a line on stderr, at most one every 10 s, when a list dropped more instances
void shrub_list_check() {
    static uint64_t next = 0, last = 0;
    const uint64_t* d = g_shrub_dropped;
    const uint64_t n = d[0] + d[1] + d[2] + d[3];
    if (n == last) return;
    const uint64_t v = rc::kernel_vsyncs();
    if (v < next) return;
    next = v + 600, last = n;
    std::fprintf(stderr, "[shrub-pass] vsync %llu: instances dropped by a full list so far: near %llu, fading %llu, far %llu, at the edge %llu\n",
                 static_cast<unsigned long long>(v), static_cast<unsigned long long>(d[0]), static_cast<unsigned long long>(d[1]),
                 static_cast<unsigned long long>(d[2]), static_cast<unsigned long long>(d[3]));
}
}  // namespace

// The pass: the tag reserved at the packet cursor (shrub_chain), the textures' first free GS word reset, the cull, the
// lighting list copied out of the scratchpad, the packet part.
// orig: L1:0x00350dc8 (L22 0x35e380, front 0x2e11c0: every image's copy, image_table.h)
void world_shrub_pass(Ctx& c) {
    const ImageTable& t = image_row("world_shrub_pass");
    const ImageTable::Globals& G = t.g;
    const Fn f{c, t.f.world_shrub_pass};
    const uint64_t ra = c.gpr[31].lo;
    const uint32_t sp = c.r32(29) - 0x10;
    c.set32(29, static_cast<int32_t>(sp));
    wr<uint64_t>(sp, ra);
    const uint32_t cur = rd<uint32_t>(G.packet_cursor), base = rd<uint32_t>(G.tex_base_start);
    wr<uint32_t>(G.shrub_chain, cur);
    wr<uint32_t>(G.tex_base, base);
    wr<uint32_t>(G.packet_cursor, cur + 0x10);
    f.set(1, hi(G.tex_base)), f.set(2, cur + 0x10), f.set(3, base), f.set(4, 0);
    f.call(0x38, t.f.flush_cache);
    f.call(0x40, t.f.world_shrub_cull);
    shrub_list_check();  // (host)
    const bool engines = native::world_engines(native::kShrubs);  // (host: RAC2_NATIVE_WORLD=draw)
    if (!engines) mrp::world_direct_shrub_note(cur + 0x10, rd<uint32_t>(G.packet_cursor));  // (host: its instances straight to the MRP, world_direct.h)
    f.set(4, G.shrub_lights), f.set(5, 0x3200), f.set(6, 0x40);
    f.call(0x54, t.f.spr_to_ram);
    f.call(0x5c, t.f.world_shrub_packets);
    if (engines) world::pass_skipped(G, cur);
    c.gpr[31].lo = ra;
    c.set32(29, static_cast<int32_t>(sp + 0x10));
}

// The packet part (world_pass.h): the textures' upload packets, a0 the first free GS word.
// orig: L1:0x00350ba0 (L22 0x35e158, front 0x2e0f98)
void world_shrub_packets(Ctx& c) {
    const ImageTable& t = image_row("world_shrub_packets");
    const Fn f{c, t.f.world_shrub_packets};
    world::pass_packets(c, t, f, t.g.shrub_chain, t.g.shrub_tex_max, t.g.shrub_tex_msg, 0x74, 0x8c, [&] {
        f.set(4, rd<uint32_t>(t.g.tex_base));
        f.call(0x6c, t.f.world_shrub_texture_packets);
    });
}


void world_shrub_cull_vp(Ctx& c);
// The cull and chain builder (rac1's world_shrub_cull 0x286f10): the instances (shrub_inst, 0x40 bytes each) tested
// against the view on VU0, double buffered through the scratchpad (toSPR in, fromSPR out), the visible ones' packets
// written into the frame's chain by class, the lighting list (scratchpad 0x3200) and the end routine's queue built. The
// far ones as camera-facing quads (the second VU1 chain, shrub_vu1b). Its two inner blocks are reached by a stored
// return address (scratchpad 0x3fa0: F + 0x604, F + 0x1398) and `jr`, as the original.
// orig: L1:0x00350e30 (L22 0x35e3e8, front 0x2e1228)
void world_shrub_cull(Ctx& c) {
    if (vp_can()) { world_shrub_cull_vp(c); return; }  // (tools/recomp/promote_vu.py: its VU0 registers its own)
    world_lod_shrub_begin();  // (host: the level of detail, world_lod.cpp)
    const ImageTable& t = image_row("world_shrub_cull");
    const ImageTable::Globals& G = t.g;
    (void)G;
    const uint32_t F = t.f.world_shrub_cull;
    bool br = false; (void)br;
    const uint32_t ra0 = W(c, 31);
    I_LUI(c, 1, 0x7000u);  // 00350e30 lui at,0x7000
    I_SD(c, 31, 1, 16376);  // 00350e34 sd ra,0x3ff8(at)
    I_SD(c, 30, 1, 16368);  // 00350e38 sd s8,0x3ff0(at)
    I_SD(c, 29, 1, 16360);  // 00350e3c sd sp,0x3fe8(at)
    I_SD(c, 23, 1, 16352);  // 00350e40 sd s7,0x3fe0(at)
    I_SD(c, 22, 1, 16344);  // 00350e44 sd s6,0x3fd8(at)
    I_SD(c, 21, 1, 16336);  // 00350e48 sd s5,0x3fd0(at)
    I_SD(c, 20, 1, 16328);  // 00350e4c sd s4,0x3fc8(at)
    I_SD(c, 19, 1, 16320);  // 00350e50 sd s3,0x3fc0(at)
    I_SD(c, 18, 1, 16312);  // 00350e54 sd s2,0x3fb8(at)
    I_SD(c, 17, 1, 16304);  // 00350e58 sd s1,0x3fb0(at)
    I_SD(c, 16, 1, 16296);  // 00350e5c sd s0,0x3fa8(at)
    I_LUI(c, 31, 0x7000u);  // 00350e60 lui ra,0x7000
    I_LW(c, 19, 28, static_cast<int32_t>(G.shrub_inst - t.gp));  // 00350e64 lw s3,0x3ad0(gp)
    I_LW(c, 1, 28, static_cast<int32_t>(G.shrub_class_n - t.gp));  // 00350e68 lw at,0x3ac0(gp)
    c.set32(2, static_cast<int32_t>(hi(G.shrub_classes)));  // 00350e6c lui v0,0x22
    I_ADDIU(c, 2, 2, lo(G.shrub_classes));  // 00350e70 addiu v0,v0,-0xee0
    I_LW(c, 3, 28, static_cast<int32_t>(G.shrub_inst_end - t.gp));  // 00350e74 lw v1,0x3ad8(gp)
    I_LW(c, 4, 28, static_cast<int32_t>(G.shrub_colours - t.gp));  // 00350e78 lw a0,0x3ad4(gp)
    ;  // 00350e7c nop 
    c.set32(5, shrub_list(kFading));  // 00350e80 addi a1,ra,0x3700
    c.set32(6, shrub_list(kEdge));  // 00350e84 addi a2,ra,0x3d00
    c.set32(7, shrub_list(kFar));  // 00350e88 addi a3,ra,0x2000
    I_ADDI(c, 8, 31, 12800);  // 00350e8c addi t0,ra,0x3200
    I_SW(c, 1, 31, 16224);  // 00350e90 sw at,0x3f60(ra)
    I_SW(c, 2, 31, 16228);  // 00350e94 sw v0,0x3f64(ra)
    I_SW(c, 3, 31, 16292);  // 00350e98 sw v1,0x3fa4(ra)
    I_SW(c, 4, 31, 16264);  // 00350e9c sw a0,0x3f88(ra)
    I_SW(c, 5, 31, 16240);  // 00350ea0 sw a1,0x3f70(ra)
    I_SW(c, 6, 31, 16244);  // 00350ea4 sw a2,0x3f74(ra)
    I_SW(c, 7, 31, 16236);  // 00350ea8 sw a3,0x3f6c(ra)
    I_SW(c, 8, 31, 16268);  // 00350eac sw t0,0x3f8c(ra)
    I_ADDI(c, 19, 19, -64);  // 00350eb0 addi s3,s3,-0x40
    I_ADDI(c, 25, 0, 0);  // 00350eb4 addi t9,zero,0x0
    I_ADDI(c, 2, 31, 15104);  // 00350eb8 addi v0,ra,0x3b00
    c.set32(1, static_cast<int32_t>(hi(G.world_spr_tab)));  // 00350ebc lui at,0x29
    I_ADDIU(c, 1, 1, lo(G.world_spr_tab));  // 00350ec0 addiu at,at,-0x1740
    I_ADDI(c, 3, 2, 256);  // 00350ec4 addi v1,v0,0x100
L_00350ec8:;
    I_LQ(c, 4, 1, 0);  // 00350ec8 lq a0,0x0(at)
    I_LQ(c, 5, 1, 16);  // 00350ecc lq a1,0x10(at)
    I_SQ(c, 4, 2, 0);  // 00350ed0 sq a0,0x0(v0)
    I_ADDI(c, 1, 1, 32);  // 00350ed4 addi at,at,0x20
    I_SQ(c, 5, 2, 16);  // 00350ed8 sq a1,0x10(v0)
    I_ADDI(c, 2, 2, 32);  // 00350edc addi v0,v0,0x20
    br = B_NE(c, 2, 3);  // 00350ee0 bne v0,v1,0x00350ec8 /00350ee4 nop
    ;
    if (br) { goto L_00350ec8; }
    c.set32(1, static_cast<int32_t>(hi(G.world_spr_consts)));  // 00350ee8 lui at,0x1b
    I_ADDIU(c, 1, 1, lo(G.world_spr_consts));  // 00350eec addiu at,at,-0x2dd0
    I_LQ(c, 2, 1, 0);  // 00350ef0 lq v0,0x0(at)
    I_LQ(c, 3, 1, 16);  // 00350ef4 lq v1,0x10(at)
    I_SQ(c, 2, 31, 15360);  // 00350ef8 sq v0,0x3c00(ra)
    I_SQ(c, 3, 31, 15376);  // 00350efc sq v1,0x3c10(ra)
    I_LW(c, 2, 28, static_cast<int32_t>(G.frame_counter - t.gp));  // 00350f00 lw v0,0x2fa8(gp)
    I_SW(c, 2, 31, 15392);  // 00350f04 sw v0,0x3c20(ra)
    c.set32(2, static_cast<int32_t>(hi((F + 0x604))));  // 00350f08 lui v0,0x35
    I_ADDIU(c, 2, 2, lo((F + 0x604)));  // 00350f0c addiu v0,v0,0x1434
    I_SW(c, 2, 31, 16288);  // 00350f10 sw v0,0x3fa0(ra)
    ;  // 00350f14 nop 
    I_ADDI(c, 1, 0, 2);  // 00350f18 addi at,zero,0x2
    I_ADDI(c, 2, 0, 238);  // 00350f1c addi v0,zero,0xee
    I_ADDI(c, 3, 0, 17);  // 00350f20 addi v1,zero,0x11
    I_SW(c, 1, 31, 16252);  // 00350f24 sw at,0x3f7c(ra)
    I_SW(c, 2, 31, 16256);  // 00350f28 sw v0,0x3f80(ra)
    I_SW(c, 3, 31, 16260);  // 00350f2c sw v1,0x3f84(ra)
    I_LW(c, 30, 28, static_cast<int32_t>(G.packet_cursor - t.gp));  // 00350f30 lw s8,0x3cd8(gp)
    I_ADDI(c, 29, 31, 0);  // 00350f34 addi sp,ra,0x0
    I_ADDI(c, 1, 31, 4096);  // 00350f38 addi at,ra,0x1000
    I_ADDI(c, 2, 31, 8192);  // 00350f3c addi v0,ra,0x2000
L_00350f40:;
    I_SQ(c, 0, 1, 0);  // 00350f40 sq zero,0x0(at)
    I_ADDI(c, 1, 1, 32);  // 00350f44 addi at,at,0x20
    ;  // 00350f48 nop 
    ;  // 00350f4c nop 
    ;  // 00350f50 nop 
    br = B_NE(c, 1, 2);  // 00350f54 bne at,v0,0x00350f40 /00350f58 sq zero,-0x10(at)
    I_SQ(c, 0, 1, -16);
    if (br) { goto L_00350f40; }
    I_LUI(c, 2, 0x4480u);  // 00350f5c lui v0,0x4480
    c.set32(1, static_cast<int32_t>(hi(G.camera)));  // 00350f60 lui at,0x1c
    I_ADDIU(c, 1, 1, lo(G.camera));  // 00350f64 addiu at,at,-0x6c80
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[2]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00350f68 qmtc2 v0,vf1
    I_LQC2(c, 24, 1, 320);  // 00350f6c lqc2 vf24,0x140(at)
    I_LQC2(c, 25, 1, 0);  // 00350f70 lqc2 vf25,0x0(at)
    I_LQC2(c, 26, 1, 16);  // 00350f74 lqc2 vf26,0x10(at)
    I_LQC2(c, 27, 1, 32);  // 00350f78 lqc2 vf27,0x20(at)
    I_LQC2(c, 28, 1, 128);  // 00350f7c lqc2 vf28,0x80(at)
    I_LQC2(c, 29, 1, 144);  // 00350f80 lqc2 vf29,0x90(at)
    I_LQC2(c, 30, 1, 160);  // 00350f84 lqc2 vf30,0xa0(at)
    I_LQC2(c, 31, 1, 176);  // 00350f88 lqc2 vf31,0xb0(at)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vmul(a_, b_)); st4m<8>(s.vf[24], r_); }  // 00350f8c vmulx.w vf24,vf0,vf1
    ;  // 00350f90 nop 
    c.set32(1, static_cast<int32_t>(hi(G.projection)));  // 00350f94 lui at,0x1c
    I_ADDIU(c, 1, 1, lo(G.projection));  // 00350f98 addiu at,at,-0x2640
    I_LQC2(c, 18, 1, 544);  // 00350f9c lqc2 vf18,0x220(at)
    I_LQC2(c, 19, 1, 160);  // 00350fa0 lqc2 vf19,0xa0(at)
    I_LQC2(c, 20, 1, 176);  // 00350fa4 lqc2 vf20,0xb0(at)
    I_LQC2(c, 21, 1, 464);  // 00350fa8 lqc2 vf21,0x1d0(at)
    I_LQC2(c, 22, 1, 480);  // 00350fac lqc2 vf22,0x1e0(at)
    I_LQC2(c, 23, 1, 496);  // 00350fb0 lqc2 vf23,0x1f0(at)
    I_LUI(c, 1, 0x3a80u);  // 00350fb4 lui at,0x3a80
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00350fb8 qmtc2 at,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[19])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.vf[19], r_); }  // 00350fbc vmulx.xy vf19,vf19,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[23])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.vf[23], r_); }  // 00350fc0 vmulx.xy vf23,vf23,vf1
    I_LQ(c, 1, 28, static_cast<int32_t>(G.shrub_gs_tmpl - t.gp));  // 00350fc4 lq at,-0x21f0(gp)
    I_LQ(c, 2, 28, static_cast<int32_t>((G.shrub_gs_tmpl + 0x10) - t.gp));  // 00350fc8 lq v0,-0x21e0(gp)
    I_LQ(c, 3, 28, static_cast<int32_t>((G.shrub_gs_tmpl + 0x20) - t.gp));  // 00350fcc lq v1,-0x21d0(gp)
    I_LQ(c, 4, 28, static_cast<int32_t>((G.shrub_gs_tmpl + 0x30) - t.gp));  // 00350fd0 lq a0,-0x21c0(gp)
    I_LQ(c, 5, 28, static_cast<int32_t>((G.shrub_gs_tmpl + 0x40) - t.gp));  // 00350fd4 lq a1,-0x21b0(gp)
    I_LQ(c, 6, 28, static_cast<int32_t>((G.shrub_gs_tmpl + 0x50) - t.gp));  // 00350fd8 lq a2,-0x21a0(gp)
    I_SQ(c, 1, 31, 16128);  // 00350fdc sq at,0x3f00(ra)
    I_SQ(c, 2, 31, 16144);  // 00350fe0 sq v0,0x3f10(ra)
    I_SQ(c, 3, 31, 16160);  // 00350fe4 sq v1,0x3f20(ra)
    I_SQ(c, 4, 31, 16176);  // 00350fe8 sq a0,0x3f30(ra)
    I_SQ(c, 5, 31, 16192);  // 00350fec sq a1,0x3f40(ra)
    I_SQ(c, 6, 31, 16208);  // 00350ff0 sq a2,0x3f50(ra)
    I_SQ(c, 0, 29, 0);  // 00350ff4 sq zero,0x0(sp)
    c.set32(2, static_cast<int32_t>(hi(G.shrub_vu1_size)));  // 00350ff8 lui v0,0x10
    I_ADDIU(c, 2, 2, lo(G.shrub_vu1_size));  // 00350ffc addiu v0,v0,0x1850
    c.set32(1, static_cast<int32_t>(hi(G.shrub_vu1)));  // 00351000 lui at,0x10
    I_ADDIU(c, 1, 1, lo(G.shrub_vu1));  // 00351004 addiu at,at,0x1860
    I_LW(c, 2, 2, 0);  // 00351008 lw v0,0x0(v0)
    I_SW(c, 1, 29, 4);  // 0035100c sw at,0x4(sp)
    I_LUI(c, 1, 0x3000u);  // 00351010 lui at,0x3000
    I_SW(c, 1, 29, 0);  // 00351014 sw at,0x0(sp)
    I_ADDI(c, 30, 30, 16);  // 00351018 addi s8,s8,0x10
    I_SH(c, 2, 29, 0);  // 0035101c sh v0,0x0(sp)
    I_ADDI(c, 29, 29, 16);  // 00351020 addi sp,sp,0x10
    c.set32(1, static_cast<int32_t>(hi(G.depth_range2)));  // 00351024 lui at,0x29
    I_ADDIU(c, 1, 1, lo(G.depth_range2));  // 00351028 addiu at,at,-0x2d80
    I_LQ(c, 2, 1, 0);  // 0035102c lq v0,0x0(at)
    I_LQ(c, 3, 1, 16);  // 00351030 lq v1,0x10(at)
    I_LQ(c, 4, 1, 32);  // 00351034 lq a0,0x20(at)
    I_LQ(c, 5, 1, 48);  // 00351038 lq a1,0x30(at)
    I_LQ(c, 6, 1, 64);  // 0035103c lq a2,0x40(at)
    I_SQ(c, 2, 29, 0);  // 00351040 sq v0,0x0(sp)
    I_SQ(c, 3, 29, 16);  // 00351044 sq v1,0x10(sp)
    I_SQ(c, 4, 29, 32);  // 00351048 sq a0,0x20(sp)
    I_SQ(c, 5, 29, 48);  // 0035104c sq a1,0x30(sp)
    I_SQ(c, 6, 29, 64);  // 00351050 sq a2,0x40(sp)
    I_ADDI(c, 29, 29, 80);  // 00351054 addi sp,sp,0x50
    I_ADDI(c, 30, 30, 80);  // 00351058 addi s8,s8,0x50
    I_SW(c, 30, 31, 16272);  // 0035105c sw s8,0x3f90(ra)
    I_ADDI(c, 30, 30, 16);  // 00351060 addi s8,s8,0x10
    I_SQ(c, 0, 29, 0);  // 00351064 sq zero,0x0(sp)
    I_ADDI(c, 29, 29, 16);  // 00351068 addi sp,sp,0x10
    c.set32(1, static_cast<int32_t>(hi(G.shrub_chain_tmpl)));  // 0035106c lui at,0x1b
    I_ADDIU(c, 1, 1, lo(G.shrub_chain_tmpl));  // 00351070 addiu at,at,-0x3780
    I_LQ(c, 2, 1, 0);  // 00351074 lq v0,0x0(at)
    I_LQ(c, 3, 1, 16);  // 00351078 lq v1,0x10(at)
    I_LQ(c, 4, 1, 32);  // 0035107c lq a0,0x20(at)
    I_LQ(c, 5, 1, 48);  // 00351080 lq a1,0x30(at)
    I_SQ(c, 2, 29, 0);  // 00351084 sq v0,0x0(sp)
    I_SQ(c, 3, 29, 16);  // 00351088 sq v1,0x10(sp)
    I_SQ(c, 4, 29, 32);  // 0035108c sq a0,0x20(sp)
    I_SQ(c, 5, 29, 48);  // 00351090 sq a1,0x30(sp)
    I_ADDI(c, 29, 29, 64);  // 00351094 addi sp,sp,0x40
    I_ADDI(c, 30, 30, 64);  // 00351098 addi s8,s8,0x40
L_0035109c:;
    I_LW(c, 1, 31, 16224);  // 0035109c lw at,0x3f60(ra)
    ;  // 003510a0 nop 
    I_LW(c, 2, 31, 16228);  // 003510a4 lw v0,0x3f64(ra)
    ;  // 003510a8 nop 
    br = B_EQ(c, 1, 25);  // 003510ac beq at,t9,0x0035192c /003510b0 nop
    ;
    if (br) { goto L_0035192c; }
    I_LW(c, 24, 2, 0);  // 003510b4 lw t8,0x0(v0)
    I_ADDI(c, 2, 2, 4);  // 003510b8 addi v0,v0,0x4
    I_SW(c, 2, 31, 16228);  // 003510bc sw v0,0x3f64(ra)
    I_LUI(c, 3, 0x5000u);  // 003510c0 lui v1,0x5000
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[3]; s.vf[17].u[0] = static_cast<uint32_t>(g.lo); s.vf[17].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[17].u[2] = static_cast<uint32_t>(g.hi); s.vf[17].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 003510c4 qmtc2 v1,vf17
    I_ADDI(c, 16, 0, 0);  // 003510c8 addi s0,zero,0x0
    I_LHU(c, 1, 24, 20);  // 003510cc lhu at,0x14(t8)
    I_ADDI(c, 17, 0, 0);  // 003510d0 addi s1,zero,0x0
    I_LW(c, 22, 24, 24);  // 003510d4 lw s6,0x18(t8)
    I_ADDI(c, 18, 0, 0);  // 003510d8 addi s2,zero,0x0
    I_LHU(c, 23, 24, 22);  // 003510dc lhu s7,0x16(t8)
    I_ADDI(c, 29, 29, 16);  // 003510e0 addi sp,sp,0x10
    I_ANDI(c, 2, 1, 0x1u);  // 003510e4 andi v0,at,0x1
    I_ANDI(c, 1, 1, 0x6u);  // 003510e8 andi at,at,0x6
    br = B_NE(c, 2, 0);  // 003510ec bne v0,zero,0x003518d4 /003510f0 addi s8,s8,0x10
    I_ADDI(c, 30, 30, 16);
    if (br) { goto L_003518d4; }
    I_LW(c, 14, 24, 28);  // 003510f4 lw t6,0x1c(t8)
    world_lod_shrub_far_class(c);  // (host: the class's far variant off at Maximum, world_lod.cpp)
    I_SRL(c, 1, 1, 1);  // 003510f8 srl at,at,0x1
    I_SW(c, 1, 31, 16284);  // 003510fc sw at,0x3f9c(ra)
    c.set32(1, shrub_list(kNear));  // 00351100 addi at,ra,0x2c00
    I_SW(c, 1, 31, 16232);  // 00351104 sw at,0x3f68(ra)
    I_PCPYLD(c, 19, 30, 19);  // 00351108 pcpyld s3,s8,s3
L_0035110c:;
    br = B_EQ(c, 23, 0);  // 0035110c beq s7,zero,0x003516c0 /00351110 lui t2,0x1000
    I_LUI(c, 10, 0x1000u);
    if (br) { goto L_003516c0; }
    I_ORI(c, 10, 10, 0xd400u);  // 00351114 ori t2,t2,0xd400
    I_LW(c, 15, 31, 16292);  // 00351118 lw t7,0x3fa4(ra)
    I_ADDI(c, 2, 0, 4096);  // 0035111c addi v0,zero,0x1000
    I_ADDI(c, 1, 0, 128);  // 00351120 addi at,zero,0x80
    I_SW(c, 2, 10, 128);  // 00351124 sw v0,0x80(t2)
    I_PMINW(c, 1, 1, 23);  // 00351128 pminw at,at,s7
    I_SW(c, 22, 10, 16);  // 0035112c sw s6,0x10(t2)
    I_SLL(c, 2, 1, 1);  // 00351130 sll v0,at,0x1
    I_SW(c, 2, 10, 32);  // 00351134 sw v0,0x20(t2)
    I_ORI(c, 2, 0, 0x100u);  // 00351138 ori v0,zero,0x100
    I_SW(c, 2, 10, 0);  // 0035113c sw v0,0x0(t2)
    I_SUB(c, 23, 23, 1);  // 00351140 sub s7,s7,at
    I_ADDI(c, 20, 31, 4096);  // 00351144 addi s4,ra,0x1000
    I_SLL(c, 21, 1, 5);  // 00351148 sll s5,at,0x5
    I_SW(c, 22, 31, 16248);  // 0035114c sw s6,0x3f78(ra)
    I_ADD(c, 22, 22, 21);  // 00351150 add s6,s6,s5
    I_ADD(c, 21, 20, 21);  // 00351154 add s5,s4,s5
    I_ADDI(c, 20, 20, -32);  // 00351158 addi s4,s4,-0x20
L_0035115c:;
    I_LW(c, 2, 20, 48);  // 0035115c lw v0,0x30(s4)
    I_ADDI(c, 20, 20, 32);  // 00351160 addi s4,s4,0x20
    br = B_EQ(c, 20, 21);  // 00351164 beq s4,s5,0x00351538 /00351168 lqc2 vf1,0x0(s4)
    I_LQC2(c, 1, 20, 0);
    if (br) { goto L_00351538; }
    I_PMINW(c, 2, 2, 15);  // 0035116c pminw v0,v0,t7
    world_lod_shrub_inst(c);  // (host: the instance's draw distance scaled, world_lod.cpp)
    I_LBU(c, 3, 20, 22);  // 00351170 lbu v1,0x16(s4)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(ld4(s.vf[24])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[2], r_); }  // 00351174 vsub.xyz vf2,vf1,vf24
    ;  // 00351178 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.vf[3], r_); }  // 0035117c vaddw.x vf3,vf0,vf1
    I_DSLL32(c, 2, 2, 0);  // 00351180 dsll32 v0,v0,0x0
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[2]; s.vf[4].u[0] = static_cast<uint32_t>(g.lo); s.vf[4].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[4].u[2] = static_cast<uint32_t>(g.hi); s.vf[4].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00351184 qmtc2 v0,vf4
    ;  // 00351188 nop 
    br = B_EQ(c, 2, 0);  // 0035118c beq v0,zero,0x00351528 /00351190 vsubw.y vf3,vf0,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vsub(a_, b_)); st4m<2>(s.vf[3], r_); }
    if (br) { goto L_00351528; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[25])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 00351194 vmulax.xyz ACC,vf25,vf2
    ;  // 00351198 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[26])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.acc, r_); }  // 0035119c vmadday.xyz ACC,vf26,vf2
    I_ADDI(c, 19, 19, 64);  // 003511a0 addi s3,s3,0x40
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[27])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.vf[2], r_); }  // 003511a4 vmaddz.xyz vf2,vf27,vf2
    I_SW(c, 0, 20, 16);  // 003511a8 sw zero,0x10(s4)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vsub(a_, b_)); st4m<2>(s.vf[19], r_); }  // 003511ac vsubw.y vf19,vf4,vf1
    ;  // 003511b0 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[22])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.vf[8], r_); }  // 003511b4 vmulw.xy vf8,vf22,vf1
    I_ANDI(c, 3, 3, 0x1u);  // 003511b8 andi v1,v1,0x1
    br = B_NE(c, 3, 0);  // 003511bc bne v1,zero,0x0035115c /003511c0 nop
    ;
    if (br) { goto L_0035115c; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 2)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vadd(a_, b_)); st4m<3>(s.vf[1], r_); }  // 003511c4 vaddz.xy vf1,vf3,vf2
    ;  // 003511c8 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[20])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 2)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.vf[5], r_); }  // 003511cc vmulz.xy vf5,vf20,vf2
    ;  // 003511d0 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = (s.vf[2].u[0] & 0x7fffffffu); const uint32_t r1 = (s.vf[2].u[1] & 0x7fffffffu); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; }  // 003511d4 vabs.xy vf2,vf2
    ;  // 003511d8 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[22]), 2)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.vf[7], r_); }  // 003511dc vmulz.xy vf7,vf8,vf22
    ;  // 003511e0 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[19])); const I4 b_ = cop4(ld4(s.vf[1])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vsub(a_, b_)); st4m<3>(s.vf[3], r_); }  // 003511e4 vsub.xy vf3,vf19,vf1
    ;  // 003511e8 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(ld4(s.vf[21])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(s.vf[9], r_); }  // 003511ec vmul.xy vf9,vf5,vf21
    ;  // 003511f0 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(ld4(s.vf[8])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vsub(a_, b_)); st4m<3>(s.vf[6], r_); }  // 003511f4 vsub.xy vf6,vf2,vf8
    ;  // 003511f8 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(ld4(s.vf[7])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vadd(a_, b_)); st4m<3>(s.vf[8], r_); }  // 003511fc vadd.xy vf8,vf2,vf7
    ;  // 00351200 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(ld4(s.vf[23])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vsub(a_, b_)); st4m<3>(s.vf[4], r_); }  // 00351204 vsub.xy vf4,vf1,vf23
    ;  // 00351208 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r2 = fmax_u(s.vf[0].u[2], s.vf[2].u[2]); s.vf[1].u[2] = r2; }  // 0035120c vmax.z vf1,vf0,vf2
    ;  // 00351210 nop 
    { const VUState& s = rc::vu0_xfer(false); c.gpr[1].lo = (static_cast<uint64_t>(s.vf[3].u[1]) << 32) | s.vf[3].u[0]; c.gpr[1].hi = (static_cast<uint64_t>(s.vf[3].u[3]) << 32) | s.vf[3].u[2]; }  // 00351214 qmfc2 at,vf3
    ;  // 00351218 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(ld4(s.vf[6])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vsub(a_, b_)); st4m<3>(s.vf[7], r_); }  // 0035121c vsub.xy vf7,vf5,vf6
    I_LUI(c, 5, 0x4000u);  // 00351220 lui a1,0x4000
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[9])); const I4 b_ = cop4(ld4(s.vf[8])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vsub(a_, b_)); st4m<3>(s.vf[8], r_); }  // 00351224 vsub.xy vf8,vf9,vf8
    I_DSLL32(c, 2, 1, 0);  // 00351228 dsll32 v0,at,0x0
    br = B_LTZ(c, 1);  // 0035122c bltz at,0x0035115c /00351230 qmfc2 a0,vf4
    { const VUState& s = rc::vu0_xfer(false); c.gpr[4].lo = (static_cast<uint64_t>(s.vf[4].u[1]) << 32) | s.vf[4].u[0]; c.gpr[4].hi = (static_cast<uint64_t>(s.vf[4].u[3]) << 32) | s.vf[4].u[2]; }
    if (br) { goto L_0035115c; }
    br = B_GEZ(c, 2);  // 00351234 bgez v0,0x0035115c /00351238 vmr32.xy vf1,vf1
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[1].u[0], s.vf[1].u[1], s.vf[1].u[2], s.vf[1].u[3]}; s.vf[1].u[0] = f[1]; s.vf[1].u[1] = f[2]; }
    if (br) { goto L_0035115c; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = ftoi(s.vf[3].u[0], 4096.0f); const uint32_t r1 = ftoi(s.vf[3].u[1], 4096.0f); s.vf[3].u[0] = r0; s.vf[3].u[1] = r1; }  // 0035123c vftoi12.xy vf3,vf3
    I_LHU(c, 10, 20, 24);  // 00351240 lhu t2,0x18(s4)
    { const VUState& s = rc::vu0_xfer(false); c.gpr[2].lo = (static_cast<uint64_t>(s.vf[7].u[1]) << 32) | s.vf[7].u[0]; c.gpr[2].hi = (static_cast<uint64_t>(s.vf[7].u[3]) << 32) | s.vf[7].u[2]; }  // 00351244 qmfc2 v0,vf7
    I_DADDU(c, 5, 5, 5);  // 00351248 daddu a1,a1,a1
    { const VUState& s = rc::vu0_xfer(false); c.gpr[3].lo = (static_cast<uint64_t>(s.vf[8].u[1]) << 32) | s.vf[8].u[0]; c.gpr[3].hi = (static_cast<uint64_t>(s.vf[8].u[3]) << 32) | s.vf[8].u[2]; }  // 0035124c qmfc2 v1,vf8
    I_XOR(c, 4, 4, 5);  // 00351250 xor a0,a0,a1
    br = B_LTZ(c, 2);  // 00351254 bltz v0,0x0035115c /00351258 dsll32 v0,v0,0x0
    I_DSLL32(c, 2, 2, 0);
    if (br) { goto L_0035115c; }
    br = B_LTZ(c, 2);  // 0035125c bltz v0,0x0035115c /00351260 or v1,v1,a0
    I_OR(c, 3, 3, 4);
    if (br) { goto L_0035115c; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[24]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(s.vf[2], r_); }  // 00351264 vmulw.x vf2,vf1,vf24
    I_LQC2(c, 4, 19, 48);  // 00351268 lqc2 vf4,0x30(s3)
    I_LBU(c, 1, 20, 27);  // 0035126c lbu at,0x1b(s4)
    ;  // 00351270 nop 
    I_LHU(c, 2, 20, 30);  // 00351274 lhu v0,0x1e(s4)
    ;  // 00351278 nop 
    br = B_NE(c, 1, 0);  // 0035127c bne at,zero,0x0035128c /00351280 ori at,zero,0xffff
    I_ORI(c, 1, 0, 0xffffu);
    if (br) { goto L_0035128c; }
    br = B_EQ(c, 1, 2);  // 00351284 beq at,v0,0x003512ac /00351288 nop
    ;
    if (br) { goto L_003512ac; }
L_0035128c:;
    I_LW(c, 1, 31, 16268);  // 0035128c lw at,0x3f8c(ra)
    I_ADDI(c, 2, 31, 13822);  // 00351290 addi v0,ra,0x35fe
    br = B_EQ(c, 1, 2);  // 00351294 beq at,v0,0x003512ac /00351298 nop
    ;
    if (br) { goto L_003512ac; }
    I_SH(c, 10, 1, 0);  // 0035129c sh t2,0x0(at)
    I_ADDI(c, 1, 1, 2);  // 003512a0 addi at,at,0x2
    I_SW(c, 1, 31, 16268);  // 003512a4 sw at,0x3f8c(ra)
    ;  // 003512a8 nop 
L_003512ac:;
    br = B_LTZ(c, 3);  // 003512ac bltz v1,0x003514f0 /003512b0 dsll32 v1,v1,0x0
    I_DSLL32(c, 3, 3, 0);
    if (br) { goto L_003514f0; }
    br = B_LTZ(c, 3);  // 003512b4 bltz v1,0x003514f0 /003512b8 vftoi12.y vf5,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r1 = ftoi(s.vf[1].u[1], 4096.0f); s.vf[5].u[1] = r1; }
    if (br) { goto L_003514f0; }
    br = B_EQ(c, 14, 0);  // 003512bc beq t6,zero,0x00351374 /003512c0 qmfc2 v1,vf3
    { const VUState& s = rc::vu0_xfer(false); c.gpr[3].lo = (static_cast<uint64_t>(s.vf[3].u[1]) << 32) | s.vf[3].u[0]; c.gpr[3].hi = (static_cast<uint64_t>(s.vf[3].u[3]) << 32) | s.vf[3].u[2]; }
    if (br) { goto L_00351374; }
    I_LBU(c, 1, 20, 23);  // 003512c4 lbu at,0x17(s4)
    world_lod_shrub_far_inst(c);  // (host: the instance's far-variant switch distance scaled, world_lod.cpp)
    ;  // 003512c8 nop 
    I_ORI(c, 3, 0, 0x8000u);  // 003512cc ori v1,zero,0x8000
    I_ORI(c, 6, 0, 0x8000u);  // 003512d0 ori a2,zero,0x8000
    br = B_EQ(c, 1, 0);  // 003512d4 beq at,zero,0x00351304 /003512d8 dsll32 v1,v1,0x0
    I_DSLL32(c, 3, 3, 0);
    if (br) { goto L_00351304; }
    { const VUState& s = rc::vu0_xfer(false); c.gpr[2].lo = (static_cast<uint64_t>(s.vf[5].u[1]) << 32) | s.vf[5].u[0]; c.gpr[2].hi = (static_cast<uint64_t>(s.vf[5].u[3]) << 32) | s.vf[5].u[2]; }  // 003512dc qmfc2 v0,vf5
    I_DSLL32(c, 1, 1, 12);  // 003512e0 dsll32 at,at,0xc
    I_ORI(c, 4, 0, 0x8000u);  // 003512e4 ori a0,zero,0x8000
    I_DADD(c, 3, 3, 1);  // 003512e8 dadd v1,v1,at
    I_DSUB(c, 6, 2, 1);  // 003512ec dsub a2,v0,at
    I_DSUB(c, 3, 3, 2);  // 003512f0 dsub v1,v1,v0
    br = B_LTZ(c, 6);  // 003512f4 bltz a2,0x00351374 /003512f8 dsra32 a2,a2,0x0
    I_DSRA32(c, 6, 6, 0);
    if (br) { goto L_00351374; }
    br = B_NE(c, 0, 0);  // 003512fc bne zero,zero,0x0035115c /00351300 pminw a2,a2,a0
    I_PMINW(c, 6, 6, 4);
    if (br) { goto L_0035115c; }
L_00351304:;
    I_SRL(c, 6, 6, 8);  // 00351304 srl a2,a2,0x8
    I_ADDI(c, 2, 0, 128);  // 00351308 addi v0,zero,0x80
    br = B_NE(c, 6, 2);  // 0035130c bne a2,v0,0x0035134c /00351310 lw at,0x3f6c(ra)
    I_LW(c, 1, 31, 16236);
    if (br) { goto L_0035134c; }
    { const VUState& s = rc::vu0_xfer(false); c.gpr[3].lo = (static_cast<uint64_t>(s.vf[3].u[1]) << 32) | s.vf[3].u[0]; c.gpr[3].hi = (static_cast<uint64_t>(s.vf[3].u[3]) << 32) | s.vf[3].u[2]; }  // 00351314 qmfc2 v1,vf3
    shrub_list_end(c, kFar);  // 00351318 addi v0,ra,0x2c00
    br = B_EQ(c, 1, 2);  // 0035131c beq at,v0,0x0035115c /00351320 dsra32 v1,v1,0x1
    I_DSRA32(c, 3, 3, 1);
    if (br) { goto L_0035115c; }
    I_ORI(c, 2, 0, 0x8000u);  // 00351324 ori v0,zero,0x8000
    I_ADDI(c, 16, 16, 1);  // 00351328 addi s0,s0,0x1
    I_PMINW(c, 3, 3, 2);  // 0035132c pminw v1,v1,v0
    I_SH(c, 10, 1, 0);  // 00351330 sh t2,0x0(at)
    I_SRL(c, 3, 3, 8);  // 00351334 srl v1,v1,0x8
    ;  // 00351338 nop 
    I_SH(c, 3, 1, 2);  // 0035133c sh v1,0x2(at)
    I_ADDI(c, 1, 1, 4);  // 00351340 addi at,at,0x4
    I_SW(c, 1, 31, 16236);  // 00351344 j 0x0035115c /00351348 sw at,0x3f6c(ra)
    goto L_0035115c;
L_0035134c:;
    shrub_list_end(c, kFar);  // 0035134c addi v0,ra,0x2c00
    ;  // 00351350 nop 
    br = B_EQ(c, 1, 2);  // 00351354 beq at,v0,0x0035115c /00351358 nop
    ;
    if (br) { goto L_0035115c; }
    I_SH(c, 6, 1, 2);  // 0035135c sh a2,0x2(at)
    I_ADDI(c, 16, 16, 1);  // 00351360 addi s0,s0,0x1
    I_SH(c, 10, 1, 0);  // 00351364 sh t2,0x0(at)
    I_ADDI(c, 1, 1, 4);  // 00351368 addi at,at,0x4
    I_SW(c, 1, 31, 16236);  // 0035136c sw at,0x3f6c(ra)
    ;  // 00351370 nop 
L_00351374:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmin_u(s.vf[2].u[0], s.vf[17].u[0]); s.vf[17].u[0] = r0; }  // 00351374 vmini.x vf17,vf2,vf17
    I_SRL(c, 4, 30, 4);  // 00351378 srl a0,s8,0x4
    I_DSRA32(c, 3, 3, 0);  // 0035137c dsra32 v1,v1,0x0
    I_ORI(c, 2, 0, 0x8000u);  // 00351380 ori v0,zero,0x8000
    I_SQ(c, 0, 29, 64);  // 00351384 sq zero,0x40(sp)
    I_PMINW(c, 3, 3, 2);  // 00351388 pminw v1,v1,v0
    br = B_NE(c, 3, 2);  // 0035138c bne v1,v0,0x003513b4 /00351390 sll a1,t2,0x13
    I_SLL(c, 5, 10, 19);
    if (br) { goto L_003513b4; }
    I_LW(c, 1, 31, 16232);  // 00351394 lw at,0x3f68(ra)
    shrub_list_end(c, kNear);  // 00351398 addi v0,ra,0x3000
    br = B_EQ(c, 1, 2);  // 0035139c beq at,v0,0x0035115c /003513a0 or a0,a0,a1
    I_OR(c, 4, 4, 5);
    if (br) { goto L_0035115c; }
    I_SW(c, 4, 1, 0);  // 003513a4 sw a0,0x0(at)
    I_ADDI(c, 1, 1, 4);  // 003513a8 addi at,at,0x4
    I_SW(c, 1, 31, 16232);  // 003513ac j 0x00351404 /003513b0 sw at,0x3f68(ra)
    goto L_00351404;
L_003513b4:;
    I_OR(c, 4, 4, 5);  // 003513b4 or a0,a0,a1
    I_LW(c, 5, 31, 16264);  // 003513b8 lw a1,0x3f88(ra)
    I_SLL(c, 6, 10, 6);  // 003513bc sll a2,t2,0x6
    I_SLL(c, 7, 10, 5);  // 003513c0 sll a3,t2,0x5
    I_ADD(c, 6, 6, 7);  // 003513c4 add a2,a2,a3
    I_SRL(c, 3, 3, 8);  // 003513c8 srl v1,v1,0x8
    I_ADD(c, 5, 5, 6);  // 003513cc add a1,a1,a2
    I_LW(c, 5, 5, 0);  // 003513d0 lw a1,0x0(a1)
    br = B_NE(c, 0, 0);  // 003513d4 bne zero,zero,0x0035115c /003513d8 pextlb a1,zero,a1
    I_PEXTLB(c, 5, 0, 5);
    if (br) { goto L_0035115c; }
    I_PEXTLH(c, 5, 0, 5);  // 003513dc pextlh a1,zero,a1
    I_LW(c, 1, 31, 16240);  // 003513e0 lw at,0x3f70(ra)
    I_SQ(c, 5, 29, 64);  // 003513e4 sq a1,0x40(sp)
    shrub_list_end(c, kFading);  // 003513e8 addi v0,ra,0x3b00
    br = B_EQ(c, 1, 2);  // 003513ec beq at,v0,0x0035115c /003513f0 sw v1,0x4c(sp)
    I_SW(c, 3, 29, 76);
    if (br) { goto L_0035115c; }
    I_SW(c, 4, 1, 0);  // 003513f4 sw a0,0x0(at)
    I_ADDI(c, 1, 1, 4);  // 003513f8 addi at,at,0x4
    I_SW(c, 1, 31, 16240);  // 003513fc sw at,0x3f70(ra)
    I_ADDI(c, 18, 18, 1);  // 00351400 addi s2,s2,0x1
L_00351404:;
    I_LQC2(c, 1, 19, 0);  // 00351404 lqc2 vf1,0x0(s3)
    I_ADDI(c, 7, 19, 0);  // 00351408 addi a3,s3,0x0
    I_LQC2(c, 2, 19, 16);  // 0035140c lqc2 vf2,0x10(s3)
    ;  // 00351410 nop 
    I_LQC2(c, 3, 19, 32);  // 00351414 lqc2 vf3,0x20(s3)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[1], r_); }  // 00351418 vmulw.xyz vf1,vf1,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[2], r_); }  // 0035141c vmulw.xyz vf2,vf2,vf4
    I_LW(c, 1, 31, 16284);  // 00351420 lw at,0x3f9c(ra)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[3], r_); }  // 00351424 vmulw.xyz vf3,vf3,vf4
    I_ADDI(c, 29, 29, 80);  // 00351428 addi sp,sp,0x50
    br = B_NE(c, 1, 0);  // 0035142c bne at,zero,0x00351540 /00351430 vsub.xyz vf4,vf4,vf24
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(ld4(s.vf[24])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[4], r_); }
    if (br) { goto L_00351540; }
L_00351434:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[28])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 00351434 vmulax.xyzw ACC,vf28,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[29])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 00351438 vmadday.xyzw ACC,vf29,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[30])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 0035143c vmaddaz.xyzw ACC,vf30,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[31])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 0)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[1], r_); }  // 00351440 vmaddx.xyzw vf1,vf31,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[24]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[4], r_); }  // 00351444 vmulw.xyz vf4,vf4,vf24
    I_ADDI(c, 30, 30, 80);  // 00351448 addi s8,s8,0x50
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[28])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 0035144c vmulax.xyzw ACC,vf28,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[29])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 00351450 vmadday.xyzw ACC,vf29,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[30])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 00351454 vmaddaz.xyzw ACC,vf30,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[31])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 0)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[2], r_); }  // 00351458 vmaddx.xyzw vf2,vf31,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[28])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[3]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 0035145c vmulax.xyzw ACC,vf28,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[29])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[3]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 00351460 vmadday.xyzw ACC,vf29,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[30])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[3]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 00351464 vmaddaz.xyzw ACC,vf30,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[31])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 0)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[3], r_); }  // 00351468 vmaddx.xyzw vf3,vf31,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[28])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 0035146c vmulax.xyzw ACC,vf28,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[29])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 00351470 vmadday.xyzw ACC,vf29,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[30])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 00351474 vmaddaz.xyzw ACC,vf30,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[31])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[4], r_); }  // 00351478 vmaddw.xyzw vf4,vf31,vf0
    I_SQC2(c, 1, 29, -80);  // 0035147c sqc2 vf1,-0x50(sp)
    ;  // 00351480 nop 
    I_SQC2(c, 2, 29, -64);  // 00351484 sqc2 vf2,-0x40(sp)
    I_ANDI(c, 1, 29, 0x600u);  // 00351488 andi at,sp,0x600
    I_SQC2(c, 3, 29, -48);  // 0035148c sqc2 vf3,-0x30(sp)
    I_ADDI(c, 2, 0, 1536);  // 00351490 addi v0,zero,0x600
    br = B_NE(c, 1, 2);  // 00351494 bne at,v0,0x0035115c /00351498 sqc2 vf4,-0x20(sp)
    I_SQC2(c, 4, 29, -32);
    if (br) { goto L_0035115c; }
    I_ANDI(c, 1, 29, 0x7ffu);  // 0035149c andi at,sp,0x7ff
    I_LUI(c, 4, 0x1000u);  // 003514a0 lui a0,0x1000
    I_ORI(c, 4, 4, 0xd000u);  // 003514a4 ori a0,a0,0xd000
    I_SUB(c, 2, 29, 1);  // 003514a8 sub v0,sp,at
L_003514ac:;
    I_LW(c, 3, 4, 0);  // 003514ac lw v1,0x0(a0)
    I_ANDI(c, 3, 3, 0x100u);  // 003514b0 andi v1,v1,0x100
    ;  // 003514b4 nop 
    ;  // 003514b8 nop 
    ;  // 003514bc nop 
    br = B_NE(c, 3, 0);  // 003514c0 bne v1,zero,0x003514ac /003514c4 nop
    ;
    if (br) { goto L_003514ac; }
    I_SW(c, 2, 4, 128);  // 003514c8 sw v0,0x80(a0)
    I_SUB(c, 2, 30, 1);  // 003514cc sub v0,s8,at
    I_SW(c, 2, 4, 16);  // 003514d0 sw v0,0x10(a0)
    I_SRL(c, 2, 1, 4);  // 003514d4 srl v0,at,0x4
    I_SW(c, 2, 4, 32);  // 003514d8 sw v0,0x20(a0)
    I_ORI(c, 2, 0, 0x100u);  // 003514dc ori v0,zero,0x100
    I_SW(c, 2, 4, 0);  // 003514e0 sw v0,0x0(a0)
    I_SUB(c, 29, 29, 1);  // 003514e4 sub sp,sp,at
    I_XORI(c, 29, 29, 0x800u);  // 003514e8 j 0x0035115c /003514ec xori sp,sp,0x800
    goto L_0035115c;
L_003514f0:;
    I_LW(c, 1, 31, 16244);  // 003514f0 lw at,0x3f74(ra)
    shrub_list_end(c, kEdge);  // 003514f4 addi v0,ra,0x3f00
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmin_u(s.vf[2].u[0], s.vf[17].u[0]); s.vf[17].u[0] = r0; }  // 003514f8 vmini.x vf17,vf2,vf17
    ;  // 003514fc nop 
    br = B_EQ(c, 1, 2);  // 00351500 beq at,v0,0x0035115c /00351504 lw v1,0x3f78(ra)
    I_LW(c, 3, 31, 16248);
    if (br) { goto L_0035115c; }
    I_ANDI(c, 4, 20, 0xfffu);  // 00351508 andi a0,s4,0xfff
    I_ADDI(c, 17, 17, 1);  // 0035150c addi s1,s1,0x1
    I_ADD(c, 3, 3, 4);  // 00351510 add v1,v1,a0
    ;  // 00351514 nop 
    I_SW(c, 3, 1, 0);  // 00351518 sw v1,0x0(at)
    I_ADDI(c, 1, 1, 4);  // 0035151c addi at,at,0x4
    I_SW(c, 1, 31, 16244);  // 00351520 j 0x0035115c /00351524 sw at,0x3f74(ra)
    goto L_0035115c;
L_00351528:;
    I_ADDI(c, 20, 20, -32);  // 00351528 addi s4,s4,-0x20
    ;  // 0035152c nop 
    ;  // 00351530 j 0x0035115c /00351534 nop
    goto L_0035115c;
L_00351538:;
    ;  // 00351538 j 0x0035110c /0035153c nop
    goto L_0035110c;
L_00351540:;
    I_ORI(c, 6, 31, 0x3c00u);  // 00351540 ori a2,ra,0x3c00
    I_LQC2(c, 9, 6, 16);  // 00351544 lqc2 vf9,0x10(a2)
    I_LQC2(c, 8, 6, 0);  // 00351548 lqc2 vf8,0x0(a2)
    I_LW(c, 5, 6, 32);  // 0035154c lw a1,0x20(a2)
    I_SRL(c, 1, 1, 1);  // 00351550 srl at,at,0x1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.vf[11], r_); }  // 00351554 vaddw.x vf11,vf0,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(ld4(s.vf[4])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[12], r_); }  // 00351558 vmul.xyz vf12,vf4,vf4
    I_ORI(c, 6, 31, 0x3b00u);  // 0035155c ori a2,ra,0x3b00
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[12])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[12]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 00351560 vadday.x ACC,vf12,vf12
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[11])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[12]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[12], r_); }  // 00351564 vmaddz.x vf12,vf11,vf12
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[9])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[12]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vsub(a_, b_)); }  // 00351568 vsubx.y vf0,vf9,vf12
    rc::vu0_sync();  // 0035156c vnop 
    rc::vu0_sync();  // 00351570 vnop 
    rc::vu0_sync();  // 00351574 vnop 
    rc::vu0_sync();  // 00351578 vnop 
    rc::cop2(c, 0x48448800u);  // 0035157c cfc2 a0,vc1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[12])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[9]), 2)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(s.vf[12], r_); }  // 00351580 vmulz.x vf12,vf12,vf9
    I_ANDI(c, 4, 4, 0x40u);  // 00351584 andi a0,a0,0x40
    br = B_NE(c, 4, 0);  // 00351588 bne a0,zero,0x003516b0 /0035158c vsubx.w vf12,vf0,vf12
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[12]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vsub(a_, b_)); st4m<8>(s.vf[12], r_); }
    if (br) { goto L_003516b0; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[5], r_); }  // 00351590 vmulx.xyzw vf5,vf0,vf0
    I_SLL(c, 2, 7, 6);  // 00351594 sll v0,a3,0x6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[6], r_); }  // 00351598 vmulx.xyzw vf6,vf0,vf0
    I_SLL(c, 4, 7, 1);  // 0035159c sll a0,a3,0x1
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[0].u[0], s.vf[0].u[1], s.vf[0].u[2], s.vf[0].u[3]}; s.vf[7].u[0] = f[1]; s.vf[7].u[1] = f[2]; s.vf[7].u[2] = f[3]; s.vf[7].u[3] = f[0]; }  // 003515a0 vmr32.xyzw vf7,vf0
    I_ADDU(c, 2, 2, 4);  // 003515a4 addu v0,v0,a0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.vf[5], r_); }  // 003515a8 vaddw.x vf5,vf5,vf0
    I_ADDU(c, 2, 2, 7);  // 003515ac addu v0,v0,a3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(a_, b_)); st4m<2>(s.vf[6], r_); }  // 003515b0 vaddw.y vf6,vf6,vf0
    I_SLL(c, 3, 7, 7);  // 003515b4 sll v1,a3,0x7
    I_SLL(c, 4, 7, 2);  // 003515b8 sll a0,a3,0x2
    I_SUBU(c, 3, 3, 4);  // 003515bc subu v1,v1,a0
    I_SUBU(c, 3, 3, 7);  // 003515c0 subu v1,v1,a3
    I_ADDU(c, 2, 2, 5);  // 003515c4 addu v0,v0,a1
    br = B_EQ(c, 1, 0);  // 003515c8 beq at,zero,0x003515d8 /003515cc addu v1,v1,a1
    I_ADDU(c, 3, 3, 5);
    if (br) { goto L_003515d8; }
    I_ADDU(c, 3, 3, 5);  // 003515d0 addu v1,v1,a1
    ;  // 003515d4 nop 
L_003515d8:;
    I_ANDI(c, 4, 2, 0xffu);  // 003515d8 andi a0,v0,0xff
    I_ADDU(c, 4, 4, 6);  // 003515dc addu a0,a0,a2
    I_LB(c, 4, 4, 0);  // 003515e0 lb a0,0x0(a0)
    I_SLL(c, 4, 4, 5);  // 003515e4 sll a0,a0,0x5
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[4]; s.vf[10].u[0] = static_cast<uint32_t>(g.lo); s.vf[10].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[10].u[2] = static_cast<uint32_t>(g.hi); s.vf[10].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 003515e8 qmtc2 a0,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[10].u[0])) * (1.0f / 4096.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[10].u[1])) * (1.0f / 4096.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[10].u[2])) * (1.0f / 4096.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[10].u[3])) * (1.0f / 4096.0f)); s.vf[10].u[0] = r0; s.vf[10].u[1] = r1; s.vf[10].u[2] = r2; s.vf[10].u[3] = r3; }  // 003515ec vitof12.xyzw vf10,vf10
    I_SRL(c, 4, 2, 1);  // 003515f0 srl a0,v0,0x1
    I_ANDI(c, 4, 4, 0xffu);  // 003515f4 andi a0,a0,0xff
    I_ADDU(c, 4, 4, 6);  // 003515f8 addu a0,a0,a2
    I_LB(c, 4, 4, 0);  // 003515fc lb a0,0x0(a0)
    I_SLL(c, 4, 4, 5);  // 00351600 sll a0,a0,0x5
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[4]; s.vf[11].u[0] = static_cast<uint32_t>(g.lo); s.vf[11].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[11].u[2] = static_cast<uint32_t>(g.hi); s.vf[11].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00351604 qmtc2 a0,vf11
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[11].u[0])) * (1.0f / 4096.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[11].u[1])) * (1.0f / 4096.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[11].u[2])) * (1.0f / 4096.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[11].u[3])) * (1.0f / 4096.0f)); s.vf[11].u[0] = r0; s.vf[11].u[1] = r1; s.vf[11].u[2] = r2; s.vf[11].u[3] = r3; }  // 00351608 vitof12.xyzw vf11,vf11
    ;  // 0035160c nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[10])); const I4 b_ = cop4(ld4(s.vf[11])); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(s.vf[13], r_); }  // 00351610 vmul.x vf13,vf10,vf11
    I_ADDIU(c, 4, 3, 64);  // 00351614 addiu a0,v1,0x40
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[9]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vsub(a_, b_)); st4m<8>(s.vf[13], r_); }  // 00351618 vsubx.w vf13,vf0,vf9
    I_ANDI(c, 4, 4, 0xffu);  // 0035161c andi a0,a0,0xff
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[13])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[9]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(s.vf[13], r_); }  // 00351620 vmulx.x vf13,vf13,vf9
    I_ADDU(c, 4, 4, 6);  // 00351624 addu a0,a0,a2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[13])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[13]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.vf[13], r_); }  // 00351628 vaddw.x vf13,vf13,vf13
    I_LB(c, 4, 4, 0);  // 0035162c lb a0,0x0(a0)
    I_SLL(c, 4, 4, 5);  // 00351630 sll a0,a0,0x5
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[4]; s.vf[10].u[0] = static_cast<uint32_t>(g.lo); s.vf[10].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[10].u[2] = static_cast<uint32_t>(g.hi); s.vf[10].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00351634 qmtc2 a0,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[10].u[0])) * (1.0f / 4096.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[10].u[1])) * (1.0f / 4096.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[10].u[2])) * (1.0f / 4096.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[10].u[3])) * (1.0f / 4096.0f)); s.vf[10].u[0] = r0; s.vf[10].u[1] = r1; s.vf[10].u[2] = r2; s.vf[10].u[3] = r3; }  // 00351638 vitof12.xyzw vf10,vf10
    I_SRL(c, 4, 3, 1);  // 0035163c srl a0,v1,0x1
    I_ANDI(c, 4, 4, 0xffu);  // 00351640 andi a0,a0,0xff
    I_ADDU(c, 4, 4, 6);  // 00351644 addu a0,a0,a2
    I_LB(c, 4, 4, 0);  // 00351648 lb a0,0x0(a0)
    I_SLL(c, 4, 4, 5);  // 0035164c sll a0,a0,0x5
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[4]; s.vf[11].u[0] = static_cast<uint32_t>(g.lo); s.vf[11].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[11].u[2] = static_cast<uint32_t>(g.hi); s.vf[11].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00351650 qmtc2 a0,vf11
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[11].u[0])) * (1.0f / 4096.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[11].u[1])) * (1.0f / 4096.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[11].u[2])) * (1.0f / 4096.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[11].u[3])) * (1.0f / 4096.0f)); s.vf[11].u[0] = r0; s.vf[11].u[1] = r1; s.vf[11].u[2] = r2; s.vf[11].u[3] = r3; }  // 00351654 vitof12.xyzw vf11,vf11
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[13])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[8]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(s.vf[13], r_); }  // 00351658 vmulx.x vf13,vf13,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[10])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[8]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(s.acc, r_); }  // 0035165c vmulay.x ACC,vf10,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[13])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[8]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[10], r_); }  // 00351660 vmaddz.x vf10,vf13,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[10])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[12]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(s.vf[10], r_); }  // 00351664 vmulw.x vf10,vf10,vf12
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[11])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[8]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(s.acc, r_); }  // 00351668 vmulay.x ACC,vf11,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[13])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[8]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[11], r_); }  // 0035166c vmaddw.x vf11,vf13,vf8
    br = B_NE(c, 1, 0);  // 00351670 bne at,zero,0x00351680 /00351674 vmulw.x vf11,vf11,vf12
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[11])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[12]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(s.vf[11], r_); }
    if (br) { goto L_00351680; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[10])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[9]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(s.vf[10], r_); }  // 00351678 vmulw.x vf10,vf10,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[11])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[9]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(s.vf[11], r_); }  // 0035167c vmulw.x vf11,vf11,vf9
L_00351680:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[10]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.vf[7], r_); }  // 00351680 vaddx.x vf7,vf0,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[11]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(a_, b_)); st4m<2>(s.vf[7], r_); }  // 00351684 vaddx.y vf7,vf0,vf11
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 00351688 vmulax.xyz ACC,vf5,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.acc, r_); }  // 0035168c vmadday.xyz ACC,vf6,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.vf[1], r_); }  // 00351690 vmaddz.xyz vf1,vf7,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 00351694 vmulax.xyz ACC,vf5,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.acc, r_); }  // 00351698 vmadday.xyz ACC,vf6,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.vf[2], r_); }  // 0035169c vmaddz.xyz vf2,vf7,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[3]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 003516a0 vmulax.xyz ACC,vf5,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[3]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.acc, r_); }  // 003516a4 vmadday.xyz ACC,vf6,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[3]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.vf[3], r_); }  // 003516a8 vmaddz.xyz vf3,vf7,vf3
    ;  // 003516ac nop 
L_003516b0:;
    I_LW(c, 7, 31, 16288);  // 003516b0 lw a3,0x3fa0(ra)
    ;  // 003516b4 nop 
    { const uint32_t to = W(c, 7);  // 003516b8 jr a3 /003516bc nop
      ;
  switch (to - F) {
  case 0x604u: goto L_00351434;
  case 0x1398u: goto L_003521c8;
  default: break; }
  if (to == ra0) return;
  rc::bad(c, 0x0035258cu, to, "jr: not a return of this function"); return; }
L_003516c0:;
    br = B_NE(c, 0, 0);  // 003516c0 bne zero,zero,0x003518dc /003516c4 pcpyud a0,s3,zero
    I_PCPYUD(c, 4, 19, 0);
    if (br) { goto L_003518dc; }
    br = B_EQ(c, 4, 30);  // 003516c8 beq a0,s8,0x003518dc /003516cc vftoi0.x vf17,vf17
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = ftoi(s.vf[17].u[0], 1.0f); s.vf[17].u[0] = r0; }
    if (br) { goto L_003518dc; }
    I_SRL(c, 1, 4, 4);  // 003516d0 srl at,a0,0x4
    I_SUB(c, 2, 30, 4);  // 003516d4 sub v0,s8,a0
    I_SLL(c, 2, 2, 16);  // 003516d8 sll v0,v0,0x10
    I_LW(c, 22, 31, 16232);  // 003516dc lw s6,0x3f68(ra)
    I_ADD(c, 3, 2, 1);  // 003516e0 add v1,v0,at
    I_SLL(c, 2, 25, 1);  // 003516e4 sll v0,t9,0x1
    I_ADD(c, 2, 31, 2);  // 003516e8 add v0,ra,v0
    ;  // 003516ec pref 0x0,0x40(t8)
    I_SH(c, 16, 2, 13824);  // 003516f0 sh s0,0x3600(v0)
    I_SLL(c, 1, 25, 2);  // 003516f4 sll at,t9,0x2
    I_SH(c, 17, 2, 15488);  // 003516f8 sh s1,0x3c80(v0)
    I_ADD(c, 1, 31, 1);  // 003516fc add at,ra,at
    I_SH(c, 18, 2, 13952);  // 00351700 sh s2,0x3680(v0)
    I_ADDI(c, 25, 25, 1);  // 00351704 addi t9,t9,0x1
    { const VUState& s = rc::vu0_xfer(false); c.gpr[2].lo = (static_cast<uint64_t>(s.vf[17].u[1]) << 32) | s.vf[17].u[0]; c.gpr[2].hi = (static_cast<uint64_t>(s.vf[17].u[3]) << 32) | s.vf[17].u[2]; }  // 00351708 qmfc2 v0,vf17
    c.set32(22, c.r32(22) - shrub_list(kNear));  // 0035170c sub s6,s6,ra
    shrub_block_note(c);  // (host)
    I_SW(c, 3, 1, 12288);  // 00351710 sw v1,0x3000(at)
    ;  // 00351714 addi s6,s6,-0x2c00
    I_SW(c, 2, 1, 12544);  // 00351718 sw v0,0x3100(at)
    I_SRL(c, 22, 22, 2);  // 0035171c srl s6,s6,0x2
    I_SH(c, 16, 24, 56);  // 00351720 sh s0,0x38(t8)
    I_ADD(c, 1, 18, 22);  // 00351724 add at,s2,s6
    I_SH(c, 17, 24, 54);  // 00351728 sh s1,0x36(t8)
    I_SH(c, 1, 24, 52);  // 0035172c sh at,0x34(t8)
    br = B_EQ(c, 22, 0);  // 00351730 beq s6,zero,0x0035109c /00351734 lhu s5,0x28(t8)
    I_LHU(c, 21, 24, 40);
    if (br) { goto L_0035109c; }
    I_ADDI(c, 20, 24, 64);  // 00351738 addi s4,t8,0x40
    ;  // 0035173c nop 
    I_SLL(c, 21, 21, 3);  // 00351740 sll s5,s5,0x3
    I_ADD(c, 21, 20, 21);  // 00351744 add s5,s4,s5
    I_LW(c, 7, 31, 16252);  // 00351748 lw a3,0x3f7c(ra)
    I_LW(c, 8, 31, 16256);  // 0035174c lw t0,0x3f80(ra)
    I_LW(c, 9, 31, 16260);  // 00351750 lw t1,0x3f84(ra)
    ;  // 00351754 nop 
    I_LQ(c, 10, 31, 16128);  // 00351758 lq t2,0x3f00(ra)
    I_LQ(c, 11, 31, 16144);  // 0035175c lq t3,0x3f10(ra)
    I_LQ(c, 12, 31, 16160);  // 00351760 lq t4,0x3f20(ra)
    I_LQ(c, 13, 31, 16176);  // 00351764 lq t5,0x3f30(ra)
    I_LQ(c, 14, 31, 16192);  // 00351768 lq t6,0x3f40(ra)
    I_LQ(c, 15, 31, 16208);  // 0035176c lq t7,0x3f50(ra)
L_00351770:;
    I_LW(c, 1, 20, 0);  // 00351770 lw at,0x0(s4)
    ;  // 00351774 nop 
    I_LW(c, 2, 20, 4);  // 00351778 lw v0,0x4(s4)
    I_ADDI(c, 20, 20, 8);  // 0035177c addi s4,s4,0x8
    I_SQ(c, 10, 29, 0);  // 00351780 sq t2,0x0(sp)
    ;  // 00351784 nop 
    I_SW(c, 1, 29, 4);  // 00351788 sw at,0x4(sp)
    I_SRL(c, 2, 2, 4);  // 0035178c srl v0,v0,0x4
    I_SH(c, 2, 29, 0);  // 00351790 sh v0,0x0(sp)
    I_ADDI(c, 30, 30, 16);  // 00351794 addi s8,s8,0x10
    I_SH(c, 7, 29, 8);  // 00351798 sh a3,0x8(sp)
    I_ADDI(c, 29, 29, 16);  // 0035179c addi sp,sp,0x10
    I_SQ(c, 11, 29, 0);  // 003517a0 sq t3,0x0(sp)
    I_ADDI(c, 30, 30, 16);  // 003517a4 addi s8,s8,0x10
    I_SH(c, 9, 29, 12);  // 003517a8 sh t1,0xc(sp)
    I_ADDI(c, 29, 29, 16);  // 003517ac addi sp,sp,0x10
    c.set32(6, shrub_list(kNear));  // 003517b0 addi a2,ra,0x2c00
    I_ADDI(c, 23, 22, 0);  // 003517b4 addi s7,s6,0x0
L_003517b8:;
    I_ADDI(c, 1, 0, 5);  // 003517b8 addi at,zero,0x5
    I_ADDI(c, 5, 8, 1);  // 003517bc addi a1,t0,0x1
    br = B_EQ(c, 23, 0);  // 003517c0 beq s7,zero,0x003518b4 /003517c4 pminw a0,s7,at
    I_PMINW(c, 4, 23, 1);
    if (br) { goto L_003518b4; }
    I_SQ(c, 12, 29, 0);  // 003517c8 sq t4,0x0(sp)
    I_SUB(c, 23, 23, 4);  // 003517cc sub s7,s7,a0
    I_SH(c, 8, 29, 8);  // 003517d0 sh t0,0x8(sp)
    I_ADDI(c, 30, 30, 16);  // 003517d4 addi s8,s8,0x10
    I_SW(c, 4, 29, 12);  // 003517d8 sw a0,0xc(sp)
    I_ADDI(c, 29, 29, 16);  // 003517dc addi sp,sp,0x10
L_003517e0:;
    I_LW(c, 1, 6, 0);  // 003517e0 lw at,0x0(a2)
    I_ADDI(c, 6, 6, 4);  // 003517e4 addi a2,a2,0x4
    I_SQ(c, 13, 29, 0);  // 003517e8 sq t5,0x0(sp)
    I_ADDI(c, 4, 4, -1);  // 003517ec addi a0,a0,-0x1
    I_SLL(c, 2, 1, 13);  // 003517f0 sll v0,at,0xd
    I_SRL(c, 1, 1, 19);  // 003517f4 srl at,at,0x13
    I_SH(c, 5, 29, 12);  // 003517f8 sh a1,0xc(sp)
    I_SRL(c, 2, 2, 9);  // 003517fc srl v0,v0,0x9
    I_SW(c, 2, 29, 4);  // 00351800 sw v0,0x4(sp)
    I_ADDI(c, 3, 5, 4);  // 00351804 addi v1,a1,0x4
    I_DSLL32(c, 2, 1, 6);  // 00351808 dsll32 v0,at,0x6
    I_DSLL32(c, 1, 1, 5);  // 0035180c dsll32 at,at,0x5
    I_DADD(c, 1, 1, 2);  // 00351810 dadd at,at,v0
    I_ADDI(c, 5, 5, 28);  // 00351814 addi a1,a1,0x1c
    I_SQ(c, 15, 29, 16);  // 00351818 sq t7,0x10(sp)
    I_DADD(c, 1, 1, 15);  // 0035181c dadd at,at,t7
    I_ORI(c, 3, 3, 0x4000u);  // 00351820 ori v1,v1,0x4000
    I_SD(c, 1, 29, 16);  // 00351824 sd at,0x10(sp)
    I_SH(c, 3, 29, 28);  // 00351828 sh v1,0x1c(sp)
    I_ADDI(c, 30, 30, 32);  // 0035182c addi s8,s8,0x20
    br = B_NE(c, 4, 0);  // 00351830 bne a0,zero,0x003517e0 /00351834 addi sp,sp,0x20
    I_ADDI(c, 29, 29, 32);
    if (br) { goto L_003517e0; }
    I_SQ(c, 14, 29, 0);  // 00351838 sq t6,0x0(sp)
    I_ADDI(c, 29, 29, 16);  // 0035183c addi sp,sp,0x10
    I_ADDI(c, 1, 0, 617);  // 00351840 addi at,zero,0x269
    I_ADDI(c, 2, 0, 38);  // 00351844 addi v0,zero,0x26
    I_SUB(c, 8, 1, 8);  // 00351848 sub t0,at,t0
    I_SUB(c, 9, 2, 9);  // 0035184c sub t1,v0,t1
    I_ANDI(c, 1, 29, 0x600u);  // 00351850 andi at,sp,0x600
    I_ADDI(c, 2, 0, 1536);  // 00351854 addi v0,zero,0x600
    br = B_NE(c, 1, 2);  // 00351858 bne at,v0,0x003517b8 /0035185c addi s8,s8,0x10
    I_ADDI(c, 30, 30, 16);
    if (br) { goto L_003517b8; }
    I_ANDI(c, 1, 29, 0x7ffu);  // 00351860 andi at,sp,0x7ff
    I_LUI(c, 4, 0x1000u);  // 00351864 lui a0,0x1000
    I_ORI(c, 4, 4, 0xd000u);  // 00351868 ori a0,a0,0xd000
    I_SUB(c, 2, 29, 1);  // 0035186c sub v0,sp,at
L_00351870:;
    I_LW(c, 3, 4, 0);  // 00351870 lw v1,0x0(a0)
    I_ANDI(c, 3, 3, 0x100u);  // 00351874 andi v1,v1,0x100
    ;  // 00351878 nop 
    ;  // 0035187c nop 
    ;  // 00351880 nop 
    br = B_NE(c, 3, 0);  // 00351884 bne v1,zero,0x00351870 /00351888 nop
    ;
    if (br) { goto L_00351870; }
    I_SW(c, 2, 4, 128);  // 0035188c sw v0,0x80(a0)
    I_SUB(c, 2, 30, 1);  // 00351890 sub v0,s8,at
    I_SW(c, 2, 4, 16);  // 00351894 sw v0,0x10(a0)
    I_SRL(c, 2, 1, 4);  // 00351898 srl v0,at,0x4
    I_SW(c, 2, 4, 32);  // 0035189c sw v0,0x20(a0)
    I_ORI(c, 2, 0, 0x100u);  // 003518a0 ori v0,zero,0x100
    I_SW(c, 2, 4, 0);  // 003518a4 sw v0,0x0(a0)
    I_SUB(c, 29, 29, 1);  // 003518a8 sub sp,sp,at
    I_XORI(c, 29, 29, 0x800u);  // 003518ac j 0x003517b8 /003518b0 xori sp,sp,0x800
    goto L_003517b8;
L_003518b4:;
    I_ADDI(c, 1, 0, 122);  // 003518b4 addi at,zero,0x7a
    ;  // 003518b8 nop 
    br = B_NE(c, 20, 21);  // 003518bc bne s4,s5,0x00351770 /003518c0 sub a3,at,a3
    I_SUB(c, 7, 1, 7);
    if (br) { goto L_00351770; }
    I_SW(c, 7, 31, 16252);  // 003518c4 sw a3,0x3f7c(ra)
    I_SW(c, 8, 31, 16256);  // 003518c8 sw t0,0x3f80(ra)
    I_SW(c, 9, 31, 16260);  // 003518cc j 0x0035109c /003518d0 sw t1,0x3f84(ra)
    goto L_0035109c;
L_003518d4:;
    I_SLL(c, 23, 23, 6);  // 003518d4 sll s7,s7,0x6
    I_ADD(c, 19, 19, 23);  // 003518d8 add s3,s3,s7
L_003518dc:;
    I_ADDI(c, 29, 29, -16);  // 003518dc addi sp,sp,-0x10
    I_SLL(c, 2, 25, 1);  // 003518e0 sll v0,t9,0x1
    I_ADD(c, 2, 31, 2);  // 003518e4 add v0,ra,v0
    I_ADDI(c, 30, 30, -16);  // 003518e8 addi s8,s8,-0x10
    I_SH(c, 16, 24, 56);  // 003518ec sh s0,0x38(t8)
    I_SH(c, 17, 24, 54);  // 003518f0 sh s1,0x36(t8)
    I_SH(c, 0, 24, 52);  // 003518f4 sh zero,0x34(t8)
    ;  // 003518f8 nop 
    I_SH(c, 16, 2, 13824);  // 003518fc sh s0,0x3600(v0)
    I_SLL(c, 1, 25, 2);  // 00351900 sll at,t9,0x2
    I_SH(c, 17, 2, 15488);  // 00351904 sh s1,0x3c80(v0)
    I_ADD(c, 1, 31, 1);  // 00351908 add at,ra,at
    I_SH(c, 18, 2, 13952);  // 0035190c sh s2,0x3680(v0)
    I_ADDI(c, 25, 25, 1);  // 00351910 addi t9,t9,0x1
    I_SW(c, 0, 1, 12288);  // 00351914 sw zero,0x3000(at)
    ;  // 00351918 nop 
    { const VUState& s = rc::vu0_xfer(false); c.gpr[2].lo = (static_cast<uint64_t>(s.vf[17].u[1]) << 32) | s.vf[17].u[0]; c.gpr[2].hi = (static_cast<uint64_t>(s.vf[17].u[3]) << 32) | s.vf[17].u[2]; }  // 0035191c qmfc2 v0,vf17
    ;  // 00351920 nop 
    I_SW(c, 2, 1, 12544);  // 00351924 j 0x0035109c /00351928 sw v0,0x3100(at)
    goto L_0035109c;
L_0035192c:;
    c.set32(1, static_cast<int32_t>(hi((G.shrub_chain_tmpl + 0x40))));  // 0035192c lui at,0x1b
    I_ADDIU(c, 1, 1, lo((G.shrub_chain_tmpl + 0x40)));  // 00351930 addiu at,at,-0x3740
    I_LQ(c, 2, 1, 0);  // 00351934 lq v0,0x0(at)
    I_LQ(c, 3, 1, 16);  // 00351938 lq v1,0x10(at)
    I_LQ(c, 4, 1, 32);  // 0035193c lq a0,0x20(at)
    I_SQ(c, 2, 29, 0);  // 00351940 sq v0,0x0(sp)
    I_SQ(c, 3, 29, 16);  // 00351944 sq v1,0x10(sp)
    I_SQ(c, 4, 29, 32);  // 00351948 sq a0,0x20(sp)
    I_ADDI(c, 29, 29, 48);  // 0035194c addi sp,sp,0x30
    I_ADDI(c, 30, 30, 48);  // 00351950 addi s8,s8,0x30
    I_ADDI(c, 25, 0, 0);  // 00351954 addi t9,zero,0x0
    c.set32(19, static_cast<int32_t>(hi(G.shrub_classes)));  // 00351958 lui s3,0x22
    I_ADDIU(c, 19, 19, lo(G.shrub_classes));  // 0035195c addiu s3,s3,-0xee0
    I_LW(c, 18, 31, 16224);  // 00351960 lw s2,0x3f60(ra)
    I_ADDI(c, 17, 31, 13952);  // 00351964 addi s1,ra,0x3680
    c.set32(16, shrub_list(kFading));  // 00351968 addi s0,ra,0x3700
    I_LW(c, 7, 31, 16252);  // 0035196c lw a3,0x3f7c(ra)
    I_LW(c, 8, 31, 16256);  // 00351970 lw t0,0x3f80(ra)
    I_LW(c, 9, 31, 16260);  // 00351974 lw t1,0x3f84(ra)
    ;  // 00351978 nop 
    I_LQ(c, 10, 31, 16128);  // 0035197c lq t2,0x3f00(ra)
    I_LQ(c, 11, 31, 16144);  // 00351980 lq t3,0x3f10(ra)
    I_LQ(c, 12, 31, 16160);  // 00351984 lq t4,0x3f20(ra)
    I_LQ(c, 13, 31, 16176);  // 00351988 lq t5,0x3f30(ra)
    I_LQ(c, 14, 31, 16192);  // 0035198c lq t6,0x3f40(ra)
    I_LQ(c, 15, 31, 16208);  // 00351990 lq t7,0x3f50(ra)
L_00351994:;
    br = B_EQ(c, 25, 18);  // 00351994 beq t9,s2,0x00351b2c /00351998 lhu s6,0x0(s1)
    I_LHU(c, 22, 17, 0);
    if (br) { goto L_00351b2c; }
    I_ADDI(c, 25, 25, 1);  // 0035199c addi t9,t9,0x1
    I_ADDI(c, 17, 17, 2);  // 003519a0 addi s1,s1,0x2
    ;  // 003519a4 nop 
    br = B_EQ(c, 22, 0);  // 003519a8 beq s6,zero,0x00351994 /003519ac addi s3,s3,0x4
    I_ADDI(c, 19, 19, 4);
    if (br) { goto L_00351994; }
    I_LW(c, 24, 19, -4);  // 003519b0 lw t8,-0x4(s3)
    ;  // 003519b4 nop 
    I_ADDI(c, 20, 24, 64);  // 003519b8 addi s4,t8,0x40
    I_LHU(c, 21, 24, 40);  // 003519bc lhu s5,0x28(t8)
    I_SLL(c, 21, 21, 3);  // 003519c0 sll s5,s5,0x3
    I_ADD(c, 21, 20, 21);  // 003519c4 add s5,s4,s5
L_003519c8:;
    I_LW(c, 1, 20, 0);  // 003519c8 lw at,0x0(s4)
    ;  // 003519cc nop 
    I_LW(c, 2, 20, 4);  // 003519d0 lw v0,0x4(s4)
    I_ADDI(c, 20, 20, 8);  // 003519d4 addi s4,s4,0x8
    I_SQ(c, 10, 29, 0);  // 003519d8 sq t2,0x0(sp)
    ;  // 003519dc nop 
    I_SW(c, 1, 29, 4);  // 003519e0 sw at,0x4(sp)
    I_SRL(c, 2, 2, 4);  // 003519e4 srl v0,v0,0x4
    I_SH(c, 2, 29, 0);  // 003519e8 sh v0,0x0(sp)
    I_ADDI(c, 30, 30, 16);  // 003519ec addi s8,s8,0x10
    I_SH(c, 7, 29, 8);  // 003519f0 sh a3,0x8(sp)
    I_ADDI(c, 29, 29, 16);  // 003519f4 addi sp,sp,0x10
    I_SQ(c, 11, 29, 0);  // 003519f8 sq t3,0x0(sp)
    I_ADDI(c, 30, 30, 16);  // 003519fc addi s8,s8,0x10
    I_SH(c, 9, 29, 12);  // 00351a00 sh t1,0xc(sp)
    I_ADDI(c, 29, 29, 16);  // 00351a04 addi sp,sp,0x10
    I_ADDI(c, 23, 22, 0);  // 00351a08 addi s7,s6,0x0
    I_ADDI(c, 6, 16, 0);  // 00351a0c addi a2,s0,0x0
L_00351a10:;
    I_ADDI(c, 1, 0, 5);  // 00351a10 addi at,zero,0x5
    I_ADDI(c, 5, 8, 1);  // 00351a14 addi a1,t0,0x1
    br = B_EQ(c, 23, 0);  // 00351a18 beq s7,zero,0x00351b0c /00351a1c pminw a0,s7,at
    I_PMINW(c, 4, 23, 1);
    if (br) { goto L_00351b0c; }
    I_SQ(c, 12, 29, 0);  // 00351a20 sq t4,0x0(sp)
    I_SUB(c, 23, 23, 4);  // 00351a24 sub s7,s7,a0
    I_SH(c, 8, 29, 8);  // 00351a28 sh t0,0x8(sp)
    I_ADDI(c, 30, 30, 16);  // 00351a2c addi s8,s8,0x10
    I_SW(c, 4, 29, 12);  // 00351a30 sw a0,0xc(sp)
    I_ADDI(c, 29, 29, 16);  // 00351a34 addi sp,sp,0x10
L_00351a38:;
    I_LW(c, 1, 6, 0);  // 00351a38 lw at,0x0(a2)
    I_ADDI(c, 6, 6, 4);  // 00351a3c addi a2,a2,0x4
    I_SQ(c, 13, 29, 16);  // 00351a40 sq t5,0x10(sp)
    I_ADDI(c, 4, 4, -1);  // 00351a44 addi a0,a0,-0x1
    I_SLL(c, 2, 1, 13);  // 00351a48 sll v0,at,0xd
    I_SRL(c, 1, 1, 19);  // 00351a4c srl at,at,0x13
    I_SH(c, 5, 29, 28);  // 00351a50 sh a1,0x1c(sp)
    I_SRL(c, 2, 2, 9);  // 00351a54 srl v0,v0,0x9
    I_SW(c, 2, 29, 20);  // 00351a58 sw v0,0x14(sp)
    I_ADDI(c, 3, 5, 4);  // 00351a5c addi v1,a1,0x4
    I_DSLL32(c, 2, 1, 6);  // 00351a60 dsll32 v0,at,0x6
    I_DSLL32(c, 1, 1, 5);  // 00351a64 dsll32 at,at,0x5
    I_DADD(c, 1, 1, 2);  // 00351a68 dadd at,at,v0
    I_ADDI(c, 5, 5, 28);  // 00351a6c addi a1,a1,0x1c
    I_SQ(c, 15, 29, 0);  // 00351a70 sq t7,0x0(sp)
    I_DADD(c, 1, 1, 15);  // 00351a74 dadd at,at,t7
    I_ORI(c, 3, 3, 0x4000u);  // 00351a78 ori v1,v1,0x4000
    I_SD(c, 1, 29, 0);  // 00351a7c sd at,0x0(sp)
    I_SH(c, 3, 29, 12);  // 00351a80 sh v1,0xc(sp)
    I_ADDI(c, 30, 30, 32);  // 00351a84 addi s8,s8,0x20
    br = B_NE(c, 4, 0);  // 00351a88 bne a0,zero,0x00351a38 /00351a8c addi sp,sp,0x20
    I_ADDI(c, 29, 29, 32);
    if (br) { goto L_00351a38; }
    I_SQ(c, 14, 29, 0);  // 00351a90 sq t6,0x0(sp)
    I_ADDI(c, 29, 29, 16);  // 00351a94 addi sp,sp,0x10
    I_ADDI(c, 1, 0, 617);  // 00351a98 addi at,zero,0x269
    I_ADDI(c, 2, 0, 38);  // 00351a9c addi v0,zero,0x26
    I_SUB(c, 8, 1, 8);  // 00351aa0 sub t0,at,t0
    I_SUB(c, 9, 2, 9);  // 00351aa4 sub t1,v0,t1
    I_ANDI(c, 1, 29, 0x600u);  // 00351aa8 andi at,sp,0x600
    I_ADDI(c, 2, 0, 1536);  // 00351aac addi v0,zero,0x600
    br = B_NE(c, 1, 2);  // 00351ab0 bne at,v0,0x00351a10 /00351ab4 addi s8,s8,0x10
    I_ADDI(c, 30, 30, 16);
    if (br) { goto L_00351a10; }
    I_ANDI(c, 1, 29, 0x7ffu);  // 00351ab8 andi at,sp,0x7ff
    I_LUI(c, 4, 0x1000u);  // 00351abc lui a0,0x1000
    I_ORI(c, 4, 4, 0xd000u);  // 00351ac0 ori a0,a0,0xd000
    I_SUB(c, 2, 29, 1);  // 00351ac4 sub v0,sp,at
L_00351ac8:;
    I_LW(c, 3, 4, 0);  // 00351ac8 lw v1,0x0(a0)
    I_ANDI(c, 3, 3, 0x100u);  // 00351acc andi v1,v1,0x100
    ;  // 00351ad0 nop 
    ;  // 00351ad4 nop 
    ;  // 00351ad8 nop 
    br = B_NE(c, 3, 0);  // 00351adc bne v1,zero,0x00351ac8 /00351ae0 nop
    ;
    if (br) { goto L_00351ac8; }
    I_SW(c, 2, 4, 128);  // 00351ae4 sw v0,0x80(a0)
    I_SUB(c, 2, 30, 1);  // 00351ae8 sub v0,s8,at
    I_SW(c, 2, 4, 16);  // 00351aec sw v0,0x10(a0)
    I_SRL(c, 2, 1, 4);  // 00351af0 srl v0,at,0x4
    I_SW(c, 2, 4, 32);  // 00351af4 sw v0,0x20(a0)
    I_ORI(c, 2, 0, 0x100u);  // 00351af8 ori v0,zero,0x100
    I_SW(c, 2, 4, 0);  // 00351afc sw v0,0x0(a0)
    I_SUB(c, 29, 29, 1);  // 00351b00 sub sp,sp,at
    I_XORI(c, 29, 29, 0x800u);  // 00351b04 j 0x00351a10 /00351b08 xori sp,sp,0x800
    goto L_00351a10;
L_00351b0c:;
    I_ADDI(c, 1, 0, 122);  // 00351b0c addi at,zero,0x7a
    ;  // 00351b10 nop 
    br = B_NE(c, 20, 21);  // 00351b14 bne s4,s5,0x003519c8 /00351b18 sub a3,at,a3
    I_SUB(c, 7, 1, 7);
    if (br) { goto L_003519c8; }
    I_SLL(c, 1, 22, 2);  // 00351b1c sll at,s6,0x2
    ;  // 00351b20 nop 
    I_ADD(c, 16, 16, 1);  // 00351b24 j 0x00351994 /00351b28 add s0,s0,at
    goto L_00351994;
L_00351b2c:;
    I_SW(c, 7, 31, 16252);  // 00351b2c sw a3,0x3f7c(ra)
    I_SW(c, 8, 31, 16256);  // 00351b30 sw t0,0x3f80(ra)
    I_SW(c, 9, 31, 16260);  // 00351b34 sw t1,0x3f84(ra)
    ;  // 00351b38 nop 
    I_SQ(c, 0, 29, 0);  // 00351b3c sq zero,0x0(sp)
    I_LUI(c, 1, 0x1000u);  // 00351b40 lui at,0x1000
    I_SW(c, 1, 29, 0);  // 00351b44 sw at,0x0(sp)
    I_LUI(c, 1, 0x1300u);  // 00351b48 lui at,0x1300
    I_SW(c, 1, 29, 8);  // 00351b4c sw at,0x8(sp)
    I_ADDI(c, 29, 29, 16);  // 00351b50 addi sp,sp,0x10
    I_ADDI(c, 30, 30, 16);  // 00351b54 addi s8,s8,0x10
    ;  // 00351b58 nop 
    I_ANDI(c, 1, 29, 0x7ffu);  // 00351b5c andi at,sp,0x7ff
    I_LUI(c, 4, 0x1000u);  // 00351b60 lui a0,0x1000
    I_ORI(c, 4, 4, 0xd000u);  // 00351b64 ori a0,a0,0xd000
    I_SUB(c, 2, 29, 1);  // 00351b68 sub v0,sp,at
L_00351b6c:;
    I_LW(c, 3, 4, 0);  // 00351b6c lw v1,0x0(a0)
    I_ANDI(c, 3, 3, 0x100u);  // 00351b70 andi v1,v1,0x100
    ;  // 00351b74 nop 
    ;  // 00351b78 nop 
    ;  // 00351b7c nop 
    br = B_NE(c, 3, 0);  // 00351b80 bne v1,zero,0x00351b6c /00351b84 nop
    ;
    if (br) { goto L_00351b6c; }
    I_SW(c, 2, 4, 128);  // 00351b88 sw v0,0x80(a0)
    I_SUB(c, 2, 30, 1);  // 00351b8c sub v0,s8,at
    I_SW(c, 2, 4, 16);  // 00351b90 sw v0,0x10(a0)
    I_SRL(c, 2, 1, 4);  // 00351b94 srl v0,at,0x4
    I_SW(c, 2, 4, 32);  // 00351b98 sw v0,0x20(a0)
    I_ORI(c, 2, 0, 0x100u);  // 00351b9c ori v0,zero,0x100
    I_SW(c, 2, 4, 0);  // 00351ba0 sw v0,0x0(a0)
    I_SUB(c, 29, 29, 1);  // 00351ba4 sub sp,sp,at
    I_XORI(c, 29, 29, 0x800u);  // 00351ba8 xori sp,sp,0x800
    ;  // 00351bac nop 
    I_SW(c, 30, 31, 16276);  // 00351bb0 sw s8,0x3f94(ra)
    I_ADDI(c, 30, 30, 16);  // 00351bb4 addi s8,s8,0x10
    I_SQ(c, 0, 29, 0);  // 00351bb8 sq zero,0x0(sp)
    I_ADDI(c, 29, 29, 16);  // 00351bbc addi sp,sp,0x10
    c.set32(1, static_cast<int32_t>(hi((G.depth_range1 + 0x80))));  // 00351bc0 lui at,0x29
    I_ADDIU(c, 1, 1, lo((G.depth_range1 + 0x80)));  // 00351bc4 addiu at,at,-0x2cb0
    I_LQ(c, 2, 1, 0);  // 00351bc8 lq v0,0x0(at)
    I_LQ(c, 3, 1, 16);  // 00351bcc lq v1,0x10(at)
    I_LQ(c, 4, 1, 32);  // 00351bd0 lq a0,0x20(at)
    I_LQ(c, 5, 1, 48);  // 00351bd4 lq a1,0x30(at)
    I_LQ(c, 6, 1, 64);  // 00351bd8 lq a2,0x40(at)
    I_SQ(c, 2, 29, 0);  // 00351bdc sq v0,0x0(sp)
    I_SQ(c, 3, 29, 16);  // 00351be0 sq v1,0x10(sp)
    I_SQ(c, 4, 29, 32);  // 00351be4 sq a0,0x20(sp)
    I_SQ(c, 5, 29, 48);  // 00351be8 sq a1,0x30(sp)
    I_SQ(c, 6, 29, 64);  // 00351bec sq a2,0x40(sp)
    I_ADDI(c, 29, 29, 80);  // 00351bf0 addi sp,sp,0x50
    I_ADDI(c, 30, 30, 80);  // 00351bf4 addi s8,s8,0x50
    c.set32(1, static_cast<int32_t>(hi(G.camera)));  // 00351bf8 lui at,0x1c
    I_ADDIU(c, 1, 1, lo(G.camera));  // 00351bfc addiu at,at,-0x6c80
    I_LQC2(c, 28, 1, 64);  // 00351c00 lqc2 vf28,0x40(at)
    I_LQC2(c, 29, 1, 80);  // 00351c04 lqc2 vf29,0x50(at)
    I_LQC2(c, 30, 1, 96);  // 00351c08 lqc2 vf30,0x60(at)
    I_LQC2(c, 31, 1, 112);  // 00351c0c lqc2 vf31,0x70(at)
    c.set32(1, static_cast<int32_t>(hi(G.projection)));  // 00351c10 lui at,0x1c
    I_ADDIU(c, 1, 1, lo(G.projection));  // 00351c14 addiu at,at,-0x2640
    I_LQC2(c, 21, 1, 544);  // 00351c18 lqc2 vf21,0x220(at)
    I_LQC2(c, 22, 1, 528);  // 00351c1c lqc2 vf22,0x210(at)
    I_LQC2(c, 23, 1, 416);  // 00351c20 lqc2 vf23,0x1a0(at)
    ;  // 00351c24 nop 
    I_LW(c, 15, 28, static_cast<int32_t>(G.shrub_inst - t.gp));  // 00351c28 lw t7,0x3ad0(gp)
    I_ADDI(c, 23, 0, 128);  // 00351c2c addi s7,zero,0x80
    c.set32(1, static_cast<int32_t>(hi((G.depth_range1 + 0xd0))));  // 00351c30 lui at,0x29
    I_ADDIU(c, 1, 1, lo((G.depth_range1 + 0xd0)));  // 00351c34 addiu at,at,-0x2c60
    I_ADDI(c, 2, 1, 128);  // 00351c38 addi v0,at,0x80
    I_ADDI(c, 3, 31, 14336);  // 00351c3c addi v1,ra,0x3800
L_00351c40:;
    I_LQ(c, 4, 1, 0);  // 00351c40 lq a0,0x0(at)
    ;  // 00351c44 nop 
    I_LQ(c, 5, 1, 16);  // 00351c48 lq a1,0x10(at)
    I_ADDI(c, 1, 1, 32);  // 00351c4c addi at,at,0x20
    I_SQ(c, 4, 3, 0);  // 00351c50 sq a0,0x0(v1)
    I_SQ(c, 5, 3, 16);  // 00351c54 sq a1,0x10(v1)
    br = B_NE(c, 1, 2);  // 00351c58 bne at,v0,0x00351c40 /00351c5c addi v1,v1,0x20
    I_ADDI(c, 3, 3, 32);
    if (br) { goto L_00351c40; }
    I_LQ(c, 11, 28, static_cast<int32_t>((G.shrub_gs_tmpl + 0x60) - t.gp));  // 00351c60 lq t3,-0x2190(gp)
    I_LQ(c, 12, 28, static_cast<int32_t>((G.shrub_gs_tmpl + 0x70) - t.gp));  // 00351c64 lq t4,-0x2180(gp)
    I_LQ(c, 13, 28, static_cast<int32_t>((G.shrub_gs_tmpl + 0x80) - t.gp));  // 00351c68 lq t5,-0x2170(gp)
    I_LQ(c, 14, 28, static_cast<int32_t>((G.shrub_gs_tmpl + 0x90) - t.gp));  // 00351c6c lq t6,-0x2160(gp)
    I_ADDI(c, 25, 0, 0);  // 00351c70 addi t9,zero,0x0
    c.set32(19, static_cast<int32_t>(hi(G.shrub_classes)));  // 00351c74 lui s3,0x22
    I_ADDIU(c, 19, 19, lo(G.shrub_classes));  // 00351c78 addiu s3,s3,-0xee0
    I_LW(c, 18, 31, 16224);  // 00351c7c lw s2,0x3f60(ra)
    I_ADDI(c, 17, 31, 13824);  // 00351c80 addi s1,ra,0x3600
    c.set32(16, shrub_list(kFar));  // 00351c84 addi s0,ra,0x2000
L_00351c88:;
    br = B_EQ(c, 25, 18);  // 00351c88 beq t9,s2,0x00351ee8 /00351c8c lhu s6,0x0(s1)
    I_LHU(c, 22, 17, 0);
    if (br) { goto L_00351ee8; }
    I_ADDI(c, 25, 25, 1);  // 00351c90 addi t9,t9,0x1
    I_ADDI(c, 17, 17, 2);  // 00351c94 addi s1,s1,0x2
    ;  // 00351c98 nop 
    br = B_EQ(c, 22, 0);  // 00351c9c beq s6,zero,0x00351c88 /00351ca0 addi s3,s3,0x4
    I_ADDI(c, 19, 19, 4);
    if (br) { goto L_00351c88; }
    I_LW(c, 24, 19, -4);  // 00351ca4 lw t8,-0x4(s3)
    ;  // 00351ca8 nop 
    I_LW(c, 1, 24, 28);  // 00351cac lw at,0x1c(t8)
    ;  // 00351cb0 nop 
    I_LQC2(c, 16, 1, 0);  // 00351cb4 lqc2 vf16,0x0(at)
    I_ADDI(c, 20, 1, 0);  // 00351cb8 addi s4,at,0x0
L_00351cbc:;
    br = B_EQ(c, 22, 0);  // 00351cbc beq s6,zero,0x00351c88 /00351cc0 lhu v0,0x0(s0)
    I_LHU(c, 2, 16, 0);
    if (br) { goto L_00351c88; }
    I_LHU(c, 3, 16, 2);  // 00351cc4 lhu v1,0x2(s0)
    I_ADDI(c, 16, 16, 4);  // 00351cc8 addi s0,s0,0x4
    I_SLL(c, 2, 2, 6);  // 00351ccc sll v0,v0,0x6
    ;  // 00351cd0 nop 
    I_ADD(c, 2, 2, 15);  // 00351cd4 add v0,v0,t7
    I_AND(c, 4, 3, 23);  // 00351cd8 and a0,v1,s7
    br = B_EQ(c, 4, 0);  // 00351cdc beq a0,zero,0x00351cbc /00351ce0 addi s6,s6,-0x1
    I_ADDI(c, 22, 22, -1);
    if (br) { goto L_00351cbc; }
    I_LW(c, 10, 2, 28);  // 00351ce4 lw t2,0x1c(v0)
    I_SLL(c, 3, 3, 24);  // 00351ce8 sll v1,v1,0x18
    br = B_EQ(c, 20, 0);  // 00351cec beq s4,zero,0x00351d24 /00351cf0 lw a0,0x2c(v0)
    I_LW(c, 4, 2, 44);
    if (br) { goto L_00351d24; }
    I_LQ(c, 5, 20, 16);  // 00351cf4 lq a1,0x10(s4)
    I_LQ(c, 6, 20, 32);  // 00351cf8 lq a2,0x20(s4)
    I_LQ(c, 7, 20, 48);  // 00351cfc lq a3,0x30(s4)
    I_ADDI(c, 20, 0, 0);  // 00351d00 addi s4,zero,0x0
    I_SQ(c, 11, 29, 0);  // 00351d04 sq t3,0x0(sp)
    I_SQ(c, 12, 29, 16);  // 00351d08 sq t4,0x10(sp)
    I_SQ(c, 5, 29, 32);  // 00351d0c sq a1,0x20(sp)
    I_SQ(c, 6, 29, 48);  // 00351d10 sq a2,0x30(sp)
    I_SQ(c, 7, 29, 64);  // 00351d14 sq a3,0x40(sp)
    I_ADDI(c, 29, 29, 80);  // 00351d18 addi sp,sp,0x50
    I_ADDI(c, 30, 30, 80);  // 00351d1c addi s8,s8,0x50
    ;  // 00351d20 nop 
L_00351d24:;
    I_LQC2(c, 1, 2, 48);  // 00351d24 lqc2 vf1,0x30(v0)
    I_OR(c, 10, 10, 3);  // 00351d28 or t2,t2,v1
    I_PEXTLH(c, 4, 0, 4);  // 00351d2c pextlh a0,zero,a0
    I_SQ(c, 13, 29, 0);  // 00351d30 sq t5,0x0(sp)
    I_PEXTLB(c, 10, 0, 10);  // 00351d34 pextlb t2,zero,t2
    I_SQ(c, 14, 29, 16);  // 00351d38 sq t6,0x10(sp)
    I_PEXTLH(c, 10, 0, 10);  // 00351d3c pextlh t2,zero,t2
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[4]; s.vf[3].u[0] = static_cast<uint32_t>(g.lo); s.vf[3].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[3].u[2] = static_cast<uint32_t>(g.hi); s.vf[3].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00351d40 qmtc2 a0,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(ld4(s.vf[24])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[1], r_); }  // 00351d44 vsub.xyz vf1,vf1,vf24
    I_ADDI(c, 29, 29, 32);  // 00351d48 addi sp,sp,0x20
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[3].u[0])) * (1.0f / 4096.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[3].u[1])) * (1.0f / 4096.0f)); s.vf[3].u[0] = r0; s.vf[3].u[1] = r1; }  // 00351d4c vitof12.xy vf3,vf3
    I_ADDI(c, 30, 30, 32);  // 00351d50 addi s8,s8,0x20
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[4], r_); }  // 00351d54 vaddw.xyz vf4,vf0,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(ld4(s.vf[1])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[2], r_); }  // 00351d58 vmul.xyz vf2,vf1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 00351d5c vadday.x ACC,vf2,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[2], r_); }  // 00351d60 vmaddz.x vf2,vf4,vf2
    rc::cop2(c, 0x4a6203beu);  // 00351d64 vrsqrt Q,vf0,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[16])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[3]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vmul(a_, b_)); st4m<2>(s.vf[15], r_); }  // 00351d68 vmulx.y vf15,vf16,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[4], r_); }  // 00351d6c vmulx.xyzw vf4,vf0,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[5], r_); }  // 00351d70 vmulx.xyzw vf5,vf0,vf0
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[0].u[0], s.vf[0].u[1], s.vf[0].u[2], s.vf[0].u[3]}; s.vf[6].u[0] = f[1]; s.vf[6].u[1] = f[2]; s.vf[6].u[2] = f[3]; s.vf[6].u[3] = f[0]; }  // 00351d74 vmr32.xyzw vf6,vf0
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[0].u[0], s.vf[0].u[1], s.vf[0].u[2], s.vf[0].u[3]}; s.vf[7].u[0] = f[0]; s.vf[7].u[1] = f[1]; s.vf[7].u[2] = f[2]; s.vf[7].u[3] = f[3]; }  // 00351d78 vmove.xyzw vf7,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.vf[4], r_); }  // 00351d7c vaddw.x vf4,vf4,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(a_, b_)); st4m<2>(s.vf[5], r_); }  // 00351d80 vaddw.y vf5,vf5,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[16])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[3]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<12>(s, vmul(a_, b_)); st4m<12>(s.vf[15], r_); }  // 00351d84 vmuly.zw vf15,vf16,vf3
    rc::cop2(c, 0x4a0003bfu);  // 00351d88 vwaitq 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[2], r_); }  // 00351d8c vmulq.xyz vf2,vf1,Q
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[15])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<14>(s, vmul(a_, b_)); st4m<14>(s.vf[15], r_); }  // 00351d90 vmulw.yzw vf15,vf15,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(ld4(s.vf[2])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vadd(a_, b_)); st4m<3>(s.vf[4], r_); }  // 00351d94 vadd.xy vf4,vf0,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.vf[5], r_); }  // 00351d98 vaddy.x vf5,vf0,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vsub(a_, b_)); st4m<2>(s.vf[5], r_); }  // 00351d9c vsubx.y vf5,vf0,vf2
    ;  // 00351da0 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[24]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[7], r_); }  // 00351da4 vmulw.xyz vf7,vf1,vf24
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vadd(a_, b_)); st4m<8>(s.vf[7], r_); }  // 00351da8 vaddx.w vf7,vf0,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[28])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 00351dac vmulax.xyzw ACC,vf28,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[29])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 00351db0 vmadday.xyzw ACC,vf29,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[30])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 00351db4 vmaddaz.xyzw ACC,vf30,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[31])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 0)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[4], r_); }  // 00351db8 vmaddx.xyzw vf4,vf31,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[28])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[5]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 00351dbc vmulax.xyzw ACC,vf28,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[29])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[5]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 00351dc0 vmadday.xyzw ACC,vf29,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[30])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[5]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 00351dc4 vmaddaz.xyzw ACC,vf30,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[31])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 0)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[5], r_); }  // 00351dc8 vmaddx.xyzw vf5,vf31,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[28])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[6]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 00351dcc vmulax.xyzw ACC,vf28,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[29])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[6]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 00351dd0 vmadday.xyzw ACC,vf29,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[30])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[6]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 00351dd4 vmaddaz.xyzw ACC,vf30,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[31])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 0)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[6], r_); }  // 00351dd8 vmaddx.xyzw vf6,vf31,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[28])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 00351ddc vmulax.xyzw ACC,vf28,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[29])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 00351de0 vmadday.xyzw ACC,vf29,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[30])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 00351de4 vmaddaz.xyzw ACC,vf30,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[31])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[7]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[7], r_); }  // 00351de8 vmaddw.xyzw vf7,vf31,vf7
    I_ADDI(c, 1, 31, 14336);  // 00351dec addi at,ra,0x3800
    I_ADDI(c, 2, 31, 14400);  // 00351df0 addi v0,ra,0x3840
L_00351df4:;
    I_LQC2(c, 1, 1, 0);  // 00351df4 lqc2 vf1,0x0(at)
    I_LQC2(c, 2, 1, 64);  // 00351df8 lqc2 vf2,0x40(at)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(ld4(s.vf[15])); [[maybe_unused]] const I4 r_ = fin_flags<6>(s, vmul(a_, b_)); st4m<6>(s.vf[1], r_); }  // 00351dfc vmul.yz vf1,vf1,vf15
    I_ADDI(c, 1, 1, 16);  // 00351e00 addi at,at,0x10
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[15]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<4>(s, vadd(a_, b_)); st4m<4>(s.vf[1], r_); }  // 00351e04 vaddw.z vf1,vf1,vf15
    ;  // 00351e08 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 00351e0c vmulax.xyzw ACC,vf4,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 00351e10 vmadday.xyzw ACC,vf5,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 00351e14 vmaddaz.xyzw ACC,vf6,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[1], r_); }  // 00351e18 vmaddw.xyzw vf1,vf7,vf0
    rc::cop2(c, 0x4b81b3bcu);  // 00351e1c vdiv Q,vf22x,vf1w
    ;  // 00351e20 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(ld4(s.vf[23])); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vadd(a_, b_)); st4m<8>(s.vf[1], r_); }  // 00351e24 vadd.w vf1,vf1,vf23
    ;  // 00351e28 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r3 = fmax_u(s.vf[1].u[3], s.vf[21].u[3]); s.vf[1].u[3] = r3; }  // 00351e2c vmax.w vf1,vf1,vf21
    ;  // 00351e30 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r3 = fmin_u(s.vf[1].u[3], s.vf[21].u[2]); s.vf[1].u[3] = r3; }  // 00351e34 vminiz.w vf1,vf1,vf21
    ;  // 00351e38 nop 
    rc::cop2(c, 0x4a0003bfu);  // 00351e3c vwaitq 
    ;  // 00351e40 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[1], r_); }  // 00351e44 vmulq.xyz vf1,vf1,Q
    ;  // 00351e48 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[2], r_); }  // 00351e4c vmulq.xyz vf2,vf2,Q
    ;  // 00351e50 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(ld4(s.vf[23])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(s.vf[1], r_); }  // 00351e54 vadd.xyz vf1,vf1,vf23
    ;  // 00351e58 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = ftoi(s.vf[1].u[0], 16.0f); const uint32_t r1 = ftoi(s.vf[1].u[1], 16.0f); const uint32_t r2 = ftoi(s.vf[1].u[2], 16.0f); const uint32_t r3 = ftoi(s.vf[1].u[3], 16.0f); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; s.vf[1].u[3] = r3; }  // 00351e5c vftoi4.xyzw vf1,vf1
    ;  // 00351e60 nop 
    I_SQ(c, 10, 29, 16);  // 00351e64 sq t2,0x10(sp)
    ;  // 00351e68 nop 
    I_SQC2(c, 2, 29, 0);  // 00351e6c sqc2 vf2,0x0(sp)
    I_ADDI(c, 30, 30, 48);  // 00351e70 addi s8,s8,0x30
    I_SQC2(c, 1, 29, 32);  // 00351e74 sqc2 vf1,0x20(sp)
    I_ADDI(c, 29, 29, 48);  // 00351e78 addi sp,sp,0x30
    br = B_NE(c, 1, 2);  // 00351e7c bne at,v0,0x00351df4 /00351e80 nop
    ;
    if (br) { goto L_00351df4; }
    I_ANDI(c, 1, 29, 0x600u);  // 00351e84 andi at,sp,0x600
    I_ADDI(c, 2, 0, 1536);  // 00351e88 addi v0,zero,0x600
    br = B_NE(c, 1, 2);  // 00351e8c bne at,v0,0x00351cbc /00351e90 nop
    ;
    if (br) { goto L_00351cbc; }
    I_ANDI(c, 1, 29, 0x7ffu);  // 00351e94 andi at,sp,0x7ff
    I_LUI(c, 4, 0x1000u);  // 00351e98 lui a0,0x1000
    I_ORI(c, 4, 4, 0xd000u);  // 00351e9c ori a0,a0,0xd000
    I_SUB(c, 2, 29, 1);  // 00351ea0 sub v0,sp,at
L_00351ea4:;
    I_LW(c, 3, 4, 0);  // 00351ea4 lw v1,0x0(a0)
    I_ANDI(c, 3, 3, 0x100u);  // 00351ea8 andi v1,v1,0x100
    ;  // 00351eac nop 
    ;  // 00351eb0 nop 
    ;  // 00351eb4 nop 
    br = B_NE(c, 3, 0);  // 00351eb8 bne v1,zero,0x00351ea4 /00351ebc nop
    ;
    if (br) { goto L_00351ea4; }
    I_SW(c, 2, 4, 128);  // 00351ec0 sw v0,0x80(a0)
    I_SUB(c, 2, 30, 1);  // 00351ec4 sub v0,s8,at
    I_SW(c, 2, 4, 16);  // 00351ec8 sw v0,0x10(a0)
    I_SRL(c, 2, 1, 4);  // 00351ecc srl v0,at,0x4
    I_SW(c, 2, 4, 32);  // 00351ed0 sw v0,0x20(a0)
    I_ORI(c, 2, 0, 0x100u);  // 00351ed4 ori v0,zero,0x100
    I_SW(c, 2, 4, 0);  // 00351ed8 sw v0,0x0(a0)
    I_SUB(c, 29, 29, 1);  // 00351edc sub sp,sp,at
    I_XORI(c, 29, 29, 0x800u);  // 00351ee0 j 0x00351cbc /00351ee4 xori sp,sp,0x800
    goto L_00351cbc;
L_00351ee8:;
    I_ORI(c, 1, 0, 0x7fu);  // 00351ee8 ori at,zero,0x7f
    ;  // 00351eec nop 
    br = B_EQ(c, 1, 23);  // 00351ef0 beq at,s7,0x00351f40 /00351ef4 nop
    ;
    if (br) { goto L_00351f40; }
    I_ADDI(c, 25, 0, 0);  // 00351ef8 addi t9,zero,0x0
    c.set32(19, static_cast<int32_t>(hi(G.shrub_classes)));  // 00351efc lui s3,0x22
    I_ADDIU(c, 19, 19, lo(G.shrub_classes));  // 00351f00 addiu s3,s3,-0xee0
    I_ADDI(c, 17, 31, 13824);  // 00351f04 addi s1,ra,0x3600
    c.set32(16, shrub_list(kFar));  // 00351f08 addi s0,ra,0x2000
    I_ORI(c, 23, 0, 0x7fu);  // 00351f0c ori s7,zero,0x7f
    c.set32(1, static_cast<int32_t>(hi((G.shrub_chain_tmpl + 0x70))));  // 00351f10 lui at,0x1b
    I_ADDIU(c, 1, 1, lo((G.shrub_chain_tmpl + 0x70)));  // 00351f14 addiu at,at,-0x3710
    I_LQ(c, 2, 1, 0);  // 00351f18 lq v0,0x0(at)
    I_LQ(c, 3, 1, 16);  // 00351f1c lq v1,0x10(at)
    I_LQ(c, 4, 1, 32);  // 00351f20 lq a0,0x20(at)
    I_SQ(c, 2, 29, 0);  // 00351f24 sq v0,0x0(sp)
    I_SQ(c, 3, 29, 16);  // 00351f28 sq v1,0x10(sp)
    I_SQ(c, 4, 29, 32);  // 00351f2c sq a0,0x20(sp)
    I_ADDI(c, 29, 29, 48);  // 00351f30 addi sp,sp,0x30
    I_ADDI(c, 30, 30, 48);  // 00351f34 addi s8,s8,0x30
    ;  // 00351f38 j 0x00351c88 /00351f3c nop
    goto L_00351c88;
L_00351f40:;
    I_SW(c, 30, 31, 16280);  // 00351f40 sw s8,0x3f98(ra)
    I_ADDI(c, 30, 30, 16);  // 00351f44 addi s8,s8,0x10
    I_SQ(c, 0, 29, 0);  // 00351f48 sq zero,0x0(sp)
    I_ADDI(c, 29, 29, 16);  // 00351f4c addi sp,sp,0x10
    I_ANDI(c, 1, 29, 0x7ffu);  // 00351f50 andi at,sp,0x7ff
    I_LUI(c, 4, 0x1000u);  // 00351f54 lui a0,0x1000
    I_ORI(c, 4, 4, 0xd000u);  // 00351f58 ori a0,a0,0xd000
    I_SUB(c, 2, 29, 1);  // 00351f5c sub v0,sp,at
L_00351f60:;
    I_LW(c, 3, 4, 0);  // 00351f60 lw v1,0x0(a0)
    I_ANDI(c, 3, 3, 0x100u);  // 00351f64 andi v1,v1,0x100
    ;  // 00351f68 nop 
    ;  // 00351f6c nop 
    ;  // 00351f70 nop 
    br = B_NE(c, 3, 0);  // 00351f74 bne v1,zero,0x00351f60 /00351f78 nop
    ;
    if (br) { goto L_00351f60; }
    br = B_EQ(c, 1, 0);  // 00351f7c beq at,zero,0x00351fac /00351f80 nop
    ;
    if (br) { goto L_00351fac; }
    I_SW(c, 2, 4, 128);  // 00351f84 sw v0,0x80(a0)
    I_SUB(c, 2, 30, 1);  // 00351f88 sub v0,s8,at
    I_SW(c, 2, 4, 16);  // 00351f8c sw v0,0x10(a0)
    I_SRL(c, 2, 1, 4);  // 00351f90 srl v0,at,0x4
    I_SW(c, 2, 4, 32);  // 00351f94 sw v0,0x20(a0)
    I_ORI(c, 2, 0, 0x100u);  // 00351f98 ori v0,zero,0x100
    I_SW(c, 2, 4, 0);  // 00351f9c sw v0,0x0(a0)
    I_SUB(c, 29, 29, 1);  // 00351fa0 sub sp,sp,at
    I_XORI(c, 29, 29, 0x800u);  // 00351fa4 xori sp,sp,0x800
    ;  // 00351fa8 nop 
L_00351fac:;
    c.set32(1, static_cast<int32_t>(hi(G.shrub_chain_tmpl)));  // 00351fac lui at,0x1b
    I_ADDIU(c, 1, 1, lo(G.shrub_chain_tmpl));  // 00351fb0 addiu at,at,-0x3780
    I_LQ(c, 2, 1, 0);  // 00351fb4 lq v0,0x0(at)
    I_LQ(c, 3, 1, 16);  // 00351fb8 lq v1,0x10(at)
    I_LQ(c, 4, 1, 32);  // 00351fbc lq a0,0x20(at)
    I_LQ(c, 5, 1, 48);  // 00351fc0 lq a1,0x30(at)
    I_SQ(c, 2, 29, 0);  // 00351fc4 sq v0,0x0(sp)
    I_SQ(c, 3, 29, 16);  // 00351fc8 sq v1,0x10(sp)
    I_SQ(c, 4, 29, 32);  // 00351fcc sq a0,0x20(sp)
    I_SQ(c, 5, 29, 48);  // 00351fd0 sq a1,0x30(sp)
    I_ADDI(c, 29, 29, 64);  // 00351fd4 addi sp,sp,0x40
    I_ADDI(c, 30, 30, 64);  // 00351fd8 addi s8,s8,0x40
    I_LW(c, 1, 31, 16244);  // 00351fdc lw at,0x3f74(ra)
    c.set32(2, shrub_list(kEdge));  // 00351fe0 addi v0,ra,0x3d00
    br = B_EQ(c, 1, 2);  // 00351fe4 beq at,v0,0x00352428 /00351fe8 nop
    ;
    if (br) { goto L_00352428; }
    I_SQ(c, 0, 29, 0);  // 00351fec sq zero,0x0(sp)
    c.set32(2, static_cast<int32_t>(hi(G.shrub_vu1b_size)));  // 00351ff0 lui v0,0x10
    I_ADDIU(c, 2, 2, lo(G.shrub_vu1b_size));  // 00351ff4 addiu v0,v0,0x23d0
    c.set32(1, static_cast<int32_t>(hi(G.shrub_vu1b)));  // 00351ff8 lui at,0x10
    I_ADDIU(c, 1, 1, lo(G.shrub_vu1b));  // 00351ffc addiu at,at,0x23e0
    I_LW(c, 2, 2, 0);  // 00352000 lw v0,0x0(v0)
    I_SW(c, 1, 29, 4);  // 00352004 sw at,0x4(sp)
    I_LUI(c, 1, 0x3000u);  // 00352008 lui at,0x3000
    I_SW(c, 1, 29, 0);  // 0035200c sw at,0x0(sp)
    I_ADDI(c, 30, 30, 16);  // 00352010 addi s8,s8,0x10
    I_SH(c, 2, 29, 0);  // 00352014 sh v0,0x0(sp)
    I_ADDI(c, 29, 29, 16);  // 00352018 addi sp,sp,0x10
    c.set32(1, static_cast<int32_t>(hi(G.depth_range1)));  // 0035201c lui at,0x29
    I_ADDIU(c, 1, 1, lo(G.depth_range1));  // 00352020 addiu at,at,-0x2d30
    I_LQ(c, 2, 1, 0);  // 00352024 lq v0,0x0(at)
    I_LQ(c, 3, 1, 16);  // 00352028 lq v1,0x10(at)
    I_LQ(c, 4, 1, 32);  // 0035202c lq a0,0x20(at)
    I_LQ(c, 5, 1, 48);  // 00352030 lq a1,0x30(at)
    I_LQ(c, 6, 1, 64);  // 00352034 lq a2,0x40(at)
    I_LQ(c, 7, 1, 80);  // 00352038 lq a3,0x50(at)
    I_LQ(c, 8, 1, 96);  // 0035203c lq t0,0x60(at)
    I_LQ(c, 9, 1, 112);  // 00352040 lq t1,0x70(at)
    I_SQ(c, 2, 29, 0);  // 00352044 sq v0,0x0(sp)
    I_SQ(c, 3, 29, 16);  // 00352048 sq v1,0x10(sp)
    I_SQ(c, 4, 29, 32);  // 0035204c sq a0,0x20(sp)
    I_SQ(c, 5, 29, 48);  // 00352050 sq a1,0x30(sp)
    I_SQ(c, 6, 29, 64);  // 00352054 sq a2,0x40(sp)
    I_SQ(c, 7, 29, 80);  // 00352058 sq a3,0x50(sp)
    I_SQ(c, 8, 29, 96);  // 0035205c sq t0,0x60(sp)
    I_SQ(c, 9, 29, 112);  // 00352060 sq t1,0x70(sp)
    I_ADDI(c, 29, 29, 128);  // 00352064 addi sp,sp,0x80
    I_ADDI(c, 30, 30, 128);  // 00352068 addi s8,s8,0x80
    c.set32(1, static_cast<int32_t>(hi(G.camera)));  // 0035206c lui at,0x1c
    I_ADDIU(c, 1, 1, lo(G.camera));  // 00352070 addiu at,at,-0x6c80
    I_LQC2(c, 28, 1, 192);  // 00352074 lqc2 vf28,0xc0(at)
    I_LQC2(c, 29, 1, 208);  // 00352078 lqc2 vf29,0xd0(at)
    I_LQC2(c, 30, 1, 224);  // 0035207c lqc2 vf30,0xe0(at)
    I_LQC2(c, 31, 1, 240);  // 00352080 lqc2 vf31,0xf0(at)
    c.set32(2, static_cast<int32_t>(hi((F + 0x1398))));  // 00352084 lui v0,0x35
    I_ADDIU(c, 2, 2, lo((F + 0x1398)));  // 00352088 addiu v0,v0,0x21c8
    I_SW(c, 2, 31, 16288);  // 0035208c sw v0,0x3fa0(ra)
    ;  // 00352090 nop 
    I_ADDI(c, 1, 0, 2);  // 00352094 addi at,zero,0x2
    I_ADDI(c, 2, 0, 238);  // 00352098 addi v0,zero,0xee
    I_ADDI(c, 3, 0, 17);  // 0035209c addi v1,zero,0x11
    I_SW(c, 1, 31, 16252);  // 003520a0 sw at,0x3f7c(ra)
    I_SW(c, 2, 31, 16256);  // 003520a4 sw v0,0x3f80(ra)
    I_SW(c, 3, 31, 16260);  // 003520a8 sw v1,0x3f84(ra)
    I_LQ(c, 10, 31, 16128);  // 003520ac lq t2,0x3f00(ra)
    I_LQ(c, 11, 31, 16144);  // 003520b0 lq t3,0x3f10(ra)
    I_LQ(c, 12, 31, 16160);  // 003520b4 lq t4,0x3f20(ra)
    I_LQ(c, 13, 31, 16176);  // 003520b8 lq t5,0x3f30(ra)
    I_LQ(c, 14, 31, 16192);  // 003520bc lq t6,0x3f40(ra)
    I_LQ(c, 15, 31, 16208);  // 003520c0 lq t7,0x3f50(ra)
    I_ADDI(c, 25, 0, 0);  // 003520c4 addi t9,zero,0x0
    c.set32(19, static_cast<int32_t>(hi(G.shrub_classes)));  // 003520c8 lui s3,0x22
    I_ADDIU(c, 19, 19, lo(G.shrub_classes));  // 003520cc addiu s3,s3,-0xee0
    I_LW(c, 18, 31, 16224);  // 003520d0 lw s2,0x3f60(ra)
    I_ADDI(c, 17, 31, 15488);  // 003520d4 addi s1,ra,0x3c80
    c.set32(16, shrub_list(kEdge));  // 003520d8 addi s0,ra,0x3d00
    I_LW(c, 1, 28, static_cast<int32_t>(G.shrub_inst - t.gp));  // 003520dc lw at,0x3ad0(gp)
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[16].u[0] = static_cast<uint32_t>(g.lo); s.vf[16].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[16].u[2] = static_cast<uint32_t>(g.hi); s.vf[16].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 003520e0 qmtc2 at,vf16
L_003520e4:;
    br = B_EQ(c, 25, 18);  // 003520e4 beq t9,s2,0x00352408 /003520e8 lhu s6,0x0(s1)
    I_LHU(c, 22, 17, 0);
    if (br) { goto L_00352408; }
    I_ADDI(c, 25, 25, 1);  // 003520ec addi t9,t9,0x1
    I_ADDI(c, 17, 17, 2);  // 003520f0 addi s1,s1,0x2
    ;  // 003520f4 nop 
    br = B_EQ(c, 22, 0);  // 003520f8 beq s6,zero,0x003520e4 /003520fc addi s3,s3,0x4
    I_ADDI(c, 19, 19, 4);
    if (br) { goto L_003520e4; }
    I_LW(c, 4, 19, -4);  // 00352100 lw a0,-0x4(s3)
    ;  // 00352104 nop 
    I_SQ(c, 0, 29, 0);  // 00352108 sq zero,0x0(sp)
    I_LUI(c, 1, 0x2000u);  // 0035210c lui at,0x2000
    I_SW(c, 1, 29, 0);  // 00352110 sw at,0x0(sp)
    I_SLL(c, 1, 22, 6);  // 00352114 sll at,s6,0x6
    I_SLL(c, 2, 22, 4);  // 00352118 sll v0,s6,0x4
    I_ADDI(c, 30, 30, 16);  // 0035211c addi s8,s8,0x10
    I_ADD(c, 1, 1, 2);  // 00352120 add at,at,v0
    I_ADD(c, 1, 1, 30);  // 00352124 add at,at,s8
    I_SW(c, 1, 29, 4);  // 00352128 sw at,0x4(sp)
    I_ADDI(c, 29, 29, 16);  // 0035212c addi sp,sp,0x10
    I_ADDI(c, 20, 4, 64);  // 00352130 addi s4,a0,0x40
    I_LHU(c, 21, 4, 40);  // 00352134 lhu s5,0x28(a0)
    I_LHU(c, 1, 4, 20);  // 00352138 lhu at,0x14(a0)
    ;  // 0035213c nop 
    I_SLL(c, 21, 21, 3);  // 00352140 sll s5,s5,0x3
    ;  // 00352144 nop 
    I_ADD(c, 21, 20, 21);  // 00352148 add s5,s4,s5
    I_ANDI(c, 1, 1, 0x6u);  // 0035214c andi at,at,0x6
    I_ADDI(c, 24, 16, 0);  // 00352150 addi t8,s0,0x0
    I_SRL(c, 1, 1, 1);  // 00352154 srl at,at,0x1
    I_SW(c, 1, 31, 16284);  // 00352158 sw at,0x3f9c(ra)
    ;  // 0035215c nop 
L_00352160:;
    br = B_EQ(c, 22, 0);  // 00352160 beq s6,zero,0x0035228c /00352164 lw at,0x0(s0)
    I_LW(c, 1, 16, 0);
    if (br) { goto L_0035228c; }
    I_ADDI(c, 16, 16, 4);  // 00352168 addi s0,s0,0x4
    I_ADDI(c, 22, 22, -1);  // 0035216c addi s6,s6,-0x1
    I_LHU(c, 3, 1, 24);  // 00352170 lhu v1,0x18(at)
    { const VUState& s = rc::vu0_xfer(false); c.gpr[4].lo = (static_cast<uint64_t>(s.vf[16].u[1]) << 32) | s.vf[16].u[0]; c.gpr[4].hi = (static_cast<uint64_t>(s.vf[16].u[3]) << 32) | s.vf[16].u[2]; }  // 00352174 qmfc2 a0,vf16
    ;  // 00352178 nop 
    ;  // 0035217c nop 
    I_SLL(c, 2, 3, 6);  // 00352180 sll v0,v1,0x6
    I_ADD(c, 2, 2, 4);  // 00352184 add v0,v0,a0
    I_LQC2(c, 4, 2, 48);  // 00352188 lqc2 vf4,0x30(v0)
    I_SRL(c, 4, 30, 4);  // 0035218c srl a0,s8,0x4
    I_LQC2(c, 1, 2, 0);  // 00352190 lqc2 vf1,0x0(v0)
    I_SLL(c, 3, 3, 19);  // 00352194 sll v1,v1,0x13
    I_LQC2(c, 2, 2, 16);  // 00352198 lqc2 vf2,0x10(v0)
    I_OR(c, 3, 3, 4);  // 0035219c or v1,v1,a0
    I_LQC2(c, 3, 2, 32);  // 003521a0 lqc2 vf3,0x20(v0)
    I_SW(c, 3, 16, -4);  // 003521a4 sw v1,-0x4(s0)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(ld4(s.vf[24])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[4], r_); }  // 003521a8 vsub.xyz vf4,vf4,vf24
    ;  // 003521ac nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[1], r_); }  // 003521b0 vmulw.xyz vf1,vf1,vf4
    I_LW(c, 1, 31, 16284);  // 003521b4 lw at,0x3f9c(ra)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[2], r_); }  // 003521b8 vmulw.xyz vf2,vf2,vf4
    I_ADDI(c, 7, 2, 0);  // 003521bc addi a3,v0,0x0
    br = B_NE(c, 1, 0);  // 003521c0 bne at,zero,0x00351540 /003521c4 vmulw.xyz vf3,vf3,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[3], r_); }
    if (br) { goto L_00351540; }
L_003521c8:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[28])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 003521c8 vmulax.xyzw ACC,vf28,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[29])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 003521cc vmadday.xyzw ACC,vf29,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[30])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 003521d0 vmaddaz.xyzw ACC,vf30,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[31])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 0)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[1], r_); }  // 003521d4 vmaddx.xyzw vf1,vf31,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[24]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[4], r_); }  // 003521d8 vmulw.xyz vf4,vf4,vf24
    ;  // 003521dc nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[28])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 003521e0 vmulax.xyzw ACC,vf28,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[29])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 003521e4 vmadday.xyzw ACC,vf29,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[30])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 003521e8 vmaddaz.xyzw ACC,vf30,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[31])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 0)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[2], r_); }  // 003521ec vmaddx.xyzw vf2,vf31,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[28])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[3]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 003521f0 vmulax.xyzw ACC,vf28,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[29])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[3]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 003521f4 vmadday.xyzw ACC,vf29,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[30])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[3]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 003521f8 vmaddaz.xyzw ACC,vf30,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[31])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 0)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[3], r_); }  // 003521fc vmaddx.xyzw vf3,vf31,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[28])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.acc, r_); }  // 00352200 vmulax.xyzw ACC,vf28,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[29])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 00352204 vmadday.xyzw ACC,vf29,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[30])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.acc, r_); }  // 00352208 vmaddaz.xyzw ACC,vf30,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[31])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(s.vf[4], r_); }  // 0035220c vmaddw.xyzw vf4,vf31,vf0
    I_SQC2(c, 1, 29, 0);  // 00352210 sqc2 vf1,0x0(sp)
    I_SQC2(c, 2, 29, 16);  // 00352214 sqc2 vf2,0x10(sp)
    I_SQC2(c, 3, 29, 32);  // 00352218 sqc2 vf3,0x20(sp)
    I_SQC2(c, 4, 29, 48);  // 0035221c sqc2 vf4,0x30(sp)
    I_SQ(c, 0, 29, 64);  // 00352220 sq zero,0x40(sp)
    I_ADDI(c, 29, 29, 80);  // 00352224 addi sp,sp,0x50
    I_ANDI(c, 1, 29, 0x600u);  // 00352228 andi at,sp,0x600
    I_ADDI(c, 2, 0, 1536);  // 0035222c addi v0,zero,0x600
    br = B_NE(c, 1, 2);  // 00352230 bne at,v0,0x00352160 /00352234 addi s8,s8,0x50
    I_ADDI(c, 30, 30, 80);
    if (br) { goto L_00352160; }
    I_ANDI(c, 1, 29, 0x7ffu);  // 00352238 andi at,sp,0x7ff
    I_LUI(c, 4, 0x1000u);  // 0035223c lui a0,0x1000
    I_ORI(c, 4, 4, 0xd000u);  // 00352240 ori a0,a0,0xd000
    I_SUB(c, 2, 29, 1);  // 00352244 sub v0,sp,at
L_00352248:;
    I_LW(c, 3, 4, 0);  // 00352248 lw v1,0x0(a0)
    I_ANDI(c, 3, 3, 0x100u);  // 0035224c andi v1,v1,0x100
    ;  // 00352250 nop 
    ;  // 00352254 nop 
    ;  // 00352258 nop 
    br = B_NE(c, 3, 0);  // 0035225c bne v1,zero,0x00352248 /00352260 nop
    ;
    if (br) { goto L_00352248; }
    I_SW(c, 2, 4, 128);  // 00352264 sw v0,0x80(a0)
    I_SUB(c, 2, 30, 1);  // 00352268 sub v0,s8,at
    I_SW(c, 2, 4, 16);  // 0035226c sw v0,0x10(a0)
    I_SRL(c, 2, 1, 4);  // 00352270 srl v0,at,0x4
    I_SW(c, 2, 4, 32);  // 00352274 sw v0,0x20(a0)
    I_ORI(c, 2, 0, 0x100u);  // 00352278 ori v0,zero,0x100
    I_SW(c, 2, 4, 0);  // 0035227c sw v0,0x0(a0)
    I_SUB(c, 29, 29, 1);  // 00352280 sub sp,sp,at
    I_XORI(c, 29, 29, 0x800u);  // 00352284 j 0x00352160 /00352288 xori sp,sp,0x800
    goto L_00352160;
L_0035228c:;
    I_LHU(c, 22, 17, -2);  // 0035228c lhu s6,-0x2(s1)
    ;  // 00352290 nop 
    I_LW(c, 7, 31, 16252);  // 00352294 lw a3,0x3f7c(ra)
    I_LW(c, 8, 31, 16256);  // 00352298 lw t0,0x3f80(ra)
    I_LW(c, 9, 31, 16260);  // 0035229c lw t1,0x3f84(ra)
    ;  // 003522a0 nop 
L_003522a4:;
    I_LW(c, 1, 20, 0);  // 003522a4 lw at,0x0(s4)
    ;  // 003522a8 nop 
    I_LW(c, 2, 20, 4);  // 003522ac lw v0,0x4(s4)
    I_ADDI(c, 20, 20, 8);  // 003522b0 addi s4,s4,0x8
    I_SQ(c, 10, 29, 0);  // 003522b4 sq t2,0x0(sp)
    ;  // 003522b8 nop 
    I_SW(c, 1, 29, 4);  // 003522bc sw at,0x4(sp)
    I_SRL(c, 2, 2, 4);  // 003522c0 srl v0,v0,0x4
    I_SH(c, 2, 29, 0);  // 003522c4 sh v0,0x0(sp)
    I_ADDI(c, 30, 30, 16);  // 003522c8 addi s8,s8,0x10
    I_SH(c, 7, 29, 8);  // 003522cc sh a3,0x8(sp)
    I_ADDI(c, 29, 29, 16);  // 003522d0 addi sp,sp,0x10
    I_SQ(c, 11, 29, 0);  // 003522d4 sq t3,0x0(sp)
    I_ADDI(c, 30, 30, 16);  // 003522d8 addi s8,s8,0x10
    I_SH(c, 9, 29, 12);  // 003522dc sh t1,0xc(sp)
    I_ADDI(c, 29, 29, 16);  // 003522e0 addi sp,sp,0x10
    I_ADDI(c, 23, 22, 0);  // 003522e4 addi s7,s6,0x0
    I_ADDI(c, 6, 24, 0);  // 003522e8 addi a2,t8,0x0
L_003522ec:;
    I_ADDI(c, 1, 0, 5);  // 003522ec addi at,zero,0x5
    I_ADDI(c, 5, 8, 1);  // 003522f0 addi a1,t0,0x1
    br = B_EQ(c, 23, 0);  // 003522f4 beq s7,zero,0x003523e8 /003522f8 pminw a0,s7,at
    I_PMINW(c, 4, 23, 1);
    if (br) { goto L_003523e8; }
    I_SQ(c, 12, 29, 0);  // 003522fc sq t4,0x0(sp)
    I_SUB(c, 23, 23, 4);  // 00352300 sub s7,s7,a0
    I_SH(c, 8, 29, 8);  // 00352304 sh t0,0x8(sp)
    I_ADDI(c, 30, 30, 16);  // 00352308 addi s8,s8,0x10
    I_SW(c, 4, 29, 12);  // 0035230c sw a0,0xc(sp)
    I_ADDI(c, 29, 29, 16);  // 00352310 addi sp,sp,0x10
L_00352314:;
    I_LW(c, 1, 6, 0);  // 00352314 lw at,0x0(a2)
    I_ADDI(c, 6, 6, 4);  // 00352318 addi a2,a2,0x4
    I_SQ(c, 13, 29, 0);  // 0035231c sq t5,0x0(sp)
    I_ADDI(c, 4, 4, -1);  // 00352320 addi a0,a0,-0x1
    I_SLL(c, 2, 1, 13);  // 00352324 sll v0,at,0xd
    I_SRL(c, 1, 1, 19);  // 00352328 srl at,at,0x13
    I_SH(c, 5, 29, 12);  // 0035232c sh a1,0xc(sp)
    I_SRL(c, 2, 2, 9);  // 00352330 srl v0,v0,0x9
    I_SW(c, 2, 29, 4);  // 00352334 sw v0,0x4(sp)
    I_ADDI(c, 3, 5, 4);  // 00352338 addi v1,a1,0x4
    I_DSLL32(c, 2, 1, 6);  // 0035233c dsll32 v0,at,0x6
    I_DSLL32(c, 1, 1, 5);  // 00352340 dsll32 at,at,0x5
    I_DADD(c, 1, 1, 2);  // 00352344 dadd at,at,v0
    I_ADDI(c, 5, 5, 28);  // 00352348 addi a1,a1,0x1c
    I_SQ(c, 15, 29, 16);  // 0035234c sq t7,0x10(sp)
    I_DADD(c, 1, 1, 15);  // 00352350 dadd at,at,t7
    I_ORI(c, 3, 3, 0x4000u);  // 00352354 ori v1,v1,0x4000
    I_SD(c, 1, 29, 16);  // 00352358 sd at,0x10(sp)
    I_SH(c, 3, 29, 28);  // 0035235c sh v1,0x1c(sp)
    I_ADDI(c, 30, 30, 32);  // 00352360 addi s8,s8,0x20
    br = B_NE(c, 4, 0);  // 00352364 bne a0,zero,0x00352314 /00352368 addi sp,sp,0x20
    I_ADDI(c, 29, 29, 32);
    if (br) { goto L_00352314; }
    I_SQ(c, 14, 29, 0);  // 0035236c sq t6,0x0(sp)
    I_ADDI(c, 29, 29, 16);  // 00352370 addi sp,sp,0x10
    I_ADDI(c, 1, 0, 617);  // 00352374 addi at,zero,0x269
    I_ADDI(c, 2, 0, 38);  // 00352378 addi v0,zero,0x26
    I_SUB(c, 8, 1, 8);  // 0035237c sub t0,at,t0
    I_SUB(c, 9, 2, 9);  // 00352380 sub t1,v0,t1
    I_ANDI(c, 1, 29, 0x600u);  // 00352384 andi at,sp,0x600
    I_ADDI(c, 2, 0, 1536);  // 00352388 addi v0,zero,0x600
    br = B_NE(c, 1, 2);  // 0035238c bne at,v0,0x003522ec /00352390 addi s8,s8,0x10
    I_ADDI(c, 30, 30, 16);
    if (br) { goto L_003522ec; }
    I_ANDI(c, 1, 29, 0x7ffu);  // 00352394 andi at,sp,0x7ff
    I_LUI(c, 4, 0x1000u);  // 00352398 lui a0,0x1000
    I_ORI(c, 4, 4, 0xd000u);  // 0035239c ori a0,a0,0xd000
    I_SUB(c, 2, 29, 1);  // 003523a0 sub v0,sp,at
L_003523a4:;
    I_LW(c, 3, 4, 0);  // 003523a4 lw v1,0x0(a0)
    I_ANDI(c, 3, 3, 0x100u);  // 003523a8 andi v1,v1,0x100
    ;  // 003523ac nop 
    ;  // 003523b0 nop 
    ;  // 003523b4 nop 
    br = B_NE(c, 3, 0);  // 003523b8 bne v1,zero,0x003523a4 /003523bc nop
    ;
    if (br) { goto L_003523a4; }
    I_SW(c, 2, 4, 128);  // 003523c0 sw v0,0x80(a0)
    I_SUB(c, 2, 30, 1);  // 003523c4 sub v0,s8,at
    I_SW(c, 2, 4, 16);  // 003523c8 sw v0,0x10(a0)
    I_SRL(c, 2, 1, 4);  // 003523cc srl v0,at,0x4
    I_SW(c, 2, 4, 32);  // 003523d0 sw v0,0x20(a0)
    I_ORI(c, 2, 0, 0x100u);  // 003523d4 ori v0,zero,0x100
    I_SW(c, 2, 4, 0);  // 003523d8 sw v0,0x0(a0)
    I_SUB(c, 29, 29, 1);  // 003523dc sub sp,sp,at
    I_XORI(c, 29, 29, 0x800u);  // 003523e0 j 0x003522ec /003523e4 xori sp,sp,0x800
    goto L_003522ec;
L_003523e8:;
    I_ADDI(c, 1, 0, 122);  // 003523e8 addi at,zero,0x7a
    ;  // 003523ec nop 
    br = B_NE(c, 20, 21);  // 003523f0 bne s4,s5,0x003522a4 /003523f4 sub a3,at,a3
    I_SUB(c, 7, 1, 7);
    if (br) { goto L_003522a4; }
    I_SW(c, 7, 31, 16252);  // 003523f8 sw a3,0x3f7c(ra)
    I_SW(c, 8, 31, 16256);  // 003523fc sw t0,0x3f80(ra)
    I_SW(c, 9, 31, 16260);  // 00352400 j 0x003520e4 /00352404 sw t1,0x3f84(ra)
    goto L_003520e4;
L_00352408:;
    I_SQ(c, 0, 29, 0);  // 00352408 sq zero,0x0(sp)
    I_LUI(c, 1, 0x1000u);  // 0035240c lui at,0x1000
    I_SW(c, 1, 29, 0);  // 00352410 sw at,0x0(sp)
    I_LUI(c, 1, 0x1300u);  // 00352414 lui at,0x1300
    I_SW(c, 1, 29, 8);  // 00352418 sw at,0x8(sp)
    I_ADDI(c, 29, 29, 16);  // 0035241c addi sp,sp,0x10
    I_ADDI(c, 30, 30, 16);  // 00352420 addi s8,s8,0x10
    ;  // 00352424 nop 
L_00352428:;
    I_ANDI(c, 1, 29, 0x7ffu);  // 00352428 andi at,sp,0x7ff
    I_LUI(c, 4, 0x1000u);  // 0035242c lui a0,0x1000
    I_ORI(c, 4, 4, 0xd000u);  // 00352430 ori a0,a0,0xd000
    I_SUB(c, 2, 29, 1);  // 00352434 sub v0,sp,at
L_00352438:;
    I_LW(c, 3, 4, 0);  // 00352438 lw v1,0x0(a0)
    I_ANDI(c, 3, 3, 0x100u);  // 0035243c andi v1,v1,0x100
    ;  // 00352440 nop 
    ;  // 00352444 nop 
    ;  // 00352448 nop 
    br = B_NE(c, 3, 0);  // 0035244c bne v1,zero,0x00352438 /00352450 nop
    ;
    if (br) { goto L_00352438; }
    br = B_EQ(c, 1, 0);  // 00352454 beq at,zero,0x003524b0 /00352458 nop
    ;
    if (br) { goto L_003524b0; }
    I_SW(c, 2, 4, 128);  // 0035245c sw v0,0x80(a0)
    I_SUB(c, 2, 30, 1);  // 00352460 sub v0,s8,at
    I_SW(c, 2, 4, 16);  // 00352464 sw v0,0x10(a0)
    I_SRL(c, 2, 1, 4);  // 00352468 srl v0,at,0x4
    I_SW(c, 2, 4, 32);  // 0035246c sw v0,0x20(a0)
    I_ORI(c, 2, 0, 0x100u);  // 00352470 ori v0,zero,0x100
    I_SW(c, 2, 4, 0);  // 00352474 sw v0,0x0(a0)
    ;  // 00352478 nop 
L_0035247c:;
    I_LW(c, 3, 4, 0);  // 0035247c lw v1,0x0(a0)
    I_ANDI(c, 3, 3, 0x100u);  // 00352480 andi v1,v1,0x100
    br = B_EQ(c, 3, 0);  // 00352484 beq v1,zero,0x003524b0 /00352488 addi v1,zero,0x10
    I_ADDI(c, 3, 0, 16);
    if (br) { goto L_003524b0; }
L_0035248c:;
    ;  // 0035248c nop 
    I_ADDI(c, 3, 3, -1);  // 00352490 addi v1,v1,-0x1
    ;  // 00352494 nop 
    ;  // 00352498 nop 
    ;  // 0035249c nop 
    br = B_NE(c, 3, 0);  // 003524a0 bne v1,zero,0x0035248c /003524a4 nop
    ;
    if (br) { goto L_0035248c; }
    ;  // 003524a8 j 0x0035247c /003524ac nop
    goto L_0035247c;
L_003524b0:;
    I_LW(c, 1, 31, 16268);  // 003524b0 lw at,0x3f8c(ra)
    I_ADDI(c, 2, 0, -1);  // 003524b4 addi v0,zero,-0x1
    I_SH(c, 2, 1, 0);  // 003524b8 sh v0,0x0(at)
    ;  // 003524bc nop 
    I_LW(c, 2, 31, 16224);  // 003524c0 lw v0,0x3f60(ra)
    I_ADDI(c, 1, 31, 12288);  // 003524c4 addi at,ra,0x3000
    I_SLL(c, 2, 2, 2);  // 003524c8 sll v0,v0,0x2
    I_ADD(c, 2, 1, 2);  // 003524cc add v0,at,v0
L_003524d0:;
    br = B_EQ(c, 1, 2);  // 003524d0 beq at,v0,0x00352514 /003524d4 lw v1,0x0(at)
    I_LW(c, 3, 1, 0);
    if (br) { goto L_00352514; }
    I_ADDI(c, 1, 1, 4);  // 003524d8 addi at,at,0x4
    ;  // 003524dc nop 
    ;  // 003524e0 nop 
    br = B_EQ(c, 3, 0);  // 003524e4 beq v1,zero,0x003524d0 /003524e8 srl a0,v1,0x10
    I_SRL(c, 4, 3, 16);
    if (br) { goto L_003524d0; }
    I_ANDI(c, 4, 4, 0xfff0u);  // 003524ec andi a0,a0,0xfff0
    shrub_block_bytes(c);  // (host: the same, not cut to 16 bits)
    I_SLL(c, 3, 3, 12);  // 003524f0 sll v1,v1,0xc
    I_SRL(c, 3, 3, 8);  // 003524f4 srl v1,v1,0x8
    I_LUI(c, 5, 0x2000u);  // 003524f8 lui a1,0x2000
    I_SQ(c, 0, 3, -16);  // 003524fc sq zero,-0x10(v1)
    I_ADD(c, 4, 3, 4);  // 00352500 add a0,v1,a0
    I_SW(c, 5, 3, -16);  // 00352504 sw a1,-0x10(v1)
    ;  // 00352508 nop 
    I_SW(c, 4, 3, -12);  // 0035250c j 0x003524d0 /00352510 sw a0,-0xc(v1)
    goto L_003524d0;
L_00352514:;
    I_LW(c, 1, 31, 16272);  // 00352514 lw at,0x3f90(ra)
    I_LW(c, 2, 31, 16276);  // 00352518 lw v0,0x3f94(ra)
    I_LW(c, 3, 31, 16280);  // 0035251c lw v1,0x3f98(ra)
    I_LUI(c, 4, 0x2000u);  // 00352520 lui a0,0x2000
    I_SW(c, 4, 1, 0);  // 00352524 sw a0,0x0(at)
    I_SW(c, 4, 2, 0);  // 00352528 sw a0,0x0(v0)
    I_SW(c, 4, 3, 0);  // 0035252c sw a0,0x0(v1)
    I_ADDI(c, 4, 2, 16);  // 00352530 addi a0,v0,0x10
    I_SW(c, 4, 1, 4);  // 00352534 sw a0,0x4(at)
    I_ADDI(c, 4, 3, 16);  // 00352538 addi a0,v1,0x10
    I_SW(c, 4, 2, 4);  // 0035253c sw a0,0x4(v0)
    I_ADDI(c, 4, 1, 16);  // 00352540 addi a0,at,0x10
    I_SW(c, 4, 3, 4);  // 00352544 sw a0,0x4(v1)
    ;  // 00352548 nop 
    I_SW(c, 30, 28, static_cast<int32_t>(G.packet_cursor - t.gp));  // 0035254c sw s8,0x3cd8(gp)
    ;  // 00352550 nop 
    I_LUI(c, 1, 0x7000u);  // 00352554 lui at,0x7000
    I_LD(c, 31, 1, 16376);  // 00352558 ld ra,0x3ff8(at)
    I_LD(c, 30, 1, 16368);  // 0035255c ld s8,0x3ff0(at)
    I_LD(c, 29, 1, 16360);  // 00352560 ld sp,0x3fe8(at)
    I_LD(c, 23, 1, 16352);  // 00352564 ld s7,0x3fe0(at)
    I_LD(c, 22, 1, 16344);  // 00352568 ld s6,0x3fd8(at)
    I_LD(c, 21, 1, 16336);  // 0035256c ld s5,0x3fd0(at)
    I_LD(c, 20, 1, 16328);  // 00352570 ld s4,0x3fc8(at)
    I_LD(c, 19, 1, 16320);  // 00352574 ld s3,0x3fc0(at)
    I_LD(c, 18, 1, 16312);  // 00352578 ld s2,0x3fb8(at)
    I_LD(c, 17, 1, 16304);  // 0035257c ld s1,0x3fb0(at)
    I_LD(c, 16, 1, 16296);  // 00352580 ld s0,0x3fa8(at)
    ;  // 00352584 jr ra /00352588 nop
    return;
    // (not reached: the last block jumps back or returns)
}

// The textures' upload packets (rac1's 0x288658): per visible class its textures flagged (scratchpad 0x3600), then for
// each flagged texture the GS packet into the frame's chain and its two halfwords in shrub_tex_table; the end routine's
// queue (shrub_end_queue). a0 the first free GS word; v0 the next (in 256-word blocks).
// orig: L1:0x00352590 (L22 0x35fb48, front 0x2e2988)
void world_shrub_texture_packets(Ctx& c) {
    const ImageTable& t = image_row("world_shrub_texture_packets");
    const ImageTable::Globals& G = t.g;
    (void)G;
    bool br = false; (void)br;
    I_LUI(c, 1, 0x7000u);  // 00352590 lui at,0x7000
    c.set32(14, static_cast<int32_t>(hi(G.shrub_class_dist)));  // 00352594 lui t6,0x22
    I_ADDIU(c, 14, 14, lo(G.shrub_class_dist));  // 00352598 addiu t6,t6,0xaa0
    I_ADDI(c, 15, 1, 12544);  // 0035259c addi t7,at,0x3100
    I_ADDI(c, 13, 1, 13824);  // 003525a0 addi t5,at,0x3600
    c.set32(12, static_cast<int32_t>(hi(G.shrub_end_queue)));  // 003525a4 lui t4,0x22
    I_ADDIU(c, 12, 12, lo(G.shrub_end_queue));  // 003525a8 addiu t4,t4,0xba0
    ;  // 003525ac nop 
    I_LW(c, 10, 28, static_cast<int32_t>(G.shrub_class_n - t.gp));  // 003525b0 lw t2,0x3ac0(gp)
    c.set32(11, static_cast<int32_t>(hi(G.shrub_class_tex)));  // 003525b4 lui t3,0x22
    I_ADDIU(c, 11, 11, lo(G.shrub_class_tex));  // 003525b8 addiu t3,t3,0x10a0
    I_ADDI(c, 9, 0, 0);  // 003525bc addi t1,zero,0x0
    I_LW(c, 24, 28, static_cast<int32_t>(G.packet_cursor - t.gp));  // 003525c0 lw t8,0x3cd8(gp)
    I_SRL(c, 25, 4, 8);  // 003525c4 srl t9,a0,0x8
    I_LUI(c, 8, 0x7fffu);  // 003525c8 lui t0,0x7fff
    I_ORI(c, 8, 8, 0xffffu);  // 003525cc ori t0,t0,0xffff
    I_ADDI(c, 1, 13, 0);  // 003525d0 addi at,t5,0x0
    I_ADDI(c, 2, 13, 256);  // 003525d4 addi v0,t5,0x100
L_003525d8:;
    I_SQ(c, 0, 1, 0);  // 003525d8 sq zero,0x0(at)
    I_ADDI(c, 1, 1, 32);  // 003525dc addi at,at,0x20
    ;  // 003525e0 nop 
    ;  // 003525e4 nop 
    ;  // 003525e8 nop 
    br = B_NE(c, 1, 2);  // 003525ec bne at,v0,0x003525d8 /003525f0 sq zero,-0x10(at)
    I_SQ(c, 0, 1, -16);
    if (br) { goto L_003525d8; }
L_003525f4:;
    br = B_EQ(c, 9, 10);  // 003525f4 beq t1,t2,0x0035266c /003525f8 addi t1,t1,0x1
    I_ADDI(c, 9, 9, 1);
    if (br) { goto L_0035266c; }
    I_LW(c, 1, 15, 0);  // 003525fc lw at,0x0(t7)
    I_ADDI(c, 15, 15, 4);  // 00352600 addi t7,t7,0x4
    I_LW(c, 2, 14, 0);  // 00352604 lw v0,0x0(t6)
    I_ADDI(c, 14, 14, 4);  // 00352608 addi t6,t6,0x4
    br = B_EQ(c, 1, 8);  // 0035260c beq at,t0,0x003525f4 /00352610 addi t3,t3,0x10
    I_ADDI(c, 11, 11, 16);
    if (br) { goto L_003525f4; }
    I_SLL(c, 3, 2, 1);  // 00352614 sll v1,v0,0x1
    I_ADDI(c, 4, 9, -1);  // 00352618 addi a0,t1,-0x1
    I_SUB(c, 3, 3, 1);  // 0035261c sub v1,v1,at
    I_SW(c, 4, 12, 0);  // 00352620 sw a0,0x0(t4)
    br = B_LEZ(c, 3);  // 00352624 blez v1,0x003525f4 /00352628 sub v1,v0,at
    I_SUB(c, 3, 2, 1);
    if (br) { goto L_003525f4; }
    br = B_LEZ(c, 3);  // 0035262c blez v1,0x0035263c /00352630 addi v1,zero,0x1
    I_ADDI(c, 3, 0, 1);
    if (br) { goto L_0035263c; }
    I_ADDI(c, 3, 0, 3);  // 00352634 addi v1,zero,0x3
    ;  // 00352638 nop 
L_0035263c:;
    I_ADDI(c, 12, 12, 4);  // 0035263c addi t4,t4,0x4
    ;  // 00352640 nop 
    I_ADDI(c, 1, 11, -16);  // 00352644 addi at,t3,-0x10
    I_ADDI(c, 2, 0, 255);  // 00352648 addi v0,zero,0xff
L_0035264c:;
    I_LBU(c, 4, 1, 0);  // 0035264c lbu a0,0x0(at)
    I_ADDI(c, 1, 1, 1);  // 00352650 addi at,at,0x1
    br = B_EQ(c, 4, 2);  // 00352654 beq a0,v0,0x003525f4 /00352658 add a0,a0,t5
    I_ADD(c, 4, 4, 13);
    if (br) { goto L_003525f4; }
    I_LBU(c, 5, 4, 0);  // 0035265c lbu a1,0x0(a0)
    I_OR(c, 5, 5, 3);  // 00352660 or a1,a1,v1
    I_SB(c, 5, 4, 0);  // 00352664 j 0x0035264c /00352668 sb a1,0x0(a0)
    goto L_0035264c;
L_0035266c:;
    I_ADDI(c, 1, 0, -1);  // 0035266c addi at,zero,-0x1
    I_SW(c, 1, 12, 0);  // 00352670 sw at,0x0(t4)
    I_LQ(c, 11, 28, static_cast<int32_t>(G.tex_tmpl - t.gp));  // 00352674 lq t3,-0x25e0(gp)
    I_LQ(c, 12, 28, static_cast<int32_t>((G.tex_tmpl + 0x10) - t.gp));  // 00352678 lq t4,-0x25d0(gp)
    I_LQ(c, 13, 28, static_cast<int32_t>((G.tex_tmpl + 0x20) - t.gp));  // 0035267c lq t5,-0x25c0(gp)
    I_LQ(c, 14, 28, static_cast<int32_t>((G.tex_tmpl + 0x30) - t.gp));  // 00352680 lq t6,-0x25b0(gp)
    I_LQ(c, 15, 28, static_cast<int32_t>((G.tex_tmpl + 0x40) - t.gp));  // 00352684 lq t7,-0x25a0(gp)
    c.set32(10, static_cast<int32_t>(hi(G.shrub_tex_table)));  // 00352688 lui t2,0x22
    I_ADDIU(c, 10, 10, lo(G.shrub_tex_table));  // 0035268c addiu t2,t2,0x6a0
    c.set32(7, static_cast<int32_t>(hi(G.shrub_tex_info)));  // 00352690 lui a3,0x22
    I_ADDIU(c, 7, 7, lo(G.shrub_tex_info));  // 00352694 addiu a3,a3,0x2a0
    ;  // 00352698 nop 
    I_LUI(c, 8, 0x7000u);  // 0035269c lui t0,0x7000
    I_LW(c, 9, 28, static_cast<int32_t>(G.shrub_tex_n - t.gp));  // 003526a0 lw t1,0x3ae0(gp)
    I_ADDI(c, 8, 8, 13824);  // 003526a4 addi t0,t0,0x3600
    I_ADD(c, 9, 9, 8);  // 003526a8 add t1,t1,t0
L_003526ac:;
    br = B_EQ(c, 8, 9);  // 003526ac beq t0,t1,0x0035282c /003526b0 lbu at,0x0(t0)
    I_LBU(c, 1, 8, 0);
    if (br) { goto L_0035282c; }
    I_ADDI(c, 8, 8, 1);  // 003526b4 addi t0,t0,0x1
    I_LW(c, 4, 7, 0);  // 003526b8 lw a0,0x0(a3)
    I_ADDI(c, 7, 7, 4);  // 003526bc addi a3,a3,0x4
    I_SW(c, 0, 10, 0);  // 003526c0 sw zero,0x0(t2)
    br = B_EQ(c, 1, 0);  // 003526c4 beq at,zero,0x003526ac /003526c8 addi t2,t2,0x4
    I_ADDI(c, 10, 10, 4);
    if (br) { goto L_003526ac; }
    I_ANDI(c, 2, 1, 0x2u);  // 003526cc andi v0,at,0x2
    ;  // 003526d0 nop 
    I_SRL(c, 3, 4, 28);  // 003526d4 srl v1,a0,0x1c
    I_SLL(c, 4, 4, 4);  // 003526d8 sll a0,a0,0x4
    br = B_EQ(c, 2, 0);  // 003526dc beq v0,zero,0x0035277c /003526e0 srl a0,a0,0x4
    I_SRL(c, 4, 4, 4);
    if (br) { goto L_0035277c; }
    I_SQ(c, 11, 24, 0);  // 003526e4 sq t3,0x0(t8)
    I_SQ(c, 12, 24, 16);  // 003526e8 sq t4,0x10(t8)
    I_SQ(c, 13, 24, 32);  // 003526ec sq t5,0x20(t8)
    I_SQ(c, 14, 24, 48);  // 003526f0 sq t6,0x30(t8)
    I_SQ(c, 0, 24, 64);  // 003526f4 sq zero,0x40(t8)
    I_ADDI(c, 1, 0, 83);  // 003526f8 addi at,zero,0x53
    I_SQ(c, 15, 24, 80);  // 003526fc sq t7,0x50(t8)
    I_SW(c, 1, 24, 72);  // 00352700 sw at,0x48(t8)
    I_SH(c, 25, 24, 36);  // 00352704 sh t9,0x24(t8)
    I_ADDI(c, 2, 3, -6);  // 00352708 addi v0,v1,-0x6
    br = B_LEZ(c, 2);  // 0035270c blez v0,0x0035271c /00352710 addi at,zero,0x1
    I_ADDI(c, 1, 0, 1);
    if (br) { goto L_0035271c; }
    I_SLLV(c, 2, 1, 2);  // 00352714 sllv v0,at,v0
    I_SB(c, 2, 24, 38);  // 00352718 sb v0,0x26(t8)
L_0035271c:;
    I_SLLV(c, 1, 1, 3);  // 0035271c sllv at,at,v1
    I_ADDI(c, 2, 0, 1);  // 00352720 addi v0,zero,0x1
    I_SW(c, 1, 24, 48);  // 00352724 sw at,0x30(t8)
    I_SLLV(c, 2, 2, 3);  // 00352728 sllv v0,v0,v1
    I_SW(c, 1, 24, 52);  // 0035272c sw at,0x34(t8)
    I_SLLV(c, 2, 2, 3);  // 00352730 sllv v0,v0,v1
    I_ORI(c, 1, 0, 0x8000u);  // 00352734 ori at,zero,0x8000
    I_SRL(c, 2, 2, 4);  // 00352738 srl v0,v0,0x4
    I_ADD(c, 1, 1, 2);  // 0035273c add at,at,v0
    I_SW(c, 1, 24, 80);  // 00352740 sw at,0x50(t8)
    I_LUI(c, 1, 0x3000u);  // 00352744 lui at,0x3000
    I_SQ(c, 0, 24, 96);  // 00352748 sq zero,0x60(t8)
    I_ADD(c, 1, 1, 2);  // 0035274c add at,at,v0
    I_SW(c, 4, 24, 100);  // 00352750 sw a0,0x64(t8)
    I_SW(c, 1, 24, 96);  // 00352754 sw at,0x60(t8)
    I_LUI(c, 1, 0x5000u);  // 00352758 lui at,0x5000
    I_ADD(c, 1, 1, 2);  // 0035275c add at,at,v0
    I_SRL(c, 2, 2, 4);  // 00352760 srl v0,v0,0x4
    I_SH(c, 25, 10, -4);  // 00352764 sh t9,-0x4(t2)
    I_ADD(c, 25, 25, 2);  // 00352768 add t9,t9,v0
    I_SW(c, 1, 24, 108);  // 0035276c sw at,0x6c(t8)
    I_ADDI(c, 2, 25, -16379);  // 00352770 addi v0,t9,-0x3ffb
    br = B_GTZ(c, 2);  // 00352774 bgtz v0,0x00352824 /00352778 addi t8,t8,0x70
    I_ADDI(c, 24, 24, 112);
    if (br) { goto L_00352824; }
L_0035277c:;
    I_SQ(c, 11, 24, 0);  // 0035277c sq t3,0x0(t8)
    I_SQ(c, 12, 24, 16);  // 00352780 sq t4,0x10(t8)
    I_SQ(c, 13, 24, 32);  // 00352784 sq t5,0x20(t8)
    I_SQ(c, 14, 24, 48);  // 00352788 sq t6,0x30(t8)
    I_SQ(c, 0, 24, 64);  // 0035278c sq zero,0x40(t8)
    I_ADDI(c, 1, 0, 83);  // 00352790 addi at,zero,0x53
    I_SQ(c, 15, 24, 80);  // 00352794 sq t7,0x50(t8)
    I_ADDI(c, 3, 3, -1);  // 00352798 addi v1,v1,-0x1
    I_SW(c, 1, 24, 72);  // 0035279c sw at,0x48(t8)
    ;  // 003527a0 nop 
    I_SH(c, 25, 24, 36);  // 003527a4 sh t9,0x24(t8)
    I_ADDI(c, 2, 3, -6);  // 003527a8 addi v0,v1,-0x6
    br = B_LEZ(c, 2);  // 003527ac blez v0,0x003527bc /003527b0 addi at,zero,0x1
    I_ADDI(c, 1, 0, 1);
    if (br) { goto L_003527bc; }
    I_SLLV(c, 2, 1, 2);  // 003527b4 sllv v0,at,v0
    I_SB(c, 2, 24, 38);  // 003527b8 sb v0,0x26(t8)
L_003527bc:;
    I_SLLV(c, 1, 1, 3);  // 003527bc sllv at,at,v1
    I_ADDI(c, 2, 0, 1);  // 003527c0 addi v0,zero,0x1
    I_SW(c, 1, 24, 48);  // 003527c4 sw at,0x30(t8)
    I_SLLV(c, 2, 2, 3);  // 003527c8 sllv v0,v0,v1
    I_SW(c, 1, 24, 52);  // 003527cc sw at,0x34(t8)
    I_SLLV(c, 2, 2, 3);  // 003527d0 sllv v0,v0,v1
    I_SLL(c, 1, 2, 2);  // 003527d4 sll at,v0,0x2
    I_SRL(c, 2, 2, 4);  // 003527d8 srl v0,v0,0x4
    I_ADD(c, 4, 4, 1);  // 003527dc add a0,a0,at
    I_ORI(c, 1, 0, 0x8000u);  // 003527e0 ori at,zero,0x8000
    I_ADD(c, 1, 1, 2);  // 003527e4 add at,at,v0
    I_SW(c, 1, 24, 80);  // 003527e8 sw at,0x50(t8)
    I_LUI(c, 1, 0x3000u);  // 003527ec lui at,0x3000
    I_SQ(c, 0, 24, 96);  // 003527f0 sq zero,0x60(t8)
    I_ADD(c, 1, 1, 2);  // 003527f4 add at,at,v0
    I_SW(c, 4, 24, 100);  // 003527f8 sw a0,0x64(t8)
    I_SW(c, 1, 24, 96);  // 003527fc sw at,0x60(t8)
    I_LUI(c, 1, 0x5000u);  // 00352800 lui at,0x5000
    I_ADD(c, 1, 1, 2);  // 00352804 add at,at,v0
    I_SRL(c, 2, 2, 4);  // 00352808 srl v0,v0,0x4
    I_SH(c, 25, 10, -2);  // 0035280c sh t9,-0x2(t2)
    I_ADD(c, 25, 25, 2);  // 00352810 add t9,t9,v0
    I_SW(c, 1, 24, 108);  // 00352814 sw at,0x6c(t8)
    I_ADDI(c, 2, 25, -16379);  // 00352818 addi v0,t9,-0x3ffb
    br = B_LEZ(c, 2);  // 0035281c blez v0,0x003526ac /00352820 addi t8,t8,0x70
    I_ADDI(c, 24, 24, 112);
    if (br) { goto L_003526ac; }
L_00352824:;
    I_ADDI(c, 24, 24, -112);  // 00352824 addi t8,t8,-0x70
    ;  // 00352828 nop 
L_0035282c:;
    I_SW(c, 24, 28, static_cast<int32_t>(G.packet_cursor - t.gp));  // 0035282c sw t8,0x3cd8(gp)
    ;  // 00352830 nop 
    I_SLL(c, 2, 25, 8);  // 00352834 jr ra /00352838 sll v0,t9,0x8
    return;
    // (not reached: the last block jumps back or returns)
}

// The lighting (rac1's world_shrub_lighting 0x288908, render_frame's call after the shrubs' DMA): for each instance of
// the list (a0, halfwords ended by 0xffff: the scratchpad's list copied to shrub_lights), its colours from the light
// block and its bounds.
// orig: L1:0x00352840 (L22 0x35fdf8, front 0x2e2c38)
void world_shrub_lighting(Ctx& c) {
    const ImageTable& t = image_row("world_shrub_lighting");
    const ImageTable::Globals& G = t.g;
    (void)G;
    bool br = false; (void)br;
    I_LUI(c, 1, 0x7000u);  // 00352840 lui at,0x7000
    I_SD(c, 30, 1, 16376);  // 00352844 sd s8,0x3ff8(at)
    I_SD(c, 16, 1, 16368);  // 00352848 sd s0,0x3ff0(at)
    I_SD(c, 17, 1, 16360);  // 0035284c sd s1,0x3fe8(at)
    I_SD(c, 18, 1, 16352);  // 00352850 sd s2,0x3fe0(at)
    I_LW(c, 10, 28, static_cast<int32_t>(G.shrub_bounds - t.gp));  // 00352854 lw t2,0x3ac8(gp)
    I_LUI(c, 30, 0x7000u);  // 00352858 lui s8,0x7000
    I_LW(c, 11, 28, static_cast<int32_t>(G.shrub_inst - t.gp));  // 0035285c lw t3,0x3ad0(gp)
    I_ORI(c, 16, 0, 0xffffu);  // 00352860 ori s0,zero,0xffff
    I_LW(c, 12, 28, static_cast<int32_t>(G.shrub_colours - t.gp));  // 00352864 lw t4,0x3ad4(gp)
    c.set32(13, static_cast<int32_t>(hi(G.shrub_classes)));  // 00352868 lui t5,0x22
    I_ADDIU(c, 13, 13, lo(G.shrub_classes));  // 0035286c addiu t5,t5,-0xee0
    I_LUI(c, 18, 0x4780u);  // 00352870 lui s2,0x4780
    I_PEXTLW(c, 18, 18, 18);  // 00352874 pextlw s2,s2,s2
    I_DADDU(c, 30, 4, 0);  // 00352878 move s8,a0
    I_PEXTLW(c, 18, 18, 18);  // 0035287c pextlw s2,s2,s2
    c.set32(14, static_cast<int32_t>(hi(G.light_block)));  // 00352880 lui t6,0x1c
    I_ADDIU(c, 14, 14, lo(G.light_block));  // 00352884 addiu t6,t6,0x7240
    c.set32(17, static_cast<int32_t>(hi(G.light_block2)));  // 00352888 lui s1,0x1c
    I_ADDIU(c, 17, 17, lo(G.light_block2));  // 0035288c addiu s1,s1,0x7640
    c.set32(1, static_cast<int32_t>(hi(G.light_word)));  // 00352890 lui at,0x1b
    I_ADDIU(c, 1, 1, lo(G.light_word));  // 00352894 addiu at,at,-0x6b80
    I_LQC2(c, 21, 1, 0);  // 00352898 lqc2 vf21,0x0(at)
L_0035289c:;
    I_LHU(c, 6, 30, 0);  // 0035289c lhu a2,0x0(s8)
    I_ADDIU(c, 30, 30, 2);  // 003528a0 addiu s8,s8,0x2
    br = B_EQ(c, 6, 16);  // 003528a4 beq a2,s0,0x00352dd4 /003528a8 nop
    ;
    if (br) { goto L_00352dd4; }
    I_SLL(c, 1, 6, 5);  // 003528ac sll at,a2,0x5
    I_ADDU(c, 7, 10, 1);  // 003528b0 addu a3,t2,at
    I_LHU(c, 4, 7, 28);  // 003528b4 lhu a0,0x1c(a3)
    I_ANDI(c, 1, 4, 0xff00u);  // 003528b8 andi at,a0,0xff00
    br = B_EQ(c, 1, 0);  // 003528bc beq at,zero,0x0035297c /003528c0 nop
    ;
    if (br) { goto L_0035297c; }
    I_SRL(c, 1, 4, 4);  // 003528c4 srl at,a0,0x4
    I_ANDI(c, 1, 1, 0xff0u);  // 003528c8 andi at,at,0xff0
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 003528cc qmtc2 at,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[1].u[0])) * (1.0f / 4096.0f)); s.vf[1].u[0] = r0; }  // 003528d0 vitof12.x vf1,vf1
    I_ANDI(c, 1, 4, 0xfu);  // 003528d4 andi at,a0,0xf
    I_SLL(c, 1, 1, 6);  // 003528d8 sll at,at,0x6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vsub(a_, b_)); st4m<8>(s.vf[1], r_); }  // 003528dc vsubx.w vf1,vf0,vf1
    I_ADDU(c, 1, 1, 14);  // 003528e0 addu at,at,t6
    I_LQC2(c, 2, 1, 0);  // 003528e4 lqc2 vf2,0x0(at)
    I_SRL(c, 2, 4, 4);  // 003528e8 srl v0,a0,0x4
    I_LQC2(c, 3, 1, 16);  // 003528ec lqc2 vf3,0x10(at)
    I_ANDI(c, 2, 2, 0xfu);  // 003528f0 andi v0,v0,0xf
    I_LQC2(c, 4, 1, 32);  // 003528f4 lqc2 vf4,0x20(at)
    I_SLL(c, 2, 2, 6);  // 003528f8 sll v0,v0,0x6
    I_LQC2(c, 5, 1, 48);  // 003528fc lqc2 vf5,0x30(at)
    I_ADDU(c, 2, 2, 14);  // 00352900 addu v0,v0,t6
    I_LQC2(c, 6, 2, 0);  // 00352904 lqc2 vf6,0x0(v0)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[2], r_); }  // 00352908 vmulw.xyz vf2,vf2,vf1
    I_LQC2(c, 7, 2, 16);  // 0035290c lqc2 vf7,0x10(v0)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[3], r_); }  // 00352910 vmulw.xyz vf3,vf3,vf1
    I_LQC2(c, 8, 2, 32);  // 00352914 lqc2 vf8,0x20(v0)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[4], r_); }  // 00352918 vmulw.xyz vf4,vf4,vf1
    I_LQC2(c, 9, 2, 48);  // 0035291c lqc2 vf9,0x30(v0)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[5], r_); }  // 00352920 vmulw.xyz vf5,vf5,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[7])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[7], r_); }  // 00352924 vmulx.xyz vf7,vf7,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[9])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[9], r_); }  // 00352928 vmulx.xyz vf9,vf9,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[6], r_); }  // 0035292c vmulx.xyz vf6,vf6,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[8])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[8], r_); }  // 00352930 vmulx.xyz vf8,vf8,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(ld4(s.vf[7])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(a_, b_)); st4m<15>(s.vf[24], r_); }  // 00352934 vadd.xyzw vf24,vf3,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(ld4(s.vf[9])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(a_, b_)); st4m<15>(s.vf[25], r_); }  // 00352938 vadd.xyzw vf25,vf5,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(ld4(s.vf[6])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(a_, b_)); st4m<15>(s.vf[27], r_); }  // 0035293c vadd.xyzw vf27,vf2,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(ld4(s.vf[8])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(a_, b_)); st4m<15>(s.vf[28], r_); }  // 00352940 vadd.xyzw vf28,vf4,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[24])); const I4 b_ = cop4(ld4(s.vf[24])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[1], r_); }  // 00352944 vmul.xyzw vf1,vf24,vf24
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 00352948 vadday.x ACC,vf1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[1], r_); }  // 0035294c vmaddz.x vf1,vf21,vf1
    rc::cop2(c, 0x4a6103beu);  // 00352950 vrsqrt Q,vf0,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[25])); const I4 b_ = cop4(ld4(s.vf[25])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[1], r_); }  // 00352954 vmul.xyzw vf1,vf25,vf25
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 00352958 vadday.x ACC,vf1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[1], r_); }  // 0035295c vmaddz.x vf1,vf21,vf1
    rc::cop2(c, 0x4a0003bfu);  // 00352960 vwaitq 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[24])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[24], r_); }  // 00352964 vmulq.xyz vf24,vf24,Q
    rc::cop2(c, 0x4a6103beu);  // 00352968 vrsqrt Q,vf0,vf1
    rc::cop2(c, 0x4a0003bfu);  // 0035296c vwaitq 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[25])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[25], r_); }  // 00352970 vmulq.xyz vf25,vf25,Q
    ;  // 00352974 b 0x0035299c /00352978 nop
    goto L_0035299c;
L_0035297c:;
    I_ANDI(c, 1, 4, 0xfu);  // 0035297c andi at,a0,0xf
    I_SLL(c, 1, 1, 6);  // 00352980 sll at,at,0x6
    I_ADDU(c, 1, 1, 14);  // 00352984 addu at,at,t6
    I_LQC2(c, 27, 1, 0);  // 00352988 lqc2 vf27,0x0(at)
    I_LQC2(c, 24, 1, 16);  // 0035298c lqc2 vf24,0x10(at)
    I_LQC2(c, 28, 1, 32);  // 00352990 lqc2 vf28,0x20(at)
    I_LQC2(c, 25, 1, 48);  // 00352994 lqc2 vf25,0x30(at)
    ;  // 00352998 nop 
L_0035299c:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[27]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.vf[30], r_); }  // 0035299c vaddw.x vf30,vf0,vf27
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[28]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(a_, b_)); st4m<2>(s.vf[30], r_); }  // 003529a0 vaddw.y vf30,vf0,vf28
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vsub(a_, b_)); st4m<8>(s.vf[27], r_); }  // 003529a4 vsubw.w vf27,vf0,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vsub(a_, b_)); st4m<8>(s.vf[28], r_); }  // 003529a8 vsubw.w vf28,vf0,vf0
    I_LUI(c, 1, 0xfu);  // 003529ac lui at,0xf
    I_ADDI(c, 3, 0, -2);  // 003529b0 addi v1,zero,-0x2
    I_LHU(c, 5, 7, 30);  // 003529b4 lhu a1,0x1e(a3)
    I_OR(c, 5, 5, 1);  // 003529b8 or a1,a1,at
    I_LQC2(c, 10, 7, 0);  // 003529bc lqc2 vf10,0x0(a3)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(ld4(s.vf[0])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vsub(a_, b_)); st4m<15>(s.vf[26], r_); }  // 003529c0 vsub.xyzw vf26,vf0,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(ld4(s.vf[0])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vsub(a_, b_)); st4m<15>(s.vf[29], r_); }  // 003529c4 vsub.xyzw vf29,vf0,vf0
    ;  // 003529c8 nop 
L_003529cc:;
    I_ORI(c, 2, 0, 0xfu);  // 003529cc ori v0,zero,0xf
    I_AND(c, 1, 5, 2);  // 003529d0 and at,a1,v0
    br = B_EQ(c, 1, 2);  // 003529d4 beq at,v0,0x00352a5c /003529d8 sra a1,a1,0x4
    I_SRA(c, 5, 5, 4);
    if (br) { goto L_00352a5c; }
    I_SLL(c, 1, 1, 5);  // 003529dc sll at,at,0x5
    I_ADDU(c, 1, 1, 17);  // 003529e0 addu at,at,s1
    I_LQC2(c, 2, 1, 16);  // 003529e4 lqc2 vf2,0x10(at)
    I_LQC2(c, 1, 1, 0);  // 003529e8 lqc2 vf1,0x0(at)
    rc::cop2(c, 0x4be203bcu);  // 003529ec vdiv Q,vf0w,vf2w
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[10])); const I4 b_ = cop4(ld4(s.vf[2])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(s.vf[2], r_); }  // 003529f0 vsub.xyz vf2,vf10,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(ld4(s.vf[2])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[4], r_); }  // 003529f4 vmul.xyzw vf4,vf2,vf2
    ;  // 003529f8 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 003529fc vadday.x ACC,vf4,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[4], r_); }  // 00352a00 vmaddz.x vf4,vf21,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vmul(a_, b_)); st4m<8>(s.vf[11], r_); }  // 00352a04 vmulq.w vf11,vf0,Q
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vsub(a_, b_)); }  // 00352a08 vsubx.w vf0,vf4,vf4
    rc::vu0_sync();  // 00352a0c vnop 
    rc::vu0_sync();  // 00352a10 vnop 
    rc::vu0_sync();  // 00352a14 vnop 
    rc::vu0_sync();  // 00352a18 vnop 
    rc::cop2(c, 0x48418800u);  // 00352a1c cfc2 at,vc1
    rc::cop2(c, 0x4a0403bdu);  // 00352a20 vsqrt Q,vf4x
    I_ANDI(c, 1, 1, 0x10u);  // 00352a24 andi at,at,0x10
    br = B_NE(c, 1, 0);  // 00352a28 bne at,zero,0x003529cc /00352a2c vwaitq
    rc::cop2(c, 0x4a0003bfu);
    if (br) { goto L_003529cc; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[11])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vmul(a_, b_)); st4m<8>(s.vf[11], r_); }  // 00352a30 vmulq.w vf11,vf11,Q
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vmul(a_, b_)); st4m<8>(s.vf[4], r_); }  // 00352a34 vmulq.w vf4,vf0,Q
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[11]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vsub(a_, b_)); st4m<8>(s.vf[11], r_); }  // 00352a38 vsubw.w vf11,vf0,vf11
    rc::cop2(c, 0x4be403bcu);  // 00352a3c vdiv Q,vf0w,vf4w
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[11]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[1], r_); }  // 00352a40 vmulw.xyzw vf1,vf1,vf11
    rc::cop2(c, 0x4a0003bfu);  // 00352a44 vwaitq 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 00352a48 vmulaq.xyz ACC,vf2,Q
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[26])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.vf[26], r_); }  // 00352a4c vmaddw.xyz vf26,vf26,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[29])); const I4 b_ = cop4(ld4(s.vf[1])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(a_, b_)); st4m<15>(s.vf[29], r_); }  // 00352a50 vadd.xyzw vf29,vf29,vf1
    I_ADDI(c, 3, 3, 1);  // 00352a54 b 0x003529cc /00352a58 addi v1,v1,0x1
    goto L_003529cc;
L_00352a5c:;
    br = B_LTZ(c, 3);  // 00352a5c bltz v1,0x00352a7c /00352a60 vmul.xyzw vf1,vf26,vf26
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[26])); const I4 b_ = cop4(ld4(s.vf[26])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(s.vf[1], r_); }
    if (br) { goto L_00352a7c; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 00352a64 vadday.x ACC,vf1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[1], r_); }  // 00352a68 vmaddz.x vf1,vf21,vf1
    rc::cop2(c, 0x4a6103beu);  // 00352a6c vrsqrt Q,vf0,vf1
    rc::cop2(c, 0x4a0003bfu);  // 00352a70 vwaitq 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[26])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[26], r_); }  // 00352a74 vmulq.xyz vf26,vf26,Q
    ;  // 00352a78 nop 
L_00352a7c:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vsub(a_, b_)); st4m<8>(s.vf[26], r_); }  // 00352a7c vsubw.w vf26,vf0,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[29]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<4>(s, vadd(a_, b_)); st4m<4>(s.vf[30], r_); }  // 00352a80 vaddw.z vf30,vf0,vf29
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vsub(a_, b_)); st4m<8>(s.vf[29], r_); }  // 00352a84 vsubw.w vf29,vf0,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(ld4(s.vf[0])); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vsub(a_, b_)); st4m<8>(s.vf[24], r_); }  // 00352a88 vsub.w vf24,vf0,vf0
    I_SLL(c, 5, 6, 6);  // 00352a8c sll a1,a2,0x6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(ld4(s.vf[0])); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vsub(a_, b_)); st4m<8>(s.vf[25], r_); }  // 00352a90 vsub.w vf25,vf0,vf0
    I_ADDU(c, 5, 11, 5);  // 00352a94 addu a1,t3,a1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(ld4(s.vf[0])); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vsub(a_, b_)); st4m<8>(s.vf[26], r_); }  // 00352a98 vsub.w vf26,vf0,vf0
    I_LQC2(c, 1, 5, 0);  // 00352a9c lqc2 vf1,0x0(a1)
    I_LW(c, 1, 5, 12);  // 00352aa0 lw at,0xc(a1)
    I_LQC2(c, 2, 5, 16);  // 00352aa4 lqc2 vf2,0x10(a1)
    I_PEXTLB(c, 1, 0, 1);  // 00352aa8 pextlb at,zero,at
    I_LQC2(c, 3, 5, 32);  // 00352aac lqc2 vf3,0x20(a1)
    I_PEXTLH(c, 1, 0, 1);  // 00352ab0 pextlh at,zero,at
    I_PADDUW(c, 1, 1, 18);  // 00352ab4 padduw at,at,s2
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[31].u[0] = static_cast<uint32_t>(g.lo); s.vf[31].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[31].u[2] = static_cast<uint32_t>(g.hi); s.vf[31].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00352ab8 qmtc2 at,vf31
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = cop4(ld4(s.vf[1])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[4], r_); }  // 00352abc vmul.xyz vf4,vf1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = cop4(ld4(s.vf[2])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[5], r_); }  // 00352ac0 vmul.xyz vf5,vf2,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = cop4(ld4(s.vf[3])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[6], r_); }  // 00352ac4 vmul.xyz vf6,vf3,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 00352ac8 vadday.x ACC,vf4,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[4]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[4], r_); }  // 00352acc vmaddz.x vf4,vf21,vf4
    rc::cop2(c, 0x4a6403beu);  // 00352ad0 vrsqrt Q,vf0,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[5]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 00352ad4 vadday.x ACC,vf5,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[5]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[5], r_); }  // 00352ad8 vmaddz.x vf5,vf21,vf5
    rc::cop2(c, 0x4a0003bfu);  // 00352adc vwaitq 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[1])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[1], r_); }  // 00352ae0 vmulq.xyz vf1,vf1,Q
    rc::cop2(c, 0x4a6503beu);  // 00352ae4 vrsqrt Q,vf0,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[6]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.acc, r_); }  // 00352ae8 vadday.x ACC,vf6,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[21])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[6]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(s.vf[6], r_); }  // 00352aec vmaddz.x vf6,vf21,vf6
    rc::cop2(c, 0x4a0003bfu);  // 00352af0 vwaitq 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[2])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[2], r_); }  // 00352af4 vmulq.xyz vf2,vf2,Q
    rc::cop2(c, 0x4a6603beu);  // 00352af8 vrsqrt Q,vf0,vf6
    rc::cop2(c, 0x4a0003bfu);  // 00352afc vwaitq 
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[3])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.vf[3], r_); }  // 00352b00 vmulq.xyz vf3,vf3,Q
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(ld4(s.vf[1])); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vsub(a_, b_)); st4m<1>(s.vf[4], r_); }  // 00352b04 vsub.x vf4,vf0,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(ld4(s.vf[2])); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vsub(a_, b_)); st4m<2>(s.vf[5], r_); }  // 00352b08 vsub.y vf5,vf0,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(ld4(s.vf[3])); [[maybe_unused]] const I4 r_ = fin_flags<4>(s, vsub(a_, b_)); st4m<4>(s.vf[6], r_); }  // 00352b0c vsub.z vf6,vf0,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vsub(a_, b_)); st4m<1>(s.vf[5], r_); }  // 00352b10 vsuby.x vf5,vf0,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 2)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vsub(a_, b_)); st4m<1>(s.vf[6], r_); }  // 00352b14 vsubz.x vf6,vf0,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vsub(a_, b_)); st4m<2>(s.vf[4], r_); }  // 00352b18 vsubx.y vf4,vf0,vf2
    I_LB(c, 1, 7, 27);  // 00352b1c lb at,0x1b(a3)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 2)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vsub(a_, b_)); st4m<2>(s.vf[6], r_); }  // 00352b20 vsubz.y vf6,vf0,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[3]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<4>(s, vsub(a_, b_)); st4m<4>(s.vf[4], r_); }  // 00352b24 vsubx.z vf4,vf0,vf3
    ;  // 00352b28 nop 
    br = B_EQ(c, 1, 0);  // 00352b2c beq at,zero,0x00352b3c /00352b30 vsuby.z vf5,vf0,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[3]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<4>(s, vsub(a_, b_)); st4m<4>(s.vf[5], r_); }
    if (br) { goto L_00352b3c; }
    I_SB(c, 0, 7, 27);  // 00352b34 sb zero,0x1b(a3)
    ;  // 00352b38 nop 
L_00352b3c:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[24]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 00352b3c vmulax.xyz ACC,vf4,vf24
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[24]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.acc, r_); }  // 00352b40 vmadday.xyz ACC,vf5,vf24
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[24]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.vf[1], r_); }  // 00352b44 vmaddz.xyz vf1,vf6,vf24
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[25]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 00352b48 vmulax.xyz ACC,vf4,vf25
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[25]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.acc, r_); }  // 00352b4c vmadday.xyz ACC,vf5,vf25
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[25]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.vf[2], r_); }  // 00352b50 vmaddz.xyz vf2,vf6,vf25
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[4])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[26]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(s.acc, r_); }  // 00352b54 vmulax.xyz ACC,vf4,vf26
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[5])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[26]), 1)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.acc, r_); }  // 00352b58 vmadday.xyz ACC,vf5,vf26
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[6])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[26]), 2)); const I4 c_ = cop4(ld4(s.acc)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(s.vf[3], r_); }  // 00352b5c vmaddz.xyz vf3,vf6,vf26
    I_LBU(c, 1, 7, 26);  // 00352b60 lbu at,0x1a(a3)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.vf[24], r_); }  // 00352b64 vaddx.x vf24,vf0,vf1
    I_SLL(c, 1, 1, 2);  // 00352b68 sll at,at,0x2
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.vf[25], r_); }  // 00352b6c vaddy.x vf25,vf0,vf1
    I_ADDU(c, 1, 13, 1);  // 00352b70 addu at,t5,at
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[1]), 2)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(s.vf[26], r_); }  // 00352b74 vaddz.x vf26,vf0,vf1
    I_LW(c, 15, 1, 0);  // 00352b78 lw t7,0x0(at)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(a_, b_)); st4m<2>(s.vf[24], r_); }  // 00352b7c vaddx.y vf24,vf0,vf2
    I_LW(c, 15, 15, 44);  // 00352b80 lw t7,0x2c(t7)
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(a_, b_)); st4m<2>(s.vf[25], r_); }  // 00352b84 vaddy.y vf25,vf0,vf2
    I_SLL(c, 1, 6, 6);  // 00352b88 sll at,a2,0x6
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[2]), 2)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(a_, b_)); st4m<2>(s.vf[26], r_); }  // 00352b8c vaddz.y vf26,vf0,vf2
    I_SLL(c, 2, 6, 5);  // 00352b90 sll v0,a2,0x5
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[3]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<4>(s, vadd(a_, b_)); st4m<4>(s.vf[24], r_); }  // 00352b94 vaddx.z vf24,vf0,vf3
    I_ADDU(c, 1, 1, 2);  // 00352b98 addu at,at,v0
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[3]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<4>(s, vadd(a_, b_)); st4m<4>(s.vf[25], r_); }  // 00352b9c vaddy.z vf25,vf0,vf3
    I_ADDU(c, 24, 12, 1);  // 00352ba0 addu t8,t4,at
    { VUState& s = rc::vu0_sync(); using namespace vun; const I4 a_ = cop4(ld4(s.vf[0])); const I4 b_ = cop4(VUN_BC(ld4(s.vf[3]), 2)); [[maybe_unused]] const I4 r_ = fin_flags<4>(s, vadd(a_, b_)); st4m<4>(s.vf[26], r_); }  // 00352ba4 vaddz.z vf26,vf0,vf3
    I_ADDI(c, 25, 24, 96);  // 00352ba8 addi t9,t8,0x60
    I_LD(c, 1, 15, 0);  // 00352bac ld at,0x0(t7)
    I_LD(c, 2, 15, 8);  // 00352bb0 ld v0,0x8(t7)
    I_LD(c, 3, 15, 16);  // 00352bb4 ld v1,0x10(t7)
    I_LD(c, 4, 15, 24);  // 00352bb8 ld a0,0x18(t7)
    I_PEXTLH(c, 1, 1, 0);  // 00352bbc pextlh at,at,zero
    (void)rc::vu0_xfer(false);  // 00352bc0 qmtc2 zero,vf0
    I_PSRAW(c, 1, 1, 16);  // 00352bc4 psraw at,at,0x10
    (void)rc::vu0_xfer(false);  // 00352bc8 qmtc2 zero,vf0
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00352bcc qmtc2 at,vf1
    I_PEXTLH(c, 2, 2, 0);  // 00352bd0 pextlh v0,v0,zero
    I_PSRAW(c, 2, 2, 16);  // 00352bd4 psraw v0,v0,0x10
    (void)rc::vu0_xfer(false);  // 00352bd8 qmtc2 zero,vf0
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[2]; s.vf[2].u[0] = static_cast<uint32_t>(g.lo); s.vf[2].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[2].u[2] = static_cast<uint32_t>(g.hi); s.vf[2].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00352bdc qmtc2 v0,vf2
    I_PEXTLH(c, 3, 3, 0);  // 00352be0 pextlh v1,v1,zero
    I_PSRAW(c, 3, 3, 16);  // 00352be4 psraw v1,v1,0x10
    (void)rc::vu0_xfer(false);  // 00352be8 qmtc2 zero,vf0
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[3]; s.vf[3].u[0] = static_cast<uint32_t>(g.lo); s.vf[3].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[3].u[2] = static_cast<uint32_t>(g.hi); s.vf[3].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00352bec qmtc2 v1,vf3
    I_PEXTLH(c, 4, 4, 0);  // 00352bf0 pextlh a0,a0,zero
    I_PSRAW(c, 4, 4, 16);  // 00352bf4 psraw a0,a0,0x10
    (void)rc::vu0_xfer(false);  // 00352bf8 qmtc2 zero,vf0
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[4]; s.vf[4].u[0] = static_cast<uint32_t>(g.lo); s.vf[4].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[4].u[2] = static_cast<uint32_t>(g.hi); s.vf[4].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00352bfc qmtc2 a0,vf4
    I_ADDI(c, 15, 15, 32);  // 00352c00 addi t7,t7,0x20
    rc::vcallms(c, 0x0u);  // 00352c04 vcallms 0x0
    ;  // 00352c08 nop 
    I_LD(c, 1, 15, 0);  // 00352c0c ld at,0x0(t7)
    I_LD(c, 2, 15, 8);  // 00352c10 ld v0,0x8(t7)
    I_LD(c, 3, 15, 16);  // 00352c14 ld v1,0x10(t7)
    I_LD(c, 4, 15, 24);  // 00352c18 ld a0,0x18(t7)
    I_PEXTLH(c, 1, 1, 0);  // 00352c1c pextlh at,at,zero
    (void)rc::vu0_xfer(false);  // 00352c20 qmtc2 zero,vf0
    I_PSRAW(c, 1, 1, 16);  // 00352c24 psraw at,at,0x10
    (void)rc::vu0_xfer(false);  // 00352c28 qmtc2 zero,vf0
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[5].u[0] = static_cast<uint32_t>(g.lo); s.vf[5].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[5].u[2] = static_cast<uint32_t>(g.hi); s.vf[5].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00352c2c qmtc2 at,vf5
    I_PEXTLH(c, 2, 2, 0);  // 00352c30 pextlh v0,v0,zero
    I_PSRAW(c, 2, 2, 16);  // 00352c34 psraw v0,v0,0x10
    (void)rc::vu0_xfer(false);  // 00352c38 qmtc2 zero,vf0
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[2]; s.vf[6].u[0] = static_cast<uint32_t>(g.lo); s.vf[6].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[6].u[2] = static_cast<uint32_t>(g.hi); s.vf[6].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00352c3c qmtc2 v0,vf6
    I_PEXTLH(c, 3, 3, 0);  // 00352c40 pextlh v1,v1,zero
    I_PSRAW(c, 3, 3, 16);  // 00352c44 psraw v1,v1,0x10
    (void)rc::vu0_xfer(false);  // 00352c48 qmtc2 zero,vf0
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[3]; s.vf[7].u[0] = static_cast<uint32_t>(g.lo); s.vf[7].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[7].u[2] = static_cast<uint32_t>(g.hi); s.vf[7].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00352c4c qmtc2 v1,vf7
    I_PEXTLH(c, 4, 4, 0);  // 00352c50 pextlh a0,a0,zero
    I_PSRAW(c, 4, 4, 16);  // 00352c54 psraw a0,a0,0x10
    (void)rc::vu0_xfer(false);  // 00352c58 qmtc2 zero,vf0
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[4]; s.vf[8].u[0] = static_cast<uint32_t>(g.lo); s.vf[8].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[8].u[2] = static_cast<uint32_t>(g.hi); s.vf[8].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00352c5c qmtc2 a0,vf8
    I_ADDI(c, 15, 15, 32);  // 00352c60 addi t7,t7,0x20
L_00352c64:;
    rc::vcallms(c, 0x2cu);  // 00352c64 vcallms 0x2c
    ;  // 00352c68 nop 
    { const VUState& s = rc::vu0_xfer(false); c.gpr[1].lo = (static_cast<uint64_t>(s.vf[9].u[1]) << 32) | s.vf[9].u[0]; c.gpr[1].hi = (static_cast<uint64_t>(s.vf[9].u[3]) << 32) | s.vf[9].u[2]; }  // 00352c6c qmfc2 at,vf9
    I_ADDI(c, 24, 24, 16);  // 00352c70 addi t8,t8,0x10
    I_PPACH(c, 1, 0, 1);  // 00352c74 ppach at,zero,at
    { const VUState& s = rc::vu0_xfer(false); c.gpr[2].lo = (static_cast<uint64_t>(s.vf[10].u[1]) << 32) | s.vf[10].u[0]; c.gpr[2].hi = (static_cast<uint64_t>(s.vf[10].u[3]) << 32) | s.vf[10].u[2]; }  // 00352c78 qmfc2 v0,vf10
    I_PPACB(c, 1, 0, 1);  // 00352c7c ppacb at,zero,at
    { const VUState& s = rc::vu0_xfer(false); c.gpr[3].lo = (static_cast<uint64_t>(s.vf[11].u[1]) << 32) | s.vf[11].u[0]; c.gpr[3].hi = (static_cast<uint64_t>(s.vf[11].u[3]) << 32) | s.vf[11].u[2]; }  // 00352c80 qmfc2 v1,vf11
    I_PPACH(c, 2, 0, 2);  // 00352c84 ppach v0,zero,v0
    { const VUState& s = rc::vu0_xfer(false); c.gpr[4].lo = (static_cast<uint64_t>(s.vf[12].u[1]) << 32) | s.vf[12].u[0]; c.gpr[4].hi = (static_cast<uint64_t>(s.vf[12].u[3]) << 32) | s.vf[12].u[2]; }  // 00352c88 qmfc2 a0,vf12
    I_PPACB(c, 2, 0, 2);  // 00352c8c ppacb v0,zero,v0
    (void)rc::vu0_xfer(false);  // 00352c90 qmtc2 zero,vf0
    I_PPACH(c, 3, 0, 3);  // 00352c94 ppach v1,zero,v1
    I_SW(c, 1, 24, -16);  // 00352c98 sw at,-0x10(t8)
    I_PPACB(c, 3, 0, 3);  // 00352c9c ppacb v1,zero,v1
    I_SW(c, 2, 24, -12);  // 00352ca0 sw v0,-0xc(t8)
    I_PPACH(c, 4, 0, 4);  // 00352ca4 ppach a0,zero,a0
    I_SW(c, 3, 24, -8);  // 00352ca8 sw v1,-0x8(t8)
    I_PPACB(c, 4, 0, 4);  // 00352cac ppacb a0,zero,a0
    (void)rc::vu0_xfer(false);  // 00352cb0 qmtc2 zero,vf0
    br = B_EQ(c, 24, 25);  // 00352cb4 beq t8,t9,0x00352dcc /00352cb8 sw a0,-0x4(t8)
    I_SW(c, 4, 24, -4);
    if (br) { goto L_00352dcc; }
    I_LD(c, 1, 15, 0);  // 00352cbc ld at,0x0(t7)
    I_LD(c, 2, 15, 8);  // 00352cc0 ld v0,0x8(t7)
    I_LD(c, 3, 15, 16);  // 00352cc4 ld v1,0x10(t7)
    I_LD(c, 4, 15, 24);  // 00352cc8 ld a0,0x18(t7)
    I_PEXTLH(c, 1, 1, 0);  // 00352ccc pextlh at,at,zero
    (void)rc::vu0_xfer(false);  // 00352cd0 qmtc2 zero,vf0
    I_PSRAW(c, 1, 1, 16);  // 00352cd4 psraw at,at,0x10
    (void)rc::vu0_xfer(false);  // 00352cd8 qmtc2 zero,vf0
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00352cdc qmtc2 at,vf1
    I_PEXTLH(c, 2, 2, 0);  // 00352ce0 pextlh v0,v0,zero
    I_PSRAW(c, 2, 2, 16);  // 00352ce4 psraw v0,v0,0x10
    (void)rc::vu0_xfer(false);  // 00352ce8 qmtc2 zero,vf0
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[2]; s.vf[2].u[0] = static_cast<uint32_t>(g.lo); s.vf[2].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[2].u[2] = static_cast<uint32_t>(g.hi); s.vf[2].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00352cec qmtc2 v0,vf2
    I_PEXTLH(c, 3, 3, 0);  // 00352cf0 pextlh v1,v1,zero
    I_PSRAW(c, 3, 3, 16);  // 00352cf4 psraw v1,v1,0x10
    (void)rc::vu0_xfer(false);  // 00352cf8 qmtc2 zero,vf0
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[3]; s.vf[3].u[0] = static_cast<uint32_t>(g.lo); s.vf[3].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[3].u[2] = static_cast<uint32_t>(g.hi); s.vf[3].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00352cfc qmtc2 v1,vf3
    I_PEXTLH(c, 4, 4, 0);  // 00352d00 pextlh a0,a0,zero
    I_PSRAW(c, 4, 4, 16);  // 00352d04 psraw a0,a0,0x10
    (void)rc::vu0_xfer(false);  // 00352d08 qmtc2 zero,vf0
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[4]; s.vf[4].u[0] = static_cast<uint32_t>(g.lo); s.vf[4].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[4].u[2] = static_cast<uint32_t>(g.hi); s.vf[4].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00352d0c qmtc2 a0,vf4
    I_ADDI(c, 15, 15, 32);  // 00352d10 addi t7,t7,0x20
    rc::vcallms(c, 0x0u);  // 00352d14 vcallms 0x0
    ;  // 00352d18 nop 
    { const VUState& s = rc::vu0_xfer(false); c.gpr[1].lo = (static_cast<uint64_t>(s.vf[13].u[1]) << 32) | s.vf[13].u[0]; c.gpr[1].hi = (static_cast<uint64_t>(s.vf[13].u[3]) << 32) | s.vf[13].u[2]; }  // 00352d1c qmfc2 at,vf13
    I_ADDI(c, 24, 24, 16);  // 00352d20 addi t8,t8,0x10
    I_PPACH(c, 1, 0, 1);  // 00352d24 ppach at,zero,at
    { const VUState& s = rc::vu0_xfer(false); c.gpr[2].lo = (static_cast<uint64_t>(s.vf[14].u[1]) << 32) | s.vf[14].u[0]; c.gpr[2].hi = (static_cast<uint64_t>(s.vf[14].u[3]) << 32) | s.vf[14].u[2]; }  // 00352d28 qmfc2 v0,vf14
    I_PPACB(c, 1, 0, 1);  // 00352d2c ppacb at,zero,at
    { const VUState& s = rc::vu0_xfer(false); c.gpr[3].lo = (static_cast<uint64_t>(s.vf[15].u[1]) << 32) | s.vf[15].u[0]; c.gpr[3].hi = (static_cast<uint64_t>(s.vf[15].u[3]) << 32) | s.vf[15].u[2]; }  // 00352d30 qmfc2 v1,vf15
    I_PPACH(c, 2, 0, 2);  // 00352d34 ppach v0,zero,v0
    { const VUState& s = rc::vu0_xfer(false); c.gpr[4].lo = (static_cast<uint64_t>(s.vf[16].u[1]) << 32) | s.vf[16].u[0]; c.gpr[4].hi = (static_cast<uint64_t>(s.vf[16].u[3]) << 32) | s.vf[16].u[2]; }  // 00352d38 qmfc2 a0,vf16
    I_PPACB(c, 2, 0, 2);  // 00352d3c ppacb v0,zero,v0
    (void)rc::vu0_xfer(false);  // 00352d40 qmtc2 zero,vf0
    I_PPACH(c, 3, 0, 3);  // 00352d44 ppach v1,zero,v1
    I_SW(c, 1, 24, -16);  // 00352d48 sw at,-0x10(t8)
    I_PPACB(c, 3, 0, 3);  // 00352d4c ppacb v1,zero,v1
    I_SW(c, 2, 24, -12);  // 00352d50 sw v0,-0xc(t8)
    I_PPACH(c, 4, 0, 4);  // 00352d54 ppach a0,zero,a0
    I_SW(c, 3, 24, -8);  // 00352d58 sw v1,-0x8(t8)
    I_PPACB(c, 4, 0, 4);  // 00352d5c ppacb a0,zero,a0
    (void)rc::vu0_xfer(false);  // 00352d60 qmtc2 zero,vf0
    br = B_EQ(c, 24, 25);  // 00352d64 beq t8,t9,0x00352dcc /00352d68 sw a0,-0x4(t8)
    I_SW(c, 4, 24, -4);
    if (br) { goto L_00352dcc; }
    I_LD(c, 1, 15, 0);  // 00352d6c ld at,0x0(t7)
    I_LD(c, 2, 15, 8);  // 00352d70 ld v0,0x8(t7)
    I_LD(c, 3, 15, 16);  // 00352d74 ld v1,0x10(t7)
    I_LD(c, 4, 15, 24);  // 00352d78 ld a0,0x18(t7)
    I_PEXTLH(c, 1, 1, 0);  // 00352d7c pextlh at,at,zero
    (void)rc::vu0_xfer(false);  // 00352d80 qmtc2 zero,vf0
    I_PSRAW(c, 1, 1, 16);  // 00352d84 psraw at,at,0x10
    (void)rc::vu0_xfer(false);  // 00352d88 qmtc2 zero,vf0
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[5].u[0] = static_cast<uint32_t>(g.lo); s.vf[5].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[5].u[2] = static_cast<uint32_t>(g.hi); s.vf[5].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00352d8c qmtc2 at,vf5
    I_PEXTLH(c, 2, 2, 0);  // 00352d90 pextlh v0,v0,zero
    I_PSRAW(c, 2, 2, 16);  // 00352d94 psraw v0,v0,0x10
    (void)rc::vu0_xfer(false);  // 00352d98 qmtc2 zero,vf0
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[2]; s.vf[6].u[0] = static_cast<uint32_t>(g.lo); s.vf[6].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[6].u[2] = static_cast<uint32_t>(g.hi); s.vf[6].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00352d9c qmtc2 v0,vf6
    I_PEXTLH(c, 3, 3, 0);  // 00352da0 pextlh v1,v1,zero
    I_PSRAW(c, 3, 3, 16);  // 00352da4 psraw v1,v1,0x10
    (void)rc::vu0_xfer(false);  // 00352da8 qmtc2 zero,vf0
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[3]; s.vf[7].u[0] = static_cast<uint32_t>(g.lo); s.vf[7].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[7].u[2] = static_cast<uint32_t>(g.hi); s.vf[7].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00352dac qmtc2 v1,vf7
    I_PEXTLH(c, 4, 4, 0);  // 00352db0 pextlh a0,a0,zero
    I_PSRAW(c, 4, 4, 16);  // 00352db4 psraw a0,a0,0x10
    (void)rc::vu0_xfer(false);  // 00352db8 qmtc2 zero,vf0
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[4]; s.vf[8].u[0] = static_cast<uint32_t>(g.lo); s.vf[8].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[8].u[2] = static_cast<uint32_t>(g.hi); s.vf[8].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00352dbc qmtc2 a0,vf8
    I_ADDI(c, 15, 15, 32);  // 00352dc0 addi t7,t7,0x20
    ;  // 00352dc4 b 0x00352c64 /00352dc8 nop
    goto L_00352c64;
L_00352dcc:;
    ;  // 00352dcc b 0x0035289c /00352dd0 nop
    goto L_0035289c;
L_00352dd4:;
    I_LUI(c, 1, 0x7000u);  // 00352dd4 lui at,0x7000
    I_LD(c, 30, 1, 16376);  // 00352dd8 ld s8,0x3ff8(at)
    I_LD(c, 16, 1, 16368);  // 00352ddc ld s0,0x3ff0(at)
    I_LD(c, 17, 1, 16360);  // 00352de0 ld s1,0x3fe8(at)
    I_LD(c, 18, 1, 16352);  // 00352de4 ld s2,0x3fe0(at)
    ;  // 00352de8 jr ra /00352dec nop
    return;
    // (not reached: the last block jumps back or returns)
}

// The end routine (rac1's world_shrub_end 0x286d58): for each class queued in shrub_end_queue (ended by a negative
// word), its packets' two VIF words get their low 14 bits from shrub_tex_table (by the texture's byte +0x13).
// orig: L1:0x00350cc0 (L22 0x35e278, front 0x2e10b8)
void world_shrub_end(Ctx& c) {
    const ImageTable& t = image_row("world_shrub_end");
    const ImageTable::Globals& G = t.g;
    (void)G;
    bool br = false; (void)br;
    c.set32(2, static_cast<int32_t>(hi(G.shrub_end_queue)));  // 00350cc0 lui v0,0x22
    I_LW(c, 3, 2, lo(G.shrub_end_queue));  // 00350cc4 lw v1,0xba0(v0)
    br = B_LTZ(c, 3);  // 00350cc8 bltz v1,0x00350dbc /00350ccc addiu a0,v0,0xba0
    I_ADDIU(c, 4, 2, lo(G.shrub_end_queue));
    if (br) { goto L_00350dbc; }
    c.set32(2, static_cast<int32_t>(hi(G.shrub_classes)));  // 00350cd0 lui v0,0x22
    I_ADDIU(c, 15, 2, lo(G.shrub_classes));  // 00350cd4 addiu t7,v0,-0xee0
    I_LW(c, 3, 4, 0);  // 00350cd8 lw v1,0x0(a0)
    ;  // 00350cdc nop 
L_00350ce0:;
    I_ADDIU(c, 13, 4, 4);  // 00350ce0 addiu t5,a0,0x4
    I_SLL(c, 3, 3, 2);  // 00350ce4 sll v1,v1,0x2
    I_ADDU(c, 3, 3, 15);  // 00350ce8 addu v1,v1,t7
    I_LW(c, 9, 3, 0);  // 00350cec lw t1,0x0(v1)
    I_LH(c, 2, 9, 40);  // 00350cf0 lh v0,0x28(t1)
    br = B_LEZ(c, 2);  // 00350cf4 blez v0,0x00350dac /00350cf8 move a0,zero
    I_DADDU(c, 4, 0, 0);
    if (br) { goto L_00350dac; }
    I_ADDIU(c, 12, 9, 64);  // 00350cfc addiu t4,t1,0x40
    c.set32(14, static_cast<int32_t>(hi(G.shrub_tex_table)));  // 00350d00 lui t6,0x22
    I_SLL(c, 2, 4, 3);  // 00350d04 sll v0,a0,0x3
L_00350d08:;
    I_ADDIU(c, 10, 4, 1);  // 00350d08 addiu t2,a0,0x1
    I_ADDU(c, 2, 12, 2);  // 00350d0c addu v0,t4,v0
    I_DADDU(c, 7, 0, 0);  // 00350d10 move a3,zero
    I_LW(c, 3, 2, 0);  // 00350d14 lw v1,0x0(v0)
    I_ADDIU(c, 8, 3, 16);  // 00350d18 addiu t0,v1,0x10
    I_LW(c, 4, 3, 16);  // 00350d1c lw a0,0x10(v1)
    I_LW(c, 2, 8, 4);  // 00350d20 lw v0,0x4(t0)
    I_SLL(c, 2, 2, 4);  // 00350d24 sll v0,v0,0x4
    I_ADDU(c, 2, 8, 2);  // 00350d28 addu v0,t0,v0
    br = B_LEZ(c, 4);  // 00350d2c blez a0,0x00350d98 /00350d30 addiu a1,v0,0x10
    I_ADDIU(c, 5, 2, 16);
    if (br) { goto L_00350d98; }
    I_LUI(c, 6, 0xffffu);  // 00350d34 lui a2,0xffff
    I_ADDIU(c, 11, 14, lo(G.shrub_tex_table));  // 00350d38 addiu t3,t6,0x6a0
    I_ORI(c, 6, 6, 0xc000u);  // 00350d3c ori a2,a2,0xc000
L_00350d40:;
    I_LBU(c, 2, 5, 19);  // 00350d40 lbu v0,0x13(a1)
    I_SLL(c, 2, 2, 2);  // 00350d44 sll v0,v0,0x2
    I_ADDU(c, 4, 2, 11);  // 00350d48 addu a0,v0,t3
    I_LH(c, 3, 4, 0);  // 00350d4c lh v1,0x0(a0)
    if (B_EQ(c, 3, 0)) {  // 00350d50 beql v1,zero,0x00350d6c /00350d54 lh v1,0x2(a0)
      I_LH(c, 3, 4, 2);
      goto L_00350d6c;
    }
    I_LW(c, 2, 5, 48);  // 00350d58 lw v0,0x30(a1)
    I_AND(c, 2, 2, 6);  // 00350d5c and v0,v0,a2
    I_OR(c, 2, 2, 3);  // 00350d60 or v0,v0,v1
    I_SW(c, 2, 5, 48);  // 00350d64 sw v0,0x30(a1)
    I_LH(c, 3, 4, 2);  // 00350d68 lh v1,0x2(a0)
L_00350d6c:;
    if (B_EQ(c, 3, 0)) {  // 00350d6c beql v1,zero,0x00350d88 /00350d70 lw v0,0x0(t0)
      I_LW(c, 2, 8, 0);
      goto L_00350d88;
    }
    I_LW(c, 2, 5, 32);  // 00350d74 lw v0,0x20(a1)
    I_AND(c, 2, 2, 6);  // 00350d78 and v0,v0,a2
    I_OR(c, 2, 2, 3);  // 00350d7c or v0,v0,v1
    I_SW(c, 2, 5, 32);  // 00350d80 sw v0,0x20(a1)
    I_LW(c, 2, 8, 0);  // 00350d84 lw v0,0x0(t0)
L_00350d88:;
    I_ADDIU(c, 7, 7, 1);  // 00350d88 addiu a3,a3,0x1
    I_SLT(c, 2, 7, 2);  // 00350d8c slt v0,a3,v0
    br = B_NE(c, 2, 0);  // 00350d90 bne v0,zero,0x00350d40 /00350d94 addiu a1,a1,0x40
    I_ADDIU(c, 5, 5, 64);
    if (br) { goto L_00350d40; }
L_00350d98:;
    I_LH(c, 2, 9, 40);  // 00350d98 lh v0,0x28(t1)
    I_DADDU(c, 4, 10, 0);  // 00350d9c move a0,t2
    I_SLT(c, 2, 4, 2);  // 00350da0 slt v0,a0,v0
    br = B_NE(c, 2, 0);  // 00350da4 bne v0,zero,0x00350d08 /00350da8 sll v0,a0,0x3
    I_SLL(c, 2, 4, 3);
    if (br) { goto L_00350d08; }
L_00350dac:;
    I_DADDU(c, 4, 13, 0);  // 00350dac move a0,t5
    I_LW(c, 2, 4, 0);  // 00350db0 lw v0,0x0(a0)
    if (B_GEZ(c, 2)) {  // 00350db4 bgezl v0,0x00350ce0 /00350db8 lw v1,0x0(a0)
      I_LW(c, 3, 4, 0);
      goto L_00350ce0;
    }
L_00350dbc:;
    ;  // 00350dbc jr ra /00350dc0 nop
    return;
    // (not reached: the last block jumps back or returns)
}

void world_shrub_register() {
    register_copies([](const ImageTable& t) { return t.f.world_shrub_pass; }, world_shrub_pass, "world_shrub_pass");
    register_copies([](const ImageTable& t) { return t.f.world_shrub_cull; }, world_shrub_cull, "world_shrub_cull");
    register_copies([](const ImageTable& t) { return t.f.world_shrub_packets; }, world_shrub_packets, "world_shrub_packets");
    register_copies([](const ImageTable& t) { return t.f.world_shrub_texture_packets; }, world_shrub_texture_packets, "world_shrub_texture_packets");
    register_copies([](const ImageTable& t) { return t.f.world_shrub_lighting; }, world_shrub_lighting, "world_shrub_lighting");
    register_copies([](const ImageTable& t) { return t.f.world_shrub_end; }, world_shrub_end, "world_shrub_end");
}
// ---- tools/recomp/promote_vu.py: the functions below are made from the ones above it; do not edit ----

void world_shrub_cull_vp(Ctx& c) {
    VUState& VS = rc::vu0_xfer(false);
    VUVector VP[33];
    vp_load(VS, VP);
    world_lod_shrub_begin();  // (host: the level of detail, world_lod.cpp)
    const ImageTable& t = image_row("world_shrub_cull");
    const ImageTable::Globals& G = t.g;
    (void)G;
    const uint32_t F = t.f.world_shrub_cull;
    bool br = false; (void)br;
    const uint32_t ra0 = W(c, 31);
    I_LUI(c, 1, 0x7000u);  // 00350e30 lui at,0x7000
    I_SD(c, 31, 1, 16376);  // 00350e34 sd ra,0x3ff8(at)
    I_SD(c, 30, 1, 16368);  // 00350e38 sd s8,0x3ff0(at)
    I_SD(c, 29, 1, 16360);  // 00350e3c sd sp,0x3fe8(at)
    I_SD(c, 23, 1, 16352);  // 00350e40 sd s7,0x3fe0(at)
    I_SD(c, 22, 1, 16344);  // 00350e44 sd s6,0x3fd8(at)
    I_SD(c, 21, 1, 16336);  // 00350e48 sd s5,0x3fd0(at)
    I_SD(c, 20, 1, 16328);  // 00350e4c sd s4,0x3fc8(at)
    I_SD(c, 19, 1, 16320);  // 00350e50 sd s3,0x3fc0(at)
    I_SD(c, 18, 1, 16312);  // 00350e54 sd s2,0x3fb8(at)
    I_SD(c, 17, 1, 16304);  // 00350e58 sd s1,0x3fb0(at)
    I_SD(c, 16, 1, 16296);  // 00350e5c sd s0,0x3fa8(at)
    I_LUI(c, 31, 0x7000u);  // 00350e60 lui ra,0x7000
    I_LW(c, 19, 28, static_cast<int32_t>(G.shrub_inst - t.gp));  // 00350e64 lw s3,0x3ad0(gp)
    I_LW(c, 1, 28, static_cast<int32_t>(G.shrub_class_n - t.gp));  // 00350e68 lw at,0x3ac0(gp)
    c.set32(2, static_cast<int32_t>(hi(G.shrub_classes)));  // 00350e6c lui v0,0x22
    I_ADDIU(c, 2, 2, lo(G.shrub_classes));  // 00350e70 addiu v0,v0,-0xee0
    I_LW(c, 3, 28, static_cast<int32_t>(G.shrub_inst_end - t.gp));  // 00350e74 lw v1,0x3ad8(gp)
    I_LW(c, 4, 28, static_cast<int32_t>(G.shrub_colours - t.gp));  // 00350e78 lw a0,0x3ad4(gp)
    ;  // 00350e7c nop 
    c.set32(5, shrub_list(kFading));  // 00350e80 addi a1,ra,0x3700
    c.set32(6, shrub_list(kEdge));  // 00350e84 addi a2,ra,0x3d00
    c.set32(7, shrub_list(kFar));  // 00350e88 addi a3,ra,0x2000
    I_ADDI(c, 8, 31, 12800);  // 00350e8c addi t0,ra,0x3200
    I_SW(c, 1, 31, 16224);  // 00350e90 sw at,0x3f60(ra)
    I_SW(c, 2, 31, 16228);  // 00350e94 sw v0,0x3f64(ra)
    I_SW(c, 3, 31, 16292);  // 00350e98 sw v1,0x3fa4(ra)
    I_SW(c, 4, 31, 16264);  // 00350e9c sw a0,0x3f88(ra)
    I_SW(c, 5, 31, 16240);  // 00350ea0 sw a1,0x3f70(ra)
    I_SW(c, 6, 31, 16244);  // 00350ea4 sw a2,0x3f74(ra)
    I_SW(c, 7, 31, 16236);  // 00350ea8 sw a3,0x3f6c(ra)
    I_SW(c, 8, 31, 16268);  // 00350eac sw t0,0x3f8c(ra)
    I_ADDI(c, 19, 19, -64);  // 00350eb0 addi s3,s3,-0x40
    I_ADDI(c, 25, 0, 0);  // 00350eb4 addi t9,zero,0x0
    I_ADDI(c, 2, 31, 15104);  // 00350eb8 addi v0,ra,0x3b00
    c.set32(1, static_cast<int32_t>(hi(G.world_spr_tab)));  // 00350ebc lui at,0x29
    I_ADDIU(c, 1, 1, lo(G.world_spr_tab));  // 00350ec0 addiu at,at,-0x1740
    I_ADDI(c, 3, 2, 256);  // 00350ec4 addi v1,v0,0x100
L_00350ec8:;
    I_LQ(c, 4, 1, 0);  // 00350ec8 lq a0,0x0(at)
    I_LQ(c, 5, 1, 16);  // 00350ecc lq a1,0x10(at)
    I_SQ(c, 4, 2, 0);  // 00350ed0 sq a0,0x0(v0)
    I_ADDI(c, 1, 1, 32);  // 00350ed4 addi at,at,0x20
    I_SQ(c, 5, 2, 16);  // 00350ed8 sq a1,0x10(v0)
    I_ADDI(c, 2, 2, 32);  // 00350edc addi v0,v0,0x20
    br = B_NE(c, 2, 3);  // 00350ee0 bne v0,v1,0x00350ec8 /00350ee4 nop
    ;
    if (br) { goto L_00350ec8; }
    c.set32(1, static_cast<int32_t>(hi(G.world_spr_consts)));  // 00350ee8 lui at,0x1b
    I_ADDIU(c, 1, 1, lo(G.world_spr_consts));  // 00350eec addiu at,at,-0x2dd0
    I_LQ(c, 2, 1, 0);  // 00350ef0 lq v0,0x0(at)
    I_LQ(c, 3, 1, 16);  // 00350ef4 lq v1,0x10(at)
    I_SQ(c, 2, 31, 15360);  // 00350ef8 sq v0,0x3c00(ra)
    I_SQ(c, 3, 31, 15376);  // 00350efc sq v1,0x3c10(ra)
    I_LW(c, 2, 28, static_cast<int32_t>(G.frame_counter - t.gp));  // 00350f00 lw v0,0x2fa8(gp)
    I_SW(c, 2, 31, 15392);  // 00350f04 sw v0,0x3c20(ra)
    c.set32(2, static_cast<int32_t>(hi((F + 0x604))));  // 00350f08 lui v0,0x35
    I_ADDIU(c, 2, 2, lo((F + 0x604)));  // 00350f0c addiu v0,v0,0x1434
    I_SW(c, 2, 31, 16288);  // 00350f10 sw v0,0x3fa0(ra)
    ;  // 00350f14 nop 
    I_ADDI(c, 1, 0, 2);  // 00350f18 addi at,zero,0x2
    I_ADDI(c, 2, 0, 238);  // 00350f1c addi v0,zero,0xee
    I_ADDI(c, 3, 0, 17);  // 00350f20 addi v1,zero,0x11
    I_SW(c, 1, 31, 16252);  // 00350f24 sw at,0x3f7c(ra)
    I_SW(c, 2, 31, 16256);  // 00350f28 sw v0,0x3f80(ra)
    I_SW(c, 3, 31, 16260);  // 00350f2c sw v1,0x3f84(ra)
    I_LW(c, 30, 28, static_cast<int32_t>(G.packet_cursor - t.gp));  // 00350f30 lw s8,0x3cd8(gp)
    I_ADDI(c, 29, 31, 0);  // 00350f34 addi sp,ra,0x0
    I_ADDI(c, 1, 31, 4096);  // 00350f38 addi at,ra,0x1000
    I_ADDI(c, 2, 31, 8192);  // 00350f3c addi v0,ra,0x2000
L_00350f40:;
    I_SQ(c, 0, 1, 0);  // 00350f40 sq zero,0x0(at)
    I_ADDI(c, 1, 1, 32);  // 00350f44 addi at,at,0x20
    ;  // 00350f48 nop 
    ;  // 00350f4c nop 
    ;  // 00350f50 nop 
    br = B_NE(c, 1, 2);  // 00350f54 bne at,v0,0x00350f40 /00350f58 sq zero,-0x10(at)
    I_SQ(c, 0, 1, -16);
    if (br) { goto L_00350f40; }
    I_LUI(c, 2, 0x4480u);  // 00350f5c lui v0,0x4480
    c.set32(1, static_cast<int32_t>(hi(G.camera)));  // 00350f60 lui at,0x1c
    I_ADDIU(c, 1, 1, lo(G.camera));  // 00350f64 addiu at,at,-0x6c80
    { VUState& s = VS; const u128 g = c.gpr[2]; VP[1].u[0] = static_cast<uint32_t>(g.lo); VP[1].u[1] = static_cast<uint32_t>(g.lo >> 32); VP[1].u[2] = static_cast<uint32_t>(g.hi); VP[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00350f68 qmtc2 v0,vf1
    vp_lqc2(c, VP, 24, 1, 320);  // 00350f6c lqc2 vf24,0x140(at)
    vp_lqc2(c, VP, 25, 1, 0);  // 00350f70 lqc2 vf25,0x0(at)
    vp_lqc2(c, VP, 26, 1, 16);  // 00350f74 lqc2 vf26,0x10(at)
    vp_lqc2(c, VP, 27, 1, 32);  // 00350f78 lqc2 vf27,0x20(at)
    vp_lqc2(c, VP, 28, 1, 128);  // 00350f7c lqc2 vf28,0x80(at)
    vp_lqc2(c, VP, 29, 1, 144);  // 00350f80 lqc2 vf29,0x90(at)
    vp_lqc2(c, VP, 30, 1, 160);  // 00350f84 lqc2 vf30,0xa0(at)
    vp_lqc2(c, VP, 31, 1, 176);  // 00350f88 lqc2 vf31,0xb0(at)
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[0])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vmul(a_, b_)); st4m<8>(VP[24], r_); }  // 00350f8c vmulx.w vf24,vf0,vf1
    ;  // 00350f90 nop 
    c.set32(1, static_cast<int32_t>(hi(G.projection)));  // 00350f94 lui at,0x1c
    I_ADDIU(c, 1, 1, lo(G.projection));  // 00350f98 addiu at,at,-0x2640
    vp_lqc2(c, VP, 18, 1, 544);  // 00350f9c lqc2 vf18,0x220(at)
    vp_lqc2(c, VP, 19, 1, 160);  // 00350fa0 lqc2 vf19,0xa0(at)
    vp_lqc2(c, VP, 20, 1, 176);  // 00350fa4 lqc2 vf20,0xb0(at)
    vp_lqc2(c, VP, 21, 1, 464);  // 00350fa8 lqc2 vf21,0x1d0(at)
    vp_lqc2(c, VP, 22, 1, 480);  // 00350fac lqc2 vf22,0x1e0(at)
    vp_lqc2(c, VP, 23, 1, 496);  // 00350fb0 lqc2 vf23,0x1f0(at)
    I_LUI(c, 1, 0x3a80u);  // 00350fb4 lui at,0x3a80
    { VUState& s = VS; const u128 g = c.gpr[1]; VP[1].u[0] = static_cast<uint32_t>(g.lo); VP[1].u[1] = static_cast<uint32_t>(g.lo >> 32); VP[1].u[2] = static_cast<uint32_t>(g.hi); VP[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00350fb8 qmtc2 at,vf1
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[19])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(VP[19], r_); }  // 00350fbc vmulx.xy vf19,vf19,vf1
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[23])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(VP[23], r_); }  // 00350fc0 vmulx.xy vf23,vf23,vf1
    I_LQ(c, 1, 28, static_cast<int32_t>(G.shrub_gs_tmpl - t.gp));  // 00350fc4 lq at,-0x21f0(gp)
    I_LQ(c, 2, 28, static_cast<int32_t>((G.shrub_gs_tmpl + 0x10) - t.gp));  // 00350fc8 lq v0,-0x21e0(gp)
    I_LQ(c, 3, 28, static_cast<int32_t>((G.shrub_gs_tmpl + 0x20) - t.gp));  // 00350fcc lq v1,-0x21d0(gp)
    I_LQ(c, 4, 28, static_cast<int32_t>((G.shrub_gs_tmpl + 0x30) - t.gp));  // 00350fd0 lq a0,-0x21c0(gp)
    I_LQ(c, 5, 28, static_cast<int32_t>((G.shrub_gs_tmpl + 0x40) - t.gp));  // 00350fd4 lq a1,-0x21b0(gp)
    I_LQ(c, 6, 28, static_cast<int32_t>((G.shrub_gs_tmpl + 0x50) - t.gp));  // 00350fd8 lq a2,-0x21a0(gp)
    I_SQ(c, 1, 31, 16128);  // 00350fdc sq at,0x3f00(ra)
    I_SQ(c, 2, 31, 16144);  // 00350fe0 sq v0,0x3f10(ra)
    I_SQ(c, 3, 31, 16160);  // 00350fe4 sq v1,0x3f20(ra)
    I_SQ(c, 4, 31, 16176);  // 00350fe8 sq a0,0x3f30(ra)
    I_SQ(c, 5, 31, 16192);  // 00350fec sq a1,0x3f40(ra)
    I_SQ(c, 6, 31, 16208);  // 00350ff0 sq a2,0x3f50(ra)
    I_SQ(c, 0, 29, 0);  // 00350ff4 sq zero,0x0(sp)
    c.set32(2, static_cast<int32_t>(hi(G.shrub_vu1_size)));  // 00350ff8 lui v0,0x10
    I_ADDIU(c, 2, 2, lo(G.shrub_vu1_size));  // 00350ffc addiu v0,v0,0x1850
    c.set32(1, static_cast<int32_t>(hi(G.shrub_vu1)));  // 00351000 lui at,0x10
    I_ADDIU(c, 1, 1, lo(G.shrub_vu1));  // 00351004 addiu at,at,0x1860
    I_LW(c, 2, 2, 0);  // 00351008 lw v0,0x0(v0)
    I_SW(c, 1, 29, 4);  // 0035100c sw at,0x4(sp)
    I_LUI(c, 1, 0x3000u);  // 00351010 lui at,0x3000
    I_SW(c, 1, 29, 0);  // 00351014 sw at,0x0(sp)
    I_ADDI(c, 30, 30, 16);  // 00351018 addi s8,s8,0x10
    I_SH(c, 2, 29, 0);  // 0035101c sh v0,0x0(sp)
    I_ADDI(c, 29, 29, 16);  // 00351020 addi sp,sp,0x10
    c.set32(1, static_cast<int32_t>(hi(G.depth_range2)));  // 00351024 lui at,0x29
    I_ADDIU(c, 1, 1, lo(G.depth_range2));  // 00351028 addiu at,at,-0x2d80
    I_LQ(c, 2, 1, 0);  // 0035102c lq v0,0x0(at)
    I_LQ(c, 3, 1, 16);  // 00351030 lq v1,0x10(at)
    I_LQ(c, 4, 1, 32);  // 00351034 lq a0,0x20(at)
    I_LQ(c, 5, 1, 48);  // 00351038 lq a1,0x30(at)
    I_LQ(c, 6, 1, 64);  // 0035103c lq a2,0x40(at)
    I_SQ(c, 2, 29, 0);  // 00351040 sq v0,0x0(sp)
    I_SQ(c, 3, 29, 16);  // 00351044 sq v1,0x10(sp)
    I_SQ(c, 4, 29, 32);  // 00351048 sq a0,0x20(sp)
    I_SQ(c, 5, 29, 48);  // 0035104c sq a1,0x30(sp)
    I_SQ(c, 6, 29, 64);  // 00351050 sq a2,0x40(sp)
    I_ADDI(c, 29, 29, 80);  // 00351054 addi sp,sp,0x50
    I_ADDI(c, 30, 30, 80);  // 00351058 addi s8,s8,0x50
    I_SW(c, 30, 31, 16272);  // 0035105c sw s8,0x3f90(ra)
    I_ADDI(c, 30, 30, 16);  // 00351060 addi s8,s8,0x10
    I_SQ(c, 0, 29, 0);  // 00351064 sq zero,0x0(sp)
    I_ADDI(c, 29, 29, 16);  // 00351068 addi sp,sp,0x10
    c.set32(1, static_cast<int32_t>(hi(G.shrub_chain_tmpl)));  // 0035106c lui at,0x1b
    I_ADDIU(c, 1, 1, lo(G.shrub_chain_tmpl));  // 00351070 addiu at,at,-0x3780
    I_LQ(c, 2, 1, 0);  // 00351074 lq v0,0x0(at)
    I_LQ(c, 3, 1, 16);  // 00351078 lq v1,0x10(at)
    I_LQ(c, 4, 1, 32);  // 0035107c lq a0,0x20(at)
    I_LQ(c, 5, 1, 48);  // 00351080 lq a1,0x30(at)
    I_SQ(c, 2, 29, 0);  // 00351084 sq v0,0x0(sp)
    I_SQ(c, 3, 29, 16);  // 00351088 sq v1,0x10(sp)
    I_SQ(c, 4, 29, 32);  // 0035108c sq a0,0x20(sp)
    I_SQ(c, 5, 29, 48);  // 00351090 sq a1,0x30(sp)
    I_ADDI(c, 29, 29, 64);  // 00351094 addi sp,sp,0x40
    I_ADDI(c, 30, 30, 64);  // 00351098 addi s8,s8,0x40
L_0035109c:;
    I_LW(c, 1, 31, 16224);  // 0035109c lw at,0x3f60(ra)
    ;  // 003510a0 nop 
    I_LW(c, 2, 31, 16228);  // 003510a4 lw v0,0x3f64(ra)
    ;  // 003510a8 nop 
    br = B_EQ(c, 1, 25);  // 003510ac beq at,t9,0x0035192c /003510b0 nop
    ;
    if (br) { goto L_0035192c; }
    I_LW(c, 24, 2, 0);  // 003510b4 lw t8,0x0(v0)
    I_ADDI(c, 2, 2, 4);  // 003510b8 addi v0,v0,0x4
    I_SW(c, 2, 31, 16228);  // 003510bc sw v0,0x3f64(ra)
    I_LUI(c, 3, 0x5000u);  // 003510c0 lui v1,0x5000
    { VUState& s = VS; const u128 g = c.gpr[3]; VP[17].u[0] = static_cast<uint32_t>(g.lo); VP[17].u[1] = static_cast<uint32_t>(g.lo >> 32); VP[17].u[2] = static_cast<uint32_t>(g.hi); VP[17].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 003510c4 qmtc2 v1,vf17
    I_ADDI(c, 16, 0, 0);  // 003510c8 addi s0,zero,0x0
    I_LHU(c, 1, 24, 20);  // 003510cc lhu at,0x14(t8)
    I_ADDI(c, 17, 0, 0);  // 003510d0 addi s1,zero,0x0
    I_LW(c, 22, 24, 24);  // 003510d4 lw s6,0x18(t8)
    I_ADDI(c, 18, 0, 0);  // 003510d8 addi s2,zero,0x0
    I_LHU(c, 23, 24, 22);  // 003510dc lhu s7,0x16(t8)
    I_ADDI(c, 29, 29, 16);  // 003510e0 addi sp,sp,0x10
    I_ANDI(c, 2, 1, 0x1u);  // 003510e4 andi v0,at,0x1
    I_ANDI(c, 1, 1, 0x6u);  // 003510e8 andi at,at,0x6
    br = B_NE(c, 2, 0);  // 003510ec bne v0,zero,0x003518d4 /003510f0 addi s8,s8,0x10
    I_ADDI(c, 30, 30, 16);
    if (br) { goto L_003518d4; }
    I_LW(c, 14, 24, 28);  // 003510f4 lw t6,0x1c(t8)
    world_lod_shrub_far_class(c);  // (host: the class's far variant off at Maximum, world_lod.cpp)
    I_SRL(c, 1, 1, 1);  // 003510f8 srl at,at,0x1
    I_SW(c, 1, 31, 16284);  // 003510fc sw at,0x3f9c(ra)
    c.set32(1, shrub_list(kNear));  // 00351100 addi at,ra,0x2c00
    I_SW(c, 1, 31, 16232);  // 00351104 sw at,0x3f68(ra)
    I_PCPYLD(c, 19, 30, 19);  // 00351108 pcpyld s3,s8,s3
L_0035110c:;
    br = B_EQ(c, 23, 0);  // 0035110c beq s7,zero,0x003516c0 /00351110 lui t2,0x1000
    I_LUI(c, 10, 0x1000u);
    if (br) { goto L_003516c0; }
    I_ORI(c, 10, 10, 0xd400u);  // 00351114 ori t2,t2,0xd400
    I_LW(c, 15, 31, 16292);  // 00351118 lw t7,0x3fa4(ra)
    I_ADDI(c, 2, 0, 4096);  // 0035111c addi v0,zero,0x1000
    I_ADDI(c, 1, 0, 128);  // 00351120 addi at,zero,0x80
    I_SW(c, 2, 10, 128);  // 00351124 sw v0,0x80(t2)
    I_PMINW(c, 1, 1, 23);  // 00351128 pminw at,at,s7
    I_SW(c, 22, 10, 16);  // 0035112c sw s6,0x10(t2)
    I_SLL(c, 2, 1, 1);  // 00351130 sll v0,at,0x1
    I_SW(c, 2, 10, 32);  // 00351134 sw v0,0x20(t2)
    I_ORI(c, 2, 0, 0x100u);  // 00351138 ori v0,zero,0x100
    I_SW(c, 2, 10, 0);  // 0035113c sw v0,0x0(t2)
    I_SUB(c, 23, 23, 1);  // 00351140 sub s7,s7,at
    I_ADDI(c, 20, 31, 4096);  // 00351144 addi s4,ra,0x1000
    I_SLL(c, 21, 1, 5);  // 00351148 sll s5,at,0x5
    I_SW(c, 22, 31, 16248);  // 0035114c sw s6,0x3f78(ra)
    I_ADD(c, 22, 22, 21);  // 00351150 add s6,s6,s5
    I_ADD(c, 21, 20, 21);  // 00351154 add s5,s4,s5
    I_ADDI(c, 20, 20, -32);  // 00351158 addi s4,s4,-0x20
L_0035115c:;
    I_LW(c, 2, 20, 48);  // 0035115c lw v0,0x30(s4)
    I_ADDI(c, 20, 20, 32);  // 00351160 addi s4,s4,0x20
    br = B_EQ(c, 20, 21);  // 00351164 beq s4,s5,0x00351538 /00351168 lqc2 vf1,0x0(s4)
    vp_lqc2(c, VP, 1, 20, 0);
    if (br) { goto L_00351538; }
    I_PMINW(c, 2, 2, 15);  // 0035116c pminw v0,v0,t7
    world_lod_shrub_inst(c);  // (host: the instance's draw distance scaled, world_lod.cpp)
    I_LBU(c, 3, 20, 22);  // 00351170 lbu v1,0x16(s4)
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[1])); const I4 b_ = cop4(ld4(VP[24])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(VP[2], r_); }  // 00351174 vsub.xyz vf2,vf1,vf24
    ;  // 00351178 nop 
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[0])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(VP[3], r_); }  // 0035117c vaddw.x vf3,vf0,vf1
    I_DSLL32(c, 2, 2, 0);  // 00351180 dsll32 v0,v0,0x0
    { VUState& s = VS; const u128 g = c.gpr[2]; VP[4].u[0] = static_cast<uint32_t>(g.lo); VP[4].u[1] = static_cast<uint32_t>(g.lo >> 32); VP[4].u[2] = static_cast<uint32_t>(g.hi); VP[4].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00351184 qmtc2 v0,vf4
    ;  // 00351188 nop 
    br = B_EQ(c, 2, 0);  // 0035118c beq v0,zero,0x00351528 /00351190 vsubw.y vf3,vf0,vf1
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[0])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vsub(a_, b_)); st4m<2>(VP[3], r_); }
    if (br) { goto L_00351528; }
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[25])); const I4 b_ = cop4(VUN_BC(ld4(VP[2]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(VP[kVpAcc], r_); }  // 00351194 vmulax.xyz ACC,vf25,vf2
    ;  // 00351198 nop 
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[26])); const I4 b_ = cop4(VUN_BC(ld4(VP[2]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(VP[kVpAcc], r_); }  // 0035119c vmadday.xyz ACC,vf26,vf2
    I_ADDI(c, 19, 19, 64);  // 003511a0 addi s3,s3,0x40
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[27])); const I4 b_ = cop4(VUN_BC(ld4(VP[2]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(VP[2], r_); }  // 003511a4 vmaddz.xyz vf2,vf27,vf2
    I_SW(c, 0, 20, 16);  // 003511a8 sw zero,0x10(s4)
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[4])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vsub(a_, b_)); st4m<2>(VP[19], r_); }  // 003511ac vsubw.y vf19,vf4,vf1
    ;  // 003511b0 nop 
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[22])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(VP[8], r_); }  // 003511b4 vmulw.xy vf8,vf22,vf1
    I_ANDI(c, 3, 3, 0x1u);  // 003511b8 andi v1,v1,0x1
    br = B_NE(c, 3, 0);  // 003511bc bne v1,zero,0x0035115c /003511c0 nop
    ;
    if (br) { goto L_0035115c; }
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[3])); const I4 b_ = cop4(VUN_BC(ld4(VP[2]), 2)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vadd(a_, b_)); st4m<3>(VP[1], r_); }  // 003511c4 vaddz.xy vf1,vf3,vf2
    ;  // 003511c8 nop 
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[20])); const I4 b_ = cop4(VUN_BC(ld4(VP[2]), 2)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(VP[5], r_); }  // 003511cc vmulz.xy vf5,vf20,vf2
    ;  // 003511d0 nop 
    { VUState& s = VS; using namespace vun; const uint32_t r0 = (VP[2].u[0] & 0x7fffffffu); const uint32_t r1 = (VP[2].u[1] & 0x7fffffffu); VP[2].u[0] = r0; VP[2].u[1] = r1; }  // 003511d4 vabs.xy vf2,vf2
    ;  // 003511d8 nop 
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[8])); const I4 b_ = cop4(VUN_BC(ld4(VP[22]), 2)); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(VP[7], r_); }  // 003511dc vmulz.xy vf7,vf8,vf22
    ;  // 003511e0 nop 
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[19])); const I4 b_ = cop4(ld4(VP[1])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vsub(a_, b_)); st4m<3>(VP[3], r_); }  // 003511e4 vsub.xy vf3,vf19,vf1
    ;  // 003511e8 nop 
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[5])); const I4 b_ = cop4(ld4(VP[21])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vmul(a_, b_)); st4m<3>(VP[9], r_); }  // 003511ec vmul.xy vf9,vf5,vf21
    ;  // 003511f0 nop 
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[2])); const I4 b_ = cop4(ld4(VP[8])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vsub(a_, b_)); st4m<3>(VP[6], r_); }  // 003511f4 vsub.xy vf6,vf2,vf8
    ;  // 003511f8 nop 
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[2])); const I4 b_ = cop4(ld4(VP[7])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vadd(a_, b_)); st4m<3>(VP[8], r_); }  // 003511fc vadd.xy vf8,vf2,vf7
    ;  // 00351200 nop 
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[1])); const I4 b_ = cop4(ld4(VP[23])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vsub(a_, b_)); st4m<3>(VP[4], r_); }  // 00351204 vsub.xy vf4,vf1,vf23
    ;  // 00351208 nop 
    { VUState& s = VS; using namespace vun; const uint32_t r2 = fmax_u(VP[0].u[2], VP[2].u[2]); VP[1].u[2] = r2; }  // 0035120c vmax.z vf1,vf0,vf2
    ;  // 00351210 nop 
    { const VUState& s = VS; c.gpr[1].lo = (static_cast<uint64_t>(VP[3].u[1]) << 32) | VP[3].u[0]; c.gpr[1].hi = (static_cast<uint64_t>(VP[3].u[3]) << 32) | VP[3].u[2]; }  // 00351214 qmfc2 at,vf3
    ;  // 00351218 nop 
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[5])); const I4 b_ = cop4(ld4(VP[6])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vsub(a_, b_)); st4m<3>(VP[7], r_); }  // 0035121c vsub.xy vf7,vf5,vf6
    I_LUI(c, 5, 0x4000u);  // 00351220 lui a1,0x4000
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[9])); const I4 b_ = cop4(ld4(VP[8])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vsub(a_, b_)); st4m<3>(VP[8], r_); }  // 00351224 vsub.xy vf8,vf9,vf8
    I_DSLL32(c, 2, 1, 0);  // 00351228 dsll32 v0,at,0x0
    br = B_LTZ(c, 1);  // 0035122c bltz at,0x0035115c /00351230 qmfc2 a0,vf4
    { const VUState& s = VS; c.gpr[4].lo = (static_cast<uint64_t>(VP[4].u[1]) << 32) | VP[4].u[0]; c.gpr[4].hi = (static_cast<uint64_t>(VP[4].u[3]) << 32) | VP[4].u[2]; }
    if (br) { goto L_0035115c; }
    br = B_GEZ(c, 2);  // 00351234 bgez v0,0x0035115c /00351238 vmr32.xy vf1,vf1
    { VUState& s = VS; const uint32_t f[4] = {VP[1].u[0], VP[1].u[1], VP[1].u[2], VP[1].u[3]}; VP[1].u[0] = f[1]; VP[1].u[1] = f[2]; }
    if (br) { goto L_0035115c; }
    { VUState& s = VS; using namespace vun; const uint32_t r0 = ftoi(VP[3].u[0], 4096.0f); const uint32_t r1 = ftoi(VP[3].u[1], 4096.0f); VP[3].u[0] = r0; VP[3].u[1] = r1; }  // 0035123c vftoi12.xy vf3,vf3
    I_LHU(c, 10, 20, 24);  // 00351240 lhu t2,0x18(s4)
    { const VUState& s = VS; c.gpr[2].lo = (static_cast<uint64_t>(VP[7].u[1]) << 32) | VP[7].u[0]; c.gpr[2].hi = (static_cast<uint64_t>(VP[7].u[3]) << 32) | VP[7].u[2]; }  // 00351244 qmfc2 v0,vf7
    I_DADDU(c, 5, 5, 5);  // 00351248 daddu a1,a1,a1
    { const VUState& s = VS; c.gpr[3].lo = (static_cast<uint64_t>(VP[8].u[1]) << 32) | VP[8].u[0]; c.gpr[3].hi = (static_cast<uint64_t>(VP[8].u[3]) << 32) | VP[8].u[2]; }  // 0035124c qmfc2 v1,vf8
    I_XOR(c, 4, 4, 5);  // 00351250 xor a0,a0,a1
    br = B_LTZ(c, 2);  // 00351254 bltz v0,0x0035115c /00351258 dsll32 v0,v0,0x0
    I_DSLL32(c, 2, 2, 0);
    if (br) { goto L_0035115c; }
    br = B_LTZ(c, 2);  // 0035125c bltz v0,0x0035115c /00351260 or v1,v1,a0
    I_OR(c, 3, 3, 4);
    if (br) { goto L_0035115c; }
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[1])); const I4 b_ = cop4(VUN_BC(ld4(VP[24]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(VP[2], r_); }  // 00351264 vmulw.x vf2,vf1,vf24
    vp_lqc2(c, VP, 4, 19, 48);  // 00351268 lqc2 vf4,0x30(s3)
    I_LBU(c, 1, 20, 27);  // 0035126c lbu at,0x1b(s4)
    ;  // 00351270 nop 
    I_LHU(c, 2, 20, 30);  // 00351274 lhu v0,0x1e(s4)
    ;  // 00351278 nop 
    br = B_NE(c, 1, 0);  // 0035127c bne at,zero,0x0035128c /00351280 ori at,zero,0xffff
    I_ORI(c, 1, 0, 0xffffu);
    if (br) { goto L_0035128c; }
    br = B_EQ(c, 1, 2);  // 00351284 beq at,v0,0x003512ac /00351288 nop
    ;
    if (br) { goto L_003512ac; }
L_0035128c:;
    I_LW(c, 1, 31, 16268);  // 0035128c lw at,0x3f8c(ra)
    I_ADDI(c, 2, 31, 13822);  // 00351290 addi v0,ra,0x35fe
    br = B_EQ(c, 1, 2);  // 00351294 beq at,v0,0x003512ac /00351298 nop
    ;
    if (br) { goto L_003512ac; }
    I_SH(c, 10, 1, 0);  // 0035129c sh t2,0x0(at)
    I_ADDI(c, 1, 1, 2);  // 003512a0 addi at,at,0x2
    I_SW(c, 1, 31, 16268);  // 003512a4 sw at,0x3f8c(ra)
    ;  // 003512a8 nop 
L_003512ac:;
    br = B_LTZ(c, 3);  // 003512ac bltz v1,0x003514f0 /003512b0 dsll32 v1,v1,0x0
    I_DSLL32(c, 3, 3, 0);
    if (br) { goto L_003514f0; }
    br = B_LTZ(c, 3);  // 003512b4 bltz v1,0x003514f0 /003512b8 vftoi12.y vf5,vf1
    { VUState& s = VS; using namespace vun; const uint32_t r1 = ftoi(VP[1].u[1], 4096.0f); VP[5].u[1] = r1; }
    if (br) { goto L_003514f0; }
    br = B_EQ(c, 14, 0);  // 003512bc beq t6,zero,0x00351374 /003512c0 qmfc2 v1,vf3
    { const VUState& s = VS; c.gpr[3].lo = (static_cast<uint64_t>(VP[3].u[1]) << 32) | VP[3].u[0]; c.gpr[3].hi = (static_cast<uint64_t>(VP[3].u[3]) << 32) | VP[3].u[2]; }
    if (br) { goto L_00351374; }
    I_LBU(c, 1, 20, 23);  // 003512c4 lbu at,0x17(s4)
    world_lod_shrub_far_inst(c);  // (host: the instance's far-variant switch distance scaled, world_lod.cpp)
    ;  // 003512c8 nop 
    I_ORI(c, 3, 0, 0x8000u);  // 003512cc ori v1,zero,0x8000
    I_ORI(c, 6, 0, 0x8000u);  // 003512d0 ori a2,zero,0x8000
    br = B_EQ(c, 1, 0);  // 003512d4 beq at,zero,0x00351304 /003512d8 dsll32 v1,v1,0x0
    I_DSLL32(c, 3, 3, 0);
    if (br) { goto L_00351304; }
    { const VUState& s = VS; c.gpr[2].lo = (static_cast<uint64_t>(VP[5].u[1]) << 32) | VP[5].u[0]; c.gpr[2].hi = (static_cast<uint64_t>(VP[5].u[3]) << 32) | VP[5].u[2]; }  // 003512dc qmfc2 v0,vf5
    I_DSLL32(c, 1, 1, 12);  // 003512e0 dsll32 at,at,0xc
    I_ORI(c, 4, 0, 0x8000u);  // 003512e4 ori a0,zero,0x8000
    I_DADD(c, 3, 3, 1);  // 003512e8 dadd v1,v1,at
    I_DSUB(c, 6, 2, 1);  // 003512ec dsub a2,v0,at
    I_DSUB(c, 3, 3, 2);  // 003512f0 dsub v1,v1,v0
    br = B_LTZ(c, 6);  // 003512f4 bltz a2,0x00351374 /003512f8 dsra32 a2,a2,0x0
    I_DSRA32(c, 6, 6, 0);
    if (br) { goto L_00351374; }
    br = B_NE(c, 0, 0);  // 003512fc bne zero,zero,0x0035115c /00351300 pminw a2,a2,a0
    I_PMINW(c, 6, 6, 4);
    if (br) { goto L_0035115c; }
L_00351304:;
    I_SRL(c, 6, 6, 8);  // 00351304 srl a2,a2,0x8
    I_ADDI(c, 2, 0, 128);  // 00351308 addi v0,zero,0x80
    br = B_NE(c, 6, 2);  // 0035130c bne a2,v0,0x0035134c /00351310 lw at,0x3f6c(ra)
    I_LW(c, 1, 31, 16236);
    if (br) { goto L_0035134c; }
    { const VUState& s = VS; c.gpr[3].lo = (static_cast<uint64_t>(VP[3].u[1]) << 32) | VP[3].u[0]; c.gpr[3].hi = (static_cast<uint64_t>(VP[3].u[3]) << 32) | VP[3].u[2]; }  // 00351314 qmfc2 v1,vf3
    shrub_list_end(c, kFar);  // 00351318 addi v0,ra,0x2c00
    br = B_EQ(c, 1, 2);  // 0035131c beq at,v0,0x0035115c /00351320 dsra32 v1,v1,0x1
    I_DSRA32(c, 3, 3, 1);
    if (br) { goto L_0035115c; }
    I_ORI(c, 2, 0, 0x8000u);  // 00351324 ori v0,zero,0x8000
    I_ADDI(c, 16, 16, 1);  // 00351328 addi s0,s0,0x1
    I_PMINW(c, 3, 3, 2);  // 0035132c pminw v1,v1,v0
    I_SH(c, 10, 1, 0);  // 00351330 sh t2,0x0(at)
    I_SRL(c, 3, 3, 8);  // 00351334 srl v1,v1,0x8
    ;  // 00351338 nop 
    I_SH(c, 3, 1, 2);  // 0035133c sh v1,0x2(at)
    I_ADDI(c, 1, 1, 4);  // 00351340 addi at,at,0x4
    I_SW(c, 1, 31, 16236);  // 00351344 j 0x0035115c /00351348 sw at,0x3f6c(ra)
    goto L_0035115c;
L_0035134c:;
    shrub_list_end(c, kFar);  // 0035134c addi v0,ra,0x2c00
    ;  // 00351350 nop 
    br = B_EQ(c, 1, 2);  // 00351354 beq at,v0,0x0035115c /00351358 nop
    ;
    if (br) { goto L_0035115c; }
    I_SH(c, 6, 1, 2);  // 0035135c sh a2,0x2(at)
    I_ADDI(c, 16, 16, 1);  // 00351360 addi s0,s0,0x1
    I_SH(c, 10, 1, 0);  // 00351364 sh t2,0x0(at)
    I_ADDI(c, 1, 1, 4);  // 00351368 addi at,at,0x4
    I_SW(c, 1, 31, 16236);  // 0035136c sw at,0x3f6c(ra)
    ;  // 00351370 nop 
L_00351374:;
    { VUState& s = VS; using namespace vun; const uint32_t r0 = fmin_u(VP[2].u[0], VP[17].u[0]); VP[17].u[0] = r0; }  // 00351374 vmini.x vf17,vf2,vf17
    I_SRL(c, 4, 30, 4);  // 00351378 srl a0,s8,0x4
    I_DSRA32(c, 3, 3, 0);  // 0035137c dsra32 v1,v1,0x0
    I_ORI(c, 2, 0, 0x8000u);  // 00351380 ori v0,zero,0x8000
    I_SQ(c, 0, 29, 64);  // 00351384 sq zero,0x40(sp)
    I_PMINW(c, 3, 3, 2);  // 00351388 pminw v1,v1,v0
    br = B_NE(c, 3, 2);  // 0035138c bne v1,v0,0x003513b4 /00351390 sll a1,t2,0x13
    I_SLL(c, 5, 10, 19);
    if (br) { goto L_003513b4; }
    I_LW(c, 1, 31, 16232);  // 00351394 lw at,0x3f68(ra)
    shrub_list_end(c, kNear);  // 00351398 addi v0,ra,0x3000
    br = B_EQ(c, 1, 2);  // 0035139c beq at,v0,0x0035115c /003513a0 or a0,a0,a1
    I_OR(c, 4, 4, 5);
    if (br) { goto L_0035115c; }
    I_SW(c, 4, 1, 0);  // 003513a4 sw a0,0x0(at)
    I_ADDI(c, 1, 1, 4);  // 003513a8 addi at,at,0x4
    I_SW(c, 1, 31, 16232);  // 003513ac j 0x00351404 /003513b0 sw at,0x3f68(ra)
    goto L_00351404;
L_003513b4:;
    I_OR(c, 4, 4, 5);  // 003513b4 or a0,a0,a1
    I_LW(c, 5, 31, 16264);  // 003513b8 lw a1,0x3f88(ra)
    I_SLL(c, 6, 10, 6);  // 003513bc sll a2,t2,0x6
    I_SLL(c, 7, 10, 5);  // 003513c0 sll a3,t2,0x5
    I_ADD(c, 6, 6, 7);  // 003513c4 add a2,a2,a3
    I_SRL(c, 3, 3, 8);  // 003513c8 srl v1,v1,0x8
    I_ADD(c, 5, 5, 6);  // 003513cc add a1,a1,a2
    I_LW(c, 5, 5, 0);  // 003513d0 lw a1,0x0(a1)
    br = B_NE(c, 0, 0);  // 003513d4 bne zero,zero,0x0035115c /003513d8 pextlb a1,zero,a1
    I_PEXTLB(c, 5, 0, 5);
    if (br) { goto L_0035115c; }
    I_PEXTLH(c, 5, 0, 5);  // 003513dc pextlh a1,zero,a1
    I_LW(c, 1, 31, 16240);  // 003513e0 lw at,0x3f70(ra)
    I_SQ(c, 5, 29, 64);  // 003513e4 sq a1,0x40(sp)
    shrub_list_end(c, kFading);  // 003513e8 addi v0,ra,0x3b00
    br = B_EQ(c, 1, 2);  // 003513ec beq at,v0,0x0035115c /003513f0 sw v1,0x4c(sp)
    I_SW(c, 3, 29, 76);
    if (br) { goto L_0035115c; }
    I_SW(c, 4, 1, 0);  // 003513f4 sw a0,0x0(at)
    I_ADDI(c, 1, 1, 4);  // 003513f8 addi at,at,0x4
    I_SW(c, 1, 31, 16240);  // 003513fc sw at,0x3f70(ra)
    I_ADDI(c, 18, 18, 1);  // 00351400 addi s2,s2,0x1
L_00351404:;
    vp_lqc2(c, VP, 1, 19, 0);  // 00351404 lqc2 vf1,0x0(s3)
    I_ADDI(c, 7, 19, 0);  // 00351408 addi a3,s3,0x0
    vp_lqc2(c, VP, 2, 19, 16);  // 0035140c lqc2 vf2,0x10(s3)
    ;  // 00351410 nop 
    vp_lqc2(c, VP, 3, 19, 32);  // 00351414 lqc2 vf3,0x20(s3)
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[1])); const I4 b_ = cop4(VUN_BC(ld4(VP[4]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(VP[1], r_); }  // 00351418 vmulw.xyz vf1,vf1,vf4
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[2])); const I4 b_ = cop4(VUN_BC(ld4(VP[4]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(VP[2], r_); }  // 0035141c vmulw.xyz vf2,vf2,vf4
    I_LW(c, 1, 31, 16284);  // 00351420 lw at,0x3f9c(ra)
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[3])); const I4 b_ = cop4(VUN_BC(ld4(VP[4]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(VP[3], r_); }  // 00351424 vmulw.xyz vf3,vf3,vf4
    I_ADDI(c, 29, 29, 80);  // 00351428 addi sp,sp,0x50
    br = B_NE(c, 1, 0);  // 0035142c bne at,zero,0x00351540 /00351430 vsub.xyz vf4,vf4,vf24
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[4])); const I4 b_ = cop4(ld4(VP[24])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(VP[4], r_); }
    if (br) { goto L_00351540; }
L_00351434:;
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[28])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[kVpAcc], r_); }  // 00351434 vmulax.xyzw ACC,vf28,vf1
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[29])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 00351438 vmadday.xyzw ACC,vf29,vf1
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[30])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 0035143c vmaddaz.xyzw ACC,vf30,vf1
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[31])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 0)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[1], r_); }  // 00351440 vmaddx.xyzw vf1,vf31,vf0
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[4])); const I4 b_ = cop4(VUN_BC(ld4(VP[24]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(VP[4], r_); }  // 00351444 vmulw.xyz vf4,vf4,vf24
    I_ADDI(c, 30, 30, 80);  // 00351448 addi s8,s8,0x50
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[28])); const I4 b_ = cop4(VUN_BC(ld4(VP[2]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[kVpAcc], r_); }  // 0035144c vmulax.xyzw ACC,vf28,vf2
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[29])); const I4 b_ = cop4(VUN_BC(ld4(VP[2]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 00351450 vmadday.xyzw ACC,vf29,vf2
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[30])); const I4 b_ = cop4(VUN_BC(ld4(VP[2]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 00351454 vmaddaz.xyzw ACC,vf30,vf2
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[31])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 0)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[2], r_); }  // 00351458 vmaddx.xyzw vf2,vf31,vf0
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[28])); const I4 b_ = cop4(VUN_BC(ld4(VP[3]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[kVpAcc], r_); }  // 0035145c vmulax.xyzw ACC,vf28,vf3
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[29])); const I4 b_ = cop4(VUN_BC(ld4(VP[3]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 00351460 vmadday.xyzw ACC,vf29,vf3
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[30])); const I4 b_ = cop4(VUN_BC(ld4(VP[3]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 00351464 vmaddaz.xyzw ACC,vf30,vf3
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[31])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 0)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[3], r_); }  // 00351468 vmaddx.xyzw vf3,vf31,vf0
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[28])); const I4 b_ = cop4(VUN_BC(ld4(VP[4]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[kVpAcc], r_); }  // 0035146c vmulax.xyzw ACC,vf28,vf4
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[29])); const I4 b_ = cop4(VUN_BC(ld4(VP[4]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 00351470 vmadday.xyzw ACC,vf29,vf4
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[30])); const I4 b_ = cop4(VUN_BC(ld4(VP[4]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 00351474 vmaddaz.xyzw ACC,vf30,vf4
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[31])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 3)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[4], r_); }  // 00351478 vmaddw.xyzw vf4,vf31,vf0
    vp_sqc2(c, VP, 1, 29, -80);  // 0035147c sqc2 vf1,-0x50(sp)
    ;  // 00351480 nop 
    vp_sqc2(c, VP, 2, 29, -64);  // 00351484 sqc2 vf2,-0x40(sp)
    I_ANDI(c, 1, 29, 0x600u);  // 00351488 andi at,sp,0x600
    vp_sqc2(c, VP, 3, 29, -48);  // 0035148c sqc2 vf3,-0x30(sp)
    I_ADDI(c, 2, 0, 1536);  // 00351490 addi v0,zero,0x600
    br = B_NE(c, 1, 2);  // 00351494 bne at,v0,0x0035115c /00351498 sqc2 vf4,-0x20(sp)
    vp_sqc2(c, VP, 4, 29, -32);
    if (br) { goto L_0035115c; }
    I_ANDI(c, 1, 29, 0x7ffu);  // 0035149c andi at,sp,0x7ff
    I_LUI(c, 4, 0x1000u);  // 003514a0 lui a0,0x1000
    I_ORI(c, 4, 4, 0xd000u);  // 003514a4 ori a0,a0,0xd000
    I_SUB(c, 2, 29, 1);  // 003514a8 sub v0,sp,at
L_003514ac:;
    I_LW(c, 3, 4, 0);  // 003514ac lw v1,0x0(a0)
    I_ANDI(c, 3, 3, 0x100u);  // 003514b0 andi v1,v1,0x100
    ;  // 003514b4 nop 
    ;  // 003514b8 nop 
    ;  // 003514bc nop 
    br = B_NE(c, 3, 0);  // 003514c0 bne v1,zero,0x003514ac /003514c4 nop
    ;
    if (br) { goto L_003514ac; }
    I_SW(c, 2, 4, 128);  // 003514c8 sw v0,0x80(a0)
    I_SUB(c, 2, 30, 1);  // 003514cc sub v0,s8,at
    I_SW(c, 2, 4, 16);  // 003514d0 sw v0,0x10(a0)
    I_SRL(c, 2, 1, 4);  // 003514d4 srl v0,at,0x4
    I_SW(c, 2, 4, 32);  // 003514d8 sw v0,0x20(a0)
    I_ORI(c, 2, 0, 0x100u);  // 003514dc ori v0,zero,0x100
    I_SW(c, 2, 4, 0);  // 003514e0 sw v0,0x0(a0)
    I_SUB(c, 29, 29, 1);  // 003514e4 sub sp,sp,at
    I_XORI(c, 29, 29, 0x800u);  // 003514e8 j 0x0035115c /003514ec xori sp,sp,0x800
    goto L_0035115c;
L_003514f0:;
    I_LW(c, 1, 31, 16244);  // 003514f0 lw at,0x3f74(ra)
    shrub_list_end(c, kEdge);  // 003514f4 addi v0,ra,0x3f00
    { VUState& s = VS; using namespace vun; const uint32_t r0 = fmin_u(VP[2].u[0], VP[17].u[0]); VP[17].u[0] = r0; }  // 003514f8 vmini.x vf17,vf2,vf17
    ;  // 003514fc nop 
    br = B_EQ(c, 1, 2);  // 00351500 beq at,v0,0x0035115c /00351504 lw v1,0x3f78(ra)
    I_LW(c, 3, 31, 16248);
    if (br) { goto L_0035115c; }
    I_ANDI(c, 4, 20, 0xfffu);  // 00351508 andi a0,s4,0xfff
    I_ADDI(c, 17, 17, 1);  // 0035150c addi s1,s1,0x1
    I_ADD(c, 3, 3, 4);  // 00351510 add v1,v1,a0
    ;  // 00351514 nop 
    I_SW(c, 3, 1, 0);  // 00351518 sw v1,0x0(at)
    I_ADDI(c, 1, 1, 4);  // 0035151c addi at,at,0x4
    I_SW(c, 1, 31, 16244);  // 00351520 j 0x0035115c /00351524 sw at,0x3f74(ra)
    goto L_0035115c;
L_00351528:;
    I_ADDI(c, 20, 20, -32);  // 00351528 addi s4,s4,-0x20
    ;  // 0035152c nop 
    ;  // 00351530 j 0x0035115c /00351534 nop
    goto L_0035115c;
L_00351538:;
    ;  // 00351538 j 0x0035110c /0035153c nop
    goto L_0035110c;
L_00351540:;
    I_ORI(c, 6, 31, 0x3c00u);  // 00351540 ori a2,ra,0x3c00
    vp_lqc2(c, VP, 9, 6, 16);  // 00351544 lqc2 vf9,0x10(a2)
    vp_lqc2(c, VP, 8, 6, 0);  // 00351548 lqc2 vf8,0x0(a2)
    I_LW(c, 5, 6, 32);  // 0035154c lw a1,0x20(a2)
    I_SRL(c, 1, 1, 1);  // 00351550 srl at,at,0x1
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[0])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(VP[11], r_); }  // 00351554 vaddw.x vf11,vf0,vf0
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[4])); const I4 b_ = cop4(ld4(VP[4])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(VP[12], r_); }  // 00351558 vmul.xyz vf12,vf4,vf4
    I_ORI(c, 6, 31, 0x3b00u);  // 0035155c ori a2,ra,0x3b00
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[12])); const I4 b_ = cop4(VUN_BC(ld4(VP[12]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(VP[kVpAcc], r_); }  // 00351560 vadday.x ACC,vf12,vf12
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[11])); const I4 b_ = cop4(VUN_BC(ld4(VP[12]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(VP[12], r_); }  // 00351564 vmaddz.x vf12,vf11,vf12
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[9])); const I4 b_ = cop4(VUN_BC(ld4(VP[12]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vsub(a_, b_)); }  // 00351568 vsubx.y vf0,vf9,vf12
    VS;  // 0035156c vnop 
    VS;  // 00351570 vnop 
    VS;  // 00351574 vnop 
    VS;  // 00351578 vnop 
    rc::cop2(c, 0x48448800u);  // 0035157c cfc2 a0,vc1
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[12])); const I4 b_ = cop4(VUN_BC(ld4(VP[9]), 2)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(VP[12], r_); }  // 00351580 vmulz.x vf12,vf12,vf9
    I_ANDI(c, 4, 4, 0x40u);  // 00351584 andi a0,a0,0x40
    br = B_NE(c, 4, 0);  // 00351588 bne a0,zero,0x003516b0 /0035158c vsubx.w vf12,vf0,vf12
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[0])); const I4 b_ = cop4(VUN_BC(ld4(VP[12]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vsub(a_, b_)); st4m<8>(VP[12], r_); }
    if (br) { goto L_003516b0; }
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[0])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[5], r_); }  // 00351590 vmulx.xyzw vf5,vf0,vf0
    I_SLL(c, 2, 7, 6);  // 00351594 sll v0,a3,0x6
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[0])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[6], r_); }  // 00351598 vmulx.xyzw vf6,vf0,vf0
    I_SLL(c, 4, 7, 1);  // 0035159c sll a0,a3,0x1
    { VUState& s = VS; const uint32_t f[4] = {VP[0].u[0], VP[0].u[1], VP[0].u[2], VP[0].u[3]}; VP[7].u[0] = f[1]; VP[7].u[1] = f[2]; VP[7].u[2] = f[3]; VP[7].u[3] = f[0]; }  // 003515a0 vmr32.xyzw vf7,vf0
    I_ADDU(c, 2, 2, 4);  // 003515a4 addu v0,v0,a0
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[5])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(VP[5], r_); }  // 003515a8 vaddw.x vf5,vf5,vf0
    I_ADDU(c, 2, 2, 7);  // 003515ac addu v0,v0,a3
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[6])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(a_, b_)); st4m<2>(VP[6], r_); }  // 003515b0 vaddw.y vf6,vf6,vf0
    I_SLL(c, 3, 7, 7);  // 003515b4 sll v1,a3,0x7
    I_SLL(c, 4, 7, 2);  // 003515b8 sll a0,a3,0x2
    I_SUBU(c, 3, 3, 4);  // 003515bc subu v1,v1,a0
    I_SUBU(c, 3, 3, 7);  // 003515c0 subu v1,v1,a3
    I_ADDU(c, 2, 2, 5);  // 003515c4 addu v0,v0,a1
    br = B_EQ(c, 1, 0);  // 003515c8 beq at,zero,0x003515d8 /003515cc addu v1,v1,a1
    I_ADDU(c, 3, 3, 5);
    if (br) { goto L_003515d8; }
    I_ADDU(c, 3, 3, 5);  // 003515d0 addu v1,v1,a1
    ;  // 003515d4 nop 
L_003515d8:;
    I_ANDI(c, 4, 2, 0xffu);  // 003515d8 andi a0,v0,0xff
    I_ADDU(c, 4, 4, 6);  // 003515dc addu a0,a0,a2
    I_LB(c, 4, 4, 0);  // 003515e0 lb a0,0x0(a0)
    I_SLL(c, 4, 4, 5);  // 003515e4 sll a0,a0,0x5
    { VUState& s = VS; const u128 g = c.gpr[4]; VP[10].u[0] = static_cast<uint32_t>(g.lo); VP[10].u[1] = static_cast<uint32_t>(g.lo >> 32); VP[10].u[2] = static_cast<uint32_t>(g.hi); VP[10].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 003515e8 qmtc2 a0,vf10
    { VUState& s = VS; using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(VP[10].u[0])) * (1.0f / 4096.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(VP[10].u[1])) * (1.0f / 4096.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(VP[10].u[2])) * (1.0f / 4096.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(VP[10].u[3])) * (1.0f / 4096.0f)); VP[10].u[0] = r0; VP[10].u[1] = r1; VP[10].u[2] = r2; VP[10].u[3] = r3; }  // 003515ec vitof12.xyzw vf10,vf10
    I_SRL(c, 4, 2, 1);  // 003515f0 srl a0,v0,0x1
    I_ANDI(c, 4, 4, 0xffu);  // 003515f4 andi a0,a0,0xff
    I_ADDU(c, 4, 4, 6);  // 003515f8 addu a0,a0,a2
    I_LB(c, 4, 4, 0);  // 003515fc lb a0,0x0(a0)
    I_SLL(c, 4, 4, 5);  // 00351600 sll a0,a0,0x5
    { VUState& s = VS; const u128 g = c.gpr[4]; VP[11].u[0] = static_cast<uint32_t>(g.lo); VP[11].u[1] = static_cast<uint32_t>(g.lo >> 32); VP[11].u[2] = static_cast<uint32_t>(g.hi); VP[11].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00351604 qmtc2 a0,vf11
    { VUState& s = VS; using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(VP[11].u[0])) * (1.0f / 4096.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(VP[11].u[1])) * (1.0f / 4096.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(VP[11].u[2])) * (1.0f / 4096.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(VP[11].u[3])) * (1.0f / 4096.0f)); VP[11].u[0] = r0; VP[11].u[1] = r1; VP[11].u[2] = r2; VP[11].u[3] = r3; }  // 00351608 vitof12.xyzw vf11,vf11
    ;  // 0035160c nop 
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[10])); const I4 b_ = cop4(ld4(VP[11])); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(VP[13], r_); }  // 00351610 vmul.x vf13,vf10,vf11
    I_ADDIU(c, 4, 3, 64);  // 00351614 addiu a0,v1,0x40
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[0])); const I4 b_ = cop4(VUN_BC(ld4(VP[9]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vsub(a_, b_)); st4m<8>(VP[13], r_); }  // 00351618 vsubx.w vf13,vf0,vf9
    I_ANDI(c, 4, 4, 0xffu);  // 0035161c andi a0,a0,0xff
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[13])); const I4 b_ = cop4(VUN_BC(ld4(VP[9]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(VP[13], r_); }  // 00351620 vmulx.x vf13,vf13,vf9
    I_ADDU(c, 4, 4, 6);  // 00351624 addu a0,a0,a2
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[13])); const I4 b_ = cop4(VUN_BC(ld4(VP[13]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(VP[13], r_); }  // 00351628 vaddw.x vf13,vf13,vf13
    I_LB(c, 4, 4, 0);  // 0035162c lb a0,0x0(a0)
    I_SLL(c, 4, 4, 5);  // 00351630 sll a0,a0,0x5
    { VUState& s = VS; const u128 g = c.gpr[4]; VP[10].u[0] = static_cast<uint32_t>(g.lo); VP[10].u[1] = static_cast<uint32_t>(g.lo >> 32); VP[10].u[2] = static_cast<uint32_t>(g.hi); VP[10].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00351634 qmtc2 a0,vf10
    { VUState& s = VS; using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(VP[10].u[0])) * (1.0f / 4096.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(VP[10].u[1])) * (1.0f / 4096.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(VP[10].u[2])) * (1.0f / 4096.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(VP[10].u[3])) * (1.0f / 4096.0f)); VP[10].u[0] = r0; VP[10].u[1] = r1; VP[10].u[2] = r2; VP[10].u[3] = r3; }  // 00351638 vitof12.xyzw vf10,vf10
    I_SRL(c, 4, 3, 1);  // 0035163c srl a0,v1,0x1
    I_ANDI(c, 4, 4, 0xffu);  // 00351640 andi a0,a0,0xff
    I_ADDU(c, 4, 4, 6);  // 00351644 addu a0,a0,a2
    I_LB(c, 4, 4, 0);  // 00351648 lb a0,0x0(a0)
    I_SLL(c, 4, 4, 5);  // 0035164c sll a0,a0,0x5
    { VUState& s = VS; const u128 g = c.gpr[4]; VP[11].u[0] = static_cast<uint32_t>(g.lo); VP[11].u[1] = static_cast<uint32_t>(g.lo >> 32); VP[11].u[2] = static_cast<uint32_t>(g.hi); VP[11].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00351650 qmtc2 a0,vf11
    { VUState& s = VS; using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(VP[11].u[0])) * (1.0f / 4096.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(VP[11].u[1])) * (1.0f / 4096.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(VP[11].u[2])) * (1.0f / 4096.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(VP[11].u[3])) * (1.0f / 4096.0f)); VP[11].u[0] = r0; VP[11].u[1] = r1; VP[11].u[2] = r2; VP[11].u[3] = r3; }  // 00351654 vitof12.xyzw vf11,vf11
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[13])); const I4 b_ = cop4(VUN_BC(ld4(VP[8]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(VP[13], r_); }  // 00351658 vmulx.x vf13,vf13,vf8
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[10])); const I4 b_ = cop4(VUN_BC(ld4(VP[8]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(VP[kVpAcc], r_); }  // 0035165c vmulay.x ACC,vf10,vf8
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[13])); const I4 b_ = cop4(VUN_BC(ld4(VP[8]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(VP[10], r_); }  // 00351660 vmaddz.x vf10,vf13,vf8
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[10])); const I4 b_ = cop4(VUN_BC(ld4(VP[12]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(VP[10], r_); }  // 00351664 vmulw.x vf10,vf10,vf12
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[11])); const I4 b_ = cop4(VUN_BC(ld4(VP[8]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(VP[kVpAcc], r_); }  // 00351668 vmulay.x ACC,vf11,vf8
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[13])); const I4 b_ = cop4(VUN_BC(ld4(VP[8]), 3)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(VP[11], r_); }  // 0035166c vmaddw.x vf11,vf13,vf8
    br = B_NE(c, 1, 0);  // 00351670 bne at,zero,0x00351680 /00351674 vmulw.x vf11,vf11,vf12
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[11])); const I4 b_ = cop4(VUN_BC(ld4(VP[12]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(VP[11], r_); }
    if (br) { goto L_00351680; }
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[10])); const I4 b_ = cop4(VUN_BC(ld4(VP[9]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(VP[10], r_); }  // 00351678 vmulw.x vf10,vf10,vf9
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[11])); const I4 b_ = cop4(VUN_BC(ld4(VP[9]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vmul(a_, b_)); st4m<1>(VP[11], r_); }  // 0035167c vmulw.x vf11,vf11,vf9
L_00351680:;
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[0])); const I4 b_ = cop4(VUN_BC(ld4(VP[10]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(VP[7], r_); }  // 00351680 vaddx.x vf7,vf0,vf10
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[0])); const I4 b_ = cop4(VUN_BC(ld4(VP[11]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(a_, b_)); st4m<2>(VP[7], r_); }  // 00351684 vaddx.y vf7,vf0,vf11
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[5])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(VP[kVpAcc], r_); }  // 00351688 vmulax.xyz ACC,vf5,vf1
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[6])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(VP[kVpAcc], r_); }  // 0035168c vmadday.xyz ACC,vf6,vf1
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[7])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(VP[1], r_); }  // 00351690 vmaddz.xyz vf1,vf7,vf1
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[5])); const I4 b_ = cop4(VUN_BC(ld4(VP[2]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(VP[kVpAcc], r_); }  // 00351694 vmulax.xyz ACC,vf5,vf2
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[6])); const I4 b_ = cop4(VUN_BC(ld4(VP[2]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(VP[kVpAcc], r_); }  // 00351698 vmadday.xyz ACC,vf6,vf2
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[7])); const I4 b_ = cop4(VUN_BC(ld4(VP[2]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(VP[2], r_); }  // 0035169c vmaddz.xyz vf2,vf7,vf2
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[5])); const I4 b_ = cop4(VUN_BC(ld4(VP[3]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(VP[kVpAcc], r_); }  // 003516a0 vmulax.xyz ACC,vf5,vf3
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[6])); const I4 b_ = cop4(VUN_BC(ld4(VP[3]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(VP[kVpAcc], r_); }  // 003516a4 vmadday.xyz ACC,vf6,vf3
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[7])); const I4 b_ = cop4(VUN_BC(ld4(VP[3]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(c_, vmul(a_, b_))); st4m<7>(VP[3], r_); }  // 003516a8 vmaddz.xyz vf3,vf7,vf3
    ;  // 003516ac nop 
L_003516b0:;
    I_LW(c, 7, 31, 16288);  // 003516b0 lw a3,0x3fa0(ra)
    ;  // 003516b4 nop 
    { const uint32_t to = W(c, 7);  // 003516b8 jr a3 /003516bc nop
      ;
  switch (to - F) {
  case 0x604u: goto L_00351434;
  case 0x1398u: goto L_003521c8;
  default: break; }
  if (to == ra0) { vp_store(VS, VP); return; }
  { vp_store(VS, VP); rc::bad(c, 0x0035258cu, to, "jr: not a return of this function"); vp_load(VS, VP); } { vp_store(VS, VP); return; } }
L_003516c0:;
    br = B_NE(c, 0, 0);  // 003516c0 bne zero,zero,0x003518dc /003516c4 pcpyud a0,s3,zero
    I_PCPYUD(c, 4, 19, 0);
    if (br) { goto L_003518dc; }
    br = B_EQ(c, 4, 30);  // 003516c8 beq a0,s8,0x003518dc /003516cc vftoi0.x vf17,vf17
    { VUState& s = VS; using namespace vun; const uint32_t r0 = ftoi(VP[17].u[0], 1.0f); VP[17].u[0] = r0; }
    if (br) { goto L_003518dc; }
    I_SRL(c, 1, 4, 4);  // 003516d0 srl at,a0,0x4
    I_SUB(c, 2, 30, 4);  // 003516d4 sub v0,s8,a0
    I_SLL(c, 2, 2, 16);  // 003516d8 sll v0,v0,0x10
    I_LW(c, 22, 31, 16232);  // 003516dc lw s6,0x3f68(ra)
    I_ADD(c, 3, 2, 1);  // 003516e0 add v1,v0,at
    I_SLL(c, 2, 25, 1);  // 003516e4 sll v0,t9,0x1
    I_ADD(c, 2, 31, 2);  // 003516e8 add v0,ra,v0
    ;  // 003516ec pref 0x0,0x40(t8)
    I_SH(c, 16, 2, 13824);  // 003516f0 sh s0,0x3600(v0)
    I_SLL(c, 1, 25, 2);  // 003516f4 sll at,t9,0x2
    I_SH(c, 17, 2, 15488);  // 003516f8 sh s1,0x3c80(v0)
    I_ADD(c, 1, 31, 1);  // 003516fc add at,ra,at
    I_SH(c, 18, 2, 13952);  // 00351700 sh s2,0x3680(v0)
    I_ADDI(c, 25, 25, 1);  // 00351704 addi t9,t9,0x1
    { const VUState& s = VS; c.gpr[2].lo = (static_cast<uint64_t>(VP[17].u[1]) << 32) | VP[17].u[0]; c.gpr[2].hi = (static_cast<uint64_t>(VP[17].u[3]) << 32) | VP[17].u[2]; }  // 00351708 qmfc2 v0,vf17
    c.set32(22, c.r32(22) - shrub_list(kNear));  // 0035170c sub s6,s6,ra
    shrub_block_note(c);  // (host)
    I_SW(c, 3, 1, 12288);  // 00351710 sw v1,0x3000(at)
    ;  // 00351714 addi s6,s6,-0x2c00
    I_SW(c, 2, 1, 12544);  // 00351718 sw v0,0x3100(at)
    I_SRL(c, 22, 22, 2);  // 0035171c srl s6,s6,0x2
    I_SH(c, 16, 24, 56);  // 00351720 sh s0,0x38(t8)
    I_ADD(c, 1, 18, 22);  // 00351724 add at,s2,s6
    I_SH(c, 17, 24, 54);  // 00351728 sh s1,0x36(t8)
    I_SH(c, 1, 24, 52);  // 0035172c sh at,0x34(t8)
    br = B_EQ(c, 22, 0);  // 00351730 beq s6,zero,0x0035109c /00351734 lhu s5,0x28(t8)
    I_LHU(c, 21, 24, 40);
    if (br) { goto L_0035109c; }
    I_ADDI(c, 20, 24, 64);  // 00351738 addi s4,t8,0x40
    ;  // 0035173c nop 
    I_SLL(c, 21, 21, 3);  // 00351740 sll s5,s5,0x3
    I_ADD(c, 21, 20, 21);  // 00351744 add s5,s4,s5
    I_LW(c, 7, 31, 16252);  // 00351748 lw a3,0x3f7c(ra)
    I_LW(c, 8, 31, 16256);  // 0035174c lw t0,0x3f80(ra)
    I_LW(c, 9, 31, 16260);  // 00351750 lw t1,0x3f84(ra)
    ;  // 00351754 nop 
    I_LQ(c, 10, 31, 16128);  // 00351758 lq t2,0x3f00(ra)
    I_LQ(c, 11, 31, 16144);  // 0035175c lq t3,0x3f10(ra)
    I_LQ(c, 12, 31, 16160);  // 00351760 lq t4,0x3f20(ra)
    I_LQ(c, 13, 31, 16176);  // 00351764 lq t5,0x3f30(ra)
    I_LQ(c, 14, 31, 16192);  // 00351768 lq t6,0x3f40(ra)
    I_LQ(c, 15, 31, 16208);  // 0035176c lq t7,0x3f50(ra)
L_00351770:;
    I_LW(c, 1, 20, 0);  // 00351770 lw at,0x0(s4)
    ;  // 00351774 nop 
    I_LW(c, 2, 20, 4);  // 00351778 lw v0,0x4(s4)
    I_ADDI(c, 20, 20, 8);  // 0035177c addi s4,s4,0x8
    I_SQ(c, 10, 29, 0);  // 00351780 sq t2,0x0(sp)
    ;  // 00351784 nop 
    I_SW(c, 1, 29, 4);  // 00351788 sw at,0x4(sp)
    I_SRL(c, 2, 2, 4);  // 0035178c srl v0,v0,0x4
    I_SH(c, 2, 29, 0);  // 00351790 sh v0,0x0(sp)
    I_ADDI(c, 30, 30, 16);  // 00351794 addi s8,s8,0x10
    I_SH(c, 7, 29, 8);  // 00351798 sh a3,0x8(sp)
    I_ADDI(c, 29, 29, 16);  // 0035179c addi sp,sp,0x10
    I_SQ(c, 11, 29, 0);  // 003517a0 sq t3,0x0(sp)
    I_ADDI(c, 30, 30, 16);  // 003517a4 addi s8,s8,0x10
    I_SH(c, 9, 29, 12);  // 003517a8 sh t1,0xc(sp)
    I_ADDI(c, 29, 29, 16);  // 003517ac addi sp,sp,0x10
    c.set32(6, shrub_list(kNear));  // 003517b0 addi a2,ra,0x2c00
    I_ADDI(c, 23, 22, 0);  // 003517b4 addi s7,s6,0x0
L_003517b8:;
    I_ADDI(c, 1, 0, 5);  // 003517b8 addi at,zero,0x5
    I_ADDI(c, 5, 8, 1);  // 003517bc addi a1,t0,0x1
    br = B_EQ(c, 23, 0);  // 003517c0 beq s7,zero,0x003518b4 /003517c4 pminw a0,s7,at
    I_PMINW(c, 4, 23, 1);
    if (br) { goto L_003518b4; }
    I_SQ(c, 12, 29, 0);  // 003517c8 sq t4,0x0(sp)
    I_SUB(c, 23, 23, 4);  // 003517cc sub s7,s7,a0
    I_SH(c, 8, 29, 8);  // 003517d0 sh t0,0x8(sp)
    I_ADDI(c, 30, 30, 16);  // 003517d4 addi s8,s8,0x10
    I_SW(c, 4, 29, 12);  // 003517d8 sw a0,0xc(sp)
    I_ADDI(c, 29, 29, 16);  // 003517dc addi sp,sp,0x10
L_003517e0:;
    I_LW(c, 1, 6, 0);  // 003517e0 lw at,0x0(a2)
    I_ADDI(c, 6, 6, 4);  // 003517e4 addi a2,a2,0x4
    I_SQ(c, 13, 29, 0);  // 003517e8 sq t5,0x0(sp)
    I_ADDI(c, 4, 4, -1);  // 003517ec addi a0,a0,-0x1
    I_SLL(c, 2, 1, 13);  // 003517f0 sll v0,at,0xd
    I_SRL(c, 1, 1, 19);  // 003517f4 srl at,at,0x13
    I_SH(c, 5, 29, 12);  // 003517f8 sh a1,0xc(sp)
    I_SRL(c, 2, 2, 9);  // 003517fc srl v0,v0,0x9
    I_SW(c, 2, 29, 4);  // 00351800 sw v0,0x4(sp)
    I_ADDI(c, 3, 5, 4);  // 00351804 addi v1,a1,0x4
    I_DSLL32(c, 2, 1, 6);  // 00351808 dsll32 v0,at,0x6
    I_DSLL32(c, 1, 1, 5);  // 0035180c dsll32 at,at,0x5
    I_DADD(c, 1, 1, 2);  // 00351810 dadd at,at,v0
    I_ADDI(c, 5, 5, 28);  // 00351814 addi a1,a1,0x1c
    I_SQ(c, 15, 29, 16);  // 00351818 sq t7,0x10(sp)
    I_DADD(c, 1, 1, 15);  // 0035181c dadd at,at,t7
    I_ORI(c, 3, 3, 0x4000u);  // 00351820 ori v1,v1,0x4000
    I_SD(c, 1, 29, 16);  // 00351824 sd at,0x10(sp)
    I_SH(c, 3, 29, 28);  // 00351828 sh v1,0x1c(sp)
    I_ADDI(c, 30, 30, 32);  // 0035182c addi s8,s8,0x20
    br = B_NE(c, 4, 0);  // 00351830 bne a0,zero,0x003517e0 /00351834 addi sp,sp,0x20
    I_ADDI(c, 29, 29, 32);
    if (br) { goto L_003517e0; }
    I_SQ(c, 14, 29, 0);  // 00351838 sq t6,0x0(sp)
    I_ADDI(c, 29, 29, 16);  // 0035183c addi sp,sp,0x10
    I_ADDI(c, 1, 0, 617);  // 00351840 addi at,zero,0x269
    I_ADDI(c, 2, 0, 38);  // 00351844 addi v0,zero,0x26
    I_SUB(c, 8, 1, 8);  // 00351848 sub t0,at,t0
    I_SUB(c, 9, 2, 9);  // 0035184c sub t1,v0,t1
    I_ANDI(c, 1, 29, 0x600u);  // 00351850 andi at,sp,0x600
    I_ADDI(c, 2, 0, 1536);  // 00351854 addi v0,zero,0x600
    br = B_NE(c, 1, 2);  // 00351858 bne at,v0,0x003517b8 /0035185c addi s8,s8,0x10
    I_ADDI(c, 30, 30, 16);
    if (br) { goto L_003517b8; }
    I_ANDI(c, 1, 29, 0x7ffu);  // 00351860 andi at,sp,0x7ff
    I_LUI(c, 4, 0x1000u);  // 00351864 lui a0,0x1000
    I_ORI(c, 4, 4, 0xd000u);  // 00351868 ori a0,a0,0xd000
    I_SUB(c, 2, 29, 1);  // 0035186c sub v0,sp,at
L_00351870:;
    I_LW(c, 3, 4, 0);  // 00351870 lw v1,0x0(a0)
    I_ANDI(c, 3, 3, 0x100u);  // 00351874 andi v1,v1,0x100
    ;  // 00351878 nop 
    ;  // 0035187c nop 
    ;  // 00351880 nop 
    br = B_NE(c, 3, 0);  // 00351884 bne v1,zero,0x00351870 /00351888 nop
    ;
    if (br) { goto L_00351870; }
    I_SW(c, 2, 4, 128);  // 0035188c sw v0,0x80(a0)
    I_SUB(c, 2, 30, 1);  // 00351890 sub v0,s8,at
    I_SW(c, 2, 4, 16);  // 00351894 sw v0,0x10(a0)
    I_SRL(c, 2, 1, 4);  // 00351898 srl v0,at,0x4
    I_SW(c, 2, 4, 32);  // 0035189c sw v0,0x20(a0)
    I_ORI(c, 2, 0, 0x100u);  // 003518a0 ori v0,zero,0x100
    I_SW(c, 2, 4, 0);  // 003518a4 sw v0,0x0(a0)
    I_SUB(c, 29, 29, 1);  // 003518a8 sub sp,sp,at
    I_XORI(c, 29, 29, 0x800u);  // 003518ac j 0x003517b8 /003518b0 xori sp,sp,0x800
    goto L_003517b8;
L_003518b4:;
    I_ADDI(c, 1, 0, 122);  // 003518b4 addi at,zero,0x7a
    ;  // 003518b8 nop 
    br = B_NE(c, 20, 21);  // 003518bc bne s4,s5,0x00351770 /003518c0 sub a3,at,a3
    I_SUB(c, 7, 1, 7);
    if (br) { goto L_00351770; }
    I_SW(c, 7, 31, 16252);  // 003518c4 sw a3,0x3f7c(ra)
    I_SW(c, 8, 31, 16256);  // 003518c8 sw t0,0x3f80(ra)
    I_SW(c, 9, 31, 16260);  // 003518cc j 0x0035109c /003518d0 sw t1,0x3f84(ra)
    goto L_0035109c;
L_003518d4:;
    I_SLL(c, 23, 23, 6);  // 003518d4 sll s7,s7,0x6
    I_ADD(c, 19, 19, 23);  // 003518d8 add s3,s3,s7
L_003518dc:;
    I_ADDI(c, 29, 29, -16);  // 003518dc addi sp,sp,-0x10
    I_SLL(c, 2, 25, 1);  // 003518e0 sll v0,t9,0x1
    I_ADD(c, 2, 31, 2);  // 003518e4 add v0,ra,v0
    I_ADDI(c, 30, 30, -16);  // 003518e8 addi s8,s8,-0x10
    I_SH(c, 16, 24, 56);  // 003518ec sh s0,0x38(t8)
    I_SH(c, 17, 24, 54);  // 003518f0 sh s1,0x36(t8)
    I_SH(c, 0, 24, 52);  // 003518f4 sh zero,0x34(t8)
    ;  // 003518f8 nop 
    I_SH(c, 16, 2, 13824);  // 003518fc sh s0,0x3600(v0)
    I_SLL(c, 1, 25, 2);  // 00351900 sll at,t9,0x2
    I_SH(c, 17, 2, 15488);  // 00351904 sh s1,0x3c80(v0)
    I_ADD(c, 1, 31, 1);  // 00351908 add at,ra,at
    I_SH(c, 18, 2, 13952);  // 0035190c sh s2,0x3680(v0)
    I_ADDI(c, 25, 25, 1);  // 00351910 addi t9,t9,0x1
    I_SW(c, 0, 1, 12288);  // 00351914 sw zero,0x3000(at)
    ;  // 00351918 nop 
    { const VUState& s = VS; c.gpr[2].lo = (static_cast<uint64_t>(VP[17].u[1]) << 32) | VP[17].u[0]; c.gpr[2].hi = (static_cast<uint64_t>(VP[17].u[3]) << 32) | VP[17].u[2]; }  // 0035191c qmfc2 v0,vf17
    ;  // 00351920 nop 
    I_SW(c, 2, 1, 12544);  // 00351924 j 0x0035109c /00351928 sw v0,0x3100(at)
    goto L_0035109c;
L_0035192c:;
    c.set32(1, static_cast<int32_t>(hi((G.shrub_chain_tmpl + 0x40))));  // 0035192c lui at,0x1b
    I_ADDIU(c, 1, 1, lo((G.shrub_chain_tmpl + 0x40)));  // 00351930 addiu at,at,-0x3740
    I_LQ(c, 2, 1, 0);  // 00351934 lq v0,0x0(at)
    I_LQ(c, 3, 1, 16);  // 00351938 lq v1,0x10(at)
    I_LQ(c, 4, 1, 32);  // 0035193c lq a0,0x20(at)
    I_SQ(c, 2, 29, 0);  // 00351940 sq v0,0x0(sp)
    I_SQ(c, 3, 29, 16);  // 00351944 sq v1,0x10(sp)
    I_SQ(c, 4, 29, 32);  // 00351948 sq a0,0x20(sp)
    I_ADDI(c, 29, 29, 48);  // 0035194c addi sp,sp,0x30
    I_ADDI(c, 30, 30, 48);  // 00351950 addi s8,s8,0x30
    I_ADDI(c, 25, 0, 0);  // 00351954 addi t9,zero,0x0
    c.set32(19, static_cast<int32_t>(hi(G.shrub_classes)));  // 00351958 lui s3,0x22
    I_ADDIU(c, 19, 19, lo(G.shrub_classes));  // 0035195c addiu s3,s3,-0xee0
    I_LW(c, 18, 31, 16224);  // 00351960 lw s2,0x3f60(ra)
    I_ADDI(c, 17, 31, 13952);  // 00351964 addi s1,ra,0x3680
    c.set32(16, shrub_list(kFading));  // 00351968 addi s0,ra,0x3700
    I_LW(c, 7, 31, 16252);  // 0035196c lw a3,0x3f7c(ra)
    I_LW(c, 8, 31, 16256);  // 00351970 lw t0,0x3f80(ra)
    I_LW(c, 9, 31, 16260);  // 00351974 lw t1,0x3f84(ra)
    ;  // 00351978 nop 
    I_LQ(c, 10, 31, 16128);  // 0035197c lq t2,0x3f00(ra)
    I_LQ(c, 11, 31, 16144);  // 00351980 lq t3,0x3f10(ra)
    I_LQ(c, 12, 31, 16160);  // 00351984 lq t4,0x3f20(ra)
    I_LQ(c, 13, 31, 16176);  // 00351988 lq t5,0x3f30(ra)
    I_LQ(c, 14, 31, 16192);  // 0035198c lq t6,0x3f40(ra)
    I_LQ(c, 15, 31, 16208);  // 00351990 lq t7,0x3f50(ra)
L_00351994:;
    br = B_EQ(c, 25, 18);  // 00351994 beq t9,s2,0x00351b2c /00351998 lhu s6,0x0(s1)
    I_LHU(c, 22, 17, 0);
    if (br) { goto L_00351b2c; }
    I_ADDI(c, 25, 25, 1);  // 0035199c addi t9,t9,0x1
    I_ADDI(c, 17, 17, 2);  // 003519a0 addi s1,s1,0x2
    ;  // 003519a4 nop 
    br = B_EQ(c, 22, 0);  // 003519a8 beq s6,zero,0x00351994 /003519ac addi s3,s3,0x4
    I_ADDI(c, 19, 19, 4);
    if (br) { goto L_00351994; }
    I_LW(c, 24, 19, -4);  // 003519b0 lw t8,-0x4(s3)
    ;  // 003519b4 nop 
    I_ADDI(c, 20, 24, 64);  // 003519b8 addi s4,t8,0x40
    I_LHU(c, 21, 24, 40);  // 003519bc lhu s5,0x28(t8)
    I_SLL(c, 21, 21, 3);  // 003519c0 sll s5,s5,0x3
    I_ADD(c, 21, 20, 21);  // 003519c4 add s5,s4,s5
L_003519c8:;
    I_LW(c, 1, 20, 0);  // 003519c8 lw at,0x0(s4)
    ;  // 003519cc nop 
    I_LW(c, 2, 20, 4);  // 003519d0 lw v0,0x4(s4)
    I_ADDI(c, 20, 20, 8);  // 003519d4 addi s4,s4,0x8
    I_SQ(c, 10, 29, 0);  // 003519d8 sq t2,0x0(sp)
    ;  // 003519dc nop 
    I_SW(c, 1, 29, 4);  // 003519e0 sw at,0x4(sp)
    I_SRL(c, 2, 2, 4);  // 003519e4 srl v0,v0,0x4
    I_SH(c, 2, 29, 0);  // 003519e8 sh v0,0x0(sp)
    I_ADDI(c, 30, 30, 16);  // 003519ec addi s8,s8,0x10
    I_SH(c, 7, 29, 8);  // 003519f0 sh a3,0x8(sp)
    I_ADDI(c, 29, 29, 16);  // 003519f4 addi sp,sp,0x10
    I_SQ(c, 11, 29, 0);  // 003519f8 sq t3,0x0(sp)
    I_ADDI(c, 30, 30, 16);  // 003519fc addi s8,s8,0x10
    I_SH(c, 9, 29, 12);  // 00351a00 sh t1,0xc(sp)
    I_ADDI(c, 29, 29, 16);  // 00351a04 addi sp,sp,0x10
    I_ADDI(c, 23, 22, 0);  // 00351a08 addi s7,s6,0x0
    I_ADDI(c, 6, 16, 0);  // 00351a0c addi a2,s0,0x0
L_00351a10:;
    I_ADDI(c, 1, 0, 5);  // 00351a10 addi at,zero,0x5
    I_ADDI(c, 5, 8, 1);  // 00351a14 addi a1,t0,0x1
    br = B_EQ(c, 23, 0);  // 00351a18 beq s7,zero,0x00351b0c /00351a1c pminw a0,s7,at
    I_PMINW(c, 4, 23, 1);
    if (br) { goto L_00351b0c; }
    I_SQ(c, 12, 29, 0);  // 00351a20 sq t4,0x0(sp)
    I_SUB(c, 23, 23, 4);  // 00351a24 sub s7,s7,a0
    I_SH(c, 8, 29, 8);  // 00351a28 sh t0,0x8(sp)
    I_ADDI(c, 30, 30, 16);  // 00351a2c addi s8,s8,0x10
    I_SW(c, 4, 29, 12);  // 00351a30 sw a0,0xc(sp)
    I_ADDI(c, 29, 29, 16);  // 00351a34 addi sp,sp,0x10
L_00351a38:;
    I_LW(c, 1, 6, 0);  // 00351a38 lw at,0x0(a2)
    I_ADDI(c, 6, 6, 4);  // 00351a3c addi a2,a2,0x4
    I_SQ(c, 13, 29, 16);  // 00351a40 sq t5,0x10(sp)
    I_ADDI(c, 4, 4, -1);  // 00351a44 addi a0,a0,-0x1
    I_SLL(c, 2, 1, 13);  // 00351a48 sll v0,at,0xd
    I_SRL(c, 1, 1, 19);  // 00351a4c srl at,at,0x13
    I_SH(c, 5, 29, 28);  // 00351a50 sh a1,0x1c(sp)
    I_SRL(c, 2, 2, 9);  // 00351a54 srl v0,v0,0x9
    I_SW(c, 2, 29, 20);  // 00351a58 sw v0,0x14(sp)
    I_ADDI(c, 3, 5, 4);  // 00351a5c addi v1,a1,0x4
    I_DSLL32(c, 2, 1, 6);  // 00351a60 dsll32 v0,at,0x6
    I_DSLL32(c, 1, 1, 5);  // 00351a64 dsll32 at,at,0x5
    I_DADD(c, 1, 1, 2);  // 00351a68 dadd at,at,v0
    I_ADDI(c, 5, 5, 28);  // 00351a6c addi a1,a1,0x1c
    I_SQ(c, 15, 29, 0);  // 00351a70 sq t7,0x0(sp)
    I_DADD(c, 1, 1, 15);  // 00351a74 dadd at,at,t7
    I_ORI(c, 3, 3, 0x4000u);  // 00351a78 ori v1,v1,0x4000
    I_SD(c, 1, 29, 0);  // 00351a7c sd at,0x0(sp)
    I_SH(c, 3, 29, 12);  // 00351a80 sh v1,0xc(sp)
    I_ADDI(c, 30, 30, 32);  // 00351a84 addi s8,s8,0x20
    br = B_NE(c, 4, 0);  // 00351a88 bne a0,zero,0x00351a38 /00351a8c addi sp,sp,0x20
    I_ADDI(c, 29, 29, 32);
    if (br) { goto L_00351a38; }
    I_SQ(c, 14, 29, 0);  // 00351a90 sq t6,0x0(sp)
    I_ADDI(c, 29, 29, 16);  // 00351a94 addi sp,sp,0x10
    I_ADDI(c, 1, 0, 617);  // 00351a98 addi at,zero,0x269
    I_ADDI(c, 2, 0, 38);  // 00351a9c addi v0,zero,0x26
    I_SUB(c, 8, 1, 8);  // 00351aa0 sub t0,at,t0
    I_SUB(c, 9, 2, 9);  // 00351aa4 sub t1,v0,t1
    I_ANDI(c, 1, 29, 0x600u);  // 00351aa8 andi at,sp,0x600
    I_ADDI(c, 2, 0, 1536);  // 00351aac addi v0,zero,0x600
    br = B_NE(c, 1, 2);  // 00351ab0 bne at,v0,0x00351a10 /00351ab4 addi s8,s8,0x10
    I_ADDI(c, 30, 30, 16);
    if (br) { goto L_00351a10; }
    I_ANDI(c, 1, 29, 0x7ffu);  // 00351ab8 andi at,sp,0x7ff
    I_LUI(c, 4, 0x1000u);  // 00351abc lui a0,0x1000
    I_ORI(c, 4, 4, 0xd000u);  // 00351ac0 ori a0,a0,0xd000
    I_SUB(c, 2, 29, 1);  // 00351ac4 sub v0,sp,at
L_00351ac8:;
    I_LW(c, 3, 4, 0);  // 00351ac8 lw v1,0x0(a0)
    I_ANDI(c, 3, 3, 0x100u);  // 00351acc andi v1,v1,0x100
    ;  // 00351ad0 nop 
    ;  // 00351ad4 nop 
    ;  // 00351ad8 nop 
    br = B_NE(c, 3, 0);  // 00351adc bne v1,zero,0x00351ac8 /00351ae0 nop
    ;
    if (br) { goto L_00351ac8; }
    I_SW(c, 2, 4, 128);  // 00351ae4 sw v0,0x80(a0)
    I_SUB(c, 2, 30, 1);  // 00351ae8 sub v0,s8,at
    I_SW(c, 2, 4, 16);  // 00351aec sw v0,0x10(a0)
    I_SRL(c, 2, 1, 4);  // 00351af0 srl v0,at,0x4
    I_SW(c, 2, 4, 32);  // 00351af4 sw v0,0x20(a0)
    I_ORI(c, 2, 0, 0x100u);  // 00351af8 ori v0,zero,0x100
    I_SW(c, 2, 4, 0);  // 00351afc sw v0,0x0(a0)
    I_SUB(c, 29, 29, 1);  // 00351b00 sub sp,sp,at
    I_XORI(c, 29, 29, 0x800u);  // 00351b04 j 0x00351a10 /00351b08 xori sp,sp,0x800
    goto L_00351a10;
L_00351b0c:;
    I_ADDI(c, 1, 0, 122);  // 00351b0c addi at,zero,0x7a
    ;  // 00351b10 nop 
    br = B_NE(c, 20, 21);  // 00351b14 bne s4,s5,0x003519c8 /00351b18 sub a3,at,a3
    I_SUB(c, 7, 1, 7);
    if (br) { goto L_003519c8; }
    I_SLL(c, 1, 22, 2);  // 00351b1c sll at,s6,0x2
    ;  // 00351b20 nop 
    I_ADD(c, 16, 16, 1);  // 00351b24 j 0x00351994 /00351b28 add s0,s0,at
    goto L_00351994;
L_00351b2c:;
    I_SW(c, 7, 31, 16252);  // 00351b2c sw a3,0x3f7c(ra)
    I_SW(c, 8, 31, 16256);  // 00351b30 sw t0,0x3f80(ra)
    I_SW(c, 9, 31, 16260);  // 00351b34 sw t1,0x3f84(ra)
    ;  // 00351b38 nop 
    I_SQ(c, 0, 29, 0);  // 00351b3c sq zero,0x0(sp)
    I_LUI(c, 1, 0x1000u);  // 00351b40 lui at,0x1000
    I_SW(c, 1, 29, 0);  // 00351b44 sw at,0x0(sp)
    I_LUI(c, 1, 0x1300u);  // 00351b48 lui at,0x1300
    I_SW(c, 1, 29, 8);  // 00351b4c sw at,0x8(sp)
    I_ADDI(c, 29, 29, 16);  // 00351b50 addi sp,sp,0x10
    I_ADDI(c, 30, 30, 16);  // 00351b54 addi s8,s8,0x10
    ;  // 00351b58 nop 
    I_ANDI(c, 1, 29, 0x7ffu);  // 00351b5c andi at,sp,0x7ff
    I_LUI(c, 4, 0x1000u);  // 00351b60 lui a0,0x1000
    I_ORI(c, 4, 4, 0xd000u);  // 00351b64 ori a0,a0,0xd000
    I_SUB(c, 2, 29, 1);  // 00351b68 sub v0,sp,at
L_00351b6c:;
    I_LW(c, 3, 4, 0);  // 00351b6c lw v1,0x0(a0)
    I_ANDI(c, 3, 3, 0x100u);  // 00351b70 andi v1,v1,0x100
    ;  // 00351b74 nop 
    ;  // 00351b78 nop 
    ;  // 00351b7c nop 
    br = B_NE(c, 3, 0);  // 00351b80 bne v1,zero,0x00351b6c /00351b84 nop
    ;
    if (br) { goto L_00351b6c; }
    I_SW(c, 2, 4, 128);  // 00351b88 sw v0,0x80(a0)
    I_SUB(c, 2, 30, 1);  // 00351b8c sub v0,s8,at
    I_SW(c, 2, 4, 16);  // 00351b90 sw v0,0x10(a0)
    I_SRL(c, 2, 1, 4);  // 00351b94 srl v0,at,0x4
    I_SW(c, 2, 4, 32);  // 00351b98 sw v0,0x20(a0)
    I_ORI(c, 2, 0, 0x100u);  // 00351b9c ori v0,zero,0x100
    I_SW(c, 2, 4, 0);  // 00351ba0 sw v0,0x0(a0)
    I_SUB(c, 29, 29, 1);  // 00351ba4 sub sp,sp,at
    I_XORI(c, 29, 29, 0x800u);  // 00351ba8 xori sp,sp,0x800
    ;  // 00351bac nop 
    I_SW(c, 30, 31, 16276);  // 00351bb0 sw s8,0x3f94(ra)
    I_ADDI(c, 30, 30, 16);  // 00351bb4 addi s8,s8,0x10
    I_SQ(c, 0, 29, 0);  // 00351bb8 sq zero,0x0(sp)
    I_ADDI(c, 29, 29, 16);  // 00351bbc addi sp,sp,0x10
    c.set32(1, static_cast<int32_t>(hi((G.depth_range1 + 0x80))));  // 00351bc0 lui at,0x29
    I_ADDIU(c, 1, 1, lo((G.depth_range1 + 0x80)));  // 00351bc4 addiu at,at,-0x2cb0
    I_LQ(c, 2, 1, 0);  // 00351bc8 lq v0,0x0(at)
    I_LQ(c, 3, 1, 16);  // 00351bcc lq v1,0x10(at)
    I_LQ(c, 4, 1, 32);  // 00351bd0 lq a0,0x20(at)
    I_LQ(c, 5, 1, 48);  // 00351bd4 lq a1,0x30(at)
    I_LQ(c, 6, 1, 64);  // 00351bd8 lq a2,0x40(at)
    I_SQ(c, 2, 29, 0);  // 00351bdc sq v0,0x0(sp)
    I_SQ(c, 3, 29, 16);  // 00351be0 sq v1,0x10(sp)
    I_SQ(c, 4, 29, 32);  // 00351be4 sq a0,0x20(sp)
    I_SQ(c, 5, 29, 48);  // 00351be8 sq a1,0x30(sp)
    I_SQ(c, 6, 29, 64);  // 00351bec sq a2,0x40(sp)
    I_ADDI(c, 29, 29, 80);  // 00351bf0 addi sp,sp,0x50
    I_ADDI(c, 30, 30, 80);  // 00351bf4 addi s8,s8,0x50
    c.set32(1, static_cast<int32_t>(hi(G.camera)));  // 00351bf8 lui at,0x1c
    I_ADDIU(c, 1, 1, lo(G.camera));  // 00351bfc addiu at,at,-0x6c80
    vp_lqc2(c, VP, 28, 1, 64);  // 00351c00 lqc2 vf28,0x40(at)
    vp_lqc2(c, VP, 29, 1, 80);  // 00351c04 lqc2 vf29,0x50(at)
    vp_lqc2(c, VP, 30, 1, 96);  // 00351c08 lqc2 vf30,0x60(at)
    vp_lqc2(c, VP, 31, 1, 112);  // 00351c0c lqc2 vf31,0x70(at)
    c.set32(1, static_cast<int32_t>(hi(G.projection)));  // 00351c10 lui at,0x1c
    I_ADDIU(c, 1, 1, lo(G.projection));  // 00351c14 addiu at,at,-0x2640
    vp_lqc2(c, VP, 21, 1, 544);  // 00351c18 lqc2 vf21,0x220(at)
    vp_lqc2(c, VP, 22, 1, 528);  // 00351c1c lqc2 vf22,0x210(at)
    vp_lqc2(c, VP, 23, 1, 416);  // 00351c20 lqc2 vf23,0x1a0(at)
    ;  // 00351c24 nop 
    I_LW(c, 15, 28, static_cast<int32_t>(G.shrub_inst - t.gp));  // 00351c28 lw t7,0x3ad0(gp)
    I_ADDI(c, 23, 0, 128);  // 00351c2c addi s7,zero,0x80
    c.set32(1, static_cast<int32_t>(hi((G.depth_range1 + 0xd0))));  // 00351c30 lui at,0x29
    I_ADDIU(c, 1, 1, lo((G.depth_range1 + 0xd0)));  // 00351c34 addiu at,at,-0x2c60
    I_ADDI(c, 2, 1, 128);  // 00351c38 addi v0,at,0x80
    I_ADDI(c, 3, 31, 14336);  // 00351c3c addi v1,ra,0x3800
L_00351c40:;
    I_LQ(c, 4, 1, 0);  // 00351c40 lq a0,0x0(at)
    ;  // 00351c44 nop 
    I_LQ(c, 5, 1, 16);  // 00351c48 lq a1,0x10(at)
    I_ADDI(c, 1, 1, 32);  // 00351c4c addi at,at,0x20
    I_SQ(c, 4, 3, 0);  // 00351c50 sq a0,0x0(v1)
    I_SQ(c, 5, 3, 16);  // 00351c54 sq a1,0x10(v1)
    br = B_NE(c, 1, 2);  // 00351c58 bne at,v0,0x00351c40 /00351c5c addi v1,v1,0x20
    I_ADDI(c, 3, 3, 32);
    if (br) { goto L_00351c40; }
    I_LQ(c, 11, 28, static_cast<int32_t>((G.shrub_gs_tmpl + 0x60) - t.gp));  // 00351c60 lq t3,-0x2190(gp)
    I_LQ(c, 12, 28, static_cast<int32_t>((G.shrub_gs_tmpl + 0x70) - t.gp));  // 00351c64 lq t4,-0x2180(gp)
    I_LQ(c, 13, 28, static_cast<int32_t>((G.shrub_gs_tmpl + 0x80) - t.gp));  // 00351c68 lq t5,-0x2170(gp)
    I_LQ(c, 14, 28, static_cast<int32_t>((G.shrub_gs_tmpl + 0x90) - t.gp));  // 00351c6c lq t6,-0x2160(gp)
    I_ADDI(c, 25, 0, 0);  // 00351c70 addi t9,zero,0x0
    c.set32(19, static_cast<int32_t>(hi(G.shrub_classes)));  // 00351c74 lui s3,0x22
    I_ADDIU(c, 19, 19, lo(G.shrub_classes));  // 00351c78 addiu s3,s3,-0xee0
    I_LW(c, 18, 31, 16224);  // 00351c7c lw s2,0x3f60(ra)
    I_ADDI(c, 17, 31, 13824);  // 00351c80 addi s1,ra,0x3600
    c.set32(16, shrub_list(kFar));  // 00351c84 addi s0,ra,0x2000
L_00351c88:;
    br = B_EQ(c, 25, 18);  // 00351c88 beq t9,s2,0x00351ee8 /00351c8c lhu s6,0x0(s1)
    I_LHU(c, 22, 17, 0);
    if (br) { goto L_00351ee8; }
    I_ADDI(c, 25, 25, 1);  // 00351c90 addi t9,t9,0x1
    I_ADDI(c, 17, 17, 2);  // 00351c94 addi s1,s1,0x2
    ;  // 00351c98 nop 
    br = B_EQ(c, 22, 0);  // 00351c9c beq s6,zero,0x00351c88 /00351ca0 addi s3,s3,0x4
    I_ADDI(c, 19, 19, 4);
    if (br) { goto L_00351c88; }
    I_LW(c, 24, 19, -4);  // 00351ca4 lw t8,-0x4(s3)
    ;  // 00351ca8 nop 
    I_LW(c, 1, 24, 28);  // 00351cac lw at,0x1c(t8)
    ;  // 00351cb0 nop 
    vp_lqc2(c, VP, 16, 1, 0);  // 00351cb4 lqc2 vf16,0x0(at)
    I_ADDI(c, 20, 1, 0);  // 00351cb8 addi s4,at,0x0
L_00351cbc:;
    br = B_EQ(c, 22, 0);  // 00351cbc beq s6,zero,0x00351c88 /00351cc0 lhu v0,0x0(s0)
    I_LHU(c, 2, 16, 0);
    if (br) { goto L_00351c88; }
    I_LHU(c, 3, 16, 2);  // 00351cc4 lhu v1,0x2(s0)
    I_ADDI(c, 16, 16, 4);  // 00351cc8 addi s0,s0,0x4
    I_SLL(c, 2, 2, 6);  // 00351ccc sll v0,v0,0x6
    ;  // 00351cd0 nop 
    I_ADD(c, 2, 2, 15);  // 00351cd4 add v0,v0,t7
    I_AND(c, 4, 3, 23);  // 00351cd8 and a0,v1,s7
    br = B_EQ(c, 4, 0);  // 00351cdc beq a0,zero,0x00351cbc /00351ce0 addi s6,s6,-0x1
    I_ADDI(c, 22, 22, -1);
    if (br) { goto L_00351cbc; }
    I_LW(c, 10, 2, 28);  // 00351ce4 lw t2,0x1c(v0)
    I_SLL(c, 3, 3, 24);  // 00351ce8 sll v1,v1,0x18
    br = B_EQ(c, 20, 0);  // 00351cec beq s4,zero,0x00351d24 /00351cf0 lw a0,0x2c(v0)
    I_LW(c, 4, 2, 44);
    if (br) { goto L_00351d24; }
    I_LQ(c, 5, 20, 16);  // 00351cf4 lq a1,0x10(s4)
    I_LQ(c, 6, 20, 32);  // 00351cf8 lq a2,0x20(s4)
    I_LQ(c, 7, 20, 48);  // 00351cfc lq a3,0x30(s4)
    I_ADDI(c, 20, 0, 0);  // 00351d00 addi s4,zero,0x0
    I_SQ(c, 11, 29, 0);  // 00351d04 sq t3,0x0(sp)
    I_SQ(c, 12, 29, 16);  // 00351d08 sq t4,0x10(sp)
    I_SQ(c, 5, 29, 32);  // 00351d0c sq a1,0x20(sp)
    I_SQ(c, 6, 29, 48);  // 00351d10 sq a2,0x30(sp)
    I_SQ(c, 7, 29, 64);  // 00351d14 sq a3,0x40(sp)
    I_ADDI(c, 29, 29, 80);  // 00351d18 addi sp,sp,0x50
    I_ADDI(c, 30, 30, 80);  // 00351d1c addi s8,s8,0x50
    ;  // 00351d20 nop 
L_00351d24:;
    vp_lqc2(c, VP, 1, 2, 48);  // 00351d24 lqc2 vf1,0x30(v0)
    I_OR(c, 10, 10, 3);  // 00351d28 or t2,t2,v1
    I_PEXTLH(c, 4, 0, 4);  // 00351d2c pextlh a0,zero,a0
    I_SQ(c, 13, 29, 0);  // 00351d30 sq t5,0x0(sp)
    I_PEXTLB(c, 10, 0, 10);  // 00351d34 pextlb t2,zero,t2
    I_SQ(c, 14, 29, 16);  // 00351d38 sq t6,0x10(sp)
    I_PEXTLH(c, 10, 0, 10);  // 00351d3c pextlh t2,zero,t2
    { VUState& s = VS; const u128 g = c.gpr[4]; VP[3].u[0] = static_cast<uint32_t>(g.lo); VP[3].u[1] = static_cast<uint32_t>(g.lo >> 32); VP[3].u[2] = static_cast<uint32_t>(g.hi); VP[3].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 00351d40 qmtc2 a0,vf3
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[1])); const I4 b_ = cop4(ld4(VP[24])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(VP[1], r_); }  // 00351d44 vsub.xyz vf1,vf1,vf24
    I_ADDI(c, 29, 29, 32);  // 00351d48 addi sp,sp,0x20
    { VUState& s = VS; using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(VP[3].u[0])) * (1.0f / 4096.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(VP[3].u[1])) * (1.0f / 4096.0f)); VP[3].u[0] = r0; VP[3].u[1] = r1; }  // 00351d4c vitof12.xy vf3,vf3
    I_ADDI(c, 30, 30, 32);  // 00351d50 addi s8,s8,0x20
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[0])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(VP[4], r_); }  // 00351d54 vaddw.xyz vf4,vf0,vf0
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[1])); const I4 b_ = cop4(ld4(VP[1])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(VP[2], r_); }  // 00351d58 vmul.xyz vf2,vf1,vf1
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[2])); const I4 b_ = cop4(VUN_BC(ld4(VP[2]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(VP[kVpAcc], r_); }  // 00351d5c vadday.x ACC,vf2,vf2
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[4])); const I4 b_ = cop4(VUN_BC(ld4(VP[2]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(c_, vmul(a_, b_))); st4m<1>(VP[2], r_); }  // 00351d60 vmaddz.x vf2,vf4,vf2
    { vp_put(VS, VP, 0); vp_put(VS, VP, 2); rc::cop2(c, 0x4a6203beu); }  // 00351d64 vrsqrt Q,vf0,vf2
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[16])); const I4 b_ = cop4(VUN_BC(ld4(VP[3]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vmul(a_, b_)); st4m<2>(VP[15], r_); }  // 00351d68 vmulx.y vf15,vf16,vf3
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[0])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[4], r_); }  // 00351d6c vmulx.xyzw vf4,vf0,vf0
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[0])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[5], r_); }  // 00351d70 vmulx.xyzw vf5,vf0,vf0
    { VUState& s = VS; const uint32_t f[4] = {VP[0].u[0], VP[0].u[1], VP[0].u[2], VP[0].u[3]}; VP[6].u[0] = f[1]; VP[6].u[1] = f[2]; VP[6].u[2] = f[3]; VP[6].u[3] = f[0]; }  // 00351d74 vmr32.xyzw vf6,vf0
    { VUState& s = VS; const uint32_t f[4] = {VP[0].u[0], VP[0].u[1], VP[0].u[2], VP[0].u[3]}; VP[7].u[0] = f[0]; VP[7].u[1] = f[1]; VP[7].u[2] = f[2]; VP[7].u[3] = f[3]; }  // 00351d78 vmove.xyzw vf7,vf0
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[4])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(VP[4], r_); }  // 00351d7c vaddw.x vf4,vf4,vf0
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[5])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vadd(a_, b_)); st4m<2>(VP[5], r_); }  // 00351d80 vaddw.y vf5,vf5,vf0
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[16])); const I4 b_ = cop4(VUN_BC(ld4(VP[3]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<12>(s, vmul(a_, b_)); st4m<12>(VP[15], r_); }  // 00351d84 vmuly.zw vf15,vf16,vf3
    rc::cop2(c, 0x4a0003bfu);  // 00351d88 vwaitq 
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[1])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(VP[2], r_); }  // 00351d8c vmulq.xyz vf2,vf1,Q
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[15])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<14>(s, vmul(a_, b_)); st4m<14>(VP[15], r_); }  // 00351d90 vmulw.yzw vf15,vf15,vf1
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[0])); const I4 b_ = cop4(ld4(VP[2])); [[maybe_unused]] const I4 r_ = fin_flags<3>(s, vadd(a_, b_)); st4m<3>(VP[4], r_); }  // 00351d94 vadd.xy vf4,vf0,vf2
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[0])); const I4 b_ = cop4(VUN_BC(ld4(VP[2]), 1)); [[maybe_unused]] const I4 r_ = fin_flags<1>(s, vadd(a_, b_)); st4m<1>(VP[5], r_); }  // 00351d98 vaddy.x vf5,vf0,vf2
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[0])); const I4 b_ = cop4(VUN_BC(ld4(VP[2]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<2>(s, vsub(a_, b_)); st4m<2>(VP[5], r_); }  // 00351d9c vsubx.y vf5,vf0,vf2
    ;  // 00351da0 nop 
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[1])); const I4 b_ = cop4(VUN_BC(ld4(VP[24]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(VP[7], r_); }  // 00351da4 vmulw.xyz vf7,vf1,vf24
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[0])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vadd(a_, b_)); st4m<8>(VP[7], r_); }  // 00351da8 vaddx.w vf7,vf0,vf0
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[28])); const I4 b_ = cop4(VUN_BC(ld4(VP[4]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[kVpAcc], r_); }  // 00351dac vmulax.xyzw ACC,vf28,vf4
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[29])); const I4 b_ = cop4(VUN_BC(ld4(VP[4]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 00351db0 vmadday.xyzw ACC,vf29,vf4
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[30])); const I4 b_ = cop4(VUN_BC(ld4(VP[4]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 00351db4 vmaddaz.xyzw ACC,vf30,vf4
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[31])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 0)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[4], r_); }  // 00351db8 vmaddx.xyzw vf4,vf31,vf0
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[28])); const I4 b_ = cop4(VUN_BC(ld4(VP[5]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[kVpAcc], r_); }  // 00351dbc vmulax.xyzw ACC,vf28,vf5
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[29])); const I4 b_ = cop4(VUN_BC(ld4(VP[5]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 00351dc0 vmadday.xyzw ACC,vf29,vf5
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[30])); const I4 b_ = cop4(VUN_BC(ld4(VP[5]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 00351dc4 vmaddaz.xyzw ACC,vf30,vf5
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[31])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 0)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[5], r_); }  // 00351dc8 vmaddx.xyzw vf5,vf31,vf0
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[28])); const I4 b_ = cop4(VUN_BC(ld4(VP[6]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[kVpAcc], r_); }  // 00351dcc vmulax.xyzw ACC,vf28,vf6
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[29])); const I4 b_ = cop4(VUN_BC(ld4(VP[6]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 00351dd0 vmadday.xyzw ACC,vf29,vf6
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[30])); const I4 b_ = cop4(VUN_BC(ld4(VP[6]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 00351dd4 vmaddaz.xyzw ACC,vf30,vf6
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[31])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 0)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[6], r_); }  // 00351dd8 vmaddx.xyzw vf6,vf31,vf0
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[28])); const I4 b_ = cop4(VUN_BC(ld4(VP[7]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[kVpAcc], r_); }  // 00351ddc vmulax.xyzw ACC,vf28,vf7
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[29])); const I4 b_ = cop4(VUN_BC(ld4(VP[7]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 00351de0 vmadday.xyzw ACC,vf29,vf7
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[30])); const I4 b_ = cop4(VUN_BC(ld4(VP[7]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 00351de4 vmaddaz.xyzw ACC,vf30,vf7
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[31])); const I4 b_ = cop4(VUN_BC(ld4(VP[7]), 3)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[7], r_); }  // 00351de8 vmaddw.xyzw vf7,vf31,vf7
    I_ADDI(c, 1, 31, 14336);  // 00351dec addi at,ra,0x3800
    I_ADDI(c, 2, 31, 14400);  // 00351df0 addi v0,ra,0x3840
L_00351df4:;
    vp_lqc2(c, VP, 1, 1, 0);  // 00351df4 lqc2 vf1,0x0(at)
    vp_lqc2(c, VP, 2, 1, 64);  // 00351df8 lqc2 vf2,0x40(at)
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[1])); const I4 b_ = cop4(ld4(VP[15])); [[maybe_unused]] const I4 r_ = fin_flags<6>(s, vmul(a_, b_)); st4m<6>(VP[1], r_); }  // 00351dfc vmul.yz vf1,vf1,vf15
    I_ADDI(c, 1, 1, 16);  // 00351e00 addi at,at,0x10
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[1])); const I4 b_ = cop4(VUN_BC(ld4(VP[15]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<4>(s, vadd(a_, b_)); st4m<4>(VP[1], r_); }  // 00351e04 vaddw.z vf1,vf1,vf15
    ;  // 00351e08 nop 
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[4])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[kVpAcc], r_); }  // 00351e0c vmulax.xyzw ACC,vf4,vf1
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[5])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 00351e10 vmadday.xyzw ACC,vf5,vf1
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[6])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 00351e14 vmaddaz.xyzw ACC,vf6,vf1
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[7])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 3)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[1], r_); }  // 00351e18 vmaddw.xyzw vf1,vf7,vf0
    { vp_put(VS, VP, 1); vp_put(VS, VP, 22); rc::cop2(c, 0x4b81b3bcu); }  // 00351e1c vdiv Q,vf22x,vf1w
    ;  // 00351e20 nop 
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[1])); const I4 b_ = cop4(ld4(VP[23])); [[maybe_unused]] const I4 r_ = fin_flags<8>(s, vadd(a_, b_)); st4m<8>(VP[1], r_); }  // 00351e24 vadd.w vf1,vf1,vf23
    ;  // 00351e28 nop 
    { VUState& s = VS; using namespace vun; const uint32_t r3 = fmax_u(VP[1].u[3], VP[21].u[3]); VP[1].u[3] = r3; }  // 00351e2c vmax.w vf1,vf1,vf21
    ;  // 00351e30 nop 
    { VUState& s = VS; using namespace vun; const uint32_t r3 = fmin_u(VP[1].u[3], VP[21].u[2]); VP[1].u[3] = r3; }  // 00351e34 vminiz.w vf1,vf1,vf21
    ;  // 00351e38 nop 
    rc::cop2(c, 0x4a0003bfu);  // 00351e3c vwaitq 
    ;  // 00351e40 nop 
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[1])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(VP[1], r_); }  // 00351e44 vmulq.xyz vf1,vf1,Q
    ;  // 00351e48 nop 
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[2])); const I4 b_ = vun::vq(s.q); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(VP[2], r_); }  // 00351e4c vmulq.xyz vf2,vf2,Q
    ;  // 00351e50 nop 
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[1])); const I4 b_ = cop4(ld4(VP[23])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vadd(a_, b_)); st4m<7>(VP[1], r_); }  // 00351e54 vadd.xyz vf1,vf1,vf23
    ;  // 00351e58 nop 
    { VUState& s = VS; using namespace vun; const uint32_t r0 = ftoi(VP[1].u[0], 16.0f); const uint32_t r1 = ftoi(VP[1].u[1], 16.0f); const uint32_t r2 = ftoi(VP[1].u[2], 16.0f); const uint32_t r3 = ftoi(VP[1].u[3], 16.0f); VP[1].u[0] = r0; VP[1].u[1] = r1; VP[1].u[2] = r2; VP[1].u[3] = r3; }  // 00351e5c vftoi4.xyzw vf1,vf1
    ;  // 00351e60 nop 
    I_SQ(c, 10, 29, 16);  // 00351e64 sq t2,0x10(sp)
    ;  // 00351e68 nop 
    vp_sqc2(c, VP, 2, 29, 0);  // 00351e6c sqc2 vf2,0x0(sp)
    I_ADDI(c, 30, 30, 48);  // 00351e70 addi s8,s8,0x30
    vp_sqc2(c, VP, 1, 29, 32);  // 00351e74 sqc2 vf1,0x20(sp)
    I_ADDI(c, 29, 29, 48);  // 00351e78 addi sp,sp,0x30
    br = B_NE(c, 1, 2);  // 00351e7c bne at,v0,0x00351df4 /00351e80 nop
    ;
    if (br) { goto L_00351df4; }
    I_ANDI(c, 1, 29, 0x600u);  // 00351e84 andi at,sp,0x600
    I_ADDI(c, 2, 0, 1536);  // 00351e88 addi v0,zero,0x600
    br = B_NE(c, 1, 2);  // 00351e8c bne at,v0,0x00351cbc /00351e90 nop
    ;
    if (br) { goto L_00351cbc; }
    I_ANDI(c, 1, 29, 0x7ffu);  // 00351e94 andi at,sp,0x7ff
    I_LUI(c, 4, 0x1000u);  // 00351e98 lui a0,0x1000
    I_ORI(c, 4, 4, 0xd000u);  // 00351e9c ori a0,a0,0xd000
    I_SUB(c, 2, 29, 1);  // 00351ea0 sub v0,sp,at
L_00351ea4:;
    I_LW(c, 3, 4, 0);  // 00351ea4 lw v1,0x0(a0)
    I_ANDI(c, 3, 3, 0x100u);  // 00351ea8 andi v1,v1,0x100
    ;  // 00351eac nop 
    ;  // 00351eb0 nop 
    ;  // 00351eb4 nop 
    br = B_NE(c, 3, 0);  // 00351eb8 bne v1,zero,0x00351ea4 /00351ebc nop
    ;
    if (br) { goto L_00351ea4; }
    I_SW(c, 2, 4, 128);  // 00351ec0 sw v0,0x80(a0)
    I_SUB(c, 2, 30, 1);  // 00351ec4 sub v0,s8,at
    I_SW(c, 2, 4, 16);  // 00351ec8 sw v0,0x10(a0)
    I_SRL(c, 2, 1, 4);  // 00351ecc srl v0,at,0x4
    I_SW(c, 2, 4, 32);  // 00351ed0 sw v0,0x20(a0)
    I_ORI(c, 2, 0, 0x100u);  // 00351ed4 ori v0,zero,0x100
    I_SW(c, 2, 4, 0);  // 00351ed8 sw v0,0x0(a0)
    I_SUB(c, 29, 29, 1);  // 00351edc sub sp,sp,at
    I_XORI(c, 29, 29, 0x800u);  // 00351ee0 j 0x00351cbc /00351ee4 xori sp,sp,0x800
    goto L_00351cbc;
L_00351ee8:;
    I_ORI(c, 1, 0, 0x7fu);  // 00351ee8 ori at,zero,0x7f
    ;  // 00351eec nop 
    br = B_EQ(c, 1, 23);  // 00351ef0 beq at,s7,0x00351f40 /00351ef4 nop
    ;
    if (br) { goto L_00351f40; }
    I_ADDI(c, 25, 0, 0);  // 00351ef8 addi t9,zero,0x0
    c.set32(19, static_cast<int32_t>(hi(G.shrub_classes)));  // 00351efc lui s3,0x22
    I_ADDIU(c, 19, 19, lo(G.shrub_classes));  // 00351f00 addiu s3,s3,-0xee0
    I_ADDI(c, 17, 31, 13824);  // 00351f04 addi s1,ra,0x3600
    c.set32(16, shrub_list(kFar));  // 00351f08 addi s0,ra,0x2000
    I_ORI(c, 23, 0, 0x7fu);  // 00351f0c ori s7,zero,0x7f
    c.set32(1, static_cast<int32_t>(hi((G.shrub_chain_tmpl + 0x70))));  // 00351f10 lui at,0x1b
    I_ADDIU(c, 1, 1, lo((G.shrub_chain_tmpl + 0x70)));  // 00351f14 addiu at,at,-0x3710
    I_LQ(c, 2, 1, 0);  // 00351f18 lq v0,0x0(at)
    I_LQ(c, 3, 1, 16);  // 00351f1c lq v1,0x10(at)
    I_LQ(c, 4, 1, 32);  // 00351f20 lq a0,0x20(at)
    I_SQ(c, 2, 29, 0);  // 00351f24 sq v0,0x0(sp)
    I_SQ(c, 3, 29, 16);  // 00351f28 sq v1,0x10(sp)
    I_SQ(c, 4, 29, 32);  // 00351f2c sq a0,0x20(sp)
    I_ADDI(c, 29, 29, 48);  // 00351f30 addi sp,sp,0x30
    I_ADDI(c, 30, 30, 48);  // 00351f34 addi s8,s8,0x30
    ;  // 00351f38 j 0x00351c88 /00351f3c nop
    goto L_00351c88;
L_00351f40:;
    I_SW(c, 30, 31, 16280);  // 00351f40 sw s8,0x3f98(ra)
    I_ADDI(c, 30, 30, 16);  // 00351f44 addi s8,s8,0x10
    I_SQ(c, 0, 29, 0);  // 00351f48 sq zero,0x0(sp)
    I_ADDI(c, 29, 29, 16);  // 00351f4c addi sp,sp,0x10
    I_ANDI(c, 1, 29, 0x7ffu);  // 00351f50 andi at,sp,0x7ff
    I_LUI(c, 4, 0x1000u);  // 00351f54 lui a0,0x1000
    I_ORI(c, 4, 4, 0xd000u);  // 00351f58 ori a0,a0,0xd000
    I_SUB(c, 2, 29, 1);  // 00351f5c sub v0,sp,at
L_00351f60:;
    I_LW(c, 3, 4, 0);  // 00351f60 lw v1,0x0(a0)
    I_ANDI(c, 3, 3, 0x100u);  // 00351f64 andi v1,v1,0x100
    ;  // 00351f68 nop 
    ;  // 00351f6c nop 
    ;  // 00351f70 nop 
    br = B_NE(c, 3, 0);  // 00351f74 bne v1,zero,0x00351f60 /00351f78 nop
    ;
    if (br) { goto L_00351f60; }
    br = B_EQ(c, 1, 0);  // 00351f7c beq at,zero,0x00351fac /00351f80 nop
    ;
    if (br) { goto L_00351fac; }
    I_SW(c, 2, 4, 128);  // 00351f84 sw v0,0x80(a0)
    I_SUB(c, 2, 30, 1);  // 00351f88 sub v0,s8,at
    I_SW(c, 2, 4, 16);  // 00351f8c sw v0,0x10(a0)
    I_SRL(c, 2, 1, 4);  // 00351f90 srl v0,at,0x4
    I_SW(c, 2, 4, 32);  // 00351f94 sw v0,0x20(a0)
    I_ORI(c, 2, 0, 0x100u);  // 00351f98 ori v0,zero,0x100
    I_SW(c, 2, 4, 0);  // 00351f9c sw v0,0x0(a0)
    I_SUB(c, 29, 29, 1);  // 00351fa0 sub sp,sp,at
    I_XORI(c, 29, 29, 0x800u);  // 00351fa4 xori sp,sp,0x800
    ;  // 00351fa8 nop 
L_00351fac:;
    c.set32(1, static_cast<int32_t>(hi(G.shrub_chain_tmpl)));  // 00351fac lui at,0x1b
    I_ADDIU(c, 1, 1, lo(G.shrub_chain_tmpl));  // 00351fb0 addiu at,at,-0x3780
    I_LQ(c, 2, 1, 0);  // 00351fb4 lq v0,0x0(at)
    I_LQ(c, 3, 1, 16);  // 00351fb8 lq v1,0x10(at)
    I_LQ(c, 4, 1, 32);  // 00351fbc lq a0,0x20(at)
    I_LQ(c, 5, 1, 48);  // 00351fc0 lq a1,0x30(at)
    I_SQ(c, 2, 29, 0);  // 00351fc4 sq v0,0x0(sp)
    I_SQ(c, 3, 29, 16);  // 00351fc8 sq v1,0x10(sp)
    I_SQ(c, 4, 29, 32);  // 00351fcc sq a0,0x20(sp)
    I_SQ(c, 5, 29, 48);  // 00351fd0 sq a1,0x30(sp)
    I_ADDI(c, 29, 29, 64);  // 00351fd4 addi sp,sp,0x40
    I_ADDI(c, 30, 30, 64);  // 00351fd8 addi s8,s8,0x40
    I_LW(c, 1, 31, 16244);  // 00351fdc lw at,0x3f74(ra)
    c.set32(2, shrub_list(kEdge));  // 00351fe0 addi v0,ra,0x3d00
    br = B_EQ(c, 1, 2);  // 00351fe4 beq at,v0,0x00352428 /00351fe8 nop
    ;
    if (br) { goto L_00352428; }
    I_SQ(c, 0, 29, 0);  // 00351fec sq zero,0x0(sp)
    c.set32(2, static_cast<int32_t>(hi(G.shrub_vu1b_size)));  // 00351ff0 lui v0,0x10
    I_ADDIU(c, 2, 2, lo(G.shrub_vu1b_size));  // 00351ff4 addiu v0,v0,0x23d0
    c.set32(1, static_cast<int32_t>(hi(G.shrub_vu1b)));  // 00351ff8 lui at,0x10
    I_ADDIU(c, 1, 1, lo(G.shrub_vu1b));  // 00351ffc addiu at,at,0x23e0
    I_LW(c, 2, 2, 0);  // 00352000 lw v0,0x0(v0)
    I_SW(c, 1, 29, 4);  // 00352004 sw at,0x4(sp)
    I_LUI(c, 1, 0x3000u);  // 00352008 lui at,0x3000
    I_SW(c, 1, 29, 0);  // 0035200c sw at,0x0(sp)
    I_ADDI(c, 30, 30, 16);  // 00352010 addi s8,s8,0x10
    I_SH(c, 2, 29, 0);  // 00352014 sh v0,0x0(sp)
    I_ADDI(c, 29, 29, 16);  // 00352018 addi sp,sp,0x10
    c.set32(1, static_cast<int32_t>(hi(G.depth_range1)));  // 0035201c lui at,0x29
    I_ADDIU(c, 1, 1, lo(G.depth_range1));  // 00352020 addiu at,at,-0x2d30
    I_LQ(c, 2, 1, 0);  // 00352024 lq v0,0x0(at)
    I_LQ(c, 3, 1, 16);  // 00352028 lq v1,0x10(at)
    I_LQ(c, 4, 1, 32);  // 0035202c lq a0,0x20(at)
    I_LQ(c, 5, 1, 48);  // 00352030 lq a1,0x30(at)
    I_LQ(c, 6, 1, 64);  // 00352034 lq a2,0x40(at)
    I_LQ(c, 7, 1, 80);  // 00352038 lq a3,0x50(at)
    I_LQ(c, 8, 1, 96);  // 0035203c lq t0,0x60(at)
    I_LQ(c, 9, 1, 112);  // 00352040 lq t1,0x70(at)
    I_SQ(c, 2, 29, 0);  // 00352044 sq v0,0x0(sp)
    I_SQ(c, 3, 29, 16);  // 00352048 sq v1,0x10(sp)
    I_SQ(c, 4, 29, 32);  // 0035204c sq a0,0x20(sp)
    I_SQ(c, 5, 29, 48);  // 00352050 sq a1,0x30(sp)
    I_SQ(c, 6, 29, 64);  // 00352054 sq a2,0x40(sp)
    I_SQ(c, 7, 29, 80);  // 00352058 sq a3,0x50(sp)
    I_SQ(c, 8, 29, 96);  // 0035205c sq t0,0x60(sp)
    I_SQ(c, 9, 29, 112);  // 00352060 sq t1,0x70(sp)
    I_ADDI(c, 29, 29, 128);  // 00352064 addi sp,sp,0x80
    I_ADDI(c, 30, 30, 128);  // 00352068 addi s8,s8,0x80
    c.set32(1, static_cast<int32_t>(hi(G.camera)));  // 0035206c lui at,0x1c
    I_ADDIU(c, 1, 1, lo(G.camera));  // 00352070 addiu at,at,-0x6c80
    vp_lqc2(c, VP, 28, 1, 192);  // 00352074 lqc2 vf28,0xc0(at)
    vp_lqc2(c, VP, 29, 1, 208);  // 00352078 lqc2 vf29,0xd0(at)
    vp_lqc2(c, VP, 30, 1, 224);  // 0035207c lqc2 vf30,0xe0(at)
    vp_lqc2(c, VP, 31, 1, 240);  // 00352080 lqc2 vf31,0xf0(at)
    c.set32(2, static_cast<int32_t>(hi((F + 0x1398))));  // 00352084 lui v0,0x35
    I_ADDIU(c, 2, 2, lo((F + 0x1398)));  // 00352088 addiu v0,v0,0x21c8
    I_SW(c, 2, 31, 16288);  // 0035208c sw v0,0x3fa0(ra)
    ;  // 00352090 nop 
    I_ADDI(c, 1, 0, 2);  // 00352094 addi at,zero,0x2
    I_ADDI(c, 2, 0, 238);  // 00352098 addi v0,zero,0xee
    I_ADDI(c, 3, 0, 17);  // 0035209c addi v1,zero,0x11
    I_SW(c, 1, 31, 16252);  // 003520a0 sw at,0x3f7c(ra)
    I_SW(c, 2, 31, 16256);  // 003520a4 sw v0,0x3f80(ra)
    I_SW(c, 3, 31, 16260);  // 003520a8 sw v1,0x3f84(ra)
    I_LQ(c, 10, 31, 16128);  // 003520ac lq t2,0x3f00(ra)
    I_LQ(c, 11, 31, 16144);  // 003520b0 lq t3,0x3f10(ra)
    I_LQ(c, 12, 31, 16160);  // 003520b4 lq t4,0x3f20(ra)
    I_LQ(c, 13, 31, 16176);  // 003520b8 lq t5,0x3f30(ra)
    I_LQ(c, 14, 31, 16192);  // 003520bc lq t6,0x3f40(ra)
    I_LQ(c, 15, 31, 16208);  // 003520c0 lq t7,0x3f50(ra)
    I_ADDI(c, 25, 0, 0);  // 003520c4 addi t9,zero,0x0
    c.set32(19, static_cast<int32_t>(hi(G.shrub_classes)));  // 003520c8 lui s3,0x22
    I_ADDIU(c, 19, 19, lo(G.shrub_classes));  // 003520cc addiu s3,s3,-0xee0
    I_LW(c, 18, 31, 16224);  // 003520d0 lw s2,0x3f60(ra)
    I_ADDI(c, 17, 31, 15488);  // 003520d4 addi s1,ra,0x3c80
    c.set32(16, shrub_list(kEdge));  // 003520d8 addi s0,ra,0x3d00
    I_LW(c, 1, 28, static_cast<int32_t>(G.shrub_inst - t.gp));  // 003520dc lw at,0x3ad0(gp)
    { VUState& s = VS; const u128 g = c.gpr[1]; VP[16].u[0] = static_cast<uint32_t>(g.lo); VP[16].u[1] = static_cast<uint32_t>(g.lo >> 32); VP[16].u[2] = static_cast<uint32_t>(g.hi); VP[16].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 003520e0 qmtc2 at,vf16
L_003520e4:;
    br = B_EQ(c, 25, 18);  // 003520e4 beq t9,s2,0x00352408 /003520e8 lhu s6,0x0(s1)
    I_LHU(c, 22, 17, 0);
    if (br) { goto L_00352408; }
    I_ADDI(c, 25, 25, 1);  // 003520ec addi t9,t9,0x1
    I_ADDI(c, 17, 17, 2);  // 003520f0 addi s1,s1,0x2
    ;  // 003520f4 nop 
    br = B_EQ(c, 22, 0);  // 003520f8 beq s6,zero,0x003520e4 /003520fc addi s3,s3,0x4
    I_ADDI(c, 19, 19, 4);
    if (br) { goto L_003520e4; }
    I_LW(c, 4, 19, -4);  // 00352100 lw a0,-0x4(s3)
    ;  // 00352104 nop 
    I_SQ(c, 0, 29, 0);  // 00352108 sq zero,0x0(sp)
    I_LUI(c, 1, 0x2000u);  // 0035210c lui at,0x2000
    I_SW(c, 1, 29, 0);  // 00352110 sw at,0x0(sp)
    I_SLL(c, 1, 22, 6);  // 00352114 sll at,s6,0x6
    I_SLL(c, 2, 22, 4);  // 00352118 sll v0,s6,0x4
    I_ADDI(c, 30, 30, 16);  // 0035211c addi s8,s8,0x10
    I_ADD(c, 1, 1, 2);  // 00352120 add at,at,v0
    I_ADD(c, 1, 1, 30);  // 00352124 add at,at,s8
    I_SW(c, 1, 29, 4);  // 00352128 sw at,0x4(sp)
    I_ADDI(c, 29, 29, 16);  // 0035212c addi sp,sp,0x10
    I_ADDI(c, 20, 4, 64);  // 00352130 addi s4,a0,0x40
    I_LHU(c, 21, 4, 40);  // 00352134 lhu s5,0x28(a0)
    I_LHU(c, 1, 4, 20);  // 00352138 lhu at,0x14(a0)
    ;  // 0035213c nop 
    I_SLL(c, 21, 21, 3);  // 00352140 sll s5,s5,0x3
    ;  // 00352144 nop 
    I_ADD(c, 21, 20, 21);  // 00352148 add s5,s4,s5
    I_ANDI(c, 1, 1, 0x6u);  // 0035214c andi at,at,0x6
    I_ADDI(c, 24, 16, 0);  // 00352150 addi t8,s0,0x0
    I_SRL(c, 1, 1, 1);  // 00352154 srl at,at,0x1
    I_SW(c, 1, 31, 16284);  // 00352158 sw at,0x3f9c(ra)
    ;  // 0035215c nop 
L_00352160:;
    br = B_EQ(c, 22, 0);  // 00352160 beq s6,zero,0x0035228c /00352164 lw at,0x0(s0)
    I_LW(c, 1, 16, 0);
    if (br) { goto L_0035228c; }
    I_ADDI(c, 16, 16, 4);  // 00352168 addi s0,s0,0x4
    I_ADDI(c, 22, 22, -1);  // 0035216c addi s6,s6,-0x1
    I_LHU(c, 3, 1, 24);  // 00352170 lhu v1,0x18(at)
    { const VUState& s = VS; c.gpr[4].lo = (static_cast<uint64_t>(VP[16].u[1]) << 32) | VP[16].u[0]; c.gpr[4].hi = (static_cast<uint64_t>(VP[16].u[3]) << 32) | VP[16].u[2]; }  // 00352174 qmfc2 a0,vf16
    ;  // 00352178 nop 
    ;  // 0035217c nop 
    I_SLL(c, 2, 3, 6);  // 00352180 sll v0,v1,0x6
    I_ADD(c, 2, 2, 4);  // 00352184 add v0,v0,a0
    vp_lqc2(c, VP, 4, 2, 48);  // 00352188 lqc2 vf4,0x30(v0)
    I_SRL(c, 4, 30, 4);  // 0035218c srl a0,s8,0x4
    vp_lqc2(c, VP, 1, 2, 0);  // 00352190 lqc2 vf1,0x0(v0)
    I_SLL(c, 3, 3, 19);  // 00352194 sll v1,v1,0x13
    vp_lqc2(c, VP, 2, 2, 16);  // 00352198 lqc2 vf2,0x10(v0)
    I_OR(c, 3, 3, 4);  // 0035219c or v1,v1,a0
    vp_lqc2(c, VP, 3, 2, 32);  // 003521a0 lqc2 vf3,0x20(v0)
    I_SW(c, 3, 16, -4);  // 003521a4 sw v1,-0x4(s0)
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[4])); const I4 b_ = cop4(ld4(VP[24])); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vsub(a_, b_)); st4m<7>(VP[4], r_); }  // 003521a8 vsub.xyz vf4,vf4,vf24
    ;  // 003521ac nop 
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[1])); const I4 b_ = cop4(VUN_BC(ld4(VP[4]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(VP[1], r_); }  // 003521b0 vmulw.xyz vf1,vf1,vf4
    I_LW(c, 1, 31, 16284);  // 003521b4 lw at,0x3f9c(ra)
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[2])); const I4 b_ = cop4(VUN_BC(ld4(VP[4]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(VP[2], r_); }  // 003521b8 vmulw.xyz vf2,vf2,vf4
    I_ADDI(c, 7, 2, 0);  // 003521bc addi a3,v0,0x0
    br = B_NE(c, 1, 0);  // 003521c0 bne at,zero,0x00351540 /003521c4 vmulw.xyz vf3,vf3,vf4
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[3])); const I4 b_ = cop4(VUN_BC(ld4(VP[4]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(VP[3], r_); }
    if (br) { goto L_00351540; }
L_003521c8:;
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[28])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[kVpAcc], r_); }  // 003521c8 vmulax.xyzw ACC,vf28,vf1
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[29])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 003521cc vmadday.xyzw ACC,vf29,vf1
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[30])); const I4 b_ = cop4(VUN_BC(ld4(VP[1]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 003521d0 vmaddaz.xyzw ACC,vf30,vf1
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[31])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 0)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[1], r_); }  // 003521d4 vmaddx.xyzw vf1,vf31,vf0
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[4])); const I4 b_ = cop4(VUN_BC(ld4(VP[24]), 3)); [[maybe_unused]] const I4 r_ = fin_flags<7>(s, vmul(a_, b_)); st4m<7>(VP[4], r_); }  // 003521d8 vmulw.xyz vf4,vf4,vf24
    ;  // 003521dc nop 
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[28])); const I4 b_ = cop4(VUN_BC(ld4(VP[2]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[kVpAcc], r_); }  // 003521e0 vmulax.xyzw ACC,vf28,vf2
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[29])); const I4 b_ = cop4(VUN_BC(ld4(VP[2]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 003521e4 vmadday.xyzw ACC,vf29,vf2
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[30])); const I4 b_ = cop4(VUN_BC(ld4(VP[2]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 003521e8 vmaddaz.xyzw ACC,vf30,vf2
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[31])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 0)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[2], r_); }  // 003521ec vmaddx.xyzw vf2,vf31,vf0
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[28])); const I4 b_ = cop4(VUN_BC(ld4(VP[3]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[kVpAcc], r_); }  // 003521f0 vmulax.xyzw ACC,vf28,vf3
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[29])); const I4 b_ = cop4(VUN_BC(ld4(VP[3]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 003521f4 vmadday.xyzw ACC,vf29,vf3
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[30])); const I4 b_ = cop4(VUN_BC(ld4(VP[3]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 003521f8 vmaddaz.xyzw ACC,vf30,vf3
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[31])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 0)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[3], r_); }  // 003521fc vmaddx.xyzw vf3,vf31,vf0
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[28])); const I4 b_ = cop4(VUN_BC(ld4(VP[4]), 0)); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vmul(a_, b_)); st4m<15>(VP[kVpAcc], r_); }  // 00352200 vmulax.xyzw ACC,vf28,vf4
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[29])); const I4 b_ = cop4(VUN_BC(ld4(VP[4]), 1)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 00352204 vmadday.xyzw ACC,vf29,vf4
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[30])); const I4 b_ = cop4(VUN_BC(ld4(VP[4]), 2)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[kVpAcc], r_); }  // 00352208 vmaddaz.xyzw ACC,vf30,vf4
    { VUState& s = VS; using namespace vun; const I4 a_ = cop4(ld4(VP[31])); const I4 b_ = cop4(VUN_BC(ld4(VP[0]), 3)); const I4 c_ = cop4(ld4(VP[kVpAcc])); [[maybe_unused]] const I4 r_ = fin_flags<15>(s, vadd(c_, vmul(a_, b_))); st4m<15>(VP[4], r_); }  // 0035220c vmaddw.xyzw vf4,vf31,vf0
    vp_sqc2(c, VP, 1, 29, 0);  // 00352210 sqc2 vf1,0x0(sp)
    vp_sqc2(c, VP, 2, 29, 16);  // 00352214 sqc2 vf2,0x10(sp)
    vp_sqc2(c, VP, 3, 29, 32);  // 00352218 sqc2 vf3,0x20(sp)
    vp_sqc2(c, VP, 4, 29, 48);  // 0035221c sqc2 vf4,0x30(sp)
    I_SQ(c, 0, 29, 64);  // 00352220 sq zero,0x40(sp)
    I_ADDI(c, 29, 29, 80);  // 00352224 addi sp,sp,0x50
    I_ANDI(c, 1, 29, 0x600u);  // 00352228 andi at,sp,0x600
    I_ADDI(c, 2, 0, 1536);  // 0035222c addi v0,zero,0x600
    br = B_NE(c, 1, 2);  // 00352230 bne at,v0,0x00352160 /00352234 addi s8,s8,0x50
    I_ADDI(c, 30, 30, 80);
    if (br) { goto L_00352160; }
    I_ANDI(c, 1, 29, 0x7ffu);  // 00352238 andi at,sp,0x7ff
    I_LUI(c, 4, 0x1000u);  // 0035223c lui a0,0x1000
    I_ORI(c, 4, 4, 0xd000u);  // 00352240 ori a0,a0,0xd000
    I_SUB(c, 2, 29, 1);  // 00352244 sub v0,sp,at
L_00352248:;
    I_LW(c, 3, 4, 0);  // 00352248 lw v1,0x0(a0)
    I_ANDI(c, 3, 3, 0x100u);  // 0035224c andi v1,v1,0x100
    ;  // 00352250 nop 
    ;  // 00352254 nop 
    ;  // 00352258 nop 
    br = B_NE(c, 3, 0);  // 0035225c bne v1,zero,0x00352248 /00352260 nop
    ;
    if (br) { goto L_00352248; }
    I_SW(c, 2, 4, 128);  // 00352264 sw v0,0x80(a0)
    I_SUB(c, 2, 30, 1);  // 00352268 sub v0,s8,at
    I_SW(c, 2, 4, 16);  // 0035226c sw v0,0x10(a0)
    I_SRL(c, 2, 1, 4);  // 00352270 srl v0,at,0x4
    I_SW(c, 2, 4, 32);  // 00352274 sw v0,0x20(a0)
    I_ORI(c, 2, 0, 0x100u);  // 00352278 ori v0,zero,0x100
    I_SW(c, 2, 4, 0);  // 0035227c sw v0,0x0(a0)
    I_SUB(c, 29, 29, 1);  // 00352280 sub sp,sp,at
    I_XORI(c, 29, 29, 0x800u);  // 00352284 j 0x00352160 /00352288 xori sp,sp,0x800
    goto L_00352160;
L_0035228c:;
    I_LHU(c, 22, 17, -2);  // 0035228c lhu s6,-0x2(s1)
    ;  // 00352290 nop 
    I_LW(c, 7, 31, 16252);  // 00352294 lw a3,0x3f7c(ra)
    I_LW(c, 8, 31, 16256);  // 00352298 lw t0,0x3f80(ra)
    I_LW(c, 9, 31, 16260);  // 0035229c lw t1,0x3f84(ra)
    ;  // 003522a0 nop 
L_003522a4:;
    I_LW(c, 1, 20, 0);  // 003522a4 lw at,0x0(s4)
    ;  // 003522a8 nop 
    I_LW(c, 2, 20, 4);  // 003522ac lw v0,0x4(s4)
    I_ADDI(c, 20, 20, 8);  // 003522b0 addi s4,s4,0x8
    I_SQ(c, 10, 29, 0);  // 003522b4 sq t2,0x0(sp)
    ;  // 003522b8 nop 
    I_SW(c, 1, 29, 4);  // 003522bc sw at,0x4(sp)
    I_SRL(c, 2, 2, 4);  // 003522c0 srl v0,v0,0x4
    I_SH(c, 2, 29, 0);  // 003522c4 sh v0,0x0(sp)
    I_ADDI(c, 30, 30, 16);  // 003522c8 addi s8,s8,0x10
    I_SH(c, 7, 29, 8);  // 003522cc sh a3,0x8(sp)
    I_ADDI(c, 29, 29, 16);  // 003522d0 addi sp,sp,0x10
    I_SQ(c, 11, 29, 0);  // 003522d4 sq t3,0x0(sp)
    I_ADDI(c, 30, 30, 16);  // 003522d8 addi s8,s8,0x10
    I_SH(c, 9, 29, 12);  // 003522dc sh t1,0xc(sp)
    I_ADDI(c, 29, 29, 16);  // 003522e0 addi sp,sp,0x10
    I_ADDI(c, 23, 22, 0);  // 003522e4 addi s7,s6,0x0
    I_ADDI(c, 6, 24, 0);  // 003522e8 addi a2,t8,0x0
L_003522ec:;
    I_ADDI(c, 1, 0, 5);  // 003522ec addi at,zero,0x5
    I_ADDI(c, 5, 8, 1);  // 003522f0 addi a1,t0,0x1
    br = B_EQ(c, 23, 0);  // 003522f4 beq s7,zero,0x003523e8 /003522f8 pminw a0,s7,at
    I_PMINW(c, 4, 23, 1);
    if (br) { goto L_003523e8; }
    I_SQ(c, 12, 29, 0);  // 003522fc sq t4,0x0(sp)
    I_SUB(c, 23, 23, 4);  // 00352300 sub s7,s7,a0
    I_SH(c, 8, 29, 8);  // 00352304 sh t0,0x8(sp)
    I_ADDI(c, 30, 30, 16);  // 00352308 addi s8,s8,0x10
    I_SW(c, 4, 29, 12);  // 0035230c sw a0,0xc(sp)
    I_ADDI(c, 29, 29, 16);  // 00352310 addi sp,sp,0x10
L_00352314:;
    I_LW(c, 1, 6, 0);  // 00352314 lw at,0x0(a2)
    I_ADDI(c, 6, 6, 4);  // 00352318 addi a2,a2,0x4
    I_SQ(c, 13, 29, 0);  // 0035231c sq t5,0x0(sp)
    I_ADDI(c, 4, 4, -1);  // 00352320 addi a0,a0,-0x1
    I_SLL(c, 2, 1, 13);  // 00352324 sll v0,at,0xd
    I_SRL(c, 1, 1, 19);  // 00352328 srl at,at,0x13
    I_SH(c, 5, 29, 12);  // 0035232c sh a1,0xc(sp)
    I_SRL(c, 2, 2, 9);  // 00352330 srl v0,v0,0x9
    I_SW(c, 2, 29, 4);  // 00352334 sw v0,0x4(sp)
    I_ADDI(c, 3, 5, 4);  // 00352338 addi v1,a1,0x4
    I_DSLL32(c, 2, 1, 6);  // 0035233c dsll32 v0,at,0x6
    I_DSLL32(c, 1, 1, 5);  // 00352340 dsll32 at,at,0x5
    I_DADD(c, 1, 1, 2);  // 00352344 dadd at,at,v0
    I_ADDI(c, 5, 5, 28);  // 00352348 addi a1,a1,0x1c
    I_SQ(c, 15, 29, 16);  // 0035234c sq t7,0x10(sp)
    I_DADD(c, 1, 1, 15);  // 00352350 dadd at,at,t7
    I_ORI(c, 3, 3, 0x4000u);  // 00352354 ori v1,v1,0x4000
    I_SD(c, 1, 29, 16);  // 00352358 sd at,0x10(sp)
    I_SH(c, 3, 29, 28);  // 0035235c sh v1,0x1c(sp)
    I_ADDI(c, 30, 30, 32);  // 00352360 addi s8,s8,0x20
    br = B_NE(c, 4, 0);  // 00352364 bne a0,zero,0x00352314 /00352368 addi sp,sp,0x20
    I_ADDI(c, 29, 29, 32);
    if (br) { goto L_00352314; }
    I_SQ(c, 14, 29, 0);  // 0035236c sq t6,0x0(sp)
    I_ADDI(c, 29, 29, 16);  // 00352370 addi sp,sp,0x10
    I_ADDI(c, 1, 0, 617);  // 00352374 addi at,zero,0x269
    I_ADDI(c, 2, 0, 38);  // 00352378 addi v0,zero,0x26
    I_SUB(c, 8, 1, 8);  // 0035237c sub t0,at,t0
    I_SUB(c, 9, 2, 9);  // 00352380 sub t1,v0,t1
    I_ANDI(c, 1, 29, 0x600u);  // 00352384 andi at,sp,0x600
    I_ADDI(c, 2, 0, 1536);  // 00352388 addi v0,zero,0x600
    br = B_NE(c, 1, 2);  // 0035238c bne at,v0,0x003522ec /00352390 addi s8,s8,0x10
    I_ADDI(c, 30, 30, 16);
    if (br) { goto L_003522ec; }
    I_ANDI(c, 1, 29, 0x7ffu);  // 00352394 andi at,sp,0x7ff
    I_LUI(c, 4, 0x1000u);  // 00352398 lui a0,0x1000
    I_ORI(c, 4, 4, 0xd000u);  // 0035239c ori a0,a0,0xd000
    I_SUB(c, 2, 29, 1);  // 003523a0 sub v0,sp,at
L_003523a4:;
    I_LW(c, 3, 4, 0);  // 003523a4 lw v1,0x0(a0)
    I_ANDI(c, 3, 3, 0x100u);  // 003523a8 andi v1,v1,0x100
    ;  // 003523ac nop 
    ;  // 003523b0 nop 
    ;  // 003523b4 nop 
    br = B_NE(c, 3, 0);  // 003523b8 bne v1,zero,0x003523a4 /003523bc nop
    ;
    if (br) { goto L_003523a4; }
    I_SW(c, 2, 4, 128);  // 003523c0 sw v0,0x80(a0)
    I_SUB(c, 2, 30, 1);  // 003523c4 sub v0,s8,at
    I_SW(c, 2, 4, 16);  // 003523c8 sw v0,0x10(a0)
    I_SRL(c, 2, 1, 4);  // 003523cc srl v0,at,0x4
    I_SW(c, 2, 4, 32);  // 003523d0 sw v0,0x20(a0)
    I_ORI(c, 2, 0, 0x100u);  // 003523d4 ori v0,zero,0x100
    I_SW(c, 2, 4, 0);  // 003523d8 sw v0,0x0(a0)
    I_SUB(c, 29, 29, 1);  // 003523dc sub sp,sp,at
    I_XORI(c, 29, 29, 0x800u);  // 003523e0 j 0x003522ec /003523e4 xori sp,sp,0x800
    goto L_003522ec;
L_003523e8:;
    I_ADDI(c, 1, 0, 122);  // 003523e8 addi at,zero,0x7a
    ;  // 003523ec nop 
    br = B_NE(c, 20, 21);  // 003523f0 bne s4,s5,0x003522a4 /003523f4 sub a3,at,a3
    I_SUB(c, 7, 1, 7);
    if (br) { goto L_003522a4; }
    I_SW(c, 7, 31, 16252);  // 003523f8 sw a3,0x3f7c(ra)
    I_SW(c, 8, 31, 16256);  // 003523fc sw t0,0x3f80(ra)
    I_SW(c, 9, 31, 16260);  // 00352400 j 0x003520e4 /00352404 sw t1,0x3f84(ra)
    goto L_003520e4;
L_00352408:;
    I_SQ(c, 0, 29, 0);  // 00352408 sq zero,0x0(sp)
    I_LUI(c, 1, 0x1000u);  // 0035240c lui at,0x1000
    I_SW(c, 1, 29, 0);  // 00352410 sw at,0x0(sp)
    I_LUI(c, 1, 0x1300u);  // 00352414 lui at,0x1300
    I_SW(c, 1, 29, 8);  // 00352418 sw at,0x8(sp)
    I_ADDI(c, 29, 29, 16);  // 0035241c addi sp,sp,0x10
    I_ADDI(c, 30, 30, 16);  // 00352420 addi s8,s8,0x10
    ;  // 00352424 nop 
L_00352428:;
    I_ANDI(c, 1, 29, 0x7ffu);  // 00352428 andi at,sp,0x7ff
    I_LUI(c, 4, 0x1000u);  // 0035242c lui a0,0x1000
    I_ORI(c, 4, 4, 0xd000u);  // 00352430 ori a0,a0,0xd000
    I_SUB(c, 2, 29, 1);  // 00352434 sub v0,sp,at
L_00352438:;
    I_LW(c, 3, 4, 0);  // 00352438 lw v1,0x0(a0)
    I_ANDI(c, 3, 3, 0x100u);  // 0035243c andi v1,v1,0x100
    ;  // 00352440 nop 
    ;  // 00352444 nop 
    ;  // 00352448 nop 
    br = B_NE(c, 3, 0);  // 0035244c bne v1,zero,0x00352438 /00352450 nop
    ;
    if (br) { goto L_00352438; }
    br = B_EQ(c, 1, 0);  // 00352454 beq at,zero,0x003524b0 /00352458 nop
    ;
    if (br) { goto L_003524b0; }
    I_SW(c, 2, 4, 128);  // 0035245c sw v0,0x80(a0)
    I_SUB(c, 2, 30, 1);  // 00352460 sub v0,s8,at
    I_SW(c, 2, 4, 16);  // 00352464 sw v0,0x10(a0)
    I_SRL(c, 2, 1, 4);  // 00352468 srl v0,at,0x4
    I_SW(c, 2, 4, 32);  // 0035246c sw v0,0x20(a0)
    I_ORI(c, 2, 0, 0x100u);  // 00352470 ori v0,zero,0x100
    I_SW(c, 2, 4, 0);  // 00352474 sw v0,0x0(a0)
    ;  // 00352478 nop 
L_0035247c:;
    I_LW(c, 3, 4, 0);  // 0035247c lw v1,0x0(a0)
    I_ANDI(c, 3, 3, 0x100u);  // 00352480 andi v1,v1,0x100
    br = B_EQ(c, 3, 0);  // 00352484 beq v1,zero,0x003524b0 /00352488 addi v1,zero,0x10
    I_ADDI(c, 3, 0, 16);
    if (br) { goto L_003524b0; }
L_0035248c:;
    ;  // 0035248c nop 
    I_ADDI(c, 3, 3, -1);  // 00352490 addi v1,v1,-0x1
    ;  // 00352494 nop 
    ;  // 00352498 nop 
    ;  // 0035249c nop 
    br = B_NE(c, 3, 0);  // 003524a0 bne v1,zero,0x0035248c /003524a4 nop
    ;
    if (br) { goto L_0035248c; }
    ;  // 003524a8 j 0x0035247c /003524ac nop
    goto L_0035247c;
L_003524b0:;
    I_LW(c, 1, 31, 16268);  // 003524b0 lw at,0x3f8c(ra)
    I_ADDI(c, 2, 0, -1);  // 003524b4 addi v0,zero,-0x1
    I_SH(c, 2, 1, 0);  // 003524b8 sh v0,0x0(at)
    ;  // 003524bc nop 
    I_LW(c, 2, 31, 16224);  // 003524c0 lw v0,0x3f60(ra)
    I_ADDI(c, 1, 31, 12288);  // 003524c4 addi at,ra,0x3000
    I_SLL(c, 2, 2, 2);  // 003524c8 sll v0,v0,0x2
    I_ADD(c, 2, 1, 2);  // 003524cc add v0,at,v0
L_003524d0:;
    br = B_EQ(c, 1, 2);  // 003524d0 beq at,v0,0x00352514 /003524d4 lw v1,0x0(at)
    I_LW(c, 3, 1, 0);
    if (br) { goto L_00352514; }
    I_ADDI(c, 1, 1, 4);  // 003524d8 addi at,at,0x4
    ;  // 003524dc nop 
    ;  // 003524e0 nop 
    br = B_EQ(c, 3, 0);  // 003524e4 beq v1,zero,0x003524d0 /003524e8 srl a0,v1,0x10
    I_SRL(c, 4, 3, 16);
    if (br) { goto L_003524d0; }
    I_ANDI(c, 4, 4, 0xfff0u);  // 003524ec andi a0,a0,0xfff0
    shrub_block_bytes(c);  // (host: the same, not cut to 16 bits)
    I_SLL(c, 3, 3, 12);  // 003524f0 sll v1,v1,0xc
    I_SRL(c, 3, 3, 8);  // 003524f4 srl v1,v1,0x8
    I_LUI(c, 5, 0x2000u);  // 003524f8 lui a1,0x2000
    I_SQ(c, 0, 3, -16);  // 003524fc sq zero,-0x10(v1)
    I_ADD(c, 4, 3, 4);  // 00352500 add a0,v1,a0
    I_SW(c, 5, 3, -16);  // 00352504 sw a1,-0x10(v1)
    ;  // 00352508 nop 
    I_SW(c, 4, 3, -12);  // 0035250c j 0x003524d0 /00352510 sw a0,-0xc(v1)
    goto L_003524d0;
L_00352514:;
    I_LW(c, 1, 31, 16272);  // 00352514 lw at,0x3f90(ra)
    I_LW(c, 2, 31, 16276);  // 00352518 lw v0,0x3f94(ra)
    I_LW(c, 3, 31, 16280);  // 0035251c lw v1,0x3f98(ra)
    I_LUI(c, 4, 0x2000u);  // 00352520 lui a0,0x2000
    I_SW(c, 4, 1, 0);  // 00352524 sw a0,0x0(at)
    I_SW(c, 4, 2, 0);  // 00352528 sw a0,0x0(v0)
    I_SW(c, 4, 3, 0);  // 0035252c sw a0,0x0(v1)
    I_ADDI(c, 4, 2, 16);  // 00352530 addi a0,v0,0x10
    I_SW(c, 4, 1, 4);  // 00352534 sw a0,0x4(at)
    I_ADDI(c, 4, 3, 16);  // 00352538 addi a0,v1,0x10
    I_SW(c, 4, 2, 4);  // 0035253c sw a0,0x4(v0)
    I_ADDI(c, 4, 1, 16);  // 00352540 addi a0,at,0x10
    I_SW(c, 4, 3, 4);  // 00352544 sw a0,0x4(v1)
    ;  // 00352548 nop 
    I_SW(c, 30, 28, static_cast<int32_t>(G.packet_cursor - t.gp));  // 0035254c sw s8,0x3cd8(gp)
    ;  // 00352550 nop 
    I_LUI(c, 1, 0x7000u);  // 00352554 lui at,0x7000
    I_LD(c, 31, 1, 16376);  // 00352558 ld ra,0x3ff8(at)
    I_LD(c, 30, 1, 16368);  // 0035255c ld s8,0x3ff0(at)
    I_LD(c, 29, 1, 16360);  // 00352560 ld sp,0x3fe8(at)
    I_LD(c, 23, 1, 16352);  // 00352564 ld s7,0x3fe0(at)
    I_LD(c, 22, 1, 16344);  // 00352568 ld s6,0x3fd8(at)
    I_LD(c, 21, 1, 16336);  // 0035256c ld s5,0x3fd0(at)
    I_LD(c, 20, 1, 16328);  // 00352570 ld s4,0x3fc8(at)
    I_LD(c, 19, 1, 16320);  // 00352574 ld s3,0x3fc0(at)
    I_LD(c, 18, 1, 16312);  // 00352578 ld s2,0x3fb8(at)
    I_LD(c, 17, 1, 16304);  // 0035257c ld s1,0x3fb0(at)
    I_LD(c, 16, 1, 16296);  // 00352580 ld s0,0x3fa8(at)
    ;  // 00352584 jr ra /00352588 nop
    { vp_store(VS, VP); return; }
    // (not reached: the last block jumps back or returns)
    vp_store(VS, VP);
}

// ---- tools/recomp/promote_vu.py: end ----

}  // namespace rac2::game
