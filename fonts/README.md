# Oozla Regular

Oozla is the scalable typeface for RAC2. Select **Options → Display → HD Fonts**
in either menu layout. The default is on. Turn it off to use the disc font.
This setting does not change subtitle visibility or the size of the HUD.

## Editing the face

The quadratic outlines in [oozla.py](oozla.py) produce the 157-character
[TrueType font](Oozla-Regular.ttf). Run `python3 fonts/oozla.py` with fontTools
installed after editing the outlines. Include the updated TTF with the source.
CMake embeds it in both executables. Ordinary builds need neither fontTools
nor an installed system font.

The design uses a cap height of 10 and a lowercase x-height of 7. A vertical
unit is 100 font units. Horizontal units are 91 to account for the original
label spacing. The font includes printable ASCII, accented Latin characters
for the five game languages and symbols. The game's own strings use a
smaller one-byte character set. Some ASCII codes in that set refer to buttons.

## Rendering

[rc_font.cpp](../runtime/recomp/rc_font.cpp) uses the bundled ImGui copy of
stb_truetype to rasterize the trusted TTF into 16×8 cells at display density.
The GS path identifies the three original faces by their ink patterns after
the menu observers have read the original UVs. Each face uses one cap height and baseline. The rasterizer centres letters and
digits on the original advances and constrains only the parts that would
exceed a cell, such as a descender or accent. The game still positions
and colours each letter and controls
subtitle timing. [HD Icons](../icons/README.md) handles controller symbols
independently, including mixed lines of text and icons. Save slots and modal dialogs sample the same label masks on
the CPU. Completed textures are immutable while the GPU consumes them.

The 2D game layers include the title, both menu layouts, HUD counters, help,
prompts and movie or gameplay subtitle packets. Images, logos,
text already encoded into video frames and developer tools retain their own
appearance. The debug path `RAC2_MOVIE_HOST_SHOW=1` bypasses game text.

## Regression checks

Build and run `rac2-menu-tests` for synthetic texture signatures, glyph cells,
the thickness of I against H, descender alignment, icon toggles, changes of
size, texture reuse and bitmap fallback.

For captures follow the [isolated settings profile](../docs/settings.md#repeatable-pad-run)
with 16:9 output, both picture directories set to the same empty directory
and a dump cadence of 100. Start with `RAC2_HD_MENUS=1`, `RAC2_HD_FONTS=1`.
These two variables initialize the headless host.

- Run [the font switch](../tools/test/pad_hd_fonts.txt) for 2,550 frames
  starting captures at 1100. Run `python3 tools/test/check_hd_fonts.py DIRECTORY`.
  It compares unaffected words before, during and after a live switch in
  each layout.
- Run [the subtitle script](../tools/test/pad_hd_subtitles.txt) for 3,800
  frames with `RAC2_MOVIES=1`, `RAC2_TEXT_LANGUAGE=it` and captures from
  2800. Run `python3 tools/test/check_hd_fonts.py DIRECTORY --movie`.
  It checks for one and two lines of subtitles and a dismissed New Game dialog.
- During the Help tour, inspect the ammunition and tip at 2400 and the Moves
  list at 4700. The descenders of g and p extend below the baseline while
  their bowls align with neighbouring lowercase letters.
