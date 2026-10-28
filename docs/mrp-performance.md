# The MRP's performance (step 4 of docs/mrp-parity.md)

The goal: a steady 60 vsyncs a second in the user's window (5120 x 1440, 32:9, a Radeon 890M) on every level, with room to
spare, and Level of Detail as rac1-native has it. Where the time went first: docs/profiler.md, "At 5120 x 1440 with the MRP".
How each cut is checked: the scripted run (`tools/test/pad_scripted_run.txt`, `RAC2_VCLOCK=1`, a fresh copy of the saves:
two runs of the same build give the same pictures, byte for byte), the MRP's published picture (`RAC2_DUMP_PICTURE`) against
the switch that undoes the cut, and `RAC2_PROFILER_DUMP` at 5120 x 1440 (`RAC2_MRP_OUTPUT`, `RAC2_ASPECT=3.5556`, host frames
4,201 .. 4,800; Aranos 6,001 .. 6,500). The machine's own spread between runs is a few vsyncs a second (other builds ran
beside these runs): the drawing thread's busy time is the steadier figure.

## The native mobys' chunks with a texture inside a target, on the GPU

A native moby's chunk whose texture lay inside a target (any target's memory range: a texture uploaded over rows the GPU never
drew counts) was made on the drawing thread (`draw_tie_cpu`: skinned and lit by `moby_native_cpu`, cut into triangles, each
drawn as the replica's at its GS position), 37 .. 46 % of that thread on every level. The world's ties already went to the GPU
in that case unless their texels are a copy of the target's (docs/mrp-world.md); now the native mobys' chunks do the same
(`RAC2_MRP_MOBY_RT_CPU=1`: as before, testing). `RAC2_MRP_STATS`, level 1: 114,533 chunk groups on the CPU every 300 vsyncs ->
2,676 (the copies').

The pictures change, and for the better: the CPU's triangles were the replica's, at the GS's positions, so
- at 32:9 the mobys in the side bands were lost (the GS's 16-bit positions past the screen's sides): level 1 at vsync 4,200, a
  ship and its pilot at the left, a plant and a lamp at the right, only in the new picture;
- at 4:3 (1280 x 960) the differences (0.5 .. 2.7 % of the pixels) are the hero's visor and his hand: the CPU's drew the
  visor opaque and a pale shape at his hand where the GS replica (`RAC2_RENDERER=replica`, the same frame) and the new
  picture show his eyes behind the visor and no shape.

Times (ms a vsync, before -> after; the game's vsyncs a second):

| | level 1 | level 4 | level 22 | Aranos |
|---|---|---|---|---|
| drawing busy | 19.7 -> 15.9 | 24.5 -> 19.1 | 27.8 -> 17.1 | 11.2 -> 6.9 |
| vsyncs a second | 47.3 -> 51.3 | 39.6 -> 40.5 | 34.1 -> 43.4 | 67.0 -> 54.6 |
| GPU | 19.3 -> 17.9 | 21.6 -> 21.8 | 22.8 -> 22.8 | 14.7 -> 15.2 |

The GPU is now the bottleneck on every level (Aranos's vsyncs a second fell with the GPU and the game's thread busier in that run:
the APU's shared power budget, docs/profiler.md).

## The GPU's bilinear filter for the MRP's 3D

`gs_main.glsl` filters bilinearly by reading the four texels itself (`texel_mip` each: the wrap modes, the atlas's level, the
clamp to the image) and mixing them: 4 fetches a fragment, 8 when two mip levels are blended. On level 22 at 5120 x 1440 a
single nearest fetch instead (testing, not kept) took the GPU from 24.7 to 17.1 ms a vsync (the sky 7.0 -> 3.5, the world's
ties 7.6 -> 4.8: `RAC2_GPU_PASSES`). In the MRP's own precision (flag 27, `smooth_mrp`: no GS integer steps, the weights the
fraction itself) that mix is the GPU's filter's: now, for a texture of its own image (not a frame read as a texture, nor a T8
inside one, the image's scale 1), where the four texels lie inside the level -- REPEAT's first texel wrapped first, CLAMP's not
past an edge -- one `textureLod` through the descriptor's sampler, made linear (`texelFetch`, the other reads, ignores it), reads
them; at an edge, a wrap between the four, a REGION mode, the four are read as before. `RAC2_MRP_GPU_BILINEAR=0`: the shader's own
always (testing; flag 30).

The pictures (2560 x 720 at 32:9, against `RAC2_MRP_GPU_BILINEAR=0`; levels 1, 4, 22 every 300 vsyncs from 3,900, Aranos from
6,300): 0.3 .. 1.5 % of the pixels differ, by 1 of 255 (the GPU's weights are 8-bit fractions); a few isolated spots of 2 x 3
pixels by more (at most 14 pixels a picture, 32 of 255): an alpha-tested edge whose alpha lands the other side of the test.

Times (ms a vsync, the shader's own -> the GPU's; the machine loaded, load 10): the GPU 17.9 -> 17.6 (level 1), 24.0 -> 21.0
(level 4), 23.5 -> 22.2 (level 22), 15.7 -> 14.4 (Aranos); `RAC2_GPU_PASSES` on level 22, 24.7 -> 19.5 (the sky 7.0 -> 3.9, the
world's ties 7.6 -> 6.6). The world's ties gain less than the nearest fetch did: most of their texels' fours are not inside one
level (wraps, edges), or their cost is elsewhere (the alpha test's late depth, the blending).

## The 3D read from its own image by the copy onto the shown buffer

The game draws its 3D into a back buffer and copies it onto the shown one with sprites (docs/mrp-frame.md, "The game's copies").
A texture inside a target was always read from the target's copy (`refresh_copy`: the drawn rectangles copied into a second
image first, so that a primitive may read the target it draws into), so every frame the 3D's 5120 x 3545 target was copied
before the sprites read it; then the shown picture was cleared and the region copied onto it. `RAC2_GPU_PASSES` now splits the
work outside an instance: level 1, the 3D's copy 1.44 ms a vsync (two a vsync), the shown picture 1.15 ms.

Now an MRP target read by a primitive drawn into another is read from its own image, made a texture (its layout) until it is
next drawn (`RAC2_MRP_READ_COPY=1`: the copy always, testing); the copy remains for a target that reads itself (the one left on
level 1: 0.70 ms). And the shown picture is not cleared when the MRP's region covers it (`RAC2_MRP_CLEAR_SHOWN=1`: always,
testing): 1.15 -> 0.67 ms. Level 1's GPU, `RAC2_GPU_PASSES`, 17.2 -> 15.7 ms a vsync.

The pictures: the same, byte for byte (2560 x 720 at 32:9, levels 1, 4, 22 every 300 vsyncs from 1,800, the menus and the
loading included, and Aranos at 4:3, 1280 x 960, every 600 from 1,200; both switches against both on).
