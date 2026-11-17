# Options > Display and Options > Graphics

Two pages of the game's own pause menu, after Camera in the Options list (`runtime/recomp/rc_menu.*`: the entries, the pages
as copies of the Camera page, 4 rows shown at a time; `src/host/graphics_menu.*`: the rows), as rac1-native's two pages
(its `src/game/enhance/graphics.cpp`, docs/settings.md "Graphics"). `rac2-boot` shows them with `RAC2_GRAPHICS_PAGE=1`, on
settings of the run's own.

## Display

The window and the picture, the original's picture whatever they hold: Display, Monitor, Window Size, V-Sync, Frame Rate Cap,
Render Resolution, Aspect Ratio, Fit to Screen, Field of View, Anti-aliasing, HUD, Texture Detail, Level of Detail, Vibration.

No Renderer row (since 2026-11-12, for 0.1.0): players draw with the MRP's renderer. The GS replica is ours: the debug tools'
Rendering tab (R3; at the next start) or `RAC2_RENDERER=replica`. A settings.ini written when the row was there, with
`renderer=replica`, starts on the MRP's and is written back as `renderer=mrp`.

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
