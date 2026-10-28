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
