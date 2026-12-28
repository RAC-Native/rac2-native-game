# The MRP's ambient occlusion (MXAO)

Options > Graphics (Graphics: Enhanced, docs/graphics.md) > **Ambient Occlusion**: Off, **MXAO** (the preset High's),
**MXAO 1/2** (Medium's), **HBAO** (the engine's, below: chosen on 23/12 from the pictures of the four, beside MXAO); **AO Intensity** 25 .. 125 % (75 % by default). With Graphics: Original none is drawn, whatever the
rows hold. Only on the MRP's frame (`RAC2_RENDERER=mrp`), on Vulkan. Metal's device keeps `GsDevice::ambient_occlusion`'s
default and draws none.

The occlusion is rac1-native's MXAO, the lighter version without a stored level 0, written for that game from the published idea
of MXAO. Its shader bodies now live in the shared engine (`rac/look/glsl.h` `kMxaoCommon`, `kMxaoPyrBody`, `kMxaoBody`, written to
`<build>/rac_look_glsl/rac_look/*.glsl` by `rac_engine_look_glsl`) and are included here, not copied. What differs from rac1 --
where the depth and the view come from -- is given through the engine's hooks (`RAC_LOOK_*`, rac-engine docs/graphics.md G1b) in
`shaders/mrp_look_hooks.glsl`. The pictures were byte for byte those of the copy before (levels 1, 4, 22, both MXAO modes).

## The passes (`src/render/vk/vk_gs_device.cpp` `ambient_occlusion`, `shaders/mrp_ao*.glsl`, `mrp_mxao*.frag`)

Over the 3D target's region (its width, and the 3D's rows at its scale), from its depth:

1. **The pyramid's level 1** (`mrp_mxao_pyr.frag`, RGBA16F at half the occlusion's size). Each texel holds the average of the
   four level-0 normals and distances under it. A level-0 normal is the face's normal from the depth: per axis, the
   neighbour with the smaller step. Levels 2 to 4 are made by linear blits.
2. **The occlusion** (`mrp_mxao.frag`, R8 at the region's size; MXAO 1/2: RG16F at half of it, the occlusion and the pixel's
   distance beside it, for the blur).
   - The face's normal is smoothed by 8 taps of the pyramid's coarser levels.
   - Then 4 to 12 taps are taken on a Vogel disc. Each tap occludes by the cosine of its direction to the smooth normal, past a
     bias of 30 % (65 % on a surface seen edge-on), and fades out to the reach.
   - The reach is 2.5 units, up to twice that 120 units away, and at most 12 % of the view's height.
3. **The blur** (`mrp_ao_blur.frag`), separable over 9 taps, weighted by the change in distance so it leaves no halo over a
   silhouette.
   - MXAO: the first pass reads the occlusion into a copy, the second multiplies the target's colour (its alpha kept) through the
     pipeline's blend. Each tap reads the target's depth for its distance.
   - MXAO 1/2: both passes at the occlusion's size, a texel a step both ways, the distances the occlusion's own (its g: no read of
     the target's depth); then **the upsample** multiplies the target's colour: the four nearest texels (two gathers), weighted
     bilinearly and by their distance's change from the target pixel's. Before (`RAC2_AO_BLUR_FULL=1`) the upsample was the first
     pass's, and both passes ran at the region's size, each reading the depth 9 times a pixel: 1.3 of its 2.4 ms at 5120 x 1440.

## The view

- **Distance.** The MRP's 3D depth is `kMrpDepth * Q`, with Q the GS's 1 / w (`gs_core.cpp`, `mrp_gs.vert`, `tie_main.glsl`).
  The distance along the view's axis is therefore `kMrpDepth / depth`.
  - That w runs in sixteenths of the world's units. This was measured: Ratchet came out about 90 of them away, where his size on
    the screen gives about 5.6 units. The games' code says 32 a unit, not 16 (the near plane, docs/mrp-sun.md): the reach below is then half
    as long in the world. The picture was judged as it is, and stays.
  - So the passes take `kMrpDepth / 16` (`GsAo::depth`), and rac1-native's reach and distances hold as they are.
- **Rays.** A point is `ray(uv) * t`, where the ray is ((x - cx) / fx, (y - cy) / fy, 1) in the target's pixels.
  - **Centre:** the 3D's XYOFFSET.
  - **Scales:** the view's tangents at the picture's half width (256 GS pixels) and at half the 3D's rows (208 of the 416 the game
    draws its 3D on).
  - **Tangents:** the camera's +0xb0 / +0xb4 as the frame is drawn, that is the widened copy's (`rc_game.cpp` `wide_view_out`,
    published in `runtime/mrp/mrp_view.h`).

## When it is applied (`gs_core.cpp` `mrp_ao`)

A target's 3D marks it due. It is applied before the first primitive drawn into it that is not the 3D's. The EE's 3D tested
against its depth (the water, the effects) still counts as the 3D's. It is also applied before the target is read (the game's
copies of it: the display's copy, its own reads) and before it is shown.

It is applied **once a vsync**. On level 4 the game reads its 3D target twice a frame and draws more of its 3D in between: the
second application darkened the occlusion twice, and the pass cost double.

## Its images, a set per size

The passes' images (the pyramid, the occlusion, the blur's copy) are kept a set per size, up to four
(`vk_gs_device.cpp` `ao_imgs_`). More than one target takes the occlusion each vsync: on Aranos's opening, the ship's monitor
that shows Fizzwidget is a 3D target of its own, 256 pixels wide, beside the game's 3D. With a single set, remade at every
change of size, each vsync waited for the GPU twice and freed images the slot being recorded still drew with. At 5120 x 1440
with MXAO 1/2 that was a GPUVM write fault and the device lost (`vkQueueSubmit` -4, the kernel's ring reset): the game froze
as the monitor came into view. A set put out of use is freed `kGsSlots + 1` slot starts later, once no slot can still draw
with it.

## Its cost

Measured on level 4 with the scripted pad, 5120 x 1440 (32:9), host frames 4,201 .. 4,800, Radeon 890M, GPU ms a host frame
against Off:

| Mode | MRP here | rac1-native (Kerwan, the same machine) |
|---|---|---|
| MXAO | about 5.3 ms | 4.8 ms |
| MXAO 1/2 | about 2.3 ms | 2.4 ms |

The blur at the occlusion's size (2026-11-10, `RAC2_GPU_PASSES`, which splits the passes; level 22, vsyncs 4,201 .. 5,400, the two
blurs by turns in one run, `RAC2_AO_BLUR_FULL=2`, ms an application): the blur and the upsample 1.34 -> 0.90 (across 0.57 -> 0.15,
down 0.78 -> 0.16, the upsample onto the target 0.59); the pyramid 0.36 and the occlusion 0.82 as they were.

The pictures: the blur's reach down is now 4 of the occlusion's rows (8 of the target's) as across, not 4 of the target's; the
weights from the occlusion's distances at its texels, not the target's depth at each tap. See docs/mrp-performance.md, "The GPU's
frame at 5120 x 1440", for the differences measured.

## The other modes (`RAC2_AO=3..6`, testing)

The engine's SSAO, SSAO+, HBAO and GTAO (`kAoBody`, `rac/look/params.h` for their reach, strength and bias), in
`shaders/mrp_ao_modes.frag` with this game's hooks (the view-space point from the ray and its distance, the depth compared as a
distance). They draw the occlusion at the region's size, then MXAO's blur at full size. Of the four only HBAO is in the menu (its
setting 3, the GS core's mode 5: `Settings::ao_applied`); SSAO, SSAO+ and GTAO only through `RAC2_AO`.

## The mobys' share (`RAC2_AO_MOBY=<percent>`, testing)

Screen-space occlusion reads a character's own arms and body, overlapping, as creases. As in rac1 (`RAC1_AO_MOBY`, 40 there), a
moby's pixels can keep only a share of it, the world's pixels around them all of it (the contact shadow on the ground stays).
With `RAC2_AO_MOBY` below 100 the MRP's depth is made D32 + S8 (the device's `caps().ao_marks`), every moby's solid draw in the MRP's
3D (`kGsPipeMoby`, engine `gs_core.cpp`: its records and its VU1 programs, those that test and write the depth -- not its effects)
writes stencil bit 0 where it passes the depth test, and the blur's pass onto the target (`moby_share`) keeps `uBlur.z` of the
occlusion where the bit is set. The stencil is cleared right after the occlusion (`ao_marks_clear`): the game clears its depth by
drawing (the EE's Z clears), which leaves the stencil as it was, and the first try's marks spread over the whole picture. Unset or 100: the depth stays
D32, nothing is marked and nothing changes.

## Testing

| Variable | Effect |
|---|---|
| `RAC2_AO=<0..6>` | The mode for this run. Wins over the setting. 3 to 6: SSAO, SSAO+, HBAO, GTAO (not in the menu). |
| `RAC2_AO_MOBY=<percent>` | The share of the occlusion a moby's pixels keep (100, all, by default). Below 100 the depth gets a stencil. |
| `RAC2_AO_INTENSITY=<percent>` | The intensity for this run. Wins over the setting. |
| `RAC2_AO_SHOW=1` | Writes the occlusion itself over the target, in grey. |
| `RAC2_AO_RADIUS=<hundredths of a unit>` | Sets the reach. |
| `RAC2_AO_BLUR_FULL=1` | MXAO 1/2's blur at the region's size, as before; `2` the two by turns, a vsync each (to time them in one run). |

## Not done

- **Mobys:** their share is 100 % until its pictures are approved (`RAC2_AO_MOBY`).
- **Bounce:** the optional bounce (`GsAo::bounce`) is off, as in rac1-native.
- **The blur from the engine:** `mrp_ao_blur.frag` is still this game's own (MXAO 1/2's blur at the occlusion's size and its
  upsample are not in the engine's `kAoBlurBody`).
