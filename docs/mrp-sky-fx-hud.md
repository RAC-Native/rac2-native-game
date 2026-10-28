# The sky, the effects and the 2D drawn by the MRP

Step 3 of docs/mrp-parity.md's order from 2026-10-27: after the world (docs/mrp-world.md), the sky, then the effects back in
world space, then the 2D and the HUD at the window's resolution. Each has its switch; the replica's way stays behind it.

## The sky

`RAC2_MRP_SKY=native` (the default with `RAC2_RENDERER=mrp`; the debug menu's Rendering tab, "Sky: drawn natively by the MRP");
`RAC2_MRP_SKY=replica` (or 0) keeps the EE's triangles. `runtime/mrp/sky_native.{h,cpp}`.

### Where it came from before

The sky has no VU1 program: `sky_render` (L1:0x2f1f70) loops over the shells (L1:0x353150, Aranos its own loop), turns each of the
first 10 by its angles (`sky_shell_rotate` L1:0x353080: the angles advanced by their speeds, then `mat4_rotate_xyz` L1:0x2e3cf8, rows
Rz, then times Ry, then times Rx), and projects every vertex of a shell's visible clusters on the EE with VU0 macro code (L1:0x353a5c:
the shell's rotation times the sky's projection, camera +0x100; the screen's scale and offset, projection +0x190 x 0.25 and +0x1a0),
then writes A+D GIF packets: XYZF2 at 1/16 of a GS pixel with Z 0, ST from the clusters' s t words over 4096 with Q 1, RGBAQ 0x80
grey with the vertex's alpha (an untextured shell: its s t words are its vertices' colours), TEX0 when the texture changes (each sky
texture uploaded into a cache the pass manages, its TEX0 in the first doubleword of its entry). A triangle whose three vertices are
past one side of the clip volume (x, y or z against w, VCLIPW: the far side too) is left out, the rest drawn whole: the GS copes with
what lies past the screen.

### What the native sky does

- **The record** (the game's thread, `render_frame` after `sky_render`, `sky_record`): each shell's matrix as the pass used it -- the
  rotation from the angles the pass left (`sky_angles`, the first 10 shells; the others none), times the sky's projection, which
  is the widened view's while the frame is drawn (docs/widescreen.md) --, the screen's scale and offset, and each sky texture's TEX0
  this frame. It is noted with the packet buffer's range the pass wrote its chain into. Nothing of the game's is written. The last
  shell's rotation is checked once a level against the one the pass left (`sky_matrix`): levels 1, 4, 22 and Aranos, at most 6e-8.
- **The asset**: the level's `sky.mrps`, checked at its first sight against the sky in memory (the shells, the clusters, their
  vertex and triangle counts, every vertex): the same on the four levels (4, 8, 8 and 6 shells; 1,694 .. 4,416 triangles). Its
  textures are made from it (the palette applied); a texture whose decode by the replica this frame is not the asset's is drawn
  with the decode (said once; none seen).
- **The DMA's sink** (`rc_gpu.cpp`, `sky_mark`): the sky's chain met, a mark with the record through the stages (`Stage::kSky`), and
  one where it ends.
- **The GS stage** (`Gs::sky_mark`, `Gs::sink_prim`): the replica reads the sky's GIF data as before -- its register writes, the
  textures' uploads -- but its triangles are not drawn; the state of the first textured one and of the first untextured one is
  kept, and at the end the record's triangles are made from the asset (`sky_primitives`): primitives of type 3 with
  `Primitive::clip`, each vertex the GS pixel times w (XYOFFSET out, not snapped to 1/16) and w in Z's bits.
- **VkGs**: `gs_vert.glsl` (push flag 29) puts such a vertex in clip space as it is, homogeneous: the GPU clips the sky's triangles
  at the widened view's sides and at the camera. Its depth is the GS's Z 0 through the frame's fit (the far plane: what lies past it
  stays behind the sky, as on the GS); untested, drawn first. Its texture is its own (`p.tex`), never a target over its memory
  (level 22's frame copy is drawn where its sky textures are uploaded: its first texture's place had sent every sky texture to the
  target). With AFAIL (the textured shells' TEST: alpha GEQUAL 0x80, the failing pixels RGB only) each triangle's two halves are drawn
  in the GS's order, one triangle after the other: the halves of a whole shell, as a 3D batch draws them, put a cloud band's faded
  edge behind what it covers (level 22's cutscene at vsync 4,200: 13 % of the pixels).

### Kept as the EE has it

- **The choice of triangles**: the same triangles as the EE (the clip-volume test above; the clusters' own test is x and y only,
  which the triangles' covers): a shell past the far plane is left out as on the PS2.
- **The texture, affine on the screen** (Q 1, as the EE's): the shells' s t are laid out for it. Perspective-correct
  (`RAC2_MRP_SKY_PERSPECTIVE=1`, testing) put Barlow's two cloud shells out of register (a doubled edge along each cloud, 1.8 % of the
  pixels at vsync 4,050).

### How it was checked

The scripted run (`tools/test/pad_scripted_run.txt`, `RAC2_VCLOCK=1`, a fresh copy of the saves), the MRP's published picture
(`RAC2_DUMP_PICTURE`) at 16:9 (1920 x 1080) and 32:9 (2560 x 720), `RAC2_MRP_SKY=native` against `replica`: levels 1, 4 and 22 every
150 vsyncs from 3,900 to 4,500, Aranos (level 0, no warp) from 6,150 to 6,900. Every picture the same within 8 of 255 (0.00 % of the
pixels past it): the same triangles, at the same places (the first ones compared, within 0.05 of a GS pixel), the same textures and
blending. What the native sky changes is not seen in these frames: the positions are not snapped to 1/16 of a GS pixel (at 32:9 five
window pixels a GS pixel horizontally), and a triangle past the screen's side or with a vertex behind the camera is clipped by the GPU
instead of wrapping at 16 bits (none behind the camera in these runs).

A segfault at the run's end (vsync ~4,500, exit 139) came once in 9 runs of level 22 at 32:9 with the native sky and once in 4 with
the replica's: not the sky's (another session saw it before this work).
