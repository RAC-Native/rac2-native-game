# Controls: the keyboard, the mouse and the gamepads

How the PC's devices press the PS2 pad the game reads, and the Options > Controls page that rebinds them. This is
rac1-native's input (its `docs/input.md`, `src/host/host_input.*`, `src/game/enhance/controls.cpp`) on SDL3. The game
still reads a DualShock 2 (`runtime/recomp/rc_pad.h`); only how its state is made changes.

## The Options pages

Both the title screen and the pause menu have **Options → Controls**. Up and Down choose a row. Cross opens
the selected section. Triangle returns to the row that opened it. Left and Right only adjust values. Start
resumes play from pause. These controls are the same in HD and classic presentation.

| Section | What to do |
| --- | --- |
| Controller | Choose a pad with Left or Right. Cross waits for the next controller press. |
| Style | L1 and R1 cycle through Modern, Third Person and Lock-Strafe. The rows below belong to that style. |
| Camera | Set the vertical and horizontal axes and rotation speed. |
| Buttons | Change the device, then use Cross on a binding to assign a new input. The last row resets only that device after a second Cross. Triangle cancels. |
| Mouse | Adjust inversion, mouse look, mode, sensitivity and movement or camera speed on keys. |
| Feedback | Choose the rumble strength. Adaptive triggers appear with Modern and a DualSense. |

Feedback combines the original vibration switch and strength. Quick Select pause is under **Gameplay**. On the default keyboard
layout use the arrows, Space for Cross, E for Triangle, Q and left Shift for L1 and R1 and Escape for Start.
See [menu settings and regression checks](settings.md) for the two layouts and a headless run.

## How the pad's state is made (`src/host/controls.*`, `main.cpp` `Input`)

Once a host frame, `Input::sample` reads every device into a `controls::HostState`, then `controls::compute` turns it into
the pad's buttons and sticks through the bindings.

- **Gamepads.** Every gamepad SDL knows is opened and read, and their inputs are merged: the buttons of all of them, each
  stick from the pad that deflects it furthest, each trigger from the pad that presses it furthest. A trigger counts as
  pressed past 55 % of its travel. The host adds no dead zone of its own: the game's applies.
- **The pad in use** gets the vibration, and its name picks the labels shown on the page: PlayStation, Xbox, Nintendo or
  generic. It is the pad plugged in last, then the last pad that *started* being used (a button pressed, a stick past
  30 %, a trigger past 30 % of its travel, after nothing was held on it): `controls::follow_pad`. A pad held all along,
  such as one with a drifting stick, does not take it from another. When it is unplugged, the first pad left takes over.
- **Plugging in.** Pads are opened at the start and whenever SDL reports one (`SDL_EVENT_GAMEPAD_ADDED`), in play, paused,
  in a menu or during a movie alike: the host reads the devices every frame whatever the game does. A pad unplugged and
  plugged in again is opened again and becomes the pad in use.
- **Joysticks with no mapping.** A device SDL sees as a joystick but not as a gamepad (no mapping in SDL's database) cannot
  be bound. It is logged once: `rac2-native: joystick <name> has no gamepad mapping (GUID ...)`. To use it, add a line
  for it to `gamecontrollerdb.txt` in the settings' folder (beside `controls.txt`), in SDL's controller database format
  (the community's file is at github.com/mdqinc/SDL_GameControllerDB; a line can be made with SDL's or Steam's mapping
  tools). The file is read once at the start, before the pads are opened (`SDL_AddGamepadMappingsFromFile`); the log says
  how many mappings it gave. With no file, only SDL's own database applies.
- **Keyboard and mouse** are bound like any other input. A stick direction bound to keys is a full tilt at Key
  sensitivity 100 %.
- **Key sensitivity** (Key Movement for the left stick, Key Camera for the right) scales how far the keys and mouse
  buttons bound to that stick push it, from 0 % to 150 % in steps of 10 %. A key alone pushes the stick that far; two keys
  at a diagonal push it the same distance (on the DualShock's square travel, as a real stick at that diagonal), not
  further. The pad's sticks and the mouse's movement are not scaled. At 100 % the stick is exactly as before the setting.
  Above 100 % the keys stay at the full push: the PS2 stick's range ends there, and keys already reach its full tilt and
  its diagonal corners at 100 %, so 110 % to 150 % play as 100 % does (nothing is sent past the range).
- **Mouse look.** When a stick is bound to the mouse's movement and Mouse Look is on, a click in the window, in play, captures the
  cursor (SDL's relative mode); that click is not passed to the game. Losing the focus or opening the debug tools
  releases it. The mouse has rac1-native's two modes (`mouse_mode`, Mouse Mode on the page):
  - **Direct** (the default): the movement bound to the right stick turns the follow camera by an angle proportional to it,
    with no stick in between: at sensitivity 1 a pixel is 0.0025 radians (a full turn in 2500 pixels), whatever the frame rate.
    The camera takes the angle as the turn of a platform under him, before its collision and aim run, so it stays out of walls as before; the
    height is the stick's own spring, held where the mouse put it until the stick is used. Right turns the view right, up
    looks up (Invert Look swaps it); the game's Camera options are the stick's. Where the follow camera is not the one
    playing (the first-person view, the strafe, the menus, cutscenes, the levels' own cameras) the mouse is the right stick, as
    in Stick mode (`src/game/mouse_look.*`); the Modern style's aim takes the angle too (`control_style_mouse_add`).
  - **Stick**: the movement is a stick tilt: at sensitivity 1, 20 pixels in a game frame (1/60 s) is a full tilt. The
    movement is taken per game frame whatever the window's frame rate.
- **In the menus** the mouse is a pointer, not captured: see [menu-mouse.md](menu-mouse.md). It is captured again when the menu
  closes.
- **Invert Look** swaps the right stick's up and down, whatever drives it.
- While the debug tools' window has the keyboard or the mouse, the game does not get them.

### Default bindings

| PS2 | Gamepad | Keyboard and mouse |
|---|---|---|
| Left stick | left stick | W A S D |
| Right stick | right stick | mouse movement, I J K L |
| Cross | South (A) | Space |
| Circle | East (B) | left mouse button |
| Square | West (X) | F, mouse button 4 |
| Triangle | North (Y) | E |
| L1 | left bumper | Q |
| R1 | right bumper | Left Shift, Left Ctrl |
| L2 | left trigger | right mouse button, Z |
| R2 | right trigger | C |
| L3 | left stick click | V |
| R3 | right stick click | middle mouse button, B |
| Start | Start | Escape, Enter |
| Select | Back | Tab, Backspace |
| D-pad | d-pad | arrow keys |

These are rac1-native's. The keyboard's earlier fixed keys (J / L / I for Square, Circle and Triangle, 1 to 4 for the
D-pad, the arrows for the right stick) are gone.

## The file, `controls.txt`

It sits beside `settings.ini`, in SDL's preferences folder: `~/.local/share/rac2-native/` on Linux, `%APPDATA%\rac2-native\`
on Windows, `~/Library/Application Support/rac2-native/` on macOS. `RAC2_CONTROLS_FILE` names another file. When the file
does not exist, the defaults are written there at the start. The page saves it on every change. Its format is
rac1-native's, so a file can be copied between the two:

```
mouse_sensitivity = 1
aim_sensitivity = 1
mouse_look = 1
menu_mouse = 1
mouse_mode = direct
invert_look_y = 0
key_sensitivity_left_stick = 1
key_sensitivity_right_stick = 0.7
cross = pad:a, key:space
right_stick_left = pad:-rightx, mouse:-x, key:j
```

- One `control = input, input, ...` line per control. A control left out keeps its default; a control with nothing after
  `=` is unbound.
- **Inputs:**
  - `key:<name>`: a..z, 0..9, f1..f12, space, enter, left_shift, kp_0 and the like, or a scancode's number;
  - `mouse:left`, `right`, `middle`, `button4` .. `button8`, and the mouse's movement `mouse:+x` / `-x` / `+y` / `-y`;
  - `pad:<SDL button name>` (a, b, x, y, leftshoulder, dpup...) and the axes `pad:+<axis>` / `-<axis>` (leftx, righty,
    lefttrigger...).
- The pad's names are positions: `a` is the bottom face button.
- `key_sensitivity_left_stick` / `key_sensitivity_right_stick`: Key sensitivity, 0 to 1.5 (1 is 100 %). A file without
  them keeps 1.
- `#` starts a comment. Unknown lines are reported and ignored.
- `mouse:wheelup` / `mouse:wheeldown`: a notch of the wheel is a short press of what it is bound to (up to 4 wait their
  turn). By default down is the next weapon, up the previous one.
- `lock_on`: L2 and R2 at once, for the weapons' Lock-On Mod on a single key or button (issue 30). By default the mouse's
  second thumb button (`mouse:button5`) and G. On the keyboard and the mouse there is also a double tap: L2's or R2's key or
  button tapped, then pressed again within a quarter of a second and held, holds both as long as it is held (Anya's idea,
  `controls::LockTap`; Third Person only, a gamepad's triggers are not changed). **Controls → Buttons** shows and enables this binding only in Third Person.
  The game checks the equipped weapon's Lock-On Mod from Slim Cognito. Modern preserves the binding in the file but ignores it.
  Pressing both physical triggers in Modern keeps L2 aiming and R2 firing if Trigger Fire is enabled. Disabling Trigger Fire
  does not restore lock-on. A file without the line gets the default, less any input the file gives to another control.
- `mouse_mode`: `direct` or `stick`.
- `aim_sensitivity`: a factor of `mouse_sensitivity` for the Direct mouse in the Modern aim, as in rac1-native.
- rac1-native's next and previous weapon (`next_item`, `prev_item`) are not taken here: such lines are reported and ignored.

## The page: Options > Controls (`src/host/controls_menu.*`)

A page in the game's Options (`runtime/recomp/rc_menu.h`). The original gamepad settings are part of the grouped pages.
Its rows, in the groups above ("The Options pages"):

- **Device**: Gamepad, or Keyboard / Mouse. This is the set of bindings shown and edited. The help line says how the last
  rebinding ended ("Swapped with ...", "Not changed", "Defaults restored").
- **Controller** (2026-12-15): which gamepad plays, through the engine's chooser (rac-engine `rac/pad/choose.h`,
  docs/pad-choose.md). **Auto** (the default): every pad that has been used, merged, the last pressed leading its
  vibration and labels ("Auto (DualSense)"). Left / right: one pad (each connected pad, by its GUID and its place among
  pads of the same model): only that one plays, so a pad left on by mistake does nothing. **Cross**: "Press a button",
  and the next pad pressed is chosen (that press does not reach the game). A chosen pad that is unplugged shows "(not
  connected)" and the other pads play until it is back. Kept in `pads.txt` beside controls.txt. Needs an engine with the
  chooser (`__has_include`): with an older one the row shows Auto and every pad plays, as before.
- **Control Style** (2026-12-16) and, with Modern, its settings: "The control style" below.
- **One row per button**: Cross, Circle, Square, Triangle, L1, R1, L2, R2, L3, R3, Start, Select, then the D-pad, the Left
  Stick and the Right Stick. Next Weapon and Previous Weapon follow them. Third Person adds Lock-On.
- **Invert Look**, **Mouse Look**, **Mouse Mode** (Direct, Stick), **Mouse Sensitivity** (x0.25 to x4).
- **Aim Sensitivity** (x0.25 to x4): the Direct mouse while the Modern style aims, a factor of Mouse Sensitivity. x1.00, the
  default, turns the aim as the camera. It does nothing in Stick mode (the mouse is then the right stick), and the Lock-Strafe
  Mode's camera keeps Mouse Sensitivity.
- **Key Movement**, **Key Camera**: Key sensitivity for the left and the right stick, shown x0.00 to x1.50 (0 % to 150 %;
  the game's font has no `%`).
- **Reset to Defaults**: resets the shown device's bindings. On the keyboard and mouse it also resets the mouse's settings
  and Key sensitivity (back to x1.00).

**To rebind**, select a row and press Cross. The page waits for every input to be let go, then takes the next one. If nothing
comes in 5 seconds, it gives up.
- On a stick or D-pad row on the gamepad, move a stick or press the D-pad.
- A notch of the mouse wheel counts as a key.
- On the keyboard, press four keys in turn (up, down, left, right; none changes until the fourth), or move the mouse to bind it as that stick.
- If the new input was already used by another control, the two swap.
- While a rebinding waits, the game is given an idle pad, until everything is let go after it.

`rac2-boot` shows the page with `RAC2_GRAPHICS_PAGE=1`, with no devices: a rebinding there times out. It uses the file
`RAC2_CONTROLS_FILE` names, or the player's.

## The control style: Third Person and Modern (`src/game/control_style.*`)

The movement and aiming styles every game of the series offers (rac-engine docs/control-styles.md, `rac::control`), here on
Options > Controls > Style. **Third Person**, the default, is the original game's own controls: nothing of ours runs.

**Lock-Strafe** keeps the follow camera behind the aim. Ratchet strafes with a weapon equipped.
L2 still enters the game's first-person view. In the extended list the three tab names come from
the controls provider. Each has its own pointer target. Device and Reset stay visible while the
middle ten assignments scroll. Triangle cancels an armed reset.

**Modern**, with a weapon in hand (the wrench, the gadgets and the vehicles keep their own controls):

- **L2 held** aims: the view over the shoulder (or centred), the right stick (or the mouse) turns the aim, Ratchet faces it and
  strafes. With the wrench out, L2 first takes out the weapon chosen, as Circle does.
- **R2** fires (the game's Circle, which still does), aiming or not. The shots of the aim go to the screen's centre, with no
  auto-aim; without L2 the game aims by itself as it always did.
- The **Walloper** aims as the others do: its punch goes the aim's way, or at an enemy the game finds within 50 degrees of it. So do
  the throws. The original goes where the stick is pushed: pulled back, he turned to the camera (`way_to_aim`, #40).
- What stands between the view and the weapon is not aimed at: the ray for the screen's centre starts at the weapon's depth.
- **Square** while aiming swings the wrench, as with any weapon out: the weapon is put away, the view stays on the aim, and the
  weapon comes back when the swing (or the whole combo) is over.
- The right stick turns the aim as it turns the game's own camera: the Camera options' Up/Down and Left/Right movement, where the
  game's "Normal" is right turning the view left and up looking down, "Reversed" the other way round.
- On the keyboard and mouse the defaults fit it as they are: the right button is L2, the left one Circle. In Direct mode the mouse
  turns the aim by its angle, as it does the follow camera: right turns right, up looks up (Invert Look swaps it), whatever the
  Camera options say.

The rows (a row that does nothing with the others' values is not shown):

| Row | Values |
|---|---|
| Control Style | Third Person, Modern, Lock-Strafe |
| Aim View | Shoulder, Centred (the follow camera's distance, behind him) |
| Aim Distance | 2.5 to 6, how far behind (Shoulder) |
| Aim Side Offset | 0 to 1.2, how far to the right (Shoulder) |
| Aim Speed H, Aim Speed V | x0.25 to x2.00, the right stick's; its directions are the Camera options' |
| Trigger Fire | Off: R2 does nothing with a weapon out |
| Aim in Fixed Cameras | On: L2 aims where the level fixes the camera too |
| Adaptive Triggers | only with a DualSense in use: L2 resists lightly, R2 by the weapon's kind |

They are kept per player in `control_styles.txt` beside controls.txt (`rac::control::Profiles`; the game has one player). RAC2
writes nothing beside its saves, so the block a save can carry (`save_block`) is not written yet.

How it is done, with no recompiled function changed and nothing written while the style is Third Person:

- `camera_update`'s port calls `control_style_view` once the game's view is copied from its camera, before the angles, the
  shakes and the ground check are made of it. The aim is the engine's (`rac::control::Aim`); the view is put on it, its
  offset cut short by the game's own segment test (`segment_collide_v`, flags 0x12 as the camera's ground check). The
  follow camera underneath is kept behind the aim, so that the view stays where the player looks when L2 is let go.
- The strafe counter (0x18b274) is kept up: the game's own strafe animations and speeds. That turns him only while he walks, so
  his heading (0x189eb8) and the one he turns to (0x189fb0, 0x189fc0) are given the aim's too, as the first-person aim does.
- The shots: the weapon in hand is updated by the hero's update (0x2b29a8) through its moby's +0x64. At a weapon's first aim that
  function is replaced in the dispatch's table (`rc::register_override`, at run time: nothing to recompile) by one that sets the
  game's first-person aim flag (0x18b320) around it. With the flag a weapon has no auto-aim, casts its own ray through the
  screen's centre (0x375d50) and draws its own reticle; for those that show none the same one is asked (0x2d08a0), except the
  weapons that put a mark on the ground. The firing hand's frame (0x18a550, 0x18a580, 0x18a590) is turned to the same point
  first, for the weapons that read that. The Pulse Rifle runs without the flag (it would zoom), its shot turned the same way. The
  Lava Gun's stream leaves along the gun itself, so the gun's frame is turned to the aim for its update.
- The stick's signs are the follow camera's (0x4281a8): up / down by 0x1a7ba4 (0 Reversed, 1 Normal, the default), left / right
  by 0x1a7ba8 (the same). The game's first-person aim (0x2ca928) reads only the first, and the other way round.
- The wrench's swing: the item next in his hand (0x18c104) turns to the wrench (10) at Square, the hand is empty for 3 frames,
  then the hero's state group (0x18c0bc) is 6 for the whole swing or combo, on the ground, in the air or crouched. Only after it
  is the weapon asked back (0x18c0e8); asked as soon as the wrench is in hand, the swing goes on with the weapon and hits nothing
  (issue #40). During the swing the shots' direction and the auto-aim's targets are left to the game.
- The triggers are taken by the pad's filter (`rc::pad_set_filter`), in play only: a pause or a menu gets L2 and R2.

- On a small planet (the moons of Dobbo and Damosel) and on a magnet surface with the Gravity Boots, the byte 0x18c0e3 (2 and 1;
  0 the world's up) says that the hero has an up of his own: the third row of his frame, 0x189e40. The aim's heading and pitch are
  then measured in a frame whose z is that up and whose x and y go along with it by the least turn (`Frame`), so that the aim stays
  where it was while he walks round; the pivot, the side offset, the wall tests and the follow camera's vector are in it too, and
  he is turned about his own up as 0x2b4788 does. Over the world's up nothing is turned: the numbers are the same to the bit.
- The thrown weapons (the Bomb, Decoy, Spiderbot and Miniturret Gloves, the Gravity Bomb / Mini-Nuke, the Bouncer) make their arc in
  0x3731a8: the hand's frame, whatever its pitch, at the greatest distance, so that a throw aimed at the sky went much farther than
  the game's (a quarter of a moon). With L1 held, as in the game's first-person aim, the same function throws toward where the view
  meets the hero's ground, between its own nearest and farthest. Their update runs with L1's bit set and, in place of the view's
  forward row and position, a nearly level ray over him that ends where a throw through the point under the reticle comes down to his
  ground (the arc tried as the game makes it, a small planet pulling toward its centre, stopped by the
  ground on its way; the game's own levelling of the ray, a quaternion with the dot product for its angle, is right for a small
  pitch only). Past their reach, and over the sky, the farthest
  throw of the game. The mark on the ground, which the game puts where a throw over level ground would end, is put on the aimed
  point when the throw reaches it, else back where the view's own eye would have drawn it.
- The other shots go round a small planet: each has an entry in `flight_frames` (128 of 0x20 bytes: the up at its last place, its bend
  +0x10 on a ball, +0x14 on a cylinder, +0x18 on a magnet surface, its moby +0x1c), and 0x374498 turns its velocity with the up where
  it is. A shot aimed at the sky so went round the moon as one aimed ahead. The entries a weapon's update adds while the aim is on get
  a bend of 0: the shot goes straight where the reticle is. The Synthenoids keep theirs, and Third Person is as it was.
- With the gun in a wall the point aimed at can lie behind it: the shot then goes the view's way.

Not aimed (the strafe as it was): tilted on neither kind of ground, and the states in which the game refuses its own first-person aim.
`RAC2_CONTROL_LOG=1` says on stderr when the aim starts and ends, and why it does not.

## Not done (rac1-native has them)

- A fallback for joysticks with no mapping (they are logged; a `gamecontrollerdb.txt` line makes them gamepads).
- The vibration's own events and the DualSense's light bar (Advanced options). The game's own vibration
  (Controls > Feedback) goes to the pad last used.
