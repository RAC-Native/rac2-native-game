# Decisions

## ADR 1: a full static recompiler underneath the hand port

**Context.** rac1-native ported the first game by hand, function by function, and stubbed every unported callee.
The game ran only as far as the ported code reached. Going Commando has about 2,700 functions in the boot ELF
(resident code plus the front end) and 3,500–4,000 in each of the 27 level overlays. Most of the overlay code is
the engine relinked per level. A hand port alone would take years to reach the main menu.

**Decision.** At setup time, a static recompiler translates every function from the user's disc into C++: the
resident code, the front-end overlay, and each level overlay. Hand ports sit on top of that generated code.

* `tools/recomp` (Python) reads the boot ELF and the overlays from the ISO and emits one C++ file per image into
  `build/gen/`. None of the generated code goes into the repository (plan rule 4).
* Function discovery is our own. It starts from the entry point, `jal` targets, and code pointers found in the
  data and vtables. Ghidra's function lists in `work/decomp` only cross-check it.
* Inside a function, branches become `goto`s, and `jr` through a jump table becomes a `switch`. `jal` is a direct
  C++ call. `jalr`, and `jr` to an unknown target, go through the active image's dispatch table (address → host
  function). Each overlay gets its own table. The loaded overlay is identified by a hash of its `.text`, because
  overlays can share an entry address (levels 7 and 26 both start at 0x2a4188).
* A hand-ported function (`src/game/`, `// orig:`, proved by the oracle) replaces the generated function at the
  same address in the dispatch table. It also replaces it at the generated code's direct call sites.
* The hardware sits behind the generated code at a high level: kernel syscalls, SIF RPC to the IOP servers
  (989snd, cdvd, mc, pad), DMA run synchronously, VIF/VU1 (interpreter first), and the GS drawn through Vulkan.
* The game's frame runs on the coroutine (rac1-native ADR 12). EE rounding (chop + FTZ) is set on that thread.

**Consequences.** The whole game runs early, and hand porting becomes something done for readability, speed and
modding, one proved function at a time. It is no longer the only way forward. The cost is correctness:
recompiler bugs are silent. `ee_interpreter` therefore stays as the reference. A test harness runs a generated
function and the interpreter from the same RAM snapshot, and compares their writes and return values, the same
way the hand port is checked.

## ADR 2: Vulkan through MoltenVK, behind an abstract renderer

The renderer is a single Vulkan backend: MoltenVK on macOS, native Vulkan on Linux and Windows. The window and
input come from SDL3. `src/render/renderer.h` is the only interface the rest of the program sees, so a native
Metal backend can be added later without changing anything else.

*Update (the Metal backend):* macOS gains a native Metal renderer (`src/render/metal/`), chosen with
`RAC2_RENDERER=metal`; Vulkan stays the default until the GS draws on Metal too. `src/render/backend.h` picks the
API, the window's flags and the renderer; `create_gpu_gs` (`src/render/gs_factory.cpp`) makes the GPU GS for it,
and on Metal falls back to the software GS for now (until the update below). The shaders keep one source: glslc makes the SPIR-V for
Vulkan, and at build time SPIRV-Cross turns it into MSL (`cmake/msl.cmake`), embedded in the binary and compiled
by the Metal device at start. The plan: the Metal renderer (window, picture, FXAA, overlay, vsync); then VkGs
split into a GS core and a Vulkan device, proved by identical frame dumps; then a Metal device for the core; then
Metal as the default on macOS and MoltenVK dropped from the setup.

*Update (the engine's GS, 2026-12-11):* the replica and the core below are now rac-engine's modules `gs` and `gs_gpu` (rac-engine docs/gs-g6.md, step 3): `runtime/gs/gs_emu` keeps rac2's game parts (the 2D's rules, the substitutes, the effects and skip ranges, the records' primitives, the sky) around `rac::gs::Gs`, `src/render/gs_factory.cpp` gives the core rac2's answers (`rac::gs_gpu::Hooks`), and the devices sit behind the module's `GsDevice`; `src/render/gs/gs_core.cpp` and `runtime/gs/gs_raster.cpp` are gone.

*Update (the GS core):* the GPU GS is two halves. `src/render/gs/gs_core.cpp` holds the GS's semantics (the
frames the GPU holds, the local memory kept in step, each primitive's state, the batches) and no graphics API;
a device (`src/render/gs/gs_device.h`) owns the GPU's objects and turns the core's few calls (make an image,
upload rows, copy regions, read rows back, begin a rendering, draw a batch with its key, present) into its API's
commands. `src/render/vk/vk_gs_device.cpp` is the Vulkan one. The split was checked by running the old and the
new GS side by side in one process on the same primitives (rac2-boot, twelve runs over ten levels at scales 1 to
3, with and without local read and the ties' GPU vertices): the local memory after every read-back was the same
byte for byte.

*Update (the GS on Metal):* `src/render/metal/metal_gs_device.mm` is the core's Metal device, on the Metal renderer's
queue (`RAC2_RENDERER=metal` now draws the GS on the GPU; rac2-boot takes `RAC2_GPU_GS=metal`). It runs the Vulkan
device's shaders as SPIRV-Cross translates them (`--msl-decoration-binding`; the subpass inputs read by framebuffer
fetch), compiled as MoltenVK compiles them: fast math, except the ties' vertex shaders, which declare
SignedZeroInfNanPreserve. Its scaled copies (the frames between scales) are a small shader doing what
`vkCmdBlitImage` with nearest filtering specifies. Checked as the split was, the Vulkan and the Metal GS side by side
in one process (fourteen runs): at scale 1 the local memory after every read-back is the same byte for byte; at
scales 2 and 3 a few pixels differ, all from primitives reading their target (gs_fetch / gs_dst.frag), and none once
each such primitive is a draw of its own. The core keeps a batch's primitives from covering a pixel twice by the GS's
pixel centres; at a higher scale two of them can still meet in a pixel between those centres, and there the Vulkan
device's input attachment reads what was there before the draw, Metal's framebuffer fetch what the earlier primitive
drew (the GS's order).

*Update (Metal the default on macOS):* the Mac draws through Metal: the window, the GS on the GPU, rac2-boot's
`RAC2_GPU_GS=1` (the window's API; `=metal`, `=vulkan` choose). MoltenVK left the setup and the macOS CI: the Vulkan
backend is built on macOS only where MoltenVK's loader is found (cmake's `RAC2_VULKAN`, on by then; off, nothing of
Vulkan is compiled), to compare the two (`RAC2_RENDERER=vulkan`). Linux and Windows draw through Vulkan as before.

*Update (no Vulkan on macOS, the shaders in MSL):* the Mac builds nothing of Vulkan (no option: `RAC2_VULKAN` is off on
Apple), and the Metal backend's shaders are written in Metal's language (`src/render/metal/shaders`: `window.metal`,
`gs.metal`, `tie.metal`), embedded as text (`cmake/metal_shaders.cmake`) and compiled at start, the variants by
preprocessor macros (`FETCH`, `DSTREAD`, `CHECK`). glslc and SPIRV-Cross left the macOS build; the GLSL in
`src/render/vk/shaders` is the Vulkan backend's alone, and the two sets are kept in step by hand. The arithmetic is
the translation's: fast math for the GS's pixels; the ties' vertex shader without, its products and sums in `optnone`
functions (as SPIRV-Cross wrote them for `precise`). Checked against the translated shaders, both Metal devices side by
side in one process (fourteen runs, ten levels, scales 1 to 3, local read and the ties on the GPU): the local memory
after every read-back the same byte for byte (2,792 comparisons); `RAC2_MRP_TIE_VERIFY=1`: 168 million vertices, 0
different.

*Update (Direct3D 12 on Windows):* `src/render/d3d12/` draws the window and gives the GS core rac-engine's `rac::gpu::Device` on
Direct3D 12, beside Vulkan in the same program and off by default ([d3d12.md](d3d12.md)). rac1's and rac3's way, a layer under
`rac::vk`, does not fit: rac2 has its own Vulkan device. The shaders are made from the Vulkan ones when the game builds.

## ADR 3: macOS arm64 is the first target

The macOS arm64 build differs from rac1-native's x86-64 Linux build in these places:

* The coroutine switch is written in AArch64 assembly (it saves x19–x30, d8–d15 and FPCR).
* EE rounding uses FPCR: round toward zero, plus the FZ bit (24) for flush-to-zero.
* The SSE code in the VU fast path builds through sse2neon.
* The build uses `-ffp-contract=off`, because clang on AArch64 fuses multiply-add by default and the EE does not.
