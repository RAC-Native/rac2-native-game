# Controls: the keyboard, the mouse and the gamepads

How the PC's devices press the PS2 pad the game reads, and the Options > PC Controls page that rebinds them. This is
rac1-native's input (its `docs/input.md`, `src/host/host_input.*`, `src/game/enhance/controls.cpp`) on SDL3. The game
still reads a DualShock 2 (`runtime/recomp/rc_pad.h`); only how its state is made changes.

## How the pad's state is made (`src/host/controls.*`, `main.cpp` `Input`)

Once a host frame, `Input::sample` reads every device into a `controls::HostState`, then `controls::compute` turns it into
the pad's buttons and sticks through the bindings.

- **Gamepads.** Every gamepad SDL knows is opened and read, and their inputs are merged: the buttons of all of them, each
  stick from the pad that deflects it furthest, each trigger from the pad that presses it furthest. The pad last used gets
  the vibration, and its name picks the labels shown on the page: PlayStation, Xbox, Nintendo or generic. A trigger counts as
  pressed past 55 % of its travel. The host adds no dead zone of its own: the game's applies.
- **Keyboard and mouse** are bound like any other input. A stick direction bound to keys is a full tilt.
- **Mouse look.** When a stick is bound to the mouse's movement and Mouse Look is on, a click in the window captures the
  cursor (SDL's relative mode); that click is not passed to the game. Losing the focus or opening the debug tools
  releases it. The movement is a stick tilt: at sensitivity 1, 20 pixels in a game frame (1/60 s) is a full tilt. The
  movement is taken per game frame whatever the window's frame rate. This is rac1-native's Stick mode; its Direct mode, the
  camera turned by an angle, needs the game's camera code and is not done here.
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
mouse_look = 1
invert_look_y = 0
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
- `#` starts a comment. Unknown lines are reported and ignored.
- rac1-native's mouse wheel, its next and previous weapon (`next_item`, `prev_item`) and its `aim_sensitivity` /
  `mouse_mode` are not taken here: such lines are reported and ignored.

## The page: Options > PC Controls (`src/host/controls_menu.*`)

A page of the game's pause menu, after Display and Graphics (`runtime/recomp/rc_menu.h`). The game's own Controls page,
the pad's picture, stays where it is. The page has these rows:

- **Device**: Gamepad, or Keyboard / Mouse. This is the set of bindings shown and edited. The row also says how the last
  rebinding ended ("Swapped with ...", "Not changed", "Defaults restored").
- **One row per button**: Cross, Circle, Square, Triangle, L1, R1, L2, R2, L3, R3, Start, Select, then the D-pad, the Left
  Stick and the Right Stick.
- **Invert Look**, **Mouse Look**, **Mouse Sensitivity** (x0.25 to x4).
- **Reset to Defaults**: resets the shown device's bindings. On the keyboard and mouse it also resets the mouse's settings.

**To rebind**, select a row and press Cross. The page waits for every input to be let go, then takes the next one. If nothing
comes in 5 seconds, it gives up.
- On a stick or D-pad row on the gamepad, move a stick or press the D-pad.
- On the keyboard, press four keys in turn (up, down, left, right), or move the mouse to bind it as that stick.
- If the new input was already used by another control, the two swap.
- While a rebinding waits, the game is given an idle pad, until everything is let go after it.

`rac2-boot` shows the page with `RAC2_GRAPHICS_PAGE=1`, with no devices: a rebinding there times out. It uses the file
`RAC2_CONTROLS_FILE` names, or the player's.

## Not done (rac1-native has them)

- The mouse's Direct mode and the aim sensitivity (they need the game's camera code).
- The wheel, and the next / previous weapon actions.
- The controller database file and the fallback for unmapped pads: SDL's own database applies.
- The vibration's own events and the DualSense's adaptive triggers and light bar (Advanced options). The game's own vibration
  (Display > Vibration) goes to the pad last used.
