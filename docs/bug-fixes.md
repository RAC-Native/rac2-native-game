# Bug fixes: the original game's own bugs

Options > Gameplay has a row for each, named "Fix: ...": **Off** (the default) or **On**. With every one off the game runs as the
original disc does. The settings are kept in `settings.ini` (`bugfix_<name>=0|1`); `RAC2_BUG_FIXES=1`, a list of the numbers below,
`all` or `none`, decides for one run, over the rows and in `rac2-boot` too.

| Number | Row | What the original does | With the fix |
| --- | --- | --- | --- |
| 1 | Fix: Museum Exit | The shortcuts' menu opens the Insomniac Museum from any planet, but its exit always leads to Boldan: from an early planet that skips much of the game. | The exit brings you back to the planet you came from. As on the later discs, the shortcut is there from Oozla on, not on Aranos. |

What belongs here is a bug of the original's code with a small, local change, best of all one that a later disc of the game fixed.
Tricks that players use are left alone, and what the port itself breaks is fixed for everyone, without a row.

## 1. Museum Exit

The American disc this port uses (SCUS-97268, v1.01) has the bug; the European (SCES-51607) and Japanese (SCPS-15056) ones do not.
There the shortcut also says that it was used and keeps the level it was used in, and the Museum's teleporter goes back to it. The
fix does the same: the four hooks of `tools/recomp/fixes.py` `_bug_fixes` and `runtime/recomp/rc_bug_fixes.cpp`, which keeps on
the host's side the two values the American disc has no words for. As on those discs, dying or loading a save in the Museum
loses the way back: the exit then leads to Boldan. So does entering it from Boldan, where its real entrance is.

## Adding one

A number is for good, never used again. A hook in `_bug_fixes` that calls a function of `rc_bug_fixes.cpp`, which returns at once
while its fix is off; a line in `kFixes` there; a field in `src/host/settings.h`, read and written in `settings.cpp`; a row in
`src/host/graphics_menu.cpp` `kAdvanced`, its texts in `runtime/recomp/rc_pause_text.h`; a line in the table above. The rules
all the games share are in rac-engine's `docs/bug-fixes.md`. `rac2-bug-fix-tests`
(`tests/runtime/bug_fix_tests.cpp`) checks what the calls do without game data. A new hook means that the game's code is generated
again.
