# The MRP's ambient occlusion (MXAO)

Options > Graphics (Graphics: Enhanced, docs/graphics.md) > **Ambient Occlusion**: Off, **MXAO** (the preset High's),
**MXAO 1/2** (Medium's); **AO Intensity** 25 .. 125 % (75 % by default). With Graphics: Original none is drawn, whatever the
rows hold. Only on the MRP's frame (`RAC2_RENDERER=mrp`), on Vulkan. Metal's device keeps `GsDevice::ambient_occlusion`'s
default and draws none.

The occlusion is rac1-native's MXAO (its `src/game/render/mrp_lighting.cpp` and `tools/gen_vk_shaders.py`, branch
`feature/ao-mxao`, the lighter version without a stored level 0). That code was written for that game from the published
idea of MXAO. Its shaders are taken as they are, and what differs here is where the depth and the view come from.

## The passes (`src/render/vk/vk_gs_device.cpp` `ambient_occlusion`, `shaders/mrp_ao*.glsl`, `mrp_mxao*.frag`)

Over the 3D target's region (its width, and the 3D's rows at its scale), from its depth:

1. **The pyramid's level 1** (`mrp_mxao_pyr.frag`, RGBA16F at half the occlusion's size). Each texel holds the average of the
   four level-0 normals and distances under it. A level-0 normal is the face's normal from the depth: per axis, the
   neighbour with the smaller step. Levels 2 to 4 are made by linear blits.
2. **The occlusion** (`mrp_mxao.frag`, R8, at the region's size or half of it).
   - The face's normal is smoothed by 8 taps of the pyramid's coarser levels.
   - Then 4 to 12 taps are taken on a Vogel disc. Each tap occludes by the cosine of its direction to the smooth normal, past a
     bias of 30 % (65 % on a surface seen edge-on), and fades out to the reach.
   - The reach is 2.5 units, up to twice that 120 units away, and at most 12 % of the view's height.
3. **The blur** (`mrp_ao_blur.frag`), separable over 9 taps, weighted by the change in distance so it leaves no halo over a
   silhouette.
   - The first pass reads the occlusion at its own size into a copy at the region's size. For MXAO 1/2 this is the upsample.
   - The second pass multiplies the target's colour (its alpha kept) through the pipeline's blend.

## The view

- **Distance.** The MRP's 3D depth is `kMrpDepth * Q`, with Q the GS's 1 / w (`gs_core.cpp`, `mrp_gs.vert`, `tie_main.glsl`).
  The distance along the view's axis is therefore `kMrpDepth / depth`.
  - That w runs in sixteenths of the world's units. This was measured: Ratchet came out about 90 of them away, where his size on
    the screen gives about 5.6 units.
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

## Testing

| Variable | Effect |
|---|---|
| `RAC2_AO=<0..2>` | The mode for this run. Wins over the setting. |
| `RAC2_AO_INTENSITY=<percent>` | The intensity for this run. Wins over the setting. |
| `RAC2_AO_SHOW=1` | Writes the occlusion itself over the target, in grey. |
| `RAC2_AO_RADIUS=<hundredths of a unit>` | Sets the reach. |

## Not done

- **Mobys:** the mobys' gentler share. rac1-native marks their pixels in the stencil; the MRP's depth here has no stencil.
- **Bounce:** the optional bounce (`GsAo::bounce`) is off, as in rac1-native.
- **The other modes:** rac1-native's SSAO, SSAO+, HBAO and GTAO.
