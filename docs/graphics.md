# Options > Display and Options > Graphics

How the pages look and are grouped: [controls.md](controls.md#the-options-pages). Vibration is under Controls > Feedback, Game Speed
under **Gameplay** (below: "Advanced", the page's name with `RAC2_PAUSE_SECTIONS=0`) with Skip Cutscenes, Intro Movies, Fades, Buy All Ammo and
Quick Select Rings. Graphics shows its other rows only when Enhanced. Exit to Desktop comes after the game's own entries and
asks for confirmation.

See [Controls](controls.md) and [Languages](languages.md) for controller and language settings.
Gameplay includes Skip Cutscenes. Original, the game's rule: Start ends a scene or a movie on the first planet, Aranos, and before it; on
the later ones only when one of two words of the game's allows it (0x1a7a08's high half, 0x1a7478); Always, Start ends it
everywhere. The skip is the game's own, `tools/recomp/fixes.py` `_skip_scenes`: the generated code is to be made again. Kept
in settings.ini as `skip_cutscenes`; RAC2_SKIP_CUTSCENES=1 for rac2-boot. Intro Movies: Original, or Skip, the front end's movies that no press of a button asked for (the
logos and the intro at the start, the ones the title runs when nobody plays) end before their first picture, as START ends one; a
movie after a press since the front end loaded, New Game's, and the levels' always play (`runtime/recomp/rc_intro.h`; `skip_intro` in
settings.ini, RAC2_SKIP_INTRO=1 for rac2-boot, which needs RAC2_MOVIES=1 to have movies at all). Fades: Original, the game's fades to black, 4 to 16
frames with the game held; Fast, the same without those frames (`_fades` in the same file, `fades` in settings.ini,
RAC2_FAST_FADES=1 for rac2-boot; rac1-native has the same choice, with Fast as its default). Buy All Ammo: Off, or On, an All Ammo entry in the vendor's list,
the one it opens on: its price is all the ammo the listed weapons lack, and one press of Cross buys it, or as much as the bolts pay
for in the list's order (`runtime/recomp/rc_vendor.cpp`, hooked by `_vendor` in the same file; `vendor_buy_all` in settings.ini,
RAC2_VENDOR_BUY_ALL=1 for rac2-boot, RAC2_VENDOR_TRACE=1 says what it buys). Quick Select Rings: 1, or 3, two more rings of eight places
(`runtime/recomp/rc_rings.cpp`, hooked by `_rings`; `quick_rings` in settings.ini, RAC2_QUICK_RINGS=3 for rac2-boot,
RAC2_RINGS_TRACE=1 says what turns). With the ring open L1 or L2 shows the one before and R1 or R2 the next, and the game never
sees those presses; on the pause menu's Quick Select page L2 / R2 turn the ring edited (L1 / R1 stay the game's); the next and
previous weapon step through the ring last shown; a new item goes to ring 2, then 3, when ring 1 is full. Ring 1 stays the
game's own, so a save is the game's; rings 2 and 3 are in `<saves>/<folder>-save<N>.rings` beside it. Tap Triangle: Off, 2 or 3
(rac1-native's): a press of Triangle under 9 vsyncs takes the item used before, among the last two or three in hand; a hold, or a
place chosen, is the quick select's as always. The game still opens its ring on the press, so the ring shows for those few
frames, and a press that opens none (a vendor's) takes nothing (`src/game/hero/weapon_step.cpp` on the engine's
`rac/control/quick_tap.h`; `quick_tap` 0, 1, 2 in settings.ini, RAC2_QUICK_TAP=2 or 3 for rac2-boot, RAC2_WEAPON_TRACE=1 says what it
takes). Fireboots (off): boots the
game was finished without, worn over his own pair (`src/game/hero/fireboots.cpp`; `fireboots` in settings.ini, RAC2_FIREBOOTS=1 for
rac2-boot). While the fire button is held they leave a trail of flames; a trail that closes a circle sets off a blast in its middle. They
are not kept in the save. LaserMines (off): the weapon the game was finished without, in the Weapons and Quick Select pages' Recovered row
(HD Menus; docs/native-menus.md) and at the quick select's first empty place until another is chosen there
(`src/game/hero/laser_mines.cpp`; `laser_mines` in settings.ini, RAC2_LASER_MINES=1 for rac2-boot). Its textures are the disc's
unfinished grey ones, its icon the game's question mark, its ammo full at the start of each level, and it is not kept in the save.
Quick Select pause uses the original
game's switch at `0x1a7bb3`. It defaults to on and can be changed under Gameplay.

Display and Graphics are available from the title and pause menus. See [Menu settings](settings.md).
The headless `rac2-boot` enables them with `RAC2_GRAPHICS_PAGE=1` and uses its own settings.

## Display

[HD Menus](settings.md), Display, Monitor, Window Size, Aspect Ratio, Fit to Screen, Render Resolution, V-Sync,
Frame Rate Cap, HUD, Field of View, Level of Detail, Texture Detail, Anti-aliasing, on Windows Renderer (Vulkan or DirectX 12: [DirectX 12](d3d12.md)),
GPU and, on Linux, Video Driver.

The resolution works as in the other games (the engine's docs/options-menu.md, "The resolution"): Window Size, or the monitor's own full
screen; Aspect Ratio and Fit to Screen, how the picture fills it; Render Resolution, the 3D's pixels: Original (the PS2's 448 lines), or
x0.50 to x2.00 of the picture's on the window, x1.00 at first. The row shows the pixels it gives: `x1.50 (2160x1620)`. The HUD and the
text stay at the window's. The first window (Window Size Auto) is 85 % of the display's usable height, the same rule in every game. settings.ini keeps the percent (`render_scale`, 0 for Original).

HUD offers 4:3, 16:9, 21:9, 32:9 and Fit Screen, stepping over the widths that are not narrower than the picture: those show what
Fit Screen shows. One chosen on a wider screen stays until it is changed.

HD Menus enables the extended blue lists on the title screen and in pause. The setting is independent
of display resolution. The panel stays within the centred 4∶3 game area for every HUD span. Wider windows
show the scene on both sides. Text, glyphs and hit testing use the same positions. Switch the setting off
to use the classic lists without leaving the selected row.

No Renderer row (since 2026-11-12, for 0.1.0): players draw with the MRP's renderer. The GS replica is ours: the debug tools'
Rendering tab (R3; at the next start) or `RAC2_RENDERER=replica`. A settings.ini written when the row was there, with
`renderer=replica`, starts on the MRP's and is written back as `renderer=mrp`.

## Game Speed

An accessibility option, as the 2016 remake's (asked for on PR #27; RAC1: rac1-native-game#188): the game in play at
x1.00 (the default), x0.90, x0.80, x0.70, x0.60 or x0.50 of its speed (the game's font has no '%'). Saved as
`game_speed=<percent>` in settings.ini (another number: the nearest of the six), applied at once.

- **How**: fewer of the game's vsyncs a second (`GameThread::set_player_speed`, src/host/game.h): at x0.50 30 a second
  instead of 60. Everything the game does per vsync slows together - the world, the hero, the timers, the HUD, the game's
  own sound state (its IOP) - as on a slower console; nothing in the game's code changes. The pictures come at the game's
  rate, on its own clock (`DisplayPace` does not lock it to the display's refresh, docs/pacing.md): at x0.50 each is shown
  for two refreshes of a 60 Hz display (four at 120 Hz: 587 pictures of 600 exactly four, as even as x1.00 locked to the
  refresh, 1161 of 1197 exactly two); at x0.90 .. x0.60 some for one refresh more than others, by nature (42 pictures a
  second on 120 refreshes).
- **Not in play: full speed** (`game_speed_applies`, game.cpp), by the game's mode (the images' table's `game_mode`,
  docs/image-table.md; measured with `RAC2_SPEED_LOG=1`):

  | mode | when | Game Speed |
  |---|---|---|
  | 0 | in play (also the front end's logos: the `front` image never applies) | applies |
  | 1, 4 | the front end's menus, its loads | full speed |
  | 2 | an in-engine cutscene (Aranos's at 2,046 .. 2,583 of the scripted run) | full speed |
  | 3 | the pause menu (with Options and its pages) and the map | full speed |
  | 5 | a vendor | full speed |
  | 6 | a level's start (its landing: level 1's at 2,048 .. 2,353) | full speed |

  and while a movie (FMV) is open (`movie_hw_is_open`). So the menus answer as always, the saves and the memory card go
  through the menus at full speed, the loads are not longer, the movies and the cutscenes keep their sound in time; out
  of play the vsyncs are on the display's refresh again.
- **The sound** (ADR 0013's mirror, main.cpp `Audio`): the device plays 60 vsyncs of sound a second and the slowed game gives
  fewer; between them the mirror plays alone (`snd989_mirror_alone`), as when the game's thread stalls. So the sound keeps
  its pitch and tempo: the music and the streamed voices at their normal speed, each effect starting at the game's
  moment, not stretched, not lower. Pitch-shifting the whole mix down was not wanted: the music would drag and the voices
  growl. Slowed, the mirror plays alone with less than 2 vsyncs queued instead of 1 (at 1 the device ran dry 11 .. 14
  times in 20 s at x0.50: clicks; at 2 never).
- **Saves, loads, the memory card**: the game's own code at any speed (through the pause menu: at full speed); nothing of
  the setting is in a save.
- `RAC2_SPEED_LOG=1`: each change of where the setting applies (the vsync, the image, the game's mode, a movie) on stderr:
  in `rac2-boot` always (it only logs: it runs unpaced), in the window while Game Speed is below x1.00. The `[display]` line
  (docs/pacing.md) says the speed it measured at and starts again when it changes. The debug tools' "Game speed" slider
  (0.1 .. 4x, everywhere) multiplies it. `RAC2_MOVIES=0` (testing): the window skips the movies as `rac2-boot` does, so
  that the pad scripts keep their timing.

Measured on level 1 (`tools/test/pad_pause_map.txt`, `RAC2_WARP=1`, `RAC2_MOVIES=0`, the window 1280 x 720 on a 120 Hz
display, 2026-11-25; `RAC2_AUDIO_STATS`, `RAC2_PACE_STATS`, the `[display]` line):

| run | the game's vsyncs a second | the presents | the sound |
|---|---|---|---|
| x1.00, V-Sync on | 59.98, on the display's refresh | 119.3 a second, 8.33 ms apart (median) | 0 alone, 0 device empty |
| x0.50, V-Sync on | 29.99 .. 30.00, its own clock | 119.4 .. 119.6 a second, 8.33 ms (p5 7.81 .. 8.17, p95 8.53 .. 8.87); each picture presented 4 times (587 of 600; 2, 3 or 5 the other 13), none skipped | 300 alone in 600 (one a vsync), 0 empty |
| x0.50, V-Sync off | 29.95 | 30.0 a second, 33.33 ms (p5 32.93, p95 33.72); none again, none skipped | 300 alone in 600, 0 empty |
| x0.70, V-Sync on | 41.99 | 119.7 a second, 8.33 ms (p5 8.09, p95 8.73) | 180 alone in 600, 0 empty |
| the pause menu, the map at x0.50 | 60, on the display's refresh again | | |

The `[display]` line's second line counts how many presents each picture stayed (1, 2, .. 8 or more). The sound the device
got (`RAC2_MIRROR_DUMP`, 20 s of play each): at x0.50 no sample-to-sample jump above 1,787 (x1.00: 1,941), none above 6,000,
no 50 ms window near silence (rms below 30: 0 of 400), the same mean jump at the 800-frame blocks' edges as inside them
(77 against 75; x1.00 79 against 69): the blocks the mirror plays alone join the game's without a click.

## Video Driver (Linux)

How the window reaches the desktop: **Automatic** (the default: SDL's choice, Wayland in a Wayland session), **Wayland**,
**X11** (through XWayland). `video_driver=auto|wayland|x11` in settings.ini (missing: Automatic); taken at the next start
(the row reads "Video Driver (next start)" until then); `SDL_VIDEO_DRIVER` wins for one run. The log says which one runs
(`rac2-native: video driver wayland`).

X11 is for one case: a PC whose monitor is on one GPU and whose game runs on another (an integrated AMD with the screen, an
NVIDIA for the game), where GNOME composes on the game's GPU. GNOME takes `/dev/dri/card0` as its primary GPU, and which
card is card0 can change from one boot to the next (found 2026-12-03: an eGPU NVIDIA came up first after a kernel update).
In full screen GNOME then asks the game's driver for buffers the monitor's GPU can show (linear, 5120 x 1440), cannot import
them into its own renderer ("failed to import supplied dmabufs: Could not bind the given EGLImage to a CoglTexture2D",
`WAYLAND_DEBUG=client` shows it) and closes the connection: the game ends with "Wayland display connection closed by server".
A window works. The fix on such a PC is GNOME's primary GPU, the monitor's: `tools/linux/61-mutter-primary-gpu.rules.example`
(a udev rule, mutter's `mutter-device-preferred-primary` tag); X11 is the way round it without changing the system.

The window is made full screen from its creation (SDL's create property, then asked again and synced before the renderer's
swap chain): a window made full screen after the renderer has drawn into it committed a frame of its old size before
GNOME's new configuration was acknowledged ("Buggy client ... working around" in GNOME's log).

## GPU

The graphics card the game draws on (rac1-native's GPU row, its merge `ae3c0f0b`; `src/render/gpu_select.h`,
`VulkanRenderer::pick_device`).

- **Automatic** (the default): the best device that can run the renderer (Vulkan 1.3, the swapchain, a queue that draws and
  shows the window): a discrete GPU before an integrated one before anything else (llvmpipe).
- The other values are the devices that can run the renderer, under short names ("Radeon 890M", "RTX 4070 Ti", "llvmpipe":
  `gpu_short_name`, general rules, no table of models). Two cards of one name: "... 1", "... 2".
- **From the next start**: the device is chosen when the renderer starts. A value other than the one the game started with
  shows the row as "GPU (next start)", and the Display entry's help in the Options list (what is read when the page is left)
  says "The GPU changes at the next start." No restart from the menu.
- In settings.ini: `gpu_name=<the driver's full name>` and `gpu_uuid=<VkPhysicalDeviceIDProperties::deviceUUID>`, both
  missing for Automatic. At the start the UUID is matched first (it tells two identical cards apart and stays when an eGPU
  comes back at another bus address), then the name.
- A saved device that is not there (an eGPU unplugged, a driver gone) or cannot run the renderer: the game starts on
  Automatic's device, the row shows the saved one as "<name> (missing)", and the file keeps it until another value is
  chosen. When the chosen device's `vkCreateDevice` fails, the game retries on Automatic's.
- **`RAC2_GPU=<part of a name, or a UUID>`** forces a device for one run (any case: `RAC2_GPU=llvmpipe`, `RAC2_GPU=890m`,
  `RAC2_GPU=4070`); `RAC2_GPU=auto` forces Automatic. It wins over the row and is not saved. `rac2-boot` (headless, the
  tests) takes it too: the first device with Vulkan 1.3 whose name or UUID holds it. Without it, a discrete GPU before an integrated one.
- The log says what was chosen and why:

```
[gpu] Vulkan devices: 0 NVIDIA GeForce RTX 4070 Ti (discrete, 6834b74f-...) [chosen]; 1 AMD Radeon 890M (RADV STRIX1) (integrated, 00000000-c500-...); 2 llvmpipe (LLVM 21.1.8, 256 bits) (cpu, 6d657361-...)
[gpu] Automatic (the best device that can run the renderer: discrete before integrated): NVIDIA GeForce RTX 4070 Ti
[gpu] RAC2_GPU=890m: AMD Radeon 890M (RADV STRIX1)
[gpu] the GPU row's 'Imaginary GPU 9000': not found (not connected), Automatic instead: NVIDIA GeForce RTX 4070 Ti
[gpu] rac2-boot: RAC2_GPU=890m: AMD Radeon 890M (RADV STRIX1)
```

## Graphics

- **Graphics: Original** (the default) is the original's picture whatever the rows under it hold: they are hidden and kept,
  not reset. **Enhanced** applies them. Every addition goes through it (`Settings::graphics`, the `*_applied` values: today
  `ao_applied`, `sun_shadows_applied`, `sun_rays_applied`), the way rac1-native's `additions_apply` gates them.
- **Preset**: Low, Medium, High set the rows at once (`Settings::kPresets`); Custom is shown when the rows match none.
  Stepped from Custom it goes to Medium's neighbours.
- Only left and right change a row: cross changes nothing (a cross pressed to enter a page flipped Graphics to Enhanced
  unseen). `RAC2_MENU_CROSS_STEPS=1` brings back cross as a step forward.

| Row | Low | Medium | High |
|---|---|---|---|
| Ambient Occlusion (docs/mrp-ao.md) | Off | MXAO 1/2 | MXAO |
| AO Intensity | 75 % | 75 % | 75 % |

- The rows: Ambient Occlusion, AO Intensity, Dynamic Shadows and Sun Rays (docs/mrp-sun.md: Off by default, in no preset). rac1-native's
  other additions (its lighting, surface detail, grass, ambient particles, water reflections) come here as they are ported.

In settings.ini: `graphics=0|1`, the rows' own keys. A file from before the switch: Enhanced when its ambient occlusion was
on, else Original with the rows at High.

## Sound: Audio Mix and Speakers

Options > Audio and Language, as rac1-native's and rac3-native's. They change only what is heard: the game's own IOP, whose
state the game reads, mixes nothing for them (`Audio`, src/host/main.cpp; the mixing is the engine's, `Synth::Tick`).

- **Audio Mix**: Original (the default), the SPU2's sum with its 16-bit clamps; High Precision, the voices, volumes and reverb summed
  in float, then the engine's look-ahead limiter (`rac/audio/limiter.h`), the device opened in 32-bit float.
- **Speakers**: Stereo (the default), 5.1 or 7.1. A world sound goes to the speakers on either side of its direction, the
  streams the engine takes for speech (groups 2 and 6) to the centre, music and movies to the front pair. A device with fewer
  channels gets stereo, said in the log. The game's own Sound row (Mono / Stereo) still applies.
- A change opens the device again: a moment of silence. In settings.ini `audio_mix=0|1` and `audio_channels=2|6|8`;
  `RAC2_AUDIO_MIX=original|hp` and `RAC2_AUDIO_CHANNELS=2|6|8` win for one run. `RAC2_MIRROR_DUMP=<file>` writes what the device
  gets in its own form: 48 kHz, that many channels, s16 or 32-bit float.

## The menu's rows past a page's

The Camera page's widget draws 4 rows. A page with fewer rows (Graphics when Original: its switch only) has the rest drawn
empty: each row's draw call (`fixes.py` `_options_menu`, the 4th call after the row's text id) is hooked
(`rc::menu_row`, the 16:9 row's `rc::menu_wide_row`), and the text emptied when the row is past the page's.
