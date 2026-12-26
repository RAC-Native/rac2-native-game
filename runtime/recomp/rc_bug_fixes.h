// Options > Gameplay > the bug fixes (docs/bug-fixes.md): small fixes of the original game's own bugs, each a row of its own, off
// by default: with every one off the game runs as the original, its memory the same. RAC2_BUG_FIXES=<n>,<n>|all|none for one run.
#ifndef RAC2_RUNTIME_RECOMP_RC_BUG_FIXES_H
#define RAC2_RUNTIME_RECOMP_RC_BUG_FIXES_H

namespace rac2::rc {

// (their numbers are for good: never renumbered, never used again)
enum BugFixNumber : int { kFixMuseumExit = 1, kFixSinking = 2, kFixOutfitMessage = 3, kFixCameraShots = 4, kFixAranosWrench = 5,
                          kFixJobaAnnouncer = 6 };

// a row's choice (any thread; read by the game's thread). A player's run only: rac2-boot has them off unless RAC2_BUG_FIXES asks
void set_bug_fix(int number, bool on);

// (rc_iop.cpp, as the sound starts) 6: the announcer's lines on Joba, given as the disc is read (runtime/kernel/aiff_line.h)
void fix_joba_announcer_start();

}  // namespace rac2::rc

#endif
