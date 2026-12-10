// The mobys' per-frame update (docs/native-update.md): the loop over the frame's visible mobys (rac1-native's moby_update_visible
// 0x264848), their queue by class (moby_visible_queue 0x250768), each one's animation step (moby_anim_advance 0x250480) and
// transform (moby_update_transform 0x250df8), rewritten from RC2's generated code with rac1-native's ports (ovl/moby_update.cpp,
// ovl/ovl_24_25.cpp) as the map. One port for every level's copy through the images' table (image_table.h).
//
// They leave EE memory as the originals do, the stack frames included, and the registers a caller can see: the saved ones, v0
// where a value is returned, a0 .. a2 for the animation step's and the transform's tail calls; not the temporaries their
// callers (compiled C, and the update loop) do not read (the whole runs' RAM, docs/native-update.md, the same byte for byte).
// VU0: the transform's registers are the original's (the angle program's rows, update_vu0.cpp, and the macro code after it,
// flags included); the queue's distance test leaves vf2..vf4 and ACC unwritten (its callers read none of VU0's registers).
#include "game/fpu.h"
#include "game/image_table.h"
#include "game/ovl/update.h"

#include <runtime/recomp/rc_ops.h>
#include <runtime/recomp/rc_oracle.h>
#include <runtime/vu/vu0.h>
#include <runtime/vu/vu_native.h>
#include <runtime/vu/vu_native_fast.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace rac2::game {

namespace {

using rc::Ctx;
using rc::rd;
using rc::wr;

constexpr uint32_t SPR = 0x70000000u;

int32_t lw(uint32_t a) { return rd<int32_t>(a); }
uint32_t lwu(uint32_t a) { return rd<uint32_t>(a); }
uint32_t lbu(uint32_t a) { return rd<uint8_t>(a); }
int32_t lb(uint32_t a) { return rd<int8_t>(a); }
uint32_t lhu(uint32_t a) { return rd<uint16_t>(a); }
float f_of(uint32_t u) { return vun::f_of(u); }
uint32_t u_of(float f) { return vun::u_of(f); }

// the ports a port calls straight (not through the dispatch) unless RAC2_GENERATED keeps the generated copies
bool generated_kept(const char* name) {
    const char* gen = std::getenv("RAC2_GENERATED");
    if (gen == nullptr) return false;
    const std::string list = std::string(",") + gen + ",";
    return list.find(std::string(",") + name + ",") != std::string::npos;
}
struct Direct {
    bool anim, transform, queue, grid_move;
};
const Direct& direct() {
    static const Direct d{!generated_kept("moby_anim_advance"), !generated_kept("moby_transform"), !generated_kept("moby_visible_queue"),
                          !generated_kept("moby_grid_move")};
    return d;
}

}  // namespace

void register_update_copies(uint32_t (*addr)(const ImageTable&), rc::Fn port, const char* name) {
    if (generated_kept(name)) {
        std::fprintf(stderr, "[port] %s: the generated copies (RAC2_GENERATED)\n", name);
        return;
    }
    int n = 0;
    const ImageTable* rows = image_tables(&n);
    std::vector<rc::Site> sites;
    for (int k = 0; k < n; ++k)
        if (addr(rows[k]) != 0) sites.push_back({rows[k].image, addr(rows[k])});  // (0: not in that image, the front end)
    rc::register_port_copies(sites, port, name, rc::Ret::None);
}

// The frame's visible mobys queued by class (rac1's moby_visible_queue): the scratchpad's class chains (0 .. 0x780, head and
// tail per class) and group marks (0xd00) cleared; every moby of the list (moby_list, 0x100 bytes each, to the state -1) with
// state >= 0, not hidden (+0x34 bit 1) and within its draw distance +0x30 of the camera (unless +0x31, or the distance 0xff)
// marks its group +0x21 and, without a group, is queued: appended to its class +0x22's chain (the tail's +0x28 links the next),
// its index noted at 0x800 when it has flag 0x1000. Then every moby of each marked group's list (moby_group_lists, halfword
// indices, the last with bit 15) with state >= 0 and not hidden. The noted indices become addresses at moby_queued_ids
// (0-terminated); the class chains are linked in class order. v0: the first moby (0 if none).
// orig: L1:0x00308290
void moby_visible_queue(Ctx& c) {
    const ImageTable& t = image_row("moby_visible_queue");
    const ImageTable::Globals& G = t.g;
    for (uint32_t a = SPR; a < SPR + 0x780; a += 4) wr<uint32_t>(a, 0);
    for (uint32_t a = SPR + 0x800; a < SPR + 0xc00; a += 4) wr<uint32_t>(a, 0);
    for (uint32_t a = SPR + 0xd00; a < SPR + 0xe00; a += 4) wr<uint32_t>(a, 0);
    // (VU0: the camera's position vf1, each moby's offset, its squares and the distance in ACC as the original's ops round them)
    const float cx = vun::cop(lwu(G.camera + 0x140)), cy = vun::cop(lwu(G.camera + 0x144)), cz = vun::cop(lwu(G.camera + 0x148));
    const uint32_t base = lwu(G.moby_list);
    uint32_t ids = SPR + 0x800;
    auto queue = [&](uint32_t m, uint32_t flags) {
        const uint32_t slot = SPR + lbu(m + 0x22) * 8;
        ids += (flags & 0x1000u) != 0 ? 2u : 0u;
        const uint32_t tail = lwu(slot + 4);
        wr<uint32_t>(slot + 4, m);
        wr<uint32_t>(tail == 0 ? slot : tail + 0x28, m);
    };
    vun::FlagRegs f;  // (the distance's flags: not kept, see the file's comment)
    auto vres = [&f](float v) { return vun::cop(vun::macw(f, 0, v)); };
    uint32_t idx = 0xffffffffu;
    for (uint32_t m = base;; m += 0x100) {
        ++idx;
        const int32_t state = lb(m + 0x20);
        if (state < 0) {
            if (state == -1) break;
            continue;
        }
        const uint32_t dist = lbu(m + 0x30);
        const uint32_t flags = lhu(m + 0x34);
        if ((flags & 2u) != 0) continue;
        if (lbu(m + 0x31) == 0 && dist != 0xff) {
            // vsub.xyz vf2 = pos - camera; vmul.xyz vf2 *= vf2; vmula.x ACC = d * d; vmsubax/ay ACC -= 1 * vf2.x / .y;
            // vmsubz.x vf2 = ACC - 1 * vf2.z: outside when its sign is set
            const float dx = vres(vun::cop(lwu(m + 0x10)) - cx), dy = vres(vun::cop(lwu(m + 0x14)) - cy), dz = vres(vun::cop(lwu(m + 0x18)) - cz);
            const float sx = vres(dx * dx), sy = vres(dy * dy), sz = vres(dz * dz);
            const float d = static_cast<float>(static_cast<int32_t>(dist));
            float acc = vres(d * d);
            acc = vres(acc - 1.0f * sx);
            acc = vres(acc - 1.0f * sy);
            const uint32_t out = vun::macw(f, 0, acc - 1.0f * sz);
            if ((out & 0x80000000u) != 0) continue;
        }
        const int32_t group = lb(m + 0x21);
        wr<uint8_t>(SPR + 0xd00 + static_cast<uint32_t>(group), 1);
        if (group >= 0) continue;
        wr<uint16_t>(ids, static_cast<uint16_t>(idx));
        queue(m, flags);
    }
    const uint32_t groups = lwu(G.moby_groups_n);
    for (uint32_t g = 0; g != groups; ++g) {
        if (lbu(SPR + 0xd00 + g) == 0) continue;
        uint32_t p = lwu(G.moby_group_lists + 4 * g);
        int32_t e = 0;
        while (e >= 0) {
            e = rd<int16_t>(p);
            p += 2;
            const uint32_t i = static_cast<uint32_t>(e) & 0x7fffu;
            wr<uint16_t>(ids, static_cast<uint16_t>(i));
            const uint32_t m = (i << 8) + base;
            const uint32_t flags = lhu(m + 0x34);
            if (lb(m + 0x20) < 0 || (flags & 2u) != 0) continue;
            queue(m, flags);
        }
    }
    uint32_t out = G.moby_queued_ids;
    for (uint32_t a = SPR + 0x800; a != ids; a += 2, out += 4) wr<uint32_t>(out, (lhu(a) << 8) + base);
    wr<uint32_t>(out, 0);
    uint32_t first = 0, last = 0;
    for (uint32_t slot = SPR; slot != SPR + 0x780; slot += 8) {
        const uint32_t head = lwu(slot);
        if (head == 0) continue;
        const uint32_t tail = lwu(slot + 4);
        if (first == 0) first = head;
        else wr<uint32_t>(last + 0x28, head);
        last = tail;
        wr<uint32_t>(tail + 0x28, 0);
    }
    c.set32(2, static_cast<int32_t>(first));
}

namespace {

// the EE FPU's operations as the generated code rounds them (rc_ops.h)
float fadd(float a, float b) { return rc::ps2d(rc::ps2in(a) + rc::ps2in(b)); }
float fsub(float a, float b) { return rc::ps2d(rc::ps2in(a) - rc::ps2in(b)); }
float fmul(float a, float b) { return rc::ps2d(rc::ps2in(a) * rc::ps2in(b)); }
float fdiv(float a, float b) { return fpu::div(a, b); }
int32_t cvt_w(float v) {
    if (v >= 2147483648.0f) return INT32_MAX;
    if (v <= -2147483648.0f) return INT32_MIN;
    return static_cast<int32_t>(v);
}
int64_t sx(uint32_t u) { return static_cast<int32_t>(u); }

}  // namespace

// A moby's animation step (hand-written; rac1's moby_anim_advance): its position in the frame +0x44 advanced by the speed +0x48
// times the rate +0x4c (just the rate while it blends to the animation +0x43); each whole frame steps the frames +0x40 / +0x41
// through the class's animation (+0x48 table) forwards or backwards (flags +0x60: 1 a new frame, 2 looped; the key frames'
// pointers +0x58 / +0x5c, the frame's rate +0x4c), then the sound events of the frames just played (sound_event_start), or the
// moby's sound refreshed (moby_sound_update, in its quarter of the frames when its sound word +0x6c says so); both are tail calls
// with the original's arguments (a0 .. a2). a0 the moby. The caller's f0 is subtracted from itself, as the original's first
// FPU op does (0 but for its exponent-255 values, which the EE's FPU takes as numbers).
// orig: L1:0x00307f98
void moby_anim_advance(Ctx& c) {
    const ImageTable& t = image_row("moby_anim_advance");
    const uint32_t m = c.r32(4);
    const uint64_t sr = rd<uint64_t>(m + 0x48);
    const uint32_t speed = static_cast<uint32_t>(sr), rate = static_cast<uint32_t>(sr >> 32);
    uint32_t t7 = 0;
    const uint32_t cls = lwu(m + 0x24);
    uint32_t cur = lbu(m + 0x42);
    const uint32_t next = lbu(m + 0x43);
    const float f0 = fsub(c.fpr[0], c.fpr[0]);
    uint32_t snd = lwu(m + 0x6c) & 0xffffffu;
    constexpr uint32_t kNone = 0xffff;
    // the end: the flags stored; the moby's sound refreshed unless its word's low half is 0xffff (its quarter of the frames only
    // when the word's second byte is 0xff)
    auto tail = [&] {
        wr<uint8_t>(m + 0x60, static_cast<uint8_t>(t7));
        if ((snd & 0xffffu) == kNone) return;
        if (((snd >> 8) & 0xffu) == 0xff && ((m >> 8) & 3u) != (lwu(t.g.anim_sound_frame) & 3u)) return;
        c.set32(4, static_cast<int32_t>(m));
        rc::call(c, t.f.moby_sound_update);
    };
    if (rate == 0) return tail();
    float f1 = f_of(lwu(m + 0x44));
    float f3 = f_of(rate);
    if (cur != next) f1 = fadd(f1, f3);
    else f1 = rc::ps2f(rc::ps2f(f0 + f1) + rc::ps2f(f_of(speed) * f3));  // (adda.s, madd.s)
    uint32_t t0 = lbu(m + 0x40), t1 = lbu(m + 0x41);
    if (speed == 0) return tail();
    const float old_pos = f_of(lwu(m + 0x44));
    const uint32_t old_frame = t0;
    const int64_t v0 = sx(u_of(f1));
    const uint32_t anim = lwu((next << 2) + cls + 0x48);  // (loaded on every way: the events read it too)
    int dir;  // 1: forward a frame, -1: backward, 0: within this one
    if (((0x3f808000 - v0) | (v0 - 0x3f7f0000)) > 0) {
        f1 = 1.0f;
        dir = 1;
    } else if (v0 - 0x3f800000 > 0) {
        dir = 1;
    } else if (v0 < 0) {
        dir = -1;
    } else {
        dir = 0;
    }
    if (dir == 0) {
        wr<uint32_t>(m + 0x44, u_of(f1));
        if (snd == kNone) return (void)wr<uint8_t>(m + 0x60, static_cast<uint8_t>(t7));
    } else {
        if (dir > 0) {
            do {
                f1 = fsub(f1, 1.0f);
                t0 = t1;
                t1 = t1 + 1;
                const uint32_t a1 = lwu(m + 0x5c);
                if (cur != next) {
                    wr<uint8_t>(m + 0x6e, static_cast<uint8_t>(lbu(anim + 0x12)));
                    cur = next;
                    snd = kNone;
                }
                f1 = fdiv(f1, f3);
                t7 |= 1;
                const uint32_t a0 = lwu(anim + 0x18);
                uint32_t a2 = lwu(anim + (t1 << 2) + 0x1c);
                f3 = f_of(a0);
                if (static_cast<int32_t>(lbu(anim + 0x10) - t1) <= 0) {
                    t1 = 0;
                    t7 |= 2;
                    a2 = lwu(anim + 0x1c);
                }
                if (a0 == 0) f3 = f_of(lwu(a1));
                f1 = fmul(f1, f3);
                wr<uint8_t>(m + 0x42, static_cast<uint8_t>(cur));
                wr<uint8_t>(m + 0x40, static_cast<uint8_t>(t0));
                wr<uint8_t>(m + 0x41, static_cast<uint8_t>(t1));
                wr<uint32_t>(m + 0x58, a1);
                wr<uint32_t>(m + 0x5c, a2);
                wr<uint32_t>(m + 0x4c, u_of(f3));
                wr<uint32_t>(m + 0x44, u_of(f1));
            } while (sx(u_of(f1)) - 0x3f800000 > 0);
        } else {
            do {
                f1 = fdiv(f1, f3);
                t1 = t0;
                t0 = t0 - 1;
                const uint32_t a2 = lwu(m + 0x58);
                t7 |= 1;
                const uint32_t a0 = lwu(anim + 0x18);
                if (static_cast<int32_t>(t0) < 0) {
                    t0 = lbu(anim + 0x10) - 1;
                    t7 |= 2;
                }
                const uint32_t a1 = lwu(anim + (t0 << 2) + 0x1c);
                f3 = f_of(a0);
                if (a0 == 0) f3 = f_of(lwu(a1));
                f1 = fmul(f1, f3);
                wr<uint32_t>(m + 0x58, a1);
                wr<uint8_t>(m + 0x40, static_cast<uint8_t>(t0));
                wr<uint8_t>(m + 0x41, static_cast<uint8_t>(t1));
                f1 = fadd(f1, 1.0f);
                wr<uint32_t>(m + 0x5c, a2);
                wr<uint32_t>(m + 0x4c, u_of(f3));
                wr<uint32_t>(m + 0x44, u_of(f1));
            } while (sx(u_of(f1)) < 0);
        }
        wr<uint8_t>(m + 0x60, static_cast<uint8_t>(t7));
        if (snd == kNone) return;
    }
    // the sound events of the frames just played: (u16 sound, u16 time in 1/16 frames) after the frame table, snd >> 16 of them;
    // the first whose time is in (before, now] starts
    wr<uint8_t>(m + 0x60, static_cast<uint8_t>(t7));
    if (cur != next) return tail();
    int32_t n = static_cast<int32_t>(snd) >> 16;
    if (n <= 0) return tail();
    const int32_t now = static_cast<int32_t>((t0 << 4) + static_cast<uint32_t>(cvt_w(fmul(f1, 16.0f))));
    int32_t before = static_cast<int32_t>((old_frame << 4) + static_cast<uint32_t>(cvt_w(fmul(old_pos, 16.0f))));
    uint32_t ev = (lbu(anim + 0x10) << 2) + anim;
    if (now - before <= 0) return tail();
    int32_t tm = static_cast<int32_t>(lhu(ev + 0x1e));
    before += 1;
    for (;;) {
        if (n <= 0) return tail();
        --n;
        const bool outside = ((now - tm) | (tm - before)) < 0;
        ev += 4;
        if (!outside) break;
        tm = static_cast<int32_t>(lhu(ev + 0x1e));
    }
    c.set32(4, static_cast<int32_t>(lhu(ev + 0x18)));
    c.set32(5, 0);
    c.set32(6, static_cast<int32_t>(m));
    rc::call(c, t.f.sound_event_start);
}

// The transform's common part (0x308f20 in level 7 onwards: the rotation rows vf20..vf22 made or kept, v1 the scale, a0 / a1
// the animations +0x42 / +0x43, a3 the mirror flag 0x8000): the root offset of the animation (blended while two blend, the
// captured pose's while blending from one, else +0x80, cached from the class's when the animation changed), the rows stored at
// +0xc0 (row 1 mirrored), the position +0 = rows * (offset * scale) + pos +0x10 * 1024, the frame counter +0xac, then, for a moby
// in the grid (+0x98), its cell rectangle (by its radius, the offset's w) filed again when it changed (moby_grid_move).
namespace {

void transform_rest(Ctx& c, const ImageTable& t, uint32_t m, uint32_t cls, uint32_t a0, uint32_t a1, uint32_t a3) {
    using namespace vun;
    VUState& s = vu0::global().st;
    const uint32_t a2 = lbu(m + 0x61);
    // qmtc2 v1, vf8 (the whole register: its upper half too)
    s.vf[8].u[0] = static_cast<uint32_t>(c.gpr[3].lo);
    s.vf[8].u[1] = static_cast<uint32_t>(c.gpr[3].lo >> 32);
    s.vf[8].u[2] = static_cast<uint32_t>(c.gpr[3].hi);
    s.vf[8].u[3] = static_cast<uint32_t>(c.gpr[3].hi >> 32);
    if (a0 != a1) {
        // two animations blending (+0x44 of the way): vf18 = from + (to - from) t, as ACC = to * t + from, then - from * t; from the
        // captured pose's root (anim_slot_roots, slot +0x40) while blending from one (+0x42 = 0xff)
        const uint32_t from = a0 == 0xff ? (lbu(m + 0x40) << 4) + t.g.anim_slot_roots : lwu((a0 << 2) + cls + 0x48);
        const uint32_t to = lwu((a1 << 2) + cls + 0x48);
        const uint32_t tw = lwu(m + 0x44);
        for (int l = 0; l < 4; ++l) s.vf[18].u[l] = lwu((from & ~15u) + 4u * l);
        for (int l = 0; l < 4; ++l) s.vf[19].u[l] = lwu((to & ~15u) + 4u * l);
        s.vf[17].u[0] = tw;  // (qmtc2 a0, vf17: the register lw sign-extended, its upper half as it was)
        s.vf[17].u[1] = static_cast<uint32_t>(static_cast<int32_t>(tw) >> 31);
        s.vf[17].u[2] = static_cast<uint32_t>(c.gpr[4].hi);
        s.vf[17].u[3] = static_cast<uint32_t>(c.gpr[4].hi >> 32);
        const I4 tb = cop4(VUN_BC(ld4(s.vf[17]), 0));
        I4 acc = fin_flags<15>(s, vmul(cop4(ld4(s.vf[19])), tb));
        acc = fin_flags<15>(s, vadd(cop4(acc), vmul(cop4(ld4(s.vf[18])), cop4(VUN_BC(ld4(s.vf[0]), 3)))));
        st4(s.acc, acc);
        st4(s.vf[18], fin_flags<15>(s, vsub(cop4(acc), vmul(cop4(ld4(s.vf[18])), tb))));
    } else if (a0 != a2) {
        // the animation changed: its root offset cached at +0x80 (+0x61 the animation it is of)
        wr<uint8_t>(m + 0x61, static_cast<uint8_t>(a0));
        const uint32_t root = lwu((a0 << 2) + cls + 0x48);
        for (int l = 0; l < 4; ++l) s.vf[18].u[l] = lwu((root & ~15u) + 4u * l);
        for (int l = 0; l < 4; ++l) wr<uint32_t>(m + 0x80 + 4u * l, s.vf[18].u[l]);
    } else {
        for (int l = 0; l < 4; ++l) s.vf[18].u[l] = lwu(m + 0x80 + 4u * l);
    }
    if (a3 != 0) st4m<7>(s.vf[21], fin_flags<7>(s, vsub(cop4(ld4(s.vf[0])), cop4(ld4(s.vf[21])))));
    for (int r = 0; r < 3; ++r)
        for (int l = 0; l < 4; ++l) wr<uint32_t>(m + 0xc0 + 0x10u * r + 4u * l, s.vf[20 + r].u[l]);
    st4(s.vf[5], fin_flags<15>(s, vmul(cop4(ld4(s.vf[18])), cop4(VUN_BC(ld4(s.vf[8]), 0)))));
    for (int l = 0; l < 4; ++l) s.vf[7].u[l] = lwu(m + 0x10 + 4u * l);
    // lui at, 0x4480 (at's upper half: qmfc2.I at, vf20's); qmtc2 at, vf6
    s.vf[6].u[0] = 0x44800000u;
    s.vf[6].u[1] = 0;
    s.vf[6].u[2] = s.vf[20].u[2];
    s.vf[6].u[3] = s.vf[20].u[3];
    st4m<7>(s.vf[7], fin_flags<7>(s, vmul(cop4(ld4(s.vf[7])), cop4(VUN_BC(ld4(s.vf[6]), 0)))));
    s.vf[6].u[3] = ftoi(s.vf[5].u[3], 1.0f);
    const I4 v5 = ld4(s.vf[5]);
    I4 acc = fin_flags<7>(s, vmul(cop4(ld4(s.vf[20])), cop4(VUN_BC(v5, 0))));
    st4m<7>(s.acc, acc);
    acc = fin_flags<7>(s, vadd(cop4(ld4(s.acc)), vmul(cop4(ld4(s.vf[21])), cop4(VUN_BC(v5, 1)))));
    st4m<7>(s.acc, acc);
    acc = fin_flags<7>(s, vadd(cop4(ld4(s.acc)), vmul(cop4(ld4(s.vf[22])), cop4(VUN_BC(v5, 2)))));
    st4m<7>(s.acc, acc);
    st4m<7>(s.vf[5], fin_flags<7>(s, vadd(cop4(ld4(s.acc)), vmul(cop4(ld4(s.vf[7])), cop4(VUN_BC(ld4(s.vf[0]), 3))))));
    const uint32_t count = lhu(m + 0xac);
    for (int l = 0; l < 3; ++l) s.vf[6].u[l] = ftoi(s.vf[5].u[l], 1.0f);
    const int32_t grid = lw(m + 0x98);
    for (int l = 0; l < 4; ++l) wr<uint32_t>(m + 4u * l, s.vf[5].u[l]);
    wr<uint16_t>(m + 0xac, static_cast<uint16_t>(count + 1));
    if (grid == 0) return;
    // the cell rectangle (x - r, y - r, x + r, y + r) >> 14 (vf6's integers: the position, the offset's w the radius), a byte each,
    // as the original's pextuw / paddw / psubw / psraw / ppach / ppacb pack it; moby_grid_move takes it in a1, the moby in a0
    const int32_t x = static_cast<int32_t>(s.vf[6].u[0]), y = static_cast<int32_t>(s.vf[6].u[1]);
    const int32_t r = static_cast<int32_t>(s.vf[6].u[3]);
    auto cell = [](int32_t v) { return static_cast<uint32_t>(v >> 14) & 0xffu; };
    const uint32_t rect = cell(static_cast<int32_t>(static_cast<uint32_t>(x) - static_cast<uint32_t>(r))) |
                          cell(static_cast<int32_t>(static_cast<uint32_t>(y) - static_cast<uint32_t>(r))) << 8 |
                          cell(static_cast<int32_t>(static_cast<uint32_t>(x) + static_cast<uint32_t>(r))) << 16 |
                          cell(static_cast<int32_t>(static_cast<uint32_t>(y) + static_cast<uint32_t>(r))) << 24;
    if (static_cast<uint64_t>(rect) == static_cast<uint64_t>(static_cast<int64_t>(lw(m + 0xa4)))) return;
    if ((rect & 0xc0c0u) != 0) return;
    c.gpr[5] = u128{rect, 0};
    c.set32(4, static_cast<int32_t>(m));
    if (direct().grid_move) moby_grid_move(c);
    else rc::call(c, t.f.moby_grid_move);
}

}  // namespace

// A moby's transform (hand-written; rac1's moby_update_transform): its rotation rows from its Euler angles +0xf0 (VU0's angle
// program, update_vu0.cpp; kept as they are with flag 0x100), then transform_rest. a0 the moby; a moby with state < 0 is left.
// orig: L1:0x00308938
void moby_transform(Ctx& c) {
    const ImageTable& t = image_row("moby_transform");
    const uint32_t m = c.r32(4);
    const int32_t state = lb(m + 0x20);
    const uint32_t flags = lhu(m + 0x34);
    if (state < 0) return;
    const uint32_t cls = lwu(m + 0x24);
    uint32_t a3 = flags & 0x8000u;
    const uint32_t a0 = lbu(m + 0x42), a1 = lbu(m + 0x43);
    c.set32(3, lw(m + 0x2c));  // (v1: the scale, qmtc2'd whole into vf8)
    VUState& s = vu0::global().st;
    if (vu0::running()) vu0::drain();
    if ((flags & 0x100u) != 0) {
        for (int r = 0; r < 3; ++r)
            for (int l = 0; l < 4; ++l) s.vf[20 + r].u[l] = lwu(m + 0xc0 + 0x10u * r + 4u * l);
        s.vf[23] = s.vf[0];
        a3 = 0;
    } else {
        for (int l = 0; l < 4; ++l) s.vf[1].u[l] = lwu(m + 0xf0 + 4u * l);
        vu0_run_angles(0x1a3);
    }
    transform_rest(c, t, m, cls, a0, a1, a3);
}

// The same with its rotation rows kept (+0xc0 .. +0xe0, VU0's vf23 = vf0), for a moby whose rows its update set.
// orig: L1:0x00308ad8
void moby_transform_kept(Ctx& c) {
    const ImageTable& t = image_row("moby_transform_kept");
    const uint32_t m = c.r32(4);
    const int32_t state = lb(m + 0x20);
    const uint32_t flags = lhu(m + 0x34);
    if (state < 0) return;
    const uint32_t cls = lwu(m + 0x24);
    const uint32_t a3 = flags & 0x8000u;
    const uint32_t a0 = lbu(m + 0x42), a1 = lbu(m + 0x43);
    c.set32(3, lw(m + 0x2c));  // (v1: the scale, qmtc2'd whole into vf8)
    c.set32(7, static_cast<int32_t>(a3));
    VUState& s = vu0::global().st;
    if (vu0::running()) vu0::drain();
    for (int r = 0; r < 3; ++r)
        for (int l = 0; l < 4; ++l) s.vf[20 + r].u[l] = lwu(m + 0xc0 + 0x10u * r + 4u * l);
    s.vf[23] = s.vf[0];
    transform_rest(c, t, m, cls, a0, a1, a3);
}

// The update of the frame's visible mobys (rac1's moby_update_visible): the queue (moby_visible_queue, its head kept at
// moby_first), then per moby in its order (+0x28) with state >= 0: the animation step unless flag 0x40, the class's update
// function +0x64 if any, the transform unless flag 4.
// orig: L1:0x00322828
void moby_updates(Ctx& c) {
    const ImageTable& t = image_row("moby_updates");
    const uint32_t F = t.f.moby_updates;
    const Direct& d = direct();
    // its frame: s0 and ra saved at sp + 0 / + 8
    const uint32_t sp = c.r32(29) - 0x10u;
    c.set32(29, static_cast<int32_t>(sp));
    wr<uint64_t>(sp, c.gpr[16].lo);
    wr<uint64_t>(sp + 8, c.gpr[31].lo);
    c.set32(31, static_cast<int32_t>(F + 0x14));
    if (d.queue) moby_visible_queue(c);
    else rc::call(c, t.f.moby_visible_queue);
    uint32_t m = c.r32(2);
    c.set32(16, static_cast<int32_t>(m));
    wr<uint32_t>(t.g.moby_first, m);
    while (m != 0) {
        int32_t v0 = lb(m + 0x20);
        c.set32(2, v0);
        if (v0 < 0) {
            m = lwu(m + 0x28);
            c.set32(16, static_cast<int32_t>(m));
            continue;
        }
        c.set32(2, static_cast<int32_t>(lhu(m + 0x34) & 0x40u));
        if ((lhu(m + 0x34) & 0x40u) == 0) {
            c.set32(4, static_cast<int32_t>(m));
            c.set32(31, static_cast<int32_t>(F + 0x48));
            if (d.anim) moby_anim_advance(c);
            else rc::call(c, t.f.moby_anim_advance);
        }
        const uint32_t fn = lwu(m + 0x64);
        c.set32(3, static_cast<int32_t>(fn));
        if (fn != 0) {
            c.set32(4, static_cast<int32_t>(m));
            c.set32(31, static_cast<int32_t>(F + 0x60));
            rc::call(c, fn);
        }
        v0 = static_cast<int32_t>(lhu(m + 0x34) & 4u);
        c.set32(2, v0);
        if (v0 == 0) {
            c.set32(4, static_cast<int32_t>(m));
            c.set32(31, static_cast<int32_t>(F + 0x78));
            if (d.transform) moby_transform(c);
            else rc::call(c, t.f.moby_transform);
        }
        m = lwu(m + 0x28);
        c.set32(16, static_cast<int32_t>(m));
    }
    c.gpr[16].lo = rd<uint64_t>(sp);
    c.gpr[31].lo = rd<uint64_t>(sp + 8);
    c.set32(29, static_cast<int32_t>(sp + 0x10));
}

void update_mobys_register() {
    register_update_copies([](const ImageTable& t) { return t.f.moby_updates; }, moby_updates, "moby_updates");
    register_update_copies([](const ImageTable& t) { return t.f.moby_visible_queue; }, moby_visible_queue, "moby_visible_queue");
    register_update_copies([](const ImageTable& t) { return t.f.moby_anim_advance; }, moby_anim_advance, "moby_anim_advance");
    register_update_copies([](const ImageTable& t) { return t.f.moby_transform; }, moby_transform, "moby_transform");
    register_update_copies([](const ImageTable& t) { return t.f.moby_transform_kept; }, moby_transform_kept, "moby_transform_kept");
}

void update_register() {
    update_vu0_register();
    update_mobys_register();
    update_pose_register();
    register_update_copies([](const ImageTable& t) { return t.f.moby_pose_masked; }, moby_pose_masked, "moby_pose_masked");
}

}  // namespace rac2::game
