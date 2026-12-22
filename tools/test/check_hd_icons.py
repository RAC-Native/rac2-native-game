"""Check pad_hd_icons.txt at 16:9 with either font setting."""
import argparse
from pathlib import Path
from check_hd_fonts import region


def check(folder):
    # The display page stays put. Sample just the prompts, away from
    # the changing On/Off value, then compare an unchanged band of type.
    for frame, top, bottom in ((1300, .89, .94), (2100, .80, .86)):
        frames = (frame, frame + 200, frame + 400)
        on, off, again = [region(folder, f, top, bottom) for f in frames]
        if sum(abs(a-b) > 30 for a, b in zip(on, off)) < len(on) // 200:
            raise ValueError(f"Icons did not change at {frame+200}")
        if on != again:
            raise ValueError(f"Unstable prompt after re-enabling icons at {frame+400}")
        if len({region(folder, f, .12, .17) for f in frames}) != 1:
            raise ValueError(f"Icon switch moved text at {frame}")
    print("Live PlayStation icon switch and stable text in HD and classic passed")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("pictures", type=Path)
    check(parser.parse_args().pictures)
