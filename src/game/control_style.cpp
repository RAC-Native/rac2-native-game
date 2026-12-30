// See control_style.h. The addresses are level 1's, all in the hero's block (image_table.h's debug_pos, the same layout and
// place in every image) or the resident data (the pad, the Camera options): every level's.
#include "game/control_style.h"

#include "game/camera/cameras.h"
#include "game/hero/hero.h"
#include "game/image_table.h"
#include "game/ovl/camera_port.h"
#include "game/ovl/ovl_common.h"

#include <rac/control/aim.h>
#include <rac/control/lock.h>
#include <rac/control/remap.h>
#include <rac/control/shot.h>
#include <runtime/recomp/rc_kernel.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <vector>

namespace rac2::game {

namespace {

namespace rcl = rac::control;
using rcl::Vec3;

// --- the game's memory ---------------------------------------------------------------------------------------------------
constexpr uint32_t STICK_RX = 0x00138280, STICK_RY = 0x00138284;      // the right stick, -1 .. 1 (down positive)
// The Camera options' up / down and left / right, as the follow camera signs the stick with them (0x4281a8): up / down as it is at 0
// (down looks down), else swapped; left / right swapped at 0, else as it is. The game's first-person aim (0x2ca928) reads the first one the
// other way round and not the second: the aim is the follow camera's.
constexpr uint32_t OPTION_Y = 0x001a7ba4, OPTION_X = 0x001a7ba8;
constexpr uint32_t SHOT_MATRIX = 0x0018a550;    // the firing hand's frame (0x2b0318 copies the hero's): 3 rows
constexpr uint32_t SHOT_DIRECTION = 0x0018a580; // its forward: the shots' direction
constexpr uint32_t SHOT_ANGLES = 0x0018a590;    // +4 its pitch (up positive), +8 its yaw: the auto-aim's cone
constexpr uint32_t AUTO_TARGET = 0x0018aa18, NEAR_TARGET = 0x0018b270;  // the mobys the shots are turned to
constexpr uint32_t WEAPON_MOBY = 0x0018b040, WEAPON = 0x0018b068;      // the item in hand: its moby, its number
constexpr uint32_t WEAPON_CHOSEN = 0x001a7398;  // the weapon chosen (Circle takes it out over the wrench, 0x2b1d68)
constexpr uint32_t WEAPON_ASKED = 0x0018c0e8;   // an item asked into his hand (the quick select's, 0x2b1d68)
constexpr uint32_t WEAPON_NEXT = 0x0018c104;    // the item in his hand or on its way there (0x2b1d68: the one before is put away first)
constexpr uint32_t STRAFE = 0x0018b274;         // (halfword) frames left of the strafe (0x2b4070: L2 / R2 held keep it at 1)
constexpr uint32_t TURN_FORWARD = 0x00189fb0, TURN_YAW = 0x00189fc0, TURN_SPEED = 0x00189fc4;  // where he turns to (0x2b4840)
constexpr uint32_t FIRST_PERSON = 0x0018b320;   // the game's first-person aim is on (0x2ca928)
constexpr uint32_t FIRST_PERSON_WAIT = 0x0018c354;  // frames before a weapon fires in it (40 from the last in third person)
constexpr uint32_t STATE = 0x0018c0b4, STATE_GROUP = 0x0018c0bc, HERO_MOBY = 0x0018c0b0;
constexpr uint32_t HERO_BUSY = 0x0018c0d4, HERO_RATCHET = 0x0018c2ec;  // (0x2cbbe8's: the first one 0, the second not)
constexpr uint32_t PLANET_CENTRE = 0x00189ed0;  // the small planet he is on
constexpr uint32_t HERO_UP = 0x00189e40;        // his own up (the frame 0x189e20's third row)
constexpr uint32_t HERO_GROUND = 0x0018c0e3;    // (byte, 0x2c8b80) 0 the world's up, 1 a magnet surface, 2 a small planet: his own
constexpr uint32_t PAD_HELD = 0x00138320;       // the buttons held; bit 2 L1, the game's first-person aim
// Where a state that takes him along goes (0x2b7a98, his own states' updates): set by the state's first frames to the stick's heading, else
// to a moby's near him, and kept to its end
constexpr uint32_t WAY_DIRECTION = 0x0018a9e0, WAY_TARGET = 0x0018aa04, WAY_SET = 0x0018aa08, WAY_YAW = 0x0018aa0c;
constexpr uint32_t HERO_NO_AIM = 0x0018c0dc;    // (byte) the throws do not follow the camera (0x3731a8)
constexpr int kFixedCamera = 5, kFollowCamera = 0;                     // the camera types' ids

// the items fired with Circle that have a direction: the ones with ammo (the items' records, level 1 0x26382e), the
// Sheepinator (16) and the Walloper (53); not the wrench, the gadgets, the Visibomb Gun's own flight
constexpr uint64_t bits(std::initializer_list<int> l) {
    uint64_t b = 0;
    for (const int i : l) b |= uint64_t{1} << i;
    return b;
}
constexpr uint64_t kWeapons = bits({12, 14, 16, 17, 18, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 34, 37, 41, 42, 43, 44, 45, 53});
constexpr uint64_t kAuto = bits({18, 22, 28, 29, 30, 34, 44}), kHeavy = bits({23, 27, 42, 43, 45, 53});
constexpr uint64_t kPlaced = bits({12, 32, 41});  // thrown where their own mark on the ground is: no reticle
// The thrown ones (0x3731a8, their numbers as their updates give them): how far at most, the speed over the ground and the fall, a frame;
// how high over his feet they leave (measured; 0: as high as the weapon is) and their size against the ground (0x3f02b8's sphere).
// (The glove's bombs alone go farther in the game's own first-person state, which the aim never is in.)
struct Arc {
    int item;
    float most, speed, fall, high, size;
};
constexpr float kFall = 11.0f / 3600.0f;
constexpr Arc kArcs[] = {
    {12, 10.0f, 10.0f / 60.0f, kFall, 0.75f, 0.0f},  // the Bomb Glove
    {17, 5.0f, 10.0f / 60.0f, kFall, 0.0f, 0.0f},   // the Decoy Glove
    {32, 4.5f, 8.0f / 60.0f, kFall, 0.2f, 0.0f},    // the Spiderbot Glove
    {37, 10.0f, 15.0f / 60.0f, 14.6f / 3600.0f, 0.0f, 0.0f},  // the Bouncer
    {41, 4.5f, 15.0f / 60.0f, kFall, 0.75f, 0.0f},   // the Miniturret Glove
    {42, 12.0f, 15.0f / 60.0f, 12.0f / 3600.0f, 0.95f, 0.25f},  // the Gravity Bomb, the Mini-Nuke
};
constexpr int kWrench = 10;
constexpr int kMeleeGroup = 6;   // the hero's state group of the wrench's swings
constexpr int kSwingWait = 20;   // frames the wrench is waited to swing once in his hand
constexpr int kLavaGun = 29;
constexpr int kWalloper = 53;    // (no shot: a punch, the hero's state 0x1f)
constexpr int kPunch = 0x1f, kThrow = 0x22, kThrowMoving = 0x83;  // the hero's states of the Walloper and of the thrown ones
constexpr float kPunchCone = 0.873f;  // (50 degrees: a target of the punch's own this near the aim keeps it)
constexpr int kPulseRifle = 23;  // (in the first-person aim it zooms: it keeps the third person's shot, turned by us)
// The Chopper's update (level 1 0x3afdb8) throws one disc at once when the first-person flag is on and its wait is over, and another
// when the hero's third-person throw (state 131) reaches its frame: the aim never puts him in the game's first-person state, so both
// threw (#40). Its wait is kept from ending: the throw's disc alone, aimed as the flag aims it.
constexpr bool chopper(int item) { return item == 22 || item == 65 || item == 83 || item == 84; }  // (and the Multi-Star, Mega, Ultra)

constexpr float kPivotUp = 1.6f;     // the aim's pivot over the hero's feet
constexpr float kWall = 0.35f;       // the view kept this far from what it meets
constexpr int kEase = 8;             // the view's frames in and out (aim.h's)
constexpr float kTurn = 0.35f, kTurnMost = 0.25f;  // his turn to the aim: the part of the way left, the most a frame (radians)
constexpr float kFar = 128.0f;       // the centre ray (the game's own, 0x375d50)

// --- the state ---------------------------------------------------------------------------------------------------------
std::mutex g_m;
rcl::Settings g_next;                    // (g_m) the host's
float g_mouse_yaw = 0.0f, g_mouse_pitch = 0.0f;  // (g_m) the Direct mouse's angles, not taken yet
std::atomic<uint32_t> g_rev{0};
std::atomic<uint32_t> g_feel{0};         // bit 0 gameplay with a weapon, bit 1 aiming, bits 8.. the WeaponFeel
// the game's thread only
rcl::Settings g_s;
uint32_t g_taken = 0;
rcl::Aim g_aim;
bool g_want = false, g_ready = false, g_on = false;
enum class Swing { kNone, kComing, kOn } g_swing = Swing::kNone;  // the wrench out for a swing (Square) while aiming
int g_swing_wait = 0;
uint64_t g_frame_vsync = 0;              // the last camera update
int g_in = 0;                            // the view's ease, 0 .. kEase
float g_back = 0, g_right = 0, g_up = 0; // the view's offset, kept while it eases out
float g_pivot_z = 0;                     // (the world's up) the pivot's height, eased
float g_pivot_low = 0;                   // (another up) how far the eased pivot is under his own
Vec3 g_pivot_pos{};                      // his place a frame ago
bool g_pivot_set = false;
// the Lock-Strafe Mode (lock_view)
rcl::Lock g_lock;
int g_lin = 0;                           // its view's ease, 0 .. kEase
float g_lyaw = 0, g_lpitch = 0;          // its last aim (the elevation, up positive), kept while it eases out
Vec3 g_leye{};                           // its last eye, the same
Vec3 g_point{};                          // what the screen's centre is on
bool g_point_met = false;                // (else nothing within the ray: the sky)

bool log_on() {
    static const bool on = std::getenv("RAC2_CONTROL_LOG") != nullptr;
    return on;
}

Vec3 vec(uint32_t a) { return {lwc1(a), lwc1(a + 4), lwc1(a + 8)}; }
void put(uint32_t a, const Vec3& v) {
    swc1(a, v.x);
    swc1(a + 4, v.y);
    swc1(a + 8, v.z);
}

float dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 cross(const Vec3& a, const Vec3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

// v by the least rotation that takes the direction a to b
Vec3 turned(const Vec3& v, const Vec3& a, const Vec3& b) {
    const float l = rcl::length(a) * rcl::length(b);
    if (l < 1e-6f) return v;
    const Vec3 k{(a.y * b.z - a.z * b.y) / l, (a.z * b.x - a.x * b.z) / l, (a.x * b.y - a.y * b.x) / l};  // (the axis times the sine)
    const float cos = (a.x * b.x + a.y * b.y + a.z * b.z) / l;
    if (cos < -0.99f) return v;
    const Vec3 kv{k.y * v.z - k.z * v.y, k.z * v.x - k.x * v.z, k.x * v.y - k.y * v.x};
    return v * cos + kv + k * ((k.x * v.x + k.y * v.y + k.z * v.z) / (1.0f + cos));
}

// The frame the aim's heading and pitch are measured in: the world's, but with the Gravity Boots on a magnet surface or on a small planet
// z is the hero's own up, and x and y go along with it by the least turn, so that a heading stays where it was as he walks round.
struct Frame {
    Vec3 x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1};
    bool world = true;  // (the world's own: nothing to turn, the numbers to the bit)
    Vec3 in(const Vec3& v) const { return world ? v : Vec3{dot(v, x), dot(v, y), dot(v, z)}; }
    Vec3 out(const Vec3& v) const { return world ? v : x * v.x + y * v.y + z * v.z; }
};
Frame g_frame;
constexpr float kFrameTurn = 0.35f;  // the part of the way to his up a frame (an edge he walks over)

bool own_up() { return lbu(HERO_GROUND) == 1 || lbu(HERO_GROUND) == 2; }

void frame_step(bool held) {
    Vec3 up{0, 0, 1};
    if (own_up()) {
        const Vec3 u = vec(HERO_UP);
        if (const float l = rcl::length(u); l > 0.5f) up = u * (1.0f / l);
    }
    if (!held) g_frame = Frame{};
    if (g_frame.world && up.z > 0.99999f) return;
    const Vec3 old = g_frame.z;
    if (dot(old, up) < -0.98f) {  // (upside down at once: any frame with that up)
        g_frame.y = cross(up, g_frame.x);
        if (rcl::length(g_frame.y) < 0.1f) g_frame.y = cross(up, {0, 1, 0});
    } else {
        const Vec3 part = old + (up - old) * kFrameTurn;
        const Vec3 to = held && rcl::length(up - old) > 0.002f ? part * (1.0f / rcl::length(part)) : up;
        g_frame.y = turned(g_frame.y, old, to);
        up = to;
    }
    g_frame.z = up;
    g_frame.x = cross(g_frame.y, up);
    g_frame.x = g_frame.x * (1.0f / rcl::length(g_frame.x));
    g_frame.y = cross(up, g_frame.x);
    g_frame.world = false;
}

const rcl::Settings& settings() {
    if (const uint32_t r = g_rev.load(std::memory_order_acquire); r != g_taken) {
        std::lock_guard<std::mutex> lock(g_m);
        g_s = g_next;
        g_taken = g_rev.load(std::memory_order_relaxed);
    }
    return g_s;
}

int held_item() { return lw(WEAPON); }
bool is_weapon(int item) { return item > 0 && item < 64 && (kWeapons >> item & 1) != 0; }
// the wrench in hand, a weapon chosen: the aim takes it out
bool weapon_away() { return held_item() == kWrench && is_weapon(lw(WEAPON_CHOSEN)); }
// a weapon on its way to his hand: for a few frames the item before is still in it, then nothing (the aim, once on, holds meanwhile)
bool weapon_coming() { return g_on && is_weapon(lw(WEAPON_NEXT)) && held_item() != lw(WEAPON_NEXT); }

// Square while aiming: the game puts the weapon away, takes the wrench and swings it (0x2b1d68). The aim holds meanwhile, and the weapon
// is asked back once the swing is over (a combo's last one): asked any sooner, the swing goes on with the weapon in hand and hits nothing.
void swing_step() {
    if (!g_want || lw(WEAPON_NEXT) != kWrench || !is_weapon(lw(WEAPON_CHOSEN))) {
        g_swing = Swing::kNone;
        return;
    }
    if (g_swing == Swing::kNone) {
        if (!g_on) return;  // (L2 pressed with the wrench out: weapon_away)
        g_swing = Swing::kComing;
        g_swing_wait = 0;
    }
    if (lw(STATE_GROUP) == kMeleeGroup) {
        g_swing = Swing::kOn;
    } else if (held_item() == kWrench && (g_swing == Swing::kOn || ++g_swing_wait > kSwingWait)) {
        sw(WEAPON_ASKED, lwu(WEAPON_CHOSEN));
    }
}

// Where the game lets its own first-person aim act (0x2cbbe8's conditions, without its option), with a weapon in hand, or the wrench over
// one, and his up the world's or his own ground's (tilted on neither: the strafe as it was). Null: the aim can; else why not, for the log.
const char* why_not(const rcl::Settings& s) {
    if (lwu(HERO_MOBY) == 0) return "no hero";
    const uint32_t cam = camera_view().active;
    if (cam == 0) return "no camera";
    if (camera_at(cam).type == kFixedCamera && !s.fixed_camera_aim) return "a fixed camera of the level";
    if (lbu(HERO_BUSY) != 0 || lw(STATE_GROUP) == 0x14 || lw(HERO_RATCHET) == 0) return "the hero is held";
    const int st = lw(STATE);
    if (st == 0x6f || st == 0x31 || st == 0x1c || st == 0x8c || st == 1 || st == 0x1d) return "the hero's state";
    if (lw(FIRST_PERSON) != 0) return "the first-person aim";
    if (!own_up() && hero_view().vec_20.z < 0.95f) return "not upright";
    if (!is_weapon(held_item()) && !weapon_away() && g_swing == Swing::kNone && !weapon_coming()) return "no weapon in hand";
    return nullptr;
}

// the segment from a to b against the level (and the mobys the camera stops at), or with the ray's flags every moby; the hero left out
bool collide(const Vec3& a, const Vec3& b, uint32_t flags, Vec3* hit) {
    const ImageTable& t = image_row("control_style");
    camport::EeFrame f(0x20);
    put(f.at(0), a);
    put(f.at(0x10), b);
    sw(f.at(0xc), 0x3f800000u);
    sw(f.at(0x1c), 0x3f800000u);
    rc::Ctx& c = f.c;
    c.set32(4, static_cast<int32_t>(f.at(0)));
    c.set32(5, static_cast<int32_t>(f.at(0x10)));
    c.set32(6, static_cast<int32_t>(flags));
    c.set32(7, static_cast<int32_t>(lwu(HERO_MOBY)));
    c.set32(8, 0);
    rc::call(c, t.f.segment_collide_v);
    if (c.s32(2) == 0) return false;
    *hit = vec(t.g.coll_hit_point);
    return true;
}
// from `a` toward `b`, stopped short of a wall
Vec3 reach(const Vec3& a, const Vec3& b) {
    const Vec3 d = b - a;
    const float l = rcl::length(d);
    if (l < 1e-3f) return a;
    Vec3 hit;
    if (!collide(a, a + d * ((l + kWall) / l), 0x12, &hit)) return b;
    return a + d * (std::max(0.0f, rcl::length(hit - a) - kWall) / l);
}

struct Rows {
    Vec3 fwd, left, up;
};
Rows rows_of(float yaw, float pitch) {  // (in g_frame, out in the world)
    const float cy = std::cos(yaw), sy = std::sin(yaw), cp = std::cos(pitch), sp = std::sin(pitch);
    return {g_frame.out({cy * cp, sy * cp, sp}), g_frame.out({-sy, cy, 0.0f}), g_frame.out({-cy * sp, -sy * sp, cp})};
}

// The shots: the firing hand's frame turned onto the first thing the ray through the screen's centre meets (the weapons the first-person
// flag does not serve read it; the others turn their own shot from it, at most 20 degrees), no auto-aim
void write_shot(const Vec3& eye, const Rows& r, const Vec3& pivot) {
    const uint32_t w = lwu(WEAPON_MOBY);
    const Vec3 from = w != 0 ? vec(w + 0x10) : pivot;
    // (from the weapon's depth on: what stands between the eye and him is not aimed at, the shot would come back past him)
    const Vec3 start = eye + r.fwd * std::max(0.0f, dot(from - eye, r.fwd));
    Vec3 hit;
    const bool met = collide(start, start + r.fwd * kFar, 0, &hit);
    const Vec3 target = rcl::aim_point(start, r.fwd, kFar, met ? &hit : nullptr, 0.0f);
    g_point = target;
    g_point_met = met;
    // (he stands against a wall, the gun in it: the aimed point is behind the gun, the shot goes the view's way, not back at him)
    const Vec3 dir = dot(target - from, r.fwd) < 0.2f ? r.fwd : rcl::shot_toward(from, target, 1.0f, r.fwd);
    Vec3 f, l, u;
    if (!rcl::frame_on(dir, f, l, u)) return;
    put(SHOT_MATRIX, f);
    put(SHOT_MATRIX + 0x10, l);
    put(SHOT_MATRIX + 0x20, u);
    put(SHOT_DIRECTION, f);
    swc1(SHOT_ANGLES + 4, std::asin(std::clamp(f.z, -1.0f, 1.0f)));
    swc1(SHOT_ANGLES + 8, std::atan2(f.y, f.x));
    sw(AUTO_TARGET, 0);
    sw(NEAR_TARGET, 0);
}

// The follow camera underneath kept behind the aim, its own turn still: let go, the view stays where the player looks. (Its work block:
// +0x160 the vector from its pivot to it, +0x1c0 / +0x1c8 the stick eased with their speeds: 0x428328.)
void follow_behind(uint32_t cam, float yaw) {
    const uint32_t work = camera_at(cam).work;
    if (work == 0) return;
    if (g_frame.world) {
        const float x = lwc1(work + 0x160), y = lwc1(work + 0x164), l = std::sqrt(x * x + y * y);
        swc1(work + 0x160, -std::cos(yaw) * l);
        swc1(work + 0x164, -std::sin(yaw) * l);
    } else {  // (its own up is the hero's: 0x1b9540)
        const Vec3 v = g_frame.in(vec(work + 0x160));
        const float l = std::sqrt(v.x * v.x + v.y * v.y);
        put(work + 0x160, g_frame.out({-std::cos(yaw) * l, -std::sin(yaw) * l, v.z}));
    }
    for (const uint32_t o : {0x1c0u, 0x1c4u, 0x1c8u, 0x1ccu}) sw(work + o, 0);
}

// Him turned to the aim: the game's strafe turns him only while he walks, its first-person aim (0x2ca928) always, through these.
// On his own ground (0x2b4788) it is a turn about his up, of the frame his three angles make, put back into them (0x2b4708, 0x314e80).
void hero_turn_own(const Rows& r) {
    const uint32_t rot = hero_view().rot.ee_addr();
    const Vec3 a = vec(rot);
    const float cx = std::cos(a.x), sx = std::sin(a.x), cy = std::cos(a.y), sy = std::sin(a.y), cz = std::cos(a.z), sz = std::sin(a.z);
    const Vec3 f{cy * cz, cy * sz, -sy}, l{sx * sy * cz - cx * sz, sx * sy * sz + cx * cz, sx * cy};
    const float d = std::clamp(std::atan2(dot(r.fwd, l), dot(r.fwd, f)) * kTurn, -kTurnMost, kTurnMost), c = std::cos(d), s = std::sin(d);
    const Vec3 nf = f * c + l * s, nl = l * c - f * s;
    const float z = std::atan2(nf.y, nf.x), y = std::atan2(-nf.z, std::sqrt(nf.x * nf.x + nf.y * nf.y));
    const float lx = nl.x * std::cos(z) + nl.y * std::sin(z), ly = nl.y * std::cos(z) - nl.x * std::sin(z);
    put(rot, {std::atan2(lx * std::sin(y) + nl.z * std::cos(y), ly), y, z});
    put(TURN_FORWARD, r.fwd);
    swc1(TURN_YAW, std::atan2(r.fwd.y, r.fwd.x));
    sw(TURN_SPEED, 0);
}
void hero_toward(const Rows& r, float yaw) {
    if (own_up()) return hero_turn_own(r);
    if (!g_frame.world) yaw = std::atan2(r.fwd.y, r.fwd.x);
    const uint32_t rot = hero_view().rot.ee_addr() + 8;
    const float now = lwc1(rot), d = rcl::angle_add(yaw, -now);
    swc1(rot, rcl::angle_add(now, std::clamp(d * kTurn, -kTurnMost, kTurnMost)));
    put(TURN_FORWARD, r.fwd);
    swc1(TURN_YAW, yaw);
    sw(TURN_SPEED, 0);
}

// The Walloper's punch and the throws take him along: with the stick toward the camera they went there, his back to what is aimed at. Aimed,
// they go the aim's way (R&C 1's: never toward the camera), a punch at what the game found near it.
void way_to_aim(const Rows& r) {
    const int st = lw(STATE);
    if (st != kPunch && st != kThrow && st != kThrowMoving) return;
    const Vec3 up = own_up() ? g_frame.z : Vec3{0, 0, 1}, flat = r.fwd - up * dot(r.fwd, up);
    const float l = rcl::length(flat), yaw = std::atan2(r.fwd.y, r.fwd.x);
    if (l < 1e-3f) return;
    if (st == kPunch && lw(WAY_SET) == 0 && lwu(WAY_TARGET) != 0 && std::fabs(rcl::angle_add(lwc1(WAY_YAW), -yaw)) < kPunchCone) return;
    sw(WAY_SET, 1);
    sw(WAY_TARGET, 0);
    swc1(WAY_YAW, yaw);
    put(WAY_DIRECTION, flat * (1.0f / l));
}

// The weapon in hand's update (its class's, called by the hero's, 0x2b29a8, through the moby's +0x64), ours around the original. While
// the aim is on it runs with the first-person flag set: no auto-aim of its own, a ray of its own through the screen's centre (0x375d50),
// its own reticle; and the reticle drawn for the ones that show none. Taken in place of a weapon's update when it is first aimed with
// (the dispatch's table, no override of the recompiler's): in Third Person nothing is replaced.
struct Taken {
    const char* image;
    uint32_t addr;
    rc::Fn original;
};
std::vector<Taken> g_weapons;

void reticle(rc::Ctx& c, uint32_t moby) {
    const uint32_t f = image_row("control_style").f.screen_effects_draw - 0x100;  // (0x2d08a0, right before it in every image)
    c.fpr[12] = 1.0f;   // its size, its angle, (unused here)
    c.fpr[13] = 0.0f;
    c.fpr[14] = 90.0f;
    c.set32(4, static_cast<int32_t>(moby));
    c.set32(5, 0x600fff0f);  // the colour the weapons ask
    c.set32(6, 0);           // at the screen's centre
    c.set32(7, 0x26);        // the picture
    c.set32(8, -1);
    c.set32(9, 4);
    rc::call(c, f);
}
// how many reticles wait to be drawn (0x2d08a0's own address of the count: lui v0 at +0x10, addiu t3, v0 at +0x14, lw +0x120(t3))
int reticles() {
    const uint32_t f = image_row("control_style").f.screen_effects_draw - 0x100;
    return lw((lwu(f + 0x10) << 16) + static_cast<uint32_t>(static_cast<int16_t>(lwu(f + 0x14))) + 0x120);
}

// A thrown one, with the first-person aim's button held for the throw (0x3731a8): it goes toward where the view's ray meets the hero's
// ground, no nearer and no farther than it can, and its arc is made over his own ground, whatever the pitch. Given a ray, and an eye over
// him for it to start from, that end where a throw that passes through the aimed point comes down to his ground (the throw tried as the
// game makes it, a small planet pulling toward its centre): over the sky, the farthest throw.
constexpr float kMarkNear = 0.06f;
constexpr int kArcStep = 6;         // the arc tried against the ground in pieces of this many frames
constexpr float kEdge = 0.4f;
constexpr float kRayDown = 0.05f;  // (nearly level: the game's own levelling of the ray holds for a small pitch only)
bool throw_ray(const Arc& a, uint32_t moby, Vec3* ray, Vec3* from, bool* lands) {
    const Vec3 hero = vec(hero_view().pos.ee_addr()), up = own_up() ? g_frame.z : Vec3{0, 0, 1};
    const auto over = [&](const Vec3& v) { return v - up * dot(v, up); };
    const Vec3 eye = vec(camera_view().position.ee_addr()) - hero, fwd = vec(camera_view().rows.r0.ee_addr());
    const Vec3 to = g_point_met ? g_point - hero : over(eye) + over(fwd) * kFar;
    const float d = rcl::length(over(to));
    if (d < 0.1f) return false;
    const Vec3 dir = over(to) * (1.0f / d), at_weapon = vec(moby + 0x10) - hero, centre = vec(PLANET_CENTRE) - hero;
    const Vec3 gun = a.high > 0.0f ? over(at_weapon) + up * a.high : at_weapon, under = up * -a.size;
    const float out = dot(centre, up) < 0.0f ? 1.0f : -1.0f;  // (on a ball, or inside one)
    const bool ball = lbu(HERO_GROUND) == 2 && std::fabs(dot(centre, up)) > 0.98f * rcl::length(centre);
    float stopped = 0.0f;  // (how far the last try that fell short got)
    const auto passes_over = [&](float far) {
        stopped = d;
        const Vec3 way = dir * far - gun, flat = over(way);
        const float l = rcl::length(flat), t = l / a.speed;
        if (l < 0.05f) return false;
        Vec3 at = gun, v = flat * (a.speed / l) + up * (dot(way, up) / t + a.fall * t * 0.5f);
        Vec3 last = at, hit;
        for (int i = 1; i <= 300; ++i) {
            at = at + v;
            const Vec3 pull = at - centre;
            v = v - (ball ? pull * (out / rcl::length(pull)) : up) * a.fall;
            const bool there = dot(at, dir) >= d;
            if (!there && i % kArcStep != 0) continue;
            if (collide(hero + last + under, hero + at + under, 0x12, &hit) && dot(hit - hero, dir) < d - 0.05f) {
                stopped = dot(hit - hero, dir);  // (the ground on the way)
                return false;
            }
            if (there) return dot(at + under - to, up) > 0.0f;
            last = at;
        }
        return false;
    };
    float far = a.most;
    *lands = g_point_met && passes_over(far);
    if (*lands) {
        float low = 0.5f, edge = d;
        for (int i = 0; i < 9; ++i) {
            const float mid = (low + far) * 0.5f;
            if (passes_over(mid)) {
                far = mid;
            } else {
                low = mid;
                edge = stopped;
            }
        }
        if (edge < d - kEdge) far = std::min(a.most, far + kEdge);  // (over the edge of a step, not grazing it)
    }
    const float part = 1.0f - std::sqrt(1.0f - far / a.most);  // (the game's own ease of the distance, 0x310460, undone)
    *ray = dir * std::cos(kRayDown) - up * std::sin(kRayDown);
    *from = hero + over(eye) + up * (part * a.most * std::tan(kRayDown));
    return true;
}

// The shots in flight on his own ground: the game turns a shot's velocity with the up where it is (0x374498), so that it goes round a small
// planet at the height it left at, whatever is under the reticle and over the sky alike. Aimed, it goes straight where the reticle is: the
// bend of the ones the weapon's update has just let go is 0. (Not the Synthenoids, which stay about him.)
constexpr int kFlights = 128, kSynthenoid = 31;
struct Flights {
    uint32_t moby[kFlights];
};
bool flights_read(Flights* f) {
    const ImageTable* t = image_table();
    if (!own_up() || t == nullptr || t->g.flight_frames == 0) return false;
    for (uint32_t i = 0; i < kFlights; ++i) f->moby[i] = lwu(t->g.flight_frames + i * 0x20 + 0x1c);
    return true;
}
void flights_straight(const Flights& before) {
    const uint32_t at = image_table()->g.flight_frames;
    for (uint32_t i = 0; i < kFlights; ++i) {
        const uint32_t e = at + i * 0x20, moby = lwu(e + 0x1c);
        if (moby == 0 || moby == before.moby[i]) continue;
        for (const uint32_t o : {0x10u, 0x14u, 0x18u}) swc1(e + o, 0.0f);  // (on a ball, on a cylinder, on a magnet surface)
    }
}

void weapon_update(rc::Ctx& c) {
    const uint32_t moby = c.r32(4), addr = lwu(moby + 0x64);
    const char* const image = rc::overlay_name();
    rc::Fn original = nullptr;
    for (const Taken& t : g_weapons)
        if (t.addr == addr && t.image == image) original = t.original;
    if (!g_on || moby != lwu(WEAPON_MOBY) || lw(FIRST_PERSON) != 0) return original(c);
    const int item = held_item(), before = reticles();
    const bool flag = item != kPulseRifle && item != kWalloper;
    if (flag) {
        sw(FIRST_PERSON, 1);
        sw(FIRST_PERSON_WAIT, chopper(item) ? 2 : 0);
    }
    const Vec3 rows[3] = {vec(moby + 0xc0), vec(moby + 0xd0), vec(moby + 0xe0)};
    if (item == kLavaGun) {  // (its stream leaves along the gun, -row 1, which his idle animation waves about: turned to the aim)
        for (int i = 0; i < 3; ++i) put(moby + 0xc0 + 0x10 * static_cast<uint32_t>(i), turned(rows[i], rows[1] * -1.0f, vec(SHOT_DIRECTION)));
    }
    const Arc* arc = nullptr;
    for (const Arc& a : kArcs)
        if (a.item == item) arc = &a;
    const uint32_t view = camera_view().rows.r0.ee_addr(), place = camera_view().position.ee_addr(), held = lwu(PAD_HELD);
    const Vec3 seen = vec(view), eye = vec(place);
    Vec3 ray, from;
    bool lands = false;  // (on the aimed point)
    const rc::Ctx called = c;  // (throw_ray calls the game's collision: the update's own registers put back)
    bool thrown = arc != nullptr && lbu(HERO_NO_AIM) == 0;
    if (thrown) {
        const camport::CtxScope in(c);
        thrown = throw_ray(*arc, moby, &ray, &from, &lands);
    }
    c = called;
    const uint32_t mark = lwu(moby + 0x68);  // (the mark on the ground, first in the weapon's own data)
    const Vec3 marked = thrown ? vec(mark) : Vec3{};
    if (thrown) {
        put(view, ray);
        put(place, from);
        sw(PAD_HELD, held | 4u);
    }
    Flights flights;
    const bool straight = arc == nullptr && item != kSynthenoid && flights_read(&flights);
    original(c);
    if (straight) flights_straight(flights);
    if (thrown) {
        put(view, seen);
        put(place, eye);
        sw(PAD_HELD, held);
        // (drawn a little nearer the eye than the ground, 0x373808: the eye it was given is not the view's; and where a throw over level
        // ground would end: on a slope the aimed point, where this one does)
        if (const Vec3 now = vec(mark); rcl::length(now - marked) > 0.0f)
            put(mark, lands ? g_point + (eye - g_point) * kMarkNear : now + (eye - from) * kMarkNear);
    }
    if (item == kLavaGun)
        for (int i = 0; i < 3; ++i) put(moby + 0xc0 + 0x10 * static_cast<uint32_t>(i), rows[i]);
    if (flag) sw(FIRST_PERSON, 0);
    if (reticles() == before && !(item < 64 && (kPlaced >> item & 1) != 0)) reticle(c, moby);
}

void take_weapon() {
    const uint32_t moby = lwu(WEAPON_MOBY), addr = moby != 0 ? lwu(moby + 0x64) : 0;
    const char* const image = rc::overlay_name();
    if (addr == 0 || image == nullptr) return;
    for (const Taken& t : g_weapons)
        if (t.addr == addr && t.image == image) return;
    g_weapons.push_back({image, addr, rc::lookup(addr)});
    rc::register_override(image, addr, &weapon_update);
}

// The Tractor Beam with Modern Gadgets on (Anya's #45): the right stick up / down pushes and pulls what it holds, the game seeing the
// stick level (its view stays level; left and right still turn it). Its moby's state (byte +0x20) is 3 while it holds, the moby held
// in the hero's +1472 (0x18a3e0). What it holds keeps itself that far from him: Oozla's pillars (their update, level 1 0x3d2c88, hands
// their vars +80 to 0x31ab20) keep the block's +52 in metres, 0 for 4.0 (0x31ab20's own). Written before the gadget's update, which
// runs before the moby's own each frame; put back to 0 when it lets go, so the original's 4 m holds again.
constexpr int kTractor = 46;
constexpr uint8_t kTractorHolds = 3;
constexpr uint32_t HERO_TRACTOR_HELD = 0x0018a3e0;
constexpr float kTractorOwn = 4.0f, kTractorNear = 4.0f, kTractorFar = 8.0f, kTractorRate = 0.1f;  // (metres; a frame, stick all the way)
struct Held {
    const char* image;
    uint32_t update, block;  // (the moby's update; the block, from its vars)
};
// (the code levels' images, as rc::overlay_name() gives them)
constexpr Held kHeld[] = {{"level01", 0x003d2c88, 80}, {"level02", 0x004288a0, 80}};
std::vector<Taken> g_gadgets;
float g_tractor_stick = 0.0f;  // (the stick's up / down the game did not see: -1 .. 1, down positive)
float g_tractor_far = kTractorOwn;
uint32_t g_tractor_held = 0, g_tractor_block = 0;

bool tractor_holds(const rcl::Settings& s) {
    const uint32_t moby = lwu(WEAPON_MOBY);
    return s.style == rcl::Style::kModern && s.gadget_modern && held_item() == kTractor && moby != 0 && lbu(moby + 0x20) == kTractorHolds;
}

uint32_t held_block(uint32_t held) {
    const char* const image = rc::overlay_name();
    if (held == 0 || image == nullptr) return 0;
    for (const Held& h : kHeld)
        if (std::strcmp(h.image, image) == 0 && lwu(held + 0x64) == h.update && lwu(held + 0x68) != 0) return lwu(held + 0x68) + h.block;
    return 0;
}

void tractor_update(rc::Ctx& c) {
    const uint32_t moby = c.r32(4), addr = lwu(moby + 0x64);
    const char* const image = rc::overlay_name();
    rc::Fn original = nullptr;
    for (const Taken& t : g_gadgets)
        if (t.addr == addr && t.image == image) original = t.original;
    const uint32_t held = moby == lwu(WEAPON_MOBY) && tractor_holds(settings()) ? lwu(HERO_TRACTOR_HELD) : 0;
    if (held != g_tractor_held) {
        if (g_tractor_block != 0) swc1(g_tractor_block + 52, 0.0f);
        g_tractor_held = held;
        g_tractor_block = held_block(held);
        g_tractor_far = kTractorOwn;
    }
    if (g_tractor_block != 0) {
        g_tractor_far = std::clamp(g_tractor_far - g_tractor_stick * kTractorRate, kTractorNear, kTractorFar);  // (up pushes)
        swc1(g_tractor_block + 52, g_tractor_far);
    }
    original(c);
}

void take_tractor() {
    const uint32_t moby = lwu(WEAPON_MOBY), addr = moby != 0 ? lwu(moby + 0x64) : 0;
    const char* const image = rc::overlay_name();
    if (addr == 0 || image == nullptr) return;
    for (const Taken& t : g_gadgets)
        if (t.addr == addr && t.image == image) return;
    g_gadgets.push_back({image, addr, rc::lookup(addr)});
    rc::register_override(image, addr, &tractor_update);
}

// The Lock-Strafe Mode's buttons (rac::control::lock_remap, R&C 3's or Deadlocked's layout) on RAC2's: crouch R1, jump Cross, fire Circle,
// the quick select Triangle, the wrench Square; the look (L2 held) the game's own first-person aim, L1 (PAD_HELD's bit 2), which takes
// the view and hides him. Only while the mode is in force (or in that first person): elsewhere (a vehicle, a level camera) the original's.
constexpr rcl::ActionBits kLockBits{rcl::ps2::kL1, rcl::ps2::kR1, rcl::ps2::kCross, rcl::ps2::kCircle, rcl::ps2::kTriangle, rcl::ps2::kSquare};

rc::PadState pad_filter(const rc::PadState& in, void*) {
    const rcl::Settings& s = settings();
    if (s.style == rcl::Style::kLockStrafe) {
        g_want = false;
        const ImageTable* t = image_table();
        const bool now = g_ready && t != nullptr && lw(t->g.game_mode) == 0 && rc::kernel_vsyncs() < g_frame_vsync + 8;
        if (!now) g_feel.store(0, std::memory_order_release);
        rc::PadState out = in;
        // (states 1 and 0x1d: his look's, L1 held; the mode suspended in them, its buttons not, or the look would let itself go)
        const int st = lw(STATE);
        if (now && (g_lock.active() || lw(FIRST_PERSON) != 0 || st == 1 || st == 0x1d)) out.buttons = static_cast<uint16_t>(rcl::lock_remap(in.buttons, true, s, kLockBits));
        return out;
    }
    if (s.style != rcl::Style::kModern) {
        g_want = false;
        return in;
    }
    // (the gameplay's: its camera ran within the last frames, a pause or a menu takes the buttons as they are)
    const ImageTable* t = image_table();
    const bool now = g_ready && t != nullptr && lw(t->g.game_mode) == 0 && rc::kernel_vsyncs() < g_frame_vsync + 8;
    if (!now) g_feel.store(0, std::memory_order_release);  // (the triggers let go in a pause, a menu, a load)
    // Only the original style passes both triggers to the weapon mod. Modern keeps
    // L2 for aim even when the player has turned Trigger Fire off.
    const rcl::Remapped r = rcl::remap(in.buttons, now, s);
    g_want = now ? r.aim : (in.buttons & rc::kPadL2) != 0;
    rc::PadState out = in;
    out.buttons = static_cast<uint16_t>(r.held);
    const bool beam = t != nullptr && lw(t->g.game_mode) == 0 && tractor_holds(s);  // (not `now`: the beam is no weapon's aim)
    g_tractor_stick = beam ? static_cast<float>(static_cast<int>(in.ry) - 0x80) / 127.0f : 0.0f;
    if (beam) out.ry = 0x80;
    return out;
}

void feel(bool ready, bool on) {
    const int item = held_item();
    const bool bit = item > 0 && item < 64;
    const rcl::WeaponFeel w = !ready && !on                  ? rcl::WeaponFeel::kNone
                              : bit && (kAuto >> item & 1)   ? rcl::WeaponFeel::kAuto
                              : bit && (kHeavy >> item & 1)  ? rcl::WeaponFeel::kHeavy
                                                             : rcl::WeaponFeel::kSemi;
    g_feel.store((ready ? 1u : 0u) | (on ? 2u : 0u) | static_cast<uint32_t>(w) << 8, std::memory_order_release);
}

// --- the Lock-Strafe Mode of R&C 3 and Deadlocked ("Blocco spostamento") -------------------------------------------------
// The mode is the engine's (rac::control::Lock: the stick, the limits, the camera's place behind the aim); here are RAC2's conditions, its
// collision and the parts of the Modern aim it shares: him turned to the aim with the game's own strafe, the shots to the screen's centre.
// In force in gameplay with the follow camera, whatever is in his hand; with a weapon he strafes. Suspended (the original's camera and
// buttons) where the Modern aim is (why_not), and in the game's own first-person aim, which its look (L2) is.
const char* lock_why_not() {
    const ImageTable* t = image_table();
    if (t == nullptr || lw(t->g.game_mode) != 0) return "not in gameplay";
    if (lwu(HERO_MOBY) == 0) return "no hero";
    const uint32_t cam = camera_view().active;
    if (cam == 0 || camera_at(cam).type != kFollowCamera) return "not the follow camera";
    if (lbu(HERO_BUSY) != 0 || lw(STATE_GROUP) == 0x14 || lw(HERO_RATCHET) == 0) return "the hero is held";
    const int st = lw(STATE);
    if (st == 0x6f || st == 0x31 || st == 0x1c || st == 0x8c || st == 1 || st == 0x1d) return "the hero's state";
    if (st >= 0x61 && st <= 0x64) return "the arrival";  // (out of his ship, 0x61 to 0x64: the strafe held it open, no shot nor other weapon till he moved)
    if (lw(FIRST_PERSON) != 0) return "the first-person aim";
    if (!own_up() && hero_view().vec_20.z < 0.95f) return "not upright";
    return nullptr;
}

void lock_view(const rcl::Settings& s) {
    g_frame_vsync = rc::kernel_vsyncs();
    const char* const why = s.style == rcl::Style::kLockStrafe ? lock_why_not() : "the style turned off";
    const uint32_t cam = camera_view().active;
    const Vec3 cam_pos = vec(camera_view().position.ee_addr()), cam_fwd = vec(camera_view().rows.r0.ee_addr());
    frame_step(g_lin > 0);
    const Vec3 cam_in = g_frame.in(cam_fwd);
    const float cam_yaw = std::atan2(cam_in.y, cam_in.x), cam_pitch = std::asin(std::clamp(cam_in.z, -1.0f, 1.0f));

    rcl::LockTuning t = rcl::lock_tuning(s.lock_layout);
    t.invert_yaw = t.invert_pitch = false;  // (the stick signed below as the game's Camera options turn the follow camera)
    rcl::LockInput in;
    in.allowed = why == nullptr;
    in.weapon = is_weapon(held_item());
    const float rx = lwc1(STICK_RX), ry = lwc1(STICK_RY);
    in.rx = lw(OPTION_X) != 0 ? -rx : rx;  // (the Lock turns the heading by -rx, the Modern aim by +rx: see control_style_view)
    in.ry = lw(OPTION_Y) != 0 ? -ry : ry;
    {
        std::lock_guard<std::mutex> lock(g_m);
        in.mouse_yaw = -g_mouse_yaw, in.mouse_pitch = g_mouse_pitch;
        g_mouse_yaw = g_mouse_pitch = 0.0f;
    }
    in.camera_yaw = cam_yaw;
    in.camera_pitch = -cam_pitch;

    // the pivot over his feet (its height the mode's), eased over steps and slopes as the Modern aim's
    const Vec3 feet = vec(hero_view().pos.ee_addr());
    const auto pivot_at = [&](float height) {
        Vec3 pivot = feet + g_frame.z * height;
        if (g_frame.world) {
            if (!g_pivot_set || std::fabs(pivot.z - g_pivot_z) > 2.0f) g_pivot_z = pivot.z;
            g_pivot_z += (pivot.z - g_pivot_z) * 0.35f;
            pivot.z = g_pivot_z;
            g_pivot_low = 0.0f;
        } else {
            g_pivot_low += dot(feet - g_pivot_pos, g_frame.z);
            g_pivot_low = !g_pivot_set || std::fabs(g_pivot_low) > 2.0f ? 0.0f : g_pivot_low * 0.65f;
            pivot = pivot - g_frame.z * g_pivot_low;
        }
        return pivot;
    };
    // the wall behind the last view: the ray from the pivot back along it, 0.5 longer (R&C 3 0x411538)
    if (in.allowed && g_lock.active()) {
        const Rows r = rows_of(g_lyaw, g_lpitch);
        const Vec3 from = feet + g_frame.z * t.pivot;
        Vec3 hit;
        if (collide(from, from - r.fwd * (t.back + 0.5f), 0, &hit)) in.wall = std::max(0.0f, rcl::length(hit - from) - 0.5f);
    }
    const rcl::LockFrame f = g_lock.step(s, in, t);
    const Vec3 pivot = pivot_at(f.active ? f.height : t.pivot);
    g_pivot_pos = feet;
    g_pivot_set = f.active || g_lin > 0;
    if (log_on() && (f.started || f.ended))
        std::fprintf(stderr, "[lock] vsync %llu: %s (%s), item %d, camera type %d, state 0x%x\n", static_cast<unsigned long long>(g_frame_vsync),
                     f.started ? "on" : "off", why != nullptr ? why : "in force", held_item(), cam != 0 ? static_cast<int>(camera_at(cam).type) : -1,
                     static_cast<unsigned>(lw(STATE)));

    g_lin = f.active ? std::min(kEase, g_lin + 1) : std::max(0, g_lin - 1);
    if (f.active) {
        g_lyaw = f.yaw;
        g_lpitch = -f.pitch;
        const Rows r = rows_of(g_lyaw, g_lpitch);
        g_leye = reach(pivot, pivot - r.fwd * f.distance);
        if (cam != 0 && camera_at(cam).type == kFollowCamera) follow_behind(cam, f.yaw);
    }
    if (g_lin > 0) {
        // in: from the game's view to the mode's; out (suspended, or the style changed): back to the game's view
        const float w = f.active && !f.started ? 1.0f : rcl::smoothstep01(static_cast<float>(g_lin) / static_cast<float>(kEase));
        const float yaw = rcl::angle_add(cam_yaw, rcl::angle_add(g_lyaw, -cam_yaw) * w), pitch = cam_pitch + (g_lpitch - cam_pitch) * w;
        const Rows r = rows_of(yaw, pitch);
        const Vec3 eye = cam_pos + (g_leye - cam_pos) * w;
        put(camera_view().position.ee_addr(), eye);
        put(camera_view().rows.r0.ee_addr(), r.fwd);
        put(camera_view().rows.r1.ee_addr(), r.left);
        put(camera_view().rows.r2.ee_addr(), r.up);
        if (f.active && f.strafe) {
            hero_toward(r, yaw);
            way_to_aim(r);
            take_weapon();
            write_shot(eye, r, pivot);
        }
    }
    if (f.active && f.strafe) sh(STRAFE, 2);  // (the game's own strafe, next frame: he faces the aim and moves about it)
    g_on = f.active && f.strafe;  // (the weapon's update bracketed: its shot and reticle at the screen's centre)
    g_ready = in.allowed || lw(FIRST_PERSON) != 0 || lw(STATE) == 1 || lw(STATE) == 0x1d;  // (the look: its buttons still the mode's)
    feel(in.allowed && in.weapon, f.active);
}

}  // namespace

void control_style_set(const rcl::Settings& s) {
    std::lock_guard<std::mutex> lock(g_m);
    if (g_rev.load(std::memory_order_relaxed) != 0 && s == g_next) return;
    g_next = s;
    g_rev.fetch_add(1, std::memory_order_release);
}

void control_style_install() { rc::pad_set_filter(&pad_filter, nullptr); }

bool control_style_mouse_direct() { return (g_feel.load(std::memory_order_acquire) & 2) != 0; }

void control_style_mouse_add(float yaw, float pitch) {
    std::lock_guard<std::mutex> lock(g_m);
    g_mouse_yaw += yaw, g_mouse_pitch += pitch;
}

rcl::TriggerFeel control_style_triggers() {
    const uint32_t f = g_feel.load(std::memory_order_acquire);
    rcl::Settings s;
    {
        std::lock_guard<std::mutex> lock(g_m);
        s = g_next;
    }
    return rcl::trigger_feel(s, (f & 1) != 0, (f & 2) != 0, static_cast<rcl::WeaponFeel>(f >> 8));
}

void control_style_view() {
    const rcl::Settings& s = settings();
    if (s.style == rcl::Style::kLockStrafe || g_lock.active() || g_lin > 0) {
        if (s.style == rcl::Style::kLockStrafe && g_in != 0) g_in = 0, g_aim = rcl::Aim{};  // (from the Modern aim: the mode's view at once)
        return lock_view(s);
    }
    if (s.style != rcl::Style::kModern && !g_on && g_in == 0) {
        if (g_ready) {
            g_ready = false;
            feel(false, false);
        }
        return;
    }
    g_frame_vsync = rc::kernel_vsyncs();
    const bool modern = s.style == rcl::Style::kModern;
    const ImageTable* t = image_table();
    const bool gameplay = t != nullptr && lw(t->g.game_mode) == 0;
    if (!gameplay) {
        // A menu or cutscene needs its own view immediately. The armour shop keeps this first view for the whole preview.
        g_aim.reset();
        g_in = 0;
    }
    if (modern && s.gadget_modern && held_item() == kTractor) take_tractor();
    if (modern && gameplay) swing_step();
    else g_swing = Swing::kNone;
    const char* const why = !gameplay ? "not in gameplay" : modern ? why_not(s) : "the style turned off";
    const bool can = why == nullptr, away = can && g_swing == Swing::kNone && !weapon_coming() && weapon_away();
    static bool asked_weapon = false;  // (once a press; L2 pressed during a swing waits for its end, as swing_step)
    if (!away || !g_want) {
        asked_weapon = false;
    } else if (!asked_weapon && lw(STATE_GROUP) != kMeleeGroup) {
        sw(WEAPON_ASKED, lwu(WEAPON_CHOSEN));
        asked_weapon = true;
    }

    const uint32_t cam = camera_view().active;
    const Vec3 cam_pos = vec(camera_view().position.ee_addr());
    const Vec3 cam_fwd = vec(camera_view().rows.r0.ee_addr());
    static bool held = false;  // (the aim on, or its view still on its way back)
    frame_step(held);
    const Vec3 cam_in = g_frame.in(cam_fwd);
    const float cam_yaw = std::atan2(cam_in.y, cam_in.x), cam_pitch = std::asin(std::clamp(cam_in.z, -1.0f, 1.0f));

    rcl::AimInput in;
    in.button = g_want;
    in.allowed = can && !away;
    const float rx = lwc1(STICK_RX), ry = lwc1(STICK_RY);
    in.rx = lw(OPTION_X) != 0 ? rx : -rx;
    in.ry = lw(OPTION_Y) != 0 ? -ry : ry;
    {
        std::lock_guard<std::mutex> lock(g_m);  // (the Direct mouse's angles: right and down positive, a heading grows to the left)
        in.mouse_yaw = -g_mouse_yaw, in.mouse_pitch = g_mouse_pitch;
        g_mouse_yaw = g_mouse_pitch = 0.0f;
    }
    in.camera_yaw = cam_yaw;
    in.camera_pitch = cam_pitch;
    const rcl::AimFrame f = g_aim.step(s, in);

    // the pivot: over his feet, its height eased (steps, slopes)
    const Vec3 feet = vec(hero_view().pos.ee_addr());
    Vec3 pivot = feet + g_frame.z * kPivotUp;
    if (g_frame.world) {
        if (!g_pivot_set || std::fabs(pivot.z - g_pivot_z) > 2.0f) g_pivot_z = pivot.z;
        g_pivot_z += (pivot.z - g_pivot_z) * 0.35f;
        pivot.z = g_pivot_z;
        g_pivot_low = 0.0f;
    } else {
        g_pivot_low += dot(feet - g_pivot_pos, g_frame.z);
        g_pivot_low = !g_pivot_set || std::fabs(g_pivot_low) > 2.0f ? 0.0f : g_pivot_low * 0.65f;
        pivot = pivot - g_frame.z * g_pivot_low;
    }
    g_pivot_pos = feet;
    g_pivot_set = f.aiming || g_in != 0;
    held = g_pivot_set || f.yaw_release > 0.0f || f.pitch_release > 0.0f;

    if (f.started) {
        g_up = f.up + s.aim_height;
        g_back = std::clamp(rcl::length(cam_pos - pivot), 2.5f, 8.0f);
    }
    // (Aim Height: the player's offset over the view's own height, in both views; rac::control Settings::aim_height)
    if (f.aiming && s.view == rcl::AimView::kShoulder) g_back = f.back, g_right = f.right, g_up = f.up + s.aim_height;
    else if (f.aiming) g_right = 0.0f, g_up = 0.4f + s.aim_height;  // (Centred: the follow camera's distance, over his head)
    if (log_on()) {
        static bool asked = false;
        if (f.started || f.ended || (g_want && !asked && !f.aiming))
            std::fprintf(stderr, "[modern] vsync %llu: %s (%s), item %d (moby class 0x%x, update %08x), camera type %d, state 0x%x, options %d %d, ground %u up %.2f %.2f %.2f, yaw %.3f pitch %.3f\n",
                         static_cast<unsigned long long>(g_frame_vsync), f.started ? "aim on" : f.ended ? "aim off" : "no aim",
                         why != nullptr ? why : away ? "the weapon taken out first" : g_want ? "L2" : "L2 let go", held_item(),
                         lwu(WEAPON_MOBY) != 0 ? lhu(lwu(WEAPON_MOBY) + 0xaa) : 0u, lwu(WEAPON_MOBY) != 0 ? lwu(lwu(WEAPON_MOBY) + 0x64) : 0u,
                         static_cast<int>(camera_at(cam).type), static_cast<unsigned>(lw(STATE)), lw(OPTION_Y), lw(OPTION_X), lbu(HERO_GROUND),
                         static_cast<double>(g_frame.z.x), static_cast<double>(g_frame.z.y), static_cast<double>(g_frame.z.z),
                         static_cast<double>(f.yaw), static_cast<double>(f.pitch));
        asked = g_want;
    }

    g_in = f.aiming ? std::min(kEase, g_in + 1) : std::max(0, g_in - 1);
    const bool follow = cam != 0 && camera_at(cam).type == kFollowCamera;
    if (f.aiming && follow) follow_behind(cam, f.yaw);
    const float w = rcl::smoothstep01(static_cast<float>(g_in) / static_cast<float>(kEase));
    // after the aim: the follow camera already looks the aim's way; another one's view is turned back to over the release's frames
    const float wy = f.aiming ? 1.0f : follow ? w : std::max(w, f.yaw_release), wp = f.aiming ? 1.0f : std::max(w, f.pitch_release);
    if (w > 0.0f || wy > 0.0f || wp > 0.0f) {
        const float yaw = rcl::angle_add(cam_yaw, rcl::angle_add(f.yaw, -cam_yaw) * wy), pitch = cam_pitch + (f.pitch - cam_pitch) * wp;
        const Rows r = rows_of(yaw, pitch);
        Vec3 eye = cam_pos;
        if (w > 0.0f) {
            const Vec3 side = reach(pivot, pivot + r.left * -g_right + g_frame.z * g_up);
            const Vec3 at = reach(side, side - r.fwd * g_back);
            eye = cam_pos + (at - cam_pos) * w;
        }
        put(camera_view().position.ee_addr(), eye);
        put(camera_view().rows.r0.ee_addr(), r.fwd);
        put(camera_view().rows.r1.ee_addr(), r.left);
        put(camera_view().rows.r2.ee_addr(), r.up);
        if (f.aiming) {
            hero_toward(r, f.yaw);
            if (is_weapon(held_item())) {  // (not the wrench's swing: its targets are the game's)
                way_to_aim(r);
                take_weapon();
                write_shot(eye, r, pivot);
            }
        }
    }
    if (f.aiming) sh(STRAFE, 2);  // (the game's own strafe, next frame: he turns to the view and moves about it)
    g_on = f.aiming;
    g_ready = can;
    feel(can, g_on);
}

}  // namespace rac2::game
