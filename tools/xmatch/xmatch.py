#!/usr/bin/env python3
"""R&C1's functions (above all those rac1-native-game has ported) mapped to their RAC2 counterparts: RAC2's side of the
engine's cross-game matcher (engine/tools/codegen/xmatch.py: the method, the checks and the output's files are there).

RAC2's side is the core and level 1's overlay (the counterpart of Veldin's overlay) and the front end (`boot:`), read from
the player's disc; nothing from the discs is committed, and the output (assets/generated/xmatch/) is gitignored.

Usage (repo root):
  tools/xmatch/xmatch.py [--rac1 ../rac1-native-game] [--rac2-iso <disc>] [--gen build/gen] [--out assets/generated/xmatch]
                         [--levels ported|none|1,2,...]
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
# (the engine's in place of this folder, whose own file has the same name)
sys.path[0] = str(ROOT / 'engine/tools/codegen')
import xmatch  # noqa: E402

RAC2_GP = 0x001AEFF0  # (the resident code's, in every image: docs/image-table.md)


def load_rac2(iso, gen):
    """RAC2's side: the core and level 1's overlay (the counterpart of Veldin's overlay), and the front end (`boot`),
    read from the player's disc by tools/recomp/images.py without the recompiler's fixes (the disc's own words); the
    function starts are the recompiler's (its generated functions, the table of each build/gen/<image>/image.cpp), plus
    the jal targets."""
    sys.path.insert(0, str(ROOT / 'tools/recomp'))
    sys.path.insert(0, str(ROOT / 'tools/disc'))
    import fixes
    fixes.apply = lambda im: None  # (the disc's words, not the recompiler's patched ones)
    import images
    ims = {im.name: im for im in images.load(str(iso), ['core', 'level01', 'front'])}

    def text(im):
        s = [s for s in im.segments if s.code][0]
        return s.addr, xmatch.words_of(s.data)
    spaces = {}
    for sn, imn, reach in (('core', 'core', ['core']), ('lvl1', 'level01', ['lvl1', 'core']),
                           ('boot', 'front', ['boot', 'core'])):
        base, words = text(ims[imn])
        spaces[sn] = xmatch.Space(3, sn, base, words, RAC2_GP, reach)
    pat = re.compile(r'^    \{0x([0-9a-f]{8})u, ', re.M)
    for sn, d in (('core', 'core'), ('lvl1', 'level01'), ('boot', 'front')):
        n = 0
        for p in sorted((Path(gen) / d).glob('image.cpp')):
            for m in pat.finditer(p.read_text(errors='replace')):
                a = int(m.group(1), 16)
                if spaces[sn].has(a):
                    spaces[sn].starts.add(a)
                    n += 1
        if n == 0:
            print('[xmatch] %s: no generated functions in %s: RAC2 function starts from the jal targets only' % (sn, Path(gen) / d))
    xmatch.add_jal_starts(spaces)
    return spaces, {}


class Side(xmatch.GameSide):
    name, root = 'RAC2', ROOT
    # (rac1, rac2, what, where the RAC2 side is known from); the RAC2 side read in its docs, not from this tool
    spot = [
        ((1, 'L0', 0x264848), (3, 'lvl1', 0x322828), "the visible mobys' update loop", 'native-update.md'),
        ((1, 'L0', 0x250768), (3, 'lvl1', 0x308290), "the visible mobys' queue", 'native-update.md'),
        ((1, 'L0', 0x250DF8), (3, 'lvl1', 0x308938), "the moby transform's second half", 'native-update.md'),
        ((1, 'L0', 0x254108), (3, 'lvl1', 0x30C2C0), 'moby_pose_matrices_masked', 'native-update.md'),
        ((1, 'L0', 0x254B58), (3, 'lvl1', 0x30CD20), 'moby_pose_eval', 'native-update.md'),
        ((1, 'L0', 0x1F2868), (3, 'lvl1', 0x2D68B8), 'mobys_in_sphere', 'native-update.md'),
    ]

    def arguments(self, ap):
        ap.add_argument('--rac2-iso', dest='iso2', help='the RAC2 disc (default: assets/iso-path.txt)')
        ap.add_argument('--gen', default=str(ROOT / 'build/gen'), help="the recompiler's output (its functions' starts)")

    def load(self, args):
        return load_rac2(args.iso2 or (ROOT / 'assets/iso-path.txt').read_text().strip(), args.gen)


if __name__ == '__main__':
    xmatch.run(Side())
