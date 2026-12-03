// See gs_emu.h. The local memory layouts (page / block / column tables) are the GS's, as in the
// GS User's Manual ch. 8 (the tables as OpenGOAL's common/texture/texture_conversion.h has them:
// Copyright (c) the OpenGOAL team, ISC license, third_party/989snd/LICENSE).
#include <runtime/vu/vu1.h>
#include <runtime/gs/gs_emu.h>
#include <runtime/mrp/tfrag_mrp.h>
#include <runtime/mrp/fx_native.h>
#include <runtime/mrp/sky_native.h>
#include <runtime/mrp/tie_mrp.h>

#include <runtime/kernel/ee_memory.h>

#if defined(__aarch64__) || defined(__arm64__)
#include <sse2neon.h>
#else
#include <emmintrin.h>
#include <tmmintrin.h>
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <exception>
#include <mutex>
#include <thread>
#include <cmath>
#include <cstring>
#include <chrono>
#include <cstdio>
#include <cstdlib>

namespace rac2::gs {

namespace {
constexpr uint32_t VRAM = 4 * 1024 * 1024;

const uint8_t BLOCK32[4][8] = {{0, 1, 4, 5, 16, 17, 20, 21}, {2, 3, 6, 7, 18, 19, 22, 23}, {8, 9, 12, 13, 24, 25, 28, 29}, {10, 11, 14, 15, 26, 27, 30, 31}};
const uint8_t COL32[2][8] = {{0, 1, 4, 5, 8, 9, 12, 13}, {2, 3, 6, 7, 10, 11, 14, 15}};
const uint8_t BLOCK16[8][4] = {{0, 2, 8, 10}, {1, 3, 9, 11}, {4, 6, 12, 14}, {5, 7, 13, 15}, {16, 18, 24, 26}, {17, 19, 25, 27}, {20, 22, 28, 30}, {21, 23, 29, 31}};
const uint8_t BLOCK16S[8][4] = {{0, 2, 16, 18}, {1, 3, 17, 19}, {8, 10, 24, 26}, {9, 11, 25, 27}, {4, 6, 20, 22}, {5, 7, 21, 23}, {12, 14, 28, 30}, {13, 15, 29, 31}};
const uint8_t PIX16[8][16] = {
    {0, 2, 8, 10, 16, 18, 24, 26, 1, 3, 9, 11, 17, 19, 25, 27},         {4, 6, 12, 14, 20, 22, 28, 30, 5, 7, 13, 15, 21, 23, 29, 31},
    {32, 34, 40, 42, 48, 50, 56, 58, 33, 35, 41, 43, 49, 51, 57, 59},   {36, 38, 44, 46, 52, 54, 60, 62, 37, 39, 45, 47, 53, 55, 61, 63},
    {64, 66, 72, 74, 80, 82, 88, 90, 65, 67, 73, 75, 81, 83, 89, 91},   {68, 70, 76, 78, 84, 86, 92, 94, 69, 71, 77, 79, 85, 87, 93, 95},
    {96, 98, 104, 106, 112, 114, 120, 122, 97, 99, 105, 107, 113, 115, 121, 123},
    {100, 102, 108, 110, 116, 118, 124, 126, 101, 103, 109, 111, 117, 119, 125, 127}};
const uint8_t PIX8[16][16] = {
    {0, 4, 16, 20, 32, 36, 48, 52, 2, 6, 18, 22, 34, 38, 50, 54},
    {8, 12, 24, 28, 40, 44, 56, 60, 10, 14, 26, 30, 42, 46, 58, 62},
    {33, 37, 49, 53, 1, 5, 17, 21, 35, 39, 51, 55, 3, 7, 19, 23},
    {41, 45, 57, 61, 9, 13, 25, 29, 43, 47, 59, 63, 11, 15, 27, 31},
    {96, 100, 112, 116, 64, 68, 80, 84, 98, 102, 114, 118, 66, 70, 82, 86},
    {104, 108, 120, 124, 72, 76, 88, 92, 106, 110, 122, 126, 74, 78, 90, 94},
    {65, 69, 81, 85, 97, 101, 113, 117, 67, 71, 83, 87, 99, 103, 115, 119},
    {73, 77, 89, 93, 105, 109, 121, 125, 75, 79, 91, 95, 107, 111, 123, 127},
    {128, 132, 144, 148, 160, 164, 176, 180, 130, 134, 146, 150, 162, 166, 178, 182},
    {136, 140, 152, 156, 168, 172, 184, 188, 138, 142, 154, 158, 170, 174, 186, 190},
    {161, 165, 177, 181, 129, 133, 145, 149, 163, 167, 179, 183, 131, 135, 147, 151},
    {169, 173, 185, 189, 137, 141, 153, 157, 171, 175, 187, 191, 139, 143, 155, 159},
    {224, 228, 240, 244, 192, 196, 208, 212, 226, 230, 242, 246, 194, 198, 210, 214},
    {232, 236, 248, 252, 200, 204, 216, 220, 234, 238, 250, 254, 202, 206, 218, 222},
    {193, 197, 209, 213, 225, 229, 241, 245, 195, 199, 211, 215, 227, 231, 243, 247},
    {201, 205, 217, 221, 233, 237, 249, 253, 203, 207, 219, 223, 235, 239, 251, 255}};
const uint16_t PIX4[16][32] = {
    {0, 8, 32, 40, 64, 72, 96, 104, 2, 10, 34, 42, 66, 74, 98, 106, 4, 12, 36, 44, 68, 76, 100, 108, 6, 14, 38, 46, 70, 78, 102, 110},
    {16, 24, 48, 56, 80, 88, 112, 120, 18, 26, 50, 58, 82, 90, 114, 122, 20, 28, 52, 60, 84, 92, 116, 124, 22, 30, 54, 62, 86, 94, 118, 126},
    {65, 73, 97, 105, 1, 9, 33, 41, 67, 75, 99, 107, 3, 11, 35, 43, 69, 77, 101, 109, 5, 13, 37, 45, 71, 79, 103, 111, 7, 15, 39, 47},
    {81, 89, 113, 121, 17, 25, 49, 57, 83, 91, 115, 123, 19, 27, 51, 59, 85, 93, 117, 125, 21, 29, 53, 61, 87, 95, 119, 127, 23, 31, 55, 63},
    {192, 200, 224, 232, 128, 136, 160, 168, 194, 202, 226, 234, 130, 138, 162, 170, 196, 204, 228, 236, 132, 140, 164, 172, 198, 206, 230, 238, 134, 142, 166, 174},
    {208, 216, 240, 248, 144, 152, 176, 184, 210, 218, 242, 250, 146, 154, 178, 186, 212, 220, 244, 252, 148, 156, 180, 188, 214, 222, 246, 254, 150, 158, 182, 190},
    {129, 137, 161, 169, 193, 201, 225, 233, 131, 139, 163, 171, 195, 203, 227, 235, 133, 141, 165, 173, 197, 205, 229, 237, 135, 143, 167, 175, 199, 207, 231, 239},
    {145, 153, 177, 185, 209, 217, 241, 249, 147, 155, 179, 187, 211, 219, 243, 251, 149, 157, 181, 189, 213, 221, 245, 253, 151, 159, 183, 191, 215, 223, 247, 255},
    {256, 264, 288, 296, 320, 328, 352, 360, 258, 266, 290, 298, 322, 330, 354, 362, 260, 268, 292, 300, 324, 332, 356, 364, 262, 270, 294, 302, 326, 334, 358, 366},
    {272, 280, 304, 312, 336, 344, 368, 376, 274, 282, 306, 314, 338, 346, 370, 378, 276, 284, 308, 316, 340, 348, 372, 380, 278, 286, 310, 318, 342, 350, 374, 382},
    {321, 329, 353, 361, 257, 265, 289, 297, 323, 331, 355, 363, 259, 267, 291, 299, 325, 333, 357, 365, 261, 269, 293, 301, 327, 335, 359, 367, 263, 271, 295, 303},
    {337, 345, 369, 377, 273, 281, 305, 313, 339, 347, 371, 379, 275, 283, 307, 315, 341, 349, 373, 381, 277, 285, 309, 317, 343, 351, 375, 383, 279, 287, 311, 319},
    {448, 456, 480, 488, 384, 392, 416, 424, 450, 458, 482, 490, 386, 394, 418, 426, 452, 460, 484, 492, 388, 396, 420, 428, 454, 462, 486, 494, 390, 398, 422, 430},
    {464, 472, 496, 504, 400, 408, 432, 440, 466, 474, 498, 506, 402, 410, 434, 442, 468, 476, 500, 508, 404, 412, 436, 444, 470, 478, 502, 510, 406, 414, 438, 446},
    {385, 393, 417, 425, 449, 457, 481, 489, 387, 395, 419, 427, 451, 459, 483, 491, 389, 397, 421, 429, 453, 461, 485, 493, 391, 399, 423, 431, 455, 463, 487, 495},
    {401, 409, 433, 441, 465, 473, 497, 505, 403, 411, 435, 443, 467, 475, 499, 507, 405, 413, 437, 445, 469, 477, 501, 509, 407, 415, 439, 447, 471, 479, 503, 511}};

uint64_t r64(const uint8_t* p) {
    uint64_t v;
    std::memcpy(&v, p, 8);
    return v;
}
uint32_t r32(const uint8_t* p) {
    uint32_t v;
    std::memcpy(&v, p, 4);
    return v;
}
float f32(uint32_t v) {
    float f;
    std::memcpy(&f, &v, 4);
    return f;
}
uint32_t bits(uint64_t v, int lo, int n) { return static_cast<uint32_t>((v >> lo) & ((1ull << n) - 1)); }

enum Psm : uint32_t { CT32 = 0, CT24 = 1, CT16 = 2, CT16S = 0xa, T8 = 0x13, T4 = 0x14, T8H = 0x1b, T4HL = 0x24, T4HH = 0x2c };
}  // namespace

Gs::Gs() : vram_(VRAM) {}

namespace {
const bool g_no_tex_content = std::getenv("RAC2_NO_TEX_CONTENT") != nullptr;  // (testing) every stale texture decoded
const bool g_tex_stats = std::getenv("RAC2_TEX_STATS") != nullptr;            // (testing) decodes and content hits
uint64_t g_ts_dec = 0, g_ts_hit = 0;
// (RAC2_MRP_READER_FAST, 1 by default, as rc_gpu.cpp's reader_fast: Gs::mip_level_c in tie_draw_batch; and) a decode's counts on a
// cache line of their own: make_shared puts them beside the image's first fields, which the drawing's thread reads for each primitive,
// so each count this thread took up or down asked the other core for the line (the counts' atomics, 4 % of the MRP reader on level 1)
const bool g_reader_fast = std::getenv("RAC2_MRP_READER_FAST") == nullptr || std::atoi(std::getenv("RAC2_MRP_READER_FAST")) != 0;
struct alignas(64) TexImageApart {
    TexImage img;
};
std::shared_ptr<TexImage> new_tex_image() {
    if (!g_reader_fast) return std::make_shared<TexImage>();
    auto a = std::make_shared<TexImageApart>();
    return std::shared_ptr<TexImage>(a, &a->img);
}

// 64-bit hash of n bytes (4 lanes of multiply-rotate over 8-byte words)
uint64_t hash_bytes(const uint8_t* p, size_t n, uint64_t seed) {
    constexpr uint64_t K1 = 0x9e3779b97f4a7c15ull, K2 = 0xc2b2ae3d27d4eb4full;
    auto rotl = [](uint64_t v, int r) { return (v << r) | (v >> (64 - r)); };
    uint64_t h[4] = {seed ^ K1, seed ^ K2, seed + n, ~seed};
    size_t i = 0;
    for (; i + 32 <= n; i += 32)
        for (int k = 0; k < 4; ++k) {
            uint64_t w;
            std::memcpy(&w, p + i + 8 * k, 8);
            h[k] = rotl(h[k] ^ (w * K2), 31) * K1;
        }
    uint64_t t = 0;
    for (; i < n; ++i) t = (t << 8 | p[i]) * K1 + i;
    uint64_t r = rotl(h[0], 1) + rotl(h[1], 7) + rotl(h[2], 12) + rotl(h[3], 18) + t;
    r ^= r >> 33; r *= K2; r ^= r >> 29; r *= K1; r ^= r >> 32;
    return r;
}
}

Gs& gs_global() {
    static Gs gs;
    return gs;
}

uint32_t Gs::addr32(uint32_t bp, uint32_t bw, uint32_t x, uint32_t y) {
    const uint32_t ppr = std::max(1u, bw);
    const uint32_t page = x / 64 + (y / 32) * ppr;
    const uint32_t px = x % 64, py = y % 32;
    const uint32_t block = BLOCK32[py / 8][px / 8];
    const uint32_t bx = px % 8, by = py % 8;
    const uint32_t pix = (by / 2) * 16 + COL32[by % 2][bx];
    return ((bp * 64 + page * 2048 + block * 64 + pix) * 4) & (VRAM - 1);
}
uint32_t Gs::addr16(uint32_t bp, uint32_t bw, uint32_t x, uint32_t y, bool s) {
    const uint32_t ppr = std::max(1u, bw);
    const uint32_t page = x / 64 + (y / 64) * ppr;
    const uint32_t px = x % 64, py = y % 64;
    const uint32_t block = s ? BLOCK16S[py / 8][px / 16] : BLOCK16[py / 8][px / 16];
    const uint32_t pix = PIX16[py % 8][px % 16];
    return ((bp * 128 + page * 4096 + block * 128 + pix) * 2) & (VRAM - 1);
}
uint32_t Gs::addr8(uint32_t bp, uint32_t bw, uint32_t x, uint32_t y) {
    const uint32_t ppr = std::max(1u, bw / 2);
    const uint32_t page = x / 128 + (y / 64) * ppr;
    const uint32_t px = x % 128, py = y % 64;
    const uint32_t block = BLOCK32[py / 16][px / 16];
    const uint32_t pix = PIX8[py % 16][px % 16];
    return (bp * 256 + page * 8192 + block * 256 + pix) & (VRAM - 1);
}
uint32_t Gs::addr4(uint32_t bp, uint32_t bw, uint32_t x, uint32_t y) {
    const uint32_t ppr = std::max(1u, bw / 2);
    const uint32_t page = x / 128 + (y / 128) * ppr;
    const uint32_t px = x % 128, py = y % 128;
    const uint32_t block = BLOCK16[py / 16][px / 32];
    const uint32_t pix = PIX4[py % 16][px % 32];
    return (bp * 512 + page * 16384 + block * 512 + pix) & (VRAM * 2 - 1);
}

uint32_t Gs::read_pixel(uint32_t psm, uint32_t bp, uint32_t bw, uint32_t x, uint32_t y) const { return read_pixel_t<true>(psm, bp, bw, x, y); }
uint32_t Gs::read_pixel_untracked(uint32_t psm, uint32_t bp, uint32_t bw, uint32_t x, uint32_t y) const {
    return read_pixel_t<false>(psm, bp, bw, x, y);
}
template <bool kTrack>
uint32_t Gs::read_pixel_t(uint32_t psm, uint32_t bp, uint32_t bw, uint32_t x, uint32_t y) const {
    // (the bytes read, for the texture decodes' validity: whole words at most)
    auto note = [this](uint32_t a, uint32_t n) {
        if (kTrack && rd_track_) {
            rd_lo_[rd_slot_] = std::min(rd_lo_[rd_slot_], a);
            rd_hi_[rd_slot_] = std::max(rd_hi_[rd_slot_], a + n);
        }
    };
    switch (psm) {
    case CT32: { const uint32_t a = addr32(bp, bw, x, y); note(a, 4); return r32(&vram_[a]); }
    case CT24: { const uint32_t a = addr32(bp, bw, x, y); note(a, 4); return r32(&vram_[a]) & 0xffffff; }
    case CT16:
    case CT16S: {
        const uint32_t a = addr16(bp, bw, x, y, psm == CT16S);
        note(a, 2);
        return vram_[a] | (vram_[a + 1] << 8);
    }
    case T8: { const uint32_t a = addr8(bp, bw, x, y); note(a, 1); return vram_[a]; }
    case T4: {
        const uint32_t a = addr4(bp, bw, x, y);
        note(a >> 1, 1);
        return (vram_[a >> 1] >> ((a & 1) * 4)) & 0xf;
    }
    case T8H: { const uint32_t a = addr32(bp, bw, x, y) + 3; note(a, 1); return vram_[a]; }
    case T4HL: { const uint32_t a = addr32(bp, bw, x, y) + 3; note(a, 1); return vram_[a] & 0xf; }
    case T4HH: { const uint32_t a = addr32(bp, bw, x, y) + 3; note(a, 1); return vram_[a] >> 4; }
    default: { const uint32_t a = addr32(bp, bw, x, y); note(a, 4); return r32(&vram_[a]); }
    }
}

void Gs::read_row(uint32_t psm, uint32_t bp, uint32_t bw, uint32_t y, uint32_t x0, uint32_t n, uint32_t* out) const {
    if (psm != CT32 && psm != CT24 && psm != CT16 && psm != CT16S) {
        for (uint32_t x = x0; x < x0 + n; ++x) *out++ = read_pixel_untracked(psm, bp, bw, x, y);
        return;
    }
    read_row_in(vram_.data(), psm, bp, bw, y, x0, n, out);
}

void Gs::read_row_in(const uint8_t* mem, uint32_t psm, uint32_t bp, uint32_t bw, uint32_t y, uint32_t x0, uint32_t n, uint32_t* out) {
    const uint32_t ppr = std::max(1u, bw), end = x0 + n;
    if (psm != CT32 && psm != CT24 && psm != CT16 && psm != CT16S) {
        for (uint32_t x = x0; x < end; ++x) *out++ = r32(&mem[addr32(bp, bw, x, y)]);
        return;
    }
    if (psm == CT32 || psm == CT24) {
        const uint32_t mask = psm == CT24 ? 0xffffffu : 0xffffffffu;
        const uint32_t py = y % 32, by = py % 8;
        const uint8_t* col = COL32[by % 2];
        const uint8_t* blk = BLOCK32[py / 8];
        const uint32_t rowbase = bp * 64 + (y / 32) * ppr * 2048 + (by / 2) * 16;
        for (uint32_t x = x0; x < end;) {
            const uint32_t base = rowbase + (x / 64) * 2048 + blk[(x % 64) / 8] * 64;
            const uint32_t bx = x % 8, m = std::min(8 - bx, end - x);
            for (uint32_t i = 0; i < m; ++i) *out++ = r32(&mem[((base + col[bx + i]) * 4) & (VRAM - 1)]) & mask;
            x += m;
        }
        return;
    }
    const uint32_t py = y % 64;
    const uint8_t* pix = PIX16[py % 8];
    const uint8_t* blk = psm == CT16S ? BLOCK16S[py / 8] : BLOCK16[py / 8];
    const uint32_t rowbase = bp * 128 + (y / 64) * ppr * 4096;
    for (uint32_t x = x0; x < end;) {
        const uint32_t base = rowbase + (x / 64) * 4096 + blk[(x % 64) / 16] * 128;
        const uint32_t bx = x % 16, m = std::min(16 - bx, end - x);
        for (uint32_t i = 0; i < m; ++i) {
            const uint32_t a = ((base + pix[bx + i]) * 2) & (VRAM - 1);
            *out++ = mem[a] | (mem[a + 1] << 8);
        }
        x += m;
    }
}

// A write that changed bytes [a, a + n) of the local memory: logged (a run of changes in a transfer is one entry).
void Gs::note_change(uint32_t a, uint32_t n) {
    ++gen_;  // (every change, write_pixel's too: a snapshot of this generation would otherwise be taken as current)
    if (!wr_open_ || wr_log_.empty()) {
        if (wr_log_.size() >= 8192) {  // (the oldest half forgotten: the snapshots before it are decoded again)
            wr_floor_ = wr_log_[wr_log_.size() / 2 - 1].seq;
            wr_log_.erase(wr_log_.begin(), wr_log_.begin() + static_cast<long>(wr_log_.size() / 2));
        }
        wr_log_.push_back({++wr_seq_, a, a + n});
        wr_open_ = true;
        return;
    }
    WrRange& r = wr_log_.back();
    r.lo = std::min(r.lo, a);
    r.hi = std::max(r.hi, a + n);
}

// true when a change since the snapshot touched the memory it read
bool Gs::snap_stale(const TexSnap& s) const {
    if (s.seq < wr_floor_) return true;
    for (size_t i = wr_log_.size(); i-- > 0;) {
        const WrRange& r = wr_log_[i];
        if (r.seq <= s.seq) break;
        for (int k = 0; k < 2; ++k)
            if (r.lo < s.rd_hi[k] && r.hi > s.rd_lo[k]) return true;
    }
    return false;
}

void Gs::write_pixel(uint32_t psm, uint32_t bp, uint32_t bw, uint32_t x, uint32_t y, uint32_t v) {
    // the bytes a write of this format touches (a, n), compared before and after: a write of what is
    // there is no change (the snapshots of textures stay valid)
    uint32_t a0 = 0, n0 = 0;
    switch (psm) {
    case CT32: a0 = addr32(bp, bw, x, y); n0 = 4; break;
    case CT24: a0 = addr32(bp, bw, x, y); n0 = 3; break;
    case CT16: case CT16S: a0 = addr16(bp, bw, x, y, psm == CT16S); n0 = 2; break;
    case T8: a0 = addr8(bp, bw, x, y); n0 = 1; break;
    case T4: a0 = addr4(bp, bw, x, y) >> 1; n0 = 1; break;
    case T8H: case T4HL: case T4HH: a0 = addr32(bp, bw, x, y) + 3; n0 = 1; break;
    default: break;
    }
    uint8_t before[4] = {0, 0, 0, 0};
    if (n0 != 0) std::memcpy(before, &vram_[a0], n0);
    write_pixel_raw(psm, bp, bw, x, y, v);
    if (n0 != 0 && std::memcmp(before, &vram_[a0], n0) != 0) {
        if (draw_open_) wr_open_ = draw_open_ = false;
        note_change(a0, n0);
        if (vundo_on_) {  // (the substitute's uploads, put back before the real range)
            uint32_t w = 0;
            std::memcpy(&w, before, 4);
            vundo_.push_back({a0, n0, w});
        }
    }
}

void Gs::write_ct32_rect(uint32_t bp, uint32_t bw, uint32_t w, uint32_t h, const uint32_t* px) {
    // the byte offset of each pixel inside its 64 x 32 page (addr32's layout), once
    static const std::vector<uint32_t> in_page = [] {
        std::vector<uint32_t> t(64 * 32);
        for (uint32_t y = 0; y < 32; ++y)
            for (uint32_t x = 0; x < 64; ++x) t[y * 64 + x] = addr32(0, 1, x, y);
        return t;
    }();
    const uint32_t ppr = std::max(1u, bw);
    uint32_t lo = 0xffffffffu, hi = 0;
    for (uint32_t y = 0; y < h; ++y) {
        const uint32_t* row = px + static_cast<size_t>(y) * w;
        const uint32_t* tr = &in_page[(y % 32) * 64];
        for (uint32_t x = 0; x < w; ++x) {
            const uint32_t a = (bp * 256 + (x / 64 + (y / 32) * ppr) * 8192 + tr[x % 64]) & (VRAM - 1);
            std::memcpy(&vram_[a], &row[x], 4);
            if (a < lo) lo = a;
            if (a + 4 > hi) hi = a + 4;
        }
    }
    if (hi > lo) {
        ++gen_;
        wr_open_ = false;
        note_change(lo, hi - lo);
        wr_open_ = false;
    }
}

void Gs::write_pixel_raw(uint32_t psm, uint32_t bp, uint32_t bw, uint32_t x, uint32_t y, uint32_t v) {
    switch (psm) {
    case CT32: {
        const uint32_t a = addr32(bp, bw, x, y);
        std::memcpy(&vram_[a], &v, 4);
        break;
    }
    case CT24: {
        const uint32_t a = addr32(bp, bw, x, y);
        vram_[a] = v & 0xff;
        vram_[a + 1] = (v >> 8) & 0xff;
        vram_[a + 2] = (v >> 16) & 0xff;
        break;
    }
    case CT16:
    case CT16S: {
        const uint32_t a = addr16(bp, bw, x, y, psm == CT16S);
        vram_[a] = v & 0xff;
        vram_[a + 1] = (v >> 8) & 0xff;
        break;
    }
    case T8: vram_[addr8(bp, bw, x, y)] = v & 0xff; break;
    case T4: {
        const uint32_t a = addr4(bp, bw, x, y);
        uint8_t& b = vram_[a >> 1];
        b = (a & 1) ? static_cast<uint8_t>((b & 0x0f) | ((v & 0xf) << 4)) : static_cast<uint8_t>((b & 0xf0) | (v & 0xf));
        break;
    }
    case T8H: vram_[addr32(bp, bw, x, y) + 3] = v & 0xff; break;
    case T4HL: {
        uint8_t& b = vram_[addr32(bp, bw, x, y) + 3];
        b = static_cast<uint8_t>((b & 0xf0) | (v & 0xf));
        break;
    }
    case T4HH: {
        uint8_t& b = vram_[addr32(bp, bw, x, y) + 3];
        b = static_cast<uint8_t>((b & 0x0f) | ((v & 0xf) << 4));
        break;
    }
    default: break;
    }
}

uint32_t Gs::texel(uint64_t tex0, uint64_t texa, int x, int y) const {
    const uint32_t tbp = bits(tex0, 0, 14), tbw = bits(tex0, 14, 6), psm = bits(tex0, 20, 6);
    const uint32_t cbp = bits(tex0, 37, 14), cpsm = bits(tex0, 51, 4), csa = bits(tex0, 56, 5);
    const uint32_t ta0 = bits(texa, 0, 8), aem = bits(texa, 15, 1), ta1 = bits(texa, 32, 8);
    auto c16 = [&](uint32_t v) {
        const uint32_t r = (v & 0x1f) << 3, g = ((v >> 5) & 0x1f) << 3, b = ((v >> 10) & 0x1f) << 3;
        uint32_t a = (v & 0x8000) ? ta1 : ta0;
        if (aem && (v & 0x7fff) == 0 && !(v & 0x8000)) a = 0;
        return r | (g << 8) | (b << 16) | (a << 24);
    };
    const uint32_t raw = read_pixel(psm, tbp, tbw, static_cast<uint32_t>(x), static_cast<uint32_t>(y));
    switch (psm) {
    case CT32: return raw;
    case CT24: {
        const uint32_t a = (aem && raw == 0) ? 0 : ta0;
        return raw | (a << 24);
    }
    case CT16:
    case CT16S: return c16(raw);
    default: break;
    }
    // indexed: the CLUT (CSM1) from cbp
    const bool eight = psm == T8 || psm == T8H;
    uint32_t cx, cy;
    if (eight) {
        const uint32_t j = (raw & 0xe7) | ((raw & 0x08) << 1) | ((raw & 0x10) >> 1);
        cx = j & 0xf;
        cy = j >> 4;
    } else {
        cx = raw & 7;
        cy = raw >> 3;
        (void)csa;
    }
    rd_slot_ = 1;  // (the CLUT's bytes are a range of their own)
    const uint32_t entry = cpsm == CT32 ? read_pixel(CT32, cbp, 1, cx, cy) : c16(read_pixel(cpsm == CT16S ? CT16S : CT16, cbp, 1, cx, cy));
    rd_slot_ = 0;
    return entry;
}

void Gs::note_drawn(uint32_t lo, uint32_t hi) {
    if (hi <= lo) return;
    ++gen_;
    if (!draw_open_ || tex_uses_ != draw_uses_) wr_open_ = false;
    note_change(lo, hi - lo);
    draw_open_ = true;
    draw_uses_ = tex_uses_;
}

// texel() for every texel of the image, by format: the CLUT read once into a palette (all of its entries: the range noted
// can only be wider than the texels' own, so a snapshot goes stale no later than it should).
bool Gs::decode_fast(uint64_t tex0, uint64_t texa, TexImage& img) const {
    const uint32_t tbp = bits(tex0, 0, 14), tbw = bits(tex0, 14, 6), psm = bits(tex0, 20, 6);
    const uint32_t cbp = bits(tex0, 37, 14), cpsm = bits(tex0, 51, 4);
    const uint32_t ta0 = bits(texa, 0, 8), aem = bits(texa, 15, 1), ta1 = bits(texa, 32, 8);
    const int w = img.w, h = img.h;
    uint32_t* out = img.px.data();
    const uint8_t* m = vram_.data();
    uint32_t lo = 0xffffffffu, hi = 0;
    auto c16 = [&](uint32_t v) {
        const uint32_t r = (v & 0x1f) << 3, g = ((v >> 5) & 0x1f) << 3, b = ((v >> 10) & 0x1f) << 3;
        uint32_t a = (v & 0x8000) ? ta1 : ta0;
        if (aem && (v & 0x7fff) == 0 && !(v & 0x8000)) a = 0;
        return r | (g << 8) | (b << 16) | (a << 24);
    };
    uint32_t pal[256];
    const bool eight = psm == T8 || psm == T8H, four = psm == T4 || psm == T4HL || psm == T4HH;
    if (eight || four) {
        uint32_t clo = 0xffffffffu, chi = 0;
        const uint32_t n = eight ? 256 : 16;
        for (uint32_t raw = 0; raw < n; ++raw) {
            uint32_t cx, cy;
            if (eight) {
                const uint32_t j = (raw & 0xe7) | ((raw & 0x08) << 1) | ((raw & 0x10) >> 1);
                cx = j & 0xf;
                cy = j >> 4;
            } else {
                cx = raw & 7;
                cy = raw >> 3;
            }
            if (cpsm == CT32) {
                const uint32_t a = addr32(cbp, 1, cx, cy);
                clo = std::min(clo, a);
                chi = std::max(chi, a + 4);
                pal[raw] = r32(&m[a]);
            } else {
                const uint32_t a = addr16(cbp, 1, cx, cy, cpsm == CT16S);
                clo = std::min(clo, a);
                chi = std::max(chi, a + 2);
                pal[raw] = c16(m[a] | (m[a + 1] << 8));
            }
        }
        if (rd_track_) {
            rd_lo_[1] = std::min(rd_lo_[1], clo);
            rd_hi_[1] = std::max(rd_hi_[1], chi);
        }
    }
    auto loop = [&](auto addr, uint32_t n, auto value) {
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const uint32_t a = addr(static_cast<uint32_t>(x), static_cast<uint32_t>(y));
                lo = std::min(lo, a);
                hi = std::max(hi, a + n);
                *out++ = value(a);
            }
    };
    switch (psm) {
    case CT32: loop([&](uint32_t x, uint32_t y) { return addr32(tbp, tbw, x, y); }, 4, [&](uint32_t a) { return r32(&m[a]); }); break;
    case CT24:
        loop([&](uint32_t x, uint32_t y) { return addr32(tbp, tbw, x, y); }, 4, [&](uint32_t a) {
            const uint32_t raw = r32(&m[a]) & 0xffffff;
            return raw | (((aem && raw == 0) ? 0 : ta0) << 24);
        });
        break;
    case CT16:
    case CT16S: {
        const bool s = psm == CT16S;
        loop([&](uint32_t x, uint32_t y) { return addr16(tbp, tbw, x, y, s); }, 2, [&](uint32_t a) { return c16(m[a] | (m[a + 1] << 8)); });
        break;
    }
    case T8: loop([&](uint32_t x, uint32_t y) { return addr8(tbp, tbw, x, y); }, 1, [&](uint32_t a) { return pal[m[a]]; }); break;
    case T8H: loop([&](uint32_t x, uint32_t y) { return addr32(tbp, tbw, x, y) + 3; }, 1, [&](uint32_t a) { return pal[m[a]]; }); break;
    case T4HL: loop([&](uint32_t x, uint32_t y) { return addr32(tbp, tbw, x, y) + 3; }, 1, [&](uint32_t a) { return pal[m[a] & 0xf]; }); break;
    case T4HH: loop([&](uint32_t x, uint32_t y) { return addr32(tbp, tbw, x, y) + 3; }, 1, [&](uint32_t a) { return pal[m[a] >> 4]; }); break;
    case T4:
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const uint32_t a = addr4(tbp, tbw, static_cast<uint32_t>(x), static_cast<uint32_t>(y));
                lo = std::min(lo, a >> 1);
                hi = std::max(hi, (a >> 1) + 1);
                *out++ = pal[(m[a >> 1] >> ((a & 1) * 4)) & 0xf];
            }
        break;
    default: return false;
    }
    if (rd_track_) {
        rd_lo_[0] = std::min(rd_lo_[0], lo);
        rd_hi_[0] = std::max(rd_hi_[0], hi);
    }
    return true;
}

uint64_t Gs::content_key(uint64_t tex0, uint64_t texa, const uint32_t lo[2], const uint32_t hi[2]) const {
    const uint64_t texels = (1ull << std::min(10u, bits(tex0, 26, 4))) << std::min(10u, bits(tex0, 30, 4));
    uint64_t span = 0;
    for (int k = 0; k < 2; ++k)
        if (hi[k] > lo[k]) span += hi[k] - lo[k];
    if (span > std::max<uint64_t>(65536, texels * 8)) return 0;  // (hashing would cost more than the decode saves)
    uint64_t h = hash_bytes(reinterpret_cast<const uint8_t*>(&tex0), 8, texa * 0x9e3779b97f4a7c15ull + (tex0 & 0x1fffffffffffffffull));
    for (int k = 0; k < 2; ++k)
        h = hash_bytes(hi[k] > lo[k] ? &vram_[lo[k]] : nullptr, hi[k] > lo[k] ? hi[k] - lo[k] : 0, h ^ (static_cast<uint64_t>(lo[k]) << 32 | k));
    return h != 0 ? h : 1;
}

void Gs::content_put(uint64_t key, const std::shared_ptr<const TexImage>& img) {
    auto [it, fresh] = tex_content_.try_emplace(key);
    if (!fresh) tex_content_px_ -= it->second.img->px.size();
    it->second.img = img;
    it->second.last = tex_uses_;
    tex_content_px_ += img->px.size();
    constexpr uint64_t kMaxPx = 32ull << 20;  // 128 MB of decodes
    if (tex_content_px_ <= kMaxPx) return;
    // the least recently taken half dropped
    std::vector<uint64_t> lasts;
    lasts.reserve(tex_content_.size());
    for (const auto& [k, e] : tex_content_) lasts.push_back(e.last);
    std::nth_element(lasts.begin(), lasts.begin() + static_cast<long>(lasts.size() / 2), lasts.end());
    const uint64_t cut = lasts[lasts.size() / 2];
    for (auto i = tex_content_.begin(); i != tex_content_.end();) {
        if (i->second.last < cut && i->first != key) {
            tex_content_px_ -= i->second.img->px.size();
            i = tex_content_.erase(i);
        } else {
            ++i;
        }
    }
}

namespace {
DecodeHook g_decode_hook = nullptr;  // (testing: set_decode_hook)
TexFrameHook g_tex_frame_hook = nullptr;
}  // namespace

std::shared_ptr<const TexImage> Gs::texture_at_kick(uint64_t tex0, uint64_t texa) {
    std::lock_guard<std::recursive_mutex> lock(tex_mu_);
    ++tex_uses_;
    const uint64_t tkey = tex0 & 0x1fffffffffffffffull;  // CLD not part of the image
    if (last_snap_ == nullptr || last_snap_tex0_ != tkey || last_snap_texa_ != texa) {
        last_snap_ = &tex_snaps_[{tkey, texa}];
        last_snap_tex0_ = tkey;
        last_snap_texa_ = texa;
    }
    TexSnap& s = *last_snap_;
    if (s.img != nullptr) {
        if (s.gen == gen_) return s.img;
        if (!snap_stale(s)) {  // the memory it read is as it was: the same image
            s.gen = gen_;
            wr_open_ = false;  // (a change from here on is later than the snapshot)
            s.seq = wr_seq_;
            return s.img;
        }
        // the same TEX0 reads the same bytes: a decode of what they hold now, made before, is the image
        if (!g_no_tex_content) {
            if (const uint64_t key = content_key(tex0, texa, s.rd_lo, s.rd_hi); key != 0) {
                auto it = tex_content_.find(key);
                if (it != tex_content_.end()) {
                    if (g_tex_stats) ++g_ts_hit;
                    it->second.last = tex_uses_;
                    s.img = it->second.img;
                    s.gen = gen_;
                    wr_open_ = false;
                    s.seq = wr_seq_;
                    return s.img;
                }
            }
        }
    }
    if (g_tex_stats && (++g_ts_dec & 0xfff) == 0)
        std::fprintf(stderr, "[tex] %llu decodes, %llu taken by content; %zu held (%llu M texels)\n", (unsigned long long)g_ts_dec,
                     (unsigned long long)g_ts_hit, tex_content_.size(), (unsigned long long)(tex_content_px_ >> 20));
    auto img = new_tex_image();
    img->id = ++tex_ids_;
    img->prev = s.img != nullptr ? s.img->id : 0;
    img->w = 1 << std::min(10u, bits(tex0, 26, 4));
    img->h = 1 << std::min(10u, bits(tex0, 30, 4));
    img->px.resize(static_cast<size_t>(img->w) * img->h);
    rd_track_ = true;
    for (int k = 0; k < 2; ++k) {
        rd_lo_[k] = 0xffffffffu;
        rd_hi_[k] = 0;
    }
    static const bool check = std::getenv("RAC2_GS_CHECK") != nullptr && std::atoi(std::getenv("RAC2_GS_CHECK")) == 1;  // (testing: the fast loops against texel())
    if (check) {
        TexImage f = *img;
        const bool ok = decode_fast(tex0, texa, f);
        uint32_t flo[2] = {rd_lo_[0], rd_lo_[1]}, fhi[2] = {rd_hi_[0], rd_hi_[1]};
        for (int k = 0; k < 2; ++k) { rd_lo_[k] = 0xffffffffu; rd_hi_[k] = 0; }
        for (int y = 0; y < img->h; ++y)
            for (int x = 0; x < img->w; ++x) img->px[static_cast<size_t>(y) * img->w + x] = texel(tex0, texa, x, y);
        static long checks = 0, bad = 0;
        if (ok) {
            ++checks;
            const bool same = f.px == img->px && flo[0] == rd_lo_[0] && fhi[0] == rd_hi_[0] && (rd_hi_[1] == 0 || (flo[1] <= rd_lo_[1] && fhi[1] >= rd_hi_[1]));
            if (!same && ++bad < 20)
                std::fprintf(stderr, "[gs-check] texture psm %x %dx%d: fast decode differs (px %d, range %x-%x vs %x-%x, clut %x-%x vs %x-%x)\n", bits(tex0, 20, 6), img->w, img->h,
                             f.px == img->px, flo[0], fhi[0], rd_lo_[0], rd_hi_[0], flo[1], fhi[1], rd_lo_[1], rd_hi_[1]);
            if ((checks & (checks - 1)) == 0) std::fprintf(stderr, "[gs-check] textures: %ld checked, %ld different\n", checks, bad);
            for (int k = 0; k < 2; ++k) { rd_lo_[k] = flo[k]; rd_hi_[k] = fhi[k]; }
        }
    } else if (!decode_fast(tex0, texa, *img))
        for (int y = 0; y < img->h; ++y)
            for (int x = 0; x < img->w; ++x) img->px[static_cast<size_t>(y) * img->w + x] = texel(tex0, texa, x, y);
    rd_track_ = false;
    if (g_decode_hook != nullptr) g_decode_hook(tex0, *img);
    for (int k = 0; k < 2; ++k) {
        s.rd_lo[k] = rd_lo_[k];
        s.rd_hi[k] = rd_hi_[k];
    }
    s.gen = gen_;
    wr_open_ = false;
    s.seq = wr_seq_;
    s.img = img;
    if (!g_no_tex_content)
        if (const uint64_t key = content_key(tex0, texa, s.rd_lo, s.rd_hi); key != 0) content_put(key, img);
    return img;
}

namespace {
std::atomic<float> g_hud_squeeze{1.0f};
}  // namespace

namespace {
std::atomic<bool> g_movie_fill{false};
std::atomic<bool> g_movie_on{false};  // a movie playing (set_movie_fill's call, whatever RAC2_MOVIE_FILL)
}  // namespace
void set_movie_fill(bool on) {
    g_movie_on.store(on, std::memory_order_relaxed);
    static const bool fill = std::getenv("RAC2_MOVIE_FILL") != nullptr && std::atoi(std::getenv("RAC2_MOVIE_FILL")) != 0;
    g_movie_fill.store(on && fill, std::memory_order_relaxed);
}

namespace {
std::atomic<float> g_hud_widen{1.0f};
}  // namespace
void set_hud_widen(float widen) { g_hud_widen.store(std::max(widen, 1.0f), std::memory_order_relaxed); }

void set_hud_squeeze(float k) { g_hud_squeeze.store(std::max(k, 1.0f), std::memory_order_relaxed); }
namespace {
std::atomic<float> g_picture_squeeze{1.0f};
}  // namespace
void set_picture_squeeze(float k) { g_picture_squeeze.store(std::max(k, 1.0f), std::memory_order_relaxed); }
float hud_squeeze() { return g_hud_squeeze.load(std::memory_order_relaxed); }

// (set_hud_squeeze) a 2D primitive narrowed about the screen's centre. Left alone, besides what is not drawn into a
// screen: what is textured from one or from its depth buffer (the frame's copies, the post effects, the
// depth fog), what spans the screen's width or height (fades, fills in columns; not a picture a transfer loaded, the
// movies' and the front end's pages: those keep their shape), a line down a side, what is fogged or
// depth tested at the world's depths (its particles: the HUD's boxes are tested at the front; not the HUD's own
// elements, rc::hud_side_at), and the draw states whose primitives together reached past both of the screen's sides
// last frame (the fog: the world's effects the EE draws in pieces).
namespace {
// (testing, RAC2_MRP_FX_STATS=1: every 600 vsyncs, per effect producer, its primitives -- the VU1's, the EE's, sprites -- and those the
// 2D's rules narrowed)
struct FxStat {
    uint64_t prims = 0, vu = 0, sprites = 0, narrowed = 0, shaped = 0;
    double log_shape = 0;  // (each primitive's box, width over height in GS pixels: logs summed)
};
FxStat g_fx_stats[mrp::kFxKinds];
uint64_t g_fx_frames = 0;
const bool g_fx_stats_on = std::getenv("RAC2_MRP_FX_STATS") != nullptr;
}  // namespace

void Gs::squeeze_2d(Primitive& p) {
    if (g_fx_stats_on && fx_now_ < mrp::kFxKinds) {
        FxStat& st = g_fx_stats[fx_now_];
        ++st.prims;
        st.vu += vu_kick_ ? 1 : 0;
        st.sprites += p.type == 6 ? 1 : 0;
        if (p.v.size() >= 2) {
            float lo = p.v[0].x, hi = lo, top = p.v[0].y, bot = top;
            for (const Vertex& v : p.v) lo = std::min(lo, v.x), hi = std::max(hi, v.x), top = std::min(top, v.y), bot = std::max(bot, v.y);
            if (hi - lo > 0.5f && bot - top > 0.5f && hi - lo < 200.0f && bot - top < 200.0f) {
                ++st.shaped;
                st.log_shape += std::log(static_cast<double>((hi - lo) / (bot - top)));
            }
        }
        const float x0 = p.v.empty() ? 0.0f : p.v[0].x;
        squeeze_2d_(p);
        st.narrowed += !p.v.empty() && p.v[0].x != x0 ? 1 : 0;
        return;
    }
    squeeze_2d_(p);
}

void Gs::squeeze_2d_(Primitive& p) {
    // (an effect producer's primitive, the world's: projected in the frame's widened view, where the game put it -- mrp/fx_native.h)
    // -- unless it is 2D the level draws from those lists: a HUD element's (noted: its models, a lock-on box), or the EE's, not fogged,
    // its depth test off or always passing, all of it at the front (the door's hacking puzzle's banners and texts, Maktar's arena's
    // menus, from the d880 list: in a wide picture they were stretched). The world's own effects are VU1's, fogged, depth tested, or
    // (level 22's sprites, the only EE ones that always pass) at the world's depths.
    if (mrp::fx_world(fx_now_) && mrp::fx_native_on() && hud_side_ == 0) {
        const DrawState& s = p.st;
        bool front = !vu_kick_ && bits(s.prim, 5, 1) == 0 && (bits(s.test, 16, 1) == 0 || bits(s.test, 17, 2) == 1) && !p.v.empty();
        const uint32_t zpsm = bits(s.zbuf, 24, 4);
        const uint32_t zmax = zpsm == 0 ? 0xffffffffu : zpsm == 1 ? 0xffffffu : 0xffffu;
        for (const Vertex& v : p.v) front = front && v.z >= zmax - (zmax >> 8);
        if (!front) return;
    }
    const float k = g_hud_squeeze.load(std::memory_order_relaxed);
    if (k <= 1.0001f || (p.v.empty() && p.type != 9 && p.type != 10)) return;
    const DrawState& s = p.st;
    const uint32_t fbw = static_cast<uint32_t>((s.frame >> 16) & 0x3f);
    if (fbw != 8 && fbw != 10) return;  // not the screen (512 wide in the levels, 640 in the front end)
    if (vu_kick_) {  // a picture loaded into this buffer and the 3D drawn into it since: a frame now (sq_uploads_)
        const uint32_t at = static_cast<uint32_t>(s.frame & 0x1ff) * 32u, end = at + fbw * 32u * 14u;
        for (auto* list : {&sq_uploads_, &sq_uploads_last_})
            for (SqUpload& u : *list)
                if (u.first < end && at < u.end) u.drawn = true;
    }
    // A screen: drawn into with a full-height scissor (not a picture made off screen, the save's preview). Its blocks:
    // fbw pages across (64 x 32 pixels, 64 x 64 for a 16-bit format) by the scissor's height; its depth buffer's too
    // (read as a texture by the depth fog).
    const uint32_t rows = static_cast<uint32_t>(bits(s.scissor, 48, 11)) + 1;
    const uint32_t fbp = static_cast<uint32_t>(s.frame & 0x1ff) * 32u;
    if (rows >= 384)
        for (const auto [buf, psm] : {std::pair{s.frame, bits(s.frame, 24, 6)}, std::pair{s.zbuf, bits(s.zbuf, 24, 4) | 0x30}}) {
            const uint32_t page_h = (psm & 0xf) == 2 || (psm & 0xf) == 0xa ? 64 : 32;
            const uint32_t first = static_cast<uint32_t>(buf & 0x1ff) * 32u;
            const std::pair<uint32_t, uint32_t> screen{first, first + fbw * ((rows + page_h - 1) / page_h) * 32u};
            if (std::find(sq_screens_.begin(), sq_screens_.end(), screen) == sq_screens_.end()) sq_screens_.push_back(screen);
        }
    if (vu_kick_) return;
    const auto is_frame = [fbp](const std::pair<uint32_t, uint32_t>& b) { return b.first == fbp; };
    if (std::none_of(sq_screens_.begin(), sq_screens_.end(), is_frame) &&
        std::none_of(sq_screens_last_.begin(), sq_screens_last_.end(), is_frame))
        return;  // drawn off screen
    const float w = static_cast<float>(fbw * 64u);
    float lo = p.v[0].x, hi = p.v[0].x, top = p.v[0].y, bottom = p.v[0].y;
    for (const Vertex& v : p.v) {
        lo = std::min(lo, v.x);
        hi = std::max(hi, v.x);
        top = std::min(top, v.y);
        bottom = std::max(bottom, v.y);
    }
    // textured from a host -> local transfer loaded this frame or the last (sq_uploads_); a full-screen one is a picture
    bool uploaded = false, picture = false;
    if (bits(s.prim, 4, 1) != 0) {
        const uint32_t tbp = static_cast<uint32_t>(s.tex0 & 0x3fff), tbw = bits(s.tex0, 14, 6);
        for (const auto* list : {&sq_uploads_, &sq_uploads_last_})  // (loaded as the texture reads it: the same width)
            for (const SqUpload& u : *list)
                if (!u.drawn && u.dbw == tbw && tbp >= u.first && tbp < u.end) {
                    uploaded = true;
                    if (u.area >= 512u * 448u / 4u) picture = true;
                }
    }
    // clipped to a scissor narrower than the screen: a panel's (the map's sprite, wider than the screen, cut to its
    // panel), not a screen's effect whatever its extent
    const float x0 = static_cast<float>(bits(p.st.scissor, 0, 11)), x1 = static_cast<float>(bits(p.st.scissor, 16, 11)) + 1.0f;
    const bool panel = x0 > 0.0f || x1 < w;
    if (!panel && hud_side_ == 0) {
        const uint64_t key = (s.prim & 0x7ff) | (s.test & 0x7ffff) << 11 | (s.alpha & 0xff) << 30 | ((s.alpha >> 32) & 0xff) << 38;
        auto it = std::find_if(sq_now_.begin(), sq_now_.end(), [&](const SqState& q) { return q.key == key; });
        if (it == sq_now_.end()) sq_now_.push_back({key, lo, hi - w});
        else it->lo = std::min(it->lo, lo), it->hi = std::max(it->hi, hi - w);
        // (an uploaded texture keeps its shape: narrowed whatever its extent, the movies' strips, the front end's pages)
        const bool spread = !uploaded;
        if (spread && std::find(sq_across_.begin(), sq_across_.end(), key) != sq_across_.end()) return;
        if (spread && lo <= 1.0f && hi >= w - 1.0f) return;                              // across the whole width
        if (spread && top <= 1.0f && bottom >= static_cast<float>(rows) - 1.0f) return;  // or height (a fill in columns)
    }
    if (hi - lo < 1.0f && (hi <= 1.0f || lo >= w - 1.0f)) return;              // a line down a side
    if (bits(s.prim, 5, 1) != 0 && hud_side_ == 0) return;  // fogged: the world's (the 2D has no fog; Feltzin's ship's shield)
    if (bits(s.test, 16, 1) && bits(s.test, 17, 2) >= 2 && hud_side_ == 0) {  // depth tested: the world's, unless put in front of it
        // (or the HUD's: its 3D models, rc::hud_side_at)
        const uint32_t zpsm = bits(s.zbuf, 24, 4);
        const uint32_t zmax = zpsm == 0 ? 0xffffffffu : zpsm == 1 ? 0xffffffu : 0xffffu;
        for (const Vertex& v : p.v)
            if (v.z < zmax - (zmax >> 8)) return;
    }
    if (bits(s.prim, 4, 1) != 0) {
        const uint32_t tbp = static_cast<uint32_t>(s.tex0 & 0x3fff);
        if (!uploaded && hud_side_ == 0)  // (a texture uploaded into a screen's or zbuf's memory: narrowed as the 2D)
            for (const auto* list : {&sq_screens_, &sq_screens_last_})
                for (const auto& [first, end] : *list)
                    if (tbp >= first && tbp < end) return;
    }
    // (a picture to its own shape: set_picture_squeeze)
    const float c = w * 0.5f, inv = 1.0f / (picture ? g_picture_squeeze.load(std::memory_order_relaxed) : k);
    if (g_movie_fill.load(std::memory_order_relaxed) && bits(s.prim, 0, 3) == 6 && bits(s.prim, 4, 1) != 0 &&
        bottom - top >= static_cast<float>(rows) * 0.5f) {  // a strip of the movie's picture: zoomed, the width kept
        const float cy = static_cast<float>(rows) * 0.5f;
        for (Vertex& v : p.v) v.y = cy + (v.y - cy) * k;
        return;
    }
    // a HUD element anchored to a side: moved toward it, by whole pixels of the frame (as sharp)
    float dx = 0.0f;
    uint8_t side = hud_side_;
    if (side == 4) {  // (the ship's HUD, tools/recomp/fixes.py _ship_hud) each primitive's side from its place in the 4:3 frame
        const float fx = w / 512.0f, fy = static_cast<float>(rows) / 448.0f;
        // the top bar: its corners' boxes with their wings, cut where a wing meets the shield's frame (x 147, 365); the frame stays
        if (bottom <= 80.0f * fy)
            side = lo < 146.0f * fx && hi <= 170.0f * fx ? 1 : hi > 366.0f * fx && lo >= 342.0f * fx ? 2 : 0;
        else if (top >= 260.0f * fy)  // the bottom: the enemy and wave panels at the left, the radar at the right
            side = hi <= 256.0f * fx ? 1 : lo >= 256.0f * fx ? 2 : 0;
        else
            side = 0;  // (the middle: the reticle, the messages)
    }
    if (side == 1 || side == 2) {
        const float widen = std::min(g_hud_widen.load(std::memory_order_relaxed), k);
        dx = std::round(c * (widen - 1.0f) * inv) * (side == 1 ? -1.0f : 1.0f);
    } else if (side == 5) {  // a lock-on box: narrowed about its middle -- where the game put it, its shape kept
        const float cp = hud_middle_ * w / 512.0f;
        dx = cp - c - (cp - c) * inv;
    }
    for (Vertex& v : p.v) v.x = c + (v.x - c) * inv + dx;
    // its scissor with it, when narrower than the screen (a panel's text clipped to the panel)
    if (panel) {
        const auto nx0 = static_cast<uint64_t>(std::max(0.0f, std::floor(c + (x0 - c) * inv + dx)));
        const auto nx1 = static_cast<uint64_t>(std::max(0.0f, std::ceil(c + (x1 - c) * inv + dx) - 1.0f));
        p.st.scissor = (p.st.scissor & ~0x07ff07ffull) | (nx0 & 0x7ff) | (nx1 & 0x7ff) << 16;
    }
    // (a screen buffer into which narrowed 2D primitives have been drawn over an uploaded snapshot -- the pause menu's
    // background at 0x1e80 -- is a screen frame now, not an untouched 4:3 picture to be narrowed again when copied to display)
    const uint32_t end = fbp + fbw * 32u * 14u;
    for (auto* list : {&sq_uploads_, &sq_uploads_last_})
        for (SqUpload& u : *list)
            if (u.first < end && fbp < u.end) u.drawn = true;
}

void Gs::squeeze_frame() {
    ++g_fx_frames;
    if (g_fx_stats_on && g_fx_frames % 600 == 0) {
        for (uint8_t k = 0; k < mrp::kFxKinds; ++k) {
            const FxStat& st = g_fx_stats[k];
            if (st.prims != 0)
                std::fprintf(stderr, "[mrp-fx] %s: %llu primitives (%llu the VU1's, %llu sprites), %llu narrowed with the 2D; their boxes %.3f wide a pixel high\n",
                             mrp::fx_kind_name(k), (unsigned long long)st.prims, (unsigned long long)st.vu, (unsigned long long)st.sprites,
                             (unsigned long long)st.narrowed, st.shaped != 0 ? std::exp(st.log_shape / static_cast<double>(st.shaped)) : 0.0);
        }
        std::fill(std::begin(g_fx_stats), std::end(g_fx_stats), FxStat{});
    }
    sq_across_.clear();
    for (const SqState& q : sq_now_)
        if (q.lo < -1.0f && q.hi > 1.0f) sq_across_.push_back(q.key);
    sq_now_.clear();
    sq_screens_last_.swap(sq_screens_);
    sq_screens_.clear();
    sq_uploads_last_.swap(sq_uploads_);
    sq_uploads_.clear();
}


// the drawing state of a primitive kicked now (PRIM `prim`, context `ctx`, XYOFFSET `off`)
void Gs::fill_state(DrawState& s, uint64_t prim, int ctx, uint64_t off) const {
    s.prim = prim;
    s.tex0 = regs_[0x06 + ctx];
    s.clamp = regs_[0x08 + ctx];
    s.tex1 = regs_[0x14 + ctx];
    s.miptbp1 = regs_[0x34 + ctx];
    s.alpha = regs_[0x42 + ctx];
    s.test = regs_[0x47 + ctx];
    s.scissor = regs_[0x40 + ctx];
    s.fba = regs_[0x4a + ctx];
    s.frame = regs_[0x4c + ctx];
    s.zbuf = regs_[0x4e + ctx];
    s.texa = regs_[0x3b];
    s.colclamp = regs_[0x46];
    s.pabe = regs_[0x49];
    s.fogcol = regs_[0x3d];
    s.dthe = regs_[0x45];
    s.xyoffset = off;
}

// mipmapping (TEX1 MXL > 0, MMIN *_MIPMAP_*): the GS picks the level per pixel from its LOD (LCM 0: log2(1 / |Q|) << L + K,
// Q interpolated; LCM 1: K), rounded, clamped to MXL; level n's base / width from MIPTBP1 (levels 1..3), its size halved
// n times
bool Gs::mipmapped(const DrawState& s) {
    return std::min(bits(s.tex1, 2, 3), 3u) != 0 && !bits(s.prim, 8, 1) && bits(s.tex1, 6, 3) >= 2;
}
bool Gs::mip_two(uint64_t tex1) {  // (MMIN 3 / 5 blend the levels on both sides of the LOD: floor and floor + 1)
    const uint32_t mmin = bits(tex1, 6, 3);
    return mmin == 3 || mmin == 5;
}

// the level a vertex's Q picks (MMIN 3 / 5: its floor), memoized by TEX1 and Q's bits (a strip's vertices come back)
int Gs::mip_level(uint64_t tex1, float q) {
    uint32_t qb;
    std::memcpy(&qb, &q, 4);
    for (const LodMemo& m : lod_memo_)
        if (m.q == qb && m.tex1 == tex1) return m.level;
    const uint32_t mxl = std::min(bits(tex1, 2, 3), 3u);
    const float k = static_cast<float>(static_cast<int32_t>(bits(tex1, 32, 12) << 20) >> 20) / 16.0f;
    const bool two = mip_two(tex1);
    auto lod_calc = [&](float qq) {
        if (std::isnan(qq)) return 0.0f;
        const float lod = bits(tex1, 0, 1) != 0 ? k : std::log2(1.0f / std::max(std::fabs(qq), 1e-20f)) * static_cast<float>(1u << bits(tex1, 19, 2)) + k;
        if (std::isnan(lod) || lod <= 0.0f) return 0.0f;
        return std::min(lod, static_cast<float>(mxl));
    };
    auto level_of_lod = [&](float lod) { return two ? static_cast<int>(std::floor(lod)) : static_cast<int>(std::floor(lod + 0.5f)); };
    // the level only (not the LOD): log2 estimated (within 0.005), worked out exactly only when the estimate falls near a
    // level's boundary (or |q| below the 1e-20 floor; checked exact over 42M cases)
    const float scale = static_cast<float>(1u << bits(tex1, 19, 2));
    int level;
    const uint32_t ex = (qb >> 23) & 0xff;
    if (bits(tex1, 0, 1) != 0 || ex < 62 || ex == 0xff) {
        level = level_of_lod(lod_calc(q));
    } else {
        const uint32_t mb = (qb & 0x7fffffu) | 0x3f800000u;
        float m;
        std::memcpy(&m, &mb, 4);
        const float l2 = static_cast<float>(static_cast<int>(ex) - 127) + ((-0.34484843f * m + 2.02466578f) * m - 1.67487759f);
        const float est = -l2 * scale + k;
        const float edge = two ? est : est + 0.5f;  // (the boundaries at whole numbers)
        if (std::fabs(edge - std::nearbyint(edge)) < 0.01f * scale + 0.002f) level = level_of_lod(lod_calc(q));
        else level = level_of_lod(est <= 0.0f ? 0.0f : std::min(est, static_cast<float>(mxl)));
    }
    LodMemo& mm = lod_memo_[lod_next_++ & 3];
    mm = {tex1, qb, level};
    return level;
}

Gs::LodConst Gs::lod_const(uint64_t tex1) {
    LodConst c;
    c.tex1 = tex1;
    c.mxl = std::min(bits(tex1, 2, 3), 3u);
    c.k = static_cast<float>(static_cast<int32_t>(bits(tex1, 32, 12) << 20) >> 20) / 16.0f;
    c.two = mip_two(tex1);
    c.fixed = bits(tex1, 0, 1) != 0;
    c.scale = static_cast<float>(1u << bits(tex1, 19, 2));
    return c;
}
int Gs::mip_level_c(const LodConst& c, float q) {  // (mip_level's steps, as they are there)
    uint32_t qb;
    std::memcpy(&qb, &q, 4);
    auto lod_calc = [&](float qq) {
        if (std::isnan(qq)) return 0.0f;
        const float lod = c.fixed ? c.k : std::log2(1.0f / std::max(std::fabs(qq), 1e-20f)) * c.scale + c.k;
        if (std::isnan(lod) || lod <= 0.0f) return 0.0f;
        return std::min(lod, static_cast<float>(c.mxl));
    };
    auto level_of_lod = [&](float lod) { return c.two ? static_cast<int>(std::floor(lod)) : static_cast<int>(std::floor(lod + 0.5f)); };
    const uint32_t ex = (qb >> 23) & 0xff;
    if (c.fixed || ex < 62 || ex == 0xff) return level_of_lod(lod_calc(q));
    const uint32_t mb = (qb & 0x7fffffu) | 0x3f800000u;
    float m;
    std::memcpy(&m, &mb, 4);
    const float l2 = static_cast<float>(static_cast<int>(ex) - 127) + ((-0.34484843f * m + 2.02466578f) * m - 1.67487759f);
    const float est = -l2 * c.scale + c.k;
    const float edge = c.two ? est : est + 0.5f;
    if (std::fabs(edge - std::nearbyint(edge)) < 0.01f * c.scale + 0.002f) return level_of_lod(lod_calc(q));
    return level_of_lod(est <= 0.0f ? 0.0f : std::min(est, static_cast<float>(c.mxl)));
}

// TEX0 of mip level `level` (MIPTBP1's base / width, the size halved)
uint64_t Gs::mip_level_tex0(const DrawState& s, int level) {
    if (level == 0) return s.tex0;
    const uint32_t lv = static_cast<uint32_t>(level - 1);
    const uint64_t tbp = bits(s.miptbp1, static_cast<int>(20 * lv), 14), tbw = bits(s.miptbp1, static_cast<int>(20 * lv + 14), 6);
    const uint64_t tw = bits(s.tex0, 26, 4), th = bits(s.tex0, 30, 4);
    const uint64_t ntw = tw > lv + 1 ? tw - lv - 1 : 0, nth = th > lv + 1 ? th - lv - 1 : 0;
    return (s.tex0 & ~((0x3fffull) | (0x3full << 14) | (0xfull << 26) | (0xfull << 30))) | tbp | (tbw << 14) | (ntw << 26) | (nth << 30);
}

// a mipmapped primitive spanning levels lo..hi (before clamping): its levels' textures, TEX0 moved to level lo (p.tex left
// to the caller)
void Gs::mip_textures(Primitive& p, int lo, int hi) {
    DrawState& s = p.st;
    const int mxl = static_cast<int>(std::min(bits(s.tex1, 2, 3), 3u));
    lo = std::clamp(lo, 0, mxl);
    hi = std::clamp(hi, lo, mxl);
    p.mip_lo = lo;
    p.mip_n = hi - lo;
    for (int l = lo + 1; l <= hi; ++l) {
        const int idx = l - lo - 1;
        if (idx >= 0 && idx < 3) {
            p.mip_tex0[idx] = mip_level_tex0(s, l);
            p.mip_tex[idx] = texture_at_kick(p.mip_tex0[idx], s.texa);
        }
    }
    s.tex0 = mip_level_tex0(s, lo);
}

void Gs::sky_mark(std::shared_ptr<const mrp::SkyFrame> f) {
    if (f == sky_) return;
    flush_run();
    if (sky_ != nullptr) {  // (the sky's end: its primitives, with the states its triangles had)
        const std::shared_ptr<const mrp::SkyFrame> s = std::move(sky_);
        sky_.reset();
        mrp::sky_primitives(*s, sky_tex_ ? &sky_st_tex_ : nullptr, sky_flat_ ? &sky_st_flat_ : nullptr, sky_off_, sky_decodes_, [this](Primitive& p) {
            if (prim_sink_) {
                prim_sink_(p);
            } else {
                prims_.push_back(p);
            }
        });
    }
    sky_ = std::move(f);
    sky_tex_ = sky_flat_ = false;
    sky_decodes_.clear();
}

// a kicked primitive to the sink (a triangle: into the run, if it draws as the run does), or kept
void Gs::sink_prim(Primitive& p) {
    if (sky_ != nullptr && !p.vu && (p.type == 3 || p.type == 4)) {  // (the sky's triangles: their state kept, not drawn)
        const bool tme = bits(p.st.prim, 4, 1) != 0;
        if (tme && p.tex != nullptr && (sky_decodes_.empty() || sky_decodes_.back().first != p.st.tex0)) {
            bool have = false;
            for (const auto& [t0, img] : sky_decodes_) have = have || t0 == p.st.tex0;
            if (!have) sky_decodes_.emplace_back(p.st.tex0, p.tex);
        }
        if (!(tme ? sky_tex_ : sky_flat_)) {
            (tme ? sky_st_tex_ : sky_st_flat_) = p.st;
            (tme ? sky_tex_ : sky_flat_) = true;
            sky_off_ = p.st.xyoffset;
        }
        return;
    }
    // (the MRP's effects: the particle program's billboards -- two triangles sharing a diagonal -- are sized with the projection's
    // horizontal scale both ways, so a widened view shrank them in height as well (at 32:9 2.67 times smaller, at 16:9 1.33): each
    // quad's vertices put that much further from its centre vertically, its size the 4:3 frame's. Their places are the game's)
    if (p.fx == mrp::kFxParticles && p.vu && p.type == 3 && p.v.size() == 3 && mrp::fx_native_on() &&
        g_hud_squeeze.load(std::memory_order_relaxed) > 1.0001f) {
        auto same = [](const Vertex& a, const Vertex& b) { return a.x == b.x && a.y == b.y && a.z == b.z; };
        // (a billboard: its four corners at one depth; a quad laid in the world -- the ripples on the ground -- is projected already)
        const uint32_t z = p.v[0].z;
        if (part_open_ && same(part_.v[1], p.v[0]) && same(part_.v[2], p.v[1]) && part_.v[0].z == z && p.v[1].z == z && p.v[2].z == z) {
            const float k = g_hud_squeeze.load(std::memory_order_relaxed);
            const float cy = 0.5f * (p.v[0].y + p.v[1].y);  // (the shared diagonal's middle: the quad's centre)
            for (Vertex& v : part_.v) v.y = cy + (v.y - cy) * k;
            for (Vertex& v : p.v) v.y = cy + (v.y - cy) * k;
            part_open_ = false;
            emit_part();
            sink_prim_(p);
            return;
        }
        flush_part();  // (a triangle not of a quad: as it is)
        part_ = p;
        part_open_ = true;
        return;
    }
    flush_part();
    sink_prim_(p);
}

void Gs::flush_part() {
    if (!part_open_) return;
    part_open_ = false;
    emit_part();
}

// part_ to the sink through kick_ (sink_prim_ takes kick_'s storage for a run: std::swap(run_, kick_)), kick_ as it was after
void Gs::emit_part() {
    std::swap(kick_, part_);
    sink_prim_(kick_);
    std::swap(kick_, part_);
}

void Gs::sink_prim_(Primitive& p) {
    if (batch_runs_ && prim_sink_) {
                const bool same = run_open_ && p.type == 3 && run_.v.size() < kRunMax && std::memcmp(&run_.st, &p.st, sizeof(DrawState)) == 0 &&
                          run_.tex == p.tex && run_.mip_lo == p.mip_lo && run_.mip_n == p.mip_n &&
                          std::memcmp(run_.mip_tex0, p.mip_tex0, sizeof p.mip_tex0) == 0 && run_.mip_tex[0] == p.mip_tex[0] &&
                          run_.mip_tex[1] == p.mip_tex[1] && run_.mip_tex[2] == p.mip_tex[2] && run_.vu == p.vu &&
                          run_.vu_start == p.vu_start && run_.moby == p.moby && run_.sub == p.sub && run_.wide == p.wide &&
                          run_.fx == p.fx && run_.fx_id == p.fx_id && run_.clip == p.clip;
        if (same) {
            run_.v.insert(run_.v.end(), p.v.begin(), p.v.end());
        } else {
            flush_run();
            if (p.type == 3) {
                std::swap(run_, kick_);
                run_open_ = true;
            } else {
                prim_sink_(p);
            }
        }
    } else if (prim_sink_) {
        prim_sink_(p);
    } else {
        prims_.push_back(std::move(p));
    }
}

// (gif) a PACKED tag of ST, RGBAQ, XYZF2 vertices (the VU programs' triangle strips and lists), whole in this transfer: its
// triangles made at once, as vertex_kick makes them (the state, its textures and mip levels worked out once for the
// triangles that share them). `q` its first quadword.
void Gs::packed_tris(const uint8_t* q, uint32_t nloop) {
    const uint64_t prim = bits(regs_[0x1a], 0, 1) ? regs_[0x00] : (regs_[0x1b] & ~7ull) | (regs_[0x00] & 7);
    const int ctx = bits(prim, 9, 1);
    const uint64_t off = regs_[0x18 + ctx];
    const float ox = static_cast<float>(bits(off, 0, 16)), oy = static_cast<float>(bits(off, 32, 16));
    const bool strip = (regs_[0x00] & 7) == 4;
    fv_.resize(nloop);
    fadc_.resize(nloop);
    Vertex c = cur_;
    for (uint32_t i = 0; i < nloop; ++i, q += 48) {
        c.s = f32(r32(q));
        c.t = f32(r32(q + 4));
        c.q = f32(r32(q + 8));
        c.r = q[16];
        c.g = q[20];
        c.b = q[24];
        c.a = q[28];
        const uint32_t w2 = r32(q + 40), w3 = r32(q + 44);
        Vertex& v = fv_[i];
        v = c;
        v.x = (static_cast<float>(r32(q + 32) & 0xffff) - ox) / 16.0f;
        v.y = (static_cast<float>(r32(q + 36) & 0xffff) - oy) / 16.0f;
        v.z = (w2 >> 4) & 0xffffff;
        v.fog = (w3 >> 4) & 0xff;
        fadc_[i] = (w3 >> 15) & 1;
    }
    {
        const uint8_t* l = q - 48 + 16;
        cur_.s = c.s; cur_.t = c.t; cur_.q = c.q;
        cur_.r = c.r; cur_.g = c.g; cur_.b = c.b; cur_.a = c.a;
        regs_[0x01] = l[0] | (l[4] << 8) | (l[8] << 16) | (static_cast<uint64_t>(l[12]) << 24);
        if (reader_mode_ == 3) state_log_[0].push_back({0x101, regs_[0x01]});
    }
    const bool tme = bits(prim, 4, 1) != 0;
    const bool flat = !bits(prim, 3, 1);
    // (the state as a kick would fill it, for the mip check)
    DrawState st{};
    fill_state(st, prim, ctx, off);
    const bool mip = tme && mipmapped(st);
    const bool two = mip && mip_two(st.tex1);
    if (mip) {
        flv_.resize(nloop);
        for (uint32_t i = 0; i < nloop; ++i) flv_[i] = static_cast<int8_t>(mip_level(st.tex1, fv_[i].q));
    }
    const uint32_t ntri = strip ? (nloop >= 3 ? nloop - 2 : 0) : nloop / 3;
    int key_lo = -1, key_hi = -1;
    bool in_run = false;  // (the last triangle went into run_, made with key_lo / key_hi)
    int tex_n = 0;        // (texture_at_kick calls a triangle makes)
    for (uint32_t t = 0; t < ntri; ++t) {
        const uint32_t i = strip ? t : 3 * t;
        if (fadc_[i + 2]) continue;
        int lo = 0, hi = 0;
        if (mip) {
            lo = 3;
            for (uint32_t k = i; k < i + 3; ++k) {
                lo = std::min<int>(lo, flv_[k]);
                hi = std::max<int>(hi, two ? flv_[k] + 1 : flv_[k]);
            }
        }
        if (in_run && lo == key_lo && hi == key_hi && run_open_ && run_.v.size() < kRunMax) {
            if (reader_mode_ == 2) {  // (the check: this triangle as a primitive of its own)
                Primitive c;
                c.type = 3;
                c.st = run_.st;
                c.tex = run_.tex;
                c.tex_frame = run_.tex_frame;
                c.mip_lo = run_.mip_lo;
                c.mip_n = run_.mip_n;
                std::memcpy(c.mip_tex0, run_.mip_tex0, sizeof c.mip_tex0);
                c.vu = run_.vu;
                c.fx = run_.fx;
                c.v.assign(fv_.begin() + i, fv_.begin() + i + 3);
                if (flat)
                    for (Vertex& w : c.v) { w.r = fv_[i + 2].r; w.g = fv_[i + 2].g; w.b = fv_[i + 2].b; w.a = fv_[i + 2].a; }
                check_one(c);
            }
            const size_t at = run_.v.size();
            run_.v.insert(run_.v.end(), fv_.begin() + i, fv_.begin() + i + 3);
            if (flat)
                for (size_t k = at; k < at + 3; ++k) { run_.v[k].r = fv_[i + 2].r; run_.v[k].g = fv_[i + 2].g; run_.v[k].b = fv_[i + 2].b; run_.v[k].a = fv_[i + 2].a; }
            tex_uses_ += static_cast<uint64_t>(tex_n);
            if (sub_drop_) ++sub_dropped_;
            continue;
        }
        Primitive& p = kick_;
        p.tex_frame = false;
        p.st = st;
        p.tex.reset();
        p.mip_lo = p.mip_n = 0;
        for (int l = 0; l < 3; ++l) {
            p.mip_tex0[l] = 0;
            p.mip_tex[l].reset();
        }
        p.type = 3;
        p.v.assign(fv_.begin() + i, fv_.begin() + i + 3);
        tex_n = 0;
        if (tme) {
            if (mip) {
                mip_textures(p, lo, hi);
                tex_n += p.mip_n;
            }
            p.tex = texture_at_kick(p.st.tex0, p.st.texa);
            ++tex_n;
        }
        if (flat)
            for (Vertex& w : p.v) { w.r = p.v.back().r; w.g = p.v.back().g; w.b = p.v.back().b; w.a = p.v.back().a; }
        p.vu = vu_kick_;
        p.vu_start = vu_kick_ ? vu_start_ : 0;
        squeeze_2d(p);
        p.moby = moby_kick_;
        p.sub = sub_wide_ ? 1 : sub_drop_ ? 2 : 0;
        p.wide = sub_wide_;
        if (sub_drop_) ++sub_dropped_;
        p.fx = fx_now_;
        p.fx_id = fx_id_;
        if (reader_mode_ == 2) check_one(p);
        sink_prim(p);
        in_run = true;
        key_lo = lo;
        key_hi = hi;
    }
    // the vertices a slow kick would have left queued: a strip's last two, a list's unfinished triangle
    queue_.clear();
    const uint32_t keep = strip ? std::min(nloop, 2u) : nloop % 3;
    queue_.assign(fv_.end() - keep, fv_.end());
}

void Gs::tie_draw(const mrp::TieDraw* dp, uint32_t start) {
    const mrp::TieDraw& d = *dp;
    const mrp::TiePlan& pl = d.t->plan;
    if (mirror_ != nullptr) {  // (testing, RAC2_DUAL: the copy reads the packet)
        thread_local std::vector<uint8_t> pkt;
        pkt.resize(d.t->skel.size());
        mrp::tie_expand(d, pkt.data());
        if (d.t->moby) {  // (a moby chunk's packets, one after the other)
            uint32_t q = 0;
            for (const uint32_t n : d.t->packets) {
                mirror_->gif(pkt.data() + q * 16, n);
                q += n;
            }
        } else {
            mirror_->gif(pkt.data(), static_cast<uint32_t>(pkt.size() / 16));
        }
    }
    vu_kick_ = true;
    vu_start_ = start;
    const bool adc = ((d.fog >> 15) & 1) != 0;  // (every vertex's XYZF2: no triangle drawn)
    // (testing, RAC2_MRP_MOBY_DRAW=3) a moby chunk's primitives against those its packets make
    const bool check = d.t->moby && !adc && mrp::moby_draw_mode() == 3;
    thread_local std::vector<Primitive> made;
    if (check) {
        flush_run();
        moby_kicks(d, made);
    }
    thread_local std::vector<Primitive> drawn;
    drawn.clear();
    for (uint32_t gi = 0; gi < pl.groups.size(); ++gi) {
        const mrp::TieGroup& g = pl.groups[gi];
        for (uint32_t k = g.ad_first; k < g.ad_first + g.ad_n; ++k) write_reg(pl.ad[k].first, pl.ad[k].second);
        write_reg(0x00, g.prim);
        DrawState ws;  // (the MRP's native world: the group's state from the world's own registers)
        if (world_group_ != nullptr) world_group_(&d, nullptr, gi, ws);
        if (adc || g.strip_n == 0) continue;  // (no triangle drawn: no primitive, as a kick's)
        const uint64_t prim = bits(regs_[0x1a], 0, 1) ? regs_[0x00] : (regs_[0x1b] & ~7ull) | (regs_[0x00] & 7);
        const int ctx = bits(prim, 9, 1);
        Primitive& p = kick_;
        p.tex_frame = false;
        fill_state(p.st, prim, ctx, regs_[0x18 + ctx]);
        if (world_group_ != nullptr) {
            if (world_check_ != nullptr) world_check_(p.st, ws, 9);
            p.st = ws;
        }
        p.type = 9;
        p.v.clear();
        p.tex.reset();
        p.mip_lo = p.mip_n = 0;
        for (int l = 0; l < 3; ++l) {
            p.mip_tex0[l] = 0;
            p.mip_tex[l].reset();
        }
        if (bits(prim, 4, 1) != 0) {
            if (mipmapped(p.st)) {
                const int mxl = static_cast<int>(std::min(bits(p.st.tex1, 2, 3), 3u));
                int lo = 0, hi = mxl;
                double wlo, whi;
                if (d.t->moby) {
                    // (a moby chunk's) the levels its vertices' Q pick, as the packets' triangles do: a level no pixel picks is
                    // never read (the game uploads only the levels it draws with: a far moby's base level is someone else's)
                    float qlo, qhi;
                    if (mrp::moby_group_q(d, gi, qlo, qhi)) {
                        lo = mip_level(p.st.tex1, qhi);
                        hi = mip_level(p.st.tex1, qlo);
                        if (mip_two(p.st.tex1)) ++hi;
                    }
                } else if (mrp::tie_w_bounds(d, g, wlo, whi)) {
                    // the levels its vertices' Q may pick: Q = (s t q's z) / w, the level falling as |Q| grows
                    const double alo = wlo > 0 ? wlo : -whi, ahi = wlo > 0 ? whi : -wlo;  // (|w|)
                    const float qmin = static_cast<float>(g.sqlo / ahi * (1.0 - 1e-4)), qmax = static_cast<float>(g.sqhi / alo * (1.0 + 1e-4));
                    lo = mip_level(p.st.tex1, std::isfinite(qmax) ? qmax : 3.0e38f);
                    hi = mip_level(p.st.tex1, qmin);
                    if (mip_two(p.st.tex1)) ++hi;
                }
                mip_textures(p, lo, hi);
            }
            p.tex = texture_at_kick(p.st.tex0, p.st.texa);
        }
        p.vu = true;
        p.vu_start = start;
        p.moby = moby_kick_;
        p.sub = sub_wide_ ? 1 : sub_drop_ ? 2 : 0;
        p.wide = sub_wide_;
        if (sub_drop_) ++sub_dropped_;
        p.fx = fx_now_;
        p.fx_id = fx_id_;
        p.tie = dp;
        p.tie_group = gi;
        squeeze_2d(p);
        if (check) drawn.push_back(p);
        sink_prim(p);
        p.tie = nullptr;
    }
    queue_.clear();
    flush_run();
    vu_kick_ = false;
    if (check) moby_check(d, drawn, made);
}

void Gs::tie_draw_batch(const mrp::TieDraw* dp, uint32_t start) {
    const mrp::TieDraw& d = *dp;
    const mrp::TiePlan& pl = d.t->plan;
    const uint32_t n = static_cast<uint32_t>(d.batch.size());
    vu_kick_ = true;
    vu_start_ = start;
    thread_local std::vector<std::pair<int, int>> lv;  // (per instance the mip levels its vertices' Q may pick: tie_draw's)
    for (uint32_t gi = 0; gi < pl.groups.size(); ++gi) {
        const mrp::TieGroup& g = pl.groups[gi];
        for (uint32_t k = g.ad_first; k < g.ad_first + g.ad_n; ++k) write_reg(pl.ad[k].first, pl.ad[k].second);
        write_reg(0x00, g.prim);
        DrawState ws;  // (the group's state: the template's, the same for each instance)
        if (world_group_ != nullptr) world_group_(&d, nullptr, gi, ws);
        if (g.strip_n == 0) continue;
        const uint64_t prim = bits(regs_[0x1a], 0, 1) ? regs_[0x00] : (regs_[0x1b] & ~7ull) | (regs_[0x00] & 7);
        const int ctx = bits(prim, 9, 1);
        Primitive& p = kick_;
        p.tex_frame = false;
        fill_state(p.st, prim, ctx, regs_[0x18 + ctx]);
        if (world_group_ != nullptr) p.st = ws;
        p.type = 9;
        p.v.clear();
        const bool tme = bits(prim, 4, 1) != 0, mip = tme && mipmapped(p.st);
        lv.assign(n, {0, 0});
        if (mip) {
            const int mxl = static_cast<int>(std::min(bits(p.st.tex1, 2, 3), 3u));
            const LodConst lc = lod_const(p.st.tex1);
            for (uint32_t i = 0; i < n; ++i) {
                int lo = 0, hi = mxl;
                double wlo, whi;
                if (mrp::tie_w_bounds(*d.batch[i], g, wlo, whi)) {
                    const double alo = wlo > 0 ? wlo : -whi, ahi = wlo > 0 ? whi : -wlo;
                    const float qmin = static_cast<float>(g.sqlo / ahi * (1.0 - 1e-4)), qmax = static_cast<float>(g.sqhi / alo * (1.0 + 1e-4));
                    if (g_reader_fast) {
                        lo = mip_level_c(lc, std::isfinite(qmax) ? qmax : 3.0e38f);
                        hi = mip_level_c(lc, qmin);
                    } else {
                        lo = mip_level(p.st.tex1, std::isfinite(qmax) ? qmax : 3.0e38f);
                        hi = mip_level(p.st.tex1, qmin);
                    }
                    if (lc.two) ++hi;
                }
                lv[i] = {lo, hi};
            }
        }
        // a primitive per run of instances whose levels are the same (the textures as each instance's own primitive has them; the
        // state as the group's, each: the sink takes the primitive, squeeze_2d changes it)
        const DrawState st0 = p.st;
        for (uint32_t i0 = 0; i0 < n;) {
            uint32_t i1 = i0 + 1;
            while (i1 < n && lv[i1] == lv[i0]) ++i1;
            p.st = st0;
            p.type = 9;
            p.v.clear();
            p.tex_frame = false;
            p.tex.reset();
            p.mip_lo = p.mip_n = 0;
            for (int l = 0; l < 3; ++l) {
                p.mip_tex0[l] = 0;
                p.mip_tex[l].reset();
            }
            if (tme) {
                if (mip) mip_textures(p, lv[i0].first, lv[i0].second);
                p.tex = texture_at_kick(p.st.tex0, p.st.texa);
            }
            p.vu = true;
            p.vu_start = start;
            p.moby = moby_kick_;
            p.sub = sub_wide_ ? 1 : sub_drop_ ? 2 : 0;
            p.wide = sub_wide_;
            if (sub_drop_) ++sub_dropped_;
            p.fx = fx_now_;
            p.fx_id = fx_id_;
            const bool one = i1 - i0 == 1;
            p.tie = one ? d.batch[i0] : dp;
            p.tie_n = i1 - i0;
            p.tie_b0 = one ? 0 : i0;
            p.tie_group = gi;
            squeeze_2d(p);
            sink_prim(p);
            i0 = i1;
        }
        p.tie = nullptr;
        p.tie_n = 1;
        p.tie_b0 = 0;
    }
    queue_.clear();
    flush_run();
    vu_kick_ = false;
}

// (testing, RAC2_MRP_MOBY_DRAW=3) the primitives a moby chunk's packets make, kicked here (the registers, the queue, the
// counters and the sink put back after)
void Gs::moby_kicks(const mrp::TieDraw& d, std::vector<Primitive>& out) {
    out.clear();
    thread_local std::vector<uint8_t> pkt;
    pkt.resize(d.t->skel.size());
    mrp::tie_expand(d, pkt.data());
    uint64_t regs0[0x80];
    std::memcpy(regs0, regs_, sizeof regs0);
    const Vertex cur0 = cur_;
    const std::vector<Vertex> queue0 = queue_;
    const uint64_t tex_uses0 = tex_uses_, draw_uses0 = draw_uses_, sub_dropped0 = sub_dropped_;
    Gs* const mirror = mirror_;
    mirror_ = nullptr;
    PrimitiveSink sink = std::move(prim_sink_);
    prim_sink_ = [&out](const Primitive& p) { out.push_back(p); };
    uint32_t q = 0;
    for (const uint32_t n : d.t->packets) {
        gif(pkt.data() + q * 16, n);
        q += n;
    }
    flush_run();
    prim_sink_ = std::move(sink);
    std::memcpy(regs_, regs0, sizeof regs0);
    cur_ = cur0;
    queue_ = queue0;
    tex_uses_ = tex_uses0, draw_uses_ = draw_uses0, sub_dropped_ = sub_dropped0;
    mirror_ = mirror;
}

// (testing, RAC2_MRP_MOBY_DRAW=3) a moby chunk's type 9 primitives (their triangles as the drawing makes them) against those
// its packets make, triangle by triangle: the state, the textures, the vertices (not UV: ST's); a group's mip levels those of its
// triangles' runs, together (TEX0 and the textures then those of its lowest level)
void Gs::moby_check(const mrp::TieDraw& d, const std::vector<Primitive>& drawn, const std::vector<Primitive>& made) {
    struct Tri {
        const Primitive* p;
        const Vertex* v;
    };
    thread_local std::vector<Vertex> tv;
    thread_local std::vector<Tri> a, b;
    thread_local std::vector<size_t> at;
    tv.clear();
    at.clear();
    for (const Primitive& p : drawn) {
        thread_local std::vector<Vertex> t;
        mrp::tie_triangles(d, p.tie_group, p.st.xyoffset, bits(p.st.prim, 3, 1) == 0, t);
        at.push_back(tv.size());
        tv.insert(tv.end(), t.begin(), t.end());
    }
    a.clear();
    for (size_t i = 0; i < drawn.size(); ++i)
        for (size_t k = at[i]; k + 3 <= (i + 1 < drawn.size() ? at[i + 1] : tv.size()); k += 3) a.push_back(Tri{&drawn[i], &tv[k]});
    b.clear();
    for (const Primitive& p : made)
        for (size_t k = 0; p.type == 3 && k + 3 <= p.v.size(); k += 3) b.push_back(Tri{&p, &p.v[k]});
    auto same_v = [](const Vertex& u, const Vertex& v) {
        return std::memcmp(&u.x, &v.x, 8) == 0 && u.z == v.z && u.r == v.r && u.g == v.g && u.b == v.b && u.a == v.a &&
               std::memcmp(&u.q, &v.q, 12) == 0 && u.fog == v.fog;
    };
    const bool all_tris = std::all_of(made.begin(), made.end(), [](const Primitive& p) { return p.type == 3; });
    const char* bad = a.size() != b.size() || !all_tris ? "count" : nullptr;
    size_t i = 0;
    for (; bad == nullptr && i < a.size(); ++i) {
        const Primitive &x = *a[i].p, &y = *b[i].p;
        const bool same_mip = x.mip_lo == y.mip_lo && x.mip_n == y.mip_n;
        DrawState xs = x.st;
        if (!same_mip) xs.tex0 = y.st.tex0;
        if (std::memcmp(&xs, &y.st, sizeof(DrawState)) != 0) bad = "state";
        else if (x.mip_lo > y.mip_lo || x.mip_lo + x.mip_n < y.mip_lo + y.mip_n) bad = "mip levels";
        else if (same_mip && (x.tex != y.tex || std::memcmp(x.mip_tex0, y.mip_tex0, sizeof x.mip_tex0) != 0 || x.mip_tex[0] != y.mip_tex[0] ||
                              x.mip_tex[1] != y.mip_tex[1] || x.mip_tex[2] != y.mip_tex[2]))
            bad = "texture";
        else if (x.vu != y.vu || x.moby != y.moby || x.sub != y.sub || x.wide != y.wide || x.fx != y.fx || x.fx_id != y.fx_id || x.vu_start != y.vu_start)
            bad = "flags";
        else if (!same_v(a[i].v[0], b[i].v[0]) || !same_v(a[i].v[1], b[i].v[1]) || !same_v(a[i].v[2], b[i].v[2]))
            bad = "vertices";
    }
    static std::atomic<uint64_t> checked{0}, nbad{0};
    const uint64_t n = ++checked;
    if (bad != nullptr && ++nbad <= 16)
        std::fprintf(stderr, "[mrp-moby] chunk (template %u) differs (%s): %zu triangles drawn, %zu from its packets; triangle %zu\n", d.t->id, bad,
                     a.size(), b.size(), i > 0 ? i - 1 : 0);
    if ((n & (n - 1)) == 0 && n >= 1024)
        std::fprintf(stderr, "[mrp-moby] %llu chunks checked against their packets' primitives, %llu different\n", static_cast<unsigned long long>(n),
                     static_cast<unsigned long long>(nbad.load()));
}

void Gs::tfrag_draw(const std::shared_ptr<const mrp::TfragDraw>& dp, uint32_t start) {
    const mrp::TfragDraw& d = *dp;
    const mrp::TfragLayout& l = d.l;
    if (mirror_ != nullptr) {  // (testing, RAC2_DUAL: the copy reads the packets)
        thread_local std::vector<mrp::TfragPacket> pk;
        if (mrp::tfrag_expand(d.r, pk))
            for (const mrp::TfragPacket& q : pk) mirror_->gif(reinterpret_cast<const uint8_t*>(q.q.data()), static_cast<uint32_t>(q.q.size() / 4));
    }
    vu_kick_ = true;
    vu_start_ = start;
    // (the levels its vertices' Q may pick: Q = C0.x / w, s t q's z 1)
    double wlo = 0, whi = 0;
    const bool wb = mrp::tfrag_w_bounds(d.r, wlo, whi);
    float c0x;
    std::memcpy(&c0x, &d.r.consts[0], 4);
    for (uint32_t gi = 0; gi < l.groups.size(); ++gi) {
        const mrp::TfragGroup& g = l.groups[gi];
        if (l.tex_pre) write_reg(0x00, l.tex_prim);
        for (uint32_t k = 0; k < 5; ++k) {
            const uint8_t* q = reinterpret_cast<const uint8_t*>(&d.r.image[(g.tex + k) * 4]);
            write_reg(q[8], r64(q));
        }
        write_reg(0x00, l.strip_prim);
        DrawState ws;  // (the MRP's native world: the group's state from the world's own registers)
        if (world_group_ != nullptr) world_group_(nullptr, &d, gi, ws);
        if (g.ntri == 0) continue;
        const uint64_t prim = bits(regs_[0x1a], 0, 1) ? regs_[0x00] : (regs_[0x1b] & ~7ull) | (regs_[0x00] & 7);
        const int ctx = bits(prim, 9, 1);
        Primitive& p = kick_;
        p.tex_frame = false;
        fill_state(p.st, prim, ctx, regs_[0x18 + ctx]);
        if (world_group_ != nullptr) {
            if (world_check_ != nullptr) world_check_(p.st, ws, 10);
            p.st = ws;
        }
        p.type = 10;
        p.v.clear();
        p.tex.reset();
        p.mip_lo = p.mip_n = 0;
        for (int k = 0; k < 3; ++k) {
            p.mip_tex0[k] = 0;
            p.mip_tex[k].reset();
        }
        if (bits(prim, 4, 1) != 0) {
            if (mipmapped(p.st)) {
                const int mxl = static_cast<int>(std::min(bits(p.st.tex1, 2, 3), 3u));
                int lo = 0, hi = mxl;
                if (wb) {
                    const double alo = wlo > 0 ? wlo : -whi, ahi = wlo > 0 ? whi : -wlo;  // (|w|)
                    const float qmin = static_cast<float>(std::fabs(c0x) / ahi * (1.0 - 1e-4)), qmax = static_cast<float>(std::fabs(c0x) / alo * (1.0 + 1e-4));
                    lo = mip_level(p.st.tex1, std::isfinite(qmax) ? qmax : 3.0e38f);
                    hi = mip_level(p.st.tex1, qmin);
                    if (mip_two(p.st.tex1)) ++hi;
                }
                mip_textures(p, lo, hi);
            }
            p.tex = texture_at_kick(p.st.tex0, p.st.texa);
        }
        p.vu = true;
        p.vu_start = start;
        p.moby = false;
        p.sub = sub_wide_ ? 1 : sub_drop_ ? 2 : 0;
        p.wide = sub_wide_;
        if (sub_drop_) ++sub_dropped_;
        p.fx = fx_now_;
        p.fx_id = fx_id_;
        p.tfrag = dp;
        p.tie_group = gi;
        squeeze_2d(p);
        sink_prim(p);
        p.tfrag.reset();
    }
    queue_.clear();
    flush_run();
    vu_kick_ = false;
}

// (testing: RAC2_PACKED_TRIS=2) packed_tris against the quadword loop: the primitives each hands over, the run left open,
// the vertices left queued and the current vertex compared; the quadword loop's kept
void Gs::packed_tris_check(const uint8_t* q, uint32_t nloop) {
    struct Out {
        std::vector<Primitive> prims;
        Primitive run;
        bool run_open = false;
        std::vector<Vertex> queue;
        Vertex cur;
        uint64_t rgbaq = 0, tex_uses = 0, sub_dropped = 0;
    };
    const Vertex cur0 = cur_;
    const uint64_t rgbaq0 = regs_[0x01], tex_uses0 = tex_uses_, sub_dropped0 = sub_dropped_;
    const std::vector<Vertex> queue0 = queue_;
    const Primitive run0 = run_;
    const bool run_open0 = run_open_;
    PrimitiveSink sink = std::move(prim_sink_);
    auto take = [&](Out& o) {
        o.run = run_;
        o.run_open = run_open_;
        o.queue = queue_;
        o.cur = cur_;
        o.rgbaq = regs_[0x01];
        o.tex_uses = tex_uses_;
        o.sub_dropped = sub_dropped_;
    };
    Out fast, slow;
    prim_sink_ = [&](const Primitive& p) { fast.prims.push_back(p); };
    packed_tris(q, nloop);
    take(fast);
    cur_ = cur0;
    regs_[0x01] = rgbaq0;
    tex_uses_ = tex_uses0;
    sub_dropped_ = sub_dropped0;
    queue_ = queue0;
    run_ = run0;
    run_open_ = run_open0;
    prim_sink_ = [&](const Primitive& p) { slow.prims.push_back(p); };
    for (uint32_t k = 0; k < 3 * nloop; ++k) packed(q + 16 * k, bits(tag_regs_, static_cast<int>(4 * (k % 3)), 4));
    take(slow);
    prim_sink_ = std::move(sink);
    auto same_v = [](const Vertex& a, const Vertex& b) {
        return std::memcmp(&a.x, &b.x, 8) == 0 && a.z == b.z && a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a &&
               std::memcmp(&a.q, &b.q, 12) == 0 && std::memcmp(&a.u, &b.u, 8) == 0 && a.fog == b.fog;
    };
    auto same_vs = [&](const std::vector<Vertex>& a, const std::vector<Vertex>& b) {
        if (a.size() != b.size()) return false;
        for (size_t k = 0; k < a.size(); ++k)
            if (!same_v(a[k], b[k])) return false;
        return true;
    };
    auto same_p = [&](const Primitive& a, const Primitive& b) {
        return a.type == b.type && std::memcmp(&a.st, &b.st, sizeof(DrawState)) == 0 && same_vs(a.v, b.v) && a.tex == b.tex && a.mip_lo == b.mip_lo &&
               a.mip_n == b.mip_n && std::memcmp(a.mip_tex0, b.mip_tex0, sizeof a.mip_tex0) == 0 && a.mip_tex[0] == b.mip_tex[0] &&
               a.mip_tex[1] == b.mip_tex[1] && a.mip_tex[2] == b.mip_tex[2] && a.vu == b.vu && a.moby == b.moby && a.wide == b.wide &&
               a.sub == b.sub && a.vu_start == b.vu_start && a.fx == b.fx && a.fx_id == b.fx_id;
    };
    const char* bad = nullptr;
    if (fast.prims.size() != slow.prims.size()) bad = "count";
    for (size_t k = 0; !bad && k < fast.prims.size(); ++k)
        if (!same_p(fast.prims[k], slow.prims[k])) bad = "primitive";
    if (!bad && (fast.run_open != slow.run_open || (slow.run_open && !same_p(fast.run, slow.run)))) bad = "run";
    if (!bad && !same_vs(fast.queue, slow.queue)) bad = "queue";
    if (!bad && !same_v(fast.cur, slow.cur)) bad = "cur";
    if (!bad && (fast.rgbaq != slow.rgbaq || fast.tex_uses != slow.tex_uses || fast.sub_dropped != slow.sub_dropped)) bad = "counters";
    static long checks = 0, nbad = 0, tris = 0;
    ++checks;
    tris += nloop;
    if (bad && ++nbad < 20)
        std::fprintf(stderr, "[packed-check] differs (%s): prim %llx nloop %u, %zu / %zu primitives\n", bad, static_cast<unsigned long long>(regs_[0x00]),
                     nloop, fast.prims.size(), slow.prims.size());
    if ((checks & (checks - 1)) == 0) std::fprintf(stderr, "[packed-check] %ld tags (%ld vertices) checked, %ld different\n", checks, tris, nbad);
    for (Primitive& p : slow.prims) prim_sink_(p);
}

// a kicked primitive's textures, its state and vertices made: mipmapped, the levels its vertices span (the draw picks per pixel);
// else its texture as the local memory holds it now -- or none, read by the backend from a frame it holds
void Gs::kick_textures(Primitive& p, bool frame_hook) {
    const DrawState& s = p.st;
    if (bits(s.prim, 4, 1) == 0) return;
    if (mipmapped(s)) {
        const bool two = mip_two(s.tex1);
        int lo = 3, hi = 0;
        for (const Vertex& v : p.v) {
            const int a = mip_level(s.tex1, v.q);
            lo = std::min(lo, a);
            hi = std::max(hi, two ? a + 1 : a);
        }
        mip_textures(p, lo, hi);
    }
    // (a texture the backend reads from a frame it holds: not decoded -- a frame's 512 x 448 pixels, again whenever an upload changed
    // the memory)
    if (frame_hook && g_tex_frame_hook != nullptr && !mipmapped(s) && g_tex_frame_hook(s.tex0)) p.tex_frame = true;
    else p.tex = texture_at_kick(s.tex0, s.texa);
}


// (the MRP's 2D) the reader's primitive into the sink, in the place of the replica's (kick_'s storage, as sink_prim takes it)
void Gs::emit_2d(Primitive& p) {
    if (scr_prim_ >= 0) screen_picture();
    std::swap(kick_, p);
    sink_prim(kick_);
    std::swap(kick_, p);
}

// (testing, the MRP's 2D, mode 2) the replica's primitive against the reader's first not compared yet: every field the drawing reads
void Gs::check_one(const Primitive& p) {
    ++check_n_[0];
    if (check_q_.empty()) {
        ++check_n_[3];
        return;
    }
    const Primitive r = std::move(check_q_.front());
    check_q_.erase(check_q_.begin());
    auto same_v = [](const Vertex& a, const Vertex& b) {
        return a.x == b.x && a.y == b.y && a.z == b.z && a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a && a.fog == b.fog &&
               (a.q == b.q || (a.q != a.q && b.q != b.q)) && (a.s == b.s || (a.s != a.s && b.s != b.s)) && (a.t == b.t || (a.t != a.t && b.t != b.t)) &&
               a.u == b.u && a.v == b.v;
    };
    const char* what = nullptr;
    if (r.type != p.type) what = "type";
    else if (std::memcmp(&r.st, &p.st, sizeof(DrawState)) != 0) what = "state";
    else if (r.v.size() != p.v.size()) what = "vertices";
    else if (r.tex_frame != p.tex_frame || r.mip_lo != p.mip_lo || r.mip_n != p.mip_n || std::memcmp(r.mip_tex0, p.mip_tex0, sizeof r.mip_tex0) != 0) what = "texture";
    else if ((r.tex == nullptr) != (p.tex == nullptr) || (r.tex != nullptr && r.tex != p.tex && (r.tex->w != p.tex->w || r.tex->h != p.tex->h || r.tex->px != p.tex->px)))
        what = "texels";
    else if (r.fx != p.fx || r.vu != p.vu) what = "marks";
    else
        for (size_t i = 0; i < p.v.size() && what == nullptr; ++i)
            if (!same_v(r.v[i], p.v[i])) what = "a vertex";
    if (what == nullptr) return;
    if (++check_n_[1] <= 20) {
        std::fprintf(stderr, "[mrp-2d] check: %s differs: the reader's type %d prim %llx tex0 %llx (%zu vertices", what, r.type,
                     (unsigned long long)r.st.prim, (unsigned long long)r.st.tex0, r.v.size());
        if (!r.v.empty()) std::fprintf(stderr, " %.2f,%.2f", r.v[0].x, r.v[0].y);
        std::fprintf(stderr, "), the replica's type %d prim %llx tex0 %llx (%zu vertices", p.type, (unsigned long long)p.st.prim,
                     (unsigned long long)p.st.tex0, p.v.size());
        if (!p.v.empty()) std::fprintf(stderr, " %.2f,%.2f", p.v[0].x, p.v[0].y);
        std::fprintf(stderr, ")\n");
    }
}

void Gs::vertex_kick(const Vertex& vin, bool draw) {
    const uint64_t prim = bits(regs_[0x1a], 0, 1) ? regs_[0x00] : (regs_[0x1b] & ~7ull) | (regs_[0x00] & 7);
    const int ctx = bits(prim, 9, 1);
    const uint64_t off = regs_[0x18 + ctx];
    Vertex v = vin;
    v.x = (v.x - static_cast<float>(bits(off, 0, 16))) / 16.0f;
    v.y = (v.y - static_cast<float>(bits(off, 32, 16))) / 16.0f;
    queue_.push_back(v);
    const int type = bits(regs_[0x00], 0, 3);
    int need = 0, assembled = 0;
    switch (type) {
    case 0: need = 1; assembled = 0; break;
    case 1: case 2: need = 2; assembled = 1; break;
    case 3: case 4: case 5: need = 3; assembled = 3; break;
    case 6: need = 2; assembled = 6; break;
    default: queue_.clear(); return;
    }
    if (static_cast<int>(queue_.size()) < need) return;
    if (draw && type != 0 && reader_mode_ == 1) draw = false;  // (the MRP's reader: its primitive drawn instead)
    if (draw && type != 0) {
        if (scr_prim_ >= 0) screen_picture();  // (the frame's picture put back before this primitive)
        // (with a sink, one primitive reused: its vertices' storage kept, no allocation per kick)
        Primitive local;
        Primitive& p = prim_sink_ ? kick_ : local;
        p.tex_frame = false;
        if (prim_sink_) {
            p.st = DrawState{};
            p.tex.reset();
            p.mip_lo = p.mip_n = 0;
            for (int l = 0; l < 3; ++l) {
                p.mip_tex0[l] = 0;
                p.mip_tex[l].reset();
            }
        }
        p.type = assembled;
        DrawState& s = p.st;
        fill_state(s, prim, ctx, off);
        p.v.assign(queue_.end() - need, queue_.end());
        kick_textures(p);
        if (!bits(prim, 3, 1))  // flat: the last vertex's colour
            for (Vertex& w : p.v) { w.r = p.v.back().r; w.g = p.v.back().g; w.b = p.v.back().b; w.a = p.v.back().a; }
        p.vu = vu_kick_;
        p.vu_start = vu_kick_ ? vu_start_ : 0;
        squeeze_2d(p);
        p.moby = moby_kick_;
        // a substituted range: both kept, marked (the drawing takes the projected 3D from the substitute, the 2D from the
        // real range: gs_draw.cpp)
        p.sub = sub_wide_ ? 1 : sub_drop_ ? 2 : 0;
        p.wide = sub_wide_;
        if (sub_drop_) ++sub_dropped_;
        p.fx = fx_now_;
        p.fx_id = fx_id_;
        if (reader_mode_ == 2) check_one(p);
        sink_prim(p);
    }
    switch (type) {
    case 2: queue_.erase(queue_.begin(), queue_.end() - 1); break;
    case 4: queue_.erase(queue_.begin()); break;
    case 5: queue_.erase(queue_.begin() + 1); break;
    default: queue_.clear(); break;
    }
}

bool g_xfer_trace = false;
RaceCheck g_race_check = nullptr;
int g_packed_tris = std::getenv("RAC2_PACKED_TRIS") == nullptr ? 1 : std::atoi(std::getenv("RAC2_PACKED_TRIS"));  // (testing: 0 the quadword loop, 2 both, compared)
bool Gs::packed_ok() const { return g_packed_tris != 0 && batch_runs_ && prim_sink_ && scr_prim_ < 0; }
namespace {
UploadHook g_upload_hook = nullptr;
UploadDoneHook g_upload_done_hook = nullptr;
}  // namespace

void Gs::write_reg(uint32_t reg, uint64_t v) {
    reg &= 0x7f;
    if (reader_ != nullptr && !reading_gif_) reader_->reg(*this, reg, v);  // (a write not of the GIF data: the records', the hand-offs)
    if (reader_mode_ == 3 && reading_gif_) state_log_[0].push_back({reg, v});
    regs_[reg] = v;
    switch (reg) {
    case 0x00: queue_.clear(); break;  // PRIM
    case 0x01:
        cur_.r = bits(v, 0, 8); cur_.g = bits(v, 8, 8); cur_.b = bits(v, 16, 8); cur_.a = bits(v, 24, 8);
        cur_.q = f32(bits(v, 32, 32));
        break;
    case 0x02: cur_.s = f32(bits(v, 0, 32)); cur_.t = f32(bits(v, 32, 32)); break;
    case 0x03: cur_.u = bits(v, 0, 14) / 16.0f; cur_.v = bits(v, 16, 14) / 16.0f; break;
    case 0x0a: cur_.fog = bits(v, 56, 8); break;
    case 0x04: case 0x0c: {  // XYZF2 / XYZF3
        Vertex k = cur_;
        k.x = static_cast<float>(bits(v, 0, 16)); k.y = static_cast<float>(bits(v, 16, 16)); k.z = bits(v, 32, 24); k.fog = bits(v, 56, 8);
        vertex_kick(k, reg == 0x04);
        break;
    }
    case 0x05: case 0x0d: {  // XYZ2 / XYZ3
        Vertex k = cur_;
        k.x = static_cast<float>(bits(v, 0, 16)); k.y = static_cast<float>(bits(v, 16, 16)); k.z = bits(v, 32, 32);
        vertex_kick(k, reg == 0x05);
        break;
    }
    case 0x53:  // TRXDIR: host -> local
        flush_run();
        if (g_xfer_trace)
            std::fprintf(stderr, "[xfer] dir %u bitbltbuf %016llx trxpos %016llx trxreg %016llx (after %zu prims)\n",
                         static_cast<unsigned>(bits(v, 0, 2)), (unsigned long long)regs_[0x50], (unsigned long long)regs_[0x51],
                         (unsigned long long)regs_[0x52], prims_.size());
        if (bits(v, 0, 2) == 0) {
            xfer_ = true; xx_ = 0; xy_ = 0; xpend_.clear();
            if (g_upload_hook != nullptr) {  // (first: a drawing on another thread finishes what comes before)
                const uint64_t bb = regs_[0x50], pos = regs_[0x51], rg = regs_[0x52];
                g_upload_hook(bits(bb, 32, 14), bits(bb, 48, 6), bits(bb, 56, 6), bits(pos, 32, 11), bits(pos, 48, 11), bits(rg, 0, 12),
                              bits(rg, 32, 12));
            }
            ++gen_;
            if (scr_bw_ != 0) screen_transfer(bits(regs_[0x50], 32, 14));
            {  // (squeeze_2d) a picture's blocks: the rows of pages (32 blocks each) its rectangle's rows are in
                const uint64_t bb = regs_[0x50];
                const uint32_t dbp = bits(bb, 32, 14), dbw = std::max(1u, bits(bb, 48, 6)), psm = bits(bb, 56, 6) & 0xf;
                const uint32_t page_w = psm == 3 || psm == 4 ? 128 : 64, page_h = psm == 4 ? 128 : psm == 0 || psm == 1 ? 32 : 64;
                const uint32_t y0 = bits(regs_[0x51], 48, 11), y1 = y0 + bits(regs_[0x52], 32, 12);
                const uint32_t per_row = (dbw * 64u + page_w - 1) / page_w * 32u;
                // the transfers into one buffer this frame together (the same DBW, blocks that meet: a movie's
                // macroblocks, a row at a time), in a frame's format (32 or 24 bits): a picture's when they cover at
                // least a quarter of a 512 x 448 screen, not a texture's or a font's (an 8-bit sky's: Oozla's stars)
                const uint32_t area = bits(regs_[0x52], 0, 12) * (y1 - y0);
                const uint32_t first = dbp + y0 / page_h * per_row, end = dbp + (y1 + page_h - 1) / page_h * per_row;
                auto it = std::find_if(sq_uploads_.begin(), sq_uploads_.end(),
                                       [&](const SqUpload& u) { return psm <= 1 && u.dbw == dbw && first <= u.end && end >= u.first; });
                if (it != sq_uploads_.end()) it->first = std::min(it->first, first), it->end = std::max(it->end, end), it->area += area;
                else if (y1 > y0 && psm <= 1 && sq_uploads_.size() < 256) sq_uploads_.push_back({dbp, dbw, first, end, area});
            }
        }
        else {
            xfer_ = false;
            if (bits(v, 0, 2) == 1) start_image_read();
        }
        break;
    case 0x61: ++finish_count_; break;  // FINISH
    default: break;
    }
}

void Gs::start_image_read() {
    const uint64_t bb = regs_[0x50], pos = regs_[0x51], rg = regs_[0x52];
    const uint32_t sbp = bits(bb, 0, 14), sbw = bits(bb, 16, 6), spsm = bits(bb, 24, 6);
    const uint32_t sx = bits(pos, 0, 11), sy = bits(pos, 16, 11);
    const uint32_t w = bits(rg, 0, 12), h = bits(rg, 32, 12);
    if (StoreImageHook hook = store_image_hook()) hook(sbp, sbw, spsm);
    rd_.clear();
    rd_pos_ = 0;
    uint32_t nib = 0;
    bool half = false;
    for (uint32_t y = 0; y < h; ++y)
        for (uint32_t x = 0; x < w; ++x) {
            const uint32_t v = read_pixel(spsm, sbp, sbw, (sx + x) % 2048, (sy + y) % 2048);
            switch (spsm) {
            case CT32: for (int b = 0; b < 4; ++b) rd_.push_back(static_cast<uint8_t>(v >> (8 * b))); break;
            case CT24: for (int b = 0; b < 3; ++b) rd_.push_back(static_cast<uint8_t>(v >> (8 * b))); break;
            case CT16: case CT16S: rd_.push_back(static_cast<uint8_t>(v)); rd_.push_back(static_cast<uint8_t>(v >> 8)); break;
            case T8: case T8H: rd_.push_back(static_cast<uint8_t>(v)); break;
            default:  // 4 bit: two pixels a byte, the first in the low half
                if (!half) nib = v & 0xf;
                else rd_.push_back(static_cast<uint8_t>(nib | ((v & 0xf) << 4)));
                half = !half;
                break;
            }
        }
    rd_.resize((rd_.size() + 15) & ~size_t{15}, 0);
    rd_left_ = rd_.size();
}

uint32_t Gs::read_image(uint8_t* dst, uint32_t qwc) {
    const uint32_t n = static_cast<uint32_t>(std::min<size_t>(qwc, rd_left_ / 16));
    std::memcpy(dst, rd_.data() + rd_pos_, n * 16);
    rd_pos_ += n * 16;
    rd_left_ -= n * 16;
    return n;
}

namespace {
// (image_data_fast's T8 columns) four rows of 16 bytes, `rows` apart, into a column's 64 bytes: out[perm[r * 16 + x]] = row r's byte x
void column8_scalar(const uint8_t* src, uint32_t rows, const uint8_t* perm, uint8_t* out) {
    for (uint32_t r = 0; r < 4; ++r)
        for (uint32_t k = 0; k < 16; ++k) out[perm[r * 16 + k]] = src[r * rows + k];
}
// the same by byte shuffles: each 16 bytes of the column the OR of the four rows shuffled (`masks`: [k][r], 0x80 for a byte from
// another row)
#if defined(__aarch64__) || defined(__arm64__)
#define RAC2_COLUMN8_TARGET
#else
#define RAC2_COLUMN8_TARGET __attribute__((target("ssse3")))
#endif
RAC2_COLUMN8_TARGET void column8_shuffle(const uint8_t* src, uint32_t rows, const uint8_t (*masks)[4][16], uint8_t* out) {
    __m128i r[4];
    for (uint32_t j = 0; j < 4; ++j) r[j] = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src + j * rows));
    for (uint32_t k = 0; k < 4; ++k) {
        __m128i v = _mm_shuffle_epi8(r[0], _mm_loadu_si128(reinterpret_cast<const __m128i*>(masks[k][0])));
        for (uint32_t j = 1; j < 4; ++j) v = _mm_or_si128(v, _mm_shuffle_epi8(r[j], _mm_loadu_si128(reinterpret_cast<const __m128i*>(masks[k][j]))));
        _mm_store_si128(reinterpret_cast<__m128i*>(out + 16 * k), v);
    }
}
bool column8_shuffles() {
#if defined(__aarch64__) || defined(__arm64__)
    return true;
#else
    static const bool on = __builtin_cpu_supports("ssse3");
    return on;
#endif
}
}  // namespace

// image_data's writes by format: each pixel compared and written in place, the bytes changed noted once (as write_pixel's
// one-by-one notes would leave them: one range, from the lowest to the highest byte changed).
bool Gs::image_data_fast(const uint8_t* p, uint32_t n) {
    const uint64_t bb = regs_[0x50], pos = regs_[0x51], rg = regs_[0x52];
    const uint32_t dbp = bits(bb, 32, 14), dbw = bits(bb, 48, 6), dpsm = bits(bb, 56, 6);
    const uint32_t sx = bits(pos, 32, 11), sy = bits(pos, 48, 11);
    const uint32_t w = bits(rg, 0, 12), h = bits(rg, 32, 12);
    uint8_t* m = vram_.data();
    uint32_t lo = 0xffffffffu, hi = 0;
    auto byte = [&](uint32_t a, uint8_t v) {
        if (m[a] != v) {
            m[a] = v;
            lo = std::min(lo, a);
            hi = std::max(hi, a + 1);
        }
    };
    switch (dpsm) {
    case CT32: {
        // (in runs along a row within one block's 8-pixel column row: addr32's base once a run)
        const uint32_t ppr = std::max(1u, dbw);
        for (uint32_t i = 0; i + 4 <= n && xy_ < h;) {
            const uint32_t x = (sx + xx_) % 2048, y = (sy + xy_) % 2048;
            const uint32_t run = std::min({w - xx_, 8 - x % 8, (n - i) / 4});
            const uint32_t px = x % 64, py = y % 32, by = py % 8;
            const uint32_t base = dbp * 64 + (x / 64 + (y / 32) * ppr) * 2048 + BLOCK32[py / 8][px / 8] * 64 + (by / 2) * 16;
            const uint8_t* col = COL32[by % 2] + px % 8;
            for (uint32_t k = 0; k < run; ++k, i += 4) {
                const uint32_t a = ((base + col[k]) * 4) & (VRAM - 1);
                if (std::memcmp(&m[a], p + i, 4) != 0) {
                    std::memcpy(&m[a], p + i, 4);
                    lo = std::min(lo, a);
                    hi = std::max(hi, a + 4);
                }
            }
            if ((xx_ += run) == w) { xx_ = 0; ++xy_; }
        }
        break;
    }
    case CT16:
    case CT16S: {
        // (in runs along a row within one block's 16 pixels)
        const bool sw = dpsm == CT16S;
        const uint32_t ppr = std::max(1u, dbw);
        for (uint32_t i = 0; i + 2 <= n && xy_ < h;) {
            const uint32_t x = (sx + xx_) % 2048, y = (sy + xy_) % 2048;
            const uint32_t run = std::min({w - xx_, 16 - x % 16, (n - i) / 2});
            const uint32_t px = x % 64, py = y % 64;
            const uint32_t base = dbp * 128 + (x / 64 + (y / 64) * ppr) * 4096 + (sw ? BLOCK16S : BLOCK16)[py / 8][px / 16] * 128;
            const uint8_t* pix = PIX16[py % 8] + px % 16;
            for (uint32_t k = 0; k < run; ++k, i += 2) {
                const uint32_t a = ((base + pix[k]) * 2) & (VRAM - 1);
                if (m[a] != p[i] || m[a + 1] != p[i + 1]) {
                    m[a] = p[i];
                    m[a + 1] = p[i + 1];
                    lo = std::min(lo, a);
                    hi = std::max(hi, a + 2);
                }
            }
            if ((xx_ += run) == w) { xx_ = 0; ++xy_; }
        }
        break;
    }
    case T8: {
        // (in runs along a row within one block's 16 pixels: addr8's base once a run)
        const uint32_t ppr = std::max(1u, dbw / 2);
        uint32_t i = 0;
        // (whole columns first: four rows of 16 pixels are one column's 64 bytes of a block, PIX8's rows 4c .. 4c + 3. Each is made
        // apart, then compared and written 16 bytes at a time, the bytes changed found from the comparison's mask: the uploads
        // write mostly T8 textures, about half their bytes different, which byte by byte the branch mispredicted)
        if (xx_ == 0 && sx % 16 == 0 && w % 16 == 0) {
            static const auto perm = [] {
                std::array<std::array<uint8_t, 64>, 2> t{};
                for (uint32_t c = 0; c < 2; ++c)
                    for (uint32_t r = 0; r < 4; ++r)
                        for (uint32_t x = 0; x < 16; ++x) t[c][r * 16 + x] = static_cast<uint8_t>(PIX8[4 * c + r][x] - 64 * c);
                return t;
            }();
            struct Masks {
                uint8_t m[2][4][4][16];
            };
            static const Masks masks = [] {
                Masks t;
                std::memset(t.m, 0x80, sizeof t.m);
                for (uint32_t c = 0; c < 2; ++c)
                    for (uint32_t r = 0; r < 4; ++r)
                        for (uint32_t x = 0; x < 16; ++x) {
                            const uint32_t at = perm[c][r * 16 + x];
                            t.m[c][at / 16][r][at % 16] = static_cast<uint8_t>(x);
                        }
                return t;
            }();
            const bool shuffles = column8_shuffles();
            while (xy_ + 4 <= h && (sy + xy_) % 4 == 0 && i + 4ull * w <= n) {
                const uint32_t y = (sy + xy_) % 2048, py = y % 64, c = (py % 16) / 4;
                const uint8_t* pc = perm[c & 1].data();
                for (uint32_t xs = 0; xs < w; xs += 16) {
                    const uint32_t x = (sx + xs) % 2048, px = x % 128;
                    const uint32_t base = dbp * 256 + (x / 128 + (y / 64) * ppr) * 8192 + BLOCK32[py / 16][px / 16] * 256;
                    const uint32_t at = (base & (VRAM - 1)) + c * 64;
                    alignas(16) uint8_t col[64];
                    if (shuffles) column8_shuffle(p + i + xs, w, masks.m[c & 1], col);
                    else column8_scalar(p + i + xs, w, pc, col);
                    for (uint32_t k = 0; k < 4; ++k) {
                        uint8_t* d = m + at + 16 * k;
                        const __m128i nv = _mm_load_si128(reinterpret_cast<const __m128i*>(col + 16 * k));
                        const __m128i ov = _mm_loadu_si128(reinterpret_cast<const __m128i*>(d));
                        const uint32_t ch = ~static_cast<uint32_t>(_mm_movemask_epi8(_mm_cmpeq_epi8(nv, ov))) & 0xffffu;
                        if (ch == 0) continue;
                        _mm_storeu_si128(reinterpret_cast<__m128i*>(d), nv);
                        const uint32_t a = at + 16 * k;
                        lo = std::min(lo, a + static_cast<uint32_t>(__builtin_ctz(ch)));
                        hi = std::max(hi, a + 32 - static_cast<uint32_t>(__builtin_clz(ch)));
                    }
                }
                i += 4 * w;
                xy_ += 4;
            }
        }
        for (; i < n && xy_ < h;) {
            const uint32_t x = (sx + xx_) % 2048, y = (sy + xy_) % 2048;
            const uint32_t run = std::min({w - xx_, 16 - x % 16, n - i});
            const uint32_t px = x % 128, py = y % 64;
            const uint32_t base = dbp * 256 + (x / 128 + (y / 64) * ppr) * 8192 + BLOCK32[py / 16][px / 16] * 256;
            const uint8_t* pix = PIX8[py % 16] + px % 16;
            for (uint32_t k = 0; k < run; ++k, ++i) byte((base + pix[k]) & (VRAM - 1), p[i]);
            if ((xx_ += run) == w) { xx_ = 0; ++xy_; }
        }
        break;
    }
    case T4: {
        // (in runs along a row within one block's 32 pixels; nibble j of the data: byte j / 2, the low half first)
        const uint32_t ppr = std::max(1u, dbw / 2);
        const uint32_t nn = 2 * n;
        for (uint32_t j = 0; j < nn && xy_ < h;) {
            const uint32_t x = (sx + xx_) % 2048, y = (sy + xy_) % 2048;
            const uint32_t run = std::min({w - xx_, 32 - x % 32, nn - j});
            const uint32_t px = x % 128, py = y % 128;
            const uint32_t base = dbp * 512 + (x / 128 + (y / 128) * ppr) * 16384 + BLOCK16[py / 16][px / 32] * 512;
            const uint16_t* pix = PIX4[py % 16] + px % 32;
            for (uint32_t k = 0; k < run; ++k, ++j) {
                const uint32_t v = (j & 1) ? p[j >> 1] >> 4 : p[j >> 1] & 0xfu;
                const uint32_t a = (base + pix[k]) & (VRAM * 2 - 1);
                const uint8_t b = m[a >> 1];
                byte(a >> 1, (a & 1) ? static_cast<uint8_t>((b & 0x0f) | (v << 4)) : static_cast<uint8_t>((b & 0xf0) | v));
            }
            if ((xx_ += run) == w) { xx_ = 0; ++xy_; }
        }
        break;
    }
    case T8H:
    case T4HL:
    case T4HH: {
        // (CT32's layout, the pixel's top byte: in runs as CT32's; T4H*: nibble j of the data, byte j / 2, the low half first)
        const uint32_t ppr = std::max(1u, dbw);
        const bool four = dpsm != T8H, high = dpsm == T4HH;
        const uint32_t nn = four ? 2 * n : n;
        for (uint32_t j = 0; j < nn && xy_ < h;) {
            const uint32_t x = (sx + xx_) % 2048, y = (sy + xy_) % 2048;
            const uint32_t run = std::min({w - xx_, 8 - x % 8, nn - j});
            const uint32_t px = x % 64, py = y % 32, by = py % 8;
            const uint32_t base = dbp * 64 + (x / 64 + (y / 32) * ppr) * 2048 + BLOCK32[py / 8][px / 8] * 64 + (by / 2) * 16;
            const uint8_t* col = COL32[by % 2] + px % 8;
            for (uint32_t k = 0; k < run; ++k, ++j) {
                const uint32_t a = (((base + col[k]) * 4) & (VRAM - 1)) + 3;
                if (!four) {
                    byte(a, p[j]);
                } else {
                    const uint32_t v = (j & 1) ? p[j >> 1] >> 4 : p[j >> 1] & 0xfu;
                    const uint8_t b = m[a];
                    byte(a, high ? static_cast<uint8_t>((b & 0x0f) | (v << 4)) : static_cast<uint8_t>((b & 0xf0) | v));
                }
            }
            if ((xx_ += run) == w) { xx_ = 0; ++xy_; }
        }
        break;
    }
    default: return false;  // (CT24: its pixels straddle the transfers)
    }
    if (hi > lo) {
        if (draw_open_) wr_open_ = draw_open_ = false;
        note_change(lo, hi - lo);
    }
    return true;
}

void Gs::image_data(const uint8_t* p, uint32_t n) {
    if (reader_mode_ == 3 && reading_gif_ && !parsing_for_reader_) {
        uint64_t h = 0xcbf29ce484222325ull;
        for (uint32_t i = 0; i < n; ++i) h = (h ^ p[i]) * 0x100000001b3ull;
        state_log_[0].push_back({0x200u | (n << 12), h});
    }
    if (!xfer_) return;
    if (g_xfer_trace && xx_ == 0 && xy_ == 0) {
        const uint8_t* ram = ee_detail::g_ram;
        std::fprintf(stderr, "[xfer] data at ee %08llx (%u bytes)\n",
                     static_cast<unsigned long long>(p >= ram && p < ram + 0x2000000 ? p - ram : 0xffffffffull), n);
    }
    const uint64_t bb = regs_[0x50], pos = regs_[0x51], rg = regs_[0x52];
    const uint32_t dbp = bits(bb, 32, 14), dbw = bits(bb, 48, 6), dpsm = bits(bb, 56, 6);
    const uint32_t sx = bits(pos, 32, 11), sy = bits(pos, 48, 11);
    const uint32_t w = bits(rg, 0, 12), h = bits(rg, 32, 12);
    if (w == 0 || h == 0) return;
    static const bool check = std::getenv("RAC2_GS_CHECK") != nullptr && std::atoi(std::getenv("RAC2_GS_CHECK")) == 2;  // (testing: the fast loops against write_pixel)
    if (check && !vundo_on_) {
        const std::vector<uint8_t> v0 = vram_;
        const auto log0 = wr_log_;
        const uint64_t seq0 = wr_seq_;
        const bool wo0 = wr_open_, do0 = draw_open_;
        const uint32_t xx0 = xx_, xy0 = xy_;
        if (image_data_fast(p, n)) {
            const std::vector<uint8_t> v1 = vram_;
            const auto log1 = wr_log_;
            const uint32_t xx1 = xx_, xy1 = xy_;
            vram_ = v0; wr_log_ = log0; wr_seq_ = seq0; wr_open_ = wo0; draw_open_ = do0; xx_ = xx0; xy_ = xy0;
            auto put2 = [&](uint32_t v) {
                if (xy_ >= h) return;
                write_pixel(dpsm, dbp, dbw, (sx + xx_) % 2048, (sy + xy_) % 2048, v);
                if (++xx_ == w) { xx_ = 0; ++xy_; }
            };
            if (dpsm == CT32) { for (uint32_t i = 0; i + 4 <= n; i += 4) put2(r32(p + i)); }
            else if (dpsm == CT16 || dpsm == CT16S) { for (uint32_t i = 0; i + 2 <= n; i += 2) put2(p[i] | (p[i + 1] << 8)); }
            else if (dpsm == T8 || dpsm == T8H) { for (uint32_t i = 0; i < n; ++i) put2(p[i]); }
            else { for (uint32_t i = 0; i < n; ++i) { put2(p[i] & 0xf); put2(p[i] >> 4); } }
            bool same = vram_ == v1 && xx_ == xx1 && xy_ == xy1 && wr_log_.size() == log1.size();
            for (size_t i = 0; same && i < log1.size(); ++i) same = wr_log_[i].lo == log1[i].lo && wr_log_[i].hi == log1[i].hi && wr_log_[i].seq == log1[i].seq;
            static long checks = 0, bad = 0;
            ++checks;
            if (!same && ++bad < 20) std::fprintf(stderr, "[gs-check] image_data psm %x: fast loop differs\n", dpsm);
            if ((checks & (checks - 1)) == 0) std::fprintf(stderr, "[gs-check] image_data: %ld checked, %ld different\n", checks, bad);
            if (xy_ >= h) end_upload();
            return;
        }
    } else if (!vundo_on_ && image_data_fast(p, n)) {
        if (xy_ >= h) end_upload();
        return;
    }
    auto put = [&](uint32_t v) {
        if (xy_ >= h) return;
        write_pixel(dpsm, dbp, dbw, (sx + xx_) % 2048, (sy + xy_) % 2048, v);
        if (++xx_ == w) { xx_ = 0; ++xy_; }
    };
    if (dpsm == CT32) { for (uint32_t i = 0; i + 4 <= n; i += 4) put(r32(p + i)); }
    else if (dpsm == CT16 || dpsm == CT16S) { for (uint32_t i = 0; i + 2 <= n; i += 2) put(p[i] | (p[i + 1] << 8)); }
    else if (dpsm == T8 || dpsm == T8H) { for (uint32_t i = 0; i < n; ++i) put(p[i]); }
    else if (dpsm == T4 || dpsm == T4HL || dpsm == T4HH) { for (uint32_t i = 0; i < n; ++i) { put(p[i] & 0xf); put(p[i] >> 4); } }
    else if (dpsm == CT24) {
        xpend_.insert(xpend_.end(), p, p + n);
        size_t i = 0;
        for (; i + 3 <= xpend_.size(); i += 3) put(xpend_[i] | (xpend_[i + 1] << 8) | (xpend_[i + 2] << 16));
        xpend_.erase(xpend_.begin(), xpend_.begin() + static_cast<long>(i));
    }
    if (xy_ >= h) end_upload();
}

void Gs::packed(const uint8_t* q, uint32_t d) {
    const uint32_t w0 = r32(q), w1 = r32(q + 4), w2 = r32(q + 8), w3 = r32(q + 12);
    switch (d) {
    case 0x0: write_reg(0x00, w0 & 0x7ff); break;
    case 0x1:
        cur_.r = w0 & 0xff; cur_.g = w1 & 0xff; cur_.b = w2 & 0xff; cur_.a = w3 & 0xff;
        regs_[0x01] = (w0 & 0xff) | ((w1 & 0xff) << 8) | ((w2 & 0xff) << 16) | (static_cast<uint64_t>(w3 & 0xff) << 24);
        if (reader_mode_ == 3) state_log_[0].push_back({0x101, regs_[0x01]});
        break;
    case 0x2: cur_.s = f32(w0); cur_.t = f32(w1); cur_.q = f32(w2); break;
    case 0x3: cur_.u = (w0 & 0x3fff) / 16.0f; cur_.v = (w1 & 0x3fff) / 16.0f; break;
    case 0x4: case 0xc: {
        Vertex k = cur_;
        k.x = static_cast<float>(w0 & 0xffff); k.y = static_cast<float>(w1 & 0xffff); k.z = (w2 >> 4) & 0xffffff; k.fog = (w3 >> 4) & 0xff;
        vertex_kick(k, d == 0x4 && !((w3 >> 15) & 1));
        break;
    }
    case 0x5: case 0xd: {
        Vertex k = cur_;
        k.x = static_cast<float>(w0 & 0xffff); k.y = static_cast<float>(w1 & 0xffff); k.z = w2;
        vertex_kick(k, d == 0x5 && !((w3 >> 15) & 1));
        break;
    }
    case 0xa: cur_.fog = (w3 >> 4) & 0xff; break;
    case 0xe: write_reg(q[8], r64(q)); break;
    case 0xf: break;
    default: write_reg(d, r64(q)); break;  // TEX0 / CLAMP: the register's own layout
    }
}

// GIF data, a quadword at a time: a tag and its data may arrive in separate transfers (an
// IMAGE tag in a CNT, its pixels in the next REF), so the tag in progress is kept.
bool Gs::gif_chain_end() {
    bool dropped = false;
    if (tag_path_ == 1) {
        if (tag_flg_ == 2 && tag_left_ != 0) tag_left_ = 0, dropped = true;
    } else if (path_tags_[1].flg == 2 && path_tags_[1].left != 0) {
        path_tags_[1].left = 0, dropped = true;
    }
    if (reader_ != nullptr && reader_->drop_image(1)) dropped = true;
    if (dropped) {
        static int said = 0;
        if (said++ < 4) std::fprintf(stderr, "[gs] a VIF1 chain ended with PATH2's IMAGE tag waiting for its data: dropped\n");
    }
    return dropped;
}

void Gs::gif(const uint8_t* p, uint32_t qwc) {
    gif_switch_path(gif_tag_path());
    if (mirror_ != nullptr) mirror_->gif(p, qwc);
    if (world_gif_ != nullptr) world_gif_(p, qwc);
    reading_gif_ = true;
    if (reader_mode_ == 1) {  // (the MRP's reader parses in the replica's place: its writes and uploads made here through parsed_*)
        parsing_for_reader_ = true;
        reader_->data(*this, p, qwc, vu_kick_);
        parsing_for_reader_ = false;
        reading_gif_ = false;
        flush_run();
        return;
    }
    uint32_t fed = 0;  // (the reader's: the quadwords handed to it so far, a tag's span at a time)
    for (uint32_t i = 0; i < qwc; ++i) {
        const uint8_t* q = p + i * 16;
        if (reader_ != nullptr && i >= fed) {
            uint32_t n;
            if (tag_left_ == 0) {  // (a tag and its data)
                const uint64_t lo = r64(q);
                const uint32_t nl = bits(lo, 0, 15), fl = bits(lo, 58, 2), nr = bits(lo, 60, 4) == 0 ? 16 : bits(lo, 60, 4);
                n = 1 + (fl == 0 ? nl * nr : fl == 1 ? (nl * nr + 1) / 2 : nl);
            } else {  // (the tag's data left)
                n = tag_flg_ == 1 ? (tag_left_ + 1) / 2 : tag_left_;
            }
            n = std::max(1u, std::min(n, qwc - i));
            reader_->data(*this, q, n, vu_kick_);
            fed = i + n;
        }
        if (tag_left_ == 0) {
            const uint64_t lo = r64(q), hi = r64(q + 8);
            const uint32_t nloop = bits(lo, 0, 15);
            tag_flg_ = bits(lo, 58, 2);
            tag_nreg_ = bits(lo, 60, 4);
            if (tag_nreg_ == 0) tag_nreg_ = 16;
            tag_regs_ = hi;
            tag_reg_ = 0;
            if (tag_flg_ == 0 && bits(lo, 46, 1)) write_reg(0x00, bits(lo, 47, 11));
            // the data's size: PACKED nloop x nreg quadwords, REGLIST nloop x nreg double words, IMAGE nloop quadwords
            tag_left_ = tag_flg_ == 0 ? nloop * tag_nreg_ : tag_flg_ == 1 ? nloop * tag_nreg_ : nloop;
            // ST, RGBAQ, XYZF2 vertices of a VU program's triangles, all here: made at once
            if (tag_flg_ == 0 && tag_nreg_ == 3 && (tag_regs_ & 0xfff) == 0x412 && nloop != 0 && g_packed_tris && batch_runs_ && prim_sink_ && reader_mode_ != 1 &&
                vu_kick_ && scr_prim_ < 0 && queue_.empty() && ((regs_[0x00] & 7) == 3 || (regs_[0x00] & 7) == 4) &&
                static_cast<uint64_t>(i) + 1 + 3ull * nloop <= qwc) {
                if (g_packed_tris == 2) packed_tris_check(q + 16, nloop);
                else packed_tris(q + 16, nloop);
                i += 3 * nloop;
                tag_left_ = 0;
            }
            continue;
        }
        if (tag_flg_ == 0) {
            packed(q, bits(tag_regs_, static_cast<int>(4 * tag_reg_), 4));
            tag_reg_ = (tag_reg_ + 1) % tag_nreg_;
            --tag_left_;
        } else if (tag_flg_ == 1) {
            for (int h = 0; h < 2 && tag_left_ != 0; ++h) {
                const uint32_t d = bits(tag_regs_, static_cast<int>(4 * tag_reg_), 4);
                if (d != 0xe && d != 0xf) write_reg(d, r64(q + 8 * h));
                tag_reg_ = (tag_reg_ + 1) % tag_nreg_;
                --tag_left_;
            }
        } else {  // IMAGE: the tag's quadwords in this transfer at once
            const uint32_t run = std::min(tag_left_, qwc - i);
            image_data(q, run * 16);
            tag_left_ -= run;
            i += run - 1;
        }
    }
    reading_gif_ = false;
    if (reader_mode_ == 3) {  // (testing: the replica's writes and uploads in this transfer against the reader's)
        const auto& a = state_log_[0];
        const auto& b = state_log_[1];
        const size_t n = std::max(a.size(), b.size());
        state_n_[0] += n;
        for (size_t i = 0; i < n; ++i)
            if (i >= a.size() || i >= b.size() || a[i].r != b[i].r || a[i].v != b[i].v) {
                if (++state_n_[1] <= 20)
                    std::fprintf(stderr, "[mrp-2d] state check: write %zu of %zu / %zu: the replica's %x = %llx, the reader's %x = %llx\n", i, a.size(), b.size(),
                                 i < a.size() ? a[i].r : 0xffffu, i < a.size() ? (unsigned long long)a[i].v : 0ull, i < b.size() ? b[i].r : 0xffffu,
                                 i < b.size() ? (unsigned long long)b[i].v : 0ull);
                break;
            }
        state_log_[0].clear();
        state_log_[1].clear();
    }
    flush_run();
}

void Gs::parsed_reg(uint32_t r, uint64_t v) {
    if (reader_mode_ == 3) {
        state_log_[1].push_back({r & 0x7f, v});
        return;
    }
    r &= 0x7f;
    if (r == 0x04 || r == 0x0c || r == 0x05 || r == 0x0d) {  // (a vertex: the register, no kick -- the reader's)
        regs_[r] = v;
        return;
    }
    write_reg(r, v);
}
void Gs::parsed_rgbaq(uint64_t v) {
    if (reader_mode_ == 3) {
        state_log_[1].push_back({0x101, v});
        return;
    }
    regs_[0x01] = v;
}
void Gs::parsed_image(const uint8_t* p, uint32_t bytes) {
    if (reader_mode_ == 3) {
        uint64_t h = 0xcbf29ce484222325ull;
        for (uint32_t i = 0; i < bytes; ++i) h = (h ^ p[i]) * 0x100000001b3ull;
        state_log_[1].push_back({0x200u | (bytes << 12), h});
        return;
    }
    image_data(p, bytes);
}

void Gs::vif_stream(const uint8_t* p, uint32_t n, bool) {
    uint32_t i = 0;
    while (i + 4 <= n) {
        i = vif_code(p, i, n);
        if (i == UINT32_MAX) return;
    }
}

uint32_t Gs::vif_code(const uint8_t* p, uint32_t i, uint32_t n) {
    const uint32_t code = r32(p + i);
    i += 4;
    const uint32_t cmd = (code >> 24) & 0x7f, imm = code & 0xffff;
    static const bool vif_trace = std::getenv("RAC2_VIF_TRACE") != nullptr;  // testing: the VIF1 codes
    if (vif_trace) std::fprintf(stderr, "[VIF1] %08x\n", code);
    static const bool mark_trace = std::getenv("RAC2_VU1_TRACE") != nullptr;  // testing: the passes' MARKs in the VU1 trace
    if (mark_trace && cmd == 0x07) std::fprintf(stderr, "[VU1] MARK %04x\n", imm);
    if (dry_) return UINT32_MAX;  // (host, a skipped tag: its VIF codes and data are not processed)
    if (cmd == 0x50 || cmd == 0x51) {  // DIRECT / DIRECTHL: GIF data (qwords)
        const uint32_t q = imm == 0 ? 65536 : imm;
        i = (i + 15) & ~15u;
        const uint32_t take = std::min(q * 16, n - std::min(n, i));
        if (gif_out_ != nullptr) {
            gif_out_(p + i, take / 16, false, kGifPath2);
        } else {
            gif_path_ = 1;
            gif(p + i, take / 16);
            gif_path_ = 2;
        }
        i += q * 16;
    } else {  // the VU1 side (cycle, masks, UNPACK, MPG, double buffer, program starts)
        vu1::Vu1& vu = vu1::vu1_global();
        const uint32_t nb = vu1::vif_data_bytes(vu, code);
        if (nb == 0 || i + nb <= n) vu1::vif1_command(vu, code, p + i, [this](const uint8_t* d, uint32_t q) {
            // (the start, and above it the program's index: RAC2_PASS_STATS)
            const uint32_t tag = vu1::g_last_start | vu1::g_last_prog << 12;
            if (gif_out_ != nullptr) gif_out_(d, q, true, tag);
            else gif_kicked(d, q, true, tag);
        });
        i += nb;
    }
    // NOP, MSKPATH3, MARK, FLUSH*: nothing to do
    return i;
}

bool Gs::vif1_packet_split(const uint8_t* tag16, const uint8_t* p, uint32_t n) {
    // the stream is the tag's 16 bytes then p's n: its codes at 0, 4, 8 have no data (else false: the one at 8 would take it from the
    // tag's last word on); the one at 12 has its data -- DIRECT's from 16, aligned -- in p
    const uint32_t c8 = r32(tag16 + 8), cmd8 = (c8 >> 24) & 0x7f;
    if (r32(tag16) != 0 || r32(tag16 + 4) != 0 || (cmd8 != 0x50 && cmd8 != 0x51 && vu1::vif_data_bytes(vu1::vu1_global(), c8) != 0)) return false;
    if (cmd8 == 0x50 || cmd8 == 0x51) {  // (DIRECT at 8: its data aligned to 16, p's)
        if (vif_code(tag16, 0, 16) == UINT32_MAX || vif_code(tag16, 4, 16) == UINT32_MAX) return true;
        // (vif_code over the tag alone would clip the data to it: the code at 8 run on a stream of its own whose data is p's)
        alignas(16) uint8_t one[16] = {};
        std::memcpy(one + 12, &c8, 4);
        thread_local std::vector<uint8_t> v;
        v.assign(one, one + 16);
        v.insert(v.end(), p, p + n);  // (rare: not seen in RC2's chains -- put together)
        const uint32_t i = vif_code(v.data(), 12, static_cast<uint32_t>(v.size()));
        if (i != UINT32_MAX && i < v.size()) vif_stream(v.data() + i, static_cast<uint32_t>(v.size() - i), true);
        return true;
    }
    for (uint32_t k = 0; k < 12; k += 4)
        if (vif_code(tag16, k, 16) == UINT32_MAX) return true;
    // the code at 12, its data p's: vif_code over a stream whose code sits just before p (the code copied into a quadword whose last
    // word it is, the data read from p -- vif_code reads p + i on for the data and checks i + nb against n)
    const uint32_t c12 = r32(tag16 + 12), cmd12 = (c12 >> 24) & 0x7f, imm12 = c12 & 0xffff;
    static const bool vif_trace = std::getenv("RAC2_VIF_TRACE") != nullptr;
    if (vif_trace) std::fprintf(stderr, "[VIF1] %08x\n", c12);
    static const bool mark_trace = std::getenv("RAC2_VU1_TRACE") != nullptr;
    if (mark_trace && cmd12 == 0x07) std::fprintf(stderr, "[VU1] MARK %04x\n", imm12);
    if (dry_) return true;
    uint32_t used;
    if (cmd12 == 0x50 || cmd12 == 0x51) {
        const uint32_t q = imm12 == 0 ? 65536 : imm12;
        const uint32_t take = std::min(q * 16, n);
        if (gif_out_ != nullptr) {
            gif_out_(p, take / 16, false, kGifPath2);
        } else {
            gif_path_ = 1;
            gif(p, take / 16);
            gif_path_ = 2;
        }
        used = q * 16;
    } else {
        vu1::Vu1& vu = vu1::vu1_global();
        const uint32_t nb = vu1::vif_data_bytes(vu, c12);
        if (nb == 0 || nb <= n) vu1::vif1_command(vu, c12, p, [this](const uint8_t* d, uint32_t q) {
            const uint32_t tag = vu1::g_last_start | vu1::g_last_prog << 12;
            if (gif_out_ != nullptr) gif_out_(d, q, true, tag);
            else gif_kicked(d, q, true, tag);
        });
        used = nb;
    }
    if (used < n) vif_stream(p + used, n - used, true);
    return true;
}

void Gs::add_chain_substitute(uint32_t first, uint32_t end, std::vector<uint8_t> chain) {
    Sub u;
    u.first = first & 0x01fffff0u;
    u.end = end & 0x01fffff0u;
    u.chain = std::move(chain);
    if (u.chain.empty() || u.first == 0 || static_cast<int>(subs_.size()) >= kMaxSubs) return;
    subs_.push_back(std::move(u));
}
uint32_t Gs::sub_size_of(int k) const {
    if (k < 0 || k >= static_cast<int>(subs_.size())) return 0;
    const Sub& u = subs_[static_cast<size_t>(k)];
    return u.replay_size != 0xffffffffu ? u.replay_size : static_cast<uint32_t>(u.chain.size());
}
// (host) EE memory, or substitute k's bytes for an address that carries kSubFlag (and k)
const uint8_t* Gs::sub_mem(uint32_t a) const {
    if ((a & kSubFlag) == 0) return static_cast<const uint8_t*>(ee_ram_ptr_read(a));
    const size_t k = (a >> kSubShift) & 7u;
    if (k >= subs_.size()) return nullptr;
    const Sub& u = subs_[k];
    const uint32_t o = (a & 0x01ffffffu) - u.first;
    return o < u.chain.size() ? u.chain.data() + o : nullptr;
}

// (host) see gs_emu.h
void Gs::set_chain_fx(std::vector<FxRange> ranges, bool external) {
    std::sort(ranges.begin(), ranges.end(), [](const FxRange& a, const FxRange& b) { return a.sub != b.sub ? a.sub < b.sub : a.first < b.first; });
    fx_ranges_ = std::move(ranges);
    fx_external_ = external && !fx_ranges_.empty();
}
// (the range holding the tag at `addr`, by a binary search: a frame has hundreds of them, one per effect quad)
const Gs::FxRange* Gs::fx_tag(uint32_t addr, uint8_t sub) const {
    auto it = std::upper_bound(fx_ranges_.begin(), fx_ranges_.end(), std::make_pair(sub, addr), [](const std::pair<uint8_t, uint32_t>& k, const FxRange& r) {
        return k.first != r.sub ? k.first < r.sub : k.second < r.first;
    });
    if (it == fx_ranges_.begin()) return nullptr;
    --it;
    return it->sub == sub && addr >= it->first && addr <= it->last ? &*it : nullptr;
}

void Gs::set_chain_skips(std::vector<SkipRange> ranges) {
    std::sort(ranges.begin(), ranges.end(), [](const SkipRange& a, const SkipRange& b) { return a.first < b.first; });
    skip_ranges_ = std::move(ranges);
    skip_started_.assign(skip_ranges_.size(), false);
}

// (host) whether the tag at `addr` is in a skip range (the last range starting at or before it)
bool Gs::tag_skipped(uint32_t addr, size_t* range) const {
    if (skip_ranges_.empty()) return false;
    auto it = std::upper_bound(skip_ranges_.begin(), skip_ranges_.end(), addr, [](uint32_t a, const SkipRange& r) { return a < r.first; });
    while (it != skip_ranges_.begin()) {
        --it;
        if (addr <= it->last) {
            if (range != nullptr) *range = static_cast<size_t>(it - skip_ranges_.begin());
            return true;
        }
        if (addr - it->first > 0x100000u) break;  // (ranges are short: no need to look further back)
    }
    return false;
}

// The chain walked (its DMA tags followed) by `mem` (the tag's or the data's EE address and length -> the bytes, nullptr: none).
template <class Mem>
void Gs::chain_walk(uint32_t tag, uint32_t end, Mem&& mem) {
    struct ClearSkips {  // (host) the skip ranges last for one chain
        Gs& g;
        ~ClearSkips() {
            g.skip_ranges_.clear();
            g.fx_ranges_.clear();
            g.fx_now_ = 0;
        }
    } clear_skips{*this};
    struct ClearSub {  // (host) the substitutes last for one chain
        Gs& g;
        ~ClearSub() {
            g.subs_.clear();
            g.sub_wide_ = g.sub_drop_ = g.vundo_on_ = false;
        }
    } clear_sub{*this};
    std::vector<uint32_t> stack;
    std::vector<uint8_t> buf;
    uint32_t addr = tag & 0x01fffff0u;
    // inside substitute `cur`: an address in [first, first + size) is the substitute's (kSubFlag)
    bool in_sub = false;
    int cur = -1;
    uint32_t sub_lo = 0, sub_hi = 0;
    uint32_t done = 0;  // (the substitutes walked)
    auto sub_addr = [&](uint32_t a) { return in_sub && a >= sub_lo && a < sub_hi ? sub_flagged(a, cur) : a; };
    vu1::Vu1 vu_saved;
    struct GsSaved {  // the GS / VIF / GIF state the substitute's walk changes (its uploads into the local memory: vundo_)
        uint64_t regs[0x80];
        Vertex cur;
        std::vector<Vertex> queue;
        bool xfer;
        uint32_t xx, xy;
        std::vector<uint8_t> xpend;
        uint32_t tag_left, tag_flg, tag_nreg, tag_reg;
        uint64_t tag_regs;
        PathTag paths[3];
        int tag_path;
        uint32_t cl, wl;
    };
    std::unique_ptr<GsSaved> gs_saved;
    for (int guard = 0; guard < 200000; ++guard) {
        if (!in_sub && !sub_drop_)  // a substitute first, from the real range's first tag
            for (int k = 0; k < static_cast<int>(subs_.size()); ++k)
                if ((done >> k & 1u) == 0 && addr == subs_[static_cast<size_t>(k)].first) {
                    cur = k;
                    sub_lo = subs_[static_cast<size_t>(k)].first;
                    sub_hi = sub_lo + sub_size_of(k);
                    break;
                }
        if (cur >= 0 && !in_sub && !sub_drop_ && (done >> cur & 1u) == 0 && addr == sub_lo) {
            vu_saved = vu1::vu1_global();
            vundo_.clear();
            vundo_on_ = true;
            gs_saved.reset(new GsSaved{{}, cur_, queue_, xfer_, xx_, xy_, xpend_, tag_left_, tag_flg_, tag_nreg_, tag_reg_, tag_regs_,
                                       {path_tags_[0], path_tags_[1], path_tags_[2]}, tag_path_, vif_cl_, vif_wl_});
            std::memcpy(gs_saved->regs, regs_, sizeof regs_);
            in_sub = sub_wide_ = true;
            sub_prims0_ = prims_.size();
            sub_dropped_ = 0;
            stack.clear();
        }
        if (in_sub && addr == sub_hi) {  // its end: the state put back, the real range walked (its primitives marked sub 2)
            vu1::vu1_global() = vu_saved;
            vundo_on_ = false;  // (the local memory as before the substitute: the real range's textures are its own)
            for (auto it = vundo_.rbegin(); it != vundo_.rend(); ++it) {
                std::memcpy(&vram_[it->a], &it->before, it->n);
                note_change(it->a, it->n);
            }
            vundo_.clear();
            const GsSaved& g = *gs_saved;
            std::memcpy(regs_, g.regs, sizeof regs_);
            cur_ = g.cur;
            queue_ = g.queue;
            xfer_ = g.xfer;
            xx_ = g.xx;
            xy_ = g.xy;
            xpend_ = g.xpend;
            tag_left_ = g.tag_left;
            tag_flg_ = g.tag_flg;
            tag_nreg_ = g.tag_nreg;
            tag_reg_ = g.tag_reg;
            tag_regs_ = g.tag_regs;
            for (int k = 0; k < 3; ++k) path_tags_[k] = g.paths[k];
            tag_path_ = g.tag_path;
            vif_cl_ = g.cl;
            vif_wl_ = g.wl;
            in_sub = sub_wide_ = false;
            sub_drop_ = true;
            addr = sub_lo;
            stack.clear();
        }
        if (sub_drop_ && addr == subs_[static_cast<size_t>(cur)].end) {
            sub_drop_ = false;
            done |= 1u << cur;
            static const bool trace = std::getenv("RAC2_SUB_TRACE") != nullptr;  // (testing)
            if (trace) std::fprintf(stderr, "[sub] %d %08x..%08x: substitute + real %zu prims, real %llu\n", cur, sub_lo, subs_[static_cast<size_t>(cur)].end, prims_.size() - sub_prims0_, static_cast<unsigned long long>(sub_dropped_));
            cur = -1;
        }
        if (end != 0 && !in_sub && addr == (end & 0x01fffff0u)) return;  // (the substitute may reach past the real chain's end)
        const uint8_t* t = mem(sub_addr(addr), 16u);
        if (t == nullptr) return;
        const uint64_t lo = r64(t);
        const uint32_t qwc = bits(lo, 0, 16), id = bits(lo, 28, 3);
        const uint32_t a = bits(lo, 32, 31) & 0x01fffff0u;
        uint32_t data = addr + 16, next = addr + 16 + qwc * 16;
        bool stop = false;
        switch (id) {
        case 0: data = a; stop = true; break;               // REFE
        case 1: break;                                      // CNT
        case 2: next = a; break;                            // NEXT
        case 3: case 4: data = a; next = addr + 16; break;  // REF / REFS
        case 5: stack.push_back(next); next = a; break;     // CALL
        case 6:                                             // RET
            if (stack.empty()) stop = true;
            else { next = stack.back(); stack.pop_back(); }
            break;
        case 7: stop = true; break;  // END
        }
        static const bool vif_trace = std::getenv("RAC2_VIF_TRACE") != nullptr;
        if (vif_trace) std::fprintf(stderr, "[DMA] tag @%08x id %u qwc %u data %08x\n", addr, id, qwc, data);
        static const bool vu1_trace = std::getenv("RAC2_VU1_TRACE") != nullptr;  // testing: where in the chain the VU1 events are
        if (vu1_trace) std::fprintf(stderr, "[VU1] tag @%08x data %08x qwc %u\n", addr, data, qwc);
        // the tag's VIF codes (its upper 64 bits, stream offsets 8 and 12; its lower half, not
        // sent to the VIF, as two NOPs) then its data from the next quadword, one stream
        size_t k = 0;
        dry_ = !in_sub && tag_skipped(addr, &k);  // (the skip ranges are the real chain's)
        {  // (the MRP's effects)
            const FxRange* fr = fx_ranges_.empty() ? nullptr : fx_tag(addr, in_sub ? static_cast<uint8_t>(cur + 1) : 0);
            fx_now_ = fr != nullptr ? fr->kind : 0;
            fx_id_ = fr != nullptr ? fr->id : 0;
        }
        if (fx_now_ != 0 && fx_mark_ == SIZE_MAX) fx_mark_ = prims_.size();
        if (dry_) {
            ++skipped_tags_;
            if (!skip_started_[k]) {  // the range's VU1 program starts, once
                skip_started_[k] = true;
                if (skip_ranges_[k].moby && moby_mark_ == SIZE_MAX) moby_mark_ = prims_.size();
                if (skip_ranges_[k].host_3d != 0) {  // the host's 3D in the primitives' order, with context 1's state now
                    if (scr_prim_ >= 0) screen_picture();
                    Primitive p;
                    p.type = 8;
                    DrawState& s = p.st;
                    s.prim = regs_[0x00];
                    s.alpha = regs_[0x42];
                    s.test = regs_[0x47];
                    s.scissor = regs_[0x40];
                    s.fba = regs_[0x4a];
                    s.frame = regs_[0x4c];
                    s.zbuf = regs_[0x4e];
                    s.xyoffset = regs_[0x18];
                    p.fx_id = skip_ranges_[k].host_3d;
                    prims_.push_back(std::move(p));
                }
                vu1::Vu1& vu = vu1::vu1_global();
                for (uint16_t m : skip_ranges_[k].mscals)
                    vu1::vif1_command(vu, 0x14000000u | m, nullptr, [this](const uint8_t* d, uint32_t q) {
                        vu_kick_ = true;
                        gif(d, q);
                        vu_kick_ = false;
                    });
            }
        }
        buf.assign(16, 0);
        std::memcpy(buf.data() + 8, t + 8, 8);
        if (qwc != 0 && !dry_) {  // (a skipped tag's data is not read: vif_stream stops at its first code)
            const uint8_t* d = mem(sub_addr(data), qwc * 16);
            if (d != nullptr) buf.insert(buf.end(), d, d + qwc * 16);
        }
        vif_stream(buf.data(), static_cast<uint32_t>(buf.size()), true);
        dry_ = false;
        if (stop) return;
        addr = next;
    }
}

void Gs::vif1_chain(uint32_t tag, uint32_t end) {
    chain_walk(tag, end, [this](uint32_t a, uint32_t) { return sub_mem(a); });
    if (scr_prim_ >= 0) screen_picture();
}

// an IMAGE transfer into the local memory at block `dbp` begins: into the frame, a type-7 primitive (one for transfers in a row)
void Gs::screen_transfer(uint32_t dbp) {
    const uint32_t blocks = scr_bw_ * 64 * scr_h_ * 4 / 256;
    if (dbp < scr_bp_ || dbp >= scr_bp_ + blocks || scr_prim_ >= 0) return;
    Primitive p;
    p.type = 7;
    p.v.resize(2);
    p.v[1].x = static_cast<float>(scr_bw_ * 64);
    p.v[1].y = static_cast<float>(scr_h_);
    // a movie's picture loaded into the frame (the first movie's): in the wide picture it keeps its shape (4:3, or 16:9
    // with the game's option: set_picture_squeeze), narrowed about the frame's centre (the frame holds nothing else then)
    if (const float k = g_picture_squeeze.load(std::memory_order_relaxed); k > 1.0001f && g_movie_on.load(std::memory_order_relaxed)) {
        const float c = p.v[1].x * 0.5f;
        p.v[0].x = c - c / k;
        p.v[1].x = c + c / k;
    }
    p.st.frame = (scr_bp_ / 32) | (static_cast<uint64_t>(scr_bw_) << 16);
    scr_prim_ = static_cast<long>(prims_.size());
    prims_.push_back(std::move(p));
}

// the type-7 primitive's picture: the frame's memory now
void Gs::screen_picture() {
    auto img = std::make_shared<TexImage>();
    img->id = ++tex_ids_;
    img->w = static_cast<int>(scr_bw_ * 64);
    img->h = static_cast<int>(scr_h_);
    img->px.resize(static_cast<size_t>(img->w) * img->h);
    for (int y = 0; y < img->h; ++y)
        for (int x = 0; x < img->w; ++x) img->px[static_cast<size_t>(y) * img->w + x] = read_pixel(CT32, scr_bp_, scr_bw_, static_cast<uint32_t>(x), static_cast<uint32_t>(y));
    prims_[static_cast<size_t>(scr_prim_)].tex = std::move(img);
    scr_prim_ = -1;
}

// the tags and the data a vif1_chain(tag, end) would read, in its order (the skipped tags' data not)
void Gs::capture_chain(uint32_t tag, uint32_t end, ChainCapture& c) const {
    c.tag = tag;
    c.end = end;
    c.size = 0;
    c.spans.clear();
    c.subs.clear();
    for (int k = 0; k < static_cast<int>(subs_.size()); ++k) c.subs.push_back({subs_[static_cast<size_t>(k)].first, subs_[static_cast<size_t>(k)].end, sub_size_of(k)});
    auto take = [&c, this](uint32_t a, uint32_t len) -> const uint8_t* {
        const uint8_t* src = sub_mem(a);
        const size_t at = c.size;
        c.spans.push_back({a, static_cast<uint32_t>(at), src == nullptr ? 0xffffffffu : len});
        if (src == nullptr) return nullptr;
        if (at + len > c.cap) {
            const size_t ncap = std::max<size_t>(at + len, c.cap * 2 + 65536);
            std::unique_ptr<uint8_t[]> nb(new uint8_t[ncap]);
            if (at != 0) std::memcpy(nb.get(), c.bytes.get(), at);
            c.bytes = std::move(nb);
            c.cap = ncap;
        }
        std::memcpy(c.bytes.get() + at, src, len);
        c.size = at + len;
        return c.bytes.get() + at;
    };
    std::vector<uint32_t> stack;
    uint32_t addr = tag & 0x01fffff0u;
    // the substitute walked as chain_walk walks it (the same addresses asked for, in the same order)
    bool in_sub = false, drop = false;
    int cur = -1;
    uint32_t sub_lo = 0, sub_hi = 0, done = 0;
    auto sub_addr = [&](uint32_t a) { return in_sub && a >= sub_lo && a < sub_hi ? sub_flagged(a, cur) : a; };
    for (int guard = 0; guard < 200000; ++guard) {
        if (!in_sub && !drop)
            for (int k = 0; k < static_cast<int>(subs_.size()); ++k)
                if ((done >> k & 1u) == 0 && addr == subs_[static_cast<size_t>(k)].first) {
                    cur = k;
                    sub_lo = subs_[static_cast<size_t>(k)].first;
                    sub_hi = sub_lo + sub_size_of(k);
                    in_sub = true;
                    stack.clear();
                    break;
                }
        if (in_sub && addr == sub_hi) {
            in_sub = false;
            drop = true;
            addr = sub_lo;
            stack.clear();
        }
        if (drop && addr == subs_[static_cast<size_t>(cur)].end) {
            drop = false;
            done |= 1u << cur;
            cur = -1;
        }
        if (end != 0 && !in_sub && addr == (end & 0x01fffff0u)) return;  // (the substitute may reach past the real chain's end)
        const uint8_t* t = take(sub_addr(addr), 16u);
        if (t == nullptr) return;
        const uint64_t lo = r64(t);
        const uint32_t qwc = bits(lo, 0, 16), id = bits(lo, 28, 3);
        const uint32_t a = bits(lo, 32, 31) & 0x01fffff0u;
        uint32_t data = addr + 16, next = addr + 16 + qwc * 16;
        bool stop = false;
        switch (id) {
        case 0: data = a; stop = true; break;
        case 1: break;
        case 2: next = a; break;
        case 3: case 4: data = a; next = addr + 16; break;
        case 5: stack.push_back(next); next = a; break;
        case 6:
            if (stack.empty()) stop = true;
            else { next = stack.back(); stack.pop_back(); }
            break;
        case 7: stop = true; break;
        }
        if (qwc != 0 && (in_sub || !tag_skipped(addr, nullptr))) take(sub_addr(data), qwc * 16);
        if (stop) return;
        addr = next;
    }
}

// vif1_chain on a capture (any thread: no EE memory read)
void Gs::vif1_chain(const ChainCapture& c) {
    size_t at = 0;
    subs_.clear();  // (the substitutes' addresses as the capture saw them; their bytes are in the capture)
    for (const auto& u : c.subs) {
        Sub v;
        v.first = u[0];
        v.end = u[1];
        v.replay_size = u[2];
        subs_.push_back(std::move(v));
    }
    chain_walk(c.tag, c.end, [&c, &at](uint32_t a, uint32_t) -> const uint8_t* {
        if (at < c.spans.size() && c.spans[at][0] == a) {
            const auto& sp = c.spans[at++];
            return sp[2] == 0xffffffffu ? nullptr : c.bytes.get() + sp[1];
        }
        return static_cast<const uint8_t*>(ee_ram_ptr_read(a));  // (never: the capture follows the same tags)
    });
    if (scr_prim_ >= 0) screen_picture();
}

namespace {
StoreImageHook g_store_image_hook = nullptr;
}  // namespace
void set_upload_hook(UploadHook hook) { g_upload_hook = hook; }
void set_upload_done_hook(UploadDoneHook hook) { g_upload_done_hook = hook; }
void set_tex_frame_hook(TexFrameHook hook) { g_tex_frame_hook = hook; }

void Gs::end_upload() {
    xfer_ = false;
    if (g_upload_done_hook != nullptr) g_upload_done_hook();
}
void set_decode_hook(DecodeHook hook) { g_decode_hook = hook; }

std::pair<uint32_t, uint32_t> transfer_bytes(uint32_t bp, uint32_t bw, uint32_t psm, uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
    w = std::max(w, 1u), h = std::max(h, 1u);
    const bool b32 = psm == 0x00 || psm == 0x01 || psm == 0x1b || psm == 0x24 || psm == 0x2c;
    const bool b16 = psm == 0x02 || psm == 0x0a;
    if (!(b32 || b16 || psm == 0x13 || psm == 0x14)) {  // (depth: by pages, 64 x 32 or 64 x 64 pixels)
        const uint32_t ph = psm == 0x32 || psm == 0x3a ? 64 : 32, ppr = std::max(1u, bw);
        // (both bounds inside the memory: a base past its end made the range end before it began)
        return {std::min(VRAM, bp * 256 + y / ph * ppr * 8192), std::min(VRAM, bp * 256 + (y + h + ph - 1) / ph * ppr * 8192)};
    }
    // (a block: 8 x 8 pixels for 32 bits, 16 x 8 for 16, 16 x 16 for T8, 32 x 16 for T4)
    const uint32_t bwp = b32 ? 8 : b16 || psm == 0x13 ? 16 : 32, bhp = b32 || b16 ? 8 : 16;
    uint32_t lo = 0xffffffffu, hi = 0;
    for (uint32_t by = y / bhp; by <= (y + h - 1) / bhp; ++by)
        for (uint32_t bx = x / bwp; bx <= (x + w - 1) / bwp; ++bx) {
            const uint32_t px = bx * bwp, py = by * bhp;
            uint32_t a;
            if (b32) a = Gs::addr32(bp, bw, px, py);
            else if (b16) a = Gs::addr16(bp, bw, px, py, psm == 0x0a);
            else if (psm == 0x13) a = Gs::addr8(bp, bw, px, py);
            else a = Gs::addr4(bp, bw, px, py) >> 1;
            a &= ~255u;
            lo = std::min(lo, a);
            hi = std::max(hi, a + 256);
        }
    return {std::min(lo, VRAM), std::min(hi, VRAM)};
}

void set_store_image_hook(StoreImageHook hook) { g_store_image_hook = hook; }
StoreImageHook store_image_hook() { return g_store_image_hook; }

namespace {
// the chain's run on a worker thread
struct ChainWorker {
    std::mutex m;
    std::condition_variable cv;
    std::thread th;
    bool job = false, busy = false, quit = false;
    const Gs::ChainCapture* cap = nullptr;
    std::exception_ptr error;
    void loop() {
        std::unique_lock<std::mutex> lk(m);
        for (;;) {
            cv.wait(lk, [this] { return job || quit; });
            if (quit) return;
            job = false;
            lk.unlock();
            try {
                gs_global().vif1_chain(*cap);
            } catch (...) {
                error = std::current_exception();
            }
            lk.lock();
            busy = false;
            cv.notify_all();
        }
    }
    ~ChainWorker() {
        {
            std::lock_guard<std::mutex> lk(m);
            quit = true;
        }
        cv.notify_all();
        if (th.joinable()) th.join();
    }
} g_chain_worker;
}  // namespace

void chain_start_async(const Gs::ChainCapture& c) {
    ChainWorker& w = g_chain_worker;
    chain_join();
    std::lock_guard<std::mutex> lk(w.m);
    if (!w.th.joinable()) w.th = std::thread([&w] { w.loop(); });
    w.cap = &c;
    w.error = nullptr;
    w.busy = true;
    w.job = true;
    w.cv.notify_all();
}

void chain_join() {
    ChainWorker& w = g_chain_worker;
    std::unique_lock<std::mutex> lk(w.m);
    w.cv.wait(lk, [&w] { return !w.busy; });
    if (w.error) {
        std::exception_ptr e = w.error;
        w.error = nullptr;
        std::rethrow_exception(e);
    }
}

}  // namespace rac2::gs
