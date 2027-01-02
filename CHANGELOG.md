# Changelog

What changed in each release. Releases are source only: you build the game with `./setup.sh` (`setup.cmd` on Windows)
from your own disc (the North American `SCUS-97268`, v1.01). Issue numbers refer to this repository's issues. The
engine's own changes are in [engine/CHANGELOG.md](engine/CHANGELOG.md).

## After 0.3.0

- **Sound returns when speakers become available.** If the game starts without an audio device, connecting one resumes the current sound without replaying the silent interval.

## 0.3.0

The levels drawn by the shared engine, sun shadows and rays, faster controls, and many fixes.

**New, besides what is below**

- **PCSX2 texture packs.** Add one from the launcher (the game's Settings > Textures), or put its folder or ZIP in `mods/`, and turn it on
  in Options > Mods at the title. No pack is included ([Texture packs](docs/pcsx2-packs.md)).
- **Fireboots** (Options > Gameplay, Off by default, #101): the boots the game was finished without. Hold the fire button while you move and they leave
  a trail of flames; a trail that closes a circle blasts what is inside. They are switched only from Options for now.
- **LaserMines** (Options > Gameplay, Off by default, #101): the weapon the game was finished without, in its unfinished grey textures. It sits in the
  Recovered row of Weapons and Quick Select (HD Menus). **Its ammo cannot be bought yet**: it is full again each time you enter a level.
- **Tap Triangle** (Options > Gameplay, Off by default): a short press of Triangle takes the item you used before, among the last two or three.
- **Intro Movies** (Options > Gameplay): Skip goes to the title without its movies.
- **Settings kept with each save**: the control style, Skip Cutscenes, Fades, Buy All Ammo and Quick Select Rings come back with the
  save they were used in ([Settings](docs/settings.md#settings-kept-with-each-save)).
- **PS2 saves in and out**: one command copies the saves of a PCSX2 memory card into the game, another takes the game's back
  ([Setup](docs/setup.md)).
- **Sound**: Audio Mix (Original or High Precision) and Speakers (Stereo, 5.1 or 7.1), in Options > Audio and Language.
- **HUD at 32:9**, and **Aim Sensitivity** for the mouse in the Modern style.
- **A new install starts in your system's language**, when the game has it.

**Changed and fixed**

- **The armour shop on Grelbin no longer closes the game** with Level of Detail at its most (#139). The shop draws two models more than
  it prepares; at that detail, what the last frame had left in their place was read as models. It is cleared as the shop opens.
- **One damaged save no longer costs you the others.** If the first slot's file was missing, empty or cut short, New Game said there was no
  save data and offered to make it, and answering yes put a new game in all four slots. The other slots now keep their saves,
  and a file cut short is copied to `memcard-backup`, beside the `memcard` folder, before it is made again.
- **The levels are drawn by the shared engine** (Options > Display > World Renderer: Native, the default; Classic is the drawing of
  before). The ground, the buildings and the plants, with Vulkan and DirectX 12; less work for the computer, above all in wide
  pictures. The characters and the machines are drawn as before.
- **The controls answer sooner with V-Sync on**, most of all on a 60 Hz display (most laptops). Finished pictures waited
  in line to be shown, and the pad was read before that wait instead of after it. On a 60 Hz Windows laptop: from 133 ms to 50. ([Pacing](docs/pacing.md#from-the-pad-to-the-screen))
- **V-Sync turned off and on again** follows the display's refresh again within seconds. The game could stay on its own clock,
  less even, for half a minute or more.
- **Debug tools: Ratchet moved by hand**, as in rac1-native. F6 or the controller's L3 turns it on and off once the debug tools are
  in use (F2): the left stick flies him through the air and walls, R1 / L1 up and down, R2 faster ([the debug
  tools](src/_devtools/README.md#moving-ratchet-by-hand-f6-l3)).
- **The setup asks for Vulkan's headers** (Linux). On systems that pack them apart from Vulkan's loader (Arch), a computer without
  them passed the setup's check and the build failed later. The setup stops now with the line that installs them.
- **Bug fixes: Museum Exit** (Options > Gameplay, Off by default). Leaving the Insomniac Museum, when you entered it from the
  shortcuts' menu, takes you back to the planet you came from, as on the European and Japanese discs; the American one always
  goes to Boldan. The first of the original game's own bugs with a switch ([Bug fixes](docs/bug-fixes.md)). The setup generates
  the game's code again.
- **Bug fixes: Sinking Objects** (Options > Gameplay, Off by default). Things that float up and down on six planets no longer
  sink slowly while you stay there, as on the later discs.
- **Bug fixes: Outfit Message** (Options > Gameplay, Off by default). "You unlocked a new outfit" is shown once, not again with
  every skill point, as on the later discs.
- **Bug fixes: Camera Shots** (Options > Gameplay, Off by default). While the camera shows another place, on four planets, a hit or
  a fall no longer moves Ratchet meanwhile, as on the later discs.
- **Bug fixes: Aranos Wrench** (Options > Gameplay, Off by default). In Challenge Mode Aranos gives the last OmniWrench, which the
  American disc never hands over, as on the later discs.
- **Bug fixes: Silent Lines** (Options > Gameplay, Off by default). A remark of the announcer in Joba's arena, on a streak of
  kills, and the short greeting of one developer in the Insomniac Museum are heard. The disc has them in a format the game cannot play,
  so they were silent on the PS2 too; they are converted from your own disc as you play.
- **Corrected Texts** (Options > Audio and Language, Off by default, shown when the European disc SCES-51607 is there as a data disc,
  as for its voices). The American disc's French, German, Spanish and Italian texts have mistakes the European disc corrects: planets
  and numbers wrong, texts in another language or cut short, thirty Spanish ones each in another's place. With the row on those
  texts are read from your European disc ([Languages](docs/languages.md#corrected-texts)). As in rac1-native.
- **Widescreen: icons out of place** (#62). The bolt of the vendor's counter and the one beside the price were stretched and
  away from their box; other icons kept in the same part of the video memory too. In the space battles, the mines' box goes to
  the left side with the rest of the HUD: only its frame's top did.
- **Widescreen: the vendor's bolt stretched to the screen's edge** (#62) after a level reached by ship, at any HUD setting. An answer kept
  for one of the frame's two pictures was given for the other.
- **HD Menus: the ship's flight at the start of a new game without a save.** The question's page ("Continue anyway?") stayed up over
  the whole flight, until the landing. It closes now when the level's load starts, as with HD Menus off.
- **The Save, Load and message pages keep the picture's shape.** With an Aspect Ratio narrower than the window (4:3 on a
  16:9 screen) and Fit to Screen at Black Bars, the scene behind them was stretched to the whole window.
- **Controls: a stick's keys are changed together.** Changing a stick or the D-pad on the keyboard asks for four keys; stopped
  after the first ones, the page said nothing had changed while those directions already had. Now none changes until the fourth.
- **Lock-On by a double tap** (#30), on the keyboard and the mouse, in the original control style: tap L2's or R2's key or button, then press it again at
  once and hold it. Both are held as long as you hold it, for the weapons' Lock-On Mod. The key for Lock-On stays.
- **Tap Triangle: the shortest presses count.** With Quick Select pause on, a press under about a tenth of a second took nothing: the
  game waits that long before it opens the quick select. The setup generates the game's code again.
- **Modern: the Walloper aims, and nothing goes toward the camera** (#40). L2 and R2 work with the Walloper in hand; its punch and
  the thrown weapons go where you aim, whichever way the stick is pushed; a shot no longer turns back to something between the
  camera and Ratchet. As in rac1-native.
- **When the game crashes, it says so.** A window tells you that the game had to close and where the report is: a text file in
  the `crash-reports` folder beside your saves, with the game's version, your graphics card and driver and where in the game it
  happened. Attach it to an issue to help us fix it. Your user name is taken out, and nothing is ever sent.

### Graphics
- Dynamic Shadows and Sun Rays (Options > Graphics, with Graphics: Enhanced): the level's sun casts the shadows of the world and the
  characters, and shines through the sky, as in rac1-native. Off by default, in no preset; Vulkan only for now.
  The world casts from the level itself, whether it is in the picture or not, so a shadow no longer comes and goes with what makes it
  as the camera turns. So do crates, lamps, machines and characters, also when they are behind you or too far for the game to draw them.
  The original round shadows under the characters are hidden while the new ones are there.
- **Enhanced: broken objects with random colours and spikes** (#28, "Rainbow Horror"). A piece of Notak's mannequins has the same
  shape data as another part of it, and was drawn from memory nothing had written. Its triangles are now told by its own data.

## 0.2.3

A fix for the freeze in Joba's arena.

- **Joba's arena no longer freezes** (#118, and very likely #132). With the American disc, one of the announcer's remarks, on a streak
  of kills, is not on the disc in the form the game can play. The game asked for it again without end: the sound effects and the voices
  went, and the game stopped or stayed on a black screen after the last round. That remark is now half a second of silence and
  the game goes on, as on the PS2.
- **The Insomniac Museum's messages no longer stop the sound** (#42). The same kind of line: the second time you heard a certain
  developer, every message after it stayed silent.
- Nothing else changes: the same game. The engine is v0.1.35, which is v0.1.30 with this fix. Your saves and settings are kept.

## 0.2.2

A build fix for recent compilers.

- **The game builds with Clang 23** too (Arch Linux and other systems that already have it). The setup stopped in
  `engine/src/rac/gs_gpu/gs_core.cpp` with "use of undeclared identifier 'LONG_MAX'" (rac-native-launcher #37): a header that
  older compilers brought along by themselves is now named.
- Nothing else changes: the same game. The engine is v0.1.30, which is v0.1.25 with that one line. If 0.2.1 already runs for
  you, this version brings nothing new.

## 0.2.1

A Windows fix.

- **Windows: the game no longer closes at its start when its DLLs are missing.** The game needs about 80 DLLs beside its
  program, copied there after the build. When that copy failed once (an antivirus holding a file, for example), nothing copied
  them again: the game closed at once with error 0xC0000135, without a log, and the setup still said everything was fine.
  Every setup now copies them again and checks that none is missing, also when the game is built already; when one cannot
  be put in place, the setup stops and says which file and why (rac1-native-game #251). An install with this problem is
  fixed by updating to 0.2.1 from the launcher, or by running `setup.cmd` again; saves and settings are kept.
- Nothing else changes: the same engine (v0.1.25) and the same game.

## 0.2.0

Going Commando now runs on the shared engine of the native ports, [rac-engine](https://github.com/RAC-Native/rac-engine),
like rac1-native and rac3-native: the hardware layer, the GS, sound and movies, the memory card, the menus' mouse and the
control styles are the engine's, and the game's code is translated from your disc as before.

### Menus
- HD menus (on by default, the original look in Options): the title, pause, inventory and memory card screens drawn at
  the window's resolution over the paused scene, with sharp type and PlayStation button prompts.
- Exit to Desktop on the title screen and in the pause menu, with Yes and No asked explicitly.
- The mouse in the menus (Controls > Mouse > Mouse in Menus turns it off).
- Pause on Focus Loss (Off by default): the game pauses while its window is in the background.
- The Options in sections, the same in the title menu and in the pause menu.

### Controls
- The Modern control style: L2 aims over the shoulder, R2 fires, the shots go to the reticle, with Aim Height, small
  planets and magnet surfaces handled, and Square swinging the wrench while aiming (#40, #45).
- The Lock-Strafe Mode, and Lock-On (L2 + R2) on a single key or button (#30).
- Direct mouse: the mouse turns the camera by its angle, as in rac1-native.
- Next and previous weapon on the mouse wheel (it can be bound), a Controller row to choose the gamepad, Quick Select
  Rings with two more rings of eight.
- Vibration: Off, Low or High.

### Gameplay options
- Options > Advanced: Skip Cutscenes (Original or Always), Fades (Original or Fast), Buy All Ammo.

### Saves
- Saves on the engine's memory card, in the data folder's `memcard` (as RAC1, RAC3 and Deadlocked). The 0.1.0 saves
  in `saves/mc0` are copied there once, and they stay where they were.
- A save is written beside the old one and replaces it only once complete: a save that fails no longer damages the
  previous one.

### Graphics and speed
- The levels' code is written once for what the 27 levels repeat: the program is a quarter of the size, and the build
  much shorter.
- No more plants or mobys missing at 32:9, no level whose memory grows without end, no Vulkan device lost on NVIDIA from
  the window's pictures.
- Options > Graphics > Ambient Occlusion has **HBAO** beside MXAO and MXAO 1/2 (MXAO stays the default). The occlusion's
  shaders are now the engine's, shared with RAC1; with the same setting the pictures are as before.

### Fixed
- "Quit Game" from a level's front end no longer closes the program.
- Load from the title screen found no saves on the new memory card.
- "&" in "Audio and Language" was drawn as the Cross button (#53).
- The memory card screens and the menus showed the language a save was made in until the next level: the language
  chosen in Options now wins.
- Windows: a DLL both beside the program and in the compiler's folder stopped the build; a missing include broke the
  build on some systems (#46).

### Setup
- `./setup.sh --update` follows `dev` on the Development channel, and an update is not blocked by a moved `engine/`.
- From a zip download (no git), the setup fetches the engine its sources pin.
- The setup refuses code generated from another version of its tools.

### Known issues
- After an Insomniac Museum message, the sound effects can stop and the music stays quieter (#42).
- Armour can seem to let several hits through in a row; the invulnerability after a hit matches the PS2's, and a case
  that shows it is still wanted (#29).
- Some mobys can be drawn with wrong colours ("Rainbow Horror", #28).
- Modern: RAC1's weapon fixes (the Walloper's and others) are not in Going Commando yet (#40).
- Open areas run slower than in rac1-native and rac3-native (#47).
- Windows and macOS are built for every change but not retested for this release.
- The rest is in the [issues](https://github.com/RAC-Native/rac2-native-game/issues).

## 0.1.0

The first release: the whole game from start to end, with audio and the FMV movies, on the MRP (1x to 4x resolution,
widescreen and wider views, ambient occlusion), keyboard and mouse with rebinding, gamepads, Game Speed. See the
[release](https://github.com/RAC-Native/rac2-native-game/releases/tag/v0.1.0).
