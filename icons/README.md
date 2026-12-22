# PlayStation Remastered

The 17 [SVGs](playstation) are self-contained. Their lettering is drawn
with paths. The controls include separate stick motion and stick clicks,
axis hints, Start and Select. Other games can use the SVGs without the
RAC2 character map. Only RAC2 uses them here.

## Build and edit

CMake embeds the checked-in strip in both hosts. Normal builds require
no added dependencies or runtime asset files. After changing the SVGs
run `python3 icons/pack.py` with CairoSVG and cairocffi installed. Commit
the resulting playstation.abgr as well. Use `python3 icons/pack.py --check`
to compare it with a local render (generated with CairoSVG 2.9.1).

The file contains consecutive row-major images, four bytes per pixel
(A, B, G, R), with GS alpha 0..128. At 8× the game cell size, each image
is 128 pixels tall. Widths are 128, 192 or 352 pixels. The packer and
[rc_icons.cpp](../runtime/recomp/rc_icons.cpp) list them in ID order.
CMake converts the bytes to numeric 0xAABBGGRR words.

## Runtime

The GS renderer retains each game's original glyph placement. Its three
recognized font sheets use the same button UVs. Extra menu symbols occupy
unused cells, leaving the oe ligature untouched. Memory card prompts and
dialogs use the same area filter. The HD menus also show the PS2 command
beside its configured binding. Host input labels and mappings are unchanged.
Literal words in game scripts and symbols baked into images remain intact.

HD Icons is enabled by default. Change it in Options → Display, or set
`RAC2_HD_ICONS=0` for rac2-boot. With a 16:9 isolated test profile and
the graphics page enabled, replay [pad_hd_icons.txt](../tools/test/pad_hd_icons.txt)
for 2550 frames, capturing every 100 from 1100. Run
`python3 tools/test/check_hd_icons.py DIRECTORY` on those pictures.
Repeat with `RAC2_HD_FONTS=0`. The two runs exercise both menu layouts
and all four combinations of fonts and icons.
