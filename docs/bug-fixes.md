# Bug fixes: the original game's own bugs

Options > Gameplay has a row for each, named "Fix: ...": **Off** (the default) or **On**. With every one off the game runs as the
original disc does. The settings are kept in `settings.ini` (`bugfix_<name>=0|1`); `RAC2_BUG_FIXES=1`, a list of the numbers below,
`all` or `none`, decides for one run, over the rows and in `rac2-boot` too.

| Number | Row | What the original does | With the fix |
| --- | --- | --- | --- |
| 1 | Fix: Museum Exit | The shortcuts' menu opens the Insomniac Museum from any planet, but its exit always leads to Boldan: from an early planet that skips much of the game. | The exit brings you back to the planet you came from. As on the later discs, the shortcut is there from Oozla on, not on Aranos. |
| 2 | Fix: Sinking Objects | Some things that float up and down (on Maktar, Siberius, Tabora, Gorn, Damosel and Grelbin) sink a little with every update: by the numbers, up to 6 units in half an hour on one planet. | They keep the height they started at. |
| 3 | Fix: Outfit Message | Once you own the first skill point, the message that a new outfit is unlocked comes back with every later one. | It is shown once and remembered in the save. |
| 4 | Fix: Camera Shots | While the camera shows another place for a time (on Oozla, Damosel, Grelbin and Yeedil), a hit or a fall can move Ratchet out of sight. | He stays still until the shot ends. |
| 5 | Fix: Aranos Wrench | In Challenge Mode Aranos never gives the last OmniWrench. | It is there and Ratchet gets it. |
| 6 | Fix: Silent Lines | A remark of the announcer in Joba's arena, on a streak of kills, and the short greeting of one developer in the Insomniac Museum are never heard. | They are heard. |

What belongs here is a bug of the original's code with a small, local change, best of all one that a later disc of the game fixed.
Tricks that players use are left alone, and what the port itself breaks is fixed for everyone, without a row.

## 1. Museum Exit

The American disc this port uses (SCUS-97268, v1.01) has the bug; the European (SCES-51607) and Japanese (SCPS-15056) ones do not.
There the shortcut also says that it was used and keeps the level it was used in, and the Museum's teleporter goes back to it. The
fix does the same: the four hooks of `tools/recomp/fixes.py` `_bug_fixes` and `runtime/recomp/rc_bug_fixes.cpp`, which keeps on
the host's side the two values the American disc has no words for. As on those discs, dying or loading a save in the Museum
loses the way back: the exit then leads to Boldan. So does entering it from Boldan, where its real entrance is.

## 2. Sinking Objects

Classes 2503 and 3174 float by a sine: each update takes the last offset off the height and adds the new one. The PS2 rounds its
floats towards zero, so what is taken off and what is added are not quite the same and the object goes down. The port rounds as
the PS2 does, so it has this too. The European and Japanese discs keep the starting height and add the offset to it. The fix keeps
it on the host's side (`fix_sinking`) and gives the height back without the loss before the game's own sum; an object that is moved
by something else keeps its new place.

## 3. Outfit Message

After each skill point the game tests whether the first of them is owned and shows the message. The European and Japanese discs
also note that it was shown, in the save. The fix (`fix_outfit_message`) uses the Japanese disc's byte, 0x139663: it is inside the
part of memory the American game saves too, and nothing there uses it. In a save from before the fix the message comes once more.

## 4. Camera Shots

An object (class 737: 3 on level 1, 3 on 18, 6 on 19, 2 on 20) shows another place for a time. The first disc stops Ratchet once, as
the shot starts; the later ones at every frame of it. The fix (`fix_camera_shot`) calls the level's own function for his state, as they
do, with two differences: only when he is not stopped already, because the call starts his idle animation again, and never when he has
no nanotech left, so that it cannot undo a death.

## 5. Aranos Wrench

The wrench has five levels. Tabora gives the second OmniWrench and Aranos the third (levels 1 and 2); Challenge Mode starts from level
3, and there they are to give levels 4 and 5. Aranos's object (class 0xc30, level 14) hands over the right one, but shows itself and
gives it only when the wrench is below level 2, which in Challenge Mode it never is. The European and Japanese discs compare with
the level it gives, and so does Tabora's object on every disc. The fix (`fix_aranos_wrench`, before the two comparisons) does the same.
Level 5 is complete on the American disc: its damage (18 and 24, against 12 and 20 for level 4), its look (the 12000's) and its
message are there. A save with it loads on any disc. Switched on while you are on Aranos, the wrench can be
taken but is seen only once the planet is loaded again.

## 6. Silent Lines

The levels' lines are in their AUDIO<n>.WAD, each a VAG, the format the PS2's sound driver plays. A few are still the AIFF files they
were to be made from, on the American disc three (the whole disc was looked through):

| Where | Length | What it is | When the game asks for it |
|---|---|---|---|
| AUDIO11.WAD, place 77 (sector 0x17cfd1), Joba's arena | 4.2 s | "falls to pieces" | in any battle, on a streak of kills: one of four remarks, picked at random, each said once |
| AUDIO11.WAD, place 60 (sector 0x17cd80), Joba's arena | 5.2 s | the second line for the Megapede's defeat | no call for it was found, on either disc |
| AUDIO21.WAD, place 94 (sector 0x1b90ac), the Insomniac Museum | 1.2 s | a developer's short greeting | at the help pads of their four exhibits, from the second time on (the first time it is the long one). The European disc has the same file |

The announcer keeps his lines by slot in his own data (level 11's class 3466: 39 words at +0x210, the place in the low 14 bits), the
Museum's developers theirs (class 4878: 22 words at +0xe0, the long messages, then the short). The same slots on the European disc
name the arena's two lines.

The driver ends a sound whose header it does not know, so they are silent on a PS2 too. With the fix a read of such a file gives the
line as a VAG (`runtime/kernel/aiff_line.h`, the last step of `disc_read`), made from the player's own disc the first time it is asked for. The file is known by its own header, not
by its place: any other the game streams is converted the same way. Nothing of the sound is in this repository, no hook is needed in
the game's code, and a mod that puts its own sound there keeps it. The lines are in English with every voice language.

With the fix off the port has to do as the driver does and go on without the line. An engine that answers the game "no stream"
there leaves it waiting: in the arena the sound stops and the game freezes (issue 118), in the Museum the comment never comes and every
pad after it stays silent (issue 42). That is mended in the engine (v0.1.31), not by this row.

## Left alone

Differences between the discs that are not here on purpose:

- The later discs lock Start, the map and the quick select during the Charge Boots' dash. Players use what the first disc allows.
- Tabora and Smolg, class 3098: an action tied to one exact frame of an animation. At 60 Hz that frame is always reached; only the
  European disc's 50 Hz steps over it.
- Oozla, class 2849: the things around a dead creature come back up at once instead of after about 10 seconds.
- Grelbin, the mystic: the later discs take the moonstones after the exchange's scene, the first one before it. It matters only if
  the exchange is cut short, and no way to do that is known.
- Maktar and Joba, class 3276: a counter kept per enemy is cleared when its target is gone. No effect found that a player sees.

Reported by players, and the same on every disc compared, so that a fix would have no original to follow: Ratchet invisible or
unhurt on Grelbin, and skill points that are not given.

## Adding one

A number is for good, never used again. A hook in `_bug_fixes` that calls a function of `rc_bug_fixes.cpp`, which returns at once
while its fix is off; a line in `kFixes` there; a field in `src/host/settings.h`, read and written in `settings.cpp`; a row in
`src/host/graphics_menu.cpp` `kAdvanced`, its texts in `runtime/recomp/rc_pause_text.h`; a line in the table above. The rules
all the games share are in rac-engine's `docs/bug-fixes.md`. `rac2-bug-fix-tests`
(`tests/runtime/bug_fix_tests.cpp`) checks what the calls do without game data. A new hook means that the game's code is generated
again. `rac2-aiff-line-tests` checks number 6's sound on a made-up one.
