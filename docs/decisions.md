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
and on Metal falls back to the software GS for now. The shaders keep one source: glslc makes the SPIR-V for
Vulkan, and at build time SPIRV-Cross turns it into MSL (`cmake/msl.cmake`), embedded in the binary and compiled
by the Metal device at start. The plan: the Metal renderer (window, picture, FXAA, overlay, vsync); then VkGs
split into a GS core and a Vulkan device, proved by identical frame dumps; then a Metal device for the core; then
Metal as the default on macOS and MoltenVK dropped from the setup.

*Update (the GS core):* the GPU GS is two halves. `src/render/gs/gs_core.cpp` holds the GS's semantics (the
frames the GPU holds, the local memory kept in step, each primitive's state, the batches) and no graphics API;
a device (`src/render/gs/gs_device.h`) owns the GPU's objects and turns the core's few calls (make an image,
upload rows, copy regions, read rows back, begin a rendering, draw a batch with its key, present) into its API's
commands. `src/render/vk/vk_gs_device.cpp` is the Vulkan one. The split was checked by running the old and the
new GS side by side in one process on the same primitives (rac2-boot, twelve runs over ten levels at scales 1 to
3, with and without local read and the ties' GPU vertices): the local memory after every read-back was the same
byte for byte.

## ADR 3: macOS arm64 is the first target

The macOS arm64 build differs from rac1-native's x86-64 Linux build in these places:

* The coroutine switch is written in AArch64 assembly (it saves x19–x30, d8–d15 and FPCR).
* EE rounding uses FPCR: round toward zero, plus the FZ bit (24) for flush-to-zero.
* The SSE code in the VU fast path builds through sse2neon.
* The build uses `-ffp-contract=off`, because clang on AArch64 fuses multiply-add by default and the EE does not.
