"""Check isolated rac2-boot menu scripts. See docs/settings.md."""

import argparse
from pathlib import Path
import re


def check(log, pictures, slots=False, lock_on=False):
    # The game's strings are bytes in its font. Compare the same labels on
    # either side of an action, without depending on the selected language.
    states = {}
    widgets = {}
    frame = 0
    for line in log.read_bytes().split(b"\n"):
        event = re.match(rb"\[pad\] vsync (\d+): buttons", line)
        if event:
            frame = int(event[1])
        widget = re.match(rb"\[pointer\] vsync (\d+) page .* kind (-?\d+) part ", line)
        if widget:
            widgets[int(widget[1])] = int(widget[2])
        menu = re.match(rb"\[menu\] (.*?) / (.*?) #(\d+) (.*)", line)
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

    if lock_on:
        # The last binding precedes Reset. Removing Lock-On in Modern
        # must neither hide Previous Weapon nor leave a blank row.
        classic, modern = at(1500), at(2600)
        require(classic[0] == modern[0] and classic[1] == 18 and modern[1] == 17, "Unexpected binding counts")
        require(b"L2 + R2" in classic[2] and b"L2 + R2" not in modern[2], "Wrong Lock-On visibility")
        require(at(1400)[1] == 19 and at(2450)[1] == 18, "Reset index did not follow the binding count")
        print("Original and Modern Lock-On visibility checks passed")
        return

    if slots:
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
            for t in (4300, 4800, 5300, 5500, 5800, 6700, 6900, 7100):
                require((pictures / f"menu_{t}.ppm").is_file(), f"Missing HD picture at {t}")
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
        for t in (900, 1100, 1200, 1400, 1700, 1900, 4900, 5100, 5400, 5800, 6100, 6400, 7800, 8400):
            require((pictures / f"menu_{t}.ppm").is_file(), f"Missing HD picture at {t}")
        for t in (8200, 8600):
            require(not (pictures / f"menu_{t}.ppm").exists(), f"HD menu still present at {t}")
    print("Title, pause, controls, reset and display checks passed")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    parser.add_argument("--pictures", type=Path)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--lock-on", action="store_true", help="check pad_hd_lock_on.txt instead")
    mode.add_argument("--slots", action="store_true", help="check pad_hd_slots.txt instead")
    args = parser.parse_args()
    check(args.log, args.pictures, args.slots, args.lock_on)
