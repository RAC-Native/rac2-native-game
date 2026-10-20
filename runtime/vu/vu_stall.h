// The VU's FMAC stalls: an instruction that reads a VF register lane still in flight (written by
// an FMAC / lower op fewer than 4 cycles before) waits until it lands. What it changes that a
// program can see: the cycles between instructions, so whether a DIV's Q (7 cycles; RSQRT 13)
// and the MAC / status / clip flags (4 cycles) are there yet. The rules are those of PCSX2's
// microVU analysis (microVU_Analyze.inl): reads per lane (a broadcast reads one lane of ft; ACC,
// Q, I are not tracked), writes land 4 cycles after issue, upper or lower.
#ifndef RAC2_RUNTIME_VU_VU_STALL_H
#define RAC2_RUNTIME_VU_VU_STALL_H
#include <cstdint>

namespace rac2::vustall {

// a VF register's lanes (bit 8 x, 4 y, 2 z, 1 w: the dest field's bits)
struct RegUse {
    uint8_t reg = 0;
    uint8_t lanes = 0;
};
struct Use {
    RegUse read[4];
    int nread = 0;
    RegUse write[2];
    int nwrite = 0;
};

inline void rd(Use& u, uint32_t reg, uint32_t lanes) {
    if (reg != 0 && lanes != 0 && u.nread < 4) u.read[u.nread++] = RegUse{static_cast<uint8_t>(reg), static_cast<uint8_t>(lanes)};
}
inline void wr(Use& u, uint32_t reg, uint32_t lanes) {
    if (reg != 0 && lanes != 0 && u.nwrite < 2) u.write[u.nwrite++] = RegUse{static_cast<uint8_t>(reg), static_cast<uint8_t>(lanes)};
}
inline uint32_t lane_bit(uint32_t i) { return 8u >> i; }  // x y z w -> 8 4 2 1
inline uint32_t rot_lanes(uint32_t dest) {  // MR32: dest lane i reads lane i + 1
    uint32_t r = 0;
    for (uint32_t i = 0; i < 4; ++i)
        if (dest & lane_bit(i)) r |= lane_bit((i + 1) & 3);
    return r;
}

// the upper op (COP2 encoding, low 25 bits used)
inline void upper(Use& u, uint32_t up) {
    const uint32_t dest = (up >> 21) & 15, ft = (up >> 16) & 31, fs = (up >> 11) & 31, fd = (up >> 6) & 31, fn = up & 63;
    if (fn < 0x3c) {
        if (fn < 0x1c) {  // broadcast: ADD SUB MADD MSUB MAX MINI MUL (bc)
            rd(u, fs, dest);
            rd(u, ft, lane_bit(fn & 3));
            wr(u, fd, dest);
            return;
        }
        if (fn <= 0x27) {  // Q / I forms (and MAXI / MINII)
            rd(u, fs, dest);
            wr(u, fd, dest);
            return;
        }
        if (fn == 0x2e) {  // OPMSUB
            rd(u, fs, 0xe);
            rd(u, ft, 0xe);
            wr(u, fd, 0xe);
            return;
        }
        if (fn >= 0x28 && fn <= 0x2f) {  // ADD MADD MUL MAX SUB MSUB MINI
            rd(u, fs, dest);
            rd(u, ft, dest);
            wr(u, fd, dest);
        }
        return;
    }
    const uint32_t op2 = (fd << 2) | (fn & 3);
    if (op2 < 0x10 || (op2 >= 0x18 && op2 < 0x1c)) {  // ADDA SUBA MADDA MSUBA MULA (bc)
        rd(u, fs, dest);
        rd(u, ft, lane_bit(op2 & 3));
        return;
    }
    if (op2 < 0x18 || op2 == 0x1d) {  // ITOF / FTOI / ABS
        rd(u, fs, dest);
        wr(u, ft, dest);
        return;
    }
    if (op2 >= 0x1c && op2 <= 0x27 && op2 != 0x1d && op2 != 0x1f) {  // ACC Q / I forms
        rd(u, fs, dest);
        return;
    }
    if (op2 == 0x1f) {  // CLIP
        rd(u, fs, 0xe);
        rd(u, ft, 1);
        return;
    }
    if (op2 == 0x2e) {  // OPMULA
        rd(u, fs, 0xe);
        rd(u, ft, 0xe);
        return;
    }
    if (op2 >= 0x28 && op2 <= 0x2d) {  // ADDA MADDA MULA SUBA MSUBA (and the unused codes)
        rd(u, fs, dest);
        rd(u, ft, dest);
    }
}

// the lower op
inline void lower(Use& u, uint32_t lo) {
    const uint32_t dest = (lo >> 21) & 15, ft = (lo >> 16) & 31, fs = (lo >> 11) & 31;
    if (lo & 0x80000000u) {
        const uint32_t fn = lo & 63;
        if ((fn & 0x3c) != 0x3c) return;
        const uint32_t op2 = (lo & 3) | ((lo >> 4) & 0x7c);
        const uint32_t fsf = (lo >> 21) & 3, ftf = (lo >> 23) & 3;
        switch (op2) {
        case 0x30: rd(u, fs, dest); wr(u, ft, dest); return;              // MOVE
        case 0x31: rd(u, fs, rot_lanes(dest)); wr(u, ft, dest); return;   // MR32
        case 0x34: case 0x36: wr(u, ft, dest); return;                     // LQI / LQD
        case 0x35: case 0x37: rd(u, fs, dest); return;                     // SQI / SQD
        case 0x38: rd(u, fs, lane_bit(fsf)); rd(u, ft, lane_bit(ftf)); return;  // DIV
        case 0x39: rd(u, ft, lane_bit(ftf)); return;                       // SQRT
        case 0x3a: rd(u, fs, lane_bit(fsf)); rd(u, ft, lane_bit(ftf)); return;  // RSQRT
        case 0x3c: rd(u, fs, lane_bit(fsf)); return;                       // MTIR
        case 0x3d: wr(u, ft, dest); return;                                // MFIR
        default: return;
        }
    }
    const uint32_t op = (lo >> 25) & 0x7f;
    if (op == 0x00) wr(u, ft, dest);       // LQ
    else if (op == 0x01) rd(u, fs, dest);  // SQ
}

}  // namespace rac2::vustall
#endif
