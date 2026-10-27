#include <runtime/mrp/world_state.h>

#include <runtime/gs/gs_emu.h>
#include <runtime/mrp/tfrag_mrp.h>
#include <runtime/mrp/tie_mrp.h>

#include <algorithm>
#include <cstring>

namespace rac2::mrp {

namespace {

uint64_t g_r[kWorldRegs];
// the GIF tag in progress (a tag and its data may come in separate transfers)
uint32_t g_left = 0, g_flg = 0, g_nreg = 0, g_reg = 0;
uint64_t g_regs = 0;

inline uint64_t r64(const uint8_t* p) {
    uint64_t v;
    std::memcpy(&v, p, 8);
    return v;
}
inline uint32_t bits(uint64_t v, int lo, int n) { return static_cast<uint32_t>((v >> lo) & ((1ull << n) - 1)); }

inline void put(uint32_t reg, uint64_t v) { g_r[reg & 0x7f] = v; }

// the drawing state at a kick (Gs::fill_state's): the PRIM in force, its context's registers
void state(gs::DrawState& s) {
    const uint64_t prim = bits(g_r[0x1a], 0, 1) ? g_r[0x00] : (g_r[0x1b] & ~7ull) | (g_r[0x00] & 7);
    const int ctx = bits(prim, 9, 1);
    s.prim = prim;
    s.tex0 = g_r[0x06 + ctx];
    s.clamp = g_r[0x08 + ctx];
    s.tex1 = g_r[0x14 + ctx];
    s.miptbp1 = g_r[0x34 + ctx];
    s.alpha = g_r[0x42 + ctx];
    s.test = g_r[0x47 + ctx];
    s.scissor = g_r[0x40 + ctx];
    s.fba = g_r[0x4a + ctx];
    s.frame = g_r[0x4c + ctx];
    s.zbuf = g_r[0x4e + ctx];
    s.texa = g_r[0x3b];
    s.colclamp = g_r[0x46];
    s.pabe = g_r[0x49];
    s.fogcol = g_r[0x3d];
    s.dthe = g_r[0x45];
    s.xyoffset = g_r[0x18 + ctx];
}

}  // namespace

bool world_state_follows(uint32_t r) {
    switch (r & 0x7f) {
    case 0x01: case 0x02: case 0x03: case 0x04: case 0x05: case 0x0a: case 0x0c: case 0x0d: return false;
    default: return true;
    }
}

void world_state_begin(const uint64_t* regs) {
    std::memcpy(g_r, regs, sizeof g_r);
    g_left = 0;
}

void world_state_gif(const uint8_t* p, uint32_t qwc) {
    for (uint32_t i = 0; i < qwc; ++i) {
        const uint8_t* q = p + i * 16;
        if (g_left == 0) {
            const uint64_t lo = r64(q);
            const uint32_t nloop = bits(lo, 0, 15);
            g_flg = bits(lo, 58, 2);
            g_nreg = bits(lo, 60, 4);
            if (g_nreg == 0) g_nreg = 16;
            g_regs = r64(q + 8);
            g_reg = 0;
            if (g_flg == 0 && bits(lo, 46, 1)) put(0x00, bits(lo, 47, 11));  // (PRE)
            g_left = g_flg == 0 ? nloop * g_nreg : g_flg == 1 ? nloop * g_nreg : nloop;
            continue;
        }
        if (g_flg == 0) {  // PACKED: PRIM, TEX0 / CLAMP and A+D write registers; the vertices' none the state reads
            const uint32_t d = bits(g_regs, static_cast<int>(4 * g_reg), 4);
            if (d == 0x0) put(0x00, r64(q) & 0x7ff);
            else if (d == 0xe) put(q[8], r64(q));
            else if ((d >= 0x6 && d <= 0x9) || d == 0xb) put(d, r64(q));  // (Gs::packed's default: the register's own layout)
            g_reg = (g_reg + 1) % g_nreg;
            --g_left;
        } else if (g_flg == 1) {  // REGLIST: two registers a quadword
            for (int h = 0; h < 2 && g_left != 0; ++h) {
                const uint32_t d = bits(g_regs, static_cast<int>(4 * g_reg), 4);
                if (d != 0xe && d != 0xf) put(d, r64(q + 8 * h));
                g_reg = (g_reg + 1) % g_nreg;
                --g_left;
            }
        } else {  // IMAGE: its quadwords
            const uint32_t run = std::min(g_left, qwc - i);
            g_left -= run;
            i += run - 1;
        }
    }
}

void world_state_group(const TieDraw* tie, const TfragDraw* tfrag, uint32_t group, gs::DrawState& st) {
    if (tie != nullptr) {  // (Gs::tie_draw's: the group's A+D writes, its strips' PRIM)
        const TiePlan& pl = tie->t->plan;
        const TieGroup& g = pl.groups[group];
        for (uint32_t k = g.ad_first; k < g.ad_first + g.ad_n; ++k) put(pl.ad[k].first, pl.ad[k].second);
        put(0x00, g.prim);
    } else if (tfrag != nullptr) {  // (Gs::tfrag_draw's: the texture switch's PRIM and five A+D quadwords, the strips' PRIM)
        const TfragLayout& l = tfrag->l;
        if (l.tex_pre) put(0x00, l.tex_prim);
        for (uint32_t k = 0; k < 5; ++k) {
            const uint8_t* q = reinterpret_cast<const uint8_t*>(&tfrag->r.image[(l.groups[group].tex + k) * 4]);
            put(q[8], r64(q));
        }
        put(0x00, l.strip_prim);
    }
    state(st);
}

const uint64_t* world_state_regs() { return g_r; }

}  // namespace rac2::mrp
