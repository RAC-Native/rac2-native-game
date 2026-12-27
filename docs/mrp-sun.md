# The MRP's sun shadows and sun rays

Options > Graphics (Graphics: Enhanced, docs/graphics.md) > **Dynamic Shadows** and **Sun Rays**: Off (the default), Low, Medium, High. With
Graphics: Original none is drawn, whatever the rows hold; no preset turns them on. Only on the MRP's frame (`RAC2_RENDERER=mrp`), on
rac2's own Vulkan device: Metal's and the facade's (`RAC2_GS_DEVICE=facade`) draw none.

They are rac1-native's, through the engine (`rac/look`, rac-engine docs/graphics.md G1b-2 and G4-1): the sun from the level's lights, the
three cascades' boxes, a pixel's share of the sun, the rays' passes. Here is what is rac2's: where the view and the sun are read, the
casters, the passes on its device.

## Where the frame asks for them

1. `render_frame` (src/game/ovl/render_frame.cpp), after the moby pass and before the effects, writes a marker in the frame's packets:
   the register `gs::kSceneMarkerReg`, its value `mrp::kSunMark` and a number. Only while one of the two is on: off, the packets are
   the game's, byte for byte.
2. `sun_look_frame` (src/game/ovl/sun_look.cpp) keeps under that number the camera's axes and eye, the fog's distances, and the sun: the
   level's 16 light sets (`light_block`, laid out as RAC1's) and the hero's moby's two of them (+0x38, +0x39, the way between at +0x3a), through
   `zone_sun` (src/game/ovl/sun_zone.h, on the engine's `level_sun`) and `SunEase`. The sun is the brighter light of a set that comes from
   above. Shadows and rays are as strong as it is bright: none up to 0.4 (a room, a cave), all from 0.8, so an evening such as Oozla's (0.47,
   33 degrees up behind the trees, whose shade covers the whole clearing) keeps a sixth. It stands where the first set has it; where that
   set is dark, where the hero's own have it.
   With 2% of it or less where the hero is (`sun_seen`), as past the doorway of a room, there is none: no maps, no rays, and the level is
   not read again for the frame. `sun_look_step` says so before the world casts. Outside again, both are back the first frame, growing
   by a thirtieth a frame.
3. The core reaches the marker, asks for that number's view (`Rac2GsHooks::look_view`) and draws the shadows. The rays come when the 3D
   is over, after the ambient occlusion.

## The shadows (`src/render/vk/vk_look.cpp`, `VkGsDevice::sun_shadows`)

- What casts of the world: the level's own geometry, seen or not, whatever its distance (the engine's `rac/level/casters.h`, on the device `src/native/world_cast.cpp` gives it): the ground, ties and
  shrubs as the engine's `rac::level` reads them, on a `rac::gpu::Device` over rac2's own Vulkan device, recorded in the same commands. For
  each map only what falls in it (`rac::scene::cull_casters`). Where the game moves a tie, its shadow goes with it.
- What of the world does not cast (`leave_out_light`), of what its texture's alpha cuts out: what glows (a tie's triangles in the one colour
  its class gives, which no light changes: lamps, holograms, signs), what lets the light through (a texture under a quarter solid of what
  shows of it: glass, beams) and marks lying flat (a shrub with no thickness, level everywhere: the emblems over Maktar's floors). Leaves
  and grates cast their shape.
- A map's solid draws read no texture: the solid ranges of each mesh are one (`merge_solid`), whatever their textures, and only the textures
  of what is cut out go to the GPU a second time. The things of one class and detail are one draw with instances, the ground's chunks one each.
- What is left out before drawing a map (`keep_casters`): what the game hides one by one (a tie's or a shrub's own flag, which the
  level's scripts set: groups of Maktar's ties are switched that way, the arena's outer shell among them, all over its floor), what has its shadow all outside the view, what is under four of the map's texels, and
  a tie wider than all the shadows reach (level 5's sky is one, round everything).
- **The mobys** (crates, lamps, machines, characters: Endako has 1267) are drawn, posed and sent by the game only while its view takes them:
  not behind the eye, not past the view's side, not past their own draw distance. The ones it leaves out cast from their class's model
  (`mobys.mrpm`, read by `moby_cast.cpp`) at the place their record says (`moby_adapter.cpp`), up to 400 units from the eye, and so do those partly
  out of the view, whose draws are clipped. A model of more than one joint takes the pose the moby was last drawn with, or the last of its
  class; with none yet it does not cast. The low model stands in past the distance from which the game draws it.
- What casts besides: the frame's own solid draws (depth tested and written), kept as they were recorded, with their buffers. With the
  level casting, `render_frame` sends the mark alone (`mrp::kForgetWorld`) after the world's passes: what was drawn until then is
  forgotten, and the mobys and the lists after the ties are left. Without a level (its assets not found, no memory for it) all of
  the frame's draws cast, as before. The MRP's clip space holds the world (a point's depth is a scale over its distance), so the same vertex shaders run
  as they are and one matrix takes their position to the sun's map (`shaders/mrp_cast.glsl`). A cutout texture casts its shape.
- A point is read back from the depth by the frame's near plane (`mrp::depth_scale`): the MRP's depth is 0.125 / w, and the GS's w is a
  distance over the near plane, 32 1024ths in the games' code, so 32 a unit. The engine's own number (`GsLookView::depth`) is 16 a unit. With
  that every point was twice as far as it is, under its own floor, and in the shadow of the floor's frame (issue 109).
- Three maps of 1024 (Low), 2048 (Medium) or 3072 (High) texels a side. The near one is drawn every frame, the
  middle one every second, the farthest every fourth (`VkLook::turn_of`): one left out is read by the box it was drawn for, up to three
  frames old, so what moves far away has a shadow that follows in steps. All three after a cut; one alone, before its turn, when the view
  has left its box by a twentieth of its side.
- The level is read when the first shadows are drawn, then at each level's start: the log says how long it took (`[sun] level.. casts`).
- `shaders/mrp_sun_shade.frag` multiplies the target by what the sun's absence leaves of each pixel, less where the fog hides it, and
  less where what hides the sun is far above: the whole shade up to 15 units, a quarter of it from 60. The game's colours were made for a
  sun that nothing far away hides; at Endako's start the towers 40 to 120 units off really stand before it. Each point has one distance, that
  of what is nearest the sun: in a tower's light shade a crate adds none of its own.

The game's own shadows under the characters are not drawn while these are (`g_moby_no_shadows`: `moby_pass_end` tells `moby_shadows` there
are none). It is asked anew every frame of what the drawing last did (the engine's `rac::scene::OwnShadows`), so they are back within some frames wherever these
are not: off in the options, a room without a sun, OpenGL.

Known limits:
- A moby out of the view keeps its last pose, even while it moves about. Its chrome parts, a broken thing's pieces (record +0x7c) and what comes
  from other files (the hero, his armour and gadgets) cast only while the game draws them.
- A level's vertices, and the textures of what is cut out, are on the GPU twice while the shadows are on.
- The effects and what is mixed after the marker neither cast nor get a shadow.

## The rays (`VkGsDevice::sun_rays`)

The sky near the sun at half size (`mrp_rays_mask.frag`), pulled away from it (`mrp_rays_blur.frag`), what of it lands on the 3D
(`mrp_rays_split.frag`), added as a screen (`mrp_rays_add.frag`). None when the sun is behind the view.

## Variables and the test

| Variable | |
|---|---|
| `RAC2_SUN_SHADOWS=0..3`, `RAC2_SUN_RAYS=0..3` | The level for this run. Wins over the settings, also with Graphics: Original. |
| `RAC2_SUN_EVERY_MAP=1` | (testing) All three maps every frame. |
| `RAC2_SUN_MOBYS=0..2` | (testing) 0: a moby casts only while the game draws it. 1: the default. 2: all of them from their models, the drawn ones too: the same picture as 1. |
| `RAC2_SUN_STATS=1` | (testing) Every 300 frames with shadows (another number: every so many), what each map drew, of the level and of the game's own draws; and when the sun goes and comes back where the hero is. |

In settings.ini: `dynamic_shadows=0..3`, `sun_rays=0..3`.

`tests/render/run_sun_look.sh <rac-engine checkout> [<folder>]`: a plane, a box above it and a sky on a headless Vulkan device, no game
needed. The shadow and its edges where the sun puts them, the rays round the sun, the same picture with both off with and without the
marker, and with no sun. Then a level made up: it casts what the game's draws of the same things cast (0 pixels apart; with the depth read at
another scale the two part), what is out of the picture
casts too, a shadow follows what moves, and a cut's first frame is whole. Of the things that do not cast, one of each kind, and beside them
a grate that does. What is far casts lightly, and a map's list keeps only what tells.
