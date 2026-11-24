# Options > Display and Options > Graphics

Two pages of the game's own pause menu, after Camera in the Options list (`runtime/recomp/rc_menu.*`: the entries, the pages
as copies of the Camera page, 4 rows shown at a time; `src/host/graphics_menu.*`: the rows), as rac1-native's two pages
(its `src/game/enhance/graphics.cpp`, docs/settings.md "Graphics"). `rac2-boot` shows them with `RAC2_GRAPHICS_PAGE=1`, on
settings of the run's own.

## Display

The window and the picture, the original's picture whatever they hold: Display, Monitor, Window Size, V-Sync, Frame Rate Cap,
Render Resolution, Aspect Ratio, Fit to Screen, Field of View, Anti-aliasing, HUD, Texture Detail, Level of Detail, Vibration,
GPU.

No Renderer row (since 2026-11-12, for 0.1.0): players draw with the MRP's renderer. The GS replica is ours: the debug tools'
Rendering tab (R3; at the next start) or `RAC2_RENDERER=replica`. A settings.ini written when the row was there, with
`renderer=replica`, starts on the MRP's and is written back as `renderer=mrp`.

## GPU

The graphics card the game draws on (rac1-native's GPU row, its merge `ae3c0f0b`; `src/render/gpu_select.h`,
`VulkanRenderer::pick_device`).

- **Automatic** (the default): the best device that can run the renderer (Vulkan 1.3, the swapchain, a queue that draws and
  shows the window): a discrete GPU before an integrated one before anything else (llvmpipe).
- The other values are the devices that can run the renderer, under short names ("Radeon 890M", "RTX 4070 Ti", "llvmpipe":
  `gpu_short_name`, general rules, no table of models). Two cards of one name: "... 1", "... 2".
- **From the next start**: the device is chosen when the renderer starts. A value other than the one the game started with
  shows the row as "GPU (next start)", and the Display entry's help in the Options list (what is read when the page is left)
  says "The GPU changes at the next start." No restart from the menu.
- In settings.ini: `gpu_name=<the driver's full name>` and `gpu_uuid=<VkPhysicalDeviceIDProperties::deviceUUID>`, both
  missing for Automatic. At the start the UUID is matched first (it tells two identical cards apart and stays when an eGPU
  comes back at another bus address), then the name.
- A saved device that is not there (an eGPU unplugged, a driver gone) or cannot run the renderer: the game starts on
  Automatic's device, the row shows the saved one as "<name> (missing)", and the file keeps it until another value is
  chosen. When the chosen device's `vkCreateDevice` fails, the game retries on Automatic's.
- **`RAC2_GPU=<part of a name, or a UUID>`** forces a device for one run (any case: `RAC2_GPU=llvmpipe`, `RAC2_GPU=890m`,
  `RAC2_GPU=4070`); `RAC2_GPU=auto` forces Automatic. It wins over the row and is not saved. `rac2-boot` (headless, the
  tests) takes it too: the first device with Vulkan 1.3 whose name or UUID holds it.
- The log says what was chosen and why:

```
[gpu] Vulkan devices: 0 NVIDIA GeForce RTX 4070 Ti (discrete, 6834b74f-...) [chosen]; 1 AMD Radeon 890M (RADV STRIX1) (integrated, 00000000-c500-...); 2 llvmpipe (LLVM 21.1.8, 256 bits) (cpu, 6d657361-...)
[gpu] Automatic (the best device that can run the renderer: discrete before integrated): NVIDIA GeForce RTX 4070 Ti
[gpu] RAC2_GPU=890m: AMD Radeon 890M (RADV STRIX1)
[gpu] the GPU row's 'Imaginary GPU 9000': not found (not connected), Automatic instead: NVIDIA GeForce RTX 4070 Ti
[gpu] rac2-boot: RAC2_GPU=890m: AMD Radeon 890M (RADV STRIX1)
```

## Graphics

- **Graphics: Original** (the default) is the original's picture whatever the rows under it hold: they are hidden and kept,
  not reset. **Enhanced** applies them. Every addition goes through it (`Settings::graphics`, the `*_applied` values: today
  `ao_applied`), the way rac1-native's `additions_apply` gates them.
- **Preset**: Low, Medium, High set the rows at once (`Settings::kPresets`); Custom is shown when the rows match none.
  Stepped from Custom it goes to Medium's neighbours.
- Only left and right change a row: cross changes nothing (a cross pressed to enter a page flipped Graphics to Enhanced
  unseen). `RAC2_MENU_CROSS_STEPS=1` brings back cross as a step forward.

| Row | Low | Medium | High |
|---|---|---|---|
| Ambient Occlusion (docs/mrp-ao.md) | Off | MXAO 1/2 | MXAO |
| AO Intensity | 75 % | 75 % | 75 % |

- The rows: Ambient Occlusion, AO Intensity. rac1-native's other additions (its lighting, sun shadows, sun rays, surface
  detail, grass, ambient particles, water reflections) come here as they are ported.

In settings.ini: `graphics=0|1`, the rows' own keys. A file from before the switch: Enhanced when its ambient occlusion was
on, else Original with the rows at High.

## The menu's rows past a page's

The Camera page's widget draws 4 rows. A page with fewer rows (Graphics when Original: its switch only) has the rest drawn
empty: each row's draw call (`fixes.py` `_options_menu`, the 4th call after the row's text id) is hooked
(`rc::menu_row`, the 16:9 row's `rc::menu_wide_row`), and the text emptied when the row is past the page's.
