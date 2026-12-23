// The ported overlay code's functions, by rac1-native's names and signatures (its src/game/ovl/ovl.h; docs/native.md
// stage C): their bodies take what the original takes, as rac1's, and each is reached from the generated code through a
// port (an adapter that reads the original's argument registers, calls it and sets what the caller reads back), registered
// over every image's copy (image_table.h). The camera's: camera.cpp.
#ifndef RAC2_GAME_OVL_OVL_H
#define RAC2_GAME_OVL_OVL_H

#include <cstdint>

namespace rac2::game {

// camera.cpp: the camera system (rac1's 0x1eb188 .. 0x1ee6b8; RAC2's L1 0x2cd1e8 ..)
float camera_spring(float cur, float target, float k, float d, float max, uint32_t vel);  // orig: L1:0x002cd2a0 (rac1 0x001eb240)
void camera_callbacks_run();                                                              // orig: L1:0x002cd1e8 (rac1 0x001eb188)
void camera_type_init(uint32_t cam);                                                      // orig: L1:0x002cd528 (rac1 0x001eb4c8)
void camera_type_exit(uint32_t cam);                                                      // orig: L1:0x002cd9d8 (rac1 0x001eb9d8)
void camera_trans_start_from_end();                                                       // orig: L1:0x002cde80 (rac1 0x001ebe68)
int32_t camera_type_row(int32_t type);                                                    // orig: L1:0x002cf518 (rac1 0x001ed230)
void camera_marker_update(uint32_t cam);                                                  // orig: L1:0x002cd4c8 (rac1 0x001eb468)
int32_t camera_accept(uint32_t cam, uint32_t cur);                                        // orig: L1:0x002cd810 (rac1 0x001eb810)
int32_t camera_select();                                                                  // orig: L1:0x002cda20 (rac1 0x001eba20)
void camera_switch(uint32_t cam);                                                         // orig: L1:0x002cd570 (rac1 0x001eb510)
void camera_angles(uint32_t out, const Vec4& a, const Vec4& b, const Vec4& x, const Vec4& y, const Vec4& z);  // orig: L1:0x002cdb30 (rac1 0x001ebb30)
void camera_trans_hero_angles();                                                          // orig: L1:0x002cdd28 (rac1 0x001ebd10)
void camera_trans_begin(uint32_t old);                                                    // orig: L1:0x002cdeb8 (rac1 0x001ebea0)
int32_t camera_blend(uint32_t cam, uint32_t t);                                           // orig: L1:0x002ce108 (rac1 0x001ec0f8)
int32_t camera_orbit(uint32_t cam, uint32_t t);                                           // orig: L1:0x002ce2b0 (rac1 0x001ec2d8)
void camera_trans_step(uint32_t cam);                                                     // orig: L1:0x002ce890 (rac1 0x001ec8b0)
void camera_trans_end_from_start();                                                       // orig: L1:0x002cde08 (rac1 0x001ebdf0)
void camera_track();                                                                      // orig: L1:0x002ceb68 (rac1 0x001eca70)
void camera_select_first();                                                               // orig: L1:0x002cf568 (rac1 0x001ed280)
void camera_init();                                                                       // orig: L1:0x002cf650 (rac1 0x001ed358)
void camera_ground_check();                                                               // orig: L1:0x002cee60 (rac1 0x001ecdf0)
void camera_fade_black();                                                                 // orig: L1:0x002cf1a0 (RAC2's own)
void camera_fade_white();                                                                 // orig: L1:0x002cf258 (RAC2's own)
void camera_update();                                                                     // orig: L1:0x002cf340 (rac1 0x001ed0a8)
void camera_fog(uint32_t pos);                                                            // orig: L1:0x002d1028 (rac1 0x001ee6b8)
void camera_shake(uint32_t s, int32_t axis);                                              // orig: L1:0x002ce930 (rac1 0x001ec960)
void camera_masks();                                                                      // orig: L1:0x002cefb0 (rac1 0x001ecf40)

}  // namespace rac2::game

#endif
