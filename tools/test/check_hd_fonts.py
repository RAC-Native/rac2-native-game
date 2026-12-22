"""Check isolated captures of the live font option and the intro FMV."""
import argparse
from pathlib import Path
from check_hd_menus import read_rgb


def region(folder, frame, top, bottom):
    if (folder / f"menu_{frame}.ppm").exists():
        raise ValueError(f"A stale dialog obscures frame {frame}")
    w, h, rgb = read_rgb(folder, "picture", frame)
    # Centre band in the 16:9 test profile. Keep the changed option value
    # outside the sample. Switching type must affect other lines too.
    return b"".join(rgb[3*(y*w+w//3):3*(y*w+2*w//3)] for y in range(int(h*top), int(h*bottom)))


def toggle(folder):
    for frame, top, bottom in ((1300, .02, .10), (2100, .12, .18)):
        enabled, disabled, again = [region(folder, f, top, bottom) for f in (frame, frame+200, frame+400)]
        if sum(abs(a-b) > 30 for a, b in zip(enabled, disabled)) < len(enabled) // 200:
            raise ValueError(f"Unchanged type after disabling HD Fonts at {frame+200}")
        if enabled != again:
            raise ValueError(f"Font did not return to its original position at {frame+400}")
    print("Live font switch and stable text in HD and classic passed")


def movie(folder):
    # Both samples are over a dark subtitle plate. The second has two lines.
    for frame, count in ((3100, 1), (3400, 2)):
        if (folder / f"menu_{frame}.ppm").exists():
            raise ValueError(f"New Game dialog still visible over the movie at {frame}")
        w, h, rgb = read_rgb(folder, "picture", frame)
        lines = 0
        active = False
        for y in range(int(.69*h), int(.76*h)):
            row = rgb[3*(y*w+w//3):3*(y*w+2*w//3)]
            mask = sum(min(r,g,b) > 130 for r,g,b in zip(row[0::3], row[1::3], row[2::3])) > w//40
            if mask and not active:
                lines += 1
            active = mask
        if lines != count:
            raise ValueError(f"Expected {count} subtitle lines at {frame}, found {lines}")
    print("Subtitle visibility and movie transition passed")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("pictures", type=Path)
    parser.add_argument("--movie", action="store_true", help="use pad_hd_subtitles.txt with Italian text")
    args = parser.parse_args()
    (movie if args.movie else toggle)(args.pictures)
