// The collision queries: the engine's module (engine/docs/shared-collision.md), one copy for the four games, in place of every
// image's copy of the original's five routines. Here: where this game keeps their data, its joint posing.
//
// What they leave for others to read is the original's (the hit block, the lists, the contact ring, the joint cache, the mobys'
// stamps). They no longer use the scratchpad, its DMA or VU0's registers.
#include "game/image_table.h"
#include "game/ports.h"

#include <rac/collision/collide.h>
#include <runtime/recomp/rc_runtime.h>

#include <cstdint>

namespace rac2::game {

namespace {

using rc::rd;

struct Query;
Query* g_query = nullptr;  // the query under way (the game's thread; the posing it calls makes none)

// A query under way: the caller's registers and its image's addresses
struct Query {
    Ctx& c;
    const ImageTable& t;
    Query(Ctx& ctx, const char* name) : c(ctx), t(image_row(name)) { g_query = this; }
    ~Query() { g_query = nullptr; }
    Query(const Query&) = delete;
    Query& operator=(const Query&) = delete;
};

struct Layout : RAC_PS2_NS::collision::Rac2 {
    // (the engine's addresses are names here: the data is at another place in every image)
    static uint32_t at(uint32_t address) {
        const ImageTable::Globals& g = g_query->t.g;
        switch (address) {
            case kHit: return g.coll_out;
            case kMobyList: return g.grid_query_out;
            case kContacts: return g.coll_hits;
            case kGrid: return g.coll_grid;
            case kTriList: return g.coll_sphere_buf;
            case kMobysPtr: return g.moby_list;
            case kHeroMeshPtr: return g.coll_mesh;
        }
        return address;
    }
    // coll_moby_test (L1 0x30b358)
    static uint32_t pose(uint32_t moby, int32_t count, uint32_t to, uint32_t /*cursor*/) {
        Ctx& c = g_query->c;
        c.set32(4, static_cast<int32_t>(moby));
        c.set32(5, count);
        c.set32(6, static_cast<int32_t>(to));
        rc::call(c, g_query->t.f.coll_moby_test);
        return c.r32(7);
    }
};
using Collide = RAC_PS2_NS::collision::Collide<Layout>;

struct Position {
    float v[3];
    explicit Position(uint32_t a) : v{ee_read<float>(a), ee_read<float>(a + 4), ee_read<float>(a + 8)} {}
};
// what the query's owner leaves in the contact ring (11 words), or null
struct Record {
    uint32_t w[11]{};
    bool given;
    explicit Record(uint32_t a) : given(a != 0) {
        if (given)
            for (uint32_t i = 0; i < 11; ++i) w[i] = rd<uint32_t>(a + i * 4);
    }
    const uint32_t* get() const { return given ? w : nullptr; }
};

}  // namespace

// The nearest hit of the segment a0 .. a1 (units): flags a2, the moby a3 left out, the record t0.
// orig: L1:0x002d3c80
void segment_collide_v(Ctx& c) {
    const Query q(c, "segment_collide_v");
    const Position a(c.r32(4)), b(c.r32(5));
    const Record rec(c.r32(8));
    c.set32(2, Collide::segment(a.v, b.v, c.r32(6), c.r32(7), rec.get()));
}

// The nearest contact of the sphere at a0, radius f12: flags a1, the moby a2 left out. With flag 0x40 every triangle touched is
// listed instead, and their count returned.
// orig: L1:0x002d4ce0
void sphere_collide_v(Ctx& c) {
    const Query q(c, "sphere_collide_v");
    const Position p(c.r32(4));
    c.set32(2, Collide::sphere(p.v, c.fpr[12], c.r32(5), c.r32(6)));
}

// The same for the upright capsule with its bottom at a0, radius f12, height f13.
// orig: L1:0x002d59d0
void capsule_collide_v(Ctx& c) {
    const Query q(c, "capsule_collide_v");
    const Position p(c.r32(4));
    c.set32(2, Collide::capsule(p.v, c.fpr[12], c.fpr[13], c.r32(5), c.r32(6)));
}

// The mobys the sphere at a0, radius f12, touches, listed at grid_query_out; their count. Flags a1, the moby a2 left out, the
// record a3.
// orig: L1:0x002d68b8
void mobys_in_sphere(Ctx& c) {
    const Query q(c, "mobys_in_sphere");
    const Position p(c.r32(4));
    const Record rec(c.r32(7));
    c.set32(2, Collide::mobys_in_sphere(p.v, c.fpr[12], c.r32(5), c.r32(6), rec.get()));
}

// The sphere at a0, radius f12, against the hero's own collision mesh.
// orig: L1:0x002d71e0
void sphere_mesh_collide(Ctx& c) {
    const Query q(c, "sphere_mesh_collide");
    const Position p(c.r32(4));
    c.set32(2, Collide::sphere_mesh(p.v, c.fpr[12]));
}

void collision_register() {
    using rc::Ret;
    register_copies([](const ImageTable& t) { return t.f.segment_collide_v; }, segment_collide_v, "segment_collide_v", Ret::Int);
    register_copies([](const ImageTable& t) { return t.f.sphere_collide_v; }, sphere_collide_v, "sphere_collide_v", Ret::Int);
    register_copies([](const ImageTable& t) { return t.f.capsule_collide_v; }, capsule_collide_v, "capsule_collide_v", Ret::Int);
    register_copies([](const ImageTable& t) { return t.f.mobys_in_sphere; }, mobys_in_sphere, "mobys_in_sphere", Ret::Int);
    register_copies([](const ImageTable& t) { return t.f.sphere_mesh_collide; }, sphere_mesh_collide, "sphere_mesh_collide", Ret::Int);
}

}  // namespace rac2::game
