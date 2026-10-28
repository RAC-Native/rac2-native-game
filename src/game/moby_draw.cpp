// The moby pass's draw loop (rac1-native's moby_draw_loop 0x2559c0, its src/game/ovl/moby_draw.cpp): every image's copy
// replaced by one port through the images' table (image_table.h). docs/image-table.md, "The moby draw loop".
//
// It culls the level's mobys against the view and the visible zones, picks each one's level of detail, lights it, and
// writes per moby the VIF1 chain for the VU1 moby programs into the frame's packet buffer and a skinning record
// through the scratchpad (0x2800 / 0x2c00) into the ring the joints' pass fills the chain's matrices from; the mobys
// whose shadow is seen are kept for a second pass (0x3000 ..) after the first chain's end. Hand-written assembly,
// software-pipelined: its VU0 macro code interleaved with the EE's, values parked in the 128-bit registers' high halves
// (s4: the far mesh; s5: the deferred list's end; s6: the visible zones' count; s7: the LOD bias; sp: the packet
// buffer's limit), the scratchpad's DMA started by its registers (0x1000d000 fromSPR, 0x1000d400 toSPR).
//
// The port keeps it instruction for instruction, from RC2's generated code (each line's MIPS as its comment, labels by
// address): the same registers in the context, VU0 through the same operations, so its results are the generated
// function's bit for bit (the port checker proves it). What it adds: one body for the 28 copies (their globals from the
// table: G.), and the draw observer (moby_draw.h) at the record's send, as rac1's.
//
// RC2's differences from rac1's loop (docs/port-render-inventory.md): one more toSPR at its start (the moby state at
// moby_spr_src); 0x3c0 bytes of group depths; the LOD from the moby's +0x62 / +0x63 (rac1 +0x72 / +0x73); the moby
// side test hooked for the widened view (fixes.py _moby_side: rc::moby_side_in / out, as in the generated copies).
#include "game/image_table.h"
#include "game/moby_draw.h"
#include "game/ports.h"

#include <runtime/recomp/rc_ops.h>
#include <runtime/vu/vu_native.h>

#include <cstring>

namespace rac2::game {

MobyDrawObserver g_moby_draw_observer = nullptr;

namespace {

using namespace rac2::rc;

constexpr uint32_t SPR = 0x70000000u;

// the halves a lui / addiu pair builds an address from
uint32_t hi(uint32_t a) { return (a + 0x8000u) & 0xffff0000u; }
int32_t lo(uint32_t a) { return static_cast<int16_t>(a & 0xffffu); }

// (host) VU0's vf15..vf18: the moby's model-to-view rows as the loop computed them
void save_rows(float (&rows)[4][4]) {
    const VUState& s = rc::vu0_sync();
    for (int r = 0; r < 4; ++r)
        for (int i = 0; i < 4; ++i) std::memcpy(&rows[r][i], &s.vf[15 + r].u[i], 4);
}

}  // namespace

// moby_draw_loop(a0 the first moby, a1 the ring's next record, a2 the count (-1: to the list's end), a3 the deferred
// pass wanted): v0 the ring's next record.
// orig: L1:0x0030db30 (L22 0x31d2d0, front 0x2a4e68: every image's copy, image_table.h)
void moby_draw_loop(Ctx& c) {
    const ImageTable& t = image_row("moby_draw_loop");
    const ImageTable::Globals& G = t.g;
    uint32_t chain_begin = 0, far_lod = 0;  // (host, for the observer)
    float rows[4][4] = {};
    bool br = false; (void)br;
    moby_lod_begin();  // (host: the level of detail, moby_lod.cpp)
L_0030db30:;
    I_LUI(c, 1, 0x7000u);  // 0030db30 lui at,0x7000
    I_SD(c, 31, 1, 16376);  // 0030db34 sd ra,0x3ff8(at)
    I_SD(c, 30, 1, 16368);  // 0030db38 sd s8,0x3ff0(at)
    I_SD(c, 29, 1, 16360);  // 0030db3c sd sp,0x3fe8(at)
    I_SD(c, 23, 1, 16352);  // 0030db40 sd s7,0x3fe0(at)
    I_SD(c, 22, 1, 16344);  // 0030db44 sd s6,0x3fd8(at)
    I_SD(c, 21, 1, 16336);  // 0030db48 sd s5,0x3fd0(at)
    I_SD(c, 20, 1, 16328);  // 0030db4c sd s4,0x3fc8(at)
    I_SD(c, 19, 1, 16320);  // 0030db50 sd s3,0x3fc0(at)
    I_SD(c, 18, 1, 16312);  // 0030db54 sd s2,0x3fb8(at)
    I_SD(c, 17, 1, 16304);  // 0030db58 sd s1,0x3fb0(at)
    I_SD(c, 16, 1, 16296);  // 0030db5c sd s0,0x3fa8(at)
    I_ADDI(c, 30, 4, -256);  // 0030db60 addi s8,a0,-0x100
    I_SLL(c, 21, 6, 8);  // 0030db64 sll s5,a2,0x8
    I_ADDI(c, 25, 5, 0);  // 0030db68 addi t9,a1,0x0
    I_ADD(c, 21, 21, 4);  // 0030db6c add s5,s5,a0
    I_ADDI(c, 1, 0, 11264);  // 0030db70 addi at,zero,0x2c00
    I_ADDI(c, 31, 0, 0);  // 0030db74 addi ra,zero,0x0
    I_MOVN(c, 31, 1, 7);  // 0030db78 movn ra,at,a3
    I_LUI(c, 10, 0x1000u);  // 0030db7c lui t2,0x1000
    c.set32(3, static_cast<int32_t>(hi(G.moby_spr_src)));  // 0030db80 lui v1,0x1b
    I_ADDIU(c, 3, 3, lo(G.moby_spr_src));  // 0030db84 addiu v1,v1,0x2394
    c.set32(2, static_cast<int32_t>(hi(G.moby_spr_src2)));  // 0030db88 lui v0,0x1b
    I_ADDIU(c, 2, 2, lo(G.moby_spr_src2));  // 0030db8c addiu v0,v0,0x2398
    I_LW(c, 3, 3, 0);  // 0030db90 lw v1,0x0(v1)
    I_ORI(c, 10, 10, 0xd400u);  // 0030db94 ori t2,t2,0xd400
    I_LW(c, 2, 2, 0);  // 0030db98 lw v0,0x0(v0)
    ;  // 0030db9c nop 
    I_SW(c, 2, 10, 16);  // 0030dba0 sw v0,0x10(t2)
    I_ADDI(c, 2, 0, 0);  // 0030dba4 addi v0,zero,0x0
    I_SW(c, 2, 10, 128);  // 0030dba8 sw v0,0x80(t2)
    I_ADDI(c, 2, 3, 128);  // 0030dbac addi v0,v1,0x80
    I_SW(c, 2, 10, 32);  // 0030dbb0 sw v0,0x20(t2)
    I_ORI(c, 2, 0, 0x100u);  // 0030dbb4 ori v0,zero,0x100
    I_SW(c, 2, 10, 0);  // 0030dbb8 sw v0,0x0(t2)
    I_LUI(c, 22, 0x7000u);  // 0030dbbc lui s6,0x7000
    I_ADDI(c, 2, 22, 10240);  // 0030dbc0 addi v0,s6,0x2800
    I_ADDI(c, 1, 22, 9728);  // 0030dbc4 addi at,s6,0x2600
L_0030dbc8:;
    I_SQ(c, 0, 1, 0);  // 0030dbc8 sq zero,0x0(at)
    I_SQ(c, 0, 1, 16);  // 0030dbcc sq zero,0x10(at)
    I_SQ(c, 0, 1, 32);  // 0030dbd0 sq zero,0x20(at)
    I_SQ(c, 0, 1, 48);  // 0030dbd4 sq zero,0x30(at)
    I_ADDI(c, 1, 1, 64);  // 0030dbd8 addi at,at,0x40
    ;  // 0030dbdc nop 
    br = B_NE(c, 1, 2);  // 0030dbe0 bne at,v0,0x0030dbc8 /0030dbe4 nop
    ;
    if (br) { goto L_0030dbc8; }
    I_ADDI(c, 2, 22, 14336);  // 0030dbe8 addi v0,s6,0x3800
    c.set32(1, static_cast<int32_t>(hi(G.zone_masks)));  // 0030dbec lui at,0x1c
    I_ADDIU(c, 1, 1, lo(G.zone_masks));  // 0030dbf0 addiu at,at,-0x8c0
    I_ADDI(c, 3, 2, 128);  // 0030dbf4 addi v1,v0,0x80
L_0030dbf8:;
    I_LQ(c, 4, 1, 0);  // 0030dbf8 lq a0,0x0(at)
    I_LQ(c, 5, 1, 16);  // 0030dbfc lq a1,0x10(at)
    I_SQ(c, 4, 2, 0);  // 0030dc00 sq a0,0x0(v0)
    I_ADDI(c, 1, 1, 32);  // 0030dc04 addi at,at,0x20
    I_SQ(c, 5, 2, 16);  // 0030dc08 sq a1,0x10(v0)
    I_ADDI(c, 2, 2, 32);  // 0030dc0c addi v0,v0,0x20
    br = B_NE(c, 2, 3);  // 0030dc10 bne v0,v1,0x0030dbf8 /0030dc14 nop
    ;
    if (br) { goto L_0030dbf8; }
    I_ADDI(c, 2, 22, 13056);  // 0030dc18 addi v0,s6,0x3300
    c.set32(1, static_cast<int32_t>(hi(G.shadow_table)));  // 0030dc1c lui at,0x1b
    I_ADDIU(c, 1, 1, lo(G.shadow_table));  // 0030dc20 addiu at,at,0x2590
    I_ADDI(c, 3, 2, 64);  // 0030dc24 addi v1,v0,0x40
L_0030dc28:;
    I_LQ(c, 4, 1, 0);  // 0030dc28 lq a0,0x0(at)
    I_LQ(c, 5, 1, 16);  // 0030dc2c lq a1,0x10(at)
    I_SQ(c, 4, 2, 0);  // 0030dc30 sq a0,0x0(v0)
    I_ADDI(c, 1, 1, 32);  // 0030dc34 addi at,at,0x20
    I_SQ(c, 5, 2, 16);  // 0030dc38 sq a1,0x10(v0)
    I_ADDI(c, 2, 2, 32);  // 0030dc3c addi v0,v0,0x20
    br = B_NE(c, 2, 3);  // 0030dc40 bne v0,v1,0x0030dc28 /0030dc44 nop
    ;
    if (br) { goto L_0030dc28; }
L_0030dc48:;
    I_LW(c, 2, 10, 0);  // 0030dc48 lw v0,0x0(t2)
    ;  // 0030dc4c nop 
    ;  // 0030dc50 nop 
    ;  // 0030dc54 nop 
    I_ANDI(c, 2, 2, 0x100u);  // 0030dc58 andi v0,v0,0x100
    ;  // 0030dc5c nop 
    br = B_NE(c, 2, 0);  // 0030dc60 bne v0,zero,0x0030dc48 /0030dc64 nop
    ;
    if (br) { goto L_0030dc48; }
    I_LUI(c, 10, 0x1000u);  // 0030dc68 lui t2,0x1000
    c.set32(2, static_cast<int32_t>(hi(G.light_block)));  // 0030dc6c lui v0,0x1c
    I_ADDIU(c, 2, 2, lo(G.light_block));  // 0030dc70 addiu v0,v0,0x7240
    I_ORI(c, 10, 10, 0xd400u);  // 0030dc74 ori t2,t2,0xd400
    I_SW(c, 2, 10, 16);  // 0030dc78 sw v0,0x10(t2)
    I_ADDI(c, 2, 0, 8192);  // 0030dc7c addi v0,zero,0x2000
    I_SW(c, 2, 10, 128);  // 0030dc80 sw v0,0x80(t2)
    I_ADDI(c, 2, 0, 80);  // 0030dc84 addi v0,zero,0x50
    I_SW(c, 2, 10, 32);  // 0030dc88 sw v0,0x20(t2)
    I_ORI(c, 2, 0, 0x100u);  // 0030dc8c ori v0,zero,0x100
    I_SW(c, 2, 10, 0);  // 0030dc90 sw v0,0x0(t2)
    ;  // 0030dc94 nop 
    I_LW(c, 29, 28, static_cast<int32_t>(G.packet_cursor - t.gp));  // 0030dc98 lw sp,0x3cd8(gp)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) + cop(s.vf[0].u[3])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[11].u[0] = r0; status(s); }  // 0030dc9c vaddw.x vf11,vf0,vf0
    I_LQ(c, 1, 28, static_cast<int32_t>(G.moby_tmpl - t.gp));  // 0030dca0 lq at,-0x2590(gp)
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.vf[0].u[1]) - cop(s.vf[0].u[3])); macclr(s, 2); macclr(s, 3); s.vf[11].u[1] = r1; status(s); }  // 0030dca4 vsubw.y vf11,vf0,vf0
    I_LW(c, 2, 28, static_cast<int32_t>(G.packet_limit - t.gp));  // 0030dca8 lw v0,0x3cdc(gp)
    ;  // 0030dcac nop 
    I_PCPYLD(c, 29, 2, 29);  // 0030dcb0 pcpyld sp,v0,sp
    I_SQ(c, 1, 22, 16208);  // 0030dcb4 sq at,0x3f50(s6)
    I_LW(c, 1, 28, static_cast<int32_t>(G.moby_lod_bias - t.gp));  // 0030dcb8 lw at,-0x4f38(gp)
    I_SLL(c, 1, 1, 10);  // 0030dcbc sll at,at,0xa
    I_LW(c, 23, 28, static_cast<int32_t>(G.moby_lod_max - t.gp));  // 0030dcc0 lw s7,0x3584(gp)
    I_PCPYLD(c, 23, 1, 23);  // 0030dcc4 pcpyld s7,at,s7
    I_LUI(c, 1, 0x4480u);  // 0030dcc8 lui at,0x4480
    I_ADDI(c, 2, 22, 4096);  // 0030dccc addi v0,s6,0x1000
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030dcd0 qmtc2 at,vf1
    I_PCPYLD(c, 21, 2, 21);  // 0030dcd4 pcpyld s5,v0,s5
    c.set32(1, static_cast<int32_t>(hi(G.camera)));  // 0030dcd8 lui at,0x1c
    I_ADDIU(c, 1, 1, lo(G.camera));  // 0030dcdc addiu at,at,-0x6c80
    I_LQC2(c, 24, 1, 320);  // 0030dce0 lqc2 vf24,0x140(at)
    I_LQC2(c, 25, 1, 0);  // 0030dce4 lqc2 vf25,0x0(at)
    I_LQC2(c, 26, 1, 16);  // 0030dce8 lqc2 vf26,0x10(at)
    I_LQC2(c, 27, 1, 32);  // 0030dcec lqc2 vf27,0x20(at)
    I_LQC2(c, 28, 1, 64);  // 0030dcf0 lqc2 vf28,0x40(at)
    I_LQC2(c, 29, 1, 80);  // 0030dcf4 lqc2 vf29,0x50(at)
    I_LQC2(c, 30, 1, 96);  // 0030dcf8 lqc2 vf30,0x60(at)
    I_LQC2(c, 31, 1, 112);  // 0030dcfc lqc2 vf31,0x70(at)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[24].u[0]) * cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[24].u[1]) * cop(s.vf[1].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[24].u[2]) * cop(s.vf[1].u[0])); macclr(s, 3); s.vf[24].u[0] = r0; s.vf[24].u[1] = r1; s.vf[24].u[2] = r2; status(s); }  // 0030dd00 vmulx.xyz vf24,vf24,vf1
    I_ADDI(c, 24, 22, 11264);  // 0030dd04 addi t8,s6,0x2c00
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); macclr(s, 1); macclr(s, 2); const uint32_t r3 = macw(s, 3, cop(s.vf[0].u[3]) * cop(s.vf[1].u[0])); s.vf[24].u[3] = r3; status(s); }  // 0030dd08 vmulx.w vf24,vf0,vf1
    ;  // 0030dd0c nop 
    c.set32(1, static_cast<int32_t>(hi(G.projection)));  // 0030dd10 lui at,0x1c
    I_ADDIU(c, 1, 1, lo(G.projection));  // 0030dd14 addiu at,at,-0x2640
    I_LQC2(c, 19, 1, 160);  // 0030dd18 lqc2 vf19,0xa0(at)
    I_LQC2(c, 20, 1, 176);  // 0030dd1c lqc2 vf20,0xb0(at)
    I_LQC2(c, 21, 1, 464);  // 0030dd20 lqc2 vf21,0x1d0(at)
    I_LQC2(c, 22, 1, 480);  // 0030dd24 lqc2 vf22,0x1e0(at)
    I_LQC2(c, 23, 1, 496);  // 0030dd28 lqc2 vf23,0x1f0(at)
    ;  // 0030dd2c nop 
    c.set32(2, static_cast<int32_t>(hi(G.moby_gs_tmpl)));  // 0030dd30 lui v0,0x29
    I_ADDIU(c, 2, 2, lo(G.moby_gs_tmpl));  // 0030dd34 addiu v0,v0,-0x2ac0
    I_LQ(c, 3, 2, 0);  // 0030dd38 lq v1,0x0(v0)
    I_LQ(c, 4, 2, 16);  // 0030dd3c lq a0,0x10(v0)
    I_LQ(c, 5, 2, 32);  // 0030dd40 lq a1,0x20(v0)
    I_LQ(c, 6, 2, 48);  // 0030dd44 lq a2,0x30(v0)
    I_LQ(c, 7, 2, 64);  // 0030dd48 lq a3,0x40(v0)
    I_SQ(c, 3, 22, 16128);  // 0030dd4c sq v1,0x3f00(s6)
    I_SQ(c, 4, 22, 16144);  // 0030dd50 sq a0,0x3f10(s6)
    I_SQ(c, 5, 22, 16160);  // 0030dd54 sq a1,0x3f20(s6)
    I_SQ(c, 6, 22, 16176);  // 0030dd58 sq a2,0x3f30(s6)
    I_SQ(c, 7, 22, 16192);  // 0030dd5c sq a3,0x3f40(s6)
    I_LQ(c, 1, 28, static_cast<int32_t>(G.moby_chain_tmpl - t.gp));  // 0030dd60 lq at,-0x2580(gp)
    I_LQ(c, 2, 28, static_cast<int32_t>(G.moby_chain_tmpl + 0x10 - t.gp));  // 0030dd64 lq v0,-0x2570(gp)
    I_LQ(c, 3, 28, static_cast<int32_t>(G.moby_chain_tmpl + 0x20 - t.gp));  // 0030dd68 lq v1,-0x2560(gp)
    I_LQ(c, 4, 28, static_cast<int32_t>(G.moby_chain_tmpl + 0x30 - t.gp));  // 0030dd6c lq a0,-0x2550(gp)
    I_LQ(c, 5, 28, static_cast<int32_t>(G.moby_chain_tmpl + 0x40 - t.gp));  // 0030dd70 lq a1,-0x2540(gp)
    I_LQ(c, 6, 28, static_cast<int32_t>(G.moby_chain_tmpl + 0x50 - t.gp));  // 0030dd74 lq a2,-0x2530(gp)
    I_SQ(c, 1, 22, 16000);  // 0030dd78 sq at,0x3e80(s6)
    I_SQ(c, 2, 22, 16016);  // 0030dd7c sq v0,0x3e90(s6)
    I_SQ(c, 3, 22, 16032);  // 0030dd80 sq v1,0x3ea0(s6)
    I_SQ(c, 4, 22, 16048);  // 0030dd84 sq a0,0x3eb0(s6)
    I_SQ(c, 5, 22, 16064);  // 0030dd88 sq a1,0x3ec0(s6)
    I_SQ(c, 6, 22, 16080);  // 0030dd8c sq a2,0x3ed0(s6)
    I_LQ(c, 1, 28, static_cast<int32_t>(G.moby_chain_tmpl + 0x60 - t.gp));  // 0030dd90 lq at,-0x2520(gp)
    I_SQ(c, 1, 22, 16096);  // 0030dd94 sq at,0x3ee0(s6)
    I_SQ(c, 0, 29, 0);  // 0030dd98 sq zero,0x0(sp)
    I_LUI(c, 1, 0x1000u);  // 0030dd9c lui at,0x1000
    I_SW(c, 1, 29, 0);  // 0030dda0 sw at,0x0(sp)
    I_ADDI(c, 1, 0, 5120);  // 0030dda4 addi at,zero,0x1400
    I_SH(c, 1, 29, 14);  // 0030dda8 sh at,0xe(sp)
    I_ADDI(c, 1, 0, 0);  // 0030ddac addi at,zero,0x0
    I_SH(c, 1, 29, 12);  // 0030ddb0 sh at,0xc(sp)
    I_ADDI(c, 29, 29, 16);  // 0030ddb4 addi sp,sp,0x10
    I_SQ(c, 0, 29, 0);  // 0030ddb8 sq zero,0x0(sp)
    c.set32(1, static_cast<int32_t>(hi(G.moby_vu1_setup)));  // 0030ddbc lui at,0x1b
    I_ADDIU(c, 1, 1, lo(G.moby_vu1_setup));  // 0030ddc0 addiu at,at,-0x38c0
    I_LUI(c, 2, 0x3000u);  // 0030ddc4 lui v0,0x3000
    I_SW(c, 1, 29, 4);  // 0030ddc8 sw at,0x4(sp)
    I_ADDI(c, 2, 2, 4);  // 0030ddcc addi v0,v0,0x4
    I_SW(c, 2, 29, 0);  // 0030ddd0 sw v0,0x0(sp)
    I_ADDI(c, 29, 29, 16);  // 0030ddd4 addi sp,sp,0x10
    I_LQ(c, 2, 22, 16208);  // 0030ddd8 lq v0,0x3f50(s6)
    ;  // 0030dddc nop 
    I_SQ(c, 2, 29, 0);  // 0030dde0 sq v0,0x0(sp)
    c.set32(1, static_cast<int32_t>(hi(G.projection)));  // 0030dde4 lui at,0x1c
    I_ADDIU(c, 1, 1, lo(G.projection));  // 0030dde8 addiu at,at,-0x2640
    I_SQ(c, 2, 29, 112);  // 0030ddec sq v0,0x70(sp)
    I_ADDI(c, 2, 0, 6);  // 0030ddf0 addi v0,zero,0x6
    I_ADDI(c, 3, 0, 291);  // 0030ddf4 addi v1,zero,0x123
    I_SB(c, 2, 29, 0);  // 0030ddf8 sb v0,0x0(sp)
    I_SB(c, 2, 29, 14);  // 0030ddfc sb v0,0xe(sp)
    I_SB(c, 2, 29, 112);  // 0030de00 sb v0,0x70(sp)
    I_SB(c, 2, 29, 126);  // 0030de04 sb v0,0x7e(sp)
    I_SH(c, 3, 29, 12);  // 0030de08 sh v1,0xc(sp)
    I_ADDI(c, 3, 0, 647);  // 0030de0c addi v1,zero,0x287
    I_SH(c, 3, 29, 124);  // 0030de10 sh v1,0x7c(sp)
    I_ADDI(c, 29, 29, 224);  // 0030de14 addi sp,sp,0xe0
    I_LQ(c, 4, 1, 0);  // 0030de18 lq a0,0x0(at)
    I_LQ(c, 5, 1, 16);  // 0030de1c lq a1,0x10(at)
    I_LQ(c, 6, 1, 32);  // 0030de20 lq a2,0x20(at)
    I_LQ(c, 7, 1, 48);  // 0030de24 lq a3,0x30(at)
    I_LQ(c, 8, 1, 64);  // 0030de28 lq t0,0x40(at)
    I_LQ(c, 9, 1, 80);  // 0030de2c lq t1,0x50(at)
    I_SQ(c, 4, 29, -208);  // 0030de30 sq a0,-0xd0(sp)
    I_SQ(c, 5, 29, -192);  // 0030de34 sq a1,-0xc0(sp)
    I_SQ(c, 6, 29, -176);  // 0030de38 sq a2,-0xb0(sp)
    I_SQ(c, 7, 29, -160);  // 0030de3c sq a3,-0xa0(sp)
    I_SQ(c, 8, 29, -144);  // 0030de40 sq t0,-0x90(sp)
    I_SQ(c, 9, 29, -128);  // 0030de44 sq t1,-0x80(sp)
    I_SQ(c, 4, 29, -96);  // 0030de48 sq a0,-0x60(sp)
    I_SQ(c, 5, 29, -80);  // 0030de4c sq a1,-0x50(sp)
    I_SQ(c, 6, 29, -64);  // 0030de50 sq a2,-0x40(sp)
    I_SQ(c, 7, 29, -48);  // 0030de54 sq a3,-0x30(sp)
    I_SQ(c, 8, 29, -32);  // 0030de58 sq t0,-0x20(sp)
    I_SQ(c, 9, 29, -16);  // 0030de5c sq t1,-0x10(sp)
L_0030de60:;
    I_LW(c, 2, 10, 0);  // 0030de60 lw v0,0x0(t2)
    ;  // 0030de64 nop 
    ;  // 0030de68 nop 
    ;  // 0030de6c nop 
    I_ANDI(c, 2, 2, 0x100u);  // 0030de70 andi v0,v0,0x100
    ;  // 0030de74 nop 
    br = B_NE(c, 2, 0);  // 0030de78 bne v0,zero,0x0030de60 /0030de7c nop
    ;
    if (br) { goto L_0030de60; }
    I_LUI(c, 1, 0x4480u);  // 0030de80 lui at,0x4480
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[3].u[0] = static_cast<uint32_t>(g.lo); s.vf[3].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[3].u[2] = static_cast<uint32_t>(g.hi); s.vf[3].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030de84 qmtc2 at,vf3
    I_LUI(c, 1, 0x3a80u);  // 0030de88 lui at,0x3a80
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[4].u[0] = static_cast<uint32_t>(g.lo); s.vf[4].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[4].u[2] = static_cast<uint32_t>(g.hi); s.vf[4].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030de8c qmtc2 at,vf4
    I_ADDI(c, 1, 22, 9216);  // 0030de90 addi at,s6,0x2400
    I_ADDI(c, 2, 22, 9472);  // 0030de94 addi v0,s6,0x2500
    I_ADDI(c, 3, 22, 9216);  // 0030de98 addi v1,s6,0x2400
    I_ADDI(c, 4, 0, 0);  // 0030de9c addi a0,zero,0x0
L_0030dea0:;
    br = B_EQ(c, 1, 2);  // 0030dea0 beq at,v0,0x0030dee8 /0030dea4 ld a1,0x10(at)
    I_LD(c, 5, 1, 16);
    if (br) { goto L_0030dee8; }
    ;  // 0030dea8 nop 
    ;  // 0030deac nop 
    ;  // 0030deb0 nop 
    ;  // 0030deb4 nop 
    br = B_EQ(c, 5, 0);  // 0030deb8 beq a1,zero,0x0030dea0 /0030debc addi at,at,0x20
    I_ADDI(c, 1, 1, 32);
    if (br) { goto L_0030dea0; }
    I_LQC2(c, 1, 1, -16);  // 0030dec0 lqc2 vf1,-0x10(at)
    I_LQC2(c, 2, 1, -32);  // 0030dec4 lqc2 vf2,-0x20(at)
    rc::cop2(c, 0x4b8123bcu);  // 0030dec8 vdiv Q,vf4x,vf1w
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[1].u[0]) * cop(s.vf[3].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[1].u[1]) * cop(s.vf[3].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[1].u[2]) * cop(s.vf[3].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[1].u[3]) * cop(s.vf[3].u[0])); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; s.vf[1].u[3] = r3; status(s); }  // 0030decc vmulx.xyzw vf1,vf1,vf3
    I_SQC2(c, 1, 3, 16);  // 0030ded0 sqc2 vf1,0x10(v1)
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); macclr(s, 1); macclr(s, 2); const uint32_t r3 = macw(s, 3, cop(s.vf[0].u[3]) * copf(s.q)); s.vf[2].u[3] = r3; status(s); }  // 0030ded4 vmulq.w vf2,vf0,Q
    I_SQC2(c, 2, 3, 0);  // 0030ded8 sqc2 vf2,0x0(v1)
    I_ADDI(c, 4, 4, 1);  // 0030dedc addi a0,a0,0x1
    I_ADDI(c, 3, 3, 32);  // 0030dee0 j 0x0030dea0 /0030dee4 addi v1,v1,0x20
    goto L_0030dea0;
L_0030dee8:;
    br = B_NE(c, 0, 0);  // 0030dee8 bne zero,zero,0x0030def0 /0030deec pcpyld s6,a0,s6
    I_PCPYLD(c, 22, 4, 22);
    if (br) { goto L_0030def0; }
    goto L_0030def0;
L_0030def0:;
    I_LH(c, 2, 30, 306);  // 0030def0 lh v0,0x132(s8)
    I_ADDI(c, 30, 30, 256);  // 0030def4 addi s8,s8,0x100
    br = B_EQ(c, 30, 21);  // 0030def8 beq s8,s5,0x0030ea50 /0030defc lqc2 vf1,0x0(s8)
    I_LQC2(c, 1, 30, 0);
    if (br) { goto L_0030ea50; }
    I_LB(c, 1, 30, 32);  // 0030df00 lb at,0x20(s8)
    I_PMINW(c, 2, 2, 23);  // 0030df04 pminw v0,v0,s7
    moby_lod_dist(c);  // (host: the draw distance scaled)
    I_DSLL32(c, 2, 2, 10);  // 0030df08 dsll32 v0,v0,0xa
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[1].u[0]) - cop(s.vf[24].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[1].u[1]) - cop(s.vf[24].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[1].u[2]) - cop(s.vf[24].u[2])); macclr(s, 3); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; status(s); }  // 0030df0c vsub.xyz vf2,vf1,vf24
    br = B_LTZ(c, 1);  // 0030df10 bltz at,0x0030ea40 /0030df14 qmtc2 v0,vf4
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[2]; s.vf[4].u[0] = static_cast<uint32_t>(g.lo); s.vf[4].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[4].u[2] = static_cast<uint32_t>(g.hi); s.vf[4].u[3] = static_cast<uint32_t>(g.hi >> 32); }
    if (br) { goto L_0030ea40; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[11].u[0]) * cop(s.vf[1].u[3])); const uint32_t r1 = macw(s, 1, cop(s.vf[11].u[1]) * cop(s.vf[1].u[3])); macclr(s, 2); macclr(s, 3); s.vf[3].u[0] = r0; s.vf[3].u[1] = r1; status(s); }  // 0030df18 vmulw.xy vf3,vf11,vf1
    ;  // 0030df1c pref 0x0,0x100(s8)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[4].u[1])) * 1.0f); s.vf[19].u[1] = r1; }  // 0030df20 vitof0.y vf19,vf4
    I_LBU(c, 6, 30, 55);  // 0030df24 lbu a2,0x37(s8)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[25].u[0]) * cop(s.vf[2].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[25].u[1]) * cop(s.vf[2].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[25].u[2]) * cop(s.vf[2].u[0])); macclr(s, 3); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; status(s); }  // 0030df28 vmulax.xyz ACC,vf25,vf2
    I_LBU(c, 7, 30, 54);  // 0030df2c lbu a3,0x36(s8)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[26].u[0]) * cop(s.vf[2].u[1])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[26].u[1]) * cop(s.vf[2].u[1])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[26].u[2]) * cop(s.vf[2].u[1])); macclr(s, 3); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; status(s); }  // 0030df30 vmadday.xyz ACC,vf26,vf2
    I_ADD(c, 6, 6, 22);  // 0030df34 add a2,a2,s6
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[27].u[0]) * cop(s.vf[2].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[27].u[1]) * cop(s.vf[2].u[2])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[27].u[2]) * cop(s.vf[2].u[2])); macclr(s, 3); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; status(s); }  // 0030df38 vmaddz.xyz vf2,vf27,vf2
    I_LBU(c, 6, 6, 14336);  // 0030df3c lbu a2,0x3800(a2)
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.vf[19].u[1]) - cop(s.vf[1].u[3])); macclr(s, 2); macclr(s, 3); s.vf[19].u[1] = r1; status(s); }  // 0030df40 vsubw.y vf19,vf19,vf1
    I_LBU(c, 8, 30, 49);  // 0030df44 lbu t0,0x31(s8)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[22].u[0]) * cop(s.vf[1].u[3])); const uint32_t r1 = macw(s, 1, cop(s.vf[22].u[1]) * cop(s.vf[1].u[3])); macclr(s, 2); macclr(s, 3); s.vf[8].u[0] = r0; s.vf[8].u[1] = r1; status(s); }  // 0030df48 vmulw.xy vf8,vf22,vf1
    I_AND(c, 7, 7, 6);  // 0030df4c and a3,a3,a2
    br = B_EQ(c, 7, 0);  // 0030df50 beq a3,zero,0x0030ea30 /0030df54 lhu t6,0x34(s8)
    I_LHU(c, 14, 30, 52);
    if (br) { goto L_0030ea30; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[3].u[0]) + cop(s.vf[2].u[2])); const uint32_t r1 = macw(s, 1, cop(s.vf[3].u[1]) + cop(s.vf[2].u[2])); macclr(s, 2); macclr(s, 3); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; status(s); }  // 0030df58 vaddz.xy vf1,vf3,vf2
    I_LBU(c, 7, 30, 34);  // 0030df5c lbu a3,0x22(s8)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[20].u[0]) * cop(s.vf[2].u[2])); const uint32_t r1 = macw(s, 1, cop(s.vf[20].u[1]) * cop(s.vf[2].u[2])); macclr(s, 2); macclr(s, 3); s.vf[5].u[0] = r0; s.vf[5].u[1] = r1; status(s); }  // 0030df60 vmulz.xy vf5,vf20,vf2
    I_ANDI(c, 2, 14, 0x81u);  // 0030df64 andi v0,t6,0x81
    br = B_NE(c, 2, 0);  // 0030df68 bne v0,zero,0x0030ea30 /0030df6c vabs.xy vf2,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = (s.vf[2].u[0] & 0x7fffffffu); const uint32_t r1 = (s.vf[2].u[1] & 0x7fffffffu); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; }
    if (br) { goto L_0030ea30; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[8].u[0]) * cop(s.vf[22].u[2])); const uint32_t r1 = macw(s, 1, cop(s.vf[8].u[1]) * cop(s.vf[22].u[2])); macclr(s, 2); macclr(s, 3); s.vf[7].u[0] = r0; s.vf[7].u[1] = r1; status(s); }  // 0030df70 vmulz.xy vf7,vf8,vf22
    I_SLL(c, 9, 7, 1);  // 0030df74 sll t1,a3,0x1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[19].u[0]) - cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[19].u[1]) - cop(s.vf[1].u[1])); macclr(s, 2); macclr(s, 3); s.vf[3].u[0] = r0; s.vf[3].u[1] = r1; status(s); }  // 0030df78 vsub.xy vf3,vf19,vf1
    moby_lod_test(c);  // (host: the game's own distance test)
    I_LBU(c, 10, 30, 35);  // 0030df7c lbu t2,0x23(s8)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[5].u[0]) * cop(s.vf[21].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[5].u[1]) * cop(s.vf[21].u[1])); macclr(s, 2); macclr(s, 3); s.vf[9].u[0] = r0; s.vf[9].u[1] = r1; status(s); }  // 0030df80 vmul.xy vf9,vf5,vf21
    I_SLL(c, 7, 7, 2);  // 0030df84 sll a3,a3,0x2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[2].u[0]) - cop(s.vf[8].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[2].u[1]) - cop(s.vf[8].u[1])); macclr(s, 2); macclr(s, 3); s.vf[6].u[0] = r0; s.vf[6].u[1] = r1; status(s); }  // 0030df88 vsub.xy vf6,vf2,vf8
    I_SLTI(c, 10, 10, 8);  // 0030df8c slti t2,t2,0x8
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[2].u[0]) + cop(s.vf[7].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[2].u[1]) + cop(s.vf[7].u[1])); macclr(s, 2); macclr(s, 3); s.vf[8].u[0] = r0; s.vf[8].u[1] = r1; status(s); }  // 0030df90 vadd.xy vf8,vf2,vf7
    I_LUI(c, 5, 0x4000u);  // 0030df94 lui a1,0x4000
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[1].u[0]) - cop(s.vf[23].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[1].u[1]) - cop(s.vf[23].u[1])); macclr(s, 2); macclr(s, 3); s.vf[4].u[0] = r0; s.vf[4].u[1] = r1; status(s); }  // 0030df98 vsub.xy vf4,vf1,vf23
    I_DADDU(c, 5, 5, 5);  // 0030df9c daddu a1,a1,a1
    br = B_NE(c, 10, 0);  // 0030dfa0 bne t2,zero,0x0030ea30 /0030dfa4 vmax.z vf1,vf0,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r2 = fmax_u(s.vf[0].u[2], s.vf[2].u[2]); s.vf[1].u[2] = r2; }
    if (br) { goto L_0030ea30; }
    { const VUState& s = rc::vu0_xfer(false); c.gpr[1].lo = (static_cast<uint64_t>(s.vf[3].u[1]) << 32) | s.vf[3].u[0]; c.gpr[1].hi = (static_cast<uint64_t>(s.vf[3].u[3]) << 32) | s.vf[3].u[2]; }  // 0030dfa8 qmfc2 at,vf3
    I_AND(c, 6, 14, 31);  // 0030dfac and a2,t6,ra
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[5].u[0]) - cop(s.vf[6].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[5].u[1]) - cop(s.vf[6].u[1])); macclr(s, 2); macclr(s, 3); s.vf[7].u[0] = r0; s.vf[7].u[1] = r1; status(s); }  // 0030dfb0 vsub.xy vf7,vf5,vf6
    I_ADDI(c, 19, 0, 10);  // 0030dfb4 addi s3,zero,0xa
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[9].u[0]) - cop(s.vf[8].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[9].u[1]) - cop(s.vf[8].u[1])); macclr(s, 2); macclr(s, 3); s.vf[8].u[0] = r0; s.vf[8].u[1] = r1; status(s); }  // 0030dfb8 vsub.xy vf8,vf9,vf8
    I_DSLL32(c, 2, 1, 0);  // 0030dfbc dsll32 v0,at,0x0
    br = B_LTZ(c, 1);  // 0030dfc0 bltz at,0x0030ea30 /0030dfc4 qmfc2 a0,vf4
    { const VUState& s = rc::vu0_xfer(false); c.gpr[4].lo = (static_cast<uint64_t>(s.vf[4].u[1]) << 32) | s.vf[4].u[0]; c.gpr[4].hi = (static_cast<uint64_t>(s.vf[4].u[3]) << 32) | s.vf[4].u[2]; }
    if (br) { goto L_0030ea30; }
    br = B_GEZ(c, 2);  // 0030dfc8 bgez v0,0x0030ea30 /0030dfcc vmr32.xy vf1,vf1
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[1].u[0], s.vf[1].u[1], s.vf[1].u[2], s.vf[1].u[3]}; s.vf[1].u[0] = f[1]; s.vf[1].u[1] = f[2]; }
    if (br) { goto L_0030ea30; }
    br = B_NE(c, 6, 0);  // 0030dfd0 bne a2,zero,0x0030ec68 /0030dfd4 qmfc2 v0,vf7
    { const VUState& s = rc::vu0_xfer(false); c.gpr[2].lo = (static_cast<uint64_t>(s.vf[7].u[1]) << 32) | s.vf[7].u[0]; c.gpr[2].hi = (static_cast<uint64_t>(s.vf[7].u[3]) << 32) | s.vf[7].u[2]; }
    if (br) { goto L_0030ec68; }
    { const VUState& s = rc::vu0_xfer(false); c.gpr[3].lo = (static_cast<uint64_t>(s.vf[8].u[1]) << 32) | s.vf[8].u[0]; c.gpr[3].hi = (static_cast<uint64_t>(s.vf[8].u[3]) << 32) | s.vf[8].u[2]; }  // 0030dfd8 qmfc2 v1,vf8
    I_XOR(c, 4, 4, 5);  // 0030dfdc xor a0,a0,a1
    br = B_LTZ(c, 2);  // 0030dfe0 bltz v0,0x0030ea30 /0030dfe4 dsll32 v0,v0,0x0
    I_DSLL32(c, 2, 2, 0);
    if (br) { goto L_0030ea30; }
    br = B_LTZ(c, 2);  // 0030dfe8 bltz v0,0x0030ea30 /0030dfec vftoi0.xy vf1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = ftoi(s.vf[1].u[0], 1.0f); const uint32_t r1 = ftoi(s.vf[1].u[1], 1.0f); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; }
    if (br) { goto L_0030ea30; }
    I_OR(c, 3, 3, 4);  // 0030dff0 or v1,v1,a0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r1 = ftoi(s.vf[3].u[1], 1.0f); s.vf[3].u[1] = r1; }  // 0030dff4 vftoi0.y vf3,vf3
    br = B_LTZ(c, 3);  // 0030dff8 bltz v1,0x0030e010 /0030dffc dsll32 v1,v1,0x0
    I_DSLL32(c, 3, 3, 0);
    if (br) { goto L_0030e010; }
    br = B_LTZ(c, 3);  // 0030e000 bltz v1,0x0030e010 /0030e004 nop
    ;
    if (br) { goto L_0030e010; }
    I_ADDI(c, 19, 0, 14);  // 0030e008 addi s3,zero,0xe
    ;  // 0030e00c nop 
L_0030e010:;
    rc::moby_side_in(c);
    br = B_NE(c, 8, 0);  // 0030e010 bne t0,zero,0x0030e020 /0030e014 addi at,zero,0x1
    I_ADDI(c, 1, 0, 1);
    if (br) { goto L_0030e020; }
    I_SB(c, 1, 30, 49);  // 0030e018 sb at,0x31(s8)
    ;  // 0030e01c nop 
    goto L_0030e020;
L_0030e020:;
    rc::moby_side_out(c);
    moby_lod_out(c);  // (host: a moby drawn only past the game's distance: +0x31 as the culled path leaves it)
    chain_begin = c.r32(29);  // (host: the moby's chain parts start here)
    I_LQC2(c, 18, 30, 16);  // 0030e020 lqc2 vf18,0x10(s8)
    I_ADD(c, 7, 7, 22);  // 0030e024 add a3,a3,s6
    I_LW(c, 1, 7, 14848);  // 0030e028 lw at,0x3a00(a3)
    I_LUI(c, 2, 0x1400u);  // 0030e02c lui v0,0x1400
    I_LW(c, 4, 30, 44);  // 0030e030 lw a0,0x2c(s8)
    I_OR(c, 19, 19, 2);  // 0030e034 or s3,s3,v0
    ;  // 0030e038 pref 0x0,0xc0(s8)
    I_ADDI(c, 18, 0, 2);  // 0030e03c addi s2,zero,0x2
    { const VUState& s = rc::vu0_xfer(false); c.gpr[2].lo = (static_cast<uint64_t>(s.vf[1].u[1]) << 32) | s.vf[1].u[0]; c.gpr[2].hi = (static_cast<uint64_t>(s.vf[1].u[3]) << 32) | s.vf[1].u[2]; }  // 0030e040 qmfc2 v0,vf1
    ;  // 0030e044 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[18].u[0]) * cop(s.vf[24].u[3])); const uint32_t r1 = macw(s, 1, cop(s.vf[18].u[1]) * cop(s.vf[24].u[3])); const uint32_t r2 = macw(s, 2, cop(s.vf[18].u[2]) * cop(s.vf[24].u[3])); macclr(s, 3); s.vf[18].u[0] = r0; s.vf[18].u[1] = r1; s.vf[18].u[2] = r2; status(s); }  // 0030e048 vmulw.xyz vf18,vf18,vf24
    I_XORI(c, 24, 24, 0x400u);  // 0030e04c xori t8,t8,0x400
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[4]; s.vf[10].u[0] = static_cast<uint32_t>(g.lo); s.vf[10].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[10].u[2] = static_cast<uint32_t>(g.hi); s.vf[10].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030e050 qmtc2 a0,vf10
    I_PMINW(c, 2, 2, 1);  // 0030e054 pminw v0,v0,at
    I_SW(c, 2, 7, 14848);  // 0030e058 sw v0,0x3a00(a3)
    ;  // 0030e05c nop 
    I_LD(c, 10, 30, 56);  // 0030e060 ld t2,0x38(s8)
    { const VUState& s = rc::vu0_xfer(false); c.gpr[1].lo = (static_cast<uint64_t>(s.vf[3].u[1]) << 32) | s.vf[3].u[0]; c.gpr[1].hi = (static_cast<uint64_t>(s.vf[3].u[3]) << 32) | s.vf[3].u[2]; }  // 0030e064 qmfc2 at,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[18].u[0]) - cop(s.vf[24].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[18].u[1]) - cop(s.vf[24].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[18].u[2]) - cop(s.vf[24].u[2])); macclr(s, 3); s.vf[18].u[0] = r0; s.vf[18].u[1] = r1; s.vf[18].u[2] = r2; status(s); }  // 0030e068 vsub.xyz vf18,vf18,vf24
    I_LBU(c, 3, 30, 35);  // 0030e06c lbu v1,0x23(s8)
    I_DSRL32(c, 1, 1, 7);  // 0030e070 dsrl32 at,at,0x7
    I_ADDI(c, 2, 0, 128);  // 0030e074 addi v0,zero,0x80
    I_PMINW(c, 1, 1, 2);  // 0030e078 pminw at,at,v0
    (void)rc::vu0_xfer(false);  // 0030e07c qmtc2 zero,vf0
    I_MULT(c, 0, 1, 3);  // 0030e080 mult at,v1
    I_LUI(c, 4, 0x4780u);  // 0030e084 lui a0,0x4780
    I_SQ(c, 0, 24, 64);  // 0030e088 sq zero,0x40(t8)
    I_ANDI(c, 14, 14, 0x2208u);  // 0030e08c andi t6,t6,0x2208
    I_SQ(c, 0, 24, 80);  // 0030e090 sq zero,0x50(t8)
    I_SLTI(c, 1, 1, 128);  // 0030e094 slti at,at,0x80
    I_SQ(c, 0, 24, 96);  // 0030e098 sq zero,0x60(t8)
    I_SLL(c, 1, 1, 3);  // 0030e09c sll at,at,0x3
    I_SQ(c, 0, 24, 112);  // 0030e0a0 sq zero,0x70(t8)
    I_OR(c, 14, 14, 1);  // 0030e0a4 or t6,t6,at
    I_SQ(c, 0, 24, 128);  // 0030e0a8 sq zero,0x80(t8)
    I_PEXTLW(c, 4, 4, 4);  // 0030e0ac pextlw a0,a0,a0
    I_SQ(c, 0, 24, 144);  // 0030e0b0 sq zero,0x90(t8)
    I_PEXTLW(c, 4, 4, 4);  // 0030e0b4 pextlw a0,a0,a0
    I_MFLO(c, 3);  // 0030e0b8 mflo v1
    I_DSRL32(c, 2, 10, 0);  // 0030e0bc dsrl32 v0,t2,0x0
    I_SRL(c, 3, 3, 7);  // 0030e0c0 srl v1,v1,0x7
    ;  // 0030e0c4 nop 
    I_SLL(c, 3, 3, 24);  // 0030e0c8 sll v1,v1,0x18
    I_SQ(c, 0, 24, 160);  // 0030e0cc sq zero,0xa0(t8)
    I_POR(c, 2, 2, 3);  // 0030e0d0 por v0,v0,v1
    (void)rc::vu0_xfer(false);  // 0030e0d4 qmtc2 zero,vf0
    I_PEXTLB(c, 2, 0, 2);  // 0030e0d8 pextlb v0,zero,v0
    (void)rc::vu0_xfer(false);  // 0030e0dc qmtc2 zero,vf0
    I_PEXTLH(c, 2, 0, 2);  // 0030e0e0 pextlh v0,zero,v0
    (void)rc::vu0_xfer(false);  // 0030e0e4 qmtc2 zero,vf0
    I_POR(c, 2, 2, 4);  // 0030e0e8 por v0,v0,a0
    (void)rc::vu0_xfer(false);  // 0030e0ec qmtc2 zero,vf0
    I_SQ(c, 2, 24, 176);  // 0030e0f0 sq v0,0xb0(t8)
    I_PCPYUD(c, 1, 29, 0);  // 0030e0f4 pcpyud at,sp,zero
    I_LQC2(c, 15, 30, 192);  // 0030e0f8 lqc2 vf15,0xc0(s8)
    ;  // 0030e0fc nop 
    I_LQC2(c, 16, 30, 208);  // 0030e100 lqc2 vf16,0xd0(s8)
    I_SUB(c, 1, 1, 29);  // 0030e104 sub at,at,sp
    br = B_LTZ(c, 1);  // 0030e108 bltz at,0x0030ea50 /0030e10c lqc2 vf17,0xe0(s8)
    I_LQC2(c, 17, 30, 224);
    if (br) { goto L_0030ea50; }
    ;  // 0030e110 pref 0x0,0x40(s8)
    ;  // 0030e114 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) - cop(s.vf[15].u[0])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[12].u[0] = r0; status(s); }  // 0030e118 vsub.x vf12,vf0,vf15
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.vf[0].u[1]) - cop(s.vf[16].u[1])); macclr(s, 2); macclr(s, 3); s.vf[13].u[1] = r1; status(s); }  // 0030e11c vsub.y vf13,vf0,vf16
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); macclr(s, 1); const uint32_t r2 = macw(s, 2, cop(s.vf[0].u[2]) - cop(s.vf[17].u[2])); macclr(s, 3); s.vf[14].u[2] = r2; status(s); }  // 0030e120 vsub.z vf14,vf0,vf17
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) - cop(s.vf[15].u[1])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[13].u[0] = r0; status(s); }  // 0030e124 vsuby.x vf13,vf0,vf15
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) - cop(s.vf[15].u[2])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[14].u[0] = r0; status(s); }  // 0030e128 vsubz.x vf14,vf0,vf15
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.vf[0].u[1]) - cop(s.vf[16].u[0])); macclr(s, 2); macclr(s, 3); s.vf[12].u[1] = r1; status(s); }  // 0030e12c vsubx.y vf12,vf0,vf16
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.vf[0].u[1]) - cop(s.vf[16].u[2])); macclr(s, 2); macclr(s, 3); s.vf[14].u[1] = r1; status(s); }  // 0030e130 vsubz.y vf14,vf0,vf16
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); macclr(s, 1); const uint32_t r2 = macw(s, 2, cop(s.vf[0].u[2]) - cop(s.vf[17].u[0])); macclr(s, 3); s.vf[12].u[2] = r2; status(s); }  // 0030e134 vsubx.z vf12,vf0,vf17
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); macclr(s, 1); const uint32_t r2 = macw(s, 2, cop(s.vf[0].u[2]) - cop(s.vf[17].u[1])); macclr(s, 3); s.vf[13].u[2] = r2; status(s); }  // 0030e138 vsuby.z vf13,vf0,vf17
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[15].u[0]) * cop(s.vf[10].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[15].u[1]) * cop(s.vf[10].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[15].u[2]) * cop(s.vf[10].u[0])); macclr(s, 3); s.vf[15].u[0] = r0; s.vf[15].u[1] = r1; s.vf[15].u[2] = r2; status(s); }  // 0030e13c vmulx.xyz vf15,vf15,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[16].u[0]) * cop(s.vf[10].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[16].u[1]) * cop(s.vf[10].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[16].u[2]) * cop(s.vf[10].u[0])); macclr(s, 3); s.vf[16].u[0] = r0; s.vf[16].u[1] = r1; s.vf[16].u[2] = r2; status(s); }  // 0030e140 vmulx.xyz vf16,vf16,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[17].u[0]) * cop(s.vf[10].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[17].u[1]) * cop(s.vf[10].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[17].u[2]) * cop(s.vf[10].u[0])); macclr(s, 3); s.vf[17].u[0] = r0; s.vf[17].u[1] = r1; s.vf[17].u[2] = r2; status(s); }  // 0030e144 vmulx.xyz vf17,vf17,vf10
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[28].u[0]) * cop(s.vf[15].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[28].u[1]) * cop(s.vf[15].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[28].u[2]) * cop(s.vf[15].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[28].u[3]) * cop(s.vf[15].u[0])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 0030e148 vmulax.xyzw ACC,vf28,vf15
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[29].u[0]) * cop(s.vf[15].u[1])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[29].u[1]) * cop(s.vf[15].u[1])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[29].u[2]) * cop(s.vf[15].u[1])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[29].u[3]) * cop(s.vf[15].u[1])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 0030e14c vmadday.xyzw ACC,vf29,vf15
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[30].u[0]) * cop(s.vf[15].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[30].u[1]) * cop(s.vf[15].u[2])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[30].u[2]) * cop(s.vf[15].u[2])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[30].u[3]) * cop(s.vf[15].u[2])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 0030e150 vmaddaz.xyzw ACC,vf30,vf15
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[31].u[0]) * cop(s.vf[15].u[3])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[31].u[1]) * cop(s.vf[15].u[3])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[31].u[2]) * cop(s.vf[15].u[3])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[31].u[3]) * cop(s.vf[15].u[3])); s.vf[15].u[0] = r0; s.vf[15].u[1] = r1; s.vf[15].u[2] = r2; s.vf[15].u[3] = r3; status(s); }  // 0030e154 vmaddw.xyzw vf15,vf31,vf15
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[28].u[0]) * cop(s.vf[16].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[28].u[1]) * cop(s.vf[16].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[28].u[2]) * cop(s.vf[16].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[28].u[3]) * cop(s.vf[16].u[0])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 0030e158 vmulax.xyzw ACC,vf28,vf16
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[29].u[0]) * cop(s.vf[16].u[1])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[29].u[1]) * cop(s.vf[16].u[1])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[29].u[2]) * cop(s.vf[16].u[1])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[29].u[3]) * cop(s.vf[16].u[1])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 0030e15c vmadday.xyzw ACC,vf29,vf16
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[30].u[0]) * cop(s.vf[16].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[30].u[1]) * cop(s.vf[16].u[2])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[30].u[2]) * cop(s.vf[16].u[2])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[30].u[3]) * cop(s.vf[16].u[2])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 0030e160 vmaddaz.xyzw ACC,vf30,vf16
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[31].u[0]) * cop(s.vf[16].u[3])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[31].u[1]) * cop(s.vf[16].u[3])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[31].u[2]) * cop(s.vf[16].u[3])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[31].u[3]) * cop(s.vf[16].u[3])); s.vf[16].u[0] = r0; s.vf[16].u[1] = r1; s.vf[16].u[2] = r2; s.vf[16].u[3] = r3; status(s); }  // 0030e164 vmaddw.xyzw vf16,vf31,vf16
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[28].u[0]) * cop(s.vf[17].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[28].u[1]) * cop(s.vf[17].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[28].u[2]) * cop(s.vf[17].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[28].u[3]) * cop(s.vf[17].u[0])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 0030e168 vmulax.xyzw ACC,vf28,vf17
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[29].u[0]) * cop(s.vf[17].u[1])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[29].u[1]) * cop(s.vf[17].u[1])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[29].u[2]) * cop(s.vf[17].u[1])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[29].u[3]) * cop(s.vf[17].u[1])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 0030e16c vmadday.xyzw ACC,vf29,vf17
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[30].u[0]) * cop(s.vf[17].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[30].u[1]) * cop(s.vf[17].u[2])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[30].u[2]) * cop(s.vf[17].u[2])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[30].u[3]) * cop(s.vf[17].u[2])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 0030e170 vmaddaz.xyzw ACC,vf30,vf17
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[31].u[0]) * cop(s.vf[17].u[3])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[31].u[1]) * cop(s.vf[17].u[3])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[31].u[2]) * cop(s.vf[17].u[3])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[31].u[3]) * cop(s.vf[17].u[3])); s.vf[17].u[0] = r0; s.vf[17].u[1] = r1; s.vf[17].u[2] = r2; s.vf[17].u[3] = r3; status(s); }  // 0030e174 vmaddw.xyzw vf17,vf31,vf17
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[28].u[0]) * cop(s.vf[18].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[28].u[1]) * cop(s.vf[18].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[28].u[2]) * cop(s.vf[18].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[28].u[3]) * cop(s.vf[18].u[0])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 0030e178 vmulax.xyzw ACC,vf28,vf18
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[29].u[0]) * cop(s.vf[18].u[1])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[29].u[1]) * cop(s.vf[18].u[1])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[29].u[2]) * cop(s.vf[18].u[1])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[29].u[3]) * cop(s.vf[18].u[1])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 0030e17c vmadday.xyzw ACC,vf29,vf18
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[30].u[0]) * cop(s.vf[18].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[30].u[1]) * cop(s.vf[18].u[2])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[30].u[2]) * cop(s.vf[18].u[2])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[30].u[3]) * cop(s.vf[18].u[2])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 0030e180 vmaddaz.xyzw ACC,vf30,vf18
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[31].u[0]) * cop(s.vf[0].u[3])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[31].u[1]) * cop(s.vf[0].u[3])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[31].u[2]) * cop(s.vf[0].u[3])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[31].u[3]) * cop(s.vf[0].u[3])); s.vf[18].u[0] = r0; s.vf[18].u[1] = r1; s.vf[18].u[2] = r2; s.vf[18].u[3] = r3; status(s); }  // 0030e184 vmaddw.xyzw vf18,vf31,vf0
    I_LW(c, 17, 30, 36);  // 0030e188 lw s1,0x24(s8)
    ;  // 0030e18c nop 
    I_LBU(c, 15, 30, 99);  // 0030e190 lbu t7,0x63(s8)
    I_ADD(c, 9, 9, 22);  // 0030e194 add t1,t1,s6
    I_LBU(c, 1, 30, 98);  // 0030e198 lbu at,0x62(s8)
    moby_lod_far(c);  // (host: the far mesh's distances scaled)
    I_ADDI(c, 9, 9, 9728);  // 0030e19c addi t1,t1,0x2600
    br = B_NE(c, 15, 0);  // 0030e1a0 bne t7,zero,0x0030eec8 /0030e1a4 qmfc2 t0,vf1
    { const VUState& s = rc::vu0_xfer(false); c.gpr[8].lo = (static_cast<uint64_t>(s.vf[1].u[1]) << 32) | s.vf[1].u[0]; c.gpr[8].hi = (static_cast<uint64_t>(s.vf[1].u[3]) << 32) | s.vf[1].u[2]; }
    if (br) { goto L_0030eec8; }
    goto L_0030e1a8;
L_0030e1a8:;
    I_LW(c, 3, 30, 68);  // 0030e1a8 lw v1,0x44(s8)
    I_PCPYUD(c, 4, 23, 0);  // 0030e1ac pcpyud a0,s7,zero
    ;  // 0030e1b0 pref 0x0,0x0(s1)
    I_PMINW(c, 8, 8, 4);  // 0030e1b4 pminw t0,t0,a0
    I_LW(c, 4, 30, 88);  // 0030e1b8 lw a0,0x58(s8)
    I_SLL(c, 1, 1, 10);  // 0030e1bc sll at,at,0xa
    I_LW(c, 5, 30, 92);  // 0030e1c0 lw a1,0x5c(s8)
    I_PMAXW(c, 8, 8, 0);  // 0030e1c4 pmaxw t0,t0,zero
    I_LW(c, 6, 30, 80);  // 0030e1c8 lw a2,0x50(s8)
    I_SRA(c, 8, 8, 0);  // 0030e1cc sra t0,t0,0x0
    I_LW(c, 7, 30, 84);  // 0030e1d0 lw a3,0x54(s8)
    I_SUB(c, 1, 8, 1);  // 0030e1d4 sub at,t0,at
    I_SW(c, 3, 24, 4);  // 0030e1d8 sw v1,0x4(t8)
    ;  // 0030e1dc nop 
    I_SW(c, 6, 24, 8);  // 0030e1e0 sw a2,0x8(t8)
    I_SW(c, 7, 24, 12);  // 0030e1e4 sw a3,0xc(t8)
    br = B_GTZ(c, 1);  // 0030e1e8 bgtz at,0x0030e210 /0030e1ec lwu t3,0x40(s8)
    I_LWU(c, 11, 30, 64);
    if (br) { goto L_0030e210; }
    I_LBU(c, 8, 9, 0);  // 0030e1f0 lbu t0,0x0(t1)
    I_PCPYLD(c, 20, 0, 20);  // 0030e1f4 pcpyld s4,zero,s4
    I_ADDI(c, 1, 0, 0);  // 0030e1f8 addi at,zero,0x0
    I_LBU(c, 2, 17, 4);  // 0030e1fc lbu v0,0x4(s1)
    I_ADDI(c, 8, 8, 1);  // 0030e200 addi t0,t0,0x1
    I_LBU(c, 6, 17, 8);  // 0030e204 lbu a2,0x8(s1)
    I_SB(c, 8, 9, 0);  // 0030e208 j 0x0030e230 /0030e20c sb t0,0x0(t1)
    goto L_0030e230;
L_0030e210:;
    I_LBU(c, 8, 9, 1);  // 0030e210 lbu t0,0x1(t1)
    I_ADDI(c, 7, 0, 1);  // 0030e214 addi a3,zero,0x1
    I_LBU(c, 1, 17, 4);  // 0030e218 lbu at,0x4(s1)
    I_LBU(c, 2, 17, 5);  // 0030e21c lbu v0,0x5(s1)
    I_ADDI(c, 8, 8, 1);  // 0030e220 addi t0,t0,0x1
    I_LBU(c, 6, 17, 9);  // 0030e224 lbu a2,0x9(s1)
    I_SB(c, 8, 9, 1);  // 0030e228 sb t0,0x1(t1)
    I_PCPYLD(c, 20, 7, 20);  // 0030e22c pcpyld s4,a3,s4
L_0030e230:;
    far_lod = static_cast<uint32_t>(c.gpr[20].hi) & 1;  // (host: s4's high half, the far mesh)
    I_SRL(c, 12, 11, 16);  // 0030e230 srl t4,t3,0x10
    I_LH(c, 20, 30, 124);  // 0030e234 lh s4,0x7c(s8)
    I_LW(c, 8, 17, 24);  // 0030e238 lw t0,0x18(s1)
    I_ANDI(c, 12, 12, 0xffu);  // 0030e23c andi t4,t4,0xff
    I_LW(c, 9, 17, 20);  // 0030e240 lw t1,0x14(s1)
    I_SRL(c, 13, 11, 24);  // 0030e244 srl t5,t3,0x18
    I_LW(c, 17, 17, 0);  // 0030e248 lw s1,0x0(s1)
    I_SW(c, 2, 24, 0);  // 0030e24c sw v0,0x0(t8)
    I_SLL(c, 1, 1, 4);  // 0030e250 sll at,at,0x4
    I_SW(c, 6, 24, 16);  // 0030e254 sw a2,0x10(t8)
    I_SLL(c, 2, 2, 4);  // 0030e258 sll v0,v0,0x4
    I_SW(c, 15, 24, 20);  // 0030e25c sw t7,0x14(t8)
    I_ADD(c, 17, 17, 1);  // 0030e260 add s1,s1,at
    I_SW(c, 8, 24, 24);  // 0030e264 sw t0,0x18(t8)
    I_ADD(c, 16, 17, 2);  // 0030e268 add s0,s1,v0
    I_SW(c, 9, 24, 28);  // 0030e26c sw t1,0x1c(t8)
    br = B_EQ(c, 6, 0);  // 0030e270 beq a2,zero,0x0030e2d8 /0030e274 andi a2,t3,0xff
    I_ANDI(c, 6, 11, 0xffu);
    if (br) { goto L_0030e2d8; }
    br = B_NE(c, 12, 13);  // 0030e278 bne t4,t5,0x0030e298 /0030e27c srl a3,t3,0x8
    I_SRL(c, 7, 11, 8);
    if (br) { goto L_0030e298; }
    I_ANDI(c, 7, 7, 0xffu);  // 0030e280 andi a3,a3,0xff
    I_ADDI(c, 6, 6, 1);  // 0030e284 addi a2,a2,0x1
    br = B_NE(c, 6, 7);  // 0030e288 bne a2,a3,0x0030e298 /0030e28c addi a2,zero,0x400
    I_ADDI(c, 6, 0, 1024);
    if (br) { goto L_0030e298; }
    I_SH(c, 6, 24, 18);  // 0030e290 sh a2,0x12(t8)
    ;  // 0030e294 nop 
L_0030e298:;
    I_LHU(c, 6, 4, 6);  // 0030e298 lhu a2,0x6(a0)
    I_LW(c, 7, 4, 8);  // 0030e29c lw a3,0x8(a0)
    I_LW(c, 8, 4, 12);  // 0030e2a0 lw t0,0xc(a0)
    I_ADDI(c, 4, 4, 16);  // 0030e2a4 addi a0,a0,0x10
    I_SW(c, 4, 24, 32);  // 0030e2a8 sw a0,0x20(t8)
    I_SW(c, 6, 24, 36);  // 0030e2ac sw a2,0x24(t8)
    I_SW(c, 7, 24, 40);  // 0030e2b0 sw a3,0x28(t8)
    I_SW(c, 8, 24, 44);  // 0030e2b4 sw t0,0x2c(t8)
    I_LHU(c, 6, 5, 6);  // 0030e2b8 lhu a2,0x6(a1)
    I_LW(c, 7, 5, 8);  // 0030e2bc lw a3,0x8(a1)
    I_LW(c, 8, 5, 12);  // 0030e2c0 lw t0,0xc(a1)
    I_ADDI(c, 5, 5, 16);  // 0030e2c4 addi a1,a1,0x10
    I_SW(c, 5, 24, 48);  // 0030e2c8 sw a1,0x30(t8)
    I_SW(c, 6, 24, 52);  // 0030e2cc sw a2,0x34(t8)
    I_SW(c, 7, 24, 56);  // 0030e2d0 sw a3,0x38(t8)
    I_SW(c, 8, 24, 60);  // 0030e2d4 sw t0,0x3c(t8)
L_0030e2d8:;
    I_LHU(c, 13, 30, 52);  // 0030e2d8 lhu t5,0x34(s8)
    I_SRL(c, 3, 10, 16);  // 0030e2dc srl v1,t2,0x10
    I_ANDI(c, 1, 10, 0xfu);  // 0030e2e0 andi at,t2,0xf
    I_ANDI(c, 3, 3, 0xffu);  // 0030e2e4 andi v1,v1,0xff
    I_SLL(c, 1, 1, 6);  // 0030e2e8 sll at,at,0x6
    I_ANDI(c, 13, 13, 0x10u);  // 0030e2ec andi t5,t5,0x10
    br = B_NE(c, 3, 0);  // 0030e2f0 bne v1,zero,0x0030e378 /0030e2f4 add at,at,s6
    I_ADD(c, 1, 1, 22);
    if (br) { goto L_0030e378; }
    I_LQC2(c, 1, 1, 8208);  // 0030e2f8 lqc2 vf1,0x2010(at)
    I_LQC2(c, 2, 1, 8240);  // 0030e2fc lqc2 vf2,0x2030(at)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[12].u[0]) * cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[12].u[1]) * cop(s.vf[1].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[12].u[2]) * cop(s.vf[1].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[12].u[3]) * cop(s.vf[1].u[0])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 0030e300 vmulax.xyzw ACC,vf12,vf1
    I_LQ(c, 4, 1, 8192);  // 0030e304 lq a0,0x2000(at)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[13].u[0]) * cop(s.vf[1].u[1])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[13].u[1]) * cop(s.vf[1].u[1])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[13].u[2]) * cop(s.vf[1].u[1])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[13].u[3]) * cop(s.vf[1].u[1])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 0030e308 vmadday.xyzw ACC,vf13,vf1
    I_LQ(c, 5, 1, 8224);  // 0030e30c lq a1,0x2020(at)
    I_PMAXW(c, 4, 4, 0);  // 0030e310 pmaxw a0,a0,zero
    I_PMAXW(c, 5, 5, 0);  // 0030e314 pmaxw a1,a1,zero
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[14].u[0]) * cop(s.vf[1].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[14].u[1]) * cop(s.vf[1].u[2])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[14].u[2]) * cop(s.vf[1].u[2])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[14].u[3]) * cop(s.vf[1].u[2])); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; s.vf[1].u[3] = r3; status(s); }  // 0030e318 vmaddz.xyzw vf1,vf14,vf1
    I_SQ(c, 4, 24, 112);  // 0030e31c sq a0,0x70(t8)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[12].u[0]) * cop(s.vf[2].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[12].u[1]) * cop(s.vf[2].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[12].u[2]) * cop(s.vf[2].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[12].u[3]) * cop(s.vf[2].u[0])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 0030e320 vmulax.xyzw ACC,vf12,vf2
    I_SQ(c, 5, 24, 128);  // 0030e324 sq a1,0x80(t8)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[13].u[0]) * cop(s.vf[2].u[1])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[13].u[1]) * cop(s.vf[2].u[1])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[13].u[2]) * cop(s.vf[2].u[1])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[13].u[3]) * cop(s.vf[2].u[1])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 0030e328 vmadday.xyzw ACC,vf13,vf2
    I_LW(c, 4, 1, 8204);  // 0030e32c lw a0,0x200c(at)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[14].u[0]) * cop(s.vf[2].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[14].u[1]) * cop(s.vf[2].u[2])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[14].u[2]) * cop(s.vf[2].u[2])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[14].u[3]) * cop(s.vf[2].u[2])); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; s.vf[2].u[3] = r3; status(s); }  // 0030e330 vmaddz.xyzw vf2,vf14,vf2
    I_LW(c, 5, 1, 8236);  // 0030e334 lw a1,0x202c(at)
    I_SW(c, 4, 24, 160);  // 0030e338 sw a0,0xa0(t8)
    I_SW(c, 5, 24, 164);  // 0030e33c sw a1,0xa4(t8)
    { const VUState& s = rc::vu0_xfer(false); c.gpr[4].lo = (static_cast<uint64_t>(s.vf[1].u[1]) << 32) | s.vf[1].u[0]; c.gpr[4].hi = (static_cast<uint64_t>(s.vf[1].u[3]) << 32) | s.vf[1].u[2]; }  // 0030e340 qmfc2 a0,vf1
    { const VUState& s = rc::vu0_xfer(false); c.gpr[6].lo = (static_cast<uint64_t>(s.vf[2].u[1]) << 32) | s.vf[2].u[0]; c.gpr[6].hi = (static_cast<uint64_t>(s.vf[2].u[3]) << 32) | s.vf[2].u[2]; }  // 0030e344 qmfc2 a2,vf2
    I_SW(c, 4, 24, 64);  // 0030e348 sw a0,0x40(t8)
    I_DSRL32(c, 5, 4, 0);  // 0030e34c dsrl32 a1,a0,0x0
    I_SW(c, 5, 24, 80);  // 0030e350 sw a1,0x50(t8)
    I_PCPYUD(c, 4, 4, 4);  // 0030e354 pcpyud a0,a0,a0
    I_SW(c, 4, 24, 96);  // 0030e358 sw a0,0x60(t8)
    ;  // 0030e35c nop 
    I_SW(c, 6, 24, 68);  // 0030e360 sw a2,0x44(t8)
    I_DSRL32(c, 7, 6, 0);  // 0030e364 dsrl32 a3,a2,0x0
    I_SW(c, 7, 24, 84);  // 0030e368 sw a3,0x54(t8)
    I_PCPYUD(c, 6, 6, 6);  // 0030e36c pcpyud a2,a2,a2
    I_SW(c, 6, 24, 100);  // 0030e370 j 0x0030e4c0 /0030e374 sw a2,0x64(t8)
    goto L_0030e4c0;
L_0030e378:;
    I_SLL(c, 3, 3, 4);  // 0030e378 sll v1,v1,0x4
    I_ANDI(c, 2, 10, 0xf00u);  // 0030e37c andi v0,t2,0xf00
    I_ADDI(c, 4, 0, 4096);  // 0030e380 addi a0,zero,0x1000
    I_SRL(c, 2, 2, 2);  // 0030e384 srl v0,v0,0x2
    I_SUB(c, 4, 4, 3);  // 0030e388 sub a0,a0,v1
    I_ADD(c, 2, 2, 22);  // 0030e38c add v0,v0,s6
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) + cop(s.vf[0].u[3])); const uint32_t r1 = macw(s, 1, cop(s.vf[0].u[1]) + cop(s.vf[0].u[3])); const uint32_t r2 = macw(s, 2, cop(s.vf[0].u[2]) + cop(s.vf[0].u[3])); macclr(s, 3); s.vf[10].u[0] = r0; s.vf[10].u[1] = r1; s.vf[10].u[2] = r2; status(s); }  // 0030e390 vaddw.xyz vf10,vf0,vf0
    I_PCPYLD(c, 3, 4, 3);  // 0030e394 pcpyld v1,a0,v1
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[3]; s.vf[9].u[0] = static_cast<uint32_t>(g.lo); s.vf[9].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[9].u[2] = static_cast<uint32_t>(g.hi); s.vf[9].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030e398 qmtc2 v1,vf9
    ;  // 0030e39c nop 
    I_LQC2(c, 1, 1, 8208);  // 0030e3a0 lqc2 vf1,0x2010(at)
    I_LQC2(c, 2, 1, 8240);  // 0030e3a4 lqc2 vf2,0x2030(at)
    I_LQC2(c, 3, 1, 8192);  // 0030e3a8 lqc2 vf3,0x2000(at)
    I_LQC2(c, 4, 1, 8224);  // 0030e3ac lqc2 vf4,0x2020(at)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[9].u[0])) * (1.0f / 4096.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[9].u[2])) * (1.0f / 4096.0f)); s.vf[9].u[0] = r0; s.vf[9].u[2] = r2; }  // 0030e3b0 vitof12.xz vf9,vf9
    ;  // 0030e3b4 nop 
    I_LQC2(c, 5, 2, 8208);  // 0030e3b8 lqc2 vf5,0x2010(v0)
    I_LQC2(c, 6, 2, 8240);  // 0030e3bc lqc2 vf6,0x2030(v0)
    I_LQC2(c, 7, 2, 8192);  // 0030e3c0 lqc2 vf7,0x2000(v0)
    I_LQC2(c, 8, 2, 8224);  // 0030e3c4 lqc2 vf8,0x2020(v0)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[1].u[0]) * cop(s.vf[9].u[2])); const uint32_t r1 = macw(s, 1, cop(s.vf[1].u[1]) * cop(s.vf[9].u[2])); const uint32_t r2 = macw(s, 2, cop(s.vf[1].u[2]) * cop(s.vf[9].u[2])); macclr(s, 3); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; status(s); }  // 0030e3c8 vmulz.xyz vf1,vf1,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[2].u[0]) * cop(s.vf[9].u[2])); const uint32_t r1 = macw(s, 1, cop(s.vf[2].u[1]) * cop(s.vf[9].u[2])); const uint32_t r2 = macw(s, 2, cop(s.vf[2].u[2]) * cop(s.vf[9].u[2])); macclr(s, 3); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; status(s); }  // 0030e3cc vmulz.xyz vf2,vf2,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[3].u[0]) * cop(s.vf[9].u[2])); const uint32_t r1 = macw(s, 1, cop(s.vf[3].u[1]) * cop(s.vf[9].u[2])); const uint32_t r2 = macw(s, 2, cop(s.vf[3].u[2]) * cop(s.vf[9].u[2])); const uint32_t r3 = macw(s, 3, cop(s.vf[3].u[3]) * cop(s.vf[9].u[2])); s.vf[3].u[0] = r0; s.vf[3].u[1] = r1; s.vf[3].u[2] = r2; s.vf[3].u[3] = r3; status(s); }  // 0030e3d0 vmulz.xyzw vf3,vf3,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[4].u[0]) * cop(s.vf[9].u[2])); const uint32_t r1 = macw(s, 1, cop(s.vf[4].u[1]) * cop(s.vf[9].u[2])); const uint32_t r2 = macw(s, 2, cop(s.vf[4].u[2]) * cop(s.vf[9].u[2])); const uint32_t r3 = macw(s, 3, cop(s.vf[4].u[3]) * cop(s.vf[9].u[2])); s.vf[4].u[0] = r0; s.vf[4].u[1] = r1; s.vf[4].u[2] = r2; s.vf[4].u[3] = r3; status(s); }  // 0030e3d4 vmulz.xyzw vf4,vf4,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[5].u[0]) * cop(s.vf[9].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[5].u[1]) * cop(s.vf[9].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[5].u[2]) * cop(s.vf[9].u[0])); macclr(s, 3); s.vf[5].u[0] = r0; s.vf[5].u[1] = r1; s.vf[5].u[2] = r2; status(s); }  // 0030e3d8 vmulx.xyz vf5,vf5,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[6].u[0]) * cop(s.vf[9].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[6].u[1]) * cop(s.vf[9].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[6].u[2]) * cop(s.vf[9].u[0])); macclr(s, 3); s.vf[6].u[0] = r0; s.vf[6].u[1] = r1; s.vf[6].u[2] = r2; status(s); }  // 0030e3dc vmulx.xyz vf6,vf6,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[7].u[0]) * cop(s.vf[9].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[7].u[1]) * cop(s.vf[9].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[7].u[2]) * cop(s.vf[9].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[7].u[3]) * cop(s.vf[9].u[0])); s.vf[7].u[0] = r0; s.vf[7].u[1] = r1; s.vf[7].u[2] = r2; s.vf[7].u[3] = r3; status(s); }  // 0030e3e0 vmulx.xyzw vf7,vf7,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[8].u[0]) * cop(s.vf[9].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[8].u[1]) * cop(s.vf[9].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[8].u[2]) * cop(s.vf[9].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[8].u[3]) * cop(s.vf[9].u[0])); s.vf[8].u[0] = r0; s.vf[8].u[1] = r1; s.vf[8].u[2] = r2; s.vf[8].u[3] = r3; status(s); }  // 0030e3e4 vmulx.xyzw vf8,vf8,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[1].u[0]) + cop(s.vf[5].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[1].u[1]) + cop(s.vf[5].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[1].u[2]) + cop(s.vf[5].u[2])); macclr(s, 3); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; status(s); }  // 0030e3e8 vadd.xyz vf1,vf1,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[2].u[0]) + cop(s.vf[6].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[2].u[1]) + cop(s.vf[6].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[2].u[2]) + cop(s.vf[6].u[2])); macclr(s, 3); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; status(s); }  // 0030e3ec vadd.xyz vf2,vf2,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[3].u[0]) + cop(s.vf[7].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[3].u[1]) + cop(s.vf[7].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[3].u[2]) + cop(s.vf[7].u[2])); const uint32_t r3 = macw(s, 3, cop(s.vf[3].u[3]) + cop(s.vf[7].u[3])); s.vf[3].u[0] = r0; s.vf[3].u[1] = r1; s.vf[3].u[2] = r2; s.vf[3].u[3] = r3; status(s); }  // 0030e3f0 vadd.xyzw vf3,vf3,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[4].u[0]) + cop(s.vf[8].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[4].u[1]) + cop(s.vf[8].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[4].u[2]) + cop(s.vf[8].u[2])); const uint32_t r3 = macw(s, 3, cop(s.vf[4].u[3]) + cop(s.vf[8].u[3])); s.vf[4].u[0] = r0; s.vf[4].u[1] = r1; s.vf[4].u[2] = r2; s.vf[4].u[3] = r3; status(s); }  // 0030e3f4 vadd.xyzw vf4,vf4,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[1].u[0]) * cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[1].u[1]) * cop(s.vf[1].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[1].u[2]) * cop(s.vf[1].u[2])); macclr(s, 3); s.vf[5].u[0] = r0; s.vf[5].u[1] = r1; s.vf[5].u[2] = r2; status(s); }  // 0030e3f8 vmul.xyz vf5,vf1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[2].u[0]) * cop(s.vf[2].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[2].u[1]) * cop(s.vf[2].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[2].u[2]) * cop(s.vf[2].u[2])); macclr(s, 3); s.vf[6].u[0] = r0; s.vf[6].u[1] = r1; s.vf[6].u[2] = r2; status(s); }  // 0030e3fc vmul.xyz vf6,vf2,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmax_u(s.vf[3].u[0], s.vf[0].u[0]); const uint32_t r1 = fmax_u(s.vf[3].u[1], s.vf[0].u[1]); const uint32_t r2 = fmax_u(s.vf[3].u[2], s.vf[0].u[2]); s.vf[3].u[0] = r0; s.vf[3].u[1] = r1; s.vf[3].u[2] = r2; }  // 0030e400 vmax.xyz vf3,vf3,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmax_u(s.vf[4].u[0], s.vf[0].u[0]); const uint32_t r1 = fmax_u(s.vf[4].u[1], s.vf[0].u[1]); const uint32_t r2 = fmax_u(s.vf[4].u[2], s.vf[0].u[2]); s.vf[4].u[0] = r0; s.vf[4].u[1] = r1; s.vf[4].u[2] = r2; }  // 0030e404 vmax.xyz vf4,vf4,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[5].u[0]) + cop(s.vf[5].u[1])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 0030e408 vadday.x ACC,vf5,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[10].u[0]) * cop(s.vf[5].u[2])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[5].u[0] = r0; status(s); }  // 0030e40c vmaddz.x vf5,vf10,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[6].u[0]) + cop(s.vf[6].u[1])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 0030e410 vadday.x ACC,vf6,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[10].u[0]) * cop(s.vf[6].u[2])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[6].u[0] = r0; status(s); }  // 0030e414 vmaddz.x vf6,vf10,vf6
    rc::cop2(c, 0x4a6503beu);  // 0030e418 vrsqrt Q,vf0,vf5
    ;  // 0030e41c nop 
    I_SQC2(c, 3, 24, 112);  // 0030e420 sqc2 vf3,0x70(t8)
    I_SQC2(c, 4, 24, 128);  // 0030e424 sqc2 vf4,0x80(t8)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[12].u[0]) * cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[12].u[1]) * cop(s.vf[1].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[12].u[2]) * cop(s.vf[1].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[12].u[3]) * cop(s.vf[1].u[0])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 0030e428 vmulax.xyzw ACC,vf12,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[13].u[0]) * cop(s.vf[1].u[1])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[13].u[1]) * cop(s.vf[1].u[1])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[13].u[2]) * cop(s.vf[1].u[1])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[13].u[3]) * cop(s.vf[1].u[1])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 0030e42c vmadday.xyzw ACC,vf13,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[14].u[0]) * cop(s.vf[1].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[14].u[1]) * cop(s.vf[1].u[2])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[14].u[2]) * cop(s.vf[1].u[2])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[14].u[3]) * cop(s.vf[1].u[2])); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; s.vf[1].u[3] = r3; status(s); }  // 0030e430 vmaddz.xyzw vf1,vf14,vf1
    ;  // 0030e434 nop 
    I_LW(c, 1, 24, 124);  // 0030e438 lw at,0x7c(t8)
    I_LW(c, 2, 24, 140);  // 0030e43c lw v0,0x8c(t8)
    I_SW(c, 0, 24, 124);  // 0030e440 sw zero,0x7c(t8)
    I_SW(c, 0, 24, 140);  // 0030e444 sw zero,0x8c(t8)
    I_SW(c, 1, 24, 160);  // 0030e448 sw at,0xa0(t8)
    I_SW(c, 2, 24, 164);  // 0030e44c sw v0,0xa4(t8)
    rc::cop2(c, 0x4a0003bfu);  // 0030e450 vwaitq 
    ;  // 0030e454 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[1].u[0]) * copf(s.q)); const uint32_t r1 = macw(s, 1, cop(s.vf[1].u[1]) * copf(s.q)); const uint32_t r2 = macw(s, 2, cop(s.vf[1].u[2]) * copf(s.q)); macclr(s, 3); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; status(s); }  // 0030e458 vmulq.xyz vf1,vf1,Q
    ;  // 0030e45c nop 
    rc::cop2(c, 0x4a6603beu);  // 0030e460 vrsqrt Q,vf0,vf6
    ;  // 0030e464 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[12].u[0]) * cop(s.vf[2].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[12].u[1]) * cop(s.vf[2].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[12].u[2]) * cop(s.vf[2].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[12].u[3]) * cop(s.vf[2].u[0])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 0030e468 vmulax.xyzw ACC,vf12,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[13].u[0]) * cop(s.vf[2].u[1])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[13].u[1]) * cop(s.vf[2].u[1])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[13].u[2]) * cop(s.vf[2].u[1])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[13].u[3]) * cop(s.vf[2].u[1])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 0030e46c vmadday.xyzw ACC,vf13,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[14].u[0]) * cop(s.vf[2].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[14].u[1]) * cop(s.vf[2].u[2])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[14].u[2]) * cop(s.vf[2].u[2])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[14].u[3]) * cop(s.vf[2].u[2])); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; s.vf[2].u[3] = r3; status(s); }  // 0030e470 vmaddz.xyzw vf2,vf14,vf2
    { const VUState& s = rc::vu0_xfer(false); c.gpr[4].lo = (static_cast<uint64_t>(s.vf[1].u[1]) << 32) | s.vf[1].u[0]; c.gpr[4].hi = (static_cast<uint64_t>(s.vf[1].u[3]) << 32) | s.vf[1].u[2]; }  // 0030e474 qmfc2 a0,vf1
    I_SW(c, 4, 24, 64);  // 0030e478 sw a0,0x40(t8)
    I_DSRL32(c, 5, 4, 0);  // 0030e47c dsrl32 a1,a0,0x0
    I_SW(c, 5, 24, 80);  // 0030e480 sw a1,0x50(t8)
    I_PCPYUD(c, 4, 4, 4);  // 0030e484 pcpyud a0,a0,a0
    I_SW(c, 4, 24, 96);  // 0030e488 sw a0,0x60(t8)
    ;  // 0030e48c nop 
    rc::cop2(c, 0x4a0003bfu);  // 0030e490 vwaitq 
    ;  // 0030e494 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[2].u[0]) * copf(s.q)); const uint32_t r1 = macw(s, 1, cop(s.vf[2].u[1]) * copf(s.q)); const uint32_t r2 = macw(s, 2, cop(s.vf[2].u[2]) * copf(s.q)); macclr(s, 3); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; status(s); }  // 0030e498 vmulq.xyz vf2,vf2,Q
    ;  // 0030e49c nop 
    { const VUState& s = rc::vu0_xfer(false); c.gpr[4].lo = (static_cast<uint64_t>(s.vf[2].u[1]) << 32) | s.vf[2].u[0]; c.gpr[4].hi = (static_cast<uint64_t>(s.vf[2].u[3]) << 32) | s.vf[2].u[2]; }  // 0030e4a0 qmfc2 a0,vf2
    ;  // 0030e4a4 nop 
    I_SW(c, 4, 24, 68);  // 0030e4a8 sw a0,0x44(t8)
    I_DSRL32(c, 5, 4, 0);  // 0030e4ac dsrl32 a1,a0,0x0
    I_SW(c, 5, 24, 84);  // 0030e4b0 sw a1,0x54(t8)
    I_PCPYUD(c, 4, 4, 4);  // 0030e4b4 pcpyud a0,a0,a0
    I_SW(c, 4, 24, 100);  // 0030e4b8 sw a0,0x64(t8)
    ;  // 0030e4bc nop 
L_0030e4c0:;
    I_ADDI(c, 1, 22, 13312);  // 0030e4c0 addi at,s6,0x3400
    I_ADDI(c, 4, 0, 0);  // 0030e4c4 addi a0,zero,0x0
    I_LQC2(c, 1, 30, 0);  // 0030e4c8 lqc2 vf1,0x0(s8)
    I_PCPYUD(c, 3, 22, 0);  // 0030e4cc pcpyud v1,s6,zero
    br = B_EQ(c, 3, 0);  // 0030e4d0 beq v1,zero,0x0030e5d0 /0030e4d4 addi t8,t8,0xc0
    I_ADDI(c, 24, 24, 192);
    if (br) { goto L_0030e5d0; }
    I_LQC2(c, 2, 22, 9232);  // 0030e4d8 lqc2 vf2,0x2410(s6)
    I_ADDI(c, 2, 22, 9216);  // 0030e4dc addi v0,s6,0x2400
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[2].u[0]) - cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[2].u[1]) - cop(s.vf[1].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[2].u[2]) - cop(s.vf[1].u[2])); macclr(s, 3); s.vf[3].u[0] = r0; s.vf[3].u[1] = r1; s.vf[3].u[2] = r2; status(s); }  // 0030e4e0 vsub.xyz vf3,vf2,vf1
    ;  // 0030e4e4 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) + cop(s.vf[0].u[3])); const uint32_t r1 = macw(s, 1, cop(s.vf[0].u[1]) + cop(s.vf[0].u[3])); const uint32_t r2 = macw(s, 2, cop(s.vf[0].u[2]) + cop(s.vf[0].u[3])); macclr(s, 3); s.vf[6].u[0] = r0; s.vf[6].u[1] = r1; s.vf[6].u[2] = r2; status(s); }  // 0030e4e8 vaddw.xyz vf6,vf0,vf0
    ;  // 0030e4ec nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) - cop(s.vf[0].u[3])); const uint32_t r1 = macw(s, 1, cop(s.vf[0].u[1]) - cop(s.vf[0].u[3])); const uint32_t r2 = macw(s, 2, cop(s.vf[0].u[2]) - cop(s.vf[0].u[3])); macclr(s, 3); s.vf[7].u[0] = r0; s.vf[7].u[1] = r1; s.vf[7].u[2] = r2; status(s); }  // 0030e4f0 vsubw.xyz vf7,vf0,vf0
    ;  // 0030e4f4 nop 
L_0030e4f8:;
    br = B_EQ(c, 3, 0);  // 0030e4f8 beq v1,zero,0x0030e5d0 /0030e4fc vmul.xyz vf3,vf3,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[3].u[0]) * cop(s.vf[3].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[3].u[1]) * cop(s.vf[3].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[3].u[2]) * cop(s.vf[3].u[2])); macclr(s, 3); s.vf[3].u[0] = r0; s.vf[3].u[1] = r1; s.vf[3].u[2] = r2; status(s); }
    if (br) { goto L_0030e5d0; }
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); macclr(s, 1); macclr(s, 2); const uint32_t r3 = macw(s, 3, cop(s.vf[2].u[3]) * cop(s.vf[2].u[3])); s.vf[4].u[3] = r3; status(s); }  // 0030e500 vmul.w vf4,vf2,vf2
    I_ADDI(c, 2, 2, 32);  // 0030e504 addi v0,v0,0x20
    I_LQC2(c, 2, 2, 16);  // 0030e508 lqc2 vf2,0x10(v0)
    I_ADDI(c, 3, 3, -1);  // 0030e50c addi v1,v1,-0x1
    ;  // 0030e510 nop 
    ;  // 0030e514 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.vf[3].u[1]) + cop(s.vf[3].u[0])); macclr(s, 2); macclr(s, 3); s.acc.u[1] = r1; status(s); }  // 0030e518 vaddax.y ACC,vf3,vf3
    ;  // 0030e51c nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[6].u[1]) * cop(s.vf[3].u[2])); macclr(s, 2); macclr(s, 3); s.acc.u[1] = r1; status(s); }  // 0030e520 vmaddaz.y ACC,vf6,vf3
    ;  // 0030e524 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[7].u[1]) * cop(s.vf[4].u[3])); macclr(s, 2); macclr(s, 3); s.vf[5].u[1] = r1; status(s); }  // 0030e528 vmaddw.y vf5,vf7,vf4
    ;  // 0030e52c nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[0].u[1]) * cop(s.vf[0].u[0])); macclr(s, 2); macclr(s, 3); s.vf[8].u[1] = r1; status(s); }  // 0030e530 vmaddx.y vf8,vf0,vf0
    ;  // 0030e534 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[2].u[0]) - cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[2].u[1]) - cop(s.vf[1].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[2].u[2]) - cop(s.vf[1].u[2])); macclr(s, 3); s.vf[3].u[0] = r0; s.vf[3].u[1] = r1; s.vf[3].u[2] = r2; status(s); }  // 0030e538 vsub.xyz vf3,vf2,vf1
    ;  // 0030e53c nop 
    ;  // 0030e540 nop 
    ;  // 0030e544 nop 
    ;  // 0030e548 nop 
    ;  // 0030e54c nop 
    { const VUState& s = rc::vu0_xfer(false); c.gpr[5].lo = (static_cast<uint64_t>(s.vf[5].u[1]) << 32) | s.vf[5].u[0]; c.gpr[5].hi = (static_cast<uint64_t>(s.vf[5].u[3]) << 32) | s.vf[5].u[2]; }  // 0030e550 qmfc2 a1,vf5
    ;  // 0030e554 nop 
    rc::cop2(c, 0x4a8803bdu);  // 0030e558 vsqrt Q,vf8y
    ;  // 0030e55c nop 
    br = B_GTZ(c, 5);  // 0030e560 bgtz a1,0x0030e4f8 /0030e564 nop
    ;
    if (br) { goto L_0030e4f8; }
    I_LQC2(c, 8, 2, -16);  // 0030e568 lqc2 vf8,-0x10(v0)
    ;  // 0030e56c nop 
    I_LQC2(c, 9, 2, -32);  // 0030e570 lqc2 vf9,-0x20(v0)
    ;  // 0030e574 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[1].u[0]) - cop(s.vf[8].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[1].u[1]) - cop(s.vf[8].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[1].u[2]) - cop(s.vf[8].u[2])); macclr(s, 3); s.vf[8].u[0] = r0; s.vf[8].u[1] = r1; s.vf[8].u[2] = r2; status(s); }  // 0030e578 vsub.xyz vf8,vf1,vf8
    rc::vu0_sync();  // 0030e57c vnop 
    rc::vu0_sync();  // 0030e580 vnop 
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); macclr(s, 1); macclr(s, 2); const uint32_t r3 = macw(s, 3, cop(s.vf[0].u[3]) * copf(s.q)); s.vf[5].u[3] = r3; status(s); }  // 0030e584 vmulq.w vf5,vf0,Q
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); macclr(s, 1); macclr(s, 2); const uint32_t r3 = macw(s, 3, cop(s.vf[9].u[3]) * copf(s.q)); s.vf[9].u[3] = r3; status(s); }  // 0030e588 vmulq.w vf9,vf9,Q
    rc::vu0_sync();  // 0030e58c vnop 
    rc::vu0_sync();  // 0030e590 vnop 
    rc::cop2(c, 0x4be503bcu);  // 0030e594 vdiv Q,vf0w,vf5w
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); macclr(s, 1); macclr(s, 2); const uint32_t r3 = macw(s, 3, cop(s.vf[0].u[3]) - cop(s.vf[9].u[3])); s.vf[9].u[3] = r3; status(s); }  // 0030e598 vsub.w vf9,vf0,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[12].u[0]) * cop(s.vf[8].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[12].u[1]) * cop(s.vf[8].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[12].u[2]) * cop(s.vf[8].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[12].u[3]) * cop(s.vf[8].u[0])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 0030e59c vmulax.xyzw ACC,vf12,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[13].u[0]) * cop(s.vf[8].u[1])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[13].u[1]) * cop(s.vf[8].u[1])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[13].u[2]) * cop(s.vf[8].u[1])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[13].u[3]) * cop(s.vf[8].u[1])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 0030e5a0 vmadday.xyzw ACC,vf13,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[14].u[0]) * cop(s.vf[8].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[14].u[1]) * cop(s.vf[8].u[2])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[14].u[2]) * cop(s.vf[8].u[2])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[14].u[3]) * cop(s.vf[8].u[2])); s.vf[8].u[0] = r0; s.vf[8].u[1] = r1; s.vf[8].u[2] = r2; s.vf[8].u[3] = r3; status(s); }  // 0030e5a4 vmaddz.xyzw vf8,vf14,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[9].u[0]) * cop(s.vf[9].u[3])); const uint32_t r1 = macw(s, 1, cop(s.vf[9].u[1]) * cop(s.vf[9].u[3])); const uint32_t r2 = macw(s, 2, cop(s.vf[9].u[2]) * cop(s.vf[9].u[3])); macclr(s, 3); s.vf[9].u[0] = r0; s.vf[9].u[1] = r1; s.vf[9].u[2] = r2; status(s); }  // 0030e5a8 vmulw.xyz vf9,vf9,vf9
    rc::vu0_sync();  // 0030e5ac vnop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[8].u[0]) * copf(s.q)); const uint32_t r1 = macw(s, 1, cop(s.vf[8].u[1]) * copf(s.q)); const uint32_t r2 = macw(s, 2, cop(s.vf[8].u[2]) * copf(s.q)); macclr(s, 3); s.vf[8].u[0] = r0; s.vf[8].u[1] = r1; s.vf[8].u[2] = r2; status(s); }  // 0030e5b0 vmulq.xyz vf8,vf8,Q
    rc::vu0_sync();  // 0030e5b4 vnop 
    I_SQC2(c, 9, 1, 0);  // 0030e5b8 sqc2 vf9,0x0(at)
    I_ADDI(c, 4, 4, 1);  // 0030e5bc addi a0,a0,0x1
    I_SQC2(c, 8, 1, 16);  // 0030e5c0 sqc2 vf8,0x10(at)
    I_ADDI(c, 1, 1, 32);  // 0030e5c4 addi at,at,0x20
    ;  // 0030e5c8 j 0x0030e4f8 /0030e5cc nop
    goto L_0030e4f8;
L_0030e5d0:;
    I_LBU(c, 2, 30, 126);  // 0030e5d0 lbu v0,0x7e(s8)
    I_ANDI(c, 2, 2, 0x1u);  // 0030e5d4 andi v0,v0,0x1
    br = B_NE(c, 2, 0);  // 0030e5d8 bne v0,zero,0x0030f180 /0030e5dc nop
    ;
    if (br) { goto L_0030f180; }
    goto L_0030e5e0;
L_0030e5e0:;
    br = B_EQ(c, 4, 0);  // 0030e5e0 beq a0,zero,0x0030e6d0 /0030e5e4 addi at,zero,0x1
    I_ADDI(c, 1, 0, 1);
    if (br) { goto L_0030e6d0; }
    br = B_NE(c, 4, 1);  // 0030e5e8 bne a0,at,0x0030e628 /0030e5ec addi at,s6,0x3400
    I_ADDI(c, 1, 22, 13312);
    if (br) { goto L_0030e628; }
    I_LQ(c, 2, 1, 0);  // 0030e5f0 lq v0,0x0(at)
    I_LQ(c, 3, 1, 16);  // 0030e5f4 lq v1,0x10(at)
    I_PMAXW(c, 2, 2, 0);  // 0030e5f8 pmaxw v0,v0,zero
    (void)rc::vu0_xfer(false);  // 0030e5fc qmtc2 zero,vf0
    I_SQ(c, 2, 24, -48);  // 0030e600 sq v0,-0x30(t8)
    ;  // 0030e604 nop 
    I_SW(c, 0, 24, -36);  // 0030e608 sw zero,-0x24(t8)
    ;  // 0030e60c nop 
    I_SW(c, 3, 24, -120);  // 0030e610 sw v1,-0x78(t8)
    I_DSRL32(c, 4, 3, 0);  // 0030e614 dsrl32 a0,v1,0x0
    I_SW(c, 4, 24, -104);  // 0030e618 sw a0,-0x68(t8)
    I_PCPYUD(c, 3, 3, 3);  // 0030e61c pcpyud v1,v1,v1
    I_SW(c, 3, 24, -88);  // 0030e620 j 0x0030e6d0 /0030e624 sw v1,-0x58(t8)
    goto L_0030e6d0;
L_0030e628:;
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) + cop(s.vf[0].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[0].u[1]) + cop(s.vf[0].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[0].u[2]) + cop(s.vf[0].u[2])); macclr(s, 3); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; status(s); }  // 0030e628 vadd.xyz vf1,vf0,vf0
    I_LUI(c, 3, 0x3eaau);  // 0030e62c lui v1,0x3eaa
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) + cop(s.vf[0].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[0].u[1]) + cop(s.vf[0].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[0].u[2]) + cop(s.vf[0].u[2])); macclr(s, 3); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; status(s); }  // 0030e630 vadd.xyz vf2,vf0,vf0
    ;  // 0030e634 nop 
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[3]; s.vf[5].u[0] = static_cast<uint32_t>(g.lo); s.vf[5].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[5].u[2] = static_cast<uint32_t>(g.hi); s.vf[5].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030e638 qmtc2 v1,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.vf[0].u[1]) + cop(s.vf[0].u[3])); macclr(s, 2); macclr(s, 3); s.vf[5].u[1] = r1; status(s); }  // 0030e63c vaddw.y vf5,vf0,vf0
L_0030e640:;
    I_LQC2(c, 3, 1, 0);  // 0030e640 lqc2 vf3,0x0(at)
    ;  // 0030e644 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[3].u[0]) * cop(s.vf[5].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[3].u[1]) * cop(s.vf[5].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[3].u[2]) * cop(s.vf[5].u[0])); macclr(s, 3); s.vf[6].u[0] = r0; s.vf[6].u[1] = r1; s.vf[6].u[2] = r2; status(s); }  // 0030e648 vmulx.xyz vf6,vf3,vf5
    ;  // 0030e64c nop 
    I_LQC2(c, 4, 1, 16);  // 0030e650 lqc2 vf4,0x10(at)
    ;  // 0030e654 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[1].u[0]) + cop(s.vf[3].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[1].u[1]) + cop(s.vf[3].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[1].u[2]) + cop(s.vf[3].u[2])); macclr(s, 3); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; status(s); }  // 0030e658 vadd.xyz vf1,vf1,vf3
    I_ADDI(c, 1, 1, 32);  // 0030e65c addi at,at,0x20
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.vf[6].u[1]) + cop(s.vf[6].u[0])); macclr(s, 2); macclr(s, 3); s.acc.u[1] = r1; status(s); }  // 0030e660 vaddax.y ACC,vf6,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[5].u[1]) * cop(s.vf[6].u[2])); macclr(s, 2); macclr(s, 3); s.vf[6].u[1] = r1; status(s); }  // 0030e664 vmaddz.y vf6,vf5,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[4].u[0]) * cop(s.vf[6].u[1])); const uint32_t r1 = macw(s, 1, cop(s.vf[4].u[1]) * cop(s.vf[6].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[4].u[2]) * cop(s.vf[6].u[1])); macclr(s, 3); s.vf[4].u[0] = r0; s.vf[4].u[1] = r1; s.vf[4].u[2] = r2; status(s); }  // 0030e668 vmuly.xyz vf4,vf4,vf6
    I_ADDI(c, 4, 4, -1);  // 0030e66c addi a0,a0,-0x1
    br = B_NE(c, 4, 0);  // 0030e670 bne a0,zero,0x0030e640 /0030e674 vadd.xyz vf2,vf2,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[2].u[0]) + cop(s.vf[4].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[2].u[1]) + cop(s.vf[4].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[2].u[2]) + cop(s.vf[4].u[2])); macclr(s, 3); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; status(s); }
    if (br) { goto L_0030e640; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[2].u[0]) * cop(s.vf[2].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[2].u[1]) * cop(s.vf[2].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[2].u[2]) * cop(s.vf[2].u[2])); macclr(s, 3); s.vf[3].u[0] = r0; s.vf[3].u[1] = r1; s.vf[3].u[2] = r2; status(s); }  // 0030e678 vmul.xyz vf3,vf2,vf2
    ;  // 0030e67c nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.vf[3].u[1]) + cop(s.vf[3].u[0])); macclr(s, 2); macclr(s, 3); s.acc.u[1] = r1; status(s); }  // 0030e680 vaddax.y ACC,vf3,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[5].u[1]) * cop(s.vf[3].u[2])); macclr(s, 2); macclr(s, 3); s.vf[3].u[1] = r1; status(s); }  // 0030e684 vmaddz.y vf3,vf5,vf3
    rc::cop2(c, 0x4ae303beu);  // 0030e688 vrsqrt Q,vf0,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = fmax_u(s.vf[1].u[0], s.vf[0].u[0]); const uint32_t r1 = fmax_u(s.vf[1].u[1], s.vf[0].u[1]); const uint32_t r2 = fmax_u(s.vf[1].u[2], s.vf[0].u[2]); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; }  // 0030e68c vmax.xyz vf1,vf1,vf0
    rc::cop2(c, 0x4a0003bfu);  // 0030e690 vwaitq 
    ;  // 0030e694 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[2].u[0]) * copf(s.q)); const uint32_t r1 = macw(s, 1, cop(s.vf[2].u[1]) * copf(s.q)); const uint32_t r2 = macw(s, 2, cop(s.vf[2].u[2]) * copf(s.q)); macclr(s, 3); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; status(s); }  // 0030e698 vmulq.xyz vf2,vf2,Q
    ;  // 0030e69c nop 
    I_SQC2(c, 1, 24, -48);  // 0030e6a0 sqc2 vf1,-0x30(t8)
    ;  // 0030e6a4 nop 
    I_SW(c, 0, 24, -36);  // 0030e6a8 sw zero,-0x24(t8)
    ;  // 0030e6ac nop 
    { const VUState& s = rc::vu0_xfer(false); c.gpr[3].lo = (static_cast<uint64_t>(s.vf[2].u[1]) << 32) | s.vf[2].u[0]; c.gpr[3].hi = (static_cast<uint64_t>(s.vf[2].u[3]) << 32) | s.vf[2].u[2]; }  // 0030e6b0 qmfc2 v1,vf2
    ;  // 0030e6b4 nop 
    I_SW(c, 3, 24, -120);  // 0030e6b8 sw v1,-0x78(t8)
    I_DSRL32(c, 4, 3, 0);  // 0030e6bc dsrl32 a0,v1,0x0
    I_SW(c, 4, 24, -104);  // 0030e6c0 sw a0,-0x68(t8)
    I_PCPYUD(c, 3, 3, 3);  // 0030e6c4 pcpyud v1,v1,v1
    I_SW(c, 3, 24, -88);  // 0030e6c8 sw v1,-0x58(t8)
    ;  // 0030e6cc nop 
L_0030e6d0:;
    br = B_NE(c, 13, 0);  // 0030e6d0 bne t5,zero,0x0030eea8 /0030e6d4 lq t1,0x3f50(s6)
    I_LQ(c, 9, 22, 16208);
    if (br) { goto L_0030eea8; }
    goto L_0030e6d8;
L_0030e6d8:;
    if (g_moby_draw_observer != nullptr) save_rows(rows);  // (host: the model-to-view rows vf15..vf18)
    I_LQ(c, 10, 22, 16000);  // 0030e6d8 lq t2,0x3e80(s6)
    I_LQ(c, 11, 22, 16016);  // 0030e6dc lq t3,0x3e90(s6)
    I_LQ(c, 12, 22, 16064);  // 0030e6e0 lq t4,0x3ec0(s6)
    ;  // 0030e6e4 nop 
    br = B_LTZ(c, 20);  // 0030e6e8 bltz s4,0x0030eb40 /0030e6ec lq t5,0x3ed0(s6)
    I_LQ(c, 13, 22, 16080);
    if (br) { goto L_0030eb40; }
    goto L_0030e6f0;
L_0030e6f0:;
    br = B_LEZ(c, 18);  // 0030e6f0 blez s2,0x0030e718 /0030e6f4 ori at,zero,0x8129
    I_ORI(c, 1, 0, 0x8129u);
    if (br) { goto L_0030e718; }
    I_SQ(c, 9, 29, 0);  // 0030e6f8 sq t1,0x0(sp)
    I_ADDI(c, 18, 18, -1);  // 0030e6fc addi s2,s2,-0x1
    I_SQC2(c, 15, 29, 16);  // 0030e700 sqc2 vf15,0x10(sp)
    I_SQC2(c, 16, 29, 32);  // 0030e704 sqc2 vf16,0x20(sp)
    I_SQC2(c, 17, 29, 48);  // 0030e708 sqc2 vf17,0x30(sp)
    I_SQC2(c, 18, 29, 64);  // 0030e70c sqc2 vf18,0x40(sp)
    I_SH(c, 1, 29, 12);  // 0030e710 sh at,0xc(sp)
    I_ADDI(c, 29, 29, 80);  // 0030e714 addi sp,sp,0x50
L_0030e718:;
    I_LW(c, 1, 17, 8);  // 0030e718 lw at,0x8(s1)
    ;  // 0030e71c nop 
    I_LW(c, 2, 17, 12);  // 0030e720 lw v0,0xc(s1)
    I_ADDI(c, 6, 29, 32);  // 0030e724 addi a2,sp,0x20
    I_SQ(c, 10, 29, 0);  // 0030e728 sq t2,0x0(sp)
    I_SLL(c, 1, 1, 4);  // 0030e72c sll at,at,0x4
    I_SQ(c, 11, 29, 16);  // 0030e730 sq t3,0x10(sp)
    I_ANDI(c, 3, 2, 0xffu);  // 0030e734 andi v1,v0,0xff
    I_OR(c, 1, 1, 3);  // 0030e738 or at,at,v1
    I_SRL(c, 3, 2, 24);  // 0030e73c srl v1,v0,0x18
    I_SW(c, 1, 24, 0);  // 0030e740 sw at,0x0(t8)
    I_SRL(c, 4, 2, 8);  // 0030e744 srl a0,v0,0x8
    I_SW(c, 6, 24, 4);  // 0030e748 sw a2,0x4(t8)
    I_ANDI(c, 4, 4, 0xffu);  // 0030e74c andi a0,a0,0xff
    I_SB(c, 3, 29, 14);  // 0030e750 sb v1,0xe(sp)
    I_SRL(c, 5, 2, 16);  // 0030e754 srl a1,v0,0x10
    I_SB(c, 3, 29, 30);  // 0030e758 sb v1,0x1e(sp)
    I_ANDI(c, 5, 5, 0xffu);  // 0030e75c andi a1,a1,0xff
    I_SH(c, 4, 29, 0);  // 0030e760 sh a0,0x0(sp)
    I_SLL(c, 4, 4, 4);  // 0030e764 sll a0,a0,0x4
    I_SH(c, 5, 29, 16);  // 0030e768 sh a1,0x10(sp)
    I_SLL(c, 5, 5, 4);  // 0030e76c sll a1,a1,0x4
    I_ADDI(c, 24, 24, 8);  // 0030e770 addi t8,t8,0x8
    I_ADD(c, 6, 6, 5);  // 0030e774 add a2,a2,a1
    I_SW(c, 6, 29, 4);  // 0030e778 sw a2,0x4(sp)
    I_ADD(c, 6, 6, 4);  // 0030e77c add a2,a2,a0
    I_SW(c, 6, 29, 20);  // 0030e780 sw a2,0x14(sp)
    I_ADD(c, 29, 6, 0);  // 0030e784 add sp,a2,zero
    I_LD(c, 2, 17, 0);  // 0030e788 ld v0,0x0(s1)
    I_ADDI(c, 17, 17, 16);  // 0030e78c addi s1,s1,0x10
    I_SQ(c, 12, 29, 0);  // 0030e790 sq t4,0x0(sp)
    I_ADDI(c, 29, 29, 16);  // 0030e794 addi sp,sp,0x10
    I_SW(c, 2, 29, -12);  // 0030e798 sw v0,-0xc(sp)
    I_DSRL32(c, 3, 2, 0);  // 0030e79c dsrl32 v1,v0,0x0
    br = B_LEZ(c, 18);  // 0030e7a0 blez s2,0x0030e808 /0030e7a4 sh v1,-0x10(sp)
    I_SH(c, 3, 29, -16);
    if (br) { goto L_0030e808; }
    br = B_EQ(c, 14, 0);  // 0030e7a8 beq t6,zero,0x0030e808 /0030e7ac andi at,t6,0x200
    I_ANDI(c, 1, 14, 0x200u);
    if (br) { goto L_0030e808; }
    I_SQ(c, 0, 29, 0);  // 0030e7b0 sq zero,0x0(sp)
    I_LUI(c, 2, 0x1000u);  // 0030e7b4 lui v0,0x1000
    I_SW(c, 2, 29, 0);  // 0030e7b8 sw v0,0x0(sp)
    I_LUI(c, 2, 0x1300u);  // 0030e7bc lui v0,0x1300
    I_SW(c, 2, 29, 12);  // 0030e7c0 sw v0,0xc(sp)
    I_ADDI(c, 29, 29, 16);  // 0030e7c4 addi sp,sp,0x10
    I_LQ(c, 2, 22, 16128);  // 0030e7c8 lq v0,0x3f00(s6)
    I_LQ(c, 3, 22, 16144);  // 0030e7cc lq v1,0x3f10(s6)
    I_LQ(c, 4, 22, 16160);  // 0030e7d0 lq a0,0x3f20(s6)
    I_SQ(c, 2, 29, 0);  // 0030e7d4 sq v0,0x0(sp)
    I_SQ(c, 3, 29, 16);  // 0030e7d8 sq v1,0x10(sp)
    I_ORI(c, 4, 0, 0x48u);  // 0030e7dc ori a0,zero,0x48
    br = B_NE(c, 1, 0);  // 0030e7e0 bne at,zero,0x0030e800 /0030e7e4 andi at,t6,0x2000
    I_ANDI(c, 1, 14, 0x2000u);
    if (br) { goto L_0030e800; }
    br = B_NE(c, 1, 0);  // 0030e7e8 bne at,zero,0x0030e800 /0030e7ec lq a0,0x3f40(s6)
    I_LQ(c, 4, 22, 16192);
    if (br) { goto L_0030e800; }
    I_LQ(c, 4, 22, 16176);  // 0030e7f0 lq a0,0x3f30(s6)
    I_SLL(c, 3, 14, 4);  // 0030e7f4 sll v1,t6,0x4
    I_ADDI(c, 3, 3, -1536);  // 0030e7f8 addi v1,v1,-0x600
    I_ADD(c, 4, 4, 3);  // 0030e7fc add a0,a0,v1
L_0030e800:;
    I_SQ(c, 4, 29, 32);  // 0030e800 sq a0,0x20(sp)
    I_ADDI(c, 29, 29, 48);  // 0030e804 addi sp,sp,0x30
L_0030e808:;
    I_SQ(c, 13, 29, 0);  // 0030e808 sq t5,0x0(sp)
    I_ADDI(c, 29, 29, 16);  // 0030e80c addi sp,sp,0x10
    br = B_NE(c, 17, 16);  // 0030e810 bne s1,s0,0x0030e6f0 /0030e814 sh s3,-0x4(sp)
    I_SH(c, 19, 29, -4);
    if (br) { goto L_0030e6f0; }
    goto L_0030e818;
L_0030e818:;
    br = B_NE(c, 20, 0);  // 0030e818 bne s4,zero,0x0030eb60 /0030e81c nop
    ;
    if (br) { goto L_0030eb60; }
    br = B_EQ(c, 14, 0);  // 0030e820 beq t6,zero,0x0030e870 /0030e824 andi at,t6,0x200
    I_ANDI(c, 1, 14, 0x200u);
    if (br) { goto L_0030e870; }
    I_SQ(c, 0, 29, 0);  // 0030e828 sq zero,0x0(sp)
    I_LUI(c, 2, 0x1000u);  // 0030e82c lui v0,0x1000
    I_SW(c, 2, 29, 0);  // 0030e830 sw v0,0x0(sp)
    I_LUI(c, 2, 0x1300u);  // 0030e834 lui v0,0x1300
    I_SW(c, 2, 29, 12);  // 0030e838 sw v0,0xc(sp)
    I_ADDI(c, 29, 29, 16);  // 0030e83c addi sp,sp,0x10
    I_LQ(c, 2, 22, 16128);  // 0030e840 lq v0,0x3f00(s6)
    I_LQ(c, 3, 22, 16144);  // 0030e844 lq v1,0x3f10(s6)
    I_SQ(c, 2, 29, 0);  // 0030e848 sq v0,0x0(sp)
    I_ANDI(c, 4, 14, 0x2000u);  // 0030e84c andi a0,t6,0x2000
    br = B_NE(c, 4, 0);  // 0030e850 bne a0,zero,0x0030e8e0 /0030e854 sq v1,0x10(sp)
    I_SQ(c, 3, 29, 16);
    if (br) { goto L_0030e8e0; }
    br = B_NE(c, 1, 0);  // 0030e858 bne at,zero,0x0030e868 /0030e85c lq a0,0x3f20(s6)
    I_LQ(c, 4, 22, 16160);
    if (br) { goto L_0030e868; }
    I_LQ(c, 4, 22, 16176);  // 0030e860 lq a0,0x3f30(s6)
    ;  // 0030e864 nop 
L_0030e868:;
    I_SQ(c, 4, 29, 32);  // 0030e868 sq a0,0x20(sp)
    I_ADDI(c, 29, 29, 48);  // 0030e86c addi sp,sp,0x30
    goto L_0030e870;
L_0030e870:;
    br = B_NE(c, 15, 0);  // 0030e870 bne t7,zero,0x0030ef00 /0030e874 sd zero,0x0(t8)
    I_SD(c, 0, 24, 0);
    if (br) { goto L_0030ef00; }
    I_LUI(c, 1, 0x1000u);  // 0030e878 lui at,0x1000
    ;  // 0030e87c nop 
    I_ORI(c, 1, 1, 0xd000u);  // 0030e880 ori at,at,0xd000
    I_ADDI(c, 24, 24, 16);  // 0030e884 addi t8,t8,0x10
    goto L_0030e888;
L_0030e888:;
    I_LW(c, 2, 1, 0);  // 0030e888 lw v0,0x0(at)
    ;  // 0030e88c nop 
    ;  // 0030e890 nop 
    ;  // 0030e894 nop 
    I_ANDI(c, 2, 2, 0x100u);  // 0030e898 andi v0,v0,0x100
    ;  // 0030e89c nop 
    br = B_NE(c, 2, 0);  // 0030e8a0 bne v0,zero,0x0030e888 /0030e8a4 andi a0,t8,0x3ff
    I_ANDI(c, 4, 24, 0x3ffu);
    if (br) { goto L_0030e888; }
    I_SD(c, 0, 24, -8);  // 0030e8a8 sd zero,-0x8(t8)
    I_ANDI(c, 24, 24, 0x2c00u);  // 0030e8ac andi t8,t8,0x2c00
    I_SRL(c, 4, 4, 4);  // 0030e8b0 srl a0,a0,0x4
    I_SW(c, 24, 1, 128);  // 0030e8b4 sw t8,0x80(at)
    I_SW(c, 4, 1, 32);  // 0030e8b8 sw a0,0x20(at)
    I_SLL(c, 4, 4, 4);  // 0030e8bc sll a0,a0,0x4
    I_SW(c, 25, 1, 16);  // 0030e8c0 sw t9,0x10(at)
    I_ADDI(c, 2, 0, 256);  // 0030e8c4 addi v0,zero,0x100
    I_SW(c, 2, 1, 0);  // 0030e8c8 sw v0,0x0(at)
    if (g_moby_draw_observer != nullptr) {  // (host: the moby drawn, its record just sent to the ring)
        MobyDraw d{c.r32(30), chain_begin, c.r32(29), c.r32(25), SPR + (c.r32(24) & 0x2c00u), c.r32(4) >> 4, far_lod,
                   static_cast<int64_t>(c.gpr[31].lo) < 0 ? 1u : 0u, {}};
        std::memcpy(d.rows, rows, sizeof rows);
        g_moby_draw_observer(d);
    }
    I_ADD(c, 25, 25, 4);  // 0030e8cc add t9,t9,a0
    br = B_GEZ(c, 31);  // 0030e8d0 bgez ra,0x0030def0 /0030e8d4 add t8,t8,s6
    I_ADD(c, 24, 24, 22);
    if (br) { goto L_0030def0; }
    ;  // 0030e8d8 j 0x0030ec18 /0030e8dc nop
    goto L_0030ec18;
    goto L_0030e8e0;
L_0030e8e0:;
    I_ANDI(c, 8, 24, 0x2c00u);  // 0030e8e0 andi t0,t8,0x2c00
    I_ADD(c, 8, 8, 22);  // 0030e8e4 add t0,t0,s6
    I_ADDI(c, 8, 8, 192);  // 0030e8e8 addi t0,t0,0xc0
    I_SUB(c, 1, 24, 8);  // 0030e8ec sub at,t8,t0
    I_SLL(c, 1, 1, 1);  // 0030e8f0 sll at,at,0x1
    I_ADDI(c, 29, 29, -16);  // 0030e8f4 addi sp,sp,-0x10
    I_SUB(c, 17, 17, 1);  // 0030e8f8 sub s1,s1,at
    I_ADDI(c, 18, 0, 2);  // 0030e8fc addi s2,zero,0x2
L_0030e900:;
    br = B_LEZ(c, 18);  // 0030e900 blez s2,0x0030e928 /0030e904 ori at,zero,0x8129
    I_ORI(c, 1, 0, 0x8129u);
    if (br) { goto L_0030e928; }
    I_SQ(c, 9, 29, 0);  // 0030e908 sq t1,0x0(sp)
    I_ADDI(c, 18, 18, -1);  // 0030e90c addi s2,s2,-0x1
    I_SQC2(c, 15, 29, 16);  // 0030e910 sqc2 vf15,0x10(sp)
    I_SQC2(c, 16, 29, 32);  // 0030e914 sqc2 vf16,0x20(sp)
    I_SQC2(c, 17, 29, 48);  // 0030e918 sqc2 vf17,0x30(sp)
    I_SQC2(c, 18, 29, 64);  // 0030e91c sqc2 vf18,0x40(sp)
    I_SH(c, 1, 29, 12);  // 0030e920 sh at,0xc(sp)
    I_ADDI(c, 29, 29, 80);  // 0030e924 addi sp,sp,0x50
L_0030e928:;
    I_LW(c, 2, 17, 12);  // 0030e928 lw v0,0xc(s1)
    ;  // 0030e92c nop 
    I_LW(c, 1, 8, 4);  // 0030e930 lw at,0x4(t0)
    I_ADDI(c, 8, 8, 8);  // 0030e934 addi t0,t0,0x8
    I_SQ(c, 10, 29, 0);  // 0030e938 sq t2,0x0(sp)
    I_SRL(c, 3, 2, 24);  // 0030e93c srl v1,v0,0x18
    I_SQ(c, 11, 29, 16);  // 0030e940 sq t3,0x10(sp)
    I_SRL(c, 4, 2, 8);  // 0030e944 srl a0,v0,0x8
    I_SB(c, 3, 29, 14);  // 0030e948 sb v1,0xe(sp)
    I_ANDI(c, 4, 4, 0xffu);  // 0030e94c andi a0,a0,0xff
    I_SH(c, 4, 29, 0);  // 0030e950 sh a0,0x0(sp)
    I_SRL(c, 5, 2, 16);  // 0030e954 srl a1,v0,0x10
    I_SW(c, 1, 29, 20);  // 0030e958 sw at,0x14(sp)
    I_ANDI(c, 5, 5, 0xffu);  // 0030e95c andi a1,a1,0xff
    I_SH(c, 5, 29, 16);  // 0030e960 sh a1,0x10(sp)
    I_SLL(c, 5, 5, 4);  // 0030e964 sll a1,a1,0x4
    I_SB(c, 3, 29, 30);  // 0030e968 sb v1,0x1e(sp)
    I_ADD(c, 1, 1, 5);  // 0030e96c add at,at,a1
    I_SW(c, 1, 29, 4);  // 0030e970 sw at,0x4(sp)
    I_ORI(c, 1, 0, 0x3000u);  // 0030e974 ori at,zero,0x3000
    I_SH(c, 1, 29, 18);  // 0030e978 sh at,0x12(sp)
    I_ADDI(c, 29, 29, 32);  // 0030e97c addi sp,sp,0x20
    I_LD(c, 2, 17, 0);  // 0030e980 ld v0,0x0(s1)
    I_ADDI(c, 17, 17, 16);  // 0030e984 addi s1,s1,0x10
    I_SQ(c, 12, 29, 0);  // 0030e988 sq t4,0x0(sp)
    I_ADDI(c, 29, 29, 16);  // 0030e98c addi sp,sp,0x10
    I_SW(c, 2, 29, -12);  // 0030e990 sw v0,-0xc(sp)
    I_DSRL32(c, 3, 2, 0);  // 0030e994 dsrl32 v1,v0,0x0
    br = B_LEZ(c, 18);  // 0030e998 blez s2,0x0030e9e0 /0030e99c sh v1,-0x10(sp)
    I_SH(c, 3, 29, -16);
    if (br) { goto L_0030e9e0; }
    I_SQ(c, 0, 29, 0);  // 0030e9a0 sq zero,0x0(sp)
    I_LUI(c, 2, 0x1000u);  // 0030e9a4 lui v0,0x1000
    I_SW(c, 2, 29, 0);  // 0030e9a8 sw v0,0x0(sp)
    I_LUI(c, 2, 0x1300u);  // 0030e9ac lui v0,0x1300
    I_SW(c, 2, 29, 12);  // 0030e9b0 sw v0,0xc(sp)
    I_ADDI(c, 29, 29, 16);  // 0030e9b4 addi sp,sp,0x10
    I_LQ(c, 2, 22, 16128);  // 0030e9b8 lq v0,0x3f00(s6)
    I_LQ(c, 3, 22, 16144);  // 0030e9bc lq v1,0x3f10(s6)
    I_LQ(c, 4, 22, 16192);  // 0030e9c0 lq a0,0x3f40(s6)
    ;  // 0030e9c4 nop 
    I_SQ(c, 2, 29, 0);  // 0030e9c8 sq v0,0x0(sp)
    I_SQ(c, 3, 29, 16);  // 0030e9cc sq v1,0x10(sp)
    I_SQ(c, 4, 29, 32);  // 0030e9d0 sq a0,0x20(sp)
    I_ORI(c, 5, 0, 0x1001u);  // 0030e9d4 ori a1,zero,0x1001
    I_SH(c, 5, 29, 32);  // 0030e9d8 sh a1,0x20(sp)
    I_ADDI(c, 29, 29, 48);  // 0030e9dc addi sp,sp,0x30
L_0030e9e0:;
    I_SQ(c, 13, 29, 0);  // 0030e9e0 sq t5,0x0(sp)
    I_ADDI(c, 29, 29, 16);  // 0030e9e4 addi sp,sp,0x10
    br = B_NE(c, 17, 16);  // 0030e9e8 bne s1,s0,0x0030e900 /0030e9ec sh s3,-0x4(sp)
    I_SH(c, 19, 29, -4);
    if (br) { goto L_0030e900; }
    I_SQ(c, 0, 29, 0);  // 0030e9f0 sq zero,0x0(sp)
    I_LUI(c, 2, 0x1000u);  // 0030e9f4 lui v0,0x1000
    I_SW(c, 2, 29, 0);  // 0030e9f8 sw v0,0x0(sp)
    I_LUI(c, 2, 0x1300u);  // 0030e9fc lui v0,0x1300
    I_SW(c, 2, 29, 12);  // 0030ea00 sw v0,0xc(sp)
    I_ADDI(c, 29, 29, 16);  // 0030ea04 addi sp,sp,0x10
    I_LQ(c, 2, 22, 16128);  // 0030ea08 lq v0,0x3f00(s6)
    I_LQ(c, 3, 22, 16144);  // 0030ea0c lq v1,0x3f10(s6)
    I_LQ(c, 4, 22, 16176);  // 0030ea10 lq a0,0x3f30(s6)
    I_SQ(c, 2, 29, 0);  // 0030ea14 sq v0,0x0(sp)
    I_SQ(c, 3, 29, 16);  // 0030ea18 sq v1,0x10(sp)
    I_SQ(c, 4, 29, 32);  // 0030ea1c sq a0,0x20(sp)
    I_ADDI(c, 29, 29, 48);  // 0030ea20 j 0x0030e870 /0030ea24 addi sp,sp,0x30
    goto L_0030e870;
    goto L_0030ea28;
L_0030ea28:;
    I_LBU(c, 8, 30, 49);  // 0030ea28 lbu t0,0x31(s8)
    ;  // 0030ea2c nop 
    goto L_0030ea30;
L_0030ea30:;
    moby_lod_reset();  // (host)
    br = B_EQ(c, 8, 0);  // 0030ea30 beq t0,zero,0x0030def0 /0030ea34 nop
    ;
    if (br) { goto L_0030def0; }
    I_SB(c, 0, 30, 49);  // 0030ea38 j 0x0030def0 /0030ea3c sb zero,0x31(s8)
    goto L_0030def0;
    goto L_0030ea40;
L_0030ea40:;
    ;  // 0030ea40 pref 0x0,0x100(s8)
    I_ADDI(c, 1, 1, 1);  // 0030ea44 addi at,at,0x1
    br = B_NE(c, 1, 0);  // 0030ea48 bne at,zero,0x0030def0 /0030ea4c nop
    ;
    if (br) { goto L_0030def0; }
    goto L_0030ea50;
L_0030ea50:;
    moby_lod_reset();  // (host)
    br = B_GTZ(c, 31);  // 0030ea50 bgtz ra,0x0030ebe8 /0030ea54 nop
    ;
    if (br) { goto L_0030ebe8; }
    goto L_0030ea58;
L_0030ea58:;
    I_PCPYUD(c, 2, 21, 0);  // 0030ea58 pcpyud v0,s5,zero
    c.set32(4, static_cast<int32_t>(hi(G.moby_end_word)));  // 0030ea5c lui a0,0x20
    I_ADDIU(c, 4, 4, lo(G.moby_end_word));  // 0030ea60 addiu a0,a0,-0x4420
    I_ADDI(c, 1, 22, 4096);  // 0030ea64 addi at,s6,0x1000
    br = B_EQ(c, 1, 2);  // 0030ea68 beq at,v0,0x0030ea98 /0030ea6c addi v1,zero,0x0
    I_ADDI(c, 3, 0, 0);
    if (br) { goto L_0030ea98; }
L_0030ea70:;
    I_LD(c, 5, 1, 0);  // 0030ea70 ld a1,0x0(at)
    I_ADDI(c, 1, 1, 16);  // 0030ea74 addi at,at,0x10
    I_DSRL32(c, 6, 5, 0);  // 0030ea78 dsrl32 a2,a1,0x0
    I_SD(c, 5, 4, 0);  // 0030ea7c sd a1,0x0(a0)
    br = B_EQ(c, 6, 0);  // 0030ea80 beq a2,zero,0x0030ea90 /0030ea84 nop
    ;
    if (br) { goto L_0030ea90; }
    I_ADDI(c, 4, 4, 8);  // 0030ea88 addi a0,a0,0x8
    I_ADDI(c, 3, 3, 1);  // 0030ea8c addi v1,v1,0x1
L_0030ea90:;
    br = B_NE(c, 1, 2);  // 0030ea90 bne at,v0,0x0030ea70 /0030ea94 nop
    ;
    if (br) { goto L_0030ea70; }
L_0030ea98:;
    I_SW(c, 3, 28, static_cast<int32_t>(G.moby_last - t.gp));  // 0030ea98 sw v1,0x358c(gp)
    ;  // 0030ea9c nop 
    I_SQ(c, 0, 29, 0);  // 0030eaa0 sq zero,0x0(sp)
    I_LUI(c, 1, 0x1000u);  // 0030eaa4 lui at,0x1000
    I_SW(c, 1, 29, 0);  // 0030eaa8 sw at,0x0(sp)
    I_LUI(c, 1, 0x1300u);  // 0030eaac lui at,0x1300
    I_SW(c, 1, 29, 12);  // 0030eab0 sw at,0xc(sp)
    I_ADDI(c, 29, 29, 16);  // 0030eab4 addi sp,sp,0x10
    I_SW(c, 29, 28, static_cast<int32_t>(G.packet_cursor - t.gp));  // 0030eab8 sw sp,0x3cd8(gp)
    I_ADDI(c, 3, 25, 0);  // 0030eabc addi v1,t9,0x0
    I_LUI(c, 1, 0x7000u);  // 0030eac0 lui at,0x7000
    I_LD(c, 31, 1, 16376);  // 0030eac4 ld ra,0x3ff8(at)
    I_LD(c, 30, 1, 16368);  // 0030eac8 ld s8,0x3ff0(at)
    I_LD(c, 29, 1, 16360);  // 0030eacc ld sp,0x3fe8(at)
    I_LD(c, 23, 1, 16352);  // 0030ead0 ld s7,0x3fe0(at)
    I_LD(c, 22, 1, 16344);  // 0030ead4 ld s6,0x3fd8(at)
    I_LD(c, 21, 1, 16336);  // 0030ead8 ld s5,0x3fd0(at)
    I_LD(c, 20, 1, 16328);  // 0030eadc ld s4,0x3fc8(at)
    I_LD(c, 19, 1, 16320);  // 0030eae0 ld s3,0x3fc0(at)
    I_LD(c, 18, 1, 16312);  // 0030eae4 ld s2,0x3fb8(at)
    I_LD(c, 17, 1, 16304);  // 0030eae8 ld s1,0x3fb0(at)
    I_LD(c, 16, 1, 16296);  // 0030eaec ld s0,0x3fa8(at)
    I_LUI(c, 1, 0x1000u);  // 0030eaf0 lui at,0x1000
    I_ORI(c, 1, 1, 0xd000u);  // 0030eaf4 ori at,at,0xd000
L_0030eaf8:;
    I_LW(c, 2, 1, 0);  // 0030eaf8 lw v0,0x0(at)
    I_ANDI(c, 2, 2, 0x100u);  // 0030eafc andi v0,v0,0x100
    ;  // 0030eb00 nop 
    ;  // 0030eb04 nop 
    ;  // 0030eb08 nop 
    ;  // 0030eb0c nop 
    br = B_NE(c, 2, 0);  // 0030eb10 bne v0,zero,0x0030eaf8 /0030eb14 lui v0,0x7000
    I_LUI(c, 2, 0x7000u);
    if (br) { goto L_0030eaf8; }
    I_SQ(c, 0, 2, 0);  // 0030eb18 sq zero,0x0(v0)
    I_ADDI(c, 2, 0, 1);  // 0030eb1c addi v0,zero,0x1
    I_SW(c, 0, 1, 128);  // 0030eb20 sw zero,0x80(at)
    I_SW(c, 2, 1, 32);  // 0030eb24 sw v0,0x20(at)
    I_SW(c, 3, 1, 16);  // 0030eb28 sw v1,0x10(at)
    I_ADDI(c, 2, 0, 256);  // 0030eb2c addi v0,zero,0x100
    I_SW(c, 2, 1, 0);  // 0030eb30 sw v0,0x0(at)
    ;  // 0030eb34 nop 
    I_ADDI(c, 2, 3, 16);  // 0030eb38 jr ra /0030eb3c addi v0,v1,0x10
    return;
    goto L_0030eb40;
L_0030eb40:;
    I_ANDI(c, 20, 20, 0x7fffu);  // 0030eb40 andi s4,s4,0x7fff
    I_ANDI(c, 1, 24, 0x2c00u);  // 0030eb44 andi at,t8,0x2c00
    I_ADD(c, 1, 1, 22);  // 0030eb48 add at,at,s6
    I_ADDI(c, 2, 0, 1);  // 0030eb4c addi v0,zero,0x1
    I_SW(c, 0, 1, 0);  // 0030eb50 sw zero,0x0(at)
    I_PMAXW(c, 20, 20, 2);  // 0030eb54 pmaxw s4,s4,v0
    I_ADDI(c, 15, 0, 0);  // 0030eb58 addi t7,zero,0x0
    I_SW(c, 0, 1, 20);  // 0030eb5c sw zero,0x14(at)
    goto L_0030eb60;
L_0030eb60:;
    I_PLZCW(c, 1, 20, 0);  // 0030eb60 plzcw at,s4
    I_LW(c, 4, 30, 36);  // 0030eb64 lw a0,0x24(s8)
    I_ADDI(c, 2, 0, 30);  // 0030eb68 addi v0,zero,0x1e
    I_ADDI(c, 3, 0, 1);  // 0030eb6c addi v1,zero,0x1
    I_SUB(c, 1, 2, 1);  // 0030eb70 sub at,v0,at
    I_LBU(c, 5, 4, 44);  // 0030eb74 lbu a1,0x2c(a0)
    I_SLLV(c, 3, 3, 1);  // 0030eb78 sllv v1,v1,at
    I_SLL(c, 1, 1, 2);  // 0030eb7c sll at,at,0x2
    I_XOR(c, 20, 20, 3);  // 0030eb80 xor s4,s4,v1
    I_SLL(c, 5, 5, 4);  // 0030eb84 sll a1,a1,0x4
    I_LW(c, 17, 4, 0);  // 0030eb88 lw s1,0x0(a0)
    I_PCPYUD(c, 2, 20, 0);  // 0030eb8c pcpyud v0,s4,zero
    I_ADD(c, 4, 4, 5);  // 0030eb90 add a0,a0,a1
    I_ANDI(c, 3, 24, 0x2c00u);  // 0030eb94 andi v1,t8,0x2c00
    I_ADD(c, 4, 4, 1);  // 0030eb98 add a0,a0,at
    I_ADD(c, 3, 3, 22);  // 0030eb9c add v1,v1,s6
    br = B_EQ(c, 2, 0);  // 0030eba0 beq v0,zero,0x0030ebb8 /0030eba4 nop
    ;
    if (br) { goto L_0030ebb8; }
    I_LBU(c, 1, 4, 6);  // 0030eba8 lbu at,0x6(a0)
    I_LBU(c, 16, 4, 7);  // 0030ebac lbu s0,0x7(a0)
    br = B_NE(c, 1, 0);  // 0030ebb0 bne at,zero,0x0030ebc0 /0030ebb4 nop
    ;
    if (br) { goto L_0030ebc0; }
L_0030ebb8:;
    I_LBU(c, 1, 4, 4);  // 0030ebb8 lbu at,0x4(a0)
    I_LBU(c, 16, 4, 5);  // 0030ebbc lbu s0,0x5(a0)
L_0030ebc0:;
    I_LHU(c, 2, 3, 0);  // 0030ebc0 lhu v0,0x0(v1)
    I_SLL(c, 1, 1, 4);  // 0030ebc4 sll at,at,0x4
    br = B_EQ(c, 16, 0);  // 0030ebc8 beq s0,zero,0x0030e818 /0030ebcc add s1,s1,at
    I_ADD(c, 17, 17, 1);
    if (br) { goto L_0030e818; }
    I_ADD(c, 2, 2, 16);  // 0030ebd0 add v0,v0,s0
    I_SLL(c, 16, 16, 4);  // 0030ebd4 sll s0,s0,0x4
    I_SH(c, 2, 3, 0);  // 0030ebd8 sh v0,0x0(v1)
    I_ADD(c, 16, 16, 17);  // 0030ebdc add s0,s0,s1
    ;  // 0030ebe0 j 0x0030e6f0 /0030ebe4 nop
    goto L_0030e6f0;
    goto L_0030ebe8;
L_0030ebe8:;
    I_SQ(c, 0, 29, 0);  // 0030ebe8 sq zero,0x0(sp)
    I_LUI(c, 1, 0x1000u);  // 0030ebec lui at,0x1000
    I_SW(c, 1, 29, 0);  // 0030ebf0 sw at,0x0(sp)
    I_LUI(c, 1, 0x1300u);  // 0030ebf4 lui at,0x1300
    I_SW(c, 1, 29, 12);  // 0030ebf8 sw at,0xc(sp)
    I_ADDI(c, 29, 29, 16);  // 0030ebfc addi sp,sp,0x10
    I_SW(c, 29, 28, static_cast<int32_t>(G.moby_shadows_on - t.gp));  // 0030ec00 sw sp,0x3590(gp)
    I_ADDI(c, 29, 29, 16);  // 0030ec04 addi sp,sp,0x10
    I_ADDI(c, 31, 0, -1);  // 0030ec08 addi ra,zero,-0x1
    I_ADDI(c, 13, 22, 4096);  // 0030ec0c addi t5,s6,0x1000
    I_SW(c, 13, 22, 16112);  // 0030ec10 sw t5,0x3ef0(s6)
    ;  // 0030ec14 nop 
    goto L_0030ec18;
L_0030ec18:;
    I_LW(c, 13, 22, 16112);  // 0030ec18 lw t5,0x3ef0(s6)
    I_PCPYUD(c, 1, 21, 0);  // 0030ec1c pcpyud at,s5,zero
    br = B_EQ(c, 13, 1);  // 0030ec20 beq t5,at,0x0030ea58 /0030ec24 lw s8,0x0(t5)
    I_LW(c, 30, 13, 0);
    if (br) { goto L_0030ea58; }
    I_LH(c, 9, 13, 8);  // 0030ec28 lh t1,0x8(t5)
    I_LW(c, 11, 13, 12);  // 0030ec2c lw t3,0xc(t5)
    I_LHU(c, 14, 30, 52);  // 0030ec30 lhu t6,0x34(s8)
    I_SLL(c, 7, 9, 1);  // 0030ec34 sll a3,t1,0x1
    I_LH(c, 1, 30, 50);  // 0030ec38 lh at,0x32(s8)
    ;  // 0030ec3c nop 
    I_LH(c, 19, 13, 10);  // 0030ec40 lh s3,0xa(t5)
    I_ADDI(c, 13, 13, 16);  // 0030ec44 addi t5,t5,0x10
    I_SW(c, 13, 22, 16112);  // 0030ec48 sw t5,0x3ef0(s6)
    I_SLL(c, 1, 1, 10);  // 0030ec4c sll at,at,0xa
    br = B_EQ(c, 19, 0);  // 0030ec50 beq s3,zero,0x0030ec18 /0030ec54 sub at,at,t3
    I_SUB(c, 1, 1, 11);
    if (br) { goto L_0030ec18; }
    I_DSLL32(c, 1, 1, 0);  // 0030ec58 dsll32 at,at,0x0
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[11]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030ec5c qmtc2 t3,vf1
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[3].u[0] = static_cast<uint32_t>(g.lo); s.vf[3].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[3].u[2] = static_cast<uint32_t>(g.hi); s.vf[3].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030ec60 j 0x0030e020 /0030ec64 qmtc2 at,vf3
    goto L_0030e020;
    goto L_0030ec68;
L_0030ec68:;
    I_ADDI(c, 19, 0, 0);  // 0030ec68 addi s3,zero,0x0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r1 = ftoi(s.vf[3].u[1], 1.0f); s.vf[3].u[1] = r1; }  // 0030ec6c vftoi0.y vf3,vf3
    { const VUState& s = rc::vu0_xfer(false); c.gpr[3].lo = (static_cast<uint64_t>(s.vf[8].u[1]) << 32) | s.vf[8].u[0]; c.gpr[3].hi = (static_cast<uint64_t>(s.vf[8].u[3]) << 32) | s.vf[8].u[2]; }  // 0030ec70 qmfc2 v1,vf8
    I_XOR(c, 4, 4, 5);  // 0030ec74 xor a0,a0,a1
    br = B_LTZ(c, 2);  // 0030ec78 bltz v0,0x0030ecb8 /0030ec7c dsll32 v0,v0,0x0
    I_DSLL32(c, 2, 2, 0);
    if (br) { goto L_0030ecb8; }
    br = B_LTZ(c, 2);  // 0030ec80 bltz v0,0x0030ecb8 /0030ec84 vftoi0.xy vf1,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = ftoi(s.vf[1].u[0], 1.0f); const uint32_t r1 = ftoi(s.vf[1].u[1], 1.0f); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; }
    if (br) { goto L_0030ecb8; }
    I_ADDI(c, 19, 0, 10);  // 0030ec88 addi s3,zero,0xa
    ;  // 0030ec8c nop 
    rc::moby_side_in(c);
    br = B_NE(c, 8, 0);  // 0030ec90 bne t0,zero,0x0030eca0 /0030ec94 or v1,v1,a0
    I_OR(c, 3, 3, 4);
    if (br) { goto L_0030eca0; }
    I_ADDI(c, 1, 0, 1);  // 0030ec98 addi at,zero,0x1
    I_SB(c, 1, 30, 49);  // 0030ec9c sb at,0x31(s8)
L_0030eca0:;
    rc::moby_side_out(c);
    br = B_LTZ(c, 3);  // 0030eca0 bltz v1,0x0030ecc8 /0030eca4 dsll32 v1,v1,0x0
    I_DSLL32(c, 3, 3, 0);
    if (br) { goto L_0030ecc8; }
    br = B_LTZ(c, 3);  // 0030eca8 bltz v1,0x0030ecc8 /0030ecac nop
    ;
    if (br) { goto L_0030ecc8; }
    I_ADDI(c, 19, 0, 14);  // 0030ecb0 j 0x0030ecc8 /0030ecb4 addi s3,zero,0xe
    goto L_0030ecc8;
L_0030ecb8:;
    br = B_EQ(c, 8, 0);  // 0030ecb8 beq t0,zero,0x0030ecc8 /0030ecbc nop
    ;
    if (br) { goto L_0030ecc8; }
    I_SB(c, 0, 30, 49);  // 0030ecc0 sb zero,0x31(s8)
    ;  // 0030ecc4 nop 
L_0030ecc8:;
    I_PCPYUD(c, 13, 21, 0);  // 0030ecc8 pcpyud t5,s5,zero
    { const VUState& s = rc::vu0_xfer(false); c.gpr[11].lo = (static_cast<uint64_t>(s.vf[1].u[1]) << 32) | s.vf[1].u[0]; c.gpr[11].hi = (static_cast<uint64_t>(s.vf[1].u[3]) << 32) | s.vf[1].u[2]; }  // 0030eccc qmfc2 t3,vf1
    I_ADDI(c, 2, 22, 6144);  // 0030ecd0 addi v0,s6,0x1800
    ;  // 0030ecd4 nop 
    br = B_EQ(c, 13, 2);  // 0030ecd8 beq t5,v0,0x0030ea30 /0030ecdc lhu v0,0x34(s8)
    I_LHU(c, 2, 30, 52);
    if (br) { goto L_0030ea30; }
    I_SW(c, 30, 13, 0);  // 0030ece0 sw s8,0x0(t5)
    I_SH(c, 9, 13, 8);  // 0030ece4 sh t1,0x8(t5)
    I_SH(c, 19, 13, 10);  // 0030ece8 sh s3,0xa(t5)
    I_ANDI(c, 2, 2, 0x400u);  // 0030ecec andi v0,v0,0x400
    br = B_EQ(c, 2, 0);  // 0030ecf0 beq v0,zero,0x0030ee70 /0030ecf4 sw t3,0xc(t5)
    I_SW(c, 11, 13, 12);
    if (br) { goto L_0030ee70; }
    I_LW(c, 4, 30, 116);  // 0030ecf8 lw a0,0x74(s8)
    I_LW(c, 3, 30, 112);  // 0030ecfc lw v1,0x70(s8)
    I_LB(c, 2, 30, 189);  // 0030ed00 lb v0,0xbd(s8)
    ;  // 0030ed04 nop 
    br = B_EQ(c, 4, 0);  // 0030ed08 beq a0,zero,0x0030ee88 /0030ed0c qmtc2 v1,vf4
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[3]; s.vf[4].u[0] = static_cast<uint32_t>(g.lo); s.vf[4].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[4].u[2] = static_cast<uint32_t>(g.hi); s.vf[4].u[3] = static_cast<uint32_t>(g.hi >> 32); }
    if (br) { goto L_0030ee88; }
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[4]; s.vf[9].u[0] = static_cast<uint32_t>(g.lo); s.vf[9].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[9].u[2] = static_cast<uint32_t>(g.hi); s.vf[9].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030ed10 qmtc2 a0,vf9
    I_SLL(c, 2, 2, 4);  // 0030ed14 sll v0,v0,0x4
    br = B_LTZ(c, 2);  // 0030ed18 bltz v0,0x0030ee58 /0030ed1c nop
    ;
    if (br) { goto L_0030ee58; }
L_0030ed20:;
    I_LBU(c, 1, 30, 111);  // 0030ed20 lbu at,0x6f(s8)
    I_ADD(c, 2, 2, 22);  // 0030ed24 add v0,v0,s6
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[4].u[0]) * cop(s.vf[24].u[3])); const uint32_t r1 = macw(s, 1, cop(s.vf[4].u[1]) * cop(s.vf[24].u[3])); const uint32_t r2 = macw(s, 2, cop(s.vf[4].u[2]) * cop(s.vf[24].u[3])); macclr(s, 3); s.vf[4].u[0] = r0; s.vf[4].u[1] = r1; s.vf[4].u[2] = r2; status(s); }  // 0030ed28 vmulw.xyz vf4,vf4,vf24
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[9].u[0]) * cop(s.vf[24].u[3])); const uint32_t r1 = macw(s, 1, cop(s.vf[9].u[1]) * cop(s.vf[24].u[3])); const uint32_t r2 = macw(s, 2, cop(s.vf[9].u[2]) * cop(s.vf[24].u[3])); macclr(s, 3); s.vf[9].u[0] = r0; s.vf[9].u[1] = r1; s.vf[9].u[2] = r2; status(s); }  // 0030ed2c vmulw.xyz vf9,vf9,vf24
    I_LQC2(c, 5, 2, 13056);  // 0030ed30 lqc2 vf5,0x3300(v0)
    I_LQC2(c, 6, 30, 0);  // 0030ed34 lqc2 vf6,0x0(s8)
    I_LQC2(c, 7, 30, 224);  // 0030ed38 lqc2 vf7,0xe0(s8)
    I_LQC2(c, 8, 30, 16);  // 0030ed3c lqc2 vf8,0x10(s8)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[8].u[0]) * cop(s.vf[24].u[3])); const uint32_t r1 = macw(s, 1, cop(s.vf[8].u[1]) * cop(s.vf[24].u[3])); const uint32_t r2 = macw(s, 2, cop(s.vf[8].u[2]) * cop(s.vf[24].u[3])); macclr(s, 3); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; status(s); }  // 0030ed40 vmulaw.xyz ACC,vf8,vf24
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[7].u[0]) * cop(s.vf[4].u[0])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[7].u[1]) * cop(s.vf[4].u[0])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[7].u[2]) * cop(s.vf[4].u[0])); macclr(s, 3); s.vf[4].u[0] = r0; s.vf[4].u[1] = r1; s.vf[4].u[2] = r2; status(s); }  // 0030ed44 vmaddx.xyz vf4,vf7,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); macclr(s, 1); macclr(s, 2); const uint32_t r3 = macw(s, 3, cop(s.vf[6].u[3]) + cop(s.vf[9].u[0])); s.vf[6].u[3] = r3; status(s); }  // 0030ed48 vaddx.w vf6,vf6,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[4].u[0]) - cop(s.vf[6].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[4].u[1]) - cop(s.vf[6].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[4].u[2]) - cop(s.vf[6].u[2])); macclr(s, 3); s.vf[9].u[0] = r0; s.vf[9].u[1] = r1; s.vf[9].u[2] = r2; status(s); }  // 0030ed4c vsub.xyz vf9,vf4,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[5].u[0]) * cop(s.vf[7].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[5].u[1]) * cop(s.vf[7].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[5].u[2]) * cop(s.vf[7].u[2])); macclr(s, 3); s.vf[8].u[0] = r0; s.vf[8].u[1] = r1; s.vf[8].u[2] = r2; status(s); }  // 0030ed50 vmul.xyz vf8,vf5,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[9].u[0]) * cop(s.vf[7].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[9].u[1]) * cop(s.vf[7].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[9].u[2]) * cop(s.vf[7].u[2])); macclr(s, 3); s.vf[9].u[0] = r0; s.vf[9].u[1] = r1; s.vf[9].u[2] = r2; status(s); }  // 0030ed54 vmul.xyz vf9,vf9,vf7
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[8].u[0]) + cop(s.vf[8].u[1])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[8].u[0] = r0; status(s); }  // 0030ed58 vaddy.x vf8,vf8,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[9].u[0]) + cop(s.vf[9].u[1])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[9].u[0] = r0; status(s); }  // 0030ed5c vaddy.x vf9,vf9,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[8].u[0]) + cop(s.vf[8].u[2])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[8].u[0] = r0; status(s); }  // 0030ed60 vaddz.x vf8,vf8,vf8
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[9].u[0]) + cop(s.vf[9].u[2])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[9].u[0] = r0; status(s); }  // 0030ed64 vaddz.x vf9,vf9,vf9
    rc::cop2(c, 0x4a084bbcu);  // 0030ed68 vdiv Q,vf9x,vf8x
    rc::cop2(c, 0x4a0003bfu);  // 0030ed6c vwaitq 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[5].u[0]) * copf(s.q)); const uint32_t r1 = macw(s, 1, cop(s.vf[5].u[1]) * copf(s.q)); const uint32_t r2 = macw(s, 2, cop(s.vf[5].u[2]) * copf(s.q)); macclr(s, 3); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; status(s); }  // 0030ed70 vmulaq.xyz ACC,vf5,Q
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[6].u[0]) * cop(s.vf[0].u[3])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[6].u[1]) * cop(s.vf[0].u[3])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[6].u[2]) * cop(s.vf[0].u[3])); macclr(s, 3); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; status(s); }  // 0030ed74 vmaddw.xyz vf1,vf6,vf0
    I_DSLL32(c, 1, 1, 10);  // 0030ed78 dsll32 at,at,0xa
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[1].u[0]) - cop(s.vf[24].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[1].u[1]) - cop(s.vf[24].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[1].u[2]) - cop(s.vf[24].u[2])); macclr(s, 3); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; status(s); }  // 0030ed7c vsub.xyz vf2,vf1,vf24
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[4].u[0] = static_cast<uint32_t>(g.lo); s.vf[4].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[4].u[2] = static_cast<uint32_t>(g.hi); s.vf[4].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030ed80 qmtc2 at,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[11].u[0]) * cop(s.vf[1].u[3])); const uint32_t r1 = macw(s, 1, cop(s.vf[11].u[1]) * cop(s.vf[1].u[3])); macclr(s, 2); macclr(s, 3); s.vf[3].u[0] = r0; s.vf[3].u[1] = r1; status(s); }  // 0030ed84 vmulw.xy vf3,vf11,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[4].u[1])) * 1.0f); s.vf[19].u[1] = r1; }  // 0030ed88 vitof0.y vf19,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[25].u[0]) * cop(s.vf[2].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[25].u[1]) * cop(s.vf[2].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[25].u[2]) * cop(s.vf[2].u[0])); macclr(s, 3); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; status(s); }  // 0030ed8c vmulax.xyz ACC,vf25,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[26].u[0]) * cop(s.vf[2].u[1])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[26].u[1]) * cop(s.vf[2].u[1])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[26].u[2]) * cop(s.vf[2].u[1])); macclr(s, 3); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; status(s); }  // 0030ed90 vmadday.xyz ACC,vf26,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[27].u[0]) * cop(s.vf[2].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[27].u[1]) * cop(s.vf[2].u[2])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[27].u[2]) * cop(s.vf[2].u[2])); macclr(s, 3); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; status(s); }  // 0030ed94 vmaddz.xyz vf2,vf27,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.vf[19].u[1]) - cop(s.vf[1].u[3])); macclr(s, 2); macclr(s, 3); s.vf[19].u[1] = r1; status(s); }  // 0030ed98 vsubw.y vf19,vf19,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[22].u[0]) * cop(s.vf[1].u[3])); const uint32_t r1 = macw(s, 1, cop(s.vf[22].u[1]) * cop(s.vf[1].u[3])); macclr(s, 2); macclr(s, 3); s.vf[8].u[0] = r0; s.vf[8].u[1] = r1; status(s); }  // 0030ed9c vmulw.xy vf8,vf22,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[3].u[0]) + cop(s.vf[2].u[2])); const uint32_t r1 = macw(s, 1, cop(s.vf[3].u[1]) + cop(s.vf[2].u[2])); macclr(s, 2); macclr(s, 3); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; status(s); }  // 0030eda0 vaddz.xy vf1,vf3,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[20].u[0]) * cop(s.vf[2].u[2])); const uint32_t r1 = macw(s, 1, cop(s.vf[20].u[1]) * cop(s.vf[2].u[2])); macclr(s, 2); macclr(s, 3); s.vf[5].u[0] = r0; s.vf[5].u[1] = r1; status(s); }  // 0030eda4 vmulz.xy vf5,vf20,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = (s.vf[2].u[0] & 0x7fffffffu); const uint32_t r1 = (s.vf[2].u[1] & 0x7fffffffu); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; }  // 0030eda8 vabs.xy vf2,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[8].u[0]) * cop(s.vf[22].u[2])); const uint32_t r1 = macw(s, 1, cop(s.vf[8].u[1]) * cop(s.vf[22].u[2])); macclr(s, 2); macclr(s, 3); s.vf[7].u[0] = r0; s.vf[7].u[1] = r1; status(s); }  // 0030edac vmulz.xy vf7,vf8,vf22
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[19].u[0]) - cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[19].u[1]) - cop(s.vf[1].u[1])); macclr(s, 2); macclr(s, 3); s.vf[3].u[0] = r0; s.vf[3].u[1] = r1; status(s); }  // 0030edb0 vsub.xy vf3,vf19,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[5].u[0]) * cop(s.vf[21].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[5].u[1]) * cop(s.vf[21].u[1])); macclr(s, 2); macclr(s, 3); s.vf[9].u[0] = r0; s.vf[9].u[1] = r1; status(s); }  // 0030edb4 vmul.xy vf9,vf5,vf21
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[2].u[0]) - cop(s.vf[8].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[2].u[1]) - cop(s.vf[8].u[1])); macclr(s, 2); macclr(s, 3); s.vf[6].u[0] = r0; s.vf[6].u[1] = r1; status(s); }  // 0030edb8 vsub.xy vf6,vf2,vf8
    ;  // 0030edbc nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[2].u[0]) + cop(s.vf[7].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[2].u[1]) + cop(s.vf[7].u[1])); macclr(s, 2); macclr(s, 3); s.vf[8].u[0] = r0; s.vf[8].u[1] = r1; status(s); }  // 0030edc0 vadd.xy vf8,vf2,vf7
    I_LUI(c, 5, 0x4000u);  // 0030edc4 lui a1,0x4000
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[1].u[0]) - cop(s.vf[23].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[1].u[1]) - cop(s.vf[23].u[1])); macclr(s, 2); macclr(s, 3); s.vf[4].u[0] = r0; s.vf[4].u[1] = r1; status(s); }  // 0030edc8 vsub.xy vf4,vf1,vf23
    I_DADDU(c, 5, 5, 5);  // 0030edcc daddu a1,a1,a1
    { const VUState& s = rc::vu0_xfer(false); c.gpr[1].lo = (static_cast<uint64_t>(s.vf[3].u[1]) << 32) | s.vf[3].u[0]; c.gpr[1].hi = (static_cast<uint64_t>(s.vf[3].u[3]) << 32) | s.vf[3].u[2]; }  // 0030edd0 qmfc2 at,vf3
    ;  // 0030edd4 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[5].u[0]) - cop(s.vf[6].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[5].u[1]) - cop(s.vf[6].u[1])); macclr(s, 2); macclr(s, 3); s.vf[7].u[0] = r0; s.vf[7].u[1] = r1; status(s); }  // 0030edd8 vsub.xy vf7,vf5,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[9].u[0]) - cop(s.vf[8].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[9].u[1]) - cop(s.vf[8].u[1])); macclr(s, 2); macclr(s, 3); s.vf[8].u[0] = r0; s.vf[8].u[1] = r1; status(s); }  // 0030eddc vsub.xy vf8,vf9,vf8
    I_DSLL32(c, 2, 1, 0);  // 0030ede0 dsll32 v0,at,0x0
    I_ADDI(c, 10, 0, 1);  // 0030ede4 addi t2,zero,0x1
    br = B_LTZ(c, 1);  // 0030ede8 bltz at,0x0030ee88 /0030edec qmfc2 a0,vf4
    { const VUState& s = rc::vu0_xfer(false); c.gpr[4].lo = (static_cast<uint64_t>(s.vf[4].u[1]) << 32) | s.vf[4].u[0]; c.gpr[4].hi = (static_cast<uint64_t>(s.vf[4].u[3]) << 32) | s.vf[4].u[2]; }
    if (br) { goto L_0030ee88; }
    br = B_GEZ(c, 2);  // 0030edf0 bgez v0,0x0030ee88 /0030edf4 qmfc2 v0,vf7
    { const VUState& s = rc::vu0_xfer(false); c.gpr[2].lo = (static_cast<uint64_t>(s.vf[7].u[1]) << 32) | s.vf[7].u[0]; c.gpr[2].hi = (static_cast<uint64_t>(s.vf[7].u[3]) << 32) | s.vf[7].u[2]; }
    if (br) { goto L_0030ee88; }
    { const VUState& s = rc::vu0_xfer(false); c.gpr[3].lo = (static_cast<uint64_t>(s.vf[8].u[1]) << 32) | s.vf[8].u[0]; c.gpr[3].hi = (static_cast<uint64_t>(s.vf[8].u[3]) << 32) | s.vf[8].u[2]; }  // 0030edf8 qmfc2 v1,vf8
    I_XOR(c, 4, 4, 5);  // 0030edfc xor a0,a0,a1
    br = B_LTZ(c, 2);  // 0030ee00 bltz v0,0x0030ee88 /0030ee04 dsll32 v0,v0,0x0
    I_DSLL32(c, 2, 2, 0);
    if (br) { goto L_0030ee88; }
    br = B_LTZ(c, 2);  // 0030ee08 bltz v0,0x0030ee88 /0030ee0c or v1,v1,a0
    I_OR(c, 3, 3, 4);
    if (br) { goto L_0030ee88; }
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r1 = ftoi(s.vf[3].u[1], 1.0f); s.vf[3].u[1] = r1; }  // 0030ee10 vftoi0.y vf3,vf3
    ;  // 0030ee14 nop 
    br = B_LTZ(c, 3);  // 0030ee18 bltz v1,0x0030ee30 /0030ee1c dsll32 v1,v1,0x0
    I_DSLL32(c, 3, 3, 0);
    if (br) { goto L_0030ee30; }
    br = B_LTZ(c, 3);  // 0030ee20 bltz v1,0x0030ee30 /0030ee24 nop
    ;
    if (br) { goto L_0030ee30; }
    I_ADDI(c, 10, 0, 0);  // 0030ee28 addi t2,zero,0x0
    ;  // 0030ee2c nop 
L_0030ee30:;
    { const VUState& s = rc::vu0_xfer(false); c.gpr[4].lo = (static_cast<uint64_t>(s.vf[3].u[1]) << 32) | s.vf[3].u[0]; c.gpr[4].hi = (static_cast<uint64_t>(s.vf[3].u[3]) << 32) | s.vf[3].u[2]; }  // 0030ee30 qmfc2 a0,vf3
    I_DSRA32(c, 4, 4, 1);  // 0030ee34 dsra32 a0,a0,0x1
    I_ADDI(c, 3, 0, 4096);  // 0030ee38 addi v1,zero,0x1000
    I_PMINW(c, 3, 3, 4);  // 0030ee3c pminw v1,v1,a0
    I_SH(c, 10, 13, 6);  // 0030ee40 sh t2,0x6(t5)
    I_SH(c, 3, 13, 4);  // 0030ee44 sh v1,0x4(t5)
    I_ADDI(c, 13, 13, 16);  // 0030ee48 addi t5,t5,0x10
    ;  // 0030ee4c nop 
    I_PCPYLD(c, 21, 13, 21);  // 0030ee50 j 0x0030def0 /0030ee54 pcpyld s5,t5,s5
    goto L_0030def0;
L_0030ee58:;
    I_LQC2(c, 7, 30, 224);  // 0030ee58 lqc2 vf7,0xe0(s8)
    I_ADDI(c, 2, 0, 48);  // 0030ee5c addi v0,zero,0x30
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) - cop(s.vf[7].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[0].u[1]) - cop(s.vf[7].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[0].u[2]) - cop(s.vf[7].u[2])); const uint32_t r3 = macw(s, 3, cop(s.vf[0].u[3]) - cop(s.vf[7].u[3])); s.vf[7].u[0] = r0; s.vf[7].u[1] = r1; s.vf[7].u[2] = r2; s.vf[7].u[3] = r3; status(s); }  // 0030ee60 vsub.xyzw vf7,vf0,vf7
    ;  // 0030ee64 nop 
    I_SQC2(c, 7, 22, 13104);  // 0030ee68 j 0x0030ed20 /0030ee6c sqc2 vf7,0x3330(s6)
    goto L_0030ed20;
L_0030ee70:;
    br = B_EQ(c, 19, 0);  // 0030ee70 beq s3,zero,0x0030def0 /0030ee74 sh zero,0x6(t5)
    I_SH(c, 0, 13, 6);
    if (br) { goto L_0030def0; }
    I_SH(c, 0, 13, 4);  // 0030ee78 sh zero,0x4(t5)
    I_ADDI(c, 13, 13, 16);  // 0030ee7c addi t5,t5,0x10
    I_PCPYLD(c, 21, 13, 21);  // 0030ee80 j 0x0030def0 /0030ee84 pcpyld s5,t5,s5
    goto L_0030def0;
L_0030ee88:;
    br = B_EQ(c, 19, 0);  // 0030ee88 beq s3,zero,0x0030def0 /0030ee8c lh at,0x32(s8)
    I_LH(c, 1, 30, 50);
    if (br) { goto L_0030def0; }
    I_SLL(c, 1, 1, 10);  // 0030ee90 sll at,at,0xa
    I_SUB(c, 1, 1, 11);  // 0030ee94 sub at,at,t3
    I_DSLL32(c, 1, 1, 0);  // 0030ee98 dsll32 at,at,0x0
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[11]; s.vf[1].u[0] = static_cast<uint32_t>(g.lo); s.vf[1].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[1].u[2] = static_cast<uint32_t>(g.hi); s.vf[1].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030ee9c qmtc2 t3,vf1
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[1]; s.vf[3].u[0] = static_cast<uint32_t>(g.lo); s.vf[3].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[3].u[2] = static_cast<uint32_t>(g.hi); s.vf[3].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030eea0 j 0x0030e020 /0030eea4 qmtc2 at,vf3
    goto L_0030e020;
    goto L_0030eea8;
L_0030eea8:;
    I_LW(c, 6, 30, 120);  // 0030eea8 lw a2,0x78(s8)
    ;  // 0030eeac nop 
    I_LBU(c, 7, 24, -4);  // 0030eeb0 lbu a3,-0x4(t8)
    ;  // 0030eeb4 nop 
    I_SW(c, 6, 24, -20);  // 0030eeb8 sw a2,-0x14(t8)
    ;  // 0030eebc nop 
    I_SB(c, 7, 24, -17);  // 0030eec0 j 0x0030e6d8 /0030eec4 sb a3,-0x11(t8)
    goto L_0030e6d8;
    goto L_0030eec8;
L_0030eec8:;
    I_SLL(c, 3, 15, 10);  // 0030eec8 sll v1,t7,0xa
    I_LBU(c, 15, 17, 6);  // 0030eecc lbu t7,0x6(s1)
    I_SRA(c, 4, 8, 0);  // 0030eed0 sra a0,t0,0x0
    ;  // 0030eed4 nop 
    br = B_LEZ(c, 15);  // 0030eed8 blez t7,0x0030e1a8 /0030eedc sub v1,v1,a0
    I_SUB(c, 3, 3, 4);
    if (br) { goto L_0030e1a8; }
    br = B_LEZ(c, 3);  // 0030eee0 blez v1,0x0030e1a8 /0030eee4 addi t7,zero,0x0
    I_ADDI(c, 15, 0, 0);
    if (br) { goto L_0030e1a8; }
    I_SRL(c, 3, 3, 7);  // 0030eee8 srl v1,v1,0x7
    I_ADDI(c, 4, 0, 128);  // 0030eeec addi a0,zero,0x80
    I_PMINW(c, 3, 3, 4);  // 0030eef0 pminw v1,v1,a0
    (void)rc::vu0_xfer(false);  // 0030eef4 qmtc2 zero,vf0
    I_ADDI(c, 15, 3, 0);  // 0030eef8 j 0x0030e1a8 /0030eefc addi t7,v1,0x0
    goto L_0030e1a8;
    goto L_0030ef00;
L_0030ef00:;
    I_LQC2(c, 9, 30, 0);  // 0030ef00 lqc2 vf9,0x0(s8)
    I_ANDI(c, 4, 24, 0x3ffu);  // 0030ef04 andi a0,t8,0x3ff
    I_LW(c, 1, 30, 36);  // 0030ef08 lw at,0x24(s8)
    I_SUB(c, 4, 24, 4);  // 0030ef0c sub a0,t8,a0
    ;  // 0030ef10 nop 
    I_LBU(c, 2, 1, 7);  // 0030ef14 lbu v0,0x7(at)
    I_LBU(c, 3, 1, 6);  // 0030ef18 lbu v1,0x6(at)
    I_ADDI(c, 24, 24, 16);  // 0030ef1c addi t8,t8,0x10
    I_LW(c, 17, 1, 0);  // 0030ef20 lw s1,0x0(at)
    I_SLL(c, 2, 2, 4);  // 0030ef24 sll v0,v0,0x4
    I_ADDI(c, 5, 3, 10);  // 0030ef28 addi a1,v1,0xa
    I_SLL(c, 3, 3, 4);  // 0030ef2c sll v1,v1,0x4
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[9].u[0]) - cop(s.vf[24].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[9].u[1]) - cop(s.vf[24].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[9].u[2]) - cop(s.vf[24].u[2])); macclr(s, 3); s.vf[9].u[0] = r0; s.vf[9].u[1] = r1; s.vf[9].u[2] = r2; status(s); }  // 0030ef30 vsub.xyz vf9,vf9,vf24
    I_SRL(c, 5, 5, 1);  // 0030ef34 srl a1,a1,0x1
    I_ADD(c, 17, 17, 2);  // 0030ef38 add s1,s1,v0
    I_SH(c, 5, 4, 22);  // 0030ef3c sh a1,0x16(a0)
    I_ADD(c, 16, 17, 3);  // 0030ef40 add s0,s1,v1
    I_SRL(c, 24, 24, 4);  // 0030ef44 srl t8,t8,0x4
    I_LQ(c, 10, 22, 16000);  // 0030ef48 lq t2,0x3e80(s6)
    I_SLL(c, 24, 24, 4);  // 0030ef4c sll t8,t8,0x4
    I_LQ(c, 11, 22, 16032);  // 0030ef50 lq t3,0x3ea0(s6)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[9].u[0]) * cop(s.vf[9].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[9].u[1]) * cop(s.vf[9].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[9].u[2]) * cop(s.vf[9].u[2])); macclr(s, 3); s.vf[5].u[0] = r0; s.vf[5].u[1] = r1; s.vf[5].u[2] = r2; status(s); }  // 0030ef54 vmul.xyz vf5,vf9,vf9
    I_LQ(c, 12, 22, 16048);  // 0030ef58 lq t4,0x3eb0(s6)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) + cop(s.vf[0].u[3])); const uint32_t r1 = macw(s, 1, cop(s.vf[0].u[1]) + cop(s.vf[0].u[3])); const uint32_t r2 = macw(s, 2, cop(s.vf[0].u[2]) + cop(s.vf[0].u[3])); macclr(s, 3); s.vf[6].u[0] = r0; s.vf[6].u[1] = r1; s.vf[6].u[2] = r2; status(s); }  // 0030ef5c vaddw.xyz vf6,vf0,vf0
    I_LQ(c, 13, 22, 16064);  // 0030ef60 lq t5,0x3ec0(s6)
    I_LQ(c, 14, 22, 16080);  // 0030ef64 lq t6,0x3ed0(s6)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[5].u[0]) + cop(s.vf[5].u[1])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.acc.u[0] = r0; status(s); }  // 0030ef68 vadday.x ACC,vf5,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[6].u[0]) * cop(s.vf[5].u[2])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[5].u[0] = r0; status(s); }  // 0030ef6c vmaddz.x vf5,vf6,vf5
    I_LQC2(c, 1, 30, 192);  // 0030ef70 lqc2 vf1,0xc0(s8)
    I_LQC2(c, 2, 30, 208);  // 0030ef74 lqc2 vf2,0xd0(s8)
    I_LQC2(c, 3, 30, 224);  // 0030ef78 lqc2 vf3,0xe0(s8)
    rc::cop2(c, 0x4a6503beu);  // 0030ef7c vrsqrt Q,vf0,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[25].u[0]) * cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[25].u[1]) * cop(s.vf[1].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[25].u[2]) * cop(s.vf[1].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[25].u[3]) * cop(s.vf[1].u[0])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 0030ef80 vmulax.xyzw ACC,vf25,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[26].u[0]) * cop(s.vf[1].u[1])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[26].u[1]) * cop(s.vf[1].u[1])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[26].u[2]) * cop(s.vf[1].u[1])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[26].u[3]) * cop(s.vf[1].u[1])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 0030ef84 vmadday.xyzw ACC,vf26,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[27].u[0]) * cop(s.vf[1].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[27].u[1]) * cop(s.vf[1].u[2])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[27].u[2]) * cop(s.vf[1].u[2])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[27].u[3]) * cop(s.vf[1].u[2])); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; s.vf[1].u[3] = r3; status(s); }  // 0030ef88 vmaddz.xyzw vf1,vf27,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[25].u[0]) * cop(s.vf[2].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[25].u[1]) * cop(s.vf[2].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[25].u[2]) * cop(s.vf[2].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[25].u[3]) * cop(s.vf[2].u[0])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 0030ef8c vmulax.xyzw ACC,vf25,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[26].u[0]) * cop(s.vf[2].u[1])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[26].u[1]) * cop(s.vf[2].u[1])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[26].u[2]) * cop(s.vf[2].u[1])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[26].u[3]) * cop(s.vf[2].u[1])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 0030ef90 vmadday.xyzw ACC,vf26,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[27].u[0]) * cop(s.vf[2].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[27].u[1]) * cop(s.vf[2].u[2])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[27].u[2]) * cop(s.vf[2].u[2])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[27].u[3]) * cop(s.vf[2].u[2])); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; s.vf[2].u[3] = r3; status(s); }  // 0030ef94 vmaddz.xyzw vf2,vf27,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[25].u[0]) * cop(s.vf[3].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[25].u[1]) * cop(s.vf[3].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[25].u[2]) * cop(s.vf[3].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[25].u[3]) * cop(s.vf[3].u[0])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 0030ef98 vmulax.xyzw ACC,vf25,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[26].u[0]) * cop(s.vf[3].u[1])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[26].u[1]) * cop(s.vf[3].u[1])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[26].u[2]) * cop(s.vf[3].u[1])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[26].u[3]) * cop(s.vf[3].u[1])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 0030ef9c vmadday.xyzw ACC,vf26,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[27].u[0]) * cop(s.vf[3].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[27].u[1]) * cop(s.vf[3].u[2])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[27].u[2]) * cop(s.vf[3].u[2])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[27].u[3]) * cop(s.vf[3].u[2])); s.vf[3].u[0] = r0; s.vf[3].u[1] = r1; s.vf[3].u[2] = r2; s.vf[3].u[3] = r3; status(s); }  // 0030efa0 vmaddz.xyzw vf3,vf27,vf3
    { VUState& s = rc::vu0_sync(); const uint32_t f[4] = {s.vf[0].u[0], s.vf[0].u[1], s.vf[0].u[2], s.vf[0].u[3]}; s.vf[4].u[0] = f[0]; s.vf[4].u[1] = f[1]; s.vf[4].u[2] = f[2]; s.vf[4].u[3] = f[3]; }  // 0030efa4 vmove.xyzw vf4,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) + cop(s.vf[0].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[0].u[1]) + cop(s.vf[0].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[0].u[2]) + cop(s.vf[0].u[2])); macclr(s, 3); s.vf[5].u[0] = r0; s.vf[5].u[1] = r1; s.vf[5].u[2] = r2; status(s); }  // 0030efa8 vadd.xyz vf5,vf0,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) + cop(s.vf[0].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[0].u[1]) + cop(s.vf[0].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[0].u[2]) + cop(s.vf[0].u[2])); macclr(s, 3); s.vf[6].u[0] = r0; s.vf[6].u[1] = r1; s.vf[6].u[2] = r2; status(s); }  // 0030efac vadd.xyz vf6,vf0,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) + cop(s.vf[0].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[0].u[1]) + cop(s.vf[0].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[0].u[2]) + cop(s.vf[0].u[2])); macclr(s, 3); s.vf[7].u[0] = r0; s.vf[7].u[1] = r1; s.vf[7].u[2] = r2; status(s); }  // 0030efb0 vadd.xyz vf7,vf0,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[9].u[0]) * copf(s.q)); const uint32_t r1 = macw(s, 1, cop(s.vf[9].u[1]) * copf(s.q)); const uint32_t r2 = macw(s, 2, cop(s.vf[9].u[2]) * copf(s.q)); macclr(s, 3); s.vf[9].u[0] = r0; s.vf[9].u[1] = r1; s.vf[9].u[2] = r2; status(s); }  // 0030efb4 vmulq.xyz vf9,vf9,Q
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[25].u[0]) * cop(s.vf[9].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[25].u[1]) * cop(s.vf[9].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[25].u[2]) * cop(s.vf[9].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[25].u[3]) * cop(s.vf[9].u[0])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 0030efb8 vmulax.xyzw ACC,vf25,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[26].u[0]) * cop(s.vf[9].u[1])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[26].u[1]) * cop(s.vf[9].u[1])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[26].u[2]) * cop(s.vf[9].u[1])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[26].u[3]) * cop(s.vf[9].u[1])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 0030efbc vmadday.xyzw ACC,vf26,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[27].u[0]) * cop(s.vf[9].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[27].u[1]) * cop(s.vf[9].u[2])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[27].u[2]) * cop(s.vf[9].u[2])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[27].u[3]) * cop(s.vf[9].u[2])); s.vf[9].u[0] = r0; s.vf[9].u[1] = r1; s.vf[9].u[2] = r2; s.vf[9].u[3] = r3; status(s); }  // 0030efc0 vmaddz.xyzw vf9,vf27,vf9
    ;  // 0030efc4 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) + cop(s.vf[0].u[3])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[5].u[0] = r0; status(s); }  // 0030efc8 vaddw.x vf5,vf0,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.vf[0].u[1]) + cop(s.vf[9].u[2])); macclr(s, 2); macclr(s, 3); s.vf[6].u[1] = r1; status(s); }  // 0030efcc vaddz.y vf6,vf0,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.vf[0].u[1]) - cop(s.vf[9].u[1])); macclr(s, 2); macclr(s, 3); s.vf[7].u[1] = r1; status(s); }  // 0030efd0 vsuby.y vf7,vf0,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); macclr(s, 1); const uint32_t r2 = macw(s, 2, cop(s.vf[0].u[2]) + cop(s.vf[9].u[1])); macclr(s, 3); s.vf[6].u[2] = r2; status(s); }  // 0030efd4 vaddy.z vf6,vf0,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); macclr(s, 1); const uint32_t r2 = macw(s, 2, cop(s.vf[0].u[2]) + cop(s.vf[9].u[2])); macclr(s, 3); s.vf[7].u[2] = r2; status(s); }  // 0030efd8 vaddz.z vf7,vf0,vf9
    ;  // 0030efdc nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[5].u[0]) * cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[5].u[1]) * cop(s.vf[1].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[5].u[2]) * cop(s.vf[1].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[5].u[3]) * cop(s.vf[1].u[0])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 0030efe0 vmulax.xyzw ACC,vf5,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[6].u[0]) * cop(s.vf[1].u[1])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[6].u[1]) * cop(s.vf[1].u[1])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[6].u[2]) * cop(s.vf[1].u[1])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[6].u[3]) * cop(s.vf[1].u[1])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 0030efe4 vmadday.xyzw ACC,vf6,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[7].u[0]) * cop(s.vf[1].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[7].u[1]) * cop(s.vf[1].u[2])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[7].u[2]) * cop(s.vf[1].u[2])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[7].u[3]) * cop(s.vf[1].u[2])); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; s.vf[1].u[3] = r3; status(s); }  // 0030efe8 vmaddz.xyzw vf1,vf7,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[5].u[0]) * cop(s.vf[2].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[5].u[1]) * cop(s.vf[2].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[5].u[2]) * cop(s.vf[2].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[5].u[3]) * cop(s.vf[2].u[0])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 0030efec vmulax.xyzw ACC,vf5,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[6].u[0]) * cop(s.vf[2].u[1])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[6].u[1]) * cop(s.vf[2].u[1])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[6].u[2]) * cop(s.vf[2].u[1])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[6].u[3]) * cop(s.vf[2].u[1])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 0030eff0 vmadday.xyzw ACC,vf6,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[7].u[0]) * cop(s.vf[2].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[7].u[1]) * cop(s.vf[2].u[2])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[7].u[2]) * cop(s.vf[2].u[2])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[7].u[3]) * cop(s.vf[2].u[2])); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; s.vf[2].u[3] = r3; status(s); }  // 0030eff4 vmaddz.xyzw vf2,vf7,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[5].u[0]) * cop(s.vf[3].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[5].u[1]) * cop(s.vf[3].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[5].u[2]) * cop(s.vf[3].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[5].u[3]) * cop(s.vf[3].u[0])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 0030eff8 vmulax.xyzw ACC,vf5,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[6].u[0]) * cop(s.vf[3].u[1])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[6].u[1]) * cop(s.vf[3].u[1])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[6].u[2]) * cop(s.vf[3].u[1])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[6].u[3]) * cop(s.vf[3].u[1])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 0030effc vmadday.xyzw ACC,vf6,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[7].u[0]) * cop(s.vf[3].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[7].u[1]) * cop(s.vf[3].u[2])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[7].u[2]) * cop(s.vf[3].u[2])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[7].u[3]) * cop(s.vf[3].u[2])); s.vf[3].u[0] = r0; s.vf[3].u[1] = r1; s.vf[3].u[2] = r2; s.vf[3].u[3] = r3; status(s); }  // 0030f000 vmaddz.xyzw vf3,vf7,vf3
    ;  // 0030f004 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) + cop(s.vf[9].u[2])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[5].u[0] = r0; status(s); }  // 0030f008 vaddz.x vf5,vf0,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) + cop(s.vf[0].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[0].u[1]) + cop(s.vf[0].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[0].u[2]) + cop(s.vf[0].u[2])); macclr(s, 3); s.vf[6].u[0] = r0; s.vf[6].u[1] = r1; s.vf[6].u[2] = r2; status(s); }  // 0030f00c vadd.xyz vf6,vf0,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[0].u[0]) - cop(s.vf[9].u[0])); macclr(s, 1); macclr(s, 2); macclr(s, 3); s.vf[7].u[0] = r0; status(s); }  // 0030f010 vsubx.x vf7,vf0,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); macclr(s, 1); const uint32_t r2 = macw(s, 2, cop(s.vf[0].u[2]) + cop(s.vf[9].u[0])); macclr(s, 3); s.vf[5].u[2] = r2; status(s); }  // 0030f014 vaddx.z vf5,vf0,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.vf[0].u[1]) + cop(s.vf[0].u[3])); macclr(s, 2); macclr(s, 3); s.vf[6].u[1] = r1; status(s); }  // 0030f018 vaddw.y vf6,vf0,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.vf[0].u[1]) + cop(s.vf[0].u[1])); macclr(s, 2); macclr(s, 3); s.vf[7].u[1] = r1; status(s); }  // 0030f01c vaddy.y vf7,vf0,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); macclr(s, 1); const uint32_t r2 = macw(s, 2, cop(s.vf[0].u[2]) + cop(s.vf[9].u[2])); macclr(s, 3); s.vf[7].u[2] = r2; status(s); }  // 0030f020 vaddz.z vf7,vf0,vf9
    ;  // 0030f024 nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[5].u[0]) * cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[5].u[1]) * cop(s.vf[1].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[5].u[2]) * cop(s.vf[1].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[5].u[3]) * cop(s.vf[1].u[0])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 0030f028 vmulax.xyzw ACC,vf5,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[6].u[0]) * cop(s.vf[1].u[1])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[6].u[1]) * cop(s.vf[1].u[1])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[6].u[2]) * cop(s.vf[1].u[1])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[6].u[3]) * cop(s.vf[1].u[1])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 0030f02c vmadday.xyzw ACC,vf6,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[7].u[0]) * cop(s.vf[1].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[7].u[1]) * cop(s.vf[1].u[2])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[7].u[2]) * cop(s.vf[1].u[2])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[7].u[3]) * cop(s.vf[1].u[2])); s.vf[1].u[0] = r0; s.vf[1].u[1] = r1; s.vf[1].u[2] = r2; s.vf[1].u[3] = r3; status(s); }  // 0030f030 vmaddz.xyzw vf1,vf7,vf1
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[5].u[0]) * cop(s.vf[2].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[5].u[1]) * cop(s.vf[2].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[5].u[2]) * cop(s.vf[2].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[5].u[3]) * cop(s.vf[2].u[0])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 0030f034 vmulax.xyzw ACC,vf5,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[6].u[0]) * cop(s.vf[2].u[1])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[6].u[1]) * cop(s.vf[2].u[1])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[6].u[2]) * cop(s.vf[2].u[1])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[6].u[3]) * cop(s.vf[2].u[1])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 0030f038 vmadday.xyzw ACC,vf6,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[7].u[0]) * cop(s.vf[2].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[7].u[1]) * cop(s.vf[2].u[2])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[7].u[2]) * cop(s.vf[2].u[2])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[7].u[3]) * cop(s.vf[2].u[2])); s.vf[2].u[0] = r0; s.vf[2].u[1] = r1; s.vf[2].u[2] = r2; s.vf[2].u[3] = r3; status(s); }  // 0030f03c vmaddz.xyzw vf2,vf7,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[5].u[0]) * cop(s.vf[3].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[5].u[1]) * cop(s.vf[3].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[5].u[2]) * cop(s.vf[3].u[0])); const uint32_t r3 = macw(s, 3, cop(s.vf[5].u[3]) * cop(s.vf[3].u[0])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 0030f040 vmulax.xyzw ACC,vf5,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[6].u[0]) * cop(s.vf[3].u[1])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[6].u[1]) * cop(s.vf[3].u[1])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[6].u[2]) * cop(s.vf[3].u[1])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[6].u[3]) * cop(s.vf[3].u[1])); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; s.acc.u[3] = r3; status(s); }  // 0030f044 vmadday.xyzw ACC,vf6,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[7].u[0]) * cop(s.vf[3].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[7].u[1]) * cop(s.vf[3].u[2])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[7].u[2]) * cop(s.vf[3].u[2])); const uint32_t r3 = macw(s, 3, cop(s.acc.u[3]) + cop(s.vf[7].u[3]) * cop(s.vf[3].u[2])); s.vf[3].u[0] = r0; s.vf[3].u[1] = r1; s.vf[3].u[2] = r2; s.vf[3].u[3] = r3; status(s); }  // 0030f048 vmaddz.xyzw vf3,vf7,vf3
    ;  // 0030f04c nop 
    I_SQC2(c, 1, 24, 0);  // 0030f050 sqc2 vf1,0x0(t8)
    I_SQC2(c, 2, 24, 16);  // 0030f054 sqc2 vf2,0x10(t8)
    I_SQC2(c, 3, 24, 32);  // 0030f058 sqc2 vf3,0x20(t8)
    I_SQC2(c, 4, 24, 48);  // 0030f05c sqc2 vf4,0x30(t8)
    I_ADDI(c, 24, 24, 64);  // 0030f060 addi t8,t8,0x40
    ;  // 0030f064 nop 
    I_LQC2(c, 1, 22, 16096);  // 0030f068 lqc2 vf1,0x3ee0(s6)
    I_LQ(c, 9, 22, 16208);  // 0030f06c lq t1,0x3f50(s6)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[18].u[0]) + cop(s.vf[1].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[18].u[1]) + cop(s.vf[1].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[18].u[2]) + cop(s.vf[1].u[2])); const uint32_t r3 = macw(s, 3, cop(s.vf[18].u[3]) + cop(s.vf[1].u[3])); s.vf[18].u[0] = r0; s.vf[18].u[1] = r1; s.vf[18].u[2] = r2; s.vf[18].u[3] = r3; status(s); }  // 0030f070 vadd.xyzw vf18,vf18,vf1
    I_ADDI(c, 18, 0, 2);  // 0030f074 addi s2,zero,0x2
    I_LUI(c, 19, 0x1400u);  // 0030f078 lui s3,0x1400
    I_ORI(c, 19, 19, 0xau);  // 0030f07c ori s3,s3,0xa
L_0030f080:;
    br = B_LEZ(c, 18);  // 0030f080 blez s2,0x0030f0a8 /0030f084 ori at,zero,0x8129
    I_ORI(c, 1, 0, 0x8129u);
    if (br) { goto L_0030f0a8; }
    I_SQ(c, 9, 29, 0);  // 0030f088 sq t1,0x0(sp)
    I_ADDI(c, 18, 18, -1);  // 0030f08c addi s2,s2,-0x1
    I_SQC2(c, 15, 29, 16);  // 0030f090 sqc2 vf15,0x10(sp)
    I_SQC2(c, 16, 29, 32);  // 0030f094 sqc2 vf16,0x20(sp)
    I_SQC2(c, 17, 29, 48);  // 0030f098 sqc2 vf17,0x30(sp)
    I_SQC2(c, 18, 29, 64);  // 0030f09c sqc2 vf18,0x40(sp)
    I_SH(c, 1, 29, 12);  // 0030f0a0 sh at,0xc(sp)
    I_ADDI(c, 29, 29, 80);  // 0030f0a4 addi sp,sp,0x50
L_0030f0a8:;
    I_LW(c, 1, 17, 8);  // 0030f0a8 lw at,0x8(s1)
    ;  // 0030f0ac nop 
    I_LW(c, 2, 17, 12);  // 0030f0b0 lw v0,0xc(s1)
    ;  // 0030f0b4 nop 
    I_SQ(c, 10, 29, 0);  // 0030f0b8 sq t2,0x0(sp)
    I_SLL(c, 1, 1, 4);  // 0030f0bc sll at,at,0x4
    I_SQ(c, 11, 29, 16);  // 0030f0c0 sq t3,0x10(sp)
    I_ANDI(c, 3, 2, 0xffu);  // 0030f0c4 andi v1,v0,0xff
    I_SQ(c, 12, 29, 32);  // 0030f0c8 sq t4,0x20(sp)
    I_ADDI(c, 6, 29, 48);  // 0030f0cc addi a2,sp,0x30
    I_OR(c, 1, 1, 3);  // 0030f0d0 or at,at,v1
    I_SRL(c, 3, 2, 24);  // 0030f0d4 srl v1,v0,0x18
    I_SW(c, 1, 24, 0);  // 0030f0d8 sw at,0x0(t8)
    I_SRL(c, 4, 2, 8);  // 0030f0dc srl a0,v0,0x8
    I_SW(c, 6, 24, 4);  // 0030f0e0 sw a2,0x4(t8)
    I_ANDI(c, 4, 4, 0xffu);  // 0030f0e4 andi a0,a0,0xff
    I_SB(c, 3, 29, 14);  // 0030f0e8 sb v1,0xe(sp)
    I_SRL(c, 5, 2, 16);  // 0030f0ec srl a1,v0,0x10
    I_SB(c, 3, 29, 30);  // 0030f0f0 sb v1,0x1e(sp)
    I_ANDI(c, 5, 5, 0xffu);  // 0030f0f4 andi a1,a1,0xff
    I_SB(c, 3, 29, 46);  // 0030f0f8 sb v1,0x2e(sp)
    ;  // 0030f0fc nop 
    I_SH(c, 4, 29, 0);  // 0030f100 sh a0,0x0(sp)
    I_SLL(c, 4, 4, 4);  // 0030f104 sll a0,a0,0x4
    I_SH(c, 5, 29, 16);  // 0030f108 sh a1,0x10(sp)
    ;  // 0030f10c nop 
    I_SH(c, 5, 29, 32);  // 0030f110 sh a1,0x20(sp)
    I_SLL(c, 5, 5, 4);  // 0030f114 sll a1,a1,0x4
    I_ADDI(c, 24, 24, 8);  // 0030f118 addi t8,t8,0x8
    I_ADD(c, 6, 6, 5);  // 0030f11c add a2,a2,a1
    I_SW(c, 6, 29, 4);  // 0030f120 sw a2,0x4(sp)
    I_ADD(c, 6, 6, 4);  // 0030f124 add a2,a2,a0
    I_SW(c, 6, 29, 20);  // 0030f128 sw a2,0x14(sp)
    I_ADD(c, 6, 6, 5);  // 0030f12c add a2,a2,a1
    I_SW(c, 6, 29, 36);  // 0030f130 sw a2,0x24(sp)
    I_ADD(c, 29, 6, 0);  // 0030f134 add sp,a2,zero
    I_LD(c, 2, 17, 0);  // 0030f138 ld v0,0x0(s1)
    I_ADDI(c, 17, 17, 16);  // 0030f13c addi s1,s1,0x10
    I_SQ(c, 13, 29, 0);  // 0030f140 sq t5,0x0(sp)
    I_ADDI(c, 29, 29, 16);  // 0030f144 addi sp,sp,0x10
    I_SW(c, 2, 29, -12);  // 0030f148 sw v0,-0xc(sp)
    I_DSRL32(c, 3, 2, 0);  // 0030f14c dsrl32 v1,v0,0x0
    I_SH(c, 3, 29, -16);  // 0030f150 sh v1,-0x10(sp)
    ;  // 0030f154 nop 
    I_SQ(c, 14, 29, 0);  // 0030f158 sq t6,0x0(sp)
    I_ADDI(c, 29, 29, 16);  // 0030f15c addi sp,sp,0x10
    br = B_NE(c, 17, 16);  // 0030f160 bne s1,s0,0x0030f080 /0030f164 sh s3,-0x4(sp)
    I_SH(c, 19, 29, -4);
    if (br) { goto L_0030f080; }
    I_SD(c, 0, 24, 0);  // 0030f168 sd zero,0x0(t8)
    I_LUI(c, 1, 0x1000u);  // 0030f16c lui at,0x1000
    I_ADDI(c, 24, 24, 16);  // 0030f170 addi t8,t8,0x10
    I_ORI(c, 1, 1, 0xd000u);  // 0030f174 ori at,at,0xd000
    ;  // 0030f178 j 0x0030e888 /0030f17c nop
    goto L_0030e888;
    goto L_0030f180;
L_0030f180:;
    I_ADDI(c, 7, 0, 15);  // 0030f180 addi a3,zero,0xf
    I_LUI(c, 3, 0x3a80u);  // 0030f184 lui v1,0x3a80
    I_ADDI(c, 2, 22, 1024);  // 0030f188 addi v0,s6,0x400
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[3]; s.vf[2].u[0] = static_cast<uint32_t>(g.lo); s.vf[2].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[2].u[2] = static_cast<uint32_t>(g.hi); s.vf[2].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030f18c qmtc2 v1,vf2
    I_MTSAB(c, 0, 0x4u);  // 0030f190 mtsab zero,0x4
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[1].u[0]) * cop(s.vf[2].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[1].u[1]) * cop(s.vf[2].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[1].u[2]) * cop(s.vf[2].u[0])); macclr(s, 3); s.vf[3].u[0] = r0; s.vf[3].u[1] = r1; s.vf[3].u[2] = r2; status(s); }  // 0030f194 vmulx.xyz vf3,vf1,vf2
    I_ADDI(c, 3, 22, 0);  // 0030f198 addi v1,s6,0x0
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = ftoi(s.vf[3].u[0], 1.0f); const uint32_t r1 = ftoi(s.vf[3].u[1], 1.0f); const uint32_t r2 = ftoi(s.vf[3].u[2], 1.0f); const uint32_t r3 = ftoi(s.vf[3].u[3], 1.0f); s.vf[4].u[0] = r0; s.vf[4].u[1] = r1; s.vf[4].u[2] = r2; s.vf[4].u[3] = r3; }  // 0030f19c vftoi0.xyzw vf4,vf3
    { const VUState& s = rc::vu0_xfer(false); c.gpr[5].lo = (static_cast<uint64_t>(s.vf[4].u[1]) << 32) | s.vf[4].u[0]; c.gpr[5].hi = (static_cast<uint64_t>(s.vf[4].u[3]) << 32) | s.vf[4].u[2]; }  // 0030f1a0 qmfc2 a1,vf4
    I_NOR(c, 7, 0, 7);  // 0030f1a4 nor a3,zero,a3
    I_PEXTLW(c, 6, 0, 5);  // 0030f1a8 pextlw a2,zero,a1
    ;  // 0030f1ac nop 
    I_DSRL32(c, 5, 5, 0);  // 0030f1b0 dsrl32 a1,a1,0x0
    I_AND(c, 6, 6, 7);  // 0030f1b4 and a2,a2,a3
    I_ADD(c, 3, 3, 6);  // 0030f1b8 add v1,v1,a2
    I_AND(c, 5, 5, 7);  // 0030f1bc and a1,a1,a3
    I_LQ(c, 3, 3, 0);  // 0030f1c0 lq v1,0x0(v1)
    I_ADD(c, 2, 2, 5);  // 0030f1c4 add v0,v0,a1
    I_LQ(c, 2, 2, 0);  // 0030f1c8 lq v0,0x0(v0)
    I_ADDI(c, 5, 22, 2048);  // 0030f1cc addi a1,s6,0x800
    I_PAND(c, 2, 2, 3);  // 0030f1d0 pand v0,v0,v1
    ;  // 0030f1d4 nop 
    I_PCPYUD(c, 6, 2, 0);  // 0030f1d8 pcpyud a2,v0,zero
    ;  // 0030f1dc nop 
    I_OR(c, 6, 6, 2);  // 0030f1e0 or a2,a2,v0
    I_ADDI(c, 3, 0, 4);  // 0030f1e4 addi v1,zero,0x4
    br = B_EQ(c, 6, 0);  // 0030f1e8 beq a2,zero,0x0030f300 /0030f1ec nop
    ;
    if (br) { goto L_0030f300; }
L_0030f1f0:;
    I_PEXTLW(c, 6, 0, 2);  // 0030f1f0 pextlw a2,zero,v0
    ;  // 0030f1f4 nop 
    br = B_EQ(c, 6, 0);  // 0030f1f8 beq a2,zero,0x0030f2f0 /0030f1fc addi v1,v1,-0x1
    I_ADDI(c, 3, 3, -1);
    if (br) { goto L_0030f2f0; }
    I_ADDI(c, 7, 0, 32);  // 0030f200 addi a3,zero,0x20
    ;  // 0030f204 nop 
L_0030f208:;
    I_ANDI(c, 8, 6, 0x1u);  // 0030f208 andi t0,a2,0x1
    ;  // 0030f20c nop 
    br = B_EQ(c, 8, 0);  // 0030f210 beq t0,zero,0x0030f2c8 /0030f214 nop
    ;
    if (br) { goto L_0030f2c8; }
    I_LD(c, 8, 5, 0);  // 0030f218 ld t0,0x0(a1)
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.vf[0].u[1]) + cop(s.vf[0].u[3])); macclr(s, 2); macclr(s, 3); s.vf[2].u[1] = r1; status(s); }  // 0030f21c vaddw.y vf2,vf0,vf0
    I_PEXTLH(c, 8, 0, 8);  // 0030f220 pextlh t0,zero,t0
    I_PSLLW(c, 8, 8, 6);  // 0030f224 psllw t0,t0,0x6
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[8]; s.vf[4].u[0] = static_cast<uint32_t>(g.lo); s.vf[4].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[4].u[2] = static_cast<uint32_t>(g.hi); s.vf[4].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030f228 qmtc2 t0,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[4].u[0])) * (1.0f / 4096.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[4].u[1])) * (1.0f / 4096.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[4].u[2])) * (1.0f / 4096.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[4].u[3])) * (1.0f / 4096.0f)); s.vf[4].u[0] = r0; s.vf[4].u[1] = r1; s.vf[4].u[2] = r2; s.vf[4].u[3] = r3; }  // 0030f22c vitof12.xyzw vf4,vf4
    rc::cop2(c, 0x4be403bcu);  // 0030f230 vdiv Q,vf0w,vf4w
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[4].u[0]) - cop(s.vf[3].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[4].u[1]) - cop(s.vf[3].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[4].u[2]) - cop(s.vf[3].u[2])); const uint32_t r3 = macw(s, 3, cop(s.vf[4].u[3]) - cop(s.vf[3].u[3])); s.vf[5].u[0] = r0; s.vf[5].u[1] = r1; s.vf[5].u[2] = r2; s.vf[5].u[3] = r3; status(s); }  // 0030f234 vsub.xyzw vf5,vf4,vf3
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[5].u[0]) * cop(s.vf[5].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[5].u[1]) * cop(s.vf[5].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[5].u[2]) * cop(s.vf[5].u[2])); macclr(s, 3); s.vf[5].u[0] = r0; s.vf[5].u[1] = r1; s.vf[5].u[2] = r2; status(s); }  // 0030f238 vmul.xyz vf5,vf5,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); macclr(s, 1); macclr(s, 2); const uint32_t r3 = macw(s, 3, cop(s.vf[4].u[3]) * cop(s.vf[4].u[3])); s.vf[6].u[3] = r3; status(s); }  // 0030f23c vmul.w vf6,vf4,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.vf[5].u[1]) + cop(s.vf[5].u[0])); macclr(s, 2); macclr(s, 3); s.acc.u[1] = r1; status(s); }  // 0030f240 vaddax.y ACC,vf5,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[2].u[1]) * cop(s.vf[5].u[2])); macclr(s, 2); macclr(s, 3); s.acc.u[1] = r1; status(s); }  // 0030f244 vmaddaz.y ACC,vf2,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) - cop(s.vf[2].u[1]) * cop(s.vf[6].u[3])); macclr(s, 2); macclr(s, 3); s.vf[5].u[1] = r1; status(s); }  // 0030f248 vmsubw.y vf5,vf2,vf6
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[0].u[1]) * cop(s.vf[0].u[0])); macclr(s, 2); macclr(s, 3); s.vf[6].u[1] = r1; status(s); }  // 0030f24c vmaddx.y vf6,vf0,vf0
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); macclr(s, 1); macclr(s, 2); const uint32_t r3 = macw(s, 3, cop(s.vf[0].u[3]) * copf(s.q)); s.vf[2].u[3] = r3; status(s); }  // 0030f250 vmulq.w vf2,vf0,Q
    ;  // 0030f254 nop 
    rc::vu0_sync();  // 0030f258 vnop 
    rc::vu0_sync();  // 0030f25c vnop 
    rc::cop2(c, 0x4a8603bdu);  // 0030f260 vsqrt Q,vf6y
    ;  // 0030f264 nop 
    { const VUState& s = rc::vu0_xfer(false); c.gpr[8].lo = (static_cast<uint64_t>(s.vf[5].u[1]) << 32) | s.vf[5].u[0]; c.gpr[8].hi = (static_cast<uint64_t>(s.vf[5].u[3]) << 32) | s.vf[5].u[2]; }  // 0030f268 qmfc2 t0,vf5
    ;  // 0030f26c nop 
    br = B_GTZ(c, 8);  // 0030f270 bgtz t0,0x0030f2c8 /0030f274 vsub.xyz vf5,vf3,vf4
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[3].u[0]) - cop(s.vf[4].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[3].u[1]) - cop(s.vf[4].u[1])); const uint32_t r2 = macw(s, 2, cop(s.vf[3].u[2]) - cop(s.vf[4].u[2])); macclr(s, 3); s.vf[5].u[0] = r0; s.vf[5].u[1] = r1; s.vf[5].u[2] = r2; status(s); }
    if (br) { goto L_0030f2c8; }
    I_LD(c, 8, 5, 8);  // 0030f278 ld t0,0x8(a1)
    ;  // 0030f27c nop 
    I_PEXTLH(c, 8, 0, 8);  // 0030f280 pextlh t0,zero,t0
    rc::cop2(c, 0x4a0003bfu);  // 0030f284 vwaitq 
    { VUState& s = rc::vu0_xfer(false); const u128 g = c.gpr[8]; s.vf[9].u[0] = static_cast<uint32_t>(g.lo); s.vf[9].u[1] = static_cast<uint32_t>(g.lo >> 32); s.vf[9].u[2] = static_cast<uint32_t>(g.hi); s.vf[9].u[3] = static_cast<uint32_t>(g.hi >> 32); }  // 0030f288 qmtc2 t0,vf9
    ;  // 0030f28c nop 
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); macclr(s, 1); macclr(s, 2); const uint32_t r3 = macw(s, 3, cop(s.vf[0].u[3]) * copf(s.q)); s.vf[5].u[3] = r3; status(s); }  // 0030f290 vmulq.w vf5,vf0,Q
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); macclr(s, 1); macclr(s, 2); const uint32_t r3 = macw(s, 3, cop(s.vf[2].u[3]) * copf(s.q)); s.vf[2].u[3] = r3; status(s); }  // 0030f294 vmulq.w vf2,vf2,Q
    rc::cop2(c, 0x4be503bcu);  // 0030f298 vdiv Q,vf0w,vf5w
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[9].u[0])) * (1.0f / 4096.0f)); const uint32_t r1 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[9].u[1])) * (1.0f / 4096.0f)); const uint32_t r2 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[9].u[2])) * (1.0f / 4096.0f)); const uint32_t r3 = u_of(static_cast<float>(static_cast<int32_t>(s.vf[9].u[3])) * (1.0f / 4096.0f)); s.vf[9].u[0] = r0; s.vf[9].u[1] = r1; s.vf[9].u[2] = r2; s.vf[9].u[3] = r3; }  // 0030f29c vitof12.xyzw vf9,vf9
    { VUState& s = rc::vu0_sync(); using namespace vun; macclr(s, 0); macclr(s, 1); macclr(s, 2); const uint32_t r3 = macw(s, 3, cop(s.vf[0].u[3]) - cop(s.vf[2].u[3])); s.vf[2].u[3] = r3; status(s); }  // 0030f2a0 vsub.w vf2,vf0,vf2
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[12].u[0]) * cop(s.vf[5].u[0])); const uint32_t r1 = macw(s, 1, cop(s.vf[12].u[1]) * cop(s.vf[5].u[0])); const uint32_t r2 = macw(s, 2, cop(s.vf[12].u[2]) * cop(s.vf[5].u[0])); macclr(s, 3); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; status(s); }  // 0030f2a4 vmulax.xyz ACC,vf12,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[13].u[0]) * cop(s.vf[5].u[1])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[13].u[1]) * cop(s.vf[5].u[1])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[13].u[2]) * cop(s.vf[5].u[1])); macclr(s, 3); s.acc.u[0] = r0; s.acc.u[1] = r1; s.acc.u[2] = r2; status(s); }  // 0030f2a8 vmadday.xyz ACC,vf13,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.acc.u[0]) + cop(s.vf[14].u[0]) * cop(s.vf[5].u[2])); const uint32_t r1 = macw(s, 1, cop(s.acc.u[1]) + cop(s.vf[14].u[1]) * cop(s.vf[5].u[2])); const uint32_t r2 = macw(s, 2, cop(s.acc.u[2]) + cop(s.vf[14].u[2]) * cop(s.vf[5].u[2])); macclr(s, 3); s.vf[5].u[0] = r0; s.vf[5].u[1] = r1; s.vf[5].u[2] = r2; status(s); }  // 0030f2ac vmaddz.xyz vf5,vf14,vf5
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[9].u[0]) * cop(s.vf[2].u[3])); const uint32_t r1 = macw(s, 1, cop(s.vf[9].u[1]) * cop(s.vf[2].u[3])); const uint32_t r2 = macw(s, 2, cop(s.vf[9].u[2]) * cop(s.vf[2].u[3])); macclr(s, 3); s.vf[9].u[0] = r0; s.vf[9].u[1] = r1; s.vf[9].u[2] = r2; status(s); }  // 0030f2b0 vmulw.xyz vf9,vf9,vf2
    I_SQC2(c, 9, 1, 0);  // 0030f2b4 sqc2 vf9,0x0(at)
    { VUState& s = rc::vu0_sync(); using namespace vun; const uint32_t r0 = macw(s, 0, cop(s.vf[5].u[0]) * copf(s.q)); const uint32_t r1 = macw(s, 1, cop(s.vf[5].u[1]) * copf(s.q)); const uint32_t r2 = macw(s, 2, cop(s.vf[5].u[2]) * copf(s.q)); macclr(s, 3); s.vf[5].u[0] = r0; s.vf[5].u[1] = r1; s.vf[5].u[2] = r2; status(s); }  // 0030f2b8 vmulq.xyz vf5,vf5,Q
    I_ADDI(c, 4, 4, 1);  // 0030f2bc addi a0,a0,0x1
    I_SQC2(c, 5, 1, 16);  // 0030f2c0 sqc2 vf5,0x10(at)
    I_ADDI(c, 1, 1, 32);  // 0030f2c4 addi at,at,0x20
L_0030f2c8:;
    I_ADDI(c, 7, 7, -1);  // 0030f2c8 addi a3,a3,-0x1
    I_SRL(c, 6, 6, 1);  // 0030f2cc srl a2,a2,0x1
    br = B_NE(c, 6, 0);  // 0030f2d0 bne a2,zero,0x0030f208 /0030f2d4 addi a1,a1,0x10
    I_ADDI(c, 5, 5, 16);
    if (br) { goto L_0030f208; }
    I_SLL(c, 7, 7, 4);  // 0030f2d8 sll a3,a3,0x4
    I_ADD(c, 5, 5, 7);  // 0030f2dc add a1,a1,a3
    br = B_NE(c, 3, 0);  // 0030f2e0 bne v1,zero,0x0030f1f0 /0030f2e4 qfsrv v0,v0,zero
    I_QFSRV(c, 2, 2, 0);
    if (br) { goto L_0030f1f0; }
    ;  // 0030f2e8 j 0x0030e5e0 /0030f2ec nop
    goto L_0030e5e0;
L_0030f2f0:;
    I_ADDI(c, 5, 5, 512);  // 0030f2f0 addi a1,a1,0x200
    ;  // 0030f2f4 nop 
    br = B_NE(c, 3, 0);  // 0030f2f8 bne v1,zero,0x0030f1f0 /0030f2fc qfsrv v0,v0,zero
    I_QFSRV(c, 2, 2, 0);
    if (br) { goto L_0030f1f0; }
L_0030f300:;
    ;  // 0030f300 j 0x0030e5e0 /0030f304 nop
    goto L_0030e5e0;
    // (not reached: the last block jumps back)

}

void moby_draw_loop_register() {
    register_copies([](const ImageTable& t) { return t.f.moby_draw_loop; }, moby_draw_loop, "moby_draw_loop");
}

}  // namespace rac2::game
