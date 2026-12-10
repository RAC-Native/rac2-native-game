// The moby pass's frame (rac1-native's moby_pass 0x250038, ovl/moby_pass.cpp; its start, end and moby_draw_list): every
// image's copy replaced by one port through the images' table (image_table.h). The draw loop itself (L1 0x30db30, rac1's
// moby_draw_loop 0x2559c0) is still the generated one: docs/image-table.md.
//
// RC2's differences from rac1's: no render-enables test around the draw loop; no chain slot reserved for the textures'
// upload at the start (rac1's 0x15ffcc); no sub-mesh colour fill at the end (rac1's 0x255870).
// As render_frame.cpp: the original's stack frame, the saved registers it leaves for its callees and their return
// addresses are kept, so that EE memory is the generated function's byte for byte.
#include "game/image_table.h"
#include "game/ovl/moby_draw.h"
#include "game/ports.h"

#include <runtime/recomp/rc_kernel.h>

#include <cstdio>

namespace rac2::game {

using rc::rd;
using rc::wr;

namespace {

struct Fn {
    Ctx& c;
    uint32_t start;
    void call(uint32_t ret, uint32_t fn) const {
        c.set32(31, static_cast<int32_t>(start + ret));
        rc::call(c, fn);
    }
    void set(int r, uint32_t v) const { c.set32(r, static_cast<int32_t>(v)); }
};

// a frame of `size` bytes with $ra at `ra_at` (and the saved registers the caller gives): its words written as the
// original's prologue writes them, put back by leave()
struct Frame {
    Ctx& c;
    uint32_t sp;
    uint64_t ra;
    Frame(Ctx& c_, uint32_t size, uint32_t ra_at) : c(c_), sp(c_.r32(29) - size), ra(c_.gpr[31].lo) {
        c.set32(29, static_cast<int32_t>(sp));
        wr<uint64_t>(sp + ra_at, ra);
    }
    void leave(uint32_t size) {
        c.gpr[31].lo = ra;
        c.set32(29, static_cast<int32_t>(sp + size));
    }
};

// (host) the packet buffer's room after the frame's texture uploads (the last of the moby pass's packets): a line on stderr,
// at most one every 10 s, when the cursor came within 16 KB of the buffer's end or past it -- the level of detail's room
// budget (moby_lod.cpp) should keep it far from both; past the end the moby work buffer is overwritten (level 17's stall).
// One load and a compare a frame.
void packet_room_check(const ImageTable::Globals& g) {
    const uint32_t cur = rd<uint32_t>(g.packet_cursor), end = rd<uint32_t>(g.packet_end);
    if (cur + 0x4000u <= end) return;
    static uint64_t next = 0, count = 0;
    ++count;
    const uint64_t v = rc::kernel_vsyncs();
    if (v < next) return;
    next = v + 600;
    uint32_t start = 0, scaled = 0;
    moby_lod_last_pass(start, scaled);
    std::fprintf(stderr, "[moby-pass] vsync %llu: the packet buffer %s its end (cursor 0x%08x, end 0x%08x; %llu frames so far), level of detail %d; the moby pass from 0x%08x, %u bytes of scaled mobys\n",
                 static_cast<unsigned long long>(v), cur > end ? "PAST" : "within 16 KB of", cur, end, static_cast<unsigned long long>(count), lod(), start, scaled);
}

}  // namespace

// The moby VU1 programs loaded, the VU0 micro programs sent, the packet cursor's limit put 64 KB below the buffer's end
// and the pass's chain started.
// orig: L1:0x003079f0 (L22 0x317190, front 0x2a0250: every image's copy, image_table.h)
void moby_pass_start(Ctx& c) {
    const ImageTable& t = image_row("moby_pass_start");
    const ImageTable::Globals& g = t.g;
    const Fn f{c, t.f.moby_pass_start};
    moby_scene_begin_frame();  // (host: the moby scene's frame is the pass's, moby_draw.h)
    Frame fr(c, 0x10, 0x0);
    f.set(4, g.moby_vu1);
    f.set(5, rd<uint16_t>(g.moby_vu1_size));
    f.call(0x1c, t.f.packet_ref);
    wr<uint32_t>(g.vu1_program, 6);
    f.set(2, 6);
    f.set(4, g.vu0_chain);
    f.call(0x34, t.f.vif0_send);
    f.set(4, 0x47);
    f.set(5, 0x5360b);
    f.call(0x44, t.f.gs_write);
    const uint32_t cur = rd<uint32_t>(g.packet_cursor);
    const uint32_t limit = rd<uint32_t>(g.packet_end) + 0xffff0000u;
    const uint32_t word = rd<uint32_t>(g.tex_base_start), out = rd<uint32_t>(g.moby_records);
    wr<uint32_t>(g.moby_chain, cur);
    wr<uint32_t>(g.tex_base, word);
    wr<uint32_t>(g.packet_cursor, cur + 0x10);
    wr<uint32_t>(g.packet_limit, limit);
    wr<uint32_t>(g.moby_out, out);
    wr<uint32_t>(g.moby_shadows_on, 0);
    // (the registers as the original leaves them)
    f.set(2, cur + 0x10), f.set(3, limit), f.set(4, 0xffff0000u), f.set(5, word), f.set(6, out), f.set(1, (g.moby_shadows_on + 0x8000u) & 0xffff0000u);
    fr.leave(0x10);
}

// The textures' chain, the joints, then the shadows when a moby asked for them.
// orig: L1:0x00307b20 (L22 0x3172c0, front 0x2a0380)
void moby_pass_end(Ctx& c) {
    const ImageTable& t = image_row("moby_pass_end");
    const Fn f{c, t.f.moby_pass_end};
    Frame fr(c, 0x10, 0x0);
    f.call(0x10, t.f.moby_textures_chain);
    packet_room_check(t.g);  // (host)
    f.call(0x18, t.f.moby_joints);
    const uint32_t on = rd<uint32_t>(t.g.moby_shadows_on);
    f.set(2, on);
    if (on != 0) f.call(0x30, t.f.moby_shadows);
    fr.leave(0x10);
}

// The pass: started, the scratchpad's group depths filled, the draw list drawn into the records, a message when the
// packets passed their limit, ended.
// orig: L1:0x00307b60 (L22 0x317300, front 0x2a03c0)
void moby_pass(Ctx& c) {
    const ImageTable& t = image_row("moby_pass");
    const ImageTable::Globals& g = t.g;
    const Fn f{c, t.f.moby_pass};
    Frame fr(c, 0x10, 0x0);
    f.call(0x10, t.f.moby_pass_start);
    f.call(0x18, t.f.spr_moby_fill);
    f.set(4, rd<uint32_t>(g.moby_list));
    f.set(5, rd<uint32_t>(g.moby_out));
    f.set(6, 0xffffffffu);
    f.set(7, 1);
    f.call(0x34, t.f.moby_draw_loop);
    const uint32_t cur = rd<uint32_t>(g.packet_cursor), limit = rd<uint32_t>(g.packet_limit);
    wr<uint32_t>(g.moby_out, c.r32(2));
    f.set(4, cur);
    f.set(3, static_cast<int32_t>(limit) < static_cast<int32_t>(cur) ? 1 : 0);
    if (static_cast<int32_t>(limit) < static_cast<int32_t>(cur)) {
        f.set(4, g.moby_overflow);
        f.call(0x5c, t.f.debug_printf);
    }
    f.call(0x64, t.f.moby_pass_end);
    fr.leave(0x10);
}

// A list of mobys (a0) drawn outside the pass (the mode-2 path, a level's own code): the scratchpad's moby state
// loaded, the draw loop with a1 as its third argument and no shadows' pass, the state saved.
// orig: L1:0x00307aa0 (L22 0x317240, front 0x2a0300)
void moby_draw_list(Ctx& c) {
    const ImageTable& t = image_row("moby_draw_list");
    const ImageTable::Globals& g = t.g;
    const Fn f{c, t.f.moby_draw_list};
    const uint64_t list = c.gpr[4].lo, arg = c.gpr[5].lo;
    const uint64_t s0 = c.gpr[16].lo, s1 = c.gpr[17].lo;
    Frame fr(c, 0x20, 0x10);
    wr<uint64_t>(fr.sp + 0x0, s0);
    wr<uint64_t>(fr.sp + 0x8, s1);
    c.gpr[16].lo = arg;
    c.gpr[17].lo = list;
    f.set(4, 0x47);
    f.set(5, 0x5360b);
    f.call(0x28, t.f.gs_write);
    f.set(4, 0);
    f.call(0x30, t.f.flush_cache);
    f.call(0x38, t.f.spr_moby_load);
    c.gpr[4].lo = list;
    f.set(5, rd<uint32_t>(g.moby_out));
    c.gpr[6].lo = arg;
    f.set(7, 0);
    f.call(0x50, t.f.moby_draw_loop);
    wr<uint32_t>(g.moby_out, c.r32(2));
    f.call(0x58, t.f.spr_moby_save);
    const uint32_t out = rd<uint32_t>(g.moby_out) - 0x10u;
    wr<uint32_t>(g.moby_out, out);
    f.set(2, out);
    f.set(1, (g.moby_out + 0x8000u) & 0xffff0000u);
    c.gpr[16].lo = s0;
    c.gpr[17].lo = s1;
    fr.leave(0x20);
}

void moby_pass_register() {
    register_copies([](const ImageTable& t) { return t.f.moby_pass; }, moby_pass, "moby_pass");
    register_copies([](const ImageTable& t) { return t.f.moby_pass_start; }, moby_pass_start, "moby_pass_start");
    register_copies([](const ImageTable& t) { return t.f.moby_pass_end; }, moby_pass_end, "moby_pass_end");
    register_copies([](const ImageTable& t) { return t.f.moby_draw_list; }, moby_draw_list, "moby_draw_list");
}

}  // namespace rac2::game
