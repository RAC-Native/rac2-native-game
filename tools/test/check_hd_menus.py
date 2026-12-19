"""Check an isolated rac2-boot run of pad_hd_menus.txt. See docs/settings.md."""

import argparse
from pathlib import Path
import re


def check(log, pictures):
    # The game's strings are bytes in its font. Compare the same labels on
    # either side of an action, without depending on the selected language.
    states = {}
    frame = 0
    for line in log.read_bytes().split(b"\n"):
        event = re.match(rb"\[pad\] vsync (\d+): buttons", line)
        if event:
            frame = int(event[1])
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

    options, controls, style, buttons, display = (at(t)[0] for t in (900, 1100, 1200, 1700, 1900))
    require(len({options, controls, style, buttons, display}) == 5, "Title pages did not open")
    for t, title, index in (
        (1400, style, 1), (1540, controls, 1), (1730, controls, 2), (1800, options, 0),
        (5100, options, 0), (5400, controls, 1), (5600, style, 1), (5700, style, 0),
        (5730, style, 1), (5800, style, 2), (5900, controls, 1), (6100, buttons, 0),
        (6200, buttons, 1), (6800, controls, 2), (7100, controls, 3), (7400, controls, 4),
        (7500, options, 3), (7800, display, 0), (8050, display, 10), (8400, display, 10),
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
    args = parser.parse_args()
    check(args.log, args.pictures)
