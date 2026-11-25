#!/usr/bin/env python3
"""The hand ports' VU0 macro code on four lanes (the recompiler's cop2_fast, runtime/vu/vu_native_fast.h): each lane-by-lane
statement port_body.py wrote (its MIPS in its comment, or in its branch's for a delay slot) found again from level01's word at
that address, checked to be the lane-by-lane form the recompiler emits for that word, and replaced by the four-lane form.

usage: port_cop2.py <iso> <file.cpp>...      (rewrites the files in place; prints the count per file)
"""
import contextlib
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import image_table as it  # noqa: E402
import images  # noqa: E402
import recomp  # noqa: E402

SCALAR = re.compile(r"\{ VUState& s = rc::vu0_sync\(\); using namespace vun; .*? \}(?=  //|$)")
OWN = re.compile(r"//\s*([0-9a-f]{8}) v")
SLOT = re.compile(r"/([0-9a-f]{8}) v\w")


def lanes(w):
    os.environ["RAC2_RECOMP_COP2_LANES"] = "1"
    try:
        return recomp.cop2_inline(w)
    finally:
        del os.environ["RAC2_RECOMP_COP2_LANES"]


def main(argv):
    if len(argv) < 2:
        raise SystemExit(__doc__)
    with contextlib.redirect_stdout(sys.stderr):
        im = images.load(argv[0], ["core", it.REF])[1]
    code = recomp.Code(im)
    for path in argv[1:]:
        lines = open(path).read().split("\n")
        n = kept = 0
        for k, line in enumerate(lines):
            m = SCALAR.search(line)
            if not m or "macw(" not in m.group(0) and "status(" not in m.group(0):
                continue
            a = SLOT.search(line[m.end():]) or OWN.search(line[m.end():])  # (a jump with its slot on one line: the slot's)
            if a is None:
                a = SLOT.search(lines[k - 1]) if k else None
            if a is None:
                raise SystemExit("%s:%d: no address" % (path, k + 1))
            w = code.ins[int(a.group(1), 16)].w
            if lanes(w) != m.group(0):
                raise SystemExit("%s:%d: not the recompiler's statement for %08x" % (path, k + 1, w))
            fast = recomp.cop2_inline(w)
            if fast == m.group(0):
                kept += 1
                continue
            lines[k] = line[:m.start()] + fast + line[m.end():]
            n += 1
        open(path, "w").write("\n".join(lines))
        print("%s: %d on four lanes, %d kept" % (path, n, kept))


if __name__ == "__main__":
    main(sys.argv[1:])
