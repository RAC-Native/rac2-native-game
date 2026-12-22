"""Compare the title and Options at a fixed display size and three 3D scales."""
import argparse
from pathlib import Path
import re

from check_hd_menus import read_rgb


def samples(run, percent):
    log = (run / "log").read_bytes()
    displays = re.findall(rb"its frame at (\d+)x(\d+) .*its 3D at (\d+) %", log)
    if not displays:
        raise ValueError(f"{run}: no MRP output")
    width, height, scale = map(int, displays[-1])
    if scale != percent:
        raise ValueError(f"{run}: expected {percent}% 3D scale")
    targets = re.findall(rb"UI target 1e80: (\d+)x(\d+), native display scale", log)
    if not targets or int(targets[-1][0]) != width or int(targets[-1][1]) < height:
        raise ValueError(f"{run}: missing display-sized menu target")
    for frame in (600, 900):
        w, h, rgb = read_rgb(run / "pics", "picture", frame)
        if (w, h) != (width, height) or (run / "pics" / f"menu_{frame}.ppm").exists():
            raise ValueError(f"{run}: unexpected display size or dialog at {frame}")
        yield w, h, rgb


def check(half, normal, high):
    for frame, a, b, c in zip((600, 900), samples(half, 50), samples(normal, 100), samples(high, 150), strict=True):
        if a != b or c != b:
            raise ValueError(f"3D resolution changed the menu at frame {frame}")
    print("Native title and Options are identical at 50%, 100% and 150% 3D resolution")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("half", "normal", "high"):
        parser.add_argument(name, type=Path, help="directory with log and pics/ from pad_hd_menus.txt")
    args = parser.parse_args()
    check(args.half, args.normal, args.high)
