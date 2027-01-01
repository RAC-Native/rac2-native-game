# Surface Detail and Placed Lights

Choose **Options > Display > World Renderer > Native** and **Renderer > Vulkan**.
Under **Options > Graphics**, select **Enhanced**. Turn on **Surface Detail** for materials
or **Placed Lights** for lamps and glowing textures. Both start off. Presets leave them alone.
Both rows are hidden until the game or an active mod has a level file with a line in it
([Files](#files)); they come back by themselves, within a second, once one has. No level has one yet.
Original hides both rows and ignores their saved values. The settings file keeps
`surface_detail=0|1` and `placed_lights=0|1`.

Classic has no scene ranges or view to share with the object shader. DirectX 12 and the
experimental Vulkan facade lack the MRP material shader and its storage bindings. The
rows are disabled on these paths. The two options use the same view so a lamp lights
both the world and the mobys in it.

## How to mark a level

In a debug-tools build with the engine editor, load the level and press **F2**
(or start with `--debug-tools=Lights` or `--debug-tools=Textures`). Use Native,
Vulkan and Enhanced. Both tabs preview both effects while open. Closing them
restores the player’s switches. Keep the game running for the next frame to
show an edit. Drag the window aside to see the crosshair.

- **Lights** → **Add at Ratchet** or **Add at camera**. Select a row to move
  the lamp, set Colour, Intensity, Radius and Flicker, switch it On or delete
  it. The selected marker pulses. Under **Lights per object class**, pick an
  object or choose a Class, then **Add for this class**. Offset follows its
  axes. For mobys, **For every level** moves that emitter to `classes.txt`.
- **Textures** → click in the picture, **Take the crosshair**, or choose a
  thumbnail by kind and class. **Preview** pulses magenta on the selected
  texture. Turn it off to judge the result. Picking uses the mesh before
  wind, detail morphing or transparent cutouts and the bind pose for mobys.
  For armor or a missed pick, use the grid. Choose **Material** and **Give
  the material**, then adjust the sliders and optional Glow. **Mark emissive**
  gives a glow alone. **Marked** lists existing entries. For mobys, **For
  every level** selects the default to edit separately from this level’s
  override. **Unmark** removes only the selected entry.
- **Undo** backs out recent edits across both tabs. **Reload** discards them.
  **Save** writes both tabs’ changed game files and keeps the previous versions
  as `.txt.bak`. Mod layers stay read-only. Save before changing levels or quitting.

## Files

Put a level's lines in `data/lights/levelNN.txt` (two decimal digits, e.g. `level01.txt`).
Use `data/lights/classes.txt` for moby defaults across levels. A level's own marks and emitters
take priority. The search checks the working directory, the executable's directory and
its parent for the first `data/lights` directory. `RAC2_LIGHTS_DIR` can select another directory.
Active mods can supply the same filenames under `look/` using the engine's layer rules.
Missing files are fine. The reader logs unknown lines and continues. Only the debug editor’s Save writes these files.
To reread after editing, switch both rows off, return to gameplay, then enable them again.

Each number below is a decimal index, starting at zero. Use RAC2's extracted tables for
both world renderers and for tools. GPU array layers, VRAM addresses and draw order can change
between frames or renderers.

| Kind | Class | Number after `tex` |
|---|---|---|
| `tfrag` | 0 | Index in this level's `textures_tfrag.mrpt` |
| `tie`, `shrub` | Class ID from `world.mrpw` | Local slot in the class's 16-entry texture map |
| `moby` | Object class ID from `mobys.mrpm` | Local slot in the class's 16-entry texture map |
| `moby` for armor | 65536 + armor bank number | Index in that bank's `textures_armorN.mrpt` |

A map entry of 255 is unused. When two slots point at the same image, use the first slot.
The Native world resolves each range and array layer back to this key. MRP matches a
resolved class and the decoded mip's dimensions and pixel hash. Identical images within
one class cannot be distinguished. Armor can also be identified by its image on draws
without a resolved pose. Only ordinary textured 3D moby draws using the simple MRP
path receive materials. Special blend and framebuffer effects keep their existing shaders.

## Line format

These are syntax examples with placeholders. Leave the file empty for an unmarked level.

```text
material KIND CLASS tex NUMBER TYPE [A B C] [glow STRENGTH THRESHOLD]
emissive KIND CLASS tex NUMBER STRENGTH THRESHOLD
light X Y Z R G B INTENSITY RADIUS FLICKER ON
emit KIND CLASS DX DY DZ R G B INTENSITY RADIUS [FLICKER DOWN] [aim X Y Z DEGREES]
```

| Type | Parameters in order |
|---|---|
| metal | Roughness, strength |
| wet | Wetness, roughness |
| puddle | Coverage, scale, wetness |
| lava | Strength, pulse, threshold |
| water | Strength, ripples |
| mud | Wetness, drift |
| quicksand | Drift, gloss |
| grass | Height, density, bend |
| glass | Strength, roughness |

The engine fills omitted parameters. Grass shades the ground in one pass. Glass needs
partially transparent texels. Reflections use the sky. Lava's own glow is part of the material.
An optional `glow` on other types works independently under Placed Lights.
RAC1's extra per-pixel metal controls and joint attachments are outside this renderer.
An emitter follows the object's origin and axes even if a line specifies a joint.

## Lighting and cost

A `light` stays in world space. Set ON to 1 to light it. An `emit` places one light per
active tie, shrub or moby of the given class, with offsets in world units along its
local axes. The closest 128 by distance divided by radius reach the engine's tiled light list.
For an omnidirectional lamp the shader adds half its RGB times intensity, positive
normal dot light direction and linear falloff to zero at the radius, modulated by the texture.
Downward weighting, cones and flicker can reduce or vary that contribution. An
`emissive` mark raises the surface's brightness above its baked colour for texels
meeting the threshold. It casts no light onto neighbours.

The game still supplies its baked vertex colours. The world shader subtracts and restores
the same key light, leaving those colours in place. The MRP adds the lamp contribution
after the texture combine and before fog. Dynamic Shadows and Sun Rays retain their
existing passes. No lamp adds a shadow map. The game thread only reads the scene and
publishes host data with the world frame. With no enabled marks or lights the original
shaders draw the frame without a material pass or GPU buffer allocation.
