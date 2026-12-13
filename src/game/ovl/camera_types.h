// The camera types 2 / 3 / 4 of the type table (ids 5 / 6 / 7) and the helpers under them, by rac1-native's names (its
// src/game/ovl/camera_types.h at dad0add0). The type table's rows (L1 0x2a5e00): accept, init, update, exit.
#ifndef RAC2_GAME_OVL_CAMERA_TYPES_H
#define RAC2_GAME_OVL_CAMERA_TYPES_H

#include <cstdint>

namespace rac2::game {

// helpers
void cam_springs_clear(uint32_t p);                                   // orig: L1:0x002cd110 (rac1 0x001eb0b0)
void cam_angles_copy_turned(uint32_t d, uint32_t s, float yaw);       // orig: L1:0x002cd128 (rac1 0x001eb0c8)
void camera_polar_point(uint32_t out, uint32_t ang, uint32_t base);   // orig: L1:0x002cf888 (rac1 0x001ed580)
void camera_collide_sweep(uint32_t pos, float radius);                // orig: L1:0x002cf9b0 (rac1 0x001ed6a8)
float camera_angle_spring(float cur, float target, float k, float d, float max, uint32_t vel);  // orig: L1:0x002cd388 (rac1 0x001eb328)
void vec3_clear_xyz(uint32_t p);                                      // orig: L1:0x002e3428 (rac1 0x001ff250)
float cubic_interp(float p0, float p1, float p2, float p3, float t);  // orig: L1:0x003107b0 (rac1 0x00257e20)
float angle_cos_ease(float a, float b, float t);                      // orig: L1:0x003109a0 (rac1 0x00257ef0)
void vec3_cos_ease(uint32_t out, uint32_t a, uint32_t b, float t);    // orig: L1:0x00310a20 (rac1 0x00257f70)
void angles_cos_ease(uint32_t out, uint32_t a, uint32_t b, float t);  // orig: L1:0x00310b00 (rac1 0x00258050)

// type 2 (id 5): the scripted camera
void cam5_init(uint32_t cam);    // orig: L1:0x0042aa30 (rac1 0x002ead60)
void cam5_step(uint32_t cam);    // orig: L1:0x0042aaf0 (rac1 0x002eae20)
void cam5_update(uint32_t cam);  // orig: L1:0x0042aee8 (rac1 0x002eb218)

// type 3 (id 6): the orbit about a point
void cam6_place(uint32_t cam);   // orig: L1:0x0042af48 (rac1 0x002eb278)
void cam6_reset(uint32_t cam);   // orig: L1:0x0042b080 (rac1 0x002eb3b0)
void cam6_step(uint32_t cam);    // orig: L1:0x0042b158 (rac1 0x002eb480)
void cam6_init(uint32_t cam);    // orig: L1:0x0042b8b8 (rac1 0x002ebb00)

// type 4 (id 7): the camera of a swing or a ride
void cam7_init(uint32_t cam);    // orig: L1:0x0042b990 (rac1 0x002ebbd8)
void cam7_track(uint32_t cam);   // orig: L1:0x0042bbf0 (rac1 0x002ebe70)
void cam7_aim(uint32_t cam);     // orig: L1:0x0042c0e8 (rac1 0x002ec4a8)
void cam7_step(uint32_t cam);    // orig: L1:0x0042c2b8 (rac1 0x002ec678)
void cam7_update(uint32_t cam);  // orig: L1:0x0042c308 (rac1 0x002ec6c0)
void cam7_exit(uint32_t cam);    // orig: L1:0x0042c3f0 (rac1 0x002ec7b0)

}  // namespace rac2::game

#endif
