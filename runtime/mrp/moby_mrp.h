// The MRP's mobys (docs/mrp-roadmap.md, phase 2): the moby skinning as Going Commando runs it -- the EE's routine and its
// VU0 program are Ratchet & Clank 1's (the VU0 micro image word for word) -- and its CPU reference (rac1-native's
// src/formats/moby_mrp.cpp skin_packet, from a part's vertex data as the ring's record points at it).
//
// A skinning record (the ring the draw loop fills): +0 its packet count, +0x10 the joint count, +0x14 / +0x16 the
// shadow mesh, +0x40..+0xbf the light rows and the tint, +0xc0 its parts (8 bytes each: (vertex data << 4) | its
// quadwords; the chain address the skinned colours go to, the positions at the address of the REF tag two quadwords
// before it). The joints are on the scratchpad (0x40 bytes each from 0), the normal table at 0x3800.
//
// The vertex data (Going Commando's): a header of halfwords {matrix transfers, 2-way, 3-way, single records,
// duplicates, slots, the records' offset, tail: the last slots coloured with the record's flat colour}, the transfers
// (joint, VU0 address) at 0x10, the duplicates (cache index << 7) after them, the 16-byte records (rac1's layout) at the
// offset; no colour table (rac1's had one).
#ifndef RAC2_RUNTIME_MRP_MOBY_MRP_H
#define RAC2_RUNTIME_MRP_MOBY_MRP_H

#include <array>
#include <cstdint>
#include <vector>

namespace rac2::mrp {

enum class SkinKind : uint8_t { TwoWay, ThreeWay, Single };

struct SkinVertex {
    SkinKind kind = SkinKind::Single;
    uint8_t joint = 0;         // bits 9..15 of the record's first halfword
    uint16_t cache_index = 0;  // the vertex cache entry its result goes to (the record 7 places later)
    uint8_t src[3] = {};       // the VU0 matrix addresses read
    uint8_t weight[3] = {};    // the blend weights
    uint8_t store = 0;         // 2-way / single: where the joint's matrix is stored first
    uint8_t blend_store = 0;   // 2-way / 3-way: where the blend is stored
    uint8_t normal[2] = {};    // the normal's angle bytes (table indices)
    int16_t pos[3] = {};       // the bind position
};

struct SkinPacket {
    uint32_t n_slots = 0;
    std::vector<std::array<uint8_t, 2>> matrix_transfers;  // (joint, VU0 address)
    std::vector<SkinVertex> vertices;  // slots 1..n, in output order
    std::vector<uint16_t> duplicates;  // per following slot: the cache index it copies
    uint32_t tail = 0;                 // the last `tail` slots take the record's flat colour (header +0xe), not their lit one
};
// The part's vertex data (`qwc` quadwords); false when it is not one this decodes.
bool skin_decode(const uint8_t* vd, uint32_t qwc, SkinPacket& out);

struct SkinState {
    std::array<std::array<float, 4>, 256> vu0{};  // VU0's data memory (the matrices)
    std::array<bool, 256> written{};              // (its quadwords the matrix stores wrote)
    std::array<std::array<int16_t, 3>, 512> cache_pos{};
    std::array<std::array<uint8_t, 4>, 512> cache_rgba{};
};
struct SkinInput {
    const float (*joints)[16] = nullptr;
    uint32_t joint_count = 0;
    float light[8][4] = {};
    const float (*normal_table)[2] = nullptr;  // 256 entries
    uint8_t flat[4] = {};  // the record's flat colour (+0xac: the scratchpad's 0x1c6c), for the packets' tails
};
// One packet skinned and lit as the VU0 program and the EE do (run on the game's thread: its rounding, toward zero):
// per slot the position (s16) and the colour.
void skin_packet(const SkinPacket& p, const SkinInput& in, SkinState& st, std::vector<std::array<int16_t, 3>>& pos,
                 std::vector<std::array<uint8_t, 4>>& rgba);

// RAC2_MRP_MOBY: 0 off (the default); 1 the game's skinning (0x1ee858 in rac1, every level's copy) replaced by the
// reference, which writes the same chain data (the records with a shadow mesh too: their second phase); 2 check: each record
// skinned by the reference and compared with what the game's skinning wrote into the moby's chain; 3 check of 1: the
// reference's whole result (the chain data, VU0's matrices, the next record) compared with the game's skinning's (testing)
int moby_mode();
// One ring record skinned by the reference in place of the game's skinning (the game's thread, its pose on the scratchpad):
// the moby's chain data written, VU0's matrices left as the game's skinning leaves them, `next` the record after it.
// False (nothing written) when it is not one the reference does: a shadow mesh, a part it cannot decode.
bool moby_skin_record(uint32_t rec, uint32_t* next);
// (the skinning skipped, RAC2_MOBY_SKIP, src/game/moby_joints.cpp) what the skinning writes of ring record `rec`'s chain that is
// not its vertices: the bytes after each part's positions and colours to their quadwords' ends, which the VIF reads as its codes
// (NOPs: left as they were, they are the last frame's data and the VIF reads commands there)
void moby_skin_pads(uint32_t rec);
// (mode 3) the reference's result for `rec` worked out (nothing written); after the game's skinning ran, compare()
void moby_skin_verify_begin(uint32_t rec);
void moby_skin_verify_end(uint32_t next);
// (RAC2_MRP_SHADOW_CHECK=1) a record's shadow mesh by the reference before the game's skinning (`at`: where its header is, the
// record's next), then compared with the chain data the game's skinning wrote and the record it returned
void moby_shadow_verify_begin(uint32_t rec, uint32_t at);
void moby_shadow_verify_end(uint32_t next);
// the record after `rec`'s parts (its shadow mesh's header, when it has one)
uint32_t moby_record_parts_end(uint32_t rec);
// a record's shadow mesh (+0x14 / +0x16) by the reference (the game's thread, its joints on the scratchpad): worked out from its
// header at `at` (false: not one it does, nothing kept), `next` the record after it; then commit() writes its chain data
bool moby_shadow_prepare(uint32_t rec, uint32_t at, uint32_t* next);
void moby_shadow_commit();
// (the game's thread, the hooks of tools/recomp/fixes.py _moby_skin) a record's pose done (its joints on the scratchpad),
// then its skinning done
void moby_pose(uint32_t rec);
void moby_skinned();
// (testing) each part a record's skinning reads (its vertex data, quadwords), the MRP's asset check's
using MobyPartHook = void (*)(const uint8_t* vdata, uint32_t qwc);
extern MobyPartHook g_moby_part_hook;
// (testing) the checks' counts on stderr
void moby_check_report();

}  // namespace rac2::mrp

#endif
