"""Check isolated rac2-boot menu scripts. See docs/settings.md."""

import argparse
from pathlib import Path
import re


def read_rgb(pictures, name, frame):
    with (pictures / f"{name}_{frame}.ppm").open("rb") as stream:
        if stream.readline().strip() != b"P6":
            raise ValueError(f"Expected RGB image at {frame}")
        w, h = map(int, stream.readline().split())
        if stream.readline().strip() != b"255":
            raise ValueError(f"Expected 8-bit channels at {frame}")
        data = stream.read()
        if len(data) != 3 * w * h:
            raise ValueError(f"Truncated {name} at {frame}")
        return w, h, data


def ground_brightness(pictures, frame):
    # The opening script stands still on Oozla. If the menu consumes
    # pending terrain packets, the patch at Ratchet's feet goes black.
    w, h, data = read_rgb(pictures, "picture", frame)
    x0, x1 = 45 * w // 100, 55 * w // 100
    return sum(sum(data[3 * (y * w + x0):3 * (y * w + x1)])
               for y in range(79 * h // 100, 93 * h // 100))


def check_background(pictures, frame):
    """Both dumps must be at display size. Check the unobstructed side margins."""
    # In the slots script, 4000 is the live Options menu, right before Save.
    # Comparing to that page catches both wrong dimming and a stale scene.
    w, h, source = read_rgb(pictures, "picture", 4000)
    mw, mh, menu = read_rgb(pictures, "menu", frame)
    if (mw, mh) != (w, h):
        raise ValueError("Set the menu and renderer to the same output size")
    span = 3 * max(1, w // 32)
    for y in range(h):
        for start in (y * w * 3, (y + 1) * w * 3 - span):
            if source[start:start+span] != menu[start:start+span]:
                raise ValueError(f"Pause background differs from the renderer at frame {frame}, row {y}")


def check(log, pictures, slots=False, lock_on=False, inventory=False, opening=False, desktop=False, guides=False, load=False):
    # The game's strings are bytes in its font. Compare the same labels on
    # either side of an action, without depending on the selected language.
    states = {}
    notices = {}
    widgets = {}
    frame = 0
    for line in log.read_bytes().split(b"\n"):
        event = re.match(rb"\[pad\] vsync (\d+): buttons", line)
        if event:
            frame = int(event[1])
        if line.startswith(b"[card] busy "):
            notices[frame] = line[12:].strip()
        widget = re.match(rb"\[pointer\] vsync (\d+) page .* kind (-?\d+) part ", line)
        if widget:
            widgets[int(widget[1])] = int(widget[2])
        menu = re.match(rb"\[menu\] (.*?) / (.*?) #(-?\d+) (.*)", line)
        if menu:
            states[frame] = (menu[2], int(menu[3]), menu[4].strip())

    def at(t):
        changes = [f for f in states if f <= t]
        if not changes:
            raise ValueError(f"No menu trace by frame {t}. Check RAC2_POINTER_LOG.")
        return states[max(changes)]

    def require(ok, message):
        if not ok:
            raise ValueError(message)

    if opening:
        require(pictures, "Opening check requires --pictures")
        pause, weapons = at(3620), at(3650)
        require(pause[0] != weapons[0] and at(3730) == pause, "Expected Pause, Weapons, Pause")
        # Both pages are ordinary game widgets. The reference run emits
        # no new GS picture on two entry ticks and one resume tick.
        # Require a continuous sequence throughout the open menu.
        for t in range(3596, 3771):
            require(not (pictures / f"menu_{t}.ppm").exists(), f"Unexpected replacement frame at {t}")
            if t not in (3604, 3605, 3753):
                require((pictures / f"picture_{t}.ppm").is_file(), f"Missing GS frame {t}")
        require(ground_brightness(pictures, 3606) > ground_brightness(pictures, 3600) // 3,
                "Terrain disappeared on entry")
        pages = [read_rgb(pictures, "picture", t)[2] for t in (3620, 3660, 3730, 3760)]
        require(all(a != b for a, b in zip(pages, pages[1:])), "Missing transition during pause")
        print("Opening, the game's pause page, frozen scene, page transitions and resume checks passed")
        return

    if inventory:
        samples = (3800, 4000, 4200, 4700, 5000, 5400, 5700, 6100, 6300,
                   6700, 6900, 7600, 7800, 8300, 8400, 9000, 9700, 9900)
        pause = at(3700)[0]
        for t, index in ((4400, 0), (5200, 1), (5800, 2), (6400, 3), (8000, 4), (9300, 6)):
            require(at(t)[:2] == (pause, index), f"Back lost the pause row at {t}")
        for t in (3800, 4700, 5400, 6100, 6700, 8300, 9700):
            require(at(t)[0] != pause, f"Still on pause at {t}")
        require(at(3800) != at(4000) and at(4000) != at(4200), "Weapon selection did not move")
        require(at(5400) != at(5700), "Quick Select source did not move")
        # Screens without a list cursor publish a signed index of -1.
        for t in (6900, 8400, 9000, 9700, 9900):
            require(at(t)[0].startswith(b"widget-"), f"Missing game widget at {t}")
        require(at(9700)[0] != at(9900)[0] and at(9700) == at(10000), "Map and mission transition failed")
        require(at(7800)[:2] == (at(6700)[0], 1), "Help Log did not restore its parent selection")
        require(frame >= 10000, "Map test did not finish")
        if pictures:
            for t in samples:
                require(not (pictures / f"menu_{t}.ppm").exists(), f"A full picture replaced a game page at {t}")
                read_rgb(pictures, "picture", t)
            require(not (pictures / "menu_9500.ppm").exists(), "Menu did not close on Start")
        print("Inventory, Help Log, extras, map and mission checks passed")
        return

    if desktop:
        row, question = at(730), at(810)
        require(row[1] == 3 and question[:2] == row[:2] and row != question, "Exit did not ask for confirmation")
        require(at(870) == row and at(930) == question, "Cancel did not restore the title row or reset the choice")
        require(at(1000) != question, "Right did not change the answer")
        chosen = re.findall(rb"vsync (\d+): Exit to Desktop chosen", log.read_bytes())
        require(len(chosen) == 1 and 1050 <= int(chosen[0]) <= 1056, "Exit without a fresh confirmation")
        print("Desktop exit, cancellation and confirmation checks passed")
        return

    if lock_on:
        # The last binding precedes Reset. Removing Lock-On in Modern
        # must neither hide Previous Weapon nor leave a blank row.
        classic, modern = at(1500), at(2600)
        require(classic[0] == modern[0] and classic[1] == 18 and modern[1] == 17, "Unexpected binding counts")
        require(b"L2 + R2" in classic[2] and b"L2 + R2" not in modern[2], "Wrong Lock-On visibility")
        require(at(1400)[1] == 19 and at(2450)[1] == 18, "Reset index did not follow the binding count")
        print("Original and Modern Lock-On visibility checks passed")
        return

    if guides:
        # pad_hd_help with the test profile's equipment unlocked.
        parent = at(3900)[0]
        for t, index in ((4400, 2), (4900, 3), (5400, 4), (5900, 5)):
            require(at(t)[:2] == (parent, index), f"Back lost the Help row at {t}")
        for t, u in ((4700, 4800), (5200, 5300), (5700, 5800)):
            require(at(t)[0].startswith(b"widget-") and at(t)[0] == at(u)[0] and at(t)[1] != at(u)[1],
                    f"Missing illustrated page or selection change at {t}. Use RAC2_DEVTOOLS_SCRIPT=3400:unlock")
            if pictures:
                def preview(frame):
                    w, h, rgb = read_rgb(pictures, "picture", frame)
                    x0, x1 = w // 2, w // 2 + h // 2
                    return b"".join(rgb[3*(w*y+x0):3*(w*y+x1)] for y in range(h//6, h*2//5))
                a, b = preview(t), preview(u)
                require(sum(abs(x-y) > 16 for x, y in zip(a, b)) > len(a) // 20,
                        f"Preview did not change between {t} and {u}")
        print("Illustrated Moves, Weapons, Gadgets and Help return checks passed")
        return

    if load:
        require(any(3160 <= t < 3200 and value for t, value in notices.items()), "Load notice missing")
        require(b"[rc] overlay level01" in log.read_bytes(), "Load did not reach the saved level")
        if pictures:
            read_rgb(pictures, "menu", 3200)
        print("Load notice and return to the saved level passed")
        return

    if slots:
        require(any(5040 <= t < 5100 and value for t, value in notices.items()), "Save notice missing")
        # Save, modal overwrite, Save again, Load. Check that the actual
        # widget changes and that the card still has the same summary.
        for t, kind in ((4800, 2), (5500, 5), (5800, 2), (6700, 3)):
            seen = max((f for f in widgets if f <= t), default=None)
            require(widgets.get(seen) == kind, f"Unexpected slot widget at {t}")
        empty, saved = at(4800), at(5300)
        require(empty[:2] == saved[:2] and empty != saved, "Save did not populate slot 1")
        require(at(5800) == saved, "Cancel did not return to slot 1")
        require(at(6700)[1:] == saved[1:], "Load did not show the saved data")
        require(at(6900)[1:] == (1, empty[2]), "Second slot should still be empty")
        require(at(7100)[:2] == (at(4000)[0], 1), "Back did not return to Load")
        if pictures:
            for t in (4300, 4800, 5050, 5300, 5500, 5600, 5800, 6700, 6900):
                require((pictures / f"menu_{t}.ppm").is_file(), f"Missing HD picture at {t}")
            # Back in the pause's Options: a list in the game's own panel, no HD picture over it.
            require((pictures / "picture_7100.ppm").is_file() and not (pictures / "menu_7100.ppm").exists(),
                    "The pause's Options should be in the game's panel at 7100")
            def answers(t):
                with (pictures / f"menu_{t}.ppm").open("rb") as stream:
                    require(stream.readline().strip() == b"P6", "Invalid HD picture")
                    width, height = map(int, stream.readline().split())
                    stream.readline()
                    rgb = stream.read()
                    return rgb[(height * 362 // 416) * width * 3:(height * 396 // 416) * width * 3]
            require(answers(5050) != answers(4800), "Saving still shows the slot controls")
            require(answers(5500) != answers(5600), "Left did not change the overwrite answer")
        print("Save, overwrite cancellation, load list and back checks passed")
        return

    options, controls, style, buttons, display = (at(t)[0] for t in (900, 1100, 1200, 1700, 1900))
    require(len({options, controls, style, buttons, display}) == 5, "Title pages did not open")
    for t, title, index in (
        (1400, style, 1), (1540, controls, 1), (1730, controls, 3), (1800, options, 0),
        (5100, options, 0), (5400, controls, 1), (5600, style, 1), (5700, style, 0),
        (5730, style, 1), (5800, style, 2), (5900, controls, 1), (6100, buttons, 0),
        (6200, buttons, 1), (6800, controls, 3), (7100, controls, 4), (7400, controls, 5),
        (7500, options, 2), (7800, display, 0), (8050, display, 0), (8400, display, 0),
    ):
        require(at(t)[:2] == (title, index), f"Unexpected page or row at {t}: {at(t)!r}")

    require(at(5750) != at(5800), "Right did not adjust Modern aim distance")
    normal, armed = at(6300), at(6400)
    require(normal[1] > 8 and normal[:2] == armed[:2] and normal != armed, "Reset did not ask for confirmation")
    require(at(6500) == normal and at(6600) == armed and at(6700) == normal, "Reset cancel / confirm failed")
    require(at(8050) == at(8400), "HD switch lost selection")
    require(frame >= 8560, "Script did not reach Start")
    if pictures:
        for t in (600, 900, 1100, 1200, 1400, 1700, 1900, 4900, 5100, 5400, 5800, 6100, 6400, 6900, 7300, 7800, 8200, 8400, 8600):
            require(not (pictures / f"menu_{t}.ppm").exists(), f"A full picture replaced a list at {t}")
            read_rgb(pictures, "picture", t)
        for t in (900, 1100, 1200, 1400, 1700, 1900, 5100, 5400, 5800, 6100, 6900, 7300, 7800, 8400):
            w, h, rgb = read_rgb(pictures, "picture", t)
            # Look for the inner cyan rail of the shared prompt panel.
            y0, y1 = 352 * h // 416, 403 * h // 416
            strip = rgb[3*w*y0:3*w*y1]
            blue = sum(b > 110 and b > r + 50 and g > r + 25 for r, g, b in zip(strip[0::3], strip[1::3], strip[2::3]))
            require(blue > h, f"Missing blue button strip at {t}")
    print("Title, pause, controls, reset and display checks passed")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    parser.add_argument("--pictures", type=Path)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--lock-on", action="store_true", help="check pad_hd_lock_on.txt instead")
    mode.add_argument("--guides", action="store_true", help="check pad_hd_help.txt with equipment unlocked")
    mode.add_argument("--load", action="store_true", help="check pad_hd_load.txt on the test save")
    mode.add_argument("--slots", action="store_true", help="check pad_hd_slots.txt instead")
    mode.add_argument("--desktop", action="store_true", help="check pad_hd_exit.txt instead")
    mode.add_argument("--inventory", action="store_true", help="check pad_hd_inventory.txt instead")
    mode.add_argument("--opening", action="store_true", help="check the 640x480 MRP pad_hd_opening.txt run")
    mode.add_argument("--background", nargs="+", type=int, metavar="FRAME",
                      help="compare HD margins to the full-resolution GS picture")
    args = parser.parse_args()
    if args.background:
        if not args.pictures:
            parser.error("--background requires --pictures")
        for frame in args.background:
            check_background(args.pictures, frame)
        print("Full-resolution background checks passed")
    else:
        check(args.log, args.pictures, args.slots, args.lock_on, args.inventory, args.opening, args.desktop, args.guides, args.load)
