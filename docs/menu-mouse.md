# The mouse in the menus

The main menu, the pause menu and its pages, Options and our pages in it, the save slots and the Vendor work with the mouse,
and so does the ship's map.
The shared part (pointer, items, capture, cursor, and why) is the engine's [menu-pointer.md](../engine/docs/menu-pointer.md);
this page is R&C2's side: `runtime/recomp/rc_menu_pointer.*` (the game's) and `src/host/menu_mouse.h` (the window's).

| Mouse | Menus | Vendor | The ship's map |
|---|---|---|---|
| over an item | chosen | | |
| left click | Cross on the item | an entry: the strip goes to it; the one in the middle, or Buy: bought; while it asks: yes; Exit: Triangle | a planet: the map goes to it; the one it is on, or Select: Cross; Exit: Triangle; its missions page: Exit, Play Movie, Blast Off |
| right click | Triangle | Triangle | Triangle |
| wheel | Up / Down (the quick select's page: L1 / R1) | Left / Right (the list, how many) | Up / Down |
| held on a volume's bar | the volume | | |

On a page with nothing to choose (a picture, a text to be left) a click anywhere is Cross; on the question before a
save is written over, Yes and No are buttons. In HD this also applies to the save creation and quit dialogs.
Use the arrows or D-pad to change the selection, Enter or Cross to confirm and Escape or Triangle to go back.

## How

- The game's menus are widgets of a page (14 at most, one with the focus). `tools/recomp/fixes.py` (`_menu_pointer`) puts one host
  call at the start of the menu's frame, before any widget's update, in every image; it finds the function, and the updates of
  the widgets whose code is the page's own, by their first words, and stops the translation when one is missing.
- `menu_pointer()` works out where the items of the focused widget are from the widget's state (its record, or the part of the menu
  object it works on, which it finds by the thunk its update calls), gives them to `rac::ui::Menu`, then writes the widget's
  selection, with the menu's own sound, and adds Cross, Triangle, Up... to the pad's new presses (0x138344, and the same
  with the repeats, 0x138334: built again each frame). The widget's update does the rest.
- Our pages (`rc_menu.cpp`) give their rows themselves (`menu_rows`); Classic uses two shoulder targets. Extended rows, volume tracks and each Style tab use `ListLayout` in `rc_menu_list.cpp`. Cards and answers use `CardLayout` in `rc_menu_screen.h`. Button presses and a right click both go through the same Back handler.
- The Vendor is a screen of its own: `vendor_pointer()`, called by its hook before it reads the pad. Its strip slides under the
  pointer: its cells do not follow it, a click sends the strip to them with the pad's own presses.
- The ship's map scrolls its list in the same way, and its entries are as tall as their names: two more hooks in the list's draw
  (`menu_row_in`, `menu_row_out`) note where each one is.
- The host frees the mouse while `menu_pointer_open()` (a menu ran in the last 250 ms) and takes it again when the menu closes, if
  Mouse Look had it or if it was clicked there. Left, right and the wheel are then the pointer's, not their bindings;
  during a rebinding they are the rebinding's. The other mouse buttons keep their bindings.
- PC Controls > **Mouse in Menus** (On; `menu_mouse` in `controls.txt`) turns all of it off: no pointer shows, and the mouse keeps
  its capture and its bindings in the menus, as before.

In Help, the Moves targets follow the text scroll offset. The weapon and gadget guides expose the visible icons around the current selection.

The game moves the cursor in its own grids. Pointer selection uses the same item coordinates as Classic. The [page inventory](native-menus.md) lists the routes and their input owners.

## Testing

`RAC2_SIM_POINTER=<v>:<x>,<y>[l|r|u|d|p|o];...` (or `<v>:@<k>...` / `<v>:#<k>...`, the middle of the page's k-th item / button)
plays a mouse in a headless run (`rac2-boot`): from vsync v the pointer moves to x, y and clicks (l),
right-clicks (r), turns the wheel (u, d), presses (p) or lets go (o). `RAC2_POINTER_LOG=1` prints each page's items and what the
pointer did.

Classic pages use 512 × 416 coordinates at 60 Hz. In HD the lists, grids and wheel share a canvas that
is 540 points tall and 960 points wide at 16:9. The width follows the window aspect. The indexed
form of the script follows the hit boxes automatically at either size.
